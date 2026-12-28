#pragma once
#ifndef CATA_SRC_FP3D_PANEL_INPUT_H
#define CATA_SRC_FP3D_PANEL_INPUT_H

#include <string>

#include "action.h"
#include "fp3d_compositor.h"

namespace fp3d_input
{
inline constexpr char inventory_panel[] = "FP3D_INVENTORY";

// Translate only world input. A command returned by the survival menu can
// still explicitly select ACTION_INVENTORY for the classic inventory.
inline void route_world_inventory( std::string &action )
{
    if( action == action_ident( ACTION_INVENTORY ) && fp3d_compositor::uses_hud() &&
        fp3d_compositor::survival_menu_available() ) {
        action = inventory_panel;
    }
}
}

#endif
