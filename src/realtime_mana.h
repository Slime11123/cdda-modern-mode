#pragma once
#ifndef CATA_SRC_REALTIME_MANA_H
#define CATA_SRC_REALTIME_MANA_H

#include "flag.h"
#include "itype.h"

namespace realtime
{
// An empty wand has a magazine well, not an ammo pocket. Inspect the
// declared tool ammo rather than the ammo currently inside its pockets.
inline bool mana_wand( const itype &type )
{
    return type.tool && type.tool->ammo_id.count( ammotype( "crystallized_mana" ) ) &&
           !type.has_flag( flag_id( "NO_RELOAD" ) );
}

inline bool mana_crystal( const itype &type )
{
    return type.magazine && type.magazine->type.count( ammotype( "crystallized_mana" ) ) &&
           !type.has_flag( flag_id( "NO_RELOAD" ) );
}
} // namespace realtime
#endif
