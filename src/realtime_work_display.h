#pragma once
#ifndef CATA_SRC_REALTIME_WORK_DISPLAY_H
#define CATA_SRC_REALTIME_WORK_DISPLAY_H

#include <chrono>
#include <cstdint>
#include <string>

class Character;
class recipe;

namespace realtime
{
bool show_work_time();
// Format time already paid on the wall clock, without applying the rate again.
std::string real_seconds( std::chrono::milliseconds time );
// Anaesthesia follows the calendar. Preview at normal speed, before any group sleep boost.
std::string operation_time_text( std::int64_t moves );
std::string work_time_text( std::int64_t moves, double speed = 100, bool whole_turns = true );
std::string craft_time_text( const Character &who, const recipe &rec, int batch );
}

#endif
