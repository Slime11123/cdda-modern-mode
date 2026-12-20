#pragma once
#ifndef CATA_SRC_FP3D_PLAYER_HIT_H
#define CATA_SRC_FP3D_PLAYER_HIT_H

#include <chrono>
#include <cstdint>
#include <map>

namespace fp3d_player_hit
{
using clock = std::chrono::steady_clock;
inline constexpr auto duration = std::chrono::milliseconds( 160 );
inline std::map<std::uint64_t, clock::time_point> flashes;

inline void start( std::uint64_t entity, clock::time_point now = clock::now() )
{
    if( !entity ) {
        return;
    }
    for( auto it = flashes.begin(); it != flashes.end(); ) {
        if( it->second <= now ) {
            it = flashes.erase( it );
        } else {
            ++it;
        }
    }
    flashes[entity] = now + duration;
}

inline bool active( std::uint64_t entity, clock::time_point now = clock::now() )
{
    const auto it = flashes.find( entity );
    return it != flashes.end() && it->second > now;
}
} // namespace fp3d_player_hit
#endif
