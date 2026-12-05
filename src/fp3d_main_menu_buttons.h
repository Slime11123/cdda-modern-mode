#pragma once
#ifndef CATA_SRC_FP3D_MAIN_MENU_BUTTONS_H
#define CATA_SRC_FP3D_MAIN_MENU_BUTTONS_H

#include <vector>

#include "cursesdef.h"

namespace fp3d_menu
{
struct title_button {
    int x;
    int y;
    int width;
    int height;
    bool selected;
};

void set_title_buttons( const catacurses::window &w,
                        std::vector<title_button> buttons, int sidebar_cells );
// Link cell geometry is shared with the actual text draw. Input is enabled only
// while the top-level title menu is waiting for an event.
void set_title_link( int x, int y, int width );
void set_title_link_input( bool enabled );
} // namespace fp3d_menu

#endif // CATA_SRC_FP3D_MAIN_MENU_BUTTONS_H
