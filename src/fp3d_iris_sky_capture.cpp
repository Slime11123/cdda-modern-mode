#include "fp3d_iris_block_light.h"

#if defined(TILES) && defined(ENABLE_FP3D)
#include <unordered_map>

#include "fp3d_snapshot.h"
#include "level_cache.h"
#include "map.h"
#include "map_scale_constants.h"

namespace fp3d_iris
{
std::vector<block_light_source> capture_sky_exposure( const fp3d_snapshot::scene_snapshot &scene,
        const map &here )
{
    std::unordered_map<point_bub_ms, std::array<std::uint8_t, OVERMAP_HEIGHT + 1>> columns;
    std::vector<block_light_source> exposed;
    for( const auto &tile : scene.cells ) {
        // The overhead camera labels actual rendered terrain as remembered
        // when its column is occluded from the avatar. Its static topology
        // is still available and can receive direct sky light.
        if( ( tile.known != fp3d_snapshot::knowledge::visible && !scene.camera_geometry &&
              !tile.exterior_only ) ||
            tile.cutaway_ceiling ||
            ( tile.ceiling_present && !tile.glass_ceiling ) ) {
            continue;
        }
        const auto at = here.get_bub( tile.position );
        if( at.z() < 0 || !here.inbounds( at ) ) {
            continue;
        }
        const auto &level = here.get_cache_ref( at.z() );
        const auto point = at.xy();
        if( level.outside_cache_dirty || level.transparency_cache_dirty.any() ||
            level.transparency_cache[point] <= LIGHT_TRANSPARENCY_SOLID ) {
            continue;
        }
        if( !here.supports_zlevels() ) {
            if( level.outside_cache[point] && !tile.glass_ceiling ) {
                exposed.push_back( { tile.position, max_block_light } );
            }
            continue;
        }
        auto [column, inserted] = columns.try_emplace( point );
        if( inserted ) {
            // A floor receives sky light on its top side. Glass transmits
            // that light to the next storey, even when the roof is out of view.
            int incoming = max_block_light;
            for( int z = OVERMAP_HEIGHT; z >= 0 && incoming > 0; --z ) {
                const auto &above = here.get_cache_ref( z );
                if( above.floor_cache_dirty || above.transparency_cache_dirty.any() ||
                    above.transparency_cache[point] <= LIGHT_TRANSPARENCY_SOLID ) {
                    break;
                }
                column->second[z] = static_cast<std::uint8_t>( incoming );
                if( z == 0 || above.floor_cache[point] ) {
                    break;
                }
                // The native floor cache already treats TRANSPARENT_FLOOR as open.
                const std::string &terrain = here.ter( tripoint_bub_ms( point, z ) ).id().str();
                if( terrain.find( "glass" ) != std::string::npos && fp3d_snapshot::is_glass_roof( terrain ) ) {
                    incoming -= glass_light_loss;
                }
            }
        }
        const int light = column->second[at.z()];
        if( light > 0 && ( light < max_block_light ||
                          ( level.outside_cache[point] && !tile.glass_ceiling ) ) ) {
            exposed.push_back( { tile.position, light } );
        }
    }
    return exposed;
}

block_light_levels scene_sky_light( const fp3d_snapshot::scene_snapshot &scene, const map &here )
{
    const auto exposed = capture_sky_exposure( scene, here );
    auto levels = scene_sky_light( scene, exposed );
    // The exposure capture verifies roof and native outside caches. Apply
    // verified surface samples even to exterior-only geometry excluded from
    // propagation; do not seed unseen interiors or change block light.
    for( const auto &source : exposed ) {
        levels.try_emplace( source.position, source.level );
    }
    return levels;
}
} // namespace fp3d_iris
#endif
