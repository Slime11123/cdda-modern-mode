#pragma once

class avatar;
class Creature;
class field_entry;

namespace realtime
{
// The caller scopes the active map and tracker to the viewer's region.
constexpr int dangerous_proximity = 5;
Creature *nearby_hostile( avatar &viewer, int distance = dangerous_proximity );
field_entry *dangerous_field( avatar &viewer );
}
