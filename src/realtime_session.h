#pragma once
#ifndef CATA_SRC_REALTIME_SESSION_H
#define CATA_SRC_REALTIME_SESSION_H

#include <array>
#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "realtime_checkpoint.h"
#include "world_simulation_settings.h"

namespace realtime
{

class collision_map;
class simulation;

struct entity_id {
    std::uint64_t value = 0;
    bool operator==( entity_id other ) const {
        return value == other.value;
    }
    bool operator<( entity_id other ) const {
        return value < other.value;
    }
};

struct player_id {
    std::uint64_t value = 0;
    bool operator==( player_id other ) const {
        return value == other.value;
    }
    bool operator<( player_id other ) const {
        return value < other.value;
    }
};

enum class stride_policy { direct, avoid_peers };

enum class entity_kind {
    player,
    monster,
    npc,
    vehicle,
    item
};

struct world_position {
    double x = 0;
    double y = 0;
    int z = 0;
    bool operator==( const world_position &other ) const {
        return x == other.x && y == other.y && z == other.z;
    }
};

struct region_bounds {
    world_position min;
    world_position max;
    bool contains( world_position pos ) const;
    bool operator==( const region_bounds &other ) const {
        return min == other.min && max == other.max;
    }
};

struct vehicle_motion {
    double heading_degrees = 0;
    double velocity = 0; // Signed native vehicle speed, hundredths of a mile per hour.
    bool operator==( const vehicle_motion &other ) const {
        return heading_degrees == other.heading_degrees && velocity == other.velocity;
    }
};

struct item_state {
    std::string type_id;
    int quantity = 0;
    std::optional<entity_id> carrier;

    bool operator==( const item_state &other ) const {
        return type_id == other.type_id && quantity == other.quantity && carrier == other.carrier;
    }
};

struct entity_state {
    entity_kind kind;
    world_position position;
    std::optional<vehicle_motion> motion = std::nullopt;
    std::optional<item_state> inventory_item = std::nullopt;
};

enum class movement_stance {
    walk,
    run,
    crouch,
    prone
};

struct movement_intent {
    int x = 0;
    int y = 0;
    movement_stance stance = movement_stance::walk;
    double heading_degrees = 0;
    bool brake = false;
};

struct combat_intent {
    double heading_degrees = 0;
    bool primary_held = false;
    bool primary_pressed = false;
    bool aim_held = false;
    std::optional<world_position> aim_point;
    bool reload_pressed = false;
    bool cancel_pressed = false;
    bool cycle_fire_mode = false;
    // Present only for a local 3D first-/third-person aiming camera.
    std::optional<double> aim_camera_pitch_degrees;
    // A sprite click must never silently retarget to another nearby monster.
    entity_id melee_target;
    // A single targeted mutation press, never a held weapon or an item supplied by a client.
    std::string ranged_mutation;
    // Per-player consent for this sample. Only the authority chooses an automatic target.
    bool auto_melee = false;
};

struct player_command {
    std::uint64_t sequence = 0;
    simulation_tick observed_tick;
    std::uint64_t observed_version = 0;
    movement_intent movement;
    combat_intent combat;
    bool local_interaction = false;
    std::optional<double> view_heading_degrees;
};

// The session supplies the sender from its endpoint binding.
struct command_envelope {
    player_id sender;
    player_command command;
    // Zero is reserved for the direct single-process session.
    std::uint64_t connection = 0;
};

struct player_state {
    entity_id entity;
    std::uint64_t acknowledged_sequence = 0;
    movement_intent movement;
    combat_intent combat;
    double view_heading_degrees = 90.0;
    bool asleep = false;
    bool connected = true;
    std::uint64_t connection = 0;
    bool sleep_participant = true;
};

struct snapshot_scope {
    player_id player;
    std::vector<region_bounds> interest;
    std::uint64_t connection = 0;

    bool operator==( const snapshot_scope &other ) const {
        return player == other.player && interest == other.interest && connection == other.connection;
    }
};

struct world_snapshot {
    simulation_clock clock;
    std::uint64_t version = 0;
    std::map<entity_id, entity_state> entities;
    std::optional<player_state> viewer;
    snapshot_scope scope;
};

struct world_delta {
    std::uint64_t base_version = 0;
    simulation_clock clock;
    std::uint64_t version = 0;
    std::map<entity_id, entity_state> upserts;
    std::vector<entity_id> removals;
    std::optional<player_state> viewer;
    snapshot_scope scope;
};

// Compare snapshots from one authority. A different scope needs a full snapshot.
std::optional<world_delta> difference( const world_snapshot &before, const world_snapshot &after );
bool apply_delta( world_snapshot &base, world_delta delta );

struct game_event {
    simulation_tick tick;
    player_id player;
    entity_id entity;
    std::uint64_t command_sequence;
    bool local_interaction = false;
    std::uint64_t connection = 0;
};

class command_source
{
    public:
        virtual ~command_source() = default;
        virtual std::vector<command_envelope> receive_commands() = 0;
};

class transport : public command_source
{
    public:
        virtual bool submit( command_envelope command ) = 0;
        virtual void publish( std::vector<game_event> events ) = 0;
        virtual std::vector<game_event> receive_events() = 0;
};

class local_transport : public transport
{
    public:
        bool submit( command_envelope command ) override;
        // Inspect without draining the queue or acknowledging any player.
        bool has_input_edge( const simulation &authority, simulation_tick tick,
                             std::uint64_t version ) const;
        std::vector<command_envelope> receive_commands() override;
        void publish( std::vector<game_event> events ) override;
        std::vector<game_event> receive_events() override;

    private:
        std::vector<command_envelope> commands;
        std::vector<game_event> events;
};

class simulation
{
    public:
        virtual ~simulation() = default;
        virtual int world_day_minutes() const = 0;
        virtual std::optional<player_state> player_input( player_id player ) const = 0;
        virtual bool set_connection( player_id player, std::uint64_t generation, bool connected ) = 0;
        virtual std::vector<game_event> step( std::chrono::milliseconds elapsed,
                const std::vector<command_envelope> &commands ) = 0;
        virtual world_snapshot snapshot( player_id viewer,
                                         const std::vector<region_bounds> &interest ) const = 0;
};

class local_simulation : public simulation
{
        friend class room_item_index;
    public:
        static constexpr int sleep_calendar_multiplier = 36;
        explicit local_simulation( int day_minutes = world_simulation_settings::default_day_minutes,
                                   const simulation_checkpoint &checkpoint = {} );
        local_simulation( const local_simulation & ) = delete;
        local_simulation &operator=( const local_simulation & ) = delete;
        // IDs are scoped to this authority and stay fixed for the entity's lifetime.
        entity_id create_entity( entity_kind kind, world_position position, entity_id saved_id = {} );
        bool remove_entity( entity_id entity );
        bool retire_player( player_id player );
        bool set_position( entity_id entity, world_position position );
        bool set_item_state( entity_id entity, world_position position, item_state details );
        bool set_vehicle_state( entity_id entity, world_position position, vehicle_motion motion,
                                std::optional<region_bounds> offsets = std::nullopt );
        std::optional<world_position> move_actor( entity_id entity, double dx, double dy,
                const collision_map &terrain, entity_id mount = {},
                stride_policy policy = stride_policy::direct );
        bool bind_player( player_id player, entity_id entity, double view_heading = 90.0 );
        int world_day_minutes() const override {
            return day_minutes;
        }
        bool set_connection( player_id player, std::uint64_t generation, bool connected ) override;
        bool set_player_asleep( player_id player, bool asleep, bool participating = true );
        bool reset_after_respawn( player_id player, world_position landing );
        bool all_players_asleep() const;
        int sleep_rate() const;
        std::optional<player_state> player_input( player_id player ) const override;
        combat_intent take_combat_input( player_id player );
        std::optional<world_position> position_of( entity_id entity ) const;
        const simulation_clock &time() const;
        simulation_checkpoint checkpoint() const;
        std::chrono::milliseconds real_time_for_calendar( std::chrono::milliseconds duration ) const;
        std::vector<game_event> step( std::chrono::milliseconds elapsed,
                                      const std::vector<command_envelope> &commands ) override;
        world_snapshot snapshot( player_id viewer,
                                 const std::vector<region_bounds> &interest ) const override;

    private:
        using spatial_cell = std::array<int, 3>; // z, x, y
        struct entity_hash {
            size_t operator()( entity_id id ) const noexcept {
                return std::hash<std::uint64_t>{}( id.value );
            }
        };
        // Lookup only. Simulation decisions and published snapshots retain ID order.
        using entity_table = std::unordered_map<entity_id, entity_state, entity_hash>;
        static bool is_actor( entity_kind kind );
        static spatial_cell cell_at( world_position position );
        void forget_actor_cell( spatial_cell cell, entity_table::iterator entity );
        bool set_entity_position( entity_table::iterator entity, world_position position );
        void unlink_item( entity_table::iterator entity );

        const int day_minutes;
        int calendar_remainder = 0;
        std::uint64_t last_entity = 0;
        simulation_clock clock;
        std::uint64_t version = 0;
        entity_table entities;
        std::map<entity_id, std::set<entity_id>> carried_items;
        // Authority-only broad phase. Keep the actor snapshot small.
        std::map<entity_id, region_bounds> vehicle_offsets;
        // Element addresses survive a rehash. Unlink them before erasing their entity.
        std::multimap<spatial_cell, const entity_state *> actor_cells;
        std::map<player_id, player_state> players;
        std::map<player_id, combat_intent> pending_primary;
};

// Transport-independent admission data. The host supplies the roster after
// resolving the player's identity. These IDs are not authentication tokens.
struct data_manifest {
    static constexpr std::uint32_t current_protocol = 1;
    std::uint32_t protocol = current_protocol;
    std::string game_version;
    // Load order matters when one mod overrides another.
    std::vector<std::pair<std::string, std::string>> mods;

    bool operator==( const data_manifest &other ) const {
        return protocol == other.protocol && game_version == other.game_version && mods == other.mods;
    }
};

struct player_profile {
    std::string save_id;
    std::string model_asset_id;
};

enum class connection_route {
    local,
    lan_discovery,
    lan_direct,
    public_direct
};

// A future transport resolves host names and classifies the connection.
// The simulation never opens a socket or performs a discovery broadcast.
struct connection_target {
    connection_route route = connection_route::local;
    std::string host;
    std::uint16_t port = 0;
};

struct room_config {
    std::string world_save_id;
    data_manifest data;
    std::map<player_id, player_profile> roster;
    int day_minutes = world_simulation_settings::default_day_minutes;
    bool allow_lan = false;
    bool advertise_lan = false;
    bool allow_public = false;

    bool accepts( const connection_target &target ) const;
};

struct session_endpoint {
    player_id player;
    std::uint64_t generation = 0;
};

class session_interface
{
    public:
        virtual ~session_interface() = default;
        virtual bool submit( player_id endpoint, const player_command &command ) = 0;
        virtual bool submit_from( session_endpoint endpoint, const player_command &command ) = 0;
        virtual void step( std::chrono::milliseconds elapsed ) = 0;
        virtual world_snapshot snapshot( player_id viewer,
                                         const std::vector<region_bounds> &interest ) const = 0;
        virtual std::vector<game_event> receive_events() = 0;
};

class game_session : public session_interface
{
    public:
        game_session( simulation &authority, transport &connection );
        game_session( simulation &authority, transport &connection, room_config config );
        // Rejoining requires the last disconnected generation. On success the
        // full snapshot contains the fresh generation and acknowledged sequence.
        std::optional<world_snapshot> join( session_endpoint previous, const data_manifest &data,
                                            const std::vector<region_bounds> &interest,
                                            const connection_target &target = {} );
        bool disconnect( session_endpoint endpoint );
        bool submit_from( session_endpoint endpoint, const player_command &command ) override;
        const room_config *room() const;
        bool submit( player_id endpoint, const player_command &command ) override;
        void step( std::chrono::milliseconds elapsed ) override;
        world_snapshot snapshot( player_id viewer, const std::vector<region_bounds> &interest ) const override;
        std::vector<game_event> receive_events() override;

    private:
        bool active( session_endpoint endpoint ) const;
        std::optional<room_config> config;
        simulation &authority;
        transport &connection;
};

} // namespace realtime

#endif // CATA_SRC_REALTIME_SESSION_H
