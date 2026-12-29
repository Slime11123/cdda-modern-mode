#pragma once
#ifndef CATA_SRC_REALTIME_EVOLUTION_H
#define CATA_SRC_REALTIME_EVOLUTION_H

#include <chrono>
#include <cstdint>
#include <string>

class monster;

namespace realtime::evolution
{
using clock = std::chrono::steady_clock;
inline constexpr int steps = 52;
inline constexpr int first = 5000;
inline constexpr auto duration = std::chrono::milliseconds( steps * 50 );
inline bool layer( int frame ) {
    return frame >= first && frame < first + 2 * steps;
}

struct transition {
    std::string from;
    clock::time_point start{};
    int frame( clock::time_point now ) const {
        if( from.empty() || now < start || now - start >= duration ) {
            return -1;
        }
        return first + static_cast<int>( std::chrono::duration_cast<std::chrono::milliseconds>(
                                            now - start ).count() / 50 );
    }
};

// Only wrap live growth actions. Loading, ordinary polymorphs, spawning and
// disguises must never produce a transition. One action can skip several forms.
class watch
{
    public:
        explicit watch( const monster &subject );
        ~watch();
        watch( const watch & ) = delete;
        watch &operator=( const watch & ) = delete;
    private:
        const monster &who;
        std::uint64_t id = 0;
        std::string before;
        bool seen = false;
};

void clear();
bool advance();
const transition *lookup( std::uint64_t id, const std::string &current, bool local );
} // namespace realtime::evolution
#endif
