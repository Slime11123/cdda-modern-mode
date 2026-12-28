#pragma once
#ifndef CATA_SRC_FP3D_IRIS_SCENE_POST_H
#define CATA_SRC_FP3D_IRIS_SCENE_POST_H

#if defined(TILES) && defined(ENABLE_FP3D)
#include <charconv>
#include <cctype>
#include <cstring>
#include <functional>
#include <set>

#include "fp3d_iris_gpu_program.h"
#include "fp3d_iris_materials.h"
#include "fp3d_iris_storage_buffers.h"
#include "fp3d_gpu_textured.h"
#include "fp3d_regression.h"
#include "fp3d_shaderpacks.h"

namespace fp3d_iris
{
inline constexpr size_t actor_history_limit = 8;
// Executes the composite and final stages of a pack using the native scene.
// The same graph recorder is used for staged world geometry and MRT.
class scene_post
{
        static constexpr std::array<const char *, 2> pbr_atlas_names{ "worldNormalAtlas", "worldSpecularAtlas" };
        static constexpr std::array<const char *, 2> depth_history_inputs{
            "cataPreviousSceneDepth", "cataPreviousDhDepth"
        };

    struct gpu_sampled_texture {
        graph_texture image;
        graph_image_spec spec;
    };
    using gpu_texture_set = std::map<std::string, gpu_sampled_texture>;
    struct loaded_compute_program {
        shader_layout layout;
        std::shared_ptr<SDL_GPUComputePipeline> pipeline;
        std::vector<SDL_GPUSampler *> samplers;
        std::string shadow_program{};
        bool setup = false;
    };

    static bool prepare_indexed_dispatches( compute_stage &stage, const shader_layout &layout,
                                           const graphics_stage &geometry ) {
        static_assert( sizeof( fp3d_geometry::vertex ) == 48 && sizeof( fp3d_gpu::mesh_instance ) == 48 );
        static_assert( offsetof( fp3d_gpu::mesh_instance, uv_rect ) == 16 &&
                       offsetof( fp3d_gpu::mesh_instance, tint ) == 32 );
        const auto &compute = *layout.compute;
        const auto offset = layout.uniforms.at( "cata_iris_replay_draw" ).offset;
        auto &dispatches = stage.indexed_dispatches.emplace();
        if( geometry.draw_vertex_constants.size() != geometry.draws.size() ) {
            return SDL_SetError( "Missing Iris shadow replay draw constants" );
        }
        for( size_t i = 0; i < geometry.draws.size(); ++i ) {
            const auto &draw = geometry.draws[i];
            const auto &constants = geometry.draw_vertex_constants[i];
            const auto instance_bytes = ( Uint64( draw.first_instance ) + draw.instance_count ) *
                                        sizeof( fp3d_gpu::mesh_instance );
            if( !draw.ready() || instance_bytes > SDL_MAX_UINT32 ||
                offset > constants.size() || constants.size() - offset < 16 ) {
                return SDL_SetError( "Unsupported Iris shadow replay draw range" );
            }
            const std::array<std::pair<SDL_GPUBuffer *, Uint32>, 3> sources{ {
                    { draw.vertex_buffer(), draw.native_vertex_bytes() },
                    { draw.mesh->index_buffer(), draw.mesh->index_count() * Uint32( sizeof( Uint32 ) ) },
                    { draw.instances, static_cast<Uint32>( instance_bytes ) }
                } };
            std::vector<std::pair<SDL_GPUBuffer *, Uint32>> buffers;
            for( const unsigned binding : *compute.shadow_replay_buffers ) {
                buffers.push_back( sources[binding - 9] );
            }
            // Split draws on the SDL dispatch limits. Indices and instances
            // retain their original offsets even for subranges of one draw.
            constexpr unsigned group_limit = 65535;
            for( Uint32 first = 0; first < draw.index_count; ) {
                const Uint32 threads = compute.threads[0];
                const Uint32 count = std::min( draw.index_count - first, group_limit * threads );
                for( Uint32 instance = 0; instance < draw.instance_count; ) {
                    const Uint32 instances = std::min( draw.instance_count - instance, group_limit );
                    indexed_compute_dispatch dispatch{ { ( count + threads - 1 ) / threads, instances, 1 },
                                                       constants, buffers, draw.compute_readable_geometry };
                    const std::array<Uint32, 4> range{ draw.first_index + first, count,
                        draw.first_instance + instance, instances
                    };
                    std::memcpy( dispatch.constants.data() + offset, range.data(), sizeof( range ) );
                    dispatches.push_back( std::move( dispatch ) );
                    instance += instances;
                }
                first += count;
            }
        }
        return true;
    }

    public:
        // Track native inputs separately from the graph's converted HDR color,
        // fallback PBR textures and previous-frame depth bindings.
        struct frame_inputs {
            borrowed_scene_images scene;
            borrowed_graph_image atlas;
            std::array<borrowed_graph_image, 2> pbr;

            bool compatible( const frame_inputs &other ) const {
                const auto matches = []( const borrowed_graph_image &a, const borrowed_graph_image &b ) {
                    return bool( a.texture ) == bool( b.texture ) && a.spec == b.spec;
                };
                return matches( scene.color, other.scene.color ) && matches( scene.depth, other.scene.depth ) &&
                       matches( atlas, other.atlas ) && matches( pbr[0], other.pbr[0] ) &&
                       matches( pbr[1], other.pbr[1] );
            }

            bool same_textures( const frame_inputs &other ) const {
                return scene.color.texture == other.scene.color.texture &&
                       scene.depth.texture == other.scene.depth.texture && atlas.texture == other.atlas.texture &&
                       pbr[0].texture == other.pbr[0].texture && pbr[1].texture == other.pbr[1].texture;
            }

            template<typename Visitor>
            void visit( Visitor visit_image ) const {
                visit_image( "colortex0:0", scene.color );
                visit_image( "depthtex0:0", scene.depth );
                visit_image( "depthtex1:0", scene.depth );
                visit_image( "depthtex2:0", scene.depth );
                visit_image( "worldAtlas:0", atlas );
                for( size_t i = 0; i < pbr.size(); ++i ) {
                    if( pbr[i].texture ) {
                        visit_image( std::string( pbr_atlas_names[i] ) + ":0", pbr[i] );
                    }
                }
            }
        };

        struct frame_slot {
            std::uint64_t revision = 0;
            std::unique_ptr<pack_graph_images> images;
            graph_texture scene_color;
            graph_texture dh_depth_seed;
            std::array<SDL_GPUTexture *, 2> depth_history{};
            // Borrowed from this slot's versioned graph images; valid after
            // record() succeeds for external upscaling and until slot reuse.
            SDL_GPUTexture *upscale_depth = nullptr;
            bool external_upscale = false;
            std::map<std::string, graph_texture> cleared_inputs;
            std::vector<borrowed_graph_image> pending_clears;
            std::map<std::string, graph_texture> readonly_images;
            std::map<std::string, graph_texture> mip_images;
            std::map<unsigned, storage_buffer_resource> storage_buffers;
            replay_scratch replay_buffers;
            uniform_smoothing smoothing;
            std::optional<float> uniform_time;
            float wetness = 0.f;
            std::array<float, 2> plant_wind{};
            std::optional<std::array<float, 2>> eye_brightness;
            SDL_GPUDevice *device = nullptr;
            frame_inputs inputs{};
            std::array<Uint32, 2> extent{};
            std::shared_ptr<const gpu_texture_set> pack_textures;
        };
        using geometry_binder = std::function<bool( const shader_layout &, const uniform_values &,
                             graphics_stage & )>;
        using opaque_binder = std::function<bool( std::string_view, const shader_layout &,
                               const shader_layout &, const uniform_values &, graphics_stage & )>;
        using water_overlays = std::function<bool( SDL_GPUTexture *, SDL_GPUTexture *,
                               SDL_GPUTextureFormat )>;

        using water_background = std::function<bool( SDL_GPUTexture *, SDL_GPUTexture *,
                                 SDL_GPUTexture *, SDL_GPUTextureFormat )>;

        using shadow_binder = std::function<bool( std::string_view, const shader_layout &,
                              const uniform_values &, graphics_stage & )>;
        using stage_observer = std::function<bool( const graph_pass &, const pack_graph_images & )>;

        bool update( SDL_GPUDevice *device, const fp3d_shaderpacks::iris_compile_state &compiled ) {
            if( compiled.running ) {
                return false;
            }
            if( device_ == device && revision_ == compiled.revision ) {
                return !programs_.empty();
            }
            device_ = device;
            revision_ = compiled.revision;
            programs_.clear();
            compute_programs_.clear();
            required_custom_uniforms_.clear();
            graph_validation_ = {};
            external_upscale_depth_.clear();
            compute_samplers_.reset();
            pack_textures_.reset();
            held_items_.reset();
            water_fallback_reason_.clear();
            if( compiled.missing_required_features && !compiled.diagnostics.empty() ) {
                return SDL_SetError( "%s", compiled.diagnostics.front().c_str() );
            }
            if( compiled.stages.empty() ) {
                return false;
            }
            if( !compiled.diagnostics.empty() ) {
                return SDL_SetError( "Iris pack has incomplete stages" );
            }
            if( compiled.properties.documents.count( "item.properties" ) ) {
                const auto rules = compiled.properties.materials.find( "item.properties" );
                held_items_.emplace( rules != compiled.properties.materials.end() ?
                                     rules->second : std::vector<material_rule>{} );
            }
            const bool pack_water = std::any_of( compiled.stages.begin(), compiled.stages.end(),
            []( const auto &shader ) { return shader.program == "gbuffers_water"; } );
            if( !compiled.water_diagnostics.empty() ) {
                water_fallback_reason_ = "gbuffers_water compilation failed: " +
                                         compiled.water_diagnostics.front().substr( 0, 260 );
            } else if( !pack_water ) {
                water_fallback_reason_ = "pack does not provide gbuffers_water";
            } else {
                const auto block = compiled.properties.materials.find( "block.properties" );
                const material_id_map materials( block == compiled.properties.materials.end() ?
                                                 std::vector<material_rule>{} : block->second );
                if( !materials.has_selector( "minecraft:water" ) && !glass_material_id( materials, "glass" ) &&
                    !glass_material_id( materials, "frosted_glass" ) && !glass_material_id( materials, "tinted_glass" ) ) {
                    water_fallback_reason_ = "pack does not map water or glass in block.properties";
                }
            }
            if( !build_graph( device, compiled ) ) {
                if( !water_fallback_reason_.empty() ) {
                    return false;
                }
                // Run the same strict validation again without the optional
                // water stage. Shared errors and missing required outputs
                // still fail, so only a viable graph enables the fallback.
                const std::string primary_error = SDL_GetError();
                water_fallback_reason_ = "gbuffers_water GPU setup failed: " + primary_error;
                SDL_ClearError();
                if( !build_graph( device, compiled ) ) {
                    const std::string fallback_error = SDL_GetError();
                    water_fallback_reason_.clear();
                    return SDL_SetError( "%s (without gbuffers_water: %s)", primary_error.c_str(),
                                         fallback_error.c_str() );
                }
            }
            graph_validation_ = validate_graph( graph_.external, graph_.passes, graph_.output );
            if( !graph_validation_.error.empty() ) {
                return SDL_SetError( "%s", graph_validation_.error.c_str() );
            }
            const auto require_uniforms = [&]( const shader_layout &layout ) {
                for( const auto &[uniform, member] : layout.uniforms ) {
                    if( properties_.uniform_expressions.count( uniform ) ) {
                        required_custom_uniforms_.insert( uniform );
                    }
                }
            };
            for( const auto &[name, program] : programs_ ) {
                require_uniforms( program.vertex );
                require_uniforms( program.fragment );
            }
            for( const auto &[name, program] : compute_programs_ ) {
                require_uniforms( program.layout );
            }
            // Require positive recognition from the compiled adapter, not a
            // filename test. Packs that use a different TAA resolve stay on
            // their native path until their render grid/resolve is supported.
            if( std::any_of( programs_.begin(), programs_.end(), []( const auto &entry ) {
            return entry.second.fragment.uniforms.count( "cata_iris_external_upscale" );
            } ) ) {
                if( std::find( graph_.external.begin(), graph_.external.end(), "depthtex0:0" ) !=
                    graph_.external.end() ) {
                    external_upscale_depth_ = "depthtex0:0";
                }
                for( const auto &pass : graph_.passes ) {
                    if( pass.depth_write.rfind( "depthtex0:", 0 ) == 0 ) {
                        external_upscale_depth_ = pass.depth_write;
                    }
                }
            }
            if( !water_fallback_reason_.empty() ) {
                SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "Iris native water fallback: %s",
                             water_fallback_reason_.c_str() );
            }
            return true;
        }

        bool record( SDL_GPUCommandBuffer *command, const fp3d_gpu::scene_target &target,
                     frame_slot &slot, float time_seconds, uniform_values values = {},
                     const borrowed_graph_image &atlas = {}, const geometry_binder &bind_water = {},
                     const water_overlays &record_overlays = {},
                     const water_background &record_background = {},
                     const opaque_binder &bind_opaque = {},
                     const shadow_binder &bind_shadow = {}, const frame_slot *previous = nullptr,
                     bool retain_render_history = true, const stage_observer &observe_stage = {},
                     const water_overlays &restore_native_opaque = {},
                     const std::array<borrowed_graph_image, 2> &pbr = {},
                     bool external_upscale = false, bool require_temporal_depth = false ) const {
            fp3d_regression::turn_probe timing( "iris_frame_uniforms" );
            if( !device_ || target.device() != device_ ) {
                return SDL_SetError( "Iris scene target belongs to a different GPU device" );
            }
            slot.upscale_depth = nullptr;
            slot.depth_history = {};
            external_upscale = external_upscale && supports_external_upscale();
            values.insert_or_assign( "cata_iris_external_upscale",
                                     std::vector<std::int32_t>{ external_upscale ? 1 : 0 } );
            const bool same_history = previous && previous != &slot && previous->device == device_ &&
                                      previous->revision == revision_ &&
                                      previous->uniform_time && time_seconds >= *previous->uniform_time;
            const std::array extent{ target.width(), target.height() };
            const bool run_setup = !same_history || !previous->images || previous->extent != extent;
            if( same_history && previous->external_upscale != external_upscale ) {
                // Never feed unaccumulated FSR color back into Photon TAA or
                // vice versa. Other shader state (exposure/wind) can survive.
                retain_render_history = false;
            }
            const bool exports_depth_history = !depth_history_outputs_[0].empty();
            const bool valid_depth_history = exports_depth_history && retain_render_history && !run_setup &&
                                             previous->depth_history[0] &&
                                             ( depth_history_outputs_[1].empty() || previous->depth_history[1] );
            if( exports_depth_history ) {
                values.insert_or_assign( "cata_iris_depth_history_valid",
                                         std::vector<std::int32_t>{ valid_depth_history ? 1 : 0 } );
                values.try_emplace( "cata_iris_avatar_bounds", std::vector<float>{ 1.f, 1.f, 0.f, 0.f } );
                values.try_emplace( "cata_iris_previous_avatar_bounds",
                                    std::vector<float>{ 1.f, 1.f, 0.f, 0.f } );
                const auto actor_counts = values.try_emplace( "cata_iris_actor_counts",
                                                std::vector<std::int32_t>{ 0, 0, 0, 0 } ).first;
                if( !valid_depth_history ) {
                    if( auto *counts = std::get_if<std::vector<std::int32_t>>( &actor_counts->second );
                        counts && counts->size() == 4 ) {
                        ( *counts )[1] = 0;
                    }
                }
                for( size_t actor = 0; actor < actor_history_limit; ++actor ) {
                    const auto key = std::to_string( actor );
                    values.try_emplace( "cata_iris_actor_bounds_" + key,
                                        std::vector<float>{ 1.f, 1.f, 0.f, 0.f } );
                    values.try_emplace( "cata_iris_previous_actor_bounds_" + key,
                                        std::vector<float>{ 1.f, 1.f, 0.f, 0.f } );
                }
            }
            const float elapsed = same_history ? time_seconds - *previous->uniform_time : 0.f;
            float rain = 0.f;
            if( const auto value = values.find( "rainStrength" ); value != values.end() ) {
                const auto *amount = std::get_if<std::vector<float>>( &value->second );
                if( !amount || amount->size() != 1 || !std::isfinite( amount->front() ) ) {
                    return SDL_SetError( "Invalid Iris rainStrength" );
                }
                rain = std::clamp( amount->front(), 0.f, 1.f );
            }
            const float wetness = same_history ? static_cast<float>( smooth_uniform_value(
                                      previous->wetness, rain,
                                      rain > previous->wetness ? wetness_half_life_ : dryness_half_life_, elapsed ) ) : rain;
            values.insert_or_assign( "wetness", std::vector<float>{ wetness } );
            std::array<float, 2> plant_wind{};
            if( auto input = values.find( "cata_iris_plant_wind" ); input != values.end() ) {
                auto *wind = std::get_if<std::vector<float>>( &input->second );
                if( !wind || wind->size() != plant_wind.size() ||
                    !std::all_of( wind->begin(), wind->end(), []( float v ) { return std::isfinite( v ); } ) ) {
                    return SDL_SetError( "Invalid Iris plant wind" );
                }
                for( size_t axis = 0; axis < plant_wind.size(); ++axis ) {
                    plant_wind[axis] = same_history ? smooth_uniform_value(
                                           previous->plant_wind[axis], ( *wind )[axis], .25, elapsed ) : ( *wind )[axis];
                    ( *wind )[axis] = plant_wind[axis];
                }
            }
            std::optional<std::array<float, 2>> eye_brightness;
            if( const auto value = values.find( "eyeBrightness" ); value != values.end() ) {
                const auto *current = std::get_if<std::vector<std::int32_t>>( &value->second );
                if( !current || current->size() != 2 ) {
                    return SDL_SetError( "Invalid Iris eyeBrightness" );
                }
                auto &amounts = eye_brightness.emplace();
                std::vector<std::int32_t> smoothed;
                for( size_t i = 0; i < amounts.size(); ++i ) {
                    const float target_value = std::clamp( ( *current )[i], 0, 240 );
                    // This directive uses 20 Hz world ticks.
                    amounts[i] = same_history && previous->eye_brightness ?
                                 smooth_uniform_value( ( *previous->eye_brightness )[i], target_value,
                                         eye_brightness_half_life_ * .5, elapsed ) : target_value;
                    smoothed.push_back( std::lround( amounts[i] ) );
                }
                values.try_emplace( "eyeBrightnessSmooth", std::move( smoothed ) );
            }
            const int empty_hand = held_items_ ? -1 : 0;
            values.try_emplace( "heldItemId", std::vector<std::int32_t>{ empty_hand } );
            values.try_emplace( "heldItemId2", std::vector<std::int32_t>{ empty_hand } );
            values.try_emplace( "screenBrightness",
                                std::vector<float>{ fp3d_shaderpacks::screen_brightness() } );
            uniform_smoothing smoothing;
            values.insert( {
                { "viewWidth", std::vector<float>{ static_cast<float>( target.width() ) } },
                { "viewHeight", std::vector<float>{ static_cast<float>( target.height() ) } },
                { "frameTimeCounter", std::vector<float>{ time_seconds } },
                { "frameTime", std::vector<float>{ elapsed } },
                { "view_res", std::vector<float>{ static_cast<float>( target.width() ),
                                                  static_cast<float>( target.height() ) } },
                { "view_pixel_size", std::vector<float>{ 1.f / target.width(), 1.f / target.height() } }
            } );
            if( atlas.texture ) {
                values.try_emplace( "atlasSize", std::vector<std::int32_t>{
                    static_cast<std::int32_t>( atlas.spec.width ),
                    static_cast<std::int32_t>( atlas.spec.height )
                } );
            }
            if( !properties_.uniform_expressions.empty() ) {
                if( same_history ) {
                    smoothing = previous->smoothing;
                }
                const auto error = apply_custom_uniforms( properties_, required_custom_uniforms_, values, &smoothing, elapsed );
                if( !error.empty() ) {
                    return SDL_SetError( "%s", error.c_str() );
                }
            }
            if( const auto jitter = values.find( "taa_offset" ); jitter != values.end() ) {
                // Native opaque replay, depth, overlays and the pack must use
                // the very same raster grid. Even quarter-pixel pack jitter
                // alternates coverage of distant walls/floors and disagrees
                // with native depth. Keep temporal accumulation/reprojection,
                // but disable the unsupported projection displacement until
                // every native pass participates in a common jittered camera.
                if( auto *offset = std::get_if<std::vector<float>>( &jitter->second );
                    offset && offset->size() == 2 ) {
                    std::fill( offset->begin(), offset->end(), 0.f );
                }
            }
            if( !prepare_storage_buffers( command, target.device(), target.width(), target.height(), properties_,
                                          storage_requirements_, storage_initializers_,
                                          same_history ? &previous->storage_buffers : nullptr,
                                          slot.storage_buffers ) ) {
                return false;
            }
            timing.stage( "iris_geometry_bindings" );
            std::map<std::string, graphics_stage> stages;
            for( const auto &[name, program] : programs_ ) {
                auto stage = program.program->stage();
                for( const auto &buffer : program.vertex.storage_buffers ) {
                    stage.vertex_storage.push_back( slot.storage_buffers.at( buffer.index ).buffer.get() );
                }
                for( const auto &buffer : program.fragment.storage_buffers ) {
                    stage.fragment_storage.push_back( slot.storage_buffers.at( buffer.index ).buffer.get() );
                }
                packed_uniforms vertex;
                const bool model = fp3d_shaderpacks::is_iris_model_program( name );
                const bool hand = fp3d_shaderpacks::is_iris_hand_program( name );
                const bool terrain = fp3d_shaderpacks::is_iris_terrain_program( name );
                const bool translucent_entity = name == "gbuffers_entities_translucent";
                // Static terrain G-buffer dithering must not vary at display
                // frequency when its coverage is fixed. Only the fragment
                // constants for this pass use a stable seed; animation time,
                // water, weather, model draws and temporal resolve are unchanged.
                if( model || hand || terrain || name == "gbuffers_weather" || translucent_entity ||
                    name == "dh_terrain" || name == "dh_water" ) {
                    if( !bind_opaque ) {
                        return SDL_SetError( "Missing native Iris draw provider for %s", name.c_str() );
                    }
                    if( !bind_opaque( name, program.vertex, program.fragment, values, stage ) ) {
                        return false;
                    }
                    stage.allow_empty_geometry = true;
                } else if( name == "gbuffers_water" ) {
                    if( !bind_water ) {
                        return SDL_SetError( "Missing native Iris water draw provider" );
                    }
                    if( !bind_water( program.vertex, values, stage ) ) {
                        return false;
                    }
                    stage.allow_empty_geometry = true;
                } else if( fp3d_shaderpacks::is_iris_shadow_program( name ) || shadow_is_translucent( name ) ||
                           name == "dh_shadow" ) {
                    if( !bind_shadow ) {
                        return SDL_SetError( "Missing native Iris shadow draw provider" );
                    }
                    if( !bind_shadow( name, program.vertex, values, stage ) ) {
                        return false;
                    }
                    stage.allow_empty_geometry = true;
                } else {
                    vertex = pack_frame_uniforms( program.vertex, values );
                }
                if( has_mesh_tangent( program.vertex ) ) {
                    for( auto &draw : stage.draws ) {
                        draw.use_tangents = true;
                    }
                }
                packed_uniforms fragment;
                if( !model && !hand && !translucent_entity ) {
                    if( terrain && program.fragment.uniforms.count( "frameCounter" ) &&
                        values.count( "frameCounter" ) ) {
                        auto terrain_values = values;
                        terrain_values["frameCounter"] = std::vector<std::int32_t>{ 0 };
                        fragment = pack_frame_uniforms( program.fragment, terrain_values );
                    } else {
                        fragment = pack_frame_uniforms( program.fragment, values );
                    }
                }
                for( const auto *uniforms : { &vertex, &fragment } ) {
                    if( !uniforms->error.empty() ) {
                        return SDL_SetError( "%s", uniforms->error.c_str() );
                    }
                    if( !uniforms->missing.empty() ) {
                        return SDL_SetError( "Unbound Iris %s constant: %s", name.c_str(), uniforms->missing.front().c_str() );
                    }
                }
                stage.vertex_constants = std::move( vertex.bytes );
                stage.fragment_constants = std::move( fragment.bytes );
                stages.emplace( name, std::move( stage ) );
            }
            std::map<std::string, compute_stage> compute_stages;
            for( const auto &[name, program] : compute_programs_ ) {
                packed_uniforms uniforms;
                graphics_stage replay;
                const bool skip_dispatch = program.setup && !run_setup;
                if( program.shadow_program.empty() ) {
                    if( !skip_dispatch ) {
                        uniforms = pack_frame_uniforms( program.layout, values );
                    }
                } else {
                    if( !bind_shadow ) {
                        return SDL_SetError( "Missing native Iris shadow replay draw provider" );
                    }
                    auto replay_values = values;
                    replay_values["cata_iris_replay_draw"] = std::vector<std::uint32_t>( 4 );
                    if( !bind_shadow( program.shadow_program, program.layout, replay_values, replay ) ) {
                        return false;
                    }
                }
                if( !uniforms.error.empty() ) {
                    return SDL_SetError( "%s", uniforms.error.c_str() );
                }
                if( !uniforms.missing.empty() ) {
                    return SDL_SetError( "Unbound Iris %s constant: %s", name.c_str(), uniforms.missing.front().c_str() );
                }
                const auto &compute = *program.layout.compute;
                auto groups = compute.groups;
                if( compute.render_scale ) {
                    groups[2] = 1;
                    for( size_t i = 0; i < extent.size(); ++i ) {
                        const double count = std::ceil( extent[i] * ( *compute.render_scale )[i] / compute.threads[i] );
                        if( count < 1 || count > 65535 ) {
                            return SDL_SetError( "Iris compute render dispatch out of range in %s", name.c_str() );
                        }
                        groups[i] = static_cast<unsigned>( count );
                    }
                }
                const auto readonly = std::count_if( program.layout.samplers.begin(), program.layout.samplers.end(),
                []( const auto &entry ) {
                    return entry.readonly_texture;
                } );
                compute_stage stage{ program.pipeline.get(), program.samplers,
                                     std::move( uniforms.bytes ), groups, static_cast<size_t>( readonly ) };
                stage.skip_dispatch = skip_dispatch;
                if( !program.shadow_program.empty() && !prepare_indexed_dispatches( stage, program.layout, replay ) ) {
                    return false;
                }
                for( const auto &buffer : program.layout.storage_buffers ) {
                    auto *resource = slot.storage_buffers.at( buffer.index ).buffer.get();
                    if( buffer.readonly ) {
                        stage.storage_reads.push_back( resource );
                    } else {
                        SDL_GPUStorageBufferReadWriteBinding binding{};
                        binding.buffer = resource;
                        stage.storage_writes.push_back( binding );
                    }
                }
                compute_stages.emplace( name, std::move( stage ) );
            }

            timing.stage( "iris_graph_images" );
            const frame_inputs inputs{ borrow_scene_images( target ), atlas, pbr };
            if( slot.revision != revision_ || slot.device != device_ || !slot.images ||
                slot.extent != extent || !slot.inputs.compatible( inputs ) ) {
                // Invalidate before releasing any seeds, including on a failed rebuild.
                slot.images.reset();
                const auto &scene = inputs.scene;
                std::map<std::string, graph_image_spec> specs;
                for( const auto &[name, format] : formats_ ) {
                    const bool shadow = name.compare( 0, 6, "shadow" ) == 0;
                    specs.emplace( name, graph_image_spec{ format, shadow ? shadow_resolution_ : target.width(),
                                   shadow ? shadow_resolution_ : target.height(), 1, SDL_GPU_TEXTURETYPE_2D,
                                   rgb_attachments_.count( name ) != 0,
                                   clear_colors_.count( name ) ? clear_colors_.at( name ) : std::array<float, 4>{} } );
                }
                auto imports = inputs;
                slot.scene_color.reset();
                const auto &scene_spec = specs.at( "colortex0" );
                if( scene_spec.format != scene.color.spec.format ) {
                    slot.scene_color = create_graph_texture( target.device(), scene_spec,
                                       SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER );
                    if( !slot.scene_color ) {
                        return false;
                    }
                    imports.scene.color = { slot.scene_color.get(), scene_spec };
                }
                std::map<std::string, borrowed_graph_image> borrowed;
                imports.visit( [&]( const std::string &name, const borrowed_graph_image &image ) {
                    borrowed.emplace( name, image );
                } );
                slot.dh_depth_seed.reset();
                if( uses_dh() ) {
                    const auto &spec = specs.at( "dhDepthTex0" );
                    slot.dh_depth_seed = create_graph_texture( target.device(), spec,
                                         SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER );
                    if( !slot.dh_depth_seed ) {
                        return false;
                    }
                    const borrowed_graph_image seed{ slot.dh_depth_seed.get(), spec };
                    borrowed.emplace( "dhDepthTex0:0", seed );
                    borrowed.emplace( "dhDepthTex1:0", seed );
                    if( !depth_history_outputs_[1].empty() ) {
                        borrowed.emplace( std::string( depth_history_inputs[1] ) + ":0", seed );
                    }
                }
                if( exports_depth_history ) {
                    borrowed.emplace( std::string( depth_history_inputs[0] ) + ":0", scene.depth );
                }
                slot.cleared_inputs.clear();
                if( !clear_imports_.empty() ) {
                    pack_fullscreen_graph imports;
                    imports.external.assign( clear_imports_.begin(), clear_imports_.end() );
                    std::map<std::string, graph_image_spec> import_specs;
                    if( !resolve_pack_image_specs( imports, properties_, specs, import_specs ) ) {
                        return false;
                    }
                    for( const auto &[name, spec] : import_specs ) {
                        auto image = create_graph_texture( target.device(), spec,
                                     SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | graph_image_read_usage( spec.format ) );
                        if( !image ) {
                            return false;
                        }
                        borrowed.emplace( name, borrowed_graph_image{ image.get(), spec } );
                        slot.cleared_inputs.emplace( name, std::move( image ) );
                    }
                }
                if( pack_textures_ ) {
                    for( const auto &[name, texture] : *pack_textures_ ) {
                        const borrowed_graph_image image{ texture.image.get(), texture.spec };
                        borrowed.emplace( name + ":0", image );
                        if( name == "shadowtex1" ) {
                            borrowed.emplace( "shadowtex0:0", image );
                        }
                    }
                }
                slot.images = prepare_pack_graph_images( target.device(), graph_, properties_, specs, borrowed,
                              external_upscale_depth_ );
                slot.replay_buffers = {};
                slot.readonly_images.clear();
                slot.mip_images.clear();
                if( !slot.images ) {
                    return false;
                }
                // Integer resources already have native storage-read views.
                std::map<std::string, SDL_GPUTextureUsageFlags> readonly_copies;
                for( const auto &pass : graph_.passes ) {
                    for( const auto &name : pass.mipmapped_inputs ) {
                        const auto base = name.substr( 0, name.find( ':' ) );
                        if( slot.mip_images.count( base ) ) {
                            continue;
                        }
                        const auto &spec = slot.images->specs.at( name );
                        if( spec.type != SDL_GPU_TEXTURETYPE_2D || integer_graph_format( spec.format ) ) {
                            slot.images.reset();
                            return SDL_SetError( "Unsupported Iris mipmap format for %s", name.c_str() );
                        }
                        Uint32 levels = 1;
                        for( Uint32 extent = std::max( spec.width, spec.height ); extent > 1; extent >>= 1 ) {
                            ++levels;
                        }
                        auto texture = create_graph_texture( target.device(), spec,
                                       SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER, levels );
                        if( !texture ) {
                            slot.images.reset();
                            return false;
                        }
                        slot.mip_images.emplace( base, std::move( texture ) );
                    }
                    const bool compute = pass.kind == pass_kind::compute;
                    const auto count = compute ? compute_stages.at( pass.program ).readonly_textures :
                                       stages.at( pass.program ).readonly_textures;
                    for( auto read = pass.reads.end() - count; read != pass.reads.end(); ++read ) {
                        const auto &spec = slot.images->specs.at( *read );
                        if( !integer_graph_format( spec.format ) ) {
                            readonly_copies[*read] |= compute ? SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_READ :
                                                      SDL_GPU_TEXTUREUSAGE_GRAPHICS_STORAGE_READ;
                        }
                    }
                }
                for( const auto &[name, usage] : readonly_copies ) {
                    auto copy = create_graph_texture( target.device(), slot.images->specs.at( name ), usage );
                    if( !copy ) {
                        slot.images.reset();
                        return false;
                    }
                    slot.readonly_images.emplace( name, std::move( copy ) );
                }
                slot.pack_textures = pack_textures_;
                slot.revision = revision_;
                slot.device = device_;
                slot.inputs = inputs;
                slot.extent = extent;
            } else if( !slot.inputs.same_textures( inputs ) ) {
                // Only import names used by this pack. Converted color still
                // receives the current native texture via the blit below.
                bool bound = true;
                inputs.visit( [&]( const std::string &name, const borrowed_graph_image &image ) {
                    if( bound && !( slot.scene_color && name == "colortex0:0" ) &&
                        slot.images->specs.count( name ) ) {
                        bound = slot.images->textures.bind_external( name, image.texture );
                    }
                } );
                if( !bound ) {
                    slot.images.reset();
                    return false;
                }
                slot.inputs = inputs;
            }
            if( slot.scene_color ) {
                SDL_GPUBlitInfo blit{};
                blit.source.texture = target.native_color();
                blit.source.w = blit.destination.w = target.width();
                blit.source.h = blit.destination.h = target.height();
                blit.destination.texture = slot.scene_color.get();
                blit.load_op = SDL_GPU_LOADOP_DONT_CARE;
                blit.filter = SDL_GPU_FILTER_NEAREST;
                SDL_BlitGPUTexture( command, &blit );
            }
            auto &images = *slot.images;
            if( slot.dh_depth_seed ) {
                SDL_GPUDepthStencilTargetInfo seed{};
                seed.texture = slot.dh_depth_seed.get();
                seed.clear_depth = 1.f;
                seed.load_op = SDL_GPU_LOADOP_CLEAR;
                seed.store_op = SDL_GPU_STOREOP_STORE;
                seed.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
                seed.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
                auto *pass = SDL_BeginGPURenderPass( command, nullptr, 0, &seed );
                if( !pass ) {
                    return false;
                }
                SDL_EndGPURenderPass( pass );
            }
            if( exports_depth_history ) {
                for( size_t i = 0; i < depth_history_inputs.size(); ++i ) {
                    if( depth_history_outputs_[i].empty() ) {
                        continue;
                    }
                    const auto name = std::string( depth_history_inputs[i] ) + ":0";
                    auto *depth = valid_depth_history ? previous->depth_history[i] :
                                  i == 0 ? target.depth() : slot.dh_depth_seed.get();
                    if( !images.textures.bind_external( name, depth ) ) {
                        return false;
                    }
                }
            }
            const auto &textures = images.textures.images();
            const auto *history = same_history && previous->images ? previous->images.get() : nullptr;
            const auto history_source = [&]( const std::string &name ) -> SDL_GPUTexture * {
                const auto prior = graph_.history.find( name );
                const bool custom = std::string_view( name ).substr( 0, custom_image_prefix.size() ) ==
                                    custom_image_prefix;
                if( history && ( retain_render_history || custom ) && prior != graph_.history.end() &&
                    history->specs.at( prior->second ) == images.specs.at( name ) ) {
                    return history->textures.images().at( prior->second );
                }
                return nullptr;
            };
            SDL_GPUCopyPass *history_copy = nullptr;
            slot.pending_clears.clear();
            for( const auto &[name, image] : slot.cleared_inputs ) {
                const auto &spec = images.specs.at( name );
                if( auto *prior = history_source( name ) ) {
                    if( !history_copy ) {
                        history_copy = SDL_BeginGPUCopyPass( command );
                        if( !history_copy ) {
                            return false;
                        }
                    }
                    SDL_GPUTextureLocation source{};
                    source.texture = prior;
                    SDL_GPUTextureLocation destination{};
                    destination.texture = image.get();
                    SDL_CopyGPUTextureToTexture( history_copy, &source, &destination, spec.width, spec.height, spec.depth, false );
                } else {
                    slot.pending_clears.push_back( { image.get(), spec } );
                }
            }
            if( history_copy ) {
                SDL_EndGPUCopyPass( history_copy );
            }
            const auto submit_clear = [&]( const SDL_GPUColorTargetInfo *colors, Uint32 count ) {
                auto *pass = SDL_BeginGPURenderPass( command, colors, count, nullptr );
                if( !pass ) {
                    return false;
                }
                SDL_EndGPURenderPass( pass );
                return true;
            };
            if( !submit_clear_batches( slot.pending_clears, submit_clear ) ) {
                return false;
            }
            const auto native_size = [&]( const std::string &name ) {
                const auto &spec = images.specs.at( name );
                return spec.width == target.width() &&
                       spec.height == target.height();
            };
            const auto before_stage = [&]( const graph_pass &pass ) {
                const bool restore = restore_native_opaque && !pass.native_opaque_depth.empty();
                if( restore ) {
                    if( !native_size( pass.native_color ) ) {
                        SDL_SetError( "Iris deferred color cannot accept native opaque geometry" );
                        return graph_hook_result::failed;
                    }
                    if( !restore_native_opaque( textures.at( pass.native_color ),
                                                textures.at( pass.native_opaque_depth ),
                                                images.specs.at( pass.native_color ).format ) ) {
                        return graph_hook_result::failed;
                    }
                }
                if( !record_background || pass.program != "gbuffers_water" ||
                    stages.at( pass.program ).draws.empty() ) {
                    return restore ? graph_hook_result::modified : graph_hook_result::unchanged;
                }
                if( !native_size( pass.native_color ) ) {
                    SDL_SetError( "Iris water input cannot accept native translucency" );
                    return graph_hook_result::failed;
                }
                // The depth prepass reads the same inputs as water, after deferred
                // has produced them. Water then samples the scene with the glass added.
                std::set<std::string> inputs{ pass.native_color, pass.depth_load };
                inputs.insert( pass.reads.begin(), pass.reads.end() );
                inputs.insert( pass.vertex_reads.begin(), pass.vertex_reads.end() );
                for( const auto &load : pass.color_loads ) {
                    inputs.insert( load.second );
                }
                const bool recorded = record_gpu_graph( command, { inputs.begin(), inputs.end() }, { pass },
                                         pass.depth_write, textures, stages, {}, images.specs, {}, {},
                                         slot.readonly_images, target.device(), slot.mip_images ) &&
                       record_background( textures.at( pass.native_color ), textures.at( pass.depth_load ),
                                          textures.at( pass.depth_write ),
                                          images.specs.at( pass.native_color ).format );
                return recorded ? graph_hook_result::modified : graph_hook_result::failed;
            };
            const std::string_view overlay_pass = uses_water() ? "gbuffers_water" :
                    uses_weather() ? "gbuffers_weather" :
                    uses_translucent_entities() ? "gbuffers_entities_translucent" :
                    uses_hand() ? hand_program() :
                    uses_basic() ? "gbuffers_basic" :
                    programs_.count( "gbuffers_entities" ) ? "gbuffers_entities" :
                    programs_.count( "gbuffers_block" ) ? "gbuffers_block" :
                    programs_.count( "gbuffers_terrain" ) ? "gbuffers_terrain" :
                    programs_.count( "gbuffers_terrain_cutout" ) ? "gbuffers_terrain_cutout" : "gbuffers_terrain_solid";
            const auto after_geometry = [&]( const graph_pass &pass ) {
                if( observe_stage && !observe_stage( pass, images ) ) {
                    return graph_hook_result::failed;
                }
                if( !record_overlays || pass.program != overlay_pass ) {
                    return observe_stage ? graph_hook_result::modified : graph_hook_result::unchanged;
                }
                const auto color = std::find_if( pass.writes.begin(), pass.writes.end(), []( const std::string &name ) {
                    return name.compare( 0, 10, "colortex0:" ) == 0;
                } );
                const std::string &color_name = color == pass.writes.end() ? pass.native_color : *color;
                if( !native_size( color_name ) ) {
                    SDL_SetError( "Iris water color cannot accept native overlays" );
                    return graph_hook_result::failed;
                }
                const bool recorded = record_overlays( textures.at( color_name ), textures.at( pass.depth_write ),
                                        images.specs.at( color_name ).format );
                return recorded ? graph_hook_result::modified : graph_hook_result::failed;
            };
            timing.stage( "iris_graph_commands" );
            if( !record_gpu_graph( command, graph_.external, graph_.passes, graph_.output,
                                   textures, stages,
                                   compute_stages, images.specs, after_geometry, before_stage, slot.readonly_images,
                                   target.device(), slot.mip_images, &graph_validation_, &slot.replay_buffers ) ||
                !record_pack_display( command, graph_, images, target ) ) {
                return false;
            }
            if( ( external_upscale || require_temporal_depth ) && supports_external_upscale() ) {
                const auto &spec = images.specs.at( external_upscale_depth_ );
                if( spec.format == fp3d_gpu::scene_target::depth_format() &&
                    spec.width == target.width() && spec.height == target.height() ) {
                    slot.upscale_depth = textures.at( external_upscale_depth_ );
                }
            }
            if( exports_depth_history ) {
                slot.depth_history[0] = textures.at( depth_history_outputs_[0] );
                if( !depth_history_outputs_[1].empty() ) {
                    slot.depth_history[1] = textures.at( depth_history_outputs_[1] );
                }
            }
            slot.external_upscale = external_upscale;
            slot.smoothing = std::move( smoothing );
            slot.uniform_time = time_seconds;
            slot.wetness = wetness;
            slot.plant_wind = plant_wind;
            slot.eye_brightness = eye_brightness;
            return true;
        }

        bool supports_external_upscale() const {
            return !external_upscale_depth_.empty();
        }

        bool needs_depth() const {
            return std::any_of( graph_.external.begin(), graph_.external.end(), []( const std::string &name ) {
                return name == "depthtex0:0" || name == "depthtex1:0" || name == "depthtex2:0";
            } );
        }

        bool uses_water() const {
            return programs_.count( "gbuffers_water" ) != 0;
        }

        bool uses_dh() const {
            return programs_.count( "dh_terrain" ) != 0 && programs_.count( "dh_water" ) != 0;
        }

        bool uses_world_atlas() const {
            return std::find( graph_.external.begin(), graph_.external.end(), "worldAtlas:0" ) !=
                   graph_.external.end();
        }

        const std::array<bool, 2> &uses_pbr_atlases() const {
            return pbr_atlases_;
        }

        const std::string &water_fallback_reason() const {
            return water_fallback_reason_;
        }

        std::string_view shadow_program( bool translucent, fp3d_shaderpacks::iris_shadow_caster caster,
                                         bool solid = false ) const {
            using caster_kind = fp3d_shaderpacks::iris_shadow_caster;
            const char *specialized = "";
            switch( caster ) {
                case caster_kind::water:
                case caster_kind::glass:
                    specialized = "shadow_water";
                    break;
                case caster_kind::terrain:
                    if( !translucent ) {
                        specialized = solid ? "shadow_solid" : "shadow_cutout";
                    }
                    break;
                case caster_kind::block:
                    specialized = translucent ? shadow_translucent_name( "shadow_block" ) : "shadow_block";
                    break;
                case caster_kind::entity:
                    specialized = translucent ? shadow_translucent_name( "shadow_entities" ) : "shadow_entities";
                    break;
                case caster_kind::unclassified:
                    break;
            }
            if( *specialized && programs_.count( specialized ) ) {
                return specialized;
            }
            const char *fallback = translucent ? shadow_translucent_name( "shadow" ) : "shadow";
            return programs_.count( fallback ) ? fallback : "";
        }

        static bool shadow_is_translucent( std::string_view name ) {
            return name == "shadow_water" || name == shadow_translucent_name( "shadow" ) ||
                   name == shadow_translucent_name( "shadow_block" ) || name == shadow_translucent_name( "shadow_entities" );
        }

        bool uses_shadow() const {
            return std::any_of( programs_.begin(), programs_.end(), []( const auto &program ) {
                return fp3d_shaderpacks::is_iris_shadow_program( program.first );
            } );
        }

        unsigned shadow_resolution() const {
            return shadow_resolution_;
        }

        int held_item_id( std::string_view native_id ) const {
            if( !held_items_ ) {
                return 0;
            }
            if( native_id.empty() ) {
                return -1;
            }
            virtual_material item;
            item.native_id = "cdda:" + std::string( native_id );
            return held_items_->resolve( item ).value_or( -1 );
        }

        std::string_view terrain_program( bool solid ) const {
            const char *specialized = solid ? "gbuffers_terrain_solid" : "gbuffers_terrain_cutout";
            if( programs_.count( specialized ) ) {
                return specialized;
            }
            return programs_.count( "gbuffers_terrain" ) ? "gbuffers_terrain" : "";
        }

        std::string_view model_program( fp3d_shaderpacks::iris_shadow_caster caster ) const {
            using kind = fp3d_shaderpacks::iris_shadow_caster;
            const char *name = caster == kind::block ? "gbuffers_block" :
                               caster == kind::entity ? "gbuffers_entities" : "";
            return programs_.count( name ) ? name : "";
        }

        const shader_layout *fragment_layout( std::string_view name ) const {
            const auto program = programs_.find( std::string( name ) );
            return program == programs_.end() ? nullptr : &program->second.fragment;
        }

        bool uses_basic() const {
            return programs_.count( "gbuffers_basic" ) != 0;
        }

        bool uses_translucent_entities() const {
            return programs_.count( "gbuffers_entities_translucent" ) != 0;
        }

        bool uses_weather() const {
            return programs_.count( "gbuffers_weather" ) != 0;
        }

        std::string_view hand_program() const {
            return programs_.count( "gbuffers_hand" ) ? "gbuffers_hand" :
                   programs_.count( "gbuffers_hand_water" ) ? "gbuffers_hand_water" : "";
        }

        bool uses_hand() const {
            return !hand_program().empty();
        }

        bool uses_opaque_geometry() const {
            using kind = fp3d_shaderpacks::iris_shadow_caster;
            return uses_basic() || !terrain_program( true ).empty() || !terrain_program( false ).empty() ||
                   !model_program( kind::block ).empty() || !model_program( kind::entity ).empty();
        }

        bool uses_mesh_tangents() const {
            return std::any_of( programs_.begin(), programs_.end(), []( const auto &entry ) {
                return has_mesh_tangent( entry.second.vertex );
            } );
        }

        const pack_properties &properties() const {
            return properties_;
        }

        const std::map<std::string, std::string> &history_attachments() const {
            return graph_.history;
        }

    private:
        static bool has_mesh_tangent( const shader_layout &layout ) {
            return std::find( layout.input_locations.begin(), layout.input_locations.end(),
                              fp3d_gpu::iris_tangent_location ) != layout.input_locations.end();
        }

        bool build_graph( SDL_GPUDevice *device, const fp3d_shaderpacks::iris_compile_state &compiled ) {
            using stage = fp3d_shaderpacks::iris_compiled_stage;
            constexpr unsigned graphics_slot = 27;
            std::map<std::pair<int, unsigned>, std::array<const stage *, 2>> pairs;
            storage_requirements_.clear();
            depth_history_outputs_ = {};
            for( const auto &shader : compiled.stages ) {
                if( shader.program == "gbuffers_water" && !water_fallback_reason_.empty() ) {
                    continue;
                }
                const bool compute = shader.stage == "comp";
                const bool replay = compute && shader.layout.compute && shader.layout.compute->shadow_replay_buffers;
                for( const auto &buffer : shader.layout.storage_buffers ) {
                    if( !compiled.properties.storage_buffers.count( buffer.index ) ) {
                        return SDL_SetError( "Iris stage %s has no bufferObject.%u declaration",
                                             shader.program.c_str(), buffer.index );
                    }
                    auto &requirement = storage_requirements_[buffer.index];
                    requirement.minimum_size = std::max( requirement.minimum_size, buffer.minimum_size );
                    requirement.usage |= compute ? ( buffer.readonly ? SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ :
                                                       SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE ) :
                                         SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ;
                }
                std::string_view name = shader.program;
                unsigned slot = compute ? 0 : graphics_slot;
                if( compute && !replay && name.size() > 2 && name[name.size() - 2] == '_' &&
                    name.back() >= 'a' && name.back() <= 'z' ) {
                    slot = name.back() - 'a' + 1;
                    name.remove_suffix( 2 );
                }
                const auto order = pass_order( name );
                const bool setup = order && *order < 0;
                if( !order || ( replay ? !fp3d_shaderpacks::is_iris_shadow_program( name ) :
                                compute ? !shader.layout.compute || ( setup ? slot != 0 : *order < 6 ) ||
                                ( *order >= 205 && *order <= 211 ) ||
                                ( *order >= 312 && *order <= 314 ) :
                                setup || ( shader.stage != "vert" && shader.stage != "frag" ) ) ) {
                    return SDL_SetError( "Iris pack requires unsupported stage %s", shader.program.c_str() );
                }
                auto *&entry = pairs[{ *order, slot }][shader.stage == "frag"];
                if( entry ) {
                    return SDL_SetError( "Duplicate Iris stage for %s", shader.program.c_str() );
                }
                entry = &shader;
            }
            std::map<std::string, std::string> samplers{
                { "depthtex0", "depthtex0" }, { "gdepthtex", "depthtex0" },
                { "depthtex1", "depthtex1" }, { "depthtex2", "depthtex2" },
                { "shadowtex0", "shadowtex0" }, { "shadowtex1", "shadowtex1" },
                { "tex", "worldAtlas" }, { "gtexture", "worldAtlas" },
                { "cata_iris_legacy_texture", "worldAtlas" },
                { "noisetex", "noisetex" },
                { "normals", pbr_atlas_names[0] }, { "specular", pbr_atlas_names[1] }
            };
            if( compiled.dh_variant ) {
                samplers.emplace( "dhDepthTex", "dhDepthTex0" );
                samplers.emplace( "dhDepthTex0", "dhDepthTex0" );
                samplers.emplace( "dhDepthTex1", "dhDepthTex1" );
                samplers.emplace( "cata_iris_dh_atlas", "worldAtlas" );
                samplers.emplace( "cata_iris_dh_near_depth", "depthtex0" );
                samplers.emplace( "cata_iris_previous_dh_depth", depth_history_inputs[1] );
            }
            samplers.emplace( "cata_iris_previous_scene_depth", depth_history_inputs[0] );
            for( size_t slot = 0; slot < color_buffer_aliases.size(); ++slot ) {
                samplers.emplace( color_buffer_aliases[slot], "colortex" + std::to_string( slot ) );
            }
            for( int i = 0; i < 32; ++i ) {
                const std::string name = "colortex" + std::to_string( i );
                samplers.emplace( name, name );
                const std::string shadow = "shadowcolor" + std::to_string( i );
                samplers.emplace( shadow, shadow );
            }
            std::vector<pack_fullscreen_program> descriptors;
            std::map<std::string, graphics_pass_artifacts> artifacts;
            std::map<std::string, loaded_compute_program> compute_programs;
            auto compute_samplers = std::make_unique<program_samplers>( device );
            std::set<std::string> storage_outputs;
            std::set<std::string> persistent_storage;
            std::map<std::string, std::string> custom_samplers;
            std::vector<pack_fullscreen_program> translucent_shadows;
            std::map<std::string, std::string> declarations;
            std::map<std::string, bool> clear_flags;
            for( const auto &[name, image] : compiled.properties.custom_images ) {
                const std::string resource = std::string( custom_image_prefix ) + name;
                auto format = image.format;
                std::transform( format.begin(), format.end(), format.begin(), []( unsigned char c ) {
                    return std::toupper( c );
                } );
                declarations.emplace( resource, std::move( format ) );
                if( !image.clear ) {
                    persistent_storage.insert( resource );
                }
                if( !image.sampler.empty() && !custom_samplers.emplace( image.sampler, name ).second ) {
                    return SDL_SetError( "Duplicate Iris custom image sampler: %s", image.sampler.c_str() );
                }
            }
            clear_colors_.clear();
            clear_imports_.clear();
            // Pack-wide directives use Iris declaration order. The final display
            // program belongs to the single-program group, before deferred and
            // composite, even though its GPU pass executes last.
            std::vector<std::pair<int, const shader_layout *>> attachment_directives;
            for( const auto &[order, pair] : pairs ) {
                if( const auto *fragment = pair[1] ) {
                    const auto phase = order.first;
                    const int group = phase >= 6 && phase < 205 ? 0 :
                                      phase >= 212 && phase < 312 ? 2 :
                                      phase >= 315 && phase < 415 ? 3 : 1;
                    attachment_directives.emplace_back( group, &fragment->layout );
                }
            }
            std::stable_sort( attachment_directives.begin(), attachment_directives.end(),
            []( const auto &lhs, const auto &rhs ) { return lhs.first < rhs.first; } );
            for( const auto &[group, layout] : attachment_directives ) {
                for( const auto &[name, value] : layout->buffer_clears ) {
                    clear_flags.insert_or_assign( name, value );
                }
                for( const auto &[name, value] : layout->buffer_clear_colors ) {
                    clear_colors_.insert_or_assign( name, value );
                }
                for( const auto &[name, value] : layout->buffer_formats ) {
                    declarations.insert_or_assign( name, value );
                }
            }
            bool depth = false, opaque_depth = false, pre_hand_depth = false, atlas = false;
            bool weather_texture = false;
            std::set<std::string> pack_images;
            std::optional<unsigned> shadow_resolution;
            std::optional<float> wetness_half_life;
            std::optional<float> dryness_half_life;
            std::optional<float> eye_brightness_half_life;
            const auto merge_half_life = []( std::optional<float> &destination, std::optional<float> value ) {
                if( !value ) {
                    return true;
                }
                if( destination && destination != value ) {
                    return false;
                }
                destination = value;
                return true;
            };
            for( const auto &shader : compiled.stages ) {
                if( shader.program == "gbuffers_water" && !water_fallback_reason_.empty() ) {
                    continue;
                }
                if( !merge_half_life( wetness_half_life, shader.layout.wetness_half_life ) ||
                    !merge_half_life( dryness_half_life, shader.layout.dryness_half_life ) ||
                    !merge_half_life( eye_brightness_half_life, shader.layout.eye_brightness_half_life ) ) {
                    return SDL_SetError( "Conflicting Iris uniform half-life" );
                }
                if( shader.layout.shadow_resolution ) {
                    if( shadow_resolution && shadow_resolution != shader.layout.shadow_resolution ) {
                        return SDL_SetError( "Conflicting Iris shadow map resolutions" );
                    }
                    shadow_resolution = shader.layout.shadow_resolution;
                }
            }
            shadow_resolution_ = shadow_resolution.value_or( 1024 );
            wetness_half_life_ = wetness_half_life.value_or( 600.f );
            dryness_half_life_ = dryness_half_life.value_or( 200.f );
            eye_brightness_half_life_ = eye_brightness_half_life.value_or( 10.f );
            const auto storage_attachment = [&]( const std::string &name, std::string format,
                                                 unsigned dimensions, const std::string &program ) -> std::string {
                const auto custom = compiled.properties.custom_images.find( name );
                const bool builtin = custom == compiled.properties.custom_images.end();
                const auto output = builtin ? compute_color_attachment( name ) : std::string( custom_image_prefix ) + name;
                if( output.empty() ) {
                    SDL_SetError( "Unsupported Iris compute image %s in %s", name.c_str(), program.c_str() );
                    return {};
                }
                if( ( builtin && dimensions != 2 ) ||
                    ( !builtin && ( custom->second.dimensions != dimensions || custom->second.format != format ) ) ) {
                    SDL_SetError( "Iris storage layout disagrees with declaration for %s in %s",
                                  name.c_str(), program.c_str() );
                    return {};
                }
                std::transform( format.begin(), format.end(), format.begin(), []( unsigned char c ) {
                    return std::toupper( c );
                } );
                const auto [existing, inserted] = declarations.emplace( output, format );
                if( !inserted && existing->second != format ) {
                    SDL_SetError( "Conflicting Iris format for %s", output.c_str() );
                    return {};
                }
                storage_outputs.insert( output );
                return output;
            };
            const auto bind_textures = [&]( const std::string &name, const shader_layout &layout,
            std::map<std::string, std::string> &stage_samplers, std::map<std::string, texture_sampling> &sampling ) {
                const auto bindings = compiled.texture_bindings.find( name );
                for( const auto &sampler : layout.samplers ) {
                    if( sampler.name == "cata_iris_coverage_atlas" ) {
                        stage_samplers.emplace( sampler.name, name == "gbuffers_weather" ? "nativeWeather" : "worldAtlas" );
                        // Read the exact source alpha, even when diffuse color uses mipmaps.
                        sampling[sampler.name] = {};
                        continue;
                    }
                    if( sampler.name == "cata_iris_filtered_atlas" ) {
                        stage_samplers.emplace( sampler.name, "worldAtlas" );
                        sampling[sampler.name].linear = true;
                        sampling[sampler.name].mipmapped = true;
                        continue;
                    }
                    if( !sampler.image_format.empty() ) {
                        const unsigned dimensions = sampler.type.find( "3D" ) != std::string::npos ? 3 : 2;
                        auto resource = storage_attachment( sampler.name, sampler.image_format, dimensions, name );
                        if( resource.empty() ) {
                            return false;
                        }
                        stage_samplers.insert_or_assign( sampler.name, std::move( resource ) );
                        continue;
                    }
                    if( const auto custom = custom_samplers.find( sampler.name ); custom != custom_samplers.end() ) {
                        const auto &description = compiled.properties.custom_images.at( custom->second );
                        const bool unsigned_integer = description.format == "r8ui" || description.format == "r32ui";
                        const bool signed_integer = description.format == "r8i" || description.format == "r32i";
                        const bool integer = unsigned_integer || signed_integer;
                        const std::string type = std::string( unsigned_integer ? "u" : signed_integer ? "i" : "" ) +
                                                 ( description.dimensions == 3 ? "sampler3D" : "sampler2D" );
                        if( description.dimensions < 2 || sampler.type != type || sampler.readonly_texture != integer ) {
                            return SDL_SetError( "Unsupported Iris custom image sampler %s (%s) in %s",
                                                 sampler.name.c_str(), sampler.type.c_str(), name.c_str() );
                        }
                        const std::string resource = std::string( custom_image_prefix ) + custom->second;
                        if( stage_samplers.count( sampler.name ) ||
                            ( bindings != compiled.texture_bindings.end() && bindings->second.count( sampler.name ) ) ) {
                            return SDL_SetError( "Conflicting Iris custom image sampler %s in %s",
                                                 sampler.name.c_str(), name.c_str() );
                        }
                        stage_samplers.emplace( sampler.name, resource );
                        if( !integer ) {
                            sampling[sampler.name] = { true, false };
                        }
                        storage_outputs.insert( resource );
                        continue;
                    }
                    if( bindings != compiled.texture_bindings.end() ) {
                        const auto binding = bindings->second.find( sampler.name );
                        if( binding != bindings->second.end() ) {
                            stage_samplers[sampler.name] = binding->second;
                        }
                    }
                    const auto image = stage_samplers.find( sampler.name );
                    const auto asset = image == stage_samplers.end() ? compiled.textures.end() :
                                       compiled.textures.find( image->second );
                    if( asset != compiled.textures.end() ) {
                        const bool type_matches = sampler.type == ( asset->second.volume ? "sampler3D" : "sampler2D" );
                        if( !type_matches ) {
                            return SDL_SetError( "Iris texture type does not match %s in %s",
                                                 sampler.name.c_str(), name.c_str() );
                        }
                        pack_images.insert( asset->first );
                        sampling[sampler.name] = asset->second.sampling;
                    } else if( sampler.type == "sampler3D" || sampler.name == "noisetex" ) {
                        return SDL_SetError( "Missing Iris texture %s in %s",
                                             sampler.name.c_str(), name.c_str() );
                    } else if( sampler.type == "sampler2D" && image != stage_samplers.end() &&
                               image->second == "worldAtlas" ) {
                        // The native atlas contains unrelated 64px slots. Ground,
                        // roof and field UVs reach within half a texel of a slot
                        // edge; a mip-level filter can then sample its neighbour.
                        // Use the same point sampler as the native renderer.
                        // Leave pack-owned images and colour targets alone.
                        sampling[sampler.name].linear = false;
                        sampling[sampler.name].linear_minification = false;
                        sampling[sampler.name].mipmapped = false;
                    } else if( sampler.type == "sampler2D" && image != stage_samplers.end() &&
                               image->second.compare( 0, 8, "colortex" ) == 0 ) {
                        // Iris samples normalized and floating color targets
                        // linearly. Integer and depth keep their own binding rules.
                        sampling[sampler.name].linear = true;
                    }
                }
                return true;
            };
            for( const auto &[order, pair] : pairs ) {
                if( order.first >= 6 && !translucent_shadows.empty() ) {
                    std::move( translucent_shadows.begin(), translucent_shadows.end(),
                               std::back_inserter( descriptors ) );
                    translucent_shadows.clear();
                }
                if( order.second != graphics_slot ) {
                    const auto &shader = *pair[0];
                    const bool replay = shader.layout.compute->shadow_replay_buffers.has_value();
                    if( replay && !pairs.count( { order.first, graphics_slot } ) ) {
                        return SDL_SetError( "Missing Iris shadow graphics pair for %s", shader.program.c_str() );
                    }
                    pack_fullscreen_program pass{ shader.program + ( replay ? ".replay" : ".csh" ), {}, {} };
                    pass.kind = pass_kind::compute;
                    pass.writes_storage_buffers = std::any_of( shader.layout.storage_buffers.begin(),
                    shader.layout.storage_buffers.end(), []( const auto &buffer ) { return !buffer.readonly; } );
                    auto stage_samplers = samplers;
                    std::map<std::string, texture_sampling> sampling;
                    if( !bind_textures( shader.program, shader.layout, stage_samplers, sampling ) ) {
                        return false;
                    }
                    auto inputs = resolve_sampler_inputs( shader.layout, stage_samplers );
                    if( !inputs.error.empty() ) {
                        return SDL_SetError( "Iris compute %s: %s", shader.program.c_str(), inputs.error.c_str() );
                    }
                    pass.samplers = std::move( inputs.images );
                    atlas |= std::find( pass.samplers.begin(), pass.samplers.end(), "worldAtlas" ) != pass.samplers.end();
                    depth |= std::find( pass.samplers.begin(), pass.samplers.end(), "depthtex0" ) != pass.samplers.end();
                    opaque_depth |= std::find( pass.samplers.begin(), pass.samplers.end(), "depthtex1" ) != pass.samplers.end();
                    pre_hand_depth |= std::find( pass.samplers.begin(), pass.samplers.end(), "depthtex2" ) != pass.samplers.end();
                    for( const auto &image : shader.layout.compute->write_images ) {
                        auto output = storage_attachment( image.name, image.format, image.dimensions, shader.program );
                        if( output.empty() ) {
                            return false;
                        }
                        pass.storage_outputs.push_back( { std::move( output ), image.read_write } );
                    }
                    const auto artifact = load_compiled_shader( shader.bytecode, shader.cache_key );
                    if( !artifact.error.empty() ) {
                        return SDL_SetError( "Iris compute %s: %s", shader.program.c_str(), artifact.error.c_str() );
                    }
                    auto pipeline = create_compute_pipeline( device, { artifact.layout, artifact.bytecode } );
                    std::vector<SDL_GPUSampler *> bound;
                    if( !pipeline || !compute_samplers->bind( artifact.layout, bound, sampling ) ) {
                        return false;
                    }
                    loaded_compute_program program{ artifact.layout, std::move( pipeline ), std::move( bound ),
                                                    replay ? shader.program : std::string{}, order.first < 0 };
                    compute_programs.emplace( pass.name, program );
                    if( replay ) {
                        const auto late = shadow_translucent_name( shader.program );
                        if( *late ) {
                            auto late_pass = pass;
                            late_pass.name = std::string( late ) + ".replay";
                            program.shadow_program = late;
                            compute_programs.emplace( late_pass.name, std::move( program ) );
                            translucent_shadows.push_back( std::move( late_pass ) );
                        }
                    }
                    descriptors.push_back( std::move( pass ) );
                    continue;
                }
                const auto *vertex = pair[0];
                const auto *fragment = pair[1];
                if( !vertex || !fragment || vertex->program != fragment->program ) {
                    return SDL_SetError( "Incomplete Iris stage pair at pass %d", order.first );
                }
                pack_fullscreen_program pass{ fragment->program, {}, {} };
                const bool water = pass.name == "gbuffers_water";
                const bool dh_water = pass.name == "dh_water";
                const bool dh_terrain = pass.name == "dh_terrain";
                const bool weather = pass.name == "gbuffers_weather";
                const bool translucent_entity = pass.name == "gbuffers_entities_translucent";
                const bool hand = fp3d_shaderpacks::is_iris_hand_program( pass.name );
                const bool solid_hand = pass.name == "gbuffers_hand";
                const bool opaque = fp3d_shaderpacks::is_iris_terrain_program( pass.name ) ||
                                    fp3d_shaderpacks::is_iris_model_program( pass.name );
                auto stage_samplers = samplers;
                const bool shadow = fp3d_shaderpacks::is_iris_shadow_program( pass.name ) || pass.name == "dh_shadow";
                if( water || opaque || shadow || weather || hand || dh_terrain || dh_water || translucent_entity ) {
                    pass.kind = pass_kind::geometry;
                    pass.depth_buffer = shadow ? ( pass.name == "shadow_water" ? "shadowtex0" : "shadowtex1" ) :
                                        dh_terrain || dh_water ? "dhDepthTex0" : "depthtex0";
                    pass.needs_native_color = !shadow;
                    if( dh_terrain ) {
                        pass.depth_snapshot = "dhDepthTex1";
                    }
                    if( shadow ) {
                        pass.bank = color_buffer_bank::shadow;
                        if( pass.name != "shadow_water" ) {
                            pass.depth_snapshot = "shadowtex0";
                        }
                    }
                    if( opaque || solid_hand ) {
                        pass.depth_snapshot = "depthtex1";
                    }
                    if( hand && ( solid_hand || !artifacts.count( "gbuffers_hand" ) ) ) {
                        pass.depth_snapshot_before = "depthtex2";
                    }
                    if( weather ) {
                        for( const auto *alias : { "tex", "gtexture", "cata_iris_legacy_texture" } ) {
                            stage_samplers.insert_or_assign( alias, "nativeWeather" );
                        }
                    }
                    depth |= !shadow;
                }
                std::map<std::string, texture_sampling> sampling;
                if( !bind_textures( pass.name, vertex->layout, stage_samplers, sampling ) ||
                    !bind_textures( pass.name, fragment->layout, stage_samplers, sampling ) ) {
                    return false;
                }
                const auto error = bind_compiled_program( pass, vertex->layout, fragment->layout, stage_samplers );
                if( !error.empty() ) {
                    return SDL_SetError( "%s", error.c_str() );
                }
                if( pass.kind == pass_kind::fullscreen && !fragment->layout.buffer_mipmaps.empty() ) {
                    for( const auto *layout : { &vertex->layout, &fragment->layout } ) {
                        for( const auto &sampler : layout->samplers ) {
                            const auto image = stage_samplers.find( sampler.name );
                            if( !sampler.readonly_texture && image != stage_samplers.end() &&
                                fragment->layout.buffer_mipmaps.count( image->second ) ) {
                                pass.mipmapped_samplers.insert( image->second );
                            }
                        }
                    }
                }
                for( const auto *inputs : { &pass.vertex_samplers, &pass.samplers } ) {
                    depth |= std::find( inputs->begin(), inputs->end(), "depthtex0" ) != inputs->end();
                    opaque_depth |= std::find( inputs->begin(), inputs->end(), "depthtex1" ) != inputs->end();
                    pre_hand_depth |= std::find( inputs->begin(), inputs->end(), "depthtex2" ) != inputs->end();
                    atlas |= std::find( inputs->begin(), inputs->end(), "worldAtlas" ) != inputs->end();
                    weather_texture |= std::find( inputs->begin(), inputs->end(), "nativeWeather" ) != inputs->end();
                }
                if( pass.name.compare( 0, 10, "shadowcomp" ) == 0 ) {
                    pass.bank = color_buffer_bank::shadow;
                }
                graphics_pass_artifacts pair_artifacts{
                    { vertex->bytecode, vertex->cache_key }, { fragment->bytecode, fragment->cache_key },
                    water || opaque || shadow || weather || hand || dh_terrain || dh_water || translucent_entity ?
                    fp3d_gpu::native_mesh_vertex_input( opaque || translucent_entity, has_mesh_tangent( vertex->layout ) ) :
                    SDL_GPUVertexInputState{}, std::move( stage_samplers ), sampling
                };
                if( weather || water || dh_water || translucent_entity || ( hand && !solid_hand ) ) {
                    pair_artifacts.write_depth = !weather && !translucent_entity;
                    pair_artifacts.blend_modes[""] = { "SRC_ALPHA", "ONE_MINUS_SRC_ALPHA", "ONE", "ONE_MINUS_SRC_ALPHA" };
                }
                if( weather || hand || water || dh_water || translucent_entity ) {
                    const auto prefix = pass.name + ".";
                    for( const auto &[name, mode] : compiled.properties.blend_modes ) {
                        if( name == pass.name ) {
                            pair_artifacts.blend_modes[""] = mode;
                        } else if( name.compare( 0, prefix.size(), prefix ) == 0 ) {
                            pair_artifacts.blend_modes[name.substr( prefix.size() )] = mode;
                        }
                    }
                }
                descriptors.push_back( pass );
                artifacts.emplace( pass.name, pair_artifacts );
                const auto late = shadow_translucent_name( pass.name );
                if( *late ) {
                    pass.name = late;
                    pass.depth_buffer = "shadowtex0";
                    pass.depth_snapshot.clear();
                    artifacts.emplace( pass.name, pair_artifacts );
                    translucent_shadows.push_back( std::move( pass ) );
                }
            }
            properties_ = compiled.properties;
            storage_initializers_ = compiled.storage_initializers;
            std::vector<std::string> external{ "colortex0" };
            const auto requests_depth_history = [&]( size_t index ) {
                return std::any_of( descriptors.begin(), descriptors.end(),
                [&]( const pack_fullscreen_program &pass ) {
                    return std::find( pass.samplers.begin(), pass.samplers.end(), depth_history_inputs[index] ) !=
                           pass.samplers.end();
                } );
            };
            const bool needs_depth_history = requests_depth_history( 0 );
            const bool needs_dh_history = compiled.dh_variant && requests_depth_history( 1 );
            if( compiled.dh_variant ) {
                external.emplace_back( "dhDepthTex0" );
                external.emplace_back( "dhDepthTex1" );
            }
            if( needs_depth_history ) {
                external.emplace_back( depth_history_inputs[0] );
            }
            if( needs_dh_history ) {
                external.emplace_back( depth_history_inputs[1] );
            }
            if( depth ) {
                external.emplace_back( "depthtex0" );
            }
            if( opaque_depth ) {
                external.emplace_back( "depthtex1" );
            }
            if( pre_hand_depth ) {
                external.emplace_back( "depthtex2" );
            }
            if( atlas ) {
                external.emplace_back( "worldAtlas" );
            }
            if( weather_texture ) {
                external.emplace_back( "nativeWeather" );
            }
            for( size_t i = 0; i < pbr_atlas_names.size(); ++i ) {
                const auto *name = pbr_atlas_names[i];
                pbr_atlases_[i] = std::any_of( descriptors.begin(), descriptors.end(),
                [name]( const pack_fullscreen_program &pass ) {
                    return std::find( pass.samplers.begin(), pass.samplers.end(), name ) != pass.samplers.end() ||
                           std::find( pass.vertex_samplers.begin(), pass.vertex_samplers.end(), name ) !=
                           pass.vertex_samplers.end();
                } );
                if( pbr_atlases_[i] ) {
                    external.emplace_back( name );
                }
            }
            // A shadow shader can sample the earlier depth version, including
            // the first opaque shader before any casters have been drawn.
            bool seed_shadow = false, shadow_has_geometry = false;
            std::set<std::string> shadow_depths;
            for( const auto &pass : descriptors ) {
                for( const auto *inputs : { &pass.samplers, &pass.vertex_samplers } ) {
                    for( const auto &input : *inputs ) {
                        if( ( input == "shadowtex0" || input == "shadowtex1" ) &&
                            shadow_depths.count( input ) == 0 ) {
                            seed_shadow = true;
                        }
                    }
                }
                if( pass.depth_buffer == "shadowtex0" || pass.depth_buffer == "shadowtex1" ) {
                    shadow_has_geometry = true;
                    shadow_depths.insert( pass.depth_buffer );
                    if( !pass.depth_snapshot.empty() ) {
                        shadow_depths.insert( pass.depth_snapshot );
                    }
                }
            }
            seed_shadow &= shadow_has_geometry;
            if( seed_shadow ) {
                external.emplace_back( "shadowtex0" );
                external.emplace_back( "shadowtex1" );
            }
            external.insert( external.end(), pack_images.begin(), pack_images.end() );
            std::set<std::string> clearable;
            std::set<std::string> persistent;
            // A declared color attachment defaults to a cleared buffer, even
            // when a native fallback replaced the geometry that writes it.
            for( const auto &[name, format] : declarations ) {
                if( !clear_flags.count( name ) ) {
                    clearable.insert( name );
                }
            }
            for( const auto &[name, enabled] : clear_flags ) {
                if( enabled ) {
                    clearable.insert( name );
                } else {
                    clear_colors_.erase( name );
                    if( name != "colortex0" ) {
                        persistent.insert( name );
                    }
                }
            }
            for( const auto &[name, color] : clear_colors_ ) {
                clearable.insert( name );
            }
            clearable.insert( storage_outputs.begin(), storage_outputs.end() );
            const auto deferred_color = std::find_if( descriptors.rbegin(), descriptors.rend(),
            []( const pack_fullscreen_program &pass ) {
                if( pass.kind != pass_kind::fullscreen || pass.name.compare( 0, 8, "deferred" ) != 0 ) {
                    return false;
                }
                const auto targets = read_render_targets( pass.preprocessed_fragment, target_source::preprocessed );
                return std::find( targets.slots.begin(), targets.slots.end(), 0 ) != targets.slots.end();
            } );
            if( depth && deferred_color != descriptors.rend() ) {
                // Replace only native pixels after the pack's opaque lighting.
                // The next stage must see the restored scene, including water refraction.
                const auto next_draw = std::find_if( deferred_color.base(), descriptors.end(),
                []( const pack_fullscreen_program &pass ) { return pass.kind != pass_kind::compute; } );
                if( next_draw != descriptors.end() ) {
                    next_draw->restore_native_opaque = true;
                }
            }
            graph_ = build_pack_fullscreen_graph( external, descriptors, "display",
                                                  properties_.buffer_flips, {}, properties_.viewports, clearable,
                                                  persistent, persistent_storage );
            if( !graph_.error.empty() ) {
                return SDL_SetError( "%s", graph_.error.c_str() );
            }
            if( needs_depth_history ) {
                const std::array<std::string_view, 2> prefixes{ "depthtex0:", "dhDepthTex0:" };
                for( size_t i = 0; i < ( needs_dh_history ? prefixes.size() : 1 ); ++i ) {
                    const auto last = std::find_if( graph_.passes.rbegin(), graph_.passes.rend(),
                    [&]( const graph_pass &pass ) {
                        return pass.depth_write.compare( 0, prefixes[i].size(), prefixes[i] ) == 0;
                    } );
                    if( last == graph_.passes.rend() ) {
                        const auto seed = std::string( prefixes[i] ) + "0";
                        if( std::find( graph_.external.begin(), graph_.external.end(), seed ) == graph_.external.end() ) {
                            return SDL_SetError( "Iris depth history has no %s source", seed.c_str() );
                        }
                        depth_history_outputs_[i] = seed;
                    } else {
                        depth_history_outputs_[i] = last->depth_write;
                    }
                    // Keep sampled depth versions resident until the next Iris frame.
                    graph_.history.emplace( std::string( depth_history_inputs[i] ) + ":0",
                                            depth_history_outputs_[i] );
                }
            }
            formats_.clear();
            rgb_attachments_.clear();
            constexpr auto rgba8 = fp3d_gpu::scene_target::color_format();
            const auto imported = declarations.find( "colortex0" );
            const auto scene_format = imported == declarations.end() ? rgba8 : color_format( imported->second );
            // RGB emulation needs a write mask. Native scene blending writes
            // RGBA and cannot borrow these emulated RGB attachments.
            if( imported != declarations.end() && rgb_emulated( imported->second ) ) {
                return SDL_SetError( "Emulated Iris RGB format is unsupported for colortex0" );
            }
            if( scene_format == SDL_GPU_TEXTUREFORMAT_INVALID || integer_graph_format( scene_format ) ||
                !SDL_GPUTextureSupportsFormat( device, scene_format, SDL_GPU_TEXTURETYPE_2D,
                                               SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER ) ) {
                return SDL_SetError( "Unsupported Iris colortex0 format" );
            }
            formats_.emplace( "colortex0", scene_format );
            for( const auto &version : graph_.external ) {
                const auto name = version.substr( 0, version.find( ':' ) );
                if( ( !clearable.count( name ) && !graph_.history.count( version ) ) ||
                    std::find( external.begin(), external.end(), name ) != external.end() ) {
                    continue;
                }
                const auto declaration = declarations.find( name );
                const auto format = declaration == declarations.end() ? rgba8 : color_format( declaration->second );
                if( format == SDL_GPU_TEXTUREFORMAT_INVALID ||
                    !SDL_GPUTextureSupportsFormat( device, format, image_type( name ),
                                                   SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | graph_image_read_usage( format ) ) ) {
                    return SDL_SetError( "Unsupported Iris clear input format: %s", name.c_str() );
                }
                if( declaration != declarations.end() && rgb_emulated( declaration->second ) ) {
                    rgb_attachments_.insert( name );
                }
                formats_.emplace( name, format );
                clear_imports_.insert( version );
            }
            std::map<std::string, graph_image_spec> specs;
            for( const auto &pass : graph_.passes ) {
                if( !pass.depth_write.empty() ) {
                    const auto base = pass.depth_write.substr( 0, pass.depth_write.find( ':' ) );
                    constexpr auto depth_format = fp3d_gpu::scene_target::depth_format();
                    formats_.emplace( base, depth_format );
                    specs.emplace( pass.depth_write, graph_image_spec{ depth_format, 1, 1 } );
                }
                for( const auto &name : pass.writes ) {
                    const auto base = name.substr( 0, name.find( ':' ) );
                    const auto declaration = declarations.find( base );
                    const auto format = declaration == declarations.end() ? rgba8 : color_format( declaration->second );
                    if( format == SDL_GPU_TEXTUREFORMAT_INVALID ) {
                        return SDL_SetError( "Unsupported Iris color format %s for %s",
                                             declaration->second.c_str(), base.c_str() );
                    }
                    const auto usage = graph_texture_usage( pass, name, format );
                    if( !SDL_GPUTextureSupportsFormat( device, format, image_type( base ), usage ) ) {
                        if( pass.read_write_images.count( name ) ) {
                            return SDL_SetError( "GPU does not support simultaneous read/write for Iris image %s in %s",
                                                 name.c_str(), pass.program.c_str() );
                        }
                        return SDL_SetError( "GPU does not support Iris color attachment %s in %s",
                                             name.c_str(), pass.program.c_str() );
                    }
                    formats_.emplace( base, format );
                    const bool opaque_alpha = declaration != declarations.end() && rgb_emulated( declaration->second );
                    if( opaque_alpha ) {
                        rgb_attachments_.insert( base );
                    }
                    specs.emplace( name, graph_image_spec{ format, 1, 1, 1, SDL_GPU_TEXTURETYPE_2D, opaque_alpha } );
                }
            }
            graphics_program_set programs;
            if( !load_graphics_programs( device, graph_, artifacts, specs, programs ) ) {
                return false;
            }
            if( !pack_images.empty() || seed_shadow || weather_texture || pbr_atlases_[0] || pbr_atlases_[1] ) {
                auto textures = std::make_shared<gpu_texture_set>();
                for( size_t i = 0; i < pbr_atlases_.size(); ++i ) {
                    if( pbr_atlases_[i] ) {
                        fp3d_shaderpacks::iris_sampled_texture data;
                        data.width = data.height = 1;
                        data.bytes = i == 0 ? std::vector<std::uint8_t>{ 127, 127, 255, 255 } :
                                     std::vector<std::uint8_t>( 4, 0 );
                        auto image = upload_texture( device, data );
                        if( !image.image ) {
                            return false;
                        }
                        textures->emplace( pbr_atlas_names[i], std::move( image ) );
                    }
                }
                if( weather_texture ) {
                    // CDDA rain and snow are untextured quads. Supply their
                    // RGB identity and opaque coverage to the pack sampler.
                    fp3d_shaderpacks::iris_sampled_texture data;
                    data.width = 2;
                    data.height = 1;
                    data.bytes = { 160, 200, 255, 255, 255, 255, 255, 255 };
                    auto image = upload_texture( device, data );
                    if( !image.image ) {
                        return false;
                    }
                    textures->emplace( "nativeWeather", std::move( image ) );
                }
                if( seed_shadow ) {
                    auto empty = make_empty_shadow_depth( device, shadow_resolution_ );
                    if( !empty.image ) {
                        return false;
                    }
                    textures->emplace( "shadowtex1", std::move( empty ) );
                }
                for( const auto &image : pack_images ) {
                    auto uploaded = upload_texture( device, compiled.textures.at( image ) );
                    if( !uploaded.image ) {
                        return false;
                    }
                    textures->emplace( image, std::move( uploaded ) );
                }
                pack_textures_ = std::move( textures );
            }
            programs_ = std::move( programs );
            compute_programs_ = std::move( compute_programs );
            compute_samplers_ = std::move( compute_samplers );
            return true;
        }

        static gpu_sampled_texture make_empty_shadow_depth( SDL_GPUDevice *device, unsigned resolution ) {
            const graph_image_spec spec{ fp3d_gpu::scene_target::depth_format(), resolution, resolution };
            auto texture = create_graph_texture( device, spec,
                           SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET );
            if( !texture ) {
                return {};
            }
            auto *command = SDL_AcquireGPUCommandBuffer( device );
            if( !command ) {
                return {};
            }
            SDL_GPUDepthStencilTargetInfo depth{};
            depth.texture = texture.get();
            depth.clear_depth = 1.f;
            depth.load_op = SDL_GPU_LOADOP_CLEAR;
            depth.store_op = SDL_GPU_STOREOP_STORE;
            depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
            depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
            auto *clear = SDL_BeginGPURenderPass( command, nullptr, 0, &depth );
            if( !clear ) {
                SDL_CancelGPUCommandBuffer( command );
                return {};
            }
            SDL_EndGPURenderPass( clear );
            return SDL_SubmitGPUCommandBuffer( command ) ?
                   gpu_sampled_texture{ std::move( texture ), spec } : gpu_sampled_texture{};
        }

        static gpu_sampled_texture upload_texture( SDL_GPUDevice *device,
                const fp3d_shaderpacks::iris_sampled_texture &data ) {
            using format_kind = fp3d_shaderpacks::iris_texture_format;
            constexpr std::array formats{ SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
                                         SDL_GPU_TEXTUREFORMAT_R8_UNORM,
                                         SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT };
            const graph_image_spec spec{
                formats[static_cast<size_t>( data.format )], data.width, data.height, data.depth,
                data.volume ? SDL_GPU_TEXTURETYPE_3D : SDL_GPU_TEXTURETYPE_2D
            };
            const auto component_bytes = data.format == format_kind::r8 ? 1u :
                                         data.format == format_kind::rgba16f ? 8u : 4u;
            if( static_cast<Uint64>( spec.width ) * spec.height * spec.depth * component_bytes != data.bytes.size() ||
                data.bytes.empty() || data.bytes.size() > SDL_MAX_UINT32 ) {
                SDL_SetError( "Invalid Iris texture upload payload" );
                return {};
            }
            auto texture = create_graph_texture( device, spec, SDL_GPU_TEXTUREUSAGE_SAMPLER );
            if( !texture ) {
                return {};
            }
            const SDL_GPUTransferBufferCreateInfo info{
                SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, static_cast<Uint32>( data.bytes.size() ), 0
            };
            const auto release = [device]( SDL_GPUTransferBuffer *buffer ) {
                SDL_ReleaseGPUTransferBuffer( device, buffer );
            };
            std::unique_ptr<SDL_GPUTransferBuffer, decltype( release )> transfer(
                SDL_CreateGPUTransferBuffer( device, &info ), release );
            auto *mapped = transfer ? SDL_MapGPUTransferBuffer( device, transfer.get(), false ) : nullptr;
            if( !mapped ) {
                return {};
            }
            SDL_memcpy( mapped, data.bytes.data(), data.bytes.size() );
            SDL_UnmapGPUTransferBuffer( device, transfer.get() );

            auto *command = SDL_AcquireGPUCommandBuffer( device );
            if( !command ) {
                return {};
            }
            auto *copy = SDL_BeginGPUCopyPass( command );
            if( !copy ) {
                SDL_CancelGPUCommandBuffer( command );
                return {};
            }
            const SDL_GPUTextureTransferInfo source{ transfer.get(), 0, spec.width, spec.height };
            const SDL_GPUTextureRegion destination{ texture.get(), 0, 0, 0, 0, 0, spec.width, spec.height, spec.depth };
            SDL_UploadToGPUTexture( copy, &source, &destination, false );
            SDL_EndGPUCopyPass( copy );
            if( !SDL_SubmitGPUCommandBuffer( command ) ) {
                return {};
            }
            return { std::move( texture ), spec };
        }

        static const char *shadow_translucent_name( std::string_view name ) {
            if( name == "shadow" ) {
                return "shadow_translucent_geometry";
            }
            if( name == "shadow_block" ) {
                return "shadow_translucent_block";
            }
            if( name == "shadow_entities" ) {
                return "shadow_translucent_entities";
            }
            return "";
        }

        static std::optional<int> pass_order( std::string_view name ) {
            if( name == "final" ) {
                return 418;
            }
            if( name == "shadow_solid" ) {
                return 0;
            }
            if( name == "shadow_cutout" ) {
                return 1;
            }
            if( name == "shadow_block" ) {
                return 2;
            }
            if( name == "shadow_entities" ) {
                return 3;
            }
            if( name == "shadow" ) {
                return 4;
            }
            if( name == "shadow_water" ) {
                return 5;
            }
            if( name == "dh_shadow" ) {
                return 6;
            }
            if( name == "dh_terrain" ) {
                return 206;
            }
            if( name == "gbuffers_terrain_solid" ) {
                return 207;
            }
            if( name == "gbuffers_terrain_cutout" ) {
                return 208;
            }
            if( name == "gbuffers_terrain" ) {
                return 209;
            }
            if( name == "gbuffers_block" ) {
                return 210;
            }
            if( name == "gbuffers_entities" ) {
                return 211;
            }
            if( name == "gbuffers_basic" ) {
                return 212;
            }
            if( name == "gbuffers_hand" ) {
                return 213;
            }
            if( name == "gbuffers_entities_translucent" ) {
                return 314; // After deferred, before translucent terrain.
            }
            if( name == "dh_water" ) {
                return 315;
            }
            if( name == "gbuffers_water" ) {
                return 316;
            }
            if( name == "gbuffers_weather" ) {
                return 317;
            }
            if( name == "gbuffers_hand_water" ) {
                return 318;
            }
            const std::array<std::pair<std::string_view, int>, 5> families{{
                { "setup", -100 }, { "shadowcomp", 7 }, { "prepare", 106 }, { "deferred", 214 }, { "composite", 319 }
            }};
            for( const auto &[family, first] : families ) {
                if( name.substr( 0, family.size() ) != family ) {
                    continue;
                }
                name.remove_prefix( family.size() );
                if( name.empty() ) {
                    return first;
                }
                unsigned number = 0;
                const auto end = name.data() + name.size();
                const auto parsed = std::from_chars( name.data(), end, number );
                if( parsed.ptr == end && parsed.ec == std::errc{} && name.front() != '0' &&
                    number < ( family == "shadowcomp" ? 99 : 100 ) ) {
                    return first + static_cast<int>( number );
                }
                break;
            }
            return std::nullopt;
        }

        static std::string compute_color_attachment( std::string_view name ) {
            for( const auto &[prefix, attachment] : { std::pair<std::string_view, std::string_view>
            { "colorimg", "colortex" }, { "shadowcolorimg", "shadowcolor" } } ) {
                if( name.compare( 0, prefix.size(), prefix ) == 0 ) {
                    name.remove_prefix( prefix.size() );
                    unsigned index = 0;
                    const auto end = name.data() + name.size();
                    const auto parsed = std::from_chars( name.data(), end, index );
                    if( parsed.ptr == end && parsed.ec == std::errc{} && index < 32 &&
                        name == std::to_string( index ) ) {
                        return std::string( attachment ) + std::string( name );
                    }
                    break;
                }
            }
            return {};
        }

        static bool rgb_emulated( const std::string &name ) {
            return name == "RGB8" || name == "RGB8_SNORM" || name == "RGB16" || name == "RGB16F";
        }

        SDL_GPUTextureType image_type( const std::string &name ) const {
            if( std::string_view( name ).substr( 0, custom_image_prefix.size() ) == custom_image_prefix &&
                properties_.custom_images.at( name.substr( custom_image_prefix.size() ) ).dimensions == 3 ) {
                return SDL_GPU_TEXTURETYPE_3D;
            }
            return SDL_GPU_TEXTURETYPE_2D;
        }

        static SDL_GPUTextureFormat color_format( const std::string &name ) {
            if( name == "R8" ) {
                return SDL_GPU_TEXTUREFORMAT_R8_UNORM;
            }
            if( name == "R16F" ) {
                return SDL_GPU_TEXTUREFORMAT_R16_FLOAT;
            }
            if( name == "R8UI" ) {
                return SDL_GPU_TEXTUREFORMAT_R8_UINT;
            }
            if( name == "R32UI" ) {
                return SDL_GPU_TEXTUREFORMAT_R32_UINT;
            }
            if( name == "R8I" ) {
                return SDL_GPU_TEXTUREFORMAT_R8_INT;
            }
            if( name == "R32I" ) {
                return SDL_GPU_TEXTUREFORMAT_R32_INT;
            }
            if( name == "RG16F" ) {
                return SDL_GPU_TEXTUREFORMAT_R16G16_FLOAT;
            }
            if( name == "R32F" ) {
                return SDL_GPU_TEXTUREFORMAT_R32_FLOAT;
            }
            if( name == "RGBA8" || name == "RGB8" ) {
                return SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
            }
            if( name == "RGBA8_SNORM" || name == "RGB8_SNORM" ) {
                return SDL_GPU_TEXTUREFORMAT_R8G8B8A8_SNORM;
            }
            if( name == "RGB10_A2" ) {
                return SDL_GPU_TEXTUREFORMAT_R10G10B10A2_UNORM;
            }
            if( name == "RGBA16" || name == "RGB16" ) {
                return SDL_GPU_TEXTUREFORMAT_R16G16B16A16_UNORM;
            }
            if( name == "RGBA16F" || name == "RGB16F" ) {
                return SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
            }
            if( name == "RGBA32F" ) {
                return SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT;
            }
            if( name == "R11F_G11F_B10F" ) {
                return SDL_GPU_TEXTUREFORMAT_R11G11B10_UFLOAT;
            }
            return SDL_GPU_TEXTUREFORMAT_INVALID;
        }

        SDL_GPUDevice *device_ = nullptr;
        std::uint64_t revision_ = 0;
        unsigned shadow_resolution_ = 1024;
        float wetness_half_life_ = 600.f;
        float dryness_half_life_ = 200.f;
        float eye_brightness_half_life_ = 10.f;
        pack_fullscreen_graph graph_;
        graph_validation graph_validation_;
        std::string external_upscale_depth_;
        std::array<std::string, 2> depth_history_outputs_;
        std::set<std::string> required_custom_uniforms_;
        graphics_program_set programs_;
        std::unique_ptr<program_samplers> compute_samplers_;
        std::map<std::string, loaded_compute_program> compute_programs_;
        std::shared_ptr<const gpu_texture_set> pack_textures_;
        std::array<bool, 2> pbr_atlases_{};
        pack_properties properties_;
        std::optional<material_id_map> held_items_;
        std::string water_fallback_reason_;
        std::map<std::string, SDL_GPUTextureFormat> formats_;
        std::set<std::string> rgb_attachments_;
        std::map<std::string, std::array<float, 4>> clear_colors_;
        std::set<std::string> clear_imports_;
        std::map<unsigned, storage_buffer_requirement> storage_requirements_;
        std::map<unsigned, std::string> storage_initializers_;
};
} // namespace fp3d_iris
#endif
#endif
