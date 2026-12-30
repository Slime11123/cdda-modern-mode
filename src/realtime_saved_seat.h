#pragma once

#include <cstdint>
#include <optional>

#include "coordinates.h"

class avatar;
class vehicle;
class map;

namespace realtime
{
// Resolve a second mount hidden by the single-part map cache.
int overlapping_saddle( const vehicle &veh, int index );
bool can_reach_passenger_seat( map &here, const avatar &you, vehicle &veh, int index );
bool board_realtime_passenger( map &here, avatar &you, vehicle &veh, const tripoint_bub_ms &selected );

// A particular boardable part, never an index in a mutable parts vector.
struct saved_seat {
    std::uint64_t chassis = 0;
    std::uint64_t part = 0;
    double forward = 0;
    double right = 0;
    bool valid() const;
};

std::optional<saved_seat> remember_seat( map &area, const avatar &rider );
// Matches an available seat without taking control or displacing any rider.
// The caller must release the seat if the subsequent admission fails.
bool rejoin_seat( map &area, avatar &rider, const saved_seat &saved );
}
