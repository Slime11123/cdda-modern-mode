#include "fp3d_fling.h"
#include "realtime_fling.h"
#include "fp3d_snapshot.h"
#include "fp3d_peer_scene.h"
#include "fp3d_udp_plants.h"
#include "fp3d_peer_vehicles.h"
#include "fp3d_scene.h"
#include "fp3d_interaction.h"
#if defined(_WIN32) && defined(TILES) && defined(ENABLE_FP3D)
#include "fp3d_admission.h"
#endif
#include "fp3d_regression.h"

#if defined(TILES) && defined(ENABLE_FP3D)
#include <utility>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <tuple>

#include "game.h"
#include "level_cache.h"
#include "lightmap.h"
#include "npc.h"
#include "omdata.h"
#include "overmap.h"
#include "overmapbuffer.h"

#include "game_constants.h"

#include "avatar.h"
#include "cata_tiles.h"
#include "fp3d_creature_icons.h"
#include "realtime_monster_fall.h"
#include "realtime_monster_attack.h"
#include "character.h"
#include "character_id.h"
#include "creature_tracker.h"
#include "enums.h"
#include "field.h"
#include "field_type.h"
#include "effect.h"
#include "fp3d_camera.h"
#include "fp3d_cell_index.h"
#include "fp3d_pit.h"
#include "fp3d_ramp.h"
#include "item.h"
#include "item_location.h"
#include "itype.h"
#include "map.h"
#include "map_memory.h"
#include "mapdata.h"
#include "mapgen.h"
#include "monster.h"
#include "fp3d_zombie_speed.h"
#include "tile_variation.h"
#include "mtype.h"
#include "mutation.h"
#include "options.h"
#include "planar_visibility.h"
#include "fp3d_horizons.h"
#include "submap.h"
#include "type_id.h"
#include "veh_type.h"
#include "vehicle.h"
#include "realtime_vehicle.h"
#include "realtime_cabin_sight.h"
#include "realtime_session.h"
#include "vpart_position.h"
#include "weather.h"
#include "weather_gen.h"

namespace fp3d_snapshot
{
std::optional<water_traits> terrain_water( const ter_t &definition )
{
    using flag = ter_furn_flag;
    if( !definition.has_flag( flag::TFLAG_SWIMMABLE ) ) {
        if( definition.id.str() == "t_puddle" || definition.id.str() == "t_puddle_underground" ) {
            return water_traits{ water_depth::shallow };
        }
        return std::nullopt;
    }
    water_traits water;
    if( definition.has_flag( flag::TFLAG_DEEP_WATER ) ) {
        water.depth = water_depth::deep;
    } else if( definition.has_flag( flag::TFLAG_SHALLOW_WATER ) ) {
        water.depth = water_depth::shallow;
    }
    water.current = definition.has_flag( flag::TFLAG_CURRENT );
    water.salt = definition.has_flag( flag::TFLAG_SALT_WATER ) ||
                 definition.liquid_source_item_id.str() == "salt_water";
    water.sewage = definition.liquid_source_item_id.str() == "water_sewage";
    water.submerged = definition.has_flag( flag::TFLAG_WATER_CUBE );
    return water;
}

namespace
{
const std::array<tripoint_rel_ms, 4> ground_directions{ tripoint_rel_ms::south,
    tripoint_rel_ms::east, tripoint_rel_ms::west, tripoint_rel_ms::north };

bool has_ground_connections( const cell &tile )
{
    if( fp3d_scene::water_surface_offset( tile ) < 0.f && !tile.exterior_only ) {
        return true;
    }
    if( tile.kind != terrain_kind::floor || !tile.floor_present || tile.is_ramp ) {
        return false;
    }
    if( fp3d_pit::open( tile.terrain ) ) {
        return !tile.exterior_only;
    }
    if( tile.terrain == "t_metal_floor" || tile.terrain == "t_grate" ) {
        return true;
    }
    for( const std::string_view prefix : { "t_grass", "t_dirt", "t_sand", "t_clay", "t_moss", "t_gravel" } ) {
        if( tile.terrain.compare( 0, prefix.size(), prefix ) == 0 ) {
            return true;
        }
    }
    return false;
}

template<typename Lookup>
void update_ground_connections( cell &tile, const Lookup &lookup )
{
    if( tile.ground_connections < 0 ) {
        return;
    }
    tile.ground_connections = 0;
    const bool water = fp3d_scene::water_surface_offset( tile ) < 0.f;
    const bool pit = fp3d_pit::open( tile.terrain );
    for( unsigned i = 0; i < ground_directions.size(); ++i ) {
        const auto *neighbour = lookup( tile.position + ground_directions[i] );
        if( neighbour && ( pit ? !neighbour->exterior_only && fp3d_pit::connects_art( neighbour->terrain ) :
                           neighbour->ground_connections >= 0 &&
                           ( neighbour->terrain == tile.terrain ||
                             ( water && fp3d_scene::water_surface_offset( *neighbour ) < 0.f ) ) ) ) {
            tile.ground_connections |= 1 << i;
        }
    }
}

template<typename Lookup>
void update_field_connections( cell &tile, const Lookup &lookup )
{
    for( auto &field : tile.ground_fields ) {
        field.connections = 0;
        if( tile.known != knowledge::visible ) {
            continue;
        }
        for( unsigned i = 0; i < ground_directions.size(); ++i ) {
            const auto *neighbour = lookup( tile.position + ground_directions[i] );
            if( neighbour && neighbour->known == knowledge::visible &&
                std::any_of( neighbour->ground_fields.begin(), neighbour->ground_fields.end(),
            [&]( const ground_field &other ) { return other.id == field.id; } ) ) {
                field.connections |= 1 << i;
            }
        }
    }
}

void refresh_changed_ground( scene_snapshot &scene, const std::vector<tripoint_abs_ms> &changed )
{
    if( changed.empty() ) {
        return;
    }
    fp3d_cell_index cells;
    cells.rebuild( scene.cells );
    const auto lookup = [&]( const tripoint_abs_ms &p ) { return cells.get( p ); };
    std::vector<bool> marked( scene.cells.size() );
    std::vector<size_t> dirty;
    const auto mark = [&]( const tripoint_abs_ms &p ) {
        if( const auto *tile = lookup( p ) ) {
            const size_t index = tile - scene.cells.data();
            if( !marked[index] ) {
                marked[index] = true;
                dirty.push_back( index );
            }
        }
    };
    for( const auto &p : changed ) {
        mark( p );
        for( const auto &dir : ground_directions ) {
            mark( p + dir );
        }
    }
    for( const size_t index : dirty ) {
        auto &tile = scene.cells[index];
        tile.ground_connections = has_ground_connections( tile ) ? 0 : -1;
    }
    for( const size_t index : dirty ) {
        update_ground_connections( scene.cells[index], lookup );
        update_field_connections( scene.cells[index], lookup );
    }
}
} // namespace

void connect_ground_terrain( scene_snapshot &scene )
{
    std::unordered_map<tripoint_abs_ms, const cell *> ground;
    for( auto &tile : scene.cells ) {
        tile.ground_connections = has_ground_connections( tile ) ? 0 : -1;
        if( tile.ground_connections >= 0 || fp3d_pit::connects_art( tile.terrain ) ) {
            ground.emplace( tile.position, &tile );
        }
    }
    const auto lookup = [&]( const tripoint_abs_ms &p ) -> const cell * {
        const auto entry = ground.find( p );
        return entry == ground.end() ? nullptr : entry->second;
    };
    for( auto &tile : scene.cells ) {
        update_ground_connections( tile, lookup );
    }
}

void connect_ground_fields( scene_snapshot &scene )
{
    std::unordered_map<tripoint_abs_ms, const cell *> coverings;
    for( const auto &tile : scene.cells ) {
        if( tile.known == knowledge::visible && !tile.ground_fields.empty() ) {
            coverings.emplace( tile.position, &tile );
        }
    }
    const auto lookup = [&]( const tripoint_abs_ms &p ) -> const cell * {
        const auto entry = coverings.find( p );
        return entry == coverings.end() ? nullptr : entry->second;
    };
    for( auto &tile : scene.cells ) {
        update_field_connections( tile, lookup );
    }
}

void reuse_geometry( scene_snapshot &scene, scene_snapshot *previous )
{
    const auto equal = []( const cell &a, const cell &b ) {
        if( !( a.water == b.water ) ||
            std::tie( a.position, a.terrain, a.roof_connections, a.ground_connections, a.wood_wall_tile,
                     a.kind,
                     a.vegetation, a.appliance, a.vegetation_height, a.pane, a.exterior_only,
                     a.ceiling_present, a.cutaway_ceiling, a.glass_ceiling, a.ceiling_surface, a.floor_present,
                     a.metal_deck_railing, a.open_structure_above, a.open_air, a.goes_up, a.goes_down, a.is_ramp,
                     a.ramp_delta, a.over_avatar_region ) !=
            std::tie( b.position, b.terrain, b.roof_connections, b.ground_connections, b.wood_wall_tile,
                     b.kind,
                     b.vegetation, b.appliance, b.vegetation_height, b.pane, b.exterior_only,
                     b.ceiling_present, b.cutaway_ceiling, b.glass_ceiling, b.ceiling_surface, b.floor_present,
                     b.metal_deck_railing, b.open_structure_above, b.open_air, b.goes_up, b.goes_down, b.is_ramp,
                     b.ramp_delta, b.over_avatar_region ) ||
            bool( a.furniture ) != bool( b.furniture ) || bool( a.stairs ) != bool( b.stairs ) ) {
            return false;
        }
        if( a.furniture && ( a.furniture->id != b.furniture->id ||
                             a.furniture->shape != b.furniture->shape ||
                             a.furniture_turns != b.furniture_turns ) ) { return false; }
        if( a.stairs && std::tie( a.stairs->rows, a.stairs->width, a.stairs->south, a.stairs->east ) !=
            std::tie( b.stairs->rows, b.stairs->width, b.stairs->south, b.stairs->east ) ) { return false; }
        return a.ground_fields.size() == b.ground_fields.size() &&
               std::equal( a.ground_fields.begin(), a.ground_fields.end(), b.ground_fields.begin(),
        []( const ground_field &x, const ground_field &y ) {
            return x.id == y.id && x.intensity == y.intensity && x.connections == y.connections;
        } );
    };
    scene.geometry_generation = scene.render_generation;
    if( !scene.terrain_layout_generation ) {
        scene.terrain_layout_generation = scene.render_generation;
    }
    if( scene.visibility_base || scene.terrain_delta_base || !previous || !previous->geometry_generation ) {
        return;
    }
    // Both ranges come from the peer's ordered XY map, then its ordered
    // storeys. Merge absolute positions only after a physical mismatch.
    const auto peer_delta = [&]() {
        if( !scene.peer_terrain_serial || !previous->peer_terrain_serial ||
            scene.origin.z() != previous->origin.z() || scene.peer_cutaway != previous->peer_cutaway ) {
            return;
        }
        const auto before = []( const cell &a, const cell &b ) {
            return std::tie( a.exterior_only, a.position ) < std::tie( b.exterior_only, b.position );
        };
        const auto &old = previous->cells;
        const auto &next = scene.cells;
        const size_t limit = old.size() / 2;
        size_t i = 0;
        size_t j = 0;
        while( i < old.size() || j < next.size() ) {
            if( j == next.size() || ( i < old.size() && before( old[i], next[j] ) ) ) {
                scene.terrain_changes.push_back( old[i++].position );
            } else if( i == old.size() || before( next[j], old[i] ) ) {
                scene.terrain_changes.push_back( next[j++].position );
            } else {
                if( !equal( old[i], next[j] ) || old[i].furniture_turns != next[j].furniture_turns ) {
                    scene.terrain_changes.push_back( next[j].position );
                } else if( old[i].known != next[j].known ) {
                    scene.terrain_mask_changes.push_back( j );
                }
                ++i;
                ++j;
            }
            if( scene.terrain_changes.size() + scene.terrain_mask_changes.size() > limit ) {
                scene.terrain_changes.clear();
                scene.terrain_mask_changes.clear();
                return;
            }
        }
        scene.terrain_delta_base = previous->geometry_generation;
    };
    if( scene.cells.size() != previous->cells.size() ) {
        peer_delta();
        return;
    }
    // Received maps can change exploration or lighting knowledge while
    // retaining the exact physical cells. Compare the entire physical input
    // before reusing anything, including stairs, furnishings and fields.
    for( size_t i = 0; i < scene.cells.size(); ++i ) {
        if( !equal( scene.cells[i], previous->cells[i] ) ) {
            scene.visibility_changes.clear();
            peer_delta();
            return;
        }
        if( scene.cells[i].known != previous->cells[i].known ) {
            scene.visibility_changes.push_back( i );
        }
    }
    if( previous->terrain_layout_generation ) {
        scene.terrain_layout_generation = previous->terrain_layout_generation;
    }
    if( scene.visibility_changes.empty() ) {
        scene.geometry_generation = previous->geometry_generation;
    } else {
        scene.visibility_base = previous->geometry_generation;
        for( const size_t i : scene.visibility_changes ) {
            previous->cells[i].known = scene.cells[i].known;
        }
    }
    scene.cells = std::move( previous->cells );
}

std::vector<fp3d_furniture::part> climb_parts( const cell &tile )
{
    if( tile.kind == terrain_kind::downspout ) {
        return {
            { 0, -.33f, .13f, .13f, .10f, fp3d_camera::floor_height, true },
            { 0, -.33f, .18f, .18f, .48f, .54f, true },
            { 0, -.33f, .18f, .18f, 1.60f, 1.66f, true },
            { 0, -.23f, .13f, .30f, .04f, .17f },
            { 0, -.39f, .13f, .24f, 2.05f, fp3d_camera::floor_height }
        };
    }
    if( tile.kind != terrain_kind::ladder ) {
        return {};
    }
    const float top = tile.goes_up ? fp3d_camera::floor_height : .62f;
    std::vector<fp3d_furniture::part> result{
        { -.26f, -.32f, .06f, .07f, 0, top },
        { .26f, -.32f, .06f, .07f, 0, top }
    };
    for( float height = .22f; height + .025f <= top; height += .28f ) {
        result.push_back( { 0, -.32f, .52f, .07f, height - .025f, height + .025f } );
    }
    return result;
}

std::vector<fp3d_furniture::part> stair_parts( const cell &tile )
{
    const auto section = tile.stairs.value_or( stair_section{} );
    std::vector<fp3d_furniture::part> result;
    for( int step = 0; step < 12; ++step ) {
        const float start = std::max( 0.0f, step * section.rows / 12.0f - section.south );
        const float end = std::min( 1.0f, ( step + 1 ) * section.rows / 12.0f - section.south );
        if( end > start ) {
            result.push_back( { 0, .5f - ( start + end ) / 2, 1, end - start,
                                0, fp3d_camera::floor_height * ( step + 1 ) / 12 } );
        }
    }
    return result;
}

void connect_stairs( scene_snapshot &scene )
{
    std::unordered_map<tripoint_abs_ms, size_t> remaining;
    std::vector<size_t> ordered;
    for( size_t i = 0; i < scene.cells.size(); ++i ) {
        auto &tile = scene.cells[i];
        tile.stairs.reset();
        if( !tile.exterior_only && ( tile.goes_up || tile.goes_down ) &&
            tile.terrain.find( "stairs" ) != std::string::npos ) {
            remaining.emplace( tile.position, i );
            ordered.push_back( i );
        }
    }
    std::sort( ordered.begin(), ordered.end(), [&]( size_t a, size_t b ) {
        const auto &p = scene.cells[a].position;
        const auto &q = scene.cells[b].position;
        return std::make_tuple( p.z(), p.y(), p.x() ) < std::make_tuple( q.z(), q.y(), q.x() );
    } );
    for( size_t index : ordered ) {
        const auto &anchor = scene.cells[index];
        if( !remaining.count( anchor.position ) ) {
            continue;
        }
        const auto matches = [&]( int x, int y ) {
            const auto it = remaining.find( anchor.position + tripoint_rel_ms( x, y, 0 ) );
            if( it == remaining.end() ) {
                return false;
            }
            const auto &other = scene.cells[it->second];
            return other.terrain == anchor.terrain && other.known == anchor.known &&
                   other.goes_up == anchor.goes_up && other.goes_down == anchor.goes_down;
        };
        int width = 1;
        while( matches( width, 0 ) ) {
            ++width;
        }
        int rows = 1;
        while( true ) {
            int x = 0;
            while( x < width && matches( x, rows ) ) {
                ++x;
            }
            if( x != width ) {
                break;
            }
            ++rows;
        }
        for( int y = 0; y < rows; ++y ) {
            for( int x = 0; x < width; ++x ) {
                const auto it = remaining.find( anchor.position + tripoint_rel_ms( x, y, 0 ) );
                scene.cells[it->second].stairs = stair_section{ rows, width, rows - y - 1, width - x - 1 };
                remaining.erase( it );
            }
        }
    }
    scene.stairs_connected = true;
}

std::string item_sprite_id( const item &object )
{
    const std::string &id = object.typeId().str();
    if( id == "corpse" && object.get_mtype() ) {
        return "corpse_" + object.get_mtype()->id.str();
    }
    return id;
}

namespace
{
// Distant overmap tiles have no generated map squares to inspect. Select the
// closest native wall material for each building family; the renderer takes
// its actual colour/texture from the player's active tileset.
std::string overmap_wall_material( const oter_t &terrain )
{
    const std::string id = terrain.get_type_id().str();
    const std::string land = terrain.get_land_use_code().str();
    const auto contains = [&]( const char *term ) {
        return id.find( term ) != std::string::npos;
    };
    if( contains( "brick" ) ) {
        return "t_brick_wall";
    }
    if( contains( "log_cabin" ) || contains( "log_house" ) ) {
        return "t_wall_log";
    }
    if( contains( "wood" ) || contains( "cabin" ) || contains( "bungalow" ) ||
        contains( "farmhouse" ) || contains( "farm_house" ) ) {
        return "t_wall_wood";
    }
    if( contains( "metal" ) || contains( "warehouse" ) || contains( "hangar" ) ||
        contains( "factory" ) || contains( "storage_unit" ) ) {
        return "t_wall_metal";
    }
    if( contains( "apartment" ) || contains( "office" ) || contains( "hospital" ) ||
        contains( "school" ) || contains( "hotel" ) || contains( "bank" ) ||
        contains( "police" ) || contains( "prison" ) || contains( "tower" ) ||
        land == "residential_high" || land == "residential_multi" ||
        land == "urban_public_institutional" ) {
        return "t_concrete_wall";
    }
    if( contains( "house" ) || land.compare( 0, 12, "residential_" ) == 0 ) {
        return "t_wall_wood";
    }
    if( contains( "store" ) || contains( "shop" ) || contains( "restaurant" ) ||
        contains( "s_gas" ) || land == "commercial" ) {
        return "t_brick_wall";
    }
    if( land == "industrial" ) {
        return "t_wall_metal";
    }
    return "t_wall";
}

bool overmap_building( const oter_t &terrain )
{
    const auto &type = terrain.get_type_id().obj();
    const std::string_view vision = type.vision_levels.str();
    if( terrain.has_flag( oter_flags::road ) || terrain.has_flag( oter_flags::highway ) ||
        terrain.has_flag( oter_flags::bridge ) || terrain.is_water() || terrain.is_wooded() ||
        vision == "large_pavement" || vision == "roof_or_air" ) {
        return false;
    }
    // These categories also control how the overmap represents buildings at a distance.
    const auto &land = terrain.get_land_use_code().str();
    if( vision == "isolated_building" || vision == "city_building" || vision == "large_building" ||
        vision == "large_city_building" || vision == "industrial_building" ||
        vision == "large_industrial_building" || vision == "warehouse" ||
        vision == "isolated_tower" || vision == "alien_tower" ||
        land == "industrial" || land == "urban_public_institutional" || land == "commercial" ||
        land.compare( 0, 12, "residential_" ) == 0 || terrain.has_flag( oter_flags::has_sidewalk ) ||
        type.id.str().find( "house" ) != std::string::npos ||
        type.id.str().find( "apartment" ) != std::string::npos ) {
        return true;
    }
    if( type.uniform_terrain ) {
        return false;
    }
    const auto preview = mapgen_terrain_preview( terrain );
    return std::any_of( preview.begin(), preview.end(), []( const ter_id &id ) {
        return id->has_flag( ter_furn_flag::TFLAG_INDOORS );
    } ) && std::any_of( preview.begin(), preview.end(), []( const ter_id &id ) {
        return id->has_flag( ter_furn_flag::TFLAG_WALL ) &&
               !id->has_flag( ter_furn_flag::TFLAG_NATURAL_UNDERGROUND );
    } );
}

float overmap_building_height( const tripoint_abs_omt &omt )
{
    // Overmap specials store each real upper storey at z=1,2,... and usually
    // place a separate roof over the last floor. The roof is not a storey.
    // Read existing overmap terrain only: no generation or unseen submaps.
    const auto column = overmap_buffer.get_existing_om_global( omt.xy() );
    int storeys = 1;
    for( int z = 1; column && z <= OVERMAP_HEIGHT; ++z ) {
        const oter_id &upper = column.om->ter( tripoint_om_omt( column.local.xy(), z ) );
        if( upper == oter_id() ) {
            break;
        }
        const oter_t &upper_terrain = upper.obj();
        const auto &upper_type = upper_terrain.get_type_id().obj();
        const auto &upper_id = upper_type.id.str();
        if( upper_id == "open_air" || upper_id == "field" ||
            upper_id == "empty_rock" || upper_id == "solid_earth" ||
            upper_type.vision_levels.str() == "roof_or_air" ||
            upper_id.find( "roof" ) != std::string::npos ||
            upper_terrain.has_flag( oter_flags::road ) ||
            upper_terrain.has_flag( oter_flags::highway ) ||
            upper_terrain.has_flag( oter_flags::bridge ) ||
            upper_terrain.is_water() || upper_terrain.is_wooded() ) {
            break;
        }
        ++storeys;
    }
    return storeys * fp3d_camera::floor_height;
}

void capture_landscape( scene_snapshot &scene, scene_snapshot *previous )
{
    // Existing overmap topology only: no map generation, entities, interiors,
    // exploration requirements or changes to the simulation's reality bubble.
    // Both 3D distance modes keep their geometry through dusk. The renderer
    // applies night lighting. Native visibility snapshots retain the daylight cutoff.
    if( scene.player_blind || !scene.sky.visible || scene.origin.z() < 0 ||
        ( !scene.camera_geometry && scene.sky.daylight < .25f ) ) {
        return;
    }
    constexpr int step = landscape_patch_size;
    constexpr int omt_side = SEEX * 2;
    constexpr int city_tiles = city_radius / omt_side;
    constexpr int width = 2 * city_tiles + 1;
    static_assert( landscape_radius + step + omt_side <= city_tiles * omt_side );
    const auto city_origin = project_to<coords::omt>( scene.origin );
    const auto northwest = city_origin + tripoint_rel_omt( -city_tiles, -city_tiles, -city_origin.z() );
    if( previous ) {
        scene.landscape_sources = std::move( previous->landscape_sources );
        scene.landscape = std::move( previous->landscape );
    }
    auto &sources = scene.landscape_sources;
    bool same = previous && previous->origin == scene.origin && sources.size() == width * width;
    sources.resize( width * width );
    // Resolve each intersecting overmap once per capture. Preserve the
    // row-major source layout and compare exact IDs even on a stationary
    // camera. An absent overmap must also clear any previous terrain.
    const auto [parent, corner] = project_remain<coords::om>( northwest.xy() );
    for( int y0 = 0, dy = 0; y0 < width; ++dy ) {
        const int local_y = dy == 0 ? corner.y() : 0;
        const int end_y = std::min( width, y0 + OMAPY - local_y );
        for( int x0 = 0, dx = 0; x0 < width; ++dx ) {
            const int local_x = dx == 0 ? corner.x() : 0;
            const int end_x = std::min( width, x0 + OMAPX - local_x );
            const overmap *om = overmap_buffer.get_existing( parent + point_rel_om( dx, dy ) );
            for( int y = y0; y < end_y; ++y ) {
                for( int x = x0; x < end_x; ++x ) {
                    auto &source = sources[y * width + x];
                    const auto live = om ? om->ter( tripoint_om_omt( local_x + x - x0, local_y + y - y0, 0 ) ) :
                                      oter_id();
                    if( source != live ) {
                        source = live;
                        same = false;
                    }
                }
            }
            x0 = end_x;
        }
        y0 = end_y;
    }
    if( same ) {
        for( auto &patch : scene.landscape ) {
            if( patch.building_height > 0 ) {
                patch.building_height = overmap_building_height( project_to<coords::omt>( patch.position ) );
            }
        }
        return;
    }
    scene.landscape.clear();
    scene.landscape.reserve( 1600 );
    const auto terrain_at = [&]( const tripoint_abs_omt &omt ) {
        const auto offset = omt - northwest;
        return sources[offset.y() * width + offset.x()];
    };
    const int first_x = scene.origin.x() - landscape_radius;
    const int first_y = scene.origin.y() - landscape_radius;
    const int left = scene.origin.x() - radius;
    const int right = scene.origin.x() + radius + 1;
    const int north = scene.origin.y() - radius;
    const int south = scene.origin.y() + radius + 1;
    const auto align = []( int value ) {
        return value - ( value % step + step ) % step;
    };
    const int near_left = align( first_x );
    const int near_north = align( first_y );
    const int near_right = align( scene.origin.x() + landscape_radius - 1 ) + step;
    const int near_south = align( scene.origin.y() + landscape_radius - 1 ) + step;
    // Keep the same palette in both rings, including water and wooded ground.
    const auto ground_for = []( const oter_t &terrain ) -> std::string_view {
        const auto &id = terrain.get_type_id().str();
        if( terrain.is_water() || terrain.is_river() || terrain.is_lake() ) {
            return "t_water_dp";
        }
        if( id.find( "road" ) != std::string::npos || id.find( "highway" ) != std::string::npos ||
            id.find( "bridge" ) != std::string::npos ) {
            return "t_pavement";
        }
        return terrain.is_wooded() ? "t_dirt" : "t_grass";
    };
    // Absolute alignment keeps textures and tree cards fixed while walking.
    for( int y = near_north; y < near_south; y += step ) {
        for( int x = near_left; x < near_right; x += step ) {
            const tripoint_abs_ms position( x, y, 0 );
            const auto omt = project_to<coords::omt>( position + tripoint_rel_ms( step / 2, step / 2, 0 ) );
            const auto &terrain = terrain_at( omt );
            if( terrain == oter_id() ) {
                continue;
            }
            const auto &definition = terrain.obj();
            const bool wooded = definition.is_wooded();
            const std::string ground( ground_for( definition ) );
            const auto append = [&]( int x0, int y0, int x1, int y1 ) {
                if( x1 > x0 && y1 > y0 ) {
                    scene.landscape.push_back( { tripoint_abs_ms( x0, y0, 0 ), ground,
                                                 wooded, x1 - x0, y1 - y0 } );
                }
            };
            if( x >= right || x + step <= left || y >= south || y + step <= north ) {
                append( x, y, x + step, y + step );
            } else {
                // Cut out the detailed region exactly, without seams or overlap.
                const int inner_left = std::max( x, left );
                const int inner_right = std::min( x + step, right );
                append( x, y, inner_left, y + step );
                append( inner_right, y, x + step, y + step );
                append( inner_left, y, inner_right, std::max( y, north ) );
                append( inner_left, std::min( y + step, south ), inner_right, y + step );
            }
        }
    }
    // Extend ground to the same range as the city silhouettes, using the
    // same overmap reads. Merge short runs of matching terrain to keep
    // instance counts and frustum bounds small; no distant trees or submaps.
    // An empty material means this terrain has no facade.
    std::unordered_map<oter_id, std::string> building_types;
    for( int dy = -city_tiles; dy <= city_tiles; ++dy ) {
        int run_left = 0;
        int run_right = 0;
        int row = 0;
        std::string_view material;
        const auto append_ground = [&]( int x0, int y0, int x1, int y1 ) {
            if( x0 < x1 && y0 < y1 ) {
                scene.landscape.push_back( { tripoint_abs_ms( x0, y0, 0 ), std::string( material ),
                                             false, x1 - x0, y1 - y0, 0, true, "t_wall" } );
            }
        };
        const auto flush = [&]() {
            if( material.empty() ) {
                return;
            }
            if( row >= near_south || row + omt_side <= near_north ||
                run_left >= near_right || run_right <= near_left ) {
                append_ground( run_left, row, run_right, row + omt_side );
            } else {
                const int x0 = std::max( run_left, near_left );
                const int x1 = std::min( run_right, near_right );
                append_ground( run_left, row, x0, row + omt_side );
                append_ground( x1, row, run_right, row + omt_side );
                append_ground( x0, row, x1, std::max( row, near_north ) );
                append_ground( x0, std::min( row + omt_side, near_south ), x1, row + omt_side );
            }
            material = {};
        };
        for( int dx = -city_tiles; dx <= city_tiles; ++dx ) {
            const auto omt = city_origin + tripoint_rel_omt( dx, dy, -city_origin.z() );
            const auto position = project_to<coords::ms>( omt );
            const int x = position.x();
            const int y = position.y();
            const auto &terrain = terrain_at( omt );
            if( terrain == oter_id() ) {
                flush();
                continue;
            }
            // Use the same building footprint on both sides of the ground LOD boundary.
            if( x >= right || x + omt_side <= left || y >= south || y + omt_side <= north ) {
                const auto [entry, inserted] = building_types.try_emplace( terrain );
                if( inserted && overmap_building( terrain.obj() ) ) {
                    entry->second = overmap_wall_material( terrain.obj() );
                }
                if( !entry->second.empty() ) {
                    scene.landscape.push_back( { position, {}, false, omt_side, omt_side,
                                                 overmap_building_height( omt ), false,
                                                 entry->second } );
                }
            }
            if( x >= near_left && x + omt_side <= near_right &&
                y >= near_north && y + omt_side <= near_south ) {
                flush();
                continue;
            }
            const auto ground = ground_for( terrain.obj() );
            if( material != ground || x != run_right || run_right - run_left >= 6 * omt_side ) {
                flush();
                run_left = x;
                row = y;
                material = ground;
            }
            run_right = x + omt_side;
        }
        flush();
    }
}

float plant_height( const std::string &id )
{
    if( fp3d_models::undead() ) {
        const float height = fp3d_models::udp_foliage_height( id );
        if( height > 0 ) { return height; }
    }
    constexpr float hydrangea_height = 1.2f;
    if( id == "f_decorative_tree" ) { return 1.95f; }
    if( id == "f_mutant_tree_sprout" ) { return .19f; }
    if( id == "f_plant_seed" ) { return .02f; } // Surface decal.
    if( id == "t_tree_apple_vitrified" ) { return 4.6f; }
    if( id == "t_bamboo" ) { return .24f; }
    if( id == "t_bamboo_harvested" ) { return .14f; }
    if( id == "t_bamboo_long" ) { return .72f; }
    if( id == "t_bamboo_tall" ) { return 1.95f; }
    if( id == "t_bamboo_dead" ) { return 1.48f; }
    if( id == "f_alien_tendril" ) { return 1.0f; }
    if( id == "f_alien_zapper" ) { return 0.85f; }
    if( id == "f_crystalline_flower" ) { return 0.55f; }
    if( id == "f_flower_marloss" ) { return 0.55f; }
    if( id == "f_glowingbulb" ) { return 0.75f; }
    if( id == "f_vine_up" ) { return 2.3f; }
    if( id == "f_topiary_abstract" ) { return 1.6f; }
    if( id == "f_topiary_animal" ) { return 1.5f; }
    if( id == "f_topiary_dragon" ) { return 1.75f; }
    if( id == "f_nm_nether_grass" ) { return 0.45f; }
    if( id == "f_nm_nether_grass_tall" ) { return 1.15f; }
    if( id == "f_nm_nether_lichen" ) { return 0.16f; }
    if( id == "f_nm_nether_lily" ) { return 0.65f; }
    if( id == "f_nm_nether_patchwork" ) { return 0.22f; }
    if( id == "f_plant_seedling" ) { return 0.3f; }
    if( id == "f_plant_mature" ) { return 0.7f; }
    if( id == "f_plant_harvest" ) { return 0.85f; }
    if( id == "f_plant_unharvested_overgrown" ) { return 1.1f; }
    if( id == "f_dirtmound_shallow_seedling" ) { return 0.52f; }
    if( id == "f_dirtmound_shallow_mature" ) { return 0.98f; }
    if( id == "f_dirtmound_shallow_harvest" ) { return 0.98f; }
    if( id == "f_dirtmound_pile_seedling" ) { return 0.52f; }
    if( id == "f_dirtmound_pile_mature" ) { return 1.12f; }
    if( id == "f_dirtmound_pile_harvest" ) { return 1.12f; }
    if( id == "f_fungal_clump" || id == "f_fungal_mass" || id == "f_fungal_tangle" ||
        id == "t_fungus_colony" || id == "t_fungus_mound" ) { return .72f; }
    if( id == "f_sojourners_palm" ) { return 2.1f; }
    if( id == "f_wildpumpkin" || id == "f_wildsbeet" ) { return .43f; }
    // Hedges are barriers. Potted foliage is attached at the soil surface.
    if( id == "f_hedge_short" || id == "f_hedge_tall" || id == "f_indoor_plant" ||
        id == "f_indoor_plant_y" ) { return 0.f; }
    // These native plants do not all carry the FLOWER or SHRUB flag.
    if( id == "f_brambles" ) {
        return 1.2f;
    }
    if( id == "f_cattails" || id == "f_kelp_sugar" || id == "f_sunflower" ) {
        return .85f;
    }
    if( id == "f_datura" ) {
        return .5f;
    }
    if( id == "f_algae_green" || id == "f_algae_red" ||
        id == "f_bladderwrack" || id == "f_sea_lettuce" ) {
        return .35f;
    }
    if( id == "f_lilypad" ) {
        return 0.f; // The renderer lays the tile flat on the surface.
    }
    // UndeadPeople f_midden is a tangled triffid organic bush. Never create
    // a fake solid cylindrical machine from its vegetation-style sprite.
    if( id == "f_midden" ) {
        return .95f;
    }
    if( id == "t_grass" || id == "t_grass_dead" ) {
        return 0;
    }
    if( id == "t_grass_long" || id == "t_grass_tall" ) {
        return hydrangea_height;
    }
    const auto height = []( const auto & definition ) {
        if( definition.has_flag( ter_furn_flag::TFLAG_TREE ) ) {
            return 5.0f;
        }
        if( definition.has_flag( ter_furn_flag::TFLAG_YOUNG ) ) {
            return 2.2f;
        }
        if( definition.has_flag( ter_furn_flag::TFLAG_SHRUB ) ) {
            return hydrangea_height;
        }
        return definition.has_flag( ter_furn_flag::TFLAG_FLOWER ) ? .5f : 0.0f;
    };
    if( id.compare( 0, 2, "f_" ) == 0 ) {
        const furn_str_id definition( id );
        return definition.is_valid() ? height( definition.obj() ) : 0;
    }
    const ter_str_id definition( id );
    return definition.is_valid() ? height( definition.obj() ) : 0;
}

terrain_kind classify( const std::string &id )
{
    const ter_str_id terrain( id );
    if( !terrain.is_valid() ) {
        return terrain_kind::obstacle;
    }
    const ter_t &definition = terrain.obj();
    // The vitrified apple tree lacks TREE. Its cutout owns the silhouette.
    if( id == "t_tree_apple_vitrified" || id == "t_fungus_mound" || id == "t_fungus_colony" ) {
        return terrain_kind::floor;
    }
    if( id == "t_ladder_up" || id == "t_ladder_down" || id == "t_ladder_up_down" ) {
        return terrain_kind::ladder;
    }
    if( id == "t_gutter_downspout" || id == "t_vitrified_downspout" ) {
        return terrain_kind::downspout;
    }
    if( id.compare( 0, 12, "t_chainfence" ) == 0 ||
        id.compare( 0, 19, "t_chickenwire_fence" ) == 0 ||
        id == "t_fence" || id == "t_privacy_fence" || is_wood_fence_gate( id ) ||
        id == "t_fence_post" || id == "t_screened_porch_wall" ||
        id == "t_concrete_railing" || id == "t_railing" ||
        id == "t_metal_railing" || id == "t_fence_metal" ||
        is_prison_barrier( id ) || id == "t_glass_railing" || id == "t_guardrail" ||
        id == "t_guardrail_bg_dp" || id == "t_guardrail_hw_air" ) {
        return terrain_kind::fence;
    }
    if( broken_glass_wall( id ) ) {
        return terrain_kind::glass;
    }
    if( broken_glass_door( id ) ) {
        return terrain_kind::open_door;
    }
    const bool door_id = id.find( "door" ) != std::string::npos;
    if( definition.has_flag( ter_furn_flag::TFLAG_BARRICADABLE_DOOR_DAMAGED ) ||
        ( door_id && definition.has_flag( "BARRICADABLE_DOOR_REINFORCED_DAMAGED" ) ) ) {
        return terrain_kind::damaged_door;
    }
    const bool door = definition.has_flag( ter_furn_flag::TFLAG_DOOR ) ||
                      ( definition.movecost <= 0 && door_id &&
                        ( definition.has_flag( ter_furn_flag::TFLAG_LOCKED ) ||
                          definition.has_flag( ter_furn_flag::TFLAG_BARRICADABLE_DOOR ) ||
                          definition.has_flag( ter_furn_flag::TFLAG_BARRICADABLE_DOOR_REINFORCED ) ) );
    if( definition.movecost == 0 && id.find( "glass" ) != std::string::npos &&
        ( door || definition.has_flag( ter_furn_flag::TFLAG_WALL ) ) &&
        ( definition.has_flag( ter_furn_flag::TFLAG_TRANSPARENT ) ||
          definition.has_flag( ter_furn_flag::TFLAG_TRANSLUCENT ) ) ) {
        return terrain_kind::glass;
    }
    if( door ) {
        return terrain_kind::closed_door;
    }
    if( !definition.close.is_null() && definition.close.is_valid() &&
        ( door_id || definition.close->has_flag( ter_furn_flag::TFLAG_DOOR ) ) &&
        id.compare( 0, 9, "t_window_" ) != 0 ) {
        return terrain_kind::open_door;
    }
    if( definition.movecost > 0 && door_id &&
        id.size() >= 6 && id.compare( id.size() - 6, 6, "_frame" ) == 0 ) {
        return terrain_kind::open_door;
    }
    if( definition.has_flag( ter_furn_flag::TFLAG_WINDOW ) || id.compare( 0, 9, "t_window_" ) == 0 ||
        id == "t_curtains" ) {
        return terrain_kind::window;
    }
    if( definition.has_flag( ter_furn_flag::TFLAG_WALL ) ) {
        return terrain_kind::wall;
    }
    return definition.movecost == 0 ? terrain_kind::obstacle : terrain_kind::floor;
}

// Presentation-only actor scale from the F5 3D settings (50..130 %, default
// 80 %). Only the world-space billboard height changes, and the quad grows
// upwards from the actor's own feet, so ground contact, the tile centre, the
// equipment overlay alignment and the native 2D tile size all stay as
// they are. Map position, collision volume, speed, reach and game rules are
// never read or written here.
float actor_scale( bool character )
{
    const char *option = character ? "FP3D_NPC_SCALE" : "FP3D_MONSTER_SCALE";
    if( !has_option( option ) ) {
        return .8f;
    }
    const int percent = get_option<int>( option );
    if( percent < 50 || percent > 130 ) {
        return .8f;
    }
    return static_cast<float>( percent ) / 100.f;
}

sprite describe_creature( const Creature &critter, const avatar &you, const map &here,
                          bool realtime )
{
    sprite image;
    image.position = critter.pos_abs();
    const auto position = here.get_bub( image.position );
    if( here.inbounds( position ) ) {
        image.elevation = fp3d_pit::surface_height( here.ter( position ).id().str() );
    }
    image.is_avatar = &critter == &you;
    if( realtime ) {
        image.creature_entity_id = critter.realtime_entity_id();
        if( const float lift = realtime::fling_queue::height( image.creature_entity_id ) ) {
            image.elevation += fp3d_fling::clearance( lift, here.inbounds( position ) && !here.is_outside( position ) );
        }
        const auto &offset = critter.realtime_tile_position();
        image.realtime_offset = std::array<float, 2>{ static_cast<float>( offset[0] - 0.5 ),
                                static_cast<float>( offset[1] - 0.5 ) };
    }
    image.mirrored = !image.is_avatar && critter.facing == FacingDirection::LEFT;
    // Copy already-present native effect IDs once; never synthesize gameplay
    // statuses from damage or reveal unseen actor metadata.
    std::unordered_set<std::string> active_effects;
    for( const auto &active : critter.get_effects() ) {
        active_effects.insert( active.get().get_id().str() );
    }
    image.bleeding = active_effects.count( "bleed" ) != 0;
    switch( critter.get_size() ) {
        case creature_size::tiny:
            image.height = .35f;
            break;
        case creature_size::small:
            image.height = .8f;
            break;
        case creature_size::large:
            image.height = 2.4f;
            break;
        case creature_size::huge:
            image.height = 3.2f;
            break;
        default:
            break;
    }
    std::vector<std::string> character_status_icons;
    if( const monster *mon = critter.as_monster() ) {
        // Also identifies the visible actor for turn-based damage feedback.
        image.monster_sprite_roll = tile_variation::monster_roll( mon );
        if( mon->has_flag( mon_flag_COPY_AVATAR_LOOK ) || mon->has_flag( mon_flag_COPY_SUMMONER_LOOK ) ) {
            // Do not expose the true species beneath an apparent copied form.
            // A neutral placeholder is conservative until that form is supported.
            image.id = "unknown_monster";
            image.height = 1.8f;
        } else {
            image.id = mon->type->id.str();
            if( realtime && active_effects.count( "downed" ) ) {
                image.fall_frame = realtime::life::pose( mon, image.creature_entity_id );
            } else if( realtime && !realtime::life::revived.empty() &&
                       realtime::life::rising( realtime::life::pose( mon, image.creature_entity_id ) ) &&
                       get_option<bool>( "FP3D_CORPSE_REVIVAL" ) ) {
                image.fall_frame = realtime::life::pose( mon, image.creature_entity_id );
            } else if( realtime ) {
                image.attack_frame = realtime::monster_attack::pose( image.creature_entity_id );
            }
            if( realtime ) {
                if( const auto *change = realtime::evolution::lookup( image.creature_entity_id, image.id, true ) ) {
                    if( get_option<bool>( "FP3D_MONSTER_EVOLUTION" ) ) {
                        image.evolution = *change;
                    }
                }
            }
            image.zombie_playback_rate = fp3d_creature_walk::playback_rate( *mon );
            if( const float height = fitted_monster_height( image.id ); height > 0.f ) {
                image.height = height;
            }
            // Monster overlays are effect markers, rendered as separate badges.
            // Their oversized transparent canvases must not resize the body.
            // Only mark genuinely aggressive monsters with current native LOS.
            image.alerted = mon->attitude_to( you ) == Creature::Attitude::HOSTILE &&
                            mon->sees( here, you ) && !you.has_trait( trait_id( "INATTENTIVE" ) );
        }
    } else if( const Character *character = critter.as_character() ) {
        image.kind = sprite_kind::character;
        image.walk_actor = character->getID().get_value();
        static const efftype_id downed( "downed" );
        image.walk_eligible = !realtime::fling_queue::height( image.creature_entity_id ) &&
                              !realtime::fling_queue::moves_on_ground( image.creature_entity_id ) &&
                              ( !realtime || !character->has_effect( downed ) ) &&
                              !character->in_vehicle && !character->is_mounted() &&
                              !character->in_sleep_state() && !character->is_dead_state();
        image.male = character->male;
        const auto overrides = character->get_functioning_mutations( true, false,
        []( const mutation_branch & mutation ) {
            return mutation.override_look.has_value();
        } );
        if( overrides.empty() ) {
            image.id = critter.is_avatar() ? ( image.male ? "player_male" : "player_female" ) :
                       ( image.male ? "npc_male" : "npc_female" );
            image.overlays = character->get_overlay_ids();
        } else {
            image.id = overrides.front()->override_look->id;
            image.overlays = character->get_overlay_ids_when_override_look();
        }
        const std::string movement = character->current_movement_mode().str();
        image.overlays.erase( std::remove_if( image.overlays.begin(), image.overlays.end(),
        [&]( const auto & overlay ) {
            if( overlay.first == movement || overlay.first.compare( 0, 7, "effect_" ) == 0 ) {
                if( overlay.first != "effect_bleed" ) {
                    character_status_icons.emplace_back( "overlay_" + overlay.first );
                }
                return true;
            }
            return false;
        } ), image.overlays.end() );
    }
    for( const std::string &id : fp3d_creature_icons::priority ) {
        if( active_effects.count( id ) != 0 ) {
            image.status_icons.emplace_back( std::string( "overlay_effect_" ) + id );
        }
    }
    for( const std::string &icon : character_status_icons ) {
        if( std::find( image.status_icons.begin(), image.status_icons.end(), icon ) ==
            image.status_icons.end() ) {
            image.status_icons.push_back( icon );
        }
    }
    // Use the same native-size baseline as the avatar (medium = 1.8m).
    // The former extra 20% scale made zombies and NPCs dwarf the player.
    // The 3D settings then shrink the drawn billboard only (default 80%):
    // height stays native so picking and reach never change with a display
    // preference.
    if( image.is_avatar ) {
        image.height = you.is_crouching() ? 1.2f : 1.8f;
    } else {
        image.display_scale = actor_scale( image.kind == sprite_kind::character );
    }
    return image;
}

sprite describe_item( const item &object, const tripoint_abs_ms &position )
{
    sprite image;
    image.position = position;
    image.kind = sprite_kind::item;
    image.id = item_sprite_id( object );
    // Pulped, skinned and otherwise non-revivable corpses must lose the badge.
    image.revivable = object.can_revive();
    if( object.has_itype_variant() ) {
        image.variant = object.itype_variant().id;
    }
    image.height = .3f;
    return image;
}

// Native shadowcasting omits some upper facade cells beside visible exterior
// air. Also retain ray-visible facades behind a deep balcony;
// no furniture, items or creatures may use this presentation-only fallback.
bool exposed_surface( const avatar &you, const map &here, const tripoint_bub_ms &p,
                      const tripoint_bub_ms &player, int sight_range, bool beside_visible_air, bool blind )
{
    if( p.z() <= player.z() || blind || you.cant_see( p ) ||
        square_dist( player, p ) > sight_range ) {
        return false;
    }
    const terrain_kind kind = classify( here.ter( p ).id().str() );
    const bool facade = kind == terrain_kind::wall || kind == terrain_kind::window ||
                        kind == terrain_kind::glass || kind == terrain_kind::closed_door ||
                        kind == terrain_kind::open_door || kind == terrain_kind::damaged_door;
    // An unseen floor above the player is already represented by the room's
    // neutral ceiling. Only facade surfaces may bypass endpoint ray LOS.
    return facade ? ( beside_visible_air || here.sees( player, p, sight_range ) ) :
           ( beside_visible_air && here.sees( player, p, sight_range ) );
}

static bool native_tile_visible( const avatar &you, const map &here, const tripoint_bub_ms &p )
{
    if( !you.sees( here, p ) ) {
        return false;
    }
    const auto &visibility = here.get_visibility_variables_cache();
    return here.get_visibility( here.apparent_light_at( p, visibility ), visibility ) ==
           visibility_type::CLEAR;
}

using creatures_by_tile = std::unordered_multimap<tripoint_bub_ms, const Creature *>;

template<typename FurnitureLookup>
void capture_sprites( scene_snapshot &scene, const avatar &you, const map &here,
                      const tripoint_bub_ms &p, const creatures_by_tile &creatures,
                      bool strict_visibility, bool realtime, const FurnitureLookup &furniture_model )
{
    const auto tile = here.maptile_at( p );
    const auto [first, last] = creatures.equal_range( p );
    // Native light visibility computes the avatar's vision threshold (including
    // equipment and limb scores). Empty geometry must not pay that cost on
    // every step. Keep the exact check for every candidate entity/field/item.
    if( first == last && tile.get_item_count() == 0 && tile.get_field().field_count() == 0 ) {
        return;
    }
    // Creatures use the already-computed geometric visibility and native
    // concealment checks, not the overhead item/field light threshold.
    const bool outside_view = you.outside_realtime_view( here.get_abs( p ) );
    for( auto entry = first; entry != last; ++entry ) {
        const Creature &critter = *entry->second;
        if( you.Creature::sees( here, critter, true ) || ( outside_view && you.sees( here, critter ) ) ) {
            sprite image = describe_creature( critter, you, here, realtime );
            if( !image.id.empty() ) {
                scene.sprites.push_back( std::move( image ) );
            }
        }
    }
    if( strict_visibility || outside_view ) {
        ++scene.entity_visibility_checks;
        if( !native_tile_visible( you, here, p ) ) {
            return;
        }
    }
    const float ground_height = fp3d_pit::surface_height( here.ter( p ).id().str() );
    for( const auto &entry : tile.get_field() ) {
        const std::string &id = entry.first.id().str();
        const auto &definition = entry.first.obj();
        // Airborne and energy fields are billboards, not floor decals.
        // Use the native field definition so visible mod gases work as well.
        // Direction is a gameplay/UI marker, not a physical cloud.
        const bool airborne = definition.phase == phase_id::GAS && id != "fd_direction";
        const bool energy = definition.phase == phase_id::PLASMA || id == "fd_fatigue";
        const bool flame = id == "fd_flame_burst" || id == "fd_fire_vent" ||
                           id == "fd_incendiary";
        const bool cloud = airborne && !flame;
        if( ( airborne || energy ) && definition.display_field && entry.second.is_field_alive() ) {
            sprite image;
            image.position = here.get_abs( p );
            image.kind = sprite_kind::field;
            image.id = id;
            image.field_intensity = entry.second.get_field_intensity();
            image.field_emissive = entry.second.get_intensity_level().light_emitted > 0.f;
            image.height = ( cloud ? .95f : .75f ) + .15f * std::clamp( image.field_intensity, 1, 3 );
            image.elevation = ground_height + ( cloud ? .45f : 0.f );
            scene.sprites.push_back( std::move( image ) );
        }
    }
    // Most visible cells contain no items. Avoid field/container queries there.
    if( tile.get_item_count() > 0 && tile.get_field().displayed_field_type()->display_items &&
        here.could_see_items( p, you ) ) {
        const item &top_item = tile.get_uppermost_item();
        sprite image = describe_item( top_item, here.get_abs( p ) );
        const int native_item_light = top_item.getlight_emit();
        if( native_item_light > 0 ) {
            scene.lights.push_back( { here.get_abs( p ), light_kind::portable,
                                      static_cast<float>( native_item_light ), .3f,
                                      top_item.typeId().str() } );
        }
        image.multiple_items = tile.get_item_count() > 1;
        if( image.multiple_items && !image.revivable ) {
            const auto &stack = tile.get_items();
            image.revivable = std::any_of( stack.begin(), stack.end(), []( const item &entry ) {
                return entry.can_revive();
            } );
        }
        image.height = .7f;
        image.elevation = ground_height;
        const auto water = terrain_water( tile.get_ter_t() );
        if( water && !water->submerged && !here.has_furn( p ) && !here.veh_at( p ) ) {
            image.floating_item = true;
            image.elevation = fp3d_scene::water_surface_height;
        }
        if( const auto &furniture = furniture_model( here.furn( p ).id().str() ) ) {
            image.elevation += fp3d_furniture::item_surface( furniture->shape );
            if( furniture->shape == fp3d_furniture::kind::udp_glass_cabinet ) {
                // Fit the cutout inside the upper glass compartment at every
                // camera pitch, including a fully camera-facing overhead quad.
                image.height = .48f;
            }
        }
        scene.sprites.push_back( std::move( image ) );
    }
}
} // namespace

void capture_vehicle_root( fp3d_vehicle::vehicle_view &view, const vehicle *veh, bool realtime )
{
    view.origin = veh->pos_abs();
    view.realtime_entity_id = realtime ? veh->realtime_entity_id : 0;
    view.name = veh->name;
    view.angle_degrees = units::to_degrees( veh->pivot_rotation[0] );
    if( realtime && ( veh->realtime_pose || veh->is_on_ramp ) ) {
        const auto pose = ::realtime::ground_vehicle_pose( *veh );
        view.continuous = true;
        view.root_offset = { static_cast<float>( pose.x - view.origin.x() - 0.5 ),
                             static_cast<float>( pose.y - view.origin.y() - 0.5 ) };
        view.angle_degrees = static_cast<float>( pose.heading );
    }
    view.velocity_vmi = veh->velocity;
    const float pending_turn = std::remainder( units::to_degrees( veh->turn_dir -
                               veh->pivot_rotation[0] ), 360.0 );
    // Once the body takes the new heading, native movement still decays last_turn.
    view.steering_degrees = std::abs( pending_turn ) > .01f ? pending_turn :
                            units::to_degrees( veh->last_turn );
    view.engine_running = veh->engine_on;
    view.render_identity = reinterpret_cast<std::uintptr_t>( veh );
    view.pivot_x = veh->pivot_anchor[0].x();
    view.pivot_y = veh->pivot_anchor[0].y();
}

fp3d_vehicle::part_view capture_vehicle_part( const vehicle_part &part, int index_part,
        const tripoint_abs_ms &native_position )
{
    const vpart_info &info = part.info();
    fp3d_vehicle::part_view item;
    item.index = index_part;
    item.mount_x = part.mount.x();
    item.mount_y = part.mount.y();
    item.native_position = native_position;
    item.id = info.id.str();
    item.variant = part.variant;
    item.looks_like = info.looks_like;
    item.broken = part.is_broken();
    item.open = part.open;
    item.enabled = part.enabled && part.is_available();
    item.glazed_door = info.has_flag( VPFLAG_WINDOW );
    item.health = static_cast<float>( part.health_percent() );
    using role = fp3d_vehicle::role;
    const auto name_has = [&]( const char *needle ) {
        return item.id.find( needle ) != std::string::npos;
    };
    // A CDDA car DOOR also has WINDOW and BOARDABLE. The old
    // priority built giant glass boxes instead of red car doors.
    // Likewise, a CARGO/BOARDABLE trunk is *not* a seat!
    // Animal harnesses use the native wheel flag for traction,
    // but are not physical wheels in the 3D geometry.
    if( item.id == "yoke_harness" ) {
        item.kind = role::other;
    } else if( info.has_flag( VPFLAG_WHEEL ) ) {
        item.kind = role::wheel;
    } else if( info.has_flag( VPFLAG_ROOF ) ) {
        item.kind = role::roof;
    } else if( info.has_flag( "CURTAIN" ) || item.id == "wing_mirror" ) {
        item.kind = role::other;
    } else if( info.has_flag( "DOOR" ) || info.has_flag( VPFLAG_OPENABLE ) ) {
        // Opening tailgates and hatches are still movable doors.
        item.kind = role::door;
    } else if( name_has( "trunk" ) || name_has( "halfboard" ) ||
               ( name_has( "board" ) && !name_has( "dashboard" ) ) || name_has( "hatch" ) ||
               name_has( "hood" ) || name_has( "fender" ) ||
               name_has( "quarterpanel" ) || name_has( "bumper" ) ||
               name_has( "ram_" ) ) {
        item.kind = role::body;
    } else if( info.has_flag( VPFLAG_WINDOW ) ) {
        item.kind = role::window;
    } else if( info.has_flag( VPFLAG_ARMOR ) ) {
        item.kind = role::armor;
    } else if( info.has_flag( "SEAT" ) ) {
        item.kind = role::seat;
    } else if( info.has_flag( VPFLAG_ENGINE ) ) {
        item.kind = role::engine;
    } else if( ( part.is_light() && !name_has( "dashboard" ) ) ||
               name_has( "headlight" ) || name_has( "taillight" ) ||
               name_has( "brakelight" ) || name_has( "turn_signal" ) ) {
        item.kind = role::light;
    } else if( info.has_flag( VPFLAG_CARGO ) ) {
        item.kind = role::cargo;
    } else if( info.has_flag( "STRUCTURE" ) ||
               info.location == "structure" ) {
        item.kind = role::frame;
    } else {
        item.kind = role::other;
    }
    return item;
}

float peer_actor_scale( bool character )
{
    return actor_scale( character );
}

float vegetation_height( const std::string &id )
{
    return plant_height( id );
}

terrain_kind terrain_shape( const std::string &id )
{
    return classify( id );
}

static bool is_walkable_transparent_roof( const ter_t &definition )
{
    return definition.movecost > 0 &&
           definition.has_flag( ter_furn_flag::TFLAG_TRANSPARENT_FLOOR ) &&
           definition.has_flag( ter_furn_flag::TFLAG_TRANSPARENT );
}

bool is_glass_roof( const std::string &id )
{
    // The native skylight (t_glass_roof) is walkable roof glass: TRANSPARENT
    // keeps sight through it and TRANSPARENT_FLOOR keeps the roof usable.
    // Decide from the loaded definition rather than one mapgen ID, so a mod
    // glass roof inherits the same translucent pane instead of an opaque
    // sheet. A solid walkable floor without glass in its identity stays
    // opaque; ramps and open-air transitions are excluded by the glass test.
    const ter_str_id terrain( id );
    if( !terrain.is_valid() ) {
        return id == "t_glass_roof";
    }
    return id.find( "glass" ) != std::string::npos && is_walkable_transparent_roof( terrain.obj() );
}

bool is_glass_roof( const ter_t &definition )
{
    return is_walkable_transparent_roof( definition ) &&
           definition.id.str().find( "glass" ) != std::string::npos;
}

std::vector<fp3d_furniture::part> fence_parts( const std::array<bool, 4> &neighbours,
        bool posts_only )
{
    std::vector<fp3d_furniture::part> result{ { 0, 0, .06f, .06f, 0, 2.0f } };
    if( posts_only ) {
        return result;
    }
    auto linked = neighbours;
    if( std::none_of( linked.begin(), linked.end(), []( bool value ) { return value; } ) ) {
        linked[1] = linked[3] = true;
    }
    for( int direction = 0; direction < 4; ++direction ) {
        if( !linked[direction] ) {
            continue;
        }
        const bool east_west = direction % 2 != 0;
        const float sign = direction < 2 ? 1.0f : -1.0f;
        result.push_back( { east_west ? sign * .25f : 0, east_west ? 0 : -sign * .25f,
                            east_west ? .5f : 0, east_west ? 0 : .5f, .06f, 1.94f } );
    }
    return result;
}

float fitted_monster_height( std::string_view id )
{
    if( id == "mon_zombie_winged" ) {
        return 1.8f;
    }
    if( id == "mon_mi_go" || id == "mon_mi_go_guard" || id == "mon_mi_go_scout" ||
        id == "mon_mi_go_slaver" || id == "mon_mi_go_surgeon" ) {
        return 2.02f;
    }
    return 0.f;
}

bool fence_connects( const std::string &a, const std::string &b )
{
    if( a == b ) {
        return true;
    }
    const auto starts = []( const std::string & id, const std::string & prefix ) {
        return id.compare( 0, prefix.size(), prefix ) == 0;
    };
    const auto chain = [&]( const std::string &id ) {
        return starts( id, "t_chainfence" ) || starts( id, "t_chickenwire_fence" ) ||
               id == "t_screened_porch_wall" || id == "t_quietfarm_border_fence" ||
               id == "t_vitrified_chickenwire_fence" || is_chain_gate( id );
    };
    const auto steel = []( const std::string &id ) {
        return id == "t_fence_metal" || id == "t_metal_railing" || is_metal_gate( id );
    };
    const auto picket = []( const std::string &id ) {
        return id == "t_fence" || is_picket_gate( id );
    };
    const auto wire = []( const std::string &id ) {
        return id == "t_fence_wire" || id == "t_fence_barbed" || id == "t_fence_post" ||
               id == "t_vitrified_fence_barbed" || id == "t_vitrified_fence_post";
    };
    const auto splitrail = [&]( const std::string &id ) {
        return starts( id, "t_splitrail_fence" ) || id == "t_wattle_fence";
    };
    return ( chain( a ) && chain( b ) ) ||
           ( picket( a ) && picket( b ) ) ||
           ( steel( a ) && steel( b ) ) ||
           ( wire( a ) && wire( b ) ) ||
           ( splitrail( a ) && splitrail( b ) ) ||
           ( starts( a, "t_privacy_fence" ) && starts( b, "t_privacy_fence" ) ) ||
           ( starts( a, "t_guardrail" ) && starts( b, "t_guardrail" ) );
}

bool is_connected_fence_prop( const std::string &id )
{
    const auto *prop = fp3d_furniture::world_prop( id );
    if( !prop ) {
        return false;
    }
    using fp3d_furniture::kind;
    return prop->shape == kind::prop_wire || prop->shape == kind::prop_barbed ||
           prop->shape == kind::prop_ropefence || prop->shape == kind::prop_railfence ||
           ( prop->shape == kind::prop_chainmesh && id != "t_retractable_gate_l" );
}

bool is_chain_gate( const std::string &id )
{
    return id == "t_chaingate_c" || id == "t_chaingate_o" || id == "t_chaingate_l" ||
           id == "t_chickenwire_gate_c" || id == "t_chickenwire_gate_o" ||
           id == "t_quietfarm_border_fence_closed" || id == "t_quietfarm_border_fence_open";
}

std::vector<fp3d_furniture::part> glass_barrier_parts( bool railing,
        const std::array<bool, 4> &neighbours, bool covered, bool broken )
{
    const float height = railing ? 1.10f : fp3d_camera::floor_height - ( covered ? .08f : 0.f );
    const float sill = railing ? .12f : .055f;
    constexpr float frame = .06f;
    constexpr float post = .085f;
    // Start each span at the post face so their caps never overlap.
    const float span = broken ? .5f : .5f - post / 2;
    const float center = .5f - span / 2;
    auto links = neighbours;
    if( std::none_of( links.begin(), links.end(), []( bool connected ) { return connected; } ) ) {
        links[1] = links[3] = true;
    }
    std::vector<fp3d_furniture::part> parts;
    if( !broken ) {
        parts.push_back( { 0, 0, post, post, 0, height } );
    }
    for( unsigned direction = 0; direction < links.size(); ++direction ) {
        if( !links[direction] ) {
            continue;
        }
        const bool along_x = direction % 2 != 0;
        const float offset = ( direction == 1 || direction == 2 ) ? center : -center;
        const float x = along_x ? offset : 0.f;
        const float z = along_x ? 0.f : offset;
        if( !broken ) {
            parts.push_back( { x, z, along_x ? span : frame, along_x ? frame : span,
                               height - frame, height } );
        }
        parts.push_back( { x, z, along_x ? span : frame, along_x ? frame : span,
                           sill - .04f, sill } );
        parts.push_back( { x, z, along_x ? span : .012f, along_x ? .012f : span,
                           sill, height - frame, false, true } );
    }
    return parts;
}

bool chain_gate_along_x( const std::array<bool, 4> &neighbours )
{
    // Native neighbour order: north, east, south, west.
    return int( neighbours[1] ) + int( neighbours[3] ) >=
           int( neighbours[0] ) + int( neighbours[2] );
}

std::vector<fp3d_furniture::part> chain_gate_parts( const std::string &id, bool along_x, float inward )
{
    if( !is_chain_gate( id ) ) {
        return {};
    }
    using part = fp3d_furniture::part;
    constexpr float top = 2.02f;
    const bool opened = fence_gate_open( id );
    // The two boundary posts remain fixed while the door leaf pivots around
    // its left hinge. No full-cell slab or invisible panel for open doors.
    std::vector<part> frame{
        { -.46f, 0, .075f, .075f, 0, top },
        { .46f, 0, .075f, .075f, 0, top },
        { -.46f, 0, .13f, .13f, top - .08f, top + .04f },
        { .46f, 0, .13f, .13f, top - .08f, top + .04f }
    };
    // The real fixed upper crossmember stays in place while the leaf opens.
    frame.push_back( { 0, 0, .93f, .055f, 1.97f, 2.03f } );
    if( opened ) {
        // Follow the V12 visible hinged leaf: the open wire panel swings
        // about x=-.425 and extends towards negative z, not a ghost
        // crosswise wall remaining in the closed position.
        frame.push_back( { -.425f, -.03f, .057f, .057f, .18f, 1.87f } );
        frame.push_back( { -.425f, -.74f, .057f, .057f, .18f, 1.87f } );
        for( const float y : { .20f, 1.85f } ) {
            frame.push_back( { -.425f, -.385f, .056f, .77f, y - .03f, y + .03f } );
        }
        frame.push_back( { -.425f, -.74f, .11f, .085f, .91f, 1.08f } );
    } else {
        // Rectangular hollow leaf, separate from the two exterior posts.
        frame.push_back( { -.36f, 0, .055f, .055f, .16f, 1.89f } );
        frame.push_back( { .36f, 0, .055f, .055f, .16f, 1.89f } );
        for( const float y : { .16f, 1.87f } ) {
            frame.push_back( { 0, 0, .76f, .052f, y - .026f, y + .026f } );
        }
        frame.push_back( { .365f, .035f, .095f, .085f, .91f, 1.07f } ); // latch
        if( id == "t_chaingate_l" ) {
            frame.push_back( { .365f, .095f, .095f, .07f, .84f, .94f } ); // padlock
        }
    }
    if( opened && inward > 0.f ) {
        for( part &p : frame ) {
            p.z = -p.z;
        }
    }
    if( !along_x ) {
        for( part &p : frame ) {
            p = fp3d_furniture::rotated( p, 1 );
        }
    }
    return frame;
}

std::vector<fp3d_furniture::part> terrain_model_parts( const std::string &id,
        const std::array<bool, 4> &neighbours, float inward )
{
    if( is_connected_fence_prop( id ) ) {
        const auto shape = fp3d_furniture::world_prop( id )->shape;
        const auto &pieces = fp3d_furniture::parts( shape );
        auto post = pieces.front();
        post.x = 0;
        std::vector<fp3d_furniture::part> result{ post };
        auto links = neighbours;
        if( std::none_of( links.begin(), links.end(), []( bool linked ) { return linked; } ) ) {
            links[1] = links[3] = true;
        }
        const bool mesh = shape == fp3d_furniture::kind::prop_chainmesh;
        const size_t last = mesh ? 4 : pieces.size();
        for( size_t dir = 0; dir < links.size(); ++dir ) {
            if( !links[dir] ) {
                continue;
            }
            const unsigned turn = ( dir + 3 ) % 4;
            for( size_t i = 2; i < last; ++i ) {
                auto piece = pieces[i];
                // Keep the half of the native kit extending from the shared post.
                if( piece.x < 0 ) {
                    continue;
                }
                if( piece.width == 1.f ) {
                    piece.x = .25f;
                    piece.width = .50f;
                }
                result.push_back( fp3d_furniture::rotated( piece, turn ) );
            }
            if( mesh ) {
                // This span is rendered as lattice and also supplies its picking bounds.
                result.push_back( fp3d_furniture::rotated( { .25f, 0, .50f, .025f, .13f, 1.91f,
                                  false, true }, turn ) );
            }
        }
        return result;
    }
    using part = fp3d_furniture::part;
    if( is_prison_barrier( id ) ) {
        constexpr float height = fp3d_camera::floor_height;
        const bool door = id != "t_bars";
        const bool open = id == "t_door_bar_o";
        std::vector<part> geometry;
        for( const float x : { -.47f, .47f } ) {
            geometry.push_back( { x, 0.f, .06f, .11f, 0.f, height } );
        }
        // The sprite has a continuous perimeter and a horizontal centre rail.
        for( const float y : { 0.f, height - .07f } ) {
            geometry.push_back( { 0.f, 0.f, .94f, .09f, y, y + .07f } );
        }
        for( const float y : { .075f, height * .5f, height - .145f } ) {
            geometry.push_back( { open ? -.43f : 0.f, open ? -.24f : 0.f,
                                  open ? .065f : door ? .86f : .94f,
                                  open ? .48f : .07f, y, y + .055f } );
        }
        for( int i = 1; i <= 3; ++i ) {
            const float offset = -.42f + .21f * i;
            geometry.push_back( { open ? -.43f : offset, open ? ( offset - .42f ) * .54f : 0.f,
                                  .047f, .047f, .095f, height - .09f } );
        }
        if( door ) {
            geometry.push_back( { open ? -.43f : .33f, open ? -.428f : 0.f,
                                  open ? .085f : .16f, open ? .095f : .088f, .88f, 1.15f } );
        }
        if( open && inward > 0.f ) {
            for( auto &piece : geometry ) {
                piece.z = -piece.z;
            }
        }
        if( !chain_gate_along_x( neighbours ) ) {
            for( auto &piece : geometry ) {
                piece = fp3d_furniture::rotated( piece, 1 );
            }
        }
        return geometry;
    }
    if( is_wood_fence_gate( id ) ) {
        const bool privacy = id.compare( 0, 9, "t_privacy" ) == 0;
        const float height = privacy ? 2.16f : 1.03f;
        const bool open = id.back() == 'o';
        std::vector<part> parts{
            { -.45f, 0, .10f, .11f, 0, height },
            { .45f, 0, .10f, .11f, 0, height }
        };
        if( privacy ) {
            for( int plank = 0; plank < 7; ++plank ) {
                parts.push_back( { ( plank - 3 ) * .114f, 0, .112f, .077f, .04f, height - .03f } );
            }
            for( const float y : { .46f, 1.55f } ) {
                parts.push_back( { 0, 0, .83f, .095f, y, y + .10f } );
            }
        } else {
            for( const float y : { .31f, .77f } ) {
                parts.push_back( { 0, 0, .83f, .092f, y, y + .105f } );
            }
            for( const float x : { -.35f, .35f } ) {
                parts.push_back( { x, 0, .07f, .08f, .22f, .98f } );
            }
        }
        if( open ) {
            for( size_t i = 2; i < parts.size(); ++i ) {
                parts[i] = swing_door_part( parts[i], inward > 0.f ? 1.f : -1.f );
            }
        }
        if( !chain_gate_along_x( neighbours ) ) {
            for( auto &piece : parts ) {
                piece = fp3d_furniture::rotated( piece, 1 );
            }
        }
        return parts;
    }
    if( is_picket_gate( id ) ) {
        const bool open = id == "t_fencegate_o";
        std::vector<part> parts{
            { -.455f, 0.f, .09f, .10f, 0.f, 1.13f },
            { .455f, 0.f, .09f, .10f, 0.f, 1.13f }
        };
        for( const float y : { .32f, .76f } ) {
            parts.push_back( { open ? -.40f : 0.f, open ? -.39f : 0.f,
                               open ? .045f : .78f, open ? .78f : .045f, y, y + .084f } );
        }
        for( const float offset : { -.31f, -.155f, 0.f, .155f, .31f } ) {
            const float x = open ? -.40f : offset;
            const float z = open ? offset - .39f : 0.f;
            parts.push_back( { x, z, open ? .05f : .105f, open ? .105f : .05f, .06f, 1.02f } );
            parts.push_back( { x, z, open ? .05f : .064f, open ? .064f : .05f, 1.02f, 1.08f } );
        }
        if( open && inward > 0.f ) {
            for( auto &piece : parts ) {
                piece.z = -piece.z;
            }
        }
        if( !chain_gate_along_x( neighbours ) ) {
            for( auto &piece : parts ) {
                piece = fp3d_furniture::rotated( piece, 1 );
            }
        }
        return parts;
    }
    if( is_metal_gate( id ) ) {
        constexpr float height = 1.68f;
        const bool open = id == "t_gate_metal_o";
        const bool along_x = chain_gate_along_x( neighbours );
        std::vector<part> parts{
            { -.46f, 0, .075f, .075f, 0, height },
            { .46f, 0, .075f, .075f, 0, height }
        };
        for( const float y : { .15f, height - .08f } ) {
            parts.push_back( { open ? -.42f : 0.f, open ? -.42f : 0.f,
                               open ? .04f : .84f, open ? .84f : .04f, y, y + .04f } );
        }
        for( int bar = 0; bar <= 6; ++bar ) {
            const float offset = .14f * bar;
            parts.push_back( { open ? -.42f : offset - .42f, open ? -offset : 0.f,
                               .028f, .028f, .15f, height - .04f } );
        }
        if( open && inward > 0.f ) {
            for( auto &piece : parts ) {
                piece.z = -piece.z;
            }
        }
        if( !along_x ) {
            for( auto &piece : parts ) {
                piece = fp3d_furniture::rotated( piece, 1 );
            }
        }
        return parts;
    }
    if( id == "t_radio_tower" ) {
        // Thin targeting proxies follow the open 3D steel frame. Never make
        // the entire transparent tile an invisible solid ray-hit box.
        constexpr float half = .34f;
        const float height = fp3d_camera::floor_height;
        std::vector<part> result;
        result.reserve( 64 );
        for( const float x : { -half, half } ) {
            for( const float z : { -half, half } ) {
                result.push_back( { x, z, .095f, .095f, 0, height } );
            }
        }
        for( int level = 0; level <= 2; ++level ) {
            const float y = height * level / 2.f;
            for( const float side : { -half, half } ) {
                result.push_back( { 0, side, .74f, .075f,
                                    std::max( 0.f, y - .04f ), std::min( height, y + .04f ) } );
                result.push_back( { side, 0, .075f, .74f,
                                    std::max( 0.f, y - .04f ), std::min( height, y + .04f ) } );
            }
        }
        // Three short proxies per diagonal face brace, including the central
        // X intersections, approximate the actual tilted beams for picking.
        for( int level = 0; level < 2; ++level ) {
            for( int sample = 0; sample < 3; ++sample ) {
                const float t = ( sample + .5f ) / 3.f;
                const float y = height * ( level + t ) / 2.f;
                const float across = half * ( 2.f * t - 1.f );
                for( const float side : { -half, half } ) {
                    for( const float sign : { -1.f, 1.f } ) {
                        result.push_back( { across * sign, side, .27f, .09f,
                                            std::max( 0.f, y - .20f ), std::min( height, y + .20f ) } );
                        result.push_back( { side, across * sign, .09f, .27f,
                                            std::max( 0.f, y - .20f ), std::min( height, y + .20f ) } );
                    }
                }
            }
        }
        return result;
    }
    if( id == "t_column" || id == "t_pillar" ||
        id == "t_little_column" || id == "t_column_halfway" ) {
        const bool little = id == "t_little_column";
        const float shaft = little ? .36f : id == "t_pillar" ? .61f : .52f;
        const float height = id == "t_column_halfway" ? 1.49f : 3.0f;
        const float cap = shaft + .12f;
        return {
            { 0, 0, cap, cap, 0, .17f },            // stone plinth
            { 0, 0, shaft, shaft, .17f, height - .17f },
            { 0, 0, cap, cap, height - .17f, height },
            { 0, .5f * shaft + .012f, .18f, .025f, .32f, height - .32f }
        };
    }
    const bool picket = id == "t_fence";
    const bool privacy = id == "t_privacy_fence";
    const bool concrete = id == "t_concrete_railing";
    const bool wood = id == "t_railing";
    const bool metal_fence = id == "t_fence_metal";
    const bool steel = id == "t_metal_railing" || metal_fence;
    const bool road = guardrail_ground( id ) != nullptr;
    if( !picket && !privacy && !concrete && !wood && !steel && !road ) {
        return {};
    }
    // The UndeadPeople t_fence is a simple low white picket fence, not a
    // wrought-iron railing.  Leave space between the individual uprights.
    const float height = privacy ? 2.16f : picket ? 1.16f :
                         concrete ? 1.06f : road ? .76f : metal_fence ? 1.68f : 1.11f;
    const float thickness = concrete ? .14f : road ? .11f : picket ? .073f :
                            steel ? .043f : .095f;
    std::vector<part> out;
    out.reserve( privacy || picket ? 36 : 14 );
    // Each tile contributes one central post and half-rails connecting to
    // neighbours. A standalone segment is a full E-W tile, not one point.
    const float post = picket || road ? .105f : thickness + ( steel ? .023f : .09f );
    out.push_back( { 0, 0, post, post, 0, height } );
    const float cap = picket ? .067f : post + ( steel ? .022f : .06f );
    if( picket ) {
        out.back().top -= .08f;
    }
    if( !road ) {
        out.push_back( { 0, 0, cap, cap, height - .08f, height } );
    }
    auto links = neighbours;
    if( std::none_of( links.begin(), links.end(), []( bool linked ) { return linked; } ) ) {
        links[1] = links[3] = true;
    }
    for( unsigned direction = 0; direction < links.size(); ++direction ) {
        if( !links[direction] ) {
            continue;
        }
        const bool east_west = direction % 2 == 1;
        const float sign = direction == 1 || direction == 2 ? 1.f : -1.f;
        const float x = east_west ? sign * .25f : 0.f;
        const float z = east_west ? 0.f : sign * .25f;
        const float along_x = east_west ? .50f : thickness;
        const float along_z = east_west ? thickness : .50f;
        if( privacy ) {
            // Full-height planks and their horizontal backing strips.
            for( int n = 0; n < 4; ++n ) {
                const float at = sign * ( n == 3 ? .445f : .075f + n * .115f );
                out.push_back( { east_west ? at : 0.f, east_west ? 0.f : at,
                                 east_west ? .110f : .085f, east_west ? .085f : .110f,
                                 .04f, height - .03f } );
            }
            out.push_back( { x, z, along_x, along_z, .46f, .56f } );
            out.push_back( { x, z, along_x, along_z, 1.55f, 1.65f } );
        } else if( picket ) {
            // Two slender uprights per half-tile, painted cream-white as in
            // the UndeadPeople artwork.  No painted-on black shadow stripes.
            for( int n = 0; n < 2; ++n ) {
                const float at = sign * ( .17f + n * .20f );
                const float px = east_west ? at : 0.f;
                const float pz = east_west ? 0.f : at;
                out.push_back( { px, pz, east_west ? .093f : .05f,
                                 east_west ? .05f : .093f, .065f, height - .09f } );
                out.push_back( { px, pz, east_west ? .055f : .05f,
                                 east_west ? .05f : .055f, height - .09f, height - .035f } );
            }
            out.push_back( { x, z, along_x, along_z, .35f, .42f } );
            out.push_back( { x, z, along_x, along_z, .80f, .88f } );
        } else if( concrete ) {
            // Raised cement rail and a second lower brace; never a flat road
            // marking. Central posts occupy each original game tile.
            out.push_back( { x, z, along_x, along_z, .40f, .56f } );
            out.push_back( { x, z, along_x, along_z, .79f, .97f } );
        } else if( road ) {
            // Two shallow ribs run along the beam and meet at tile edges.
            out.push_back( { x, z, along_x, along_z, .52f, .76f } );
            const float rib_x = east_west ? .50f : .15f;
            const float rib_z = east_west ? .15f : .50f;
            out.push_back( { x, z, rib_x, rib_z, .53f, .58f } );
            out.push_back( { x, z, rib_x, rib_z, .70f, .75f } );
        } else if( steel ) {
            out.push_back( { x, z, along_x, along_z, height - .045f, height } );
            out.push_back( { x, z, along_x, along_z, .14f, .175f } );
            for( const float distance : { .13f, .25f, .38f } ) {
                const float at = sign * distance;
                out.push_back( { east_west ? at : 0.f, east_west ? 0.f : at,
                                 .028f, .028f, .175f, height - .045f } );
            }
        } else {
            // Wooden or wrought-metal railings are spaced open with upper
            // and lower bars instead of a solid billboard.
            out.push_back( { x, z, along_x, along_z, .31f, .40f } );
            out.push_back( { x, z, along_x, along_z, .81f, .91f } );
        }
    }
    return out;
}

std::string closed_door_id( const std::string &id )
{
    const ter_str_id type( id );
    if( !type.is_valid() || type->close.is_null() || !type->close.is_valid() ) {
        return {};
    }
    return type->close.str();
}

fp3d_furniture::part swing_door_part( fp3d_furniture::part part, float inward, bool right_hinge )
{
    const float sign = right_hinge ? -1.f : 1.f;
    const float hinge = sign * -.45f;
    const float x = part.x;
    part.x = hinge - sign * inward * part.z;
    part.z = inward * ( sign * ( x - hinge ) + .04f );
    std::swap( part.width, part.depth );
    return part;
}

const std::vector<fp3d_furniture::part> &door_parts( terrain_kind kind )
{
    constexpr float top = fp3d_camera::floor_height;
    static const std::vector<fp3d_furniture::part> closed{ { 0, 0, .98f, .16f, 0, top } };
    static const std::vector<fp3d_furniture::part> open{
        { -.44f, 0, .12f, .12f, 0, top }, { .44f, 0, .12f, .12f, 0, top },
        { 0, 0, .98f, .16f, 2.1f, top }
    };
    static const std::vector<fp3d_furniture::part> damaged{
        { 0, 0, .98f, .16f, 0, .34f },
        { -.325f, 0, .33f, .16f, .34f, .85f }, { .365f, 0, .25f, .16f, .34f, .85f },
        { 0, 0, .98f, .16f, .85f, .95f },
        { -.3925f, 0, .195f, .16f, .95f, 1.76f }, { .3375f, 0, .305f, .16f, .95f, 1.76f },
        { 0, 0, .98f, .16f, 1.76f, top }
    };
    static const std::vector<fp3d_furniture::part> glass{
        { -.47f, 0, .06f, .10f, 0, top }, { .47f, 0, .06f, .10f, 0, top },
        { 0, 0, .88f, .10f, 0, .06f }, { 0, 0, .88f, .10f, top - .08f, top }
    };
    if( kind == terrain_kind::open_door ) {
        return open;
    }
    if( kind == terrain_kind::damaged_door ) {
        return damaged;
    }
    return kind == terrain_kind::glass ? glass : closed;
}

prepare_timing prepare_view( avatar &you, map &here )
{
    prepare_timing timing;
    const auto p = you.pos_bub( here );
    if( !here.inbounds( p ) ) {
        return timing;
    }
    const auto milliseconds = []( const std::chrono::steady_clock::time_point &from,
                                  const std::chrono::steady_clock::time_point &to ) {
        return std::chrono::duration<double, std::milli>( to - from ).count();
    };
    const auto step_started = std::chrono::steady_clock::now();
    fp3d_regression::turn_probe probe( "snapshot_prepare_map" );
    here.build_map_cache( p.z() );
    const auto player_layer_finished = std::chrono::steady_clock::now();
    timing.player_layer_ms = milliseconds( step_started, player_layer_finished );
    probe.stage( "snapshot_prepare_lower_lighting" );
    if( here.supports_zlevels() ) {
        // The player-layer build already updated shared geometry, vehicle
        // occlusion and sight caches for all z-levels. Keep the original
        // player-first, then bottom-to-top lightmap order: each call also
        // propagates sunlight through the other storeys.
        const int lowest = std::max( -OVERMAP_DEPTH, p.z() - below_for_storey( p.z() ) );
        for( int z = lowest; z < p.z(); ++z ) {
            here.generate_lightmap( z );
            ++timing.extra_layer_calls;
        }
    }
    const auto extra_layers_finished = std::chrono::steady_clock::now();
    timing.extra_layers_ms = milliseconds( player_layer_finished, extra_layers_finished );
    probe.stage( "snapshot_prepare_visibility" );
    // The 3D path skips the native 2D map draw, so nothing under it reads the
    // visibility cache of the storeys below the player - only the player's own
    // level is consumed (HUD/minimap, aiming and the snapshot freshness check).
    // Native callers keep the recursive default; a switch back to 2D recomputes
    // the lower storeys through handle_action()/map::draw().
    here.update_visibility_cache( p.z(), false );
    const auto visibility_finished = std::chrono::steady_clock::now();
    timing.visibility_ms = milliseconds( extra_layers_finished, visibility_finished );
    probe.stage( "snapshot_prepare_memory" );
    you.prepare_map_memory_region(
        here.get_abs( p - tripoint_rel_ms( radius, radius, 0 ) ),
        here.get_abs( p + tripoint_rel_ms( radius, radius, 0 ) ) );
    const auto memory_finished = std::chrono::steady_clock::now();
    timing.memory_ms = milliseconds( visibility_finished, memory_finished );
    timing.total_ms = milliseconds( step_started, memory_finished );
    fp3d_regression::prepare_costs( timing.total_ms, timing.player_layer_ms,
                                    timing.extra_layers_ms, timing.visibility_ms,
                                    timing.extra_layer_calls );
    return timing;
}

// The capture walks 121x121 cells per storey and stays inside one submap for
// 12 consecutive cells, so resolve the memorized submap once per submap rather
// than once per cell. The per-cell lookup (submap hash plus the timed-event
// check inside should_show_map_memory) was the dominant cost of the cell loop.
class memorized_reader
{
    public:
        explicit memorized_reader( const avatar &you ) : you_( you ) {}
        const memorized_tile &at( const tripoint_abs_ms &abs )
        {
            tripoint_abs_sm sm;
            point_sm_ms loc;
            std::tie( sm, loc ) = coords::project_remain<coords::sm>( abs );
            if( !resolved_ || sm != cached_sm_ ) {
                resolved_ = true;
                cached_sm_ = sm;
                cached_ = you_.get_memorized_submap( sm );
            }
            return cached_ ? cached_->get_tile( loc ) : mm_submap::default_tile;
        }
    private:
        const avatar &you_;
        tripoint_abs_sm cached_sm_;
        const mm_submap *cached_ = nullptr;
        bool resolved_ = false;
};

static bool select_pointer_room( scene_snapshot &scene, const avatar &you, const map &here,
                                 std::optional<tripoint_abs_ms> target, scene_snapshot *previous )
{
    std::optional<cutaway_room> selected;
    const auto seed = target ? here.get_bub( *target ) : tripoint_bub_ms::zero;
    // Static building structure is already in the live camera snapshot. Native
    // visibility gates contents, not whether its roof can be lifted from above.
    if( scene.camera_cutaway && target && !you.is_blind() && scene.origin == you.pos_abs() &&
        seed.z() == scene.origin.z() && here.inbounds( seed ) && !here.is_outside( seed ) ) {
        constexpr int reach = 8;
        constexpr int width = reach * 2 + 1;
        const auto topology_at = [&]( const tripoint_bub_ms &p ) -> unsigned char {
            if( !here.inbounds( p ) ) { return 0; }
            const auto &ter = here.ter( p ).obj();
            const auto kind = classify( here.ter( p ).id().str() );
            if( ter.has_flag( ter_furn_flag::TFLAG_WALL ) ||
                ter.has_flag( ter_furn_flag::TFLAG_DOOR ) ||
                kind == terrain_kind::window || kind == terrain_kind::closed_door ||
                kind == terrain_kind::open_door || kind == terrain_kind::damaged_door ) {
                return 2; // Boundary included, but doors/windows never connect rooms.
            }
            // Furniture must not divide a room or hide the floor under it.
            return !here.is_outside( p ) && ter.movecost > 0 && here.has_floor( p ) ? 1 : 0;
        };
        const auto sample = [&]( const tripoint_abs_ms &anchor ) {
            std::array<unsigned char, width * width> topology;
            size_t index = 0;
            const auto center = here.get_bub( anchor );
            for( int dy = -reach; dy <= reach; ++dy ) {
                for( int dx = -reach; dx <= reach; ++dx ) {
                    topology[index++] = topology_at( center + tripoint_rel_ms( dx, dy, 0 ) );
                }
            }
            return topology;
        };
        auto &source = previous ? previous->pointer_room : scene.pointer_room;
        const auto *cached = source ? &*source : nullptr;
        if( cached && cached->anchor.z() == seed.z() &&
            ( cached->anchor == *target || ( !cached->clipped &&
              cached->interior.count( *target ) != 0 ) ) ) {
            const auto topology = sample( cached->anchor );
            if( std::equal( topology.begin(), topology.end(), cached->topology.begin(),
                            cached->topology.end() ) ) {
                if( previous ) {
                    scene.pointer_room = std::move( source );
                    source.reset();
                }
                return false;
            }
        }
        if( topology_at( seed ) == 1 ) {
            cutaway_room room;
            room.anchor = *target;
            const auto topology = sample( room.anchor );
            room.topology.assign( topology.begin(), topology.end() );
            std::vector<unsigned char> visited( width * width, 0 );
            const auto local_index = [&]( const tripoint_bub_ms &p ) {
                return ( p.y() - seed.y() + reach ) * width + p.x() - seed.x() + reach;
            };
            std::vector<tripoint_bub_ms> pending{ seed };
            visited[local_index( seed )] = 1;
            for( size_t head = 0; head < pending.size(); ++head ) {
                const auto from = pending[head];
                room.interior.insert( here.get_abs( from ) );
                room.columns.insert( here.get_abs( from ) );
                for( const auto &dir : { tripoint_rel_ms::north, tripoint_rel_ms::east,
                         tripoint_rel_ms::south, tripoint_rel_ms::west } ) {
                    const auto next = from + dir;
                    if( std::abs( next.x() - seed.x() ) > reach ||
                        std::abs( next.y() - seed.y() ) > reach ) {
                        room.clipped = true;
                        continue;
                    }
                    const auto i = local_index( next );
                    if( visited[i] ) { continue; }
                    visited[i] = 1;
                    if( room.topology[i] == 1 ) { pending.push_back( next ); }
                    if( room.topology[i] == 2 ) { room.columns.insert( here.get_abs( next ) ); }
                }
            }
            // Include corner wall caps without flooding across the diagonal.
            for( const auto &from : pending ) {
                for( int dy = -1; dy <= 1; ++dy ) {
                    for( int dx = -1; dx <= 1; ++dx ) {
                        const auto next = from + tripoint_rel_ms( dx, dy, 0 );
                        if( std::abs( next.x() - seed.x() ) > reach ||
                            std::abs( next.y() - seed.y() ) > reach ) { continue; }
                        const auto i = local_index( next );
                        if( !visited[i] && room.topology[i] == 2 ) {
                            visited[i] = 1;
                            room.columns.insert( here.get_abs( next ) );
                        }
                    }
                }
            }
            selected = std::move( room );
        }
    }
    const bool changed = bool( selected ) != bool( scene.pointer_room ) ||
                         ( selected && scene.pointer_room && selected->columns != scene.pointer_room->columns );
    scene.pointer_room = std::move( selected );
    return changed;
}

bool update_pointer_room( scene_snapshot &scene, const avatar &you, const map &here,
                          std::optional<tripoint_abs_ms> target )
{
    return select_pointer_room( scene, you, here, target, nullptr );
}

// The terrain model can be open even when native movement treats the tile as
// a solid obstacle. Follow looks_like for modded variants of these models.
static bool open_support( const ter_t &terrain )
{
    const auto is_support = []( const std::string &id ) {
        return id == "t_radio_tower" || id == "t_column" || id == "t_pillar" ||
               id == "t_column_halfway" || id == "t_little_column" ||
               ( classify( id ) == terrain_kind::fence && id != "t_privacy_fence" ) ||
               is_chain_gate( id );
    };
    return terrain.has_flag( "FP3D_OPEN_SUPPORT" ) || is_support( terrain.id.str() ) ||
           ( !terrain.looks_like.empty() && is_support( terrain.looks_like ) ) ||
           ( terrain.has_flag( ter_furn_flag::TFLAG_THIN_OBSTACLE ) &&
             terrain.has_flag( ter_furn_flag::TFLAG_TRANSPARENT ) &&
             !terrain.has_flag( ter_furn_flag::TFLAG_WINDOW ) );
}

static bool enclosure( const map &here, const tripoint_bub_ms &p )
{
    const auto &terrain = here.ter( p ).obj();
    const auto &furn = here.furn( p ).obj();
    const auto kind = classify( terrain.id.str() );
    const bool open_furniture = furn.has_flag( "FP3D_OPEN_SUPPORT" ) ||
                                ( furn.has_flag( ter_furn_flag::TFLAG_THIN_OBSTACLE ) &&
                                  furn.has_flag( ter_furn_flag::TFLAG_TRANSPARENT ) );
    return ( !open_furniture && ( furn.has_flag( ter_furn_flag::TFLAG_WALL ) ||
                                  furn.has_flag( ter_furn_flag::TFLAG_DOOR ) ||
                                  furn.has_flag( ter_furn_flag::TFLAG_WINDOW ) ) ) ||
           ( !open_support( terrain ) && ( kind == terrain_kind::wall ||
             kind == terrain_kind::window || kind == terrain_kind::glass ||
             kind == terrain_kind::open_door || kind == terrain_kind::closed_door ||
             kind == terrain_kind::damaged_door || kind == terrain_kind::fence ) );
}

static std::unordered_set<tripoint_bub_ms> open_structure_tiles( const map &here,
        const tripoint_bub_ms &player, int max_z )
{
    std::unordered_set<tripoint_bub_ms> result;
    if( player.z() >= max_z || !here.inbounds( player ) ||
        !here.has_floor( player ) || enclosure( here, player ) ) {
        return result;
    }
    const auto within = [&]( const tripoint_bub_ms &p ) {
        return here.inbounds( p ) && std::abs( p.x() - player.x() ) <= SEEX * 2 &&
               std::abs( p.y() - player.y() ) <= SEEY * 2;
    };
    const std::array<tripoint_rel_ms, 4> directions{ tripoint_rel_ms::north,
        tripoint_rel_ms::east, tripoint_rel_ms::south, tripoint_rel_ms::west
    };
    const auto has_cover = [&]( const tripoint_bub_ms &p ) {
        const auto above = p + tripoint_rel_ms::above;
        return here.inbounds( above ) && here.has_floor( above ) &&
               !here.is_open_air( above ) && !enclosure( here, above );
    };
    std::vector<tripoint_bub_ms> seeds{ player };
    for( int z = player.z(); z < max_z && !seeds.empty(); ++z ) {
        std::unordered_set<tripoint_bub_ms> visited;
        std::vector<tripoint_bub_ms> next_storey;
        for( const auto &seed : seeds ) {
            if( !has_cover( seed ) || enclosure( here, seed ) || !visited.insert( seed ).second ) {
                continue;
            }
            std::vector<tripoint_bub_ms> footprint{ seed };
            std::unordered_set<tripoint_bub_ms> exterior;
            for( size_t i = 0; i < footprint.size(); ++i ) {
                const auto p = footprint[i];
                for( const auto &dir : directions ) {
                    const auto next = p + dir;
                    if( !within( next ) || visited.count( next ) || enclosure( here, next ) ) {
                        continue;
                    }
                    if( has_cover( next ) ) {
                        visited.insert( next );
                        footprint.push_back( next );
                    } else {
                        const auto &terrain = here.ter( next ).obj();
                        const auto &furniture = here.furn( next ).obj();
                        // The outside cache pads INDOORS tiles by one cell.
                        // A roofed porch can open directly onto that halo.
                        if( !terrain.has_flag( ter_furn_flag::TFLAG_INDOORS ) &&
                            !furniture.has_flag( ter_furn_flag::TFLAG_INDOORS ) &&
                            ( terrain.movecost > 0 || here.is_open_air( next ) ) ) {
                            exterior.insert( next );
                        }
                    }
                }
            }
            // A connected footprint needs multiple real openings to uncovered
            // exterior. A doorway, skylight or missing wall tile is insufficient.
            if( footprint.size() < 2 || exterior.size() < 2 ) {
                continue;
            }
            for( const auto &p : footprint ) {
                const auto above = p + tripoint_rel_ms::above;
                result.insert( above );
                next_storey.push_back( above );
            }
        }
        seeds = std::move( next_storey );
    }
    return result;
}

// Read the same ramp profile as the terrain renderer, even where an overhead
// cutaway has removed one of the two copies of the road from the snapshot.
static float road_height( const map &here, const tripoint_abs_ms &native, int origin_z,
                          double x, double y )
{
    const float base = ( native.z() - origin_z ) * fp3d_camera::floor_height;
    const auto p = here.get_bub( native );
    if( !here.inbounds( p ) ) {
        return base;
    }
    const auto terrain = here.ter( p );
    const auto &id = terrain.id().str();
    const auto &def = terrain.obj();
    if( !fp3d_ramp::paired( id ) && !def.has_flag( ter_furn_flag::TFLAG_RAMP ) &&
        !def.has_flag( ter_furn_flag::TFLAG_RAMP_UP ) && !def.has_flag( ter_furn_flag::TFLAG_RAMP_DOWN ) ) {
        return base;
    }
    struct ramp_tile {
        tripoint_abs_ms position;
        std::string terrain;
        int ramp_delta;
    };
    const bool down = fp3d_ramp::downward( id ) || def.has_flag( ter_furn_flag::TFLAG_RAMP_DOWN );
    const ramp_tile tile{ native, id, down ? -1 : 1 };
    ramp_tile neighbor{};
    const auto plane = fp3d_ramp::plane( tile, [&]( const tripoint_abs_ms &q ) -> const ramp_tile * {
        const auto local = here.get_bub( q );
        if( !here.inbounds( local ) ) {
            return nullptr;
        }
        neighbor.terrain = here.ter( local ).id().str();
        return &neighbor;
    } );
    return base + plane.height( static_cast<float>( x - native.x() - .5 ),
                                static_cast<float>( y - native.y() - .5 ) );
}

static void project_cabin_point( const fp3d_vehicle::vehicle_view &car,
                                 const tripoint_abs_ms &tile, std::array<float, 2> &offset,
                                 float &height )
{
    const auto rel = tile - car.origin;
    const float x = rel.x() + offset[0] - car.root_offset[0];
    const float z = rel.y() + offset[1] - car.root_offset[1];
    const auto projected = car.grade.rotate( x, height, z );
    offset[0] += projected[0] - x;
    offset[1] += projected[2] - z;
    height = car.grade.lift + projected[1] - rel.z() * fp3d_camera::floor_height;
}

static scene_snapshot capture_impl( avatar &you, const map &here, int above, int below,
                                    bool cut_overhead, bool camera_geometry, scene_snapshot *previous = nullptr,
                                    bool reveal_visible_interiors = false,
                                    std::vector<knowledge> *prior_mask = nullptr )
{
    const auto started = std::chrono::steady_clock::now();
    // Equipment and body state cannot change during this synchronous capture.
    const bool blind = you.is_blind();
    camera_geometry = camera_geometry && !blind;
    scene_snapshot result;
    result.camera_geometry = camera_geometry;
    result.camera_cutaway = cut_overhead && camera_geometry;
    result.origin = you.pos_abs();
    const bool realtime = g && get_creature_tracker().continuous_projection();
    if( realtime ) {
        const auto &fraction = you.realtime_tile_position();
        result.player_offset = { static_cast<float>( fraction[0] - 0.5 ),
                                 static_cast<float>( fraction[1] - 0.5 ) };
    }
    static const efftype_id downed( "downed" );
    result.player_crouching = you.is_crouching() || ( realtime && you.has_effect( downed ) );
    result.player_underwater = you.is_underwater();
    const auto avatar_cell = you.pos_bub( here );
    if( here.inbounds( avatar_cell ) ) {
        const auto water = terrain_water( here.ter( avatar_cell ).obj() );
        const bool deep = water && water->depth == water_depth::deep;
        if( result.player_underwater && deep && !water->submerged ) {
            // The first dive changes immersion without changing the avatar's z-level.
            result.submerged_eye_height = fp3d_scene::water_surface_height - .25f;
        }
        static const flag_id waterwalking( "WATERWALKING" );
        if( deep && !you.in_vehicle && !you.is_mounted() && !you.has_flag( waterwalking ) &&
            !here.has_flag_furn( "BRIDGE", avatar_cell ) ) {
            result.swim_head_height = water->submerged ? .9f :
                                      fp3d_scene::water_surface_height - ( result.player_underwater ? .30f : .06f );
        }
    }
    result.player_blind = blind;
    const auto &vision = you.get_vision_modes();
    result.player_darkness = vision[DARKNESS];
    if( !blind ) {
        if( vision[DEBUG_NIGHTVISION] || vision[NV_GOGGLES] || vision[NIGHTVISION_3] ||
            vision[FULL_ELFA_VISION] || vision[CEPH_VISION] ||
            you.has_flag( json_character_flag( "NIGHT_VISION" ) ) ) {
            result.player_night_vision = 1.f;
        } else if( vision[NIGHTVISION_2] || vision[ELFA_VISION] || vision[FELINE_VISION] ||
                   vision[URSINE_VISION] ) {
            result.player_night_vision = .45f;
        } else if( vision[NIGHTVISION_1] ) {
            result.player_night_vision = .2f;
        }
    }
    // The player's discrete map cell is for CDDA collision/interactions,
    // not necessarily the centre of a rotating 3D passenger seat. Publish
    // the exact native mount transformed by the same rigid vehicle root
    // used for drawing; only an actually boarded player receives this pose.
    if( realtime && you.in_vehicle ) {
        // A cabin walker can share a projected map cell with a different
        // mount. Resolve the boarded part by passenger identity.
        if( const vehicle *car = ::realtime::passenger_vehicle( here, you ) ) {
            const int seat = ::realtime::passenger_seat( *car, you );
            if( seat >= 0 ) {
                const point_rel_ms mount = car->part( seat ).mount;
                fp3d_camera::rider_pose rider;
                rider.continuous = true;
                result.rider_vehicle_id = car->realtime_entity_id;
                rider.seated = car->part_with_feature( mount, "SEAT", true ) >= 0;
                rider.world_x = result.origin.x() + static_cast<double>( result.player_offset[0] );
                rider.world_y = result.origin.y() + static_cast<double>( result.player_offset[1] );
                rider.eye = rider.seated ? 1.42f : 1.55f;
                rider.vehicle_angle = static_cast<float>( ::realtime::ground_vehicle_pose( *car ).heading );
                rider.mount_x = mount.x();
                rider.mount_y = mount.y();
                rider.storey = result.origin.z();
                rider.driver = you.controlling_vehicle;
                rider.moving = car->velocity != 0;
                result.rider = rider;
            }
        }
    } else if( you.in_vehicle ) {
        const optional_vpart_position vp = here.veh_at( you.pos_bub( here ) );
        if( vp && vp->part_with_feature( VPFLAG_BOARDABLE, true ) ) {
            const vehicle &car = vp->vehicle();
            const point_rel_ms mount = vp->mount_pos();
            const float degrees = units::to_degrees( car.pivot_rotation[0] );
            const double radians = degrees * 3.14159265358979323846 / 180.0;
            const double cx = mount.x() - car.pivot_anchor[0].x();
            const double cy = mount.y() - car.pivot_anchor[0].y();
            const bool seated = bool( vp->part_with_feature( "SEAT", true ) );
            fp3d_camera::rider_pose rider;
            rider.world_x = car.pos_abs().x() + std::cos( radians ) * cx -
                            std::sin( radians ) * cy;
            rider.world_y = car.pos_abs().y() + std::sin( radians ) * cx +
                            std::cos( radians ) * cy;
            rider.eye = seated ? 1.42f : 1.55f;
            rider.vehicle_angle = degrees;
            rider.mount_x = mount.x();
            rider.mount_y = mount.y();
            rider.storey = car.pos_abs().z();
            rider.driver = car.player_in_control( here, you );
            result.rider = rider;
        }
    }
    result.hud = fp3d_hud::capture( you );
    result.season = season_of_year( calendar::turn );
    if( !blind ) {
        if( const auto wielded = you.get_wielded_item() ) {
            result.held_item = describe_item( *wielded, result.origin );
            result.held_item->kind = sprite_kind::held_item;
            result.held_item_type = wielded->typeId().str();
            result.held_light = wielded->getlight_emit();
        }
    }    const tripoint_bub_ms player = you.pos_bub( here );
    if( !here.inbounds( player ) ) {
        return result;
    }
    result.sky = fp3d_sky::sample( calendar::turn,
                                   player.z() >= 0 && here.is_outside( player ) && !blind );
    const auto &weather = get_weather_const();
    const auto &climate = weather.get_cur_weather_gen();
    result.biome.mean_temperature_c = static_cast<float>( climate.base_temperature );
    result.biome.mean_humidity = static_cast<float>( climate.base_humidity );
    if( player.z() < 0 ) {
        result.biome.landscape = landscape_climate::underground;
    } else {
        auto location = project_to<coords::omt>( result.origin );
        location.z() = 0;
        const oter_id &overmap_terrain = overmap_buffer.ter_existing( location );
        if( overmap_terrain != oter_id() ) {
            const auto &terrain = overmap_terrain.obj();
            const auto land = terrain.get_land_use_code();
            static const overmap_land_use_code_id sandy_beach( "saltwater_sandy_beach" );
            static const overmap_land_use_code_id cranberry_bog( "cranberry_bog" );
            static const overmap_land_use_code_id brushland( "brushland" );
            if( terrain.is_ocean() ) {
                result.biome.landscape = landscape_climate::ocean;
            } else if( terrain.is_ocean_shore() || terrain.is_lake_shore() || land == sandy_beach ) {
                result.biome.landscape = landscape_climate::beach;
            } else if( terrain.is_river() ) {
                result.biome.landscape = landscape_climate::river;
            } else if( terrain.is_lake() ) {
                result.biome.landscape = landscape_climate::lake;
            } else if( land == land_use_code_wetland_saltwater ) {
                result.biome.landscape = landscape_climate::coastal_wetland;
            } else if( land == land_use_code_wetland || land == land_use_code_wetland_forest ||
                       land == cranberry_bog ) {
                result.biome.landscape = landscape_climate::wetland;
            } else if( land == brushland ) {
                result.biome.landscape = landscape_climate::brushland;
            } else if( terrain.is_wooded() ) {
                result.biome.landscape = landscape_climate::forest;
            }
        }
    }
    if( !blind && player.z() >= 0 && weather.weather_id.is_valid() ) {
        result.weather = fp3d_weather::sample( *weather.weather_id, weather.windspeed,
                                              weather.winddirection, weather.lightning_active, here.is_outside( player ) );
    }
    const visibility_variables &variables = here.get_visibility_variables_cache();
    const bool fresh = variables.variables_set && !variables.visibility_cache_dirty &&
                       variables.last_pos == player;
    // Reuse the same native emission aggregate consumed by CDDA's lightmap.
    // Off phones/flashlights do not have LIGHT_* and produce no active_light().
    // A carried but non-wielded phone is included by Character::active_light().
    if( fresh && !blind ) {
        const float held_light = you.active_light();
        if( held_light >= 2.0f ) {
            const bool phone = you.has_active_item( itype_id( "smart_phone_flashlight" ) ) ||
                               you.has_active_item( itype_id( "smart_phone_locked_flashlight" ) ) ||
                               you.has_active_item( itype_id( "cell_phone_flashlight" ) );
            const bool flashlight = you.has_active_item( itype_id( "flashlight_on" ) );
            result.lights.push_back( { result.origin,
                                     phone || flashlight ? light_kind::beam : light_kind::portable,
                                     held_light, 1.35f,
                                     phone ? "native:phone_active_light" :
                                     flashlight ? "native:flashlight_active_light" :
                                                  "native:player_active_light" } );
            if( realtime ) {
                auto &light = result.lights.back();
                const auto eye = result.player_eye();
                light.realtime_offset = std::array<float, 2>{ eye.x, eye.y };
                light.elevation = eye.height - .18f;
            }
        }
    }
    // The camera sees z-levels in world space, independent of 2D mode's
    // four-up/two-down legacy snapshot. Extend to the native 3D LOS horizon,
    // preserving the street below tall structures. Optional callers can
    // still narrow either direction for isolated tests/performance probes.
    const int below_budget = std::clamp( below, 0,
                                        std::min( below_for_storey( player.z() ), fov_3d_z_range ) );
    const int above_budget = std::clamp( above, 0,
                                        std::min( render_above, fov_3d_z_range ) );
    result.min_z = here.supports_zlevels() ?
                   std::max( -OVERMAP_DEPTH, player.z() - below_budget ) : player.z();
    result.max_z = here.supports_zlevels() ?
                   std::min( OVERMAP_HEIGHT, player.z() + above_budget ) : player.z();
    // Query native perception once per cell, including a one-cell halo for
    // exposed-surface neighbours. The raw 3D seen/camera cache can reject
    // obstructed cells cheaply; it is not the 2D viewport visibility mask.
    // Use the loaded map's stable boundary for camera geometry. A one-cell
    // sliding crop changed edge chunks every step and recompiled their lists
    // even on unchanged ground. Native perception retains its original range.
    const int side = camera_geometry ? here.getmapsize() * SEEX + 2 : radius * 2 + 3;
    constexpr unsigned char visible_bit = 1;
    constexpr unsigned char air_bit = 2;
    constexpr unsigned char creature_bit = 4;
    const int first_x = camera_geometry ? -1 : player.x() - radius - 1;
    const int first_y = camera_geometry ? -1 : player.y() - radius - 1;
    if( camera_geometry ) {
        const int map_width = here.getmapsize() * SEEX;
        const int map_depth = here.getmapsize() * SEEY;
        result.camera_terrain_bounds.emplace( here.get_abs( tripoint_bub_ms( 0, 0, player.z() ) ).xy(),
                                             here.get_abs( tripoint_bub_ms( map_width, map_depth, player.z() ) ).xy() );
    }
    std::unordered_set<tripoint_bub_ms> tower;
    if( cut_overhead && camera_geometry && result.max_z > player.z() ) {
        // Open towers have no indoor room to use for the cutaway. Follow the
        // connected decks from the avatar or the platform directly above the base.
        const auto tower_omt = project_to<coords::omt>( result.origin ).xy();
        std::vector<tripoint_bub_ms> pending;
        bool has_lattice = false;
        const auto enqueue = [&]( const tripoint_bub_ms &p ) {
            if( p.z() > result.max_z || !here.inbounds( p ) || tower.count( p ) ||
                project_to<coords::omt>( here.get_abs( p ) ).xy() != tower_omt ) {
                return;
            }
            const std::string &id = here.ter( p ).id().str();
            if( id == "t_radio_tower" || id == "t_metal_floor_no_roof" || id == "t_floor_metal_gangway" ||
                id == "t_railing" || id == "t_ladder_up" || id == "t_ladder_up_down" ||
                id == "t_ladder_down" ) {
                has_lattice |= id == "t_radio_tower";
                tower.insert( p );
                pending.push_back( p );
            }
        };
        enqueue( player );
        enqueue( player + tripoint_rel_ms::above );
        for( size_t i = 0; i < pending.size(); ++i ) {
            const tripoint_bub_ms p = pending[i];
            for( const auto &dir : { tripoint_rel_ms::north, tripoint_rel_ms::east,
                     tripoint_rel_ms::south, tripoint_rel_ms::west, tripoint_rel_ms::above } ) {
                enqueue( p + dir );
            }
        }
        if( !has_lattice || enclosure( here, player ) ||
            std::none_of( pending.begin(), pending.end(), [&]( const tripoint_bub_ms &p ) {
                const auto &id = here.ter( p ).id().str();
                return p.z() > player.z() &&
                       ( id == "t_metal_floor_no_roof" || id == "t_floor_metal_gangway" );
            } ) ) {
            tower.clear();
        }
    }
    const auto open_structure = cut_overhead && camera_geometry ?
                                open_structure_tiles( here, player, result.max_z ) :
                                std::unordered_set<tripoint_bub_ms>{};
    std::vector<unsigned char> perception( ( result.max_z - result.min_z + 1 ) * side * side );
    const auto index = [&]( const tripoint_bub_ms & p ) {
        return ( ( p.z() - result.min_z ) * side + p.y() - first_y ) * side + p.x() - first_x;
    };
    const auto perception_started = std::chrono::steady_clock::now();
    const int sight_range = you.unimpaired_range();
    const bool aiming = you.recoil < MAX_RECOIL;
    if( fresh && !blind ) {
        const int clairvoyance = you.clairvoyance();
        // Leave the perception halo intact, but only evaluate the intersection
        // of the map and the camera's native sight square on each storey.
        const int min_x = std::max( 0, camera_geometry ? player.x() - radius : first_x );
        const int min_y = std::max( 0, camera_geometry ? player.y() - radius : first_y );
        const int end_x = std::min( here.getmapsize() * SEEX,
                                    camera_geometry ? player.x() + radius + 1 : first_x + side );
        const int end_y = std::min( here.getmapsize() * SEEY,
                                    camera_geometry ? player.y() + radius + 1 : first_y + side );
        // Native sight planes are contiguous along Y. This pass only writes
        // independent mask bytes, so traversal need not follow emission order.
        const auto &eye = you.realtime_tile_position();
        for( int z = result.min_z; z <= result.max_z; ++z ) {
            const auto &cache = here.access_cache( z );
            for( int x = min_x; x < end_x; ++x ) {
                for( int y = min_y; y < end_y; ++y ) {
                    if( !clairvoyance && cache.seen_cache[x][y] <= LIGHT_TRANSPARENCY_SOLID + .1f &&
                        cache.camera_cache[x][y] <= LIGHT_TRANSPARENCY_SOLID + .1f ) {
                        continue;
                    }
                    const tripoint_bub_ms p( x, y, z );
                    const int distance = rl_dist( player, p );
                    const bool clairvoyant = distance < MAX_CLAIRVOYANCE && distance < clairvoyance;
                    if( !clairvoyant && square_dist( player, p ) > std::min( sight_range, distance ) &&
                        cache.camera_cache[x][y] == 0 ) {
                        continue;
                    }
                    // 3D keeps native obstruction and range, but dark cells
                    // still contribute terrain, furniture, items and creatures.
                    // Match apparent_light_helper's obstruction and aiming
                    // gates without calculating unused light quadrants for
                    // every opaque tile. 3D presentation is light-independent.
                    const double range = realtime && z == player.z() && p != player ?
                                         std::hypot( x - player.x() + 0.5 - eye[0],
                                                     y - player.y() + 0.5 - eye[1] ) : distance;
                    const float visibility = range > sight_range ? cache.camera_cache[x][y] :
                                             std::max( cache.seen_cache[x][y], cache.camera_cache[x][y] );
                    if( clairvoyant || ( visibility > LIGHT_TRANSPARENCY_SOLID + .1f &&
                                         ( !aiming || !you.cant_see( p ) ) ) ) {
                        // Only the native memory path consults neighboring air
                        // bits. The camera reads the terrain flag from its submap.
                        perception[index( p )] = visible_bit |
                                                 ( !camera_geometry && here.is_open_air( p ) ? air_bit : 0 );
                    }
                }
            }
        }
    }
    const auto perception_finished = std::chrono::steady_clock::now();
    // P3: the interior region the avatar actually stands in. This is the
    // walkable indoor cluster closed by its own walls, so the overhead view can
    // lift exactly that region's roof instead of cutting every building on
    // screen or deleting geometry by z alone. Only native indoor/passability
    // data at the avatar's own storey is read; nothing here widens perception.
    std::vector<unsigned char> avatar_region;
    const auto region_index = [&]( const int x, const int y ) {
        return ( y - first_y ) * side + ( x - first_x );
    };
    const auto add_room = [&]( const tripoint_bub_ms &seed ) {
        // This mask describes columns above a region on the avatar's own storey.
        if( avatar_region.empty() ) {
            avatar_region.assign( side * side, 0 );
        }
        std::vector<tripoint_bub_ms> queue;
        queue.reserve( 256 );
        const auto in_grid = [&]( const tripoint_bub_ms &q ) {
            return q.x() >= first_x && q.x() < first_x + side &&
                   q.y() >= first_y && q.y() < first_y + side;
        };
        if( avatar_region[region_index( seed.x(), seed.y() )] ) {
            return;
        }
        avatar_region[region_index( seed.x(), seed.y() )] = 1;
        queue.push_back( seed );
        for( size_t head = 0; head < queue.size(); ++head ) {
            const tripoint_bub_ms from = queue[head];
            for( const tripoint_rel_ms &dir : { tripoint_rel_ms::north, tripoint_rel_ms::east,
                     tripoint_rel_ms::south, tripoint_rel_ms::west } ) {
                const tripoint_bub_ms next = from + dir;
                if( !in_grid( next ) || !here.inbounds( next ) ) {
                    continue;
                }
                if( avatar_region[region_index( next.x(), next.y() )] ) {
                    continue;
                }
                // A separate room of the same building keeps its own roof:
                // walls, closed doors and impassable furniture stop the flood.
                if( here.is_outside( next ) || !here.passable( next ) ) {
                    continue;
                }
                avatar_region[region_index( next.x(), next.y() )] = 1;
                queue.push_back( next );
            }
        }
        // Include the enclosing walls so the removed roof does not leave a
        // floating ring of wall tops behind. One step only: never a second
        // flood that could reach a neighbouring room through a wall.
        for( const tripoint_bub_ms &interior : queue ) {
            for( int dy = -1; dy <= 1; ++dy ) {
                for( int dx = -1; dx <= 1; ++dx ) {
                    const tripoint_bub_ms next( interior.x() + dx, interior.y() + dy, interior.z() );
                    if( !in_grid( next ) || !here.inbounds( next ) ||
                        avatar_region[region_index( next.x(), next.y() )] ) {
                        continue;
                    }
                    if( !here.is_outside( next ) ) {
                        avatar_region[region_index( next.x(), next.y() )] = 1;
                    }
                }
            }
        }
    };
    if( ( fresh || camera_geometry ) && !blind && !here.is_outside( player ) ) {
        add_room( player );
    }
    if( cut_overhead && camera_geometry && reveal_visible_interiors && fresh ) {
        if( avatar_region.empty() ) {
            avatar_region.assign( side * side, 0 );
        }
        // Native sight can reach across windows, open doors and gaps between
        // pieces of furniture. A connectivity flood misses those columns.
        for( int y = first_y; y < first_y + side; ++y ) {
            for( int x = first_x; x < first_x + side; ++x ) {
                const tripoint_bub_ms p( x, y, player.z() );
                if( ( perception[index( p )] & visible_bit ) && !here.is_outside( p ) &&
                    native_tile_visible( you, here, p ) ) {
                    avatar_region[region_index( x, y )] = 1;
                }
            }
        }
    }
    const auto over_avatar_region = [&]( const tripoint_bub_ms &p ) {
        if( avatar_region.empty() || p.z() < player.z() || p.z() > result.max_z ||
            p.x() < first_x || p.x() >= first_x + side ||
            p.y() < first_y || p.y() >= first_y + side ) {
            return false;
        }
        return avatar_region[region_index( p.x(), p.y() )] != 0;
    };
    // The avatar's own tile sprite is always published so the overhead drawer
    // can place it on its real tile; the first-person drawer never draws it.
    // P0-V / P1-V: cover every map-loaded vehicle, not only the car being
    // driven.  VehicleList may include duplicates across submaps/z-levels;
    // de-duplicate by pointer ONLY within this capture, never store that
    // pointer or a vehicle_part reference in the published snapshot.
    // The get_vehicles() API is non-const in CDDA 0.I because it lazily
    // walks map caches. This call does not modify vehicle simulation state.
    std::unordered_map<int, size_t> cabin_passengers;
    if( ( fresh || camera_geometry ) && !blind ) {
        std::unordered_set<const vehicle *> visited;
        for( const wrapped_vehicle &entry : const_cast<map &>( here ).get_vehicles() ) {
            const vehicle *veh = entry.v;
            if( !veh || !visited.insert( veh ).second ) {
                continue;
            }
            ++result.enumerated_vehicles;
            fp3d_vehicle::vehicle_view view;
            // Keep candidates private until the powered grid is checked.
            std::vector<emitted_light> powered_fixtures;
            capture_vehicle_root( view, veh, realtime );
            // A complete car must be assembled from a complete local
            // geometry snapshot. Visibility can reject the far-side
            // fender *because the car itself blocks the 2D LOS*, leaving
            // a scattered chair/glass scaffold on the 3D side. Gate at
            // the entity level instead. Native/reference capture requires a
            // visible mount; the camera path requires a mount in its loaded
            // grid. GL depth hides parts behind buildings and obstacles.
            bool any_part_visible = false;
            std::vector<std::array<float, 3>> supports;
            bool elevated = false;
            // Reuse capacity only. Every part (including its native index and
            // damage state) is rebuilt even if vehicles changed order.
            if( previous && result.vehicles.size() < previous->vehicles.size() ) {
                view.parts.swap( previous->vehicles[result.vehicles.size()].parts );
                view.parts.clear();
            }
            const int part_count = veh->part_count();
            view.parts.reserve( part_count );
            for( int index_part = 0; index_part < part_count; ++index_part ) {
                const vehicle_part &part = veh->part( index_part );
                if( part.removed || part.is_fake || part.hidden ) {
                    continue;
                }
                ++view.real_parts;
                // Native rounded occupancy is used for the vehicle's
                // visibility gate only. Mesh geometry stays local to the
                // unrounded mount, and includes *all* present components
                // once any native vehicle mount is visible. The GL depth
                // buffer occludes far-side panels behind real walls.
                const auto native_position = view.continuous ? veh->abs_part_pos( part ) :
                                             veh->mount_to_tripoint_abs( part.mount );
                const tripoint_bub_ms p = here.get_bub( native_position );
                const bool mount_visible = p.z() >= result.min_z && p.z() <= result.max_z &&
                                           p.x() >= first_x && p.x() < first_x + side &&
                                           p.y() >= first_y && p.y() < first_y + side && here.inbounds( p ) &&
                                           ( camera_geometry || ( perception[index( p )] & visible_bit ) );
                any_part_visible |= mount_visible;
                const vpart_info &info = part.info();
                if( view.continuous && info.location == "structure" ) {
                    const auto center = ::realtime::mount_position( *veh, index_part );
                    const float height = road_height( here, native_position, view.origin.z(), center.x, center.y );
                    elevated |= height != 0.f;
                    supports.push_back( { static_cast<float>( center.x - view.origin.x() - .5 ) - view.root_offset[0],
                                          height, static_cast<float>( center.y - view.origin.y() - .5 ) - view.root_offset[1] } );
                }
                // Native lightmap uses vehicle::lights(): enabled, unbroken,
                // available light parts only. Also require actual connected
                // battery energy below before publishing a powered fixture.
                if( mount_visible && part.enabled && part.is_available() &&
                    part.is_light() && info.bonus > 0 ) {
                    const bool fixture = info.has_flag( VPFLAG_CIRCLE_LIGHT ) ||
                                         info.has_flag( VPFLAG_HALF_CIRCLE_LIGHT );
                    const float height = fixture ? 2.2f : 1.0f;
                    powered_fixtures.push_back( { native_position,
                                                  light_kind::fixture,
                                                  static_cast<float>( info.bonus ), height,
                                                  info.id.str() } );
                    if( view.continuous ) {
                        const auto center = ::realtime::mount_position( *veh, index_part );
                        powered_fixtures.back().vehicle_id = view.realtime_entity_id;
                        powered_fixtures.back().realtime_offset = std::array<float, 2>{
                            static_cast<float>( center.x - native_position.x() - 0.5 ),
                            static_cast<float>( center.y - native_position.y() - 0.5 )
                        };
                    }
                }
                view.parts.push_back( capture_vehicle_part( part, index_part, native_position ) );
            }
            if( any_part_visible && !view.parts.empty() ) {
                if( elevated || ( view.continuous && view.realtime_entity_id ) ) {
                    for( const int seat : veh->boarded_parts() ) {
                        cabin_passengers[veh->part( seat ).passenger_id.get_value()] = result.vehicles.size();
                    }
                }
                if( elevated ) {
                    view.grade = fp3d_vehicle::fit_body_grade( supports );
                    for( auto &light : powered_fixtures ) {
                        if( light.realtime_offset ) {
                            project_cabin_point( view, light.position, *light.realtime_offset, light.elevation );
                        }
                    }
                }
                // CDDA's energized distribution network includes vehicles
                // connected through power cables. No charge = no glowing
                // fixture, even if a switch was left in its ON position.
                if( !powered_fixtures.empty() &&
                    veh->connected_battery_power_level( here ).first > 0 ) {
                    for( auto &light : powered_fixtures ) {
                        result.lights.push_back( std::move( light ) );
                    }
                }
                result.visible_vehicle_parts += view.parts.size();
                result.vehicles.push_back( std::move( view ) );
            }
        }
    }
    // Only the independent live geometry never emits remembered or synthetic
    // cells for open air. The native visibility/memory snapshot keeps its old
    // traversal. Use the existing perception pass; this does not alter LOS.
    static const bool qa_full_air_scan = std::getenv( "CDDA_FP3D_QA_FULL_AIR_SCAN" ) != nullptr;
    const bool skip_uniform_air = camera_geometry && !qa_full_air_scan;
    const int grid_size = camera_geometry ? here.getmapsize() : 0;
    const auto block_index = [&]( int smx, int smy, int z ) {
        return ( ( z - result.min_z ) * grid_size + smy ) * grid_size + smx;
    };
    std::vector<unsigned char> air_has_creature( skip_uniform_air ?
            ( result.max_z - result.min_z + 1 ) * grid_size * grid_size : 0 );
    std::optional<realtime::cabin_sight> cabin;
    if( fresh && realtime && camera_geometry && you.in_vehicle && !blind ) {
        cabin.emplace( here, you );
    }
    creatures_by_tile creatures;
    if( fresh && g ) {
        // Native lookup scans NPCs. Do it at occupied positions, not 100k cells.
        const auto &tracker = get_creature_tracker();
        for( const Creature &critter : g->all_creatures() ) {
            const auto p = critter.pos_bub( here );
            if( critter.is_avatar() || p.z() < result.min_z || p.z() > result.max_z ||
                p.x() <= first_x || p.x() >= first_x + side - 1 ||
                p.y() <= first_y || p.y() >= first_y + side - 1 || !here.inbounds( p ) ) {
                continue;
            }
            if( !( perception[index( p )] & visible_bit ) ) {
                // Around a corner the actor can be visible before the cell
                // center. Do not expose unrelated items or terrain in that cell.
                // The grid mask may still contain our rounded chassis. Use
                // the same light-independent actor test as capture_sprites.
                if( realtime && !blind && p.z() == player.z() &&
                    ( ( realtime::cabin_sight::at( here, &you ) && you.Creature::sees( here, critter, true ) ) ||
                      you.sees( here, critter ) ) ) {
                    sprite image = describe_creature( critter, you, here, true );
                    if( !image.id.empty() ) {
                        result.sprites.push_back( std::move( image ) );
                    }
                }
                continue;
            }
            if( realtime || tracker.creature_at( p, true ) == &critter ) {
                creatures.emplace( p, &critter );
                perception[index( p )] |= creature_bit;
                if( skip_uniform_air ) {
                    air_has_creature[block_index( p.x() / SEEX, p.y() / SEEY, p.z() )] = 1;
                }
            }
        }
    }
    // Treat the structural floor under an outdoor railing as metal when it
    // actually touches a metal walkway. Determining this from real terrain
    // once, at snapshot time, avoids material changes as the upper-level
    // visibility cache flickers while the camera rotates.
    const auto metal_rail = [&]( const tripoint_bub_ms &p ) {
        if( !here.inbounds( p ) || here.ter( p ).id().str() != "t_railing" ) {
            return false;
        }
        for( const auto &dir : { tripoint_rel_ms::north, tripoint_rel_ms::south,
                tripoint_rel_ms::east, tripoint_rel_ms::west } ) {
            const auto n = p + dir;
            if( !here.inbounds( n ) ) {
                continue;
            }
            const std::string id = here.ter( n ).id().str();
            if( id == "t_metal_floor_no_roof" || id == "t_floor_metal_gangway" ) {
                return true;
            }
        }
        return false;
    };
    // Many cells share the same furniture definition (including f_null).
    // Resolve its model/looks_like chain once per capture, so edits, mod
    // reloads and newly connected appliances cannot leave a stale model.
    std::unordered_map<std::string, std::optional<fp3d_furniture::model>> furniture_models;
    const auto furniture_model = [&]( const std::string &id ) -> const std::optional<fp3d_furniture::model> & {
        const auto entry = furniture_models.try_emplace( id );
        if( entry.second ) { entry.first->second = fp3d_furniture::describe( id ); }
        return entry.first->second;
    };
    // The independent path contains several full storeys, rather than the
    // sparse native-visible cells. Avoid repeatedly moving the large cell
    // vector through doubling allocations on every step.
    // Vehicles have their own live snapshot. Only their appliance projection
    // affects these cells; resolve that projection before comparing each cell.
    const bool reuse_cells = camera_geometry && previous && previous->camera_geometry &&
                             previous->geometry_generation;
    const unsigned prior_generation = reuse_cells ? previous->geometry_generation : 0;
    bool retaining = reuse_cells;
    size_t previous_cell = 0;
    const size_t change_limit = reuse_cells ? previous->cells.size() / 2 : 0;
    std::vector<tripoint_abs_ms> changed_cells;
    const auto record_change = [&]( const tripoint_abs_ms &p ) {
        if( changed_cells.size() <= change_limit ) {
            changed_cells.push_back( p );
        }
    };
    const auto capture_order = []( const tripoint_abs_ms &p ) {
        return std::make_tuple( p.z(), p.y(), p.x() );
    };
    if( !retaining ) { result.cells.reserve( camera_geometry ? ( side - 2 ) * ( side - 2 ) *
                          std::min( 4, result.max_z - result.min_z + 1 ) :
                          ( radius * 2 + 1 ) * ( radius * 2 + 1 ) ); }
    // Definition-derived presentation is identical at every square with this
    // terrain ID. Keep this cache capture-local so data reloads cannot make
    // it stale, and continue reading dynamic fields/furniture per square.
    struct terrain_presentation {
        terrain_kind kind;
        float vegetation_height;
    };
    std::unordered_map<std::string, terrain_presentation> terrain_presentations;
    std::unordered_map<std::string, float> plant_heights;
    const auto cached_plant_height = [&]( const std::string &id ) {
        const auto entry = plant_heights.try_emplace( id, 0.f );
        if( entry.second ) {
            entry.first->second = plant_height( id );
        }
        return entry.first->second;
    };
    memorized_reader memorized( you );
    // Definition templates live for one capture only. All map contents and
    // fields are still read this turn; no door/edit invalidation is required.
    // Ordinals stay valid when an insertion moves the retained vector.
    size_t camera_cell_count = 0;
    std::vector<size_t> connection_cells;
    bool reset_visibility = false;
    struct camera_template {
        bool needs_connections = false;
        cell base;
        int fixture_light = 0;
        bool furniture_light = false;
    };
    std::unordered_map<std::uint64_t, camera_template> camera_templates;
    const camera_template *recent_template = nullptr;
    std::uint64_t recent_template_key = 0;
    // The live camera bounds already cover the full loaded horizontal grid.
    // Reuse its coordinate origin and the submap pointers across each block of rows.
    const point_abs_ms camera_origin = camera_geometry ? result.camera_terrain_bounds->p_min :
                                       point_abs_ms::zero;
    const int last_y = camera_geometry ? here.getmapsize() * SEEY : first_y + side - 1;
    struct camera_block {
        const submap *tiles = nullptr;
        bool can_skip = false;
    };
    std::vector<camera_block> camera_submaps( grid_size );
    // Unchanged field cells only need comparison, not another allocation.
    // Transfer this scratch buffer only when a new cell must own its fields.
    std::vector<ground_field> ground_fields;
    for( int z = result.min_z; z <= result.max_z; ++z ) {
        const auto &cache = here.access_cache( z );
        for( int y = first_y + 1; y < last_y; ++y ) {
            const int dy = y - player.y();
            const submap *camera_submap = nullptr;
            int camera_submap_end_x = -1;
            const int submap_y = y % SEEY;
            for( int x = first_x + 1; x < first_x + side - 1; ++x ) {
                if( camera_geometry && x >= camera_submap_end_x ) {
                    auto &block = camera_submaps[x / SEEX];
                    if( submap_y == 0 ) {
                        block.tiles = here.maptile_at( tripoint_bub_ms( x, y, z ) ).wrapped_submap();
                        block.can_skip = false;
                        if( skip_uniform_air && z != player.z() && block.tiles &&
                            block.tiles->is_uniform() &&
                            !air_has_creature[block_index( x / SEEX, y / SEEY, z )] ) {
                            const auto terrain = block.tiles->get_ter( point_sm_ms::zero );
                            // Same geometry rejection as below. Uniform submaps
                            // have no tile items or fields; still keep a block
                            // with a perceivable flying creature or other actor.
                            block.can_skip = ( terrain == ter_id() ||
                                               terrain->has_flag( ter_furn_flag::TFLAG_NO_FLOOR ) ) &&
                                             block.tiles->get_items( point_sm_ms::zero ).empty() &&
                                             block.tiles->get_field( point_sm_ms::zero ).field_count() == 0;
                        }
                    }
                    camera_submap = block.tiles;
                    camera_submap_end_x = x + SEEX;
                    if( block.can_skip ) {
                        // Preserve the order of every emitted cell and sprite.
                        x = camera_submap_end_x - 1;
                        continue;
                    }
                }
                const int dx = x - player.x();
                const tripoint_bub_ms p( x, y, z );
                if( !camera_geometry && !here.inbounds( p ) ) {
                    continue;
                }
                const bool region_column = over_avatar_region( p );
                const bool upper_tower = !tower.empty() && p.z() > player.z() && tower.count( p );
                const bool open_upper = upper_tower || ( !open_structure.empty() && open_structure.count( p ) );
                // P3: the overhead camera looks down through the avatar's own
                // roof. Dropping that geometry IS the cut: this path never adds
                // a cell, never reads an unseen storey and never reveals an
                // interior that the avatar's own perception did not produce.
                if( cut_overhead && !camera_geometry && region_column && p.z() > player.z() && !upper_tower ) {
                    continue;
                }
                // Native perception still gates actors and nearby actions.
                // Live 3D geometry instead uses the complete loaded grid;
                // camera culling and depth resolve its visible surfaces.
                const bool native_visible = perception[index( p )] & visible_bit;
                const bool visible = camera_geometry || native_visible;
                if( camera_geometry ) {
                    const point_sm_ms local( x % SEEX, submap_y );
                    const ter_id terrain = camera_submap ? camera_submap->get_ter( local ) : here.ter( p );
                    const ter_t &definition = terrain.obj();
                    if( native_visible ) {
                        // Avoid another map lookup and creature hash probe on empty cells.
                        if( !camera_submap || ( perception[index( p )] & creature_bit ) ||
                            !camera_submap->get_items( local ).empty() ||
                            camera_submap->get_field( local ).field_count() ) {
                            capture_sprites( result, you, here, p, creatures, cut_overhead, realtime, furniture_model );
                        }
                        if( p.z() == player.z() && square_dist( p, player ) <= 1 &&
                            ( !cut_overhead || native_tile_visible( you, here, p ) ) ) {
                            const fp3d_targeting::target target{ you.pos_abs(), here.get_abs( p ),
                                fp3d_targeting::kind::terrain, terrain.id().str() };
                            const auto choices = fp3d_interaction::context_entries( target, you, here );
                            if( std::any_of( choices.begin(), choices.end(), []( const auto &choice ) {
                                return choice.visible && choice.enabled && ( choice.action != ACTION_NULL || choice.command );
                            } ) ) { result.interactable.push_back( target.position ); }
                        }
                    }
                    // An upper-storey window can face only open air. Check for
                    // exterior sky before discarding cells with no floor.
                    if( z == player.z() && !result.sky.visible && player.z() >= 0 && here.is_outside( p ) ) {
                        result.sky.visible = true;
                    }
                    // Native is_open_air() is exactly this terrain flag. Test
                    // it before allocating cell strings for empty storeys.
                    if( definition.has_flag( ter_furn_flag::TFLAG_NO_FLOOR ) || terrain == ter_id() ) {
                        continue;
                    }
                    const furn_id furniture = camera_submap ? camera_submap->get_furn( local ) : here.furn( p );
                    const std::uint64_t key = static_cast<std::uint64_t>( terrain.to_i() ) << 32 |
                                              static_cast<unsigned>( furniture.to_i() );
                    if( !recent_template || key != recent_template_key ) {
                        const auto [entry, inserted] = camera_templates.try_emplace( key );
                        recent_template_key = key;
                        recent_template = &entry->second;
                        if( inserted ) {
                            auto &cached = entry->second;
                            const auto &furn_definition = furniture.obj();
                            cached.fixture_light = std::max( definition.light_emitted, furn_definition.light_emitted );
                            cached.furniture_light = furn_definition.light_emitted > 0;
                            cell &base = cached.base;
                            base.terrain = terrain.id().str();
                            base.water = terrain_water( definition );
                            base.kind = classify( base.terrain );
                            base.floor_present = !definition.has_flag( ter_furn_flag::TFLAG_NO_FLOOR_WATER ) &&
                                                 !furn_definition.has_flag( ter_furn_flag::TFLAG_NO_FLOOR ) &&
                                                 !furn_definition.has_flag( ter_furn_flag::TFLAG_NO_FLOOR_WATER );
                            base.goes_up = definition.has_flag( ter_furn_flag::TFLAG_GOES_UP );
                            base.goes_down = definition.has_flag( ter_furn_flag::TFLAG_GOES_DOWN );
                            base.is_ramp = fp3d_ramp::paired( base.terrain ) ||
                                           definition.has_flag( ter_furn_flag::TFLAG_RAMP ) ||
                                           definition.has_flag( ter_furn_flag::TFLAG_RAMP_UP ) ||
                                           definition.has_flag( ter_furn_flag::TFLAG_RAMP_DOWN );
                            base.ramp_delta = !base.is_ramp ? 0 :
                                              ( definition.has_flag( ter_furn_flag::TFLAG_RAMP_DOWN ) ||
                                                fp3d_ramp::downward( base.terrain ) ) ? -1 : 1;
                            if( base.kind == terrain_kind::window ) {
                                base.pane = !definition.has_flag( ter_furn_flag::TFLAG_TRANSPARENT ) ?
                                            window_pane::covered : definition.movecost > 0 ?
                                            window_pane::opening : window_pane::glazed;
                            }
                            base.vegetation_height = plant_height( base.terrain );
                            if( base.vegetation_height > 0 ) {
                                base.vegetation = base.terrain;
                                base.kind = terrain_kind::floor;
                            }
                            const std::string &furn = furniture.id().str();
                            if( const float height = plant_height( furn ); height > 0 || furn == "f_lilypad" ) {
                                base.vegetation = furn;
                                base.vegetation_height = height;
                            }
                            cached.needs_connections = fp3d_scene::wooden_wall( base ) ||
                                                       base.terrain == "t_gutter" || base.terrain == "t_gutter_drop";
                            base.furniture = furniture_model( furn );
                            if( base.furniture ) { base.furniture_turns = here.furniture_turns( p ); }
                        }
                    }
                    if( recent_template->needs_connections ) {
                        connection_cells.push_back( camera_cell_count );
                    }
                    ++camera_cell_count;
                    const cell &base = recent_template->base;
                    const auto *projected_furniture = &base.furniture;
                    const std::string *appliance = &base.appliance;
                    if( !base.furniture && cache.get_veh_exists_at( p ) ) {
                        const auto part = here.veh_at( p ).part_with_feature( VPFLAG_APPLIANCE, false );
                        if( part ) {
                            projected_furniture = &furniture_model( part->info().looks_like );
                            if( *projected_furniture ) { appliance = &part->info().id.str(); }
                        }
                    }
                    const tripoint_abs_ms absolute( camera_origin.x() + x, camera_origin.y() + y, z );
                    const bool floor = !here.supports_zlevels() || z < -OVERMAP_DEPTH + 1 || base.floor_present;
                    const bool metal_railing = base.terrain == "t_railing" && floor &&
                                               ( upper_tower || metal_rail( p ) );
                    // The camera cut removes upper geometry, but its opaque
                    // boundary must still block sunlight and local lights.
                    const auto overhead = p + tripoint_rel_ms::above;
                    const bool cutaway_ceiling = cut_overhead && region_column &&
                        p.z() == player.z() && here.inbounds( overhead ) && !tower.count( overhead ) &&
                        !open_structure.count( overhead ) &&
                        here.has_floor( overhead ) &&
                        here.ter( overhead ).id().str() != "t_radio_tower" &&
                        !is_glass_roof( here.ter( overhead ).id().str() );
                    if( recent_template->fixture_light > 0 ) {
                        result.lights.push_back( { absolute, light_kind::fixture,
                            static_cast<float>( recent_template->fixture_light ),
                            recent_template->furniture_light ? 1.6f : .4f,
                            recent_template->furniture_light ? furniture.id().str() : base.terrain } );
                    }
                    ground_fields.clear();
                    const auto &fields = camera_submap ? camera_submap->get_field( local ) : here.field_at( p );
                    for( const auto &field : fields ) {
                        const int lum = field.second.get_intensity_level().light_emitted;
                        const std::string &id = field.first.id().str();
                        if( lum > 0 ) {
                            result.lights.push_back( { absolute, light_kind::flame,
                                static_cast<float>( lum ), .65f, id } );
                        }
                        const auto &type = field.first.obj();
                        if( type.display_field && field.second.is_field_alive() &&
                            ( type.phase == phase_id::LIQUID || id == "fd_web" || id == "fd_web_nostick" ||
                              id == "fd_void_web" || id == "fd_churned_earth" || id == "fd_rubble" ) ) {
                            ground_fields.push_back( { id, field.second.get_field_intensity() } );
                        }
                    }
                    if( ground_fields.size() > 1 ) {
                        std::stable_sort( ground_fields.begin(), ground_fields.end(),
                        []( const ground_field &left, const ground_field &right ) {
                            const auto &a = field_type_str_id( left.id ).obj();
                            const auto &b = field_type_str_id( right.id ).obj();
                            return a.is_dangerous() != b.is_dangerous() ? !a.is_dangerous() : a.priority < b.priority;
                        } );
                    }
                    if( result.weather.particles != fp3d_weather::precipitation::none && floor &&
                        base.kind == terrain_kind::floor && dx * dx + dy * dy <= 144 && here.is_outside( p ) ) {
                        result.weather.columns.push_back( absolute );
                    }
                    ++result.visible;
                    cell *replacement = nullptr;
                    if( reuse_cells ) {
                        const size_t prefix = previous_cell;
                        // Both captures visit each storey in row order. Match
                        // absolute positions even when the loaded origin moves.
                        while( previous_cell < previous->cells.size() &&
                               previous->cells[previous_cell].position != absolute &&
                               capture_order( previous->cells[previous_cell].position ) < capture_order( absolute ) ) {
                            record_change( previous->cells[previous_cell++].position );
                        }
                        cell *old = previous_cell < previous->cells.size() ? &previous->cells[previous_cell] : nullptr;
                        const bool same = old && old->position == absolute && old->terrain == base.terrain &&
                            old->water == base.water &&
                            old->kind == base.kind && !old->exterior_only &&
                            old->vegetation == base.vegetation && old->vegetation_height == base.vegetation_height &&
                            old->pane == base.pane && old->floor_present == floor && !old->ceiling_present &&
                            old->glass_ceiling == base.glass_ceiling && old->ceiling_surface == base.ceiling_surface &&
                            old->cutaway_ceiling == cutaway_ceiling &&
                            old->open_structure_above == open_upper &&
                            !old->open_air && old->metal_deck_railing == metal_railing &&
                            old->over_avatar_region == region_column && old->appliance == *appliance &&
                            old->goes_up == base.goes_up && old->goes_down == base.goes_down &&
                            old->is_ramp == base.is_ramp && old->ramp_delta == base.ramp_delta &&
                            old->furniture_turns == base.furniture_turns &&
                            bool( old->furniture ) == bool( *projected_furniture ) &&
                            ( !*projected_furniture || ( old->furniture->id == ( *projected_furniture )->id &&
                                                        old->furniture->shape == ( *projected_furniture )->shape ) ) &&
                            old->ground_fields.size() == ground_fields.size() &&
                            std::equal( ground_fields.begin(), ground_fields.end(), old->ground_fields.begin(),
                            []( const ground_field &a, const ground_field &b ) { return a.id == b.id && a.intensity == b.intensity; } );
                        if( retaining && same && prefix == previous_cell ) {
                            reset_visibility |= old->known != knowledge::visible;
                            ++previous_cell;
                            continue;
                        }
                        // A local edit need not relocate every unchanged cell.
                        // Insertions and removals still use the ordered merge.
                        if( retaining && prefix == previous_cell && old && old->position == absolute ) {
                            replacement = old;
                        } else if( retaining ) {
                            // Keep matching the overlapping suffix after the
                            // first change, moving owned cells into row order.
                            // A new strip can be denser than the departing one.
                            // Leave room for a submap edge rather than moving the
                            // entire multi-storey grid a second time mid-shift.
                            result.cells.reserve( previous->cells.size() +
                                                  previous->cells.size() / 8 + SEEX * SEEY );
                            if( prior_mask ) {
                                prior_mask->reserve( result.cells.capacity() );
                            }
                            for( size_t i = 0; i < prefix; ++i ) {
                                result.cells.push_back( std::move( previous->cells[i] ) );
                                if( prior_mask ) {
                                    prior_mask->push_back( result.cells.back().known );
                                }
                                result.cells.back().known = knowledge::visible;
                            }
                            previous->geometry_generation = 0;
                            retaining = false;
                        }
                        if( same ) {
                            result.cells.push_back( std::move( *old ) );
                            if( prior_mask ) {
                                prior_mask->push_back( result.cells.back().known );
                            }
                            result.cells.back().known = knowledge::visible;
                            ++previous_cell;
                            continue;
                        }
                        record_change( absolute );
                        if( old && old->position == absolute ) {
                            ++previous_cell;
                        }
                    }
                    cell tile = base;
                    tile.position = absolute;
                    tile.floor_present = floor;
                    tile.cutaway_ceiling = cutaway_ceiling;
                    tile.over_avatar_region = region_column;
                    tile.metal_deck_railing = metal_railing;
                    tile.open_structure_above = open_upper;
                    tile.ground_fields = std::move( ground_fields );
                    tile.furniture = *projected_furniture;
                    tile.appliance = *appliance;
                    if( replacement ) {
                        *replacement = std::move( tile );
                    } else {
                        result.cells.push_back( std::move( tile ) );
                        if( prior_mask && reuse_cells ) {
                            // A new or replaced tile is already physically dirty.
                            prior_mask->push_back( knowledge::visible );
                        }
                    }
                    continue;
                }
                if( visible && p.z() == player.z() && !result.sky.visible && player.z() >= 0 && !blind &&
                    here.is_outside( p ) ) {
                    // Seen outdoors through a window/door also needs a sky
                    // backdrop. Known room ceilings/walls still occlude it.
                    result.sky.visible = true;
                }
                // Adjacent air is only used by unseen upper facade fallbacks.
                // Visible/current/lower cells need none of these neighbour reads.
                bool beside_visible_air = false;
                if( fresh && !visible && !blind && p.z() > player.z() ) {
                    beside_visible_air =
                        ( perception[index( p + tripoint_rel_ms::north )] & air_bit ) ||
                        ( perception[index( p + tripoint_rel_ms::south )] & air_bit ) ||
                        ( perception[index( p + tripoint_rel_ms::east )] & air_bit ) ||
                        ( perception[index( p + tripoint_rel_ms::west )] & air_bit );
                    if( !beside_visible_air ) {
                        for( int dz : { -1, 1 } ) {
                            const auto neighbour = p + tripoint_rel_ms( 0, 0, dz );
                            if( neighbour.z() >= result.min_z && neighbour.z() <= result.max_z &&
                                ( perception[index( neighbour )] & air_bit ) &&
                                here.sees( player, p, sight_range ) ) {
                                beside_visible_air = true;
                                break;
                            }
                        }
                    }
                }
                // Geometry in a dark room must still occlude the exterior.
                // Native geometric LOS gates surfaces; contents retain full perception checks.
                const bool room_surface = fresh && !visible && !blind &&
                                          cache.seen_cache[p.x()][p.y()] > LIGHT_TRANSPARENCY_SOLID + .1f &&
                                          !here.is_outside( p ) &&
                                          square_dist( player, p ) <= sight_range && here.sees( player, p, sight_range );
                // An outdoor radio tower is open steelwork, metal walkway
                // and railings across several z-levels. Native 3D endpoint
                // visibility often drops the upper terrain while the adjacent
                // exterior air is clearly visible from underneath. Keep the
                // REAL material/model for these narrowly identified exterior
                // surfaces, never upper floor contents or other indoor IDs.
                const bool tower_exterior_surface = fresh && !visible && !blind &&
                    p.z() > player.z() &&
                    // The underside of a first-level metal deck is visible
                    // from the ground even when that ground is a paved tile,
                    // not an open-air tile. Native-visible lower terrain is
                    // enough for these exterior-only structural components.
                    ( beside_visible_air ||
                      ( perception[index( p + tripoint_rel_ms::below )] & visible_bit ) ) &&
                    ( [&] {
                        const std::string id = here.ter( p ).id().str();
                        return id == "t_radio_tower" || id == "t_railing" ||
                               id == "t_metal_floor_no_roof" ||
                               id == "t_floor_metal_gangway" ||
                               id == "t_ladder_up_down" ||
                               id == "t_ladder_up" || id == "t_ladder_down";
                    } )() && square_dist( player, p ) <= sight_range && !you.cant_see( p );
                // Native 3D shadowcasting can see the air immediately
                // beneath an overhead platform while dropping the solid
                // platform endpoint. Show only that neutral underside:
                // never disclose the upstairs terrain ID, furniture,
                // contents or layout when the upper cell itself is unseen.
                // A completely enclosed upper room has no visible air below,
                // so this cannot turn its hidden floor into a visible room.
                const bool upper_floor_boundary = fresh && !visible && !blind &&
                    p.z() > player.z() &&
                    ( perception[index( p + tripoint_rel_ms::below )] & air_bit ) &&
                    !you.cant_see( p ) &&
                    square_dist( player, p ) <= sight_range &&
                    here.has_floor( p );
                // Do not turn unseen upper radio-tower metal, railings or
                // open lattice into a fake brown t_floor. Native shadowcast
                // may omit the endpoint while retaining the air below it.
                // Only this small whitelist of external structural geometry
                // is revealed; furniture, interior floors and contents stay
                // behind the normal visibility gate.
                const bool tower_upper_boundary = upper_floor_boundary && ( [&] {
                    const std::string id = here.ter( p ).id().str();
                    return id == "t_radio_tower" || id == "t_railing" ||
                           id == "t_metal_floor_no_roof" ||
                           id == "t_floor_metal_gangway" ||
                           id == "t_ladder_up_down" || id == "t_ladder_up" ||
                           id == "t_ladder_down";
                } )();
                // Outdoor roof and platform tiles should preserve the actual
                // known exterior surface, not a generic wooden "t_floor"
                // proxy. This is limited to the exposed upper boundary below
                // a natively visible air shaft; indoor floors stay private.
                const bool upper_exposed_outdoor = upper_floor_boundary &&
                    here.is_outside( p ) && !here.is_open_air( p );
                if( upper_floor_boundary && !tower_exterior_surface &&
                    !tower_upper_boundary && !upper_exposed_outdoor ) {
                    cell boundary;
                    boundary.position = here.get_abs( p );
                    boundary.terrain = "t_floor";
                    boundary.kind = terrain_kind::floor;
                    boundary.known = knowledge::visible;
                    boundary.exterior_only = true;
                    boundary.floor_present = true;
                    boundary.ceiling_present = false;
                    result.cells.push_back( std::move( boundary ) );
                    ++result.visible;
                    continue;
                }
                // The first solid boundary below visible shaft air is visible
                // geometry even when cross-level shadowcasting drops its endpoint.
                // This fallback never copies the room's furniture or contents.
                const bool lower_surface = fresh && !visible && !blind && p.z() < player.z() &&
                                           ( perception[index( p + tripoint_rel_ms::above )] & air_bit ) &&
                                           !you.cant_see( p ) && square_dist( player, p ) <= sight_range &&
                                           here.has_floor( p );
                const bool exterior_only = fresh && !visible && ( room_surface || lower_surface ||
                                         tower_exterior_surface || tower_upper_boundary ||
                                         upper_exposed_outdoor ||
                                         exposed_surface( you, here, p, player, sight_range, beside_visible_air, blind ) );
                // The grid walks (2*radius+1)^2 positions per storey and the vast
                // majority contribute nothing: no perception and no memory. Build
                // a cell only once it can actually be emitted; constructing and
                // destroying the strings of a discarded cell was most of
                // capture()'s cost.
                std::string remembered_terrain;
                if( !visible && !exterior_only ) {
                    // Never query live terrain, furniture, items or creatures here.
                    remembered_terrain = memorized.at( here.get_abs( p ) ).get_ter_id();
                    if( remembered_terrain.empty() || remembered_terrain == "t_null" ) {
                        const tripoint_abs_ms absolute = here.get_abs( p );
                        // Mask only the lower knowledge boundary. Extending
                        // anonymous volumes upwards would obscure the skyline.
                        if( p.z() > player.z() ) {
                            continue;
                        }
                        if( !result.unknown.empty() &&
                            result.unknown.back().position +
                            tripoint_rel_ms( result.unknown.back().width, 0, 0 ) == absolute ) {
                            ++result.unknown.back().width;
                        } else {
                            result.unknown.push_back( { absolute, 1 } );
                        }
                        continue;
                    }
                }
                cell tile;
                tile.position = here.get_abs( p );
                tile.exterior_only = exterior_only;
                tile.over_avatar_region = region_column;
                if( visible || exterior_only ) {
                    tile.terrain = here.ter( p ).id().str();
                    tile.known = knowledge::visible;
                    if( native_visible ) {
                        capture_sprites( result, you, here, p, creatures, cut_overhead, realtime, furniture_model );
                        if( !tile.exterior_only && p.z() == player.z() && square_dist( p, player ) <= 1 &&
                            ( !cut_overhead || native_tile_visible( you, here, p ) ) ) {
                            const fp3d_targeting::target target{ you.pos_abs(), tile.position, fp3d_targeting::kind::terrain, tile.terrain };
                            const auto choices = fp3d_interaction::context_entries( target, you, here );
                            if( std::any_of( choices.begin(), choices.end(), []( const auto &choice ) {
                                return choice.visible && choice.enabled && ( choice.action != ACTION_NULL || choice.command );
                            } ) ) { result.interactable.push_back( tile.position ); }
                        }
                        // Empty sky/shaft cells carry no geometry. Keep only an
                        // overhead boundary; flying creatures were copied above.
                        const auto overhead = p + tripoint_rel_ms( 0, 0, 1 );
                        if( ( perception[index( p )] & air_bit ) &&
                            ( !here.inbounds( overhead ) || !here.has_floor( overhead ) ) ) {
                            continue;
                        }
                    }
                    // Independent camera geometry includes real upper floors,
                    // so open air needs no synthetic underside or fog volume.
                    if( camera_geometry && here.is_open_air( p ) ) {
                        continue;
                    }
                } else {
                    tile.terrain = std::move( remembered_terrain );
                    tile.known = knowledge::remembered;
                }
                if( tile.terrain.empty() || tile.terrain == "t_null" ) {
                    continue;
                }
                const ter_str_id terrain( tile.terrain );
                if( !terrain.is_valid() ) {
                    continue;
                }
                const ter_t &definition = terrain.obj();
                tile.water = terrain_water( definition );
                tile.open_air = ( visible ||
                                  tile.exterior_only ) ? here.is_open_air( p ) : tile.terrain == "t_open_air";
                tile.floor_present = ( visible || tile.exterior_only ) ? here.has_floor( p ) :
                                     !definition.has_flag( ter_furn_flag::TFLAG_NO_FLOOR ) &&
                                     !definition.has_flag( ter_furn_flag::TFLAG_NO_FLOOR_WATER );
                if( ( visible || tile.exterior_only ) && tile.floor_present &&
                    tile.terrain == "t_railing" ) {
                    tile.metal_deck_railing = metal_rail( p );
                }
                const auto overhead = p + tripoint_rel_ms::above;
                const bool visible_air_above = p.z() < result.max_z &&
                                               ( perception[index( overhead )] & air_bit );
                if( !camera_geometry && ( visible || tile.exterior_only ) && !blind && here.supports_zlevels() ) {
                    // Copy only the visible room's enclosing boundary. Never
                    // copy the unseen upstairs terrain ID, contents or layout.
                    // Roof/ceiling proxies must be backed by an actual floor,
                    // or by a genuinely closed overhead boundary. Standing
                    // below an open radio-tower platform used to manufacture
                    // extra wooden panels whenever upper open air happened to
                    // be absent from the 3D LOS cache.
                    const bool actual_floor_above = here.inbounds( overhead ) &&
                                                   here.has_floor( overhead );
                    const std::string overhead_id = actual_floor_above ?
                                                    here.ter( overhead ).id().str() : "";
                    // t_radio_tower is an OPEN steel lattice, even though
                    // native has_floor() may treat its impassable terrain as
                    // supporting a floor. It must not create a wooden ceiling.
                    const bool overhead_lattice = overhead_id == "t_radio_tower";
                    tile.ceiling_present = !overhead_lattice &&
                        ( actual_floor_above ||
                          ( here.inbounds( overhead ) && !here.is_outside( p ) &&
                            !visible_air_above && !here.is_open_air( overhead ) ) );
                    if( actual_floor_above && !overhead_lattice ) {
                        // Retain the metal deck's appearance on the underside
                        // of a known upper floor without reading its contents.
                        if( overhead_id == "t_metal_floor_no_roof" ||
                            overhead_id == "t_floor_metal_gangway" ) {
                            tile.ceiling_surface = overhead_id;
                        } else if( metal_rail( overhead ) ) {
                            // A tower railing is built on the same metal
                            // platform as its neighbours. Both the rail tile
                            // and the ceiling proxy under it must resolve to
                            // the same material regardless of upper LOS.
                            tile.ceiling_surface = "t_metal_floor_no_roof";
                        }
                        // A skylight is already seen through from below, so
                        // keeping its translucent pane is not extra upstairs
                        // disclosure. It must not become an opaque ceiling.
                        if( tile.ceiling_present && is_glass_roof( overhead_id ) ) {
                            tile.glass_ceiling = true;
                        }
                    }
                }
                if( tile.known == knowledge::remembered && !visible_air_above &&
                    definition.has_flag( ter_furn_flag::TFLAG_INDOORS ) ) {
                    // Remembered indoor geometry must enclose the remembered room
                    // too; never inspect the live, unseen upstairs here.
                    tile.ceiling_present = true;
                    // Only the remembered upstairs tile may say whether that
                    // boundary was roof glass; the live unseen cell stays
                    // unread. Absence of a memory simply keeps the ceiling.
                    if( is_glass_roof( memorized.at( here.get_abs( overhead ) ).get_ter_id() ) ) {
                        tile.glass_ceiling = true;
                    }
                }
                if( tile.open_air && !tile.ceiling_present ) {
                    continue;
                }
                // The same cut removes only the overhead boundary of the
                // avatar's own room; the walls, floor and contents stay.
                if( cut_overhead && region_column ) {
                    tile.cutaway_ceiling = tile.ceiling_present && !tile.glass_ceiling;
                    tile.ceiling_present = false;
                    tile.glass_ceiling = false;
                    tile.ceiling_surface.clear();
                }
                tile.goes_up = definition.has_flag( ter_furn_flag::TFLAG_GOES_UP );
                tile.goes_down = definition.has_flag( ter_furn_flag::TFLAG_GOES_DOWN );
                tile.is_ramp = fp3d_ramp::paired( tile.terrain ) ||
                               definition.has_flag( ter_furn_flag::TFLAG_RAMP ) ||
                               definition.has_flag( ter_furn_flag::TFLAG_RAMP_UP ) ||
                               definition.has_flag( ter_furn_flag::TFLAG_RAMP_DOWN );
                tile.ramp_delta = !tile.is_ramp ? 0 :
                                  ( definition.has_flag( ter_furn_flag::TFLAG_RAMP_DOWN ) ||
                                  fp3d_ramp::downward( tile.terrain ) ) ? -1 : 1;
                const auto presentation = terrain_presentations.try_emplace( tile.terrain );
                if( presentation.second ) {
                    presentation.first->second = { classify( tile.terrain ), cached_plant_height( tile.terrain ) };
                }
                tile.kind = presentation.first->second.kind;
                if( tile.kind == terrain_kind::window ) {
                    tile.pane = !definition.has_flag( ter_furn_flag::TFLAG_TRANSPARENT ) ?
                                window_pane::covered : definition.movecost > 0 ?
                                window_pane::opening : window_pane::glazed;
                }
                if( tile.exterior_only &&
                    ( ( tile.open_air && !tile.ceiling_present && tile.terrain != "t_radio_tower" ) ||
                      ( tile.kind == terrain_kind::obstacle && tile.terrain != "t_radio_tower" ) ||
                      presentation.first->second.vegetation_height > 0 ) ) {
                    continue;
                }
                tile.vegetation_height = presentation.first->second.vegetation_height;
                if( tile.vegetation_height > 0 ) {
                    tile.vegetation = tile.terrain;
                    tile.kind = terrain_kind::floor;
                }
                // Camera geometry reads loaded furniture along with terrain.
                // Native/reference capture keeps its live-versus-memory rule.
                const std::string furniture = tile.exterior_only ? "" : visible ?
                                              here.furn( p ).id().str() :
                                              memorized.at( tile.position ).get_dec_id();
                if( const float height = cached_plant_height( furniture );
                    height > 0 || furniture == "f_lilypad" ) {
                    tile.vegetation = furniture;
                    tile.vegetation_height = height;
                }
                if( visible && !tile.exterior_only ) {
                    // CDDA itself already distinguishes static emissions
                    // from unpowered street-lamp furniture here. Only emit
                    // what the native definitions actually emit this turn.
                    const int native_terrain_lum = here.ter( p )->light_emitted;
                    const int native_furniture_lum = here.furn( p )->light_emitted;
                    const int native_lum = std::max( native_terrain_lum, native_furniture_lum );
                    if( native_lum > 0 ) {
                        result.lights.push_back( { tile.position, light_kind::fixture,
                                                 static_cast<float>( native_lum ),
                                                 native_furniture_lum > 0 ? 1.6f : .4f,
                                                 native_furniture_lum > 0 ? furniture : tile.terrain } );
                    }
                    // Fires and burning fields emit real native light, too.
                    for( const auto &emission : here.field_at( p ) ) {
                        const int field_lum = emission.second.get_intensity_level().light_emitted;
                        if( field_lum > 0 ) {
                            result.lights.push_back( { tile.position, light_kind::flame,
                                                     static_cast<float>( field_lum ),
                                                     .65f, emission.first.id().str() } );
                        }
                    }
                    tile.furniture = furniture_model( furniture );
                    if( tile.furniture && visible ) { tile.furniture_turns = here.furniture_turns( p ); }
                    if( !tile.furniture ) {
                        const auto part = here.veh_at( p ).part_with_feature( VPFLAG_APPLIANCE, false );
                        if( part ) {
                            tile.furniture = furniture_model( part->info().looks_like );
                            if( tile.furniture ) {
                                tile.appliance = part->info().id.str();
                            }
                        }
                    }
                    for( const auto &entry : here.field_at( p ) ) {
                        const std::string id = entry.first.id().str();
                        const auto &definition = entry.first.obj();
                        const int intensity = entry.second.get_field_intensity();
                        // Liquid fields and the native solid ground coverings.
                        // Gases, flames and invisible gameplay markers are not decals.
                        if( definition.display_field && entry.second.is_field_alive() &&
                            ( definition.phase == phase_id::LIQUID || id == "fd_web" ||
                              id == "fd_web_nostick" || id == "fd_void_web" ||
                              id == "fd_churned_earth" || id == "fd_rubble" ) ) {
                            tile.ground_fields.push_back( { id, intensity } );
                        }
                    }
                    // Keep native field priority; hazards remain above cosmetic stains.
                    std::stable_sort( tile.ground_fields.begin(), tile.ground_fields.end(),
                    []( const ground_field &left, const ground_field &right ) {
                        const auto &a = field_type_str_id( left.id ).obj();
                        const auto &b = field_type_str_id( right.id ).obj();
                        if( a.is_dangerous() != b.is_dangerous() ) {
                            return !a.is_dangerous();
                        }
                        return a.priority < b.priority;
                    } );
                }
                if( tile.known == knowledge::visible ) {
                    ++result.visible;
                } else {
                    ++result.remembered;
                }
                if( result.weather.particles != fp3d_weather::precipitation::none &&
                    tile.known == knowledge::visible && !tile.exterior_only && tile.floor_present &&
                    tile.kind == terrain_kind::floor && !tile.ceiling_present &&
                    dx * dx + dy * dy <= 144 && here.is_outside( p ) ) {
                    result.weather.columns.push_back( tile.position );
                }
                result.cells.push_back( std::move( tile ) );
            }
        }
    }
    if( reuse_cells ) {
        if( retaining && changed_cells.empty() && previous_cell == previous->cells.size() ) {
            // The retained-cell scan proves identical ordered positions and
            // stable physical inputs (water, roof/cutaway, terrain, etc.).
            // The separate overhead visibility pass may still change known.
            result.terrain_layout_generation = previous->terrain_layout_generation;
            result.cells = std::move( previous->cells );
            result.geometry_generation = previous->geometry_generation;
            if( cut_overhead ) {
                result.overhead_mask = std::move( previous->overhead_mask );
            }
            // Defer clearing the orbit mask until the connection pass has
            // confirmed whether this is a physical edit or just a view change.
            result.stairs_connected = true;
        } else {
            for( size_t i = previous_cell; i < previous->cells.size() &&
                 changed_cells.size() <= change_limit; ++i ) {
                record_change( previous->cells[i].position );
            }
            if( retaining ) {
                result.cells = std::move( previous->cells );
                previous->geometry_generation = 0;
                result.cells.resize( previous_cell );
                for( auto &tile : result.cells ) {
                    if( prior_mask ) {
                        prior_mask->push_back( tile.known );
                    }
                    tile.known = knowledge::visible;
                }
                retaining = false;
            }
        }
    }
    // An orbit camera needs the exterior roof skin even where ground LOS
    // cannot see its middle. Copy roof surfaces only, never upstairs contents.
    const auto roof_surface = []( const std::string &id ) {
        return id == "t_gutter" || id == "t_gutter_drop" ||
               ( id.find( "roof" ) != std::string::npos &&
                 id.find( "no_roof" ) == std::string::npos &&
                 id.find( "rooved" ) == std::string::npos &&
                 id.find( "open_air" ) == std::string::npos );
    };
    if( cut_overhead && fresh && !blind && !camera_geometry ) {
        std::unordered_set<tripoint_abs_ms> occupied;
        std::vector<tripoint_bub_ms> roofs;
        for( const auto &tile : result.cells ) {
            occupied.insert( tile.position );
            if( tile.known != knowledge::visible ) { continue; }
            const auto p = here.get_bub( tile.position );
            if( roof_surface( tile.terrain ) ) {
                roofs.push_back( p );
            } else if( tile.kind == terrain_kind::wall || tile.kind == terrain_kind::window ) {
                for( int z = p.z() + 1; z <= result.max_z; ++z ) {
                    const tripoint_bub_ms upper( p.xy(), z );
                    if( over_avatar_region( upper ) || !here.inbounds( upper ) ) { break; }
                    if( roof_surface( here.ter( upper ).id().str() ) ) {
                        roofs.push_back( upper );
                        break;
                    }
                    if( here.is_open_air( upper ) ) { break; }
                }
            }
        }
        std::unordered_set<tripoint_bub_ms> visited;
        for( size_t i = 0; i < roofs.size(); ++i ) {
            const auto p = roofs[i];
            if( !visited.insert( p ).second || !here.inbounds( p ) ||
                p.x() < first_x || p.x() >= first_x + side ||
                p.y() < first_y || p.y() >= first_y + side ||
                over_avatar_region( p ) || square_dist( p, player ) > sight_range ) { continue; }
            const auto id = here.ter( p ).id().str();
            if( !roof_surface( id ) || !here.has_floor( p ) ) { continue; }
            if( occupied.insert( here.get_abs( p ) ).second ) {
                cell roof;
                roof.position = here.get_abs( p );
                roof.terrain = id;
                roof.exterior_only = true;
                roof.floor_present = true;
                result.cells.push_back( std::move( roof ) );
                ++result.visible;
            }
            for( const auto &dir : { tripoint_rel_ms::north, tripoint_rel_ms::east,
                                    tripoint_rel_ms::south, tripoint_rel_ms::west } ) {
                roofs.push_back( p + dir );
            }
        }
    }
    const bool retained_overhead_mask = ( cut_overhead || reset_visibility ) && result.geometry_generation;
    const auto refresh_connections = [&]( cell &tile ) {
        if( fp3d_scene::wooden_wall( tile ) ) {
            const auto old_art = tile.wood_wall_tile;
            if( ( retained_overhead_mask || tile.known == knowledge::visible ) &&
                here.inbounds( here.get_bub( tile.position ) ) ) {
                const auto p = here.get_bub( tile.position );
                const ter_t &definition = ter_str_id( tile.terrain ).obj();
                cata_tiles::get_rotation_and_subtile(
                    here.get_known_connections( p, definition.connect_to_groups ),
                    here.get_known_rotates_to( p, definition.rotate_to_groups, {} ),
                    tile.wood_wall_tile.second, tile.wood_wall_tile.first );
            } else {
                const auto &memory = memorized.at( tile.position );
                tile.wood_wall_tile = memory.get_ter_id() == tile.terrain ?
                                      std::make_pair( memory.get_ter_subtile(), memory.get_ter_rotation() ) :
                                      std::make_pair( -1, 0 );
            }
            if( tile.wood_wall_tile != old_art ) {
                record_change( tile.position );
                result.geometry_generation = 0;
            }
        }
        if( tile.terrain != "t_gutter" && tile.terrain != "t_gutter_drop" ) { return; }
        // Native 2D gutter connections: south/east/west/north bits.
        const auto p = here.get_bub( tile.position );
        const std::array<tripoint_rel_ms, 4> dirs{ tripoint_rel_ms::south,
            tripoint_rel_ms::east, tripoint_rel_ms::west, tripoint_rel_ms::north };
        const int old_connections = tile.roof_connections;
        tile.roof_connections = 0;
        for( unsigned i = 0; i < dirs.size(); ++i ) {
            const auto q = p + dirs[i];
            std::string id;
            if( ( retained_overhead_mask || tile.known == knowledge::visible ) && here.inbounds( q ) ) {
                id = here.ter( q ).id().str();
            } else {
                id = memorized.at( here.get_abs( q ) ).get_ter_id();
            }
            if( id == "t_gutter" || id == "t_gutter_drop" || id == "t_railing" ) {
                tile.roof_connections |= 1 << i;
            }
        }
        // Boundary neighbors can change without changing any captured cell.
        if( tile.roof_connections != old_connections ) {
            record_change( tile.position );
            result.geometry_generation = 0;
        }
    };
    if( camera_geometry ) {
        for( size_t i : connection_cells ) { refresh_connections( result.cells[i] ); }
    } else {
        for( auto &tile : result.cells ) { refresh_connections( tile ); }
    }
    const auto detail_finished = std::chrono::steady_clock::now();
    if( !blind ) {
        if( realtime && !realtime::life::local.empty() ) {
            result.collapses = realtime::life::local;
        }
        // P5: the avatar's own tile sprite for the overhead camera. Same tileset
        // body and clothing overlays the 2D renderer uses, on the avatar's real
        // tile and storey. It is never a creature target and the first-person
        // drawer ignores it, so the avatar is never drawn twice.
        result.sprites.push_back( describe_creature( you, you, here, realtime ) );
#if defined(_WIN32)
        if( realtime ) {
            for( const auto &remote : fp3d_multiplayer::admission_server::visible_guests() ) {
                const avatar &guest = *remote.first;
                const auto p = guest.pos_bub( here );
                if( p.z() != avatar_cell.z() || !here.inbounds( p ) || !you.sees( here, guest ) ) {
                    continue;
                }
                // Only the camera owner gets is_avatar. Remote characters keep
                // the local tileset body and overlays even when VRM is enabled.
                auto image = describe_creature( guest, you, here, true );
                image.height = fp3d_multiplayer::player_sprite_height(
                                   fp3d_multiplayer::peer_pose::posture( guest, here ) );
                image.display_scale = 1.f;
                result.sprites.push_back( std::move( image ) );
            }
        }
#endif
    }
    if( !cabin_passengers.empty() ) {
        for( auto &image : result.sprites ) {
            if( image.kind != sprite_kind::character || !image.realtime_offset ) {
                continue;
            }
            const auto seat = cabin_passengers.find( image.walk_actor );
            if( seat == cabin_passengers.end() ) {
                continue;
            }
            const auto &car = result.vehicles[seat->second];
            image.passenger_vehicle_id = car.realtime_entity_id;
            if( !car.grade.tilted() && car.grade.lift == 0.f ) {
                continue;
            }
            image.elevation = 0.f;
            project_cabin_point( car, image.position, *image.realtime_offset, image.elevation );
            if( image.is_avatar && result.rider ) {
                result.player_offset = *image.realtime_offset;
                result.rider->world_x = result.origin.x() + static_cast<double>( result.player_offset[0] );
                result.rider->world_y = result.origin.y() + static_cast<double>( result.player_offset[1] );
                result.rider->eye += image.elevation;
                result.rider->deck_elevation = image.elevation;
                for( auto &light : result.lights ) {
                    if( light.position == result.origin && light.realtime_offset &&
                        light.source.compare( 0, 7, "native:" ) == 0 ) {
                        light.realtime_offset = result.player_offset;
                        light.elevation += image.elevation;
                    }
                }
            }
        }
    }
    if( ( fresh || camera_geometry ) && fp3d_horizons::selected_mode() == fp3d_horizons::mode::legacy ) {
        capture_landscape( result, previous );
    }
    const auto finished = std::chrono::steady_clock::now();
    result.capture_ms = std::chrono::duration<double, std::milli>( finished - started ).count();
    fp3d_regression::snapshot_costs(
        std::chrono::duration<double, std::milli>( detail_finished - started ).count(),
        std::chrono::duration<double, std::milli>( finished - detail_finished ).count(),
        std::chrono::duration<double, std::milli>( perception_finished - perception_started ).count(),
        std::chrono::duration<double, std::milli>( detail_finished - perception_finished ).count() );
    // A retained grid has identical positions, terrain and field contents. Its
    // neighbor masks are already valid, including connections across chunks.
    if( !result.geometry_generation ) {
        result.terrain_layout_generation = 0;
        result.overhead_mask = {};
        if( retained_overhead_mask ) {
            // Connections are computed for the live grid before orbit dimming.
            for( auto &tile : result.cells ) { tile.known = knowledge::visible; }
        }
        if( reuse_cells && !retaining && changed_cells.size() <= change_limit ) {
            refresh_changed_ground( result, changed_cells );
            if( prior_mask && prior_mask->size() == result.cells.size() ) {
                result.terrain_delta_base = prior_generation;
                result.terrain_changes = std::move( changed_cells );
            }
        } else {
            connect_ground_terrain( result );
            connect_ground_fields( result );
        }
    } else if( !cut_overhead && reset_visibility ) {
        // Leaving orbit restores the live camera's visibility. Keep all
        // physical pages and report the inverse delta to lighting and draws.
        result.visibility_base = result.geometry_generation;
        result.geometry_generation = 0;
        for( size_t i = 0; i < result.cells.size(); ++i ) {
            if( result.cells[i].known != knowledge::visible ) {
                result.cells[i].known = knowledge::visible;
                result.visibility_changes.push_back( i );
            }
        }
    }
    if( !result.stairs_connected ) { connect_stairs( result ); }
    std::sort( result.weather.columns.begin(), result.weather.columns.end(), [&]( const auto &a, const auto &b ) {
        const auto left = a - result.origin;
        const auto right = b - result.origin;
        return left.x() * left.x() + left.y() * left.y() + left.z() * left.z() <
               right.x() * right.x() + right.y() * right.y() + right.z() * right.z();
    } );
    const auto tail_finished = std::chrono::steady_clock::now();
    result.capture_full_ms = std::chrono::duration<double, std::milli>( tail_finished - started ).count();
    fp3d_regression::snapshot_full_capture( result.capture_full_ms,
                                            std::chrono::duration<double, std::milli>(
                                                tail_finished - finished ).count() );
    // Explicit, bounded QA export. Rejected cells are included so a missing
    // surface can be distinguished from native unknown space. Live map data
    // here goes only to the diagnostic file, never into the published scene.
    static bool traced = false;
    const char *trace_path = std::getenv( "CDDA_FP3D_QA_TRACE_FILE" );
    const char *capture_frame = std::getenv( "CDDA_FP3D_CAPTURE_FRAME" );
    if( !traced && fresh && trace_path && capture_frame && std::string( capture_frame ) == "1" ) {
        traced = true;
        std::ofstream trace( trace_path );
        trace << "origin," << result.origin.x() << ',' << result.origin.y() << ',' << result.origin.z()
              << ",capture_ms," << result.capture_full_ms << '\n';
        trace << "x,y,z,terrain,seen,camera,native_los,perceived,memory,open_air,has_floor,"
              "snapshot,exterior_only,floor,ceiling,cut,skip_reason\n";
        std::unordered_map<tripoint_abs_ms, const cell *> published;
        for( const auto &tile : result.cells ) { published.emplace( tile.position, &tile ); }
        constexpr int trace_radius = 32;
        for( int z = result.min_z; z <= result.max_z; ++z ) {
            const auto &cache = here.access_cache( z );
            for( int dy = -trace_radius; dy <= trace_radius; ++dy ) {
                for( int dx = -trace_radius; dx <= trace_radius; ++dx ) {
                    const auto p = player + tripoint_rel_ms( dx, dy, z - player.z() );
                    if( !here.inbounds( p ) ) { continue; }
                    const auto absolute = here.get_abs( p );
                    const auto found = published.find( absolute );
                    const cell *tile = found == published.end() ? nullptr : found->second;
                    const bool perceived = perception[index( p )] & visible_bit;
                    const bool cut = cut_overhead && over_avatar_region( p ) && z > player.z();
                    const auto memory = memorized.at( absolute ).get_ter_id();
                    const char *reason = tile ? "present" : cut ? "overhead_cut" :
                                         !perceived && ( memory.empty() || memory == "t_null" ) ?
                                         "unknown_no_memory" : here.is_open_air( p ) ?
                                         "open_air_without_boundary" : "filtered";
                    trace << absolute.x() << ',' << absolute.y() << ',' << z << ','
                          << here.ter( p ).id().str() << ',' << cache.seen_cache[p.x()][p.y()] << ','
                          << cache.camera_cache[p.x()][p.y()] << ',' << here.sees( player, p, sight_range ) << ','
                          << perceived << ',' << memory << ',' << here.is_open_air( p ) << ','
                          << here.has_floor( p ) << ',' << ( tile != nullptr ) << ','
                          << ( tile && tile->exterior_only ) << ',' << ( tile && tile->floor_present ) << ','
                          << ( tile && tile->ceiling_present ) << ',' << cut << ',' << reason << '\n';
                }
            }
        }
    }
    return result;
}

bool ensure_legacy_landscape( scene_snapshot &scene )
{
    // Even an empty overmap leaves a source grid. Don't rescan it every frame.
    if( !scene.camera_geometry || !scene.landscape_sources.empty() || !scene.landscape.empty() ) {
        return false;
    }
    capture_landscape( scene, nullptr );
    return !scene.landscape.empty();
}

scene_snapshot capture( avatar &you, const map &here, int above, int below, bool cut_overhead )
{
    return capture_impl( you, here, above, below, cut_overhead, false );
}

namespace
{
void apply_overhead_occlusion( scene_snapshot &scene, const avatar &you, const map &here,
                               bool native_peek = false )
{
    fp3d_regression::turn_probe probe( "snapshot_overhead_occlusion" );
    const auto player = you.pos_bub( here );
    if( !here.inbounds( player ) ) { return; }
    // Keep camera geometry and coarse distant scenery, regardless of map
    // memory. Only physical occlusion dims a column; darkness, exploration
    // state and the avatar's sight range must not erase the zoomed-out view.
    const int side = here.getmapsize() * SEEX;
    static const bool legacy_overhead_los = std::getenv( "CDDA_FP3D_QA_LEGACY_OVERHEAD_LOS" );
    static const bool audit_overhead_los = std::getenv( "CDDA_FP3D_QA_AUDIT_OVERHEAD_LOS" );
    const bool local_los = !native_peek && !legacy_overhead_los;
    const bool realtime = g && get_creature_tracker().continuous_projection();
    const auto &cache = here.access_cache( player.z() );
    const auto &transparency = realtime ? cache.vision_transparency_cache : cache.transparency_cache;
    const auto &vision = here.get_visibility_variables_cache();
    const point_abs_ms map_origin = here.get_abs( tripoint_bub_ms::zero ).xy();
    const auto from = player.xy();
    const auto &eye = you.realtime_tile_position();
    const auto transparent = [&]( int x, int y ) {
        return transparency[x][y] > LIGHT_TRANSPARENCY_SOLID;
    };
    unsigned audit_checked = 0;
    unsigned audit_mismatch = 0;
    scene.unknown.clear();
    scene.visible = 0;
    scene.remembered = 0;
    const unsigned base = scene.geometry_generation;
    const auto set_known = [&]( size_t i, knowledge value ) {
        if( scene.cells[i].known == value ) {
            return;
        }
        scene.cells[i].known = value;
        scene.geometry_generation = 0;
        if( base ) {
            scene.visibility_base = base;
            scene.visibility_changes.push_back( i );
        }
    };
    auto &mask = scene.overhead_mask;
    if( realtime && local_los && here.supports_zlevels() ) {
        // Keep the compact XY classification across captures. A ray belongs
        // to the fractional eye, not merely its containing tile. A door,
        // smoke or a vehicle can change transparency even at a stationary eye.
        const double eye_x = from.x() + eye[0];
        const double eye_y = from.y() + eye[1];
        const bool retained = mask.side == side && mask.origin == map_origin &&
                              mask.next.size() == scene.cells.size();
        if( !retained ) {
            mask.origin = map_origin;
            mask.side = side;
            mask.rays.assign( side * side, {} );
            mask.next.resize( scene.cells.size() );
            mask.transparent.resize( side * side );
            for( size_t i = 0; i < scene.cells.size(); ++i ) {
                const auto &p = scene.cells[i].position;
                const tripoint_bub_ms local( p.x() - map_origin.x(), p.y() - map_origin.y(), p.z() );
                if( here.inbounds( local ) ) {
                    auto &ray = mask.rays[local.x() * side + local.y()];
                    mask.next[i] = ray.first;
                    ray.first = static_cast<int>( i );
                    ++ray.count;
                }
            }
        }
        bool reuse_rays = retained && mask.eye_x == eye_x && mask.eye_y == eye_y;
        mask.eye_x = eye_x;
        mask.eye_y = eye_y;
        for( int x = 0; x < side; ++x ) {
            for( int y = 0; y < side; ++y ) {
                auto &old = mask.transparent[x * side + y];
                const bool clear = transparent( x, y );
                reuse_rays &= old == clear;
                old = clear;
            }
        }
        const planar_visibility::clear_rectangles open( reuse_rays ? 0 : side, side,
                eye_x, eye_y, transparent );
        for( int x = 0; x < side; ++x ) {
            for( int y = 0; y < side; ++y ) {
                auto &ray = mask.rays[x * side + y];
                if( !ray.count ) {
                    continue;
                }
                if( !reuse_rays ) {
                    ray.clear = open.contains( x, y ) ||
                                planar_visibility::clear_between( eye_x, eye_y, x + .5, y + .5, transparent );
                }
                // Facing, camera vision and clairvoyance are live inputs even
                // when the physical ray was reused. Check each storey if needed.
                const bool per_level = ray.clear &&
                                       you.outside_realtime_view( x - from.x() + .5 - eye[0],
                                               y - from.y() + .5 - eye[1] );
                if( !per_level && ray.uniform == int( ray.clear ) ) {
                    ( ray.clear ? scene.visible : scene.remembered ) += ray.count;
                    continue;
                }
                int seen = 0;
                for( int i = ray.first; i >= 0; i = mask.next[i] ) {
                    bool visible = ray.clear;
                    if( per_level ) {
                        const tripoint_bub_ms p( x, y, scene.cells[i].position.z() );
                        visible = here.get_cache_ref( p.z() ).camera_cache[x][y] > LIGHT_TRANSPARENCY_SOLID + .1f ||
                                  ( vision.u_clairvoyance > 0 && rl_dist( p, player ) <= vision.u_clairvoyance ) ||
                                  ( vision.clairvoyance_field && here.get_field( p, *vision.clairvoyance_field ) );
                    }
                    seen += visible;
                    set_known( i, visible ? knowledge::visible : knowledge::remembered );
                }
                ray.uniform = seen == ray.count ? 1 : seen == 0 ? 0 : -1;
                scene.visible += seen;
                scene.remembered += ray.count - seen;
            }
        }
        return;
    }
    mask = {};
    const planar_visibility::clear_rectangles open( local_los && realtime ? side : 0, side,
            from.x() + eye[0], from.y() + eye[1], transparent );
    std::vector<signed char> columns( side * side, -1 );
    for( auto &tile : scene.cells ) {
        const tripoint_bub_ms p( tile.position.x() - map_origin.x(), tile.position.y() - map_origin.y(),
                                 tile.position.z() );
        if( !here.inbounds( p ) ) { continue; }
        auto &clear = columns[p.x() * side + p.y()];
        if( clear < 0 ) {
            // Unlimited range: a far square on an open road is not obstructed
            // merely because it lies outside native 2D perception range.
            if( local_los ) {
                // All storeys in a column share this same-storey camera ray.
                // Render-only bulk queries should not evict the native
                // character/creature visibility cache on every player step.
                clear = realtime ? open.contains( p.x(), p.y() ) ||
                        planar_visibility::clear_between( from.x() + eye[0], from.y() + eye[1],
                                p.x() + 0.5, p.y() + 0.5, transparent ) :
                        planar_visibility::clear_interior( from, p.xy(), 0, transparent );
                if( audit_overhead_los && !realtime ) {
                    ++audit_checked;
                    audit_mismatch += ( clear != here.sees( player, tripoint_bub_ms( p.xy(), player.z() ), -1 ) );
                }
            } else {
                const tripoint_bub_ms target( p.xy(), player.z() );
                clear = target == player || ( native_peek ? native_tile_visible( you, here, target ) :
                                              here.sees( player, target, -1 ) );
            }
        }
        bool visible = clear;
        if( visible && you.outside_realtime_view( p.x() - from.x() + 0.5 - eye[0],
                       p.y() - from.y() + 0.5 - eye[1] ) ) {
            visible = here.get_cache_ref( p.z() ).camera_cache[p.x()][p.y()] > LIGHT_TRANSPARENCY_SOLID + .1f ||
                      ( vision.u_clairvoyance > 0 && rl_dist( p, player ) <= vision.u_clairvoyance ) ||
                      ( vision.clairvoyance_field && here.get_field( p, *vision.clairvoyance_field ) );
        }
        const auto known = visible ? knowledge::visible : knowledge::remembered;
        // Obstruction can change without a terrain edit or camera movement.
        set_known( &tile - scene.cells.data(), known );
        if( visible ) {
            ++scene.visible;
        } else {
            ++scene.remembered;
        }
    }
    if( audit_checked ) {
        DebugLog( D_INFO, D_MAIN ) << "fp3d: OVERHEAD_LOS audit: "
                                   << audit_mismatch << '/' << audit_checked;
    }
}
}

scene_snapshot capture_camera( avatar &you, const map &here, int above, int below,
                               bool cut_overhead )
{
    auto scene = capture_impl( you, here, above, below, cut_overhead, true );
    if( cut_overhead ) { apply_overhead_occlusion( scene, you, here ); }
    return scene;
}
scene_snapshot capture_camera_reusing( avatar &you, const map &here, scene_snapshot *previous,
                                       int above, int below, bool cut_overhead,
                                       bool reveal_visible_interiors, bool native_peek,
                                       std::optional<tripoint_abs_ms> pointer_room )
{
    std::vector<knowledge> prior_mask;
    auto scene = capture_impl( you, here, above, below, cut_overhead, true, previous,
                               reveal_visible_interiors && native_peek, &prior_mask );
    select_pointer_room( scene, you, here, pointer_room, previous );
    if( cut_overhead ) { apply_overhead_occlusion( scene, you, here, native_peek ); }
    if( scene.terrain_delta_base ) {
        for( size_t i = 0; i < scene.cells.size(); ++i ) {
            if( scene.cells[i].known != prior_mask[i] ) {
                scene.terrain_mask_changes.push_back( i );
            }
        }
    }
    return scene;
}
} // namespace fp3d_snapshot
#endif
