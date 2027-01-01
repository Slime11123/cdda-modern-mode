#pragma once
#ifndef CATA_SRC_REALTIME_VEHICLE_H
#define CATA_SRC_REALTIME_VEHICLE_H

#include <chrono>
#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "coordinates.h"
#include "safe_reference.h"
#include "type_id.h"

class avatar;
class Character;
class Creature;
class item;
class JsonObject;
class JsonOut;
struct requirement_data;
class map;
class player_activity;
class vehicle;

namespace realtime
{

struct movement_intent;
struct region_bounds;
struct world_position;

struct vehicle_pose {
    double x = 0.0;
    double y = 0.0;
    double heading = 0.0;
    double speed = 0.0;
};

// Rack indices are only valid until the next part cleanup. Keep this snapshot
// with the activity and resolve the current indices before a native transfer.
struct rack_work {
    tripoint_abs_ms host_tile;
    tripoint_abs_ms load_tile;
    std::uint64_t host_id = 0;
    std::uint64_t load_id = 0;
    std::string host_owner;
    std::string load_owner;
    std::string load_name;
    std::vector<double> poses;
    std::vector<std::uint64_t> rack_ids;
    std::vector<std::uint64_t> part_ids;

    void bind( vehicle &host, vehicle *load, const std::vector<int> &racks,
               const std::vector<int> &carried );
    bool process( Character &who, map &here, bool loading, bool commit ) const;
    void serialize( JsonOut &out ) const;
    void deserialize( const JsonObject &data );
};

bool supports_continuous_ground_motion( const vehicle &veh );
vehicle_pose ground_vehicle_pose( const vehicle &veh );
// Called once the owning submap has supplied the absolute tile anchor.
void reconcile_loaded_pose( vehicle &veh );
bool ensure_part_identity( vehicle &veh, int index );
// Assign a group in the same order as individual calls, scanning the chassis once.
bool ensure_part_identities( vehicle &veh, const std::vector<int> &indices );
// Doors and rack work use the whole rotated mount, including on a ramp.
const Creature *mount_blocker( const vehicle &veh, int part_index );
region_bounds vehicle_interest_offsets( const vehicle &veh, const vehicle_pose &pose );
tripoint_bub_ms vehicle_work_site( const map &here, const vehicle &veh, const point_rel_ms &mount );
// The editor filters all parts using one footprint query per cursor move.
struct installation_space {
    bool blocked = false;
    bool occupied = false;
};
installation_space inspect_installation_space( map &here, const vehicle &veh,
        const point_rel_ms &mount, const tripoint_bub_ms &site, const vehicle *replaced = nullptr );
bool unrack_space_clear( map &here, const vehicle &host, const vehicle_pose &detached,
                         const tripoint_bub_ms &pivot, const std::vector<int> &carried );
// Shared by the live interaction menu, zone planner and activity checks.
bool vehicle_stationary_for_work( const vehicle &veh );
bool bind_vehicle_work( avatar &who, map &here, vehicle &veh, player_activity &work );
bool validate_vehicle_work( avatar &who, map &here, player_activity &work );
bool bind_fold_work( const Character &who, map &here, vehicle &veh, player_activity &work );
bool validate_fold_work( const Character &who, map &here, const player_activity &work );
bool unfold_space_clear( const Character &who, map &here, const player_activity &work,
                         const vehicle *preview = nullptr );
bool consume_vehicle_requirements( avatar &who, const requirement_data &requirements,
                                   std::vector<item> &used, const itype_id &required_base );
tripoint_rel_ms project_ground_mount( const vehicle_pose &pose, const point_rel_ms &local );
vehicle *driven_vehicle( const map &here, const avatar &you );
// Personal map navigation preference, independent of the vehicle's manual cruise control.
constexpr int autodrive_min_kmh = 10;
constexpr int autodrive_max_kmh = 100;
constexpr int autodrive_default_kmh = 40;
constexpr int autodrive_step_kmh = 5;
constexpr bool valid_autodrive_kmh( int kmh )
{
    return kmh >= autodrive_min_kmh && kmh <= autodrive_max_kmh && kmh % autodrive_step_kmh == 0;
}
int autodrive_kmh( const avatar &you );
bool set_autodrive_kmh( const map &here, avatar &you, std::uint64_t chassis, int kmh );
// The preview includes the chassis origin. Only a confirmed route becomes a driving activity.
std::vector<tripoint_abs_omt> driving_path( map &here, const avatar &you,
        const tripoint_abs_omt &destination );
bool begin_autodrive( map &here, avatar &you, std::vector<tripoint_abs_omt> path );
vehicle *passenger_vehicle( const map &here, const Character &you );
int passenger_seat( const vehicle &veh, const Character &you );
world_position mount_position( const vehicle &veh, int part );
bool vehicle_in_motion( const vehicle &veh );
bool hand_cart( const vehicle &veh );
bool dismount_cycle( map &here, avatar &rider, vehicle &veh, double dx, double dy );
bool can_board_mount( const map &here, vehicle &veh, int index, int z );
// Use the same landing as passenger_exit_clear after unboarding.
void place_disembarked_rider( map &here, avatar &you, const vehicle &veh, const tripoint_bub_ms &tile );
// Check a specific landing without substituting an alternative exit.
bool passenger_exit_clear( map &here, const avatar &you, const vehicle &veh,
                           const tripoint_bub_ms &tile );
bool cabin_level_reachable( const map &here, const vehicle &veh, int index, int from_z );
// A passenger route follows the chassis. Re-resolve the mount after part
// cleanup and never transfer a request to a replacement at the same mount.
struct cabin_destination {
    safe_reference<vehicle> chassis;
    point_rel_ms mount;
    std::uint64_t part_id = 0;
    int resolve( const map &here, const Character &who ) const;
};

std::optional<cabin_destination> pick_cabin_destination( const map &here, Character &who,
        const vehicle_pose &rendered, world_position pointer );
// Cargo follows a vehicle mount, independent of the map tile underneath it.
struct cabin_cargo {
    safe_reference<vehicle> chassis;
    point_rel_ms mount;
    std::uint64_t part_id = 0;
    std::optional<tripoint_abs_ms> resolve( const map &here, const Character &who ) const;
};
std::optional<cabin_cargo> bind_cabin_cargo( const map &here, const Character &who,
        const tripoint_bub_ms &tile );
std::optional<cabin_cargo> pick_cabin_cargo( const map &here, const Character &who,
        const vehicle_pose &rendered, world_position pointer );
int next_cabin_seat( const map &here, vehicle &veh, const Character &who,
                     const std::vector<std::pair<int, int>> &priorities, int current_priority );
bool cabin_stride( vehicle &veh, const Character &who, double dx, double dy );
void walk_in_vehicle( map &here, vehicle &veh, Character &you, double dx, double dy );
// Approach a saddle or an angled open entrance in chassis space.
bool cycle_saddle( const vehicle &veh, int seat );
bool walk_onto_vehicle( map &here, avatar &you, double dx, double dy );
// Shared eligibility after resolving the control mount. Boarding and taking
// control still happen only in the simulation.
bool can_take_vehicle_controls( const avatar &you, map &here, const vehicle &veh );
bool interact_with_vehicle_controls( avatar &you, map &here, const tripoint_abs_ms &target );
enum class cruise_change { increase, decrease, cancel };
bool change_cruise( const avatar &you, map &here, vehicle &veh, cruise_change change );
void cancel_cruise( vehicle &veh );
// Horizontal motion stays continuous. Altitude changes use native map layers.
bool change_altitude( avatar &you, map &here, vehicle &veh, int dz );
bool program_autopilot( avatar &you, map &here, vehicle &veh, bool patrol );
// Bind a native ignition activity to its station and enabled engines. The
// station can be a panel, a driver's seat or an onboard autopilot controller.
enum class ignition_source { driver, panel, remote, follow, patrol };
bool bind_engine_start( Character &who, map &here, vehicle &veh, ignition_source source,
                        int station = -1 );
vehicle *pending_engine_start( Character &who, map &here, const player_activity &work );
struct engine_setting {
    std::uint64_t part;
    itype_id fuel;
    bool enabled;
};
bool apply_engine_settings( avatar &you, map &here, vehicle &veh, int station,
                            const std::vector<engine_setting> &settings );
bool step_vehicle( avatar &you, map &here, vehicle &veh, const movement_intent &input,
                   std::chrono::milliseconds elapsed );
void restore_towing_links( map &here );
void restore_towing_links( map &here, const std::vector<vehicle *> &loaded );
void step_coasting_vehicles( map &here, const vehicle *driven, std::chrono::milliseconds elapsed,
                             std::set<vehicle *> *coasted = nullptr, const avatar *leader = nullptr );

} // namespace realtime

#endif // CATA_SRC_REALTIME_VEHICLE_H
