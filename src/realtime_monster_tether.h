#pragma once
#ifndef CATA_SRC_REALTIME_MONSTER_TETHER_H
#define CATA_SRC_REALTIME_MONSTER_TETHER_H

#include <cstdint>
#include <optional>
#include <vector>

class Character;
class monster;
class map;

namespace realtime
{
struct monster_tether_ref {
    std::uint64_t target = 0;
    int extension = 0; // per cent, zero to fully taut
    bool tongue = false;
};

// The network only carries a reference to already authorized actors, never
// coordinates or new entities. Positions are those already rendered as actors.
struct monster_tether_line {
    double from_x, from_y, to_x, to_y;
    int z;
    bool tongue;
};

constexpr unsigned monster_tether_limit = 8;
std::optional<monster_tether_ref> seen_monster_tether( const Character &viewer, const map &area,
        const monster &source );
std::vector<monster_tether_line> seen_monster_tethers( const Character &viewer, const map &area );
} // namespace realtime

#endif // CATA_SRC_REALTIME_MONSTER_TETHER_H
