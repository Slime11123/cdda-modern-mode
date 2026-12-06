#pragma once
#ifndef CATA_SRC_FP3D_HORIZONS_BUDGET_H
#define CATA_SRC_FP3D_HORIZONS_BUDGET_H

#include <chrono>

namespace fp3d_horizons
{
// Time slicing only for optional far work. A handoff from the native map
// to the distant mesh always takes priority over replacement LODs.
class far_frame_budget
{
    public:
        using clock = std::chrono::steady_clock;
        using stamp = clock::time_point;

        void begin_frame() {
            published_ = false;
        }

        bool may_capture( stamp now, bool foreground_busy, bool urgent ) const {
            return urgent || !foreground_busy ||
                   ( !published_ && ( !has_optional_capture_ || now - last_optional_capture_ >= std::chrono::milliseconds( 24 ) ) );
        }

        void captured( stamp now, bool urgent ) {
            if( !urgent ) {
                has_optional_capture_ = true;
                last_optional_capture_ = now;
            }
        }

        bool may_publish( stamp now, stamp ready_since, bool foreground_busy, bool urgent ) const {
            // Busy turns keep the existing LOD. Even sustained continuous
            // movement must admit a ready job after this bounded wait.
            return urgent || !foreground_busy ||
                   now - ready_since >= std::chrono::milliseconds( 72 );
        }

        void published() {
            published_ = true;
        }

    private:
        stamp last_optional_capture_{};
        bool has_optional_capture_ = false;
        bool published_ = false;
};
}
#endif
