#pragma once
#ifndef CATA_SRC_REALTIME_PLAYER_SIMULATION_H
#define CATA_SRC_REALTIME_PLAYER_SIMULATION_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "calendar.h"
#include "coordinates.h"
#include "item_location.h"
#include "memory_fast.h"
#include "monattack.h"
#include "realtime_cooperation.h"
#include "realtime_guest_work.h"
#include "realtime_fling.h"
#include "realtime_monster_motion.h"
#include "realtime_session.h"
#include "reach_feedback.h"
#include "realtime_survey.h"
#include "realtime_vehicle.h"
#include "safe_reference.h"
#include "type_id.h"

class avatar;
class Creature;
class creature_tracker;
class game;
class item;
class map;
class monster;
class npc;
class player_activity;
enum npc_attitude : int;
class scent_map;
class timed_event_manager;
class vehicle;
class weather_manager;

namespace realtime
{

enum class respawn_search { exact, near_solo_origin };

bool can_cancel_activity_by_input( const player_activity &activity );
bool swimming_tile( const map &here, const tripoint_bub_ms &p, const avatar &actor );
bool mounted_travel_tile( const map &here, const avatar &actor, const tripoint_abs_ms &tile );

// Bridges the local authority to the existing single-player map and avatar.
class native_player_simulation : public simulation
{
        friend class room_item_index;
    public:
        native_player_simulation( game &owner, map &here, avatar &actor,
                                  creature_tracker &creatures, weather_manager &weather,
                                  timed_event_manager &timed_events, scent_map &scent,
                                  player_id player, int day_minutes,
                                  const save_checkpoint *saved = nullptr );
        ~native_player_simulation() override;
        int world_day_minutes() const override {
            return day_minutes;
        }
        std::optional<player_state> player_input( player_id endpoint ) const override;
        bool set_connection( player_id endpoint, std::uint64_t generation, bool connected ) override;
        native_player_simulation( const native_player_simulation & ) = delete;
        native_player_simulation &operator=( const native_player_simulation & ) = delete;

        std::vector<game_event> step( std::chrono::milliseconds elapsed,
                                      const std::vector<command_envelope> &commands ) override;
        world_snapshot snapshot( player_id viewer,
                                 const std::vector<region_bounds> &interest ) const override;
        simulation_clock time() const;
        std::uint64_t state_version() const;
        save_checkpoint checkpoint() const;
        save_checkpoint prepare_save();
        world_position player_position() const;
        bool teleport_player( player_id endpoint, player_id destination );
        bool respawn_player( player_id endpoint, const tripoint_abs_ms &target,
                             respawn_search search = respawn_search::exact );
        bool attach_guest( player_id endpoint, avatar &guest, double heading,
                           bool waiting_for_respawn = false, guest_survey survey = {},
                           const guest_work_checkpoint *saved_work = nullptr );
        guest_work_checkpoint guest_work( player_id endpoint ) const;
        // A loaded body may still be waiting for its client or a departure save.
        void set_guest_active( player_id endpoint, bool active );
        void release_guest_reservations( player_id endpoint );
        void detach_guest( player_id endpoint );
        map &guest_map( player_id endpoint );
        bool guest_vault( avatar &body, const tripoint_abs_ms &target );
        void sync_guest_spell_move( avatar &body, const tripoint_abs_ms &from );
        bool guest_stairs( player_id endpoint, int direction );
        bool guest_glide( avatar &who, map &area, const tripoint_abs_ms &target );
        bool guest_overmap_walk( avatar &body, const std::optional<tripoint_abs_omt> &destination,
                                 std::uint64_t driver_vehicle = 0 );
        // A one-shot action bound on the host. Never capture a menu, map or actor by reference.
        using tile_work = std::function<bool( avatar &, map &, const tripoint_bub_ms & )>;
        bool guest_approach_tile( avatar &body, map &area, const tripoint_abs_ms &target,
                                  tile_work start = {}, std::uint64_t pickup_sequence = 0,
                                  safe_reference<item> top = {}, tile_work check_vehicle = {},
                                  bool corpse_menu = false );
        bool guest_board( avatar &body, map &area, const tripoint_abs_ms &target,
                          std::uint64_t car, std::uint64_t part );
        struct pickup_request {
            tripoint_abs_ms target;
            std::uint64_t sequence;
        };
        std::optional<pickup_request> take_guest_pickup( player_id endpoint );
        bool guest_travel( player_id endpoint, const tripoint_abs_ms &target,
                           bool adjacent = false, int stairs = 0 );
        const std::array<float, 2> &player_walk_direction() const;
        std::optional<float> aim_steadiness() const;
        std::optional<float> guest_steadiness( player_id endpoint ) const;
        std::optional<float> local_attack_progress() const;
        std::optional<float> interaction_progress() const;
        std::optional<float> guest_attack_progress( player_id endpoint ) const;
        modern_reach::feedback reach_feedback( player_id endpoint ) const;
        std::optional<std::chrono::milliseconds> estimated_activity_time() const;
        std::optional<std::chrono::milliseconds> guest_activity_time( player_id endpoint );
        work_status work_for( const avatar &who ) const;
        const avatar &work_owner( const avatar &viewer ) const;
        std::optional<std::chrono::milliseconds> remaining_for( const avatar &worker );
        std::optional<float> liquid_progress( const avatar &worker ) const;
        bool assist( avatar &helper, assist_target target, bool stop = false );
        bool can_assist( const avatar &helper, assist_target target ) const;
        int sleep_rate() const;
        static constexpr int work_speed_factor = 4;
        std::uint64_t work_speed_offer() const {
            return work_group.empty() ? 0 : speed_revision;
        }
        bool work_accelerated() const {
            return accelerated;
        }
        bool toggle_work_speed( const avatar &requester, std::uint64_t offer );
        bool can_start_interaction() const;
        // Called by the presentation loop, never by an activity handler.
        bool activity_menu_ready( bool interrupted );
        struct pull_option {
            entity_id id;
            std::string name;
            double dx;
            double dy;
        };
        bool pull_ready() const;
        std::vector<pull_option> pull_targets() const;
        bool finish_pull( entity_id selected );
        std::vector<pull_option> pull_targets( const avatar &who, map &area ) const;
        bool finish_pull( avatar &who, map &area, entity_id selected );
        std::optional<item_location> take_link_request( bool interrupted );
        void set_2d_vehicle_controls( bool enabled );
        void set_room_work_clock( bool hosting ) {
            room_clock = hosting;
        }
        using step_sampler = void ( * )( const char *, double );
        void set_step_sampler( step_sampler sampler );
        std::size_t active_monster_count() const;
        bool has_dynamic_actors() const {
            return actor_pose_changed;
        }
        void sync_monster_position( const monster &who );
        // Binds an in-process UI request to the exact command accepted by the session.
        void stage_local_interaction( std::uint64_t sequence,
                                      std::function<void( avatar &, map & )> execute,
                                      bool charge_native_moves = false );
        void cancel_local_interaction();
        // Settle native actions that need input between simulation steps.
        void settle_interaction_moves( int moves_before, bool scale_work = true );
        bool start_cabin_travel( const cabin_destination &destination );
        void start_local_walk( const tripoint_abs_ms &target );
        void start_local_travel( const tripoint_abs_ms &target, int reach = 0 );
        bool start_overmap_walk( const tripoint_abs_omt &destination );
        bool local_travel_active() const;
        void start_local_approach( const tripoint_abs_ms &target, int reach, const player_activity &job );
        const player_activity *local_arrival() const {
            return approach_ready ? approach.get() : nullptr;
        }
        std::unique_ptr<player_activity> take_local_arrival();
        void cancel_local_travel();
        struct encounter_request {
            entity_id source;
            mtype_id type;
            mattack::encounter kind;
            std::uint64_t sequence;
        };
        std::optional<encounter_request> current_encounter() const;
        bool answer_encounter( std::uint64_t sequence, mattack::response answer );
        bool guest_drop_request( player_id endpoint ) const;
        std::uint64_t guest_water_request( player_id endpoint ) const;
        void answer_guest_water( player_id endpoint, std::uint64_t serial, bool accept );
        std::optional<tripoint_abs_ms> take_water_request();
        void answer_water_request( const tripoint_abs_ms &target, bool accepted );

    private:
        bool relocate_player( player_id endpoint, const tripoint_abs_ms &target, respawn_search search,
                              bool teleport );
        struct monster_motion {
            shared_ptr_fast<monster> actor;
            entity_id id;
            std::uint64_t last_scan = 0;
            std::optional<world_position> destination;
            double movement_cost = 0.0;
            std::optional<std::chrono::milliseconds> idle_until;
            std::chrono::milliseconds next_idle_probe{ 0 };
            int idle_hp = 0;
            struct swing {
                std::uint64_t target;
                double dx;
                double dy;
                std::chrono::milliseconds recovery;
                std::string special;
                mtype_id source_type;
                int cost;
                std::optional<monster_bash> obstacle;
            };
            std::optional<swing> pending_melee;
            bool awaiting_rider = false;
        };

        struct npc_walk {
            world_position goal;
            safe_reference<vehicle> chassis;
            std::optional<point_rel_ms> mount;
            bool started_aboard = false;
            bool following_aboard = false;
            std::uint64_t part_id = 0;
            std::uint64_t riding_id = 0;

            bool inside() const {
                return started_aboard && mount.has_value();
            }
        };

        struct npc_timing {
            entity_id id;
            bool seen = false;
            time_point last_calendar;
            std::optional<npc_walk> destination;
            npc_attitude walking_attitude{};
        };

        void update_player( std::chrono::milliseconds elapsed, vehicle *driven,
                            std::chrono::milliseconds work_elapsed );
        bool can_pull( const avatar &who, map &area, const Creature &target, int range ) const;
        void update_glide( avatar &who, map &area, entity_id id, std::chrono::milliseconds elapsed );
        bool descend_guest( avatar &who, entity_id id, world_position next, bool falling );
        time_duration update_clocks( std::chrono::milliseconds previous_calendar_elapsed );
        void sync_sleep_state();
        void update_environment( const time_point &status_from );
        void sync_npcs();
        void sync_npc_position( npc &person, npc_timing &timing, world_position position );
        struct tracked_item {
            safe_reference<item> source;
            bool seen = false;
        };

        void sync_key_items();
        void sync_vehicles();
        void update_npcs( std::chrono::milliseconds elapsed, std::chrono::milliseconds work_elapsed,
                          time_duration calendar_turns );
        void advance_npc_work( npc &person, std::chrono::milliseconds elapsed );
        void advance_npc_walk( npc &person, npc_timing &timing, std::chrono::milliseconds elapsed );
        struct combat_state {
            std::optional<float> fuse_progress( const avatar &who ) const;
            std::chrono::milliseconds next_attack{};
            std::optional<std::chrono::milliseconds> attack_started;
            item_location raised_weapon;
            gun_mode_id raised_mode;
            double aim_moves = 0.0;
            std::optional<std::array<double, 2>> last_aim_camera;
            int pending_shots = 0;
            modern_reach::feedback reach;
            void lower();
        };
        void update_combat( avatar &attacker, map &area, entity_id source, combat_state &state,
                            const combat_intent &input, std::chrono::milliseconds elapsed, bool ready );
        static std::optional<float> steadiness( const avatar &who, const combat_state &state );
        void update_activity( const combat_intent &input, std::chrono::milliseconds game_elapsed,
                              std::chrono::milliseconds work_elapsed,
                              std::chrono::milliseconds elapsed );
        void complete_instant_activity();
        std::optional<std::chrono::milliseconds> update_melee( avatar &attacker, map &area,
                entity_id source, const combat_intent &input, combat_state &state, bool swing );
        void update_ranged( avatar &attacker, map &area, entity_id source, combat_state &state,
                            const combat_intent &input, const item_location &weapon,
                            std::chrono::milliseconds elapsed );
        void sync_monsters();
        void update_monster( monster_motion &motion, std::chrono::milliseconds elapsed );

        game &owner;
        map &here;
        avatar &actor;
        creature_tracker &creatures;
        weather_manager &weather;
        timed_event_manager &timed_events;
        scent_map &scent;
        bool restore_projection;
        player_id player;
        const int day_minutes;
        local_simulation core;
        entity_id actor_id;
        std::map<std::uint64_t, assist_target> helpers;
        std::vector<std::pair<std::uint64_t, std::uint64_t>> work_group;
        std::uint64_t speed_revision = 0;
        bool accelerated = false;
        void refresh_work_speed();
        std::vector<game_event> step_once( std::chrono::milliseconds elapsed,
                                           const std::vector<command_envelope> &commands );
        const avatar *worker_for( std::uint64_t entity ) const;
        void leave_work( const avatar &who );
        void refresh_helpers();
        int crew_size( const avatar &who ) const;
        bool room_clock = false;
        work_pace local_pace;
        std::chrono::milliseconds work_budget( avatar &who, map &area, work_pace &pace,
                std::chrono::milliseconds elapsed, std::chrono::milliseconds base,
                std::chrono::milliseconds partial, std::int64_t credit, std::uint64_t assignment ) const;
        std::uint64_t next_work_id = 0;
        std::uint64_t work_id = 0;
        void bind_work( player_activity &job, std::uint64_t &bound_id,
                        std::int64_t &credit, std::chrono::milliseconds &partial );
        struct zone_walk {
            activity_id job;
            tripoint_abs_ms site;
            std::string fertilizer;
            std::string blueprint;
            std::uint64_t vehicle_id = 0;
            std::uint64_t part_id = 0;
        };
        static std::optional<zone_walk> make_zone_walk( avatar &who, map &area,
                const player_activity &destination );
        struct boarding_route {
            cabin_destination destination;
            vehicle_pose pose;
        };
        // A held approach key must not double as a dismount on the next tick.
        struct saddle_input {
            point direction = point::zero;
            std::optional<std::chrono::milliseconds> crossing;
            bool held( const avatar &rider, const movement_intent &intent,
                       std::chrono::milliseconds elapsed );
            void boarded( map &area, const avatar &rider, const movement_intent &intent );
        };
        saddle_input local_saddle;
        struct guest_actor {
            avatar *body;
            entity_id entity;
            std::shared_ptr<map> region;
            guest_survey survey{};
            bool active = true;
            std::uint64_t sequence = 0;
            std::chrono::milliseconds last_input{};
            std::chrono::milliseconds move_ready{};
            saddle_input saddle{};
            combat_state action = {};
            std::chrono::milliseconds work_time{};
            std::int64_t work_credit = 0;
            std::uint64_t work_id = 0;
            work_pace pace = {};
            struct entry_prompt {
                bool drop = false;
                std::optional<tripoint_abs_ms> target = {};
                tripoint_abs_ms origin = {};
                std::uint64_t serial = 0;
                std::chrono::milliseconds until{};
                bool accepted = false;
                bool declined = false;
            } water = {};
            double stride = 0;
            double effort = 0;
            std::deque<tripoint_abs_ms> route = {};
            std::vector<tripoint_abs_omt> trip = {};
            // While suspended both path buffers are empty. The next fresh input replans.
            std::optional<tripoint_abs_omt> walking_to = std::nullopt;
            struct zone_trip {
                zone_walk walk;
                item_location tool;
                bool automatic = false;
            };
            std::optional<zone_trip> zone = std::nullopt;
            std::shared_ptr<player_activity> loot = {};
            struct tile_trip {
                tripoint_abs_ms target;
                ter_id terrain;
                furn_id furniture;
                int stairs; // +/-1 on the entrance, 0 for an adjacent interaction.
                std::uint64_t revision;
                std::uint64_t pickup_sequence = 0;
                safe_reference<item> top = {};
                tile_work start = {};
                // Optional read-only check for a specific parked vehicle part.
                tile_work check_vehicle = {};
                // Lower corpses can change while the visible top item stays put.
                std::vector<safe_reference<item>> corpses = {};
            };
            std::optional<tile_trip> approach = std::nullopt;
            std::optional<tile_trip> pickup_arrival = std::nullopt;
            std::optional<boarding_route> boarding = {};
            std::optional<cabin_destination> cabin_waypoint = {};
            void pause_travel() {
                boarding.reset();
                cabin_waypoint.reset();
                route.clear();
                trip.clear();
                approach.reset();
                pickup_arrival.reset();
                zone.reset();
            }
            void stop_travel() {
                pause_travel();
                loot.reset();
                walking_to.reset();
            }
        };
        std::map<player_id, guest_actor> guests;
        bool plan_guest_segment( guest_actor &remote, map &area, const tripoint_abs_ms &target,
                                 int radius, int stairs );
        bool next_guest_segment( guest_actor &remote, map &area );
        void update_guests( std::chrono::milliseconds elapsed, std::chrono::milliseconds work_elapsed,
                            std::chrono::milliseconds game_elapsed );
        time_point last_body_calendar;
        std::chrono::seconds last_body_action{ 0 };
        using monster_motions = std::map<entity_id, monster_motion>;
        // Set by the same comparisons that publish world-space changes.
        fling_queue flings;
        bool actor_pose_changed = true;
        monster_motions monsters;
        std::uint64_t monster_scan = 0;
        std::unordered_map<const monster *, monster_motions::iterator> monster_entries;
        std::map<int, npc_timing> npc_timings;
        struct flat_vehicle_state {
            world_position position;
            vehicle_motion motion;
            point_rel_ms low;
            point_rel_ms high;
            point_rel_ms pivot;
        };
        struct tracked_vehicle {
            std::optional<flat_vehicle_state> published;
            safe_reference<vehicle> source;
            entity_id id;
            bool seen = false;
        };
        std::map<const vehicle *, tracked_vehicle> vehicles_in_bubble;
        std::map<entity_id, tracked_item> key_items;
        step_sampler sample_step = nullptr;
        std::chrono::milliseconds next_escape_attempt{ 0 };
        combat_state local_combat;
        // Available native moves in thousandths, with no per-step rounding.
        std::int64_t activity_move_credit = 0;
        // UI only. The existing move credit remains the sole interaction gate.
        std::int64_t interaction_cost = 0;
        std::optional<std::chrono::milliseconds> interaction_finished;
        std::chrono::milliseconds craft_elapsed{ 0 };
        bool vehicle_controls_2d = false;
        std::uint64_t interaction_sequence = 0;
        std::function<void( avatar &, map & )> local_interaction;
        std::optional<boarding_route> boarding;
        std::optional<cabin_destination> cabin_goal;
        std::optional<cabin_destination> cabin_waypoint;
        static std::optional<world_position> next_cabin_waypoint( map &area, avatar &rider,
                const cabin_destination &goal, std::optional<cabin_destination> &waypoint,
                world_position previous );
        void remember_route_doors();
        std::map<tripoint_abs_ms, std::pair<ter_id, furn_id>> route_doors;
        std::vector<tripoint_abs_ms> travel_route;
        std::optional<tripoint_abs_ms> local_walk_target;
        // Session-only. Saving a walking character must not replay a menu command.
        std::unique_ptr<player_activity> approach;
        bool approach_ready = false;
        void check_local_approach();
        std::deque<encounter_request> encounters;
        bool valid_encounter( const encounter_request &request ) const;
        std::uint64_t encounter_sequence = 0;
        std::optional<tripoint_abs_ms> water_request;
        std::optional<tripoint_abs_ms> water_entry;
        std::chrono::milliseconds water_entry_expires{ 0 };
        bool declined_water = false;
        bool walking_overmap = false;
        std::uint64_t travel_mount_id = 0;
        std::optional<zone_walk> zone_destination;
        // The full loot continuation lives in Character::destination_activity.
        bool walking_loot = false;
        bool plan_walk_segment();
        bool plan_safe_segment( const tripoint_abs_ms &center, int radius );
        std::array<float, 2> walk_direction{};
        double distance_since_footstep = 0.0;
        double stamina_effort = 0.0;
};

} // namespace realtime

#endif // CATA_SRC_REALTIME_PLAYER_SIMULATION_H
