#pragma once
#ifndef CATA_SRC_REALTIME_FURNITURE_H
#define CATA_SRC_REALTIME_FURNITURE_H

#include "coordinates.h"

class avatar;

namespace realtime
{
bool can_move_furniture( avatar &who, tripoint_bub_ms dest, const tripoint_rel_ms &step,
                         bool pulled = false );
int furniture_move_time( avatar &who, const tripoint_rel_ms &step );
bool move_furniture( avatar &who, const tripoint_rel_ms &step, bool pulled );
}
#endif
