#pragma once
#ifndef CATA_SRC_REALTIME_ACHIEVEMENTS_H
#define CATA_SRC_REALTIME_ACHIEVEMENTS_H

#include <string>
#include <vector>
#include "coordinates.h"

namespace cata { class event; }
class avatar;
class map;
namespace realtime
{
void start_guest_progress( avatar &who );
void checkpoint_guest_progress( avatar &who );
void forget_guest_progress( const avatar *who );
void guest_event( const avatar &who, const cata::event &event );
void guest_moved( avatar &who, const map &area, const tripoint_abs_ms &from );
std::vector<std::string> earned_achievements( const avatar &who );
}
#endif
