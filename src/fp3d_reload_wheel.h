#pragma once
#ifndef CATA_SRC_FP3D_RELOAD_WHEEL_H
#define CATA_SRC_FP3D_RELOAD_WHEEL_H

#include <optional>
#include <string>
#include <vector>
#include "fp3d_quick_menu.h"
#include "item_location.h"
#include "type_id.h"

class avatar;
class map;

namespace fp3d_reload_wheel
{
// Peers receive labels and item IDs for display. The authority resolves a
// fresh inventory source for the selected sector when the player confirms.
struct offer {
    item_location target;
    std::vector<itype_id> types;
    std::vector<std::string> labels;
    bool start( avatar &you, const map &here, size_t index, bool realtime ) const;
};

offer collect( avatar &you, const map &here );
bool quick_reload( avatar &you, const map &here, bool realtime );
const char *heading();
std::vector<fp3d_quick_menu::entry> entries( const std::vector<std::string> &labels,
        const std::vector<itype_id> &types );
std::optional<size_t> choose( const offer &options );
} // namespace fp3d_reload_wheel
#endif
