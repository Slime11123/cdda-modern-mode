#include "fp3d_player_model_loader.h"

#include <SDL3/SDL_log.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>

#include "fp3d_iris_layout.h"
#include "fp3d_mmd_model.h"
#include "fp3d_mmd_rig.h"
#include "fp3d_vrm_cache.h"
#include "fp3d_vrm_loader.h"

namespace fp3d_player_model
{
namespace
{

void prepare_pmx_rig( model &result, fp3d_mmd::rig_description rig )
{
    result.nodes.resize( rig.bones.size() );
    std::vector<std::vector<std::uint32_t>> children( rig.bones.size() );
    for( std::uint32_t i = 0; i < rig.bones.size(); ++i ) {
        const auto &bone = rig.bones[i];
        auto &node = result.nodes[i];
        node.name = bone.name;
        const vec3 parent = bone.parent ? rig.bones[*bone.parent].position : vec3{};
        for( unsigned axis = 0; axis < bone.position.size(); ++axis ) {
            node.rest_transform.translation[axis] = ( bone.position[axis] - parent[axis] ) * rig.meters_per_unit;
        }
        node.rest_transform.translation[2] *= -1.f;
        if( bone.parent ) {
            node.parent = *bone.parent;
            children[*bone.parent].push_back( i );
        } else {
            result.node_order.push_back( i );
        }
    }
    result.scene_roots = result.node_order;
    for( std::size_t i = 0; i < result.node_order.size(); ++i ) {
        const auto &next = children[result.node_order[i]];
        result.node_order.insert( result.node_order.end(), next.begin(), next.end() );
    }
    if( result.node_order.size() != result.nodes.size() ) {
        throw std::runtime_error( "PMX bone hierarchy contains a cycle" );
    }
    result.humanoid = rig.humanoid;
    result.pmx_rig = std::make_shared<const fp3d_mmd::rig_description>( std::move( rig ) );

    fp3d_mmd::pose_evaluator evaluator( result.pmx, result.pmx_rig );
    const auto &pose = evaluator.evaluate( 0.f );
    SDL_LogInfo( SDL_LOG_CATEGORY_RENDER,
                 "fp3d: PMX rig ready (%u bone transforms, %u humanoid roles, %llu IK steps, budget_exceeded=%d)",
                 static_cast<unsigned>( pose.bones.size() ), static_cast<unsigned>( result.humanoid.size() ),
                 static_cast<unsigned long long>( pose.ik_steps ), pose.ik_budget_exceeded );
    if( std::getenv( "CDDA_FP3D_MMD_QA_RIG" ) ) {
        const auto foot = result.humanoid.find( "leftFoot" );
        const auto goal = std::find_if( result.nodes.begin(), result.nodes.end(), []( const model_node &node ) {
            return node.name == "左足ＩＫ" || node.name == "左足IK";
        } );
        if( foot != result.humanoid.end() && goal != result.nodes.end() ) {
            const auto rest = pose.bones.at( foot->second ).translation;
            fp3d_mmd::bone_control control;
            control.node = static_cast<std::uint32_t>( goal - result.nodes.begin() );
            control.transform.translation[1] = .5f;
            const auto &changed = evaluator.evaluate( 0.f, { control } );
            const auto &lifted = changed.bones.at( foot->second ).translation;
            const float shift = std::hypot( lifted[0] - rest[0], lifted[1] - rest[1], lifted[2] - rest[2] );
            SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: PMX foot IK probe (shift=%.5f, steps=%llu)",
                         shift, static_cast<unsigned long long>( changed.ik_steps ) );
        }
    }
}
} // namespace

std::shared_ptr<const model> load_pmx_model( const model_catalog &catalog, const std::string &selection,
        const std::filesystem::path &cache, bool populate_disk )
{
    const auto load_start = std::chrono::steady_clock::now();
    const std::string bytes = catalog.read_model( selection );
    const std::string model_digest = fp3d_iris::cache_sha256( bytes );
    std::string digest = model_digest;
    const auto parse_start = std::chrono::steady_clock::now();
    auto decoded = fp3d_vrm::load_cached_pmx( cache, bytes, model_digest, populate_disk );
    SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: PMX source decode (disk_hit=%d, memory_hit=%d, ms=%.3f)",
                 decoded.disk_hit, decoded.memory_hit, std::chrono::duration<double, std::milli>(
                     std::chrono::steady_clock::now() - parse_start ).count() );
    auto &parsed = decoded.resource;
    model result;
    result.format = parsed.info.pmx21 ? format_version::pmx21 : format_version::pmx20;
    result.metadata.name = std::move( parsed.info.name );
    result.metadata.version = parsed.info.pmx21 ? "2.1" : "2.0";
    result.pmx = std::move( parsed.pmx );
    constexpr std::size_t decoded_budget = 192 * 1024 * 1024;
    const auto target_bytes = decoded_budget / std::max<std::size_t>( 1, parsed.texture_paths.size() );
    unsigned max_edge = 4096;
    while( std::size_t( max_edge ) * max_edge * 4 > target_bytes ) {
        max_edge /= 2;
    }
    std::size_t encoded_budget = 96 * 1024 * 1024;
    struct companion_texture {
        std::string bytes;
        std::string hash;
        bool tga = false;
    };
    std::vector<companion_texture> companions;
    companions.reserve( parsed.texture_paths.size() );
    for( const auto &relative : parsed.texture_paths ) {
        auto &texture = companions.emplace_back();
        try {
            texture.bytes = catalog.read_companion_file( selection, relative,
                            std::min<std::size_t>( encoded_budget, 32 * 1024 * 1024 ) );
            encoded_budget -= texture.bytes.size();
            texture.hash = fp3d_iris::cache_sha256( texture.bytes );
            auto extension = std::filesystem::u8path( relative ).extension().native();
            for( auto &letter : extension ) {
                if( letter >= L'A' && letter <= L'Z' ) {
                    letter += L'a' - L'A';
                }
            }
            texture.tga = extension == L".tga";
            digest += texture.hash + ( texture.tga ? "t" : "i" );
        } catch( const std::exception & ) {
            texture = {};
            digest += 'x';
        }
    }
    result.content_hash = fp3d_iris::cache_sha256( "pmx-v2:" + digest );
    if( auto resource = find_model_resource( result.content_hash ); resource && !populate_disk ) {
        SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: PMX model memory cache hit" );
        return resource;
    }
    const auto rig_start = std::chrono::steady_clock::now();
    bool rig_disk_hit = false;
    auto rig = fp3d_vrm::load_cached_pmx_rig( cache, *result.pmx, model_digest, rig_disk_hit );
    SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: PMX rig mapping (disk_hit=%d, ms=%.3f)",
                 rig_disk_hit, std::chrono::duration<double, std::milli>(
                     std::chrono::steady_clock::now() - rig_start ).count() );
    prepare_pmx_rig( result, std::move( rig ) );
    result.images.push_back( { 1, 1, { 255, 255, 255, 255 } } );
    std::size_t substituted = 0;
    unsigned cache_hits = 0;
    for( const auto &companion : companions ) {
        texture binding;
        try {
            auto image = fp3d_vrm::load_cached_pmx_image( cache, companion.bytes, companion.hash,
                         max_edge, companion.tga );
            binding.image = static_cast<std::uint32_t>( result.images.size() );
            result.images.push_back( std::move( image.resource ) );
            cache_hits += image.disk_hit;
        } catch( const std::exception & ) {
            ++substituted;
        }
        result.textures.push_back( binding );
    }
    const auto topology_start = std::chrono::steady_clock::now();
    bool topology_disk_hit = false;
    auto topology = fp3d_vrm::load_cached_pmx_topology( cache, *result.pmx, model_digest,
                    topology_disk_hit );
    const auto topology_done = std::chrono::steady_clock::now();
    fp3d_mmd::build_render_mesh( result, std::move( topology ) );
    SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: PMX mesh (topology_disk_hit=%d, topology_ms=%.3f, assembly_ms=%.3f)",
                 topology_disk_hit, std::chrono::duration<double, std::milli>( topology_done - topology_start ).count(),
                 std::chrono::duration<double, std::milli>( std::chrono::steady_clock::now() - topology_done ).count() );
    SDL_LogInfo( SDL_LOG_CATEGORY_RENDER,
                 "fp3d: PMX %s loaded (%u vertices, %u bones, %u morphs, %u textures, %u fallback textures), texture edge cap=%u",
                 result.metadata.version.c_str(), static_cast<unsigned>( parsed.vertices ),
                 static_cast<unsigned>( parsed.bones ), static_cast<unsigned>( parsed.morphs ),
                 static_cast<unsigned>( result.textures.size() ), static_cast<unsigned>( substituted ), max_edge );
    SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: PMX texture disk cache %u/%u hit", cache_hits,
                 static_cast<unsigned>( result.textures.size() ) );
    SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: PMX CPU model prepared (ms=%.3f)",
                 std::chrono::duration<double, std::milli>(
                     std::chrono::steady_clock::now() - load_start ).count() );
    return share_model_resource( std::move( result ) );
}

} // namespace fp3d_player_model
