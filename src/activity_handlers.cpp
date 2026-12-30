#include "activity_handlers.h"
#include "realtime_item_work.h"
#include "realtime_vat.h"
#include "realtime_maple.h"
#include "realtime_processor.h"
#include "realtime_regions.h"
#include "realtime_survey.h"
#include "realtime_spell_study.h"
#include "realtime_spell_cast.h"
#include "realtime_spell_choice.h"
#include "realtime_spell_picker.h"
#include "catacharset.h"
#include "fp3d_ui_language.h"
#include "fp3d_targeted_bionic.h"
#include "scoped_crafter.h"
#include "realtime_sight.h"
#include "magic_spell_effect_helpers.h"
#include "realtime_modal_input.h"
#include "realtime_robot.h"
#include "realtime_toolmod.h"
#include "craft_command.h"
#include "realtime_vehicle.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include "fp3d_compositor.h"
#include "fp3d_spell_fx.h"
#include "cata_scope_helpers.h"
#endif

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iterator>
#include <limits>
#include <memory>
#include <optional>
#include <ostream>
#include <queue>
#include <set>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include "activity_actor.h"
#include "activity_actor_definitions.h"
#include "avatar.h"
#include "avatar_action.h"
#include "bionics.h"
#include "bodypart.h"
#include "calendar.h"
#include "cata_utility.h"
#include "character.h"
#include "character_attire.h"
#include "character_id.h"
#include "character_martial_arts.h"
#include "clzones.h"
#include "construction.h"
#include "coordinates.h"
#include "creature.h"
#include "creature_tracker.h"
#include "cuboid_rectangle.h"
#include "debug.h"
#include "dialogue.h"
#include "effect_on_condition.h"
#include "enums.h"
#include "event.h"
#include "event_bus.h"
#include "fault.h"
#include "flag.h"
#include "field_type.h"
#include "game.h"
#include "handle_liquid.h"
#include "game_constants.h"
#include "game_inventory.h"
#include "iexamine.h"
#include "inventory.h"
#include "inventory_ui.h"
#include "item.h"
#include "item_pocket.h"
#include "item_factory.h"
#include "item_location.h"
#include "itype.h"
#include "iuse.h"
#include "iuse_actor.h"
#include "magic.h"
#include "magic_ter_furn_transform.h"
#include "make_static.h"
#include "map.h"
#include "map_iterator.h"
#include "mapdata.h"
#include "map_selector.h"
#include "martialarts.h"
#include "math_parser_diag_value.h"
#include "memory_fast.h"
#include "messages.h"
#include "mongroup.h"
#include "monster.h"
#include "mtype.h"
#include "npc.h"
#include "realtime_collision.h"
#include "omdata.h"
#include "overmap.h"
#include "overmap_ui.h"
#include "overmapbuffer.h"
#include "pathfinding.h"
#include "pimpl.h"
#include "player_activity.h"
#include "pocket_type.h"
#include "point.h"
#include "proficiency.h"
#include "requirements.h"
#include "ret_val.h"
#include "rng.h"
#include "skill.h"
#include "sounds.h"
#include "string_formatter.h"
#include "talker.h"
#include "text_snippets.h"
#include "translation.h"
#include "translations.h"
#include "type_id.h"
#include "uilist.h"
#include "units.h"
#include "value_ptr.h"
#include "veh_interact.h"
#include "veh_type.h"
#include "veh_utils.h"
#include "vehicle.h"
#include "vehicle_selector.h"
#include "vpart_position.h"
#include "weather.h"

#define dbg(x) DebugLog((x),D_GAME) << __FILE__ << ":" << __LINE__ << ": "

static const activity_id ACT_ARMOR_LAYERS( "ACT_ARMOR_LAYERS" );
static const activity_id ACT_ATM( "ACT_ATM" );
static const activity_id ACT_BUILD( "ACT_BUILD" );
static const activity_id ACT_CONSUME_DRINK_MENU( "ACT_CONSUME_DRINK_MENU" );
static const activity_id ACT_CONSUME_FOOD_MENU( "ACT_CONSUME_FOOD_MENU" );
static const activity_id ACT_CONSUME_MEDS_MENU( "ACT_CONSUME_MEDS_MENU" );
static const activity_id ACT_DISMEMBER( "ACT_DISMEMBER" );
static const activity_id ACT_EAT_MENU( "ACT_EAT_MENU" );
static const activity_id ACT_FERTILIZE_PLOT( "ACT_FERTILIZE_PLOT" );
static const activity_id ACT_FETCH_REQUIRED( "ACT_FETCH_REQUIRED" );
static const activity_id ACT_FILL_LIQUID( "ACT_FILL_LIQUID" );
static const activity_id ACT_FIND_MOUNT( "ACT_FIND_MOUNT" );
static const activity_id ACT_FISH( "ACT_FISH" );
static const activity_id ACT_GAME( "ACT_GAME" );
static const activity_id ACT_GENERIC_GAME( "ACT_GENERIC_GAME" );
static const activity_id ACT_HAND_CRANK( "ACT_HAND_CRANK" );
static const activity_id ACT_HEATING( "ACT_HEATING" );
static const activity_id ACT_JACKHAMMER( "ACT_JACKHAMMER" );
static const activity_id ACT_MEND_ITEM( "ACT_MEND_ITEM" );
static const activity_id ACT_MOVE_LOOT( "ACT_MOVE_LOOT" );
static const activity_id ACT_MULTIPLE_BUTCHER( "ACT_MULTIPLE_BUTCHER" );
static const activity_id ACT_MULTIPLE_CHOP_PLANKS( "ACT_MULTIPLE_CHOP_PLANKS" );
static const activity_id ACT_MULTIPLE_CHOP_TREES( "ACT_MULTIPLE_CHOP_TREES" );
static const activity_id ACT_MULTIPLE_CONSTRUCTION( "ACT_MULTIPLE_CONSTRUCTION" );
static const activity_id ACT_MULTIPLE_CRAFT( "ACT_MULTIPLE_CRAFT" );
static const activity_id ACT_MULTIPLE_DIS( "ACT_MULTIPLE_DIS" );
static const activity_id ACT_MULTIPLE_FARM( "ACT_MULTIPLE_FARM" );
static const activity_id ACT_MULTIPLE_FISH( "ACT_MULTIPLE_FISH" );
static const activity_id ACT_MULTIPLE_MINE( "ACT_MULTIPLE_MINE" );
static const activity_id ACT_MULTIPLE_MOP( "ACT_MULTIPLE_MOP" );
static const activity_id ACT_MULTIPLE_READ( "ACT_MULTIPLE_READ" );
static const activity_id ACT_OPERATION( "ACT_OPERATION" );
static const activity_id ACT_PICKAXE( "ACT_PICKAXE" );
static const activity_id ACT_PLANT_SEED( "ACT_PLANT_SEED" );
static const activity_id ACT_PULL_CREATURE( "ACT_PULL_CREATURE" );
static const activity_id ACT_REPAIR_ITEM( "ACT_REPAIR_ITEM" );
static const activity_id ACT_ROBOT_CONTROL( "ACT_ROBOT_CONTROL" );
static const activity_id ACT_SOCIALIZE( "ACT_SOCIALIZE" );
static const activity_id ACT_SPELLCASTING( "ACT_SPELLCASTING" );
static const activity_id ACT_START_ENGINES( "ACT_START_ENGINES" );
static const activity_id ACT_START_FIRE( "ACT_START_FIRE" );
static const activity_id ACT_STUDY_SPELL( "ACT_STUDY_SPELL" );
static const activity_id ACT_TIDY_UP( "ACT_TIDY_UP" );
static const activity_id ACT_TOOLMOD_ADD( "ACT_TOOLMOD_ADD" );
static const activity_id ACT_TRAIN( "ACT_TRAIN" );
static const activity_id ACT_TRAIN_TEACHER( "ACT_TRAIN_TEACHER" );
static const activity_id ACT_TRAVELLING( "ACT_TRAVELLING" );
static const activity_id ACT_TREE_COMMUNION( "ACT_TREE_COMMUNION" );
static const activity_id ACT_VEHICLE( "ACT_VEHICLE" );
static const activity_id ACT_VEHICLE_DECONSTRUCTION( "ACT_VEHICLE_DECONSTRUCTION" );
static const activity_id ACT_VEHICLE_REPAIR( "ACT_VEHICLE_REPAIR" );
static const activity_id ACT_VIBE( "ACT_VIBE" );
static const activity_id ACT_WAIT( "ACT_WAIT" );
static const activity_id ACT_WAIT_NPC( "ACT_WAIT_NPC" );
static const activity_id ACT_WAIT_WEATHER( "ACT_WAIT_WEATHER" );

static const ammotype ammo_battery( "battery" );

static const bionic_id bio_painkiller( "bio_painkiller" );

static const efftype_id effect_asocial_dissatisfied( "asocial_dissatisfied" );
static const efftype_id effect_bleed( "bleed" );
static const efftype_id effect_blind( "blind" );
static const efftype_id effect_controlled( "controlled" );
static const efftype_id effect_narcosis( "narcosis" );
static const efftype_id effect_pet( "pet" );
static const efftype_id effect_sleep( "sleep" );
static const efftype_id effect_social_dissatisfied( "social_dissatisfied" );
static const efftype_id effect_social_satisfied( "social_satisfied" );
static const efftype_id effect_under_operation( "under_operation" );

static const furn_str_id furn_f_compost_empty( "f_compost_empty" );
static const furn_str_id furn_f_compost_full( "f_compost_full" );
static const furn_str_id furn_f_fvat_empty( "f_fvat_empty" );
static const furn_str_id furn_f_fvat_wood_empty( "f_fvat_wood_empty" );
static const furn_str_id furn_f_fvat_wood_full( "f_fvat_wood_full" );
static const furn_str_id furn_f_kiln_empty( "f_kiln_empty" );
static const furn_str_id furn_f_kiln_metal_empty( "f_kiln_metal_empty" );
static const furn_str_id furn_f_kiln_portable_empty( "f_kiln_portable_empty" );
static const furn_str_id furn_f_metal_smoking_rack( "f_metal_smoking_rack" );
static const furn_str_id furn_f_plant_seed( "f_plant_seed" );
static const furn_str_id furn_f_smoking_rack( "f_smoking_rack" );

static const itype_id itype_animal( "animal" );
static const itype_id itype_battery( "battery" );
static const itype_id itype_muscle( "muscle" );
static const itype_id itype_pseudo_magazine( "pseudo_magazine" );
static const itype_id itype_pseudo_magazine_mod( "pseudo_magazine_mod" );

static const json_character_flag json_flag_ASOCIAL1( "ASOCIAL1" );
static const json_character_flag json_flag_ASOCIAL2( "ASOCIAL2" );
static const json_character_flag json_flag_PAIN_IMMUNE( "PAIN_IMMUNE" );
static const json_character_flag json_flag_SILENT_SPELL( "SILENT_SPELL" );
static const json_character_flag json_flag_SOCIAL1( "SOCIAL1" );
static const json_character_flag json_flag_SOCIAL2( "SOCIAL2" );

static const mongroup_id GROUP_FISH( "GROUP_FISH" );

static const morale_type morale_feeling_good( "morale_feeling_good" );
static const morale_type morale_game( "morale_game" );
static const morale_type morale_tree_communion( "morale_tree_communion" );

static const quality_id qual_FISHING_ROD( "FISHING_ROD" );

static const skill_id skill_computer( "computer" );
static const skill_id skill_survival( "survival" );

static const ter_str_id ter_t_dirt( "t_dirt" );
static const ter_str_id ter_t_tree( "t_tree" );

static const trait_id trait_DEBUG_HS( "DEBUG_HS" );
static const trait_id trait_SPIRITUAL( "SPIRITUAL" );
static const trait_id trait_STOCKY_TROGLO( "STOCKY_TROGLO" );

static const zone_type_id zone_type_FARM_PLOT( "FARM_PLOT" );

using namespace activity_handlers;

const std::map< activity_id, std::function<void( player_activity *, Character * )> >
activity_handlers::do_turn_functions = {
    { activity_id( "ACT_REALTIME_PROCESSOR" ), realtime::processor_do_turn },
    { activity_id( "ACT_REALTIME_MAPLE" ), realtime::maple_do_turn },
    { activity_id( "ACT_REALTIME_VAT" ), realtime::vat_do_turn },
    { ACT_FILL_LIQUID, fill_liquid_do_turn },
    { ACT_PICKAXE, pickaxe_do_turn },
    { ACT_GAME, game_do_turn },
    { ACT_GENERIC_GAME, generic_game_do_turn },
    { ACT_START_FIRE, start_fire_do_turn },
    { ACT_VIBE, vibe_do_turn },
    { ACT_HAND_CRANK, hand_crank_do_turn },
    { ACT_MULTIPLE_FISH, multiple_fish_do_turn },
    { ACT_MULTIPLE_CONSTRUCTION, multiple_construction_do_turn },
    { ACT_MULTIPLE_MINE, multiple_mine_do_turn },
    { ACT_MULTIPLE_MOP, multiple_mop_do_turn },
    { ACT_MULTIPLE_BUTCHER, multiple_butcher_do_turn },
    { ACT_MULTIPLE_FARM, multiple_farm_do_turn },
    { ACT_FETCH_REQUIRED, fetch_do_turn },
    { ACT_BUILD, build_do_turn },
    { ACT_EAT_MENU, eat_menu_do_turn },
    { ACT_VEHICLE_DECONSTRUCTION, vehicle_deconstruction_do_turn },
    { ACT_VEHICLE_REPAIR, vehicle_repair_do_turn },
    { ACT_MULTIPLE_CHOP_TREES, chop_trees_do_turn },
    { ACT_CONSUME_FOOD_MENU, consume_food_menu_do_turn },
    { ACT_CONSUME_DRINK_MENU, consume_drink_menu_do_turn },
    { ACT_CONSUME_MEDS_MENU, consume_meds_menu_do_turn },
    { ACT_MOVE_LOOT, move_loot_do_turn },
    { ACT_ARMOR_LAYERS, armor_layers_do_turn },
    { ACT_ATM, atm_do_turn },
    { ACT_FISH, fish_do_turn },
    { ACT_REPAIR_ITEM, repair_item_do_turn },
    { ACT_TRAVELLING, travel_do_turn },
    { ACT_DISMEMBER, dismember_do_turn },
    { ACT_TIDY_UP, tidy_up_do_turn },
    { ACT_TIDY_UP, tidy_up_do_turn },
    { ACT_JACKHAMMER, jackhammer_do_turn },
    { ACT_FIND_MOUNT, find_mount_do_turn },
    { ACT_MULTIPLE_CHOP_PLANKS, multiple_chop_planks_do_turn },
    { ACT_FERTILIZE_PLOT, fertilize_plot_do_turn },
    { ACT_OPERATION, operation_do_turn },
    { ACT_ROBOT_CONTROL, robot_control_do_turn },
    { ACT_TREE_COMMUNION, tree_communion_do_turn },
    { ACT_STUDY_SPELL, study_spell_do_turn },
    { ACT_MULTIPLE_CRAFT, multiple_craft_do_turn },
    { ACT_MULTIPLE_DIS, multiple_dis_do_turn },
    { ACT_MULTIPLE_READ, multiple_read_do_turn },
};

const std::map< activity_id, std::function<void( player_activity *, Character * )> >
activity_handlers::finish_functions = {
    { activity_id( "ACT_REALTIME_PROCESSOR" ), realtime::processor_finish },
    { activity_id( "ACT_REALTIME_MAPLE" ), realtime::maple_finish },
    { activity_id( "ACT_REALTIME_VAT" ), realtime::vat_finish },
    { ACT_FISH, fish_finish },
    { ACT_PICKAXE, pickaxe_finish },
    { ACT_START_FIRE, start_fire_finish },
    { ACT_GENERIC_GAME, generic_game_finish },
    { ACT_TRAIN, train_finish },
    { ACT_TRAIN_TEACHER, teach_finish },
    { ACT_PLANT_SEED, plant_seed_finish },
    { activity_id( "ACT_HARVEST" ), []( player_activity *act, Character *you ) {
            const bool live = you->is_avatar() && get_creature_tracker().continuous_projection();
            const bool farm = live && act->get_str_value( 3 ) == ACT_MULTIPLE_FARM.str();
            if( live && act->get_str_value( 0 ) == "realtime_single_crop" ) {
                iexamine::harvest_plant( *you, get_map().get_bub( act->placement ), farm );
            } else if( live && act->get_str_value( 0 ) == "realtime_clear_crop" ) {
                iexamine::clear_overgrown( *you, get_map().get_bub( act->placement ) );
            }
            act->set_to_null();
            if( farm ) {
                resume_for_multi_activities( *you );
            }
        }
    },
    { ACT_VEHICLE, vehicle_finish },
    { ACT_START_ENGINES, start_engines_finish },
    { ACT_REPAIR_ITEM, repair_item_finish },
    { ACT_HEATING, heat_item_finish },
    { ACT_MEND_ITEM, mend_item_finish },
    { ACT_TOOLMOD_ADD, toolmod_add_finish },
    { ACT_WAIT, wait_finish },
    { ACT_WAIT_WEATHER, wait_weather_finish },
    { ACT_WAIT_NPC, wait_npc_finish },
    { ACT_SOCIALIZE, socialize_finish },
    { ACT_OPERATION, operation_finish },
    { ACT_VIBE, vibe_finish },
    { ACT_ATM, atm_finish },
    { ACT_EAT_MENU, eat_menu_finish },
    { ACT_CONSUME_FOOD_MENU, eat_menu_finish },
    { ACT_CONSUME_DRINK_MENU, eat_menu_finish },
    { ACT_CONSUME_MEDS_MENU, eat_menu_finish },
    { ACT_JACKHAMMER, jackhammer_finish },
    { ACT_ROBOT_CONTROL, robot_control_finish },
    { ACT_PULL_CREATURE, pull_creature_finish },
    { ACT_SPELLCASTING, spellcasting_finish },
    { ACT_STUDY_SPELL, study_spell_finish },
};

static void assign_multi_activity( Character &you, const player_activity &act )
{
    const bool requires_actor = activity_actors::deserialize_functions.find( act.id() ) !=
                                activity_actors::deserialize_functions.end();
    if( requires_actor ) {
        // the activity uses `activity_actor` and requires `player_activity::actor` to be set
        you.assign_activity( player_activity( act ) );
    } else {
        // the activity uses the older type of player_activity where `player_activity::actor` is not used
        you.assign_activity( act.id() );
    }
}

bool activity_handlers::resume_for_multi_activities( Character &you )
{
    if( !you.backlog.empty() ) {
        player_activity &back_act = you.backlog.front();
        if( back_act.is_multi_type() ) {
            assign_multi_activity( you, back_act );
            you.backlog.pop_front();
            return true;
        }
    }
    return false;
}

// The native transfer is NEITHER-based and normally ends on an empty source
// or a full destination. Derive its HUD duration using the same transfer rate.
static int liquid_rate( const item &liquid )
{
    static const units::volume volume_per_second = units::from_liter( 4.0F / 6.0F );
    return std::max( 1, liquid.charges_per_volume( volume_per_second ) );
}

static void prepare_liquid_temperature( item &liquid, const Character &who )
{
    if( liquid.has_temperature() && units::to_joule_per_gram( liquid.specific_energy ) < 0 ) {
        liquid.set_item_temperature( std::max( get_weather().get_temperature( who.pos_bub() ),
                                               temperatures::cold ) );
    }
}

static int liquid_capacity( const item_location &container, const item &liquid, const Character &who )
{
    const int space = container->get_remaining_capacity_for_liquid( liquid, who );
    return container->all_pockets_rigid() ? space :
           std::min( space, container.max_charges_by_parent_recursive( liquid ).value() );
}

static int liquid_work_moves( const item &liquid, int amount )
{
    if( amount <= 0 ) {
        return 0;
    }
    return std::min( 1 + ( amount - 1 ) / liquid_rate( liquid ),
                     std::numeric_limits<int>::max() / 100 ) * 100;
}

int realtime::liquid_transfer_limit( const player_activity &act, Character &who, map &here,
                                     const item &liquid )
{
    int amount = liquid.charges;
    switch( static_cast<liquid_target_type>( act.values[2] ) ) {
        case liquid_target_type::CONTAINER: {
            const auto &container = act.targets.front();
            amount = std::min( amount, liquid_capacity( container, liquid, who ) );
            break;
        }
        case liquid_target_type::MAP: {
            const auto tile = here.get_bub( act.coords[1] );
            if( iexamine::has_keg( tile ) ) {
                const auto stack = here.i_at( tile );
                auto space = here.furn( tile )->keg_capacity;
                if( !stack.empty() ) {
                    space -= stack.begin()->volume();
                }
                amount = space > 0_ml ? std::min( amount, liquid.charges_per_volume( space ) ) : 0;
            }
            break;
        }
        case liquid_target_type::VEHICLE: {
            const auto vp = here.veh_at( act.coords[1] );
            const auto &tank = vp->vehicle().part( act.values[4] );
            amount = std::min( amount, tank.item_capacity( liquid.typeId() ) - tank.ammo_remaining() );
            break;
        }
        case liquid_target_type::MONSTER:
            return 0;
    }
    return std::max( 0, amount );
}

int realtime::liquid_moves( const player_activity &act, Character &who, map &here,
                            const item &liquid )
{
    return liquid_work_moves( liquid, liquid_transfer_limit( act, who, here, liquid ) );
}

item_location realtime::pour_source( item_location selected )
{
    if( selected && selected->is_container() ) {
        // A closed sibling is not a second source. If several stacks are
        // accessible, the player must choose a specific liquid row instead.
        item *only = nullptr;
        for( item_pocket *pocket : selected->get_all_contained_pockets() ) {
            if( !pocket->is_type( pocket_type::CONTAINER ) || pocket->sealed() ||
                pocket->is_forbidden() || !pocket->settings.is_unloadable() || pocket->empty() ) {
                continue;
            }
            if( !pocket->contains_phase( phase_id::LIQUID ) ) {
                continue;
            }
            if( only || pocket->size() != 1 ) {
                return item_location();
            }
            only = &pocket->front();
        }
        if( only ) {
            selected = item_location( selected, only );
        }
    }
    return selected && selected->made_of( phase_id::LIQUID ) ? selected : item_location();
}

// A mounted tank and a bottle in cargo both use vehicle cursors. Only the
// part's own base item may bypass cargo access and take the tank refill path.
static std::string pour_destination_site( const Character &who, const item_location &dest,
        const item &liquid, bool &fixed_tank )
{
    const auto *cursor = dest.veh_cursor();
    if( !cursor || cursor->part < 0 || cursor->part >= cursor->veh.part_count() ||
        &cursor->veh.part( cursor->part ).get_base() != dest.get_item() ) {
        return realtime::container_work_site( who, dest );
    }
    const vehicle &veh = cursor->veh;
    const auto &part = veh.part( cursor->part );
    const map &here = get_map();
    const auto tile = dest.pos_bub( here );
    if( !get_creature_tracker().continuous_projection() || !veh.realtime_entity_id ||
        !part.realtime_part_id || part.removed || part.is_fake || !part.is_available() ||
        !part.is_tank() || !part.can_reload( liquid ) || veh.is_locked || !veh.is_owned_by( who, true ) ||
        !realtime::vehicle_stationary_for_work( veh ) || who.controlling_vehicle ||
        who.is_mounted() || who.is_dead_state() || who.in_sleep_state() || who.is_blind() ||
        !here.inbounds( tile ) || tile.z() != who.posz() || square_dist( tile, who.pos_bub( here ) ) > 1 ||
        veh_pointer_or_null( here.veh_at( tile ) ) != &veh || !who.sees( here, tile ) ) {
        return {};
    }
    fixed_tank = true;
    return "tank/" + std::to_string( veh.realtime_entity_id ) + "/" +
           std::to_string( part.realtime_part_id ) + "/" + part.info().id.str() + "/" +
           dest.pos_abs().to_string() + "/" + realtime::tank_site( veh );
}

static std::vector<item_location> nearby_tank_bases( const Character &who, map &here )
{
    std::vector<item_location> result;
    // A long vehicle can cover several adjacent tiles. Scan its parts once,
    // only when the context menu opens, and only bind tanks within reach.
    std::set<vehicle *> visited;
    for( const auto &tile : here.points_in_radius( who.pos_bub( here ), 1, 0 ) ) {
        vehicle *veh = veh_pointer_or_null( here.veh_at( tile ) );
        if( !veh || !visited.insert( veh ).second || !veh->realtime_entity_id ||
            !realtime::vehicle_stationary_for_work( *veh ) || veh->is_locked || !veh->is_owned_by( who, true ) ) {
            continue;
        }
        for( int i = 0; i < veh->part_count(); ++i ) {
            const auto &part = veh->part( i );
            if( part.removed || part.is_fake || !part.is_tank() || !part.is_available() ||
                square_dist( who.pos_abs(), veh->abs_part_pos( i ) ) > 1 ||
                !realtime::ensure_part_identity( *veh, i ) ) {
                continue;
            }
            result.push_back( veh->part_base( i ) );
        }
    }
    return result;
}

std::vector<realtime::liquid_pour> realtime::nearby_tank_pours( const Character &who, map &here,
        const item_location &source )
{
    std::vector<liquid_pour> result;
    if( !source || !get_creature_tracker().continuous_projection() || !who.is_avatar() ) {
        return result;
    }
    for( auto &tank : nearby_tank_bases( who, here ) ) {
        auto plan = plan_liquid_pour( who, source, tank );
        if( plan && plan->fixed_tank ) {
            result.push_back( std::move( *plan ) );
        }
    }
    return result;
}

std::optional<realtime::liquid_pour> realtime::prepare_pour_source( const Character &who,
        item_location source )
{
    if( !source || !source->made_of( phase_id::LIQUID ) ||
        !source->made_of_from_type( phase_id::LIQUID ) || !source->count_by_charges() ||
        source->charges <= 0 ) {
        return std::nullopt;
    }
    realtime::liquid_pour plan;
    plan.source_site = realtime::container_work_site( who, source );
    if( plan.source_site.empty() ) {
        return std::nullopt;
    }
    if( source.has_parent() ) {
        const auto parent = source.parent_item();
        const auto *from = source.parent_pocket();
        if( !parent || !parent->can_unload() || !realtime_transfer_reachable( parent, who ) ||
            !from || !from->is_type( pocket_type::CONTAINER ) || from->is_forbidden() ||
            !from->settings.is_unloadable() ) {
            return std::nullopt;
        }
        plan.origin_type = parent->typeId().str();
    } else if( source.where() != item_location::type::map ) {
        return std::nullopt;
    }
    plan.source = source;
    plan.liquid_type = source->typeId().str();
    plan.available = source->charges;
    return plan;
}

static std::optional<realtime::liquid_pour> plan_map_destination( const Character &who, map &here,
        const item &liquid, const tripoint_abs_ms &target, realtime::liquid_pour plan )
{
    using namespace realtime;
    if( !get_creature_tracker().continuous_projection() || !who.is_avatar() || who.is_dead_state() ||
        who.in_sleep_state() || who.is_blind() || who.is_underwater() || who.is_mounted() ||
        who.controlling_vehicle || target.z() != who.posz() || !here.inbounds( target ) ||
        square_dist( target, who.pos_abs() ) > 1 ) {
        return std::nullopt;
    }
    if( who.in_vehicle ) {
        const vehicle *ride = passenger_vehicle( here, who );
        if( !ride || !vehicle_stationary_for_work( *ride ) ) {
            return std::nullopt;
        }
    }
    const auto tile = here.get_bub( target );
    if( here.veh_at( tile ) || ( who.pos_abs() != target && !who.sees( here, tile ) ) ||
        here.has_flag( ter_furn_flag::TFLAG_DESTROY_ITEM, tile ) ||
        here.has_flag( ter_furn_flag::TFLAG_SWIMMABLE, tile ) ||
        liquid.has_infinite_charges() || liquid.has_flag( flag_NO_DROP ) ||
        item_is_blacklisted( liquid.typeId() ) ) {
        return std::nullopt;
    }
    auto space = here.furn( tile )->keg_capacity;
    if( space > 0_ml ) {
        auto stack = here.i_at( tile );
        if( !stack.empty() ) {
            item &contents = *stack.begin();
            if( stack.size() != 1 || contents.typeId() != liquid.typeId() ||
                !contents.made_of( phase_id::LIQUID ) || !contents.is_owned_by( who, true ) ||
                contents.charges <= 0 || contents.has_infinite_charges() ) {
                return std::nullopt;
            }
            plan.existing = item_location( map_cursor( tile ), &contents );
            plan.stored = contents.charges;
            space -= contents.volume();
        }
        plan.destination_type = "keg";
    } else {
        // A custom drop action may consume the liquid without placing a stack.
        // Do not retry such an effect on every work second.
        if( !here.can_put_items_ter_furn( tile ) || here.impassable( tile ) ||
            here.has_flag( ter_furn_flag::TFLAG_LIQUIDCONT, tile ) ||
            here.has_flag( ter_furn_flag::TFLAG_NO_FLOOR, tile ) || liquid.type->drop_action ) {
            return std::nullopt;
        }
        space = here.free_volume( tile );
        plan.destination_type = "ground";
    }
    plan.amount = space > 0_ml ? std::min( plan.available, liquid.charges_per_volume( space, true ) ) : 0;
    if( plan.amount <= 0 ) {
        return std::nullopt;
    }
    plan.map_target = target;
    plan.destination_site = here.ter( tile ).id().str() + "/" + storage_fixture_key( here, tile );
    return plan;
}

std::optional<realtime::liquid_pour> realtime::plan_map_pour( const Character &who, map &here,
        item_location source, const tripoint_abs_ms &target )
{
    if( !source || !source.has_parent() ) {
        return std::nullopt;
    }
    auto plan = prepare_pour_source( who, source );
    return plan ? plan_map_destination( who, here, *source, target, std::move( *plan ) ) : std::nullopt;
}

static std::optional<realtime::liquid_pour> plan_container_destination( const Character &who,
        const item &liquid, item_location destination, int pocket, realtime::liquid_pour plan )
{
    plan.destination_site = pour_destination_site( who, destination, liquid, plan.fixed_tank );
    if( plan.destination_site.empty() ) {
        return std::nullopt;
    }
    const bool upright = plan.fixed_tank || destination.where() == item_location::type::map ||
                         who.is_wielding( *destination );
    const auto pockets = destination->get_all_contained_pockets();
    for( size_t i = 0; i < pockets.size(); ++i ) {
        item_pocket &to = *pockets[i];
        if( ( pocket >= 0 && static_cast<int>( i ) != pocket ) || to.is_forbidden() ||
            to.sealed() || !to.can_contain_liquid( upright ) ||
            ( !to.empty() && ( to.size() != 1 || !to.front().made_of( phase_id::LIQUID ) ||
                               to.front().typeId() != liquid.typeId() || !to.front().is_owned_by( who, true ) ) ) ) {
            continue;
        }
        int amount = to.remaining_capacity_for_item( liquid );
        if( destination.has_parent() ) {
            amount = std::min( amount, destination.max_charges_by_parent_recursive( liquid ).value() );
        } else if( !plan.fixed_tank && !to.rigid() && !destination.held_by( who ) ) {
            amount = std::min( amount, liquid.charges_per_volume( destination.volume_capacity(), true ) );
        }
        if( amount <= 0 ) {
            continue;
        }
        if( plan.pocket >= 0 ) {
            // A drag onto the whole container must not guess between two pockets.
            return std::nullopt;
        }
        plan.pocket = static_cast<int>( i );
        plan.amount = amount;
        if( !to.empty() ) {
            plan.existing = item_location( destination, &to.front() );
            plan.stored = to.front().charges;
        }
    }
    if( plan.pocket < 0 ) {
        return std::nullopt;
    }
    plan.destination = destination;
    plan.destination_type = destination->typeId().str();
    return plan;
}

std::optional<realtime::liquid_pour> realtime::plan_liquid_pour( const Character &who,
        item_location source, item_location destination, int pocket )
{
    if( pocket < -1 || !destination || !destination->is_watertight_container() ) {
        return std::nullopt;
    }
    auto prepared = prepare_pour_source( who, source );
    if( !prepared || destination.eventually_contains( source ) ||
        ( source.has_parent() && source.parent_item().eventually_contains( destination ) ) ) {
        return std::nullopt;
    }
    return plan_container_destination( who, *source, destination, pocket, std::move( *prepared ) );
}

std::vector<realtime::liquid_pour> realtime::extraction_sites( const avatar &who, map &here,
        const item &water )
{
    std::vector<liquid_pour> result;
    if( !water.made_of( phase_id::LIQUID ) || water.charges <= 0 ||
        !get_creature_tracker().continuous_projection() ) {
        return result;
    }
    liquid_pour seed;
    seed.available = water.charges;
    seed.liquid_type = water.typeId().str();
    for( auto &tank : nearby_tank_bases( who, here ) ) {
        if( !tank || !tank->is_watertight_container() ) {
            continue;
        }
        auto plan = plan_container_destination( who, water, tank, -1, seed );
        if( plan && plan->fixed_tank ) {
            result.push_back( std::move( *plan ) );
        }
    }
    for( const auto &tile : here.points_in_radius( who.pos_bub( here ), 1, 0 ) ) {
        auto plan = plan_map_destination( who, here, water, here.get_abs( tile ), seed );
        if( plan ) {
            result.push_back( std::move( *plan ) );
        }
    }
    return result;
}

int realtime::pour_extracted_water( Character &who, map &here, const liquid_pour &plan, item &water )
{
    if( plan.amount <= 0 || water.charges <= 0 || plan.liquid_type != water.typeId().str() ) {
        return 0;
    }
    const int count = std::min( plan.amount, water.charges );
    item portion = water;
    portion.charges = count;
    if( plan.fixed_tank ) {
        const auto *cursor = plan.destination ? plan.destination.veh_cursor() : nullptr;
        if( !cursor || !who.pour_into( vpart_reference( cursor->veh, cursor->part ), portion ) ) {
            return 0;
        }
    } else if( plan.map_target ) {
        const auto tile = here.get_bub( *plan.map_target );
        if( plan.destination_type == "keg" ) {
            if( !iexamine::pour_into_keg( tile, portion, true ) ) {
                return 0;
            }
        } else {
            if( here.add_item_or_charges( tile, portion, false ).is_null() ) {
                return 0;
            }
#if defined(TILES) && defined(ENABLE_FP3D)
            fp3d_compositor::player_water_poured( portion, tile );
#endif
            portion.charges = 0;
        }
    } else {
        return 0;
    }
    const int transferred = count - portion.charges;
    water.charges -= transferred;
    return transferred;
}

void realtime::finish_drained_liquid_source( map &here, const tripoint_bub_ms &source_pos,
        const item &liquid )
{
    if( here.ter( source_pos )->has_examine( iexamine::gaspump ) ) {
        add_msg( _( "With a clang and a shudder, the %s pump goes silent." ),
                 liquid.type_name( 1 ) );
    } else if( get_creature_tracker().continuous_projection() && !here.i_at( source_pos ).empty() ) {
        return;
    } else if( const furn_id &f = here.furn( source_pos ); f->has_examine( iexamine::fvat_full ) ) {
        add_msg( _( "You squeeze the last drops of %s from the vat." ),
                 liquid.type_name( 1 ) );
        map_stack items_here = here.i_at( source_pos );
        if( items_here.empty() ) {
            if( f == furn_f_fvat_wood_full ) {
                here.furn_set( source_pos, furn_f_fvat_wood_empty );
            } else {
                here.furn_set( source_pos, furn_f_fvat_empty );
            }
        }
    } else if( f->has_examine( iexamine::compost_full ) ) {
        add_msg( _( "You squeeze the last drops of %s from the tank." ),
                 liquid.type_name( 1 ) );
        map_stack items_here = here.i_at( source_pos );
        if( items_here.empty() ) {
            if( f == furn_f_compost_full ) {
                here.furn_set( source_pos, furn_f_compost_empty );
            }
        }
    }
}

// A tagged job keeps both endpoints and the exact remaining amount across saves.
static constexpr const char *container_pour_tag = "realtime_container_pour";
static constexpr const char *map_pour_tag = "realtime_map_pour";

bool realtime::is_map_pour( const player_activity &job )
{
    return job.id() == ACT_FILL_LIQUID && !job.str_values.empty() && job.str_values.front() == map_pour_tag;
}

bool realtime::is_container_pour( const player_activity &job )
{
    return job.id() == ACT_FILL_LIQUID && !job.str_values.empty() && job.str_values.front() == container_pour_tag;
}

bool realtime::start_liquid_pour( Character &who, const liquid_pour &request )
{
    if( who.activity || !who.is_avatar() || !get_creature_tracker().continuous_projection() ||
        request.requested < 0 || request.requested > request.amount ) {
        return false;
    }
    auto plan = request.map_target ?
                plan_map_pour( who, get_map(), request.source, *request.map_target ) :
                plan_liquid_pour( who, request.source, request.destination, request.pocket );
    if( !plan ) {
        return false;
    }
    plan->requested = request.requested;
    if( !( *plan == request ) ) {
        return false;
    }
    const int amount = request.requested ? request.requested : plan->amount;
    player_activity job( ACT_FILL_LIQUID );
    if( plan->map_target ) {
        job.coords.push_back( *plan->map_target );
    } else {
        job.targets.push_back( plan->destination );
    }
    job.targets.push_back( plan->source );
    if( plan->existing ) {
        job.targets.push_back( plan->existing );
    }
    job.str_values = { plan->map_target ? map_pour_tag : container_pour_tag, plan->liquid_type,
                       plan->origin_type, plan->destination_type, plan->source_site, plan->destination_site };
    job.values = { plan->available, plan->stored, amount, plan->pocket };
    job.moves_left = job.moves_total = liquid_work_moves( *plan->source, amount );
    who.assign_activity( job );
    return who.activity.id() == ACT_FILL_LIQUID;
}

void realtime::debit_poured_liquid( Character &who, item_location &source, const item &portion )
{
    source->charges -= portion.charges;
    if( source.has_parent() ) {
        auto parent = source.parent_item();
        if( source->charges == 0 ) {
            source.remove_item();
        }
        parent.on_contents_changed();
    } else if( source->charges == 0 ) {
        map &here = get_map();
        const auto tile = source.pos_bub( here );
        source.remove_item();
        finish_drained_liquid_source( here, tile, portion );
    }
    who.inv->unsort();
    who.invalidate_weight_carried_cache();
}

static void advance_map_pour( player_activity &job, Character &who )
{
    if( job.coords.size() != 1 || job.str_values.size() != 6 || job.values.size() != 4 ||
        job.values[3] != -1 || job.values[1] < 0 || job.values[2] <= 0 ||
        job.targets.size() != ( job.values[1] ? 2u : 1u ) || job.moves_left <= 0 ) {
        job.set_to_null();
        return;
    }
    map &here = get_map();
    auto &source = job.targets.front();
    const auto plan = realtime::plan_map_pour( who, here, source, job.coords.front() );
    if( !plan || plan->liquid_type != job.str_values[1] || plan->origin_type != job.str_values[2] ||
        plan->destination_type != job.str_values[3] || plan->source_site != job.str_values[4] ||
        plan->destination_site != job.str_values[5] || plan->available != job.values[0] ||
        plan->stored != job.values[1] || plan->amount < job.values[2] ||
        ( plan->stored && plan->existing != job.targets[1] ) ) {
        who.add_msg_if_player( m_info, _( "You can't do that right now." ) );
        job.set_to_null();
        return;
    }
    const auto tile = here.get_bub( job.coords.front() );
    item portion = *source;
    portion.realtime_item_id = 0;
    portion.charges = std::min( liquid_rate( *source ), job.values[2] );
    prepare_liquid_temperature( portion, who );
    const bool first = job.moves_left == job.moves_total;
    const bool keg = plan->destination_type == "keg";
    if( keg ) {
        const int before = portion.charges;
        if( !iexamine::pour_into_keg( tile, portion, !first || &who != &get_avatar() ) ||
            portion.charges >= before ) {
            job.set_to_null();
            return;
        }
        portion.charges = before - portion.charges;
    } else {
        // Never overflow into a neighbour, especially the source tile.
        if( here.add_item_or_charges( tile, portion, false ).is_null() ) {
            who.add_msg_if_player( m_info, _( "You can't pour there!" ) );
            job.set_to_null();
            return;
        }
#if defined(TILES) && defined(ENABLE_FP3D)
        fp3d_compositor::player_water_poured( portion, tile );
#endif
        if( first ) {
            who.add_msg_if_player( _( "You pour %1$s onto the ground." ), portion.tname() );
        }
    }
    realtime::debit_poured_liquid( who, source, portion );
    job.values[0] -= portion.charges;
    job.values[2] -= portion.charges;
    job.moves_left -= 100;
    if( job.values[2] == 0 || job.moves_left <= 0 ) {
        job.set_to_null();
    } else if( keg ) {
        auto stack = here.i_at( tile );
        if( stack.size() != 1 ) {
            job.set_to_null();
            return;
        }
        job.values[1] += portion.charges;
        job.targets.resize( 1 );
        job.targets.emplace_back( map_cursor( tile ), &*stack.begin() );
    }
}

static void advance_container_pour( player_activity &job, Character &who )
{
    const bool legacy = job.values.size() == 3 && job.str_values.size() == 4;
    if( ( !legacy && ( job.values.size() != 4 || job.str_values.size() != 6 || job.values[3] < 0 ) ) ||
        job.moves_left <= 0 || job.values[1] < 0 || job.values[2] <= 0 ||
        job.targets.size() != ( job.values[1] > 0 ? 3u : 2u ) ) {
        job.set_to_null();
        return;
    }
    auto &dest = job.targets[0];
    auto &source = job.targets[1];
    const auto plan = realtime::plan_liquid_pour( who, source, dest, legacy ? -1 : job.values[3] );
    if( !plan || plan->liquid_type != job.str_values[1] ||
        plan->origin_type != job.str_values[2] || plan->destination_type != job.str_values[3] ||
        plan->available != job.values[0] || plan->stored != job.values[1] ||
        ( plan->stored && plan->existing != job.targets[2] ) || plan->amount < job.values[2] ||
        ( legacy ? !source.has_parent() || !dest.held_by( who ) :
          plan->source_site != job.str_values[4] || plan->destination_site != job.str_values[5] ) ) {
        who.add_msg_if_player( m_info, _( "You can't do that right now." ) );
        job.set_to_null();
        return;
    }

    const int amount = std::min( liquid_rate( *source ), job.values[2] );
    item portion = *source;
    portion.realtime_item_id = 0;
    portion.charges = amount;
    prepare_liquid_temperature( portion, who );
    // Use the native pocket insertion rules without allowing best_pocket
    // to redirect a partial transfer to the next pocket.
    // Append so restacking preserves the destination stack's identity.
    if( !dest->get_all_contained_pockets()[plan->pocket]->insert_item( portion, true ).success() ) {
        job.set_to_null();
        return;
    }
    realtime::debit_poured_liquid( who, source, portion );
    // Vehicle cursors invalidate mass here. Mounted tanks process their own
    // contents and must never be registered as active cargo at this mount.
    dest.on_contents_changed();
    if( !plan->fixed_tank ) {
        dest.make_active();
    }
    job.values[0] -= amount;
    job.values[1] += amount;
    job.values[2] -= amount;
    job.moves_left -= 100;
    if( job.values[2] == 0 || job.moves_left <= 0 ) {
        job.set_to_null();
        return;
    }
    // Reacquire the pocket after native contents callbacks and restacking.
    if( !dest ) {
        job.set_to_null();
        return;
    }
    const auto pockets = dest->get_all_contained_pockets();
    if( static_cast<size_t>( plan->pocket ) >= pockets.size() || pockets[plan->pocket]->size() != 1 ) {
        job.set_to_null();
        return;
    }
    item_location filled( dest, &pockets[plan->pocket]->front() );
    job.targets.resize( 2 );
    job.targets.push_back( filled );
}

void activity_handlers::fill_liquid_do_turn( player_activity *act, Character *you )
{
    player_activity &act_ref = *act;
    const bool live = you->is_avatar() && get_creature_tracker().continuous_projection();
    if( live && realtime::is_map_pour( act_ref ) ) {
        advance_map_pour( act_ref, *you );
        return;
    }
    if( live && realtime::is_container_pour( act_ref ) ) {
        advance_container_pour( act_ref, *you );
        return;
    }
    if( live && !liquid_handler::validate_realtime_transfer( act_ref, *you, get_map() ) ) {
        you->add_msg_if_player( m_info, _( "You can't do that right now." ) );
        act_ref.set_to_null();
        return;
    }
    try {
        // 1. Gather the source item.
        vehicle *source_veh = nullptr;
        map &here = get_map();
        const tripoint_bub_ms source_pos = here.get_bub( act_ref.coords.at( 0 ) );
        map_stack source_stack = here.i_at( source_pos );
        map_stack::iterator on_ground;
        monster *source_mon = nullptr;
        item liquid;
        const liquid_source_type source_type = static_cast<liquid_source_type>( act_ref.values.at( 0 ) );
        int part_num = -1;
        int veh_charges = 0;
        switch( source_type ) {
            case liquid_source_type::VEHICLE:
                source_veh = veh_pointer_or_null( here.veh_at( source_pos ) );
                if( source_veh == nullptr ) {
                    throw std::runtime_error( "could not find source vehicle for liquid transfer" );
                }
                part_num = static_cast<int>( act_ref.values.at( 1 ) );
                if( live && part_num >= 0 ) {
                    liquid = source_veh->part( part_num ).get_base().only_item();
                } else {
                    deserialize_from_string( liquid, act_ref.str_values.at( 0 ) );
                }
                veh_charges = liquid.charges;
                break;
            case liquid_source_type::INFINITE_MAP:
                if( live && act_ref.str_values[1] == realtime::measured_map_tag ) {
                    liquid = here.liquid_from( source_pos );
                } else {
                    deserialize_from_string( liquid, act_ref.str_values.at( 0 ) );
                }
                liquid.charges = item::INFINITE_CHARGES;
                break;
            case liquid_source_type::MAP_ITEM:
                if( static_cast<size_t>( act_ref.values.at( 1 ) ) >= source_stack.size() ) {
                    throw std::runtime_error( "could not find source item on ground for liquid transfer" );
                }
                on_ground = source_stack.begin();
                std::advance( on_ground, act_ref.values.at( 1 ) );
                liquid = *on_ground;
                break;
            case liquid_source_type::MONSTER:
                Creature *c = get_creature_tracker().creature_at( source_pos );
                source_mon = dynamic_cast<monster *>( c );
                if( source_mon == nullptr ) {
                    debugmsg( "could not find source creature for liquid transfer" );
                    act_ref.set_to_null();
                }
                deserialize_from_string( liquid, act_ref.str_values.at( 0 ) );
                liquid.charges = 1;
                break;
        }

        const int charges_per_second = liquid_rate( liquid );
        if( live ) {
            if( liquid.typeId().str() != act_ref.str_values[2] || !liquid.made_of( phase_id::LIQUID ) ) {
                act_ref.set_to_null();
                return;
            }
            liquid.charges = act_ref.values[3];
            veh_charges = liquid.charges;
            if( act_ref.moves_total <= 0 ) {
                act_ref.moves_total = realtime::liquid_moves( act_ref, *you, here, liquid );
                act_ref.moves_left = act_ref.moves_total;
                if( act_ref.moves_left <= 0 ) {
                    act_ref.set_to_null();
                    return;
                }
            }
        }
        // A transferred portion must not share the source stack's room identity.
        if( live ) {
            liquid.realtime_item_id = 0;
        }
        const bool measured = live && ( act_ref.str_values[1] == realtime::measured_tank_tag ||
                                        act_ref.str_values[1] == realtime::measured_map_tag );
        if( measured ) {
            liquid.charges = std::min( liquid.charges, act_ref.index );
        }
        liquid.charges = std::min( charges_per_second, liquid.charges );
        const int original_charges = liquid.charges;
        prepare_liquid_temperature( liquid, *you );

        // 2. Transfer charges.
        const vehicle *veh = nullptr;
        size_t part;
        switch( static_cast<liquid_target_type>( act_ref.values.at( 2 ) ) ) {
            case liquid_target_type::VEHICLE: {
                const optional_vpart_position vp = here.veh_at( here.get_bub( act_ref.coords.at( 1 ) ) );
                if( act_ref.values.size() > 4 && vp ) {
                    const vpart_reference vpr( vp->vehicle(), act_ref.values[4] );
                    veh = &vp->vehicle();
                    part = act_ref.values[4];
                    if( !live && source_veh &&
                        source_veh->fuel_left( here, liquid.typeId(), ( veh ? std::function<bool( const vehicle_part & )> { [&]( const vehicle_part & pa )
                {
                    return &veh->part( part ) != &pa;
                    }
                                                                                                                          } : return_true<const vehicle_part &> ) ) <= 0 ) {
                        act_ref.set_to_null();
                        return;
                    }
                    you->pour_into( vpr, liquid );

                } else {
                    throw std::runtime_error( "could not find target vehicle for liquid transfer" );
                }
                break;
            }
            case liquid_target_type::CONTAINER:
                you->pour_into( act_ref.targets.at( 0 ), liquid, true, true );
                if( live && original_charges > liquid.charges ) {
                    act_ref.targets.front().make_active();
                }
                break;
            case liquid_target_type::MAP: {
                const auto target = here.get_bub( act_ref.coords.at( 1 ) );
                if( iexamine::has_keg( target ) ) {
                    iexamine::pour_into_keg( target, liquid, false );
                } else {
                    // Overflow could merge back into the source stack.
                    item &placed = here.add_item_or_charges( target, liquid, !live );
                    if( live && placed.is_null() ) {
                        act_ref.set_to_null();
                        return;
                    }
#if defined(TILES) && defined(ENABLE_FP3D)
                    if( you->is_avatar() ) {
                        fp3d_compositor::player_water_poured( liquid, target );
                    }
#endif
                    you->add_msg_if_player( _( "You pour %1$s onto the ground." ), liquid.tname() );
                    liquid.charges = 0;
                }
                break;
            }
            case liquid_target_type::MONSTER:
                liquid.charges = 0;
                break;
        }

        const int removed_charges = original_charges - liquid.charges;
        if( removed_charges == 0 ) {
            // Nothing has been transferred, target must be full.
            act_ref.set_to_null();
            return;
        }

        if( measured ) {
            act_ref.index -= removed_charges;
        }

        // 3. Remove charges from source.
        switch( source_type ) {
            case liquid_source_type::VEHICLE:
                if( part_num != -1 ) {
                    const vehicle_part &pt = source_veh->part( part_num );
                    if( pt.is_leaking() && !pt.ammo_remaining( ) ) {
                        act_ref.set_to_null(); // leaky tank spilled while we were transferring
                        return;
                    }
                    source_veh->drain( here, part_num, removed_charges );
                    liquid.charges = veh_charges - removed_charges;
                    // If there's no liquid left in this tank we're done, otherwise
                    // we need to update our liquid serialization to reflect how
                    // many charges are actually left for the next time we come
                    // around this loop.
                    if( !liquid.charges ) {
                        act_ref.set_to_null();
                    } else {
                        if( act_ref.str_values.empty() ) {
                            act_ref.str_values.emplace_back( );
                        }
                        act_ref.str_values[0] = serialize( liquid );
                    }
                } else if( live ) {
                    const vehicle_part *excluded = veh == source_veh ? &veh->part( part ) : nullptr;
                    source_veh->drain( here, liquid.typeId(), removed_charges, [excluded]( vehicle_part &tank ) {
                        return liquid_handler::realtime_source_tank( tank, excluded );
                    } );
                } else {
                    source_veh->drain( here, liquid.typeId(), removed_charges,
                                       ( veh ? std::function<bool( vehicle_part & )> { [&]( vehicle_part & pa )
                    {
                        return &veh->part( part ) != &pa;
                    }
                                                                                     } : return_true<vehicle_part &> ) );
                }
                break;
            case liquid_source_type::MAP_ITEM:
                on_ground->charges -= removed_charges;
                if( on_ground->charges <= 0 ) {
                    source_stack.erase( on_ground );
                    realtime::finish_drained_liquid_source( here, source_pos, liquid );
                    act_ref.set_to_null();
                }
                break;
            case liquid_source_type::INFINITE_MAP:
                // nothing, the liquid source is infinite
                break;
            case liquid_source_type::MONSTER:
                // liquid source charges handled in monexamine::milk_source
                if( liquid.charges == 0 ) {
                    act_ref.set_to_null();
                }
                break;
        }

        if( live ) {
            act_ref.moves_left = std::max( 0, act_ref.moves_left - 100 );
            if( act_ref.moves_left == 0 || removed_charges >= act_ref.values[3] ||
                ( measured && act_ref.index == 0 ) ) {
                act_ref.set_to_null();
            }
        }
        if( removed_charges < original_charges ) {
            // Transferred less than the available charges -> target must be full
            act_ref.set_to_null();
        }

    } catch( const std::runtime_error &err ) {
        debugmsg( "error in activity data: \"%s\"", err.what() );
        act_ref.set_to_null();
        return;
    }
}

// Repurposing the activity's index to convey the number of friends participating
bool activity_handlers::shared_game( const player_activity &act )
{
    return act.id() == ACT_GENERIC_GAME && act.get_str_value( 1 ) == "realtime_party";
}

void activity_handlers::release_game_friends( const player_activity &act )
{
    for( npc &person : g->all_npcs() ) {
        if( shared_game( person.activity ) && person.activity.values == act.values ) {
            if( person.has_player_activity() ) {
                person.revert_after_activity();
            } else {
                person.cancel_activity();
            }
        }
    }
}

void activity_handlers::generic_game_turn_handler( player_activity *act, Character *you,
        int morale_bonus, int morale_max_bonus, int minutes )
{
    const bool live = get_creature_tracker().continuous_projection();
    const bool arcade = live && act->get_str_value( 1 ) == "realtime_arcade";
    if( ( arcade && !veh_utils::valid_arcade( *act, *you, get_map() ) ) ||
        ( live && !act->targets.empty() && ( !act->targets.front() || act->targets.front()->is_broken() ) ) ) {
        act->set_to_null();
        return;
    }
    // Apply the multiplayer bonus independently for each crossed minute.
    const int base_bonus = morale_bonus;
    const int base_max = morale_max_bonus;
    for( int ticks = minutes < 0 ? act->minute_ticks() : minutes; ticks > 0; --ticks ) {
        morale_bonus = base_bonus;
        morale_max_bonus = base_max;
        if( !arcade && !act->targets.empty() && act->get_str_value( 0 ) != "realtime_board_game" ) {
            item &game_item = *act->targets.front();
            int req = game_item.ammo_required();
            bool fail = req > 0 && game_item.ammo_consume( req, tripoint_bub_ms::zero, you ) == 0;
            if( fail ) {
                act->moves_left = 0;
                if( you->is_avatar() ) {
                    add_msg( m_info, _( "The %s runs out of batteries." ), game_item.tname() );
                }
                return;
            }
        }
        if( act->index > 0 && act->name.find( "with friends" ) != std::string::npos ) {
            // 1 friend -> x1.2,  2 friends -> x1.4,  3 friends -> x1.6  ...
            float mod = std::sqrt( ( act->index * 0.5f ) + 0.5f ) + 0.2f;
            morale_bonus = std::ceil( morale_bonus * mod );
            // half mult for max bonus
            mod = 1.f + ( mod - 1.f ) * 0.5f;
            morale_max_bonus *= mod;
        }
        // Playing alone - 1 points/min, almost 2 hours to fill
        you->add_morale( morale_game, morale_bonus, morale_max_bonus );
    }
}

// Repurposing the activity's index to convey the number of friends participating
void activity_handlers::generic_game_finish( player_activity *act, Character *you )
{
    if( shared_game( *act ) && you->is_avatar() ) {
        for( npc &person : g->all_npcs() ) {
            if( shared_game( person.activity ) && person.activity.values == act->values ) {
                const bool restore = person.has_player_activity();
                generic_game_finish( &person.activity, &person );
                if( restore ) {
                    person.revert_after_activity();
                }
            }
        }
    }
    // Apply small bonus with diminishing returns for playing with friends
    if( act->index > 0 && act->name.find( "with friends" ) != std::string::npos ) {
        float mod = 1.f;
        float acc = 0.4f;
        for( int i = act->index; i > 0; i-- ) {
            mod += acc;
            acc *= acc;
        }
        if( !act->values.empty() && act->values[0] == you->getID().get_value() ) {
            // A winner is you! Feel more happy!
            mod *= 1.5f;
            you->add_msg_if_player( m_good, _( "You won!" ) );
            you->add_msg_if_npc( m_good, _( "<npcname> won!" ) );
        }
        you->add_morale( morale_game, 4 * mod );
    }
    act->set_to_null();
}

void activity_handlers::generic_game_do_turn( player_activity *act, Character *you )
{
    if( !shared_game( *act ) ) {
        generic_game_turn_handler( act, you, 4, 60 );
        return;
    }
    // Only the organizer advances a shared game. Resolve everyone before
    // consuming any batteries or crediting the current minute.
    if( !you->is_avatar() ) {
        return;
    }
    const bool board = act->get_str_value( 0 ) == "realtime_board_game";
    const int minutes = act->minute_ticks();
    const auto available = [&]( Character &who ) {
        const auto &job = who.activity;
        if( who.pos_abs() != job.placement || who.is_dead_state() || who.in_sleep_state() ||
            !shared_game( job ) || job.values != act->values || job.str_values != act->str_values ||
            job.index != act->index ) {
            return false;
        }
        if( board && who.is_npc() ) {
            return job.targets.empty();
        }
        if( job.targets.size() != 1 || !job.targets.front() ||
            !job.targets.front().held_by( who ) || job.targets.front()->is_broken() ) {
            return false;
        }
        const auto &device = *job.targets.front();
        return board ? device.type->get_use( "PLAY_GAME" ) != nullptr :
               ( !who.is_underwater() && device.type->get_use( "PORTABLE_GAME" ) &&
                 device.typeId() == act->targets.front()->typeId() &&
                 device.ammo_sufficient( &who, std::max( 1, minutes ) ) );
    };
    const auto stop = [&]() {
        release_game_friends( *act );
        act->set_to_null();
    };
    if( act->index < 1 || act->values.size() != static_cast<size_t>( act->index ) + 2 ||
        act->values[1] != you->getID().get_value() || !available( *you ) ) {
        stop();
        return;
    }
    std::vector<npc *> friends;
    for( size_t i = 2; i < act->values.size(); ++i ) {
        npc *person = g->find_npc( character_id( act->values[i] ) );
        if( !person || !available( *person ) || !person->is_ally( *you ) ||
            !realtime::npc_available_for_dialogue( *person ) ||
            !get_map().inbounds( person->pos_abs() ) || !you->sees( get_map(), *person ) ||
            !person->can_hear( you->pos_bub(), you->get_shout_volume() ) ||
            std::find( friends.begin(), friends.end(), person ) != friends.end() ) {
            stop();
            return;
        }
        friends.push_back( person );
    }
    generic_game_turn_handler( act, you, 4, 60, minutes );
    for( npc *person : friends ) {
        person->activity.moves_left = act->moves_left;
        generic_game_turn_handler( &person->activity, person, 4, 60, minutes );
    }
}

void activity_handlers::game_do_turn( player_activity *act, Character *you )
{
    generic_game_turn_handler( act, you, 1, 100 );
}

void activity_handlers::pickaxe_do_turn( player_activity *act, Character * )
{
    const tripoint_bub_ms &pos = get_map().get_bub( act->placement );
    sfx::play_activity_sound( "tool", "pickaxe", sfx::get_heard_volume( pos ) );
    // each turn is too much
    if( realtime::tool_sound_due( *act, 1_minutes ) ) {
        //~ Sound of a Pickaxe at work!
        sounds::sound( pos, 30, sounds::sound_t::destructive_activity, _( "CHNK!  CHNK!  CHNK!" ) );
    }
}

void activity_handlers::pickaxe_finish( player_activity *act, Character *you )
{
    map &here = get_map();
    const tripoint_bub_ms pos( here.get_bub( act->placement ) );
    // Invalidate the activity early to prevent a query from mod_pain()
    act->set_to_null();
    if( you->is_avatar() ) {
        const int helpersize = you->get_num_crafting_helpers( 3 );
        if( here.is_bashable( pos ) && here.has_flag( ter_furn_flag::TFLAG_SUPPORTS_ROOF, pos ) &&
            here.ter( pos ) != ter_t_tree ) {
            // Tunneling through solid rock is sweaty, backbreaking work
            // Betcha wish you'd opted for the J-Hammer
            if( you->has_trait( trait_STOCKY_TROGLO ) ) {
                you->mod_pain( std::max( 0, ( 1 * static_cast<int>( rng( 0, 3 ) ) ) - helpersize ) );
            } else {
                you->mod_pain( std::max( 0, ( 2 * static_cast<int>( rng( 1, 3 ) ) ) - helpersize ) );
            }
        }
    }
    you->add_msg_player_or_npc( m_good,
                                _( "You finish digging." ),
                                _( "<npcname> finishes digging." ) );
    here.destroy( pos, true );
    if( !act->targets.empty() ) {
        item_location it = act->targets.front();
        if( it ) {
            you->consume_charges( *it, it->ammo_required() );
        }
    } else {
        debugmsg( "pickaxe activity targets empty" );
    }
    if( resume_for_multi_activities( *you ) ) {
        for( item &elem : here.i_at( pos ) ) {
            elem.set_var( "activity_var", you->name );
            you->may_activity_occupancy_after_end_items_loc.emplace_back( map_cursor{here.get_abs( pos )},
                    &elem );
        }
    }
}

static item_location select_fire_tinder( Character &who )
{
    inventory_filter_preset preset( []( const item_location &loc ) {
        return loc->has_flag( flag_TINDER );
    } );
    inventory_pick_selector inv_s( who, preset );
    inv_s.add_nearby_items( PICKUP_RANGE );
    inv_s.add_character_items( who );
    inv_s.set_title( _( "Select tinder to use for lighting a fire" ) );
    return inv_s.empty() ? item_location() : inv_s.execute();
}

bool activity_handlers::prepare_realtime_fire( player_activity &act, Character &who )
{
    map &here = get_map();
    const auto tile = here.get_bub( act.placement );
    const bool remote = &who != &get_player_character();
    if( !who.is_avatar() || !get_creature_tracker().continuous_projection() ||
        act.id() != ACT_START_FIRE || act.targets.empty() || !act.targets.front() ||
        ( act.targets.size() != 1 && ( !remote || act.targets.size() != 2 ) ) ||
        !here.inbounds( tile ) ) {
        return false;
    }
    const auto furn = here.furn( tile );
    act.str_values = { "realtime_tool", here.ter( tile ).id().str(), furn.id().str(),
                       act.targets.front()->typeId().str() };
    const bool kiln = furn == furn_f_kiln_empty || furn == furn_f_kiln_metal_empty ||
                      furn == furn_f_kiln_portable_empty;
    const bool smoker = furn == furn_f_smoking_rack || furn == furn_f_metal_smoking_rack;
    if( remote && ( kiln || smoker ) ) {
        // Keep the external tinder after the fixture contents, as in the local picker.
        const bool external = act.targets.size() == 2;
        if( external && ( !kiln || !act.targets.front()->has_flag( flag_REQUIRES_TINDER ) ) ) {
            return false;
        }
        const item_location tinder = external ? act.targets.back() : item_location();
        act.targets.resize( 1 );
        realtime::bind_processor( act, here, tile );
        if( external ) {
            act.targets.push_back( tinder );
            act.str_values.emplace_back( "kiln_tinder" );
        }
        return realtime_fire_progress( act, who ) > 0;
    }
    if( remote ) {
        if( !here.is_flammable( tile ) ) {
            return false;
        }
        if( act.targets.front()->has_flag( flag_REQUIRES_TINDER ) ) {
            if( act.targets.size() == 1 ) {
                auto stack = here.i_at( tile );
                const auto ground = std::find_if( stack.begin(), stack.end(), [&]( const item &obj ) {
                    return obj.has_flag( flag_TINDER ) && obj.is_owned_by( who, true ) && obj.count() > 0;
                } );
                if( ground == stack.end() ) {
                    return false;
                }
                act.targets.emplace_back( map_cursor( tile ), &*ground );
                act.str_values.emplace_back( "peer_ground" );
            } else {
                act.str_values.emplace_back( "peer_tinder" );
            }
        } else if( act.targets.size() != 1 ) {
            return false;
        }
        return realtime_fire_progress( act, who ) > 0;
    }
    if( kiln || smoker ) {
        realtime::bind_processor( act, here, tile );
    }
    if( act.targets.front()->has_flag( flag_REQUIRES_TINDER ) && !smoker && !here.tinder_at( tile ) ) {
        item_location tinder = select_fire_tinder( who );
        if( !tinder ) {
            who.add_msg_if_player( m_info, _( "This item requires tinder to light." ) );
            return false;
        }
        act.targets.push_back( tinder );
        if( kiln ) {
            act.str_values.emplace_back( "kiln_tinder" );
        }
    }
    return realtime_fire_progress( act, who ) > 0;
}

int activity_handlers::realtime_fire_progress( const player_activity &act, const Character &who )
{
    map &here = get_map();
    const auto tile = here.get_bub( act.placement );
    const bool batch = act.get_str_value( 4 ) == "processor";
    if( act.targets.empty() || ( batch ? !realtime::processor_unchanged( act, who, here ) :
                                 act.targets.size() > 2 ) || !here.inbounds( tile ) ||
        tile.z() != who.posz() || square_dist( tile, who.pos_bub( here ) ) != 1 ||
        here.ter( tile ).id().str() != act.get_str_value( 1 ) ||
        here.furn( tile ).id().str() != act.get_str_value( 2 ) || here.get_field( tile, fd_fire ) ) {
        return 0;
    }
    const auto &tool = act.targets.front();
    if( !realtime_transfer_reachable( tool, who, PICKUP_RANGE ) || tool->is_broken() ||
        tool->typeId().str() != act.get_str_value( 3 ) || who.is_underwater() ||
        !tool->ammo_sufficient( &who ) ) {
        return 0;
    }
    if( who.is_avatar() && &who != &get_player_character() ) {
        if( !tool.held_by( who ) || ( !batch && !here.is_flammable( tile ) ) ) {
            return 0;
        }
        if( batch ) {
            if( act.str_values.back() == "kiln_tinder" ) {
                const auto &fuel = act.targets.back();
                if( !fuel || !fuel.held_by( who ) || fuel->active || !fuel->empty() ) {
                    return 0;
                }
            }
        } else if( tool->has_flag( flag_REQUIRES_TINDER ) ) {
            const bool carried = act.get_str_value( 4 ) == "peer_tinder";
            const auto &tinder = act.targets.back();
            if( act.targets.size() != 2 || !realtime_transfer_reachable( tinder, who, 1 ) ||
                !tinder->has_flag( flag_TINDER ) || tinder->count() <= 0 || tinder == tool ||
                tinder.eventually_contains( tool ) || tool.eventually_contains( tinder ) ||
                ( carried ? !tinder.held_by( who ) || !tinder->empty() || tinder->active :
                  act.get_str_value( 4 ) != "peer_ground" ||
                  tinder.where() != item_location::type::map || tinder.pos_abs() != act.placement ) ) {
                return 0;
            }
        } else if( act.targets.size() != 1 ) {
            return 0;
        }
    }
    const auto *use = tool->type->get_use( "firestarter" );
    const auto *starter = use ? dynamic_cast<const firestarter_actor *>( use->get_actor_ptr() ) : nullptr;
    if( !starter ) {
        return 0;
    }
    const float light = starter->light_mod( &here, who.pos_bub( here ) );
    return light < 0.1f ? 0 : static_cast<int>( std::ceil( light * 100 ) );
}

void activity_handlers::start_fire_finish( player_activity *act, Character *you )
{
    map &here = get_map();

    static const std::string iuse_name_string( "firestarter" );

    const bool remote = you->is_avatar() && get_creature_tracker().continuous_projection() &&
                        you != &get_player_character();
    if( you->is_avatar() && get_creature_tracker().continuous_projection() &&
        ( remote || act->get_str_value( 4 ) == "processor" ) && realtime_fire_progress( *act, *you ) <= 0 ) {
        act->set_to_null();
        return;
    }
    item &it = *act->targets.front();
    item *used_tool = it.get_usable_item( iuse_name_string );
    if( used_tool == nullptr ) {
        debugmsg( "Lost tool used for starting fire" );
        act->set_to_null();
        return;
    }

    const use_function *use_fun = used_tool->get_use( iuse_name_string );
    const firestarter_actor *actor = dynamic_cast<const firestarter_actor *>
                                     ( use_fun->get_actor_ptr() );
    if( actor == nullptr ) {
        debugmsg( "iuse_actor type descriptor and actual type mismatch" );
        act->set_to_null();
        return;
    }

    const furn_id &f_id = here.furn( here.get_bub( act->placement ) );
    const bool is_smoking_rack = f_id == furn_f_metal_smoking_rack ||
                                 f_id == furn_f_smoking_rack;
    const bool is_kiln = f_id == furn_f_kiln_empty ||
                         f_id == furn_f_kiln_metal_empty || f_id == furn_f_kiln_portable_empty;

    if( you->is_avatar() && get_creature_tracker().continuous_projection() ) {
        const auto site = here.get_bub( act->placement );
        if( ( is_smoking_rack && !iexamine::smoker_prep( *you, site ) ) ||
            ( is_kiln && !iexamine::kiln_prep( *you, site ) ) ) {
            act->set_to_null();
            return;
        }
    }
    const bool batch = you->is_avatar() && get_creature_tracker().continuous_projection() &&
                       act->get_str_value( 4 ) == "processor";
    if( !batch && !remote ) {
        you->practice( skill_survival, act->index, 5 );
    }
    firestarter_actor::start_type st = firestarter_actor::start_type::FIRE;

    if( is_smoking_rack ) {
        st = firestarter_actor::start_type::SMOKER;
    } else if( is_kiln ) {
        st = firestarter_actor::start_type::KILN;
    }

    const auto tool_pos = you->is_avatar() && get_creature_tracker().continuous_projection() ?
                          act->targets.front().pos_bub( here ) : you->pos_bub();
    if( !batch && !remote ) {
        it.activation_consume( 1, tool_pos, you );
    }
    const bool success = firestarter_actor::resolve_firestarter_use( you, &here,
                         here.get_bub( act->placement ), st );
    if( success && ( batch || remote ) ) {
        if( act->str_values.back() == "kiln_tinder" || act->get_str_value( 4 ) == "peer_tinder" ) {
            auto &tinder = act->targets.back();
            if( tinder->count() > 1 ) {
                --tinder->charges;
                tinder.on_contents_changed();
            } else {
                tinder.remove_item();
            }
        }
        it.activation_consume( 1, tool_pos, you );
        you->practice( skill_survival, act->index, 5 );
        you->invalidate_crafting_inventory();
        you->invalidate_weight_carried_cache();
    }

    act->set_to_null();
}

void activity_handlers::start_fire_do_turn( player_activity *act, Character *you )
{
    map &here = get_map();
    tripoint_bub_ms where = here.get_bub( act->placement );
    const bool live = you->is_avatar() && get_creature_tracker().continuous_projection();
    if( live && ( act->get_str_value( 0 ) != "realtime_tool" ||
                  realtime_fire_progress( *act, *you ) <= 0 ) ) {
        you->cancel_activity();
        return;
    }
    if( !( live && act->get_str_value( 4 ) == "processor" ) && !here.is_flammable( where ) ) {
        try_fuel_fire( *act, *you, true );
        if( !here.is_flammable( where ) ) {
            if( here.has_flag_ter( ter_furn_flag::TFLAG_DEEP_WATER, where ) ||
                here.has_flag_ter( ter_furn_flag::TFLAG_SHALLOW_WATER, where ) ) {
                you->add_msg_if_player( m_info, _( "You can't light a fire on water." ) );
            } else {
                you->add_msg_if_player( m_info, _( "There's nothing to light there." ) );
            }
            you->cancel_activity();
            return;
        }
    }

    // Sometimes when an item is dropped it causes the whole item* to get set to null.
    // This null pointer gets cast to a reference at some point, causing UB and
    // segfaults. It looks like something is supposed to catch this, maybe
    // get_safe_reference in item.cpp, but it's not working so we check for a
    // null pointer here.
    //
    if( act->targets.front().get_item() == nullptr ) {
        add_msg( m_bad, _( "You have lost the item you were using to start the fire." ) );
        you->cancel_activity();
        return;
    }

    item &firestarter = *act->targets.front();

    const furn_id f_id = here.furn( here.get_bub( act->placement ) );
    const bool is_smoker = f_id == furn_f_smoking_rack ||
                           f_id == furn_f_metal_smoking_rack;

    // Commit a guest's selected tinder only once, after successful ignition.
    if( firestarter.has_flag( flag_REQUIRES_TINDER ) && !is_smoker &&
        !( live && ( act->get_str_value( 4 ) == "processor" || you != &get_player_character() ) ) ) {
        if( !here.tinder_at( where ) ) {
            item_location tinder = live ? ( act->targets.size() == 2 ? act->targets.back() :
                                           item_location() ) : select_fire_tinder( *you );
            if( !tinder || ( live && ( !realtime_transfer_reachable( tinder, *you, PICKUP_RANGE ) ||
                                       !tinder->has_flag( flag_TINDER ) || tinder->count() <= 0 ||
                                       tinder == act->targets.front() ||
                                       tinder.eventually_contains( act->targets.front() ) ) ) ) {
                you->add_msg_if_player( m_info, _( "This item requires tinder to light." ) );
                you->cancel_activity();
                return;
            }

            item copy = *tinder;
            bool count_by_charges = tinder->count_by_charges();
            if( count_by_charges ) {
                tinder->charges--;
                copy.charges = 1;
                if( live && tinder->charges > 0 ) {
                    copy.realtime_item_id = 0;
                }
            }
            here.add_item_or_charges( where, copy );
            if( !count_by_charges || tinder->charges <= 0 ) {
                tinder.remove_item();
            } else if( live ) {
                tinder.on_contents_changed();
            }
            if( live ) {
                act->targets.resize( 1 );
                you->invalidate_crafting_inventory();
            }
        }
    }

    const use_function *usef = firestarter.type->get_use( "firestarter" );
    if( usef == nullptr || usef->get_actor_ptr() == nullptr ) {
        add_msg( m_bad, _( "You have lost the item you were using to start the fire." ) );
        you->cancel_activity();
        return;
    }

    you->mod_moves( -you->get_moves() );
    const firestarter_actor *actor = dynamic_cast<const firestarter_actor *>( usef->get_actor_ptr() );
    const float light = actor->light_mod( &here, you->pos_bub( here ) );
    act->moves_left -= light * 100;
    if( light < 0.1 ) {
        add_msg( m_bad, _( "There is not enough sunlight to start a fire now.  You stop trying." ) );
        you->cancel_activity();
    }
}

static bool magic_train( player_activity *act, Character *you )
{
    if( !you ) {
        return false;
    }
    const spell_id &sp_id = spell_id( act->name );
    if( sp_id.is_valid() ) {
        const bool knows = you->magic->knows_spell( sp_id );
        if( knows ) {
            spell &studying = you->magic->get_spell( sp_id );
            const int expert_multiplier = act->values.empty() ? 0 : act->values[0];
            const int xp = roll_remainder( studying.exp_modifier( *you ) * expert_multiplier );
            studying.gain_exp( *you, xp );
            you->add_msg_player_or_npc( m_good, _( "You learn a little about the spell: %s" ),
                                        _( "<npcname> learns a little about the spell: %s" ), sp_id->name );
        } else {
            if( act->realtime_lesson() ) {
                const std::string confirmed = act->get_str_value( 2 );
                you->magic->learn_spell( &sp_id.obj(), *you, false, &confirmed );
            } else {
                you->magic->learn_spell( act->name, *you );
            }
            // you can decline to learn this spell , as it may lock you out of other magic.
            if( you->magic->knows_spell( sp_id ) ) {
                you->add_msg_player_or_npc( m_good, _( "You learn %s." ),
                                            _( "<npcname> learns %s." ), sp_id->name.translated() );
            } else {
                act->set_to_null();
            }
        }
        return true;
    }
    return false;
}

void activity_handlers::teach_finish( player_activity *act, Character *you )
{
    const skill_id sk( act->name );
    const proficiency_id pr( act->name );
    const matype_id ma( act->name );
    const spell_id sp( act->name );

    std::string subject;
    if( sk.is_valid() ) {
        subject = sk->name();
    } else if( pr.is_valid() ) {
        subject = pr->name();
    } else if( ma.is_valid() ) {
        subject = ma->name.translated();
    } else if( sp.is_valid() ) {
        subject = sp->name.translated();
    } else {
        debugmsg( "teach_finish without a valid skill or style or spell name" );
    }

    if( you->is_avatar() ) {
        add_msg( m_good, _( "You finish teaching %s." ), subject );
    } else {
        add_msg( m_good, _( "%s finishes teaching %s." ), you->name, subject );
    }

    act->set_to_null();
}

void activity_handlers::train_finish( player_activity *act, Character *you )
{
    const std::vector<npc *> teachlist = g->get_npcs_if( [act]( const npc & n ) {
        return n.getID().get_value() == act->index;
    } );
    Character *teacher = &get_player_character();
    if( !teachlist.empty() ) {
        teacher = teachlist.front();
    }
    if( teacher->activity.id() == ACT_TRAIN_TEACHER ) {
        bool all_students_done = true;
        g->get_npcs_if( [&]( const npc & n ) {
            for( int st_id : teacher->activity.values ) {
                if( n.getID().get_value() == st_id && n.activity.id() == ACT_TRAIN ) {
                    all_students_done = false;
                    break;
                }
            }
            return false;
        } );
        if( all_students_done ) {
            teacher->cancel_activity();
        }
    }

    finish_training_subject( act, you );
}

void activity_handlers::finish_training_subject( player_activity *act, Character *you )
{
    const skill_id sk( act->name );
    if( sk.is_valid() ) {
        const Skill &skill = sk.obj();
        std::string skill_name = skill.name();
        int old_skill_level = you->get_knowledge_level( sk );
        you->practice( sk, 100, old_skill_level + 2 );
        int new_skill_level = you->get_knowledge_level( sk );
        if( old_skill_level != new_skill_level ) {
            if( you->is_avatar() ) {
                add_msg( m_good, _( "You finish training %s to level %d." ),
                         skill_name, new_skill_level );
            }
            get_event_bus().send<event_type::gains_skill_level>( you->getID(), sk, new_skill_level );
        } else if( you->is_avatar() ) {
            add_msg( m_good, _( "You get some training in %s." ), skill_name );
        }
        act->set_to_null();
        return;
    }

    const proficiency_id &proficiency = proficiency_id( act->name );
    if( proficiency.is_valid() ) {
        you->practice_proficiency( proficiency, 15_minutes );
        if( you->is_avatar() ) {
            add_msg( m_good, _( "You get some training in %s." ), proficiency->name() );
        }
        act->set_to_null();
        return;
    }

    const matype_id &ma_id = matype_id( act->name );
    if( ma_id.is_valid() ) {
        const martialart &mastyle = ma_id.obj();
        // Trained martial arts,
        get_event_bus().send<event_type::learns_martial_art>( you->getID(), ma_id );
        you->martial_arts_data->learn_style( mastyle.id, you->is_avatar() );
    } else if( !magic_train( act, you ) ) {
        debugmsg( "train_finish without a valid skill or style or spell name" );
    }

    act->set_to_null();
}

void activity_handlers::vehicle_finish( player_activity *act, Character *you )
{
    map &here = get_map();
    if( you->is_avatar() && get_creature_tracker().continuous_projection() ) {
        // Recheck after the last simulation step. A removal may destroy the
        // vehicle, and returning to the native workbench would reenter input.
        you->invalidate_crafting_inventory();
        const activity_id parent( act->name );
        const bool completed = veh_interact::complete_vehicle( here, *you );
        here.invalidate_map_cache( you->posz() );
        act->set_to_null();
        // Only a successful operation can schedule another part. A missing
        // tool or failed removal must not restart the same job forever.
        if( completed && realtime::vehicle_zone_job( parent ) ) {
            you->assign_activity( parent );
        }
        return;
    }
    //Grab this now, in case the vehicle gets shifted
    const optional_vpart_position vp = here.veh_at( here.get_bub( tripoint_abs_ms( act->values[0],
                                       act->values[1],
                                       you->posz() ) ) );
    veh_interact::complete_vehicle( here, *you );
    // complete_vehicle set activity type to NULL if the vehicle
    // was completely dismantled, otherwise the vehicle still exist and
    // is to be examined again.
    if( act->is_null() ) {
        if( npc *guy = dynamic_cast<npc *>( you ) ) {
            guy->revert_after_activity();
            guy->set_moves( 0 );
        }
        return;
    }
    act->set_to_null();
    if( !you->is_npc() ) {
        if( act->values.size() < 7 ) {
            dbg( D_ERROR ) << "game:process_activity: invalid ACT_VEHICLE values: "
                           << act->values.size();
            debugmsg( "process_activity invalid ACT_VEHICLE values:%d",
                      act->values.size() );
        } else {
            if( vp ) {
                here.invalidate_map_cache( here.get_abs_sub().z() );
                // TODO: Z (and also where the activity is queued)
                // Or not, because the vehicle coordinates are dropped anyway
                if( !resume_for_multi_activities( *you ) ) {
                    point_rel_ms int_p( act->values[ 2 ], act->values[ 3 ] );
                    if( vp->vehicle().is_appliance() ) {
                        g->exam_appliance( vp->vehicle(), int_p );
                    } else {
                        g->exam_vehicle( vp->vehicle(), int_p );
                    }
                }
                return;
            } else {
                dbg( D_ERROR ) << "game:process_activity: ACT_VEHICLE: vehicle not found";
                debugmsg( "process_activity ACT_VEHICLE: vehicle not found" );
            }
        }
    }
}

void activity_handlers::update_realtime_charger( player_activity &act, Character &who, bool advance )
{
    const int limit = to_seconds<int>( 1600_minutes );
    // Both counters are serialized. Only complete work seconds count toward
    // the next kJ, regardless of calendar phase or the configured day length.
    if( act.targets.size() != 2 || act.values.size() != 2 ||
        act.values[0] < 0 || act.values[1] < act.values[0] || act.values[1] >= limit ||
        !act.targets.front() || !act.targets.front().held_by( who ) ||
        act.targets.front()->is_broken() || !act.targets.back() ||
        act.targets.front()->magazine_current() != act.targets.back().get_item() ||
        !act.targets.back()->has_flag( flag_RECHARGE ) || who.is_underwater() ) {
        act.set_to_null();
        who.add_msg_if_player( m_info, _( "You can't do that right now." ) );
        return;
    }
    if( who.get_sleepiness() >= sleepiness_levels::DEAD_TIRED ) {
        act.moves_left = 0;
        who.add_msg_if_player( m_info, _( "You're too exhausted to keep cranking." ) );
        return;
    }
    item &charger = *act.targets.front();
    const int capacity = charger.ammo_capacity( ammo_battery );
    const float mult = who.exertion_adjusted_move_multiplier( act.exertion_level() );
    if( mult <= 0.0f ) {
        act.set_to_null();
        return;
    }
    const int interval = std::max( 1, static_cast<int>( to_seconds<int>( 144_seconds ) / mult ) );
    int &partial = act.values[0];
    int &elapsed = act.values[1];
    if( advance && charger.ammo_remaining() < capacity ) {
        ++elapsed;
        if( ++partial >= interval ) {
            charger.ammo_set( itype_battery, charger.ammo_remaining() + 1 );
            partial = 0;
        }
    }
    const int missing = capacity - charger.ammo_remaining();
    if( missing <= 0 ) {
        who.add_msg_if_player( m_info, _( "You've charged the battery completely." ) );
        act.moves_left = 0;
        return;
    }
    const int remaining = std::min<int64_t>( limit - elapsed,
                          static_cast<int64_t>( missing ) * interval - partial );
    act.moves_left = to_moves<int>( time_duration::from_seconds( remaining ) );
    act.moves_total = to_moves<int>( time_duration::from_seconds( elapsed + remaining ) );
}

void activity_handlers::hand_crank_do_turn( player_activity *act, Character *you )
{
    if( you->is_avatar() && get_creature_tracker().continuous_projection() ) {
        update_realtime_charger( *act, *you, true );
        return;
    }
    // Hand-crank chargers seem to range from 2 watt (very common easily verified)
    // to 10 watt (suspicious claims from some manufacturers) sustained output.
    // It takes 2.4 minutes to produce 1kj at just slightly under 7 watts (25 kj per hour)
    // time-based instead of speed based because it's a sustained activity
    item &hand_crank_item = *act->targets.front();

    int time_to_crank = to_seconds<int>( 144_seconds );
    // Modify for weariness
    time_to_crank /= you->exertion_adjusted_move_multiplier( act->exertion_level() );
    if( calendar::once_every( time_duration::from_seconds( time_to_crank ) ) ) {
        if( hand_crank_item.ammo_capacity( ammo_battery ) > hand_crank_item.ammo_remaining( ) ) {
            hand_crank_item.ammo_set( itype_battery, hand_crank_item.ammo_remaining( ) + 1 );
        } else {
            act->moves_left = 0;
            add_msg( m_info, _( "You've charged the battery completely." ) );
        }
    }
    if( you->get_sleepiness() >= sleepiness_levels::DEAD_TIRED ) {
        act->moves_left = 0;
        add_msg( m_info, _( "You're too exhausted to keep cranking." ) );
    }

}

void activity_handlers::vibe_do_turn( player_activity *act, Character *you )
{
    //Using a vibrator takes time (10 minutes), not speed
    //Linear increase in morale during action with a small boost at end
    //Deduct 1 battery charge for every minute in use, or vibrator is much less effective
    item &vibrator_item = *act->targets.front();

    if( you->encumb( bodypart_id( "mouth" ) ) >= 30 ) {
        act->moves_left = 0;
        add_msg( m_bad, _( "You have trouble breathing, and stop." ) );
    }

    for( int ticks = act->minute_ticks(); ticks > 0; --ticks ) {
        if( vibrator_item.ammo_remaining( you ) > 0 ) {
            vibrator_item.ammo_consume( 1, you->pos_bub(), you );
            you->add_morale( morale_feeling_good, 3, 40 );
            if( vibrator_item.ammo_remaining( you ) == 0 ) {
                add_msg( m_info, _( "The %s runs out of batteries." ), vibrator_item.tname() );
            }
        } else {
            //twenty minutes to fill
            you->add_morale( morale_feeling_good, 1, 40 );
        }
    }
    // Dead Tired: different kind of relaxation needed
    if( you->get_sleepiness() >= sleepiness_levels::DEAD_TIRED ) {
        act->moves_left = 0;
        add_msg( m_info, _( "You're too tired to continue." ) );
    }

    // Vibrator requires that you be able to move around, stretch, etc, so doesn't play
    // well with roots.  Sorry.  :-(
}

void activity_handlers::start_engines_finish( player_activity *act, Character *you )
{
    map &here = get_map();
    const bool live = get_creature_tracker().continuous_projection() && you->is_avatar();
    const bool program = live && act->get_str_value( 0 ) == "realtime_autopilot";
    // In a live world a new vehicle may now occupy the engine's old tile.
    // Never fall through to the legacy lookup for stale or unbound jobs.
    vehicle *veh = live ? realtime::pending_engine_start( *you, here, *act ) : g->remoteveh();
    act->set_to_null();
    if( live && !veh ) {
        you->add_msg_if_player( m_info, _( "You can't take control of this vehicle right now." ) );
        return;
    }
    if( !veh ) {
        const tripoint_bub_ms pos = get_player_character().pos_bub() + act->relative_placement;
        veh = veh_pointer_or_null( here.veh_at( pos ) );
        if( !veh ) {
            return;
        }
    }

    int attempted = 0;
    int non_muscle_attempted = 0;
    int started = 0;
    int non_muscle_started = 0;
    int non_combustion_started = 0;
    std::vector<int> failed;
    const bool take_control = act->values[0];

    for( const int p : veh->engines ) {
        vehicle_part &vp = veh->part( p );
        if( veh->is_engine_on( vp ) ) {
            attempted++;
            if( !veh->is_engine_type( vp, itype_muscle ) &&
                !veh->is_engine_type( vp, itype_animal ) ) {
                non_muscle_attempted++;
            }
            if( veh->start_engine( here, vp ) ) {
                started++;
                if( !veh->is_engine_type( vp, itype_muscle ) &&
                    !veh->is_engine_type( vp, itype_animal ) ) {
                    non_muscle_started++;
                } else {
                    non_combustion_started++;
                }
            } else if( live ) {
                failed.push_back( p );
            }
        }
    }

    // Only running engines contribute power and consume fuel. Keep the
    // selection for a retry if every starter failed.
    if( started ) {
        for( int p : failed ) {
            veh->part( p ).enabled = false;
        }
    }
    //Did any engines start?
    veh->engine_on = started;
    if( program && started && !realtime::program_autopilot( *you->as_avatar(), here, *veh,
            act->str_values[3] == "patrol" ) ) {
        you->add_msg_if_player( m_info, _( "You can't take control of this vehicle right now." ) );
    }
    //init working engine noise
    sfx::do_vehicle_engine_sfx();

    if( attempted == 0 ) {
        you->add_msg_if_player( m_info, _( "The %s doesn't have an engine!" ), veh->name );
    } else if( non_muscle_attempted > 0 ) {
        //Some non-muscle engines tried to start
        if( non_muscle_attempted == non_muscle_started ) {
            //All of the non-muscle engines started
            add_msg_if_player_sees( you->pos_bub(), n_gettext( "The %s's engine starts up.",
                                    "The %s's engines start up.", non_muscle_started ), veh->name );
        } else if( non_muscle_started > 0 ) {
            //Only some of the non-muscle engines started
            add_msg_if_player_sees( you->pos_bub(), n_gettext( "One of the %s's engines start up.",
                                    "Some of the %s's engines start up.", non_muscle_started ), veh->name );
        } else if( non_combustion_started > 0 ) {
            //Non-combustions "engines" started
            you->add_msg_if_player( _( "The %s is ready for movement." ), veh->name );
        } else {
            //All of the non-muscle engines failed
            if( you->is_avatar() ) {
                add_msg( m_bad, n_gettext( "The %s's engine fails to start.",
                                           "The %s's engines fail to start.", non_muscle_attempted ), veh->name );
            } else {
                add_msg_if_player_sees( you->pos_bub(), n_gettext( "The %s's engine fails to start.",
                                        "The %s's engines fail to start.", non_muscle_attempted ), veh->name );
            }
        }
    }

    if( take_control && !veh->engine_on && !veh->velocity ) {
        you->controlling_vehicle = false;
        you->add_msg_if_player( _( "You let go of the controls." ) );
    }
}

enum class repeat_type : int {
    // INIT should be zero. In some scenarios (vehicle welder), activity value default to zero.
    INIT = 0,       // Haven't found repeat value yet.
    ONCE = 1,       // Attempt repair (and refit if possible) just once
    // value 2 obsolete - previously used for reinforcement
    FULL = 3,       // Continue repairing until damage==0 (and until refitted if possible)
    EVENT = 4,      // Continue repairing (and refit if possible) until something interesting happens
    REFIT_ONCE = 5, // Try refitting once, but don't repair
    REFIT_FULL = 6, // Continue refitting until item fits, but don't repair
    CANCEL = 7,     // Stop repeating
};

using I = std::underlying_type_t<repeat_type>;
static constexpr bool operator>=( const I &lhs, const repeat_type &rhs )
{
    return lhs >= static_cast<I>( rhs );
}

static constexpr bool operator<=( const I &lhs, const repeat_type &rhs )
{
    return lhs <= static_cast<I>( rhs );
}

static constexpr I operator-( const repeat_type &lhs, const repeat_type &rhs )
{
    return static_cast<I>( lhs ) - static_cast<I>( rhs );
}

static repeat_type repeat_menu( const std::string &title, repeat_type last_selection,
                                const bool can_refit )
{
    uilist rmenu;
    rmenu.text = title;

    rmenu.addentry( static_cast<int>( repeat_type::ONCE ), true, '1',
                    can_refit ? _( "Attempt to refit or repair once" ) : _( "Attempt to repair once" ) );
    rmenu.addentry( static_cast<int>( repeat_type::FULL ), true, '2',
                    can_refit ? _( "Repeat until refitted and fully repaired" ) : _( "Repeat until fully repaired" ) );
    rmenu.addentry( static_cast<int>( repeat_type::EVENT ), true, '3',
                    can_refit ? _( "Refit or repair until success/failure/level up" ) :
                    _( "Repair until success/failure/level up" ) );
    rmenu.addentry( static_cast<int>( repeat_type::REFIT_ONCE ), can_refit, '4',
                    _( "Attempt to refit once" ) );
    rmenu.addentry( static_cast<int>( repeat_type::REFIT_FULL ), can_refit, '5',
                    _( "Repeat until refitted" ) );
    rmenu.addentry( static_cast<int>( repeat_type::INIT ), true, '6', _( "Back to item selection" ) );

    rmenu.selected = last_selection - repeat_type::ONCE;
    rmenu.query();

    if( rmenu.ret >= repeat_type::INIT && rmenu.ret <= repeat_type::REFIT_FULL ) {
        return static_cast<repeat_type>( rmenu.ret );
    }

    return repeat_type::CANCEL;
}

// HACK: This is a part of a hack to provide pseudo items for long repair activity
// Note: similar hack could be used to implement all sorts of vehicle pseudo-items
//  and possibly CBM pseudo-items too.
struct weldrig_hack {
    std::optional<vpart_reference> part;
    item pseudo;

    weldrig_hack() : part( std::nullopt ) { }

    bool init( const player_activity &act ) {
        map &here = get_map();
        if( act.coords.empty() || act.str_values.size() < 2 ||
            act.get_str_value( 1 ) == "realtime_single_repair" ) {
            return false;
        }

        const optional_vpart_position vp = here.veh_at( here.get_bub( act.coords[0] ) );
        if( !vp ) {
            return false;
        }

        itype_id tool_id( act.get_str_value( 1, "" ) );
        pseudo = item( tool_id, calendar::turn );
        part = vp->part_with_tool( here, tool_id );
        return part.has_value();
    }

    item &get_item() {
        map &here = get_map();

        if( !part ) {
            // null item should be handled just fine
            return null_item_reference();
        }
        pseudo.set_flag( STATIC( flag_id( "PSEUDO" ) ) );
        item mag_mod( itype_pseudo_magazine_mod );
        mag_mod.set_flag( STATIC( flag_id( "IRREMOVABLE" ) ) );
        if( !pseudo.put_in( mag_mod, pocket_type::MOD ).success() ) {
            debugmsg( "tool %s has no space for a %s, this is likely a bug",
                      pseudo.typeId().str(), mag_mod.type->nname( 1 ) );
        }
        itype_id mag_type;
        if( pseudo.can_link_up() ) {
            mag_type = itype_pseudo_magazine;
        } else {
            mag_type = pseudo.magazine_default();
        }
        item mag( mag_type );
        mag.clear_items(); // no initial ammo
        if( !pseudo.put_in( mag, pocket_type::MAGAZINE_WELL ).success() ) {
            debugmsg( "inserting %s into %s's MAGAZINE_WELL pocket failed",
                      mag.typeId().str(), pseudo.typeId().str() );
            return null_item_reference();
        }
        pseudo.ammo_set( itype_battery, part->vehicle().drain( here,  itype_battery,
                         pseudo.ammo_capacity( ammo_battery ),
                         return_true< vehicle_part &>, false ) ); // no cable loss since all of this is virtual
        return pseudo;
    }

    void clean_up() {
        if( !part ) {
            return;
        }

        map &here = get_map();

        part->vehicle().charge_battery( here, pseudo.ammo_remaining( ),
                                        false ); // return unused charges without cable loss
    }

    ~weldrig_hack() {
        clean_up();
    }
};

void activity_handlers::repair_item_finish( player_activity *act, Character *you )
{
    const bool realtime = you->is_avatar() && get_creature_tracker().continuous_projection() &&
                          act->get_str_value( 1 ) == "realtime_single_repair";
    if( realtime ) {
        if( act->targets.size() != 2 || !act->targets[0] || !act->targets[1] ) {
            act->set_to_null();
            return;
        }
        const bool mend = act->get_str_value( 2 ) == "repeat_mending";
        act->values = { static_cast<int>( mend ? repeat_type::FULL : repeat_type::ONCE ) };
    }
    ::repair_item_finish( act, you, realtime );
}

void repair_item_finish( player_activity *act, Character *you, bool no_menu )
{
    map &here = get_map();
    const std::string iuse_name_string = act->get_str_value( 0, "repair_item" );
    repeat_type repeat = static_cast<repeat_type>( act->get_value( 0,
                         static_cast<int>( repeat_type::INIT ) ) );
    weldrig_hack w_hack;
    item_location *ploc = nullptr;

    if( !act->targets.empty() ) {
        ploc = act->targets.data();
    }
    item *main_tool = &( !w_hack.init( *act ) ?
                         ploc ?
                         **ploc : you->i_at( act->index ) : w_hack.get_item() );
    if( main_tool == nullptr ) {
        debugmsg( "Empty main tool for repair" );
        act->set_to_null();
        return;
    }
    item *used_tool = main_tool->get_usable_item( iuse_name_string );
    if( used_tool == nullptr ) {
        debugmsg( "Lost tool used for long repair" );
        act->set_to_null();
        return;
    }

    const use_function *use_fun = used_tool->get_use( iuse_name_string );
    // TODO: De-uglify this block. Something like get_use<iuse_actor_type>() maybe?
    const repair_item_actor *actor = dynamic_cast<const repair_item_actor *>
                                     ( use_fun->get_actor_ptr() );
    if( actor == nullptr ) {
        debugmsg( "iuse_actor type descriptor and actual type mismatch" );
        act->set_to_null();
        return;
    }

    if( no_menu && act->get_str_value( 1 ) == "realtime_single_repair" &&
        !actor->can_use_tool( *you, *used_tool, true ) ) {
        act->set_to_null();
        return;
    }

    // Valid Repeat choice and target, attempt repair.
    if( repeat != repeat_type::INIT && act->targets.size() >= 2 ) {
        item_location &fix_location = act->targets[1];
        if( !fix_location ) {
            // The item could disappear for various reasons: moved by follower, burned up, eaten by a grue, etc.
            you->add_msg_if_player( m_warning, _( "You can no longer find the item to repair." ) );
            act->set_to_null();
            return;
        }

        // Remember our level: we want to stop retrying on level up
        const int old_level = you->get_skill_level( actor->used_skill );
        const repair_item_actor::attempt_hint attempt = actor->repair( *you, *used_tool,
                fix_location, repeat == repeat_type::REFIT_ONCE || repeat == repeat_type::REFIT_FULL );
        // Warning: The above call to `repair_item_actor::repair` might
        // invalidate the item and the item_location, for example when
        // spilling items from spillable containers. It is therefore
        // important that we don't use `fix_location` in code below
        // here without first checking whether it is still valid.

        // If the item being repaired has been destroyed stop further
        // processing in case the items being used for the repair was
        // contained by the item being repaired, which will result
        // in the tool being invalid
        if( attempt == repair_item_actor::AS_DESTROYED ) {
            act->set_to_null();
            return;
        }

        if( attempt != repair_item_actor::AS_CANT ) {
            if( ploc && ploc->where() == item_location::type::map ) {
                used_tool->ammo_consume( used_tool->ammo_required(), ploc->pos_bub( here ), you );
            } else {
                you->consume_charges( *used_tool, used_tool->ammo_required() );
            }
        }

        // TODO: Allow setting this in the actor
        // TODO: Don't use charges_to_use: welder has 50 charges per use, soldering iron has 1
        if( !used_tool->ammo_sufficient( you ) ) {
            you->add_msg_if_player( _( "Your %s ran out of charges." ), used_tool->tname() );
            act->set_to_null();
            return;
        }

        // Print message explaining why we stopped
        // But only if we didn't destroy the item (because then it's obvious)
        const bool destroyed = attempt == repair_item_actor::AS_DESTROYED;
        const bool cannot_continue_repair = attempt == repair_item_actor::AS_CANT || destroyed ||
                                            !fix_location ||
                                            !actor->can_repair_target( *you, *fix_location, !destroyed, true );
        if( no_menu && act->get_str_value( 2 ) == "repeat_mending" &&
            ( cannot_continue_repair || attempt == repair_item_actor::AS_FAILURE ||
              fix_location->damage() <= fix_location->degradation() ) ) {
            act->set_to_null();
            return;
        }
        if( cannot_continue_repair ) {
            // Cannot continue to repair target, select another target.
            // **Warning**: as soon as the item is popped back, it is destroyed and can't be used anymore!
            act->targets.pop_back();
        }

        const bool event_happened = attempt == repair_item_actor::AS_FAILURE ||
                                    attempt == repair_item_actor::AS_SUCCESS ||
                                    old_level != static_cast<int>( you->get_skill_level( actor->used_skill ) );
        const bool can_refit = !destroyed && !cannot_continue_repair &&
                               fix_location->has_flag( flag_VARSIZE ) &&
                               !fix_location->has_flag( flag_FIT );

        const bool need_input =
            ( repeat == repeat_type::ONCE ) ||
            ( repeat == repeat_type::EVENT && event_happened ) ||
            ( repeat == repeat_type::FULL && cannot_continue_repair ) ||
            ( repeat == repeat_type::REFIT_ONCE ) ||
            ( repeat == repeat_type::REFIT_FULL && !can_refit );
        if( need_input ) {
            repeat = repeat_type::INIT;
            if( no_menu ) {
                act->set_to_null();
                return;
            }
        }
    }
    // Check tool is valid before we query target and Repeat choice.
    if( !actor->can_use_tool( *you, *used_tool, true ) ) {
        act->set_to_null();
        return;
    }

    // target selection and validation.
    while( act->targets.size() < 2 ) {
        item_location item_loc = game_menus::inv::repair( *you, actor, main_tool );

        if( item_loc == item_location::nowhere ) {
            you->add_msg_if_player( m_info, _( "Never mind." ) );
            act->set_to_null();
            return;
        }
        if( actor->can_repair_target( *you, *item_loc, true, true ) ) {
            act->targets.emplace_back( item_loc );
            repeat = repeat_type::INIT;
        }
    }

    const item &fix = *act->targets[1];
    const bool can_refit = fix.has_flag( flag_VARSIZE ) && !fix.has_flag( flag_FIT );
    if( repeat == repeat_type::INIT ) {
        const int level = you->get_skill_level( actor->used_skill );
        repair_item_actor::repair_type action_type = actor->default_action( fix, level );
        if( action_type == repair_item_actor::RT_NOTHING ) {
            you->add_msg_if_player( _( "You won't learn anything more by doing that." ) );
        }

        const std::pair<float, float> chance = actor->repair_chance( *you, fix, action_type );
        if( chance.first <= 0.0f ) {
            action_type = repair_item_actor::RT_PRACTICE;
        }

        std::string title = string_format( _( "%s %s\n" ),
                                           repair_item_actor::action_description( action_type ),
                                           fix.tname() );
        ammotype current_ammo;
        std::string ammo_name;
        if( used_tool->has_flag( flag_USE_UPS ) || used_tool->has_link_data() ) {
            ammo_name = _( "battery" );
            current_ammo = ammo_battery;
        } else if( used_tool->has_flag( flag_USES_BIONIC_POWER ) ) {
            ammo_name = _( "bionic power" );

        } else {
            if( used_tool->ammo_current().is_null() ) {
                current_ammo = item_controller->find_template( used_tool->ammo_default() )->ammo->type;
            } else {
                current_ammo = item_controller->find_template( used_tool->ammo_current() )->ammo->type;
            }
            ammo_name = item::nname( used_tool->ammo_current() );
        }

        int ammo_remaining = used_tool->ammo_remaining_linked( here, you );

        std::set<itype_id> valid_entries = actor->get_valid_repair_materials( fix );
        const inventory &crafting_inv = you->crafting_inventory();
        std::function<bool( const item & )> filter;
        if( fix.is_filthy() ) {
            filter = []( const item & component ) {
                return component.allow_crafting_component();
            };
        } else {
            filter = is_crafting_component;
        }
        std::vector<std::string> material_list;
        for( const auto &component_id : valid_entries ) {
            if( item::count_by_charges( component_id ) ) {
                if( crafting_inv.has_charges( component_id, 1 ) ) {
                    material_list.push_back( string_format( _( "%s (%d)" ), item::nname( component_id ),
                                                            crafting_inv.charges_of( component_id ) ) );
                }
            } else if( crafting_inv.has_amount( component_id, 1, false, filter ) ) {
                material_list.push_back( string_format( _( "%s (%d)" ), item::nname( component_id ),
                                                        crafting_inv.amount_of( component_id, false ) ) );
            }
        }

        title += used_tool->is_tool() && used_tool->has_flag( flag_USES_NEARBY_AMMO )
                 ? string_format( _( "Charges: <color_light_blue>%s</color> %s (%s per use)\n" ),
                                  ammo_remaining,
                                  ammo_name,
                                  used_tool->ammo_required() )
                 : string_format( _( "Charges: <color_light_blue>%s/%s</color> %s (%s per use)\n" ),
                                  ammo_remaining, used_tool->ammo_capacity( current_ammo, true ),
                                  ammo_name,
                                  used_tool->ammo_required() );
        title += string_format( _( "Materials available: %s\n" ), string_join( material_list, ", " ) );
        title += string_format( _( "Skill used: <color_light_blue>%s (%s)</color>\n" ),
                                actor->used_skill.obj().name(), level );
        title += string_format( _( "Success chance: <color_light_blue>%.1f</color>%%\n" ),
                                100.0f * chance.first );
        title += string_format( _( "Damage chance: <color_light_blue>%.1f</color>%%" ),
                                100.0f * chance.second );

        if( act->values.empty() ) {
            act->values.resize( 1 );
        }
        do {
            repeat = repeat_menu( title, repeat, can_refit );

            if( repeat == repeat_type::CANCEL ) {
                act->set_to_null();
                return;
            }
            act->values[0] = static_cast<int>( repeat );
            // BACK selected, redo target selection next.
            if( repeat == repeat_type::INIT ) {
                you->activity.targets.pop_back();
                return;
            }
            if( repeat == repeat_type::FULL && fix.damage() <= fix.degradation() && !can_refit ) {
                const char *msg = fix.damage_level() > 0 ?
                                  _( "Your %s is repaired as much as possible, considering the degradation." ) :
                                  _( "Your %s is already fully repaired." );
                you->add_msg_if_player( m_info, msg, fix.tname() );
                repeat = repeat_type::INIT;
            }
        } while( repeat == repeat_type::INIT );
    }
    // Otherwise keep retrying
    act->moves_left = actor->move_cost;
}

void activity_handlers::heat_item_finish( player_activity *act, Character *you )
{
    act->set_to_null();
    if( act->targets.size() != 1 ) {
        debugmsg( "invalid arguments to ACT_HEATING" );
        return;
    }
    item_location &loc = act->targets[ 0 ];
    item *const heat = loc.get_item();
    if( heat == nullptr ) {
        return;
    }
    if( !heat->has_temperature() ) {
        debugmsg( "item %s is not heatable", heat->typeId().str() );
        return;
    }
    item &target = *heat;
    if( target.has_own_flag( flag_FROZEN ) ) {
        target.apply_freezerburn();
        if( target.has_flag( flag_EATEN_COLD ) ) {
            target.cold_up();
            you->add_msg_if_player( m_info,
                                    _( "You defrost the food, but don't heat it up, since you enjoy it cold." ) );
        } else {
            target.heat_up();
            you->add_msg_if_player( m_info, _( "You defrost and heat up the food." ) );
        }
    } else {
        target.heat_up();
        you->add_msg_if_player( m_info, _( "You heat up the food." ) );
    }
}

bool realtime::valid_mending( Character &who, const player_activity &job )
{
    if( job.id() != ACT_MEND_ITEM || job.targets.size() != 1 || job.str_values.size() != 3 ||
        job.str_values[1] != "realtime_mend" || who.in_sleep_state() || who.is_dead_state() ||
        who.fine_detail_vision_mod() > 4 || job.moves_total < 0 || job.moves_left > job.moves_total ) {
        return false;
    }
    const item_location &loc = job.targets.front();
    const fault_id fault( job.name );
    const fault_fix_id fix( job.str_values.front() );
    if( !loc || loc->typeId().str() != job.str_values[2] || !fault.is_valid() ||
        !fix.is_valid() || !fault->get_fixes().count( fix ) || !loc->has_fault( fault ) ||
        !realtime_transfer_reachable( loc, who ) ||
        ( !loc.held_by( who ) && loc.pos_abs() != job.placement ) ) {
        return false;
    }
    for( const auto &[skill, level] : fix->skills ) {
        if( who.get_greater_skill_or_knowledge_level( skill ) < level ) {
            return false;
        }
    }
    return true;
}

void activity_handlers::mend_item_finish( player_activity *act, Character *you )
{
    const bool live = you->is_avatar() && get_creature_tracker().continuous_projection();
    if( live && !realtime::valid_mending( *you, *act ) ) {
        act->set_to_null();
        you->add_msg_if_player( m_info, _( "You can't do that right now." ) );
        return;
    }
    act->set_to_null();
    if( act->targets.size() != 1 ) {
        debugmsg( "invalid arguments to ACT_MEND_ITEM" );
        return;
    }
    if( !act->targets[0] ) {
        debugmsg( "lost targets[0] item location for ACT_MEND_ITEM" );
        return;
    }
    item &target = *act->targets[0];
    const fault_id fault_id( act->name );
    if( target.faults.count( fault_id ) == 0 ) {
        debugmsg( "item %s does not have fault %s", target.tname(), fault_id.str() );
        return;
    }
    if( act->str_values.empty() ) {
        debugmsg( "missing fault_fix_id for ACT_MEND_ITEM." );
        return;
    }
    const fault_fix_id fix_id( act->str_values[0] );
    if( !fix_id.is_valid() ) {
        debugmsg( "invalid fault_fix_id '%s' for ACT_MEND_ITEM.", fix_id.str() );
        return;
    }
    const fault_fix &fix = *fix_id;
    const requirement_data &reqs = fix.get_requirements();
    if( live ) {
        std::vector<item> used;
        const bool paid = realtime::consume_work_requirements( *you->as_avatar(), reqs, used,
                          itype_id::NULL_ID(), &target );
        if( !act->targets.front() || act->targets.front().get_item() != &target ) {
            you->add_msg_if_player( m_info, _( "You can't do that right now." ) );
            return;
        }
        if( !paid ) {
            add_msg( m_info, _( "You are currently unable to mend the %s." ), target.tname() );
            return;
        }
    } else {
        const inventory &inv = you->crafting_inventory();
        if( !reqs.can_make_with_inventory( inv, is_crafting_component ) ) {
            add_msg( m_info, _( "You are currently unable to mend the %s." ), target.tname() );
            return;
        }
        for( const auto &e : reqs.get_components() ) {
            you->consume_items( e );
        }
        for( const auto &e : reqs.get_tools() ) {
            you->consume_tools( e );
        }
    }
    you->invalidate_crafting_inventory();

    for( const ::fault_id &id : fix.faults_removed ) {
        target.remove_fault( id );
    }
    for( const ::fault_id &id : fix.faults_added ) {
        target.set_fault( id, true, false );
    }
    for( const auto &[var_name, var_value] : fix.set_variables ) {
        target.set_var( var_name, var_value );
    }
    for( const auto &[var_name, var_value] : fix.adjust_variables_multiply ) {
        const double var_value_multiplier = var_value;
        const double var_oldvalue = target.get_var( var_name, 0.0 );
        target.set_var( var_name, std::round( var_oldvalue * var_value_multiplier ) );
    }

    const std::string start_durability = target.durability_indicator( true );

    if( fix.mod_damage ) {
        target.mod_damage( fix.mod_damage );
    }
    if( fix.mod_degradation ) {
        target.set_degradation( target.degradation() + fix.mod_degradation );
    }

    for( const auto &[skill_id, level] : fix.skills ) {
        you->practice( skill_id, 10, static_cast<int>( level * 1.25 ) );
    }

    for( const auto &[proficiency_id, mult] : fix.time_save_profs ) {
        you->practice_proficiency( proficiency_id, fix.time );
    }

    add_msg( m_good, fix.success_msg.translated(), target.tname( 1, false ),
             start_durability, target.durability_indicator( true ) );
}

void activity_handlers::toolmod_add_finish( player_activity *act, Character *you )
{
    if( you->is_avatar() && get_creature_tracker().continuous_projection() ) {
        const bool ready = act->moves_left <= 0 && realtime::valid_toolmod( *you, *act );
        act->set_to_null();
        if( !ready ) {
            return;
        }
        item &tool = *act->targets[0];
        item &mod = *act->targets[1];
        if( !you->has_trait( trait_DEBUG_HS ) && !you->can_use( mod, tool ) ) {
            return;
        }
        const auto result = tool.put_in( mod, pocket_type::MOD );
        if( !result.success() ) {
            you->add_msg_if_player( m_info, "%s", result.str() );
            return;
        }
        you->add_msg_if_player( m_good, _( "You successfully attached the %1$s to your %2$s." ),
                                mod.tname(), tool.tname() );
        act->targets[1].remove_item();
        return;
    }
    act->set_to_null();
    if( act->targets.size() != 2 || !act->targets[0] || !act->targets[1] ) {
        debugmsg( "Incompatible arguments to ACT_TOOLMOD_ADD" );
        return;
    }
    item &tool = *act->targets[0];
    item &mod = *act->targets[1];
    you->add_msg_if_player( m_good, _( "You successfully attached the %1$s to your %2$s." ),
                            mod.tname(), tool.tname() );
    tool.put_in( mod, pocket_type::MOD );
    tool.on_contents_changed();
    act->targets[1].remove_item();
}

// This activity opens the menu (it's not meant to queue consumption of items)
void activity_handlers::eat_menu_do_turn( player_activity *, Character *you )
{
    if( !you->is_avatar() ) {
        debugmsg( "Character %s somehow opened the eat menu!  Cancelling their activity to prevent infinite loop",
                  you->name );
        you->cancel_activity();
        return;
    }

    avatar &player_character = get_avatar();
    avatar_action::eat_or_use( player_character, game_menus::inv::consume() );
}

void activity_handlers::consume_food_menu_do_turn( player_activity *, Character * )
{
    avatar &player_character = get_avatar();
    item_location loc = game_menus::inv::consume_food();
    avatar_action::eat( player_character, loc );
}

void activity_handlers::consume_drink_menu_do_turn( player_activity *, Character * )
{
    avatar &player_character = get_avatar();
    item_location loc = game_menus::inv::consume_drink();
    avatar_action::eat( player_character, loc );
}

void activity_handlers::consume_meds_menu_do_turn( player_activity *, Character * )
{
    avatar &player_character = get_avatar();
    avatar_action::eat_or_use( player_character, game_menus::inv::consume_meds() );
}

void activity_handlers::move_loot_do_turn( player_activity *act, Character *you )
{
    activity_on_turn_move_loot( *act, *you );
}

void activity_handlers::travel_do_turn( player_activity *act, Character *you )
{
    if( !you->omt_path.empty() ) {
        you->omt_path.pop_back();
        if( you->omt_path.empty() ) {
            you->add_msg_if_player( m_info, _( "You have reached your destination." ) );
            act->set_to_null();
            ui::omap::force_quit();
            return;
        }
        const tripoint_abs_omt next_omt = you->omt_path.back();
        tripoint_abs_ms waypoint;
        if( you->omt_path.size() == 1 ) {
            // if next omt is the final one, target its midpoint
            waypoint = midpoint( project_bounds<coords::ms>( next_omt ) );
        } else {
            // otherwise target the middle of the edge nearest to our current location
            const tripoint_abs_ms cur_omt_mid = midpoint( project_bounds<coords::ms>
                                                ( you->pos_abs_omt() ) );
            waypoint = clamp( cur_omt_mid, project_bounds<coords::ms>( next_omt ) );
        }
        map &here = get_map();
        tripoint_bub_ms centre_sub = here.get_bub( waypoint );
        const std::vector<tripoint_bub_ms> route_to =
            here.route( *you, pathfinding_target::radius( centre_sub, 2 ) );
        if( !route_to.empty() ) {
            const activity_id act_travel = ACT_TRAVELLING;
            you->set_destination( route_to, player_activity( act_travel ) );
        } else {
            you->add_msg_if_player( m_warning, _( "You cannot reach that destination." ) );
            ui::omap::force_quit();
        }
    } else {
        you->add_msg_if_player( m_info, _( "You have reached your destination." ) );
        ui::omap::force_quit();
    }
    act->set_to_null();
}

void activity_handlers::armor_layers_do_turn( player_activity *, Character *you )
{
    if( !you->is_avatar() || !get_creature_tracker().continuous_projection() ) {
        you->cancel_activity();
    }
    you->worn.sort_armor( *you );
}

void activity_handlers::atm_do_turn( player_activity *, Character *you )
{
    iexamine::atm( *you, you->pos_bub() );
}

// fish-with-rod fish catching function.
static void rod_fish( Character *you, const std::vector<monster *> &fishables )
{
    map &here = get_map();
    constexpr auto caught_corpse = []( Character * you, map & here, const mtype & corpse_type ) {
        item corpse = item::make_corpse( corpse_type.id,
                                         calendar::turn + rng( 0_turns,
                                                 3_hours ) );
        corpse.set_var( "activity_var", you->name );
        item_location loc = here.add_item_or_charges_ret_loc( you->pos_bub(), corpse );
        you->add_msg_if_player( m_good, _( "You caught a %s." ), corpse_type.nname() );
        if( loc ) {
            you->may_activity_occupancy_after_end_items_loc.push_back( loc );
        }
    };
    //if the vector is empty (no fish around) the player is still given a small chance to get a (let us say it was hidden) fish
    if( fishables.empty() ) {
        const std::vector<mtype_id> fish_group = MonsterGroupManager::GetMonstersFromGroup(
                    GROUP_FISH, true );
        const mtype_id fish_mon = random_entry_ref( fish_group );
        caught_corpse( you, here, fish_mon.obj() );
    } else {
        monster *chosen_fish = random_entry( fishables );
        chosen_fish->fish_population -= 1;
        if( chosen_fish->fish_population <= 0 ) {
            g->catch_a_monster( chosen_fish, you->pos_bub(), you, 50_hours );
        } else {
            if( chosen_fish->type != nullptr ) {
                caught_corpse( you, here, *( chosen_fish->type ) );
            }
        }
    }
}

void activity_handlers::fish_do_turn( player_activity *act, Character *you )
{
    item &it = *act->targets.front();
    float fish_chance = 1.0f;
    float survival_skill = you->get_skill_level( skill_survival );
    switch( it.get_quality( qual_FISHING_ROD ) ) {
        case 1:
            survival_skill += dice( 1, 6 );
            break;
        case 2:
            // Much better chances with a good fishing implement.
            survival_skill += dice( 4, 9 );
            survival_skill *= 2;
            break;
        default:
            debugmsg( "ERROR: Invalid FISHING_ROD tool quality on %s", item::nname( it.typeId() ) );
            break;
    }
    std::vector<monster *> fishables = g->get_fishable_monsters( act->coord_set );
    // Fish are always there, even if it doesn't seem like they are visible!
    if( fishables.empty() ) {
        fish_chance += survival_skill / 2;
    } else {
        // if they are visible however, it implies a larger population
        for( monster *elem : fishables ) {
            fish_chance += elem->fish_population;
        }
        fish_chance += survival_skill;
    }
    // no matter the population of fish, your skill and tool limits the ease of catching.
    fish_chance = std::min( survival_skill * 10, fish_chance );
    if( x_in_y( fish_chance, 600000 ) ) {
        you->add_msg_if_player( m_good, _( "You feel a tug on your line!" ) );
        rod_fish( you, fishables );
    }
    // The realtime scheduler calls this once per native work second. A calendar
    // boundary can be skipped or visited repeatedly while processing a batch.
    const bool live = get_creature_tracker().continuous_projection() && !act->values.empty() &&
                      act->get_str_value( 0 ) == "realtime_tool";
    if( live ? ++act->values[0] >= to_seconds<int>( 1_hours ) : calendar::once_every( 60_minutes ) ) {
        if( live ) {
            act->values[0] = 0;
        }
        you->practice( skill_survival, rng( 1, 3 ) );
    }

}

void activity_handlers::fish_finish( player_activity *act, Character *you )
{
    act->set_to_null();
    you->add_msg_if_player( m_info, _( "You finish fishing" ) );
    if( !you->backlog.empty() && you->backlog.front().id() == ACT_MULTIPLE_FISH ) {
        if( you->is_avatar() && get_creature_tracker().continuous_projection() ) {
            // Fetched rods are normal inventory, not NPC work items. Leave
            // unrelated pending tasks and their marked items alone.
            you->backlog.pop_front();
            return;
        }
        you->backlog.clear();
        you->assign_activity( ACT_TIDY_UP );
    }
}

void activity_handlers::repair_item_do_turn( player_activity *act, Character *you )
{
    // Moves are decremented based on a combination of speed and good vision (not in the dark, farsighted, etc)
    const float exertion_mult = you->exertion_adjusted_move_multiplier( act->exertion_level() );
    const int effective_moves = you->get_moves() / ( you->fine_detail_vision_mod() * exertion_mult );
    if( effective_moves <= act->moves_left ) {
        act->moves_left -= effective_moves;
        you->set_moves( 0 );
    } else {
        you->mod_moves( -act->moves_left * you->fine_detail_vision_mod() );
        act->moves_left = 0;
    }
}

void activity_handlers::dismember_do_turn( player_activity * /*act*/, Character *you )
{
    you->burn_energy_arms( -20 );
}

void activity_handlers::wait_finish( player_activity *act, Character *you )
{
    you->add_msg_if_player( _( "You finish waiting." ) );
    act->set_to_null();
}

void activity_handlers::wait_weather_finish( player_activity *act, Character *you )
{
    you->add_msg_if_player( _( "You finish waiting." ) );
    act->set_to_null();
}

void activity_handlers::find_mount_do_turn( player_activity *act, Character *you )
{
    //npc only activity
    if( you->is_avatar() ) {
        act->set_to_null();
        return;
    }
    npc &guy = dynamic_cast<npc &>( *you );
    auto strong_monster = guy.chosen_mount.lock();
    monster *mon = strong_monster.get();
    if( !mon ) {
        act->set_to_null();
        guy.revert_after_activity();
        return;
    }
    if( rl_dist( guy.pos_bub(), mon->pos_bub() ) <= 1 ) {
        if( mon->has_effect( effect_controlled ) ) {
            mon->remove_effect( effect_controlled );
        }
        if( you->can_mount( *mon ) ) {
            act->set_to_null();
            guy.revert_after_activity();
            guy.chosen_mount = weak_ptr_fast<monster>();
            you->mount_creature( *mon );
        } else {
            act->set_to_null();
            guy.revert_after_activity();
            return;
        }
    } else {
        const std::vector<tripoint_bub_ms> route =
            route_adjacent( *you, guy.chosen_mount.lock()->pos_bub() );
        if( route.empty() ) {
            act->set_to_null();
            guy.revert_after_activity();
            mon->remove_effect( effect_controlled );
            return;
        } else {
            you->activity = player_activity();
            mon->add_effect( effect_controlled, 40_turns );
            you->set_destination( route, player_activity( ACT_FIND_MOUNT ) );
        }
    }
}

void activity_handlers::wait_npc_finish( player_activity *act, Character *you )
{
    you->add_msg_if_player( _( "%s finishes with you…" ), act->str_values[0] );
    act->set_to_null();
}

void activity_handlers::socialize_finish( player_activity *act, Character *you )
{
    you->add_msg_if_player( _( "%s finishes chatting with you." ), act->str_values[0] );
    act->set_to_null();
}

void activity_handlers::operation_do_turn( player_activity *act, Character *you )
{
    const map &here = get_map();

    /**
    - values[0]: Difficulty
    - values[1]: success
    - values[2]: bionic UID when uninstalling
    - values[3]: pl_skill
    - str_values[0]: install/uninstall
    - str_values[1]: bionic_id when installing
    - str_values[2]: installer_name
    - str_values[3]: bool autodoc
    */
    enum operation_values_ids {
        operation_type = 0,
        cbm_id = 1,
        installer_name = 2,
        is_autodoc = 3
    };
    const bionic_id bid( act->str_values[cbm_id] );
    const bool autodoc = act->str_values[is_autodoc] == "true";
    const bool live = get_creature_tracker().continuous_projection();
    Character &player_character = get_player_character();
    const bool u_see = player_character.sees( here, you->pos_bub( here ) ) &&
                       ( !player_character.has_effect( effect_narcosis ) ||
                         player_character.has_bionic( bio_painkiller ) ||
                         player_character.has_flag( json_flag_PAIN_IMMUNE ) );

    const int difficulty = act->values.front();

    const std::vector<bodypart_id> bps = get_occupied_bodyparts( bid );

    const time_duration half_op_duration = difficulty * 10_minutes;
    const time_duration message_freq = difficulty * 2_minutes;
    time_duration time_left = time_duration::from_moves( act->moves_left );

    if( autodoc && here.inbounds( you->pos_bub( here ) ) ) {
        const std::list<tripoint_bub_ms> autodocs = here.find_furnitures_with_flag_in_radius(
                    you->pos_bub(), 1,
                    ter_furn_flag::TFLAG_AUTODOC );

        // Older activities only identified a nearby machine. New realtime
        // operations also bind the selected couch and the individual Autodoc.
        const bool lost_site = live && !act->coords.empty() &&
                               ( act->coords.size() != 2 || act->coords.front() != you->pos_abs() ||
                                 std::find( autodocs.begin(), autodocs.end(),
                                            here.get_bub( act->coords.back() ) ) == autodocs.end() );
        if( !here.has_flag_furn( ter_furn_flag::TFLAG_AUTODOC_COUCH, you->pos_bub() ) ||
            autodocs.empty() || lost_site ) {
            you->remove_effect( effect_under_operation );
            act->set_to_null();

            if( u_see ) {
                add_msg( m_bad, _( "The Autodoc suffers a catastrophic failure." ) );

                you->add_msg_player_or_npc( m_bad,
                                            _( "The Autodoc's failure damages you greatly." ),
                                            _( "The Autodoc's failure damages <npcname> greatly." ) );
            }
            if( !bps.empty() ) {
                for( const bodypart_id &bp : bps ) {
                    you->add_effect( effect_bleed,  1_minutes * difficulty, bp, true, 1 );
                    you->apply_damage( nullptr, bp, 20 * difficulty );

                    if( u_see ) {
                        you->add_msg_player_or_npc( m_bad, _( "Your %s is ripped open." ),
                                                    _( "<npcname>'s %s is ripped open." ), body_part_name_accusative( bp ) );
                    }

                    if( bp == bodypart_id( "eyes" ) ) {
                        you->add_effect( effect_blind, 1_hours );
                    }
                }
            } else {
                you->add_effect( effect_bleed,  1_minutes * difficulty, bodypart_str_id::NULL_ID(), true, 1 );
                you->apply_damage( nullptr, bodypart_id( "torso" ), 20 * difficulty );
            }
            // Do not also apply the midpoint result when the machine failed.
            if( live ) {
                return;
            }
        }
    }

    if( time_left > half_op_duration ) {
        if( !bps.empty() ) {
            for( const bodypart_id &bp : bps ) {
                if( calendar::once_every( message_freq ) && u_see && autodoc ) {
                    you->add_msg_player_or_npc( m_info,
                                                _( "The Autodoc is meticulously cutting your %s open." ),
                                                _( "The Autodoc is meticulously cutting <npcname>'s %s open." ),
                                                body_part_name_accusative( bp ) );
                }
            }
        } else {
            if( calendar::once_every( message_freq ) && u_see ) {
                you->add_msg_player_or_npc( m_info,
                                            _( "The Autodoc is meticulously cutting you open." ),
                                            _( "The Autodoc is meticulously cutting <npcname> open." ) );
            }
        }
    } else if( time_left == half_op_duration ) {
        if( act->str_values[operation_type] == "uninstall" ) {
            if( u_see && autodoc ) {
                add_msg( m_info, _( "The Autodoc attempts to carefully extract the bionic." ) );
            }

            if( std::optional<bionic *> bio = you->find_bionic_by_uid( act->values[2] ) ) {
                you->perform_uninstall( **bio, act->values[0], act->values[1], act->values[3] );
            } else {
                debugmsg( _( "Tried to uninstall bionic with UID %s, but you don't have this bionic installed." ),
                          act->values[2] );
                you->remove_effect( effect_under_operation );
                act->set_to_null();
            }
        } else {
            if( u_see && autodoc ) {
                add_msg( m_info, _( "The Autodoc attempts to carefully insert the bionic." ) );
            }

            if( bid.is_valid() ) {
                const bionic_id upbid = bid->upgraded_bionic;
                // The realtime scheduler verified the original UID before this step.
                bionic_uid upbio_uid = live ? act->values[2] : 0;
                if( !live ) {
                    if( std::optional<bionic *> bio = you->find_bionic_by_type( upbid ) ) {
                        upbio_uid = ( *bio )->get_uid();
                    }
                }

                you->perform_install( bid, upbio_uid, act->values[0], act->values[1], act->values[3],
                                      act->str_values[installer_name], bid->canceled_mutations, you->pos_bub() );
            } else {
                debugmsg( _( "%s is no a valid bionic_id" ), bid.c_str() );
                you->remove_effect( effect_under_operation );
                act->set_to_null();
            }
        }
    } else if( act->values[1] > 0 ) {
        if( !bps.empty() ) {
            for( const bodypart_id &bp : bps ) {
                if( calendar::once_every( message_freq ) && u_see && autodoc ) {
                    you->add_msg_player_or_npc( m_info,
                                                _( "The Autodoc is stitching your %s back up." ),
                                                _( "The Autodoc is stitching <npcname>'s %s back up." ),
                                                body_part_name_accusative( bp ) );
                }
            }
        } else {
            if( calendar::once_every( message_freq ) && u_see && autodoc ) {
                you->add_msg_player_or_npc( m_info,
                                            _( "The Autodoc is stitching you back up." ),
                                            _( "The Autodoc is stitching <npcname> back up." ) );
            }
        }
    } else {
        if( calendar::once_every( message_freq ) && u_see && autodoc ) {
            you->add_msg_player_or_npc( m_bad,
                                        _( "The Autodoc is moving erratically through the rest of its program, not actually stitching your wounds." ),
                                        _( "The Autodoc is moving erratically through the rest of its program, not actually stitching <npcname>'s wounds." ) );
        }
    }

    // The realtime calendar settles both effects once for the whole tick,
    // even when the tick is split at the midpoint.
    if( live ) {
        return;
    }
    // Makes sure NPC is still under anesthesia
    if( you->has_effect( effect_narcosis ) ) {
        const time_duration remaining_time = you->get_effect_dur( effect_narcosis );
        if( remaining_time < time_left ) {
            const time_duration top_off_time = time_left - remaining_time;
            you->add_effect( effect_narcosis, top_off_time );
            you->add_effect( effect_sleep, top_off_time );
        }
    } else {
        you->add_effect( effect_narcosis, time_left );
        you->add_effect( effect_sleep, time_left );
    }
}

void activity_handlers::operation_finish( player_activity *act, Character *you )
{
    map &here = get_map();
    if( act->str_values[3] == "true" ) {
        const auto autodocs = here.find_furnitures_with_flag_in_radius(
                                  you->pos_bub(), 1, ter_furn_flag::TFLAG_AUTODOC );
        auto source = autodocs.begin();
        if( get_creature_tracker().continuous_projection() && act->coords.size() == 2 ) {
            source = std::find( autodocs.begin(), autodocs.end(), here.get_bub( act->coords.back() ) );
        }
        // Completion events may have removed the device since the last check.
        if( source != autodocs.end() ) {
            if( act->values[1] > 0 ) {
                add_msg( m_good,
                         _( "The Autodoc returns to its resting position after successfully performing the operation." ) );
                sounds::sound( *source, 10, sounds::sound_t::music,
                               _( "a short upbeat jingle: \"Operation successful\"" ), true,
                               "Autodoc", "success" );
            } else {
                add_msg( m_bad,
                         _( "The Autodoc jerks back to its resting position after failing the operation." ) );
                sounds::sound( *source, 10, sounds::sound_t::music,
                               _( "a sad beeping noise: \"Operation failed\"" ), true,
                               "Autodoc", "failure" );
            }
        }
    } else {
        if( act->values[1] > 0 ) {
            add_msg( m_good,
                     _( "The operation is a success." ) );
        } else {
            add_msg( m_bad,
                     _( "The operation is a failure." ) );
        }
    }
    you->remove_effect( effect_under_operation );
    act->set_to_null();
}

void activity_handlers::plant_seed_finish( player_activity *act, Character *you )
{
    map &here = get_map();
    tripoint_bub_ms examp = here.get_bub( act->placement );
    const itype_id seed_id( act->str_values[0] );
    std::list<item> used_seed;
    if( item::count_by_charges( seed_id ) ) {
        used_seed = you->use_charges( seed_id, 1 );
    } else {
        used_seed = you->use_amount( seed_id, 1 );
    }
    if( !used_seed.empty() ) {
        used_seed.front().set_age( 0_turns );
        if( used_seed.front().has_var( "activity_var" ) ) {
            used_seed.front().erase_var( "activity_var" );
        }
        used_seed.front().set_flag( json_flag_HIDDEN_ITEM );
        here.add_item_or_charges( examp, used_seed.front() );
        if( here.has_flag_furn( seed_id->seed->required_terrain_flag, examp ) ) {
            here.furn_set( examp, furn_str_id( here.furn( examp )->plant->transform ) );
        } else if( seed_id->seed->required_terrain_flag == ter_furn_flag::TFLAG_PLANTABLE ) {
            here.set( examp, ter_t_dirt, furn_f_plant_seed );
        } else {
            here.furn_set( examp, furn_f_plant_seed );
        }
        you->add_msg_player_or_npc( _( "You plant some %s." ), _( "<npcname> plants some %s." ),
                                    item::nname( seed_id ) );
    }
    // Go back to what we were doing before
    // could be player zone activity, or could be NPC multi-farming
    act->set_to_null();
    resume_for_multi_activities( *you );
}

void activity_handlers::build_do_turn( player_activity *act, Character *you )
{
    map &here = get_map();
    const auto site = here.get_bub( act->placement );
    const bool live = you->is_avatar() && get_creature_tracker().continuous_projection();
    partial_con *pc = here.inbounds( site ) ? here.partial_con_at( site ) : nullptr;
    if( live && !realtime_build_valid( *you, *act ) ) {
        add_msg( m_info, _( "You can't build that!" ) );
        you->cancel_activity();
        return;
    }
    if( live && you->get_moves() <= 0 ) {
        // Refueling a nearby fire may have spent this interval's entire budget.
        return;
    }
    // Maybe the player and the NPC are working on the same construction at the same time
    if( !pc ) {
        if( you->is_npc() ) {
            // if player completes the work while NPC still in activity loop
            you->activity = player_activity();
            you->set_moves( 0 );
        } else {
            you->cancel_activity();
        }
        add_msg( m_info, _( "%s did not find an unfinished construction at the activity spot." ),
                 you->disp_name() );
        return;
    }
    you->set_activity_level( pc->id->activity_level );
    // if you ( or NPC ) are finishing someone else's started construction...
    const construction &built = pc->id.obj();
    if( !you->has_trait( trait_DEBUG_HS ) && !you->meets_skill_requirements( built ) ) {
        add_msg( m_info, _( "%s can't work on this construction anymore." ), you->disp_name() );
        you->cancel_activity();
        if( you->is_npc() ) {
            you->activity = player_activity();
            you->set_moves( 0 );
        }
        return;
    }
    // item_counter represents the percent progress relative to the base batch time
    // stored precise to 5 decimal places ( e.g. 67.32 percent would be stored as 6732000 )
    const int old_counter = pc->counter;

    // Base moves for construction with no speed modifier or assistants
    // Clamp to >= 100 to prevent division by 0 or int overflow on characters with high speed;
    const double base_total_moves = std::max( 100, built.time );
    // Current expected total moves, includes construction speed modifiers and assistants
    const double cur_total_moves = [&] {
        const scoped_crafter worker( live ? *you : get_player_character() );
        return std::max( 100, built.adjusted_time() );
    }();
    // Delta progress in moves adjusted for current crafting speed
    const double delta_progress = you->get_moves() * base_total_moves / cur_total_moves;
    // Current progress in moves
    const double current_progress = old_counter * base_total_moves / 10000000.0 +
                                    delta_progress;
    you->set_moves( 0 );
    pc->id->do_turn_special( site, *you );
    if( live && ( act->id() != ACT_BUILD || here.partial_con_at( site ) != pc ) ) {
        return;
    }
    // Current progress as a percent of base_total_moves to 2 decimal places
    pc->counter = std::round( current_progress / base_total_moves * 10000000.0 );
    pc->counter = std::min( pc->counter, 10000000 );
    // If construction_progress has reached 100% or more
    if( pc->counter >= 10000000 ) {
        // Activity is canceled in complete_construction()
        complete_construction( you->as_character() );
    }
}

void activity_handlers::tidy_up_do_turn( player_activity *act, Character *you )
{
    generic_multi_activity_handler( *act, *you );
}

void activity_handlers::multiple_fish_do_turn( player_activity *act, Character *you )
{
    generic_multi_activity_handler( *act, *you );
}

void activity_handlers::multiple_construction_do_turn( player_activity *act, Character *you )
{
    generic_multi_activity_handler( *act, *you );
}

void activity_handlers::multiple_mine_do_turn( player_activity *act, Character *you )
{
    generic_multi_activity_handler( *act, *you );
}

void activity_handlers::multiple_mop_do_turn( player_activity *act, Character *you )
{
    generic_multi_activity_handler( *act, *you );
}

void activity_handlers::multiple_chop_planks_do_turn( player_activity *act, Character *you )
{
    generic_multi_activity_handler( *act, *you );
}

void activity_handlers::multiple_butcher_do_turn( player_activity *act, Character *you )
{
    generic_multi_activity_handler( *act, *you );
}

void activity_handlers::multiple_craft_do_turn( player_activity *act, Character *you )
{
    generic_multi_activity_handler( *act, *you );
}

void activity_handlers::multiple_dis_do_turn( player_activity *act, Character *you )
{
    generic_multi_activity_handler( *act, *you );
}

void activity_handlers::multiple_read_do_turn( player_activity *act, Character *you )
{
    generic_multi_activity_handler( *act, *you );
}

void activity_handlers::vehicle_deconstruction_do_turn( player_activity *act, Character *you )
{
    generic_multi_activity_handler( *act, *you );
}

void activity_handlers::vehicle_repair_do_turn( player_activity *act, Character *you )
{
    generic_multi_activity_handler( *act, *you );
}

void activity_handlers::chop_trees_do_turn( player_activity *act, Character *you )
{
    generic_multi_activity_handler( *act, *you );
}

void activity_handlers::multiple_farm_do_turn( player_activity *act, Character *you )
{
    generic_multi_activity_handler( *act, *you );
}

void activity_handlers::fetch_do_turn( player_activity *act, Character *you )
{
    generic_multi_activity_handler( *act, *you );
}

void activity_handlers::vibe_finish( player_activity *act, Character *you )
{
    you->add_msg_if_player( m_good, _( "You feel much better." ) );
    you->add_morale( morale_feeling_good, 10, 40 );
    act->set_to_null();
}

void activity_handlers::atm_finish( player_activity *act, Character * )
{
    // ATM sets index to 0 to indicate it's finished.
    if( !act->index ) {
        act->set_to_null();
    }
}

void activity_handlers::eat_menu_finish( player_activity *, Character * )
{
    // Only exists to keep the eat activity alive between turns
}

void activity_handlers::jackhammer_do_turn( player_activity *act, Character * )
{
    map &here = get_map();
    sfx::play_activity_sound( "tool", "jackhammer",
                              sfx::get_heard_volume( here.get_bub( act->placement ) ) );
    if( realtime::tool_sound_due( *act, 1_minutes ) ) {
        sounds::sound( here.get_bub( act->placement ), 15, sounds::sound_t::destructive_activity,
                       //~ Sound of a jackhammer at work!
                       _( "TATATATATATATAT!" ) );
    }
}

void activity_handlers::jackhammer_finish( player_activity *act, Character *you )
{
    map &here = get_map();
    const tripoint_bub_ms &pos = here.get_bub( act->placement );

    here.destroy( pos, true );

    you->add_msg_player_or_npc( m_good,
                                _( "You finish drilling." ),
                                _( "<npcname> finishes drilling." ) );
    act->set_to_null();
    if( !act->targets.empty() ) {
        item &it = *act->targets.front();
        it.ammo_consume( it.ammo_required(), tripoint_bub_ms::zero, you );
    } else {
        debugmsg( "jackhammer activity targets empty" );
    }
    if( resume_for_multi_activities( *you ) ) {
        for( item &elem : here.i_at( pos ) ) {
            elem.set_var( "activity_var", you->name );
            you->may_activity_occupancy_after_end_items_loc.emplace_back( map_cursor{here.get_abs( pos )},
                    &elem );
        }
    }
}

template<typename fn>
static void cleanup_tiles( std::unordered_set<tripoint_abs_ms> &tiles, fn &cleanup )
{
    auto it = tiles.begin();
    map &here = get_map();
    while( it != tiles.end() ) {
        auto current = it++;

        const tripoint_bub_ms &tile_loc = here.get_bub( *current );

        if( cleanup( tile_loc ) ) {
            tiles.erase( current );
        }
    }
}

static void perform_zone_activity_turn(
    Character *you, const zone_type_id &ztype,
    const std::function<bool( const tripoint_bub_ms & )> &tile_filter,
    const std::function<void ( Character &you, const tripoint_bub_ms & )> &tile_action,
    const std::string &finished_msg )
{
    const zone_manager &mgr = zone_manager::get_manager();
    map &here = get_map();
    const tripoint_abs_ms abspos = you->pos_abs();
    std::unordered_set<tripoint_abs_ms> unsorted_tiles = mgr.get_near( ztype, abspos );

    cleanup_tiles( unsorted_tiles, tile_filter );

    // sort remaining tiles by distance
    const std::vector<tripoint_abs_ms> &tiles =
        get_sorted_tiles_by_distance( abspos, unsorted_tiles );

    for( const tripoint_abs_ms &tile : tiles ) {
        const tripoint_bub_ms &tile_loc = here.get_bub( tile );

        std::vector<tripoint_bub_ms> route =
            here.route( *you, pathfinding_target::point( tile_loc ) );
        if( route.size() > 1 ) {
            route.pop_back();

            you->set_destination( route, you->activity );
            you->activity.set_to_null();
            return;
        } else {
            // we are at destination already
            /* Perform action */
            tile_action( *you, tile_loc );
            if( you->get_moves() <= 0 ) {
                return;
            }
        }
    }
    add_msg( m_info, finished_msg );
    you->activity.set_to_null();
}

void activity_handlers::fertilize_plot_do_turn( player_activity *act, Character *you )
{
    itype_id fertilizer;

    auto have_fertilizer = [&]() {
        return !fertilizer.is_empty() && you->has_amount( fertilizer, 1 );
    };

    auto check_fertilizer = [&]( bool ask_user = true ) -> void {
        if( act->str_values.empty() )
        {
            act->str_values.emplace_back( "" );
        }
        fertilizer = itype_id( act->str_values[0] );

        /* If unspecified, or if we're out of what we used before, ask */
        if( ask_user && !have_fertilizer() )
        {
            fertilizer = iexamine::choose_fertilizer( *you, "plant",
                    false /* Don't confirm action with player */ );
            act->str_values[0] = fertilizer.str();
        }
    };


    const auto reject_tile = [&]( const tripoint_bub_ms & tile ) {
        check_fertilizer();
        ret_val<void> can_fert = iexamine::can_fertilize( *you, tile, fertilizer );
        return !can_fert.success();
    };

    const auto fertilize = [&]( Character & you, const tripoint_bub_ms & tile ) {
        check_fertilizer();
        if( have_fertilizer() ) {
            iexamine::fertilize_plant( you, tile, fertilizer );
            if( !have_fertilizer() ) {
                add_msg( m_info, _( "You have run out of %s." ), item::nname( fertilizer ) );
            }
        }
    };

    check_fertilizer();
    if( !have_fertilizer() ) {
        act->set_to_null();
        return;
    }

    perform_zone_activity_turn( you,
                                zone_type_FARM_PLOT,
                                reject_tile,
                                fertilize,
                                _( "You fertilized every plot you could." ) );
}

static bool lost_realtime_robot( player_activity &act, Character &who )
{
    if( !who.is_avatar() || !get_creature_tracker().continuous_projection() ||
        realtime::valid_robot_control( act, who, get_creature_tracker() ) ) {
        return false;
    }
    act.set_to_null();
    who.add_msg_if_player( _( "Target lost.  IFF override failed." ) );
    return true;
}

void activity_handlers::robot_control_do_turn( player_activity *act, Character *you )
{
    if( lost_realtime_robot( *act, *you ) ) {
        return;
    }
    if( act->monsters.empty() ) {
        debugmsg( "No monster assigned in ACT_ROBOT_CONTROL" );
        act->set_to_null();
        return;
    }
    const shared_ptr_fast<monster> z = act->monsters[0].lock();

    if( !z || !iuse::robotcontrol_can_target( you, *z ) ) {
        you->add_msg_if_player( _( "Target lost.  IFF override failed." ) );
        act->set_to_null();
        return;
    }

    // TODO: Add some kind of chance of getting the target's attention
}

void activity_handlers::robot_control_finish( player_activity *act, Character *you )
{
    if( lost_realtime_robot( *act, *you ) ) {
        return;
    }
    act->set_to_null();

    if( act->monsters.empty() ) {
        debugmsg( "No monster assigned in ACT_ROBOT_CONTROL" );
        return;
    }

    shared_ptr_fast<monster> z = act->monsters[0].lock();
    act->monsters.clear();

    if( !z || !iuse::robotcontrol_can_target( you, *z ) ) {
        you->add_msg_if_player( _( "Target lost.  IFF override failed." ) );
        return;
    }

    you->add_msg_if_player( _( "You unleash your override attack on the %s." ), z->name() );

    /** @EFFECT_INT increases chance of successful robot reprogramming, vs difficulty */
    /** @EFFECT_COMPUTER increases chance of successful robot reprogramming, vs difficulty */
    const float computer_skill = you->get_skill_level( skill_computer );
    const float randomized_skill = rng( 2, you->int_cur ) + computer_skill;
    float success = computer_skill - 3 * z->type->difficulty / randomized_skill;
    if( z->has_flag( mon_flag_RIDEABLE_MECH ) ) {
        success = randomized_skill - rng( 1, 11 );
    }
    // rideable mechs are not hostile, they have no AI, they do not resist control as much.
    if( success >= 0 ) {
        you->add_msg_if_player( _( "You successfully override the %s's IFF protocols!" ),
                                z->name() );
        z->friendly = -1;
        if( z->has_flag( mon_flag_RIDEABLE_MECH ) ) {
            z->add_effect( effect_pet, 1_turns, true );
        }
    } else if( success >= -2 ) {
        //A near success
        you->add_msg_if_player( _( "The %s short circuits as you attempt to reprogram it!" ), z->name() );
        //damage it a little
        z->apply_damage( you, bodypart_id( "torso" ), rng( 1, 10 ) );
        if( z->is_dead() ) {
            you->practice( skill_computer, 10 );
            // Do not do the other effects if the robot died
            return;
        }
        if( one_in( 3 ) ) {
            you->add_msg_if_player( _( "…and turns friendly!" ) );
            //did the robot became friendly permanently?
            if( one_in( 3 ) ) {
                //it did
                z->friendly = -1;
            } else {
                // it didn't
                z->friendly = rng( 5, 40 );
            }
        }
    } else {
        you->add_msg_if_player( _( "…but the robot refuses to acknowledge you as an ally!" ) );
    }
    you->practice( skill_computer, 10 );
}

void activity_handlers::pull_creature_finish( player_activity *act, Character *you )
{
    if( you->is_avatar() ) {
        you->as_avatar()->longpull( act->name );
    } else {
        you->longpull( act->name, get_map().get_bub( act->placement ) );
    }
    act->set_to_null();
}

static void reveal_tree_communion( player_activity *act, Character *you )
{
    // Breadth-first search forest tiles until one reveals new overmap tiles.
    std::queue<tripoint_abs_omt> q;
    std::unordered_set<tripoint_abs_omt> seen;
    tripoint_abs_omt loc = you->pos_abs_omt();
    q.push( loc );
    seen.insert( loc );
    const std::function<bool( const oter_id & )> filter = []( const oter_id & ter ) {
        // FIXME: this is terrible and should be a property instead of a name check...
        return ter.obj().is_wooded() || ter.obj().get_name( om_vision_level::full ) == _( "field" );
    };
    const bool remote = you->is_avatar() && you != &get_avatar();
    const auto memory = realtime::scoped_survey::for_actor( *you );
    if( remote && ( !memory.known || !memory.dirty ) ) {
        act->set_to_null();
        return;
    }
    const auto reveal = [&]( const tripoint_abs_omt &center ) {
        if( !remote ) {
            return overmap_buffer.reveal( center, 3, filter );
        }
        bool changed = false;
        for( const auto &p : points_in_radius( center, 3 ) ) {
            if( ( trigdist && trig_dist( center.raw(), p.raw() ) > 3 ) || memory.known->count( p ) ||
                !filter( overmap_buffer.ter( p ) ) ) {
                continue;
            }
            memory.known->insert( p );
            if( memory.shared ) {
                overmap_buffer.set_seen( p, om_vision_level::full );
            }
            changed = true;
        }
        if( changed ) {
            *memory.dirty = true;
        }
        return changed;
    };
    while( !q.empty() ) {
        tripoint_abs_omt tpt = q.front();
        if( reveal( tpt ) ) {
            if( you->has_trait( trait_SPIRITUAL ) ) {
                you->add_morale( morale_tree_communion, 2, 30, 8_hours, 6_hours );
            } else {
                you->add_morale( morale_tree_communion, 1, 15, 2_hours, 1_hours );
            }
            if( one_in( 128 ) ) {
                if( one_in( 256 ) ) {
                    if( you->has_effect( effect_social_dissatisfied ) ) {
                        you->remove_effect( effect_social_dissatisfied );
                    }
                    if( ( you->has_flag( json_flag_SOCIAL1 ) || you->has_flag( json_flag_SOCIAL2 ) ) &&
                        !you->has_effect( effect_social_satisfied ) ) {
                        you->add_effect( effect_social_satisfied, 3_hours, false, 1 );
                    }
                    if( ( you->has_flag( json_flag_ASOCIAL1 ) || you->has_flag( json_flag_ASOCIAL2 ) ) &&
                        !you->has_effect( effect_asocial_dissatisfied ) ) {
                        you->add_effect( effect_asocial_dissatisfied, 3_hours, false, 1 );
                    }
                }
                you->add_msg_if_player( "%s", SNIPPET.random_from_category( "tree_communion" ).value_or(
                                            translation() ) );
            }
            return;
        }
        for( const tripoint_abs_omt &neighbor : points_in_radius( tpt, 1 ) ) {
            if( seen.find( neighbor ) != seen.end() ) {
                continue;
            }
            seen.insert( neighbor );
            if( !overmap_buffer.ter( neighbor ).obj().is_wooded() ) {
                continue;
            }
            q.push( neighbor );
        }
        q.pop();
    }
    you->add_msg_if_player( m_info, _( "The trees have shown you what they will." ) );
    act->set_to_null();
}

void activity_handlers::tree_communion_do_turn( player_activity *act, Character *you )
{
    const bool live = you->is_avatar() && get_creature_tracker().continuous_projection();
    if( act->values.empty() || ( live && act->values.size() != 2 ) ) {
        act->set_to_null();
        return;
    }
    if( act->values.front() > 0 ) {
        if( live ) {
            const int elapsed = ( act->moves_total - act->moves_left ) / to_moves<int>( 1_turns );
            act->values.front() = std::max( 0, act->values[1] - elapsed );
        } else {
            act->values.front() -= 1;
        }
        if( act->values.front() == 0 ) {
            if( you->has_trait( trait_id( trait_SPIRITUAL ) ) ) {
                you->add_msg_if_player( m_good, _( "The ancient tree spirits answer your call." ) );
            } else {
                you->add_msg_if_player( m_good, _( "Your communion with the trees has begun." ) );
            }
        }
        if( !live || act->values.front() > 0 ) {
            return;
        }
    }
    // The classic fallback uses the global calendar minute. Live updates can
    // span several calendar seconds, including the end of the startup delay.
    const int reports = act->minute_ticks();
    for( int n = 0; n < reports && !act->is_null(); ++n ) {
        reveal_tree_communion( act, you );
    }
}

static bool needs_spell_payment( const spell &sp )
{
    const std::string id = sp.id().str();
    return id == "animist_slow_food_rotting_spell" || id == "earthshaper_repair_metal_stone" ||
           id == "kelvinist_heat_food" || id == "magus_diamond_imbuement" ||
           id == "technomancer_create_ups_connection" || id == "druid_disinfectant" ||
           id == "druid_summon_brambles" || id == "eshaper_spawn_tools" ||
           id == "mag_open_beetle_ball_large" || id == "translocate_self" ||
           sp.energy_source() == magic_energy_type::hp ||
           ( sp.has_components() && ( !sp.components().get_components().empty() ||
                                      !sp.components().get_tools().empty() ) );
}

// Validate the entire tree before charging the player. Every secondary
// effect must be bound to the caster. Bound depth and total work separately
// so cycles and repeated branches cannot expand indefinitely.
// Only these Magiclysm attacks are beneficial to another player. A generic
// "ally" tag also occurs on destructive spells and is insufficient on its own.
static bool party_enchantment( const spell &sp )
{
    if( sp.get_src().str() != "magiclysm" || sp.id()->effect_name != "attack" ||
        !sp.is_valid_target( spell_target::self ) || !sp.is_valid_target( spell_target::ally ) ||
        sp.is_valid_target( spell_target::hostile ) || sp.is_valid_target( spell_target::ground ) ||
        sp.id()->field || sp.has_flag( spell_flag::SWAP_POS ) ||
        sp.has_flag( spell_flag::RANDOM_TARGET ) || sp.has_flag( spell_flag::IGNITE_FLAMMABLE ) ) {
        return false;
    }
    const std::string id = sp.id().str();
    return ( id == "biomancer_cure_disease_minor_actual_effect" &&
             sp.effect_data() == "effect_biomancer_cure_disease_minor" ) ||
           ( id == "light_healing" && sp.effect_data().empty() ) ||
           ( id == "bless" && sp.effect_data() == "bless" ) ||
           ( id == "windrun" && sp.effect_data() == "enchant_windrun" ) ||
           ( id == "magus_ranged_increase" && sp.effect_data() == "effect_magus_ranged_increase" );
}

bool realtime::peer_monster_spell( const spell &sp )
{
    const auto &effect = sp.id()->effect_name;
    if( sp.get_src().str() != "magiclysm" || sp.has_flag( spell_flag::SWAP_POS ) ) {
        return false;
    }
    if( effect == "targeted_polymorph" ) {
        return sp.has_flag( spell_flag::POLYMORPH_GROUP ) ?
               MonsterGroupManager::isValidMonsterGroup( mongroup_id( sp.effect_data() ) ) :
               mtype_id( sp.effect_data() ).is_valid();
    }
    if( effect == "attack" ) {
        // An allied summon is a valid sacrifice. A player or NPC never is.
        const std::string id = sp.id().str();
        return id == "life_detonation" || id == "convert" || id == "devour";
    }
    return effect == "charm_monster" || effect == "banishment" || effect == "mod_moves";
}

static bool peer_dash( const spell &sp )
{
    if( sp.effect() != "dash" || sp.get_src().str() != "magiclysm" ||
        sp.shape() != spell_shape::cone ) {
        return false;
    }
    const std::string id = sp.id().str();
    return id == "shocking_dash" || id == "nitro_boost" || id == "gravity_mage_leap";
}

static bool vortex_spell( const spell &sp )
{
    return sp.has_flag( spell_flag::WONDER ) && sp.get_src().str() == "magiclysm" &&
           sp.id().str() == "voidmage_horizon_vortex" && sp.effect() == "attack" &&
           !sp.id()->additional_spells.empty();
}

static bool random_followup( const spell &parent, const spell &child )
{
    if( parent.get_src().str() != "magiclysm" || child.get_src().str() != "magiclysm" ||
        parent.effect() != "attack" || child.effect() != "attack" ||
        !child.is_valid_target( spell_target::hostile ) || !child.has_flag( spell_flag::RANDOM_TARGET ) ||
        child.has_flag( spell_flag::RANDOM_AOE ) || child.has_flag( spell_flag::SWAP_POS ) ||
        child.has_flag( spell_flag::WONDER ) ) {
        return false;
    }
    const std::string from = parent.id().str();
    const std::string to = child.id().str();
    if( vortex_spell( parent ) ) {
        static const std::set<std::string> effects = {
            "horizon_vortex_fire", "horizon_vortex_acid", "horizon_vortex_bash", "horizon_vortex_nether",
            "horizon_vortex_cold", "horizon_vortex_cut", "horizon_vortex_electric", "horizon_vortex_stab"
        };
        return effects.count( to ) && child.id()->additional_spells.empty();
    }
    return ( from == "missile_volley" && to == "mana_bolt_random" &&
             child.id()->additional_spells.empty() ) ||
           ( from == "shocking_lash" && to == "shocking_lash_2" ) ||
           ( child.has_flag( spell_flag::RANDOM_CRITTER ) &&
             ( ( from == "storm_chain_master" && to == "storm_chain_1" ) ||
               ( from == "storm_chain_1" && to == "storm_chain_2" ) ||
               ( from == "storm_chain_2" && to == "storm_chain_3" ) ) );
}

static bool peer_displacement( const spell &sp )
{
    if( sp.get_src().str() != "magiclysm" || sp.shape() != spell_shape::blast ) {
        return false;
    }
    const std::string id = sp.id().str();
    return ( sp.effect() == "directed_push" && ( id == "golem_push" || id == "magus_far_hand_pull" ) ) ||
           ( sp.effect() == "area_pull" && id == "gravitymage_graviton" );
}

static bool terrain_followup( const spell &parent, const spell &child )
{
    const std::string from = parent.id().str();
    const std::string to = child.id().str();
    if( child.effect() == "bash" ) {
        return from == "earthshaper_pillar" && to == "earthshaper_pillar_side_effect";
    }
    return child.effect() == "ter_transform" && ter_furn_transform_id( child.effect_data() ).is_valid() &&
           ( ( from == "quake" && to == "quake_transform" ) ||
             ( from == "cause_rot" && to == "druid_cause_rot_terrain" ) ||
             ( from == "immolate" && to == "immolate_transform" ) ||
             ( from == "lava_bomb_main" && to == "lava_bomb_ter" ) );
}

// These follow-ups inherit the selected tile. Check each effect separately:
// the clay focus belongs on the ground and the keeper buff targets only its species.
static bool special_followup( const spell &parent, const spell &child )
{
    const std::string from = parent.id().str();
    const std::string to = child.id().str();
    if( from == "stormshaper_ionization" && to == "stormshaper_ionization_thunderclap" ) {
        return child.effect() == "flashbang" && child.id()->additional_spells.empty();
    }
    if( child.effect() == "directed_push" ) {
        return parent.effect() == "attack" && !child.has_flag( spell_flag::RANDOM_DAMAGE ) &&
               ( ( from == "rock_blast" && to == "rock_blast_push" ) ||
                 ( from == "frozen_winds" && to == "frozen_winds_push" ) ||
                 ( from == "immolate" && to == "immolate_push" ) );
    }
    if( from == "storm_shipwrecker" && to == "shipwrecker_push" ) {
        return child.effect() == "area_push" && !child.is_valid_target( spell_target::self );
    }
    if( from == "vacuum_decompression" && to == "vacuum_decompression_pull" ) {
        return child.effect() == "area_pull" && !child.is_valid_target( spell_target::self );
    }
    if( from == "gravitymage_graviton" && parent.effect() == "area_pull" ) {
        return child.effect() == "attack" &&
               ( to == "gravitymage_graviton_damage" || to == "gravitymage_graviton_centerdamage" );
    }
    if( from == "assassin_strike" && to == "assassin_teleport" ) {
        return child.effect() == "short_range_teleport" && child.is_valid_target( spell_target::none ) &&
               !child.has_flag( spell_flag::TARGET_TELEPORT ) && !child.has_flag( spell_flag::UNSAFE_TELEPORT );
    }
    if( from == "summon_golem_clay" && to == "summon_golem_focus" ) {
        return parent.effect() == "summon" && child.effect() == "spawn_item" &&
               !child.has_flag( spell_flag::SPAWN_GROUP ) && child.effect_data() == "golemcore" &&
               itype_id( child.effect_data() ).is_valid();
    }
    if( from == "summon_keeper_of_the_glades" && to == "summon_keeper_of_the_glades_pet_effect" ) {
        return parent.effect() == "summon" && child.effect() == "attack" && child.effect_data() == "pet" &&
               child.id()->targeted_monster_ids == std::set<mtype_id>{ mtype_id( "mon_keeper_of_the_glades_shaman" ) };
    }
    if( from == "animist_magic_fissile" && to == "animist_radiation_bolt" ) {
        return child.effect() == "emit" && child.effect_data() == "emit_rad_leak";
    }
    if( from == "biomancer_cure_disease_minor" && to == "biomancer_cure_disease_minor_actual_effect" ) {
        return parent.effect() == "vomit" && party_enchantment( child );
    }
    if( from == "cleansingflame_hermes_heal" ) {
        auto targets = child.id()->valid_targets;
        targets.reset( spell_target::self );
        return !targets.any() && !child.id()->field &&
               ( ( to == "cleansingflame_hermes_burn" && child.effect() == "attack" ) ||
                 ( to == "pain_split" && child.effect() == "pain_split" ) );
    }
    return false;
}

static bool peer_spell_tree( const spell &sp, int depth, int &remaining )
{
    const bool fog = depth == 1 && sp.id().str() == "stormshaper_cloak_fog_wonder" &&
                     sp.get_src().str() == "magiclysm" && sp.has_flag( spell_flag::WONDER ) &&
                     sp.effect() == "attack" && sp.id()->additional_spells.size() == 1;
    if( depth > 16 || remaining-- <= 0 || !realtime::peer_failure_scripts( sp.get_failure_eoc_ids() ) ||
        ( sp.has_flag( spell_flag::WONDER ) && !vortex_spell( sp ) && !fog ) ||
        ( sp.has_flag( spell_flag::SWAP_POS ) && ( depth || sp.id()->effect_name != "attack" ||
          sp.has_flag( spell_flag::RANDOM_TARGET ) ) ) ) {
        return false;
    }
    for( const fake_spell &extra : sp.id()->additional_spells ) {
        if( !extra.id.is_valid() ) {
            return false;
        }
        const spell child( extra.id );
        if( !depth && sp.get_src().str() == "magiclysm" && child.get_src().str() == "magiclysm" ) {
            if( sp.id().str() == "crystallize_mana" && extra.id.str() == "mana_fatigue" &&
                child.effect() == "attack" && child.effect_data() == "mana_fatigue" &&
                child.is_valid_target( spell_target::self ) && !extra.id->field &&
                extra.id->additional_spells.empty() && !child.has_flag( spell_flag::RANDOM_TARGET ) ) {
                continue;
            }
            if( sp.id().str() == "stormshaper_cloak_of_frog" ) {
                if( extra.id.str() == "stormshaper_cloak_frog_transform" && extra.self &&
                    realtime::peer_spell_script( child ) && extra.id->additional_spells.empty() ) {
                    continue;
                }
                if( extra.id.str() == "stormshaper_cloak_frog_summon_wonder" && !extra.self &&
                    child.effect() == "attack" && child.has_flag( spell_flag::WONDER ) &&
                    extra.id->additional_spells.size() == 1 ) {
                    const auto &frog = extra.id->additional_spells.front();
                    if( frog.id.str() != "stormshaper_cloak_frog_summon" || !frog.id.is_valid() ||
                        !frog.id->additional_spells.empty() || frog.id->effect_name != "summon" ||
                        !spell( frog.id ).has_flag( spell_flag::RANDOM_TARGET ) ||
                        !spell( frog.id ).has_flag( spell_flag::SPAWN_GROUP ) ||
                        spell( frog.id ).effect_data() != "GROUP_FROGS_CLOAK" ||
                        spell( frog.id ).get_src().str() != "magiclysm" ) {
                        return false;
                    }
                    continue;
                }
            }
        }
        if( fog ) {
            auto targets = extra.id->valid_targets;
            targets.reset( spell_target::ground );
            if( extra.self || targets.any() || !child.is_valid_target( spell_target::ground ) ||
                extra.id.str() != "stormshaper_cloak_fog_random" || child.get_src().str() != "magiclysm" ||
                child.effect() != "attack" || !child.has_flag( spell_flag::RANDOM_TARGET ) ||
                !extra.id->field || extra.id->field->id().str() != "fd_obscuring_fog" ||
                !extra.id->additional_spells.empty() || !peer_spell_tree( child, depth + 1, remaining ) ) {
                return false;
            }
            continue;
        }
        if( sp.has_flag( spell_flag::WONDER ) || child.has_flag( spell_flag::RANDOM_TARGET ) ) {
            if( extra.self || !random_followup( sp, child ) || !peer_spell_tree( child, depth + 1, remaining ) ) {
                return false;
            }
            continue;
        }
        if( !depth && extra.self && sp.id().str() == "stormshaper_cloak_of_fog" &&
            sp.get_src().str() == "magiclysm" && child.get_src().str() == "magiclysm" &&
            child.effect() == "attack" && child.is_valid_target( spell_target::self ) &&
            ( ( extra.id.str() == "stormshaper_cloak_fog_emitter" &&
                child.effect_data() == "effect_cloak_of_fog" && extra.id->additional_spells.empty() ) ||
              ( extra.id.str() == "stormshaper_cloak_fog_wonder" && child.has_flag( spell_flag::WONDER ) ) ) ) {
            if( !peer_spell_tree( child, depth + 1, remaining ) ) {
                return false;
            }
            continue;
        }
        // Shocking Lash's self-only training effect inherits the target tile
        // in the mod. Validate its script without changing that native behavior.
        const bool training = sp.id().str() == "shocking_lash" && extra.id.str() == "eoc_evocation_setup" &&
                              child.effect() == "effect_on_condition";
        if( !extra.self && !training ) {
            // Native extra effects inherit the original tile. A conjured bow
            // can include its own quiver and arrows, never another character.
            const bool sparks = depth == 1 && sp.id().str() == "magnetismmage_electrolaser_electro" &&
                                extra.id.str() == "railgun_sparks";
            if( ( depth && !sparks ) || sp.get_src().str() != "magiclysm" ||
                child.get_src().str() != "magiclysm" || child.has_flag( spell_flag::RANDOM_AOE ) ||
                child.has_flag( spell_flag::SWAP_POS ) || sp.has_flag( spell_flag::SWAP_POS ) ) {
                return false;
            }
            const bool equipment = sp.effect() == "spawn_item" && child.effect() == "spawn_item" &&
                                   sp.is_valid_target( spell_target::none ) && child.is_valid_target( spell_target::none ) &&
                                   !child.has_flag( spell_flag::SPAWN_GROUP ) && itype_id( child.effect_data() ).is_valid();
            const bool sacrifice = realtime::peer_monster_spell( sp ) && sp.is_valid_target( spell_target::ally );
            const bool impact = sp.effect() == "attack" && ( sp.is_valid_target( spell_target::hostile ) ||
                                sacrifice ) && ( child.effect() == "attack" || child.effect() == "mod_moves" ) &&
                                ( child.is_valid_target( spell_target::hostile ) ||
                                  ( sacrifice && child.is_valid_target( spell_target::ally ) ) );
            if( ( !equipment && !impact && !terrain_followup( sp, child ) && !special_followup( sp, child ) ) ||
                !peer_spell_tree( child, depth + 1, remaining ) ) {
                return false;
            }
            continue;
        }
        if( depth == 0 && extra.self && sp.get_src().str() == "magiclysm" &&
            child.get_src().str() == "magiclysm" && child.id()->additional_spells.empty() &&
            !child.has_flag( spell_flag::RANDOM_AOE ) && !child.has_flag( spell_flag::SWAP_POS ) &&
            child.shape() == spell_shape::blast ) {
            const bool smoke = sp.id().str() == "assassin_strike" && extra.id.str() == "assassin_toxic_smoke" &&
                               child.effect() == "attack" && child.id()->field && child.id()->field->id().str() == "fd_toxic_gas";
            const bool cold = sp.id().str() == "kelvinist_extinguish_fire_spell" &&
                              extra.id.str() == "kelvinist_extinguish_fire_emit_cold" &&
                              child.effect() == "emit" && child.effect_data() == "emit_cold_air2_stream";
            if( smoke || cold ) {
                if( !peer_spell_tree( child, depth + 1, remaining ) ) {
                    return false;
                }
                continue;
            }
        }
        // Native hit_self follow-ups are evaluated on the caster even when
        // the original creature has died. Keep non-local and scripted chains out.
        if( depth == 0 && sp.get_src().str() == "magiclysm" && child.get_src().str() == "magiclysm" &&
            sp.effect() == "attack" && child.shape() == spell_shape::blast &&
            !child.has_flag( spell_flag::RANDOM_TARGET ) && !child.has_flag( spell_flag::RANDOM_AOE ) &&
            !child.has_flag( spell_flag::SWAP_POS ) && !extra.id->field &&
            !child.has_flag( spell_flag::IGNITE_FLAMMABLE ) ) {
            const std::string parent = sp.id().str();
            const std::string follow = extra.id.str();
            auto targets = extra.id->valid_targets;
            targets.reset( spell_target::self ).reset( spell_target::none );
            const bool personal = child.effect() == "attack" && child.is_valid_target( spell_target::self ) &&
                                  ( ( parent == "devour" && follow == "devour_healing" ) ||
                                    ( parent == "dragon_boost" && follow == "health_recovery" ) ||
                                    ( parent == "animist_mass_hiding_aoe" && follow == "animist_mass_hiding_self" ) ||
                                    ( parent == "biomancer_visceral_projection" && follow == "biomancer_visceral_backlash" ) );
            const bool grant = child.effect() == "spawn_item" && !child.has_flag( spell_flag::SPAWN_GROUP ) &&
                               itype_id( child.effect_data() ).is_valid() &&
                               ( ( parent == "convert" && follow == "create_rune_animist" ) ||
                                 ( parent == "overcharge_eyes" && follow == "overcharge_burn" ) );
            if( !targets.any() && ( personal || grant ) ) {
                if( !peer_spell_tree( child, depth + 1, remaining ) ) {
                    return false;
                }
                continue;
            }
        }
        if( extra.id->effect_name == "effect_on_condition" ) {
            auto targets = extra.id->valid_targets;
            targets.reset( spell_target::self );
            if( targets.any() || !extra.id->additional_spells.empty() ||
                !realtime::peer_proficiency_effect( effect_on_condition_id( child.effect_data() ) ) ) {
                return false;
            }
        } else if( extra.id->effect_name != "recover_energy" && extra.id->effect_name != "pain_split" ) {
            return false;
        }
        if( !child.is_valid_target( spell_target::self ) || child.has_flag( spell_flag::RANDOM_TARGET ) ||
            !peer_spell_tree( child, depth + 1, remaining ) ) {
            return false;
        }
    }
    return true;
}

static bool supported_peer_spell( const spell &sp )
{
    int remaining = 128;
    return peer_spell_tree( sp, 0, remaining );
}

bool realtime::peer_support_spell( const spell &sp )
{
    const auto &effect = sp.id()->effect_name;
    return effect == "recover_energy" || effect == "morale" || effect == "remove_effect" ||
           ( effect == "vomit" && sp.get_src().str() == "magiclysm" &&
             sp.id().str() == "biomancer_cure_disease_minor" ) || party_enchantment( sp );
}

static bool peer_ground_effect( const spell &sp )
{
    if( !sp.is_valid_target( spell_target::ground ) || sp.has_flag( spell_flag::SWAP_POS ) ||
        !supported_peer_spell( sp ) ) {
        return false;
    }
    const auto &effect = sp.id()->effect_name;
    if( sp.get_src().str() == "magiclysm" ) {
        const std::string id = sp.id().str();
        if( effect == "summon_vehicle" ) {
            return ( id == "summon_floating_disk" || id == "summon_magic_comcycle" ||
                     id == "summon_magic_motorcycle" ) && sp.summon_vehicle_id().is_valid();
        }
        if( effect == "recharge_vehicle" ) {
            return id == "technomancer_recharge_vehicle";
        }
    }
    return peer_dash( sp ) || peer_displacement( sp ) || effect == "attack" ||
           ( sp.id().str() == "gorgon_spell" && sp.get_src().str() == "magiclysm" && effect == "mod_moves" ) ||
           effect == "morale" || effect == "remove_effect" ||
           ( sp.get_src().str() == "magiclysm" && ( effect == "noise" ||
             ( effect == "ter_transform" && ter_furn_transform_id( sp.effect_data() ).is_valid() ) ) ) ||
           ( realtime::peer_spell_script( sp ) && sp.is_valid_target( spell_target::hostile ) &&
             !sp.is_valid_target( spell_target::self ) && !sp.is_valid_target( spell_target::ally ) ) ||
           ( effect == "short_range_teleport" && sp.get_src().str() == "magiclysm" &&
             sp.has_flag( spell_flag::TARGET_TELEPORT ) && !sp.has_flag( spell_flag::UNSAFE_TELEPORT ) &&
             sp.shape() == spell_shape::blast ) ||
           ( effect == "summon" && sp.shape() == spell_shape::blast &&
             ( sp.has_flag( spell_flag::SPAWN_GROUP ) ?
               MonsterGroupManager::isValidMonsterGroup( mongroup_id( sp.effect_data() ) ) :
               mtype_id( sp.effect_data() ).is_valid() ) );
}

static bool peer_target_effect( const spell &sp )
{
    return peer_ground_effect( sp ) ||
           ( ( sp.is_valid_target( spell_target::hostile ) || sp.is_valid_target( spell_target::ally ) ) &&
             ( realtime::peer_support_spell( sp ) || sp.id()->effect_name == "attack" ||
               realtime::peer_monster_spell( sp ) || peer_displacement( sp ) ) &&
             supported_peer_spell( sp ) );
}

bool realtime::peer_ground_spell( const spell &sp )
{
    return !sp.has_flag( spell_flag::RANDOM_TARGET ) && peer_ground_effect( sp );
}

bool realtime::peer_aimed_spell( const spell &sp )
{
    return !sp.has_flag( spell_flag::RANDOM_TARGET ) && peer_target_effect( sp );
}

bool realtime::peer_random_spell( const spell &sp )
{
    return sp.has_flag( spell_flag::RANDOM_TARGET ) && peer_target_effect( sp );
}

bool realtime::peer_centered_spell( const Character &who, const spell &sp )
{
    if( sp.get_src().str() != "magiclysm" || sp.shape() != spell_shape::blast ||
        sp.has_flag( spell_flag::SWAP_POS ) || sp.has_flag( spell_flag::RANDOM_TARGET ) ) {
        return false;
    }
    const auto &effect = sp.id()->effect_name;
    if( effect != "attack" && effect != "summon" && effect != "noise" && effect != "ter_transform" &&
        !peer_displacement( sp ) ) {
        return sp.id().str() == "magus_push_nearby_enemies_back" && sp.range( who ) <= 0 &&
               peer_spell_script( sp ) && supported_peer_spell( sp );
    }
    return !peer_support_spell( sp ) && !peer_monster_spell( sp ) &&
           ( sp.is_valid_target( spell_target::self ) || sp.is_valid_target( spell_target::none ) ||
             sp.range( who ) <= 0 ) && peer_aimed_spell( sp );
}

static std::string spell_ground_key( const map &here, const tripoint_bub_ms &tile )
{
    if( const auto vp = here.veh_at( tile ) ) {
        return "vehicle:" + std::to_string( vp->vehicle().realtime_entity_id ) + "/" +
               std::to_string( vp->part_index() );
    }
    return "ground:" + here.ter( tile ).id().str() + "/" + here.furn( tile ).id().str();
}

// Only enumerate the native footprint when accepting or committing a cast.
// During the countdown the centre and the original occupant are still checked each step.
static bool peer_spell_area_valid( Character &who, const spell &sp, const tripoint_bub_ms &tile )
{
    if( sp.id()->effect_name == "recover_energy" ) {
        return true; // Native recovery affects the selected character only.
    }
    if( peer_dash( sp ) ) {
        return !realtime::spell_dash_path( who, tile ).empty();
    }
    map &here = get_map();
    auto area = calculate_spell_effect_area( sp, tile, who );
    // For a point-blank blast the centre is an origin, not necessarily a
    // legal victim. The native footprint already filters each affected tile.
    const bool centered = tile == who.pos_bub() && realtime::peer_centered_spell( who, sp );
    if( !centered && !area.count( tile ) ) {
        return false;
    }
    if( sp.id()->effect_name == "summon" ) {
        filter_peer_summon_sites( sp, tile, area );
        return !area.empty();
    }
    include_spell_impacts( sp, tile, who, area );
    const auto &extras = sp.id()->additional_spells;
    const bool terrain = sp.effect() == "ter_transform" ||
                         std::any_of( extras.begin(), extras.end(), []( const fake_spell &extra ) {
        return extra.id.is_valid() && ( extra.id->effect_name == "ter_transform" ||
                                       extra.id->effect_name == "bash" );
    } );
    for( const auto &p : area ) {
        if( !here.inbounds( p ) || p.z() != tile.z() ||
            ( terrain && here.veh_at( p ) ) ) {
            return false;
        }
        const auto *body = get_creature_tracker().creature_at<Character>( p );
        if( body && body != &who && body->is_avatar() &&
            ( !realtime::peer_support_spell( sp ) || !sp.is_valid_target( spell_target::ally ) ) ) {
            return false;
        }
    }
    return true;
}

std::optional<tripoint_bub_ms> realtime::spell_followup_target( const spell &parent,
        const spell &child, Creature &source, const tripoint_bub_ms &origin )
{
    avatar *who = source.as_avatar();
    if( !who || !get_creature_tracker().continuous_projection() || online_guests().empty() ||
        !random_followup( parent, child ) ) {
        return child.random_valid_target( source, origin );
    }
    // The jump radius is measured from the previous hit. The spell's native
    // line, if any, is drawn from the caster. Never roll a hop in the preview.
    map &here = get_map();
    const auto area = random_spell_targets( child, source, origin );
    std::vector<tripoint_bub_ms> choices( area.begin(), area.end() );
    std::shuffle( choices.begin(), choices.end(), rng_get_engine() );
    for( const auto &p : choices ) {
        const Creature *victim = get_creature_tracker().creature_at( p );
        bool safe = p.z() == who->posz() && here.inbounds( p ) && victim && !victim->is_avatar() &&
                    !victim->is_dead_state() && !victim->is_hallucination() && who->sees( here, *victim ) &&
                    peer_spell_area_valid( *who, child, p );
        if( safe && child.shape() == spell_shape::line ) {
            // Target masks may omit the player even when electricity would
            // pass across their tile. Check the full unfiltered line width.
            for( const auto &step : child.effect_area( who->pos_bub(), p, *who ) ) {
                const auto *body = get_creature_tracker().creature_at<Character>( step );
                if( body && body != who && body->is_avatar() ) {
                    safe = false;
                    break;
                }
            }
        }
        if( safe ) {
            return p;
        }
    }
    return std::nullopt;
}

// Fixed casts keep their original binding. Random casts have no binding
// and apply the same checks to the actual occupant at the end of the timer.
bool realtime::free_ground_target( const spell &sp )
{
    return sp.is_valid_target( spell_target::ground ) &&
           ( sp.has_flag( spell_flag::TARGET_TELEPORT ) || sp.effect() == "summon" ||
             sp.has_flag( spell_flag::NO_PROJECTILE ) || sp.has_flag( spell_flag::IGNORE_WALLS ) ) &&
           !peer_dash( sp ) && sp.effect() != "recharge_vehicle";
}

static bool peer_target_valid( Character &who, const spell &sp, const tripoint_bub_ms &tile,
                               const std::string *binding, bool check_area )
{
    auto &here = get_map();
    if( !here.inbounds( tile ) || !sp.is_target_in_range( who, tile ) ||
        ( !realtime::free_ground_target( sp ) && !realtime::sees_tile( who, here, tile ) ) ) {
        return false;
    }
    const auto *other = get_creature_tracker().creature_at( tile );
    if( !other ) {
        const auto vp = here.veh_at( tile );
        const bool recharge = sp.effect() == "recharge_vehicle";
        if( recharge != static_cast<bool>( vp ) || ( vp && !vp->vehicle().realtime_entity_id ) ) {
            return false;
        }
        return peer_ground_effect( sp ) &&
               ( !binding || *binding == spell_ground_key( here, tile ) ) &&
               sp.is_valid_target( who, tile ) && ( !check_area || peer_spell_area_valid( who, sp, tile ) );
    }
    if( sp.id()->effect_name == "summon" || ( realtime::peer_monster_spell( sp ) && !other->is_monster() ) ||
        other == &who || other->is_dead_state() ||
        other->is_hallucination() ||
        !other->realtime_entity_id() || ( binding && *binding != std::to_string( other->realtime_entity_id() ) ) ||
        !who.sees( here, *other ) || !sp.is_valid_target( who, tile ) ) {
        return false;
    }
    if( sp.has_flag( spell_flag::SWAP_POS ) ) {
        const auto origin = who.pos_bub( here );
        // Do not displace another player, detach a passenger or swap into a
        // different creature sharing a projected tile. Recheck again at payment.
        const auto &guests = realtime::online_guests();
        if( !other->is_monster() || !who.as_avatar() ||
            get_creature_tracker().creature_at<npc>( origin ) ||
            std::any_of( guests.begin(), guests.end(), [&]( const auto &entry ) {
                return entry.second && entry.second != &who && entry.second->pos_abs() == who.pos_abs();
            } ) ||
            who.as_avatar()->get_grab_type() != object_type::NONE ||
            here.veh_at( tile ) || here.veh_at( origin ) || !here.passable( tile ) ||
            !here.passable( origin ) || get_creature_tracker().creature_at( origin ) != &who ||
            get_creature_tracker().creature_at<Character>( tile ) ||
            other->has_effect( efftype_id( "ridden" ) ) || other->has_effect( efftype_id( "harnessed" ) ) ) {
            return false;
        }
    }
    if( other->is_avatar() && ( !sp.is_valid_target( spell_target::ally ) ||
                                !realtime::peer_support_spell( sp ) ) ) {
        return false;
    }
    if( ( sp.id()->effect_name == "recover_energy" || sp.id()->effect_name == "morale" ||
          sp.id()->effect_name == "vomit" ) &&
        !other->is_avatar() && !other->is_npc() ) {
        return false;
    }
    return !check_area || peer_spell_area_valid( who, sp, tile );
}

// The third field is assigned by the simulation, never read from a client activity.
// A newcomer on the original tile must not inherit the cast.
static bool aimed_target_valid( Character &who, const player_activity &job, const spell &sp )
{
    if( job.coords.size() != 1 || who.is_blind() ||
        ( job.coords.front().z() != who.posz() && !realtime::free_ground_target( sp ) ) ||
        ( realtime::guest_at( who.pos_abs() ) != &who &&
          ( &get_avatar() != &who || !realtime::guest_at( job.coords.front() ) ) ) ||
        !realtime::peer_aimed_spell( sp ) ) {
        return false;
    }
    // A random footprint only exists at commitment. Polling an activity or
    // refreshing its payment offer must never roll another radius.
    const bool check_area = !sp.has_flag( spell_flag::RANDOM_AOE ) &&
                            ( job.moves_left == job.moves_total || job.moves_left == 0 );
    return peer_target_valid( who, sp, get_map().get_bub( job.coords.front() ), &job.str_values[2],
                              check_area );
}

static std::optional<tripoint_bub_ms> peer_random_target( Character &who, const spell &sp )
{
    if( !who.is_blind() ) {
        const auto area = random_spell_targets( sp, who, who.pos_bub() );
        // A random permutation gives each eligible target an equal chance
        // without computing the footprint for every tile in an open field.
        std::vector<tripoint_bub_ms> candidates( area.begin(), area.end() );
        std::shuffle( candidates.begin(), candidates.end(), rng_get_engine() );
        for( const auto &tile : candidates ) {
            if( tile.z() == who.posz() && peer_target_valid( who, sp, tile, nullptr, true ) ) {
                return tile;
            }
        }
    }
    who.add_msg_if_player( game_message_params{ m_bad, gmf_bypass_cooldown },
                           _( "You can't find a suitable target." ) );
    return std::nullopt;
}

bool realtime::pointer_spell_target( Character &who, const spell &sp, const tripoint_bub_ms &tile )
{
    const map &here = get_map();
    if( !here.inbounds( tile ) || ( tile.z() != who.posz() && !free_ground_target( sp ) ) ||
        rl_dist( who.pos_bub(), tile ) > sp.range( who ) || !sp.is_valid_target( who, tile ) ||
        ( !sp.is_valid_target( spell_target::ground ) && !who.sees( here, tile ) ) ) {
        return false;
    }
    if( sp.effect() == "recharge_vehicle" ) {
        return here.veh_at( tile ) && who.sees( here, tile );
    }
    if( sp.effect() == "summon_vehicle" && ( here.veh_at( tile ) ||
            get_creature_tracker().creature_at( tile ) || !here.passable( tile ) ) ) {
        return false;
    }
    if( peer_dash( sp ) ) {
        return !spell_dash_path( who, tile ).empty();
    }
    if( !free_ground_target( sp ) && !sp.has_flag( spell_flag::NO_PROJECTILE ) && tile != who.pos_bub() ) {
        for( const auto &point : line_to( who.pos_bub(), tile ) ) {
            if( here.impassable( point ) ) {
                return false;
            }
        }
    }
    return true;
}

static const std::map<std::string, std::string> &aimed_consumable_spells()
{
    static const std::map<std::string, std::string> types = {
        { "flask_spear", "flask_spear" }, { "flask_confusion", "flask_confusion" },
        { "flask_teleport", "flask_teleport" }, { "flask_shadow_field", "flask_shadow_field" },
        { "flask_fireball", "flask_fireball" }, { "flask_charm", "flask_charm" },
        { "flask_sludge_field", "flask_sludge_field" }, { "flask_toxin", "flask_toxin" },
        { "flask_venom", "flask_venom" },
        { "animist_doll_zombie", "summon_zombie_brute" },
        { "animist_doll_skeleton", "summon_skeleton_brute" },
        { "animist_doll_decayed_pouncer", "summon_zougar" }
    };
    return types;
}

bool realtime::aimed_consumable( const std::string &type )
{
    return aimed_consumable_spells().count( type ) != 0;
}

bool realtime::aimed_weapon( const std::string &type )
{
    return type == "bleed_staff_minor" || type == "rune_stormshaper_weapon_adept" ||
           type == "rune_technomancer_weapon_adept" || type == "rune_kelvinist_ice_adept_weapon" ||
           type == "grim_reaper_scythe" || type == "laevateinn";
}

bool realtime::aimed_wearable( const std::string &type )
{
    return type == "gorgon_bracelet" || type == "disorientation_bracelet" ||
           type == "mbracer_lightning_lesser" || type == "mbracer_lightning_greater";
}

item_location realtime::held_cast_source( Character &who )
{
    auto held = who.get_wielded_item();
    if( !held || held->is_broken() || !held->is_owned_by( who, true ) ) {
        return {};
    }
    if( held->typeId().str().compare( 0, 5, "wand_" ) == 0 || aimed_weapon( held->typeId().str() ) ) {
        return held->ammo_sufficient( &who, "cast_spell" ) ? held : item_location();
    }
    item_location dose = held;
    if( held->is_container() && held->num_item_stacks() == 1 ) {
        dose = item_location( held, &held->only_item() );
        const item_pocket *pocket = dose.parent_pocket();
        if( !pocket || !pocket->is_type( pocket_type::CONTAINER ) || pocket->is_forbidden() ||
            pocket->sealed() || !dose->made_of( phase_id::LIQUID ) ) {
            return {};
        }
    }
    if( !aimed_consumable( dose->typeId().str() ) || !dose->is_comestible() || dose->count() <= 0 ||
        dose->is_broken() || !dose->is_owned_by( who, true ) || dose->is_craft() ||
        !dose->get_comestible()->tool.is_null() || dose->type->use_methods.size() != 1 ||
        ( dose->typeId().str().compare( 0, 6, "flask_" ) == 0 && !dose.has_parent() ) ) {
        return {};
    }
    return dose;
}

static bool usable_spell_accessory( const item_location &loc, const Character &who )
{
    return loc && realtime::aimed_wearable( loc->typeId().str() ) && !loc->is_broken() &&
           loc->is_owned_by( who, true ) && loc->ammo_sufficient( &who, "cast_spell" );
}

std::vector<std::string> realtime::equipped_spell_sources( Character &who )
{
    std::vector<std::string> sources;
    if( const auto held = held_cast_source( who ) ) {
        sources.push_back( held->typeId().str() );
    }
    for( const auto &loc : who.top_items_loc() ) {
        if( usable_spell_accessory( loc, who ) &&
            std::find( sources.begin(), sources.end(), loc->typeId().str() ) == sources.end() ) {
            sources.push_back( loc->typeId().str() );
        }
    }
    return sources;
}

item_location realtime::equipped_cast_source( Character &who, const std::string &type )
{
    if( aimed_wearable( type ) ) {
        for( const auto &loc : who.top_items_loc() ) {
            if( loc && loc->typeId().str() == type && usable_spell_accessory( loc, who ) ) {
                return loc;
            }
        }
        return {};
    }
    const auto source = held_cast_source( who );
    return source && source->typeId().str() == type ? source : item_location();
}

std::optional<spell> realtime::wand_spell( Character &who, const std::string &type )
{
    const auto source = equipped_cast_source( who, type );
    if( !source || source->typeId().str() != type || source->has_flag( flag_USE_PLAYER_ENERGY ) ) {
        return std::nullopt;
    }
    const auto *use = source->type->get_use( "cast_spell" );
    const auto *method = use ? dynamic_cast<const cast_spell_actor *>( use->get_actor_ptr() ) : nullptr;
    const auto dose = aimed_consumable_spells().find( type );
    const bool disposable = dose != aimed_consumable_spells().end();
    const bool accessory = aimed_wearable( type );
    if( !method || method->need_worn != accessory || !method->no_fail ||
        !method->item_spell.is_valid() || method->spell_level < 0 ||
        method->need_wielding != ( !accessory && !disposable ) ||
        ( disposable && ( method->item_spell.str() != dose->second || method->spell_level != 0 ) ) ) {
        return std::nullopt;
    }
    spell sp( method->item_spell );
    if( sp.get_src().str() != "magiclysm" || !peer_aimed_spell( sp ) || needs_spell_payment( sp ) ||
        sp.has_flag( spell_flag::RANDOM_TARGET ) || script_aim( sp.id().str() ) ) {
        return std::nullopt;
    }
    // Previews and per-tick validation must never emit player_levels_spell.
    sp.set_exp( sp.exp_for_level( std::min( method->spell_level, sp.get_max_level( who ) ) ) );
    return sp;
}

bool realtime::equipped_spell_target( Character &who, const spell &sp, const tripoint_bub_ms &tile,
                                        const std::string *binding, bool check_area )
{
    if( !pointer_spell_target( who, sp, tile ) ) {
        return false;
    }
    const auto *target = get_creature_tracker().creature_at( tile );
    if( !online_guests().empty() && tile != who.pos_bub() ) {
        return peer_target_valid( who, sp, tile, binding, check_area );
    }
    if( binding && *binding != ( target ? std::to_string( target->realtime_entity_id() ) :
                                 spell_ground_key( get_map(), tile ) ) ) {
        return false;
    }
    if( sp.effect() == "summon" && target ) {
        return false;
    }
    if( peer_monster_spell( sp ) && ( !target || !target->is_monster() ) ) {
        return false;
    }
    return !check_area || peer_spell_area_valid( who, sp, tile );
}

bool realtime::start_wand_cast( Character &who, const std::string &type, const std::string &id,
                                const tripoint_bub_ms &tile )
{
    const auto sp = wand_spell( who, type );
    if( !sp || sp->id().str() != id || who.is_blind() || who.is_mounted() ||
        who.is_hauling() || who.is_underwater() || who.has_flag( json_character_flag( "CANNOT_ATTACK" ) ) ||
        !pointer_spell_target( who, *sp, tile ) ) {
        return false;
    }
    const auto source = equipped_cast_source( who, type );
    const auto &method = dynamic_cast<const cast_spell_actor &>(
                             *source->type->get_use( "cast_spell" )->get_actor_ptr() );
    // Same item override and casting time as cast_spell_actor::use, with a bound pointer target.
    player_activity job( ACT_SPELLCASTING, spell( sp->id() ).casting_time( who ) );
    job.values = { method.spell_level, 1, 0 };
    job.name = id;
    job.targets.push_back( source );
    job.coords.push_back( get_map().get_abs( tile ) );
    return start_spell_cast( who, std::move( job ) );
}

namespace
{
bool trackable_monster( Character &who, const monster &target )
{
    return !target.is_dead_state() && !target.is_hallucination() && target.posz() == who.posz() &&
           get_map().inbounds( target.pos_abs() ) &&
           get_creature_tracker().creature_at( target.pos_abs() ) == &target &&
           who.sees( get_map(), target );
}
} // namespace

monster *realtime::visible_spell_monster( Character &who, std::uint64_t id )
{
    for( const auto &mon : get_creature_tracker().get_monsters_list() ) {
        if( id && mon->realtime_entity_id() == id && trackable_monster( who, *mon ) ) {
            return mon.get();
        }
    }
    return nullptr;
}

bool realtime::bind_spell_monster( Character &who, std::uint64_t id )
{
    auto &job = who.activity;
    if( job.coords.size() == 1 && id ) {
        const auto mon = get_creature_tracker().find( job.coords.front() );
        if( mon && mon->realtime_entity_id() == id && trackable_monster( who, *mon ) ) {
            job.monsters.emplace_back( mon );
            return true;
        }
    }
    who.cancel_activity();
    return false;
}

bool realtime::follow_spell_monster( Character &who )
{
    auto &job = who.activity;
    // Self casts travel with their caster. Ground and creature bindings remain
    // absolute and are revalidated from the new position before payment.
    if( job.id() == ACT_SPELLCASTING && job.get_str_value( 0 ) == "realtime_cast" &&
        job.placement != who.pos_abs() ) {
        if( job.coords.size() == 1 && job.coords.front() == job.placement && job.monsters.empty() ) {
            job.coords.front() = who.pos_abs();
        }
        job.placement = who.pos_abs();
    }
    if( job.monsters.empty() ) {
        return true;
    }
    const auto mon = job.monsters.front().lock();
    if( !mon || job.coords.size() != 1 || !trackable_monster( who, *mon ) ) {
        return false;
    }
    job.coords.front() = mon->pos_abs();
    return true;
}

bool realtime::valid_spell_cast( Character &who, const player_activity &job )
{
    if( !who.is_avatar() || who.is_dead_state() || who.in_sleep_state() ||
        job.id() != ACT_SPELLCASTING || job.placement != who.pos_abs() ||
        job.moves_left < 0 || job.moves_left > job.moves_total || job.coords.size() > 1 ||
        job.values.size() != 3 || job.values[0] < -1 || job.values[1] < 0 || job.values[1] > 1 ||
        job.values[2] < 0 || job.values[2] > 1 ||
        ( job.str_values.size() != 2 && job.str_values.size() != 3 ) ||
        job.str_values.front() != "realtime_cast" || job.targets.size() > 1 ) {
        return false;
    }
    const spell_id id( job.name );
    if( id.is_null() || !id.is_valid() ) {
        return false;
    }
    if( !job.targets.empty() && !job.coords.empty() ) {
        const auto &source = job.targets.front();
        if( job.str_values.size() != 3 || !source || source != equipped_cast_source( who, job.str_values[1] ) ||
            job.values[1] != 1 || job.values[2] || who.is_blind() || !get_map().inbounds( job.coords.front() ) ) {
            return false;
        }
        const auto sp = wand_spell( who, job.str_values[1] );
        if( !sp || sp->id() != id || job.values[0] != dynamic_cast<const cast_spell_actor &>(
                *source->type->get_use( "cast_spell" )->get_actor_ptr() ).spell_level ) {
            return false;
        }
        return equipped_spell_target( who, *sp, get_map().get_bub( job.coords.front() ),
                                      &job.str_values[2], job.moves_left == job.moves_total || job.moves_left == 0 );
    }
    if( job.str_values.size() == 3 && job.values[0] >= 0 ) {
        // A guest cannot turn a detached spell into a learned one. The server
        // binds it to the actual implant, including across the work timer.
        if( !job.targets.empty() || job.values[1] != 0 || job.values[2] != 1 ||
            job.coords.size() != 1 || guest_at( who.pos_abs() ) != &who ) {
            return false;
        }
        for( int i = 0; i < who.num_bionics(); ++i ) {
            const bionic &bio = who.bionic_at_index( i );
            if( job.str_values[1] != std::to_string( bio.get_uid() ) ) {
                continue;
            }
            if( !implant_spell_targetable( *who.as_avatar(), get_map(), bio, job.coords.front() ) ) {
                return false;
            }
            const spell sp = bio.info().spell_on_activate->get_spell( who );
            return sp.id() == id && sp.get_level() == job.values[0] && aimed_target_valid( who, job, sp );
        }
        return false;
    }
    if( job.str_values.size() == 3 ) {
        return job.targets.empty() && job.str_values[1].empty() && job.values[0] == -1 &&
               job.values[1] == 0 && job.values[2] == 1 && who.magic->knows_spell( id ) &&
               aimed_target_valid( who, job, who.magic->get_spell( id ) );
    }
    // Mouse casts commit a tile at the start. Never hit a replacement creature
    // if the original target leaves during wind-up or a component prompt.
    if( job.str_values[1].compare( 0, 8, "pointer:" ) == 0 ) {
        if( &who != &get_avatar() || !job.targets.empty() || job.values[0] != -1 ||
            job.values[1] || job.values[2] != 1 || job.coords.size() != 1 ||
            !who.magic->knows_spell( id ) || !get_map().inbounds( job.coords.front() ) ) {
            return false;
        }
        const auto tile = get_map().get_bub( job.coords.front() );
        const auto *target = get_creature_tracker().creature_at( tile );
        return job.str_values[1] == "pointer:" + std::to_string( target ? target->realtime_entity_id() : 0 ) &&
               pointer_spell_target( who, who.magic->get_spell( id ), tile );
    }
    if( job.targets.empty() ) {
        return job.str_values[1].empty() && job.values[1] == 0 && job.values[2] == 1 &&
               ( job.values[0] >= 0 || who.magic->knows_spell( id ) );
    }
    const auto &source = job.targets.front();
    if( job.values[0] < 0 || !source || !source.held_by( who ) || source->is_broken() ||
        source->typeId().str() != job.str_values[1] || !source->is_owned_by( who, true ) ) {
        return false;
    }
    const auto *use = source->type->get_use( "cast_spell" );
    const auto *method = use ? dynamic_cast<const cast_spell_actor *>( use->get_actor_ptr() ) : nullptr;
    return method && method->item_spell == id && method->spell_level == job.values[0] &&
           method->no_fail == job.values[1] && source->has_flag( flag_USE_PLAYER_ENERGY ) == job.values[2] &&
           ( !method->need_worn || who.is_worn( *source ) ) &&
           ( !method->need_wielding || who.is_wielding( *source ) ) &&
           ( job.values[2] || source->ammo_sufficient( &who, "cast_spell" ) );
}

bool realtime::start_spell_cast( Character &who, player_activity job )
{
    if( who.activity || !get_creature_tracker().continuous_projection() || modal_input_interrupted() ) {
        return false;
    }
    job.placement = who.pos_abs();
    job.str_values = { "realtime_cast", job.targets.empty() || !job.targets.front() ?
                       std::string() : job.targets.front()->typeId().str() };
    if( job.coords.size() == 1 && ( !job.targets.empty() || ( job.coords.front() != job.placement &&
        ( guest_at( job.placement ) == &who || guest_at( job.coords.front() ) ) ) ) ) {
        if( job.targets.empty() ) {
            if( const bionic *source = casting_implant( who, job.coords.front() ) ) {
                job.str_values[1] = std::to_string( source->get_uid() );
            }
        }
        const auto *target = get_creature_tracker().creature_at( job.coords.front() );
        if( target ) {
            job.str_values.push_back( std::to_string( target->realtime_entity_id() ) );
        } else {
            const auto &here = get_map();
            if( !here.inbounds( job.coords.front() ) ) {
                return false;
            }
            job.str_values.push_back( spell_ground_key( here, here.get_bub( job.coords.front() ) ) );
        }
    }
    if( !valid_spell_cast( who, job ) ) {
        who.add_msg_if_player( m_info, _( "You cannot cast spells at this moment." ) );
        return false;
    }
    who.assign_activity( job );
    return true;
}

bool realtime::peer_self_spell( const spell &sp )
{
    return !sp.has_flag( spell_flag::RANDOM_TARGET ) &&
           sp.is_valid_target( spell_target::self ) && supported_peer_spell( sp ) &&
           ( peer_support_spell( sp ) || sp.id()->effect_name == "pain_split" );
}

bool realtime::peer_personal_spell( const spell &sp )
{
    if( peer_self_spell( sp ) ) {
        return true;
    }
    if( sp.get_src().str() != "magiclysm" || sp.has_flag( spell_flag::RANDOM_TARGET ) ||
        sp.has_flag( spell_flag::SWAP_POS ) || !supported_peer_spell( sp ) ) {
        return false;
    }
    auto targets = sp.id()->valid_targets;
    const bool self = targets.test( spell_target::self );
    const bool automatic = targets.test( spell_target::none );
    targets.reset( spell_target::self ).reset( spell_target::none );
    if( targets.any() || ( !self && !automatic ) ) {
        return false;
    }
    if( automatic && !self && sp.id().str() == "acid_resistance_greater" ) {
        return sp.effect() == "attack" && sp.effect_data() == "effect_acid_res_aura_greater";
    }
    if( self && !automatic && sp.id().str() == "translocate_self" ) {
        return sp.effect() == "translocate";
    }
    if( self && !automatic && peer_spell_script( sp ) ) {
        // Scripts were checked when loaded and are bound to this spell ID.
        // Hostile scripts must never be reclassified by a targeting override.
        const std::string id = sp.id().str();
        return id == "animist_slow_food_rotting_spell" || id == "biomancer_giant_growth" ||
               id == "crystallize_mana" || id == "demonic_possession" ||
               id == "druid_create_temporary_spring" || id == "druid_disinfectant" ||
               id == "druid_renew_forest_spell" || id == "druid_summon_brambles" ||
               id == "druid_turn_tree_into_treant" || id == "druid_wood_living_tree_spell" ||
               id == "dust_reborn" || id == "earthshaper_diggable_teleport" ||
               id == "earthshaper_granite_aegis" || id == "earthshaper_repair_metal_stone" ||
               id == "earthshaper_reveal_world_map" || id == "earthshaper_sleep_in_earth" ||
               id == "eshaper_spawn_tools" || id == "goblin_tame_warg_spell" ||
               id == "kelvinist_heat_food" || id == "magus_diamond_imbuement" ||
               id == "summon_undead" || id == "summon_undead_swarm" ||
               id == "technomancer_create_ups_connection" ||
               id.find( "mana_upgrade_" ) == 0 || id == "magus_teleport_mark" ||
               id == "magus_word_of_recall" || id == "druid_goodberry" ||
               id == "druid_raven_form_fly_upward" || id == "forge_teleport" ||
               id == "forge_return_teleport" || id == "mana_leech_unlock" ||
               id == "mag_open_beetle_ball_large" ||
               id == "stormshaper_cloak_frog_transform" ||
               id == "biomancer_slow_bleeding" || id == "earthshaper_danger_sense" ||
               id == "biomancer_get_more_blood" || id == "druid_natures_commune" ||
               id == "animist_spirit_walking" || id == "burning_trail" ||
               id == "classless_clean_clothing_and_self" || id == "druid_whisper_leaves" ||
               id == "soul_afterburner" || id == "technomancer_conjure_ups" ||
               id == "druid_healing" || id == "druid_traverse_the_wilds";
    }
    if( sp.id()->effect_name == "short_range_teleport" ) {
        // Phase Door rolls its destination only when the native effect runs.
        return automatic && !sp.has_flag( spell_flag::TARGET_TELEPORT ) &&
               !sp.has_flag( spell_flag::UNSAFE_TELEPORT );
    }
    if( sp.id()->effect_name == "spawn_item" ) {
        // Native item creation equips or stores the result on the character
        // at the caster's tile. Never redirect it to the hosting avatar.
        if( sp.has_flag( spell_flag::SPAWN_GROUP ) ) {
            return self && !automatic && sp.id().str() == "mag_summon_mushrooms" &&
                   sp.effect_data() == "mushroom_collection" && sp.id()->additional_spells.empty();
        }
        return itype_id( sp.effect_data() ).is_valid();
    }
    if( self && !automatic && sp.id().str() == "stormshaper_cloak_of_fog" ) {
        return sp.effect() == "attack" && sp.id()->field &&
               sp.id()->field->id().str() == "fd_obscuring_fog";
    }
    if( !self || automatic || sp.id()->effect_name != "attack" || sp.id()->field ) {
        return false;
    }
    if( sp.effect_data().empty() ) {
        // These restorative attacks use native negative damage, not a status ID.
        return sp.id().str() == "stormshaper_cloak_of_frog" ||
               sp.id().str() == "druid_healing_herb" || sp.id().str() == "biotek_healing" ||
               sp.id().str() == "cleansingflame_hermes_heal";
    }
    return efftype_id( sp.effect_data() ).is_valid();
}

bool realtime::peer_recall_available( const Character &who, const spell &sp )
{
    if( sp.id().str() != "magus_word_of_recall" ) {
        return true;
    }
    const auto *mark = who.maybe_get_value( "magus_teleport_mark" );
    if( !mark || !mark->is_tripoint() ) {
        return false;
    }
    const auto p = mark->tripoint();
    return p.z() >= -OVERMAP_DEPTH && p.z() <= OVERMAP_HEIGHT &&
           std::abs( static_cast<double>( p.x() ) ) < 1e9 &&
           std::abs( static_cast<double>( p.y() ) ) < 1e9;
}

int realtime::ui_spell_range( Character &who, const spell &sp )
{
    int result = sp.range( who );
    if( sp.id().str() == "druid_summon_brambles" ) {
        for( const auto &child : { "druid_summon_brambles_arc", "druid_summon_brambles_line" } ) {
            const spell branch{ spell_id( child ) };
            if( branch.is_valid() ) {
                result = std::max( result, branch.range( who ) );
            }
        }
    } else if( sp.id().str() == "earthshaper_diggable_teleport" ) {
        return earth_gate_distance( who );
    } else if( script_aim( sp.id().str() ) ) {
        return 1;
    }
    return result;
}

bool realtime::valid_script_tile( Character &who, const spell &sp, const tripoint_abs_ms &tile )
{
    map &here = get_map();
    if( sp.get_src().str() != "magiclysm" || !here.inbounds( tile ) || tile.z() != who.posz() ||
        tile == who.pos_abs() || !who.sees( here, here.get_bub( tile ) ) ) {
        return false;
    }
    const auto p = here.get_bub( tile );
    const std::string id = sp.id().str();
    if( id == "druid_summon_brambles" ) {
        for( const auto &child : { "druid_summon_brambles_arc", "druid_summon_brambles_line" } ) {
            const spell sub{ spell_id( child ) };
            if( sub.is_target_in_range( who, p ) && sub.is_valid_target( who, p ) &&
                peer_spell_area_valid( who, sub, p ) ) {
                return true;
            }
        }
        return false;
    }
    if( id == "earthshaper_diggable_teleport" ) {
        // Evaluate the original proficiency formula before charging for the cast.
        return in_earth_gate_range( who, tile ) &&
               here.has_flag( ter_furn_flag::TFLAG_DIGGABLE, who.pos_bub() ) &&
               here.has_flag( ter_furn_flag::TFLAG_DIGGABLE, p ) && !here.veh_at( p ) &&
               !get_creature_tracker().creature_at( p ) && here.passable( p );
    }
    if( square_dist( tile, who.pos_abs() ) != 1 ) {
        return false;
    }
    if( id == "goblin_tame_warg_spell" ) {
        return get_creature_tracker().creature_at<monster>( p ) != nullptr;
    }
    return !here.veh_at( p ) && !get_creature_tracker().creature_at( p ) &&
           ( ( id == "druid_create_temporary_spring" && here.has_flag( ter_furn_flag::TFLAG_DIGGABLE, p ) ) ||
             ( id == "druid_wood_living_tree_spell" && here.has_flag( ter_furn_flag::TFLAG_TREE, p ) ) );
}

static bool targets_only_caster( const spell &sp )
{
    auto targets = sp.id()->valid_targets;
    return targets.test( spell_target::self ) && !targets.reset( spell_target::self ).any();
}

bool realtime::magic_injection( const item &dose )
{
    if( dose.typeId().str() != "mana_infused_blood" || !dose.is_medication() ||
        dose.get_comestible()->tool != itype_id( "syringe" ) || !dose.has_flag( flag_NO_INGEST ) ||
        !dose.made_of( phase_id::LIQUID ) || dose.type->use_methods.size() != 1 ||
        dose.has_flag( flag_USE_PLAYER_ENERGY ) ) {
        return false;
    }
    const auto *use = dose.type->get_use( "cast_spell" );
    const auto *method = use ? dynamic_cast<const cast_spell_actor *>( use->get_actor_ptr() ) : nullptr;
    if( !method || !method->no_fail || method->need_worn || method->need_wielding ||
        method->spell_level != 0 || method->item_spell.str() != "mana_doping" ||
        !method->item_spell.is_valid() ) {
        return false;
    }
    const spell sp( method->item_spell );
    const auto &effects = sp.id()->additional_spells;
    return sp.get_src().str() == "magiclysm" && !sp.has_components() && targets_only_caster( sp ) &&
           sp.effect() == "recover_energy" && sp.effect_data() == "PAIN" &&
           effects.size() == 1 && effects.front().id.str() == "potion_recover_mana" &&
           effects.front().id.is_valid();
}

// Drinks use the ordinary consumption activity. Starting ACT_SPELLCASTING
// from eat() would replace that activity and leave a second dose to pay for.
bool realtime::personal_magic_food( const item &food )
{
    if( !food.is_food() || food.type->use_methods.size() != 1 ||
        !food.get_comestible()->tool.is_null() || food.has_flag( flag_USE_PLAYER_ENERGY ) ) {
        return false;
    }
    const auto *use = food.type->get_use( "cast_spell" );
    const auto *method = use ? dynamic_cast<const cast_spell_actor *>( use->get_actor_ptr() ) : nullptr;
    if( !method || !method->no_fail || method->spell_level < 0 || method->need_worn ||
        method->need_wielding || !method->item_spell.is_valid() ) {
        return false;
    }
    const spell sp( method->item_spell );
    if( sp.get_src().str() != "magiclysm" || sp.has_components() ) {
        return false;
    }
    // These two native flasks have no manual destination. One reveals
    // terrain around the drinker, the other rolls a destination on use.
    if( food.typeId().str() == sp.id().str() && sp.id()->additional_spells.empty() ) {
        if( sp.id().str() == "flask_clairvoyance" ) {
            return sp.effect() == "attack" && sp.id()->field && sp.id()->field->id().str() == "fd_clairvoyant";
        }
        if( sp.id().str() == "flask_teleport_rand" ) {
            return sp.effect() == "short_range_teleport" && sp.has_flag( spell_flag::RANDOM_TARGET ) &&
                   !sp.has_flag( spell_flag::TARGET_TELEPORT ) && !sp.has_flag( spell_flag::UNSAFE_TELEPORT );
        }
    }
    if( sp.id()->field || sp.has_flag( spell_flag::RANDOM_TARGET ) || sp.has_flag( spell_flag::SWAP_POS ) ||
        !targets_only_caster( sp ) ) {
        return false;
    }
    if( sp.effect() == "short_range_teleport" ) {
        return sp.id().str() == "sojourners_palm_spell" && !sp.has_flag( spell_flag::TARGET_TELEPORT ) &&
               !sp.has_flag( spell_flag::UNSAFE_TELEPORT ) && sp.id()->additional_spells.empty();
    }
    if( sp.effect() == "attack" && sp.effect_data().empty() ) {
        // These drinks deliberately apply the native healing AND its penalties
        // to the same tile. Never allow an arbitrary child targeting script.
        if( sp.id().str() == "twisted_restore" || sp.id().str() == "twisted_restore_improved" ) {
            return std::all_of( sp.id()->additional_spells.begin(), sp.id()->additional_spells.end(),
            []( const fake_spell &child ) {
                return child.id.is_valid() && ( child.id.str() == "light_healing" ||
                                                child.id.str() == "pain_damage" || child.id.str() == "stamina_damage" );
            } );
        }
        return sp.id().str() == "flask_regeneration_effect" && sp.id()->additional_spells.empty();
    }
    return peer_personal_spell( sp ) && ( sp.effect() == "attack" || sp.effect() == "morale" ||
                                         sp.effect() == "spawn_item" ||
                                         ( sp.effect() == "recover_energy" && sp.effect_data() == "MANA" ) );
}

bool realtime::peer_magic_item( const Character &who, const item_location &source )
{
    if( !source || !source.held_by( who ) || source->is_broken() || source->is_comestible() ||
        !source->is_owned_by( who, true ) || !realtime_transfer_reachable( source, who, 0 ) ) {
        return false;
    }
    static const std::map<std::string, std::string> items = {
        { "mag_wildwood_beetle_ball", "mag_summon_mushrooms" },
        { "mag_large_wildwood_beetle_ball", "mag_open_beetle_ball_large" },
        { "forge_warp_scroll", "forge_teleport" },
        { "forge_return_warp_scroll", "forge_return_teleport" },
        { "mana_leech_unlock_scroll", "mana_leech_unlock" }
    };
    const auto *use = source->type->get_use( "cast_spell" );
    const auto *method = use ? dynamic_cast<const cast_spell_actor *>( use->get_actor_ptr() ) : nullptr;
    const auto found = items.find( source->typeId().str() );
    const bool explicit_item = found != items.end();
    if( !method || !method->item_spell.is_valid() || !method->no_fail || method->spell_level < 0 ||
        ( method->need_worn && !who.is_worn( *source ) ) ||
        ( method->need_wielding && !who.is_wielding( *source ) ) ||
        source->has_flag( flag_USE_PLAYER_ENERGY ) || !source->ammo_sufficient( &who, "cast_spell" ) ) {
        return false;
    }
    if( explicit_item && ( method->item_spell.str() != found->second || method->spell_level != 1 ) ) {
        return false;
    }
    const spell sp( method->item_spell );
    // The mask grants the spell level and mana cost, but invisibility still
    // consumes the caster's glass shard through the normal payment offer.
    const bool mask = source->typeId().str() == "mmask_disappearance" && method->need_worn &&
                      method->spell_level == 15 && sp.id().str() == "invisibility";
    if( sp.get_src().str() != "magiclysm" || ( sp.has_components() && !mask ) ) {
        return false;
    }
    if( method->need_worn ) {
        const std::string type = source->typeId().str();
        const auto &children = sp.id()->additional_spells;
        if( type == "mboots_escape" && sp.id().str() == "magus_escape" ) {
            return sp.is_valid_target( spell_target::none ) && peer_personal_spell( sp );
        }
        if( type == "super_hot_bracelet" && sp.id().str() == "super_hot_spell" ) {
            return targets_only_caster( sp ) && sp.effect() == "mod_moves" && children.empty();
        }
        if( type == "missile_volley_bracelet" && sp.id().str() == "missile_volley" ) {
            return targets_only_caster( sp ) && sp.has_flag( spell_flag::WONDER ) &&
                   children.size() == 1 && children.front().id.is_valid() &&
                   random_followup( sp, spell( children.front().id ) );
        }
        if( type == "magic_knife_bag" && sp.id().str() == "conj_mag_throw_blade_group" ) {
            return targets_only_caster( sp ) && sp.has_flag( spell_flag::WONDER ) &&
                   !children.empty() && std::all_of( children.begin(), children.end(), []( const fake_spell &entry ) {
                if( !entry.id.is_valid() ) {
                    return false;
                }
                const spell blade( entry.id );
                return blade.get_src().str() == "magiclysm" && targets_only_caster( blade ) &&
                       blade.effect() == "spawn_item" && entry.id->additional_spells.empty() &&
                       itype_id( blade.effect_data() ).is_valid();
            } );
        }
    }
    // Scripted activations require the audited item/spell pair above.
    if( !explicit_item && ( peer_spell_script( sp ) || sp.id()->field ||
                            !targets_only_caster( sp ) || script_aim( sp.id().str() ) ) ) {
        return false;
    }
    return peer_personal_spell( sp ) && sp.is_valid_target( spell_target::self );
}

bool realtime::valid_peer_cast( Character &who, const player_activity &job )
{
    if( !valid_spell_cast( who, job ) ||
        who.is_mounted() || who.is_underwater() || who.is_hauling() ) {
        return false;
    }
    if( !job.targets.empty() ) {
        // The live item, level, flags and remaining charges are bound by valid_spell_cast.
        return guest_at( who.pos_abs() ) == &who && job.coord_set.empty() &&
               ( !job.coords.empty() || peer_magic_item( who, job.targets.front() ) );
    }
    if( job.values.front() >= 0 ) {
        return job.str_values.size() == 3; // Validated implant cast above.
    }
    const spell &sp = who.magic->get_spell( spell_id( job.name ) );
    if( !sp.can_cast( who ) || !who.magic->has_enough_energy( who, sp ) ) {
        return false;
    }
    if( script_aim( job.name ) && ( job.coord_set.size() != 1 ||
        !valid_script_tile( who, sp, *job.coord_set.begin() ) ) ) {
        return false;
    }
    if( job.str_values.size() == 2 && guest_at( who.pos_abs() ) == &who &&
        peer_centered_spell( who, sp ) ) {
        // A ranged spell may only target the caster by explicit choice. A
        // zero-range spell uses select_target's native automatic centre.
        const bool automatic = sp.range( who ) <= 0 || sp.is_valid_target( spell_target::none );
        if( get_creature_tracker().creature_at( who.pos_bub() ) != &who ||
            ( automatic ? !job.coords.empty() :
              job.coords.size() != 1 || job.coords.front() != who.pos_abs() ||
              !sp.is_valid_target( who, who.pos_bub() ) ) ) {
            return false;
        }
        return sp.has_flag( spell_flag::RANDOM_AOE ) ||
               ( job.moves_left != 0 && job.moves_left != job.moves_total ) ||
               peer_spell_area_valid( who, sp, who.pos_bub() );
    }
    if( job.coords.empty() ) {
        return guest_at( who.pos_abs() ) == &who &&
               ( ( !who.is_blind() && peer_random_spell( sp ) ) ||
                 ( sp.is_valid_target( spell_target::none ) && peer_personal_spell( sp ) &&
                   get_creature_tracker().creature_at( who.pos_bub() ) == &who ) );
    }
    return job.str_values.size() == 3 ||
           ( job.coords.front() == who.pos_abs() && peer_personal_spell( sp ) &&
             peer_recall_available( who, sp ) &&
             sp.is_valid_target( who, who.pos_bub() ) );
}

bool realtime::spell_cast_ready( const player_activity &job )
{
    return job.id() == ACT_SPELLCASTING && job.moves_left == 0;
}

namespace
{
// A cable is bound to an installed socket, not to whatever vehicle occupies
// that tile when the player eventually replies. Keep all identifiers local.
bool inspect_spell_circuit( const Character &who, const item &tool, realtime::spell_circuit &grid )
{
    if( !veh_utils::valid_power_link( who, tool ) ) {
        return false;
    }
    const auto &end = tool.link();
    grid.socket = { end.realtime_chassis, end.realtime_socket };
    // A relay without a battery still controls access to the power source.
    // Validate both ends so a severed cable cannot create a one-way network
    // in which two tools would see different subsets of the same batteries.
    using part_id = realtime::spell_circuit::part;
    using span = std::pair<tripoint_abs_ms, tripoint_abs_ms>;
    struct cable_end {
        part_id part;
        tripoint_abs_ms origin;
        tripoint_abs_ms destination;
    };
    std::map<span, cable_end> ends;
    std::map<vpart_reference, float> batteries;
    for( const auto &[car, loss] : end.t_veh->search_connected_vehicles( get_map() ) ) {
        if( !car->realtime_entity_id || car->is_locked || !car->is_owned_by( who, true ) ||
            !realtime::vehicle_stationary_for_work( *car ) || !std::isfinite( loss ) || loss < 0 ) {
            return false;
        }
        std::vector<int> parts;
        for( const int index : car->loose_parts ) {
            if( car->part( index ).info().has_flag( VPFLAG_POWER_TRANSFER ) ) {
                parts.push_back( index );
            }
        }
        const auto cable_count = parts.size();
        for( const int index : car->batteries ) {
            if( !car->part( index ).is_fake ) {
                parts.push_back( index );
            }
        }
        if( !realtime::ensure_part_identities( *car, parts ) ) {
            return false;
        }
        for( size_t i = 0; i < parts.size(); ++i ) {
            const auto &part = car->part( parts[i] );
            if( !part.is_available() ) {
                return false;
            }
            const part_id key{ car->realtime_entity_id, part.realtime_part_id };
            if( i < cable_count ) {
                const span cable{ car->pos_abs() + car->coord_translate( part.mount ), part.target.first };
                const cable_end terminal{ key, car->pos_abs(), part.target.second };
                if( !ends.emplace( cable, terminal ).second ) {
                    return false;
                }
                continue;
            }
            if( part.ammo_capacity( ammo_battery ) <= 0 || !grid.batteries.emplace( key, loss ).second ) {
                return false;
            }
            batteries.emplace( vpart_reference( *car, parts[i] ), loss );
            grid.charge += part.ammo_remaining();
        }
    }
    for( const auto &[cable, terminal] : ends ) {
        const auto peer = ends.find( { cable.second, cable.first } );
        if( peer == ends.end() || peer->second.origin != terminal.destination ||
            peer->second.part.first == terminal.part.first ||
            !grid.cables.emplace( terminal.part, peer->second.part ).second ) {
            return false;
        }
    }
    if( grid.charge <= 0 ) {
        return false;
    }
    grid.loss = veh_utils::weighted_power_loss( batteries );
    return std::isfinite( grid.loss ) && grid.loss >= 0 && grid.loss < 1;
}

// Reserve before consuming anything. A spell can require multiple tools that
// share one battery, or draw its own cost from the same bionic power supply.
struct spell_power_budget {
    units::energy bionic;
    units::energy batteries;
    std::unordered_set<const item *> counted;
    std::unordered_map<item *, int> remaining;
    std::map<realtime::spell_circuit::part, std::int64_t> reserved;
    std::vector<std::pair<item_location, int>> draws;

    explicit spell_power_budget( const Character &who ) :
        bionic( who.get_power_level() ), batteries( 0_kJ ) {}

    bool reserve( const realtime::spell_option &row, int need ) {
        // Match item::ammo_consume: cable first, then internal charges,
        // followed by adapters. Do not count shared power once per tool.
        item_location ups_tool;
        item_location bionic_tool;
        for( size_t i = 0; i < row.sources.size(); ++i ) {
            item_location loc = row.sources[i];
            if( !loc ) {
                return false;
            }
            if( row.ups && loc->has_flag( flag_IS_UPS ) && counted.insert( loc.get_item() ).second ) {
                batteries += units::from_kilojoule( static_cast<std::int64_t>( loc->ammo_remaining() ) );
            }
            if( loc->typeId().str() != row.id ) {
                continue;
            }
            if( loc->has_flag( flag_USES_NEARBY_AMMO ) ) {
                return false; // This tool uses nearby materials before external power.
            }
            if( const auto it = row.circuits.find( i ); it != row.circuits.end() ) {
                const auto &grid = it->second;
                // All sockets on the same grid see the same batteries. Budget
                // for the largest possible native rounding loss per discharge.
                std::int64_t used = 0;
                for( const auto &cell : grid.batteries ) {
                    used = std::max( used, reserved[cell.first] );
                }
                const auto capacity = std::max<std::int64_t>( 0, grid.charge - used );
                const int take = static_cast<int>( std::min<double>( need, capacity / ( 1 + grid.loss ) ) );
                if( take > 0 ) {
                    const auto debit = take + static_cast<std::int64_t>( std::ceil( take * grid.loss ) );
                    for( const auto &cell : grid.batteries ) {
                        reserved[cell.first] = used + debit;
                    }
                    draws.emplace_back( loc, take );
                    need -= take;
                }
                if( !need ) {
                    return true;
                }
            }
            if( loc->has_flag( flag_USE_UPS ) ) {
                ups_tool = loc;
            }
            if( loc->has_flag( flag_USES_BIONIC_POWER ) ) {
                bionic_tool = loc;
            }
            int &left = remaining.try_emplace( loc.get_item(), loc->ammo_remaining() ).first->second;
            const int take = std::min( left, need );
            if( take > 0 ) {
                draws.emplace_back( loc, take );
                left -= take;
                need -= take;
            }
            if( !need ) {
                return true;
            }
        }
        // An UPS adapter and a bionic adapter can be on different copies of
        // the same tool. Charge each through the matching original device.
        if( ups_tool ) {
            // Match Character::consume_ups, which draws bionic energy first.
            const auto available = batteries + ( row.ups_from_bionics ? bionic : 0_kJ );
            const int take = std::min( need, static_cast<int>( units::to_kilojoule( available ) ) );
            if( take > 0 ) {
                auto cost = units::from_kilojoule( static_cast<std::int64_t>( take ) );
                if( row.ups_from_bionics ) {
                    const auto draw = std::min( cost, bionic );
                    cost -= draw;
                    bionic -= draw;
                }
                batteries -= cost;
                draws.emplace_back( ups_tool, take );
                need -= take;
            }
        }
        if( need > 0 ) {
            const auto cost = units::from_kilojoule( static_cast<std::int64_t>( need ) );
            if( !bionic_tool || cost > bionic ) {
                return false;
            }
            bionic -= cost;
            draws.emplace_back( bionic_tool, need );
        }
        return true;
    }
};

struct peer_payment {
    realtime::spell_choice decision;
    std::optional<bodypart_id> part;
    int cost = 0;
    int failure_cost = 0;
    std::vector<size_t> items;
    std::vector<size_t> tools;
    std::set<size_t> powered;
    std::vector<std::pair<item_location, int>> draws;
};
} // namespace

static void resolve_spell_cast( player_activity *act, Character *you, const peer_payment *paid,
                                realtime::spell_choice *choice, const realtime::spell_picker &pick );

namespace
{
std::vector<int> local_spell_menu( Character &who, const realtime::spell_group &group,
                                  const std::string &title );
} // namespace

static bool finish_live_cast( Character &who, const peer_payment *paid,
                              const realtime::spell_picker &pick = local_spell_menu )
{
    using namespace realtime;
    if( !spell_cast_ready( who.activity ) || !get_creature_tracker().continuous_projection() ) {
        return false;
    }
    if( !follow_spell_monster( who ) || !valid_spell_cast( who, who.activity ) || modal_input_interrupted() ) {
        who.cancel_activity();
        return false;
    }
    // Even while the host has a live menu open, a remote cast must wait
    // for the owning peer to reply. A reply is never saved on the activity.
    if( !paid && guest_at( who.pos_abs() ) == &who &&
        ( !who.activity.targets.empty() ? ( !valid_peer_cast( who, who.activity ) ||
                                             needs_spell_payment( spell( spell_id( who.activity.name ) ) ) ) :
          who.activity.values.front() != -1 ? !valid_peer_cast( who, who.activity ) :
          needs_spell_payment( who.magic->get_spell( spell_id( who.activity.name ) ) ) ) ) {
        return false;
    }
    if( !paid && !live_menu_active() ) {
        // A headless caller may resolve an automatic or preselected target.
        // Never launch a target, component or body-part picker on that path.
        const player_activity &pending = who.activity;
        const spell_id id( pending.name );
        spell preview = pending.values[0] == -1 ? who.magic->get_spell( id ) : spell( id );
        if( pending.values[0] != -1 ) {
            preview.set_level( who, pending.values[0] );
        }
        if( ( preview.has_components() && guest_at( who.pos_abs() ) != &who ) ||
            ( pending.values[2] && preview.energy_source() == magic_energy_type::hp ) ||
            ( pending.coords.empty() && preview.range( who ) > 0 &&
              !preview.is_valid_target( spell_target::none ) && !preview.has_flag( spell_flag::RANDOM_TARGET ) ) ) {
            return false;
        }
    }
    // Claim exactly once, before a nested input loop can advance another tick.
    player_activity job = std::exchange( who.activity, player_activity() );
    {
        scoped_menu_target guard( [&] {
            // Scripted effects can start their own activity after the commitment.
            return job.is_null() || ( !who.activity && valid_spell_cast( who, job ) );
        } );
        spell_choice choice = paid ? paid->decision : spell_choice{};
        choice.owner = &who;
        choice.spell_name = job.name;
        choice.remote = guest_at( who.pos_abs() ) == &who;
        if( script_aim( job.name ) && job.coord_set.size() == 1 ) {
            choice.tile = *job.coord_set.begin();
        }
        struct choice_scope {
            const spell_choice *previous;
            ~choice_scope() {
                current_spell_choice = previous;
            }
        } reset{ std::exchange( current_spell_choice, &choice ) };
        resolve_spell_cast( &job, &who, paid, &choice, pick );
    }
    // This detached activity bypasses player_activity::do_turn. A failed roll
    // is a completed attempt, while backing out of a picker is a cancellation.
    if( job.is_null() ) {
        get_event_bus().send<event_type::character_finished_activity>( who.getID(), ACT_SPELLCASTING, false );
        return true;
    }
    job.canceled( who );
    return false;
}

void realtime::finish_local_spell_cast( Character &who, const spell_picker &pick )
{
    if( &who == &get_avatar() && pick && live_menu_active() ) {
        finish_live_cast( who, nullptr, pick );
    }
}

void realtime::finish_spell_cast( Character &who )
{
    finish_live_cast( who, nullptr );
}

namespace
{
// The regular live crafting selectors reject ambiguous choices inside a tick.
// Here the player can choose alternatives before any materials are spent.
template<typename Comp, typename Select>
std::optional<Comp> choose_spell_material( const std::vector<Comp> &alternatives, Select select )
{
    std::vector<std::pair<Comp, std::string>> options;
    for( const auto &entry : alternatives ) {
        const auto choice = select( entry );
        if( choice.use_from != usage_from::cancel ) {
            options.emplace_back( entry, choice.nname() );
        }
    }
    if( options.empty() ) {
        return std::nullopt;
    }
    if( options.size() == 1 ) {
        return options.front().first;
    }
    uilist menu;
    for( size_t i = 0; i < options.size(); ++i ) {
        menu.addentry( static_cast<int>( i ), true, MENU_AUTOASSIGN, options[i].second );
    }
    menu.query();
    if( realtime::modal_input_interrupted() || menu.ret < 0 ||
        static_cast<size_t>( menu.ret ) >= options.size() ) {
        return std::nullopt;
    }
    return options[menu.ret].first;
}

static comp_selection<item_comp> spell_material( Character &who, const item_comp &entry )
{
    inventory nearby;
    nearby.form_from_map( who.pos_bub(), 0, &who, true, false );
    return who.select_item_component( { entry }, 1, nearby, true );
}

static comp_selection<tool_comp> spell_material( Character &who, const tool_comp &entry )
{
    inventory nearby;
    nearby.form_from_map( who.pos_bub(), 0, &who, true, false );
    auto choice = who.select_tool_component( { entry }, 1, nearby, true );
    if( choice.use_from == usage_from::cancel ) {
        // A second copy on the floor may make the same tool ambiguous.
        inventory empty;
        choice = who.select_tool_component( { entry }, 1, empty, true );
    }
    return choice;
}

struct cast_payment {
    std::vector<comp_selection<item_comp>> items;
    std::vector<comp_selection<tool_comp>> tools;
    std::optional<bodypart_id> part;
    int energy = 0;
    int failure_cost = 0;

    bool prepare( Character &who, const spell &casting, bool pay_energy, const peer_payment *paid ) {
        if( !part && pay_energy && casting.energy_source() == magic_energy_type::hp ) {
            energy = casting.energy_cost( who );
            part = paid ? paid->part : realtime::choose_blood_source( who, energy );
            if( !part ) {
                return false;
            }
        }
        if( !casting.has_components() ) {
            return true;
        }
        const auto &needs = casting.components();
        requirement_data::alter_item_comp_vector chosen_items;
        requirement_data::alter_tool_comp_vector chosen_tools;
        const auto choose_item = [&]( const item_comp &entry ) {
            return spell_material( who, entry );
        };
        const auto choose_tool = [&]( const tool_comp &entry ) {
            return spell_material( who, entry );
        };
        if( paid && ( paid->items.size() != needs.get_components().size() ||
                      paid->tools.size() != needs.get_tools().size() ) ) {
            return false;
        }
        for( const auto &group : needs.get_components() ) {
            if( paid ) {
                const auto selected = paid->items[chosen_items.size()];
                if( selected >= group.size() ) {
                    return false;
                }
                chosen_items.push_back( { group[selected] } );
            } else {
                const auto choice = choose_spell_material( group, choose_item );
                if( !choice ) {
                    return false;
                }
                chosen_items.push_back( { *choice } );
            }
        }
        for( const auto &group : needs.get_tools() ) {
            if( paid ) {
                const auto selected = paid->tools[chosen_tools.size()];
                if( selected >= group.size() ) {
                    return false;
                }
                chosen_tools.push_back( { group[selected] } );
            } else {
                const auto choice = choose_spell_material( group, choose_tool );
                if( !choice ) {
                    return false;
                }
                chosen_tools.push_back( { *choice } );
            }
        }
        // Rebuild the selected recipe after the last live prompt. Items may
        // have disappeared while another component was being selected.
        who.invalidate_crafting_inventory();
        const requirement_data chosen( chosen_tools, needs.get_qualities(), chosen_items );
        if( !chosen.can_make_with_inventory( who.crafting_inventory( who.pos_bub(), 0, false ),
                                            return_true<item> ) ) {
            return false;
        }
        for( const auto &group : chosen_items ) {
            items.push_back( choose_item( group.front() ) );
            if( items.back().use_from == usage_from::cancel ) {
                return false;
            }
        }
        for( size_t i = 0; i < chosen_tools.size(); ++i ) {
            if( paid && paid->powered.count( i ) ) {
                continue; // Already bound to specific tools by the server.
            }
            tools.push_back( choose_tool( chosen_tools[i].front() ) );
            if( tools.back().use_from == usage_from::cancel ) {
                return false;
            }
        }
        return true;
    }

    void pay( Character &who, const spell &casting, bool success ) const {
        if( !part ) {
            casting.consume_spell_cost( who, success );
            return;
        }
        const int cost = success ? energy : failure_cost;
        who.mod_part_hp_cur( *part, -cost );
        who.mod_pain( std::max( 1, cost / 3 ) );
    }
};
} // namespace

namespace
{
realtime::spell_group blood_options( Character &who, const spell &sp )
{
    using namespace realtime;
    const int cost = sp.energy_cost( who );
    const int failure = static_cast<int>( cost * sp.get_failure_cost_percent( who ) );
    spell_group parts{ "hp", {} };
    for( const auto &bp : who.get_all_body_parts( get_body_part_flags::only_main ) ) {
        const int current = who.get_part_hp_cur( bp );
        if( cost >= 0 && failure >= 0 && current > std::max( cost, failure ) ) {
            parts.options.push_back( { bp.id().str(), cost, failure, current, 0, {} } );
        }
    }
    return parts;
}

std::optional<realtime::spell_group> script_options( Character &who, const player_activity &job,
        bool remote )
{
    using namespace realtime;
    const auto &name = job.name;
    static const std::map<std::string, std::string> item_choices = {
        { "animist_slow_food_rotting_spell", "EOC_ANIMIST_SLOW_FOOD_ROTTING_SPELL_ITEM" },
        { "earthshaper_repair_metal_stone", "EOC_EARTHSHAPER_REPAIR_METAL_STONE_ITEM" },
        { "kelvinist_heat_food", "EOC_KELVINIST_HEAT_FOOD_SPELL_ITEM" },
        { "magus_diamond_imbuement", "EOC_MAGUS_DIAMOND_IMBUEMENT_ITEM" },
        { "technomancer_create_ups_connection", "EOC_TECHNOMANCER_POWER_LINKAGE_ITEM" }
    };
    const auto filter = item_choices.find( name );
    if( filter != item_choices.end() ) {
        spell_group group{ name == "animist_slow_food_rotting_spell" ? "food" : "subject", {} };
        const auto items = spell_item_options( who, filter->second );
        // The rot ward consumes edible herbs. Reserve the mandatory carried
        // ingredients first, so the picker cannot offer the very same units.
        std::map<itype_id, int> reserved;
        if( group.kind == "food" ) {
            const spell casting{ spell_id( name ) };
            for( const auto &options : casting.components().get_components() ) {
                if( options.size() == 1 && spell_material( who, options.front() ).use_from == usage_from::player ) {
                    reserved[options.front().type] += std::abs( options.front().count );
                }
            }
        }
        for( const auto &loc : items ) {
            const auto needed = reserved.find( loc->typeId() );
            if( needed != reserved.end() && needed->second > 0 ) {
                needed->second -= loc->count();
                continue;
            }
            if( remote && group.options.size() == spell_picker_limit ) {
                break;
            }
            group.options.push_back( { utf8_truncate( remove_color_tags( loc->tname() ), 36 ),
                                       0, 0, 0, 0, { loc } } );
        }
        return group;
    } else if( name == "eshaper_spawn_tools" || name == "druid_summon_brambles" ||
               name == "mag_open_beetle_ball_large" ) {
        spell_group group{ "branch", {} };
        const std::vector<std::string> choices = name == "eshaper_spawn_tools" ?
                std::vector<std::string>{ "eshaper_spawn_hammer", "eshaper_spawn_pickaxe", "eshaper_spawn_axe",
                                         "eshaper_spawn_knife", "eshaper_spawn_shovel" } :
                name == "druid_summon_brambles" ?
                std::vector<std::string>{ "druid_summon_brambles_arc", "druid_summon_brambles_line" } :
                std::vector<std::string>{ "EOC_CALL_STAG_BEETLE", "EOC_CALL_FORAGING_BEETLES" };
        for( size_t i = 0; i < choices.size(); ++i ) {
            if( name == "mag_open_beetle_ball_large" ) {
                group.options.push_back( { choices[i] == "EOC_CALL_STAG_BEETLE" ?
                                           fp3d_ui::text( "Call stag beetle for riding", "召唤骑乘甲虫" ) :
                                           fp3d_ui::text( "Call beetles for foraging", "召唤觅食甲虫" ),
                                           0, 0, 0, i, {} } );
                continue;
            }
            const spell child{ spell_id( choices[i] ) };
            if( name == "druid_summon_brambles" && ( remote || !job.coord_set.empty() ) ) {
                if( job.coord_set.size() != 1 ) {
                    return group;
                }
                const auto tile = get_map().get_bub( *job.coord_set.begin() );
                if( !child.is_target_in_range( who, tile ) || !child.is_valid_target( who, tile ) ||
                    !peer_spell_area_valid( who, child, tile ) ) {
                    continue;
                }
            }
            group.options.push_back( { child.name(), 0, 0, 0, i, {} } );
        }
        return group;
    } else if( name == "druid_disinfectant" ) {
        spell_group group{ "wound", {} };
        const auto *method = item::find_type( itype_id( "item_druid_disinfectant" ) )->get_use( "heal" );
        const auto *heal = method ? dynamic_cast<const heal_actor *>( method->get_actor_ptr() ) : nullptr;
        for( const auto &part : who.get_all_body_parts( get_body_part_flags::only_main ) ) {
            if( heal && heal->can_treat_self( who, part ) ) {
                group.options.push_back( { part.id().str(), 0, 0, who.get_part_hp_cur( part ), 0, {} } );
            }
        }
        return group;
    } else if( name == "translocate_self" ) {
        spell_group group{ "gate", {} };
        for( const auto &gate : known_spell_gates( who.as_avatar()->translocators ) ) {
            const auto &p = gate.position;
            group.options.push_back( { utf8_truncate( remove_color_tags( gate.name ), 24 ) + " " +
                                       p.to_string(), p.x(), p.y(), p.z(), 0, {} } );
        }
        return group;
    }
    return std::nullopt;
}

bool same_spell_option( const realtime::spell_group &group, const realtime::spell_option &row,
                        const realtime::spell_option &fresh )
{
    return fresh.id == row.id && fresh.count == row.count && fresh.detail == row.detail &&
           ( group.kind != "gate" || fresh.hp == row.hp ) &&
           fresh.alternative == row.alternative && fresh.sources == row.sources &&
           fresh.ups == row.ups && fresh.bionic == row.bionic &&
           fresh.ups_from_bionics == row.ups_from_bionics && fresh.circuits == row.circuits;
}

bool bind_script_option( realtime::spell_choice &decision, Character &who,
                         const realtime::spell_group &group, const realtime::spell_option &row )
{
    using namespace realtime;
    if( group.kind == "subject" || group.kind == "food" ) {
        if( row.sources.size() != 1 || !row.sources.front() ) {
            return false;
        }
        decision.items.push_back( row.sources.front() );
    } else if( group.kind == "branch" ) {
        decision.branch = static_cast<int>( row.alternative );
    } else if( group.kind == "wound" ) {
        decision.part = row.id;
    } else if( group.kind == "gate" ) {
        const tripoint_abs_omt omt( row.count, row.detail, row.hp );
        decision.tile = spell_gate_tile( omt );
        if( !decision.tile || *decision.tile == who.pos_abs() ||
            get_creature_tracker().creature_at( *decision.tile ) ) {
            return false;
        }
    } else {
        return false;
    }
    return true;
}

// Local casts use the native inventory selectors, retaining item identity
// even for identically named items. Only the owner sees these dialogs.
std::vector<int> local_spell_menu( Character &who, const realtime::spell_group &group,
                                  const std::string &title )
{
    std::vector<int> rows;
    if( group.kind == "food" || group.kind == "subject" ) {
        const auto index_of = [&]( const item_location &loc ) {
            return std::find_if( group.options.begin(), group.options.end(), [&]( const auto &row ) {
                return loc && row.sources.size() == 1 && row.sources.front() == loc;
            } );
        };
        const item_location_filter filter = [&]( const item_location &loc ) {
            return index_of( loc ) != group.options.end();
        };
        if( group.kind == "food" ) {
            const auto selected = game_menus::inv::titled_multi_filter_menu( filter, who, title );
            for( const auto &entry : selected ) {
                const auto it = index_of( entry.first );
                if( it == group.options.end() ) {
                    return {};
                }
                rows.push_back( static_cast<int>( it - group.options.begin() ) + 1 );
            }
            std::sort( rows.begin(), rows.end() );
        } else {
            const auto it = index_of( game_menus::inv::titled_filter_menu( filter, who, title ) );
            if( it != group.options.end() ) {
                rows.push_back( static_cast<int>( it - group.options.begin() ) + 1 );
            }
        }
        return rows;
    }
    if( group.kind == "hp" ) {
        const auto part = realtime::choose_blood_source( who, group.options.front().count );
        for( size_t i = 0; part && i < group.options.size(); ++i ) {
            if( part->id().str() == group.options[i].id ) {
                return { static_cast<int>( i ) + 1 };
            }
        }
        return {};
    }
    uilist menu;
    menu.text = title;
    for( size_t i = 0; i < group.options.size(); ++i ) {
        const auto &row = group.options[i];
        const auto label = group.kind == "wound" ?
                           body_part_hp_bar_ui_text( bodypart_str_id( row.id ).id() ) +
                           "  " + std::to_string( row.hp ) + " HP" : row.id;
        menu.addentry( static_cast<int>( i ) + 1, true, MENU_AUTOASSIGN, label );
    }
    menu.query();
    return menu.ret > 0 ? std::vector<int>{ menu.ret } : std::vector<int>{};
}

// Take a snapshot before yielding to the UI. After the last material picker,
// recheck the selected entries against the live world, never by row number.
struct local_spell_selection {
    std::optional<realtime::spell_group> offered;
    std::vector<int> answers;

    bool select( Character &who, player_activity &job, const spell &sp,
                 const realtime::spell_picker &pick, cast_payment &payment ) {
        if( sp.get_src().str() != "magiclysm" ) {
            return true;
        }
        if( job.values[2] && sp.energy_source() == magic_energy_type::hp ) {
            offered = blood_options( who, sp );
        } else {
            offered = script_options( who, job, false );
        }
        if( !offered ) {
            return true;
        }
        if( offered->options.empty() ) {
            who.add_msg_if_player( m_info, "%s", fp3d_ui::text(
                                       "No eligible target for this spell.", "没有可用的施法目标。" ) );
            return false;
        }
        if( !realtime::live_menu_active() ) {
            return false;
        }
        answers = pick( who, *offered, sp.name() );
        if( realtime::modal_input_interrupted() || answers.empty() ||
            ( offered->kind != "food" && answers.size() != 1 ) ) {
            return false;
        }
        int previous = 0;
        for( const int row : answers ) {
            if( row <= previous || static_cast<size_t>( row ) > offered->options.size() ) {
                return false;
            }
            previous = row;
        }
        const auto &row = offered->options[answers.front() - 1];
        if( job.name == "druid_summon_brambles" && job.coord_set.empty() ) {
            // The native cast/recast action has no mouse tile. Ask for the
            // selected shape's target before committing the parent spell.
            spell child( spell_id( row.alternative == 0 ? "druid_summon_brambles_arc" :
                                   "druid_summon_brambles_line" ) );
            const auto tile = child.select_target( &who );
            if( !tile || realtime::modal_input_interrupted() || !get_map().inbounds( *tile ) ) {
                return false;
            }
            job.coord_set.insert( get_map().get_abs( *tile ) );
        }
        if( offered->kind == "hp" ) {
            payment.part = bodypart_str_id( row.id ).id();
            payment.energy = row.count;
        }
        return true;
    }

    bool bind( Character &who, const player_activity &job, realtime::spell_choice &choice ) const {
        if( !offered || offered->kind == "hp" ) {
            return true;
        }
        if( job.name == "druid_summon_brambles" && job.coord_set.size() == 1 ) {
            choice.tile = *job.coord_set.begin();
        }
        const auto now = script_options( who, job, false );
        if( !now || now->kind != offered->kind ) {
            return false;
        }
        for( const int answer : answers ) {
            const auto &row = offered->options[answer - 1];
            const auto match = std::find_if( now->options.begin(), now->options.end(),
            [&]( const realtime::spell_option &fresh ) {
                return same_spell_option( *offered, row, fresh );
            } );
            if( match == now->options.end() || !bind_script_option( choice, who, *now, *match ) ) {
                return false;
            }
        }
        return true;
    }
};
} // namespace

// Only the owner can see the choices. Retain the actual sources on the
// server so an identical replacement cannot pay for a stale menu.
std::shared_ptr<const realtime::spell_offer> realtime::offer_spell_payment( Character &who )
{
    const scoped_crafter crafter( who );
    const auto &job = who.activity;
    if( !spell_cast_ready( job ) || !job.realtime_work_id || job.values.empty() ||
        ( job.values.front() != -1 && job.targets.empty() ) ||
        guest_at( who.pos_abs() ) != &who ||
        !valid_peer_cast( who, job ) ) {
        return {};
    }
    const spell_id id( job.name );
    const spell sp = job.targets.empty() ? who.magic->get_spell( id ) : spell( id );
    if( !needs_spell_payment( sp ) ) {
        return {};
    }
    auto offer = std::make_shared<spell_offer>();
    offer->assignment = job.realtime_work_id;
    offer->owner = who.realtime_entity_id();
    offer->name = job.name;
    if( sp.energy_source() == magic_energy_type::hp ) {
        offer->groups.push_back( blood_options( who, sp ) );
    }
    if( sp.has_components() ) {
        const auto &needs = sp.components();
        auto locations = who.all_items_loc();
        // The crafting inventory includes liquids in bottles on the caster's
        // tile. Bind the actual contents to the offer as well, preserving
        // every parent so reachability checks still reject sealed pockets.
        const size_t carried = locations.size();
        for( item &obj : get_map().i_at( who.pos_bub() ) ) {
            locations.emplace_back( map_cursor( who.pos_bub() ), &obj );
        }
        for( size_t i = carried; i < locations.size(); ++i ) {
            item_location parent = locations[i];
            for( item *content : parent->all_items_top( pocket_type::CONTAINER ) ) {
                locations.emplace_back( parent, content );
            }
        }
        const auto append = [&]( const auto &groups, bool tool ) {
            for( const auto &group : groups ) {
                spell_group alternatives{ tool ? "tool" : "item", {} };
                for( size_t i = 0; i < group.size(); ++i ) {
                    const auto &entry = group[i];
                    const auto use = spell_material( who, entry ).use_from;
                    if( use == usage_from::cancel || entry.type.str().size() > 128 ) {
                        continue;
                    }
                    spell_option row{ entry.type.str(), entry.count, static_cast<int>( use ), 0, i, {} };
                    std::int64_t available = 0;
                    for( item_location loc : locations ) {
                        if( !loc || loc->typeId() != entry.type ||
                            ( use == usage_from::player && !loc.held_by( who ) ) ||
                            ( use == usage_from::map && loc.held_by( who ) ) ) {
                            continue;
                        }
                        if( !realtime_transfer_reachable( loc, who, 0 ) ||
                            ( tool && loc->is_broken() ) ) {
                            row.sources.clear();
                            break;
                        }
                        if( tool && loc->has_link_data() && entry.count > 0 &&
                            ( !loc.held_by( who ) ||
                              !inspect_spell_circuit( who, *loc, row.circuits[row.sources.size()] ) ) ) {
                            row.sources.clear();
                            break;
                        }
                        row.sources.push_back( loc );
                        if( tool && entry.count > 0 ) {
                            available += loc->ammo_remaining( &who );
                            row.ups |= loc->has_flag( flag_USE_UPS );
                            row.bionic |= loc->has_flag( flag_USES_BIONIC_POWER );
                            for( item *mod : loc->toolmods() ) {
                                row.sources.emplace_back( loc, mod );
                            }
                            if( item *battery = loc->magazine_current() ) {
                                row.sources.emplace_back( loc, battery );
                            }
                        } else {
                            available += tool ? 1 : loc->count();
                        }
                    }
                    const auto amount = static_cast<std::int64_t>( entry.count );
                    const auto required = tool ? ( amount > 0 ? amount *
                                                  item::find_type( entry.type )->charge_factor() : 1 ) : std::abs( amount );
                    if( row.powered() ) {
                        if( use != usage_from::player || row.sources.empty() ||
                            required <= 0 || required > std::numeric_limits<int>::max() ) {
                            continue;
                        }
                        if( row.ups ) {
                            row.ups_from_bionics = who.has_active_bionic( bionic_id( "bio_ups" ) );
                            for( item_location supply : locations ) {
                                if( !supply || !supply.held_by( who ) || !supply->has_flag( flag_IS_UPS ) ) {
                                    continue;
                                }
                                if( !realtime_transfer_reachable( supply, who, 0 ) || supply->is_broken() ||
                                    supply->has_link_data() ) {
                                    row.sources.clear();
                                    break;
                                }
                                row.ups_from_bionics |= supply->has_flag( flag_USES_BIONIC_POWER );
                                row.sources.push_back( supply );
                                if( item *battery = supply->magazine_current() ) {
                                    row.sources.emplace_back( supply, battery );
                                }
                                for( item *mod : supply->toolmods() ) {
                                    row.sources.emplace_back( supply, mod );
                                }
                            }
                        }
                        spell_power_budget power( who );
                        if( !power.reserve( row, static_cast<int>( required ) ) ) {
                            continue;
                        }
                    } else if( row.sources.empty() || available < required ) {
                        continue;
                    }
                    alternatives.options.push_back( std::move( row ) );
                }
                offer->groups.push_back( std::move( alternatives ) );
            }
        };
        append( needs.get_components(), false );
        append( needs.get_tools(), true );
    }
    if( auto group = script_options( who, job, true ) ) {
        offer->groups.push_back( std::move( *group ) );
    }
    size_t total = 0;
    for( const auto &group : offer->groups ) {
        total += group.options.size();
        const bool picker = long_spell_picker( group.kind );
        if( group.options.empty() || group.options.size() > ( picker ? spell_picker_limit : 64u ) ||
            total > ( picker ? spell_option_budget : 96u ) || offer->groups.size() > 16 ) {
            // Publish an empty selection so the client can dismiss the job.
            offer->groups.clear();
            break;
        }
    }
    return offer;
}

bool realtime::answer_spell_payment( Character &who, const spell_offer &offer,
                                     const std::vector<int> &answers, spell_refusal *reason )
{
    if( reason ) {
        *reason = spell_refusal::none;
    }
    if( !offer.assignment || offer.assignment != who.activity.realtime_work_id ||
        offer.owner != who.realtime_entity_id() || offer.name != who.activity.name ||
        !spell_cast_ready( who.activity ) || guest_at( who.pos_abs() ) != &who ) {
        return false;
    }
    if( answers.empty() ) {
        who.cancel_activity();
        return true;
    }
    const size_t groups = offer.groups.size();
    const bool multiple = groups && offer.groups.back().kind == "food";
    if( !groups || answers.size() < groups ||
        ( multiple ? answers.size() - groups + 1 > offer.groups.back().options.size() :
          answers.size() != groups ) ) {
        return false;
    }
    // Invalid indices must not cancel the job or generate a notice, even
    // if a different selection has become unavailable in the meantime.
    for( size_t i = 0; i < answers.size(); ++i ) {
        const auto &group = offer.groups[std::min( i, groups - 1 )];
        if( answers[i] < 1 || static_cast<size_t>( answers[i] ) > group.options.size() ||
            ( i >= groups && answers[i] <= answers[i - 1] ) ) {
            return false;
        }
    }
    const auto reject = [&]( spell_refusal why ) {
        if( reason ) {
            *reason = why;
        }
        who.cancel_activity();
        return false;
    };
    const scoped_crafter crafter( who );
    who.invalidate_crafting_inventory();
    const auto now = offer_spell_payment( who );
    if( !now || now->groups.size() != groups ) {
        return reject( spell_refusal::changed );
    }
    peer_payment paid;
    spell_power_budget power( who );
    for( size_t i = 0; i < answers.size(); ++i ) {
        const size_t index = std::min( i, groups - 1 );
        const auto &group = offer.groups[index];
        const auto &row = group.options[answers[i] - 1];
        const auto &current = now->groups[index];
        const auto match = std::find_if( current.options.begin(), current.options.end(),
        [&]( const spell_option &fresh ) {
            return same_spell_option( group, row, fresh );
        } );
        if( current.kind != group.kind || match == current.options.end() ) {
            return reject( spell_refusal::changed );
        }
        if( group.kind == "subject" || group.kind == "food" || group.kind == "branch" ||
            group.kind == "wound" || group.kind == "gate" ) {
            if( !bind_script_option( paid.decision, who, group, *match ) ) {
                return reject( spell_refusal::changed );
            }
        } else if( group.kind == "hp" ) {
            paid.part = bodypart_str_id( row.id ).id();
            paid.cost = row.count;
            paid.failure_cost = row.detail;
        } else if( group.kind == "item" ) {
            paid.items.push_back( row.alternative );
        } else {
            if( row.powered() ) {
                const int need = row.count * item::find_type( itype_id( row.id ) )->charge_factor();
                if( !power.reserve( *match, need ) ) {
                    return reject( spell_refusal::tools );
                }
                paid.powered.insert( paid.tools.size() );
            }
            paid.tools.push_back( row.alternative );
        }
    }
    if( !power.draws.empty() ) {
        const auto &casting = who.magic->get_spell( spell_id( offer.name ) );
        if( casting.energy_source() == magic_energy_type::bionic &&
            units::to_kilojoule( power.bionic ) < casting.energy_cost( who ) ) {
            return reject( spell_refusal::bionic );
        }
        paid.draws = std::move( power.draws );
    }
    if( !finish_live_cast( who, &paid ) ) {
        if( reason ) {
            *reason = spell_refusal::changed;
        }
        return false;
    }
    return true;
}

void activity_handlers::spellcasting_finish( player_activity *act, Character *you )
{
    resolve_spell_cast( act, you, nullptr, nullptr, local_spell_menu );
}

static void resolve_spell_cast( player_activity *act, Character *you, const peer_payment *paid,
                                realtime::spell_choice *choice, const realtime::spell_picker &pick )
{
    const bool live = you->is_avatar() && get_creature_tracker().continuous_projection();
    if( live ) {
        if( !realtime::spell_cast_ready( *act ) || !realtime::valid_spell_cast( *you, *act ) ) {
            return;
        }
    } else {
        act->set_to_null();
    }
    const int level_override = act->get_value( 0 );
    spell_id sp( act->name );

    // if level is -1 then we know it's a player spell, otherwise we build it from the ground up
    spell temp_spell( sp );
    // Never keep a reference into the spellbook over live input or scripted effects.
    if( live && level_override == -1 ) {
        temp_spell = you->magic->get_spell( sp );
    }
    spell &spell_being_cast = ( !live && level_override == -1 ) ? you->magic->get_spell( sp ) : temp_spell;

    // if level != 1 then we need to set the spell's level
    if( live && level_override >= 0 && !act->targets.empty() ) {
        spell_being_cast.set_exp( spell_being_cast.exp_for_level(
                                    std::min( level_override, spell_being_cast.get_max_level( *you ) ) ) );
    } else if( level_override != -1 ) {
        spell_being_cast.set_level( *you, level_override );
    }

    cast_payment payment;
    const auto can_finish = [&] {
        if( realtime::modal_input_interrupted() || you->activity ||
            !realtime::valid_spell_cast( *you, *act ) ) {
            return false;
        }
        if( act->values[2] && !you->magic->has_enough_energy( *you, spell_being_cast ) ) {
            return false;
        }
        if( act->targets.empty() ) {
            if( !spell_being_cast.can_cast( *you ) ||
                ( !spell_being_cast.no_hands() && !you->has_flag( json_character_flag( "SUBTLE_SPELL" ) ) &&
                  ( you->has_effect( efftype_id( "stunned" ) ) ||
                    ( you->is_armed() && !you->get_wielded_item()->has_flag( flag_MAGIC_FOCUS ) &&
                      !spell_being_cast.check_if_component_in_hand( *you ) ) ) ) ||
                ( spell_being_cast.energy_source() == magic_energy_type::hp &&
                  !you->has_quality( quality_id( "CUT" ) ) ) ) {
                return false;
            }
        }
        return true;
    };
    if( live && !can_finish() ) {
        you->add_msg_if_player( m_info, _( "You cannot cast spells at this moment." ) );
        return;
    }
    const bool guest_cast = live && realtime::guest_at( you->pos_abs() ) == you;
    if( guest_cast && !realtime::valid_peer_cast( *you, *act ) ) {
        return;
    }
    const bool room_cast = live && ( guest_cast ||
                                      ( you == &get_avatar() && !realtime::online_guests().empty() ) );
    const bool room_random = room_cast && act->coords.empty() &&
                             realtime::peer_random_spell( spell_being_cast );
    const bool roll_area = room_cast && spell_being_cast.has_flag( spell_flag::RANDOM_AOE ) &&
                           ( room_random || realtime::peer_aimed_spell( spell_being_cast ) );
    if( roll_area ) {
        // Only modify the detached cast. Candidate selection, friendly-fire
        // checks and native effects must see exactly the same radius.
        temp_spell = spell_being_cast.with_rolled_aoe( *you );
    }
    std::optional<tripoint_bub_ms> target;
    if( room_random ) {
        target = peer_random_target( *you, spell_being_cast );
    } else if( guest_cast && !act->targets.empty() && act->coords.empty() ) {
        // Only vetted self-targeting item spells can reach this branch.
        target = you->pos_bub();
    } else if( act->coords.empty() ) {
        target = spell_being_cast.select_target( you );
    } else {
        target = get_map().get_bub( act->coords.front() );
    }
    if( live ) {
        if( !target || !can_finish() || !get_map().inbounds( *target ) ||
            ( realtime::script_aim( act->name ) && !act->coord_set.empty() &&
              !realtime::valid_script_tile( *you, spell_being_cast, *act->coord_set.begin() ) ) ) {
            return;
        }
        const auto position = get_map().get_abs( *target );
        const auto *occupant = get_creature_tracker().creature_at( *target );
        // A self target lives through this call with its caster. Remote avatars
        // are owned by admission, outside game::shared_from.
        const auto keep_target = occupant && occupant != you ? g->shared_from( *occupant ) : nullptr;
        // The host can select a guest at the end of the cast. Bind the result
        // only after the targeting UI has returned, before any payment.
        const bool remote_target = occupant && occupant != you && realtime::guest_at( position ) == occupant;
        if( remote_target && act->coords.empty() && act->str_values.size() == 2 &&
            you == &get_avatar() && realtime::peer_aimed_spell( spell_being_cast ) ) {
            act->coords.push_back( position );
            act->str_values.push_back( std::to_string( occupant->realtime_entity_id() ) );
        }
        // Admission owns remote avatars for this non-interactive step. Never
        // carry the exception over a component or payment picker.
        const bool bound_guest = remote_target && ( paid || !needs_spell_payment( spell_being_cast ) ) &&
                                 ( room_random || ( act->str_values.size() == 3 &&
                                                    realtime::valid_peer_cast( *you, *act ) ) );
        local_spell_selection local;
        if( ( occupant && occupant != you && !keep_target && !bound_guest ) ||
            ( choice && !guest_cast && !paid && needs_spell_payment( spell_being_cast ) &&
              ( !local.select( *you, *act, spell_being_cast, pick, payment ) ||
                ( local.offered && !can_finish() ) ) ) ||
            !payment.prepare( *you, spell_being_cast, act->values[2] != 0, paid ) || !can_finish() ||
            get_map().get_abs( *target ) != position ||
            get_creature_tracker().creature_at( *target ) != occupant ||
            ( keep_target && keep_target->is_dead_state() ) ||
            ( room_random && ( you->is_blind() ||
                               !peer_target_valid( *you, spell_being_cast, *target, nullptr, true ) ) ) ) {
            return;
        }
        if( choice && !local.bind( *you, *act, *choice ) ) {
            you->add_msg_if_player( m_info, "%s", fp3d_ui::text(
                                        "Spell target changed. Cast canceled.", "施法目标已变化，施法取消。" ) );
            return;
        }
        // Host targeting and payment may have yielded to other players. Use the
        // same placement filter again after the picker and before spending anything.
        const bool room_summon = room_cast && spell_being_cast.id()->effect_name == "summon" &&
                                 realtime::peer_ground_spell( spell_being_cast );
        const bool room_center = room_cast && *target == you->pos_bub() &&
                                 realtime::peer_centered_spell( *you, spell_being_cast );
        const bool room_impact = room_cast && spell_being_cast.get_src().str() == "magiclysm" &&
                                 realtime::peer_aimed_spell( spell_being_cast ) &&
                                 ( spell_being_cast.id().str() == "kelvinist_set_everyone_on_fire" ||
                                   peer_dash( spell_being_cast ) || peer_displacement( spell_being_cast ) ||
                                   ( !spell_being_cast.id()->additional_spells.empty() &&
                                     ( spell_being_cast.effect() == "attack" ||
                                       spell_being_cast.effect() == "ter_transform" ) ) );
        if( !room_random && ( roll_area || room_summon || room_center || room_impact ) &&
            !peer_spell_area_valid( *you, spell_being_cast, *target ) ) {
            you->add_msg_if_player( m_info, _( "You cannot cast spells at this moment." ) );
            return;
        }
        if( ( room_summon || ( room_random && spell_being_cast.id()->effect_name == "summon" ) ) &&
            spell_being_cast.has_flag( spell_flag::SPAWN_GROUP ) &&
            !temp_spell.prepare_group_summons( *you, *target ) ) {
            you->add_msg_if_player( m_info, _( "You can't find a suitable target." ) );
            return;
        }
        const bool targeted = !act->coords.empty() || spell_being_cast.has_flag( spell_flag::RANDOM_TARGET ) ||
                              ( spell_being_cast.range( *you ) > 0 && !spell_being_cast.is_valid_target( spell_target::none ) );
        if( targeted && ( !spell_being_cast.is_target_in_range( *you, *target ) ||
                          !spell_being_cast.is_valid_target( *you, *target ) ||
                          ( !spell_being_cast.is_valid_target( spell_target::ground ) &&
                            !you->sees( get_map(), *target ) ) ) ) {
            return;
        }
        if( payment.part ) {
            payment.failure_cost = static_cast<int>( payment.energy *
                                   spell_being_cast.get_failure_cost_percent( *you ) );
            if( ( paid && ( payment.energy != paid->cost || payment.failure_cost != paid->failure_cost ) ) ||
                !you->has_part( *payment.part ) || payment.energy != spell_being_cast.energy_cost( *you ) ||
                you->get_part_hp_cur( *payment.part ) <= std::max( payment.energy, payment.failure_cost ) ) {
                return;
            }
        }
        act->set_to_null();
    }
    if( target ) {
        // npcs check for target viability
        if( !you->is_npc() || spell_being_cast.is_valid_target( *you, *target ) ) {
            // no turning back now. it's all said and done.
            bool success = act->get_value( 1 ) == 1 ||
                           rng_float( 0.0f, 1.0f ) >= spell_being_cast.spell_fail( *you );
            int exp_gained = spell_being_cast.casting_exp( *you );
            if( !success ) {
                you->add_msg_if_player( game_message_params{ m_bad, gmf_bypass_cooldown },
                                        _( "You lose your concentration!" ) );
                if( !spell_being_cast.is_max_level( *you ) && level_override == -1 ) {
                    // still get some experience for trying
                    exp_gained *= spell_being_cast.get_failure_exp_percent( *you );
                    spell &learned = live ? you->magic->get_spell( sp ) : spell_being_cast;
                    learned.gain_exp( *you, exp_gained );
                }
                if( act->get_value( 2 ) != 0 ) {
                    payment.pay( *you, spell_being_cast, false );
                }
                dialogue d( get_talker_for( you ), nullptr );
                std::vector<effect_on_condition_id> failure_eocs = spell_being_cast.get_failure_eoc_ids();
                for( effect_on_condition_id failure_eoc : failure_eocs ) {
                    failure_eoc->activate( d );
                }
                get_event_bus().send<event_type::spellcasting_finish>( you->getID(), false, sp,
                        spell_being_cast.spell_class(), spell_being_cast.get_difficulty( *you ),
                        spell_being_cast.energy_cost( *you ), spell_being_cast.casting_time( *you ),
                        spell_being_cast.damage( *you ) );
                return;
            }

            if( spell_being_cast.has_flag( spell_flag::VERBAL ) && !you->has_flag( json_flag_SILENT_SPELL ) ) {
                sounds::sound( you->pos_bub(), you->get_shout_volume() / 2, sounds::sound_t::speech,
                               _( "cast a spell" ),
                               false );
            }

            you->add_msg_if_player( spell_being_cast.message(), spell_being_cast.name() );

            // this is here now so that the spell first consume its components then casts its effects, necessary to cast
            // spells with the components in hand.
            if( live ) {
                // Spend from the original tools before consuming any material
                // that might contain a supply. No picker or network wait here.
                if( paid ) {
                    for( auto [loc, count] : paid->draws ) {
                        loc->ammo_consume( count, get_map(), you->pos_bub(), you );
                    }
                }
                // Remote spell requirements come from the caster and their tile.
                // Never reach farther for a replacement during consumption.
                for( const auto &component : payment.items ) {
                    if( choice && choice->spell_name == "animist_slow_food_rotting_spell" &&
                        !choice->items.empty() ) {
                        // Consume from the same tile/inventory used to build the
                        // offer. Leave the chosen food intact even if the native
                        // crafting order differs from the inventory UI order.
                        const auto ingredient = [&]( const item &it ) {
                            return std::none_of( choice->items.begin(), choice->items.end(),
                            [&]( const item_location &loc ) {
                                return loc && loc.get_item() == &it;
                            } );
                        };
                        you->consume_items( get_map(), component, 1, ingredient, { you->pos_bub() }, false );
                    } else if( paid ) {
                        you->consume_items( get_map(), component, 1, return_true<item>, { you->pos_bub() }, false );
                    } else {
                        you->consume_items( component, 1 );
                    }
                }
                for( const auto &tool : payment.tools ) {
                    if( paid ) {
                        you->consume_tools( get_map(), tool, 1, you->pos_bub(), 0 );
                    } else {
                        you->consume_tools( tool, 1 );
                    }
                }
            } else {
                spell_being_cast.use_components( *you );
            }

            if( act->get_value( 2 ) != 0 ) {
                payment.pay( *you, spell_being_cast, true );
            }

            if( !act->targets.empty() ) {
                item *it = act->targets.front().get_item();
                if( live && it && !act->coords.empty() && realtime::aimed_consumable( it->typeId().str() ) ) {
                    // The activity binds the actual dose, not its bottle. Keep
                    // the vessel and any remaining servings after commitment.
                    auto dose = act->targets.front();
                    if( it->count_by_charges() && it->charges > 1 ) {
                        it->mod_charges( -1 );
                        dose.on_contents_changed();
                    } else {
                        dose.remove_item();
                    }
                    you->invalidate_weight_carried_cache();
                } else if( it && !it->has_flag( flag_USE_PLAYER_ENERGY ) ) {
                    you->consume_charges( *it, it->type->charges_to_use() );
                }
            }

#if defined(TILES) && defined(ENABLE_FP3D)
            // Commit once, after all payment/choice checks and before a dash
            // or teleport changes the origin. Never animate a canceled cast.
            restore_on_out_of_scope restore_visual( fp3d_spell_fx::presenting );
            if( live && spell_being_cast.get_src().str() == "magiclysm" ) {
                fp3d_spell_fx::presenting = you;
                const auto tile = realtime::script_aim( sp.str() ) && !act->coord_set.empty() ?
                                  get_map().get_bub( *act->coord_set.begin() ) : *target;
                fp3d_spell_fx::cast( spell_being_cast, *you, tile );
            }
#endif
            spell_being_cast.cast_all_effects( *you, *target );

            if( level_override == -1 && ( !live || you->magic->knows_spell( sp ) ) ) {
                spell &learned = live ? you->magic->get_spell( sp ) : spell_being_cast;
                if( !learned.is_max_level( *you ) ) {
                    // reap the reward
                    int old_level = learned.get_level();
                    if( old_level == 0 ) {
                        learned.gain_level( *you );
                        you->add_msg_if_player( m_good,
                                                _( "Something about how this spell works just clicked!  You gained a level!" ) );
                    } else {
                        learned.gain_exp( *you, exp_gained );
                    }
                    if( learned.get_level() != old_level ) {
                        // Level 0-1 message is printed above - notify player when leveling up further
                        if( old_level > 0 ) {
                            you->add_msg_if_player( m_good, _( "You gained a level in %s!" ), spell_being_cast.name() );
                        }
                    }
                }
            }
            get_event_bus().send<event_type::spellcasting_finish>( you->getID(), true, sp,
                    spell_being_cast.spell_class(), spell_being_cast.get_difficulty( *you ),
                    spell_being_cast.energy_cost( *you ), spell_being_cast.casting_time( *you ),
                    spell_being_cast.damage( *you ) );
        }
    }
}

bool realtime::spell_source_available( const Character &who, const item_location &source,
                                       const item_location &device )
{
    if( !source || !source->type->can_use( "learn_spell" ) || source->is_broken() ||
        who.is_dead_state() || who.in_sleep_state() || who.controlling_vehicle ) {
        return false;
    }
    return source->is_book() ? read_activity_actor::valid_realtime_source( who, source, device ) :
           !device && realtime_transfer_reachable( source, who );
}

static bool spell_study_limit( const spell &studying, const Character &who )
{
    const auto limit = studying.max_book_level();
    return studying.is_max_level( who ) || ( limit && studying.get_level() >= *limit );
}

bool realtime::valid_spell_study( const Character &who, const player_activity &job )
{
    if( job.id() != ACT_STUDY_SPELL || job.str_values.size() != 5 ||
        job.str_values[2] != "realtime_spell" || job.values.size() != 4 ||
        job.values[0] < 0 || job.values[2] != 0 || job.values[3] < 0 ||
        job.values[3] >= to_turns<int>( 5_minutes ) || job.moves_left <= 0 ||
        job.moves_total <= 0 || job.placement != who.pos_abs() ||
        ( job.targets.size() != 1 && job.targets.size() != 2 ) ||
        who.has_trait( STATIC( trait_id( "ILLITERATE" ) ) ) || !who.has_morale_to_read() ) {
        return false;
    }
    const item_location &book = job.targets.front();
    const auto device = job.targets.size() == 2 ? job.targets.back() : item_location();
    if( ( job.targets.size() == 2 && !device ) || !spell_source_available( who, book, device ) ||
        book->typeId().str() != job.str_values[3] ) {
        return false;
    }
    const auto *method = book->type->get_use( "learn_spell" );
    const auto *teacher = method ? dynamic_cast<const learn_spell_actor *>( method->get_actor_ptr() ) : nullptr;
    const spell_id id( job.name );
    if( !teacher || !id.is_valid() ||
        std::find( teacher->spells.begin(), teacher->spells.end(), job.name ) == teacher->spells.end() ) {
        return false;
    }
    const bool known = who.magic->knows_spell( id );
    if( job.str_values[1] == "learn" ) {
        const trait_id &required = id->spell_class;
        return !known && job.str_values[0].empty() && who.magic->can_learn_spell( who, id ) &&
               ( required.str() == "NONE" || who.has_trait( required ) || job.str_values[4] == required.str() );
    }
    if( !known || job.str_values[1] != "study" ) {
        return false;
    }
    const spell &studying = who.magic->get_spell( id );
    return !spell_study_limit( studying, who ) &&
           ( job.str_values[0].empty() || ( job.str_values[0] == "gain_level" &&
                                           job.values[1] == studying.get_level() + 1 ) );
}

bool realtime::start_spell_study( Character &who, player_activity job, const item_location &source,
                                  const item_location &device, const std::string &confirmed_class )
{
    const spell_id id( job.name );
    if( who.activity || !source || !id.is_valid() || job.str_values.size() != 2 ||
        job.values.size() != 3 || !job.targets.empty() || who.fine_detail_vision_mod() > 4 ) {
        return false;
    }
    if( job.str_values[1] == "learn" ) {
        job.moves_total = who.magic->time_to_learn_spell( who, id );
    }
    job.moves_left = job.moves_total;
    // Preserve native mode, XP and level slots. The extra fields survive save/load.
    job.placement = who.pos_abs();
    job.str_values.insert( job.str_values.end(), { "realtime_spell", source->typeId().str(), confirmed_class } );
    job.targets.push_back( source );
    job.values.push_back( 0 ); // active reading seconds since the last power charge
    if( device ) {
        job.targets.push_back( device );
    }
    if( !valid_spell_study( who, job ) ) {
        return false;
    }
    who.assign_activity( job );
    if( device ) {
        item_location &reader = who.activity.targets.back();
        reader->ammo_consume( reader->ammo_required(), who.pos_bub(), &who );
    }
    return true;
}

void activity_handlers::study_spell_do_turn( player_activity *act, Character *you )
{
    const bool live = you->is_avatar() && get_creature_tracker().continuous_projection() &&
                      act->get_str_value( 2 ) == "realtime_spell";
    // Stop if there is not enough light to study
    if( you->fine_detail_vision_mod() > 4 ) {
        act->values[2] = -1;
        act->moves_left = 0;
        return;
    }
    if( live && act->targets.size() == 2 && ++act->values[3] == to_turns<int>( 5_minutes ) ) {
        act->values[3] = 0;
        item_location &device = act->targets.back();
        device->ammo_consume( device->ammo_required(), you->pos_bub(), you );
    }
    // str_value 1 is "study" if we already know the spell, and want to study it more
    if( act->get_str_value( 1 ) == "study" ) {
        spell &studying = you->magic->get_spell( spell_id( act->name ) );
        // If we are studying to gain a level, keep studying until level changes
        if( act->get_str_value( 0 ) == "gain_level" ) {
            if( studying.get_level() < act->get_value( 1 ) ) {
                act->moves_left = 1000000;
            } else {
                act->moves_left = 0;
            }
        }
        const int old_level = studying.get_level();
        // Gain some experience from studying
        const int xp = roll_remainder( studying.exp_modifier( *you ) / to_turns<float>( 6_seconds ) );
        act->values[0] += xp;
        studying.gain_exp( *you, xp );
        bool leveled_up = you->practice( studying.skill(), xp, studying.get_difficulty( *you ), true );
        if( leveled_up &&
            studying.get_difficulty( *you ) < static_cast<int>( you->get_skill_level( studying.skill() ) ) ) {
            you->handle_skill_warning( studying.skill(),
                                       true ); // show the skill warning on level up, since we suppress it in practice() above
        }
        if( live && act->id() == ACT_STUDY_SPELL && ( spell_study_limit( studying, *you ) ||
                ( act->get_str_value( 0 ) == "gain_level" && studying.get_level() >= act->get_value( 1 ) ) ) ) {
            act->moves_left = 0;
        }
        // Notify player if the spell leveled up
        if( studying.get_level() > old_level ) {
            you->add_msg_if_player( m_good, _( "You gained a level in %s!" ), studying.name() );
        }
    }
}

void activity_handlers::study_spell_finish( player_activity *act, Character *you )
{
    act->set_to_null();
    const int total_exp_gained = act->get_value( 0 );
    const bool too_dark = act->get_value( 2 ) == -1;

    if( act->get_str_value( 1 ) == "study" ) {
        you->add_msg_if_player( m_good, _( "You gained %i experience from your study session." ),
                                total_exp_gained );
    } else if( act->get_str_value( 1 ) == "learn" && act->values[2] == 0 ) {
        if( you->is_avatar() && get_creature_tracker().continuous_projection() ) {
            if( act->get_str_value( 2 ) == "realtime_spell" && act->str_values.size() == 5 ) {
                const std::string confirmed = act->str_values[4];
                you->magic->learn_spell( &spell_id( act->name ).obj(), *you, false, &confirmed );
            }
        } else {
            you->magic->learn_spell( act->name, *you );
        }
    }
    if( too_dark ) {
        you->add_msg_if_player( m_bad, _( "It's too dark to read." ) );
    }
}
