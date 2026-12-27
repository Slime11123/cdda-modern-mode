#include "realtime_collision.h"

#include <cmath>
#include <vector>

#include "character.h"
#include "coordinates.h"
#include "creature_tracker.h"
#include "map.h"
#include "npc.h"
#include "realtime_session.h"
#include "type_id.h"

namespace realtime
{

bool within_interaction_reach( const Character &actor, const Creature &person, const map &here )
{
    return !actor.in_sleep_state() && within_creature_reach( actor, person, here );
}

bool within_creature_reach( const Creature &actor, const Creature &person, const map &here,
                            double range )
{
    if( actor.is_dead_state() || person.is_dead_state() ||
        actor.posz() != person.posz() || !here.inbounds( person.pos_abs() ) ) {
        return false;
    }
    const auto position = []( const Creature &who ) {
        const auto &offset = who.realtime_tile_position();
        return world_position{ who.pos_abs().x() + offset[0], who.pos_abs().y() + offset[1],
                               who.posz() };
    };
    const world_position from = position( actor );
    const world_position to = position( person );
    return std::hypot( to.x - from.x, to.y - from.y ) <= range &&
           has_clear_segment( from, to, native_collision_map( here ) );
}

bool npc_available_for_dialogue( const npc &person )
{
    // Tactical retreat does not necessarily change a follower's attitude.
    static const efftype_id fleeing( "npc_run_away" );
    static const efftype_id escaping_fire( "npc_fire_bad" );
    return !person.is_dead_state() && !person.is_enemy() && !person.in_sleep_state() &&
           !person.has_effect( fleeing ) && ( person.in_vehicle || !person.has_effect( escaping_fire ) );
}

bool can_speak_to_npc( const Character &actor, const npc &person, const map &here )
{
    // Speech and counter trade require sight, not a walkable path through the window.
    return !actor.is_dead_state() && !actor.in_sleep_state() && !actor.is_blind() &&
           actor.posz() == person.posz() && here.inbounds( person.pos_abs() ) &&
           square_dist( actor.pos_abs(), person.pos_abs() ) <= dialogue_range &&
           npc_available_for_dialogue( person ) && actor.sees( here, person );
}

bool can_interact_with_npc( const Character &actor, const npc &person, const map &here )
{
    return !actor.is_blind() && npc_available_for_dialogue( person ) &&
           within_interaction_reach( actor, person, here ) && actor.sees( here, person );
}

bool actor_overlaps_tile( world_position position, const tripoint_abs_ms &tile )
{
    return actor_overlaps_tile( position, tile.x(), tile.y(), tile.z() );
}

native_collision_map::native_collision_map( const map &here ) : here( here ) {}

bool native_collision_map::blocks_actor( int x, int y, int z ) const
{
    const tripoint_bub_ms tile = here.get_bub( tripoint_abs_ms( x, y, z ) );
    return !here.inbounds( tile ) || !here.passable( tile );
}

bool native_collision_map::can_place_actor( creature_tracker &creatures,
        const tripoint_abs_ms &tile, double x, double y, const Creature *ignore ) const
{
    const world_position center{ tile.x() + x, tile.y() + y, tile.z() };
    // A body can protrude across either edge, including from a diagonal cell.
    // Inspect every projected occupant, even when the center tile looks empty.
    std::vector<Creature *> occupants;
    for( int dy = -1; dy <= 1; ++dy ) {
        for( int dx = -1; dx <= 1; ++dx ) {
            const auto cell = tile + point( dx, dy );
            if( actor_overlaps_tile( center, cell ) && blocks_actor( cell.x(), cell.y(), cell.z() ) ) {
                return false;
            }
            creatures.projected_occupants( cell, occupants );
            for( const Creature *other : occupants ) {
                const auto &offset = other->realtime_tile_position();
                const world_position body{ cell.x() + offset[0], cell.y() + offset[1], cell.z() };
                if( other != ignore && actors_overlap( center, body ) ) {
                    return false;
                }
            }
        }
    }
    return true;
}

} // namespace realtime
