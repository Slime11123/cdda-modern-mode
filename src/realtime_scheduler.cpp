#include "realtime_scheduler.h"

#include <algorithm>

#include "realtime_session.h"

namespace realtime
{

frame_update fixed_step_scheduler::advance( session_interface &session,
        std::chrono::nanoseconds elapsed, bool paused, bool input_edge )
{
    frame_update result;
    if( !paused && elapsed > std::chrono::nanoseconds::zero() ) {
        // Bound elapsed *before* adding a sub-tick carry. Even the largest
        // clock jump can neither overflow the sum nor create a sixth step.
        constexpr std::chrono::nanoseconds frame_budget = max_steps_per_frame * step_duration;
        result.admitted = std::min( elapsed, frame_budget );
        result.dropped = elapsed - result.admitted;
        remainder += result.admitted;
        // A fresh input can bring one existing deadline forward by at most
        // half a step. Always charge the full step, including on the early
        // path. A late frame already consumes its input on the first step.
        while( time_until_step().count() <= 0 ||
               ( input_edge && !result.steps && time_until_input_window().count() == 0 ) ) {
            last_lead = time_until_step().count() <= 0 ? next_lead() : step_duration - remainder;
            session.step( step_duration );
            remainder -= step_duration;
            ++result.steps;
        }
    }
    result.remainder = remainder;
    return result;
}

} // namespace realtime
