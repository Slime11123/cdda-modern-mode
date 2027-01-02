#pragma once
#ifndef CATA_SRC_REALTIME_MONSTER_MOTION_H
#define CATA_SRC_REALTIME_MONSTER_MOTION_H

#include "coordinates.h"
#include "safe_reference.h"
#include "type_id.h"

class Creature;
class monster;
class vehicle;

namespace realtime
{
// Keep the exact obstacle and the attacker's origin across the windup.
// A moving map window must not redirect a strike to a replacement object.
struct monster_bash {
    tripoint_abs_ms origin;
    tripoint_abs_ms site;
    ter_id terrain;
    furn_id furniture;
    bool heavy;
    // Fixed appliances are represented by a vehicle, not furniture.
    safe_reference<vehicle> appliance;
    int part = -1;

    bool interrupted( const monster &who ) const;
    void resolve( monster &who ) const;
};

// The native distant LUNGE supplies movement, not a hit or a move into the victim's cell.
constexpr int lunge_approach_steps( int cells_to_victim ) {
    return cells_to_victim <= 1 ? 0 : cells_to_victim >= 3 ? 2 : 1;
}
bool begin_native_lunge( monster &source, const Creature &target );
// For the authority's native push contest only. Never targets a player.
bool begin_crowd_displacement( monster &victim, const tripoint_rel_ms &direction,
                               int knockdown_turns );
bool begin_crowd_chain( monster &front, monster &tail, const tripoint_rel_ms &direction,
                        int tail_knockdown_turns, monster *third = nullptr );
// Signed lever arm in tiles perpendicular to the native shove.
void set_shove_turn( vehicle &veh, double lever );
// Sources are filtered by the native blast routine. Adds motion, not damage.
bool begin_death_blast_recoil( Creature &victim, const tripoint_abs_ms &origin, float force );
} // namespace realtime

#endif // CATA_SRC_REALTIME_MONSTER_MOTION_H
