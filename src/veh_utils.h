#pragma once
#ifndef CATA_SRC_VEH_UTILS_H
#define CATA_SRC_VEH_UTILS_H

#include <cstddef>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "color.h"
#include "point.h"
#include "safe_reference.h"
#include "type_id.h"

class Character;
class item;
class item_location;
class map;
class player_activity;
class vehicle;
class vpart_info;
class vpart_reference;
struct uilist_entry;
struct vehicle_part;

namespace veh_utils
{
// Verify the original multiplayer connection, including the installed part.
bool original_link_part( const Character &viewer, const item &cord, int index );
bool valid_power_link( const Character &viewer, const item &tool );
// Same loss factor used by discharge_battery. Requires nonzero total capacity.
double weighted_power_loss( const std::map<vpart_reference, float> &batteries );
/** Calculates xp for interacting with given part. */
int calc_xp_gain( const vpart_info &vp, const skill_id &sk, const Character &who );
/**
 * @return a pointer to vehicle_part repairable by \p who_arg
 * If no such part exists, returns a pointer to vehicle_part replaceable by \p whoarg
 * If no such part exists, returns a nullptr.
 */
vehicle_part *most_repairable_part( vehicle &veh, Character &who_arg );
/**
 * Repairs a given part on a given vehicle by given character.
 * Awards xp and consumes components.
 */
bool repair_part( map &here, vehicle &veh, vehicle_part &pt, Character &who );
struct seed_source {
    safe_reference<item> seed;
    itype_id type;
    int count;
};
std::vector<seed_source> planter_seeds( Character &who );
int load_planter( Character &who, map &here, vehicle &car, int index,
                  const std::vector<seed_source> &sources, const itype_id &type, int requested );
// Live workstation operations are committed only after a fresh menu target check.
bool attach_tool( Character &who, vehicle &car, int index, item_location source );
bool detach_tool( Character &who, vehicle &car, int index, const safe_reference<item> &selected );

// Installed games use the chassis power circuit and a part location.
std::string arcade_site( const Character &who, map &here, const item_location &cabinet );
void play_arcade( Character &who, item_location cabinet );
bool bind_arcade( player_activity &job, const Character &who, map &here,
                  const item_location &cabinet, const std::string &program );
bool valid_arcade( const player_activity &job, const Character &who, map &here );

enum class water_result { unavailable, insufficient_power, collected, purified };
bool water_tank_available( const vehicle_part &tank, bool for_rain );
// Manual purification uses a purifier station. A positive rain amount uses
// a funnel on the same mount as the tank, optionally paired with a purifier.
water_result process_tank_water( map &here, vehicle &car, int station, int tank, int rain = 0 );
} // namespace veh_utils

struct veh_menu_item {
    std::string _text;
    std::string _desc;
    int _symbol = 0;
    nc_color _symbol_color = get_all_colors().get( def_c_light_gray );
    nc_color _text_color = get_all_colors().get( def_c_light_gray );
    std::optional<tripoint> _location = std::nullopt;
    std::optional<int> _location_part;
    bool _enabled = true;
    bool _selected = true;
    bool _check_theft = true;
    bool _check_locked = true;
    bool _keep_menu_open = false;
    std::optional<char> _hotkey_char = std::nullopt;
    std::optional<std::string> _hotkey_action = std::nullopt;
    std::function<void()> _on_submit;
    std::function<void()> _on_select;
    // Group switches can affect parts outside the mount under the cursor.
    std::function<bool()> _devices_valid;
    bool devices_valid( bool notify = false ) const;
    veh_menu_item &watch_devices( vehicle &car, const std::string &feature,
                                  bool include_carried = false );

    veh_menu_item &text( const std::string &text );
    veh_menu_item &text_color( nc_color text_color );
    veh_menu_item &desc( const std::string &desc );
    veh_menu_item &symbol( int symbol );
    veh_menu_item &symbol_color( nc_color symbol_color );
    veh_menu_item &enable( bool enable );
    veh_menu_item &select( bool select );
    veh_menu_item &skip_theft_check( bool skip_theft_check = true );
    veh_menu_item &skip_locked_check( bool skip_locked_check = true );
    veh_menu_item &hotkey( char hotkey_char );
    veh_menu_item &hotkey( const std::string &action );
    veh_menu_item &hotkey_auto();
    veh_menu_item &on_submit( const std::function<void()> &on_submit );
    veh_menu_item &on_select( const std::function<void()> &on_select );
    veh_menu_item &keep_menu_open( bool keep_menu_open = true );
    veh_menu_item &location( const std::optional<tripoint> &location,
                             std::optional<int> follow_part = std::nullopt );
};

class veh_menu
{
    public:
        veh_menu( vehicle &veh, const std::string &title );
        veh_menu( vehicle *veh, const std::string &title );
        veh_menu_item &add( const std::string &txt );
        void reset( bool keep_last_selected = true );
        void watch_part( int index );
        void watch_reservoir( int index );
        // Live submenus for work between a parked vehicle and nearby map tiles.
        void add_furniture_targets( Character &who, map &here, int index, bool unloading );
        void reload_planter( Character &who, map &here, int index );
        void purify_tank( Character &who, map &here, int station );
        void add_carrier_targets( Character &who, map &here, int index );
        void add_harness_targets( Character &who, map &here, int index );
        void query_adjacent( bool allow_autoselect );
        bool live_targets_valid() const;
        // Appliance panels also dispatch through the same live part and permission checks.
        // The return value indicates whether the vehicle menu should stay open.
        bool submit( size_t index );
        bool query();
        bool query_radial( int &page, const std::function<bool()> &rebuild = {} );

        size_t get_items_size() const;
        std::vector<veh_menu_item> get_items() const;
        void sort( const std::function<int( const veh_menu_item &a, const veh_menu_item &b )> &comparer );

        int desc_lines_hint = 0;

        // don't allow allocating on heap
        static void *operator new( size_t ) = delete;
        static void *operator new[]( size_t ) = delete;
        static void  operator delete( void * )  = delete;
        static void  operator delete[]( void * )  = delete;

    private:
        std::vector<veh_menu_item> items;
        std::string title;
        vehicle &veh;
        std::optional<safe_reference<vehicle>> live_chassis;
        std::vector<std::function<bool()>> part_checks;

        std::vector<uilist_entry> get_uilist_entries() const;
        std::vector<tripoint> get_locations() const;
        bool watch_work_site( const Character &who, int index );

        std::optional<int> last_selected = std::nullopt;
};

#endif // CATA_SRC_VEH_UTILS_H
