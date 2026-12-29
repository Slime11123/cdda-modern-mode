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
    clamp, surge, dive, thrust, mechanical, lunge,
    acid_spray, scream, discharge, detonate, shoot, cast_spell,
    revive, empower, spore_burst, bloom, roots, sprout, barricade, ingest,
    divide_body, fuse, feed, morph, disappear, teleport, takeoff, summon,
    rally, mimic, whistle, rattle, broadcast, searchlight, photo, heal, operate,
    dynamo, throw_arc, pull_field, mind_wave, haze, dazzle, drain, dance, web,
    corrosive_cut, shock_charge, deploy, sludge, conceal, zombie_voice, count
};
inline constexpr int span = last - first + 1;
inline constexpr int zombie_last = first + ( grab + 1 ) * span - 1;
inline constexpr int maximum = first + span * count - 1;

inline constexpr int special_first = first + acid_spray * span;

// Instant casts and armed drones do not spend a normal windup. Their
// cosmetic track must never manufacture a cooldown or delay a decision.
struct flash {
    std::chrono::milliseconds start;
    int action;
    int tick;
    bool full_cycle = false;
};
inline auto &flashes()
{
    static thread_local std::unordered_map<std::uint64_t, flash> tracks;
    return tracks;
}

inline void advance_flashes( std::chrono::milliseconds now )
{
    auto &tracks = flashes();
    for( auto it = tracks.begin(); it != tracks.end(); ) {
        auto &track = it->second;
        const auto elapsed = ( now - track.start ).count();
        if( elapsed < 0 || elapsed >= ( track.full_cycle ? 750 : 450 ) ||
            ( !track.full_cycle && track.tick < impact ) ) {
            it = tracks.erase( it );
        } else {
            track.tick = ( track.full_cycle ? first : impact ) + static_cast<int>( elapsed / 15 );
            ++it;
        }
    }
}

// Some native abilities resolve without a target or a windup. Use a visual
// clock only. Frequent ambient calls must not restart the first frame.
inline void play_instant( std::uint64_t id, int action, std::chrono::milliseconds now )
{
    if( !id || action < 0 || action >= count ) {
        return;
    }
    auto &tracks = flashes();
    const auto old = tracks.find( id );
    const bool cycle = action >= revive || action < acid_spray;
    if( old != tracks.end() && cycle && old->second.action == action ) {
        return;
    }
    tracks[id] = { now, action, cycle ? first : impact, cycle };
}

inline int pose( std::uint64_t id )
{
    const auto &tracks = flashes();
    if( !tracks.empty() ) {
        const auto active = tracks.find( id );
        if( active != tracks.end() ) {
            return active->second.action * span + active->second.tick;
        }
    }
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
