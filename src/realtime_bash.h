#pragma once
#ifndef CATA_SRC_REALTIME_BASH_H
#define CATA_SRC_REALTIME_BASH_H

#include "coords_fwd.h"

class avatar;
class creature_tracker;
class map;

namespace realtime
{
bool start_object_bash( avatar &who, map &here, creature_tracker &creatures,
                        const tripoint_bub_ms &tile, bool repeat = true );
void advance_object_bash( avatar &who, map &here, creature_tracker &creatures, int moves );
} // namespace realtime

#endif // CATA_SRC_REALTIME_BASH_H
