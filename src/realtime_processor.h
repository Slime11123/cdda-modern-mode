#pragma once
#ifndef CATA_SRC_REALTIME_PROCESSOR_H
#define CATA_SRC_REALTIME_PROCESSOR_H

#include "calendar.h"
#include "coordinates.h"
#include "type_id.h"
#include "item_location.h"

class Character;
class item;
class map;
class player_activity;

namespace realtime
{
enum class processor_action { load, unload, fuel, rake };
enum class heat_processor { none, kiln, firing, rack, smoking };
heat_processor heat_processor_at( const furn_id &fixture );
bool valid_processor_transfer( const player_activity &job, const Character &who, map &here );

bool transfer_processor( Character &who, map &here, const tripoint_bub_ms &tile,
                         processor_action action, const drop_locations &sources = {} );
void processor_do_turn( player_activity *job, Character *who );
void processor_finish( player_activity *job, Character *who );

void bind_processor( player_activity &act, map &here, const tripoint_bub_ms &tile );
bool processor_unchanged( const player_activity &act, const Character &who, map &here );
bool kiln_input( const item &it );
bool stook_input( const item &it );
bool prepare_stook( Character &who, map &here, const tripoint_bub_ms &tile );
time_duration stook_remaining( map &here, const tripoint_bub_ms &tile );
bool firing( const furn_id &fixture );
time_duration firing_remaining( map &here, const tripoint_bub_ms &tile );
bool finish_firing( map &here, const tripoint_bub_ms &tile );
int mill_lot( const item &it );
bool start_mill( map &here, const tripoint_bub_ms &tile );
bool stop_processor( map &here, const tripoint_bub_ms &tile );
bool process_timer( map &here, const tripoint_bub_ms &tile, item &timer );
} // namespace realtime

#endif
