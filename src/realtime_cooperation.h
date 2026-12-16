#pragma once
#ifndef CATA_SRC_REALTIME_COOPERATION_H
#define CATA_SRC_REALTIME_COOPERATION_H

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>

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

// The lower bound belongs to the assignment, not each click, swing or helper.
struct work_pace {
    using ms = std::chrono::milliseconds;
    static constexpr ms minimum{ 2000 };
    static constexpr int rate = 10;
    std::uint64_t assignment = 0;
    ms age{};
    ms paid{};
    ms nominal{};

    ms advance( std::uint64_t work, ms delta, int participants, ms duration ) {
        if( assignment != work ) {
            *this = work_pace{};
            assignment = work;
        }
        if( nominal.count() == 0 && duration.count() > 0 ) {
            nominal = paid + duration;
        }
        age += delta;
        ms budget = delta * ( rate * participants );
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

    ms remaining( std::uint64_t work, ms duration, int participants ) const {
        const int speed = rate * participants;
        const ms scaled( ( duration.count() + speed - 1 ) / speed );
        const ms floor = minimum - ( work && assignment == work ? age : ms::zero() );
        return scaled > floor ? scaled : floor;
    }
};

// An activity definition can override the default for its family.
std::optional<bool> assistance_override( const std::string &activity );
}
#endif
