#pragma once
#ifndef CATA_SRC_REALTIME_CHECKPOINT_H
#define CATA_SRC_REALTIME_CHECKPOINT_H

#include <array>
#include <chrono>
#include <cstdint>
#include <optional>
#include <string>

class JsonObject;
class JsonOut;

namespace realtime
{

struct simulation_tick {
    std::uint64_t value = 0;
};

struct simulation_clock {
    simulation_tick tick;
    std::chrono::milliseconds action_time{ 0 };
    std::chrono::milliseconds calendar_elapsed{ 0 };
};

struct simulation_checkpoint {
    simulation_clock clock;
    std::uint64_t version = 0;
    std::uint64_t last_entity = 0;
    int calendar_remainder = 0;

    bool valid_clock( int day_minutes ) const;
};

struct zone_walk_checkpoint {
    std::string job;
    int x = 0;
    int y = 0;
    int z = 0;
    std::string fertilizer;
    std::string blueprint;
    std::uint64_t vehicle_id = 0;
    std::uint64_t part_id = 0;
};

// Progress within the minimum real-time duration belongs to one assignment.
// The activity record carries the matching ID until the new session binds it.
struct work_pace_checkpoint {
    std::uint64_t assignment = 0;
    int moves_total = 0;
    int age_ms = 0;
    int paid_ms = 0;
    std::int64_t nominal_ms = 0;
};

struct save_checkpoint {
    simulation_checkpoint simulation;
    int day_minutes = 0;
    std::optional<int> last_body_turn;
    std::string activity;
    int activity_moves_left = 0;
    std::int64_t activity_move_credit = 0;
    int craft_elapsed_ms = 0;
    std::optional<work_pace_checkpoint> activity_pace;
    int vehicle_fuel_elapsed_ms = 0;
    std::int64_t next_attack_ms = 0;
    std::int64_t next_escape_ms = 0;
    double distance_since_footstep = 0.0;
    double stamina_effort = 0.0;
    double view_heading = 90.0;
    bool walking_overmap = false;
    std::optional<std::array<int, 3>> local_walk;
    std::uint64_t travel_mount_id = 0;
    std::optional<zone_walk_checkpoint> zone_walk;

    void serialize( JsonOut &out ) const;
    static std::optional<save_checkpoint> load( const JsonObject &data, int day_minutes );
};

} // namespace realtime

#endif // CATA_SRC_REALTIME_CHECKPOINT_H
