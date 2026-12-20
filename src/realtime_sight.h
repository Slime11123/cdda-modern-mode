#pragma once

#include "coordinates.h"

class map;
class Character;
class Creature;

namespace realtime
{
// The loaded map covering a spectator's sight radius, without loading new regions.
map *active_view_map( const tripoint_abs_ms &eye );

// A remote avatar cannot use the primary avatar's cached field of view.
bool sees_tile( const Character &viewer, const map &area, const tripoint_bub_ms &tile );
// An exact visible creature does not authorize revealing the terrain under it.
bool sees_creature_sprite( const Character &viewer, const map &area, const Creature &actor );
// Fixed storage has its own pickup panel, including when it is empty.
bool fixed_pickup_storage( const map &area, const tripoint_bub_ms &tile );
// A nearby storage fixture may be in sight but below the map lighting threshold.
bool can_inspect_dim_storage( const Character &viewer, const map &area, const tripoint_bub_ms &tile );
bool sees_interaction_tile( const Character &viewer, const map &area, const tripoint_bub_ms &tile );
}
