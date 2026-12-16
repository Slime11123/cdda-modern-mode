#pragma once
#ifndef CATA_SRC_DO_TURN_H
#define CATA_SRC_DO_TURN_H

#include <chrono>

/** MAIN GAME LOOP. Returns true if game is over (death, saved, quit, etc.). */
bool do_turn();
void handle_key_blocking_activity();

namespace turn_handler
{
// Release the session only. Modern worlds own death settlement and save retention.
void cleanup_realtime_session();
}

// Realtime turn progression is displayed to two decimal places.
inline constexpr float classic_turn_duration_zero = 0.005f;

inline int classic_turn_moves_elapsed( std::chrono::milliseconds elapsed, float turn_duration )
{
    return turn_duration <= classic_turn_duration_zero ? 0 : elapsed.count() / ( 10.0 * turn_duration );
}

#endif // CATA_SRC_DO_TURN_H
