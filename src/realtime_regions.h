#pragma once

#include <memory>
#include <map>
#include <vector>
#include "coordinates.h"

class game;
class map;
class Character;
class avatar;
class character_id;

namespace realtime
{
// A null lease means that the main reality bubble already covers the whole view.
std::shared_ptr<map> region_for( map &primary, const tripoint_abs_ms &center );
const std::map<int, avatar *> &online_guests();
// Committed player regions only. Temporary visibility and stair probes never tick.
const std::vector<std::shared_ptr<map>> &active_regions();
avatar *guest_at( const tripoint_abs_ms &pos );
Character *remote_passenger( const character_id &id );
void load_region_npcs( game &owner );
bool monster_region_active( const tripoint_abs_ms &pos );
void spawn_region_hordes();
bool guest_watches_spawn( const tripoint_abs_ms &pos );
bool spawn_in_region( const map &area, const tripoint_abs_sm &pos, bool entering );
bool region_in_use( const tripoint_abs_omt &quad );
bool is_guest_region( const map &area );
bool owns_submap( const map &area, const tripoint_abs_sm &pos );
void refresh_region( map &area );
// Temporary multi-level view of a remote vehicle, sharing the same submaps.
std::shared_ptr<map> vehicle_column( map &area );
}
