#pragma once
#ifndef CATA_SRC_FP3D_HUD_H
#define CATA_SRC_FP3D_HUD_H
#if defined(TILES) && defined(ENABLE_FP3D)
#include <array>
#include <chrono>
#include <optional>
#include <string>
#include <vector>
#include "color.h"
#include "fp3d_inventory.h"
#include "realtime_cooperation.h"
#include "fp3d_ui_language.h"
#include "type_id.h"
class avatar;
class map;
class vehicle;
namespace realtime
{
class native_player_simulation;
}
namespace fp3d_targeting
{
struct target;
}
namespace fp3d_hud
{
struct panel_setting {
    const char *option;
    const char *visibility_option;
    const char *label;
    const char *english;
    const char *localized_label() const {
        return fp3d_ui::text( english, label );
    }
};
inline constexpr std::array<panel_setting, 12> panel_settings = {{
        { "FP3D_HUD_MAP_SCALE", "FP3D_HUD_MAP_VISIBLE", "小地图", "Minimap" },
        { "FP3D_HUD_BODY_SCALE", "FP3D_HUD_BODY_VISIBLE", "身体血量", "Body HP" },
        { "FP3D_HUD_EFFECTS_SCALE", "FP3D_HUD_EFFECTS_VISIBLE", "状态效果", "Status Effects" },
        { "FP3D_HUD_COMPASS_SCALE", "FP3D_HUD_COMPASS_VISIBLE", "指南针", "Compass" },
        { "FP3D_HUD_TIME_SCALE", "FP3D_HUD_TIME_VISIBLE", "时间与温度", "Time and Temperature" },
        { "FP3D_HUD_MISSION_SCALE", "FP3D_HUD_MISSION_VISIBLE", "任务目标", "Mission Target" },
        { "FP3D_HUD_STATUS_SCALE", "FP3D_HUD_STATUS_VISIBLE", "生存状态", "Survival Status" },
        { "FP3D_HUD_LOG_SCALE", "FP3D_HUD_LOG_VISIBLE", "消息日志", "Message Log" },
        { "FP3D_HUD_HOTBAR_SCALE", "FP3D_HUD_HOTBAR_VISIBLE", "快捷栏", "Hotbar" },
        { "FP3D_HUD_TARGET_SCALE", "FP3D_HUD_TARGET_VISIBLE", "观察信息", "Target Info" },
        { "FP3D_HUD_ACTIVITY_SCALE", "FP3D_HUD_ACTIVITY_VISIBLE", "行动进度", "Activity Progress" },
        { "FP3D_HUD_VEHICLE_SCALE", "FP3D_HUD_VEHICLE_VISIBLE", "驾驶信息", "Driving Info" }
    }};
// A nonzero offer also releases relative mouse capture while the button is visible.
inline std::uint64_t displayed_work_offer = 0;
enum class command { work_speed, cancel_activity, vehicle_control, vehicle_devices, stop_waiting, wait, wait_five, sleep,
                     vehicle_ascend, vehicle_descend };
bool is_waiting( const avatar &you );
struct activity_view {
    std::string title;
    std::string icon;
    std::optional<float> progress;
    std::string remaining;
    bool can_cancel = false;
    bool sleeping = false;
    realtime::assist_target assisting{};
    std::uint64_t speed_offer = 0;
    bool accelerated = false;
};
std::string format_remaining( std::chrono::milliseconds duration );
const char *personal_activity_title( const std::string &id, bool listening = false );
std::optional<activity_view> activity_status( const avatar &you, map &here );
std::optional<activity_view> room_activity_status( realtime::native_player_simulation &authority,
        const avatar &viewer, map &here );
void set_realtime_activity_time( std::optional<std::chrono::milliseconds> remaining,
                                 int sleep_rate = 1 );
struct vehicle_view {
    std::string name;
    std::string speed;
    std::string cruise;
    float speed_fraction = 0.f;
    std::vector<std::string> status;
    bool controlling = false;
    bool flight_ready = false;
    bool airborne = false;
    std::string flight_label( bool up ) const;
};
std::optional<vehicle_view> vehicle_status( const avatar &you, map &here );
vehicle_view vehicle_status( const avatar &you, map &here, const vehicle &car );
struct data {
    struct message_entry {
        std::string text;
        nc_color color;
    };
    struct status_entry {
        std::string label;
        std::string value;
        float fill;
        unsigned int rgb;
    };
    std::string movement_mode;
    std::string nearby_sound;
    struct body_region {
        std::string label;
        int current = 0;
        int maximum = 0;
        nc_color color;
    };
    std::string status;
    std::string weapon_status;
    bool weapon_empty = false;
    std::vector<std::string> warnings;
    std::string day_time;
    std::string temperature;
    std::string mission;
    std::optional<vehicle_view> driving;
    int active_slot = 0;
    std::optional<float> navigation_heading;
    struct map_marker {
        float heading = 0.0f;
        int distance = 0;
        unsigned char red = 255;
        unsigned char green = 220;
        unsigned char blue = 80;
        char mission_icon = '\0';
        bool tracked = false;
    };
    std::vector<map_marker> map_markers;
    int navigation_distance = 0;
    int navigation_z = 0;
    std::vector<std::string> slots;
    std::vector<fp3d_inventory::slot_icon> hotbar_icons;
    // Independent of the selected shortcut: the actual native wielded item.
    fp3d_inventory::slot_icon held_item_icon;
    // The wielding character's arm strength and the item's loaded weight
    // can change without a change of item ID. Absent on older peers.
    std::optional<bool> held_two_handed;
    std::string weapon_mode;
    std::vector<message_entry> messages;
    std::vector<status_entry> status_entries;
    struct mana_pool {
        int current;
        int maximum;
    };
    std::optional<mana_pool> mana;
    void append_mana( int current, int maximum );
    struct effect_icon {
        std::string tile_id;
        std::string label;
        // HUD-only indicator, independent of the selected tileset.
        static constexpr const char *hostile_id = "hud_hostile_nearby";
        static effect_icon hostile();
        bool is_hostile_alert() const {
            return tile_id == hostile_id;
        }
    };
    std::vector<effect_icon> effect_icons;
    // Head, torso, left/right arm, left/right leg, in front-view anatomical order.
    std::vector<body_region> body_regions;
    std::vector<std::string> expanded;
};
data capture( avatar &you );
data capture_peer( avatar &you );
std::vector<std::string> warning_rows( const data &hud, int columns, bool effects_hidden = false );
std::vector<data::message_entry> message_rows( const std::vector<data::message_entry> &messages,
        int columns, int rows );
std::string area_name( const tripoint_abs_ms &position );
void describe_environment( std::vector<data::message_entry> &lines, const map &here,
                           const tripoint_bub_ms &position );
void describe_tile( std::vector<data::message_entry> &lines, const ter_t &terrain,
                    const furn_t *furniture );
std::vector<data::message_entry> inspect( const avatar &you, const map &here,
        const fp3d_targeting::target &target );
std::string health_text( const avatar &you, const bodypart_id &part );
std::string stamina_text( const avatar &you );
bool navigation_enabled();
void set_navigation_enabled( bool enabled );
}
#endif
#endif
