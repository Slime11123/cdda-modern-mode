#pragma once
#ifndef CATA_SRC_FP3D_SAVE_PREVIEW_H
#define CATA_SRC_FP3D_SAVE_PREVIEW_H
#if defined(TILES) && defined(ENABLE_FP3D)
#include <array>
#include <optional>
#include <string>
#include <utility>
#include <vector>
#include "sdl_wrappers.h"
#include "worldfactory.h"
#include "world_simulation_settings.h"
namespace fp3d_save_preview
{
// Character availability controls loading, independently of the world mode.
inline bool is_realtime_world( const WORLD &world )
{
    return world.simulation_settings().mode == world_simulation_mode::modern_realtime;
}

inline bool matches_save_mode( const std::optional<world_simulation_mode> filter,
                               const WORLD &world )
{
    return !filter || *filter == world.simulation_settings().mode;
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

// Only public display data belongs in a room preview. No save paths or game state.
struct room_preview {
    std::string world;
    std::string character;
    std::string last_played;
    int days = -1;
    std::array<std::string, 4> difficulty;
    std::vector<std::string> mods;
    int width = 0;
    int height = 0;
    std::string pixels;

    std::string encode() const;
    static std::optional<room_preview> decode( const std::string &data );
    SDL_Texture_Ptr texture() const;
    void draw_details() const;
};
room_preview for_room( const WORLD &world, const std::optional<save_t> &save );

// Auxiliary presentation files never affect the success of a native game save.
void record();
std::optional<std::pair<std::string, save_t>> browse( const std::string &world = "" );
}
#endif
#endif
