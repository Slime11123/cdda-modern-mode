#pragma once
#ifndef CATA_SRC_FP3D_REALTIME_SCT_H
#define CATA_SRC_FP3D_REALTIME_SCT_H

#include <algorithm>
#include <chrono>

#include "output.h"

namespace fp3d_realtime_sct
{
// Keep native animation cadence without tying it to the simulation or frame rate.
class clock
{
    public:
        bool advance( scrollingcombattext &text, std::chrono::nanoseconds elapsed )
        {
            if( text.vSCT.empty() ) {
                phase = {};
                return false;
            }
            constexpr auto step = std::chrono::milliseconds( 125 );
            phase += std::min( elapsed, std::chrono::duration_cast<std::chrono::nanoseconds>(
                                   step * ( scrollingcombattext::iMaxSteps + 1 ) ) );
            const bool changed = phase >= step;
            while( phase >= step ) {
                text.advanceAllSteps();
                phase -= step;
            }
            return changed;
        }

        bool reveal_new( scrollingcombattext &text ) const
        {
            bool changed = false;
            for( auto &entry : text.vSCT ) {
                // Native coordinates are invalid until the first animation step.
                if( entry.getStep() == 0 ) {
                    entry.advanceStep();
                    changed = true;
                }
            }
            return changed;
        }

    private:
        std::chrono::nanoseconds phase{};
};
} // namespace fp3d_realtime_sct

#endif // CATA_SRC_FP3D_REALTIME_SCT_H
