#pragma once
#ifndef CATA_SRC_REALTIME_VAT_H
#define CATA_SRC_REALTIME_VAT_H

#include "coordinates.h"

class Character;
class item;
class item_location;
class map;
class player_activity;

namespace realtime
{
bool vat_allows_draw( const map &here, const tripoint_bub_ms &tile, const item &stack );
void examine_vat( Character &who, map &here, const tripoint_bub_ms &tile );

// Manual work consumes action time. The sealed batch ages on the world calendar.
int vat_load_limit( const Character &who, map &here, const tripoint_bub_ms &tile,
                    const item_location &source );
// Negative if this is not a sealed batch.
int vat_minutes_remaining( const Character &who, map &here, const tripoint_bub_ms &tile );
bool start_vat_load( Character &who, map &here, const tripoint_bub_ms &tile,
                     const item_location &source, int amount, bool seal );
bool seal_vat( Character &who, map &here, const tripoint_bub_ms &tile );
bool start_vat_finish( Character &who, map &here, const tripoint_bub_ms &tile );
int digester_days_ready( const item &batch );
bool collect_digester_gas( Character &who, map &here, const tripoint_bub_ms &tile );

void vat_do_turn( player_activity *job, Character *who );
void vat_finish( player_activity *job, Character *who );
} // namespace realtime

#endif
