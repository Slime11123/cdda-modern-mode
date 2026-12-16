#pragma once
#ifndef CATA_SRC_REALTIME_FIELD_WORK_H
#define CATA_SRC_REALTIME_FIELD_WORK_H

#include "coordinates.h"

class Character;
class item;
class item_location;

namespace realtime
{
bool fish_at( Character &who, const item_location &rod, const tripoint_bub_ms &tile );
void till_at( Character &who, item &tool, const tripoint_bub_ms &tile );
bool chop_logs_at( Character &who, item &tool, const tripoint_bub_ms &tile );
int chop_moves( Character *who, item *tool );
bool cut_planks_at( Character &who, item &tool, const item_location &log, const tripoint_bub_ms &tile );
}
#endif
