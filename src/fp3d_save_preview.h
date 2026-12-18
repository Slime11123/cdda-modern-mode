#pragma once
#ifndef CATA_SRC_FP3D_SAVE_PREVIEW_H
#define CATA_SRC_FP3D_SAVE_PREVIEW_H
#if defined(TILES) && defined(ENABLE_FP3D)
#include <optional>
#include <string>
#include <utility>
#include "worldfactory.h"
#include "world_simulation_settings.h"
namespace fp3d_save_preview
{
// Unfiltered browsing includes empty worlds so they remain manageable.
inline bool matches_save_mode( const std::optional<world_simulation_mode> filter,
                               world_simulation_mode mode, bool has_save )
{
    return !filter || ( has_save && *filter == mode );
}

enum class world_action {
    load, manage_world, create_character, load_template, random_character
};
struct world_selection {
    world_action action;
    std::string world;
    std::optional<save_t> save;
};
std::optional<world_selection> browse_worlds( const std::string &preferred_world );

// Auxiliary presentation files never affect the success of a native game save.
void record();
std::optional<std::pair<std::string, save_t>> browse( const std::string &world = "" );
}
#endif
#endif
