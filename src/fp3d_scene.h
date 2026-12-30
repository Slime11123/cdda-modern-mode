#pragma once
#ifndef CATA_SRC_FP3D_SCENE_H
#define CATA_SRC_FP3D_SCENE_H

#if defined(TILES) && defined(ENABLE_FP3D)
#include "fp3d_camera.h"
#include "fp3d_snapshot.h"
#include "fp3d_targeting.h"
#include "coordinates.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
namespace fp3d_snapshot
{
struct scene_snapshot;
}
namespace fp3d_scene
{
struct blueprint {
    tripoint_abs_ms position;
    float height = 1;
    bool valid = false;
    std::string name;
    std::optional<fp3d_snapshot::cell> terrain;
    // A planning symbol only: -1 down, +1 up. Never opens a floor or shows another level.
    int vertical_hint = 0;
};
// Presentation height shared by opaque water and its depth-tested material mask.
constexpr float water_surface_height = -.18f;

inline float water_surface_offset( const std::string &terrain )
{
    if( terrain == "t_water_pump" || terrain == "t_water_dispenser" ) { return 0; }
    const bool water = terrain.compare( 0, 8, "t_water_" ) == 0 ||
                       terrain.compare( 0, 9, "t_swater_" ) == 0 ||
                       terrain == "t_sewage" ||
                       terrain == "t_pool" || terrain == "t_tidepool";
    return water ? water_surface_height : 0.f;
}
// Loaded terrain traits also cover modded IDs. Submerged cells represent
// the volume below the surface and must not create a second surface.
inline float water_surface_offset( const fp3d_snapshot::cell &tile )
{
    if( tile.water ) {
        return tile.water->submerged ? 0.f : water_surface_height;
    }
    return water_surface_offset( tile.terrain );
}

enum class pavement_surface { none, asphalt, concrete };
inline pavement_surface classify_pavement( const std::string &id )
{
    if( id.compare( 0, 10, "t_concrete" ) == 0 || id.compare( 0, 10, "t_sidewalk" ) == 0 ) {
        return pavement_surface::concrete;
    }
    if( id.compare( 0, 6, "t_road" ) == 0 || id.compare( 0, 10, "t_pavement" ) == 0 ||
        id.compare( 0, 9, "t_asphalt" ) == 0 ) {
        return pavement_surface::asphalt;
    }
    return pavement_surface::none;
}
// A known upper floor owns the shared wall cap, including ramps and lowered water.
inline bool upper_floor_owns_cap( const fp3d_snapshot::cell *above )
{
    return above && ( above->floor_present || above->is_ramp ||
                      water_surface_offset( *above ) < 0 );
}
// Ordinary wall cells meet at their tile boundaries. Openings retain their
// own thickness/geometry, and gameplay passability is unchanged.
inline constexpr float wall_width = 1.f;
inline bool wall_neighbour( const fp3d_snapshot::cell *tile )
{
    using kind = fp3d_snapshot::terrain_kind;
    return tile && ( tile->kind == kind::wall || tile->kind == kind::glass ||
                     tile->kind == kind::window );
}
inline bool metal_door( const fp3d_snapshot::cell *tile )
{
    using kind = fp3d_snapshot::terrain_kind;
    return tile && ( tile->kind == kind::open_door || tile->kind == kind::closed_door ||
                     tile->kind == kind::damaged_door ) &&
           tile->terrain.compare( 0, 13, "t_door_metal_" ) == 0;
}

inline bool wooden_door( const fp3d_snapshot::cell *tile )
{
    return tile && ( tile->terrain == "t_door_c" || tile->terrain == "t_door_o" ||
                     tile->terrain == "t_door_locked" || tile->terrain == "t_door_locked_interior" ||
                     tile->terrain == "t_door_locked_alarm" || tile->terrain == "t_door_c_peep" ||
                     tile->terrain == "t_door_o_peep" || tile->terrain == "t_door_locked_peep" );
}

template<typename Lookup>
bool opening_turn( const fp3d_snapshot::cell &tile, const Lookup &cell_at )
{
    const auto *east = cell_at( tile.position + tripoint_rel_ms::east );
    const auto *west = cell_at( tile.position + tripoint_rel_ms::west );
    const auto *north = cell_at( tile.position + tripoint_rel_ms::north );
    const auto *south = cell_at( tile.position + tripoint_rel_ms::south );
    const auto score = [&]( const fp3d_snapshot::cell *a, const fp3d_snapshot::cell *b ) {
        const int jambs = int( wall_neighbour( a ) ) + int( wall_neighbour( b ) );
        const int adjacent_leaves = metal_door( &tile ) ? int( metal_door( a ) ) + int( metal_door( b ) ) :
                                    wooden_door( &tile ) ? int( wooden_door( a ) ) + int( wooden_door( b ) ) : 0;
        // A same-axis leaf is part of a paired/continuous opening, not empty
        // floor. The opposite jamb and leaf together outrank a lone side wall.
        return 2 * jambs + adjacent_leaves;
    };
    return score( east, west ) < score( north, south );
}

template<typename Lookup>
int wooden_door_partner( const fp3d_snapshot::cell &tile, bool along_x, const Lookup &cell_at )
{
    if( !wooden_door( &tile ) ) {
        return 0;
    }
    // Positive local X points east for an east-west opening, north after rotation.
    const auto axis = along_x ? tripoint_rel_ms::east : tripoint_rel_ms::north;
    for( int side : { -1, 1 } ) {
        const auto step = axis * side;
        const auto *outside = cell_at( tile.position - step );
        const auto *far_wall = cell_at( tile.position + step + step );
        if( wooden_door( cell_at( tile.position + step ) ) &&
            wall_neighbour( outside ) && wall_neighbour( far_wall ) ) {
            return side;
        }
    }
    return 0;
}

template<typename Lookup>
float door_inward( const fp3d_snapshot::cell &tile, bool along_x, bool positive_faces_east,
                   const Lookup &cell_at )
{
    const auto direction = along_x ? tripoint_rel_ms::south :
                           positive_faces_east ? tripoint_rel_ms::east : tripoint_rel_ms::west;
    const auto indoor_score = []( const fp3d_snapshot::cell *cell ) {
        return cell && cell->floor_present && !cell->open_air && !wall_neighbour( cell ) ?
               int( cell->ceiling_present || cell->glass_ceiling || cell->cutaway_ceiling ) * 2 + 1 : 0;
    };
    const int positive = indoor_score( cell_at( tile.position + direction ) );
    const int negative = indoor_score( cell_at( tile.position - direction ) );
    return positive >= negative ? 1.f : -1.f;
}

template<typename Lookup>
unsigned world_prop_turn( const fp3d_snapshot::cell &tile,
                          const fp3d_furniture::world_prop_definition &prop, const Lookup &cell_at )
{
    if( !prop.linear && !prop.wall_fixture ) {
        return 0;
    }
    const auto link = [&]( const tripoint_rel_ms &direction ) {
        const auto *other = cell_at( tile.position + direction );
        if( prop.wall_fixture ) {
            return int( wall_neighbour( other ) );
        }
        const auto *linked = other ? fp3d_furniture::world_prop( other->terrain ) : nullptr;
        return linked && linked->linear ? 2 : int( wall_neighbour( other ) );
    };
    const int e = link( tripoint_rel_ms::east );
    const int w = link( tripoint_rel_ms::west );
    const int s = link( tripoint_rel_ms::south );
    const int n = link( tripoint_rel_ms::north );
    if( prop.wall_fixture ) {
        if( e + w > s + n ) {
            return e > w ? 3 : 1;
        }
        return s > n ? 2 : 0;
    }
    return n + s > e + w ? 1 : 0;
}

inline bool closed_glass_shutter( std::string_view id )
{
    return id == "t_reinforced_glass_shutter";
}

inline bool glass_wall( const fp3d_snapshot::cell &tile )
{
    return ( tile.kind == fp3d_snapshot::terrain_kind::glass &&
             tile.terrain.find( "door" ) == std::string::npos ) || closed_glass_shutter( tile.terrain );
}

inline bool glass_wall_under_ceiling( const fp3d_snapshot::cell &tile,
                                      const fp3d_snapshot::cell *above )
{
    return glass_wall( tile ) && ( tile.ceiling_present || tile.glass_ceiling ||
                                   upper_floor_owns_cap( above ) );
}

template<typename Lookup>
std::array<bool, 4> glass_barrier_links( const fp3d_snapshot::cell &tile, const Lookup &cell_at )
{
    std::array<bool, 4> links{};
    const std::array<tripoint_rel_ms, 4> directions{
        tripoint_rel_ms::north, tripoint_rel_ms::east, tripoint_rel_ms::south, tripoint_rel_ms::west
    };
    for( size_t i = 0; i < links.size(); ++i ) {
        const auto *adjacent = cell_at( tile.position + directions[i] );
        using kind = fp3d_snapshot::terrain_kind;
        links[i] = tile.terrain == "t_glass_railing" ?
                   adjacent && adjacent->terrain == tile.terrain :
                   wall_neighbour( adjacent ) ||
                   ( adjacent && ( adjacent->kind == kind::closed_door || adjacent->kind == kind::open_door ) );
    }
    return links;
}
template<typename Lookup>
std::array<bool, 4> fence_links( const fp3d_snapshot::cell &tile, const Lookup &cell_at )
{
    const auto linked = [&]( const tripoint_rel_ms &direction ) {
        const auto *other = cell_at( tile.position + direction );
        return other && fp3d_snapshot::fence_connects( tile.terrain, other->terrain );
    };
    return { linked( tripoint_rel_ms::north ), linked( tripoint_rel_ms::east ),
             linked( tripoint_rel_ms::south ), linked( tripoint_rel_ms::west ) };
}

template<typename Lookup>
std::array<bool, 4> prison_barrier_links( const fp3d_snapshot::cell &tile, const Lookup &cell_at )
{
    std::array<bool, 4> bars{};
    std::array<bool, 4> walls{};
    const std::array<tripoint_rel_ms, 4> directions{
        tripoint_rel_ms::north, tripoint_rel_ms::east, tripoint_rel_ms::south, tripoint_rel_ms::west
    };
    for( size_t i = 0; i < directions.size(); ++i ) {
        const auto *other = cell_at( tile.position + directions[i] );
        bars[i] = other && fp3d_snapshot::is_prison_barrier( other->terrain );
        walls[i] = wall_neighbour( other );
    }
    const bool east_west = bars[1] || bars[3];
    const bool north_south = bars[0] || bars[2];
    if( east_west != north_south ) {
        return bars;
    }
    for( size_t i = 0; i < bars.size(); ++i ) {
        bars[i] = bars[i] || walls[i];
    }
    return bars;
}

inline constexpr float cutaway_wall_height = .45f;

template<typename Lookup>
std::unordered_set<tripoint_abs_ms> monster_cutaway_walls(
    const fp3d_snapshot::scene_snapshot &scene, const fp3d_camera::offset &eye,
    const Lookup &cell_at )
{
    std::unordered_set<tripoint_abs_ms> walls;
    for( const auto &monster : scene.sprites ) {
        if( monster.kind != fp3d_snapshot::sprite_kind::monster ) {
            continue;
        }
        const auto *support = cell_at( monster.position );
        if( !support || support->known != fp3d_snapshot::knowledge::visible || support->exterior_only ) {
            continue;
        }
        const auto rel = monster.position - scene.origin;
        const float level = rel.z() * fp3d_camera::floor_height;
        const float body = level + monster.elevation + monster.height * monster.display_scale * .5f;
        if( eye.height <= body || body >= level + fp3d_camera::floor_height ) {
            continue;
        }
        const float dx = eye.x - rel.x();
        const float dz = eye.y - rel.y();
        const float length = std::hypot( dx, dz );
        // Follow the view through the monster's own storey. Only wall tiles
        // in front of an already-visible monster are shortened.
        const float end = length * std::min( 1.f,
                          ( level + fp3d_camera::floor_height - body ) / ( eye.height - body ) );
        auto previous = monster.position;
        for( float distance = .25f; distance < std::min( end, 6.f ); distance += .25f ) {
            const auto position = monster.position + tripoint_rel_ms(
                                      static_cast<int>( std::lround( dx * distance / length ) ),
                                      static_cast<int>( std::lround( dz * distance / length ) ), 0 );
            // Preserve all quarter-tile samples and rounding at corners. A
            // second sample of the same wall cannot change the cutaway set.
            if( position == previous ) {
                continue;
            }
            previous = position;
            const auto *tile = cell_at( position );
            if( position != monster.position && tile && tile->kind == fp3d_snapshot::terrain_kind::wall ) {
                walls.insert( position );
            }
        }
    }
    return walls;
}
template<typename Lookup>
unsigned bed_links( const fp3d_snapshot::cell &tile, const Lookup &known_cell )
{
    if( !tile.furniture || !fp3d_furniture::connects_as_bed( *tile.furniture ) ) {
        return 0;
    }
    const std::array<tripoint_rel_ms, 4> directions{ tripoint_rel_ms::north,
        tripoint_rel_ms::east, tripoint_rel_ms::south, tripoint_rel_ms::west };
    unsigned result = 0;
    for( unsigned i = 0; i < directions.size(); ++i ) {
        const auto *other = known_cell( tile.position + directions[i] );
        if( other && other->furniture && other->furniture->id == tile.furniture->id ) {
            result |= 1u << i;
        }
    }
    return result;
}

template<typename Lookup>
unsigned furniture_facing( const fp3d_snapshot::cell &tile, const Lookup &known_cell )
{
    const auto table_at = [&]( const tripoint_abs_ms &p ) {
        const auto *other = known_cell( p );
        return other && fp3d_furniture::chair_table( other->furniture );
    };
    const auto known_wall = [&]( const tripoint_abs_ms &p ) {
        return wall_neighbour( known_cell( p ) );
    };
    if( !tile.furniture ) {
        return 0u;
    }
    if( tile.furniture->shape == fp3d_furniture::kind::chair ||
        tile.furniture->shape == fp3d_furniture::kind::camp_chair ) {
        return fp3d_furniture::facing( tile.furniture->shape, {},
        { table_at( tile.position + tripoint_rel_ms::north ), table_at( tile.position + tripoint_rel_ms::east ),
          table_at( tile.position + tripoint_rel_ms::south ), table_at( tile.position + tripoint_rel_ms::west ) } );
    }
    const auto shape = tile.furniture->shape;
    const auto grouped = []( fp3d_furniture::kind kind ) {
        return fp3d_furniture::shows_contents( kind ) ||
               kind == fp3d_furniture::kind::counter ||
               kind == fp3d_furniture::kind::cabinet ||
               kind == fp3d_furniture::kind::entertainment_center ||
               kind == fp3d_furniture::kind::desk ||
               kind == fp3d_furniture::kind::rack;
    };
    const auto linked = [&]( tripoint_rel_ms direction ) {
        const auto *other = known_cell( tile.position + direction );
        return other && other->furniture &&
               ( other->furniture->shape == shape ||
                 ( grouped( shape ) && grouped( other->furniture->shape ) ) );
    };
    const bool row_ew = linked( tripoint_rel_ms::east ) || linked( tripoint_rel_ms::west );
    const bool row_ns = linked( tripoint_rel_ms::north ) || linked( tripoint_rel_ms::south );
    if( row_ew != row_ns ) {
        // Aligned cabinets, desks and benches share a row axis even if an
        // endpoint also touches a perpendicular wall.
        const unsigned a = row_ew ? 0u : 1u;
        const unsigned b = ( a + 2 ) % 4;
        const std::array<tripoint_rel_ms, 4> dirs{ tripoint_rel_ms::north,
            tripoint_rel_ms::east, tripoint_rel_ms::south, tripoint_rel_ms::west };
        const bool wall_a = known_wall( tile.position + dirs[a] );
        const bool wall_b = known_wall( tile.position + dirs[b] );
        return wall_a != wall_b ? ( wall_a ? a : b ) : a;
    }
    return fp3d_furniture::facing( tile.furniture->shape,
    { known_wall( tile.position + tripoint_rel_ms::north ),
      known_wall( tile.position + tripoint_rel_ms::east ),
      known_wall( tile.position + tripoint_rel_ms::south ),
      known_wall( tile.position + tripoint_rel_ms::west ) } );
}

template<typename Lookup>
const fp3d_snapshot::cell *window_surround( const fp3d_snapshot::cell &tile,
        bool north_south, const Lookup &lookup )
{
    using kind = fp3d_snapshot::terrain_kind;
    const std::array<tripoint_rel_ms, 2> along{
        north_south ? tripoint_rel_ms::north : tripoint_rel_ms::east,
        north_south ? tripoint_rel_ms::south : tripoint_rel_ms::west
    };
    // Find the nearest wall along the facade, including beyond adjoining windows.
    std::array<bool, 2> connected{ true, true };
    for( int distance = 1; connected[0] || connected[1]; ++distance ) {
        for( size_t i = 0; i < along.size(); ++i ) {
            if( connected[i] ) {
                const auto *neighbour = lookup( tile.position + along[i] * distance );
                if( neighbour && neighbour->kind == kind::wall ) {
                    return neighbour;
                }
                connected[i] = neighbour && neighbour->kind == kind::window;
            }
        }
    }
    for( const auto &direction : { north_south ? tripoint_rel_ms::east : tripoint_rel_ms::north,
                                  north_south ? tripoint_rel_ms::west : tripoint_rel_ms::south } ) {
        const auto *neighbour = lookup( tile.position + direction );
        if( neighbour && neighbour->kind == kind::wall ) {
            return neighbour;
        }
    }
    return nullptr;
}
inline const char *default_window_surround( const fp3d_snapshot::cell &tile )
{
    return tile.terrain.compare( 0, 12, "t_vitrified_" ) == 0 ? "t_vitrified_wall" : "t_wall";
}
inline bool wooden_wall( const fp3d_snapshot::cell &tile )
{
    return tile.kind == fp3d_snapshot::terrain_kind::wall &&
        ( tile.terrain == "t_wall_wood" || tile.terrain.compare( 0, 12, "t_wall_wood_" ) == 0 ||
          tile.terrain == "t_wall_log" || tile.terrain.compare( 0, 11, "t_wall_log_" ) == 0 ||
          tile.terrain.compare( 0, 12, "t_wood_wall_" ) == 0 );
}

// An up-only landing has a solid floor. Leave actual shafts open.
inline bool has_landing_floor( const fp3d_snapshot::cell &tile )
{
    return tile.floor_present && !tile.open_air && !tile.goes_down &&
           ( !tile.goes_up || tile.kind == fp3d_snapshot::terrain_kind::ladder ||
             tile.terrain.find( "stairs" ) != std::string::npos );
}

inline bool stair_flight_visible( const fp3d_snapshot::cell &tile, const fp3d_snapshot::cell *above )
{
    return tile.kind != fp3d_snapshot::terrain_kind::ladder && tile.goes_up &&
           !fp3d_furniture::world_prop( tile.terrain ) &&
           ( above ? above->goes_down || !above->floor_present :
             !tile.ceiling_present && !tile.exterior_only &&
             tile.known == fp3d_snapshot::knowledge::visible );
}
inline bool door_part_owns_cap( float top, bool upper_floor )
{
    return !upper_floor || top < fp3d_camera::floor_height - .001f;
}
} // namespace fp3d_scene
#endif
#endif // CATA_SRC_FP3D_SCENE_H
