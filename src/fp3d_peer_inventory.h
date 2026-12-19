#pragma once

#include <chrono>
#include <array>
#include <map>
#include <set>
#include "fp3d_map.h"
#include "fp3d_crafting.h"
#include "fp3d_construction.h"
#include "sdl_wrappers.h"
#include <memory>
#include <optional>
#include "fp3d_inventory.h"
#include "fp3d_placement.h"
#include "fp3d_reload_wheel.h"
#include "realtime_item_work.h"
#include "fp3d_hud.h"
#include "fp3d_journal.h"

class player_activity;
enum efile_action : int;
namespace cataimgui { class window; }
namespace fp3d_multiplayer
{
struct peer_conversation;
std::string trade_request( std::uint64_t revision, std::uint64_t step, int command, int token,
                           int count );
std::string dialogue_request( std::uint64_t revision, std::uint64_t step, const std::string &action,
                              int option = -1, int person = -1, const std::string &camp_name = {} );

// true if the viewer is offering to teach, false if learning from this NPC.
using lesson_offers = std::map<int, std::map<std::string, bool>>;
struct animal_work_offer;
struct vehicle_work_offer;
struct camp_work_offer;
struct processor_work_offer;
struct craft_selection_offer;
struct station_offer;
struct implant_target_offer;
int guest_autopickup( avatar &viewer, map &here );
struct inventory_session {
    std::map<fp3d_inventory::pickup_source_key, fp3d_inventory::pickup_site> placement_sites;
    fp3d_reload_wheel::offer reload_offer;
    std::string reload_request;
    std::shared_ptr<animal_work_offer> animal;
    std::uint64_t animal_revision = 0;
    std::string animal_work( avatar &viewer, map &here, const JsonObject &obj, bool start );
    std::shared_ptr<processor_work_offer> processor;
    std::uint64_t processor_revision = 0;
    std::string processor_work( avatar &viewer, map &here, const JsonObject &obj, bool commit );
    std::shared_ptr<station_offer> station;
    std::uint64_t station_revision = 0;
    std::string station_work( avatar &viewer, map &here, const JsonObject &obj, bool commit );
    std::shared_ptr<camp_work_offer> bulletin;
    std::uint64_t board_revision = 0;
    std::chrono::steady_clock::time_point next_atlas{};
    std::string camp_work( avatar &viewer, map &here, const JsonObject &obj, bool commit );
    std::shared_ptr<vehicle_work_offer> garage;
    std::uint64_t garage_revision = 0;
    std::string vehicle_work( avatar &viewer, map &here, const JsonObject &obj, bool start );
    std::vector<fp3d_construction::project> build_catalogue;
    std::vector<fp3d_construction::peer_site> build_sites;
    std::uint64_t build_offer = 0, build_revision = 0, build_actor = 0;
    int build_project = -1;
    std::string preview_build( avatar &who, map &here, int project );
    bool commit_build( avatar &who, map &here, const JsonObject &obj );
    std::shared_ptr<craft_selection_offer> craft_offer;
    std::string step_craft( avatar &viewer, map &here, const JsonObject &obj,
                            bool answer, std::string &feedback );
    lesson_offers offered_lessons;
    std::set<int> offered_talk;
    std::shared_ptr<peer_conversation> conversation;
    std::string end_talk();
    std::string check_talk( const avatar &you, const map &here );
    std::string talk( avatar &you, map &here, const std::string &payload,
                      std::chrono::milliseconds action_time );
    std::uint64_t revision = 0;
    std::vector<item_location> items;
    std::map<unsigned, std::vector<item_location>> bionic_weapons;
    std::shared_ptr<implant_target_offer> bionic_targets;
    using game_party = std::map<int, item_location>;
    using game_offers = std::map<int, game_party>;
    game_offers invitations;
    std::chrono::steady_clock::time_point next_items{};
    std::uint64_t item_revision = 0;
    std::string last_items;
    struct operation_offer {
        tripoint_abs_ms couch;
        tripoint_abs_ms machine;
        bionic_id implant;
        int risk = 0;
        int cost = 0;
        std::vector<std::pair<item_location, int>> kits;
        item_location program;
        std::vector<std::string> losses;
        bool operator==( const operation_offer &rhs ) const {
            return couch == rhs.couch && machine == rhs.machine && implant == rhs.implant &&
                   risk == rhs.risk && cost == rhs.cost && kits == rhs.kits &&
                   program == rhs.program && losses == rhs.losses;
        }
    };
    using operation_offers = std::map<int, operation_offer>;
    operation_offers operations;
    using cell_offers = std::set<std::pair<int, int>>;
    cell_offers cells;
    // Only the host keeps the native response keys. Menu requests contain indices.
    struct grooming_offer {
        bool beard = false;
        std::vector<std::string> keys;
        bool operator==( const grooming_offer &rhs ) const {
            return beard == rhs.beard && keys == rhs.keys;
        }
    };
    using grooming_offers = std::map<int, grooming_offer>;
    grooming_offers styles;
    using mend_offers = std::map<int, std::vector<std::pair<fault_id, fault_fix_id>>>;
    mend_offers fixes;
    // Only the authority keeps source locations, recipe IDs and tool costs.
    struct document_offer {
        std::optional<efile_action> action;
        item_location other;
        item_location file;
        std::optional<recipe_id> recipe{};
        std::map<itype_id, int> writing{};
        std::vector<item_location> batch{};
        bool until_level = false;
        bool operator==( const document_offer &rhs ) const {
            return action == rhs.action && other == rhs.other && file == rhs.file &&
                   recipe == rhs.recipe && writing == rhs.writing && batch == rhs.batch &&
                   until_level == rhs.until_level;
        }
    };
    using document_offers = std::map<int, std::vector<document_offer>>;
    document_offers documents;
    using outfit_offers = std::map<int, std::vector<item_location>>;
    outfit_offers outfits;
    struct keg_offer {
        item_location liquid;
        int amount = 0;
        std::string fixture;
        bool operator==( const keg_offer &other ) const {
            return liquid == other.liquid && amount == other.amount && fixture == other.fixture;
        }
    };
    std::optional<keg_offer> keg;
    using pour_offers = std::map<int, std::vector<realtime::liquid_pour>>;
    pour_offers pours;
    // A peer selects a row, never a vehicle part or a liquid identity.
    struct tank_offer {
        std::shared_ptr<const player_activity> draft;
        bool operator==( const tank_offer &rhs ) const;
    };
    using tank_offers = std::map<int, std::vector<tank_offer>>;
    tank_offers tanks;
    using toolmod_offers = std::map<std::pair<int, int>, bool>;
    toolmod_offers toolmods;
    struct study_offer {
        item_location source;
        std::string spell;
        std::string required_class;
        bool known;
        bool operator==( const study_offer &rhs ) const {
            return source == rhs.source && spell == rhs.spell && required_class == rhs.required_class &&
                   known == rhs.known;
        }
    };
    using study_offers = std::map<int, std::vector<study_offer>>;
    study_offers lessons;
    struct robot_offers {
        using roster = std::vector<std::pair<std::uint64_t, mtype_id>>;
        roster targets;
        std::array<roster, 2> groups;
        bool operator!=( const robot_offers &rhs ) const {
            return targets != rhs.targets || groups != rhs.groups;
        }
    };
    robot_offers robots;
    realtime::phone_batch recovery;
    std::vector<item_location> worn_layers;
    std::chrono::steady_clock::time_point next_health{};
    std::uint64_t health_revision = 0;
    std::string last_health;
    std::vector<bodypart_id> item_parts;
    std::map<int, npc_orders::kind> offered_orders;
    std::chrono::milliseconds order_ready{};
    std::chrono::steady_clock::time_point next_people{};
    std::uint64_t order_revision = 0;
    std::string last_people;
    std::optional<tripoint_abs_ms> focus;
    std::optional<tripoint_abs_ms> menu_origin;
    std::map<tripoint_abs_omt, fp3d_map::marker_tint> markers;
    void restore_markers( const avatar &viewer, const std::set<tripoint_abs_omt> &surveyed );
    void append_markers( const avatar &viewer, fp3d_hud::data &hud ) const;
    std::chrono::steady_clock::time_point next_request{};
    std::string handle( avatar &viewer, map &here, const std::string &payload,
                        const std::set<tripoint_abs_omt> &surveyed = {},
                        std::chrono::milliseconds action_time = {} );
};

struct character_profile {
    struct skill_row {
        std::string name;
        std::string description;
        int practical;
        int theory;
        int exercise;
    };
    struct body_row {
        int current;
        int maximum;
        int encumbrance;
        int bleeding = 0;
    };
    std::string name;
    std::string job;
    std::array<int, 4> current{};
    std::array<int, 4> base{};
    int stamina = 0;
    int maximum = 0;
    int oxygen = 0;
    int oxygen_max = 0;
    int pain = 0;
    std::vector<bodypart_id> parts;
    std::map<bodypart_id, body_row> body;
    std::vector<std::pair<std::string, std::string>> needs;
    std::vector<std::pair<std::string, std::string>> effects;
    std::vector<std::string> effect_parts;
    std::vector<skill_row> skills;
    std::vector<trait_id> traits;
    std::vector<trait_id> starting;
    std::map<trait_id, std::pair<std::string, std::string>> mutations;
    std::map<trait_id, bool> active;
    std::map<std::string, std::string> widgets;
    void capture( avatar &you, bool health_only = false );
    void write( JsonOut &out ) const;
    bool read( const JsonObject &obj );
};

struct inventory_snapshot {
    std::vector<fp3d_inventory::placement_tile> placements;
    // The guest map has its own interpolated viewport.
    float map_tile_size = 0;
    double map_eye_x = 0;
    double map_eye_y = 0;
    character_profile profile;
    std::chrono::steady_clock::time_point next_health{};
    std::uint64_t health_revision = 0;
    bool read_health( const std::string &payload );
    struct recipe_filters {
        std::string search;
        std::string skill;
        std::optional<crafting_category_id> category;
        bool favorites_only = false;
        recipe_id selected;
        int batch = 1;
    } filters;
    // A request selects a row from an authority-issued catalogue, then a site from that preview.
    std::vector<fp3d_construction::project> build_catalogue;
    bool build_catalogue_ready = false;
    int build_project = -1;
    std::uint64_t build_offer = 0;
    std::vector<fp3d_construction::peer_site> build_sites;
    std::string build_details;
    void build_request( int project, int site = -1, const fp3d_construction::peer_decision &choice = {} );
    bool read_build( const std::string &payload );
    bool catalogue_loaded = false;
    std::vector<fp3d_crafting::entry> recipes;
    std::set<recipe_id> favorites;
    recipe_id preview;
    int batch = 0;
    std::vector<fp3d_crafting::detail_row> requirements;
    std::chrono::steady_clock::time_point next_preview{};
    std::chrono::steady_clock::time_point send_after{};
    void recipe_request( const recipe_id &id, int count, bool start = false, bool repeat = false );
    bool read_recipe( const std::string &payload );
    std::uint64_t craft_prompt_id = 0;
    std::string craft_prompt_title;
    std::vector<std::pair<std::string, std::string>> craft_prompt_rows;
    std::chrono::steady_clock::time_point next_craft_request{};
    bool read_craft_offer( const std::string &payload );
    void answer_craft( int row );
    std::vector<std::string> portrait_layers;
    SDL_Texture_Ptr portrait_texture( const avatar &context ) const;
    std::vector<trait_id> functioning;
    std::set<trait_id> ready;
    std::set<trait_id> needs_local_target;
    struct implant {
        bionic_id id;
        unsigned uid;
        bool powered;
        bool enough;
        int fuel;
        bool direct;
        bool socket = false;
        bool has_weapon = false;
        bool needs_free_hand = false;
        std::vector<std::string> candidates{};
        bool targeted = false;
        static implant capture( avatar &viewer, int index );
    };
    std::vector<implant> implants;
    std::optional<unsigned> target_implant;
    std::vector<std::string> target_sites;
    std::string power;
    std::string max_power;
    void ability( const std::string &verb, const std::string &id, unsigned uid, int value );
    matype_id style;
    std::vector<matype_id> styles;
    bool hands_free = false;
    void choose_style( const matype_id &id );
    void set_hands_free( bool enabled );
    fp3d_journal::model journal;
    int selected_person = -1;
    std::chrono::steady_clock::time_point next_people{};
    std::uint64_t order_revision = 0;
    bool read_people( const std::string &payload );
    int page = 0;
    tripoint_abs_omt player;
    std::optional<tripoint_abs_omt> objective;
    std::map<tripoint_abs_omt, fp3d_map::cell> atlas;
    fp3d_map::sightings sightings;
    std::map<tripoint_abs_omt, oter_id> terrain_ids;
    SDL_Texture_Ptr map_texture( const tripoint_abs_omt &center, int radius ) const;
    // Bind a map click to the vehicle shown when the panel opened.
    bool aboard = false;
    std::uint64_t driver_vehicle = 0;
    std::optional<tripoint_abs_omt> destination;
    std::optional<tripoint_abs_omt> map_center;
    std::optional<tripoint_abs_omt> map_selection;
    int map_radius = 12;
    std::optional<tripoint_abs_omt> atlas_center;
    int atlas_radius = 0;
    int atlas_offset = 0;
    bool atlas_dirty = false;
    std::chrono::steady_clock::time_point next_atlas{};
    std::string atlas_request();
    bool read_atlas( const std::string &payload );
    fp3d_map::model map_window( const tripoint_abs_omt &center, int radius ) const;
    void note( const tripoint_abs_omt &position, const std::string &text );
    bool focused = false;
    // Local view state: start with the nearby column, without locking to a tile.
    bool nearby_pickup = false;
    std::optional<fp3d_inventory::pickup_source_key> selected_source;
    std::optional<fp3d_inventory::pickup_source_key> requested_source;
    std::optional<fp3d_inventory::pickup_source_key> completed_source;
    std::string mine_search;
    std::string near_search;
    int mine_category = 0;
    int near_category = 0;
    bool inherit_pickup_view( const inventory_snapshot &previous );
    // Local one-shot popup, bound to the item identity, not the current row number.
    std::uint64_t corpse_menu_item = 0;
    std::string keg_contents;
    bool keg_drinkable = false;
    bool keg_empty = false;
    void drink_from_keg();
    void track( int id );
    lesson_offers lessons;
    void lesson( int id, const std::string &skill, bool teach,
                 const std::vector<int> &classmates = {} );
    void order( int id, npc_orders::kind command );
    void pickup_many( const std::vector<size_t> &indices, bool haul = false );
    fp3d_hud::data sidebar;
    std::vector<std::pair<std::string, std::string>> history;
    void update_sidebar( const fp3d_hud::data &hud );
    struct detail {
        std::string sprite;
        std::string variant;
        int count;
        bool worn;
        bool armor;
        int damage;
        bool craft;
        std::map<std::string, int> coverage;
        std::vector<size_t> pockets;
        std::uint64_t id = 0;
        int durability_damage = 0;
        int charges = 0;
        int ammo = 0;
        int progress = 0;
        double kelvin = 0;
        double rot = 0;
        std::string owner{};
        bool active = false;
        enum {
            food = 1, dose = 2, skim = 4, read = 8, study = 16, disassemble = 32, liquid = 64,
            unfold = 128, pulp = 256, butcher = 512, butcher_mask = 255 * butcher, meditate = 256 * butcher,
            mop_zone = 2 * meditate, fish_zone = 2 * mop_zone,
            mine_zone = 2 * fish_zone, trees_zone = 2 * mine_zone, planks_zone = 2 * trees_zone,
            fertilize_zone = 2 * planks_zone, hand_crank = 2 * fertilize_zone,
            play = 2 * hand_crank, relax = 2 * play,
            reel = 2 * relax, salvage = 2 * reel, outfit = 2 * salvage, drink = 2 * outfit
        };
        enum { inner = 1, outer = 2, sided = 4, hidden = 8, sortable = 16 };
        int layer_options = 0;
        int butcher_warnings = 0;
        int implant_risk = -1;
        int implant_cost = 0;
        bool implant_program = false;
        std::vector<std::string> implant_losses{};
        int actions = 0;
        std::vector<std::pair<int, bool>> compatible_tools{};
        bool switch_light = false;
        int disassembly_step = 1;
        std::vector<int> cell_targets{};
        struct study_option {
            std::string title;
            std::string consent;
            bool known;
        };
        std::vector<study_option> spells{};
        bool controller = false;
        bool infusion = false;
        int phone_count = 0;
        bool advanced_recovery = false;
        bool portable = false;
        std::string play_with = {};
        bool haulable = false;
        bool connect = false;
        bool disconnect = false;
        int repair_tool = -1;
        bool repeat_mending = false;
        int heat_pack = -1;
        bool automatic = false;
        int heat_kind = 0;
        std::vector<std::pair<int, int>> heat_outputs = {};
        int heat_ml = 0;
        int heat_mg = 0;
        bool heat_frozen = false;
        int wash_tool = -1;
        int wash_options = 0;
        bool beard = false;
        std::vector<std::string> styles{};
        std::vector<std::string> fixes{};
        std::vector<std::string> documents{};
        std::vector<std::string> erase_files{};
        std::vector<std::string> ebooks{};

        int ebook_slot( size_t i ) const {
            return static_cast<int>( documents.size() + erase_files.size() + i );
        }
        std::vector<std::string> tent_directions{};
        struct pour_limit {
            int available;
            int amount;
            int target = -1; // Only direct, visible item pockets can accept drops.
            int pocket = -1;
        };
        std::vector<std::pair<std::string, pour_limit>> fill_targets{};
        std::vector<std::pair<std::string, pour_limit>> ground_targets{};
        std::vector<std::pair<std::string, pour_limit>> supplies{};
        bool tank_supply = false;
        std::string source_liquid{};
        std::string source_terrain{};
        std::string source_furniture{};
        std::vector<bodypart_id> treatment{};
        bool needs_thaw = false;
    };
    struct heating_option {
        std::string key;
        std::string label;
        int kinds;
        int capacity_ml; // zero for direct heating of one item
        int cost_per_use;
        int remaining;
    };
    std::vector<heating_option> heaters;
    int heat_cost( size_t source, const std::vector<size_t> &selection, int quantity = 0 ) const;
    std::vector<detail> details;
    int pickup_flags = 0;
    std::vector<std::string> pickup_patterns;
    std::string pickup_draft;
    std::vector<std::string> robots;
    std::array<int, 2> robot_groups{};
    fp3d_inventory::model view;
    double weight = 0;
    double capacity = 0;
    std::string stamina;
    std::string feedback;
    int requested_program = 0;
    bool activity_started = false;
    std::string description;
    std::uint64_t revision = 0;
    std::string pending;
    std::uint64_t item_revision = 0;
    std::chrono::steady_clock::time_point next_items{};
    std::shared_ptr<inventory_snapshot> refreshed;
    bool read_rows( const JsonObject &obj, const character_profile &body );
    bool read_items( const std::string &payload );
    bool apply_items( fp3d_inventory::model &shown, std::set<size_t> &selected );
    bool read( const std::string &payload );
    static std::string wash_label( int choice );
    std::optional<size_t> pour_offer( size_t index, int target, int pocket ) const;
    void request( size_t index, const std::string &verb, int slot = -1, int pocket = -1,
                  const std::vector<size_t> &selection = {}, int heat_output = -1,
                  int insert_quantity = 0, bool focus_source = false );
};
}
namespace fp3d_modern_ui
{
std::unique_ptr<cataimgui::window> open_peer_inventory(
    const std::shared_ptr<fp3d_multiplayer::inventory_snapshot> &snapshot );
}
