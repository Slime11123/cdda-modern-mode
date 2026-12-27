#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <unordered_map>

namespace realtime::monster_fall
{
// Values below 16 are reserved for the walk cycle. The authority publishes
// a pose, never a client wall-clock start time or a new gameplay timer.
inline constexpr int first = 16;
inline constexpr int prone = 10;
inline constexpr int rise_frames = 20;
inline constexpr int last = first + prone + rise_frames;
using ms = std::chrono::milliseconds;

struct track {
    ms started;
    ms sampled;
    int frame = first;

    int advance( ms now, ms remaining ) {
        const auto age = std::max<std::int64_t>( 0, ( now - started ).count() );
        const auto left = std::max<std::int64_t>( 1, remaining.count() );
        const auto duration = age + left;
        // Short knocks compress all three phases. Long ones retain a real
        // prone hold, with the final second reserved for the two pushes.
        const auto fall = std::clamp<std::int64_t>( duration / 4, 1, 320 );
        const auto rise = std::clamp<std::int64_t>( duration / 2, 1, 1000 );
        int next = first + prone;
        if( age < fall ) {
            next = first + ( age * prone + fall / 2 ) / fall;
        } else if( left < rise ) {
            next = last - ( left * rise_frames + rise / 2 ) / rise;
        }
        // A renewed knock or a failed native stand check can extend the
        // deadline mid-push. Settle back down without replaying the impact.
        if( frame > first + prone && next < frame ) {
            next = std::max( next, frame - static_cast<int>( ( now - sampled ).count() / 20 + 1 ) );
        }
        sampled = now;
        return frame = next;
    }
};
extern thread_local std::unordered_map<std::uint64_t, track> active;

inline int pose( std::uint64_t id )
{
    const auto it = active.find( id );
    return it == active.end() ? first : it->second.frame;
}
} // namespace realtime::monster_fall
