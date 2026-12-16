#pragma once
#ifndef CATA_SRC_FP3D_MAIN_MENU_BUTTONS_H
#define CATA_SRC_FP3D_MAIN_MENU_BUTTONS_H

#include <cstdint>
#include <vector>

#include "cursesdef.h"

namespace fp3d_menu
{
// Fraction of the starting leftward displacement remaining, with cubic ease-out.
inline int title_slide_remaining( std::int64_t elapsed_ms, int row )
{
    constexpr std::int64_t row_delay = 32;
    constexpr std::int64_t travel_time = 240;
    const std::int64_t t = elapsed_ms - row * row_delay;
    if( t <= 0 ) {
        return 1000;
    }
    if( t >= travel_time ) {
        return 0;
    }
    const std::int64_t rem = travel_time - t;
    const std::int64_t denominator = travel_time * travel_time * travel_time;
    return static_cast<int>( ( rem * rem * rem * 1000 + denominator - 1 ) / denominator );
}

inline int title_slide_x_offset( int remaining, int right_edge )
{
    // Include an extra pixel so the button starts entirely outside the screen.
    return -( ( right_edge + 1 ) * remaining + 999 ) / 1000;
}

struct title_button {
    int x;
    int y;
    int width;
    int height;
    bool selected;
    int slide_remaining = 0;
};

void set_title_buttons( const catacurses::window &w,
                        std::vector<title_button> buttons, int sidebar_cells );
// Link cell geometry is shared with the actual text draw. Input is enabled only
// while the top-level title menu is waiting for an event.
void set_title_link( int x, int y, int width );
void set_title_link_input( bool enabled );
} // namespace fp3d_menu

#endif // CATA_SRC_FP3D_MAIN_MENU_BUTTONS_H
