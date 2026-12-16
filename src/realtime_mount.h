#pragma once
#ifndef CATA_SRC_REALTIME_MOUNT_H
#define CATA_SRC_REALTIME_MOUNT_H

#include "coordinates.h"

class Character;
class map;
class creature_tracker;
class monster;
class player_activity;

namespace realtime
{
// Additional clearance shared by path planning and the rider's swept motion.
bool mount_blocked( const Character &rider, const map &here, const tripoint_bub_ms &tile );

// The NPC can still be en route. Only resolve the original living animal.
monster *mount_search_target( player_activity &job, const creature_tracker &creatures );
} // namespace realtime

#endif // CATA_SRC_REALTIME_MOUNT_H
