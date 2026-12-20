#pragma once
#ifndef CATA_SRC_FP3D_MENU_PRELOAD_H
#define CATA_SRC_FP3D_MENU_PRELOAD_H

#include "map_scale_constants.h"

namespace fp3d_menu
{
// place_player_overmap loads an 11x11 submap square centered on the
// north-west submap of an overmap tile. Its 2x2 quads span [-3, 2].
struct scene_preload {
    static constexpr int first = -( ( HALF_MAPSIZE + 1 ) / 2 );
    static constexpr int last = ( MAPSIZE - 1 - HALF_MAPSIZE ) / 2;
    static constexpr int width = last - first + 1;
    static constexpr int count = width * width;

    // First resolve the destination, then generate at most one quad per
    // published frame. Absolute deadlines avoid drift on slow renderers.
    static constexpr bool due( unsigned elapsed_ms, int completed ) {
        return completed < count && elapsed_ms >= 400u + 200u * completed;
    }
};
} // namespace fp3d_menu

#endif // CATA_SRC_FP3D_MENU_PRELOAD_H
