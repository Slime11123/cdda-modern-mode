#pragma once
#ifndef CATA_SRC_REALTIME_PLAYER_STATUS_CLOCK_H
#define CATA_SRC_REALTIME_PLAYER_STATUS_CLOCK_H

#include <algorithm>
#include <chrono>
#include <cstdint>

#include "calendar.h"

namespace realtime
{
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
