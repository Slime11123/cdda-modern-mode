#pragma once
#ifndef CATA_SRC_FP3D_QUICK_MENU_H
#define CATA_SRC_FP3D_QUICK_MENU_H
#if defined(TILES) && defined(ENABLE_FP3D)
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include "point.h"
#include "sdl_wrappers.h"
#include "action.h"
namespace cataimgui
{
class window;
}
struct uilist_entry;
namespace fp3d_quick_menu
{
struct entry {
    const char *label;
    const char *description;
    action_id action;
    const char *command;
    bool enabled = true;
    bool visible = true;
    std::uint64_t switch_target = 0;
    int amount = 0;
    std::string item_icon_id = {};
};
entry assist_entry( bool stop );
// The realtime Q wheel fits the held item, auto attack and optional spells on one page.
inline constexpr int realtime_slots = 10;
inline constexpr char auto_attack_command[] = "FP3D_REALTIME_AUTO_ATTACK";
entry auto_attack_entry();
const char *toggle_auto_attack();
std::vector<entry> realtime_entries( bool magiclysm );
std::unique_ptr<cataimgui::window> create_context( const std::vector<entry> &choices,
        const std::string &heading, int scale_percent, int slots_per_page = 8 );
std::optional<entry> context_choice( cataimgui::window &menu );
std::array<entry, 8> entries();
std::vector<entry> entries( bool include_character_actions );
// Clockwise sectors start at twelve o'clock. The centre and exterior have no sector.
int sector_at( float x, float y, float inner_radius, float outer_radius, int count = 8 );
std::unique_ptr<cataimgui::window> create( int scale_percent = 100 );
std::unique_ptr<cataimgui::window> create( const std::array<entry, 8> &choices,
        const std::string &heading, int scale_percent = 100 );
// Drawing/selection only; the caller dispatches the returned native request.
std::optional<entry> show();
std::optional<entry> show( const std::array<entry, 8> &choices, const std::string &heading );
std::optional<entry> show_context( const std::vector<entry> &choices, const std::string &heading,
                                   int slots_per_page = 8 );
// Preserve native menu return values; cancellation returns to the caller's parent.
std::unique_ptr<cataimgui::window> create_paged( const std::vector<uilist_entry> &choices,
        const std::string &heading, int scale_percent = 100, int page = 0 );
std::optional<int> show_paged( const std::vector<uilist_entry> &choices,
                             const std::string &heading, int &page );
// Cursor-anchored list; all actions are returned to the native dispatcher.
std::unique_ptr<cataimgui::window> create_dropdown( const std::vector<entry> &choices,
        const point &anchor, int scale_percent = 100, const std::string &summary = {} );
std::unique_ptr<cataimgui::window> create_quantity_dropdown( const entry &confirm, int limit,
        const point &anchor, int scale_percent, const std::string &summary );
std::unique_ptr<cataimgui::window> create_angle_dropdown( const entry &confirm,
        const point &anchor, int scale_percent );
std::unique_ptr<cataimgui::window> create_fuel_dropdown( const entry &confirm, int limit,
        int price, const point &anchor, int scale_percent, const std::string &summary );
std::unique_ptr<cataimgui::window> create_money_dropdown( const entry &confirm, int limit,
        const point &anchor, int scale_percent );
// Change availability without discarding a pending click on another row.
// As with entry, the replacement description must outlive the menu.
void set_dropdown_available( cataimgui::window &menu, const char *command, bool enabled,
                             const char *description );
std::optional<entry> take_dropdown_choice( cataimgui::window &menu );
std::optional<entry> show_dropdown( const std::vector<entry> &choices, const point &anchor );
}
#endif
#endif
