#pragma once
#ifndef CATA_SRC_REALTIME_CORPSE_WORK_H
#define CATA_SRC_REALTIME_CORPSE_WORK_H

#include <array>
#include <string>
#include <vector>

#include "item_location.h"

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

// One count per butchery method, then pulping, then the number of distinct corpses.
constexpr int pulp_slot = 8;
using corpse_counts = std::array<int, pulp_slot + 2>;
struct corpse_offer {
    item_location target;
    int methods;
};
struct corpse_batch {
    std::vector<corpse_offer> offers;
    corpse_counts tile{};
    corpse_counts nearby{};
};
corpse_batch nearby_corpses( avatar &who, const tripoint_abs_ms &focus, bool pulp_only = false );
void batch_butchery_menu( uilist &menu, const corpse_counts &counts );
bool start_corpse_batch( avatar &who, const corpse_batch &batch, const tripoint_abs_ms &focus,
                         bool nearby, int method );
}

#endif // CATA_SRC_REALTIME_CORPSE_WORK_H
