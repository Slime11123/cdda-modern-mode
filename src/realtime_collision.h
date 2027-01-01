#pragma once
#ifndef CATA_SRC_REALTIME_COLLISION_H
#define CATA_SRC_REALTIME_COLLISION_H

#include <vector>

#include "coords_fwd.h"

class map;
class Character;
class Creature;
class creature_tracker;
class npc;
class vehicle;

namespace realtime
{

struct world_position;

class collision_map
{
    public:
        virtual ~collision_map() = default;
        virtual bool blocks_actor( int x, int y, int z ) const = 0;
        virtual bool blocks_detour( int x, int y, int z ) const {
            return blocks_actor( x, y, z );
        }
};

class native_collision_map : public collision_map
{
    public:
        explicit native_collision_map( const map &here );
        bool blocks_actor( int x, int y, int z ) const override;
        bool can_place_actor( creature_tracker &creatures, const tripoint_abs_ms &tile,
                              double x, double y, const Creature *ignore = nullptr ) const;

    private:
        const map &here;
};

// Conservative stops on contact, with no slide or obstacle damage.
double ground_travel_fraction( world_position from, world_position to,
                               const collision_map &terrain, const std::vector<world_position> &other_actors );
// Two actors taking a synchronized step may turn, but never pass through each other.
double paired_ground_fraction( world_position first, world_position first_end,
                               world_position second, world_position second_end );
bool has_clear_segment( world_position from, world_position to, const collision_map &terrain );
bool within_creature_reach( const Creature &actor, const Creature &target, const map &here,
                            double range = 1.5 );
bool within_interaction_reach( const Character &actor, const Creature &target, const map &here );
inline constexpr int dialogue_range = 4;
bool can_speak_to_npc( const Character &actor, const npc &person, const map &here );
bool npc_available_for_dialogue( const npc &person );
bool can_interact_with_npc( const Character &actor, const npc &person, const map &here );
// Check the actual chassis as well as the map's rounded mount positions.
bool vehicle_blocks_spawn( const map &here, const tripoint_abs_ms &pos );
// A dropped piece of furniture occupies a whole map tile. A harness follows
// its rotated mount and the selected animal vacates its old position.
bool furniture_destination_clear( map &here, const tripoint_bub_ms &site );
bool animal_destination_clear( map &here, const tripoint_bub_ms &site );
bool harness_space_clear( const vehicle &car, int index, const Creature &animal );
bool actors_overlap( world_position a, world_position b );
bool actor_intercepts_segment( world_position from, world_position to, world_position other );
bool actor_overlaps_tile( world_position position, int x, int y, int z );
bool actor_overlaps_tile( world_position position, const tripoint_abs_ms &tile );

} // namespace realtime

#endif // CATA_SRC_REALTIME_COLLISION_H
