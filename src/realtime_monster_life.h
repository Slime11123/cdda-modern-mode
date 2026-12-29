#pragma once
#ifndef CATA_SRC_REALTIME_MONSTER_LIFE_H
#define CATA_SRC_REALTIME_MONSTER_LIFE_H

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "coordinates.h"
#include "memory_fast.h"
#include "realtime_monster_fall.h"

class monster;

namespace realtime::life
{
using clock = std::chrono::steady_clock;
using ms = std::chrono::milliseconds;
inline constexpr int collapse = 4100;
inline constexpr int rise = 4200;
inline constexpr int final_rise = rise + monster_fall::last - monster_fall::first;
inline constexpr ms duration{ 680 };
inline constexpr size_t limit = 128;
inline bool rising( int frame ) {
    return frame >= rise && frame <= final_rise;
}
inline bool falling( int frame ) {
    return frame >= collapse && frame <= collapse + 16;
}
inline bool special( int frame ) {
    return falling( frame ) || rising( frame );
}
inline bool opening( int frame ) {
    return rising( frame ) && frame < rise + 4;
}
inline int select( int frame, bool revive, bool knockdown ) {
    if( rising( frame ) ) {
        if( revive ) {
            return frame;
        }
        frame = monster_fall::first + frame - rise;
    }
    return knockdown ? frame : -1;
}

// Native revival runs before the realtime entity receives its ID. Bind to
// that exact object, never to a square a different creature can occupy.
extern thread_local std::unordered_map<const monster *, weak_ptr_fast<monster>> revived;
inline void mark( const shared_ptr_fast<monster> &who ) {
    for( auto it = revived.begin(); it != revived.end(); ) {
        if( it->second.expired() ) {
            it = revived.erase( it );
        } else {
            ++it;
        }
    }
    revived[who.get()] = who;
}
inline int pose( const monster *who, std::uint64_t id ) {
    const int down = monster_fall::pose( id );
    const auto it = revived.find( who );
    return it != revived.end() && !it->second.expired() ? rise + down - monster_fall::first : down;
}

// A short-lived picture only, never part of the creature tracker or target list.
struct remnant {
    tripoint_abs_ms position;
    std::string type;
    std::uint64_t entity;
    bool left;
    clock::time_point start;
    bool prone = false;
    float offset_x = 0;
    float offset_y = 0;

    int frame( clock::time_point now ) const {
        const auto age = std::chrono::duration_cast<ms>( now - start );
        if( age >= duration || age.count() < 0 ) {
            return -1;
        }
        const int phase = static_cast<int>( age.count() / 40 );
        return collapse + ( prone ? 12 + phase * 4 / 16 : phase );
    }
    bool covers( const tripoint_abs_ms &p, const std::string &item, clock::time_point now ) const {
        return p == position && frame( now ) >= 0 &&
               ( item == "corpse" || item == "corpse_" + type );
    }
};
using queue = std::vector<remnant>;
extern thread_local queue local;
extern thread_local std::uint64_t drawing;
inline void expire( queue &active, clock::time_point now ) {
    active.erase( std::remove_if( active.begin(), active.end(), [&]( const remnant &r ) {
        return r.frame( now ) < 0;
    } ), active.end() );
}
inline void append( queue &active, remnant event ) {
    expire( active, event.start );
    if( active.size() >= limit ) {
        active.erase( active.begin() );
    }
    active.push_back( std::move( event ) );
}
} // namespace realtime::life
#endif
