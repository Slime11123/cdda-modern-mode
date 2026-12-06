#pragma once
#ifndef CATA_SRC_FP3D_DOOR_ACTIVITY_H
#define CATA_SRC_FP3D_DOOR_ACTIVITY_H

#if defined(TILES) && defined(ENABLE_FP3D)
#include <string>

#include "mapdata.h"
#include "veh_type.h"
#include "vehicle.h"

namespace fp3d_door_activity
{
template<class Definition>
bool map_door( const Definition &definition )
{
    const std::string &id = definition.id.str();
    // Some open/locked doors and walkable fence gates omit DOOR. Match the
    // concrete transition endpoints, not an unrelated object on the same tile.
    return definition.has_flag( ter_furn_flag::TFLAG_DOOR ) ||
           definition.has_flag( ter_furn_flag::TFLAG_BARRICADABLE_DOOR ) ||
           definition.has_flag( ter_furn_flag::TFLAG_BARRICADABLE_DOOR_REINFORCED ) ||
           definition.has_flag( ter_furn_flag::TFLAG_BARRICADABLE_DOOR_DAMAGED ) ||
           id.find( "_door" ) != std::string::npos || id.find( "_gate" ) != std::string::npos;
}

inline bool is_vehicle_door( const vehicle_part &part )
{
    return part.info().has_flag( VPFLAG_OPENABLE ) && part.info().has_flag( "DOOR" );
}

// open_all_at may select a curtain first and still open a door on that mount.
inline int closed_vehicle_door( const vehicle &veh, int index, bool all_at_mount )
{
    const vehicle_part &part = veh.part( index );
    if( !part.open && is_vehicle_door( part ) ) {
        return index;
    }
    if( all_at_mount ) {
        for( const int other : veh.parts_at_relative( part.mount, true, true ) ) {
            const vehicle_part &candidate = veh.part( other );
            if( !candidate.open && is_vehicle_door( candidate ) ) {
                return other;
            }
        }
    }
    return -1;
}
} // namespace fp3d_door_activity
#endif // TILES && ENABLE_FP3D

#endif // CATA_SRC_FP3D_DOOR_ACTIVITY_H
