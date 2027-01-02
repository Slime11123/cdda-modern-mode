#pragma once
#ifndef CATA_SRC_FP3D_INVENTORY_H
#define CATA_SRC_FP3D_INVENTORY_H
#if defined(TILES) && defined(ENABLE_FP3D)
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>
#include "action.h"
#include "coordinates.h"
#include "item_location.h"
#include "safe_reference.h"
#include "type_id.h"
#include "npc_orders.h"
class avatar;
class item;
class map;
class vehicle;
class JsonObject;
class JsonOut;
namespace realtime
{
struct cabin_cargo;
struct liquid_pour;
}
namespace fp3d_inventory
{
struct entry {
    item_location location;
    std::string name;
    std::string group;
    bool nearby = false;
    bool equipped = false;
    int category = 0;
    float volume_l = 0;
    float weight_kg = 0;
    bool corpse_busy = false;
};
struct group {
    std::string name;
    item_location container;
    float capacity_l = 0;
    float used_l = 0;
    bool nearby = false;
    std::vector<size_t> entries;
    std::optional<tripoint_abs_ms> tile;
    bool vehicle = false;
    float capacity_kg = 0;
    float used_kg = 0;
    float max_length_cm = 0;
    bool sealed = false;
    int pocket_index = -1;
    std::string source_sprite;
};
struct model {
    std::vector<entry> entries;
    std::vector<group> groups;
};
// A live targeted panel may survive many simulation steps. Bind the storage
// itself, while allowing its contents to change after each transfer.
class pickup_site
{
    public:
        pickup_site( map &here, const tripoint_bub_ms &p,
                     std::optional<bool> cargo = std::nullopt );
        bool matches( const map &here ) const;
    private:
        tripoint_abs_ms position;
        ter_id terrain;
        furn_id furniture;
        std::uint64_t revision = 0;
        safe_reference<vehicle> chassis;
        std::optional<safe_reference<item>> loose_container;
        std::uint64_t cargo_part = 0;
        bool has_cargo = false;
        bool bind_cargo = true;
};
using pickup_source_key = std::pair<tripoint_abs_ms, bool>; // position and cargo (not ground)
std::optional<size_t> pickup_source_group( const model &view, const pickup_source_key &source );
struct placement_receipt {
    pickup_source_key source;
    pickup_site site;
    bool moved = false;
    bool completed = false;
    std::optional<pickup_source_key> focus( const map &here, const model &view ) const;
};
// Only the move actor for this displayed source sets the ephemeral receipt.
bool recording_placement();
void record_placement( bool completed );
bool storage_furniture( const map &here, const tripoint_bub_ms &p );
struct slot_icon {
    std::string id;
    std::string variant;
};
model capture( avatar &you, map &here,
               std::optional<tripoint_abs_ms> nearby_target = std::nullopt,
               bool pickup_view = false, bool cargo_only = false );
// Read-only details remain available while another survivor works on the corpse.
bool inspectable( const item_location &location, const avatar &you, const map &here );
bool accessible( const item_location &location, const avatar &you, const map &here );
std::vector<std::pair<std::string, realtime::liquid_pour>> pour_options(
    avatar &you, map &here, const model &view, const item_location &selected, size_t limit = SIZE_MAX );
// Local map destinations are separate from the transmitted container list.
void append_map_pours( avatar &you, map &here, const model &view, const item_location &selected,
                       std::vector<std::pair<std::string, realtime::liquid_pour>> &containers,
                       std::vector<std::pair<std::string, realtime::liquid_pour>> &ground );
enum class operation_kind { pickup, drop, wield, wear, takeoff, use, insert, place, native, follower_order, squad_order, craft, completed, disassemble, stow };
bool can_start_disassembly( const item &object );
bool start_disassembly( avatar &viewer, map &here, const item_location &loc,
                        int requested, int shown );
struct operation {
    operation_kind kind = operation_kind::pickup;
    drop_locations items;
    item_location destination;
    action_id native_action = ACTION_NULL;
    recipe_id crafting_recipe;
    int crafting_batch = 1;
    std::optional<tripoint_abs_ms> crafting_position;
    std::optional<int> tracking_mission;
    std::optional<int> talking_npc_id;
    std::optional<npc_orders::kind> follower_command;
    std::optional<construction_group_str_id> construction_group;
    int hotbar_slot = -1;
    std::optional<tripoint_abs_ms> destination_tile;
    bool to_vehicle = false;
    int destination_pocket = -1;
    std::string use_method;
    bool activate_relic = false;
    bool best_effort = false;
    bool strict_destination = false;
    bool repeat_crafting = false;
    std::shared_ptr<placement_receipt> pickup_focus;
};
// Validate an in-cabin placement against the displayed destination before
// translating it to the current native vehicle tile.
bool follow_cabin_cargo( operation &action, const realtime::cabin_cargo &cargo,
                         const tripoint_abs_ms &displayed, const avatar &you, const map &here );
struct use_option {
    std::string method;
    std::string name;
    std::string description;
    bool enabled = false;
    bool relic = false;
};
bool is_deployment( const operation &request );
bool is_single_repair( const operation &request );
bool is_realtime_native_use( const operation &request );
inline constexpr char mend_from_inventory[] = "fp3d_mend_from_inventory";
inline constexpr char eject_cell[] = "fp3d_eject_cell";
inline constexpr char wash_selected[] = "fp3d_wash_selected";
inline constexpr char purify_selected[] = "fp3d_purify_selected";
int untreated_water( item_location vessel, const avatar &who, const map &here );
bool purify( avatar &who, map &here, item_location tablets, item_location vessel,
             std::string &feedback );
bool removable_cell( const item_location &device, avatar &who, const map &here );
bool remove_cell( item_location device, avatar &who, const map &here );
bool wash_one( item_location target, avatar &who, const map &here );
inline constexpr char reload_from_inventory[] = "fp3d_reload_from_inventory";
std::vector<item_location> realtime_reload_targets( const item_location &source, avatar &you,
        const map &here );
bool start_realtime_inventory_reload( const operation &request, avatar &you, const map &here );
std::vector<use_option> use_options( const item_location &location, const avatar &you, const map &here,
                                     bool realtime = false );
void assign_slot( int index, item_location item );
std::optional<operation> select_slot( int index, avatar &you, bool select_immediately = true );
std::string wield_realtime( const operation &action, avatar &you, const map &here );
std::string change_realtime_attire( const operation &action, avatar &you, const map &here );
int active_slot();
void clear_slots();
void save_slots( const avatar &you, JsonOut &json );
void load_slots( avatar &you, const JsonObject &data );
std::vector<std::string> slot_names( avatar &you );
std::vector<slot_icon> slot_icons( avatar &you, bool respect_display_options = true );
bool can_insert( const operation &action, avatar &you, const map &here, std::string &error );
bool execute( const operation &action, avatar &you, map &here, std::string *error = nullptr );
void stage( operation action );
bool pending();
recipe_id take_craft_recipe();
construction_group_str_id take_construction_group();
std::optional<int> take_talking_npc_id();
void clear_pending();
bool execute_pending( avatar &you, map &here, std::string *error = nullptr );
}
#endif
#endif
