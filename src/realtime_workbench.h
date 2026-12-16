#pragma once
#ifndef CATA_SRC_REALTIME_WORKBENCH_H
#define CATA_SRC_REALTIME_WORKBENCH_H

#include <string>
#include "coordinates.h"

class Character;
class item_location;
class map;
class player_activity;
class vpart_reference;

namespace realtime
{
// A menu stays at its original absolute tile. Never retain a part index or
// a reference to a furniture definition across a live input poll.
std::string workbench_key( const Character &who, map &here, const tripoint_bub_ms &tile,
                           const vpart_reference *expected = nullptr );
bool workbench_project( const Character &who, map &here, const tripoint_bub_ms &tile,
                        const item_location &project );

// Once work starts, a passenger's project follows the cargo mount.
bool bind_craft_bench( const Character &who, map &here, player_activity &job );
bool valid_craft_bench( const Character &who, map &here, const player_activity &job );
} // namespace realtime

#endif // CATA_SRC_REALTIME_WORKBENCH_H
