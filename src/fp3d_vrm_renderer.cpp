#include "fp3d_vrm_renderer.h"

#include <SDL3/SDL_filesystem.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <future>
#include <limits>
#include <map>
#include <stdexcept>
#include <utility>
#include <variant>

#include "fp3d_iris_tangents.h"
#include "fp3d_vrm_animation.h"
#include "fp3d_vrm_cache.h"
#include "fp3d_vrm_expression.h"
#include "fp3d_vrm_face.h"
#include "fp3d_vrm_file.h"
#include "fp3d_vrm_material_gpu.h"
#include "fp3d_vrm_placement.h"
#include "fp3d_vrm_pose.h"
#include "fp3d_vrm_retarget.h"
#include "fp3d_vrm_rotation.h"
#include "fp3d_vrm_secondary.h"
#include "fp3d_vrm_shaders.inc"

namespace fp3d_vrm
{
namespace
{

struct draw_range {
    Uint32 first_index = 0;
    Uint32 count = 0;
    Uint32 first_vertex = 0;
    Uint32 vertex_count = 0;
    Uint32 instance = 0;
    std::uint32_t material = 0;
    unsigned pipeline = 0;
    int render_queue = 0;
    vec3 center{};
    bool mask = false;
};

struct render_model {
    std::shared_ptr<const model> resource;
    std::shared_ptr<const animation_library> animations;
    std::shared_ptr<const retargeted_animations> retargeted;
    std::string animation_error;
    double retarget_time_ms = 0;
    bool retarget_disk_hit = false;
    std::vector<skin_vertex> vertices;
    std::vector<std::uint32_t> indices;
    std::vector<pose_joint> bindings;
    std::vector<skin_matrices> palette;
    vec3 model_offset{};
    float height = 0.f;
    std::vector<gpu_material> materials;
    std::vector<material_uniforms> expression_materials;
    std::vector<vertex_morph_delta> morph_deltas;
    std::vector<float> morph_weights;
    expression_player expressions;
    secondary_motion secondary;
    std::vector<fp3d_gpu::mesh_instance> instances;
    std::vector<draw_range> ranges;
};

vec3 difference( const vec3 &a, const vec3 &b )
{
    return { a[0] - b[0], a[1] - b[1], a[2] - b[2] };
}

void add_scaled( vec3 &a, const vec3 &b, const float weight )
{
    for( unsigned i = 0; i < a.size(); ++i ) {
        a[i] += b[i] * weight;
    }
}

void derive_normals( std::vector<skin_vertex> &vertices, const std::size_t first,
                     const std::vector<std::uint32_t> &indices )
{
    for( std::size_t i = 0; i < indices.size(); i += 3 ) {
        auto &a = vertices[first + indices[i]];
        auto &b = vertices[first + indices[i + 1]];
        auto &c = vertices[first + indices[i + 2]];
        const auto e = difference( b.position, a.position );
        const auto f = difference( c.position, a.position );
        const vec3 face{ e[1] * f[2] - e[2] * f[1], e[2] * f[0] - e[0] * f[2],
                         e[0] * f[1] - e[1] * f[0] };
        for( auto *vertex : { &a, &b, &c } ) {
            add_scaled( vertex->normal, face, 1 );
        }
    }
    for( auto it = vertices.begin() + first; it != vertices.end(); ++it ) {
        it->normal = unit_vector( it->normal );
    }
}

unsigned pipeline_index( const material &value )
{
    const unsigned coverage = value.alpha != alpha_mode::blend ? 0 : value.transparent_depth_write ? 1 : 2;
    const unsigned culling = value.two_sided ? 0 : value.cull_front ? 2 : 1;
    return coverage * 3 + culling;
}

render_model prepare_model( std::shared_ptr<const model> shared )
{
    render_model result;
    const auto &resource = *shared;
    const auto nodes = world_matrices( resource );
    std::vector<bool> visible( nodes.size(), false );
    for( const auto root : resource.scene_roots ) {
        visible[root] = true;
    }
    constexpr std::size_t max_palette = std::size_t( std::numeric_limits<std::uint16_t>::max() ) + 1;
    std::vector<std::uint16_t> skin_offsets;
    for( std::size_t i = 0; i < resource.skins.size(); ++i ) {
        const auto &skin = resource.skins[i];
        if( skin.joints.size() > max_palette - result.bindings.size() ) {
            throw std::runtime_error( "VRM exceeds the GPU joint palette budget" );
        }
        skin_offsets.push_back( static_cast<std::uint16_t>( result.bindings.size() ) );
        for( std::size_t j = 0; j < skin.joints.size(); ++j ) {
            result.bindings.push_back( { skin.joints[j], static_cast<std::uint32_t>( i ),
                                         static_cast<std::uint32_t>( j ) } );
        }
    }
    const auto hips = transform_point( nodes.at( resource.humanoid.at( "hips" ) ), {} );
    result.model_offset = { hips[0], 0.f, hips[2] };
    const material default_material;
    for( const auto &material : resource.materials ) {
        result.materials.push_back( make_gpu_material( material ) );
    }
    result.materials.push_back( make_gpu_material( default_material ) );
    std::vector<std::optional<std::uint32_t>> morph_offsets( nodes.size() );
    std::vector<float> default_weights;
    for( const auto index : resource.node_order ) {
        const auto &node = resource.nodes[index];
        visible[index] = visible[index] || ( node.parent && visible[*node.parent] );
        if( !visible[index] || !node.mesh ) {
            continue;
        }
        if( !node.skin && result.bindings.size() >= max_palette ) {
            throw std::runtime_error( "VRM exceeds the GPU joint palette budget" );
        }
        const auto first_joint = node.skin ? skin_offsets[*node.skin] :
                                 static_cast<std::uint16_t>( result.bindings.size() );
        if( !node.skin ) {
            result.bindings.push_back( { index, std::nullopt } );
        }
        const auto &mesh = resource.meshes[*node.mesh];
        const auto &weights = node.morph_weights.empty() ? mesh.weights : node.morph_weights;
        if( !weights.empty() ) {
            morph_offsets[index] = static_cast<std::uint32_t>( default_weights.size() );
            default_weights.insert( default_weights.end(), weights.begin(), weights.end() );
        }
        for( const auto &draw : mesh.primitives ) {
            if( weights.size() != draw.morphs.size() ) {
                throw std::runtime_error( "Invalid VRM mesh morph weights" );
            }
            const auto &material = draw.material ? resource.materials[*draw.material] : default_material;
            const auto first_vertex = static_cast<Uint32>( result.vertices.size() );
            const auto first_index = static_cast<Uint32>( result.indices.size() );
            const auto instance = static_cast<Uint32>( result.instances.size() );
            for( std::size_t i = 0; i < draw.vertices.size(); ++i ) {
                const auto &input = draw.vertices[i];
                skin_vertex output;
                output.position = input.position;
                output.normal = input.normal;
                output.uv = input.uv;
                output.color = input.color;
                if( draw.tangents && material.base.tex_coord == 0 ) {
                    output.tangent = input.tangent;
                    // The Iris bitangent uses cross(T, N); glTF uses cross(N, T).
                    output.tangent[3] = -output.tangent[3];
                }
                output.morph_range[0] = static_cast<std::uint32_t>( result.morph_deltas.size() );
                for( std::size_t j = 0; j < weights.size(); ++j ) {
                    const auto &morph = draw.morphs[j];
                    const vec3 position = morph.positions.empty() ? vec3{} : morph.positions[i];
                    const vec3 normal = morph.normals.empty() ? vec3{} : morph.normals[i];
                    const vec3 tangent = morph.tangents.empty() || output.tangent[3] == 0.f ?
                                         vec3{} : morph.tangents[i];
                    if( position == vec3{} && normal == vec3{} && tangent == vec3{} ) {
                        continue;
                    }
                    constexpr std::size_t max_gpu_morph_deltas = 4000000;
                    if( result.morph_deltas.size() == max_gpu_morph_deltas ) {
                        throw std::runtime_error( "VRM exceeds the GPU morph target budget" );
                    }
                    result.morph_deltas.push_back( { *morph_offsets[index] + static_cast<std::uint32_t>( j ),
                                                   position, normal, tangent } );
                }
                output.morph_range[1] = static_cast<std::uint32_t>( result.morph_deltas.size() );
                if( node.skin ) {
                    output.weights = input.weights;
                    std::transform( input.joints.begin(), input.joints.end(), output.joints.begin(),
                    [first_joint]( const std::uint16_t joint ) { return first_joint + joint; } );
                } else {
                    output.joints[0] = first_joint;
                    output.weights[0] = 1.f;
                }
                result.vertices.push_back( output );
            }
            if( !draw.normals ) {
                derive_normals( result.vertices, first_vertex, draw.indices );
            }
            if( !draw.tangents || material.base.tex_coord != 0 ) {
                fp3d_geometry::mesh tangent_mesh;
                tangent_mesh.indices = draw.indices;
                tangent_mesh.vertices.reserve( draw.vertices.size() );
                for( size_t i = 0; i < draw.vertices.size(); ++i ) {
                    const auto &vertex = result.vertices[first_vertex + i];
                    tangent_mesh.vertices.push_back( { vertex.position, vertex.normal,
                                                      vertex.uv[material.base.tex_coord], vertex.color } );
                }
                const auto packed = fp3d_iris::packed_mesh_tangents( tangent_mesh );
                for( size_t i = 0; i < packed.size(); ++i ) {
                    auto &tangent = result.vertices[first_vertex + i].tangent;
                    for( unsigned axis = 0; axis < tangent.size(); ++axis ) {
                        const int component = ( packed[i] >> ( 8 * axis ) ) & 255;
                        tangent[axis] = ( component <= 127 ? component : component - 256 ) / 127.f;
                    }
                }
            }
            for( const auto index : draw.indices ) {
                result.indices.push_back( first_vertex + index );
            }
            result.instances.emplace_back();
            result.ranges.push_back( { first_index, static_cast<Uint32>( draw.indices.size() ),
                                       first_vertex, static_cast<Uint32>( draw.vertices.size() ), instance,
                                       draw.material.value_or( resource.materials.size() ),
                                       pipeline_index( material ), material.render_queue_offset, {},
                                       material.alpha == alpha_mode::mask } );
        }
    }
    // D3D12 requires bound storage resources even when the mesh has no morph targets.
    if( result.morph_deltas.empty() ) {
        result.morph_deltas.emplace_back();
    }
    if( default_weights.empty() ) {
        default_weights.push_back( 0.f );
    }
    result.expressions.initialize( resource, morph_offsets, std::move( default_weights ), result.materials );
    result.expressions.resolve( result.materials, result.morph_weights, result.expression_materials );
    skin_palette( resource, result.bindings, nodes, result.model_offset, result.palette );
    float feet = std::numeric_limits<float>::infinity();
    float top = -feet;
    for( auto &range : result.ranges ) {
        const float weight = 1.f / range.vertex_count;
        for( Uint32 i = range.first_vertex; i < range.first_vertex + range.vertex_count; ++i ) {
            auto vertex = result.vertices[i];
            for( auto j = vertex.morph_range[0]; j < vertex.morph_range[1]; ++j ) {
                const auto &delta = result.morph_deltas[j];
                add_scaled( vertex.position, delta.position, result.morph_weights[delta.weight_index] );
            }
            const auto position = skin_position( vertex, result.palette );
            if( std::any_of( position.begin(), position.end(), []( const float value ) {
            return !std::isfinite( value ) || std::abs( value ) > 100.f;
        } ) ) {
                throw std::runtime_error( "VRM bind pose is outside its supported bounds" );
            }
            feet = std::min( feet, position[1] );
            top = std::max( top, position[1] );
            add_scaled( range.center, position, weight );
        }
    }
    if( result.ranges.empty() || top - feet < .1f || top - feet > 10.f ) {
        throw std::runtime_error( "VRM must contain a visible humanoid of a supported height" );
    }
    result.model_offset[1] = -feet;
    result.height = top - feet;
    for( auto &joint : result.palette ) {
        joint.position[1][3] -= feet;
    }
    for( auto &range : result.ranges ) {
        range.center[1] -= feet;
    }
    result.secondary.initialize( resource );
    result.resource = std::move( shared );
    return result;
}

struct selected_model {
    model_manager::selection_id id;
    std::variant<render_model, std::string> payload;
};

struct bundled_animations {
    std::shared_ptr<const animation_library> library;
    std::string error;
};

const bundled_animations &read_bundled_animations( const std::filesystem::path &base )
{
    // All instances share one immutable copy of the bundled actions per process.
    static const bundled_animations result = [&]() -> bundled_animations {
        try {
            const file_io::read_file file( base / "playeranimations" / animation_bundle_file, 28,
                                          animation_bundle_bytes );
            return { std::make_shared<const animation_library>(
                         load_player_animations( file.read( 0, file.size() ) ) ), {} };
        } catch( const std::exception &error ) {
            return { nullptr, error.what() };
        }
    }();
    return result;
}

selected_model load_selection( const model_manager::selection_id id, const std::string &selection,
                               const std::filesystem::path &root, const std::filesystem::path &cache )
{
    try {
        model_catalog catalog( root, cache );
        catalog.refresh();
        const auto entry = catalog.entries().find( selection );
        if( entry == catalog.entries().end() ) {
            throw std::runtime_error( "Selected VRM model is missing" );
        }
        if( !entry->second.error.empty() ) {
            throw std::runtime_error( entry->second.error );
        }
        auto prepared = prepare_model( load_shared_model( cache, catalog.read_model( selection ) ) );
        const auto &actions = read_bundled_animations( root.parent_path() );
        prepared.animations = actions.library;
        prepared.animation_error = actions.error;
        if( actions.library ) {
            try {
                const auto started = std::chrono::steady_clock::now();
                auto retargeted = load_cached_animations( cache, *prepared.resource, *actions.library );
                prepared.retarget_time_ms = std::chrono::duration<double, std::milli>(
                                                std::chrono::steady_clock::now() - started ).count();
                prepared.retarget_disk_hit = retargeted.disk_hit;
                prepared.retargeted = std::make_shared<const retargeted_animations>( std::move( retargeted.resource ) );
            } catch( const std::exception &error ) {
                prepared.animation_error = error.what();
            }
        }
        return { id, std::move( prepared ) };
    } catch( const std::exception &error ) {
        return { id, std::string( error.what() ) };
    }
}

SDL_GPUSamplerAddressMode address_mode( const int mode )
{
    return mode == 10497 ? SDL_GPU_SAMPLERADDRESSMODE_REPEAT : mode == 33648 ?
           SDL_GPU_SAMPLERADDRESSMODE_MIRRORED_REPEAT : SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
}

SDL_GPUSampler *make_sampler( SDL_GPUDevice *device, const texture_sampler &value )
{
    SDL_GPUSamplerCreateInfo info{};
    info.min_filter = value.min_filter == 9728 || value.min_filter == 9984 || value.min_filter == 9986 ?
                      SDL_GPU_FILTER_NEAREST : SDL_GPU_FILTER_LINEAR;
    info.mag_filter = value.mag_filter == 9728 ? SDL_GPU_FILTER_NEAREST : SDL_GPU_FILTER_LINEAR;
    info.address_mode_u = address_mode( value.wrap_s );
    info.address_mode_v = address_mode( value.wrap_t );
    info.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    return SDL_CreateGPUSampler( device, &info );
}

SDL_GPUTexture *upload_image( SDL_GPUDevice *device, const image_rgba &image )
{
    SDL_GPUTextureCreateInfo info{};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    info.width = image.width;
    info.height = image.height;
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    auto *texture = SDL_CreateGPUTexture( device, &info );
    if( !texture ) {
        return nullptr;
    }
    const SDL_GPUTransferBufferCreateInfo transfer_info{ SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD,
                                                        static_cast<Uint32>( image.rgba.size() ), 0 };
    auto *transfer = SDL_CreateGPUTransferBuffer( device, &transfer_info );
    auto *pixels = transfer ? SDL_MapGPUTransferBuffer( device, transfer, false ) : nullptr;
    if( pixels ) {
        std::memcpy( pixels, image.rgba.data(), image.rgba.size() );
        SDL_UnmapGPUTransferBuffer( device, transfer );
    }
    bool uploaded = false;
    if( auto *commands = pixels ? SDL_AcquireGPUCommandBuffer( device ) : nullptr ) {
        if( auto *copy = SDL_BeginGPUCopyPass( commands ) ) {
            const SDL_GPUTextureTransferInfo source{ transfer, 0, image.width, image.height };
            SDL_GPUTextureRegion destination{};
            destination.texture = texture;
            destination.w = image.width;
            destination.h = image.height;
            destination.d = 1;
            SDL_UploadToGPUTexture( copy, &source, &destination, false );
            SDL_EndGPUCopyPass( copy );
            uploaded = SDL_SubmitGPUCommandBuffer( commands );
        } else {
            SDL_CancelGPUCommandBuffer( commands );
        }
    }
    if( transfer ) {
        SDL_ReleaseGPUTransferBuffer( device, transfer );
    }
    if( !uploaded ) {
        SDL_ReleaseGPUTexture( device, texture );
        return nullptr;
    }
    return texture;
}

struct gpu_model {
    explicit gpu_model( SDL_GPUDevice *device ) : device( device ) {}
    ~gpu_model() {
        for( auto *image : images ) {
            SDL_ReleaseGPUTexture( device, image );
        }
        for( auto *sampler : samplers ) {
            SDL_ReleaseGPUSampler( device, sampler );
        }
        if( white ) {
            SDL_ReleaseGPUTexture( device, white );
        }
        for( auto *image : iris_neutral_pbr ) {
            if( image ) {
                SDL_ReleaseGPUTexture( device, image );
            }
        }
        if( default_sampler ) {
            SDL_ReleaseGPUSampler( device, default_sampler );
        }
        for( auto *buffer : iris_streams ) {
            if( buffer ) {
                SDL_ReleaseGPUBuffer( device, buffer );
            }
        }
    }

    bool upload_geometry( const render_model &value ) {
        vertex_count = static_cast<Uint32>( value.vertices.size() );
        instance_count = static_cast<Uint32>( value.instances.size() );
        const auto bytes = static_cast<Uint32>( value.instances.size() * sizeof( fp3d_gpu::mesh_instance ) );
        const auto pose_bytes = static_cast<Uint32>( value.palette.size() * sizeof( skin_matrices ) );
        const auto delta_bytes = static_cast<Uint32>( value.morph_deltas.size() * sizeof( vertex_morph_delta ) );
        const auto weight_bytes = static_cast<Uint32>( value.morph_weights.size() * sizeof( float ) );
        constexpr auto shader_reads = SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ |
                                      SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ;
        if( !geometry.initialize( device, value.vertices, value.indices, SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ ) ||
            !instances.initialize( device, bytes, SDL_GPU_BUFFERUSAGE_VERTEX ) ||
            !instances.stage( value.instances.data(), bytes ) ||
            !pose_buffer.initialize( device, pose_bytes, shader_reads ) ||
            !pose_buffer.stage( value.palette.data(), pose_bytes ) ||
            !morph_deltas.initialize( device, delta_bytes, shader_reads ) ||
            !morph_deltas.stage( value.morph_deltas.data(), delta_bytes ) ||
            !morph_buffer.initialize( device, weight_bytes, shader_reads ) ||
            !morph_buffer.stage( value.morph_weights.data(), weight_bytes ) ) {
            return false;
        }
        auto *commands = SDL_AcquireGPUCommandBuffer( device );
        if( !commands ) {
            return false;
        }
        auto *copy = SDL_BeginGPUCopyPass( commands );
        if( !copy ) {
            SDL_CancelGPUCommandBuffer( commands );
            return false;
        }
        const bool recorded = geometry.record( copy ) && instances.record( copy ) && pose_buffer.record( copy ) &&
                              morph_deltas.record( copy ) && morph_buffer.record( copy );
        SDL_EndGPUCopyPass( copy );
        if( !recorded ) {
            SDL_CancelGPUCommandBuffer( commands );
            return false;
        }
        return SDL_SubmitGPUCommandBuffer( commands );
    }

    bool update_pose( const instance &avatar ) {
        const auto &pose = avatar.pose();
        expressions.resolve( materials, morph_weights, expression_materials );
        const bool pose_changed = applied_pose != pose;
        const bool morph_changed = applied_morph_weights != morph_weights;
        if( !pose_changed && !morph_changed ) {
            return true;
        }
        if( pose_changed ) {
            const auto &resource = *avatar.resource();
            try {
                skin_palette( resource, bindings, world_matrices( resource, &pose ), model_offset, pose_palette );
            } catch( const std::exception &error ) {
                return SDL_SetError( "%s", error.what() );
            }
            const auto bytes = static_cast<Uint32>( pose_palette.size() * sizeof( skin_matrices ) );
            if( !pose_buffer.stage( pose_palette.data(), bytes, true ) ) {
                return false;
            }
        }
        if( morph_changed && !morph_buffer.stage( morph_weights.data(),
                static_cast<Uint32>( morph_weights.size() * sizeof( float ) ), true ) ) {
            return false;
        }
        auto *commands = SDL_AcquireGPUCommandBuffer( device );
        if( !commands ) {
            return false;
        }
        auto *copy = SDL_BeginGPUCopyPass( commands );
        if( !copy ) {
            SDL_CancelGPUCommandBuffer( commands );
            return false;
        }
        const bool recorded = ( !pose_changed || pose_buffer.record( copy, 0, true ) ) &&
                              ( !morph_changed || morph_buffer.record( copy, 0, true ) );
        SDL_EndGPUCopyPass( copy );
        if( !recorded ) {
            SDL_CancelGPUCommandBuffer( commands );
            return false;
        }
        if( !SDL_SubmitGPUCommandBuffer( commands ) ) {
            return false;
        }
        if( pose_changed ) {
            applied_pose = pose;
        }
        if( morph_changed ) {
            applied_morph_weights = morph_weights;
        }
        return true;
    }

    material_uniforms draw_uniforms( const draw_range &range, float seconds, bool outline ) const {
        auto uniforms = expression_materials[range.material];
        uniforms.flags[2] = facing_cosine;
        uniforms.flags[3] = facing_sine;
        uniforms.display[0] = display.scale;
        uniforms.outline_mode_width_distance_pass[3] = outline;
        auto &animation = uniforms.uv_scroll_rotation_time;
        if( animation[0] != 0 || animation[1] != 0 || animation[2] != 0 ) {
            animation[3] = seconds;
        }
        return uniforms;
    }

    SDL_GPUTextureSamplerBinding texture( const model &resource, const draw_range &range,
                                         const texture_slot slot ) const {
        const auto index = materials[range.material].textures[slot];
        return index ? SDL_GPUTextureSamplerBinding{ images[resource.textures[*index].image], samplers[*index] } :
               SDL_GPUTextureSamplerBinding{ white, default_sampler };
    }

    bool draw_geometry( SDL_GPUCommandBuffer *commands, SDL_GPURenderPass *pass, const model &resource,
                        const draw_range &range, const material_uniforms &uniforms ) const {
        const SDL_GPUTextureSamplerBinding vertex_textures[] = { texture( resource, range, width_slot ),
            texture( resource, range, animation_slot ) };
        SDL_BindGPUVertexSamplers( pass, 0, vertex_textures, std::size( vertex_textures ) );
        SDL_PushGPUVertexUniformData( commands, 1, &uniforms, sizeof( uniforms ) );
        SDL_PushGPUFragmentUniformData( commands, 1, &uniforms, sizeof( uniforms ) );
        SDL_GPUBuffer *deformation[] = { pose_buffer.get(), morph_deltas.get(), morph_buffer.get() };
        SDL_BindGPUVertexStorageBuffers( pass, 0, deformation, std::size( deformation ) );
        return geometry.draw_range( pass, range.first_index, range.count, 1, range.instance );
    }

    void restore_view_pose( instance &avatar ) {
        for( auto &bone : view_bones ) {
            if( bone && bone->original ) {
                avatar.local_transform( bone->node ).rotation = *bone->original;
                bone->original.reset();
            }
        }
    }

    void match_view_pose( instance &avatar, float pitch, float stride_yaw ) {
        const auto adjust = [&]( unsigned index, float yaw, float elevation ) {
            auto &bone = view_bones[index];
            if( !bone || ( yaw == 0.f && elevation == 0.f ) ) {
                return;
            }
            auto &rotation = avatar.local_transform( bone->node ).rotation;
            bone->original = rotation;
            const auto world = pose_world_rotation( *avatar.resource(), bone->node, &avatar.pose() );
            const auto delta = compose_rotation( inverse_rotation( world ),
                               compose_rotation( eye_delta( yaw, elevation ), world ) );
            rotation = normalized_rotation( compose_rotation( rotation, delta ) );
        };
        if( view_bones[0] && view_bones[1] ) {
            adjust( 0, stride_yaw, 0.f );
            adjust( 1, -stride_yaw, 0.f );
        }
        adjust( 2, 0.f, std::clamp( pitch * .7f, -35.f, 35.f ) );
    }

    SDL_GPUDevice *device;
    fp3d_gpu::indexed_mesh geometry;
    fp3d_gpu::upload_buffer instances;
    fp3d_gpu::upload_buffer pose_buffer;
    fp3d_gpu::upload_buffer morph_deltas;
    fp3d_gpu::upload_buffer morph_buffer;
    std::vector<pose_joint> bindings;
    std::vector<skin_matrices> pose_palette;
    std::vector<node_transform> applied_pose;
    std::vector<node_transform> transition_pose;
    vec3 model_offset{};
    SDL_GPUTexture *white = nullptr;
    SDL_GPUSampler *default_sampler = nullptr;
    std::vector<SDL_GPUTexture *> images;
    std::vector<SDL_GPUSampler *> samplers;
    std::vector<gpu_material> materials;
    std::vector<material_uniforms> expression_materials;
    expression_player expressions;
    std::vector<float> morph_weights;
    std::vector<float> applied_morph_weights;
    facial_motion face;
    secondary_motion secondary;
    std::shared_ptr<const animation_library> animations;
    std::shared_ptr<const retargeted_animations> retargeted;
    Uint64 pose_clock = 0;
    std::uint64_t poses = 0;
    std::optional<bool> reported_expression;
    bool reported_blink = false;
    std::array<int, 2> reported_gaze{};
    bool reported_secondary = false;
    placement_frame placement;
    float facing_cosine = 1.f;
    float facing_sine = 0.f;
    std::optional<std::uint64_t> reported_step;
    bool reported_shadow = false;
    struct view_bone {
        std::uint32_t node;
        std::optional<vec4> original;
    };
    std::array<std::optional<view_bone>, 3> view_bones;
    float stride_yaw = 0.f;
    Uint64 last_pose_tick = 0;
    float appearance_time = 0.f;
    std::vector<draw_range> opaque;
    std::vector<draw_range> transparent;
    Uint32 vertex_count = 0;
    Uint32 instance_count = 0;
    std::array<SDL_GPUBuffer *, 3> iris_streams{};
    std::array<SDL_GPUTexture *, 2> iris_neutral_pbr{};
    player_display display;
    float height = 0.f;
};
} // namespace

struct player_renderer::state {
    explicit state( SDL_GPUDevice *gpu ) : device( gpu ) {}
    ~state() {
        if( iris_compute ) {
            SDL_ReleaseGPUComputePipeline( device, iris_compute );
        }
    }

    bool ensure_pipeline( const unsigned number, SDL_GPUTextureFormat format =
                              fp3d_gpu::scene_target::color_format() ) {
        auto &pipeline = pipelines[format][number];
        if( pipeline.ready() ) {
            return true;
        }
        constexpr SDL_GPUCullMode cull[] = { SDL_GPU_CULLMODE_NONE, SDL_GPU_CULLMODE_BACK,
                                            SDL_GPU_CULLMODE_FRONT };
        const bool outline = number >= 9;
        const bool translucent = outline ? number == 10 : number >= 3;
        const auto input = vrm_vertex_input();
        using namespace fp3d_gpu_shader_bytes;
        auto *vs = fp3d_gpu::dxbc_shader( device, vrm_vertex, sizeof( vrm_vertex ), true, 2, 2, 3 );
        auto *fs = fp3d_gpu::dxbc_shader( device, vrm_fragment, sizeof( vrm_fragment ), false, 2, 12 );
        const bool result = vs && fs && pipeline.initialize( device, vs, fs,
                            translucent ? fp3d_gpu::mesh_pass::blend : fp3d_gpu::mesh_pass::opaque,
                            format, outline ? SDL_GPU_CULLMODE_FRONT : cull[number % 3],
                            number >= 3 && number < 6, &input, outline );
        if( vs ) {
            SDL_ReleaseGPUShader( device, vs );
        }
        if( fs ) {
            SDL_ReleaseGPUShader( device, fs );
        }
        return result;
    }

    bool ensure_shadow_pipeline() {
        if( shadow_pipeline.ready() ) {
            return true;
        }
        const auto input = vrm_vertex_input();
        using namespace fp3d_gpu_shader_bytes;
        auto *vs = fp3d_gpu::dxbc_shader( device, vrm_vertex, sizeof( vrm_vertex ), true, 2, 2, 3 );
        auto *fs = fp3d_gpu::dxbc_shader( device, vrm_shadow_fragment, sizeof( vrm_shadow_fragment ), false, 2, 2 );
        const bool ready = vs && fs && shadow_pipeline.initialize( device, vs, fs,
                           fp3d_gpu::mesh_pass::shadow_caster, fp3d_gpu::scene_target::color_format(),
                           SDL_GPU_CULLMODE_NONE, false, &input );
        for( auto *shader : { vs, fs } ) {
            if( shader ) {
                SDL_ReleaseGPUShader( device, shader );
            }
        }
        return ready;
    }

    bool upload_next() {
        auto &mesh = *candidate;
        const auto &resource = *mesh.resource;
        if( !staging ) {
            staging = std::make_unique<gpu_model>( device );
            if( !staging->upload_geometry( mesh ) ) {
                return false;
            }
            return true;
        }
        if( !staging->white ) {
            staging->white = upload_image( device, image_rgba{ 1, 1, { 255, 255, 255, 255 } } );
            staging->default_sampler = make_sampler( device, texture_sampler{} );
            return staging->white && staging->default_sampler;
        }
        if( staging->images.size() < resource.images.size() ) {
            auto *texture = upload_image( device, resource.images[staging->images.size()] );
            if( !texture ) {
                return false;
            }
            staging->images.push_back( texture );
            return true;
        }
        for( const auto &texture : resource.textures ) {
            auto *sampler = make_sampler( device, texture.sampler );
            if( !sampler ) {
                return false;
            }
            staging->samplers.push_back( sampler );
        }
        for( const auto &draw : mesh.ranges ) {
            const bool has_outline = mesh.materials[draw.material].uniforms.outline_mode_width_distance_pass[1] > 0.f;
            if( !ensure_pipeline( draw.pipeline ) ||
                ( has_outline && !ensure_pipeline( draw.pipeline < 3 ? 9 : 10 ) ) ) {
                return false;
            }
            ( draw.pipeline < 3 ? staging->opaque : staging->transparent ).push_back( draw );
        }
        if( !ensure_shadow_pipeline() ) {
            SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "fp3d: VRM shadow pipeline unavailable: %s", SDL_GetError() );
        }
        std::stable_partition( staging->opaque.begin(), staging->opaque.end(),
        []( const draw_range &draw ) { return !draw.mask; } );
        staging->materials = std::move( mesh.materials );
        staging->expression_materials = std::move( mesh.expression_materials );
        staging->expressions = std::move( mesh.expressions );
        staging->face.initialize( resource, staging->expressions, static_cast<unsigned>( SDL_GetTicks() ) );
        constexpr std::array<const char *, 3> view_joints{ "hips", "spine", "head" };
        for( unsigned i = 0; i < view_joints.size(); ++i ) {
            const auto bone = resource.humanoid.find( view_joints[i] );
            if( bone != resource.humanoid.end() && !resource.nodes[bone->second].matrix ) {
                staging->view_bones[i] = gpu_model::view_bone{ bone->second, std::nullopt };
            }
        }
        staging->secondary = std::move( mesh.secondary );
        staging->morph_weights = std::move( mesh.morph_weights );
        staging->applied_morph_weights = staging->morph_weights;
        staging->animations = std::move( mesh.animations );
        staging->retargeted = std::move( mesh.retargeted );
        staging->pose_clock = SDL_GetTicks();
        staging->bindings = std::move( mesh.bindings );
        staging->pose_palette = std::move( mesh.palette );
        staging->model_offset = mesh.model_offset;
        staging->height = mesh.height;
        staging->applied_pose = rest_pose( resource );
        models.finish_selection( *request, std::move( mesh.resource ) );
        gpu = std::move( staging );
        ready_selection = selection;
        if( gpu->animations ) {
            SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: %u public VRM actions loaded from the offline bundle",
                         static_cast<unsigned>( gpu->animations->clips.size() ) );
        }
        if( gpu->retargeted ) {
            SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: VRM animation retargeted to %u humanoid bones",
                         static_cast<unsigned>( gpu->retargeted->nodes.size() ) );
            SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: VRM retarget disk cache %s (%.3f ms)",
                         mesh.retarget_disk_hit ? "hit" : "miss", mesh.retarget_time_ms );
        } else if( !mesh.animation_error.empty() ) {
            SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "fp3d: public VRM actions unavailable: %s",
                         mesh.animation_error.c_str() );
        }
        const auto morph_bytes = static_cast<unsigned>( mesh.morph_deltas.size() * sizeof( vertex_morph_delta ) );
        candidate.reset();
        reported_draw = false;
        reported_probe_action.reset();
        SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: VRM player GPU resources ready (%u opaque, %u blended)",
                     static_cast<unsigned>( gpu->opaque.size() ), static_cast<unsigned>( gpu->transparent.size() ) );
        const auto has_outline = [&]( const draw_range &range ) {
            return gpu->materials[range.material].uniforms.outline_mode_width_distance_pass[1] > 0.f;
        };
        const auto outline_count = std::count_if( gpu->opaque.begin(), gpu->opaque.end(), has_outline ) +
                                   std::count_if( gpu->transparent.begin(), gpu->transparent.end(), has_outline );
        SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: VRM MToon shader resources ready (%u outlines)",
                     static_cast<unsigned>( outline_count ) );
        SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: VRM vertex skinning ready (%u matrices)",
                     static_cast<unsigned>( gpu->bindings.size() ) );
        SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: VRM expressions ready (%u clips, %u GPU morph bytes)",
                     static_cast<unsigned>( gpu->expressions.size() ), morph_bytes );
        SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: VRM facial features: blink=%s, LookAt=%s",
                     !gpu->face.blink_supported() ? "unavailable" : gpu->expressions.uses_eyelid_fallback() ?
                     "named morph" : "expression", gpu->face.gaze_type() );
        SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: VRM secondary motion: %u springs, %u constraints",
                     static_cast<unsigned>( gpu->secondary.spring_count() ),
                     static_cast<unsigned>( gpu->secondary.constraint_count() ) );
        return true;
    }

    void use_tiles( const std::string &error ) {
        if( request ) {
            models.finish_selection( *request, error );
        }
        gpu.reset();
        ready_selection.clear();
        staging.reset();
        candidate.reset();
        if( !error.empty() ) {
            SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "fp3d: VRM player fallback: %s", error.c_str() );
        }
    }

    SDL_GPUDevice *device;
    model_manager models;
    std::string selection;
    std::string ready_selection;
    bool reload = false;
    std::optional<model_manager::selection_id> request;
    bool started = false;
    bool reported_draw = false;
    std::optional<player_action> reported_probe_action;
    std::optional<player_action> reported_game_action;
    bool reported_death_end = false;
    player_playback playback;
    std::optional<player_action> preview_action;
    std::uint64_t preview_started = 0;
    std::future<selected_model> loading;
    std::optional<render_model> candidate;
    std::unique_ptr<gpu_model> gpu;
    std::unique_ptr<gpu_model> staging;
    std::map<SDL_GPUTextureFormat, std::array<fp3d_gpu::textured_pipeline, 11>> pipelines;
    fp3d_gpu::textured_pipeline shadow_pipeline;
    SDL_GPUComputePipeline *iris_compute = nullptr;
    bool iris_compute_attempted = false;
};

player_renderer::player_renderer( SDL_GPUDevice *device ) : state_( std::make_unique<state>( device ) )
{
}

player_renderer::~player_renderer() = default;

bool player_renderer::update( const std::string &selection, const locomotion_input &motion,
                              const face_view &face, const secondary_view &secondary,
                              const placement_frame &placement, const player_display &display,
                              std::optional<player_action> preview_action )
{
    auto &s = *state_;
    if( s.selection != selection || s.reload ) {
        s.reload = false;
        s.selection = selection;
        s.ready_selection.clear();
        s.started = false;
        s.staging.reset();
        s.candidate.reset();
        if( selection.empty() ) {
            s.models.use_tiles();
            s.request.reset();
            s.gpu.reset();
        } else {
            s.request = s.models.begin_selection();
        }
    }
    if( s.loading.valid() && s.loading.wait_for( std::chrono::seconds( 0 ) ) == std::future_status::ready ) {
        auto result = s.loading.get();
        if( s.request == result.id ) {
            if( auto *error = std::get_if<std::string>( &result.payload ) ) {
                s.use_tiles( *error );
            } else {
                s.candidate = std::move( std::get<render_model>( result.payload ) );
            }
        }
    }
    if( s.request && !s.started && !s.loading.valid() ) {
        s.started = true;
        if( const char *base = SDL_GetBasePath() ) {
            try {
                s.loading = std::async( std::launch::async, load_selection, *s.request,
                                       s.selection, std::filesystem::u8path( base ) / "playermodels", game_cache_directory() );
            } catch( const std::exception &error ) {
                s.use_tiles( error.what() );
            }
        } else {
            s.use_tiles( "Could not locate the game executable directory" );
        }
    }
    if( s.candidate && !s.upload_next() ) {
        s.use_tiles( SDL_GetError() );
    }
    if( s.gpu ) {
        auto &avatar = *s.models.active();
        const auto now = SDL_GetTicks();
        s.gpu->appearance_time = now * .001f;
        s.gpu->placement = placement;
        s.gpu->display = display;
        if( s.preview_action != preview_action ) {
            s.preview_action = preview_action;
            s.preview_started = now;
        }
        constexpr float radians = 3.14159265359f / 180.f;
        s.gpu->facing_cosine = std::cos( placement.heading * radians );
        s.gpu->facing_sine = std::sin( placement.heading * radians );
        s.gpu->secondary.clear_frame_pose( avatar );
        s.gpu->restore_view_pose( avatar );
        const auto stride = placement.view_pitch && motion.step ? orient_stride( motion.step->direction,
                            s.gpu->facing_cosine, s.gpu->facing_sine ) : directed_stride{};
        float target_stride_yaw = 0.f;
        // Isolated game regression can bend one real model joint before the animation library exists.
        static const bool test_pose = [] {
            const char *value = std::getenv( "CDDA_FP3D_VRM_QA_POSE" );
            return value && std::strcmp( value, "1" ) == 0;
        }();
        if( preview_action ) {
            if( s.gpu->retargeted ) {
                const auto phase = ( now - std::max( s.preview_started, s.gpu->pose_clock ) ) * .001f;
                apply_player_animation( avatar, *s.gpu->retargeted, { *preview_action, phase } );
            }
        } else if( test_pose ) {
            const auto &resource = *avatar.resource();
            const auto bone = resource.humanoid.find( "leftLowerArm" );
            if( bone != resource.humanoid.end() ) {
                const auto &rest = resource.nodes[bone->second].rest_transform.rotation;
                const float angle = .45f * ( 1.f - std::cos( ( SDL_GetTicks() % 4000 ) * .0015707963f ) );
                avatar.local_transform( bone->second ).rotation = compose_rotation( rest,
                        { 0.f, 0.f, std::sin( angle ), std::cos( angle ) } );
            }
        } else if( s.gpu->retargeted ) {
            static const bool cycle_actions = [] {
                const char *value = std::getenv( "CDDA_FP3D_VRM_QA_ACTIONS" );
                return value && std::strcmp( value, "1" ) == 0;
            }();
            const float time = ( SDL_GetTicks() - s.gpu->pose_clock ) * .001f;
            if( cycle_actions ) {
                constexpr float interval = 3.5f;
                constexpr float crossfade = .25f;
                const auto action = static_cast<unsigned>( time / interval ) % player_action_names.size();
                const auto current = static_cast<player_action>( action );
                const float phase = std::fmod( time, interval );
                const auto next = static_cast<player_action>( ( action + 1 ) % player_action_names.size() );
                const float mix = std::max( 0.f, phase - ( interval - crossfade ) ) / crossfade;
                apply_player_animation( avatar, *s.gpu->retargeted, { current, phase },
                                        animation_sample{ next, 0.f }, mix );
                if( s.reported_probe_action != current ) {
                    s.reported_probe_action = current;
                    SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: VRM action QA: %s", player_action_names[action].data() );
                }
            } else {
                const auto &library = *s.gpu->retargeted;
                const auto pose = s.playback.update( now, motion, library, stride.rate );
                if( pose.sample.action == player_action::walk || pose.sample.action == player_action::run ||
                    pose.sample.action == player_action::crouch_walk ) {
                    target_stride_yaw = stride.lower_body_yaw;
                }
                auto &transition = s.gpu->transition_pose;
                if( pose.changed && pose.fade < 1.f ) {
                    transition = avatar.pose();
                }
                apply_player_animation( avatar, library, pose.sample );
                if( !transition.empty() && pose.fade < 1.f ) {
                    for( const auto node : library.nodes ) {
                        auto &target = avatar.local_transform( node ).rotation;
                        target = interpolate_rotation( transition[node].rotation, target, pose.fade );
                    }
                    auto &hips = avatar.local_transform( library.hips ).translation;
                    const auto &previous = transition[library.hips].translation;
                    for( unsigned axis = 0; axis < hips.size(); ++axis ) {
                        hips[axis] = previous[axis] + pose.fade * ( hips[axis] - previous[axis] );
                    }
                }
                if( pose.fade >= 1.f ) {
                    transition.clear();
                }
                static const bool trace_game_state = [] {
                    const char *value = std::getenv( "CDDA_FP3D_VRM_QA_STATE" );
                    return value && std::strcmp( value, "1" ) == 0;
                }();
                if( trace_game_state && s.reported_game_action != pose.sample.action ) {
                    s.reported_game_action = pose.sample.action;
                    SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: VRM gameplay action: %s",
                                 player_action_names[static_cast<unsigned>( pose.sample.action )].data() );
                }
                if( trace_game_state && !s.reported_death_end && pose.sample.action == player_action::death &&
                    pose.sample.time == library.clips[static_cast<unsigned>( player_action::death )].duration ) {
                    s.reported_death_end = true;
                    SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: VRM death pose locked at the last frame" );
                }
            }
        }
        const auto elapsed = std::min<Uint64>( now - s.gpu->last_pose_tick, 100 );
        s.gpu->last_pose_tick = now;
        const float stride_blend = 1.f - std::exp( -static_cast<float>( elapsed ) / 70.f );
        s.gpu->stride_yaw += stride_blend * ( target_stride_yaw - s.gpu->stride_yaw );
        if( std::abs( s.gpu->stride_yaw ) < .025f && target_stride_yaw == 0.f ) {
            s.gpu->stride_yaw = 0.f;
        }
        if( !motion.death ) {
            s.gpu->match_view_pose( avatar, placement.view_pitch.value_or( 0.f ), s.gpu->stride_yaw );
        }
        auto face_local = face;
        if( face.target ) {
            const auto target = difference( *face.target, placement.offset );
            const auto c = s.gpu->facing_cosine;
            const auto sign = s.gpu->facing_sine;
            const float inverse_scale = 1.f / display.scale;
            face_local.target = vec3{ ( c * target[0] + sign * target[2] ) * inverse_scale,
                                      target[1] * inverse_scale,
                                      ( -sign * target[0] + c * target[2] ) * inverse_scale };
        }
        s.gpu->face.apply( SDL_GetTicks(), face_local, s.gpu->model_offset,
                           motion.death.has_value() || preview_action == player_action::death,
                           avatar, s.gpu->expressions );
        s.gpu->secondary.apply( avatar, SDL_GetTicks(), secondary );
        static const bool trace_placement = [] {
            const char *value = std::getenv( "CDDA_FP3D_VRM_QA_PLACEMENT" );
            return value && std::strcmp( value, "1" ) == 0;
        }();
        if( trace_placement && motion.step && s.gpu->reported_step != motion.step->at ) {
            s.gpu->reported_step = motion.step->at;
            SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: VRM visual travel yaw=%.1f, grid offset=(%.3f,%.3f)",
                         placement.heading, placement.offset[0], placement.offset[2] );
        }
        static const bool trace_secondary = [] {
            const char *value = std::getenv( "CDDA_FP3D_VRM_QA_SECONDARY" );
            return value && std::strcmp( value, "1" ) == 0;
        }();
        const float spring_displacement = s.gpu->secondary.spring_displacement();
        if( trace_secondary && !s.gpu->reported_secondary && spring_displacement > .004f ) {
            s.gpu->reported_secondary = true;
            SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: VRM simulated spring displacement %.5f m",
                         spring_displacement );
        }
        static const bool trace_face = [] {
            const char *value = std::getenv( "CDDA_FP3D_VRM_QA_FACE" );
            return value && std::strcmp( value, "1" ) == 0;
        }();
        if( trace_face ) {
            const bool blink = s.gpu->face.blink_amount() >= .75f;
            if( blink && !s.gpu->reported_blink ) {
                SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: VRM visual clock closed eyelids" );
            }
            s.gpu->reported_blink = blink;
            const auto angles = s.gpu->face.look_angles();
            const auto direction = []( const float angle ) { return angle > 10.f ? 1 : angle < -10.f ? -1 : 0; };
            const std::array<int, 2> gaze{ direction( angles[0] ), direction( angles[1] ) };
            if( s.gpu->reported_gaze != gaze ) {
                s.gpu->reported_gaze = gaze;
                SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: VRM LookAt QA: %s yaw=%.1f pitch=%.1f",
                             s.gpu->face.gaze_type(), angles[0], angles[1] );
            }
        }
        static const bool test_expression = [] {
            const char *value = std::getenv( "CDDA_FP3D_VRM_QA_EXPRESSION" );
            return value && std::strcmp( value, "1" ) == 0;
        }();
        if( test_expression && s.gpu->expressions.size() > 0 ) {
            const bool active = ( SDL_GetTicks() - s.gpu->pose_clock ) % 6000 >= 3000;
            s.gpu->expressions.weight( "happy", active ? .7f : 0.f );
            s.gpu->expressions.weight( "blink", active ? 1.f : 0.f );
            s.gpu->expressions.weight( "aa", active ? .5f : 0.f );
            if( s.gpu->reported_expression != active ) {
                s.gpu->reported_expression = active;
                SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: VRM expression QA: %s",
                             active ? "mixed" : "neutral" );
            }
        }
        if( !s.gpu->update_pose( avatar ) ) {
            SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "fp3d: VRM pose update failed: %s", SDL_GetError() );
            avatar.reset_pose();
            s.gpu->secondary.reset();
        } else {
            ++s.gpu->poses;
        }
    }
    return s.gpu != nullptr;
}

void player_renderer::reload_selection()
{
    state_->reload = true;
}

bool player_renderer::selection_ready() const
{
    return state_->gpu && state_->selection == state_->ready_selection;
}

const std::string &player_renderer::load_error() const
{
    return state_->models.load_error();
}

float player_renderer::rest_height() const
{
    return state_->gpu ? state_->gpu->height : 1.7f;
}

const model *player_renderer::active_resource() const
{
    const auto *avatar = state_->models.active();
    return avatar ? avatar->resource().get() : nullptr;
}

player_frame_stamp player_renderer::frame_stamp() const
{
    const auto &gpu = state_->gpu;
    return gpu ? player_frame_stamp{ gpu->pose_clock, gpu->poses } : player_frame_stamp{};
}

void player_renderer::reset_playback()
{
    auto &s = *state_;
    s.playback = player_playback{};
    s.reported_game_action.reset();
    s.reported_death_end = false;
    if( s.gpu ) {
        s.gpu->transition_pose.clear();
        s.gpu->secondary.reset();
        s.gpu->reported_secondary = false;
    }
    if( auto *avatar = s.models.active() ) {
        if( s.gpu ) {
            s.gpu->restore_view_pose( *avatar );
            s.gpu->stride_yaw = 0.f;
        }
        avatar->reset_pose();
        if( s.gpu ) {
            s.gpu->face = facial_motion{};
            s.gpu->face.initialize( *avatar->resource(), s.gpu->expressions,
                                    static_cast<unsigned>( SDL_GetTicks() ) );
        }
    }
}

bool player_renderer::has_transparent_materials() const
{
    return state_->gpu && !state_->gpu->transparent.empty();
}

bool player_renderer::draw( SDL_GPUCommandBuffer *commands, SDL_GPURenderPass *pass,
                            const fp3d_gpu_camera_math::matrix4 &camera, fp3d_gpu::directional_light light,
                            const fp3d_gpu::atmosphere_uniforms &atmosphere, const fp3d_gpu::shadow_maps &shadows,
                            const vec3 &position, const bool transparent,
                            const std::function<bool( float )> &draw_world_behind,
                            SDL_GPUTextureFormat color_format, bool outline_only )
{
    auto &s = *state_;
    auto &gpu = *s.gpu;
    const auto &model = *s.models.active()->resource();
    auto &ranges = transparent ? gpu.transparent : gpu.opaque;
    auto render_origin = position;
    add_scaled( render_origin, gpu.placement.offset, 1.f );
    const auto depth = [&]( const draw_range &draw ) {
        const auto x = draw.center[0] * gpu.facing_cosine - draw.center[2] * gpu.facing_sine;
        const auto z = draw.center[0] * gpu.facing_sine + draw.center[2] * gpu.facing_cosine;
        const float scale = gpu.display.scale;
        return camera.transform( x * scale + render_origin[0], draw.center[1] * scale + render_origin[1],
                                 z * scale + render_origin[2] )[3];
    };
    if( transparent ) {
        std::sort( ranges.begin(), ranges.end(), [&]( const draw_range &a, const draw_range &b ) {
            if( a.pipeline / 3 != b.pipeline / 3 ) {
                return a.pipeline / 3 < b.pipeline / 3;
            }
            if( a.render_queue != b.render_queue ) {
                return a.render_queue < b.render_queue;
            }
            const float az = depth( a );
            const float bz = depth( b );
            return az == bz ? a.instance < b.instance : az > bz;
        } );
    }
    std::copy( render_origin.begin(), render_origin.end(), light.direct_and_padding.begin() + 1 );
    const float seconds = gpu.appearance_time;
    const auto draw = [&]( const draw_range &range, bool outline ) {
        const auto uniforms = gpu.draw_uniforms( range, seconds, outline );
        const auto &outline_info = uniforms.outline_mode_width_distance_pass;
        if( outline && ( !gpu.display.outline || outline_info[0] == 0 || outline_info[1] <= 0 ) ) {
            return true;
        }
        const auto texture = [&]( const texture_slot slot ) -> SDL_GPUTextureSamplerBinding {
            return gpu.texture( model, range, slot );
        };
        const auto base = texture( base_slot );
        const unsigned pipeline = outline ? ( transparent ? 10 : 9 ) : range.pipeline;
        if( !s.ensure_pipeline( pipeline, color_format ) ||
            !s.pipelines.at( color_format )[pipeline].bind( commands, pass, base.texture, camera, gpu.instances.get(),
                                        light, atmosphere, shadows, nullptr, nullptr, base.sampler ) ) {
            return false;
        }
        const SDL_GPUTextureSamplerBinding fragment_textures[] = { texture( normal_slot ), texture( shade_slot ),
            texture( shift_slot ), texture( emission_slot ), texture( matcap_slot ), texture( rim_slot ),
            texture( animation_slot ) };
        SDL_BindGPUFragmentSamplers( pass, 5, fragment_textures, std::size( fragment_textures ) );
        return gpu.draw_geometry( commands, pass, model, range, uniforms );
    };
    if( outline_only ) {
        return std::all_of( ranges.begin(), ranges.end(), [&]( const draw_range &range ) {
            return draw( range, true );
        } );
    }
    for( const auto &range : ranges ) {
        // World alpha uses queue offset zero. Explicit offsets take precedence over depth.
        if( transparent && range.pipeline >= 6 && range.render_queue >= 0 && draw_world_behind ) {
            const float sort_depth = range.render_queue == 0 ? depth( range ) :
                                     -std::numeric_limits<float>::infinity();
            if( !draw_world_behind( sort_depth ) ) {
                return false;
            }
        }
        if( ( transparent && !draw( range, true ) ) || !draw( range, false ) ) {
            return false;
        }
    }
    if( !transparent ) {
        for( const auto &range : ranges ) {
            if( !draw( range, true ) ) {
                return false;
            }
        }
    }
    if( !ranges.empty() && !s.reported_draw ) {
        s.reported_draw = true;
        SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: VRM player drawn in native world depth" );
    }
    return true;
}

bool player_renderer::draw_shadow( SDL_GPUCommandBuffer *commands, SDL_GPURenderPass *pass,
                                   const fp3d_gpu_camera_math::matrix4 &camera, const vec3 &position )
{
    auto &s = *state_;
    if( !s.gpu || !s.shadow_pipeline.ready() ) {
        return true;
    }
    auto &gpu = *s.gpu;
    const auto &resource = *s.models.active()->resource();
    auto origin = position;
    add_scaled( origin, gpu.placement.offset, 1.f );
    fp3d_gpu::directional_light light;
    std::copy( origin.begin(), origin.end(), light.direct_and_padding.begin() + 1 );
    const float seconds = gpu.appearance_time;
    for( const auto *ranges : { &gpu.opaque, &gpu.transparent } ) {
        for( const auto &range : *ranges ) {
            const auto base = gpu.texture( resource, range, base_slot );
            if( !s.shadow_pipeline.bind( commands, pass, base.texture, camera, gpu.instances.get(),
                                         light, {}, {}, nullptr, nullptr, base.sampler ) ) {
                return false;
            }
            const auto mask = gpu.texture( resource, range, animation_slot );
            SDL_BindGPUFragmentSamplers( pass, 1, &mask, 1 );
            if( !gpu.draw_geometry( commands, pass, resource, range, gpu.draw_uniforms( range, seconds, false ) ) ) {
                return false;
            }
        }
    }
    if( !gpu.reported_shadow ) {
        gpu.reported_shadow = true;
        SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: VRM animated silhouette drawn into native shadow depth" );
    }
    return true;
}

bool player_renderer::prepare_iris_geometry( SDL_GPUCommandBuffer *commands, const vec3 &position,
        Uint32 packed_light )
{
    auto &s = *state_;
    if( !s.gpu || !commands ) {
        return false;
    }
    if( !s.iris_compute_attempted ) {
        s.iris_compute_attempted = true;
        SDL_GPUComputePipelineCreateInfo info{};
        info.code = fp3d_gpu_shader_bytes::vrm_iris_compute;
        info.code_size = sizeof( fp3d_gpu_shader_bytes::vrm_iris_compute );
        info.entrypoint = "main";
        info.format = SDL_GPU_SHADERFORMAT_DXBC;
        info.num_readonly_storage_buffers = 4;
        info.num_readwrite_storage_buffers = 3;
        info.num_uniform_buffers = 1;
        info.threadcount_x = 64;
        info.threadcount_y = info.threadcount_z = 1;
        s.iris_compute = SDL_CreateGPUComputePipeline( s.device, &info );
    }
    if( !s.iris_compute ) {
        return false;
    }
    auto &gpu = *s.gpu;
    static const std::array<image_rgba, 2> neutral{ {
            { 1, 1, { 127, 127, 255, 255 } }, { 1, 1, { 0, 0, 0, 0 } }
        } };
    for( size_t i = 0; i < gpu.iris_neutral_pbr.size(); ++i ) {
        auto &texture = gpu.iris_neutral_pbr[i];
        if( !texture ) {
            texture = upload_image( s.device, neutral[i] );
            if( !texture ) {
                return false;
            }
        }
    }
    using native_vertex = fp3d_geometry::vertex;
    static_assert( sizeof( native_vertex ) == 48 && offsetof( native_vertex, normal ) == 12 &&
                   offsetof( native_vertex, uv ) == 24 && offsetof( native_vertex, color ) == 32 );
    const std::array<Uint32, 3> sizes{ static_cast<Uint32>( gpu.vertex_count * sizeof( native_vertex ) ),
                                     gpu.vertex_count * 4, gpu.instance_count * 4 };
    std::array<SDL_GPUStorageBufferReadWriteBinding, 3> writes{};
    for( unsigned i = 0; i < writes.size(); ++i ) {
        auto &buffer = gpu.iris_streams[i];
        if( !buffer ) {
            SDL_GPUBufferCreateInfo info{};
            info.usage = SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE | SDL_GPU_BUFFERUSAGE_VERTEX;
            info.size = sizes[i];
            buffer = SDL_CreateGPUBuffer( s.device, &info );
            if( !buffer ) {
                return false;
            }
        }
        writes[i].buffer = buffer;
        writes[i].cycle = true;
    }
    auto *pass = SDL_BeginGPUComputePass( commands, nullptr, 0, writes.data(), writes.size() );
    if( !pass ) {
        return false;
    }
    SDL_BindGPUComputePipeline( pass, s.iris_compute );
    SDL_GPUBuffer *inputs[] = { gpu.geometry.vertex_buffer(), gpu.pose_buffer.get(), gpu.morph_deltas.get(),
                                gpu.morph_buffer.get() };
    SDL_BindGPUComputeStorageBuffers( pass, 0, inputs, std::size( inputs ) );
    auto origin = position;
    add_scaled( origin, gpu.placement.offset, 1.f );
    struct uniforms {
        std::array<Uint32, 4> vertex_range_uv_and_color;
        vec4 origin_and_uv_rotation;
        vec4 uv_offset_scale;
        vec4 material_color;
        vec4 body_heading;
        std::array<Uint32, 4> light_and_instance;
    };
    static_assert( sizeof( uniforms ) == 96 );
    for( const auto *ranges : { &gpu.opaque, &gpu.transparent } ) {
        for( const auto &range : *ranges ) {
            const auto &material = gpu.expression_materials[range.material];
            const auto &uv = material.texture_transform[base_slot];
            const auto channel = static_cast<Uint32>( uv.rotation_coord_strength_enabled[1] );
            const uniforms data{ { range.first_vertex, range.vertex_count, channel, material.flags[0] == 0.f },
                { origin[0], origin[1], origin[2], uv.rotation_coord_strength_enabled[0] }, uv.offset_scale,
                material.base, { gpu.facing_cosine, gpu.facing_sine, gpu.display.scale, 0.f },
                { packed_light, range.instance, 0, 0 } };
            SDL_PushGPUComputeUniformData( commands, 0, &data, sizeof( data ) );
            SDL_DispatchGPUCompute( pass, ( range.vertex_count + 63 ) / 64, 1, 1 );
        }
    }
    SDL_EndGPUComputePass( pass );
    return true;
}

std::vector<iris_draw> player_renderer::iris_draws( bool transparent ) const
{
    const auto &s = *state_;
    std::vector<iris_draw> result;
    if( !s.gpu || !s.gpu->iris_streams[2] ) {
        return result;
    }
    const auto &gpu = *s.gpu;
    const auto &resource = *s.models.active()->resource();
    const auto &ranges = transparent ? gpu.transparent : gpu.opaque;
    result.reserve( ranges.size() );
    for( const auto &range : ranges ) {
        fp3d_gpu::indexed_draw draw( &gpu.geometry, range.first_index, range.count, range.instance, 1,
                                     gpu.instances.get() );
        draw.vertex_override = gpu.iris_streams[0];
        draw.vertex_override_bytes = gpu.vertex_count * sizeof( fp3d_geometry::vertex );
        draw.tangent_override = gpu.iris_streams[1];
        draw.instance_light = gpu.iris_streams[2];
        const auto cutoff = transparent ? .5f :
                            range.mask ? gpu.expression_materials[range.material].rim_power_lift_cutoff_alpha[2] : 0.f;
        const auto &uv = gpu.expression_materials[range.material].texture_transform;
        const auto &base = uv[base_slot];
        const auto &normal = uv[normal_slot];
        const bool matching_normal_uv = normal.rotation_coord_strength_enabled[2] == 1.f &&
                                        normal.offset_scale == base.offset_scale &&
                                        normal.rotation_coord_strength_enabled[0] == base.rotation_coord_strength_enabled[0] &&
                                        normal.rotation_coord_strength_enabled[1] == base.rotation_coord_strength_enabled[1];
        const SDL_GPUTextureSamplerBinding neutral_normal{ gpu.iris_neutral_pbr[0], gpu.default_sampler };
        const SDL_GPUTextureSamplerBinding neutral_specular{ gpu.iris_neutral_pbr[1], gpu.default_sampler };
        result.push_back( { draw, gpu.texture( resource, range, base_slot ),
                            matching_normal_uv ? gpu.texture( resource, range, normal_slot ) : neutral_normal,
                            neutral_specular, cutoff } );
    }
    return result;
}

} // namespace fp3d_vrm
