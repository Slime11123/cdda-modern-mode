#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <string>

#include "fp3d_ui_language.h"
#include "realtime_cooperation.h"

class Character;
class player_activity;

namespace fp3d_workout
{
bool can_resume( const player_activity &paused, const player_activity &request, const Character &who );

// Keep nominal seconds in activity data and the existing wire protocol. Both
// menus advertise the wall time spent doing that work in a live session.
struct duration_option {
    int seconds;
    std::string english;
    std::string chinese;

    explicit duration_option( int nominal ) : seconds( nominal ) {
        const auto time = realtime::work_pace{}.remaining( 0, std::chrono::seconds( nominal ), 1 );
        const auto tenths = ( time.count() + 99 ) / 100;
        const auto label = std::to_string( tenths / 10 ) +
                           ( tenths % 10 ? "." + std::to_string( tenths % 10 ) : "" );
        english = label + " real seconds";
        chinese = "现实 " + label + " 秒";
    }

    const char *label() const {
        return fp3d_ui::text( english.c_str(), chinese.c_str() );
    }
};

inline const std::array<duration_option, 3> &durations()
{
    // Dropdown entries retain pointers for the full lifetime of the menu.
    static int rate = realtime::interaction_rate();
    static std::array<duration_option, 3> options = {
        duration_option( 30 ), duration_option( 60 ), duration_option( 120 )
    };
    if( rate != realtime::interaction_rate() ) {
        rate = realtime::interaction_rate();
        options = { duration_option( 30 ), duration_option( 60 ), duration_option( 120 ) };
    }
    return options;
}

inline bool valid_choice( int intensity, int seconds )
{
    if( intensity < 1 || intensity > 4 ) {
        return false;
    }
    return std::any_of( durations().begin(), durations().end(), [seconds]( const auto &option ) {
        return seconds == option.seconds;
    } );
}
} // namespace fp3d_workout
