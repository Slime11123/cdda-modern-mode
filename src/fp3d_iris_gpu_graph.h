#pragma once
#ifndef CATA_SRC_FP3D_IRIS_GPU_GRAPH_H
#define CATA_SRC_FP3D_IRIS_GPU_GRAPH_H

#include <SDL3/SDL.h>
#include <SDL3/SDL_gpu.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "cata_scope_helpers.h"
#include "fp3d_iris_gpu_images.h"
#include "fp3d_gpu_mesh.h"

namespace fp3d_iris
{
// A slot keeps its value between draws in the same pass. Store complete
// packets only at the points where those values change.
class draw_uniforms
{
    public:
        struct change {
            size_t first_draw;
            std::vector<std::uint8_t> bytes;
        };

        void append( std::vector<std::uint8_t> bytes ) {
            if( changes_.empty() || changes_.back().bytes != bytes ) {
                changes_.push_back( { count_, std::move( bytes ) } );
            }
            ++count_;
        }

        void repeat_last( size_t draws = 1 ) {
            SDL_assert( !changes_.empty() );
            count_ += draws;
        }

        void clear() {
            changes_.clear();
            count_ = 0;
        }

        size_t size() const { return count_; }
        bool empty() const { return count_ == 0; }
        const std::vector<change> &changes() const { return changes_; }

        // The indexed shadow replay needs random access to each draw's bytes.
        const std::vector<std::uint8_t> &operator[]( size_t draw ) const {
            return std::prev( std::upper_bound( changes_.begin(), changes_.end(), draw,
            []( size_t index, const change &entry ) { return index < entry.first_draw; } ) )->bytes;
        }

    private:
        size_t count_ = 0;
        std::vector<change> changes_;
};

struct graphics_stage {
    SDL_GPUGraphicsPipeline *pipeline = nullptr;
    // Same order as graph_pass::reads, matching the compiled shader slots.
    std::vector<SDL_GPUSampler *> samplers;
    std::vector<std::uint8_t> fragment_constants;
    // A geometry stage consumes resident native meshes instead of an implicit triangle.
    std::vector<fp3d_gpu::indexed_draw> draws{};
    std::vector<std::uint8_t> vertex_constants{};
    std::vector<SDL_GPUSampler *> vertex_samplers{};
    // Empty uses the stage-wide constants. Otherwise every indexed draw has
    // its own complete vertex constant block, in draw order.
    draw_uniforms draw_vertex_constants{};
    draw_uniforms draw_fragment_constants{};
    // Imported entities can borrow their own material textures for a single
    // draw. Other draws continue to use the render graph's shared resources.
    std::map<size_t, std::map<Uint32, SDL_GPUTextureSamplerBinding>> draw_textures{};
    bool allow_empty_geometry = false;
    size_t readonly_textures = 0;
    std::vector<SDL_GPUBuffer *> vertex_storage{};
    std::vector<SDL_GPUBuffer *> fragment_storage{};
    SDL_GPUBuffer *indexed_commands = nullptr;
    // GPU-filtered draws must consume their updated command even in a singleton run.
    bool indexed_commands_filtered = false;

    bool uses_indirect_run( size_t first, size_t end ) const {
        return indexed_commands && draws[first].indirect_index != SDL_MAX_UINT32 &&
               ( indexed_commands_filtered || end - first > 1 );
    }

    size_t indexed_run_end( size_t first, size_t limit ) const {
        const auto &draw = draws[first];
        size_t next = first + 1;
        const auto material_change = draw_textures.lower_bound( first );
        if( material_change != draw_textures.end() ) {
            if( material_change->first == first ) {
                return next;
            }
            limit = std::min( limit, material_change->first );
        }
        if( indexed_commands && draw.indirect_index != SDL_MAX_UINT32 ) {
            while( next < limit && draws[next].indirect_index != SDL_MAX_UINT32 &&
                   draws[next].indirect_index == draw.indirect_index + ( next - first ) &&
                   draw.shares_bindings( draws[next] ) ) {
                ++next;
            }
        }
        return next;
    }
};
using fullscreen_stage = graphics_stage;

struct indexed_compute_dispatch {
    std::array<Uint32, 3> groups;
    std::vector<std::uint8_t> constants;
    std::vector<std::pair<SDL_GPUBuffer *, Uint32>> geometry;
    bool direct_geometry = false;
};

struct compute_stage {
    SDL_GPUComputePipeline *pipeline = nullptr;
    std::vector<SDL_GPUSampler *> samplers;
    std::vector<std::uint8_t> constants;
    std::array<Uint32, 3> groups{};
    size_t readonly_textures = 0;
    std::vector<SDL_GPUBuffer *> storage_reads{};
    std::vector<SDL_GPUStorageBufferReadWriteBinding> storage_writes{};
    std::optional<std::vector<indexed_compute_dispatch>> indexed_dispatches{};
    bool skip_dispatch = false;
};

#if defined(TILES) && defined(ENABLE_FP3D)
inline bool has_pack_display_output( const pack_fullscreen_graph &plan )
{
    if( plan.error.empty() && !plan.passes.empty() ) {
        const auto &last = plan.passes.back();
        if( last.program == "final" && last.kind == pass_kind::fullscreen &&
            std::find( last.writes.begin(), last.writes.end(), plan.output ) != last.writes.end() ) {
            return true;
        }
    }
    return SDL_SetError( "Iris frame requires a final color output" );
}

inline bool record_pack_display( SDL_GPUCommandBuffer *command, const pack_fullscreen_graph &plan,
                                 const pack_graph_images &frame, const fp3d_gpu::scene_target &target )
{
    if( !has_pack_display_output( plan ) ) {
        return false;
    }
    const auto source = frame.textures.images().find( plan.output );
    const auto spec = frame.specs.find( plan.output );
    if( !command || !target.native_color() || source == frame.textures.images().end() ||
        spec == frame.specs.end() || !source->second || source->second == target.native_color() ||
        spec->second.format != target.color_format() || spec->second.width != target.width() ||
        spec->second.height != target.height() ) {
        return SDL_SetError( "Invalid Iris display images" );
    }
    SDL_GPUBlitInfo blit{};
    blit.source.texture = source->second;
    blit.source.w = spec->second.width;
    blit.source.h = spec->second.height;
    blit.destination.texture = target.native_color();
    blit.destination.w = target.width();
    blit.destination.h = target.height();
    blit.load_op = SDL_GPU_LOADOP_DONT_CARE;
    blit.filter = SDL_GPU_FILTER_LINEAR;
    SDL_BlitGPUTexture( command, &blit );
    return true;
}
#endif

// The caller owns pipelines, textures and command submission. On failure,
// discard the command buffer. This recorder never waits or reads back.
inline bool record_gpu_graph( SDL_GPUCommandBuffer *command,
        const std::vector<std::string> &external, const std::vector<graph_pass> &passes,
        const std::string &frame_output, const std::map<std::string, SDL_GPUTexture *> &images,
        const std::map<std::string, graphics_stage> &stages,
        const std::map<std::string, compute_stage> &compute = {},
        const std::map<std::string, graph_image_spec> &image_specs = {},
        const std::function<bool( const graph_pass & )> &after_graphics = {},
        const std::function<bool( const graph_pass & )> &before_graphics = {},
        const std::map<std::string, graph_texture> &readonly_images = {}, SDL_GPUDevice *device = nullptr,
        const std::map<std::string, graph_texture> &mip_images = {},
        const graph_validation *validated_plan = nullptr )
{
    const auto local_validation = validated_plan ? graph_validation{} : validate_graph( external, passes, frame_output );
    const auto &graph = validated_plan ? *validated_plan : local_validation;
    if( !graph.error.empty() ) {
        return SDL_SetError( "%s", graph.error.c_str() );
    }
    if( !passes.empty() && !command ) {
        return SDL_SetError( "Missing Iris command buffer" );
    }
    const auto lookup = [&]( const std::string &name ) -> SDL_GPUTexture * {
        const auto image = images.find( name );
        return image == images.end() ? nullptr : image->second;
    };
    const auto mip_texture = [&]( const std::string &name ) {
        const auto found = mip_images.find( name.substr( 0, name.find( ':' ) ) );
        return found == mip_images.end() ? nullptr : found->second.get();
    };
    const auto compatible_load = [&]( const std::string &source, const std::string &destination ) {
        const auto from = image_specs.find( source );
        const auto to = image_specs.find( destination );
        return from != image_specs.end() && to != image_specs.end() &&
               from->second.width && from->second.height && from->second.depth &&
               from->second == to->second;
    };
    for( const auto &[name, index] : graph.last_use ) {
        static_cast<void>( index );
        if( !lookup( name ) ) {
            return SDL_SetError( "Missing Iris image: %s", name.c_str() );
        }
    }
    std::map<SDL_GPUTexture *, size_t> live_until;
    for( const auto &name : external ) {
        if( const auto use = graph.last_use.find( name ); use != graph.last_use.end() ) {
            auto &last = live_until[lookup( name )];
            last = SDL_max( last, use->second );
        }
    }
    std::map<std::string, SDL_GPUViewport> viewports;
    struct geometry_copy {
        Uint32 size = 0;
        std::shared_ptr<SDL_GPUBuffer> buffer;
    };
    std::map<SDL_GPUBuffer *, geometry_copy> geometry_copies;
    // Validate all stages and physical aliases before recording any commands.
    for( size_t index = 0; index < passes.size(); ++index ) {
        const auto &pass = passes[index];
        for( const auto &name : pass.mipmapped_inputs ) {
            if( !mip_texture( name ) || !image_specs.count( name ) ||
                ( std::find( pass.reads.begin(), pass.reads.end(), name ) == pass.reads.end() &&
                  std::find( pass.vertex_reads.begin(), pass.vertex_reads.end(), name ) == pass.vertex_reads.end() ) ) {
                return SDL_SetError( "Invalid Iris mipmap input %s in %s", name.c_str(), pass.program.c_str() );
            }
        }
        const std::vector<SDL_GPUSampler *> *samplers = nullptr;
        if( pass.kind == pass_kind::compute ) {
            const auto stage = compute.find( pass.program );
            if( stage != compute.end() && stage->second.pipeline &&
                ( !pass.writes.empty() || !stage->second.storage_writes.empty() ) &&
                pass.writes_storage_buffers == !stage->second.storage_writes.empty() &&
                pass.depth_write.empty() && ( stage->second.indexed_dispatches ||
                                              ( stage->second.groups[0] && stage->second.groups[1] &&
                                                stage->second.groups[2] ) ) ) {
                samplers = &stage->second.samplers;
                if( stage->second.indexed_dispatches ) {
                    for( const auto &dispatch : *stage->second.indexed_dispatches ) {
                        if( dispatch.constants.empty() || dispatch.constants.size() % 16 ||
                            dispatch.constants.size() > 65536 || std::any_of( dispatch.groups.begin(),
                        dispatch.groups.end(), []( Uint32 groups ) { return !groups || groups > 65535; } ) ) {
                            return SDL_SetError( "Invalid Iris indexed compute dispatch in %s", pass.program.c_str() );
                        }
                        for( const auto &[buffer, size] : dispatch.geometry ) {
                            if( !device || !buffer || !size ) {
                                return SDL_SetError( "Missing Iris indexed compute geometry in %s", pass.program.c_str() );
                            }
                            if( !dispatch.direct_geometry ) {
                                auto &copy = geometry_copies[buffer];
                                copy.size = std::max( copy.size, size );
                            }
                        }
                    }
                }
            }
        } else {
            const auto stage = stages.find( pass.program );
            if( stage != stages.end() && stage->second.pipeline &&
                ( !pass.writes.empty() || !pass.depth_write.empty() ) && pass.writes.size() <= 8 ) {
                samplers = &stage->second.samplers;
                const auto &draws = stage->second.draws;
                for( const auto *constants : { &stage->second.draw_vertex_constants,
                                               &stage->second.draw_fragment_constants } ) {
                    if( !constants->empty() &&
                        ( pass.kind != pass_kind::geometry || constants->size() != draws.size() ||
                          std::any_of( constants->changes().begin(), constants->changes().end(), []( const auto &entry ) {
                              const auto &bytes = entry.bytes;
                              return bytes.empty() || bytes.size() % 16 != 0 || bytes.size() > 65536;
                          } ) ) ) {
                        return SDL_SetError( "Invalid Iris per-draw constants in %s", pass.program.c_str() );
                    }
                }
                const auto &vertex = stage->second.vertex_samplers;
                if( vertex.size() != pass.vertex_reads.size() ||
                    std::find( vertex.begin(), vertex.end(), nullptr ) != vertex.end() ) {
                    return SDL_SetError( "Invalid Iris vertex samplers in %s", pass.program.c_str() );
                }
                if( ( pass.kind == pass_kind::geometry && ( ( draws.empty() && !stage->second.allow_empty_geometry ) ||
                      std::any_of( draws.begin(), draws.end(), []( const auto &draw ) {
                          return !draw.ready();
                      } ) ) ) || ( pass.kind == pass_kind::fullscreen && !draws.empty() ) ) {
                    return SDL_SetError( "Invalid Iris geometry in %s", pass.program.c_str() );
                }
            }
        }
        if( !samplers || samplers->size() != pass.reads.size() ) {
            return SDL_SetError( "Unsupported or incomplete Iris stage: %s", pass.program.c_str() );
        }
        if( pass.viewport ) {
            const auto &viewport = *pass.viewport;
            if( pass.kind != pass_kind::fullscreen || pass.writes.empty() ||
                !( viewport.scale > 0 && viewport.scale <= 1 &&
                   viewport.x >= 0 && viewport.x <= 1 && viewport.y >= 0 && viewport.y <= 1 ) ) {
                return SDL_SetError( "Unsupported Iris viewport in %s", pass.program.c_str() );
            }
            const auto spec = image_specs.find( pass.writes.front() );
            if( spec == image_specs.end() ) {
                return SDL_SetError( "Missing Iris viewport attachment size in %s", pass.program.c_str() );
            }
            const float width = static_cast<float>( spec->second.width );
            const float height = static_cast<float>( spec->second.height );
            const float w = std::trunc( width * viewport.scale );
            const float h = std::trunc( height * viewport.scale );
            const float x = std::trunc( width * viewport.x );
            // Lowered pack UVs and gl_FragCoord both use texture row zero as
            // their Y origin. The viewport offset uses that same coordinate.
            const float y = std::trunc( height * viewport.y );
            if( w < 1 || h < 1 || x + w > width || y + h > height ) {
                return SDL_SetError( "Iris viewport exceeds its attachment in %s", pass.program.c_str() );
            }
            viewports.emplace( pass.program, SDL_GPUViewport{ x, y, w, h, 0, 1 } );
        }
        const size_t readonly = pass.kind == pass_kind::compute ? compute.at( pass.program ).readonly_textures :
                                stages.at( pass.program ).readonly_textures;
        if( readonly > samplers->size() ||
            std::any_of( samplers->begin(), samplers->end() - readonly, []( const auto *sampler ) {
                return sampler == nullptr;
            } ) ) {
            return SDL_SetError( "Missing Iris sampler for %s", pass.program.c_str() );
        }
        if( pass.kind != pass_kind::compute ) {
            const auto &stage = stages.at( pass.program );
            for( const auto &[draw, overrides] : stage.draw_textures ) {
                if( pass.kind != pass_kind::geometry || draw >= stage.draws.size() ) {
                    return SDL_SetError( "Invalid Iris material draw in %s", pass.program.c_str() );
                }
                for( const auto &[slot, binding] : overrides ) {
                    if( slot >= samplers->size() - readonly || !binding.texture || !binding.sampler ||
                        ( !pass.depth_write.empty() && lookup( pass.depth_write ) == binding.texture ) ||
                        std::any_of( pass.writes.begin(), pass.writes.end(), [&]( const std::string &name ) {
                        return lookup( name ) == binding.texture;
                    } ) ) {
                        return SDL_SetError( "Invalid Iris material texture in %s", pass.program.c_str() );
                    }
                }
            }
        }
        for( auto read = pass.reads.end() - readonly; read != pass.reads.end(); ++read ) {
            const auto spec = image_specs.find( *read );
            if( spec != image_specs.end() && integer_graph_format( spec->second.format ) ) {
                continue;
            }
            const auto copy = readonly_images.find( *read );
            if( copy == readonly_images.end() || !copy->second || spec == image_specs.end() ) {
                return SDL_SetError( "Missing Iris storage copy for %s: %s", pass.program.c_str(), read->c_str() );
            }
        }
        for( const auto &[destination, source] : pass.color_loads ) {
            if( !compatible_load( source, destination ) ) {
                return SDL_SetError( "Incompatible Iris color load for %s: %s", pass.program.c_str(),
                                     destination.c_str() );
            }
        }
        if( !pass.depth_load.empty() &&
            ( !compatible_load( pass.depth_load, pass.depth_write ) ||
              image_specs.at( pass.depth_write ).format != SDL_GPU_TEXTUREFORMAT_D32_FLOAT ) ) {
            return SDL_SetError( "Incompatible Iris depth load in %s: %s", pass.program.c_str(),
                                 pass.depth_write.c_str() );
        }
        for( const auto &name : graph_outputs( pass ) ) {
            auto *texture = lookup( name );
            const auto prior = live_until.find( texture );
            if( prior != live_until.end() && prior->second >= index ) {
                return SDL_SetError( "Iris stage %s writes a live texture: %s", pass.program.c_str(), name.c_str() );
            }
            live_until[texture] = graph.last_use.at( name );
        }
    }

    if( !geometry_copies.empty() ) {
        for( auto &[source, copy] : geometry_copies ) {
            SDL_GPUBufferCreateInfo info{};
            info.usage = SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ;
            info.size = copy.size;
            auto *buffer = SDL_CreateGPUBuffer( device, &info );
            if( !buffer ) {
                return false;
            }
            copy.buffer = std::shared_ptr<SDL_GPUBuffer>( buffer, [device]( SDL_GPUBuffer *buffer ) {
                SDL_ReleaseGPUBuffer( device, buffer );
            } );
        }
        auto *copy = SDL_BeginGPUCopyPass( command );
        if( !copy ) {
            return false;
        }
        for( const auto &[source, geometry] : geometry_copies ) {
            const SDL_GPUBufferLocation from{ source, 0 };
            const SDL_GPUBufferLocation to{ geometry.buffer.get(), 0 };
            SDL_CopyGPUBufferToBuffer( copy, &from, &to, geometry.size, false );
        }
        SDL_EndGPUCopyPass( copy );
    }
    std::map<SDL_GPUTexture *, std::string_view> mip_contents;
    std::set<std::string_view> readonly_contents;
    static const bool measure_gpu_stages = [] {
        const char *enabled = std::getenv( "CDDA_QA_D3D12_TIMESTAMPS" );
        return enabled && std::string_view( enabled ) == "1";
    }();
    for( const auto &pass : passes ) {
        const auto sampled_texture = [&]( const std::string &name ) {
            return pass.mipmapped_inputs.count( name ) ? mip_texture( name ) : lookup( name );
        };
        std::vector<SDL_GPUTextureSamplerBinding> bindings;
        std::vector<SDL_GPUTexture *> readonly_bindings;
        const auto &samplers = pass.kind == pass_kind::compute ?
                               compute.at( pass.program ).samplers : stages.at( pass.program ).samplers;
        const size_t readonly = pass.kind == pass_kind::compute ? compute.at( pass.program ).readonly_textures :
                                stages.at( pass.program ).readonly_textures;
        const size_t sampled = pass.reads.size() - readonly;
        for( size_t index = 0; index < sampled; ++index ) {
            bindings.push_back( { sampled_texture( pass.reads[index] ), samplers[index] } );
        }
        for( size_t index = sampled; index < pass.reads.size(); ++index ) {
            const auto &name = pass.reads[index];
            readonly_bindings.push_back( integer_graph_format( image_specs.at( name ).format ) ?
                                         lookup( name ) : readonly_images.at( name ).get() );
        }
        if( pass.kind != pass_kind::compute && before_graphics ) {
            if( !before_graphics( pass ) ) {
                return false;
            }
            // Native overlays and recursive depth passes can update inputs in place.
            readonly_contents.clear();
        }
        if( before_graphics && !pass.native_color.empty() ) {
            // Native overlays may update the color attachment in place.
            mip_contents.erase( mip_texture( pass.native_color ) );
        }
        std::optional<on_out_of_scope> finish_gpu_stage;
        if( measure_gpu_stages ) {
            const std::string marker = "CDDA Iris begin: " + pass.program;
            SDL_InsertGPUDebugLabel( command, marker.c_str() );
            finish_gpu_stage.emplace( [command] {
                SDL_InsertGPUDebugLabel( command, "CDDA Iris end" );
            } );
        }
        const bool skip_dispatch = pass.kind == pass_kind::compute && compute.at( pass.program ).skip_dispatch;
        std::vector<size_t> readonly_updates;
        for( size_t index = sampled; !skip_dispatch && index < pass.reads.size(); ++index ) {
            const auto &name = pass.reads[index];
            if( !integer_graph_format( image_specs.at( name ).format ) &&
                readonly_contents.insert( name ).second ) {
                readonly_updates.push_back( index );
            }
        }
        std::vector<const std::string *> mip_updates;
        for( const auto &name : pass.mipmapped_inputs ) {
            auto &cached = mip_contents[mip_texture( name )];
            if( cached != name ) {
                cached = name;
                mip_updates.push_back( &name );
            }
        }
        if( !pass.color_loads.empty() || !pass.depth_load.empty() || !readonly_updates.empty() ||
            !mip_updates.empty() ) {
            auto *copy = SDL_BeginGPUCopyPass( command );
            if( !copy ) {
                return false;
            }
            const auto copy_image = [&]( const std::string &source, const std::string &destination ) {
                const auto &spec = image_specs.at( destination );
                SDL_GPUTextureLocation from{};
                from.texture = lookup( source );
                SDL_GPUTextureLocation to{};
                to.texture = lookup( destination );
                SDL_CopyGPUTextureToTexture( copy, &from, &to, spec.width, spec.height, spec.depth, false );
            };
            for( const auto &[destination, source] : pass.color_loads ) {
                copy_image( source, destination );
            }
            if( !pass.depth_load.empty() ) {
                copy_image( pass.depth_load, pass.depth_write );
            }
            for( const auto *entry : mip_updates ) {
                const auto &name = *entry;
                const auto &spec = image_specs.at( name );
                const SDL_GPUTextureLocation from{ lookup( name ), 0, 0, 0, 0, 0 };
                const SDL_GPUTextureLocation to{ mip_texture( name ), 0, 0, 0, 0, 0 };
                SDL_CopyGPUTextureToTexture( copy, &from, &to, spec.width, spec.height, 1, false );
            }
            for( const size_t index : readonly_updates ) {
                const auto &name = pass.reads[index];
                const auto &spec = image_specs.at( name );
                SDL_GPUTextureLocation from{};
                from.texture = lookup( name );
                SDL_GPUTextureLocation to{};
                to.texture = readonly_bindings[index - sampled];
                SDL_CopyGPUTextureToTexture( copy, &from, &to, spec.width, spec.height, spec.depth, false );
            }
            SDL_EndGPUCopyPass( copy );
        }
        for( const auto *name : mip_updates ) {
            SDL_GenerateMipmapsForGPUTexture( command, mip_texture( *name ) );
        }
        if( skip_dispatch ) {
            continue;
        }
        if( pass.kind == pass_kind::compute ) {
            const auto &stage = compute.at( pass.program );
            std::vector<SDL_GPUStorageTextureReadWriteBinding> outputs;
            for( const auto &name : pass.writes ) {
                SDL_GPUStorageTextureReadWriteBinding output{};
                output.texture = lookup( name );
                outputs.push_back( output );
            }
            const auto dispatch = [&]( const std::array<Uint32, 3> &groups, const std::vector<std::uint8_t> &constants,
                                       const std::vector<SDL_GPUBuffer *> &storage_reads ) {
                auto *work = SDL_BeginGPUComputePass( command, outputs.data(), outputs.size(),
                                                     stage.storage_writes.data(), stage.storage_writes.size() );
                if( !work ) {
                    return false;
                }
                SDL_BindGPUComputePipeline( work, stage.pipeline );
                if( !bindings.empty() ) {
                    SDL_BindGPUComputeSamplers( work, 0, bindings.data(), bindings.size() );
                }
                if( !readonly_bindings.empty() ) {
                    SDL_BindGPUComputeStorageTextures( work, 0, readonly_bindings.data(), readonly_bindings.size() );
                }
                if( !storage_reads.empty() ) {
                    SDL_BindGPUComputeStorageBuffers( work, 0, storage_reads.data(), storage_reads.size() );
                }
                if( !constants.empty() ) {
                    SDL_PushGPUComputeUniformData( command, 0, constants.data(), constants.size() );
                }
                SDL_DispatchGPUCompute( work, groups[0], groups[1], groups[2] );
                SDL_EndGPUComputePass( work );
                return true;
            };
            if( stage.indexed_dispatches ) {
                for( const auto &draw : *stage.indexed_dispatches ) {
                    auto buffers = stage.storage_reads;
                    for( const auto &geometry : draw.geometry ) {
                        buffers.push_back( draw.direct_geometry ? geometry.first :
                                            geometry_copies.at( geometry.first ).buffer.get() );
                    }
                    if( !dispatch( draw.groups, draw.constants, buffers ) ) {
                        return false;
                    }
                }
            } else if( !dispatch( stage.groups, stage.constants, stage.storage_reads ) ) {
                return false;
            }
            continue;
        }
        const auto &stage = stages.at( pass.program );
        std::vector<SDL_GPUColorTargetInfo> targets;
        for( const auto &name : pass.writes ) {
            SDL_GPUColorTargetInfo target{};
            target.texture = lookup( name );
            const auto spec = image_specs.find( name );
            if( spec != image_specs.end() ) {
                const auto &clear = spec->second.clear_color;
                target.clear_color = { clear[0], clear[1], clear[2], spec->second.opaque_alpha ? 1.f : clear[3] };
            }
            target.load_op = pass.color_loads.count( name ) ? SDL_GPU_LOADOP_LOAD : SDL_GPU_LOADOP_CLEAR;
            target.store_op = SDL_GPU_STOREOP_STORE;
            targets.push_back( target );
        }
        SDL_GPUDepthStencilTargetInfo depth{};
        if( !pass.depth_write.empty() ) {
            depth.texture = lookup( pass.depth_write );
            depth.clear_depth = 1.f;
            depth.load_op = pass.depth_load.empty() ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
            depth.store_op = SDL_GPU_STOREOP_STORE;
            depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
            depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
        }
        auto *render = SDL_BeginGPURenderPass( command, targets.data(), targets.size(),
                                              depth.texture ? &depth : nullptr );
        if( !render ) {
            return false;
        }
        SDL_BindGPUGraphicsPipeline( render, stage.pipeline );
        if( !stage.vertex_constants.empty() ) {
            SDL_PushGPUVertexUniformData( command, 0, stage.vertex_constants.data(),
                                         stage.vertex_constants.size() );
        }
        if( !pass.vertex_reads.empty() ) {
            std::vector<SDL_GPUTextureSamplerBinding> vertex_bindings;
            for( size_t index = 0; index < pass.vertex_reads.size(); ++index ) {
                vertex_bindings.push_back( { sampled_texture( pass.vertex_reads[index] ), stage.vertex_samplers[index] } );
            }
            SDL_BindGPUVertexSamplers( render, 0, vertex_bindings.data(), vertex_bindings.size() );
        }
        if( const auto viewport = viewports.find( pass.program ); viewport != viewports.end() ) {
            SDL_SetGPUViewport( render, &viewport->second );
        }
        if( !bindings.empty() ) {
            SDL_BindGPUFragmentSamplers( render, 0, bindings.data(), bindings.size() );
        }
        if( !stage.vertex_storage.empty() ) {
            SDL_BindGPUVertexStorageBuffers( render, 0, stage.vertex_storage.data(), stage.vertex_storage.size() );
        }
        if( !stage.fragment_storage.empty() ) {
            SDL_BindGPUFragmentStorageBuffers( render, 0, stage.fragment_storage.data(), stage.fragment_storage.size() );
        }
        if( !readonly_bindings.empty() ) {
            SDL_BindGPUFragmentStorageTextures( render, 0, readonly_bindings.data(),
                                               readonly_bindings.size() );
        }
        if( !stage.fragment_constants.empty() ) {
            SDL_PushGPUFragmentUniformData( command, 0, stage.fragment_constants.data(),
                                           stage.fragment_constants.size() );
        }
        if( pass.kind == pass_kind::geometry ) {
            const auto &vertex_changes = stage.draw_vertex_constants.changes();
            const auto &fragment_changes = stage.draw_fragment_constants.changes();
            auto vertex_change = vertex_changes.begin();
            auto fragment_change = fragment_changes.begin();
            for( size_t index = 0; index < stage.draws.size(); ) {
                if( vertex_change != vertex_changes.end() && vertex_change->first_draw == index ) {
                    const auto &bytes = vertex_change->bytes;
                    SDL_PushGPUVertexUniformData( command, 0, bytes.data(), bytes.size() );
                    ++vertex_change;
                }
                if( fragment_change != fragment_changes.end() && fragment_change->first_draw == index ) {
                    const auto &bytes = fragment_change->bytes;
                    SDL_PushGPUFragmentUniformData( command, 0, bytes.data(), bytes.size() );
                    ++fragment_change;
                }
                const size_t next_vertex = vertex_change == vertex_changes.end() ? stage.draws.size() :
                                           vertex_change->first_draw;
                const size_t next_fragment = fragment_change == fragment_changes.end() ? stage.draws.size() :
                                             fragment_change->first_draw;
                const size_t end = stage.indexed_run_end( index, std::min( next_vertex, next_fragment ) );
                const auto &draw = stage.draws[index];
                const auto textures = stage.draw_textures.find( index );
                if( textures != stage.draw_textures.end() ) {
                    for( const auto &[slot, binding] : textures->second ) {
                        SDL_BindGPUFragmentSamplers( render, slot, &binding, 1 );
                    }
                }
                const bool recorded = stage.uses_indirect_run( index, end ) ?
                                      draw.record_indirect( render, stage.indexed_commands, end - index ) :
                                      draw.record( render );
                if( !recorded ) {
                    SDL_EndGPURenderPass( render );
                    return false;
                }
                if( textures != stage.draw_textures.end() ) {
                    for( const auto &entry : textures->second ) {
                        SDL_BindGPUFragmentSamplers( render, entry.first, &bindings[entry.first], 1 );
                    }
                }
                index = end;
            }
        } else {
            SDL_DrawGPUPrimitives( render, 3, 1, 0, 0 );
        }
        SDL_EndGPURenderPass( render );
        finish_gpu_stage.reset();
        if( after_graphics ) {
            if( !after_graphics( pass ) ) {
                return false;
            }
            readonly_contents.clear();
        }
    }
    return true;
}
} // namespace fp3d_iris

#endif
