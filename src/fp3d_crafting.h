#pragma once
#ifndef CATA_SRC_FP3D_CRAFTING_H
#define CATA_SRC_FP3D_CRAFTING_H
#if defined(TILES) && defined(ENABLE_FP3D)
#include <functional>
#include <set>
#include <string>
#include <vector>
#include <optional>
#include "coordinates.h"
#include "type_id.h"
class avatar;
class inventory;
class item;
class item_location;
class requirement_data;
namespace fp3d_crafting
{
struct entry {
    recipe_id id;
    itype_id result;
    std::string variant;
    std::string name;
    std::string skill;
    int difficulty = 0;
    crafting_category_id category;
    std::string category_name;
};
std::set<recipe_id> craftable( const avatar &you, const std::vector<entry> &recipes, int batch );
entry describe( const recipe_id &id, int difficulty );
std::vector<entry> capture( const avatar &you );
bool is_favorite( const recipe_id &id );
bool set_favorite( const avatar &you, const recipe_id &id, bool favorite );
std::string details( const recipe_id &id );
std::string details( const recipe_id &id, const avatar &crafter, int batch_size = 1 );
struct detail_piece {
    std::string text;
    itype_id icon;
};
struct detail_row {
    std::string text;
    std::vector<detail_piece> alternatives;
};
std::vector<detail_row> details_with_icons( const recipe_id &id, const avatar &crafter,
        int batch_size = 1 );
void append_tool_and_component_rows( std::vector<detail_row> &rows,
                                    const requirement_data &requirements, const inventory &available,
                                    const std::function<bool( const item & )> &filter, int batch_size,
                                    bool restrict_volume );
bool resume( avatar &actor, item_location target, const std::string &tank_key = {} );
bool start( avatar &you, const recipe_id &id, int batch_size, std::string &error,
            std::optional<tripoint_bub_ms> position = std::nullopt, bool repeat = false,
            bool recraft = false );
}
#endif
#endif
