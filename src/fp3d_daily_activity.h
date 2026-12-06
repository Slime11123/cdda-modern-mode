#pragma once
#ifndef CATA_SRC_FP3D_DAILY_ACTIVITY_H
#define CATA_SRC_FP3D_DAILY_ACTIVITY_H

#include <optional>
#include <string_view>

#include "fp3d_player_actions.h"

namespace fp3d_player_model
{

// An activity ID must be the active native task, not a menu selection. The
// multi-vehicle activities only dispatch tickets; the resulting ACT_VEHICLE
// is the actual on-site work (never animate the worker en route).
inline std::optional<activity_action> daily_activity( std::string_view id, bool low_vehicle_part )
{
    using action = activity_action;
    if( id == "ACT_FIRSTAID" ) {
        return action::bandage;
    }
    if( id == "ACT_READ" ) {
        return action::read;
    }
    if( id == "ACT_VEHICLE" ) {
        return low_vehicle_part ? action::kneeling_work : action::standing_work;
    }
    if( id == "ACT_LOCKPICK" ) {
        return action::lockpick;
    }
    if( id == "ACT_PRYING" ) {
        return action::pry;
    }
    if( id == "ACT_FISH" ) {
        return action::fish;
    }
    if( id == "ACT_START_FIRE" ) {
        return action::start_fire;
    }
    if( id == "ACT_WASH" ) {
        return action::wash;
    }
    return std::nullopt;
}

} // namespace fp3d_player_model

#endif // CATA_SRC_FP3D_DAILY_ACTIVITY_H
