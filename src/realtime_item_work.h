#pragma once
#ifndef CATA_SRC_REALTIME_ITEM_WORK_H
#define CATA_SRC_REALTIME_ITEM_WORK_H

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "coordinates.h"
#include "item_location.h"
#include "type_id.h"

class avatar;
class Character;
class map;
class item;
class item_pocket;
class repair_item_actor;
class player_activity;
class vehicle;
struct liquid_dest_opt;
enum efile_action : int;

int container_stack_unload_cost( const Character &who, const item &stack, const item *previous );

namespace realtime
{
// The stock completion effects enumerate all carried phones, and choose a
// random laptop for the advanced option. Bind both sets before the job starts.
struct phone_batch {
    std::vector<item_location> phones;
    std::vector<item_location> laptops;
    item_location program;
};
phone_batch recovery_options( avatar &who, bool advanced );
bool start_recovery( avatar &who, const phone_batch &offer, bool advanced );
bool valid_recovery( avatar &who );
// Empty for a dose that needs no tools. No value if a required tool is unavailable.
std::optional<std::vector<item_location>> dose_tools( Character &who, const item &dose );
bool can_start_infusion( avatar &who, const item_location &bag );
bool start_infusion( avatar &who, const item_location &bag );
void continue_hauling( Character &who, map &here, const tripoint_bub_ms &origin );
bool zone_tool_supports( const activity_id &order, const item &tool, const Character &who );
int cable_reel_moves( int length );
// Keep a live operation bound to one incarnation of a fixed storage tile.
std::uint64_t storage_revision( const map &here, const tripoint_bub_ms &tile );
std::string storage_fixture_key( const map &here, const tripoint_bub_ms &tile );
// Empty if out of reach. Map sites stay fixed, onboard sites follow the cargo part.
std::string container_work_site( const Character &who, const item_location &loc );
std::string disassembly_cargo_site( const Character &who, const item_location &loc );
// Smallest number of units whose recorded components can be separated exactly.
int disassembly_step( const item &stack );

// The first location is the source. Remaining entries are the exact stacks
// selected by native pocket settings, in the order Character::unload uses.
struct container_unload {
    std::vector<item_location> targets;
    std::vector<int> counts;
    std::vector<std::string> types;
    // One visible pocket number per stack. Zero selects all eligible pockets.
    std::vector<int> pocket_numbers;
    std::string site;
    int pocket = 0;
    // Zero means all eligible stacks. Positive values select a portion of
    // one stack while counts still records the full amount seen in the menu.
    int requested = 0;
    std::optional<container_unload> for_pocket( int number ) const;
    std::optional<container_unload> for_stack( std::size_t row, int amount ) const;
};
std::optional<container_unload> plan_container_unload( const Character &who, item_location source );
bool start_container_unload( Character &who, const container_unload &request );
bool valid_container_unload( const Character &who, const player_activity &job );

// Snapshot the selected endpoints before the next live inventory refresh.
struct liquid_pour {
    item_location source;
    item_location destination;
    item_location existing;
    std::string liquid_type;
    std::string origin_type;
    std::string destination_type;
    std::string source_site;
    std::string destination_site;
    int pocket = -1; // Direct container pocket, zero-based as in inventory drag and drop.
    int available = 0;
    int stored = 0;
    int amount = 0; // Maximum at selection time.
    int requested = 0; // Zero fills the selected pocket as far as possible.
    bool fixed_tank = false; // Recomputed from the destination at each step.
    std::optional<tripoint_abs_ms> map_target; // Ground or a stationary keg, never a cargo slot.

    bool operator==( const liquid_pour &rhs ) const {
        return source == rhs.source && destination == rhs.destination && existing == rhs.existing &&
               liquid_type == rhs.liquid_type && origin_type == rhs.origin_type &&
               destination_type == rhs.destination_type && source_site == rhs.source_site &&
               destination_site == rhs.destination_site && pocket == rhs.pocket && available == rhs.available &&
               stored == rhs.stored && amount == rhs.amount && fixed_tank == rhs.fixed_tank &&
               requested == rhs.requested && map_target == rhs.map_target;
    }
};
item_location pour_source( item_location selected );
std::optional<liquid_pour> prepare_pour_source( const Character &who, item_location source );
void debit_poured_liquid( Character &who, item_location &source, const item &portion );
void finish_drained_liquid_source( map &here, const tripoint_bub_ms &tile, const item &liquid );
std::optional<liquid_pour> plan_liquid_pour( const Character &who, item_location source,
        item_location destination, int pocket = -1 );
std::optional<liquid_pour> plan_map_pour( const Character &who, map &here, item_location source,
        const tripoint_abs_ms &target );
bool start_liquid_pour( Character &who, const liquid_pour &request );
bool is_container_pour( const player_activity &job );
bool is_map_pour( const player_activity &job );
std::string tank_site( const vehicle &veh );
std::vector<liquid_pour> nearby_tank_pours( const Character &who, map &here,
        const item_location &source );

// In a multi-pocket container, only a nonempty open pocket can spill.
bool would_spill_on_stow( const item &object );
// Resolve the actual parent chain again after a live inventory refresh.
item_location open_storage_root( item_location location );
bool is_corpse_loot_pocket( const item &owner, const item_pocket &pocket );
// A negative request selects an open direct pocket. A negative result means none fits.
int insertion_pocket( const Character &who, item_location container, const item &source,
                      int requested );
struct open_seal {
    item_location container;
    std::string type;
    int pocket = -1;
    int number = 0;
    struct stack {
        item_location location;
        std::string type;
        int count;
    };
    std::vector<stack> contents;
    std::string site;
};
struct seal_choices {
    std::vector<open_seal> options;
    int pocket_count = 0;
    bool needs_upright = false;
};
seal_choices plan_open_seals( const Character &who, item_location container );
bool open_container_seal( Character &who, const open_seal &request );

// Imports and scans can use several sources. Exports always have exactly
// one destination. Locations stay bound across live inventory refreshes.
struct device_job {
    item_location reader;
    std::vector<item_location> devices;
    efile_action action;
    std::vector<item_location> files;
    bool move_after_browse = false;
};
bool can_read_external_storage( const Character &who, const item_location &reader,
                                const item_location &storage );
bool device_job_available( const Character &who, const device_job &job );
bool start_device_job( Character &who, const device_job &job );
bool file_work( const player_activity &act );

void start_single_repair( Character &who, const repair_item_actor &method,
                          const item_location &tool, const item_location &target );
bool valid_carried_repair( Character &who, const player_activity &job );
bool start_mending( Character &who, const item_location &obj, const fault_id &fault,
                    const fault_fix_id &fix_id );
bool heat_with_pack( Character &who, const item_location &food, item_location pack );
bool wash_tool_for( const item &tool, const item &target );
// The draft is not assigned until the amount is confirmed. For measured
// transfers player_activity::index stores the outstanding number of charges.
inline constexpr char measured_tank_tag[] = "realtime_measured_tank";
inline constexpr char measured_map_tag[] = "realtime_measured_map";
int prepare_map_transfer( player_activity &draft, Character &who, map &here,
                          const tripoint_bub_ms &tile, const item &liquid,
                          const liquid_dest_opt &target, int destination_tank = -1 );
bool start_map_transfer( Character &who, map &here, player_activity draft, int amount );
bool start_map_drink( Character &who, map &here, const tripoint_bub_ms &tile,
                      const item_location &liquid );
bool valid_map_drink( const player_activity &act, const Character &who, map &here,
                      const item_location &location, const item &sample );
void draw_map_liquid( Character &who, map &here, const tripoint_bub_ms &tile,
                      const item_location &source );
void examine_keg( Character &who, map &here, const tripoint_bub_ms &tile );
int prepare_tank_transfer( player_activity &draft, Character &who, map &here, const vehicle &source,
                           int tank, const liquid_dest_opt &target, int destination_tank = -1,
                           int faucet = -1 );
bool start_tank_transfer( Character &who, map &here, player_activity draft, int amount );
int liquid_transfer_limit( const player_activity &act, Character &who, map &here, const item &liquid );
int liquid_moves( const player_activity &act, Character &who, map &here, const item &liquid );
bool fill_carried_container( Character &who, const item_location &source,
                             const item_location &container );
}
#endif
