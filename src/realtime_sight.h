#pragma once

#include "coordinates.h"

class map;
class Character;

namespace realtime
{
// A remote avatar cannot use the primary avatar's cached field of view.
bool sees_tile( const Character &viewer, const map &area, const tripoint_bub_ms &tile );
// Fixed storage has its own pickup panel, including when it is empty.
bool fixed_pickup_storage( const map &area, const tripoint_bub_ms &tile );
// A nearby storage fixture may be in sight but below the map lighting threshold.
bool can_inspect_dim_storage( const Character &viewer, const map &area, const tripoint_bub_ms &tile );
bool sees_interaction_tile( const Character &viewer, const map &area, const tripoint_bub_ms &tile );
}
