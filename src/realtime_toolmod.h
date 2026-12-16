#pragma once
#ifndef CATA_SRC_REALTIME_TOOLMOD_H
#define CATA_SRC_REALTIME_TOOLMOD_H

class Character;
class item_location;
class player_activity;

namespace realtime
{
bool toolmod_available( const Character &who, const item_location &tool, const item_location &mod );
bool start_toolmod( Character &who, const item_location &tool, const item_location &mod,
                    bool permanent );
bool valid_toolmod( const Character &who, const player_activity &job );
} // namespace realtime

#endif // CATA_SRC_REALTIME_TOOLMOD_H
