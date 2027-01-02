#pragma once

#include "fp3d_spell_mode.h"

#include <chrono>
#include "realtime_corpse_work.h"

#include <array>
#include "color.h"
#include "messages.h"
#include <map>
#include <set>
#include "fp3d_map.h"
#include "fp3d_use_menu.h"
#include "pixel_minimap.h"
#include "fp3d_crafting.h"
#include "fp3d_construction.h"
#include "sdl_wrappers.h"
#include <memory>
#include <optional>
#include "fp3d_inventory.h"
#include "fp3d_placement.h"
#include "fp3d_reload_wheel.h"
#include "realtime_item_work.h"
#include "realtime_reading.h"
#include "realtime_gunmod.h"
#include "fp3d_gun_stats.h"
#include "realtime_craft_output.h"
#include "realtime_vehicle.h"
#include "fp3d_hud.h"
#include "fp3d_journal.h"

class player_activity;
enum efile_action : int;
namespace cataimgui { class window; }
namespace fp3d_multiplayer
{
struct peer_conversation;
int follower_contact( const avatar &viewer, const npc &person, const map &here, std::string *description = nullptr );
std::string trade_request( std::uint64_t revision, std::uint64_t step, int command, int token,
                           int count );
std::string dialogue_request( std::uint64_t revision, std::uint64_t step, const std::string &action,
                              int option = -1, int person = -1, const std::string &input = {} );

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
using tree_preferences = std::vector<std::pair<std::string, bool>>;

struct zone_editor {
    static constexpr int radius = 6;
    static constexpr int width = radius * 2 + 1;
    int index = -1;
    std::string name;
    std::string type;
    std::string mask;
    std::array<int, 4> bounds{};
    std::map<std::string, std::string> seeds;
    std::string search;
    bool vehicle_bound = false;
    bool personal = false;
    // Only the authority retains chassis and part identities for cargo cells.
    using cargo_id = std::pair<std::uint64_t, std::uint64_t>;
    std::map<int, cargo_id> cargo;
    struct settings {
        std::string selection;
        bool ignore = false;
        bool mods = false;
        bool molle = false;
        bool sparse = false;
        bool always = false;
        int threshold = 20;
        void write( JsonOut &out ) const;
        bool read( const JsonObject &obj );
    } options;
};

// Only IDs of personally learned lore and sightings cross the wire. The local
// data files provide translated texts and creature descriptions on demand.
struct faction_records {
    // Location, name and status. Names need not be unique.
    std::vector<std::array<std::string, 3>> camps;
    std::vector<std::string> lore;
    std::vector<std::string> sightings;
    std::vector<std::pair<int, std::array<std::string, 2>>> followers;
    std::set<int> contacts;

    bool read( const JsonObject &obj );
    bool operator==( const faction_records &rhs ) const {
        return camps == rhs.camps && lore == rhs.lore && sightings == rhs.sightings &&
               followers == rhs.followers && contacts == rhs.contacts;
    }
};

struct inspection_pages;
struct deployment_offer;
struct repair_offer;
struct inventory_session {
    std::shared_ptr<inspection_pages> inspection;
    item_location offered_relic;
    std::map<std::string, std::shared_ptr<deployment_offer>> deployments;
    std::shared_ptr<repair_offer> repairs;
    bool shared_map = false;
    std::optional<tripoint_abs_omt> last_sight;
    int last_range = -1;
    void join_survey( const std::set<tripoint_abs_omt> &surveyed );
    void share_sight( avatar &viewer );
    std::map<tripoint_abs_omt, map_extra_id> discoveries;
    void discover_extra( avatar &viewer, const tripoint_abs_omt &p );
    std::optional<zone_editor> editing_zone;
    int panel_actor = -1;
    struct zone_offer {
        faction_id faction;
        zone_type_id type;
        std::string name;
        tripoint_abs_ms start;
        tripoint_abs_ms end;
        bool enabled;
        std::string options;
        std::optional<zone_editor::cargo_id> cargo;
        bool personal;

        bool operator==( const zone_offer &rhs ) const {
            return faction == rhs.faction && type == rhs.type && name == rhs.name &&
                   start == rhs.start && end == rhs.end && enabled == rhs.enabled &&
                   options == rhs.options && cargo == rhs.cargo && personal == rhs.personal;
        }
    };
    std::map<int, zone_offer> shared_zones;
    std::vector<std::pair<tripoint_abs_omt, faction_id>> camp_sites;
    std::vector<std::string> zone_names;
    std::vector<std::string> faction_names;
    faction_records records;
    std::uint64_t zone_revision = 0;
    std::chrono::steady_clock::time_point next_zones{};
    void capture_zones( avatar &viewer );
    void write_zones( JsonOut &out ) const;
    std::chrono::steady_clock::time_point next_diary{};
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
    std::string check_talk( avatar &you, const map &here );
    std::string talk( avatar &you, map &here, const std::string &payload,
                      std::chrono::milliseconds action_time );
    std::uint64_t revision = 0;
    // Bind the choices to the original stacks until the next accepted revision.
    struct container_offer {
        realtime::seal_choices seals;
        std::optional<realtime::container_unload> unload;
    };
    using container_offers = std::map<int, container_offer>;
    container_offers containers;
    std::vector<size_t> item_offsets;
    // Only stacks offered to this observer can be carried to another page.
    std::map<std::uint64_t, item_location> page_selection;
    size_t next_offset = 0;
    std::vector<item_location> items;
    struct weapon_page {
        unsigned uid = 0;
        std::uint64_t entity = 0;
        int page = 0;
        bool more = false;
        std::vector<std::pair<std::uint64_t, item_location>> rows;
    };
    std::optional<weapon_page> bionic_weapons;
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
        realtime::reading_goal goal = realtime::reading_goal::once;
        bool operator==( const document_offer &rhs ) const {
            return action == rhs.action && other == rhs.other && file == rhs.file &&
                   recipe == rhs.recipe && writing == rhs.writing && batch == rhs.batch &&
                   goal == rhs.goal;
        }
    };
    using document_offers = std::map<int, std::vector<document_offer>>;
    document_offers documents;
    // Large candidate sets are previews. Expand one source before scanning the others.
    item_location action_source;
    std::set<int> deferred_actions;
    bool reopen_actions = false;
    int study_page = 0;
    bool more_study = false;
    int pour_page = 0;
    bool more_pours = false;
    int last_heater_page = 0;
    std::chrono::steady_clock::time_point next_heaters{};
    item_location document_reader;
    int document_page = 0;
    std::set<int> more_documents;
    bool open_documents = false;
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
    std::optional<keg_offer> pump;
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
    using gunmod_offers = std::map<std::pair<int, int>, realtime::gunmod_offer>;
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
    int robot_page = 0;
    bool more_robots = false;
    item_location open_controller;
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
    std::chrono::steady_clock::time_point next_journal{};
    std::uint64_t journal_revision = 0;
    std::string last_journal;
    std::optional<tripoint_abs_ms> focus;
    realtime::corpse_batch corpses;
    std::string workbench;
    size_t pickup_page = 0;
    std::optional<tripoint_abs_ms> menu_origin;
    std::map<tripoint_abs_omt, fp3d_map::marker_tint> markers;
    void restore_markers( avatar &viewer, const std::set<tripoint_abs_omt> &surveyed );
    void append_markers( const avatar &viewer, fp3d_hud::data &hud ) const;
    std::chrono::steady_clock::time_point next_request{};
    std::string handle( avatar &viewer, map &here, const std::string &payload,
                        const std::set<tripoint_abs_omt> &surveyed = {},
                        std::chrono::milliseconds action_time = {} );
    gunmod_offers gunmods;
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
    std::string sidebar_name;
    std::vector<std::string> sidebar_rows;
    bool sidebar_map = false;
    void capture_sidebar( avatar &viewer );
    void capture( avatar &you, bool health_only = false );
    void write( JsonOut &out ) const;
    bool read( const JsonObject &obj );
};

enum class panel_action {
    controls, wait, sleep, self_spell, aim_spell, recast, quick, feet, run, grab, reload, pickup
};

struct inventory_snapshot {
    action_id local_menu = ACTION_NULL;
    action_id focus_setting = ACTION_NULL;
    std::vector<mod_id> room_mods;
    fp3d_spell_mode::book spell_book;
    std::string spell_search;
    bool favorite_spells_only = false;
    std::optional<panel_action> activity_choice;
    std::string activity_error;
    std::vector<fp3d_inventory::placement_tile> placements;
    std::optional<tripoint_abs_ms> feet;
    std::string ground_sprite;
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
        bool craftable_only = false;
    } filters;
    // A request selects a row from an authority-issued catalogue, then a site from that preview.
    std::vector<fp3d_construction::project> build_catalogue;
    bool build_catalogue_ready = false;
    int build_project = -1;
    std::uint64_t build_offer = 0;
    std::vector<fp3d_construction::peer_site> build_sites;
    std::vector<std::pair<std::string, int>> morale_rows;
    int morale_level = 0;
    // Derived locally from already authorized tiles, never from the host's minimap.
    observed_minimap minimap;
    std::vector<std::string> earned_achievements;
    std::map<std::string, int> kills;
    std::vector<std::string> zone_names;
    std::vector<std::string> faction_names;
    faction_records records;
    std::string build_details;
    std::vector<fp3d_crafting::detail_row> build_requirements;
    void build_request( int project, int site = -1, const fp3d_construction::peer_decision &choice = {} );
    bool read_build( const std::string &payload );
    bool catalogue_loaded = false;
    int craftable_batch = 0;
    std::set<recipe_id> craftable;
    std::vector<fp3d_crafting::entry> recipes;
    std::set<recipe_id> favorites;
    recipe_id preview;
    int batch = 0;
    std::vector<fp3d_crafting::detail_row> requirements;
    std::chrono::steady_clock::time_point next_preview{};
    std::chrono::steady_clock::time_point send_after{};
    void recipe_request( const recipe_id &id, int count, bool start = false, bool repeat = false,
                         std::optional<bool> favorite = std::nullopt );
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
        int spell_cost_kj = 0;
        bool paged_weapons = false;
        int weapon_page = -1;
        bool more_weapons = false;
        std::vector<std::uint64_t> weapon_ids{};
        static implant capture( avatar &viewer, int index );
    };
    std::vector<implant> implants;
    std::optional<unsigned> target_implant;
    std::vector<std::string> target_sites;
    struct extraction_page {
        int page = 0;
        bool more = false;
        int available = 0;
        int selected = 0;
        std::string source;
    };
    std::optional<extraction_page> extraction;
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
    std::chrono::steady_clock::time_point next_journal{};
    std::uint64_t journal_revision = 0;
    bool shows_journal() const {
        return page == 5 || page == 12;
    }
    bool shows_items() const {
        return page == 0 || page == 1 || ( page == 2 && bench ) ||
               ( page == 7 && ( more_section == 2 || more_section == 6 ) );
    }
    bool read_journal( const std::string &payload );
    int page = 0;
    int more_section = 0;
    bool shows_health() const {
        return page == 1 || ( page >= 7 && page <= 11 ) || page == 13;
    }
    tree_preferences tree;
    std::string tree_pending;
    bool expanded( std::uint64_t id, int pocket, bool fallback ) const;
    void expand( std::uint64_t id, int pocket, bool open );
    std::set<int> editable_zones;
    std::uint64_t zone_revision = 0;
    std::chrono::steady_clock::time_point next_zones{};
    bool shows_zones() const {
        return page == 7 && more_section == 1 && !editing_zone;
    }
    bool read_zones( const std::string &payload );
    void toggle_zone( int index );
    std::optional<zone_editor> editing_zone;
    void edit_zone( int index, bool personal = false );
    void rename_camp( int index, const std::string &name );
    std::map<std::string, std::string> camp_drafts;
    void save_zone( bool remove = false );
    bool auto_notes = false;
    bool stair_notes = false;
    std::map<std::string, std::string> note_symbols;
    std::map<std::string, std::string> symbol_edits;
    std::map<std::string, int> note_rules;
    void set_note_rule( const std::string &id, int color,
                        const std::optional<std::string> &symbol = std::nullopt );

    struct diary_view {
        int index = -1;
        int count = 0;
        std::uint64_t version = 0;
        std::string heading;
        std::string text;
        std::vector<std::string> changes;
    };
    std::optional<diary_view> diary_entry;
    std::uint64_t diary_received = 0;
    std::uint64_t diary_request = 0;
    std::string diary_error;
    void request_diary( const std::string &op, int index, const std::string &text = {} );
    bool read_diary( const std::string &payload );
    tripoint_abs_omt player;
    std::optional<tripoint_abs_omt> objective;
    std::map<tripoint_abs_omt, fp3d_map::cell> atlas;
    fp3d_map::sightings sightings;
    std::map<tripoint_abs_omt, oter_id> terrain_ids;
    SDL_Texture_Ptr map_texture( const tripoint_abs_omt &center, int radius ) const;
    // Bind a map click to the vehicle shown when the panel opened.
    bool aboard = false;
    std::uint64_t driver_vehicle = 0;
    int autodrive_kmh = realtime::autodrive_default_kmh;
    std::uint64_t pending_speed_vehicle = 0;
    std::optional<tripoint_abs_omt> destination;
    std::optional<tripoint_abs_omt> map_center;
    std::optional<tripoint_abs_omt> map_selection;
    int map_radius = 12;
    fp3d_map::free_view map_camera;
    fp3d_modern_ui::use_browser use_menu;
    std::optional<tripoint_abs_omt> atlas_center;
    int atlas_radius = 0;
    int atlas_offset = 0;
    std::optional<tripoint_abs_omt> atlas_overlap;
    bool atlas_dirty = false;
    std::uint64_t atlas_version = 0;
    std::uint64_t latest_survey = 0;
    std::map<tripoint_abs_omt, int> atlas_vision;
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
    std::uint64_t reopen_actions = 0;
    std::uint64_t corpse_menu_item = 0;
    realtime::corpse_counts tile_corpses{};
    realtime::corpse_counts nearby_corpses{};
    std::string keg_contents;
    bool keg_drinkable = false;
    std::string terminal_name;
    std::vector<std::string> terminal_options;
    bool water_source = false;
    int pump_charges = -1; // Absent, empty, or finite supply.
    void terminal_request( int choice );
    bool keg_empty = false;
    void drink_from_keg();
    void track( int id );
    lesson_offers lessons;
    void lesson( int id, const std::string &skill, bool teach,
                 const std::vector<int> &classmates = {} );
    void order( int id, npc_orders::kind command );
    void pickup_selection( const fp3d_inventory::model &panel, size_t anchor,
                           const std::set<size_t> &selected );
    void pickup_many( const std::vector<size_t> &indices, bool haul = false );
    fp3d_hud::data sidebar;
    std::vector<Messages::recent_message_info> history;
    void update_sidebar( const fp3d_hud::data &hud );
    struct unload_stack {
        int pocket;
        int count;
        bool split;
        std::string name;
    };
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
        int seal_pockets = 0;
        bool needs_upright = false;
        std::vector<int> seals{};
        std::vector<unload_stack> solids{};
        std::string condition{};
        bool activatable = false;
        std::string label{};
        std::vector<realtime::craft_tank_choice> craft_tanks{};
        std::vector<int> document_groups{};
        int document_page = 0;
        bool more_documents = false;
        int permissions = 7;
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
        std::vector<std::string> butcher_info = {};
        int implant_risk = -1;
        int implant_cost = 0;
        bool implant_program = false;
        std::vector<std::string> implant_losses{};
        int actions = 0;
        std::vector<std::pair<int, bool>> compatible_tools{};
        std::vector<std::pair<int, realtime::gunmod_offer>> compatible_guns{};
        fp3d_gun_stats gun_stats{};
        // One entry per physical mount. An empty item id denotes a free slot.
        std::vector<std::pair<std::string, std::string>> gun_slots{};
        bool switch_light = false;
        int disassembly_step = 1;
        std::vector<int> reload_targets{};
        bool deferred_actions = false;
        int study_page = 0;
        bool more_study = false;
        int pour_page = 0;
        bool more_pours = false;
        bool removable_cell = false;
        int untreated_water = 0;
        bool dirty = false;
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
        // Repeated kits share display strings. The authority still binds each
        // command to the specific item's live location and option keys.
        struct menu_labels {
            std::shared_ptr<const std::vector<std::string>> labels;
            size_t size() const {
                return labels ? labels->size() : 0;
            }
            bool empty() const {
                return size() == 0;
            }
            const std::string &operator[]( size_t index ) const {
                return labels->at( index );
            }
        };
        menu_labels styles{};
        menu_labels fixes{};
        std::vector<std::string> documents{};
        std::vector<std::string> erase_files{};
        std::vector<std::string> ebooks{};

        int ebook_slot( size_t i ) const {
            return static_cast<int>( documents.size() + erase_files.size() + i );
        }
        menu_labels tent_directions{};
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
    static constexpr size_t heater_page_size = 128;
    std::vector<heating_option> heaters;
    int heater_page = 0;
    bool more_heaters = false;
    std::uint64_t heater_request = 0;
    int requested_heater_page = -1;
    void turn_heaters( int direction );
    bool read_heaters( const std::string &payload );
    int heat_cost( size_t source, const std::vector<size_t> &selection, int quantity = 0 ) const;
    struct bench_info {
        std::string name;
        bool portable = false;
        recipe_id last;
        int batch = 0;
        std::vector<size_t> projects;
    };
    std::optional<bench_info> bench;
    void bench_request( bool pack );
    std::vector<detail> details;
    int pickup_flags = 0;
    static constexpr int pickup_page_size = 32;
    std::vector<std::string> pickup_patterns;
    int pickup_page = 0;
    bool more_pickup_rules = false;
    int pickup_weight = 0;
    int pickup_volume = 0;
    void pickup_setting( int slot, int move = 0 );
    std::string pickup_draft;
    std::vector<std::string> robots;
    std::array<int, 2> robot_groups{};
    int robot_page = 0;
    bool more_robots = false;
    std::optional<size_t> open_controller;
    fp3d_inventory::model view;
    double weight = 0;
    double capacity = 0;
    int item_page = 0;
    bool more_items = false;
    std::set<size_t> page_selection;
    void turn_page( bool forward, const std::set<size_t> &selected = {} );
    void collect_batch( size_t index, const std::vector<realtime::craft_tank_choice> &choices );
    std::string stamina;
    std::string feedback;
    int requested_program = 0;
    bool activity_started = false;
    std::string description;
    int description_page = 0;
    int description_pages = 1;
    void turn_description( bool forward );
    std::optional<size_t> open_documents;
    std::optional<size_t> use_index;
    std::vector<fp3d_inventory::use_option> use_choices;
    struct repair_menu {
        struct choice {
            std::uint64_t kit;
            std::uint64_t target;
            std::string name;
            bool repeat;
            bool materials;
        };
        int page = 0;
        bool more = false;
        bool from_tool = false;
        std::vector<choice> rows;
    };
    std::optional<repair_menu> repair_picker;
    struct deploy_menu {
        bool heading = false;
        std::vector<std::pair<std::string, int>> sites;
    };
    std::map<std::string, deploy_menu> deployments;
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
    const std::shared_ptr<fp3d_multiplayer::inventory_snapshot> &snapshot,
    const SDL_Renderer_Ptr *renderer = nullptr );
}
