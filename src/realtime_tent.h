#pragma once

#include "coordinates.h"

class Character;
class item_location;
class map;

namespace realtime
{
bool pitch_tent( Character &who, map &here, const item_location &kit,
                 const tripoint_rel_ms &direction );
}
