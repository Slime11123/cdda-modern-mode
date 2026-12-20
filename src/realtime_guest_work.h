#pragma once
#ifndef CATA_SRC_REALTIME_GUEST_WORK_H
#define CATA_SRC_REALTIME_GUEST_WORK_H

#include <cstdint>
#include <optional>
#include <string>

#include "coordinates.h"

namespace realtime
{
// Host-only companion to the native activity in a guest save. No endpoint,
// helper membership or client-supplied timing survives a reconnect.
struct guest_work_checkpoint {
    int character = 0;
    std::uint64_t assignment = 0;
    std::string activity;
    int moves_left = 0;
    int moves_total = 0;
    int age_ms = 0;
    int paid_ms = 0;
    int partial_ms = 0;
    std::int64_t credit = 0;
    // Resume confirmed destinations or the exact pending load, never keys or waypoints.
    std::optional<tripoint_abs_omt> walking_to = std::nullopt;
    // Item locations can only be resolved after attaching the owner in the correct region.
    std::string loot_walk = {};
};
}

#endif // CATA_SRC_REALTIME_GUEST_WORK_H
