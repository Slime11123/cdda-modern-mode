#pragma once
#ifndef CATA_SRC_FP3D_PLACEMENT_H
#define CATA_SRC_FP3D_PLACEMENT_H

#include <string>
#include <vector>
#include "coordinates.h"

class avatar;
class map;
union SDL_Event;

namespace fp3d_inventory
{
struct placement_tile {
    tripoint_abs_ms position;
    std::string name;
    int stacks;
    bool cargo;
};

std::vector<placement_tile> placement_tiles( const avatar &who, map &here,
        bool inventory_sources = false );
}

namespace fp3d_compositor
{
// Temporary modal input and, in 3D, a render override independent of the saved camera.
void set_placement_picker( bool active );
bool placement_input_active();
bool placement_input_owns( const SDL_Event &event, unsigned window_id );
bool placement_view_ready();
}
#endif
