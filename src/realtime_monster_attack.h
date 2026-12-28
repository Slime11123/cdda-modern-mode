#pragma once

#include "realtime_creature_progress.h"
#include "realtime_monster_fall.h"

namespace realtime::monster_attack
{
// Share the walk/fall mesh cache, but never interpret an ordinary cooldown as a swing.
inline constexpr int first = monster_fall::last + 1;
inline constexpr int impact = first + 20;
inline constexpr int last = impact + 30;

// A compact pose code lets guests follow the actual special, not infer it from
// the visible species. No target, special name or hidden identity is transmitted.
enum style : int {
    smash, bite, rake, grab, ram, sting, lash, kick, peck, pounce,
    clamp, surge, dive, thrust, mechanical, lunge, count
};
inline constexpr int span = last - first + 1;
inline constexpr int zombie_last = first + ( grab + 1 ) * span - 1;
inline constexpr int maximum = first + span * count - 1;

inline int pose( std::uint64_t id )
{
    const auto it = creature_progress::actions.find( id );
    if( it == creature_progress::actions.end() ) {
        return -1;
    }
    const auto &s = it->second;
    if( s.attack_style < 0 || s.attack_style >= count ) {
        return -1;
    }
    const int tick = s.windup ? first + static_cast<int>( s.fraction * ( impact - first ) ) :
                     impact + static_cast<int>( s.fraction * ( last - impact ) + .5f );
    return s.attack_style * span + tick;
}
} // namespace realtime::monster_attack
