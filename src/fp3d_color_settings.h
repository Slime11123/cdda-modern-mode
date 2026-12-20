#pragma once
#ifndef CATA_SRC_FP3D_COLOR_SETTINGS_H
#define CATA_SRC_FP3D_COLOR_SETTINGS_H
#if defined(TILES) && defined(ENABLE_FP3D)
#include <map>
#include <string>
#include <utility>

class cata_path;
class color_manager;

namespace fp3d_ui
{
// Normal and inverted replacements, indexed by the native palette name.
// Keep edits local until the player explicitly saves them.
using color_overrides = std::map<std::string, std::pair<std::string, std::string>>;
color_overrides read_colors( const color_manager &colors );
bool load_color_template( const color_manager &colors, const cata_path &path, color_overrides &edits );
bool save_colors( color_manager &colors, const cata_path &path, const color_overrides &edits );
}
#endif
#endif
