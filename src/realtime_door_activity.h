#pragma once
#ifndef CATA_SRC_REALTIME_DOOR_ACTIVITY_H
#define CATA_SRC_REALTIME_DOOR_ACTIVITY_H

#include <optional>

#include "activity_actor.h"
#include "coordinates.h"
#include "type_id.h"

class Character;
class JsonValue;
class map;

namespace realtime
{

const activity_id &door_activity_id();
bool walkable_door( map &here, const tripoint_bub_ms &tile );
bool can_reach_door( const Character &who, const map &here, const tripoint_abs_ms &target );
void start_door_interaction( Character &who, map &here, const tripoint_abs_ms &target,
                             std::optional<bool> opening = std::nullopt );
std::unique_ptr<activity_actor> deserialize_door_activity( JsonValue &data );

} // namespace realtime

#endif // CATA_SRC_REALTIME_DOOR_ACTIVITY_H
