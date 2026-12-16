#pragma once
#ifndef CATA_SRC_REALTIME_ELEVATOR_H
#define CATA_SRC_REALTIME_ELEVATOR_H

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <vector>

#include "coordinates.h"

class avatar;
class map;
class vehicle;

namespace realtime
{
// One live floor picker. Only absolute sites and revisions survive an input wait.
class elevator_session
{
    public:
        static std::optional<elevator_session> open( avatar &who, map &here,
                const tripoint_abs_ms &panel );
        bool available() const;
        bool serves( int z ) const {
            return stops.count( z ) != 0;
        }
        bool travel( int z );

    private:
        struct stop {
            tripoint_abs_ms panel;
            int rotation;
            std::vector<tripoint_abs_ms> deck;
            std::vector<std::uint64_t> revisions;
        };
        elevator_session( avatar &who, map &here, const tripoint_abs_ms &panel );
        bool intact( const stop &floor ) const;
        avatar &passenger;
        map &area;
        tripoint_abs_ms origin;
        tripoint_abs_ms control;
        std::map<int, stop> stops;
};

// Rigid quarter turns about the centre of a map tile, including sub-tile offsets.
std::array<double, 2> rotate_elevator_offset( std::array<double, 2> offset, int turns );
std::set<tripoint_abs_ms> elevator_footprint( const vehicle &veh );
bool move_elevator_vehicle( map &here, vehicle &veh, const tripoint_abs_ms &anchor, int turns );
} // namespace realtime

#endif // CATA_SRC_REALTIME_ELEVATOR_H
