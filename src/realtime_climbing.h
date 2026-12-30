#pragma once
#ifndef CATA_SRC_REALTIME_CLIMBING_H
#define CATA_SRC_REALTIME_CLIMBING_H

#include <string_view>
#include "coordinates.h"
#include "type_id.h"

class avatar;
class Character;
class map;

namespace realtime
{
inline int pipe_direction( std::string_view id )
{
    if( id == "t_gutter_downspout" || id == "t_vitrified_downspout" ) {
        return 1;
    }
    if( id == "t_gutter_drop" || id == "t_vitrified_gutter_drop" ) {
        return -1;
    }
    return 0;
}

inline int climbing_moves( int difficulty )
{
    return difficulty > 5 ? 0 : 50 + difficulty * 100;
}

// A down staircase without a return stair on the storey below it.
bool broken_stair_landing( const map &area, const tripoint_bub_ms &p );

// Negative cost denotes a slip. Charge the magnitude even on failure.
int obstacle_cost( const avatar &who, const tripoint_bub_ms &target );
bool offers_glide( const Character &who );
void launch_glide( Character &who, map &area, const tripoint_bub_ms &target, bool live );

// Shared with native climbing. These functions do not move the active camera.
float climb_slip_chance( const avatar &who, climbing_aid_id aid, bool show_messages );
void apply_fall_impact( map &area, Character &who, const tripoint_bub_ms &where, int height );
}
#endif
