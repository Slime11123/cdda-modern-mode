#include "fp3d_player_renderer.h"

#include <SDL3/SDL_filesystem.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <future>
#include <iterator>
#include <limits>
#include <map>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <type_traits>
#include <utility>
#include <variant>

#include "fp3d_iris_tangents.h"
#include "fp3d_mmd_actions.h"
#include "fp3d_player_model_loader.h"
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

namespace fp3d_player_model
{
using namespace fp3d_vrm;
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

struct prepared_mmd_player {
    struct clip_duration {
        float duration = 0.f;
    };

    prepared_mmd_player( std::shared_ptr<const model> resource,
                         std::shared_ptr<const retargeted_animations> shared, vmd_actions custom ) :
        player( std::move( resource ), std::move( shared ), std::move( custom ) ) {
        for( unsigned i = 0; i < clips.size(); ++i ) {
            clips[i].duration = player.duration( static_cast<player_action>( i ) );
        }
    }

    mmd_action_player player;
    std::array<clip_duration, player_action_names.size()> clips;
    std::optional<player_action> logged_action;
    bool logged_blink = false;
    unsigned logged_physics_frames = 0;
    float physics_time = 0.f;
};

struct render_model {
    std::shared_ptr<const model> resource;
    std::string cache_key;
    vmd_actions mmd_actions;
    std::shared_ptr<const animation_library> animations;
    std::shared_ptr<const retargeted_animations> retargeted;
    std::shared_ptr<const retargeted_activities> activities;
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
    const auto hips_node = resource.humanoid.find( "hips" );
    const auto hips = hips_node == resource.humanoid.end() ? vec3{} :
                      transform_point( nodes.at( hips_node->second ), {} );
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
            if( !resource.pmx && weights.size() != draw.morphs.size() ) {
                throw std::runtime_error( "Invalid VRM mesh morph weights" );
            }
            const auto &material = draw.material ? resource.materials[*draw.material] : default_material;
            const auto first_vertex = static_cast<Uint32>( result.vertices.size() );
            const auto first_index = static_cast<Uint32>( result.indices.size() );
            const auto instance = static_cast<Uint32>( result.instances.size() );
            auto sparse = draw.sparse_morphs.begin();
            for( std::size_t i = 0; i < draw.vertices.size(); ++i ) {
                const auto &input = draw.vertices[i];
                skin_vertex output;
                output.position = input.position;
                output.normal = input.normal;
                output.uv = input.uv;
                output.color = input.color;
                output.pmx_skin_mode = input.pmx_skin_mode;
                output.sdef_center = input.sdef_center;
                output.sdef_half_delta = input.sdef_half_delta;
                if( draw.tangents && material.base.tex_coord == 0 ) {
                    output.tangent = input.tangent;
                    // The Iris bitangent uses cross(T, N); glTF uses cross(N, T).
                    output.tangent[3] = -output.tangent[3];
                }
                output.morph_range[0] = static_cast<std::uint32_t>( result.morph_deltas.size() );
                for( std::size_t j = 0; j < draw.morphs.size(); ++j ) {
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
                while( sparse != draw.sparse_morphs.end() && sparse->vertex == i ) {
                    constexpr std::size_t max_gpu_morph_deltas = 4000000;
                    if( result.morph_deltas.size() == max_gpu_morph_deltas ) {
                        throw std::runtime_error( "PMX exceeds the GPU morph target budget" );
                    }
                    result.morph_deltas.push_back( { *morph_offsets[index] + sparse->weight, sparse->position,
                                                   {}, {}, sparse->uv, sparse->uv_channel } );
                    ++sparse;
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
    if( resource.pmx_rig ) {
        default_weights.resize( default_weights.size() + 7 * resource.pmx_rig->soft_vertices.size() );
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

using model_load_result = std::variant<std::shared_ptr<const render_model>, std::string>;

constexpr std::size_t resident_asset_bytes = 384 * 1024 * 1024;

std::size_t static_player_bytes( const render_model &model )
{
    std::size_t bytes = model.vertices.size() * sizeof( skin_vertex ) +
                        model.indices.size() * sizeof( std::uint32_t ) +
                        model.morph_deltas.size() * sizeof( vertex_morph_delta );
    for( const auto &image : model.resource->images ) {
        bytes += image.rgba.size();
    }
    return bytes;
}

std::size_t resident_player_bytes( const render_model &prepared )
{
    constexpr std::size_t pose_and_metadata_allowance = 16 * 1024 * 1024;
    if( prepared.resource->pmx ) {
        return 2 * static_player_bytes( prepared ) + pose_and_metadata_allowance;
    }
    const auto allocation = []( const auto &values ) {
        return values.capacity() * sizeof( typename std::decay_t<decltype( values )>::value_type );
    };
    std::size_t bytes = pose_and_metadata_allowance + allocation( prepared.vertices ) +
                        allocation( prepared.indices ) + allocation( prepared.morph_deltas );
    for( const auto &image : prepared.resource->images ) {
        // The prepared model and live instances reference the same decoded pixels.
        bytes += allocation( image.rgba );
    }
    for( const auto &source : prepared.resource->meshes ) {
        for( const auto &draw : source.primitives ) {
            bytes += allocation( draw.vertices ) + allocation( draw.indices ) + allocation( draw.morphs );
            for( const auto &target : draw.morphs ) {
                bytes += allocation( target.positions ) + allocation( target.normals ) + allocation( target.tangents );
            }
        }
    }
    return bytes;
}

// The loading worker owns this cache. The renderer only borrows immutable assets.
class resident_player_assets
{
    public:
        std::shared_ptr<const render_model> find( const std::string &key ) {
            const auto known = std::find_if( entries_.begin(), entries_.end(), [&]( const entry &item ) {
                return item.model->cache_key == key;
            } );
            if( key.empty() || known == entries_.end() ) {
                return nullptr;
            }
            auto shared = known->model;
            std::rotate( known, std::next( known ), entries_.end() );
            return shared;
        }

        std::shared_ptr<const render_model> publish( render_model model ) {
            if( auto existing = find( model.cache_key ) ) {
                return existing;
            }
            auto shared = std::make_shared<const render_model>( std::move( model ) );
            const auto bytes = resident_player_bytes( *shared );
            const bool fits = !shared->cache_key.empty() && bytes <= resident_asset_bytes;
            if( fits ) {
                while( !entries_.empty() && ( entries_.size() >= 3 || bytes_ + bytes > resident_asset_bytes ) ) {
                    bytes_ -= entries_.front().bytes;
                    entries_.erase( entries_.begin() );
                }
                entries_.push_back( { shared, bytes } );
                bytes_ += bytes;
            }
            if( std::getenv( "CDDA_FP3D_PLAYER_FRAME_QA" ) ) {
                SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: prepared player residence (accepted=%d, %llu bytes, %u models)",
                             fits, static_cast<unsigned long long>( bytes ), static_cast<unsigned>( entries_.size() ) );
            }
            return shared;
        }

    private:
        struct entry {
            std::shared_ptr<const render_model> model;
            std::size_t bytes;
        };
        std::vector<entry> entries_;
        std::size_t bytes_ = 0;
};

enum class model_load_priority { preload, preview, live };

struct model_load_job {
    std::filesystem::path root;
    std::filesystem::path cache;
    std::uint64_t cache_limit = default_cache_limit;
    std::string selection;
    model_load_priority priority = model_load_priority::preload;
    bool canceled = false;
    bool populate_disk = false;
    std::promise<model_load_result> completed;
    std::shared_future<model_load_result> result = completed.get_future().share();
};

struct bundled_animations {
    std::shared_ptr<const animation_library> library;
    std::string error;
    std::array<std::optional<activity_animation_bank>, activity_banks.size()> activities;
};

const bundled_animations &read_bundled_animations( const std::filesystem::path &base )
{
    // All instances share one immutable copy of the bundled actions per process.
    static const bundled_animations result = [&]() {
        bundled_animations actions;
        const auto directory = base / "playeranimations";
        try {
            const file_io::read_file file( directory / animation_bundle_file, 28, animation_bundle_bytes );
            actions.library = std::make_shared<const animation_library>(
                                  load_player_animations( file.read( 0, file.size() ) ) );
        } catch( const std::exception &error ) {
            actions.error = error.what();
        }
        std::size_t clips = 0;
        for( std::size_t bank = 0; bank < activity_banks.size(); ++bank ) {
            const auto name = activity_banks[bank].file;
            try {
                const file_io::read_file file( directory / name, 28, animation_bundle_bytes );
                actions.activities[bank] = load_activity_animations( file.read( 0, file.size() ), bank );
                clips += actions.activities[bank]->clips.size();
            } catch( const std::exception &error ) {
                SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "fp3d: player activities unavailable from %s: %s",
                             name.data(), error.what() );
            }
        }
        SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: loaded %zu shared player activity animations", clips );
        return actions;
    }();
    return result;
}

std::unique_ptr<retargeted_activities> bind_activities( const model &resource,
        const bundled_animations &actions, const std::filesystem::path &cache )
{
    auto result = std::make_unique<retargeted_activities>();
    const auto started = std::chrono::steady_clock::now();
    unsigned count = 0;
    unsigned hits = 0;
    for( std::size_t i = 0; i < actions.activities.size(); ++i ) {
        if( !actions.activities[i] ) {
            continue;
        }
        try {
            auto cached = load_cached_activities( cache, resource, *actions.activities[i], activity_banks[i].first );
            auto &bank = cached.resource;
            hits += cached.disk_hit;
            const auto first = static_cast<unsigned>( activity_banks[i].first );
            for( std::size_t clip = 0; clip < bank.clips.size(); ++clip ) {
                result->durations[first + clip] = bank.clips[clip].duration;
            }
            count += bank.clips.size();
            result->banks[i] = std::move( bank );
        } catch( const std::exception &error ) {
            SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "fp3d: player activity retarget fallback: %s",
                         error.what() );
        }
    }
    if( count == 0 ) {
        return nullptr;
    }
    SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: %u player activity clips prepared in %.3f ms (%u cached banks)",
                 count, std::chrono::duration<double, std::milli>(
                     std::chrono::steady_clock::now() - started ).count(), hits );
    return result;
}

model_load_result load_selection( const model_load_job &job, resident_player_assets &resident,
                                  const std::function<void()> &checkpoint )
{
    try {
        checkpoint();
        model_catalog catalog( job.root, job.cache );
        auto resource = load_selected_model( catalog, job.selection, job.cache, job.populate_disk );
        checkpoint();
        const auto &actions = read_bundled_animations( job.root.parent_path() );
        std::string motion_fingerprint;
        const auto motions = read_vmd_actions( catalog, job.selection, &motion_fingerprint, job.cache,
                             job.populate_disk );
        const auto key = resource->content_hash.empty() ? std::string{} :
                         resource->content_hash + motion_fingerprint;
        const auto verify_selection = [&]() {
            checkpoint();
            catalog.verify_model( job.selection );
        };
        if( auto prepared = resident.find( key ); prepared && !job.populate_disk ) {
            verify_selection();
            SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: prepared player model memory cache hit" );
            return prepared;
        }
        checkpoint();
        if( !job.cache.empty() && !resource->pmx ) {
            try {
                static_cast<void>( catalog.read_thumbnail( job.selection ) );
            } catch( const std::runtime_error & ) {
                // The optional thumbnail can be regenerated on the next refresh.
            }
        }
        auto prepared = prepare_model( resource );
        prepared.cache_key = key;
        checkpoint();
        prepared.activities = bind_activities( *resource, actions, job.cache );
        checkpoint();
        if( resource->pmx ) {
            if( actions.library ) {
                try {
                    const auto started = std::chrono::steady_clock::now();
                    auto bound = load_cached_animations( job.cache, *resource, *actions.library );
                    prepared.retargeted = std::make_shared<const retargeted_animations>( std::move( bound.resource ) );
                    prepared.retarget_time_ms = std::chrono::duration<double, std::milli>(
                                                    std::chrono::steady_clock::now() - started ).count();
                    prepared.retarget_disk_hit = bound.disk_hit;
                } catch( const std::exception &error ) {
                    SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "fp3d: PMX public action fallback: %s", error.what() );
                }
            }
            verify_selection();
            prepared.mmd_actions = motions;
            return resident.publish( std::move( prepared ) );
        }
        prepared.animations = actions.library;
        prepared.animation_error = actions.error;
        if( actions.library ) {
            try {
                const auto started = std::chrono::steady_clock::now();
                auto retargeted = load_cached_animations( job.cache, *prepared.resource, *actions.library );
                const auto overlays = apply_vmd_actions( motions,
                                      *prepared.resource, retargeted.resource );
                if( overlays ) {
                    SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: VRM actions retargeted from %u VMD clips", overlays );
                }
                prepared.retarget_time_ms = std::chrono::duration<double, std::milli>(
                                                std::chrono::steady_clock::now() - started ).count();
                prepared.retarget_disk_hit = retargeted.disk_hit;
                prepared.retargeted = std::make_shared<const retargeted_animations>( std::move( retargeted.resource ) );
            } catch( const std::exception &error ) {
                prepared.animation_error = error.what();
            }
        }
        verify_selection();
        return resident.publish( std::move( prepared ) );
    } catch( const std::exception &error ) {
        return std::string( error.what() );
    }
}

class model_loader
{
    public:
        model_loader() : worker_( [this]() { run(); } ) {}

        ~model_loader() {
            {
                const std::lock_guard lock( mutex_ );
                stopping_ = true;
            }
            pending_work_.notify_one();
            worker_.join();
        }

        std::shared_ptr<model_load_job> request( const std::filesystem::path &root,
                const std::filesystem::path &cache, const std::string &selection,
                model_load_priority priority, bool refresh, bool populate_disk ) {
            const std::lock_guard lock( mutex_ );
            const auto expired = std::remove_if( jobs_.begin(), jobs_.end(), [&]( const auto &known ) {
                const auto job = known.lock();
                return !job || ( refresh && job->root == root && job->cache == cache &&
                                 job->selection == selection );
            } );
            jobs_.erase( expired, jobs_.end() );
            if( !refresh ) {
                for( const auto &known : jobs_ ) {
                    auto job = known.lock();
                    if( job && !job->canceled && job->root == root && job->cache == cache &&
                        job->selection == selection ) {
                        job->priority = std::max( job->priority, priority );
                        return job;
                    }
                }
            }
            auto job = std::make_shared<model_load_job>();
            job->root = root;
            job->cache = cache;
            job->cache_limit = game_cache_limit();
            job->selection = selection;
            job->priority = priority;
            job->populate_disk = populate_disk && !cache.empty();
            jobs_.push_back( job );
            pending_.push_back( job );
            pending_work_.notify_one();
            return job;
        }

        void promote( const std::shared_ptr<model_load_job> &job, model_load_priority priority ) {
            const std::lock_guard lock( mutex_ );
            job->priority = std::max( job->priority, priority );
        }

    private:
        void run() {
            for( ;; ) {
                std::shared_ptr<model_load_job> job;
                {
                    std::unique_lock lock( mutex_ );
                    pending_work_.wait( lock, [&]() { return stopping_ || !pending_.empty(); } );
                    if( stopping_ ) {
                        return;
                    }
                    pending_.erase( std::remove_if( pending_.begin(), pending_.end(),
                    []( const auto &entry ) { return entry.expired(); } ), pending_.end() );
                    auto selected = pending_.end();
                    for( auto it = pending_.begin(); it != pending_.end(); ++it ) {
                        auto next = it->lock();
                        if( next && ( !job || next->priority > job->priority ) ) {
                            job = std::move( next );
                            selected = it;
                        }
                    }
                    if( !job ) {
                        continue;
                    }
                    pending_.erase( selected );
                }
                const auto checkpoint = [&]() {
                    const std::lock_guard lock( mutex_ );
                    if( stopping_ || job.use_count() == 1 ) {
                        job->canceled = true;
                        throw std::runtime_error( "Player model load was superseded" );
                    }
                };
                auto result = load_selection( *job, resident_, checkpoint );
                if( !job->cache.empty() ) {
                    try {
                        manage_disk_cache( job->cache, cache_operation::trim, job->cache_limit );
                    } catch( const std::exception & ) {
                        // Cache maintenance must not affect model availability.
                    }
                }
                job->completed.set_value( std::move( result ) );
            }
        }

        std::mutex mutex_;
        std::condition_variable pending_work_;
        std::vector<std::weak_ptr<model_load_job>> jobs_;
        std::vector<std::weak_ptr<model_load_job>> pending_;
        resident_player_assets resident_;
        bool stopping_ = false;
        std::thread worker_;
};

std::shared_ptr<model_loader> shared_model_loader()
{
    static std::mutex mutex;
    static std::weak_ptr<model_loader> previous;
    const std::lock_guard lock( mutex );
    if( auto loader = previous.lock() ) {
        return loader;
    }
    auto loader = std::make_shared<model_loader>();
    previous = loader;
    return loader;
}

SDL_GPUSamplerAddressMode address_mode( const int mode )
{
    return mode == 10497 ? SDL_GPU_SAMPLERADDRESSMODE_REPEAT : mode == 33648 ?
           SDL_GPU_SAMPLERADDRESSMODE_MIRRORED_REPEAT : SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
}

SDL_GPUSampler *make_sampler( SDL_GPUDevice *device, const texture_sampler &value, bool mipmaps = false )
{
    SDL_GPUSamplerCreateInfo info{};
    info.min_filter = value.min_filter == 9728 || value.min_filter == 9984 || value.min_filter == 9986 ?
                      SDL_GPU_FILTER_NEAREST : SDL_GPU_FILTER_LINEAR;
    info.mag_filter = value.mag_filter == 9728 ? SDL_GPU_FILTER_NEAREST : SDL_GPU_FILTER_LINEAR;
    info.address_mode_u = address_mode( value.wrap_s );
    info.address_mode_v = address_mode( value.wrap_t );
    info.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    if( mipmaps ) {
        info.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR;
        info.max_lod = 12.f;
    }
    return SDL_CreateGPUSampler( device, &info );
}

constexpr Uint32 frame_upload_bytes = 4 * 1024 * 1024;
constexpr Uint32 texture_upload_bytes = 8 * 1024 * 1024;

SDL_GPUTexture *create_image( SDL_GPUDevice *device, const image_rgba &image, bool mipmaps )
{
    SDL_GPUTextureCreateInfo info{};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    info.width = image.width;
    info.height = image.height;
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    if( mipmaps ) {
        for( Uint32 edge = std::max( image.width, image.height ); edge > 1; edge /= 2 ) {
            ++info.num_levels;
        }
        if( info.num_levels > 1 ) {
            info.usage |= SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
        }
    }
    return SDL_CreateGPUTexture( device, &info );
}

bool upload_image_rows( SDL_GPUDevice *device, SDL_GPUTransferBuffer *transfer, SDL_GPUTexture *texture,
                        const image_rgba &image, Uint32 first_row, Uint32 rows, bool mipmaps )
{
    const auto row_bytes = image.width * 4;
    auto *pixels = SDL_MapGPUTransferBuffer( device, transfer, true );
    if( pixels ) {
        std::memcpy( pixels, image.rgba.data() + first_row * row_bytes, rows * row_bytes );
        SDL_UnmapGPUTransferBuffer( device, transfer );
    }
    bool uploaded = false;
    if( auto *commands = pixels ? SDL_AcquireGPUCommandBuffer( device ) : nullptr ) {
        if( auto *copy = SDL_BeginGPUCopyPass( commands ) ) {
            const SDL_GPUTextureTransferInfo source{ transfer, 0, image.width, rows };
            SDL_GPUTextureRegion destination{};
            destination.texture = texture;
            destination.y = first_row;
            destination.w = image.width;
            destination.h = rows;
            destination.d = 1;
            SDL_UploadToGPUTexture( copy, &source, &destination, false );
            SDL_EndGPUCopyPass( copy );
            if( mipmaps && first_row + rows == image.height && std::max( image.width, image.height ) > 1 ) {
                SDL_GenerateMipmapsForGPUTexture( commands, texture );
            }
            uploaded = SDL_SubmitGPUCommandBuffer( commands );
        } else {
            SDL_CancelGPUCommandBuffer( commands );
        }
    }
    return uploaded;
}

SDL_GPUTexture *upload_image( SDL_GPUDevice *device, const image_rgba &image )
{
    auto *texture = create_image( device, image, false );
    if( texture ) {
        const SDL_GPUTransferBufferCreateInfo info{ SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD,
                                                   static_cast<Uint32>( image.rgba.size() ), 0 };
        auto *transfer = SDL_CreateGPUTransferBuffer( device, &info );
        const bool uploaded = transfer && upload_image_rows( device, transfer, texture, image, 0,
                              image.height, false );
        if( transfer ) {
            SDL_ReleaseGPUTransferBuffer( device, transfer );
        }
        if( !uploaded ) {
            SDL_ReleaseGPUTexture( device, texture );
            return nullptr;
        }
    }
    return texture;
}

template<typename Record>
bool submit_model_copy( SDL_GPUDevice *device, Record &&record )
{
    auto *commands = SDL_AcquireGPUCommandBuffer( device );
    if( !commands ) {
        return false;
    }
    auto *copy = SDL_BeginGPUCopyPass( commands );
    if( !copy ) {
        SDL_CancelGPUCommandBuffer( commands );
        return false;
    }
    const bool recorded = record( copy );
    SDL_EndGPUCopyPass( copy );
    if( !recorded ) {
        SDL_CancelGPUCommandBuffer( commands );
        return false;
    }
    return SDL_SubmitGPUCommandBuffer( commands );
}

struct gpu_model_assets {
    explicit gpu_model_assets( SDL_GPUDevice *device ) : device( device ) {}
    ~gpu_model_assets() {
        if( texture_transfer ) {
            SDL_ReleaseGPUTransferBuffer( device, texture_transfer );
        }
        for( auto *image : images ) {
            SDL_ReleaseGPUTexture( device, image );
        }
        if( image_in_upload ) {
            SDL_ReleaseGPUTexture( device, image_in_upload );
        }
        for( auto *sampler : samplers ) {
            SDL_ReleaseGPUSampler( device, sampler );
        }
        if( white ) {
            SDL_ReleaseGPUTexture( device, white );
        }
        if( default_sampler ) {
            SDL_ReleaseGPUSampler( device, default_sampler );
        }
    }

    bool upload_geometry( const render_model &value ) {
        if( geometry.index_count() == 0 && !geometry.initialize_batched( device, value.vertices,
                value.indices, SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ, frame_upload_bytes ) ) {
            return false;
        }
        if( !geometry.stage_batched( value.vertices.data(), value.indices.data() ) ) {
            return false;
        }
        return submit_model_copy( device, [&]( SDL_GPUCopyPass *copy ) { return geometry.record_batched( copy ); } );
    }

    bool upload_morph_deltas( const render_model &value ) {
        constexpr auto shader_reads = SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ |
                                      SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ;
        const auto bytes = static_cast<Uint32>( value.morph_deltas.size() * sizeof( vertex_morph_delta ) );
        if( !morph_deltas.get() && !morph_deltas.initialize( device, bytes, shader_reads, frame_upload_bytes ) ) {
            return false;
        }
        const auto size = std::min( morph_deltas.transfer_capacity(), bytes - morph_bytes_uploaded );
        const auto *deltas = reinterpret_cast<const Uint8 *>( value.morph_deltas.data() );
        if( !morph_deltas.stage( deltas + morph_bytes_uploaded, size, true ) ||
            !submit_model_copy( device, [&]( SDL_GPUCopyPass *copy ) {
            return morph_deltas.record( copy, morph_bytes_uploaded );
        } ) ) {
            return false;
        }
        morph_bytes_uploaded += size;
        return true;
    }

    SDL_GPUDevice *device;
    fp3d_gpu::indexed_mesh geometry;
    fp3d_gpu::upload_buffer morph_deltas;
    SDL_GPUTexture *white = nullptr;
    SDL_GPUTexture *image_in_upload = nullptr;
    SDL_GPUTransferBuffer *texture_transfer = nullptr;
    SDL_GPUSampler *default_sampler = nullptr;
    Uint32 texture_transfer_capacity = 0;
    Uint32 image_rows_uploaded = 0;
    Uint32 morph_bytes_uploaded = 0;
    std::vector<SDL_GPUTexture *> images;
    std::vector<SDL_GPUSampler *> samplers;
    bool ready = false;
    bool failed = false;
};

struct gpu_model {
    explicit gpu_model( SDL_GPUDevice *device, std::shared_ptr<gpu_model_assets> assets ) :
        device( device ), assets( std::move( assets ) ) {}
    ~gpu_model() {
        for( auto *image : iris_neutral_pbr ) {
            if( image ) {
                SDL_ReleaseGPUTexture( device, image );
            }
        }
        for( auto *buffer : iris_streams ) {
            if( buffer ) {
                SDL_ReleaseGPUBuffer( device, buffer );
            }
        }
    }

    bool upload_initial_streams( const render_model &value ) {
        vertex_count = static_cast<Uint32>( value.vertices.size() );
        instance_count = static_cast<Uint32>( value.instances.size() );
        const auto bytes = static_cast<Uint32>( value.instances.size() * sizeof( fp3d_gpu::mesh_instance ) );
        const auto pose_bytes = static_cast<Uint32>( value.palette.size() * sizeof( skin_matrices ) );
        const auto weight_bytes = static_cast<Uint32>( value.morph_weights.size() * sizeof( float ) );
        constexpr auto shader_reads = SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ |
                                      SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ;
        if( !instances.initialize( device, bytes, SDL_GPU_BUFFERUSAGE_VERTEX ) ||
            !instances.stage( value.instances.data(), bytes ) ||
            !pose_buffer.initialize( device, pose_bytes, shader_reads ) ||
            !pose_buffer.stage( value.palette.data(), pose_bytes ) ||
            !morph_buffer.initialize( device, weight_bytes, shader_reads ) ||
            !morph_buffer.stage( value.morph_weights.data(), weight_bytes ) ) {
            return false;
        }
        if( !submit_model_copy( device, [&]( SDL_GPUCopyPass *copy ) {
            return instances.record( copy ) && pose_buffer.record( copy ) && morph_buffer.record( copy );
        } ) ) {
            return false;
        }
        instances.release_transfer();
        return true;
    }

    bool update_pose( const instance &avatar ) {
        const auto &pose = avatar.pose();
        const bool pose_changed = applied_pose != pose;
        const bool morph_changed = applied_morph_weights != morph_weights;
        if( !pose_changed && !morph_changed ) {
            return true;
        }
        if( pose_changed ) {
            const auto &resource = *avatar.resource();
            try {
                const auto world = world_matrices( resource, &pose );
                if( head_node ) {
                    head_height = world[*head_node][13] + model_offset[1];
                }
                skin_palette( resource, bindings, world, model_offset, pose_palette );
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

    bool update_mmd_pose( const model &resource, const fp3d_mmd::rig_pose &evaluated ) {
        const float scale = resource.pmx_rig->meters_per_unit;
        for( std::size_t i = 0; i < evaluated.materials.size(); ++i ) {
            const auto &source = evaluated.materials[i];
            auto &uniforms = expression_materials[i];
            for( unsigned component = 0; component < source.diffuse.size(); ++component ) {
                uniforms.base[component] = source.diffuse[component] * source.texture_multiply[component];
                uniforms.base_add[component] = source.diffuse[component] * source.texture_add[component];
            }
            uniforms.pmx_sphere_multiply = source.sphere_multiply;
            uniforms.pmx_sphere_add = source.sphere_add;
            uniforms.pmx_toon_multiply = source.toon_multiply;
            uniforms.pmx_toon_add = source.toon_add;
            for( unsigned component = 0; component < 3; ++component ) {
                uniforms.outline_color_mix[component] = source.edge_color[component];
            }
            if( uniforms.outline_mode_width_distance_pass[0] != 0.f ) {
                uniforms.outline_mode_width_distance_pass[1] = std::clamp( source.edge_size * scale * .1f, 0.f, .025f );
            }
        }
        for( std::size_t i = 0; i < bindings.size(); ++i ) {
            const auto node = bindings[i].node;
            node_transform converted;
            if( node < evaluated.bones.size() ) {
                const auto &bone = evaluated.bones[node];
                converted.rotation = { -bone.rotation[0], -bone.rotation[1], bone.rotation[2], bone.rotation[3] };
                converted.translation = { bone.translation[0] * scale, bone.translation[1] * scale,
                                          -bone.translation[2] * scale };
            }
            const auto matrix = local_matrix( converted );
            if( head_node == node ) {
                head_height = transform_point( matrix, head_bind )[1] + model_offset[1];
            }
            for( unsigned row = 0; row < 3; ++row ) {
                const float direction = row == 1 ? 1.f : -1.f;
                auto &palette = pose_palette[i];
                palette.normal[row] = { direction * matrix[row], direction * matrix[row + 4],
                                        direction * matrix[row + 8], 0.f };
                palette.position[row] = palette.normal[row];
                palette.position[row][3] = direction * matrix[row + 12] + model_offset[row];
            }
        }
        const auto bytes = static_cast<Uint32>( pose_palette.size() * sizeof( skin_matrices ) );
        if( !pose_buffer.stage( pose_palette.data(), bytes, true ) ) {
            return false;
        }
        std::copy( evaluated.morph_weights.begin(), evaluated.morph_weights.end(), morph_weights.begin() );
        const auto soft_begin = std::max<std::size_t>( evaluated.morph_weights.size(), 1 );
        std::fill( morph_weights.begin() + soft_begin, morph_weights.end(), 0.f );
        for( const auto &vertex : evaluated.soft_vertices ) {
            auto output = morph_weights.begin() + soft_begin + 7 * vertex.slot;
            *output++ = 1.f;
            for( unsigned axis = 0; axis < 3; ++axis ) {
                const auto direction = axis == 0 ? -1.f : 1.f;
                output[axis] = direction * vertex.position[axis] * scale + model_offset[axis];
                output[axis + 3] = direction * vertex.normal[axis];
            }
        }
        const bool morph_changed = morph_weights != applied_morph_weights;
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
        const bool recorded = pose_buffer.record( copy, 0, true ) &&
                              ( !morph_changed || morph_buffer.record( copy, 0, true ) );
        SDL_EndGPUCopyPass( copy );
        if( !recorded ) {
            SDL_CancelGPUCommandBuffer( commands );
            return false;
        }
        if( !SDL_SubmitGPUCommandBuffer( commands ) ) {
            return false;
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
        return index ? SDL_GPUTextureSamplerBinding{ assets->images[resource.textures[*index].image],
                       assets->samplers[*index] } :
               SDL_GPUTextureSamplerBinding{ assets->white, assets->default_sampler };
    }

    bool draw_geometry( SDL_GPUCommandBuffer *commands, SDL_GPURenderPass *pass, const model &resource,
                        const draw_range &range, const material_uniforms &uniforms ) const {
        const SDL_GPUTextureSamplerBinding vertex_textures[] = { texture( resource, range, width_slot ),
            texture( resource, range, animation_slot ) };
        SDL_BindGPUVertexSamplers( pass, 0, vertex_textures, std::size( vertex_textures ) );
        SDL_PushGPUVertexUniformData( commands, 1, &uniforms, sizeof( uniforms ) );
        SDL_PushGPUFragmentUniformData( commands, 1, &uniforms, sizeof( uniforms ) );
        SDL_GPUBuffer *deformation[] = { pose_buffer.get(), assets->morph_deltas.get(), morph_buffer.get() };
        SDL_BindGPUVertexStorageBuffers( pass, 0, deformation, std::size( deformation ) );
        return assets->geometry.draw_range( pass, range.first_index, range.count, 1, range.instance );
    }

    void restore_view_pose( instance &avatar ) {
        for( auto &bone : view_bones ) {
            if( bone && bone->original ) {
                avatar.local_transform( bone->node ).rotation = *bone->original;
                bone->original.reset();
            }
        }
    }

    void match_view_pose( instance &avatar, float pitch, float stride_yaw, float aim_pitch ) {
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
        }
        adjust( 1, view_bones[0] ? -stride_yaw : 0.f, view_bones[3] ? 0.f : aim_pitch );
        adjust( 3, 0.f, aim_pitch );
        const bool aiming_torso = view_bones[1] || view_bones[3];
        adjust( 2, 0.f, std::clamp( pitch * .7f - ( aiming_torso ? aim_pitch : 0.f ), -35.f, 35.f ) );
    }

    SDL_GPUDevice *device;
    std::shared_ptr<gpu_model_assets> assets;
    fp3d_gpu::upload_buffer instances;
    fp3d_gpu::upload_buffer pose_buffer;
    fp3d_gpu::upload_buffer morph_buffer;
    std::vector<pose_joint> bindings;
    std::vector<skin_matrices> pose_palette;
    std::vector<node_transform> applied_pose;
    std::vector<node_transform> transition_pose;
    std::vector<node_transform> activity_base_pose;
    vec3 model_offset{};
    std::string cache_key;
    std::size_t resident_bytes = 0;
    std::vector<gpu_material> materials;
    std::vector<material_uniforms> expression_materials;
    expression_player expressions;
    std::vector<float> morph_weights;
    std::vector<float> applied_morph_weights;
    facial_motion face;
    secondary_motion secondary;
    std::shared_ptr<const animation_library> animations;
    std::shared_ptr<const retargeted_animations> retargeted;
    std::shared_ptr<const retargeted_activities> activities;
    std::unique_ptr<prepared_mmd_player> mmd;
    Uint64 pose_clock = 0;
    std::uint64_t poses = 0;
    unsigned sampled_updates = 0;
    double sampled_pose_ms = 0;
    double sampled_secondary_ms = 0;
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
    std::array<std::optional<view_bone>, 4> view_bones;
    float stride_yaw = 0.f;
    Uint64 last_pose_tick = 0;
    std::optional<Uint64> last_immersion_tick;
    std::optional<std::uint32_t> head_node;
    vec3 head_bind{};
    float head_height = 0.f;
    float immersion_offset = 0.f;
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

class player_pipelines
{
    public:
        explicit player_pipelines( SDL_GPUDevice *device ) : device_( device ) {}
        ~player_pipelines() {
            if( iris_ ) {
                SDL_ReleaseGPUComputePipeline( device_, iris_ );
            }
            for( auto *shader : { vertex_, fragment_, shadow_fragment_ } ) {
                if( shader ) {
                    SDL_ReleaseGPUShader( device_, shader );
                }
            }
        }

        const fp3d_gpu::textured_pipeline *graphics( unsigned number, SDL_GPUTextureFormat format =
                fp3d_gpu::scene_target::color_format() ) {
            auto &pipeline = graphics_[format][number];
            if( pipeline.ready() ) {
                return &pipeline;
            }
            constexpr SDL_GPUCullMode cull[] = { SDL_GPU_CULLMODE_NONE, SDL_GPU_CULLMODE_BACK,
                                                 SDL_GPU_CULLMODE_FRONT };
            const bool outline = number >= 9;
            const bool translucent = outline ? number == 10 : number >= 3;
            const auto input = vrm_vertex_input();
            using namespace fp3d_gpu_shader_bytes;
            if( !fragment_ ) {
                fragment_ = fp3d_gpu::dxbc_shader( device_, vrm_fragment, sizeof( vrm_fragment ), false, 2, 12 );
            }
            if( !vertex_shader() || !fragment_ || !pipeline.initialize( device_, vertex_, fragment_,
                    translucent ? fp3d_gpu::mesh_pass::blend : fp3d_gpu::mesh_pass::opaque,
                    format, outline ? SDL_GPU_CULLMODE_FRONT : cull[number % 3],
                    number >= 3 && number < 6, &input, outline ) ) {
                return nullptr;
            }
            ++graphics_created_;
            return &pipeline;
        }

        bool ensure_shadow() {
            if( shadow.ready() ) {
                return true;
            }
            const auto input = vrm_vertex_input();
            using namespace fp3d_gpu_shader_bytes;
            if( !shadow_fragment_ ) {
                shadow_fragment_ = fp3d_gpu::dxbc_shader( device_, vrm_shadow_fragment,
                                   sizeof( vrm_shadow_fragment ), false, 2, 2 );
            }
            return vertex_shader() && shadow_fragment_ && shadow.initialize( device_, vertex_, shadow_fragment_,
                   fp3d_gpu::mesh_pass::shadow_caster, fp3d_gpu::scene_target::color_format(),
                   SDL_GPU_CULLMODE_NONE, false, &input );
        }

        SDL_GPUComputePipeline *iris() {
            if( iris_attempted_ ) {
                return iris_;
            }
            iris_attempted_ = true;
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
            iris_ = SDL_CreateGPUComputePipeline( device_, &info );
            return iris_;
        }

        unsigned graphics_created() const {
            return graphics_created_;
        }

        std::shared_ptr<gpu_model_assets> model_assets( const std::string &content_hash ) {
            if( content_hash.empty() ) {
                return std::make_shared<gpu_model_assets>( device_ );
            }
            for( auto it = models_.begin(); it != models_.end(); ) {
                it = it->second.expired() ? models_.erase( it ) : std::next( it );
            }
            auto &entry = models_[content_hash];
            if( auto resident = entry.lock(); resident && !resident->failed ) {
                SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: shared player GPU assets %s",
                             resident->ready ? "reused" : "upload joined" );
                return resident;
            }
            auto created = std::make_shared<gpu_model_assets>( device_ );
            entry = created;
            return created;
        }

        fp3d_gpu::textured_pipeline shadow;

    private:
        SDL_GPUShader *vertex_shader() {
            using namespace fp3d_gpu_shader_bytes;
            if( !vertex_ ) {
                vertex_ = fp3d_gpu::dxbc_shader( device_, vrm_vertex, sizeof( vrm_vertex ), true, 2, 2, 3 );
            }
            return vertex_;
        }

        SDL_GPUDevice *device_;
        SDL_GPUShader *vertex_ = nullptr;
        SDL_GPUShader *fragment_ = nullptr;
        SDL_GPUShader *shadow_fragment_ = nullptr;
        SDL_GPUComputePipeline *iris_ = nullptr;
        bool iris_attempted_ = false;
        unsigned graphics_created_ = 0;
        std::map<SDL_GPUTextureFormat, std::array<fp3d_gpu::textured_pipeline, 11>> graphics_;
        // Live and preview renderers retain their own poses. Only immutable
        // draw inputs are shared, and only while a renderer still needs them.
        std::map<std::string, std::weak_ptr<gpu_model_assets>> models_;
};

std::shared_ptr<player_pipelines> device_player_pipelines( SDL_GPUDevice *device )
{
    // World and preview run on the render thread. The registry never owns
    // handles beyond the lifetime of the renderers for this device.
    static std::map<SDL_GPUDevice *, std::weak_ptr<player_pipelines>> devices;
    for( auto it = devices.begin(); it != devices.end(); ) {
        it = it->second.expired() ? devices.erase( it ) : std::next( it );
    }
    auto &current = devices[device];
    if( auto shared = current.lock() ) {
        SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: player pipelines shared on SDL GPU device (%u ready)",
                     shared->graphics_created() );
        return shared;
    }
    auto created = std::make_shared<player_pipelines>( device );
    current = created;
    return created;
}
} // namespace

struct player_renderer::state {
    explicit state( SDL_GPUDevice *gpu ) : device( gpu ), pipelines( device_player_pipelines( gpu ) ) {}

    void keep_previous_model() {
        constexpr std::size_t dormant_budget = 256 * 1024 * 1024;
        const std::size_t previous_bytes = gpu ? gpu->resident_bytes : 0;
        if( gpu && !gpu->cache_key.empty() && gpu->resident_bytes <= dormant_budget ) {
            resident_gpu = std::move( gpu );
        } else {
            gpu.reset();
        }
        if( std::getenv( "CDDA_FP3D_PLAYER_SWITCH_QA" ) ) {
            SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: player switch QA GPU previous=%llu dormant=%llu budget=%llu",
                         static_cast<unsigned long long>( previous_bytes ),
                         static_cast<unsigned long long>( resident_gpu ? resident_gpu->resident_bytes : 0 ),
                         static_cast<unsigned long long>( dormant_budget ) );
        }
    }

    bool reuse_gpu_model() {
        if( candidate->cache_key.empty() ) {
            return false;
        }
        if( resident_gpu && resident_gpu->cache_key == candidate->cache_key ) {
            auto cached = std::move( resident_gpu );
            keep_previous_model();
            gpu = std::move( cached );
            gpu->pose_clock = SDL_GetTicks();
        } else if( !gpu || gpu->cache_key != candidate->cache_key ) {
            return false;
        }
        models.finish_selection( *request, candidate->resource );
        request.reset();
        ready_selection = selection;
        candidate.reset();
        loading.reset();
        SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: player GPU resource cache hit" );
        return true;
    }
    bool upload_assets( gpu_model_assets &assets, const render_model &mesh ) {
        const auto &resource = *mesh.resource;
        if( !assets.geometry.ready() ) {
            return assets.upload_geometry( mesh );
        }
        if( assets.morph_bytes_uploaded < mesh.morph_deltas.size() * sizeof( vertex_morph_delta ) ) {
            return assets.upload_morph_deltas( mesh );
        }
        if( !assets.white ) {
            assets.images.reserve( resource.images.size() );
            assets.samplers.reserve( resource.textures.size() );
            assets.white = upload_image( device, image_rgba{ 1, 1, { 255, 255, 255, 255 } } );
            assets.default_sampler = make_sampler( device, texture_sampler{} );
            return assets.white && assets.default_sampler;
        }
        if( assets.images.size() < resource.images.size() ) {
            if( !assets.texture_transfer ) {
                const auto largest = std::max_element( resource.images.begin(), resource.images.end(),
                []( const auto &lhs, const auto &rhs ) { return lhs.rgba.size() < rhs.rgba.size(); } );
                assets.texture_transfer_capacity = static_cast<Uint32>(
                        std::min<std::size_t>( largest->rgba.size(), texture_upload_bytes ) );
                const SDL_GPUTransferBufferCreateInfo info{ SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD,
                                                           assets.texture_transfer_capacity, 0 };
                assets.texture_transfer = SDL_CreateGPUTransferBuffer( device, &info );
                if( !assets.texture_transfer ) {
                    return false;
                }
            }
            const auto &image = resource.images[assets.images.size()];
            const bool mipmaps = resource.pmx != nullptr;
            if( !assets.image_in_upload ) {
                assets.image_in_upload = create_image( device, image, mipmaps );
            }
            const auto capacity = assets.texture_transfer_capacity / ( image.width * 4 );
            const auto rows = std::min( image.height - assets.image_rows_uploaded, capacity );
            if( !assets.image_in_upload || !upload_image_rows( device, assets.texture_transfer,
                    assets.image_in_upload, image,
                    assets.image_rows_uploaded, rows, mipmaps ) ) {
                return false;
            }
            assets.image_rows_uploaded += rows;
            if( assets.image_rows_uploaded == image.height ) {
                assets.images.push_back( std::exchange( assets.image_in_upload, nullptr ) );
                assets.image_rows_uploaded = 0;
            }
            return true;
        }
        if( assets.samplers.size() < resource.textures.size() ) {
            const auto end = std::min( resource.textures.size(), assets.samplers.size() + 8 );
            for( size_t i = assets.samplers.size(); i < end; ++i ) {
                auto *sampler = make_sampler( device, resource.textures[i].sampler, resource.pmx != nullptr );
                if( !sampler ) {
                    return false;
                }
                assets.samplers.push_back( sampler );
            }
        }
        assets.ready = assets.samplers.size() == resource.textures.size();
        if( assets.ready ) {
            auto released = assets.geometry.release_immutable_transfers() + assets.morph_deltas.release_transfer();
            if( assets.texture_transfer ) {
                SDL_ReleaseGPUTransferBuffer( device, std::exchange( assets.texture_transfer, nullptr ) );
                released += std::exchange( assets.texture_transfer_capacity, 0 );
            }
            SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: retired immutable player transfers (%llu bytes)",
                         static_cast<unsigned long long>( released ) );
        }
        return true;
    }

    bool upload_next() {
        const auto &mesh = *candidate;
        const auto &resource = *mesh.resource;
        if( !staging ) {
            staging = std::make_unique<gpu_model>( device, pipelines->model_assets( resource.content_hash ) );
            upload_started = SDL_GetTicks();
        }
        auto &assets = *staging->assets;
        if( assets.failed ) {
            return SDL_SetError( "Shared player assets could not be uploaded" );
        }
        if( !assets.ready ) {
            // A failed copy may have advanced an offset before submission.
            // Other consumers must discard that upload as well.
            assets.failed = true;
            if( !upload_assets( assets, mesh ) ) {
                return false;
            }
            assets.failed = false;
            return true;
        }
        if( !staging->instances.get() ) {
            return staging->upload_initial_streams( mesh );
        }
        const auto compiled_before = pipelines->graphics_created();
        for( const auto &draw : mesh.ranges ) {
            const bool has_outline = mesh.materials[draw.material].uniforms.outline_mode_width_distance_pass[1] > 0.f;
            if( !pipelines->graphics( draw.pipeline ) ||
                ( has_outline && !pipelines->graphics( draw.pipeline < 3 ? 9 : 10 ) ) ) {
                return false;
            }
            ( draw.pipeline < 3 ? staging->opaque : staging->transparent ).push_back( draw );
        }
        if( !pipelines->ensure_shadow() ) {
            SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "fp3d: VRM shadow pipeline unavailable: %s", SDL_GetError() );
        }
        SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: player graphics pipeline cache (%u created, %u ready)",
                     pipelines->graphics_created() - compiled_before, pipelines->graphics_created() );
        std::stable_partition( staging->opaque.begin(), staging->opaque.end(),
        []( const draw_range &draw ) { return !draw.mask; } );
        staging->materials = mesh.materials;
        staging->expression_materials = mesh.expression_materials;
        staging->expressions = mesh.expressions;
        staging->face.initialize( resource, staging->expressions, static_cast<unsigned>( SDL_GetTicks() ) );
        constexpr std::array<const char *, 4> view_joints{ "hips", "spine", "head", "chest" };
        for( unsigned i = 0; i < view_joints.size(); ++i ) {
            const auto bone = resource.humanoid.find( view_joints[i] );
            if( bone != resource.humanoid.end() && !resource.nodes[bone->second].matrix ) {
                staging->view_bones[i] = gpu_model::view_bone{ bone->second, std::nullopt };
            }
        }
        staging->secondary = mesh.secondary;
        staging->morph_weights = mesh.morph_weights;
        staging->applied_morph_weights = staging->morph_weights;
        staging->animations = mesh.animations;
        staging->retargeted = mesh.retargeted;
        staging->activities = mesh.activities;
        if( resource.pmx ) {
            staging->mmd = std::make_unique<prepared_mmd_player>( mesh.resource, mesh.retargeted,
                           mesh.mmd_actions );
        }
        staging->pose_clock = SDL_GetTicks();
        staging->bindings = mesh.bindings;
        staging->pose_palette = mesh.palette;
        staging->model_offset = mesh.model_offset;
        staging->height = mesh.height;
        staging->head_height = mesh.height * .83f;
        if( const auto head = resource.humanoid.find( "head" ); head != resource.humanoid.end() ) {
            staging->head_node = head->second;
            const auto world = world_matrices( resource );
            staging->head_bind = transform_point( world[head->second], {} );
            staging->head_height = staging->head_bind[1] + staging->model_offset[1];
        }
        staging->applied_pose = rest_pose( resource );
        staging->cache_key = mesh.cache_key;
        // Mip levels and Iris adaptation grow beyond the base streams.
        staging->resident_bytes = static_player_bytes( mesh ) * 4 / 3 +
                                  mesh.vertices.size() * 96 + 2 * 1024 * 1024;
        keep_previous_model();
        models.finish_selection( *request, mesh.resource );
        request.reset();
        gpu = std::move( staging );
        ready_selection = selection;
        if( gpu->mmd ) {
            playback = player_playback{};
        }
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
        loading.reset();
        reported_draw = false;
        reported_probe_action.reset();
        SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: %s player GPU resources ready (%u opaque, %u blended, %llu ms staged)",
                     gpu->mmd ? "PMX" : "VRM",
                     static_cast<unsigned>( gpu->opaque.size() ), static_cast<unsigned>( gpu->transparent.size() ),
                     static_cast<unsigned long long>( SDL_GetTicks() - upload_started ) );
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

    void fail_load( const std::string &error ) {
        if( request ) {
            models.finish_selection( *request, error );
            request.reset();
        }
        loading.reset();
        staging.reset();
        candidate.reset();
        if( !error.empty() ) {
            SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "fp3d: VRM player fallback: %s", error.c_str() );
        }
    }

    void select( const std::string &next, model_load_priority priority, bool refresh ) {
        if( request && std::getenv( "CDDA_FP3D_PLAYER_SWITCH_QA" ) ) {
            SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: player switch QA superseded pending selection (staged=%d)",
                         staging != nullptr );
        }
        selection = next;
        reload = false;
        const bool rebuild = std::exchange( populate_disk, false );
        loading.reset();
        staging.reset();
        candidate.reset();
        if( selection.empty() ) {
            models.use_tiles();
            request.reset();
            ready_selection.clear();
            keep_previous_model();
            tiles_since = SDL_GetTicks();
            return;
        }
        tiles_since = 0;
        request = models.begin_selection();
        if( const char *base = SDL_GetBasePath() ) {
            try {
                loading = loader->request( std::filesystem::u8path( base ) / "playermodels",
                                           enabled_game_cache_directory(), selection, priority, refresh, rebuild );
            } catch( const std::exception &error ) {
                fail_load( error.what() );
            }
        } else {
            fail_load( "Could not locate the game executable directory" );
        }
    }

    void evaluate_vrm_pose( instance &avatar, const locomotion_input &motion, const face_view &face,
                            const secondary_view &secondary, std::optional<player_action> action,
                            const activity_layers &layers, Uint64 now );

    SDL_GPUDevice *device;
    std::shared_ptr<player_pipelines> pipelines;
    model_manager models;
    std::string selection;
    std::string ready_selection;
    bool reload = false;
    bool populate_disk = false;
    std::optional<model_manager::selection_id> request;
    bool reported_draw = false;
    std::optional<player_action> reported_probe_action;
    std::optional<player_action> reported_game_action;
    std::optional<activity_action> reported_activity_action;
    bool reported_death_end = false;
    player_playback playback;
    activity_playback activity_animation;
    std::optional<player_action> preview_action;
    std::optional<activity_action> preview_activity;
    std::uint64_t preview_started = 0;
    std::uint64_t upload_started = 0;
    Uint64 tiles_since = 0;
    std::shared_ptr<model_loader> loader = shared_model_loader();
    std::shared_ptr<model_load_job> loading;
    std::shared_ptr<const render_model> candidate;
    std::unique_ptr<gpu_model> gpu;
    std::unique_ptr<gpu_model> resident_gpu;
    std::unique_ptr<gpu_model> staging;
};

void player_renderer::state::evaluate_vrm_pose( instance &avatar, const locomotion_input &motion,
        const face_view &face, const secondary_view &secondary, std::optional<player_action> preview_action,
        const activity_layers &layers, Uint64 now )
{
    const auto &placement = gpu->placement;
    const auto &display = gpu->display;
    gpu->secondary.clear_frame_pose( avatar );
    gpu->restore_view_pose( avatar );
    auto &base_pose = gpu->activity_base_pose;
    for( std::size_t i = 0; i < base_pose.size(); ++i ) {
        avatar.local_transform( i ) = base_pose[i];
    }
    base_pose.clear();
    const auto stride = !motion.activities.full_body && placement.view_pitch && motion.step ?
                        orient_stride( motion.step->direction,
                        gpu->facing_cosine, gpu->facing_sine ) : directed_stride{};
    float target_stride_yaw = 0.f;
    // Isolated game regression can bend one real model joint before the animation library exists.
    static const bool test_pose = [] {
        const char *value = std::getenv( "CDDA_FP3D_VRM_QA_POSE" );
        return value && std::strcmp( value, "1" ) == 0;
    }();
    if( preview_action ) {
        if( gpu->retargeted ) {
            const auto phase = ( now - std::max( preview_started, gpu->pose_clock ) ) * .001f;
            apply_player_animation( avatar, *gpu->retargeted, { *preview_action, phase } );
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
    } else if( gpu->retargeted ) {
        static const bool cycle_actions = [] {
            const char *value = std::getenv( "CDDA_FP3D_VRM_QA_ACTIONS" );
            return value && std::strcmp( value, "1" ) == 0;
        }();
        const float time = ( SDL_GetTicks() - gpu->pose_clock ) * .001f;
        if( cycle_actions ) {
            constexpr float interval = 3.5f;
            constexpr float crossfade = .25f;
            const auto action = static_cast<unsigned>( time / interval ) % player_action_names.size();
            const auto current = static_cast<player_action>( action );
            const float phase = std::fmod( time, interval );
            const auto next = static_cast<player_action>( ( action + 1 ) % player_action_names.size() );
            const float mix = std::max( 0.f, phase - ( interval - crossfade ) ) / crossfade;
            apply_player_animation( avatar, *gpu->retargeted, { current, phase },
                                    animation_sample{ next, 0.f }, mix );
            if( reported_probe_action != current ) {
                reported_probe_action = current;
                SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: VRM action QA: %s", player_action_names[action].data() );
            }
        } else {
            const auto &library = *gpu->retargeted;
            const auto pose = playback.update( now, motion, library.clips, stride.rate );
            if( pose.sample.action == player_action::walk || pose.sample.action == player_action::run ||
                pose.sample.action == player_action::crouch_walk ) {
                target_stride_yaw = stride.lower_body_yaw;
            }
            auto &transition = gpu->transition_pose;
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
            if( trace_game_state && reported_game_action != pose.sample.action ) {
                reported_game_action = pose.sample.action;
                SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: VRM gameplay action: %s",
                             player_action_names[static_cast<unsigned>( pose.sample.action )].data() );
            }
            if( trace_game_state && !reported_death_end && pose.sample.action == player_action::death &&
                pose.sample.time == library.clips[static_cast<unsigned>( player_action::death )].duration ) {
                reported_death_end = true;
                SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: VRM death pose locked at the last frame" );
            }
        }
    }
    if( gpu->activities && std::any_of( layers.begin(), layers.end(), []( const activity_sample &sample ) {
        return sample.weight > 0.f;
    } ) ) {
        base_pose = avatar.pose();
        apply_activity_pose( avatar, *gpu->activities, layers );
    }
    const auto elapsed = std::min<Uint64>( now - gpu->last_pose_tick, 100 );
    gpu->last_pose_tick = now;
    const float stride_blend = 1.f - std::exp( -static_cast<float>( elapsed ) / 70.f );
    gpu->stride_yaw += stride_blend * ( target_stride_yaw - gpu->stride_yaw );
    if( std::abs( gpu->stride_yaw ) < .025f && target_stride_yaw == 0.f ) {
        gpu->stride_yaw = 0.f;
    }
    if( !motion.death ) {
        const float pitch = upright_head_pitch( layers, placement.view_pitch.value_or( 0.f ) );
        gpu->match_view_pose( avatar, pitch, gpu->stride_yaw, aiming_body_pitch( layers, pitch ) );
    }
    auto face_local = face;
    if( face.target ) {
        const auto target = difference( *face.target, placement.offset );
        const auto c = gpu->facing_cosine;
        const auto sign = gpu->facing_sine;
        const float inverse_scale = 1.f / display.scale;
        face_local.target = vec3{ ( c * target[0] + sign * target[2] ) * inverse_scale,
                                  target[1] * inverse_scale,
                                  ( -sign * target[0] + c * target[2] ) * inverse_scale };
    }
    gpu->face.apply( SDL_GetTicks(), face_local, gpu->model_offset,
                       motion.death.has_value() || preview_action == player_action::death,
                       avatar, gpu->expressions );
    static const bool sample_frames = std::getenv( "CDDA_FP3D_PLAYER_FRAME_QA" ) != nullptr;
    const auto secondary_begin = sample_frames ? SDL_GetTicksNS() : 0;
    gpu->secondary.apply( avatar, SDL_GetTicks(), secondary );
    if( sample_frames ) {
        gpu->sampled_secondary_ms += ( SDL_GetTicksNS() - secondary_begin ) / 1e6;
    }
    static const bool trace_placement = [] {
        const char *value = std::getenv( "CDDA_FP3D_VRM_QA_PLACEMENT" );
        return value && std::strcmp( value, "1" ) == 0;
    }();
    if( trace_placement && motion.step && gpu->reported_step != motion.step->at ) {
        gpu->reported_step = motion.step->at;
        SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: VRM visual travel yaw=%.1f, grid offset=(%.3f,%.3f)",
                     placement.heading, placement.offset[0], placement.offset[2] );
    }
    static const bool trace_secondary = [] {
        const char *value = std::getenv( "CDDA_FP3D_VRM_QA_SECONDARY" );
        return value && std::strcmp( value, "1" ) == 0;
    }();
    const float spring_displacement = gpu->secondary.spring_displacement();
    if( trace_secondary && !gpu->reported_secondary && spring_displacement > .004f ) {
        gpu->reported_secondary = true;
        SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: VRM simulated spring displacement %.5f m",
                     spring_displacement );
    }
    static const bool trace_face = [] {
        const char *value = std::getenv( "CDDA_FP3D_VRM_QA_FACE" );
        return value && std::strcmp( value, "1" ) == 0;
    }();
    if( trace_face ) {
        const bool blink = gpu->face.blink_amount() >= .75f;
        if( blink && !gpu->reported_blink ) {
            SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: VRM visual clock closed eyelids" );
        }
        gpu->reported_blink = blink;
        const auto angles = gpu->face.look_angles();
        const auto direction = []( const float angle ) { return angle > 10.f ? 1 : angle < -10.f ? -1 : 0; };
        const std::array<int, 2> gaze{ direction( angles[0] ), direction( angles[1] ) };
        if( gpu->reported_gaze != gaze ) {
            gpu->reported_gaze = gaze;
            SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: VRM LookAt QA: %s yaw=%.1f pitch=%.1f",
                         gpu->face.gaze_type(), angles[0], angles[1] );
        }
    }
    static const bool test_expression = [] {
        const char *value = std::getenv( "CDDA_FP3D_VRM_QA_EXPRESSION" );
        return value && std::strcmp( value, "1" ) == 0;
    }();
    if( test_expression && gpu->expressions.size() > 0 ) {
        const bool active = ( SDL_GetTicks() - gpu->pose_clock ) % 6000 >= 3000;
        gpu->expressions.weight( "happy", active ? .7f : 0.f );
        gpu->expressions.weight( "blink", active ? 1.f : 0.f );
        gpu->expressions.weight( "aa", active ? .5f : 0.f );
        if( gpu->reported_expression != active ) {
            gpu->reported_expression = active;
            SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: VRM expression QA: %s",
                         active ? "mixed" : "neutral" );
        }
    }
    gpu->expressions.resolve( gpu->materials, gpu->morph_weights, gpu->expression_materials );
}

player_renderer::player_renderer( SDL_GPUDevice *device ) : state_( std::make_unique<state>( device ) )
{
}

player_renderer::~player_renderer() = default;

bool player_renderer::update( const std::string &selection, const locomotion_input &motion,
                              const face_view &face, const secondary_view &secondary,
                              const placement_frame &placement, const player_display &display,
                              std::optional<player_action> preview_action,
                              std::optional<activity_action> preview_activity )
{
    auto &s = *state_;
    const auto priority = preview_action || preview_activity ? model_load_priority::preview :
                          model_load_priority::live;
    if( s.selection != selection || s.reload ) {
        s.select( selection, priority, s.reload );
    }
    constexpr Uint64 tiles_residence_ms = 8000;
    if( s.resident_gpu && s.tiles_since && SDL_GetTicks() - s.tiles_since >= tiles_residence_ms ) {
        s.resident_gpu.reset();
        if( std::getenv( "CDDA_FP3D_PLAYER_SWITCH_QA" ) ) {
            SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: player switch QA dormant GPU released after tiles idle" );
        }
    }
    if( s.loading && !s.candidate ) {
        s.loader->promote( s.loading, priority );
        if( s.loading->result.wait_for( std::chrono::seconds( 0 ) ) == std::future_status::ready ) {
            const auto result = s.loading->result.get();
            if( const auto *error = std::get_if<std::string>( &result ) ) {
                s.fail_load( *error );
            } else {
                s.candidate = std::get<std::shared_ptr<const render_model>>( result );
            }
        }
    }
    const auto *previous_gpu = s.gpu.get();
    if( s.candidate ) {
        try {
            if( !s.reuse_gpu_model() && !s.upload_next() ) {
                s.fail_load( SDL_GetError() );
            }
        } catch( const std::exception &error ) {
            s.fail_load( error.what() );
        }
    }
    if( !s.gpu ) {
        return false;
    }
    if( s.gpu.get() != previous_gpu ) {
        reset_playback();
    }
    const auto now = SDL_GetTicks();
    s.gpu->appearance_time = now * .001f;
    s.gpu->placement = placement;
    s.gpu->display = display;
    if( s.preview_action != preview_action || s.preview_activity != preview_activity ) {
        s.preview_action = preview_action;
        s.preview_activity = preview_activity;
        s.preview_started = now;
    }
    constexpr float radians = 3.14159265359f / 180.f;
    s.gpu->facing_cosine = std::cos( placement.heading * radians );
    s.gpu->facing_sine = std::sin( placement.heading * radians );
    activity_layers layers{};
    auto frame_face = face;
    if( s.gpu->activities ) {
        const auto &durations = s.gpu->activities->durations;
        if( preview_activity ) {
            const auto index = static_cast<unsigned>( *preview_activity );
            if( durations[index] > 0.f ) {
                const float seconds = ( now - std::max( s.preview_started, s.gpu->pose_clock ) ) * .001f;
                const float hold = activity_clips[index].loops ? 0.f : .45f;
                layers[0] = { *preview_activity, std::fmod( seconds, durations[index] + hold ), 1.f };
                frame_face.sleeping = *preview_activity == activity_action::sleep;
            }
        } else if( !preview_action ) {
            layers = s.activity_animation.update( now, motion.activities, durations, motion.death.has_value() );
        }
    }
    static const bool sample_frames = std::getenv( "CDDA_FP3D_PLAYER_FRAME_QA" ) != nullptr;
    const auto pose_begin = sample_frames ? SDL_GetTicksNS() : 0;
    if( s.gpu->mmd ) {
        auto &mmd = *s.gpu->mmd;
        const auto stride = !motion.activities.full_body && placement.view_pitch && motion.step ?
                            orient_stride( motion.step->direction,
                            s.gpu->facing_cosine, s.gpu->facing_sine ) : directed_stride{};
        auto pose = preview_action ? playback_pose{ { *preview_action, ( now - s.preview_started ) * .001f } } :
                    s.playback.update( now, motion, mmd.clips, stride.rate );
        const auto duration = mmd.player.duration( pose.sample.action );
        if( duration > 0.f ) {
            auto &sample = pose.sample;
            sample.time = sample.action == player_action::death ? std::min( sample.time, duration ) :
                          std::fmod( sample.time, duration );
            if( sample.time < 0.f ) {
                sample.time += duration;
            }
            try {
                auto local_face = frame_face;
                local_face.head_pitch = upright_head_pitch( layers, placement.view_pitch.value_or( 0.f ) );
                if( face.target ) {
                    const auto target = difference( *face.target, placement.offset );
                    const auto c = s.gpu->facing_cosine;
                    const auto sign = s.gpu->facing_sine;
                    local_face.target = vec3{ ( c * target[0] + sign * target[2] ) / display.scale,
                                              target[1] / display.scale,
                                              ( -sign * target[0] + c * target[2] ) / display.scale };
                }
                const auto &evaluated = mmd.player.evaluate( pose, local_face, now, secondary,
                                        s.gpu->activities.get(), layers );
                if( sample_frames ) {
                    s.gpu->sampled_secondary_ms += evaluated.physics_ms;
                }
                const auto &resource = *s.models.active()->resource();
                static const bool trace_physics = std::getenv( "CDDA_FP3D_MMD_QA_PHYSICS" ) != nullptr;
                if( trace_physics && evaluated.physics_steps ) {
                    mmd.physics_time += evaluated.physics_ms;
                    if( ++mmd.logged_physics_frames % 120 == 0 ) {
                        SDL_LogInfo( SDL_LOG_CATEGORY_RENDER,
                                     "fp3d: PMX physics (bodies=%u, joints=%u, soft=%u, vertices=%u, steps=%u, quality=%u, pose mean=%.3f ms, wind=%.3f/%.3f)",
                                     evaluated.physics_bodies, evaluated.physics_joints, evaluated.physics_soft_bodies,
                                     static_cast<unsigned>( evaluated.soft_vertices.size() ), evaluated.physics_steps,
                                     secondary.physics_quality, mmd.physics_time / 120.f,
                                     secondary.wind[0], secondary.wind[2] );
                        mmd.physics_time = 0.f;
                    }
                }
                if( s.gpu->update_mmd_pose( resource, evaluated ) ) {
                    ++s.gpu->poses;
                    static const bool trace_blink = std::getenv( "CDDA_FP3D_VRM_QA_FACE" ) != nullptr;
                    if( trace_blink && !mmd.logged_blink ) {
                        for( const auto role : { expression_semantic::blink, expression_semantic::blink_left,
                                                 expression_semantic::blink_right } ) {
                            const auto index = resource.pmx_rig->expressions[static_cast<unsigned>( role )];
                            if( index && *index < evaluated.morph_weights.size() && evaluated.morph_weights[*index] > .6f ) {
                                mmd.logged_blink = true;
                                SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: PMX eyelid morph submitted (slot=%u, weight=%.2f)",
                                             *index, evaluated.morph_weights[*index] );
                                break;
                            }
                        }
                    }
                }
                static const bool trace = std::getenv( "CDDA_FP3D_MMD_QA_MOTION" ) != nullptr;
                if( trace && mmd.logged_action != sample.action ) {
                    mmd.logged_action = sample.action;
                    SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: PMX action %s (%s, %u bone transforms)",
                                 player_action_names[static_cast<unsigned>( sample.action )].data(),
                                 mmd.player.uses_vmd( sample.action ) ? "VMD" : "public GLB",
                                 static_cast<unsigned>( evaluated.bones.size() ) );
                }
            } catch( const std::exception &error ) {
                s.gpu.reset();
                s.ready_selection.clear();
                s.models.use_tiles();
                s.request = s.models.begin_selection();
                s.fail_load( error.what() );
            }
        }
    } else {
        auto &avatar = *s.models.active();
        s.evaluate_vrm_pose( avatar, motion, frame_face, secondary, preview_action, layers, now );
        if( !s.gpu->update_pose( avatar ) ) {
            SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "fp3d: VRM pose update failed: %s", SDL_GetError() );
            avatar.reset_pose();
            s.gpu->secondary.reset();
        } else {
            ++s.gpu->poses;
        }
    }
    if( !s.gpu ) {
        return false;
    }
    auto &gpu = *s.gpu;
    if( sample_frames ) {
        gpu.sampled_pose_ms += ( SDL_GetTicksNS() - pose_begin ) / 1e6;
        if( ++gpu.sampled_updates == 120 ) {
            SDL_LogInfo( SDL_LOG_CATEGORY_RENDER,
                         "fp3d: player sample (pose update %.3f ms, secondary motion %.3f ms, n=120)",
                         gpu.sampled_pose_ms / gpu.sampled_updates, gpu.sampled_secondary_ms / gpu.sampled_updates );
            gpu.sampled_updates = 0;
            gpu.sampled_pose_ms = gpu.sampled_secondary_ms = 0;
        }
    }
    const bool swimming = placement.swim_head_height && gpu.activities &&
                          gpu.activities->durations[static_cast<unsigned>( activity_action::tread_water )] > 0.f;
    const float immersion = swimming ? *placement.swim_head_height - gpu.head_height * display.scale : 0.f;
    const auto previous = gpu.last_immersion_tick.value_or( now );
    const auto elapsed = std::min<Uint64>( now - previous, 100 );
    const float blend = placement.relocated || !gpu.last_immersion_tick ? 1.f :
                        1.f - std::exp( -static_cast<float>( elapsed ) / 70.f );
    gpu.immersion_offset += blend * ( immersion - gpu.immersion_offset );
    gpu.last_immersion_tick = now;
    gpu.placement.offset[1] += gpu.immersion_offset;
    static const bool trace_activity = std::getenv( "CDDA_FP3D_VRM_QA_STATE" ) != nullptr;
    if( trace_activity && s.reported_activity_action != motion.activities.full_body &&
        !preview_action && !preview_activity ) {
        s.reported_activity_action = motion.activities.full_body;
        const char *name = s.reported_activity_action ?
                           activity_clips[static_cast<unsigned>( *s.reported_activity_action )].name.data() : "locomotion";
        SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: player full-body activity %s (yaw=%.1f, height offset=%.3f)",
                     name, gpu.placement.heading, immersion );
    }
    return true;
}

void player_renderer::reload_selection( bool populate_disk )
{
    state_->reload = true;
    state_->populate_disk |= populate_disk;
}

void player_renderer::preload( const std::string &selection )
{
    auto &s = *state_;
    if( s.selection != selection ) {
        s.select( selection, model_load_priority::preload, false );
    }
}

bool player_renderer::selection_ready() const
{
    return state_->gpu && !state_->request && state_->models.load_error().empty() &&
           state_->selection == state_->ready_selection;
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

model_features player_renderer::features() const
{
    const auto *resource = active_resource();
    if( !resource || !state_->gpu ) {
        return {};
    }
    const bool humanoid = resource->humanoid.count( "hips" ) && resource->humanoid.count( "head" );
    if( const auto &rig = resource->pmx_rig ) {
        const auto expression = [&]( expression_semantic name ) {
            return rig->expressions[static_cast<unsigned>( name )].has_value();
        };
        return { humanoid, expression( expression_semantic::blink ) || expression( expression_semantic::blink_left ) ||
                 expression( expression_semantic::blink_right ),
                 resource->humanoid.count( "leftEye" ) != 0 || resource->humanoid.count( "rightEye" ) != 0 ||
                 expression( expression_semantic::look_left ) || expression( expression_semantic::look_right ) ||
                 expression( expression_semantic::look_up ) || expression( expression_semantic::look_down ),
                 rig->physics_available };
    }
    return { humanoid, state_->gpu->face.blink_supported(),
             std::string_view( state_->gpu->face.gaze_type() ) != "unavailable", !resource->springs.empty() };
}

std::optional<matrix4> player_renderer::hand_attachment( avatar_hand hand ) const
{
    const auto *avatar = state_->models.active();
    const auto &gpu = state_->gpu;
    if( !avatar || !gpu ) {
        return std::nullopt;
    }
    const auto &resource = *avatar->resource();
    const auto found = resource.humanoid.find( hand == avatar_hand::left ? "leftHand" : "rightHand" );
    if( found == resource.humanoid.end() ) {
        return std::nullopt;
    }
    const auto node = found->second;
    if( const auto &rig = resource.pmx_rig ) {
        const auto &bind = rig->bones.at( node ).position;
        const float scale = rig->meters_per_unit;
        const auto &rows = gpu->pose_palette.at( node ).position;
        auto hand_pose = identity_matrix;
        for( unsigned row = 0; row < rows.size(); ++row ) {
            hand_pose[row] = rows[row][0];
            hand_pose[row + 4] = rows[row][1];
            hand_pose[row + 8] = rows[row][2];
            hand_pose[row + 12] = rows[row][3] + scale *
                                  ( rows[row][0] * bind[0] + rows[row][1] * bind[1] - rows[row][2] * bind[2] );
        }
        return hand_pose;
    }
    auto hand_pose = world_matrices( resource, &avatar->pose() ).at( node );
    for( unsigned column = 0; column < 4; ++column ) {
        hand_pose[4 * column] = -hand_pose[4 * column];
        hand_pose[4 * column + 2] = -hand_pose[4 * column + 2];
    }
    for( unsigned axis = 0; axis < 3; ++axis ) {
        hand_pose[12 + axis] += gpu->model_offset[axis];
    }
    return hand_pose;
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
    s.activity_animation = activity_playback{};
    s.reported_game_action.reset();
    s.reported_activity_action.reset();
    s.reported_death_end = false;
    if( s.gpu ) {
        s.gpu->activity_base_pose.clear();
        s.gpu->last_immersion_tick.reset();
        s.gpu->transition_pose.clear();
        s.gpu->secondary.reset();
        s.gpu->reported_secondary = false;
        if( s.gpu->mmd ) {
            s.gpu->mmd->player.reset_physics_clock();
        }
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
        const unsigned variant = outline ? ( transparent ? 10 : 9 ) : range.pipeline;
        const auto *pipeline = s.pipelines->graphics( variant, color_format );
        if( !pipeline || !pipeline->bind( commands, pass, base.texture, camera, gpu.instances.get(),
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
    if( !s.gpu || !s.pipelines->shadow.ready() ) {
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
            if( !s.pipelines->shadow.bind( commands, pass, base.texture, camera, gpu.instances.get(),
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
    auto *pipeline = s.pipelines->iris();
    if( !pipeline ) {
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
    SDL_BindGPUComputePipeline( pass, pipeline );
    SDL_GPUBuffer *inputs[] = { gpu.assets->geometry.vertex_buffer(), gpu.pose_buffer.get(), gpu.assets->morph_deltas.get(),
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
        fp3d_gpu::indexed_draw draw( &gpu.assets->geometry, range.first_index, range.count, range.instance, 1,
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
        const SDL_GPUTextureSamplerBinding neutral_normal{ gpu.iris_neutral_pbr[0], gpu.assets->default_sampler };
        const SDL_GPUTextureSamplerBinding neutral_specular{ gpu.iris_neutral_pbr[1], gpu.assets->default_sampler };
        result.push_back( { draw, gpu.texture( resource, range, base_slot ),
                            matching_normal_uv ? gpu.texture( resource, range, normal_slot ) : neutral_normal,
                            neutral_specular, cutoff } );
    }
    return result;
}

} // namespace fp3d_player_model
