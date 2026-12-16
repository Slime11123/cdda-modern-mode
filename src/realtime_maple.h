#pragma once
#ifndef CATA_SRC_REALTIME_MAPLE_H
#define CATA_SRC_REALTIME_MAPLE_H

#include "calendar.h"
#include "coordinates.h"

class Character;
class item;
class item_location;
class map;
class player_activity;

namespace realtime
{
enum class maple_action { tap, remove, hang, take };

bool start_maple_work( Character &who, map &here, const tripoint_bub_ms &tile,
                       maple_action action, const item_location &tap, const item_location &vessel );
void examine_maple( Character &who, map &here, const tripoint_bub_ms &tile );
void maple_do_turn( player_activity *job, Character *who );
void maple_finish( player_activity *job, Character *who );

// Map actualization and loaded seasonal updates share the clock on the tap.
item *maple_tap_at( map &here, const tripoint_bub_ms &tile );
bool installed_maple_tap( const map &here, const tripoint_bub_ms &tile, const item &it );
int maple_servings( item &tap, time_duration fallback );
void update_maple_sap( map &here, const tripoint_bub_ms &tile, time_duration fallback );
} // namespace realtime

#endif
