#pragma once

#include <algorithm>
#include <array>

#include "coordinates.h"
#include "map_scale_constants.h"

class map;
class Character;
class Creature;
struct ter_t;
struct furn_t;

namespace realtime
{
// The loaded map covering a spectator's sight radius, without loading new regions.
map *active_view_map( const tripoint_abs_ms &eye );

// Match refresh_realtime_sight's sub-tile eye and circular outer edge even
// when the light-derived range exceeds the map radius or grid distances are square.
inline bool in_sight_radius( const tripoint_bub_ms &origin, const std::array<double, 2> &eye,
                             const tripoint_bub_ms &tile, int range )
{
    const double dx = tile.x() - origin.x() + 0.5 - eye[0];
    const double dy = tile.y() - origin.y() + 0.5 - eye[1];
    const int radius = std::min( range, MAX_VIEW_DISTANCE );
    return dx * dx + dy * dy <= radius * radius;
}

// A remote avatar cannot use the primary avatar's cached field of view.
bool sees_tile( const Character &viewer, const map &area, const tripoint_bub_ms &tile );
// An exact visible creature does not authorize revealing the terrain under it.
bool sees_creature_sprite( const Character &viewer, const map &area, const Creature &actor );
// Fixed storage has its own pickup panel, including when it is empty.
bool fixed_pickup_storage( const map &area, const tripoint_bub_ms &tile );
bool fixed_pickup_storage( const ter_t &terrain, const furn_t *furniture, bool continuous );
// A nearby storage fixture may be in sight but below the map lighting threshold.
bool can_inspect_dim_storage( const Character &viewer, const map &area, const tripoint_bub_ms &tile );
bool sees_interaction_tile( const Character &viewer, const map &area, const tripoint_bub_ms &tile );
}
