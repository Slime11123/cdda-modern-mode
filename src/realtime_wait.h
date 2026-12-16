#pragma once
#ifndef CATA_SRC_REALTIME_WAIT_H
#define CATA_SRC_REALTIME_WAIT_H

#include <optional>

#include "calendar.h"

namespace realtime
{
// A fixed duration starts when the player confirms. A clock target belongs
// to the occurrence shown when the menu opened, never to the following day.
inline std::optional<time_duration> wait_duration( time_duration offered, bool clock_target,
        time_point opened, time_point confirmed )
{
    if( !clock_target ) {
        return offered;
    }
    const time_point deadline = opened + offered;
    if( confirmed < opened || deadline <= confirmed ) {
        return std::nullopt;
    }
    return deadline - confirmed;
}
} // namespace realtime
#endif
