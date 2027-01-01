#include "fp3d_spawn.h"

#include <algorithm>
#include <limits>
#include <ostream>

#include "avatar.h"
#include "cata_path.h"
#include "cata_utility.h"
#include "current_map.h"
#include "creature_tracker.h"
#include "realtime_collision.h"
#include "realtime_regions.h"
#include "filesystem.h"
#include "flexbuffer_json.h"
#include "game.h"
#include "json.h"
#include "map.h"
#include "mapdata.h"
#include "trap.h"

namespace fp3d_multiplayer
{
static constexpr const char *birth_key = "fp3d_realtime_birth_tile";

void record_birth( avatar &who )
{
    // A new character may have inherited values from a character template.
    who.set_value( birth_key, who.pos_abs() );
}

std::optional<tripoint_abs_ms> character_origin( const avatar &who )
{
    const auto *saved = who.maybe_get_value( birth_key );
    if( saved && saved->is_tripoint() ) {
        return saved->tripoint();
    }
    return std::nullopt;
}

std::optional<tripoint_abs_ms> restore_origin( avatar &who, const cata_path &dir )
{
    if( const auto saved = character_origin( who ) ) {
        return saved;
    }
    // Older saves only recorded the first survivor in the world. If even
    // that is absent, pin the first live entry once, never the death tile.
    auto origin = world_origin( dir );
    if( !origin && !who.is_dead_state() ) {
        origin = who.pos_abs();
    }
    if( origin ) {
        who.set_value( birth_key, *origin );
    }
    return origin;
}

std::optional<tripoint_abs_ms> world_origin( const cata_path &dir, bool explicit_only )
{
    const auto path = dir / "multiplayer.origin.json";
    std::optional<tripoint_abs_ms> result;
    if( file_exist( path ) && read_from_file_json( path, [&]( const JsonValue &value ) {
        const auto obj = value.get_object();
        obj.allow_omitted_members();
        if( obj.get_int( "version" ) == 1 && ( !explicit_only || obj.get_bool( "host_set", false ) ) ) {
            result.emplace( obj.get_int( "x" ), obj.get_int( "y" ), obj.get_int( "z" ) );
        }
    } ) ) {
        return result;
    }
    return std::nullopt;
}

static bool save_origin( const cata_path &dir, const tripoint_abs_ms &pos, bool host_set )
{
    const auto path = dir / "multiplayer.origin.json";
    if( !host_set && file_exist( path ) ) {
        return world_origin( dir ).has_value();
    }
    return write_to_file( path, [&]( std::ostream &stream ) {
        JsonOut out( stream );
        out.start_object();
        out.member( "version", 1 );
        out.member( "host_set", host_set );
        out.member( "x", pos.x() );
        out.member( "y", pos.y() );
        out.member( "z", pos.z() );
        out.end_object();
    }, nullptr );
}

bool remember_origin( const cata_path &dir, const tripoint_abs_ms &pos )
{
    return save_origin( dir, pos, false );
}

bool set_world_spawn( const cata_path &dir, const tripoint_abs_ms &pos )
{
    return save_origin( dir, pos, true );
}

std::optional<tripoint_abs_ms> nearest_spawn( const tripoint_abs_ms &center,
        const std::function<bool( const tripoint_abs_ms & )> &allowed )
{
    for( int axis : { center.x(), center.y() } ) {
        if( axis < std::numeric_limits<int>::min() + 3 || axis > std::numeric_limits<int>::max() - 3 ) {
            return std::nullopt;
        }
    }
    for( int squared : { 0, 1, 2, 4, 5, 8, 9 } ) {
        for( int dy = -3; dy <= 3; ++dy ) {
            for( int dx = -3; dx <= 3; ++dx ) {
                if( dx * dx + dy * dy == squared ) {
                    const tripoint_abs_ms candidate( center.x() + dx, center.y() + dy, center.z() );
                    if( allowed( candidate ) ) {
                        return candidate;
                    }
                }
            }
        }
    }
    return std::nullopt;
}

std::optional<tripoint_abs_ms> find_respawn( map &primary, const tripoint_abs_ms &center,
        const std::vector<tripoint_abs_ms> &occupied )
{
    auto lease = realtime::region_for( primary, center );
    const swap_map context( lease ? *lease : primary );
    return nearest_spawn( center, [&]( const tripoint_abs_ms &candidate ) {
        return safe_spawn( candidate, occupied );
    } );
}

static bool clear_spawn_tile( const tripoint_abs_ms &pos,
                              const std::vector<tripoint_abs_ms> &reserved )
{
    map &here = get_map();
    if( !here.inbounds( pos ) || std::find( reserved.begin(), reserved.end(), pos ) != reserved.end() ) {
        return false;
    }
    const auto p = here.get_bub( pos );
    if( here.has_furn( p ) || !here.passable( p ) || !here.has_floor( p ) ||
        here.is_open_air( p ) || here.dangerous_field_at( p ) ||
        here.get_radiation( p ) > 0 || !( here.tr_at( p ).is_null() || here.tr_at( p ).is_benign() ) ) {
        return false;
    }
    using flag = ter_furn_flag;
    for( const auto f : { flag::TFLAG_WALL, flag::TFLAG_LIQUID, flag::TFLAG_SWIMMABLE,
                          flag::TFLAG_SHARP, flag::TFLAG_UNSTABLE, flag::TFLAG_SMALL_PASSAGE,
                          flag::TFLAG_NO_FLOOR, flag::TFLAG_PIT_FILLABLE } ) {
        if( here.has_flag( f, p ) ) {
            return false;
        }
    }
    auto &creatures = get_creature_tracker();
    if( !creatures.continuous_projection() ) {
        return g->is_empty( p );
    }
    // The dead avatar still has a map coordinate but no live collision body.
    return realtime::native_collision_map( here ).can_place_actor( creatures, pos, 0.5, 0.5 );
}

bool safe_spawn( const tripoint_abs_ms &pos, const std::vector<tripoint_abs_ms> &reserved )
{
    const map &here = get_map();
    if( !clear_spawn_tile( pos, reserved ) || realtime::vehicle_blocks_spawn( here, pos ) ) {
        return false;
    }
    // A gap between mounts or against a wall may be empty but impossible
    // to leave. Require a full step on foot without boarding or corner-cutting.
    bool beside_vehicle = false;
    for( const point &offset : four_adjacent_offsets ) {
        const auto next = pos + offset;
        if( !here.inbounds( next ) ) {
            continue;
        }
        if( realtime::vehicle_blocks_spawn( here, next ) ) {
            beside_vehicle = true;
        } else if( clear_spawn_tile( next, reserved ) ) {
            return true;
        }
    }
    // Keep the original rules for enclosed birth tiles away from vehicles.
    return !beside_vehicle;
}
}
