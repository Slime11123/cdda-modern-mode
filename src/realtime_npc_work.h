#pragma once
#ifndef CATA_SRC_REALTIME_NPC_WORK_H
#define CATA_SRC_REALTIME_NPC_WORK_H

class Character;
class item;
class item_location;
class npc;

namespace realtime
{
// Keep the native name marker for older saves. New orders also identify
// the worker and cannot be claimed by a second NPC with the same name.
void assign_npc_craft( item &project, const Character &worker );
bool npc_craft_assigned( const item &project, const Character &worker );
bool npc_craft_available( const item_location &project, const Character &worker );

// AI choices need an actual carried location, including enclosing pockets.
bool npc_consumable( const npc &who, const item_location &source );
item_location npc_painkiller( npc &who );
} // namespace realtime

#endif // CATA_SRC_REALTIME_NPC_WORK_H
