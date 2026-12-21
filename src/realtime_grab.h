#pragma once
#ifndef CATA_SRC_REALTIME_GRAB_H
#define CATA_SRC_REALTIME_GRAB_H

#include <string>

#include "creature_tracker.h"
#include "monster.h"

namespace realtime
{
// Two adjacent players can both be grabbed on the same limb. Keep the victim
// alongside the native limb record, using the entity ID saved with the world.
inline std::string grip_key( const bodypart_str_id &limb )
{
    return "realtime_grab_target_" + limb.str();
}

inline void add_grip( monster &source, const Creature &target, const bodypart_str_id &limb )
{
    source.add_grab( limb );
    if( get_creature_tracker().continuous_projection() && target.realtime_entity_id() ) {
        source.set_value( grip_key( limb ), std::to_string( target.realtime_entity_id() ) );
    }
}

inline bool holds_limb( monster &source, const Creature &target, const bodypart_str_id &limb )
{
    if( !source.is_grabbing( limb ) ) {
        return false;
    }
    if( !get_creature_tracker().continuous_projection() ) {
        return true;
    }
    // Saves predating target tracking only have the native limb record.
    const auto *owner = source.maybe_get_value( grip_key( limb ) );
    return !owner || owner->str() == std::to_string( target.realtime_entity_id() );
}
} // namespace realtime

#endif
