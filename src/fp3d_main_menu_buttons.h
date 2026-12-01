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
                        std::vector<title_button> buttons );
} // namespace fp3d_menu

#endif // CATA_SRC_FP3D_MAIN_MENU_BUTTONS_H
