#pragma once
#ifndef CATA_SRC_FP3D_ROW_TEXT_H
#define CATA_SRC_FP3D_ROW_TEXT_H

#include <string>

class nc_color;
struct ImVec2;

namespace fp3d_menu
{
void draw_row_text( const std::string &value, const nc_color &base, ImVec2 pos, float space,
                    bool lift_dark = true );
}

#endif
