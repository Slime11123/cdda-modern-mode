#include "realtime_scheduler.h"

#include <algorithm>

#include "realtime_session.h"

namespace realtime
{

frame_update fixed_step_scheduler::advance( session_interface &session,
        std::chrono::nanoseconds elapsed, bool paused )
{
    frame_update result;
    if( !paused && elapsed > std::chrono::nanoseconds::zero() ) {
        // Bound elapsed *before* adding a sub-tick carry. Even the largest
        // clock jump can neither overflow the sum nor create a sixth step.
        constexpr std::chrono::nanoseconds frame_budget = max_steps_per_frame * step_duration;
        result.admitted = std::min( elapsed, frame_budget );
        result.dropped = elapsed - result.admitted;
        remainder += result.admitted;
        while( remainder >= step_duration ) {
            session.step( step_duration );
            remainder -= step_duration;
            ++result.steps;
        }
    }
    result.remainder = remainder;
    return result;
}

} // namespace realtime
