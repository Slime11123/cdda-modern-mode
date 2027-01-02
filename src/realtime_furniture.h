#pragma once
#ifndef CATA_SRC_REALTIME_FURNITURE_H
#define CATA_SRC_REALTIME_FURNITURE_H

#include <array>
#include <optional>
#include <vector>

#include "coordinates.h"

class avatar;

namespace realtime
{
// The map owns a single fixture throughout a stride. Draw it relative to
// the walker's continuous pose, without moving storage or invalidating tiles.
struct furniture_offset {
    tripoint_abs_ms tile;
    std::array<float, 2> shift;
};

struct furniture_drag {
    tripoint_abs_ms tile;
    point grip;
    furniture_offset at( double x, double y ) const;
};

std::optional<furniture_drag> dragging_furniture( const avatar &who );
std::vector<furniture_offset> local_furniture_offsets();

bool can_move_furniture( avatar &who, tripoint_bub_ms dest, const tripoint_rel_ms &step,
                         bool pulled = false );
int furniture_move_time( avatar &who, const tripoint_rel_ms &step );
bool move_furniture( avatar &who, const tripoint_rel_ms &step, bool pulled,
                     bool follow = false );
}
#endif
