#pragma once
#ifndef CATA_SRC_REALTIME_COOPERATION_H
#define CATA_SRC_REALTIME_COOPERATION_H

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include "world_simulation_settings.h"

namespace realtime
{
struct assist_target {
    std::uint64_t entity = 0;
    std::uint64_t work = 0;
};

struct work_status {
    std::string activity;
    std::uint64_t work = 0;
    std::uint64_t helping = 0;
    int participants = 1;
    bool listening = false;
};

struct work_timing {
    int rate = interaction_rate();
    bool instant_short = true;
    // Jobs always use the 50-minute reference day, independent of the world's
    // calendar. Keep work, saved progress and the instant threshold in native ms.
    int reference_day_minutes = world_simulation_settings::default_day_minutes;

    static constexpr work_timing combat() {
        // Reloading ammunition, drawing and casting keep their fixed 10x clock.
        return { 10, false, world_simulation_settings::minutes_per_game_day };
    }

    std::int64_t work_minutes( int participants ) const {
        return std::int64_t( rate ) * participants * world_simulation_settings::minutes_per_game_day;
    }
};

// The lower bound belongs to the assignment, not each click, swing or helper.
struct work_pace {
    using ms = std::chrono::milliseconds;
    static constexpr ms minimum{ 2000 };
    std::uint64_t assignment = 0;
    ms age{};
    ms paid{};
    ms nominal{};

    ms advance( std::uint64_t work, ms delta, int participants, ms duration,
                work_timing timing = {} ) {
        if( assignment != work ) {
            *this = work_pace{};
            assignment = work;
        }
        if( nominal.count() == 0 && duration.count() > 0 ) {
            nominal = paid + duration;
            // Classify the full assignment once. A long job's final seconds
            // must never become a new instant action.
            if( timing.instant_short && age == ms::zero() && nominal < minimum ) {
                age = minimum;
                paid = nominal;
                return nominal;
            }
        }
        age += delta;
        ms budget = delta * timing.work_minutes( participants ) / timing.reference_day_minutes;
        if( age < minimum && nominal.count() > 0 ) {
            // Divide the available budget across the whole minimum interval.
            // Never round up to a final move before the two-second boundary.
            const ms limit = nominal * age.count() / minimum.count();
            if( paid + budget > limit ) {
                budget = limit > paid ? limit - paid : ms::zero();
            }
        }
        paid += budget;
        return budget;
    }

    ms remaining( std::uint64_t work, ms duration, int participants,
                  work_timing timing = {} ) const {
        if( timing.instant_short && duration < minimum &&
            ( !work || assignment != work || age == ms::zero() ) ) {
            return ms::zero();
        }
        const auto speed = timing.work_minutes( participants );
        const ms scaled( ( duration.count() * timing.reference_day_minutes + speed - 1 ) / speed );
        const ms floor = minimum - ( work && assignment == work ? age : ms::zero() );
        return scaled > floor ? scaled : floor;
    }
};

inline std::chrono::milliseconds interaction_delay( std::int64_t moves, int speed )
{
    const auto cost = std::chrono::milliseconds( ( moves * 1000 + speed - 1 ) / speed );
    return work_pace{}.remaining( 0, cost, 1 );
}

// An activity definition can override the default for its family.
std::optional<bool> assistance_override( const std::string &activity );
}
#endif
