#pragma once
#ifndef CATA_SRC_FP3D_DEBRIS_H
#define CATA_SRC_FP3D_DEBRIS_H

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

#include "coordinates.h"

class map;

namespace fp3d_debris
{
using clock = std::chrono::steady_clock;
inline constexpr auto duration = std::chrono::milliseconds( 720 );
inline constexpr size_t limit = 48;
struct burst {
    tripoint_abs_ms pos;
    std::string tile;
    std::uint64_t serial;
    clock::time_point created;
    bool shake = false;
};
using queue = std::deque<burst>;
extern thread_local queue local;

inline void expire( queue &events, clock::time_point now ) {
    while( !events.empty() && events.front().created + duration <= now ) {
        events.pop_front();
    }
}
inline void append( queue &events, const burst &fx ) {
    expire( events, fx.created );
    // Destruction can bash through several stages of one object on one tick.
    if( std::any_of( events.rbegin(), events.rend(), [&]( const burst &e ) {
        return e.pos == fx.pos && e.shake == fx.shake && fx.created - e.created < std::chrono::milliseconds( 75 );
    } ) ) {
        return;
    }
    if( events.size() >= limit ) {
        events.pop_front();
    }
    events.push_back( fx );
}

struct door_shift {
    tripoint_abs_ms pos;
    std::string tile;
    int dx;
};
using shifts = std::vector<door_shift>;
shifts prepare( queue &events, clock::time_point now, float size, bool demo = false );
inline int shift( const shifts &doors, const tripoint_abs_ms &pos, const std::string &tile ) {
    for( const auto &door : doors ) {
        if( door.pos == pos && door.tile == tile ) {
            return door.dx;
        }
    }
    return 0;
}

void broken( const map &here, const tripoint_bub_ms &p, const std::string &tile, bool shake = false );
bool pending_after( int viewer, int z, std::uint64_t last_impact );
void reset();
} // namespace fp3d_debris
#endif
