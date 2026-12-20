#pragma once
#ifndef CATA_SRC_REALTIME_PLAYER_STATUS_CLOCK_H
#define CATA_SRC_REALTIME_PLAYER_STATUS_CLOCK_H

#include <algorithm>
#include <chrono>
#include <cstdint>

#include "calendar.h"

class Character;
class Creature;

namespace realtime
{
// Accumulated per avatar, including partial recovery intervals across saves and rate changes.
inline constexpr char health_seconds_key[] = "realtime_health_seconds";
std::int64_t health_seconds( const Character &who );
void decay_drug_modifiers( Character &who, int ticks );
void check_drug_overdose( Character &who );

// Only set while the authority processes one active player for one second. Other
// creatures, instant applications and classic turns keep their native clocks.
struct player_effect_step {
    const Creature *player = nullptr;
    int rate = 1;
    std::int64_t end = 0;
};
inline thread_local player_effect_step active_effect_step;

// 50-minute-day balance for metabolism. Never use the current world's day length.
inline constexpr std::int64_t status_time_num = 144;
inline constexpr std::int64_t status_time_den = 5;

inline time_point player_status_time( std::chrono::seconds elapsed )
{
    const std::int64_t limit = to_turn<std::int64_t>( calendar::turn_max );
    const auto seconds = std::min<std::int64_t>( elapsed.count(),
                         limit * status_time_den / status_time_num );
    return time_point::from_turn( static_cast<int>( seconds * status_time_num / status_time_den ) );
}

// Effect ticks in the native once-per-second status pass run on raw action seconds.
inline time_point player_status_effect_time( const time_point &status )
{
    const auto n = to_turn<std::int64_t>( status );
    return time_point::from_turn( static_cast<int>( ( n * status_time_den +
                                  status_time_num - 1 ) / status_time_num ) );
}
} // namespace realtime

#endif // CATA_SRC_REALTIME_PLAYER_STATUS_CLOCK_H
