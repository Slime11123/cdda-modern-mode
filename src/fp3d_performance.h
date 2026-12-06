#pragma once
#ifndef CATA_SRC_FP3D_PERFORMANCE_H
#define CATA_SRC_FP3D_PERFORMANCE_H

#include <array>
#include <cstdint>

namespace fp3d_performance
{
inline constexpr std::array<int, 10> frame_limits{ 0, 30, 40, 60, 75, 90, 120, 144, 165, 240 };

inline constexpr std::uint64_t frame_period_ns( int fps )
{
    return fps > 0 ? ( 1'000'000'000ull + fps - 1 ) / fps : 0;
}
// In sync, let the swapchain pace full-rate play. A user cap below the
// monitor rate still applies. Without sync, auto follows the active monitor.
inline constexpr std::uint64_t world_frame_period_ns( int cap, std::uint64_t refresh_millihz,
        bool synced )
{
    if( !refresh_millihz ) {
        refresh_millihz = 60'000;
    }
    if( synced && ( cap <= 0 || static_cast<std::uint64_t>( cap ) * 1'000 >= refresh_millihz ) ) {
        return 0;
    }
    return cap > 0 ? frame_period_ns( cap ) :
           ( 1'000'000'000'000ull + refresh_millihz - 1 ) / refresh_millihz;
}

class frame_deadline
{
    public:
        bool admit( std::uint64_t now, std::uint64_t period ) {
            if( !period ) {
                *this = {};
                return true;
            }
            if( period != period_ ) {
                period_ = period;
                next_ = now + period;
                return true;
            }
            if( now < next_ ) {
                return false;
            }
            // Absorb small input-poll jitter without accumulating phase
            // drift. A slow render/turn starts a new phase; don't catch up
            // by queuing closely spaced frames after a stall.
            next_ = ( now - next_ <= period / 4 ? next_ : now ) + period;
            return true;
        }
    private:
        std::uint64_t period_ = 0;
        std::uint64_t next_ = 0;
};

// Old forced redraws keep long native actions visible. In 3D they may
// request a snapshot, but shouldn't run another frame just after a present.
inline constexpr bool turn_redraw_due( std::uint64_t now, std::uint64_t last_frame,
                                      int cap, std::uint64_t refresh_millihz, bool synced )
{
    const auto configured = world_frame_period_ns( cap, refresh_millihz, false );
    const auto display = world_frame_period_ns( 0, refresh_millihz, false );
    const auto minimum = synced && display > configured ? display : configured;
    return !last_frame || now - last_frame >= minimum;
}

class world_redraw_request
{
    public:
        void request() {
            pending_ = true;
        }
        void satisfied() {
            pending_ = false;
        }
        bool consume() {
            const bool was_pending = pending_;
            satisfied();
            return was_pending;
        }

    private:
        bool pending_ = false;
};

} // namespace fp3d_performance

#endif // CATA_SRC_FP3D_PERFORMANCE_H
