#pragma once

#include <array>
#include <chrono>
#include <deque>
#include "realtime_furniture.h"
#include "fp3d_fast.h"
#include "fp3d_input.h"
#include "realtime_monster_life.h"
#include "realtime_evolution.h"
#include "fp3d_spell_preview.h"
#include "fp3d_spell_fx.h"
#include "fp3d_debris.h"
#include "reach_feedback.h"
#include "modern_2d_camera.h"
#include "type_id.h"
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include "realtime_atm.h"
#include "realtime_monster_tether.h"
#include "realtime_vehicle.h"
#include <set>
#include <string>
#include <utility>
#include <vector>
#include <tuple>

namespace realtime { class native_player_simulation; class pending_game_save; struct spell_offer; enum class spell_refusal; }
enum action_id : int;
class cata_path;
class JsonOut;
class field;
class map;
class map_stack;
class vpart_position;
namespace fp3d_vehicle { struct vehicle_view; }
namespace fp3d_targeting { struct target; }
#include "safe_reference.h"
#include "realtime_cooperation.h"
#include "fp3d_hud.h"
#include "messages.h"
#include "weapon_mode.h"
#include "fp3d_peer_vehicle.h"
#include "fp3d_peer_impacts.h"
#include "fp3d_realtime_sct.h"
#include "fp3d_respawn_picker.h"
#include "fp3d_sprite_walk.h"
#include "fp3d_creature_walk.h"
#include "fp3d_map.h"
#include "lightmap.h"
#include "sounds.h"

class item;

class avatar;
class Character;
namespace cataimgui { class window; }
namespace fp3d_multiplayer
{
bool peer_activity_visible( const std::string &id );

struct peer_grid {
    std::uint64_t id = 0;
    int charge = 0;
    int capacity = 0;
    enum state { enabled = 1, available = 2, lamp = 4 };
    std::vector<std::pair<std::string, int>> parts;
    bool lit() const;
    bool operator==( const peer_grid &other ) const {
        return id == other.id && charge == other.charge && capacity == other.capacity &&
               parts == other.parts;
    }
};

struct peer_tile {
    std::string first;
    std::string second;
    std::string item;
    std::uint64_t token = 0;
    int door = 0;
    std::string vehicle = {};
    int rotation = 0;
    bool remembered = false;
    std::string trap_id = {};
    std::string field_id = {};
    int intensity = 0;
    bool cargo = false;
    bool vehicle_bench = false;
    std::uint64_t cart = 0;
    // Host-only identity for a distant cargo offer. The client sees only availability.
    std::uint64_t cargo_part = 0;
    std::uint64_t controls = 0;
    std::vector<std::pair<std::string, int>> other_fields = {};
    // Ordered bottom to top. A single ordinary item needs only its sprite.
    std::vector<std::pair<std::string, int>> pile = {};
    std::optional<peer_grid> grid = {};
    // Local metadata derived from snapshot/delta membership. Excluded from equality.
    std::uint64_t changed_at = 0;
    // Sent independently so light changes do not invalidate interactions.
    lit_level light = lit_level::LIT;
    bool covered = false;
    int pixel_light = -1; // Visible-only lighting sample. Older hosts send just light and roof.
    std::string graffiti = {};
    bool floor_mark = false;
    bool unfinished = false;
    // Only sent for stacks the viewer can currently interact with.
    std::vector<std::uint64_t> stack_ids = {};
    std::uint64_t chassis = 0;
    std::uint64_t seat = 0;
    bool exit_seat = false;
    // The host revalidates the exact part. The guest only needs the
    // available action and tile revision.
    std::uint64_t door_part = 0;
    // Keep the tile interaction even when the continuous body covers a
    // different grid square after rotation.
    std::uint64_t sprite_vehicle = 0;
    // Observer-specific labels. Never carried into terrain memory.
    std::string inspection_text = {};
    std::string writing = {}; // Visible signs and graffiti, filtered by the host for this viewer.
    // Host terrain and furniture flags for this visible cell. Up = 1, down = 2.
    int stair_directions = 0;
    unsigned furniture_turns = 0; // Player rotation in addition to automatic facing.
    bool climb_back = false; // Unpaired down stair directly over this viewer's feet.
    enum : int { can_hold = 1, can_wear = 2, can_use = 4 };
    int ground_actions = 0;
    bool washable = false;
    bool revivable = false; // Any visible item in the stack, including buried corpses.
    // Client-only autotiling. Never affects host interaction revisions.
    uint8_t terrain_connections = 0;
    uint8_t terrain_rotation = 0;
    uint8_t furniture_connections = 0;
    uint8_t furniture_rotation = 0;
    // Client only. Ground spills invalidate pickups, not inspection of the same vehicle.
    std::uint64_t vehicle_since = 0;
    bool offers_stairs( int direction ) const;
    bool offers_vault() const;
    void capture_vehicle_door( const vpart_position &vp, bool outside );
    void capture_parked_access( map &here, const avatar &viewer, const vpart_position &vp );
    bool operate_vehicle_door( avatar &viewer, map &here, const vpart_position &vp ) const;
    void capture_surface( map &here, const tripoint_bub_ms &tile, const avatar &viewer );
    void capture_appliance( const vpart_position &mount, std::pair<int, int> power );
    void capture_fields( const field &effects );
    // Host only. A distant item is visible, but grants no pickup token.
    safe_reference<class item> visible_top = {};
    // Visual identity of the visible top item, independent of the pickup token.
    std::string item_variant = {};
    enum class part_state : int { normal, open, broken };
    part_state vehicle_state = part_state::normal;
    std::string visible_item_variant() const;
    class item *capture_items( map_stack &stack );
    bool shows_corpse() const;
    bool is_atm() const;
    bool operator==( const peer_tile &other ) const {
        return first == other.first && second == other.second && item == other.item &&
               item_variant == other.item_variant && vehicle_state == other.vehicle_state &&
               token == other.token && door == other.door && vehicle == other.vehicle &&
               sprite_vehicle == other.sprite_vehicle && inspection_text == other.inspection_text &&
               writing == other.writing && stair_directions == other.stair_directions &&
               furniture_turns == other.furniture_turns &&
               climb_back == other.climb_back &&
               washable == other.washable && revivable == other.revivable &&
               ground_actions == other.ground_actions &&
               rotation == other.rotation && remembered == other.remembered &&
               trap_id == other.trap_id && field_id == other.field_id && intensity == other.intensity && cargo == other.cargo &&
               vehicle_bench == other.vehicle_bench && cart == other.cart &&
               controls == other.controls && other_fields == other.other_fields &&
               chassis == other.chassis && seat == other.seat && exit_seat == other.exit_seat &&
               door_part == other.door_part && cargo_part == other.cargo_part &&
               pile == other.pile && grid == other.grid && graffiti == other.graffiti &&
               floor_mark == other.floor_mark && unfinished == other.unfinished &&
               stack_ids == other.stack_ids;
    }
};
using visible_map = std::map<std::pair<int, int>, peer_tile>;
struct peer_storey_tile {
    std::string terrain;
    std::string furniture;
    bool remembered = false;
    bool covered = true;
    unsigned furniture_turns = 0;
    bool operator==( const peer_storey_tile &other ) const {
        return terrain == other.terrain && furniture == other.furniture &&
               furniture_turns == other.furniture_turns &&
               remembered == other.remembered && covered == other.covered;
    }
};
using peer_storeys = std::map<tripoint_abs_ms, peer_storey_tile>;
using visible_vehicles = std::map<std::uint64_t, std::shared_ptr<const fp3d_vehicle::vehicle_view>>;
struct inventory_session;
struct peer_terrain_art;
struct peer_map {
    std::optional<tripoint_abs_ms> peek_window;
    tripoint_abs_ms peek_body = tripoint_abs_ms::zero;
    std::uint64_t peek_sequence = 0;
    std::uint64_t published_peek = 0;
    bool peek_inside = false;
    bool validate_peek( const avatar &viewer, const map &here );
    std::chrono::steady_clock::time_point next_look{};
    std::string look( avatar &viewer, map &here, const std::string &request );
    std::chrono::steady_clock::time_point next_preview{};
    std::string spell_preview( avatar &viewer, const std::string &request );
    std::optional<realtime::atm_funds> atm;
    std::uint64_t atm_revision = 0;
    struct atm_trip {
        tripoint_abs_ms site;
        std::uint64_t fixture;
        std::uint64_t arrived = 0;
    };
    std::shared_ptr<atm_trip> visiting_atm;
    std::uint64_t atm_arrival_for( const avatar &viewer, const map &here ) const;
    std::uint64_t atm_ready = 0;
    vehicle_session cabin;
    std::vector<std::string> field_tools;
    std::vector<std::pair<std::uint64_t, std::string>> fire_tinder;
    std::vector<std::string> self_spells;
    std::string last_spell;
    // Only the owner receives learned spell ids and ranges at the current level.
    std::map<std::string, int> aimed_spells;
    // Spell legality is decided by the host's world distance setting.
    bool circular_spell_range = true;
    std::shared_ptr<const realtime::spell_offer> payment;
    realtime::spell_refusal payment_warning{};
    void publish_payment( avatar &viewer, JsonOut &out );
    static std::map<std::string, int> aimed_options( const avatar &viewer );
    visible_map cells;
    // Client-local identity of terrain, ground sprites and roof coverage.
    // Vehicle-only updates retain it. A full packet always starts a new
    // identity even when two sessions have the same wire revision.
    std::uint64_t received_map_serial = 0;
    // Local render definitions only, never a source of map knowledge.
    std::shared_ptr<peer_terrain_art> terrain_art;
    // Other floors are visual only: never use this for collision or interact requests.
    peer_storeys storeys;
    std::chrono::steady_clock::time_point next_storeys{};
    peer_storeys capture_storeys( const avatar &viewer, const map &here ) const;
    visible_vehicles vehicles;
    visible_vehicles previous_vehicles;
    // Client-only artwork for partially occluded, stationary vehicles.
    // Never used for seat selection, interaction or world snapshots.
    visible_vehicles parked_art;
    void update_parked_art( const visible_map &next, const visible_vehicles &cars );
    std::chrono::steady_clock::time_point vehicle_time{};
    std::uint64_t vehicle_tick = 0;
    fp3d_map::sightings sightings;
    bool night_vision = false;
    bool underwater = false;
    std::chrono::steady_clock::time_point next_observation{};
    std::map<std::tuple<int, int, int>, std::pair<std::string, std::string>> explored;
    std::set<tripoint_abs_omt> surveyed;
    bool memory_dirty = false;
    bool save_memory( const cata_path &dir, const std::string &id,
                      realtime::pending_game_save *pending = nullptr );
    bool load_memory( const cata_path &dir, const std::string &id );
    std::map<std::uint64_t, safe_reference<item>> objects;
    std::uint64_t last_object = 0;
    std::uint64_t last_action = 0;
    std::uint64_t held_spell_sequence = 0;
    std::chrono::steady_clock::time_point spell_deadline{};
    void expire_spell( avatar &viewer, bool disconnected );
    std::chrono::steady_clock::time_point next_action{};
    bool interact( avatar &viewer, const std::string &payload, int *stairs = nullptr,
                   std::optional<tripoint_abs_ms> *walk = nullptr,
                   realtime::native_player_simulation *authority = nullptr );
    int z = 0;
    std::uint64_t version = 0;
    bool force_full = false;
    bool current_target( const std::pair<int, int> &key, std::uint64_t revision ) const;
    bool same_vehicle( const std::pair<int, int> &key, std::uint64_t revision ) const;
    int overlay_connections( const std::pair<int, int> &pos, const std::string &id, bool field ) const;
    bool apply( const std::string &payload, bool full );
    void write_cells( JsonOut &out, visible_map &next, bool full ) const;
    bool publish( avatar &viewer, const std::string &connection, std::uint64_t tick,
                  inventory_session *panel = nullptr );
};

bool guest_sees( const avatar &viewer, const avatar &other );
bool guest_sees_tile( const avatar &viewer, const tripoint_abs_ms &position );

void apply_item_variant_option( const std::string &id, std::string &variant );

// Logical layers, before the local tileset resolves variants and looks_like.
struct player_outfit {
    static constexpr size_t layer_limit = 64;
    std::string base;
    bool male = false;
    std::vector<std::pair<std::string, std::string>> overlays;
    // Only outwardly visible player effects. NPCs have their own effects list.
    std::vector<std::string> badges;
    static player_outfit capture( const Character &who );
    void write_changes( JsonOut &out, const player_outfit *previous ) const;
    bool operator==( const player_outfit &other ) const {
        return base == other.base && male == other.male && overlays == other.overlays &&
               badges == other.badges;
    }
};

std::string working_name( const std::string &name, const realtime::work_status &work );

struct peer_pose {
    std::uint64_t id = 0;
    double x = 0;
    double y = 0;
    int z = 0;
    std::string nickname;
    std::vector<std::string> layers;
    bool left = false;
    std::optional<player_outfit> outfit;
    enum state { running = 1, crouching = 2, prone = 4, swimming = 8, sleeping = 16,
                 passenger = 32, driving = 64, busy = 128, dead = 256, hauling = 512, glider = 1024
               };
    int flags = 0;
    // The physical seat need not project to the rider's rounded map tile.
    std::uint64_t chassis = 0;
    int mount_x = 0;
    int mount_y = 0;
    realtime::work_status job = {};
    std::optional<nc_color> map_color;
    std::uint64_t position_tick = 0;
    std::uint64_t cabin_tick = 0;
    std::optional<std::array<double, 2>> cabin_offset = {};
    std::optional<float> attack_progress = {};
    std::optional<realtime::furniture_drag> drag = {};
    static int posture( const Character &who, const map &area );
    static fp3d_sprite_walk::gait walking_gait( int posture );
};

struct creature_pose : peer_pose {
    // A nearby actor can update several times between samples of a distant one.
    struct interpolation {
        double from_x = 0;
        double from_y = 0;
        double seconds = .1;
        std::chrono::steady_clock::time_point started{};
    } motion;
    // Reliable deltas may omit a row that returned to its baseline after a UDP move.
    struct transform {
        double x, y;
        bool left;
    };
    std::optional<transform> reliable_position;
    std::optional<realtime::monster_tether_ref> tether;
    std::uint64_t motion_tick = 0;
    std::string speech;
    int health = 0;
    int max_health = 0;
    int speed = 0;
    int size_override = 0; // A visible monster's current size when changed by effects.
    std::optional<float> action_progress;
    bool melee_windup = false;
    int fall_frame = -1;
    int attack_frame = -1;
    realtime::evolution::transition evolution{};
    bool evolving = false;
    std::string stance;
    std::vector<std::string> effects;
    std::string attitude;
    bool sees_player = false;
    std::optional<bool> hit_bar; // Older hosts omit the player-hit timer.
    std::string attitude_icon() const;
    std::string display_name;
    int behavior = -1;
    std::string activity;
    bool pet = false;
    bool serviceable = false;
    bool following = false;
    bool guarding = false;
    bool speaking = false;
    bool can_talk = false;
    bool at_camp = false;
    bool on_assignment = false;
    bool actor_only = false; // Exact sight authorized this sprite, not its terrain.
    struct special_state {
        int cooldown;
        bool enabled;
    };
    std::map<std::string, special_state> specials;
};
struct creature_impact {
    std::uint64_t serial;
    std::uint64_t entity;
    int damage;
    int hp;
    int maximum;
    bool died;
    bool collapse = false;
};
struct projectile_visual {
    std::uint64_t serial;
    fp3d_projectile_fx::kind type;
    std::vector<tripoint_abs_ms> path;
    std::chrono::steady_clock::time_point created;
    fp3d_projectile_fx::trace_offsets offsets{};
    bool presented = false;
};
struct combat_caption {
    std::uint64_t serial;
    point position;
    point drift;
    int damage;
    int hp;
    int maximum;
    game_message_type quality;
    std::string part;
    std::uint64_t player = 0;
};
struct creature_frame {
    std::vector<combat_caption> captions;
    std::vector<projectile_visual> projectiles;
    std::vector<fp3d_spell_fx::effect> spell_effects;
    std::vector<fp3d_debris::burst> debris;
    std::uint64_t last_impact = 0;
    std::vector<creature_impact> impacts;
    std::uint64_t tick = 0;
    int z = 0;
    std::map<std::uint64_t, std::string> rows;
    struct sample {
        double x;
        double y;
        int hp;
        bool left;
    };
    std::map<std::uint64_t, sample> positions;
    static creature_frame capture( const avatar &viewer, std::uint64_t tick,
                                   const creature_frame *defer_distant = nullptr );
    std::string encode( const creature_frame &previous ) const;
};
std::string capture_creatures( const avatar &viewer, std::uint64_t tick );

struct peer_environment {
    unsigned seed = 0;
    int day_minutes = 0;
    int turn = 0;
    int season = 0;
    std::string weather;
    int centigrade_hundredths = 0;
    int wind_direction = 0;
    int wind_speed = 0;
    bool lightning = false;
    void write_changes( JsonOut &out, const std::optional<peer_environment> &previous ) const;
};
extern thread_local int rendering_season;

std::string browse_request( const tripoint_abs_ms &tile );
struct inventory_snapshot;
enum class panel_action;
struct peer_talk_ui;
// Optional field on the reliable input stream. The default preserves the
// unrestricted view of clients without a directional sight preference.
enum class peer_sight : int { all, planar, overhead, camera };

struct peer_view {
    std::optional<peer_environment> environment;
    std::shared_ptr<inventory_snapshot> inventory;
    std::shared_ptr<peer_talk_ui> talking;
    void request_dialogue( const std::string &connection, std::uint64_t entity );
    void receive_talk( const std::string &payload );
    void service_talk( const std::string &connection );
    std::chrono::steady_clock::time_point inventory_deadline{};
    int inventory_start_page = 0;
    action_id inventory_start_action{};
    std::uint64_t ground_action_id = 0;
    // The temporary guest WORLD is destroyed before the first playable frame.
    std::vector<mod_id> room_mods;
    std::uint64_t pickup_request = 0;
    fp3d_input::movement_keys movement_keys;
    void request_inventory( const std::string &connection, int page = 0, action_id action = {} );
    void request_pickup( const std::string &connection, bool browse );
    void receive_inventory( const std::string &payload );
    peer_map terrain;
    // The guest redraws the same received terrain between network updates.
    // Keep stable iterators for those presentation frames and rebuild them
    // whenever a new terrain revision replaces the map.
    std::vector<peer_pose> players;
    fp3d_sprite_walk::tracker steps;
    fp3d_creature_walk::tracker creature_steps;
    std::map<std::uint64_t, creature_pose> creatures;
    realtime::life::queue collapses;
    std::uint64_t creature_tick = 0;
    int creature_level = 0;
    std::chrono::steady_clock::time_point creature_time{};
    bool apply_creatures( const std::string &payload );
    std::pair<double, double> creature_position( const creature_pose &actor, double age ) const;
    bool creature_sprite_visible( const creature_pose &actor ) const;
    bool show_monster_health( const creature_pose &actor, std::chrono::steady_clock::time_point now ) const;
    std::vector<realtime::monster_tether_line> monster_tethers( const std::vector<peer_pose> &display,
            std::chrono::steady_clock::time_point now ) const;
    struct combat_text {
        std::uint64_t entity;
        int damage;
        int hp;
        int maximum;
        std::chrono::steady_clock::time_point time;
        std::optional<std::pair<double, double>> last_position;
    };
    std::vector<combat_text> hits;
    scrollingcombattext captions;
    fp3d_realtime_sct::clock caption_clock;
    std::chrono::steady_clock::time_point caption_time{};
    struct caption_line {
        point center;
        std::string first;
        std::string second;
        int primary;
        int secondary;
        int align;
    };
    std::vector<caption_line> caption_lines;
    std::deque<projectile_visual> projectiles;
    mutable fp3d_spell_fx::queue spell_effects;
    mutable fp3d_debris::queue debris;
    std::optional<float> attack_progress;
    std::optional<std::pair<int, int>> attack_anchor;
    float attack_scale = 0;
    struct remote_bar {
        float x, y, scale, progress;
    };
    std::vector<remote_bar> remote_bars;
    void add_hit( std::uint64_t entity, int damage, int hp, int maximum );
    fp3d_hud::data hud;
    // The visible sprite can differ from the logical item used by controls.
    std::string held_sprite;
    std::vector<weapon_mode::option> weapon_choices;
    struct tile_inspection {
        tripoint_abs_ms position;
        int distance;
        std::uint64_t revision;
        lit_level light;
        bool perspective;
        std::chrono::steady_clock::time_point expiry;
        std::string icon = {};
        std::string prompt = {};
        std::vector<fp3d_hud::data::message_entry> lines = {};
    };
    std::optional<tile_inspection> inspection;
    std::optional<tripoint_abs_ms> look_target;
    std::chrono::steady_clock::time_point next_look{}, look_expiry{};
    std::uint64_t look_serial = 0, accepted_look = 0, look_version = 0;
    std::vector<fp3d_hud::data::message_entry> look_lines;
    std::string look_request();
    void receive_look( const std::string &payload );
    std::optional<fp3d_spell_mode::preview> spell_overlay;
    std::optional<tripoint_abs_ms> preview_target;
    std::optional<tripoint_abs_ms> preview_origin;
    std::optional<tripoint_abs_ms> held_spell_target;
    std::string preview_id;
    std::string preview_wand;
    std::uint64_t preview_owner = 0;
    bool preview_visible = false;
    const fp3d_spell_mode::preview *visible_spell_overlay() const;
    std::uint64_t preview_serial = 0;
    std::uint64_t accepted_preview = 0;
    std::chrono::steady_clock::time_point next_preview{}, preview_expiry{};
    std::string preview_request( const std::string &id, const tripoint_abs_ms &tile );
    void receive_preview( const std::string &payload );
    void inspect_tile( const std::optional<tripoint_abs_ms> &position, bool perspective,
                       std::uint64_t entity = 0, const fp3d_targeting::target *picked = nullptr );
    std::vector<Messages::recent_message_info> history;
    void log_event( fp3d_hud::data &data, const std::string &text, nc_color color );
    std::optional<fp3d_hud::activity_view> work;
    std::string work_id;
    int requested_program = 0;
    int program = 0;
    std::uint64_t game_job = 0;
    std::string cancel_request();
    bool cancel_work( const std::string &connection );
    std::optional<fp3d_hud::command> hud_action( int x, int y ) const;
    vehicle_dashboard dashboard;
    std::optional<vehicle_dashboard> device_menu;
    struct payment_step {
        std::string title;
        std::vector<std::string> labels;
        std::string checked;
        size_t first = 0;
    };
    struct selection_list {
        std::vector<payment_step> steps;
        std::vector<int> answers;
        std::uint64_t assignment = 0;
        bool cable = false;
        std::uint64_t link_first = 0;
        bool link_more = false;
        std::chrono::steady_clock::time_point link_wait_until{};
        std::vector<std::pair<std::uint64_t, std::string>> options;
        std::string reply( std::uint64_t sequence, std::uint64_t selected ) const;
    };
    selection_list selection_offer;
    std::optional<selection_list> selection_menu;
    std::uint64_t selection_answered = 0;
    void send_dashboard( const std::string &connection, int row );
    bool hud_hit( int x, int y, bool include_inspection = true ) const;
    bool primary_capture = false;
    struct pointer_action {
        double bearing = 0;
        std::string ranged_mutation;
        std::uint64_t melee_target = 0;
        bool thrust = false;
        std::optional<tripoint_abs_ms> aim;
        std::optional<float> pitch;
    };
    std::optional<pointer_action> pressed_action;
    // Consumed once, through the same reliable command as a manual swing.
    std::uint64_t confirmed_npc_attack = 0;
    std::optional<std::chrono::steady_clock::time_point> secondary_press;
    right_camera_drag map_drag;
    modern_2d_camera map_pan;
    std::optional<std::chrono::steady_clock::time_point> reload_started;
    int reload_key = 0;
    int interact_key = 0;
    int preferred_stance = 0;
    void suspend_local_input( const std::string &connection );
    std::string reload_request;
    std::vector<std::string> reload_labels;
    bool cycle_mode = false;
    bool armed_throw = false;
    bool throwing = false;
    int aim_range = 0;
    int displayed_aim_range = 0;
    bool displayed_square_spell = false;
    int visible_aim_range( bool fresh_aim, bool pointer_mode, bool braced ) const;
    std::string reach_weapon;
    modern_reach::feedback reach;
    std::optional<float> steadiness;
    std::optional<std::pair<float, float>> aim_anchor;
    int ping = 0;
    int zoom = 16;
    struct action_target {
        int x;
        int y;
        int mouse_x;
        int mouse_y;
        int door;
        std::uint64_t token;
        std::uint64_t revision;
        bool cargo;
        std::uint64_t controls;
        bool distant;
        bool wheel = false;
        std::uint64_t entity = 0;
        bool banking = false;
    };
    std::optional<std::pair<std::uint64_t, action_target>> pending_atm;
    std::optional<action_target> take_atm_arrival();
    void open_atm();
    bool open_writing( const action_target &at );
    struct tile_press {
        tripoint_abs_ms position;
        std::uint64_t revision;
        std::chrono::steady_clock::time_point started;
        std::uint64_t entity;
    };
    enum class tile_gesture { none, tap, wheel };
    std::optional<tile_press> held_tile;
    tile_gesture poll_tile_press( const tripoint_abs_ms &position, bool pressed, bool released,
                                  std::chrono::steady_clock::time_point now, std::uint64_t entity = 0 );
    struct assist_option {
        realtime::assist_target job;
        bool stop = false;
    };
    std::optional<assist_option> assist_menu;
    std::optional<assist_option> held_assist;
    std::chrono::steady_clock::time_point assist_started{};
    void send_assist( const std::string &connection );
    bool assist_wheel = false;
    std::optional<assist_option> assist_for( std::uint64_t entity ) const;
    std::optional<action_target> target;
    std::optional<action_target> job_menu_target;
    std::uint64_t job_menu_request = 0;
    std::uint64_t job_menu_offer = 0;
    std::vector<vehicle_device> job_menu_rows;
    std::vector<int> processor_limits;
    std::map<size_t, std::string> install_types;
    std::vector<std::pair<std::string, std::string>> variant_rows;
    std::optional<std::string> install_variant;
    std::vector<std::pair<std::string, std::string>> field_rows;
    // Keep labels and absolute endpoints alive for the entire connection menu.
    std::vector<std::pair<std::pair<int, int>, std::string>> grid_rows;
    std::vector<std::pair<std::uint64_t, std::string>> tinder_rows;
    std::vector<std::pair<std::string, std::string>> spell_rows;
    std::uint64_t spell_entity = 0;
    bool spell_ground = false;
    enum class spell_menu_state { none, occupied, ready, expired };
    spell_menu_state aimed_menu = spell_menu_state::none;
    std::uint64_t collect_aimed_spells( const action_target &at );
    void refresh_aimed_spells( const action_target &at );
    std::optional<size_t> recast_row() const;
    struct pump_row {
        std::string label;
        std::string refund;
        std::string tool;
        int price;
        int maximum;
    };
    std::vector<pump_row> pump_rows;
    std::string atm_caption;
    void receive_job_menu( const std::string &payload );
    std::shared_ptr<cataimgui::window> menu;
    std::uint64_t pending_peek = 0;
    std::chrono::steady_clock::time_point peek_deadline{};
    std::weak_ptr<cataimgui::window> quick_actions_menu;
    bool quick_grab = false;
    std::optional<panel_action> quick_spell;
    std::optional<action_target> activity_target( panel_action action, point anchor ) const;
    void open_quick_actions();
    bool open_spell_list( bool recast );
    void open_wait_menu();
    std::shared_ptr<respawn_picker> respawning;
    bool drop_prompt = false;
    std::uint64_t water_prompt = 0;
    std::uint64_t water_answered = 0;
    std::uint64_t water_menu = 0;
    std::uint64_t death_tick = 0;
    respawn_targets living;
    bool respawn_failed = false;
    bool room_start = false;
    bool return_to_lobby = false;
    void service_menu( const std::string &connection );
    struct player_label {
        int x;
        int y;
        std::string nickname;
        std::string speech;
        std::uint64_t entity = 0;
        int body_y = 0;
    };
    std::vector<player_label> labels;
    std::uint64_t hit_sequence = 0;
    std::uint64_t audio_sequence = 0;
    std::vector<sounds::realtime_sound_marker> sound_markers;
    std::chrono::steady_clock::time_point sound_deadline{};
    std::vector<std::tuple<point, int, float>> sound_labels;
    static peer_view *presented;
    bool hud_in_overlay = false;
    void queue_hud_below_menu();
    std::vector<peer_pose> previous;
    struct motion_sample {
        realtime::vehicle_pose pose;
        int z = 0;
        int pivot_x = 0;
        int pivot_y = 0;
        std::uint64_t stamp = 0;
        std::chrono::steady_clock::time_point received{};
        realtime::vehicle_pose from{};
        double seconds = .05;
        realtime::vehicle_pose at( std::uint64_t id, std::chrono::steady_clock::time_point time ) const;
        void bind_rider( peer_pose &rider ) const;
    };
    using vehicle_samples = std::map<std::uint64_t, motion_sample>;
    vehicle_samples current_chassis;
    std::map<std::uint64_t, realtime::vehicle_pose> visual_chassis;
    void record_chassis( std::uint64_t id, motion_sample sample );
    void project_vehicles( std::vector<peer_pose> &display, std::chrono::steady_clock::time_point time );
    // Rendering only. Network positions and interaction targets stay authoritative.
    struct walk_preview {
        double dx = 0;
        double dy = 0;
        double x = 0;
        double y = 0;
        struct prediction {
            std::uint64_t sequence;
            double dx, dy;
            std::chrono::steady_clock::time_point time;
        };
        std::deque<prediction> pending;
        std::uint64_t first_input = 0;
        std::uint64_t acknowledged = 0;
        std::uint64_t id = 0;
        int level = 0;
        bool blocked = false;
        std::chrono::steady_clock::time_point frame{};
        void input( int horizontal, int vertical, double heading, std::uint64_t sequence );
        void correct( const peer_pose &now, const peer_pose &old, std::uint64_t ack );
        void project( peer_pose &pose, std::chrono::steady_clock::time_point now,
                      double age, int ping );
    } preview;
    std::uint64_t spatial_tick = 0;
    std::uint64_t reliable_barrier = 0;
    std::uint64_t input_ack = 0;
    std::chrono::steady_clock::time_point last_input_sent{};
    std::optional<fp3d_net::held_motion> last_held;
    peer_sight sent_sight = peer_sight::all;
    bool sent_primary = false;
    bool sent_targeting = false;
    bool input_changed( const fp3d_net::held_motion &held, bool primary, bool targeting ) const;
    std::optional<fp3d_net::held_motion> sampled;
    std::chrono::steady_clock::time_point sampled_at{};
    bool flush_motion( const std::string &connection );
    void apply_fast( const fp3d_net::fast_message &msg, double jitter_ms );
    double interpolation_seconds = .05;
    std::chrono::steady_clock::time_point pose_time{};
    std::uint64_t tick = 0;
    std::uint64_t version = 0;
    std::uint64_t sequence = 0;
    std::uint64_t action_sequence = 0;
    std::uint64_t held_spell_sequence = 0;
    std::chrono::steady_clock::time_point next_spell_hold{};
    void release_spell( const std::string &connection );
    std::uint64_t pending_pickup = 0;
    std::uint64_t pending_corpse_menu = 0;
    std::chrono::steady_clock::time_point next_input{};
    bool apply_terrain( const std::string &payload, bool full );
    bool apply_poses( const std::string &payload );
    void draw( const std::string &connection );
    dashboard_interact_press dashboard_press;
};
}
