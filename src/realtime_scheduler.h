#pragma once
#ifndef CATA_SRC_REALTIME_SCHEDULER_H
#define CATA_SRC_REALTIME_SCHEDULER_H

#include <chrono>

namespace realtime
{

class session_interface;

// The fixed 50-minute reference day is independent of world settings and sleep.
struct work_clock {
    using ms = std::chrono::milliseconds;
    static constexpr int numerator = 144;
    static constexpr int denominator = 5;

    static constexpr ms at( ms action ) {
        return action * numerator / denominator;
    }
    static constexpr ms elapsed( ms before, ms after ) {
        return at( after ) - at( before );
    }
    static constexpr ms remaining( ms now, ms work ) {
        if( work <= ms::zero() ) {
            return ms::zero();
        }
        return ms( ( ( at( now ) + work ).count() * denominator + numerator - 1 ) / numerator ) - now;
    }
};

struct frame_update {
    int steps = 0;
    std::chrono::nanoseconds dropped = std::chrono::nanoseconds::zero();
    std::chrono::nanoseconds admitted{};
    // Signed time balance. A negative value is time already simulated for an input edge.
    std::chrono::nanoseconds remainder{};
};

// Accumulate simulation time even in a nested menu. Only the outer frame
// may commit the save once both configured intervals have elapsed.
class autosave_schedule
{
    public:
        using seconds = std::chrono::seconds;
        using clock = std::chrono::steady_clock;

        void advance( seconds elapsed ) {
            if( elapsed > seconds::zero() ) {
                accumulated += elapsed;
            }
        }
        bool due( seconds interval, bool wall_interval_met, clock::time_point now ) const {
            return wall_interval_met && interval > seconds::zero() && accumulated >= interval &&
                   now >= retry_after;
        }
        void completed( bool success, clock::time_point now ) {
            if( success ) {
                accumulated = seconds::zero();
                retry_after = clock::time_point::min();
            } else {
                retry_after = now + seconds( 30 );
            }
        }
    private:
        seconds accumulated{ 0 };
        clock::time_point retry_after = clock::time_point::min();
};

class fixed_step_scheduler
{
    public:
        static constexpr std::chrono::milliseconds step_duration{ 50 };
        static constexpr int max_steps_per_frame = 5;

        static constexpr auto input_lead_limit = step_duration / 2;
        frame_update advance( session_interface &session, std::chrono::nanoseconds elapsed, bool paused,
                              bool input_edge = false );
        std::chrono::nanoseconds time_until_input_window() const {
            const auto wait = step_duration - input_lead_limit - remainder;
            return wait.count() > 0 ? wait : std::chrono::nanoseconds::zero();
        }
        std::chrono::nanoseconds time_until_step() const {
            return step_duration - next_lead() - remainder;
        }
        double presentation_fraction() const {
            // Interpolate from the actual publication time, including the
            // extra wait before the next regular deadline after an early step.
            return static_cast<double>( ( remainder + last_lead ).count() ) /
                   ( step_duration + last_lead - next_lead() ).count();
        }

    private:
        std::chrono::nanoseconds remainder{};
        std::chrono::nanoseconds last_lead{};
        // Recover at most 5 ms per step rather than inserting a 75 ms gap
        // immediately after a responsive start.
        std::chrono::nanoseconds next_lead() const {
            constexpr std::chrono::milliseconds recovery{ 5 };
            return last_lead > recovery ? last_lead - recovery : std::chrono::nanoseconds::zero();
        }
};

} // namespace realtime

#endif // CATA_SRC_REALTIME_SCHEDULER_H
