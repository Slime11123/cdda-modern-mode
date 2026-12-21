#pragma once
#ifndef CATA_SRC_FP3D_USE_MENU_H
#define CATA_SRC_FP3D_USE_MENU_H

#include <functional>
#include <map>
#include <cstddef>
#include <string>

#include "item_location.h"

namespace fp3d_modern_ui
{
// An entry point, never an index into the survival menu's tab array.
inline constexpr int use_item_page = -2;
inline constexpr int drop_item_page = -3;
inline constexpr int backpack_page = -4;

struct use_browser {
    bool active = false;
    bool dropping = false;
    bool backpack_only = false;
    bool containers = true;
    std::string search;
    std::map<std::size_t, int> quantities;
};

using use_denial = std::function<std::string( const item_location & )>;
item_location choose_use_item( const use_denial &denial );
drop_locations choose_drop_items( const std::function<bool( const item_location & )> &allowed );
}

#endif // CATA_SRC_FP3D_USE_MENU_H
