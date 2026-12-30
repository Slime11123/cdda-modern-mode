#pragma once
#ifndef CATA_SRC_REALTIME_CORPSE_WORK_H
#define CATA_SRC_REALTIME_CORPSE_WORK_H

#include <string>
#include <vector>

class uilist;
class Character;
class avatar;
class item;

namespace realtime
{
// Bit positions follow butcher_type. Only the authority decides which methods
// can still be selected on this particular corpse.
int butchery_options( Character &who, const item &corpse,
                      std::vector<std::string> *preview = nullptr );
// Two tool descriptions, dissection notes and one progress/time pair per method.
constexpr int butchery_preview_size = 19;
void butchery_menu( uilist &menu, int options, const std::vector<std::string> &preview );
// Two bits per method. Bit 0 is personal empathy, bit 1 a nearby witness.
int butchery_warnings( const Character &who, const item &corpse );
bool corpse_in_use( const item &corpse, const Character *except = nullptr );
void interrupt_corpse_job( avatar &who );
}

#endif // CATA_SRC_REALTIME_CORPSE_WORK_H
