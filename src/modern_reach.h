#pragma once

#include "modern_throw.h"

namespace modern_reach
{
// Dedicated throws and firearm modes retain their own secondary action.
inline int range( const Character &who, const item_location &held )
{
    if( !held || held->is_gun() || held->has_flag( flag_BOMB ) ||
        held->has_var( "modern_fuse_turns" ) ) {
        return 0;
    }
    const int tiles = held->current_reach_range( who );
    return tiles > 1 ? tiles : 0;
}

// Several wooden spears have NPC_THROWN. Their secondary attack is a thrust,
// while the explicit throw command remains available.
inline bool throw_on_aim( const Character &who, const item_location &held )
{
    return modern_throw::ready( held ) && !range( who, held );
}
} // namespace modern_reach
