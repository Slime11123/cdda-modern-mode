#pragma once
#include "flag.h"
#include "item.h"
#include "item_location.h"

namespace modern_throw
{
inline bool supported( const item &it )
{
    // Most melee items receive automatic thrown damage at load time. Only
    // intercept the fire controls for dedicated throwing weapons and bombs.
    const auto id = it.typeId();
    return !it.is_gun() && ( it.has_flag( flag_BOMB ) || it.has_flag( flag_NPC_THROW_NOW ) ||
                            it.has_flag( flag_NPC_THROWN ) || it.has_flag( flag_TANGLE ) ||
                            it.has_var( "modern_fuse_turns" ) || id.str() == "rock" || id.str() == "pebble" ||
                            id.str() == "molotov" || id.str() == "lawn_dart" || id.str() == "weighted_dart" ||
                            id.str() == "disc_golf" || id.str() == "frisbee" || id.str().rfind( "throwing_", 0 ) == 0 ||
                            it.has_flag( flag_id( "JAVELIN" ) ) );
}

inline bool ready( const item_location &held )
{
    return held && supported( *held );
}

// Constant horizontal velocity, vertical velocity chosen to land at t=1.
inline float height( float distance, float t )
{
    return .06f + ( 1.f - t ) * ( 1.25f + distance * t );
}

// Set by the local camera controller, including a remote player's HUD.
inline int preview_range = 0;
}
