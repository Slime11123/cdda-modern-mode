#pragma once
#ifndef CATA_SRC_FP3D_MODERN_UI_H
#define CATA_SRC_FP3D_MODERN_UI_H
#if defined(TILES) && defined(ENABLE_FP3D)
#include "fp3d_abilities.h"
#include "fp3d_inventory.h"
#include "realtime_item_work.h"
#include "realtime_reading.h"
#include "realtime_gunmod.h"
#include <cstdint>
#include <memory>
#include <string>
#include <variant>
namespace cataimgui
{
class window;
}
namespace fp3d_modern_ui
{
inline constexpr int held_item_page = -5;
struct map_note_edit {
    tripoint_abs_omt position;
    std::string text;
};
struct map_travel {
    tripoint_abs_omt destination;
    std::uint64_t chassis_id = 0;
};
struct recipe_favorite {
    recipe_id id;
    bool favorite;
};
struct self_treatment {
    item_location supply;
    bodypart_str_id part;
};
struct browse_device {
    item_location device;
};
struct study_book {
    item_location book;
    item_location device;
    realtime::reading_goal goal = realtime::reading_goal::once;
};
struct gunmod_install {
    item_location mod;
    item_location gun;
    int method;
    realtime::gunmod_offer shown;
};
using realtime_operation = std::variant<fp3d_inventory::operation, map_note_edit, map_travel,
      recipe_favorite, fp3d_abilities::ability_request, self_treatment, study_book, browse_device,
      realtime::container_unload, realtime::liquid_pour, realtime::open_seal,
      realtime::device_job, gunmod_install>;
std::unique_ptr<cataimgui::window> create( avatar &you, map &here, int scale_percent = 0,
        bool nearby = false, int initial_page = -1, item_location initial_use = {},
        std::optional<tripoint_abs_ms> pickup_target = std::nullopt,
        std::optional<tripoint_abs_ms> crafting_position = std::nullopt );
std::unique_ptr<cataimgui::window> open_realtime( avatar &you, map &here, int page,
        std::optional<tripoint_abs_ms> pickup_target = std::nullopt, bool nearby = false,
        bool cargo_only = false );
bool close_realtime_popup( cataimgui::window &menu );
std::optional<realtime_operation> take_realtime_operation( cataimgui::window &menu );
void update_realtime( cataimgui::window &menu, bool busy, bool refresh,
                      std::optional<std::string> feedback,
                      std::optional<tripoint_abs_ms> cargo_position = std::nullopt );
int scale_percent();
bool transfer_pending();
bool take_resume();
void clear_resume();
// Returns an owned request. The drawing callback never executes gameplay.
std::optional<fp3d_inventory::operation> show( avatar &you, map &here, bool nearby = false,
        int initial_page = -1, std::optional<tripoint_abs_ms> pickup_target = std::nullopt,
        std::optional<tripoint_abs_ms> crafting_position = std::nullopt, bool thinking = false );
// Whether the active local world has Magiclysm enabled. Guests use their
// synchronized room mod list in the peer view before opening the panel.
bool magiclysm_enabled();
}
#endif
#endif
