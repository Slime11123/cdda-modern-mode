#include "projectile.h"
#include "modern_throw.h"
#include "modern_reach.h"
#include "weapon_guard.h"
#include "weapon_mode.h"
#include "realtime_player_simulation.h"
#include "realtime_achievements.h"

#include <deque>
#include "scoped_crafter.h"
#include "realtime_corpse_work.h"
#include "realtime_item_work.h"
#include "realtime_workbench.h"
#include "realtime_sight.h"
#include "realtime_furniture.h"
#include "realtime_attack_progress.h"
#include "realtime_creature_progress.h"
#include "realtime_attack_actor.h"
#include "mattack_actors.h"
#include "realtime_monster_fall.h"
#include "realtime_evolution.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include "fp3d_debris.h"
#endif
#include "realtime_monster_life.h"
#include "realtime_grab.h"
#include "realtime_approach.h"
#include "realtime_device_work.h"
#include "realtime_grooming.h"
#include "realtime_mount.h"
#include "realtime_robot.h"
#include "realtime_npc_work.h"
#include "realtime_toolmod.h"
#include "realtime_gunmod.h"
#include "realtime_regions.h"
#include "realtime_messages.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include "fp3d_ui_language.h"
#include "fp3d_abilities.h"
#include "fp3d_hit_marker.h"
#include "fp3d_spell_fx.h"
#endif
#include "realtime_weather.h"
#include "current_map.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <utility>

#include "activity_actor.h"
#include "activity_actor_definitions.h"
#include "activity_type.h"
#include "flag.h"
#include "activity_handlers.h"
#include "avatar.h"
#include "crash.h"
#include "avatar_action.h"
#include "bionics.h"
#include "cata_scope_helpers.h"
#include "clzones.h"
#include "construction.h"
#include "coordinates.h"
#include "creature_tracker.h"
#include "effect.h"
#include "enums.h"
#include "event_bus.h"
#include "explosion.h"
#include "faction.h"
#include "field.h"
#include "field_type.h"
#include "npc_orders.h"
#include "fp3d_aim_reticle.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include "fp3d_admission.h"
#if defined(_WIN32)
#include "fp3d_peer_impacts.h"
#include "fp3d_projectile_fx.h"
#endif
#include "fp3d_respawn.h"
#include "fp3d_peer_vehicle.h"
#include "fp3d_peer_inventory.h"
#include "fp3d_spawn.h"
#endif
#include "realtime_camera_aim.h"
#include "game.h"
#include "gates.h"
#include "game_constants.h"
#include "gun_mode.h"
#include "item.h"
#include "item_location.h"
#include "json.h"
#include "json_loader.h"
#include "itype.h"
#include "realtime_mana.h"
#include "iuse_actor.h"
#include "level_cache.h"
#include "lightmap.h"
#include "map.h"
#include "iexamine.h"
#include "mapdata.h"
#include "mission.h"
#include "monster.h"
#include "mtype.h"
#include "move_mode.h"
#include "npc.h"
#include "messages.h"
#include "options.h"
#include "overmap.h"
#include "overmapbuffer.h"
#include "mapbuffer.h"
#include "submap.h"
#include "pathfinding.h"
#include "recipe.h"
#include "pickup.h"
#include "ranged.h"
#include "realtime_atm.h"
#include "realtime_spell_study.h"
#include "realtime_spell_cast.h"
#include "realtime_spell_moves.h"
#include "realtime_pull.h"
#include "realtime_processor.h"
#include "realtime_vat.h"
#include "realtime_bash.h"
#include "realtime_collision.h"
#include "realtime_door_activity.h"
#include "realtime_climbing.h"
#include "realtime_melee_reach.h"
#include "realtime_player_status_clock.h"
#include "realtime_scheduler.h"
#include "realtime_vehicle.h"
#include "scent_map.h"
#include "simple_pathfinding.h"
#include "sounds.h"
#include "timed_event.h"
#include "translations.h"
#include "trap.h"
#include "type_id.h"
#include "veh_type.h"
#include "veh_utils.h"
#include "vehicle.h"
#include "vpart_position.h"
#include "weather.h"

namespace realtime
{
thread_local std::unordered_map<std::uint64_t, creature_progress::sample> creature_progress::actions;
thread_local std::unordered_map<std::uint64_t, monster_fall::track> monster_fall::active;
thread_local std::unordered_map<const monster *, weak_ptr_fast<monster>> life::revived;
thread_local life::queue life::local;
thread_local std::uint64_t life::drawing = 0;

namespace evolution
{
struct change {
    transition animation;
    std::string to;
    bool witnessed;
};
static thread_local std::unordered_map<std::uint64_t, change> changes;

static bool identifiable( const monster &mon )
{
    return !mon.is_dead_state() && !mon.is_hallucination() &&
           !mon.has_flag( mon_flag_COPY_AVATAR_LOOK ) && !mon.has_flag( mon_flag_COPY_SUMMONER_LOOK );
}

watch::watch( const monster &subject ) : who( subject )
{
    if( g && who.realtime_entity_id() && get_creature_tracker().continuous_projection() &&
        identifiable( who ) ) {
        id = who.realtime_entity_id();
        before = who.type->id.str();
        // Record the witnessed change even during knockdown. The renderer
        // gives the fall priority while that pose is still active.
        seen = get_option<bool>( "FP3D_CREATURE_ANIMATION" ) && get_avatar().sees( get_map(), who );
    }
}

watch::~watch()
{
    if( !id || before == who.type->id.str() || id != who.realtime_entity_id() ) {
        return;
    }
    changes.erase( id );
    if( identifiable( who ) ) {
        changes.emplace( id, change{ { before, clock::now() }, who.type->id.str(),
                         seen && get_avatar().sees( get_map(), who ) } );
    }
}

const transition *lookup( std::uint64_t id, const std::string &current, bool local )
{
    const auto it = changes.find( id );
    if( it == changes.end() || it->second.to != current ||
        ( local && !it->second.witnessed ) || it->second.animation.frame( clock::now() ) < 0 ) {
        return nullptr;
    }
    return &it->second.animation;
}

bool advance()
{
    const bool redraw = !changes.empty();
    const auto now = clock::now();
    for( auto it = changes.begin(); it != changes.end(); ) {
        if( it->second.animation.frame( now ) < 0 ) {
            it = changes.erase( it );
        } else {
            ++it;
        }
    }
    return redraw;
}

void clear()
{
    changes.clear();
}
} // namespace evolution



bool guest_survey::knows( const tripoint_abs_omt &p ) const
{
    return known && ( known->count( p ) ||
                      ( shared && overmap_buffer.seen( p ) != om_vision_level::unseen ) );
}


namespace
{

const move_mode_id walk_mode( "walk" );
const move_mode_id run_mode( "run" );
const move_mode_id crouch_mode( "crouch" );
const move_mode_id prone_mode( "prone" );
const json_character_flag cannot_move( "CANNOT_MOVE" );
const flag_id grab_effect( "GRAB" );
const json_character_flag no_scent( "NO_SCENT" );
const json_character_flag waterwalking( "WATERWALKING" );
const json_character_flag nyctophobia( "NYCTOPHOBIA" );
const efftype_id took_xanax( "took_xanax" );
const efftype_id ridden( "ridden" );
const efftype_id harnessed( "harnessed" );
const efftype_id controlled( "controlled" );
const efftype_id npc_suspend( "npc_suspend" );
const mtype_id ordinary_zombie( "mon_zombie" );
const activity_id reload_activity( "ACT_RELOAD" );
const activity_id pickup_activity( "ACT_PICKUP" );
const activity_id farm_activity( "ACT_MULTIPLE_FARM" );
const activity_id blueprint_activity( "ACT_MULTIPLE_CONSTRUCTION" );
const activity_id disassembly_zone_activity( "ACT_MULTIPLE_DIS" );
const activity_id butcher_zone_activity( "ACT_MULTIPLE_BUTCHER" );
const activity_id fertilize_activity( "ACT_FERTILIZE_PLOT" );
const activity_id mop_zone_activity( "ACT_MULTIPLE_MOP" );
const activity_id fish_zone_activity( "ACT_MULTIPLE_FISH" );
const activity_id mine_zone_activity( "ACT_MULTIPLE_MINE" );
const activity_id trees_zone_activity( "ACT_MULTIPLE_CHOP_TREES" );
const activity_id planks_zone_activity( "ACT_MULTIPLE_CHOP_PLANKS" );
const activity_id mop_activity( "ACT_MOP" );
const activity_id move_items_activity( "ACT_MOVE_ITEMS" );
const activity_id furniture_activity( "ACT_FURNITURE_MOVE" );
const activity_id pulp_activity( "ACT_PULP" );

bool uses_selected_zone_tool( const activity_id &order )
{
    return order == mop_zone_activity || order == mop_activity || order == fish_zone_activity ||
           order == mine_zone_activity || order == trees_zone_activity || order == planks_zone_activity;
}

bool is_realtime_workout( const player_activity &act )
{
    const auto &id = act.id().str();
    return act.get_str_value( 0 ) == "realtime_workout" &&
           ( id == "ACT_WORKOUT_LIGHT" || id == "ACT_WORKOUT_MODERATE" ||
             id == "ACT_WORKOUT_ACTIVE" || id == "ACT_WORKOUT_HARD" );
}

bool is_realtime_single_repair( const player_activity &act )
{
    return act.id().str() == "ACT_REPAIR_ITEM" &&
           act.get_str_value( 1 ) == "realtime_single_repair";
}

bool is_realtime_disassembly( const player_activity &act )
{
    return act.id().str() == "ACT_DISASSEMBLE" && act.index == 0 && act.targets.empty() &&
           act.get_str_value( 0 ) == "realtime_single_disassembly";
}

bool tool_work_kind( const activity_id &type )
{
    const auto &id = type.str();
    return id == "ACT_HACKSAW" || id == "ACT_BOLTCUTTING" || id == "ACT_PRYING" ||
           id == "ACT_OXYTORCH" || id == "ACT_CHOP_TREE" || id == "ACT_CHOP_LOGS" ||
           id == "ACT_CHOP_PLANKS" || id == "ACT_LOCKPICK" ||
           id == "ACT_PICKAXE" || id == "ACT_JACKHAMMER" || id == "ACT_START_FIRE" ||
           id == "ACT_FISH";
}

bool realtime_tool_work( const player_activity &act )
{
    return tool_work_kind( act.id() ) && ( act.get_str_value( 0 ) == "realtime_tool" ||
           ( act.id().str() == "ACT_CHOP_PLANKS" && act.get_str_value( 0 ) == "realtime_prepaid_log" ) );
}

bool is_realtime_site_work( const player_activity &act )
{
    const auto &id = act.id().str();
    const auto marker = act.get_str_value( 0 );
    if( realtime_tool_work( act ) || ( id == "ACT_CHURN" && marker == "realtime_till" ) ||
        ( id == "ACT_CRACKING" && marker == "realtime_safe" ) ||
        ( id == "ACT_FORAGE" && marker == "realtime_forage" ) ||
        ( id == "ACT_CLEAR_RUBBLE" && marker == "realtime_rubble" ) ||
        ( id == "ACT_OPEN_GATE" && marker == "realtime_gate" ) ) {
        return true;
    }
    return ( id == "ACT_PLANT_SEED" && act.get_str_value( 1 ) == "realtime_single_plant" ) ||
           ( id == "ACT_HARVEST" && ( act.get_str_value( 0 ) == "realtime_single_crop" ||
                                     act.get_str_value( 0 ) == "realtime_clear_crop" ||
                                     act.get_str_value( 0 ) == "realtime_single_gather" ) );
}

bool timed_site_work( const player_activity &act )
{
    if( act.id().str() == "ACT_HEATING" ) {
        return act.get_actor() && ( act.get_str_value( 0 ) == "realtime_single_heat" ||
                                    act.get_str_value( 0 ) == "realtime_batch_heat" );
    }
    if( act.id().str() == "ACT_MILK" ) {
        return act.get_str_value( 0 ) == "realtime_animal";
    }
    if( act.id().str() == "ACT_TENT_PLACE" || act.id().str() == "ACT_TENT_DECONSTRUCT" ) {
        return act.get_str_value( 0 ) == "realtime_tent";
    }
    return ( act.id().str() == "ACT_PLANT_SEED" || act.id().str() == "ACT_CHURN" ) &&
           is_realtime_site_work( act );
}

bool validate_site_work( Character &who, map &here, const player_activity &act )
{
    const tripoint_bub_ms tile = here.get_bub( act.placement );
    if( !here.inbounds( tile ) || tile.z() != who.posz() ||
        square_dist( tile, who.pos_bub( here ) ) > 1 ) {
        return false;
    }
    const bool planting = act.id().str() == "ACT_PLANT_SEED";
    const bool farm = ( planting || act.id().str() == "ACT_CHURN" || act.id().str() == "ACT_HARVEST" ) &&
                      !act.str_values.empty() && act.str_values.back() == farm_activity.str();
    if( farm && ( who.in_vehicle || who.is_mounted() || who.backlog.empty() ||
                  who.backlog.front().id() != farm_activity ||
                  !valid_zone_site( farm_activity, who, here, act.placement ) ) ) {
        return false;
    }
    if( here.ter( tile ).id().str() != act.get_str_value( planting ? 2 : 1 ) ||
        here.furn( tile ).id().str() != act.get_str_value( planting ? 3 : 2 ) ) {
        return false;
    }
    if( realtime_tool_work( act ) ) {
        if( act.id().str() == "ACT_FISH" ) {
            static const quality_id fishing_rod( "FISHING_ROD" );
            static const activity_id fishing_zone( "ACT_MULTIPLE_FISH" );
            const bool zone_order = !who.backlog.empty() && who.backlog.front().id() == fishing_zone;
            if( who.is_avatar() && ( act.str_values.size() != 4 || zone_order ) &&
                ( !zone_order || act.str_values.size() != 5 || act.str_values[4] != fishing_zone.str() ||
                  !valid_zone_site( fishing_zone, who, here, act.placement ) ) ) {
                return false;
            }
            if( act.targets.size() != 1 || !realtime_transfer_reachable( act.targets.front(), who ) ||
                act.targets.front()->is_broken() || act.targets.front()->typeId().str() != act.get_str_value( 3 ) ||
                who.is_mounted() || who.is_underwater() || act.values.size() != ( who.is_npc() ? 2u : 1u ) ||
                act.values[0] < 0 || act.values[0] >= to_seconds<int>( 1_hours ) ||
                ( who.is_npc() && ( act.values[1] < 0 || act.values[1] >= 1000 ) ) ||
                !act.coord_set.count( act.placement ) || !here.has_flag( ter_furn_flag::TFLAG_FISHABLE, tile ) ) {
                return false;
            }
            const int quality = act.targets.front()->get_quality( fishing_rod );
            return quality == 1 || quality == 2;
        }
        if( act.id().str() == "ACT_START_FIRE" ) {
            return activity_handlers::realtime_fire_progress( act, who ) > 0;
        }
        if( act.get_str_value( 0 ) == "realtime_prepaid_log" ) {
            return !who.is_mounted() && act.targets.empty() &&
                   dynamic_cast<const chop_planks_activity_actor *>( act.get_actor() ) &&
                   act.moves_total == to_moves<int>( 20_minutes ) && act.moves_left > 0 &&
                   act.moves_left <= act.moves_total;
        }
        if( act.id().str() == "ACT_LOCKPICK" ) {
            const auto *lock = dynamic_cast<const lockpick_activity_actor *>( act.get_actor() );
            return lock && lock->valid_realtime_lock( act, who, here );
        }
        const bool mining = act.id().str() == "ACT_PICKAXE" || act.id().str() == "ACT_JACKHAMMER";
        const bool zoned = act.str_values.size() == 5 && ( mining || act.id().str() == "ACT_CHOP_TREE" ||
                           act.id().str() == "ACT_CHOP_LOGS" || act.id().str() == "ACT_CHOP_PLANKS" );
        if( zoned ) {
            const activity_id parent( act.str_values.back() );
            const char *expected = mining ? "ACT_MULTIPLE_MINE" :
                                   act.id().str() == "ACT_CHOP_PLANKS" ? "ACT_MULTIPLE_CHOP_PLANKS" :
                                   "ACT_MULTIPLE_CHOP_TREES";
            if( parent.str() != expected || who.in_vehicle || who.backlog.empty() ||
                who.backlog.front().id() != parent || !valid_zone_site( parent, who, here, act.placement ) ) {
                return false;
            }
        }
        if( ( !mining && !act.get_actor() ) || who.is_mounted() || act.targets.empty() ||
            !act.targets.front() || !act.targets.front().held_by( who ) ||
            act.targets.front()->typeId().str() != act.get_str_value( 3 ) ||
            act.targets.front()->is_broken() ) {
            return false;
        }
        if( mining ) {
            return act.targets.size() == 1 && !who.is_underwater() && !here.veh_at( tile ) &&
                   !here.impassable_field_at( tile ) && act.targets.front()->ammo_sufficient( &who ) &&
                   ( here.has_flag_ter( ter_furn_flag::TFLAG_MINEABLE, tile ) ||
                     here.has_flag_furn( ter_furn_flag::TFLAG_MINEABLE, tile ) );
        }
        if( act.id().str() == "ACT_CHOP_PLANKS" ) {
            const item_location &log = act.targets.back();
            return act.targets.size() == 2 && log && log->typeId().str() == "log" &&
                   ( log.held_by( who ) || ( log.where() == item_location::type::map &&
                                             log.pos_abs() == act.placement ) );
        }
        if( act.id().str() == "ACT_CHOP_TREE" ) {
            const int x = act.get_value( 1 );
            const int y = act.get_value( 2 );
            return tile != who.pos_bub( here ) && here.has_flag( ter_furn_flag::TFLAG_TREE, tile ) &&
                   ( zoned || ( ( x || y ) && x >= -1 && x <= 1 && y >= -1 && y <= 1 ) );
        }
        return act.targets.size() == 1;
    }
    if( act.id().str() == "ACT_CRACKING" ) {
        static const efftype_id earphones( "earphones" );
        if( &who != &get_avatar() ) {
            if( act.targets.empty() ) {
                if( !who.has_flag( json_character_flag( "SAFECRACK_NO_TOOL" ) ) ) {
                    return false;
                }
            } else if( act.targets.size() != 1 || !act.targets.front() ||
                       !act.targets.front().held_by( who ) || act.targets.front()->is_broken() ||
                       !act.targets.front()->has_flag( flag_SAFECRACK ) ||
                       !realtime_transfer_reachable( act.targets.front(), who ) ) {
                return false;
            }
        }
        return dynamic_cast<const safecracking_activity_actor *>( act.get_actor() ) &&
               act.moves_total > 0 && act.moves_left > 0 && act.moves_left <= act.moves_total &&
               here.furn( tile )->has_examine( iexamine::safe ) &&
               !who.is_deaf() && !who.has_effect( earphones );
    }
    if( act.id().str() == "ACT_FORAGE" ) {
        return dynamic_cast<const forage_activity_actor *>( act.get_actor() ) &&
               here.ter( tile )->has_examine( iexamine::shrub_wildveggies );
    }
    if( act.id().str() == "ACT_OPEN_GATE" ) {
        // Older saves only recorded the control terrain and furniture.
        return act.str_values.size() < 4 || act.str_values[3] == gates::gate_state( tile );
    }
    if( act.id().str() == "ACT_CHURN" ) {
        return ( farm || tile != who.pos_bub( here ) ) &&
               here.has_flag( ter_furn_flag::TFLAG_PLOWABLE, tile ) &&
               !here.has_flag( ter_furn_flag::TFLAG_PLANT, tile ) &&
               act.targets.size() == 1 && act.targets.front() && act.targets.front().held_by( who ) &&
               act.targets.front()->typeId().str() == act.get_str_value( 3 ) &&
               !act.targets.front()->is_broken();
    }
    if( act.id().str() == "ACT_CLEAR_RUBBLE" ) {
        static const quality_id digging( "DIG" );
        static const trait_id burrow( "BURROW" );
        static const trait_id large_burrow( "BURROWLARGE" );
        const int required = act.moves_total <= to_moves<int>( 1_minutes ) ? 3 : 2;
        return who.has_trait( burrow ) || who.has_trait( large_burrow ) ||
               who.has_quality( digging, required );
    }
    if( planting ) {
        const itype_id seed( act.get_str_value( 0 ) );
        if( farm ) {
            static const zone_type_id plot( "FARM_PLOT" );
            const auto *fac = who.get_faction();
            const auto zones = zone_manager::get_manager().get_zones_at( act.placement, plot,
                               fac ? fac->id : faction_id() );
            if( !seed.is_valid() || !seed->seed || !warm_enough_to_plant( tile ) ||
                !here.has_flag_ter_or_furn( seed->seed->required_terrain_flag, tile ) ||
                std::none_of( zones.begin(), zones.end(), [&]( const zone_data *zone ) {
                    const auto *options = dynamic_cast<const plot_options *>( &zone->get_options() );
                    return zone->get_enabled() && options && options->get_seed() == seed;
                } ) ) {
                return false;
            }
        }
        return seed.is_valid() && here.i_at( tile ).empty() &&
               ( seed->count_by_charges() ? who.has_charges( seed, 1 ) : who.has_amount( seed, 1 ) );
    }
    if( act.get_str_value( 0 ) == "realtime_single_gather" ) {
        static const quality_id cutting( "CUT" );
        return ( !here.has_flag_furn( ter_furn_flag::TFLAG_HARVEST_REQ_CUT1, tile ) ||
                 who.max_quality( cutting ) >= 1 ) && !here.get_harvest( tile ).is_null();
    }
    if( act.get_str_value( 0 ) == "realtime_clear_crop" ) {
        return here.has_flag_furn( ter_furn_flag::TFLAG_GROWTH_OVERGROWN, tile ) &&
               act.targets.size() == 1 && act.targets.front() && act.targets.front()->is_seed() &&
               act.targets.front().where() == item_location::type::map &&
               act.targets.front().pos_abs() == act.placement;
    }
    static const flag_id cutting_required( "CUT_HARVEST" );
    static const quality_id grass_cut( "GRASS_CUT" );
    return act.targets.size() == 1 && act.targets.front() && act.targets.front()->is_seed() &&
           act.targets.front().where() == item_location::type::map &&
           act.targets.front().pos_abs() == act.placement &&
           here.has_flag_furn( ter_furn_flag::TFLAG_GROWTH_HARVEST, tile ) &&
           ( !act.targets.front()->has_flag( cutting_required ) ||
             who.max_quality( grass_cut ) >= 1 );
}

bool is_butchery_activity( const activity_id &id )
{
    static const std::array<activity_id, 8> types = {
        activity_id( "ACT_BLEED" ), activity_id( "ACT_BUTCHER" ), activity_id( "ACT_BUTCHER_FULL" ),
        activity_id( "ACT_FIELD_DRESS" ), activity_id( "ACT_SKIN" ), activity_id( "ACT_QUARTER" ),
        activity_id( "ACT_DISMEMBER" ), activity_id( "ACT_DISSECT" )
    };
    return std::find( types.begin(), types.end(), id ) != types.end();
}
const activity_id update_stamina_activity( "ACT_WAIT_STAMINA" );
const activity_id drop_activity( "ACT_DROP" );
const activity_id wield_activity( "ACT_WIELD" );
const activity_id insert_item_activity( "ACT_INSERT_ITEM" );
const activity_id toolmod_activity( "ACT_TOOLMOD_ADD" );
const activity_id operation_activity( "ACT_OPERATION" );
const activity_id overmap_travel_activity( "ACT_TRAVELLING" );
const activity_id autodrive_activity( "ACT_AUTODRIVE" );
const activity_id glide_activity( "ACT_GLIDE" );
const activity_id spell_study_activity( "ACT_STUDY_SPELL" );
const activity_id casting_activity( "ACT_SPELLCASTING" );
const activity_id pull_activity( "ACT_PULL_CREATURE" );

bool valid_pull( const avatar &who )
{
    const player_activity &job = who.activity;
    if( job.id() != pull_activity || job.placement != who.pos_abs() ||
        job.moves_total != to_moves<int>( 1_seconds ) || job.moves_left < 0 ||
        job.moves_left > job.moves_total || job.str_values.size() != 1 ||
        who.is_dead_state() || who.in_sleep_state() ) {
        return false;
    }
    const trait_id id( job.str_values.front() );
    return pull_mutation( id ) && id.is_valid() && who.has_trait( id );
}
const activity_id scripted_work( "ACT_GENERIC_EOC" );
// Legacy time-only download delays have no file operation attached. Actual
// device contents are owned and validated by ACT_E_FILE.
const activity_id data_delay( "ACT_DATA_HANDLING" );
const activity_id scripted_surgery( "ACT_CBM_SURGERY" );
const activity_id craft_activity( "ACT_CRAFT" );
const activity_id build_activity( "ACT_BUILD" );
const activity_id vehicle_work_activity( "ACT_VEHICLE" );
const activity_id unload_container_activity( "ACT_UNLOAD" );
const activity_id wait_activity( "ACT_WAIT" );
const activity_id wait_weather_activity( "ACT_WAIT_WEATHER" );
const activity_id wait_npc_activity( "ACT_WAIT_NPC" );
const activity_id socialize_activity( "ACT_SOCIALIZE" );
const activity_id shave_activity( "ACT_SHAVE" );
const activity_id haircut_activity( "ACT_HAIRCUT" );
const activity_id meditate_activity( "ACT_MEDITATE" );
const activity_id reel_activity( "ACT_REEL_CABLE" );
const activity_id liquid_activity( "ACT_FILL_LIQUID" );
const activity_id shear_activity( "ACT_SHEARING" );
const activity_id play_pet_activity( "ACT_PLAY_WITH_PET" );
const activity_id robot_service( "ACT_DISABLE" );
const activity_id robot_control( "ACT_ROBOT_CONTROL" );
const activity_id device_work( "ACT_HACKING" );
const activity_id wash_activity( "ACT_WASH" );
const activity_id scan_activity( "ACT_EBOOKSAVE" );
const activity_id binder_activity( "ACT_BINDER_COPY_RECIPE" );
const activity_id crank_activity( "ACT_HAND_CRANK" );
const activity_id communion_activity( "ACT_TREE_COMMUNION" );
const activity_id saline_activity( "ACT_SALINE_INFUSE" );
const activity_id measure_activity( "ACT_MEASURE" );
const activity_id phone_basic_activity( "ACT_PHONE_RECOVERY_BASIC" );
const activity_id phone_advanced_activity( "ACT_PHONE_RECOVERY_ADVANCED" );
const activity_id start_engines_activity( "ACT_START_ENGINES" );
const activity_id try_sleep_activity( "ACT_TRY_SLEEP" );
const efftype_id sleeping( "sleep" );
const efftype_id sleep_alarm( "alarm_clock" );
const efftype_id narcosis( "narcosis" );
constexpr int activity_units_per_move = 1000;
constexpr int moves_per_turn = 100;
bool valid_operation( const Character &body )
{
    const auto &job = body.activity;
    if( job.get_actor() || job.values.size() != 4 || job.str_values.size() != 4 ||
        job.values[0] <= 0 || job.values[0] > std::numeric_limits<int>::max() / to_moves<int>( 20_minutes ) ||
        job.moves_total != job.values[0] * to_moves<int>( 20_minutes ) || job.moves_left <= 0 ||
        job.moves_left > job.moves_total || job.moves_left % moves_per_turn != 0 ||
        ( job.str_values[0] != "install" && job.str_values[0] != "uninstall" ) ||
        ( job.str_values[3] != "true" && job.str_values[3] != "false" ) ) {
        return false;
    }
    const bionic_id bid( job.str_values[1] );
    if( !bid.is_valid() || bid.is_null() ) {
        return false;
    }
    // After the midpoint the removed implant is expected to be gone.
    if( job.moves_left > job.moves_total / 2 ) {
        if( job.str_values[0] == "uninstall" ) {
            const auto installed = body.find_bionic_by_uid( job.values[2] );
            return installed && ( *installed )->id == bid;
        }
        if( job.values[2] != 0 ) {
            const auto original = body.find_bionic_by_uid( job.values[2] );
            return original && ( *original )->id == bid->upgraded_bionic;
        }
    }
    return true;
}

void advance_sleep_clock( Character &body, time_duration turns, bool body_due )
{
    const auto extra = turns - ( body_due ? 1_turns : 0_turns );
    const bool operation = body.activity.id() == operation_activity && !body.is_dead_state();
    if( operation ) {
        if( !valid_operation( body ) ) {
            body.remove_effect( efftype_id( "under_operation" ) );
            body.activity.set_to_null();
            body.add_msg_if_player( m_info, _( "You can't do that right now." ) );
            return;
        }
        // A dialogue may assign the activity without the Autodoc's initial effects.
        // Extend only the missing portion, preserving longer pre-existing effects.
        const auto remaining = time_duration::from_moves( body.activity.moves_left );
        for( const auto &id : { narcosis, sleeping } ) {
            if( !body.has_effect( id ) ) {
                body.add_effect( id, remaining );
            } else if( body.get_effect_dur( id ) < remaining ) {
                body.get_effect( id ).set_duration( remaining );
            }
        }
    }
    const bool surgery = operation || ( body.activity.id() == scripted_surgery && !body.is_dead_state() );
    // Exodii dialogue assigns a single duration to the activity, sleep
    // and anaesthesia. A hit can cancel the activity while both effects
    // are still running. Keep the paired timers together in that case.
    const auto asleep = body.get_effect_dur( sleeping );
    if( turns > 0_turns && ( surgery || ( !body.activity && asleep > 0_turns &&
            body.get_effect_dur( narcosis ) == asleep ) ) && body.has_effect( narcosis ) ) {
        effect &anaesthesia = body.get_effect( narcosis );
        if( !anaesthesia.is_permanent() ) {
            if( anaesthesia.get_duration() <= turns ) {
                body.remove_effect( narcosis );
                if( asleep > 0_turns && asleep <= turns ) {
                    body.wake_up();
                }
            } else if( extra > 0_turns ) {
                anaesthesia.mod_duration( -extra );
            }
        }
    }
    if( surgery && turns > 0_turns ) {
        const int before = body.get_moves();
        const on_out_of_scope restore( [&]() { body.set_moves( before ); } );
        int budget = to_turns<int>( turns );
        if( operation ) {
            // Native ACT_OPERATION applies its one-time result only at exact
            // equality. Split a long calendar tick there, including after load.
            const int to_midpoint = ( body.activity.moves_left - body.activity.moves_total / 2 ) /
                                    moves_per_turn;
            if( to_midpoint > 0 && budget > to_midpoint ) {
                body.set_moves( to_midpoint * moves_per_turn );
                body.activity.do_turn( body, false, to_midpoint );
                budget -= to_midpoint;
                if( body.activity.id() != operation_activity || body.is_dead_state() ) {
                    // Still settle sleep below, even when the machine failed.
                    budget = 0;
                }
            }
        }
        // ACT_CBM_SURGERY applies its result in dialogue. It only needs elapsed time.
        if( budget > 0 ) {
            body.set_moves( budget * moves_per_turn );
            body.activity.do_turn( body, false, budget );
        }
    }
    if( body.is_avatar() && !body.in_sleep_state() && !body.is_dead_state() && turns > 0_turns &&
        body.get_effect_dur( sleep_alarm ) > 0_turns ) {
        // An awake alarm rings at one remaining turn. Reserve that last
        // callback for the native effect pass if it runs on this step.
        effect &alarm = body.get_effect( sleep_alarm );
        if( alarm.get_duration() <= turns ) {
            alarm.set_duration( 1_turns );
            if( !body_due ) {
                body.hardcoded_effects( alarm );
                body.remove_effect( sleep_alarm );
            }
        } else {
            alarm.mod_duration( ( body_due ? 1_turns : 0_turns ) - turns );
        }
    }
    if( body.get_effect_dur( sleeping ) > 0_turns || body.activity.id() == try_sleep_activity ) {
        if( extra > 0_turns ) {
            effect &sleep = body.get_effect( sleeping );
            if( !body_due && sleep.get_duration() > 0_turns && sleep.get_duration() <= extra &&
                !body.has_effect( narcosis ) ) {
                body.wake_up();
            } else if( sleep.get_duration() > 1_turns ) {
                sleep.set_duration( std::max( 1_turns, sleep.get_duration() - extra ) );
            }
            // Give sound processing a frame between ringing and snoozing.
            // On body updates the native effect pass already handles this.
            effect &alarm = body.get_effect( sleep_alarm );
            if( !body_due && alarm.get_duration() > 0_turns &&
                alarm.get_duration() <= extra + 1_turns ) {
                alarm.set_duration( std::min( 2_turns, alarm.get_duration() ) );
                body.hardcoded_effects( alarm );
                if( alarm.get_duration() > 0_turns ) {
                    alarm.mod_duration( -1_turns );
                }
            } else if( alarm.get_duration() > 2_turns ) {
                alarm.set_duration( std::max( 2_turns, alarm.get_duration() - extra ) );
            }
        }
    }
}

bool calendar_activity( const activity_id &id )
{
    return id == wait_activity || id == wait_weather_activity || id == try_sleep_activity ||
           id == update_stamina_activity || id == communion_activity;
}

// In a room, rooting is paid work. Once rooted the native minute
// reports follow the world calendar and stop when the player moves.
static bool calendar_phase( const player_activity &job )
{
    return calendar_activity( job.id() ) &&
           ( job.id() != communion_activity || job.get_value( 0 ) <= 0 );
}

bool npc_service_activity( const activity_id &id )
{
    return id == wait_npc_activity || id == socialize_activity;
}

int targeted_action_rate( const avatar &who, const player_activity &job )
{
    // Pulling is based on time rather than the character's speed.
    if( job.id() == pull_activity ) {
        return to_moves<int>( 1_seconds );
    }
    return std::max( 1, static_cast<int>( std::round( who.get_speed() *
                     who.exertion_adjusted_move_multiplier( job.exertion_level() ) ) ) );
}

static void advance_targeted_action( avatar &who, std::chrono::milliseconds elapsed,
                                     std::int64_t &credit )
{
    auto &job = who.activity;
    if( job.moves_left <= 0 ) {
        return;
    }
    who.set_activity_level( job.exertion_level() );
    credit += targeted_action_rate( who, job ) * elapsed.count();
    job.moves_left -= static_cast<int>( std::min<std::int64_t>( job.moves_left,
                                        credit / activity_units_per_move ) );
    credit = job.moves_left ? credit % activity_units_per_move : 0;
}

bool gunmod_work( const activity_id &id )
{
    return id.str() == "ACT_GUNMOD_ADD" || id.str() == "ACT_GUNMOD_REMOVE";
}

bool valid_gunmod_work( const avatar &who )
{
    const auto &job = who.activity;
    if( const auto *removal = dynamic_cast<const gunmod_remove_activity_actor *>( job.get_actor() ) ) {
        return removal->valid_realtime_target( who );
    }
    return valid_gunmod_installation( who, job );
}

bool personal_work_activity( const activity_id &id )
{
    return gunmod_work( id ) || id == unload_container_activity || id.str() == "ACT_LONGSALVAGE" ||
           id.str() == "ACT_MEND_ITEM" ||
           id == mop_activity || id == shave_activity || id == haircut_activity ||
           id.str() == "ACT_OUTFIT_SWAP" ||
           id == meditate_activity || id == reel_activity ||
           id.str() == "ACT_HOTWIRE_CAR" || id.str() == "ACT_VEHICLE_FOLD" ||
           id.str() == "ACT_VEHICLE_UNFOLD" ||
           id == shear_activity || id == play_pet_activity || id == binder_activity ||
           id == scan_activity || id == wash_activity || id == robot_service;
}

bool leisure_activity( const activity_id &id )
{
    return id.str() == "ACT_GAME" || id.str() == "ACT_GENERIC_GAME" || id.str() == "ACT_VIBE";
}

bool valid_data_delay( const player_activity &activity )
{
    return !activity.get_actor() && activity.moves_left >= 0 &&
           activity.moves_left <= activity.moves_total;
}

bool timed_work_activity( const activity_id &id )
{
    return id.str() == "ACT_REALTIME_VAT" || id.str() == "ACT_REALTIME_MAPLE" ||
           id.str() == "ACT_REALTIME_PROCESSOR" ||
           id == furniture_activity || id == scripted_work || id == data_delay ||
           id == robot_control || id == device_work ||
           npc_service_activity( id ) || leisure_activity( id ) ||
           id == start_engines_activity || id == measure_activity ||
           id.str() == "ACT_BIKERACK_RACKING" || id.str() == "ACT_BIKERACK_UNRACKING" ||
           id == phone_basic_activity || id == phone_advanced_activity || id == saline_activity ||
           id == crank_activity;
}

// A pure JSON timer has no native actor or handler. Never use this path to
// bypass site validation, a dedicated clock or a missing native actor.
static bool json_work_timer( const player_activity &job )
{
    const auto &id = job.id();
    return job && !job.get_actor() && id->based_on() == based_on_type::TIME &&
           !calendar_activity( id ) && id != operation_activity && id != scripted_surgery &&
           id != pull_activity && id != spell_study_activity && !timed_work_activity( id ) &&
           !activity_actors::deserialize_functions.count( id ) &&
           !activity_handlers::do_turn_functions.count( id ) &&
           !activity_handlers::finish_functions.count( id );
}

constexpr double human_stride_multiplier = 2.4375;
constexpr double monster_stride_multiplier = 1.95;
constexpr double human_sprint_multiplier = 1.35;
constexpr double pi = 3.14159265358979323846;

bool advance_stride( avatar &who, double traveled, int cost, bool mounted,
                     double &stride, double &effort )
{
    stride += traveled;
    if( !mounted ) {
        effort += traveled * cost;
    }
    if( stride < 1.0 ) {
        return false;
    }
    if( !mounted ) {
        const int moves = static_cast<int>( effort );
        who.burn_move_stamina( moves );
        effort -= moves;
    }
    stride -= 1.0;
    return true;
}

// Keep all native movement checks (traps, knockdown, webs, etc.). For a
// grabbed player, check only for orphan grips here. Escape rolls are timed
// by check_grabs, never by the number of input samples.
bool player_move_effects( avatar &body )
{
    return body.move_effects( !body.is_mounted() && body.has_effect_with_flag( grab_effect ) );
}

double grip_speed( const Character &body )
{
    if( !body.is_avatar() || body.is_mounted() || !body.has_effect_with_flag( grab_effect ) ) {
        return 1.0;
    }
    const auto grips = body.get_effects_with_flag( grab_effect );
    map &area = get_map();
    creature_tracker &tracker = get_creature_tracker();
    int holders = 0;
    // Count each nearby attacker once, even if it holds several limbs.
    for( const auto &pos : area.points_in_radius( body.pos_bub( area ), 1, 0 ) ) {
        monster *source = tracker.creature_at<monster>( pos );
        if( !source || source->is_dead() || source->grabbed_limbs.empty() ) {
            continue;
        }
        for( const effect &grip : grips ) {
            if( holds_limb( *source, body, grip.get_bp().id() ) ) {
                ++holders;
                break;
            }
        }
    }
    return holders > 0 ? 0.25 / holders : 1.0;
}

double human_travel_speed( const Character &who, int native_cost )
{
    const double stride = human_stride_multiplier * ( who.is_running() ? human_sprint_multiplier : 1.0 );
    return grip_speed( who ) * stride * std::max( 1, who.get_speed() ) / std::max( 1, native_cost );
}

bool is_instant_activity( const player_activity &activity )
{
    const activity_id id = activity.id();
    if( id.str() == "ACT_STASH" ) {
        return dynamic_cast<const stash_activity_actor *>( activity.get_actor() ) != nullptr;
    }
    if( id.str() == "ACT_WEAR" ) {
        return dynamic_cast<const wear_activity_actor *>( activity.get_actor() ) != nullptr;
    }
    if( id.str() == "ACT_MIGRATION_CANCEL" ) {
        return dynamic_cast<const migration_cancel_activity_actor *>( activity.get_actor() ) != nullptr;
    }
    if( id == move_items_activity ) {
        return !activity.str_values.empty() && activity.str_values.front() == "fp3d_keep_unmoved_items";
    }
    return id == pickup_activity || id == drop_activity || id == wield_activity ||
           id == insert_item_activity || id == toolmod_activity ||
           id == door_activity_id();
}

world_position tile_center( const tripoint_abs_ms &tile )
{
    return { tile.x() + 0.5, tile.y() + 0.5, tile.z() };
}

world_position saved_position( const Creature &creature )
{
    const tripoint_abs_ms &tile = creature.pos_abs();
    const auto &offset = creature.realtime_tile_position();
    return { tile.x() + offset[0], tile.y() + offset[1], tile.z() };
}

world_position pursuit_waypoint( world_position start, world_position goal,
                                 world_position waypoint )
{
    // Retain the tile selected by native AI. Follow the continuous pursuit ray
    // where it crosses the interior of that tile, leaving room for wall contact.
    if( goal.z != waypoint.z || start.z != waypoint.z ) {
        return waypoint;
    }
    constexpr double interior = 0.18;
    double enter = 0.0;
    double leave = 1.0;
    const auto clip = [&]( double from, double to, double center ) {
        const double delta = to - from;
        if( std::abs( delta ) < 1e-7 ) {
            return std::abs( from - center ) <= interior;
        }
        const double low = ( center - interior - from ) / delta;
        const double high = ( center + interior - from ) / delta;
        enter = std::max( enter, std::min( low, high ) );
        leave = std::min( leave, std::max( low, high ) );
        return enter <= leave;
    };
    if( clip( start.x, goal.x, waypoint.x ) && clip( start.y, goal.y, waypoint.y ) ) {
        const double t = ( enter + leave ) * 0.5;
        waypoint.x = start.x + t * ( goal.x - start.x );
        waypoint.y = start.y + t * ( goal.y - start.y );
    }
    return waypoint;
}

tripoint_abs_ms containing_tile( world_position position )
{
    return tripoint_abs_ms( static_cast<int>( std::floor( position.x ) ),
                           static_cast<int>( std::floor( position.y ) ), position.z );
}

void save_position( Creature &creature, world_position position )
{
    const tripoint_abs_ms &tile = creature.pos_abs();
    if( containing_tile( position ) == tile ) {
        creature.set_realtime_tile_position( position.x - tile.x(), position.y - tile.y() );
    }
}

const move_mode_id &requested_stance( movement_stance stance )
{
    switch( stance ) {
        case movement_stance::run:
            return run_mode;
        case movement_stance::crouch:
            return crouch_mode;
        case movement_stance::prone:
            return prone_mode;
        case movement_stance::walk:
            return walk_mode;
    }
    return walk_mode;
}

class glide_collision : public collision_map
{
    public:
        explicit glide_collision( const map &here ) : here( here ) {}

        bool blocks_actor( int x, int y, int z ) const override {
            const auto tile = here.get_bub( tripoint_abs_ms( x, y, z ) );
            return !here.inbounds( tile ) || !here.passable( tile ) || here.veh_at( tile );
        }

        std::optional<tripoint_abs_ms> obstruction( world_position position ) const {
            const auto center = containing_tile( position );
            for( int x = center.x() - 1; x <= center.x() + 1; ++x ) {
                for( int y = center.y() - 1; y <= center.y() + 1; ++y ) {
                    if( actor_overlaps_tile( position, x, y, position.z ) && blocks_actor( x, y, position.z ) ) {
                        return tripoint_abs_ms( x, y, position.z );
                    }
                }
            }
            return std::nullopt;
        }
    private:
        const map &here;
};

static bool vehicle_blocks_walker( const optional_vpart_position &part, const Character &who )
{
    if( !part ) {
        return false;
    }
    if( vehicle_in_motion( part->vehicle() ) || part->vehicle().vertical_velocity != 0 ) {
        return true;
    }
    const auto seat = part.part_with_feature( VPFLAG_BOARDABLE, true );
    if( !seat ) {
        return false;
    }
    if( seat->part().has_flag( vp_flag::passenger_flag ) ) {
        return seat->part().passenger_id != who.getID();
    }
    const npc *assigned = seat->part().crew();
    return assigned && assigned != &who;
}

// Single-level guest maps treat even open air as having a floor in has_floor().
static bool guest_floor( const map &area, const tripoint_bub_ms &tile )
{
    if( area.supports_zlevels() ) {
        return area.has_floor( tile );
    }
    return !area.is_open_air( tile ) && !area.has_flag( ter_furn_flag::TFLAG_NO_FLOOR, tile ) &&
           !area.has_flag( ter_furn_flag::TFLAG_NO_FLOOR_WATER, tile );
}

static bool pit_trap( const map &area, const tripoint_bub_ms &tile )
{
    static const flag_id pit( "PIT" );
    return area.inbounds( tile ) && area.tr_at( tile ).has_flag( pit );
}

static bool open_drop( const map &area, const tripoint_bub_ms &tile )
{
    return area.inbounds( tile ) && !guest_floor( area, tile ) && area.passable( tile ) &&
           !area.veh_at( tile ) && !area.has_flag( ter_furn_flag::TFLAG_SWIMMABLE, tile ) &&
           !area.has_flag( ter_furn_flag::TFLAG_RAMP_DOWN, tile ) &&
           !area.has_flag( ter_furn_flag::TFLAG_RAMP_UP, tile ) &&
           ( !area.supports_zlevels() || !area.has_floor_or_support( tile ) );
}

// A destroyed seat can leave the actor marked as a passenger. Resolve by
// rider ID across the whole loaded vehicle cache (including ramps), never
// unboard another occupant just because they now share the rounded tile.
static void recover_lost_seat( map &area, avatar &rider )
{
    if( rider.in_vehicle && area.inbounds( rider.pos_abs() ) &&
        get_creature_tracker().continuous_projection() && !passenger_vehicle( area, rider ) ) {
        area.unboard_passenger( rider, rider.pos_bub( area ) );
    }
}

// A single-mount rolling cart translates with the walker. Do not board it,
// or let the native collision of the basket block the pushing player.
static bool cart_step( map &here, avatar &who, const world_position &previous,
                       const world_position &next )
{
    const auto origin = who.pos_abs();
    const auto src = origin + who.grab_point;
    const auto vp = here.veh_at( src );
    if( !vp || !hand_cart( vp->vehicle() ) || !vp->vehicle().is_owned_by( who, true ) ||
        who.in_vehicle || who.is_mounted() || who.is_hauling() ||
        src.z() != origin.z() || square_dist( origin, src ) != 1 ) {
        who.grab( object_type::NONE );
        return false;
    }
    vehicle &cart = vp->vehicle();
    const auto goal = containing_tile( next );
    const auto delta = goal - origin;
    std::vector<Creature *> bodies;
    const auto clear = [&]( const tripoint_abs_ms &p ) {
        if( !here.inbounds( p ) ) {
            return false;
        }
        const auto t = here.get_bub( p );
        get_creature_tracker().projected_occupants( p, bodies );
        if( std::any_of( bodies.begin(), bodies.end(), [&]( const Creature *other ) {
        return other && other != &who && !other->is_dead_state() && !other->is_hallucination();
        } ) ) {
            return false;
        }
        return ( p == src || !here.veh_at( p ) ) &&
               here.move_cost( t, &cart ) > 0 && guest_floor( here, t ) &&
               !here.has_flag( ter_furn_flag::TFLAG_DEEP_WATER, t ) &&
               !here.has_flag( ter_furn_flag::TFLAG_RAMP_UP, t ) &&
               !here.has_flag( ter_furn_flag::TFLAG_RAMP_DOWN, t ) &&
               !here.has_flag( ter_furn_flag::TFLAG_DESTROY_ITEM, t );
    };
    if( delta.z() || ( delta != tripoint_rel_ms::zero && ( !clear( goal ) || !clear( src + delta ) ) ) ) {
        return false;
    }
    if( delta.x() && delta.y() && ( !clear( src + tripoint_rel_ms( delta.x(), 0, 0 ) ) ||
                                    !clear( src + tripoint_rel_ms( 0, delta.y(), 0 ) ) ) ) {
        return false;
    }

    // Keep the native basket and its contents on a single tile, but publish the
    // walker's fractional motion between crossings. Ease in an off-centre grip.
    auto pose = ground_vehicle_pose( cart );
    const auto anchor = cart.pos_abs() + delta;
    const double stride = std::hypot( next.x - previous.x, next.y - previous.y );
    const auto follow = [stride]( double current, double motion, double target, int tile ) {
        const double moved = current + motion;
        return std::clamp( moved + std::clamp( target - moved, -stride, stride ),
                           tile + 1e-7, tile + 1.0 - 1e-7 );
    };
    pose.x = follow( pose.x, next.x - previous.x, anchor.x() + ( next.x - goal.x() ), anchor.x() );
    pose.y = follow( pose.y, next.y - previous.y, anchor.y() + ( next.y - goal.y() ), anchor.y() );
    pose.speed = 0;

    // A fractional basket can touch up to three more tiles. Don't draw it
    // through walls or another vehicle while the player is still on this tile.
    const auto dest = src + delta;
    const int sx = ( pose.x > anchor.x() + 0.500001 ) - ( pose.x < anchor.x() + 0.499999 );
    const int sy = ( pose.y > anchor.y() + 0.500001 ) - ( pose.y < anchor.y() + 0.499999 );
    if( sx && !clear( dest + tripoint_rel_ms( sx, 0, 0 ) ) ) {
        pose.x = anchor.x() + 0.5;
    }
    if( sy && !clear( dest + tripoint_rel_ms( 0, sy, 0 ) ) ) {
        pose.y = anchor.y() + 0.5;
    }
    if( sx && sy && !clear( dest + tripoint_rel_ms( sx, sy, 0 ) ) ) {
        if( std::abs( pose.x - anchor.x() - 0.5 ) < std::abs( pose.y - anchor.y() - 0.5 ) ) {
            pose.x = anchor.x() + 0.5;
        } else {
            pose.y = anchor.y() + 0.5;
        }
    }
    if( delta == tripoint_rel_ms::zero ) {
        cart.realtime_pose = pose;
        return true;
    }
    for( int i = 0; i < cart.part_count(); ++i ) {
        cart.part( i ).precalc[1] = cart.part( i ).precalc[0];
    }
    cart.pivot_anchor[1] = cart.pivot_anchor[0];
    cart.pivot_rotation[1] = cart.pivot_rotation[0];
    if( !here.displace_vehicle( cart, delta, true, {}, true ) ) {
        return false;
    }
    cart.realtime_pose = pose;
    return true;
}

class foot_collision : public collision_map
{
    public:
        foot_collision( const map &here, const avatar &actor, bool allow_swim = false ) :
            here( here ), actor( actor ), native( here ), allow_swim( allow_swim ) {}

        bool blocks_actor( int x, int y, int z ) const override {
            const tripoint_abs_ms abs( x, y, z );
            if( actor.get_grab_type() == object_type::VEHICLE && actor.pos_abs() + actor.grab_point == abs ) {
                const auto vp = here.veh_at( abs );
                if( vp && hand_cart( vp->vehicle() ) ) {
                    return here.move_cost( here.get_bub( abs ), &vp->vehicle() ) == 0;
                }
            }
            if( native.blocks_actor( x, y, z ) ) {
                return true;
            }
            const tripoint_bub_ms tile = here.get_bub( abs );
            // Native passability already handles closed doors and solid parts.
            // A stationary vehicle's open doorway, aisle, or free seat is walkable.
            const auto part = here.veh_at( tile );
            if( actor.is_mounted() && mount_blocked( actor, here, tile ) ) {
                return true;
            }
            if( vehicle_blocks_walker( part, actor ) ||
                ( !here.supports_zlevels() && !part && !guest_floor( here, tile ) &&
                  !here.has_flag( ter_furn_flag::TFLAG_RAMP_DOWN, tile ) &&
                  !here.has_flag( ter_furn_flag::TFLAG_RAMP_UP, tile ) &&
                  !( allow_swim && ( swimming_tile( here, tile, actor ) || open_drop( here, tile ) ) ) ) ) {
                return true;
            }
            return ( !part && ( !allow_swim || !here.has_flag( ter_furn_flag::TFLAG_SWIMMABLE, tile ) ) &&
                     here.has_flag( ter_furn_flag::TFLAG_DEEP_WATER, tile ) &&
                     !here.has_flag_furn( "BRIDGE", tile ) && !actor.has_flag( waterwalking ) ) ||
                   ( here.has_flag_ter( ter_furn_flag::TFLAG_SMALL_PASSAGE, tile ) &&
                     actor.get_size() > creature_size::medium ) ||
                   ( actor.has_flag( nyctophobia ) && !actor.has_effect( took_xanax ) &&
                     !actor.is_running() && here.ambient_light_at( tile ) < LIGHT_AMBIENT_LIT - 3.0f );
        }

    private:
        const map &here;
        const avatar &actor;
        native_collision_map native;
        bool allow_swim;
};

class npc_walk_collision : public collision_map
{
    public:
        npc_walk_collision( const map &here, const npc &who ) : here( here ), who( who ) {}

        bool blocks_detour( int x, int y, int z ) const override {
            const auto tile = here.get_bub( tripoint_abs_ms( x, y, z ) );
            return blocks_actor( x, y, z ) || here.veh_at( tile ) || here.is_open_air( tile ) ||
                   here.can_see_trap_at( tile, who ) || who.is_dangerous_fields( here.field_at( tile ) );
        }

        bool blocks_actor( int x, int y, int z ) const override {
            const tripoint_bub_ms tile = here.get_bub( tripoint_abs_ms( x, y, z ) );
            if( !here.inbounds( tile ) || !here.passable_through( tile ) ||
                here.has_flag( ter_furn_flag::TFLAG_DOOR, tile ) ) {
                return true;
            }
            const auto part = here.veh_at( tile );
            if( who.is_mounted() && mount_blocked( who, here, tile ) ) {
                return true;
            }
            return vehicle_blocks_walker( part, who );
        }

    private:
        const map &here;
        const npc &who;
};

class monster_collision : public collision_map
{
    public:
        monster_collision( const map &here, const monster &who ) : here( here ), who( who ) {}

        bool blocks_actor( int x, int y, int z ) const override {
            const tripoint_bub_ms tile = here.get_bub( tripoint_abs_ms( x, y, z ) );
            return !here.inbounds( tile ) || !who.can_move_to( tile );
        }

    private:
        const map &here;
        const monster &who;
};

std::uint64_t current_mount_id( const Character &actor )
{
    return actor.is_mounted() ? actor.mounted_creature->realtime_entity_id() : 0;
}

} // namespace

static bool requires_swimming( const map &here, const tripoint_bub_ms &p, const Character &actor )
{
    return here.has_flag( ter_furn_flag::TFLAG_DEEP_WATER, p ) &&
           here.has_flag( ter_furn_flag::TFLAG_SWIMMABLE, p ) &&
           !here.has_flag_furn( "BRIDGE", p ) && !here.veh_at( p ) && !actor.has_flag( waterwalking );
}

bool swimming_tile( const map &here, const tripoint_bub_ms &p, const avatar &actor )
{
    return requires_swimming( here, p, actor );
}

bool mount_blocked( const Character &rider, const map &here, const tripoint_bub_ms &tile )
{
    if( !rider.is_mounted() || tile == rider.pos_bub( here ) ) {
        return false;
    }
    const monster &mount = *rider.mounted_creature;
    return !here.inbounds( tile ) || here.veh_at( tile ) || rider.mount_obstacle( here, tile ) ||
           ( mount.get_size() > creature_size::medium &&
             here.has_flag_ter( ter_furn_flag::TFLAG_SMALL_PASSAGE, tile ) ) ||
           ( requires_swimming( here, tile, rider ) &&
             ( !mount.swims() || mount.get_size() < rider.get_size() + 2 ) );
}

// Match avatar_action::move: only the marked half of a ramp changes level,
// and only when the actor's center actually enters a different tile.
static int ramp_step( const map &area, const tripoint_abs_ms &entry )
{
    const auto p = area.get_bub( entry );
    if( !area.inbounds( p ) || area.veh_at( p ) ) {
        return 0;
    }
    if( area.has_flag( ter_furn_flag::TFLAG_RAMP_UP, p ) ) {
        return 1;
    }
    return area.has_flag( ter_furn_flag::TFLAG_RAMP_DOWN, p ) ? -1 : 0;
}

static bool ramp_landing_clear( map &area, const avatar &who, world_position landing )
{
    const auto tile = containing_tile( landing );
    const auto p = area.get_bub( tile );
    return area.inbounds( p ) && guest_floor( area, p ) && !area.veh_at( p ) &&
           !foot_collision( area, who ).blocks_actor( tile.x(), tile.y(), tile.z() ) &&
           !get_creature_tracker().creature_at( tile ) &&
           native_collision_map( area ).can_place_actor( get_creature_tracker(), tile,
                   landing.x - tile.x(), landing.y - tile.y(), &who );
}

bool mounted_travel_tile( const map &here, const avatar &actor, const tripoint_abs_ms &tile )
{
    return actor.is_mounted() && tile.z() == actor.posz() && here.inbounds( tile ) &&
           !foot_collision( here, actor ).blocks_actor( tile.x(), tile.y(), tile.z() );
}

static bool owns_work( const player_activity &job, std::uint64_t bound_id )
{
    return job && bound_id && job.realtime_work_id == bound_id;
}

void native_player_simulation::bind_work( player_activity &job, std::uint64_t &bound_id,
        std::int64_t &credit, std::chrono::milliseconds &partial )
{
    if( ( !job && !bound_id && credit <= 0 && partial.count() == 0 ) || owns_work( job, bound_id ) ) {
        return;
    }
    // Positive credit belongs to the job. Negative credit is time the
    // character still owes for an action already performed.
    credit = std::min<std::int64_t>( credit, 0 );
    partial = {};
    bound_id = job ? ++next_work_id : 0;
    job.realtime_work_id = bound_id;
}

static bool matches_saved_pace( const player_activity &job, const work_pace_checkpoint &pace )
{
    // work_pace::advance multiplies nominal by elapsed milliseconds while
    // the floor is in effect. Never accept an overflowing saved duration.
    const auto minimum = work_pace::minimum.count();
    return owns_work( job, pace.assignment ) && job.moves_total == pace.moves_total &&
           pace.age_ms >= 0 && pace.age_ms <= minimum &&
           pace.paid_ms >= 0 && pace.paid_ms <= pace.age_ms * world_simulation_settings::max_interaction_rate * 256 &&
           pace.nominal_ms >= 0 &&
           pace.nominal_ms <= std::numeric_limits<std::int64_t>::max() / minimum &&
           ( pace.age_ms < minimum || ( pace.paid_ms == 0 && pace.nominal_ms == 0 ) );
}

native_player_simulation::native_player_simulation( game &owner, map &here, avatar &actor,
        creature_tracker &creatures, weather_manager &weather, timed_event_manager &timed_events,
        scent_map &scent, player_id player, int day_minutes, const save_checkpoint *saved ) :
    owner( owner ), here( here ), actor( actor ), creatures( creatures ), weather( weather ),
    timed_events( timed_events ), scent( scent ),
    restore_projection( creatures.continuous_projection() ), player( player ), day_minutes( day_minutes ),
    core( day_minutes, saved ? saved->simulation : simulation_checkpoint{} ),
    actor_id( core.create_entity( entity_kind::player, saved_position( actor ),
                                  entity_id{ actor.realtime_entity_id() } ) ),
    last_body_calendar( calendar::turn )
{
    const double heading = saved ? saved->view_heading : 90.0;
    if( !core.bind_player( player, actor_id, heading ) ) {
        throw std::invalid_argument( "Invalid local player identity" );
    }
    actor.set_realtime_entity_id( actor_id.value );
    actor.stomach.set_status_time( player_status_time(
                                      std::chrono::duration_cast<std::chrono::seconds>( core.time().action_time ) ) );
    sync_sleep_state();
    // bind_work assigns a fresh local ID. Compare the two serialized records first.
    const bool same_activity = saved && actor.activity && saved->activity == actor.activity.id().str() &&
                               saved->activity_moves_left == actor.activity.moves_left &&
                               ( !saved->activity_pace || matches_saved_pace( actor.activity, *saved->activity_pace ) );
    bind_work( actor.activity, work_id, activity_move_credit, craft_elapsed );
    if( saved ) {
        last_body_action = std::chrono::duration_cast<std::chrono::seconds>( core.time().action_time );
        if( saved->last_body_turn ) {
            const auto age = to_turn<std::int64_t>( calendar::turn ) - *saved->last_body_turn;
            if( age >= 0 && age <= local_simulation::sleep_calendar_multiplier *
                world_simulation_settings::minutes_per_game_day / day_minutes + 1 ) {
                last_body_calendar = time_point::from_turn( *saved->last_body_turn );
            }
        }
        if( same_activity && saved->activity_pace ) {
            const auto &pace = *saved->activity_pace;
            local_pace.assignment = work_id;
            local_pace.age = std::chrono::milliseconds( pace.age_ms );
            local_pace.paid = std::chrono::milliseconds( pace.paid_ms );
            local_pace.nominal = std::chrono::milliseconds( pace.nominal_ms );
        }
        const std::int64_t max_credit = static_cast<std::int64_t>( std::numeric_limits<int>::max() ) *
                                        activity_units_per_move;
        if( saved->activity_move_credit >= -max_credit && saved->activity_move_credit <= max_credit &&
            ( saved->activity_move_credit < 0 || ( same_activity && !is_instant_activity( actor.activity ) ) ) ) {
            activity_move_credit = saved->activity_move_credit;
            interaction_cost = std::max<std::int64_t>( 0, -activity_move_credit );
        }
        if( same_activity && ( actor.activity.id() == craft_activity || actor.activity.id() == build_activity ||
                               is_realtime_disassembly( actor.activity ) ) &&
            saved->craft_elapsed_ms >= 0 && saved->craft_elapsed_ms < 1000 ) {
            craft_elapsed = std::chrono::milliseconds( saved->craft_elapsed_ms );
        }
        // Legacy checkpoints kept unbilled throttle time on the avatar.
        if( saved->vehicle_fuel_elapsed_ms > 0 && saved->vehicle_fuel_elapsed_ms < 1000 ) {
            if( vehicle *veh = driven_vehicle( here, actor ) ) {
                veh->consume_realtime_drive( here, saved->vehicle_fuel_elapsed_ms );
            }
        }
        local_combat.next_attack = std::chrono::milliseconds( saved->next_attack_ms );
        next_escape_attempt = std::chrono::milliseconds( saved->next_escape_ms );
        distance_since_footstep = saved->distance_since_footstep;
        stamina_effort = saved->stamina_effort;
    }
    creatures.set_continuous_projection( true );
    sync_monsters();
    sync_npcs();
    sync_vehicles();
    sync_key_items();
    owner.set_safe_mode( SAFE_MODE_OFF );
    sounds::clear_realtime_markers();
    weather.update_weather();
    // A loot walk saves the actual load and the remaining source tiles. Replan
    // after loading instead of restoring a stale route or picking up twice.
    const auto pending = actor.get_destination_activity();
    if( is_loot_job( pending.id() ) && pending.get_str_value( 1 ) == "live_loot" ) {
        actor.clear_destination();
        if( !actor.activity && !actor.is_dead_state() && !actor.in_sleep_state() ) {
            actor.activity = pending;
        }
    }
    // Replan against the loaded map. Never reuse bubble-relative waypoints from the save.
    if( saved && saved->zone_walk && !saved->walking_overmap && can_start_interaction() &&
        !actor.in_vehicle && !actor.is_mounted() ) {
        const auto &walk = *saved->zone_walk;
        const activity_id job( walk.job );
        const tripoint_abs_ms site( walk.x, walk.y, walk.z );
        if( valid_zone_walk( job, actor, here, site, walk.fertilizer, walk.blueprint,
                             walk.vehicle_id, walk.part_id ) ) {
            player_activity resumed( job );
            if( job == fertilize_activity ) {
                resumed.str_values = { walk.fertilizer };
            }
            actor.assign_activity( resumed );
        }
    }
    if( saved && saved->local_walk && !saved->zone_walk && !saved->walking_overmap &&
        can_start_interaction() && !actor.in_vehicle && !actor.is_mounted() &&
        !actor.is_hauling() && actor.get_grab_type() == object_type::NONE ) {
        const auto &point = *saved->local_walk;
        const tripoint_abs_ms target( point[0], point[1], point[2] );
        const auto origin = actor.pos_abs();
        // Reject malformed coordinates before subtracting the bubble origin.
        if( target.z() == origin.z() && target != origin &&
            std::abs( static_cast<long long>( target.x() ) - origin.x() ) < MAPSIZE_X &&
            std::abs( static_cast<long long>( target.y() ) - origin.y() ) < MAPSIZE_Y &&
            here.inbounds( target ) && !here.veh_at( target ) ) {
            start_local_walk( target );
        }
    }
    // A map preview also uses omt_path. Only resume an explicitly active walk.
    if( saved && saved->walking_overmap && !actor.omt_path.empty() ) {
        const auto destination = actor.omt_path.front();
        actor.omt_path.clear();
        if( saved->travel_mount_id != current_mount_id( actor ) ||
            actor.is_mounted() != ( saved->travel_mount_id != 0 ) || actor.is_hauling() ||
            actor.get_grab_type() != object_type::NONE ) {
            return;
        }
        if( destination == actor.pos_abs_omt() ) {
            const auto center = midpoint( project_bounds<coords::ms>( destination ) );
            if( square_dist( actor.pos_abs(), center ) <= 2 ) {
                add_msg( m_info, _( "You have reached your destination." ) );
            } else if( can_start_interaction() && !actor.in_vehicle ) {
                actor.omt_path.push_back( destination );
                walking_overmap = true;
                if( !plan_walk_segment() ) {
                    cancel_local_travel();
                    add_msg( m_info, _( "You cannot reach that destination." ) );
                }
            }
        } else if( !start_overmap_walk( destination ) ) {
            add_msg( m_info, _( "You cannot reach that destination." ) );
        }
    }
}

// Non-owning, just like guest_actor::body. Remove bindings before the
// admission server releases its avatars. Never look up an unassigned ID.
static std::map<int, avatar *> remote_bodies;
struct queued_notice {
    std::string text;
    game_message_type type;
};
static std::map<const avatar *, std::deque<queued_notice>> guest_notices;
static std::map<const avatar *, bool> guest_hits;

void record_attack_contact( const Creature *source, const Creature &target )
{
    if( !source || source == &target || !source->is_avatar() ) {
        return;
    }
    const avatar *actor = source->as_avatar();
    if( const auto it = guest_hits.find( actor ); it != guest_hits.end() ) {
        it->second = true;
    } else if( g && actor == &get_avatar() ) {
#if defined(TILES) && defined(ENABLE_FP3D)
        fp3d_hit_marker::pending = true;
#endif
    }
}

bool guest_hit_pending( const avatar &recipient )
{
    const auto it = guest_hits.find( &recipient );
    return it != guest_hits.end() && it->second;
}

void consume_guest_hit( const avatar &recipient )
{
    if( const auto it = guest_hits.find( &recipient ); it != guest_hits.end() ) {
        it->second = false;
    }
}

void queue_guest_notice( const avatar &recipient, const std::string &text, game_message_type type )
{
    const auto owner = remote_bodies.find( recipient.getID().get_value() );
    if( text.empty() || owner == remote_bodies.end() || owner->second != &recipient ) {
        return;
    }
    auto &queue = guest_notices[&recipient];
    if( queue.size() == 64 ) {
        queue.pop_front();
    }
    queue.push_back( { text, type } );
}

const std::string *guest_notice( const avatar &recipient )
{
    const auto it = guest_notices.find( &recipient );
    return it == guest_notices.end() || it->second.empty() ? nullptr : &it->second.front().text;
}

game_message_type guest_notice_type( const avatar &recipient )
{
    const auto it = guest_notices.find( &recipient );
    return it == guest_notices.end() || it->second.empty() ? m_neutral : it->second.front().type;
}

void consume_guest_notice( const avatar &recipient )
{
    const auto it = guest_notices.find( &recipient );
    if( it != guest_notices.end() ) {
        it->second.pop_front();
        if( it->second.empty() ) {
            guest_notices.erase( it );
        }
    }
}

thread_local const scoped_player_messages *scoped_player_messages::current = nullptr;

scoped_player_messages::scoped_player_messages( const Character *recipient ) :
    recipient( current && !current->recipient ? nullptr : recipient ), previous( current )
{
    current = this;
}

scoped_player_messages::~scoped_player_messages()
{
    current = previous;
}

bool scoped_player_messages::redirect( const std::string &text, game_message_type type )
{
    if( !current ) {
        return false;
    }
    if( !current->recipient ) {
        return true;
    }
    const avatar *recipient = current->recipient->as_avatar();
    if( !recipient || ( g && recipient == &get_avatar() ) ) {
        return false;
    }
    // A disconnected, unadmitted or replaced guest cannot fall back to the host's log.
    queue_guest_notice( *recipient, text, type );
    return true;
}

const std::map<int, avatar *> &online_guests()
{
    return remote_bodies;
}

furniture_offset furniture_drag::at( double x, double y ) const
{
    return { tile, { static_cast<float>( std::clamp( x + grip.x - tile.x() - .5, -1., 1. ) ),
                     static_cast<float>( std::clamp( y + grip.y - tile.y() - .5, -1., 1. ) ) } };
}

std::optional<furniture_drag> dragging_furniture( const avatar &who )
{
    const player_activity &job = who.activity;
    if( who.get_grab_type() != object_type::FURNITURE || job.id() != furniture_activity ||
        job.moves_left != 0 || job.coords.size() != 2 || job.values.size() != 1 ||
        job.get_str_value( 0 ) != "realtime_furniture" ) {
        return std::nullopt;
    }
    const auto tile = job.coords[job.values.front() == 1 ? 1 : 0];
    if( tile.z() != who.pos_abs().z() || square_dist( tile, who.pos_abs() ) > 2 ) {
        return std::nullopt;
    }
    return furniture_drag{ tile, who.grab_point.xy().raw() };
}

std::vector<furniture_offset> local_furniture_offsets()
{
    std::vector<furniture_offset> result;
    if( g && get_creature_tracker().continuous_projection() ) {
        const auto add = [&]( const avatar &who ) {
            if( const auto drag = dragging_furniture( who ) ) {
                const auto pos = saved_position( who );
                result.push_back( drag->at( pos.x, pos.y ) );
            }
        };
        add( get_avatar() );
        for( const auto &remote : online_guests() ) {
            add( *remote.second );
        }
    }
    return result;
}

avatar *guest_at( const tripoint_abs_ms &pos )
{
    for( const auto &entry : remote_bodies ) {
        if( entry.second->pos_abs() == pos && !entry.second->is_dead_state() ) {
            return entry.second;
        }
    }
    return nullptr;
}

Character *remote_passenger( const character_id &id )
{
    const auto it = remote_bodies.find( id.get_value() );
    return it == remote_bodies.end() ? nullptr : it->second;
}

static void forget_body( const avatar *body )
{
    forget_guest_progress( body );
    guest_hits.erase( body );
    guest_notices.erase( body );
    for( auto it = remote_bodies.begin(); it != remote_bodies.end(); ++it ) {
        if( it->second == body ) {
            remote_bodies.erase( it );
            return;
        }
    }
}

// Hold the previous windows until surviving monsters have either changed
// owner or been returned to the overmap. Speculative spawn/stair views do
// not participate until a player has actually entered them.
using monster_windows = std::vector<std::shared_ptr<map>>;
static monster_windows active_windows;
static tripoint_abs_sm last_primary_origin;

const monster_windows &active_regions()
{
    return active_windows;
}

static map *window_at( const monster_windows &windows, const tripoint_abs_ms &pos )
{
    for( const auto &window : windows ) {
        if( window->inbounds( pos ) ) {
            return window.get();
        }
    }
    return nullptr;
}

bool monster_region_active( const tripoint_abs_ms &pos )
{
    return window_at( active_windows, pos ) != nullptr;
}

static std::set<tripoint_abs_sm> spawning;

bool spawn_in_region( const map &area, const tripoint_abs_sm &pos, bool entering )
{
    const auto tile = project_to<coords::ms>( pos );
    if( reality_bubble().inbounds( tile ) || !area.inbounds( tile ) ) {
        return false;
    }
    map *owner = window_at( active_windows, tile );
    // During entry active_windows still describes the previous set. During a
    // calendar tick it instead identifies the sole owner of a shared submap.
    return entering ? !owner && spawning.insert( pos ).second : owner == &area;
}

void spawn_region_hordes()
{
    for( const auto &window : active_windows ) {
        const swap_map context( *window );
        window->spawn_monsters( false );
    }
}

void load_region_npcs( game &owner )
{
    for( const auto &window : active_windows ) {
        const swap_map context( *window );
        owner.load_npcs( window.get() );
    }
}

static void reconcile_windows( game &owner, monster_windows next )
{
    map &primary = reality_bubble();
    if( active_windows == next && ( next.empty() || last_primary_origin == primary.get_abs_sub() ) ) {
        return;
    }
    last_primary_origin = primary.get_abs_sub();
    // Despawning erases entries from the tracker, so keep a stable snapshot.
    const auto previous = get_creature_tracker().get_monsters_list();
    for( const auto &mon : previous ) {
        const auto pos = mon->pos_abs();
        if( mon->is_dead() || primary.inbounds( pos ) || window_at( next, pos ) ) {
            continue;
        }
        if( map *old = window_at( active_windows, pos ) ) {
            const swap_map context( *old );
            owner.despawn_monster( *mon );
        }
    }
    // The overmap owns the NPC. Only release its active reference when
    // neither the primary map nor another connected player covers it.
    std::vector<character_id> leaving;
    for( npc &person : owner.all_npcs() ) {
        const auto pos = person.pos_abs();
        if( !primary.inbounds( pos ) && !window_at( next, pos ) && window_at( active_windows, pos ) ) {
            person.on_unload();
            leaving.push_back( person.getID() );
        }
    }
    for( const auto &id : leaving ) {
        owner.remove_npc( id );
    }
    spawning.clear();
    for( const auto &window : next ) {
        const swap_map context( *window );
        window->spawn_monsters( true );
    }
    spawning.clear();
    active_windows = std::move( next );
    load_region_npcs( owner );
}

native_player_simulation::~native_player_simulation()
{
    MAPBUFFER.stop_stream();
    weapon_mode::clear_guards();
    creature_progress::actions.clear();
    monster_attack::flashes().clear();
    monster_fall::active.clear();
    life::revived.clear();
    life::local.clear();
    evolution::clear();
#if defined(TILES) && defined(ENABLE_FP3D)
    fp3d_debris::reset();
#endif
    reconcile_windows( owner, {} );
    for( const auto &entry : guests ) {
        forget_body( entry.second.body );
    }
    actor.stomach.set_status_time( std::nullopt );
    owner.clear_realtime_combat_effects();
    sounds::clear_realtime_markers();
    if( actor.set_realtime_view_heading( std::nullopt ) ) {
        here.invalidate_visibility_cache();
    }
    creatures.set_continuous_projection( restore_projection );
}

namespace
{
class guest_region final : public map
{
    public:
        weather_manager local_weather;
        explicit guest_region( bool levels = false ) : map( MAPSIZE, levels ) {
            // Releasing a read-through view must not reload the host's NPCs.
            main_cleanup_override( false );
        }
        void refresh_vehicles() {
            const int level = get_abs_sub().z();
            clear_vehicle_list( level );
            for( int x = 0; x < getmapsize(); ++x ) {
                for( int y = 0; y < getmapsize(); ++y ) {
                    if( const auto *sm = MAPBUFFER.find_loaded( get_abs_sub() + point( x, y ) ) ) {
                        update_vehicle_list( sm, level );
                    }
                }
            }
            rebuild_vehicle_level_caches();
        }
        void refresh() {
            refresh_vehicles();
            const int level = get_abs_sub().z();
            invalidate_map_cache( level );
            build_map_cache( level );
        }
};

std::vector<std::weak_ptr<guest_region>> regions;

bool covers_view( const map &area, const tripoint_abs_ms &p )
{
    constexpr point radius( MAX_VIEW_DISTANCE, MAX_VIEW_DISTANCE );
    // The primary lightmap belongs to the host's current floor. A guest
    // upstairs needs a separate light cache, even at the same x/y position.
    return area.get_abs_sub().z() == p.z() && area.inbounds( p - radius ) && area.inbounds( p + radius );
}
}

map *active_view_map( const tripoint_abs_ms &eye )
{
    if( covers_view( reality_bubble(), eye ) ) {
        return &reality_bubble();
    }
    for( const auto &area : active_windows ) {
        if( covers_view( *area, eye ) ) {
            return area.get();
        }
    }
    return nullptr;
}

bool guest_watches_spawn( const tripoint_abs_ms &pos )
{
    for( const auto &entry : online_guests() ) {
        const avatar &viewer = *entry.second;
        const auto eye = viewer.pos_abs();
        if( eye.z() != pos.z() || square_dist( eye, pos ) > MAX_VIEW_DISTANCE ||
            viewer.is_dead_state() || viewer.is_blind() || viewer.in_sleep_state() ) {
            continue;
        }
        // A candidate in the shared fringe may lie on the host's map even
        // when the observer is entirely outside it. Trace in the eye's map.
        map *view = active_view_map( eye );
        if( !view ) {
            continue;
        }
        const swap_map context( *view );
        const auto tile = view->get_bub( pos );
        if( sees_tile( viewer, *view, tile ) ) {
            return true;
        }
    }
    return false;
}

// Only the owner's work budget is multiplied. Actors, side effects and
// completion callbacks keep a single owner even when several peers help.
static bool shared_work( const player_activity &job )
{
    if( !job || !job.realtime_work_id ) {
        return false;
    }
    const auto &id = job.id();
    if( const auto rule = assistance_override( id.str() ) ) {
        return *rule;
    }
    if( is_realtime_site_work( job ) || timed_site_work( job ) || is_butchery_activity( id ) ||
        is_realtime_disassembly( job ) || is_realtime_single_repair( job ) || is_loot_job( id ) ) {
        return true;
    }
    if( personal_work_activity( id ) ) {
        return id != shave_activity && id != haircut_activity && id != meditate_activity &&
               id != play_pet_activity && id.str() != "ACT_OUTFIT_SWAP";
    }
    // Dispatchers, personal actions, waiting and the calendar are not work.
    return id == craft_activity || id == build_activity || id == pulp_activity ||
           id == vehicle_work_activity || id == furniture_activity || id == liquid_activity ||
           id == fertilize_activity || id == crank_activity || id == toolmod_activity ||
           id.str() == "ACT_BASH" || id.str() == "ACT_REALTIME_PROCESSOR" ||
           id.str() == "ACT_BIKERACK_RACKING" || id.str() == "ACT_BIKERACK_UNRACKING" ||
           ( id == move_items_activity && job.get_str_value( 0 ) == "realtime_haul" );
}

const avatar *native_player_simulation::worker_for( std::uint64_t entity ) const
{
    if( entity && actor.realtime_entity_id() == entity ) {
        return &actor;
    }
    for( const auto &[endpoint, guest] : guests ) {
        if( guest.entity.value == entity ) {
            const auto state = core.player_input( endpoint );
            return guest.active && state && state->connected ? guest.body : nullptr;
        }
    }
    return nullptr;
}

int native_player_simulation::crew_size( const avatar &who ) const
{
    int count = 1;
    for( const auto &entry : helpers ) {
        if( entry.second.entity == who.realtime_entity_id() && owns_work( who.activity, entry.second.work ) ) {
            ++count;
        }
    }
    return count;
}

const avatar &native_player_simulation::work_owner( const avatar &viewer ) const
{
    if( !viewer.activity && !viewer.is_dead_state() && !viewer.in_sleep_state() ) {
        const auto it = helpers.find( viewer.realtime_entity_id() );
        if( it != helpers.end() ) {
            const auto *lead = worker_for( it->second.entity );
            if( lead && !lead->is_dead_state() && !lead->in_sleep_state() &&
                owns_work( lead->activity, it->second.work ) ) {
                return *lead;
            }
        }
    }
    return viewer;
}

std::optional<std::chrono::milliseconds> native_player_simulation::remaining_for( const avatar &worker )
{
    if( &worker == &actor ) {
        return estimated_activity_time();
    }
    for( const auto &[endpoint, guest] : guests ) {
        if( guest.body == &worker ) {
            return guest_activity_time( endpoint );
        }
    }
    return std::nullopt;
}

std::optional<float> native_player_simulation::liquid_progress( const avatar &worker ) const
{
    const auto &job = worker.activity;
    if( job.id() != liquid_activity || job.moves_total <= 0 ||
        job.moves_total >= calendar::INDEFINITELY_LONG ) {
        return std::nullopt;
    }
    // Liquids settle only at whole native seconds. Include the current batch's
    // fractional work in the HUD without spending any liquid ahead of time.
    const auto progress = [&]( std::uint64_t bound, std::int64_t credit ) {
        const double partial = owns_work( job, bound ) ?
                               static_cast<double>( credit ) / activity_units_per_move : 0.0;
        return static_cast<float>( std::clamp( 1.0 - ( job.moves_left - partial ) / job.moves_total,
                                              0.0, 1.0 ) );
    };
    if( &worker == &actor ) {
        return progress( work_id, activity_move_credit );
    }
    for( const auto &entry : guests ) {
        const auto &guest = entry.second;
        if( guest.body == &worker ) {
            return progress( guest.work_id, guest.work_credit );
        }
    }
    return std::nullopt;
}

work_status native_player_simulation::work_for( const avatar &who ) const
{
    work_status status;
    if( who.is_dead_state() || who.in_sleep_state() ) {
        return status;
    }
    if( who.activity ) {
        status.activity = who.activity.id().str();
        status.listening = who.activity.id() == scripted_work && who.activity.str_values.size() == 2 &&
                           who.activity.str_values.back() == "sonia_performance";
        if( shared_work( who.activity ) ) {
            status.work = who.activity.realtime_work_id;
            status.participants = crew_size( who );
        }
    } else if( const avatar &lead = work_owner( who ); &lead != &who ) {
        status.helping = lead.realtime_entity_id();
        status.activity = lead.activity.id().str();
        status.participants = crew_size( lead );
    }
    return status;
}

bool native_player_simulation::can_assist( const avatar &helper, assist_target target ) const
{
    const avatar *lead = worker_for( target.entity );
    if( !lead || lead == &helper || worker_for( helper.realtime_entity_id() ) != &helper ||
        !owns_work( lead->activity, target.work ) || !shared_work( lead->activity ) ||
        helper.activity || helper.is_dead_state() || helper.in_sleep_state() ||
        helper.is_mounted() || helper.is_underwater() || helper.is_hauling() ||
        helper.controlling_vehicle || helper.get_grab_type() != object_type::NONE ||
        lead->is_dead_state() || lead->in_sleep_state() || lead->posz() != helper.posz() ||
        square_dist( lead->pos_abs(), helper.pos_abs() ) > 1 ) {
        return false;
    }
    map *area = &here;
    for( const auto &entry : guests ) {
        if( entry.second.body == &helper && entry.second.region ) {
            area = entry.second.region.get();
        }
    }
    const swap_map context( *area );
    return area->inbounds( helper.pos_abs() ) && area->inbounds( lead->pos_abs() ) &&
           helper.sees( *area, *lead ) && area->clear_path( helper.pos_bub( *area ),
                   lead->pos_bub( *area ), 1, 1, 100 );
}

bool native_player_simulation::assist( avatar &helper, assist_target target, bool stop )
{
    const auto id = helper.realtime_entity_id();
    if( stop ) {
        const auto it = helpers.find( id );
        if( it == helpers.end() || it->second.entity != target.entity ||
            it->second.work != target.work || worker_for( id ) != &helper ) {
            return false;
        }
        helpers.erase( it );
        refresh_work_speed();
        return true;
    }
    if( !can_assist( helper, target ) ) {
        return false;
    }
    if( &helper == &actor ) {
        cancel_local_travel();
    } else {
        for( auto &entry : guests ) {
            if( entry.second.body == &helper ) {
                entry.second.stop_travel();
            }
        }
    }
    helpers[id] = target;
    refresh_work_speed();
    return true;
}

void native_player_simulation::leave_work( const avatar &who )
{
    const auto id = who.realtime_entity_id();
    for( auto it = helpers.begin(); it != helpers.end(); ) {
        if( it->first == id || it->second.entity == id ) {
            it = helpers.erase( it );
        } else {
            ++it;
        }
    }
}

void native_player_simulation::refresh_helpers()
{
    if( helpers.empty() ) {
        return;
    }
    const auto check = [&]( player_id endpoint, const avatar &who ) {
        const auto it = helpers.find( who.realtime_entity_id() );
        if( it == helpers.end() ) {
            return;
        }
        const auto state = core.player_input( endpoint );
        if( !state || !state->connected || state->movement.x || state->movement.y ||
            state->combat.cancel_pressed || state->combat.aim_held || state->combat.primary_held ||
            state->combat.primary_pressed || state->combat.reload_pressed || !can_assist( who, it->second ) ) {
            helpers.erase( it );
        }
    };
    check( player, actor );
    for( const auto &entry : guests ) {
        check( entry.first, *entry.second.body );
    }
}

bool fling_queue::advance( std::uint64_t id, Creature &who, const tripoint_abs_ms &tile,
                           std::chrono::milliseconds dt )
{
    auto it = flights.find( id );
    if( it == flights.end() ) {
        return false;
    }
    // Resolve only against a currently enrolled actor in its own map window.
    // Extract first: traps and impacts may themselves launch another flight.
    auto node = flights.extract( it );
    auto &f = node.mapped();
    if( who.is_dead_state() || f.tile != tile ) {
        return false;
    }
    if( !f.move( who, f.path.advance( dt ) ) && !who.is_dead_state() ) {
        f.tile = who.pos_abs();
        f.tick = tick;
        flights.insert( std::move( node ) );
    }
    return true;
}

static bool is_live_picker( const activity_id &id )
{
    return id.str() == "ACT_ARMOR_LAYERS" || consume_activity_actor::is_consume_menu( id );
}

void native_player_simulation::refresh_work_speed()
{
    // Match the entire roster, including helpers, to the *same* assignments.
    // Switching jobs without an idle tick must end the previous acceleration.
    std::vector<std::pair<std::uint64_t, std::uint64_t>> group;
    const auto enroll = [&]( const avatar &who ) {
        if( who.is_dead_state() ) {
            return true;
        }
        const auto &job = work_owner( who ).activity;
        if( who.in_sleep_state() || !job || !job.realtime_work_id ||
            job.id() == try_sleep_activity || job.id() == casting_activity ||
            job.id() == glide_activity || job.id() == autodrive_activity ||
            job.id() == overmap_travel_activity || is_live_picker( job.id() ) ||
            ( job.moves_left <= 0 && ( job.id() == pull_activity ||
                                      job.id()->based_on() != based_on_type::NEITHER ) ) ) {
            return false;
        }
        group.emplace_back( who.realtime_entity_id(), job.realtime_work_id );
        return true;
    };
    if( room_clock && enroll( actor ) ) {
        for( const auto &[endpoint, remote] : guests ) {
            if( !remote.active ) {
                continue;
            }
            const auto state = core.player_input( endpoint );
            if( state && state->connected && !enroll( *remote.body ) ) {
                group.clear();
                break;
            }
        }
    }
    if( group != work_group ) {
        work_group = std::move( group );
        ++speed_revision;
        accelerated = false;
    }
}

bool native_player_simulation::toggle_work_speed( const avatar &requester, std::uint64_t offer )
{
    refresh_work_speed();
    if( !offer || offer != work_speed_offer() || requester.is_dead_state() ||
        worker_for( requester.realtime_entity_id() ) != &requester ) {
        return false;
    }
    accelerated = !accelerated;
    ++speed_revision;
    return true;
}

std::vector<game_event> native_player_simulation::step( std::chrono::milliseconds elapsed,
        const std::vector<command_envelope> &commands )
{
    const auto pos = actor.pos_abs();
    const scoped_crash_stage stage( guests.empty() ? "solo step (ms)" : "host step (ms)",
                                    pos.x(), pos.y(), pos.z() );
    if( accelerated ) {
        refresh_work_speed();
    }
    auto events = step_once( elapsed, commands );
    refresh_work_speed();
    // Advance ordinary simulation ticks, preserving fractional calendar time,
    // interaction scaling and crew bonuses. Never replay an input edge.
    for( int i = 1; accelerated && i < work_speed_factor; ++i ) {
        const bool changed = actor_pose_changed;
        auto extra = step_once( elapsed, {} );
        actor_pose_changed |= changed;
        events.insert( events.end(), std::make_move_iterator( extra.begin() ),
                       std::make_move_iterator( extra.end() ) );
        refresh_work_speed();
    }
    // Sample the authoritative result once, after collision, vehicle motion
    // and any accelerated ticks. Never load a guest region just to predict it.
    std::vector<mapbuffer::travel_sample> travel;
    travel.reserve( guests.size() + 1 );
    const auto sample = [&]( const avatar &who, map &area ) {
        if( who.is_dead_state() ) {
            return;
        }
        const auto position = saved_position( who );
        double kmh = 0;
        if( who.in_vehicle && area.inbounds( who.pos_abs() ) ) {
            if( const auto part = area.veh_at( who.pos_bub( area ) ) ) {
                kmh = std::abs( static_cast<double>( part->vehicle().velocity ) ) * 0.01609344;
            }
        }
        travel.push_back( { who.realtime_entity_id(), who.pos_abs(), position.x, position.y,
                            who.in_vehicle, who.is_running(), kmh } );
    };
    sample( actor, here );
    for( const auto &[endpoint, remote] : guests ) {
        if( remote.active && remote.body ) {
            const auto input = core.player_input( endpoint );
            if( input && input->connected ) {
                sample( *remote.body, remote.region ? *remote.region : here );
            }
        }
    }
    MAPBUFFER.prepare_travel( travel, elapsed.count() * 0.001 );
    return events;
}

std::vector<game_event> native_player_simulation::step_once( std::chrono::milliseconds elapsed,
        const std::vector<command_envelope> &commands )
{
    using wall_clock = std::chrono::steady_clock;
    constexpr std::array<const char *, 14> stages{
        "realtime_regions", "realtime_calendar_environment", "realtime_monster_sync",
        "realtime_npc_sync", "realtime_player", "realtime_monster_updates",
        "realtime_npc_updates", "realtime_world_effects", "realtime_actor_cleanup",
        "realtime_actor_resync", "realtime_encounters", "realtime_vehicle_sync",
        "realtime_item_sync", "realtime_finalize"
    };
    std::array<wall_clock::time_point, stages.size() + 1> timings;
    size_t next_mark = 0;
    const auto mark = [&]() {
        if( sample_step ) {
            timings[next_mark++] = wall_clock::now();
        }
    };
    mark();
    actor_pose_changed = false;
    flings.begin_step();
    monster_windows next;
    for( const auto &[endpoint, remote] : guests ) {
        guest_map( endpoint );
        if( remote.active && remote.region && !remote.body->is_dead_state() &&
            std::find( next.begin(), next.end(), remote.region ) == next.end() ) {
            next.push_back( remote.region );
        }
    }
    reconcile_windows( owner, std::move( next ) );
    // Discard stale part pointers after a shared vehicle moved or was removed.
    for( const auto &entry : regions ) {
        if( auto region = entry.lock() ) {
            region->refresh_vehicles();
        }
    }
    mark();
    const auto previous_calendar_elapsed = core.time().calendar_elapsed;
    const auto previous_action_time = core.time().action_time;
    const auto previous_action_second = std::chrono::duration_cast<std::chrono::seconds>(
                                            previous_action_time );
    sync_sleep_state();
    std::vector<game_event> events = core.step( elapsed, commands );
    const auto game_elapsed = core.time().calendar_elapsed - previous_calendar_elapsed;
    const time_duration calendar_turns = update_clocks( previous_calendar_elapsed );
    mark();
    sync_monsters();
    mark();
    sync_npcs();
    mark();
    refresh_helpers();
    // Advance before resolving this step's attacks, so new hits receive the full duration.
    weapon_mode::advance( actor, elapsed );
    for( auto &entry : guests ) {
        if( entry.second.active ) {
            weapon_mode::advance( *entry.second.body, elapsed );
        }
    }
    for( auto &entry : monsters ) {
        weapon_mode::advance( *entry.second.actor, elapsed );
    }
    for( npc &person : owner.all_npcs() ) {
        weapon_mode::advance( person, elapsed );
    }
    // Bind all seats before any of them can deal damage. Use the last held
    // state, never a buffered click, and drop guards for disconnected seats.
    weapon_mode::clear_guards();
    for( auto &[endpoint, remote] : guests ) {
        if( remote.active ) {
            const auto state = core.player_input( endpoint );
            if( state && state->combat.primary_held &&
                ( state->acknowledged_sequence != remote.sequence ||
                  core.time().action_time - remote.last_input <= std::chrono::milliseconds( 400 ) ) ) {
                weapon_mode::hold( *remote.body, true );
            }
        }
    }
    combat_intent input = core.take_combat_input( player );
    if( input.ranged_mutation.empty() && weapon_mode::defense_selected( actor ) ) {
        weapon_mode::hold( actor, input.primary_held );
        input.primary_held = input.primary_pressed = false;
    }
    const auto work_elapsed = work_clock::elapsed( previous_action_time, core.time().action_time );
    bind_work( actor.activity, work_id, activity_move_credit, craft_elapsed );
    const auto bonus = spell_moves::advance( actor, elapsed );
    if( bonus.count() && local_combat.next_attack > core.time().action_time ) {
        local_combat.next_attack = std::max( core.time().action_time, local_combat.next_attack - bonus );
    }
    const bool servicing_robot = actor.activity.id() == robot_service;
    const auto player_work = work_budget( actor, here, local_pace, elapsed, work_elapsed,
                                          craft_elapsed, activity_move_credit, work_id );
    if( flings.contains( actor_id.value ) ) {
        cancel_local_interaction();
        cancel_local_travel();
    } else {
        const auto cast_bonus = actor.activity.id() == casting_activity ? bonus : std::chrono::milliseconds{};
        update_activity( input, game_elapsed, player_work, ( room_clock ? player_work : elapsed ) + cast_bonus );
    }
    if( servicing_robot && actor.activity.id() != robot_service ) {
        // Deactivation removes a living monster from the tracker. Retire its
        // motion and collision body before player movement or AI can run.
        sync_monsters();
    }
    if( input.cancel_pressed || actor.is_dead_state() ) {
        cancel_local_interaction();
    }
    if( input.cancel_pressed || input.primary_pressed || input.aim_held ) {
        cancel_local_travel();
    }
    if( local_interaction && std::any_of( events.begin(), events.end(), [&]( const game_event &event ) {
        return event.local_interaction && event.player.value == player.value &&
               event.command_sequence == interaction_sequence;
    } ) ) {
        auto execute = std::move( local_interaction );
        cancel_local_interaction();
        execute( actor, here );
    }
    complete_instant_activity();
    const auto previous_fraction = actor.realtime_tile_position();
    const auto previous_tile = actor.pos_abs();
    recover_lost_seat( here, actor );
    vehicle *const driven = vehicle_controls_2d && !actor.is_dead_state() ?
                            driven_vehicle( here, actor ) : nullptr;
    const bool launched = flings.advance( actor_id.value, actor, actor.pos_abs(), elapsed );
    if( launched ) {
        local_combat.lower();
        walk_direction = {};
        core.set_position( actor_id, saved_position( actor ) );
        actor_pose_changed = true;
        here.invalidate_visibility_cache();
    } else {
        update_player( driven || actor.is_mounted() || actor.in_vehicle ? elapsed : elapsed + bonus,
                       driven, player_work );
    }
    // A guest driver can move the local passenger inside the same map tile.
    // Commit the local step before the chassis projects all of its riders.
    save_position( actor, player_position() );
    update_guests( elapsed, work_elapsed, game_elapsed );
    if( actor.in_vehicle && !( player_position() == saved_position( actor ) ) ) {
        core.set_position( actor_id, saved_position( actor ) );
        here.invalidate_visibility_cache();
    }
    refresh_helpers();
    if( actor.is_mounted() && actor.mounted_creature->pos_abs() == actor.pos_abs() ) {
        // Publish the same pose before other actors take their movement steps.
        monster &mount = *actor.mounted_creature;
        save_position( mount, player_position() );
        mount.facing = actor.facing;
        const auto entry = monster_entries.find( &mount );
        if( entry != monster_entries.end() ) {
            core.set_position( entry->second->second.id, player_position() );
        }
    }
    if( actor.pos_abs() != previous_tile && !actor.in_vehicle && !actor.is_mounted() &&
        !walking_loot && !actor.is_hauling() && can_start_interaction() && get_option<bool>( "AUTO_PICKUP" ) &&
        ( here.has_items( actor.pos_bub( here ) ) || get_option<bool>( "AUTO_PICKUP_ADJACENT" ) ) &&
        ( !get_option<bool>( "AUTO_PICKUP_SAFEMODE" ) || !owner.is_hostile_nearby() ) ) {
        Pickup::autopickup( actor.pos_bub( here ) );
        // The native adjacent pickup can queue one activity for each of the nine tiles.
        for( int tiles = 0; tiles < 9 && actor.activity.id() == pickup_activity; ++tiles ) {
            complete_instant_activity();
        }
    }
    std::optional<int> view_heading;
    if( get_option<bool>( "REALTIME_DIRECTIONAL_VISION" ) ) {
        double degrees = core.player_input( player )->view_heading_degrees;
        if( vehicle_controls_2d ) {
            if( const vehicle *veh = driven_vehicle( here, actor ) ) {
                degrees = to_degrees( veh->face.dir() ) + 90.0;
            }
        }
        view_heading = static_cast<int>( std::lround( std::remainder( degrees, 360.0 ) ) );
    }
    if( actor.set_realtime_view_heading( view_heading ) ||
        actor.realtime_tile_position() != previous_fraction ) {
        here.invalidate_visibility_cache();
    }
    if( !launched ) {
        update_combat( actor, here, actor_id, local_combat, input, elapsed + bonus, activity_move_credit >= 0 );
    }
    mark();
    const auto monster_time = core.time().action_time;
    if( !life::local.empty() ) {
        life::expire( life::local, life::clock::now() );
        actor_pose_changed = true;
    }
    static const efftype_id fall_effect( "downed" );
    const auto sample_fall = [&]( const monster &who ) {
        using namespace std::chrono_literals;
        const auto id = who.realtime_entity_id();
        static const efftype_id countdown( "countdown" );
        if( who.has_effect( countdown ) && who.has_special( "KAMIKAZE" ) && !who.is_dead() ) {
            // Native bomb processing owns the actual blast.
            const auto left = who.realtime_next_status - monster_time + 1000ms *
                              std::max( 0, to_turns<int>( who.get_effect( countdown ).get_duration() ) - 2 );
            const int tick = left >= 1s ? 6 + static_cast<int>( monster_time.count() / 90 % 6 ) :
                             std::clamp( 19 - static_cast<int>( left.count() / 90 ), 8, 19 );
            monster_attack::flashes()[id] = { monster_time, monster_attack::detonate, monster_attack::first + tick };
        }
        static const efftype_id raising( "raising" );
        if( who.has_effect( raising ) && !who.is_dead() ) {
            // The necromancer spends several decisions charging before a
            // corpse is ready. Never show the release on a failed search.
            const int phase = static_cast<int>( monster_time.count() / 85 % 16 );
            monster_attack::flashes()[id] = { monster_time, monster_attack::revive,
                                              monster_attack::first + 8 + std::abs( phase - 8 ) };
        }
        auto &tracks = monster_fall::active;
        if( !who.has_effect( fall_effect ) || who.is_dead() ) {
            // Native monsters sometimes stand on their very first move. Finish
            // the visual push without adding downed turns or consuming moves.
            if( !life::revived.empty() && !who.is_dead() && life::rising( life::pose( &who, id ) ) &&
                monster_attack::pose( id ) < 0 ) {
                auto &track = tracks.try_emplace( id, monster_fall::track{ monster_time, monster_time } ).first->second;
                // A native revived monster can be down until a successful
                // strength roll. With no expiry to anticipate, start the push
                // from the held pose once the game actually clears downed.
                if( monster_time - track.started >= 750ms && track.frame <=
                    monster_fall::first + monster_fall::prone ) {
                    track.started = monster_time - 275ms;
                }
                const auto elapsed_ms = ( monster_time - track.started ).count();
                if( elapsed_ms >= 0 && elapsed_ms < 750 ) {
                    const int tick = static_cast<int>( elapsed_ms / 25 );
                    track.frame = std::max( track.frame, monster_fall::first + tick );
                    track.sampled = monster_time;
                    actor_pose_changed = true;
                    return;
                }
            }
            if( !life::revived.empty() ) {
                life::revived.erase( &who );
            }
            if( !tracks.empty() && tracks.erase( id ) ) {
                actor_pose_changed = true;
            }
            return;
        }
        const auto &effect = who.get_effect( fall_effect );
        const auto *timer = who.maybe_get_value( "modern_down_ms" );
        // effect::decay decrements a positive duration and removes it only
        // on the following status tick, when it enters decay already at zero.
        auto left = who.realtime_next_status - monster_time +
                    1000ms * std::max( 0, to_turns<int>( effect.get_duration() ) );
        if( effect.is_permanent() ) {
            left = 24h;
        } else if( timer && timer->is_dbl() ) {
            left = std::chrono::milliseconds( static_cast<std::int64_t>( timer->dbl() ) );
        } else if( who.realtime_next_decision > monster_time ) {
            // Native monsters can attempt to stand before the effect expires.
            left = std::min( left, who.realtime_next_decision - monster_time );
        }
        auto [it, created] = tracks.try_emplace( id, monster_fall::track{ monster_time, monster_time } );
        const int old = it->second.frame;
        const int frame = it->second.advance( monster_time, left );
        actor_pose_changed |= created || old != frame;
    };
    creature_progress::begin_step( monster_time );
    actor_pose_changed |= !monster_attack::flashes().empty();
    monster_attack::advance_flashes( monster_time );
    actor_pose_changed |= evolution::advance();
    for( auto &entry : monsters ) {
        monster_motion &motion = entry.second;
        monster &who = *motion.actor;
        const bool resting = motion.idle_until && !motion.destination &&
                             monster_time < *motion.idle_until && monster_time < who.realtime_next_status &&
                             who.wandf <= 0 && who.get_hp() >= motion.idle_hp;
        if( resting && monster_time < motion.next_idle_probe && !flings.contains( motion.id.value ) &&
            !who.maybe_get_value( spell_moves::key ) ) {
            sample_fall( who );
            continue;
        }
        update_monster( motion, elapsed );
        sample_fall( who );
        // A staggered perception probe alone does not invalidate the camera.
        // Keep the first stride, status ticks and both idle transitions live.
        actor_pose_changed |= !resting || !motion.idle_until || motion.destination.has_value();
        if( who.realtime_encounter != mattack::encounter::none ) {
            const auto kind = std::exchange( who.realtime_encounter, mattack::encounter::none );
            const auto pending = [&]( const encounter_request &request ) {
                return request.source == motion.id;
            };
            if( std::none_of( encounters.begin(), encounters.end(), pending ) ) {
                encounters.push_back( { motion.id, who.type->id, kind, ++encounter_sequence } );
            }
        }
        save_position( who, core.position_of( entry.first ).value() );
    }
    mark();
    update_npcs( elapsed, work_elapsed, calendar_turns );
    mark();
    // A coasting chassis can cross from one owner's submap to another
    // during this very step. Keep one visited set for the entire world.
    std::set<vehicle *> coasted;
    step_coasting_vehicles( here, driven, elapsed, &coasted, &actor );
    for( const auto &entry : regions ) {
        if( auto region = entry.lock() ) {
            region->refresh_vehicles();
            const swap_map context( *region );
            step_coasting_vehicles( *region, driven, elapsed, &coasted, &actor );
        }
    }
    for( const auto &entry : guests ) {
        const auto &remote = entry.second;
        if( remote.body->in_vehicle ) {
            core.set_position( remote.entity, saved_position( *remote.body ) );
        }
    }
    if( std::chrono::duration_cast<std::chrono::seconds>( core.time().action_time ) >
        previous_action_second ) {
        // The HUD shows the peak nearby volume for one action second.
        actor.volume = 0;
        for( npc &person : owner.all_npcs() ) {
            person.volume = 0;
        }
        // Use the shared vehicle turret check on the action clock, after movement.
        for( const auto &entry : vehicles_in_bubble ) {
            const auto &veh = entry.second.source;
            if( !veh || !here.inbounds( veh->pos_abs() ) ) {
                continue;
            }
            for( vehicle_part *part : veh->turrets() ) {
                if( part->enabled && part->target.first == part->target.second ) {
                    veh->automatic_fire_turret( *part );
                }
            }
        }
    }
    explosion_handler::process_explosions();
    if( core.time().tick.value % 5 == 0 ) {
        sounds::process_sounds();
    }
    sounds::process_realtime_listeners( owner, actor );
    // wake_up() cannot erase effects while a native effect pass is iterating.
    // At the step boundary release input immediately after noise, damage or cancel.
    const auto clear_expired_sleep = []( avatar &body ) {
        if( body.has_effect( sleeping ) && body.get_effect_dur( sleeping ) <= 0_turns ) {
            body.remove_effect( sleeping );
            body.recalc_sight_limits();
        }
        if( body.has_effect( sleep_alarm ) && body.get_effect_dur( sleep_alarm ) <= 0_turns ) {
            body.remove_effect( sleep_alarm );
        }
    };
    const bool was_asleep = actor.in_sleep_state();
    clear_expired_sleep( actor );
    if( was_asleep && !actor.in_sleep_state() ) {
        // Accelerated sleep may end before the next environment or render pass.
        here.build_map_cache( here.get_abs_sub().z() );
    }
    for( const auto &entry : guests ) {
        if( entry.second.active ) {
            clear_expired_sleep( *entry.second.body );
        }
    }
    // Sound, damage or a wake command can change the result within this tick.
    // Publish that change before a snapshot or a HUD update can read it.
    sync_sleep_state();
    mark();
    // Keep the native killer reference alive until the death events are sent.
    bool cleanup = !actor.is_dead_state();
#if defined(TILES) && defined(ENABLE_FP3D)
    cleanup = cleanup || fp3d_multiplayer::awaiting_respawn( actor );
#endif
    if( cleanup ) {
        owner.cleanup_dead();
    }
    mark();
    if( cleanup ) {
        sync_monsters();
        sync_npcs();
    }
    mark();
    if( !encounters.empty() ) {
        encounters.erase( std::remove_if( encounters.begin(), encounters.end(),
        [&]( const encounter_request &request ) {
            return !valid_encounter( request );
        } ), encounters.end() );
    }
    mark();
    sync_vehicles();
    mark();
    sync_key_items();
    mark();
    if( !( player_position() == saved_position( actor ) ) ) {
        core.set_position( actor_id, saved_position( actor ) );
        walk_direction = {};
        // A coasting vehicle can move the eye after the player's own step.
        here.invalidate_visibility_cache();
    }
    if( sample_step ) {
        mark();
        using milliseconds = std::chrono::duration<double, std::milli>;
        for( std::size_t stage = 0; stage < stages.size(); ++stage ) {
            sample_step( stages[stage], milliseconds( timings[stage + 1] - timings[stage] ).count() );
        }
        sample_step( "realtime_step", milliseconds( timings.back() - timings.front() ).count() );
    }
    return events;
}

world_snapshot native_player_simulation::snapshot( player_id viewer,
        const std::vector<region_bounds> &interest ) const
{
    return core.snapshot( viewer, interest );
}

std::optional<player_state> native_player_simulation::player_input( player_id endpoint ) const
{
    return core.player_input( endpoint );
}

bool native_player_simulation::set_connection( player_id endpoint, std::uint64_t generation,
        bool connected )
{
    if( !core.set_connection( endpoint, generation, connected ) ) {
        return false;
    }
    if( !( endpoint == player ) ) {
        set_guest_active( endpoint, connected );
        return true;
    }
    cancel_local_interaction();
    cancel_local_travel();
    walk_direction = {};
    return true;
}

weather_manager &region_weather( weather_manager &primary )
{
    if( !regions.empty() && &get_map() != &reality_bubble() ) {
        if( auto *area = dynamic_cast<guest_region *>( &get_map() ) ) {
            return area->local_weather;
        }
    }
    return primary;
}

std::shared_ptr<map> region_for( map &primary, const tripoint_abs_ms &center )
{
    if( center.z() < -OVERMAP_DEPTH || center.z() > OVERMAP_HEIGHT ||
        std::abs( double( center.x() ) ) >= 1e9 || std::abs( double( center.y() ) ) >= 1e9 ||
        covers_view( primary, center ) ) {
        return {};
    }
    for( auto it = regions.begin(); it != regions.end(); ) {
        if( auto region = it->lock() ) {
            if( covers_view( *region, center ) ) {
                return region;
            }
            ++it;
        } else {
            it = regions.erase( it );
        }
    }
    const scoped_crash_stage stage( "host loading guest region (ms)", center.x(), center.y(), center.z() );
    auto next = std::make_shared<guest_region>();
    const auto origin = project_to<coords::sm>( center ) - point( HALF_MAPSIZE, HALF_MAPSIZE );
    // Share MAPBUFFER objects. Only the view's own vehicle index is rebuilt.
    next->load( origin, false, false );
    regions.emplace_back( next );
    const swap_map host_context( primary );
    const auto &climate = get_weather();
    const swap_map local_context( *next );
    sample_weather( *next, next->local_weather, climate );
    next->refresh();
    return next;
}

bool region_in_use( const tripoint_abs_omt &quad )
{
    for( auto &entry : regions ) {
        if( auto region = entry.lock() ) {
            // loadn already loaded the column. Keep the roof layers and the
            // furniture just below the floor available for native lighting.
            const int level = region->get_abs_sub().z();
            if( quad.z() >= level - 1 && region->inbounds( tripoint_abs_omt( quad.xy(), level ) ) ) {
                return true;
            }
        }
    }
    return false;
}

bool is_guest_region( const map &area )
{
    return dynamic_cast<const guest_region *>( &area ) != nullptr;
}

void for_each_shared_view( const map &writer, const tripoint_abs_ms &where,
                           const std::function<void( map &, const tripoint_bub_ms & )> &visit )
{
    if( regions.empty() ) {
        return;
    }
    map &primary = reality_bubble();
    if( &writer != &primary && !is_guest_region( writer ) ) {
        return;
    }
    const auto notify = [&]( map &other ) {
        if( &writer != &other && other.inbounds( where ) ) {
            visit( other, other.get_bub( where ) );
        }
    };
    notify( primary );
    for( const auto &entry : regions ) {
        if( auto other = entry.lock() ) {
            notify( *other );
        }
    }
}

// Primary wins, followed by the oldest live guest view. A new view is
// registered only after load(), so it never replays time for shared tiles.
bool owns_submap( const map &area, const tripoint_abs_sm &pos )
{
    const auto tile = project_to<coords::ms>( pos );
    if( reality_bubble().inbounds( tile ) ) {
        return &area == &reality_bubble();
    }
    for( const auto &entry : regions ) {
        if( auto region = entry.lock(); region && region->get_abs_sub().z() == pos.z() &&
            region->inbounds( tile ) ) {
            return &area == region.get();
        }
    }
    return true;
}

static void advance_regions( int seconds )
{
    for( const auto &entry : regions ) {
        auto region = entry.lock();
        if( !region ) {
            continue;
        }
        const swap_map context( *region );
        region->refresh_vehicles();
        region->process_realtime_vehicles( time_duration::from_turns( seconds ) );
        const auto origin = region->get_abs_sub();
        for( int x = 0; x < region->getmapsize(); ++x ) {
            for( int y = 0; y < region->getmapsize(); ++y ) {
                const auto pos = origin + point( x, y );
                if( !owns_submap( *region, pos ) ) {
                    continue;
                }
                submap *sm = MAPBUFFER.lookup_submap( pos );
                if( sm ) {
                    if( sm->field_count > 0 ) {
                        region->process_fields_in_submap( sm, { x, y, origin.z() } );
                    }
                    sm->last_touched = calendar::turn;
                }
            }
        }
        region->process_items( seconds );
        region_rain( *region, seconds );
        region->local_weather.clear_temp_cache();
    }
}

std::shared_ptr<map> vehicle_column( map &area )
{
    if( area.supports_zlevels() || !is_guest_region( area ) ) {
        return {};
    }
    // Never change the main bubble or register a second ticking region.
    auto column = std::make_shared<guest_region>( true );
    column->load( area.get_abs_sub(), false, false );
    return column;
}

void refresh_region( map &area )
{
    if( auto *region = dynamic_cast<guest_region *>( &area ) ) {
        const swap_map context( area );
        region->refresh();
    }
}

// A spell finalized by a network picker runs between simulation frames.
// Publish its new position before the next movement command can use the old one.
bool native_player_simulation::guest_vault( avatar &body, const tripoint_abs_ms &target )
{
    const auto found = std::find_if( guests.begin(), guests.end(), [&]( const auto &entry ) {
        return entry.second.active && entry.second.body == &body;
    } );
    map &area = get_map();
    const auto from = body.pos_abs();
    const auto tile = area.get_bub( target );
    const auto now = core.time().action_time;
    if( found == guests.end() || now < found->second.move_ready || from.z() != target.z() ||
        square_dist( from, target ) != 1 || !area.inbounds( tile ) || body.activity ||
        body.is_dead_state() || body.in_sleep_state() || body.is_blind() || body.is_mounted() ||
        body.in_vehicle || body.is_hauling() || body.is_underwater() || body.has_flag( cannot_move ) ||
        body.get_grab_type() != object_type::NONE || !guest_floor( area, tile ) ||
        area.veh_at( tile ) || area.dangerous_field_at( tile ) || area.impassable_field_at( tile ) ||
        get_creature_tracker().creature_at( tile ) || guest_at( target ) || actor.pos_abs() == target ||
        !( area.has_furn( tile ) ? area.furn( tile )->has_examine( iexamine::chainfence ) :
           area.ter( tile )->has_examine( iexamine::chainfence ) ) ) {
        return false;
    }
    const scoped_player_messages personal( &body );
    const auto weapon = body.get_wielded_item();
    if( !body.get_working_arm_count() || ( weapon && weapon->is_two_handed( body ) ) ) {
        body.add_msg_if_player( m_info, _( "You need at least one free arm to climb." ) );
        return false;
    }
    auto &remote = found->second;
    remote.stop_travel();
    const int cost = body.move_effects( false ) ? obstacle_cost( body, tile ) : -100;
    remote.move_ready = now + std::chrono::milliseconds( 1000LL * std::abs( cost ) /
                        std::max( 1, body.get_speed() ) );
    if( cost > 0 ) {
        body.setpos( area, tile );
        sync_guest_spell_move( body, from );
        area.creature_on_trap( body );
    }
    return true;
}

void native_player_simulation::sync_guest_spell_move( avatar &body, const tripoint_abs_ms &from )
{
    if( body.pos_abs() == from ) {
        return;
    }
    for( auto &[endpoint, remote] : guests ) {
        if( remote.body == &body ) {
            remote.stop_travel();
            remote.action.lower();
            core.set_position( remote.entity, saved_position( body ) );
            actor_pose_changed = true;
            get_map().invalidate_visibility_cache();
            // guest_map refreshes the lease after the current swap_map unwinds.
            guest_moved( body, get_map(), from );
            return;
        }
    }
}

map &native_player_simulation::guest_map( player_id endpoint )
{
    auto &guest = guests.at( endpoint );
    guest.region = region_for( here, guest.body->pos_abs() );
    return guest.region ? *guest.region : here;
}

#if defined(TILES) && defined(ENABLE_FP3D)
bool native_player_simulation::teleport_player( player_id endpoint, player_id destination )
{
    if( endpoint == destination ) {
        return false;
    }
    const auto target = guests.find( destination );
    if( !( destination == player ) && ( target == guests.end() || !target->second.active ) ) {
        return false;
    }
    const avatar &other = destination == player ? actor : *target->second.body;
    if( other.is_dead_state() ) {
        return false;
    }
    const auto center = other.pos_abs();
    return relocate_player( endpoint, center, respawn_search::exact, true );
}

bool native_player_simulation::respawn_player( player_id endpoint, const tripoint_abs_ms &target,
        respawn_search search )
{
    return relocate_player( endpoint, target, search, false );
}

bool native_player_simulation::relocate_player( player_id endpoint, const tripoint_abs_ms &target,
        respawn_search search, bool teleport )
{
    const bool local = endpoint == player;
    // Both solo and hosted world sessions use the same work clock. Only the
    // solo picker requests a search. Room admission supplies an exact tile.
    if( search == respawn_search::near_solo_origin && ( !local || !guests.empty() ) ) {
        return false;
    }
    const auto it = guests.find( endpoint );
    if( !local && it == guests.end() ) {
        return false;
    }
    avatar &body = local ? actor : *it->second.body;
    if( teleport ) {
        // Never move a mounted pair, an active job, or a vehicle by silently
        // changing only the avatar's coordinates.
        if( ( !local && !it->second.active ) || body.is_dead_state() || body.in_sleep_state() ||
            body.activity || body.is_mounted() || body.in_vehicle || body.controlling_vehicle ||
            body.is_hauling() || body.get_grab_type() != object_type::NONE ) {
            return false;
        }
    } else if( !body.is_dead_state() || !fp3d_multiplayer::awaiting_respawn( body ) ) {
        return false;
    }
    auto lease = region_for( here, target );
    std::vector<tripoint_abs_ms> occupied;
    if( !actor.is_dead_state() ) {
        occupied.push_back( actor.pos_abs() );
    }
    for( const auto &entry : guests ) {
        if( !entry.second.body->is_dead_state() ) {
            occupied.push_back( entry.second.body->pos_abs() );
        }
    }
    const auto locate = [&]() -> std::optional<tripoint_abs_ms> {
        const auto allowed = [&]( const tripoint_abs_ms &p ) {
            return fp3d_multiplayer::safe_spawn( p, occupied );
        };
        if( teleport || search == respawn_search::near_solo_origin ) {
            return fp3d_multiplayer::nearest_spawn( target, allowed );
        }
        if( allowed( target ) ) {
            return target;
        }
        return std::nullopt;
    };
    std::optional<tripoint_abs_ms> landing;
    {
        const swap_map context( lease ? *lease : here );
        landing = locate();
    }
    if( !landing ) {
        return false;
    }
    if( local && ( !here.inbounds( *landing ) || actor.posz() != landing->z() ) ) {
        // Use native map loading for the host only. Guest maps remain independent.
        lease.reset();
        const auto previous = actor.pos_abs();
        owner.place_player_overmap( project_to<coords::omt>( *landing ), false );
        // Loading activates residents and static spawns absent from the preview.
        // Keep the original search center so retries can never extend the radius.
        landing = locate();
        if( !landing ) {
            owner.place_player_overmap( project_to<coords::omt>( previous ), false );
        }
        sync_monsters();
        sync_npcs();
        if( !landing ) {
            return false;
        }
    }
    const auto position = tile_center( *landing );
    if( !core.reset_after_respawn( endpoint, position ) ) {
        return false;
    }
    body.setpos( *landing, false );
    save_position( body, position );
    if( local ) {
        owner.update_map( actor, true );
        local_combat = {};
        next_escape_attempt = {};
        distance_since_footstep = 0.0;
        stamina_effort = 0.0;
        activity_move_credit = 0;
        interaction_cost = 0;
        interaction_finished.reset();
        craft_elapsed = {};
        work_id = 0;
        local_pace = {};
        cancel_local_travel();
        cancel_local_interaction();
        encounters.clear();
        water_request.reset();
        water_entry.reset();
        water_entry_expires = {};
        declined_water = false;
        walk_direction = {};
    } else {
        auto &remote = it->second;
        remote.region = std::move( lease );
        remote.water.target.reset();
        remote.water.declined = false;
        remote.action = {};
        remote.stop_travel();
        remote.move_ready = {};
        remote.work_time = {};
        remote.work_credit = 0;
        remote.work_id = 0;
        remote.pace = {};
        remote.stride = 0;
        remote.effort = 0;
    }
    map &area = local ? here : guest_map( endpoint );
    const swap_map context( area );
    actor_pose_changed = true;
    area.invalidate_visibility_cache();
    if( teleport ) {
        // Keep health, effects, equipment and identity. Only the old position,
        // queued movement and invalidated grabs belong to the departure tile.
        leave_work( body );
        body.clear_destination();
        body.set_underwater( false );
        if( body.has_effect_with_flag( grab_effect ) ) {
            body.try_remove_grab( true );
        }
        return true;
    }
    return fp3d_multiplayer::recover_for_respawn( body );
}
#endif

guest_work_checkpoint native_player_simulation::guest_work( player_id endpoint ) const
{
    const auto it = guests.find( endpoint );
    if( !room_clock || it == guests.end() ) {
        return {};
    }
    const auto &remote = it->second;
    const avatar &body = *remote.body;
    const auto &job = body.activity;
    if( remote.loot && !job && !body.in_vehicle && !body.is_dead_state() && body.getID().is_valid() ) {
        map &area = remote.region ? *remote.region : here;
        const swap_map context( area );
        if( valid_loot_walk( *remote.loot, *remote.body, area ) &&
            remote.loot->targets.front()->realtime_item_id ) {
            std::ostringstream stream;
            JsonOut out( stream );
            remote.loot->serialize( out );
            guest_work_checkpoint saved;
            saved.character = body.getID().get_value();
            saved.loot_walk = stream.str();
            return saved;
        }
        return {};
    }
    if( remote.walking_to && !job && !body.in_vehicle && !body.is_dead_state() &&
        body.getID().is_valid() ) {
        guest_work_checkpoint saved;
        saved.character = body.getID().get_value();
        saved.walking_to = remote.walking_to;
        return saved;
    }
    if( !owns_work( job, remote.work_id ) || remote.pace.assignment != remote.work_id ||
        body.is_dead_state() || !body.getID().is_valid() ) {
        return {};
    }
    // Once the minimum has elapsed only the fractional work still matters.
    const auto age = std::min( remote.pace.age, work_pace::minimum );
    const auto paid = age < work_pace::minimum ? remote.pace.paid.count() : 0;
    return { body.getID().get_value(), remote.work_id, job.id().str(), job.moves_left,
             job.moves_total, static_cast<int>( age.count() ), static_cast<int>( paid ),
             static_cast<int>( remote.work_time.count() ), remote.work_credit };
}

static bool same_saved_job( const avatar &guest, const guest_work_checkpoint &saved )
{
    const auto &job = guest.activity;
    return owns_work( job, saved.assignment ) && guest.getID().is_valid() &&
           saved.character == guest.getID().get_value() && saved.activity == job.id().str() &&
           saved.moves_left == job.moves_left && saved.moves_total == job.moves_total &&
           saved.age_ms >= 0 && saved.age_ms <= work_pace::minimum.count() &&
           saved.paid_ms >= 0 && saved.paid_ms <= saved.age_ms * world_simulation_settings::max_interaction_rate * 256 &&
           saved.partial_ms >= 0 && saved.partial_ms < 1000 &&
           saved.credit >= 0 && saved.credit < moves_per_turn * activity_units_per_move;
}

static std::shared_ptr<player_activity> restore_loot_walk( const std::string &saved,
        avatar &body, map &area )
{
    const swap_map context( area );
    try {
        const auto obj = json_loader::from_string( saved ).get_object();
        obj.allow_omitted_members();
        if( !is_loot_job( activity_id( obj.get_string( "type" ) ) ) || !obj.has_null( "actor" ) ) {
            return {};
        }
        const auto targets = obj.get_array( "targets" );
        if( targets.size() != 1 ) {
            return {};
        }
        const auto target = targets.get_object( 0 );
        target.allow_omitted_members(); // Full item location is read by player_activity below.
        std::uint64_t identity = 0;
        if( !target.read( "realtime_item_id", identity, false ) || !identity ) {
            return {};
        }
        auto job = std::make_shared<player_activity>();
        job->deserialize( obj );
        if( valid_loot_walk( *job, body, area ) && job->targets.front()->realtime_item_id == identity ) {
            job->realtime_work_id = 0;
            return job;
        }
    } catch( const JsonError & ) {
        // An unreadable continuation must not prevent the character from rejoining.
    }
    return {};
}

bool native_player_simulation::attach_guest( player_id endpoint, avatar &guest, double heading,
        bool waiting_for_respawn, guest_survey survey, const guest_work_checkpoint *saved_work )
{
    if( !endpoint.value || core.player_input( endpoint ) || &guest == &actor ||
        guest.is_dead_state() != waiting_for_respawn || !std::isfinite( heading ) ||
        ( !waiting_for_respawn && !actor.is_dead_state() && guest.pos_abs() == actor.pos_abs() ) ) {
        return false;
    }
    if( guest.getID().is_valid() && ( guest.getID() == actor.getID() ||
                                      remote_passenger( guest.getID() ) ) ) {
        return false;
    }
    auto lease = region_for( here, guest.pos_abs() );
    map &area = lease ? *lease : here;
    if( !area.inbounds( guest.pos_abs() ) || ( !waiting_for_respawn &&
        ( !area.passable( area.get_bub( guest.pos_abs() ) ) ||
          get_creature_tracker().creature_at( guest.pos_abs() ) ) ) ) {
        return false;
    }
    for( const auto &entry : guests ) {
        if( entry.second.body == &guest || ( !waiting_for_respawn &&
            !entry.second.body->is_dead_state() && entry.second.body->pos_abs() == guest.pos_abs() ) ) {
            return false;
        }
    }
    const auto id = core.create_entity( entity_kind::player, saved_position( guest ) );
    if( !core.bind_player( endpoint, id, heading ) ) {
        core.remove_entity( id );
        return false;
    }
    if( guest.getID().is_valid() ) {
        remote_bodies.emplace( guest.getID().get_value(), &guest );
    }
    guest_hits.emplace( &guest, false );
    start_guest_progress( guest );
    guest.set_realtime_entity_id( id.value );
    auto &remote = guests.emplace( endpoint, guest_actor{ &guest, id, std::move( lease ), survey } )
                   .first->second;
    if( room_clock && !waiting_for_respawn && saved_work && same_saved_job( guest, *saved_work ) ) {
        // Rebind first so a delayed assist request cannot target the restored job.
        bind_work( guest.activity, remote.work_id, remote.work_credit, remote.work_time );
        remote.work_credit = saved_work->credit;
        remote.work_time = std::chrono::milliseconds( saved_work->partial_ms );
        remote.pace.assignment = remote.work_id;
        remote.pace.age = std::chrono::milliseconds( saved_work->age_ms );
        remote.pace.paid = std::chrono::milliseconds( saved_work->paid_ms );
        // Re-estimate nominal time on the first active step with current speed and crew.
    } else if( room_clock && !waiting_for_respawn && saved_work && !saved_work->assignment &&
               saved_work->walking_to && guest.getID().is_valid() &&
               saved_work->character == guest.getID().get_value() && !guest.activity && !guest.in_vehicle &&
               !saved_work->walking_to->is_invalid() && saved_work->walking_to->z() == guest.posz() &&
               survey.knows( *saved_work->walking_to ) ) {
        remote.walking_to = saved_work->walking_to;
    } else if( room_clock && !waiting_for_respawn && saved_work && !saved_work->assignment &&
               !saved_work->walking_to && !saved_work->loot_walk.empty() && guest.getID().is_valid() &&
               saved_work->character == guest.getID().get_value() && !guest.activity && !guest.in_vehicle ) {
        remote.loot = restore_loot_walk( saved_work->loot_walk, guest, area );
    }
    refresh_work_speed();
    actor_pose_changed = true;
    return true;
}

// game::is_dangerous_tile inspects the host. Check the remote body instead.
static bool unsafe_guest_step( map &area, const avatar &body, const tripoint_bub_ms &tile,
                               const vehicle *boarding = nullptr )
{
    if( tile.z() != body.posz() || !area.inbounds( tile ) || !guest_floor( area, tile ) ||
        body.is_dangerous_fields( area.field_at( tile ) ) ) {
        return true;
    }
    if( const auto vp = area.veh_at( tile ) ) {
        const auto entry = vp.part_with_feature( VPFLAG_BOARDABLE, true );
        if( &vp->vehicle() != boarding || !entry || !area.passable( tile ) ||
            !can_board_mount( area, vp->vehicle(), entry->part_index(), body.posz() ) ) {
            return true;
        }
    }
    if( boarding && ( body.is_blind() || body.is_underwater() ) ) {
        return true;
    }
    const auto &hazard = area.tr_at( tile );
    return !hazard.is_null() && !hazard.is_benign() && hazard.can_see( tile, body );
}

static bool can_dash_to( map &area, const avatar &body, const tripoint_bub_ms &p )
{
    return area.inbounds( p ) && area.passable( p ) && !area.veh_at( p ) &&
           !area.has_flag( ter_furn_flag::TFLAG_DEEP_WATER, p ) && !unsafe_guest_step( area, body, p );
}

std::vector<tripoint_bub_ms> spell_dash_path( const Character &who, const tripoint_bub_ms &tile )
{
    map &area = get_map();
    const avatar *body = who.as_avatar();
    if( !body || body->is_mounted() || body->in_vehicle || body->is_underwater() ||
        body->is_hauling() || body->get_grab_type() != object_type::NONE ||
        tile.z() != who.posz() || !area.inbounds( tile ) || tile == who.pos_bub() ) {
        return {};
    }
    std::vector<tripoint_bub_ms> path;
    for( const auto &p : line_to( who.pos_bub(), tile ) ) {
        if( !sees_tile( who, area, p ) ) {
            return {};
        }
        if( const Creature *other = get_creature_tracker().creature_at( p ) ) {
            if( p == tile && other->is_monster() && who.sees( area, *other ) ) {
                break;
            }
            return {};
        }
        if( !can_dash_to( area, *body, p ) ) {
            return {};
        }
        path.push_back( p );
    }
    return path;
}

bool step_guest_dash( Character &who, const tripoint_bub_ms &tile )
{
    avatar *body = who.as_avatar();
    map &area = get_map();
    if( !body || body->is_dead_state() || square_dist( body->pos_bub(), tile ) != 1 ||
        !can_dash_to( area, *body, tile ) || get_creature_tracker().creature_at( tile ) ||
        !player_move_effects( *body ) ) {
        return false;
    }
    const auto destination = area.get_abs( tile );
    body->setpos( destination, false );
    area.creature_on_trap( *body );
    return !body->is_dead_state() && body->pos_abs() == destination;
}

static bool same_ground_item( const avatar &body, map &area, const tripoint_bub_ms &tile,
                              const safe_reference<item> &top,
                              const std::vector<safe_reference<item>> &corpses = {} )
{
    if( !top || !area.accessible_items( tile ) || !area.sees_some_items( tile, body.pos_bub( area ) ) ) {
        return false;
    }
    const auto field = area.field_at( tile ).displayed_field_type();
    auto stack = area.i_at( tile );
    if( ( field && !field->display_items ) || stack.empty() || &*std::prev( stack.end() ) != top.get() ) {
        return false;
    }
    if( corpses.empty() ) {
        return true;
    }
    size_t index = 0;
    for( const auto &entry : stack ) {
        if( entry.is_corpse() && ( index >= corpses.size() || corpses[index++].get() != &entry ) ) {
            return false;
        }
    }
    return index == corpses.size();
}

bool native_player_simulation::guest_board( avatar &body, map &area, const tripoint_abs_ms &target,
        std::uint64_t car, std::uint64_t part )
{
    if( !car || !part || !area.inbounds( target ) || body.in_vehicle || body.is_underwater() ||
        body.is_blind() || !sees_tile( body, area, area.get_bub( target ) ) ) {
        return false;
    }
    const auto seat = area.veh_at( target ).part_with_feature( VPFLAG_BOARDABLE, true );
    if( !seat || seat->vehicle().realtime_entity_id != car || seat->part().realtime_part_id != part ||
        !seat->has_feature( "SEAT" ) || !vehicle_stationary_for_work( seat->vehicle() ) ||
        !can_board_mount( area, seat->vehicle(), seat->part_index(), body.posz() ) ) {
        return false;
    }
    vehicle &veh = seat->vehicle();
    for( auto &[endpoint, remote] : guests ) {
        if( remote.body != &body || !remote.active || &guest_map( endpoint ) != &area ) {
            continue;
        }
        remote.stop_travel();
        remote.boarding = boarding_route{ { veh.get_safe_reference(), seat->part().mount, part },
                                        ground_vehicle_pose( veh ) };
        if( plan_guest_segment( remote, area, target, 0, 0 ) ) {
            return true;
        }
        remote.stop_travel();
        break;
    }
    return false;
}

bool native_player_simulation::guest_approach_tile( avatar &body, map &area,
        const tripoint_abs_ms &target, tile_work start, std::uint64_t pickup_sequence,
        safe_reference<item> top, tile_work check_vehicle, bool corpse_menu )
{
    const auto tile = area.get_bub( target );
    if( body.is_blind() || body.is_underwater() || !area.inbounds( tile ) ||
        ( check_vehicle ? ( !start && !pickup_sequence ) || !check_vehicle( body, area, tile ) :
          !!area.veh_at( tile ) ) ||
        area.dangerous_field_at( tile ) || !sees_tile( body, area, tile ) ||
        ( pickup_sequence && start ) ||
        ( ( pickup_sequence || corpse_menu ) && !check_vehicle && !same_ground_item( body, area, tile, top ) ) ||
        ( !pickup_sequence && !start && !( area.ter( tile )->open || area.furn( tile )->open ||
                                          area.ter( tile )->close || area.furn( tile )->close ) ) ) {
        return false;
    }
    std::vector<safe_reference<item>> corpses;
    if( corpse_menu ) {
        if( ( !pickup_sequence && !start ) || check_vehicle || body.is_hauling() ||
            body.get_grab_type() != object_type::NONE ||
            ( start && ( body.activity || body.in_vehicle || body.is_mounted() ) ) ) {
            return false;
        }
        for( item &entry : area.i_at( tile ) ) {
            if( entry.is_corpse() ) {
                corpses.push_back( entry.get_safe_reference() );
            }
        }
        if( corpses.empty() ) {
            return false;
        }
    }
    for( auto &[endpoint, remote] : guests ) {
        if( remote.body != &body || !remote.active || &guest_map( endpoint ) != &area ) {
            continue;
        }
        remote.stop_travel();
        if( corpse_menu && square_dist( body.pos_abs(), target ) <= 1 ) {
            // No route is needed at our feet. Direct work must not open the picker.
            if( !can_reach_door( body, area, target ) ) {
                return false;
            }
            if( start ) {
                return start( body, area, tile );
            }
            remote.pickup_arrival = guest_actor::tile_trip{ target, area.ter( tile ), area.furn( tile ),
                                    0, storage_revision( area, tile ), pickup_sequence, top, {}, {}, std::move( corpses ) };
            return true;
        }
        if( !plan_guest_segment( remote, area, target, 1, 0 ) ) {
            return false;
        }
        // The straight-line shortcut can end at the centre of a radius goal.
        // Stop beside an open door so the actor won't obstruct their own close.
        if( remote.route.back() == target ) {
            remote.route.pop_back();
        }
        remote.approach = guest_actor::tile_trip{ target, area.ter( tile ), area.furn( tile ), 0,
                                                storage_revision( area, tile ), pickup_sequence, top,
                                                std::move( start ), std::move( check_vehicle ), std::move( corpses ) };
        return true;
    }
    return false;
}

// Consumed once in the guest's map scope, after all players have had their
// movement step. Another actor may have emptied the stack in that same step.
std::optional<native_player_simulation::pickup_request>
native_player_simulation::take_guest_pickup( player_id endpoint )
{
    const auto it = guests.find( endpoint );
    if( it == guests.end() || !it->second.pickup_arrival ) {
        return std::nullopt;
    }
    auto &remote = it->second;
    const auto trip = *remote.pickup_arrival;
    remote.pickup_arrival.reset();
    avatar &body = *remote.body;
    map &area = guest_map( endpoint );
    const auto tile = area.get_bub( trip.target );
    if( !remote.active || body.is_dead_state() || body.in_sleep_state() || body.is_blind() ||
        body.is_underwater() || body.in_vehicle || body.is_mounted() || body.activity ||
        !area.inbounds( tile ) || body.posz() != trip.target.z() || !sees_tile( body, area, tile ) ||
        area.ter( tile ) != trip.terrain || area.furn( tile ) != trip.furniture ||
        area.dangerous_field_at( tile ) || storage_revision( area, tile ) != trip.revision ) {
        return std::nullopt;
    }
    const bool reachable = trip.check_vehicle ?
                           square_dist( body.pos_abs(), trip.target ) == 1 && trip.check_vehicle( body, area, tile ) :
                           can_reach_door( body, area, trip.target ) && same_ground_item( body, area, tile, trip.top, trip.corpses );
    if( !reachable ) {
        return std::nullopt;
    }
    return pickup_request{ trip.target, trip.pickup_sequence };
}

bool native_player_simulation::guest_travel( player_id endpoint, const tripoint_abs_ms &target,
        bool adjacent, int stairs )
{
    const auto it = guests.find( endpoint );
    if( it == guests.end() ) {
        return false;
    }
    it->second.stop_travel();
    map &area = guest_map( endpoint );
    const swap_map context( area );
    const scoped_player_messages personal( it->second.body );
    avatar &body = *it->second.body;
    // An explicitly selected edge may be a destination, never an intermediate path node.
    if( !adjacent && !stairs && target.z() == body.posz() && body.pos_abs() != target &&
        !body.activity && !body.in_vehicle && !body.is_mounted() && !body.is_hauling() &&
        !body.in_sleep_state() && !body.is_dead_state() && !body.has_flag( cannot_move ) &&
        body.get_grab_type() == object_type::NONE && area.inbounds( target ) &&
        sees_tile( body, area, area.get_bub( target ) ) &&
        ( open_drop( area, area.get_bub( target ) ) || ramp_step( area, target ) ||
          pit_trap( area, area.get_bub( target ) ) ) ) {
        if( square_dist( body.pos_abs(), target ) > 1 &&
            !plan_guest_segment( it->second, area, target, 1, 0 ) ) {
            return false;
        }
        it->second.route.push_back( target );
        return true;
    }
    return plan_guest_segment( it->second, area, target, adjacent ? 1 : 0, stairs );
}

// Called under the requesting player's map and message scopes. An empty goal cancels
// only this player's route, including a pending transition to the next segment.
bool native_player_simulation::guest_overmap_walk( avatar &body,
        const std::optional<tripoint_abs_omt> &destination, std::uint64_t driver_vehicle )
{
    const auto it = std::find_if( guests.begin(), guests.end(), [&]( const auto &entry ) {
        return entry.second.body == &body;
    } );
    if( it == guests.end() ) {
        return false;
    }
    auto &remote = it->second;
    if( !destination ) {
        remote.stop_travel();
        if( body.activity.id() == autodrive_activity ) {
            body.cancel_activity();
        }
        return true;
    }
    // Admission already holds the driver's active region for this request.
    map &area = get_map();
    vehicle *car = driver_vehicle ? driven_vehicle( area, body ) : nullptr;
    if( ( driver_vehicle && ( !car || car->realtime_entity_id != driver_vehicle ) ) ||
        ( !driver_vehicle && ( body.in_vehicle || body.controlling_vehicle ) ) ) {
        return false;
    }
    const auto source = car ? car->pos_abs_omt() : body.pos_abs_omt();
    const auto known = remote.survey.known;
    if( !known || destination->is_invalid() || *destination == source ||
        destination->z() != source.z() || !remote.survey.knows( *destination ) ||
        !get_map().inbounds( body.pos_abs() ) || body.is_underwater() ) {
        return false;
    }
    // The regular overmap search reads the local avatar's exploration and markers.
    const auto params = car ? overmap_path_params::for_land_vehicle(
                            car->k_traction( area, car->wheel_area() * car->average_offroad_rating() ),
                            car->get_points().size() <= 3, false ) : overmap_path_params::for_player();
    const auto score = [&]( const tripoint_abs_omt &pos ) {
        if( pos == source ) {
            return pf::omt_score( 0, false );
        }
        if( pos.z() != source.z() || !remote.survey.knows( pos ) ) {
            return pf::omt_score::rejected;
        }
        const auto &terrain = overmap_buffer.ter_existing( pos );
        return !terrain ? pf::omt_score::rejected :
               pf::omt_score( params.get_cost( terrain->get_travel_cost_type() ), false );
    };
    auto path = pf::find_overmap_path( source, *destination, 4 * OMAPX, score,
                                      []( size_t, size_t ) {}, std::nullopt, params.allow_diagonal ).points;
    if( path.size() < 2 || path.front() != *destination || path.back() != source ) {
        add_msg( m_info, _( "You can't travel there." ) );
        return false;
    }
    if( car && !begin_autodrive( area, body, std::move( path ) ) ) {
        return false;
    }
    remote.stop_travel();
    if( car ) {
        return true;
    }
    path.pop_back();
    remote.walking_to = destination;
    remote.trip = std::move( path );
    return next_guest_segment( remote, area );
}

bool native_player_simulation::next_guest_segment( guest_actor &remote, map &area )
{
    const auto next = remote.trip.back();
    constexpr int radius = 2;
    auto bounds = project_bounds<coords::ms>( next );
    bounds.shrink( tripoint( radius, radius, 0 ) );
    const auto center = remote.trip.size() == 1 ? midpoint( bounds ) :
                        clamp( midpoint( project_bounds<coords::ms>( remote.body->pos_abs_omt() ) ), bounds );
    if( !plan_guest_segment( remote, area, center, radius, 0 ) ) {
        remote.stop_travel();
        return false;
    }
    remote.trip.pop_back();
    return true;
}

bool native_player_simulation::plan_guest_segment( guest_actor &remote, map &area,
        const tripoint_abs_ms &target, int radius, int stairs )
{
    auto &route = remote.route;
    avatar &body = *remote.body;
    if( body.is_dead_state() || body.activity || body.in_sleep_state() || body.in_vehicle ||
        body.is_mounted() || ( body.is_hauling() && !stairs ) || body.get_grab_type() != object_type::NONE ||
        body.has_flag( cannot_move ) || body.pos_abs() == target || body.posz() != target.z() ||
        !area.inbounds( target ) || !area.inbounds( body.pos_abs() ) ) {
        return false;
    }
    const auto entrance = area.get_bub( target );
    if( stairs && ( radius || ( stairs != 1 && stairs != -1 ) || body.is_blind() ||
                    ( body.is_hauling() && pipe_direction( area.ter( entrance ).id().str() ) == stairs ) ||
                    ( body.is_hauling() && square_dist( target, body.pos_abs() ) != 1 ) ||
                    !sees_tile( body, area, entrance ) ||
                    ( pipe_direction( area.ter( entrance ).id().str() ) != stairs &&
                      !area.has_flag( stairs > 0 ? ter_furn_flag::TFLAG_GOES_UP :
                                      ter_furn_flag::TFLAG_GOES_DOWN, entrance ) ) ) ) {
        return false;
    }
    const auto source = body.pos_abs_omt();
    const foot_collision collision( area, body );
    const auto blocked = [&]( const tripoint_bub_ms &tile ) {
        const auto *car = remote.boarding ? remote.boarding->destination.chassis.get() : nullptr;
        if( unsafe_guest_step( area, body, tile, car ) ) {
            return true;
        }
        const auto abs = area.get_abs( tile );
        // Party positions are shared. Don't reveal hidden creatures by routing
        // around them. The actual step still stops for any new obstruction.
        const Creature *occupant = get_creature_tracker().creature_at( abs, true );
        if( occupant && occupant != &body && ( occupant->is_avatar() || body.sees( area, *occupant ) ) ) {
            return true;
        }
        if( !remote.trip.empty() && project_to<coords::omt>( abs ) != source &&
            !remote.survey.knows( project_to<coords::omt>( abs ) ) ) {
            return true;
        }
        return collision.blocks_actor( abs.x(), abs.y(), abs.z() ) &&
               !( body.get_pathfinding_settings().allow_open_doors && walkable_door( area, tile ) );
    };
    const auto goal = radius ? pathfinding_target::radius( area.get_bub( target ), radius ) :
                      pathfinding_target::point( area.get_bub( target ) );
    const auto from = body.pos_bub( area );
    const auto &settings = body.get_pathfinding_settings();
    auto path = area.route( from, goal, settings, blocked );
    if( radius == 1 && !path.empty() && blocked( path.back() ) ) {
        // map::route permits avoided tiles inside the goal radius. Try the
        // other approach tiles as exact destinations, never the item itself.
        path.clear();
        for( const auto &p : area.points_in_radius( entrance, 1 ) ) {
            if( p == entrance || blocked( p ) ) {
                continue;
            }
            auto alternate = area.route( from, pathfinding_target::point( p ), settings, blocked );
            if( !alternate.empty() && ( path.empty() || alternate.size() < path.size() ) ) {
                path = std::move( alternate );
            }
        }
    }
    if( path.empty() || ( body.is_hauling() && path.size() != 1 ) || !goal.contains( path.back() ) ||
        std::any_of( path.begin(), path.end(), blocked ) ) {
        add_msg( m_info, _( "You can't travel there." ) );
        return false;
    }
    for( const auto &tile : path ) {
        route.push_back( area.get_abs( tile ) );
    }
    if( stairs ) {
        remote.approach = guest_actor::tile_trip{ target, area.ter( entrance ), area.furn( entrance ), stairs, 0 };
    }
    return true;
}

bool native_player_simulation::guest_stairs( player_id endpoint, int direction )
{
    const auto found = guests.find( endpoint );
    if( found == guests.end() || ( direction != 1 && direction != -1 ) ) {
        return false;
    }
    auto &remote = found->second;
    avatar &body = *remote.body;
    const scoped_player_messages personal( &body );
    const auto now = core.time().action_time;
    const auto from = body.pos_abs();
    auto target = from + tripoint( 0, 0, direction );
    if( now < remote.move_ready || body.activity || body.is_dead_state() || body.in_sleep_state() ||
        body.is_mounted() || body.in_vehicle || body.is_underwater() ||
        body.get_grab_type() != object_type::NONE || body.has_flag( cannot_move ) ||
        target.z() < -OVERMAP_DEPTH || target.z() > OVERMAP_HEIGHT ) {
        return false;
    }
    using flag = ter_furn_flag;
    map &start = guest_map( endpoint );
    bool pipe = false;
    bool climb_back = false;
    int cost = 100;
    {
        const swap_map context( start );
        const auto p = start.get_bub( from );
        pipe = pipe_direction( start.ter( p ).id().str() ) == direction;
        climb_back = direction > 0 && broken_stair_landing( start, p );
        if( body.is_hauling() && ( pipe || climb_back || start.veh_at( p ) || !start.accessible_items( p ) ) ) {
            return false;
        }
        const auto stairs_flag = direction > 0 ? flag::TFLAG_GOES_UP : flag::TFLAG_GOES_DOWN;
        if( ( !pipe && !climb_back && !start.has_flag( stairs_flag, p ) ) ||
            start.has_flag( flag::TFLAG_SWIMMABLE, p ) || !body.move_effects( false ) ) {
            return false;
        }
        if( pipe || climb_back ) {
            if( body.is_blind() || ( pipe && !start.has_flag( flag::TFLAG_CLIMBABLE, p ) ) ||
                body.get_working_arm_count() < 1 || body.get_stamina() <= 0 ||
                ( body.get_wielded_item() && body.get_wielded_item()->is_two_handed( body ) ) ) {
                body.add_msg_if_player( m_info, _( "You can't climb here." ) );
                return false;
            }
            if( direction > 0 ) {
                const auto above = p + tripoint_rel_ms::above;
                const int climb = start.supports_zlevels() ? body.climbing_cost( p, above ) :
                                  climbing_moves( start.climb_difficulty( p ) );
                if( climb <= 0 || ( start.supports_zlevels() && start.has_floor_or_support( above ) ) ) {
                    body.add_msg_if_player( m_info, _( "You can't climb here - there's a ceiling above your head." ) );
                    return false;
                }
                cost = climb + 500;
            } else {
                cost = to_moves<int>( 1_seconds + 1_seconds * body.fall_damage_mod() ) /
                       body.exertion_adjusted_move_multiplier( ACTIVE_EXERCISE );
            }
        }
    }
    // Native vertical_move shifts the host and its camera. Resolve a safe
    // landing in the destination region without moving another character.
    auto lease = region_for( here, target );
    map &destination = lease ? *lease : here;
    const swap_map context( destination );
    // A rotated surface station need not align with its fixed underground layout.
    // Resolve from the guest's absolute position in the destination map's coordinates.
    if( !pipe && !climb_back ) {
        const auto stairs = owner.find_stairs( destination, target.z(), destination.get_bub( from ) );
        if( !stairs ) {
            return false;
        }
        target = destination.get_abs( *stairs );
    }
    const auto p = destination.get_bub( target );
    const bool lift_cover = !pipe && direction > 0 &&
                            destination.ter( p ) == ter_str_id( "t_manhole_cover" );
    const auto free_space = [&]( const tripoint_bub_ms &tile ) {
        const auto abs = destination.get_abs( tile );
        return destination.inbounds( tile ) && destination.passable( tile ) &&
               !destination.veh_at( tile ) &&
               !destination.dangerous_field_at( tile ) && !get_creature_tracker().creature_at( abs ) &&
               actor.pos_abs() != abs && std::none_of( guests.begin(), guests.end(), [&]( const auto &other ) {
            return other.second.body->pos_abs() == abs;
        } );
    };
    bool slipped = false;
    if( pipe ) {
        if( direction > 0 && ( !free_space( p ) || !destination.is_open_air( p ) ) ) {
            body.add_msg_if_player( m_info, _( "You can't climb here - there's a ceiling above your head." ) );
            return false;
        }
        // Climbing uses the open column beside a roof edge. Only accept a
        // single-storey drop and do not automatically displace occupants.
        std::optional<tripoint_bub_ms> landing;
        for( const auto &tile : destination.points_in_radius( p, 1, 0 ) ) {
            if( tile == p || !free_space( tile ) || !guest_floor( destination, tile ) ||
                destination.has_flag( flag::TFLAG_SWIMMABLE, tile ) ||
                ( !destination.tr_at( tile ).is_null() && !destination.tr_at( tile ).is_benign() ) ) {
                continue;
            }
            if( direction < 0 ) {
                const auto edge = start.get_bub( destination.get_abs( tile ) + tripoint_rel_ms::above );
                if( !start.inbounds( edge ) || !start.is_open_air( edge ) ||
                    !start.valid_move( start.get_bub( from ), edge, false, true ) ||
                    start.veh_at( edge ) || ( start.supports_zlevels() && start.has_floor_or_support( edge ) ) ) {
                    continue;
                }
            }
            if( pipe_direction( destination.ter( tile ).id().str() ) == -direction ) {
                landing = tile;
                break;
            }
            if( !landing ) {
                landing = tile;
            }
        }
        if( !landing ) {
            body.add_msg_if_player( m_info, _( "You can't climb here." ) );
            return false;
        }
        target = destination.get_abs( *landing );
    } else if( climb_back ) {
        if( destination.ter( p ) != ter_str_id( "t_stairs_down" ) || !free_space( p ) ||
            !guest_floor( destination, p ) ||
            ( !destination.tr_at( p ).is_null() && !destination.tr_at( p ).is_benign() ) ) {
#if defined(TILES) && defined(ENABLE_FP3D)
            queue_guest_notice( body, fp3d_ui::text( "The landing above is blocked or unsafe.",
                                "上方的楼梯口被挡住了或不安全，暂时无法爬上去。" ) );
#endif
            return false;
        }
    } else if( ( !lift_cover && !destination.has_flag( direction > 0 ? flag::TFLAG_GOES_DOWN :
                 flag::TFLAG_GOES_UP, p ) ) ||
               !free_space( p ) || !guest_floor( destination, p ) ) {
        return false;
    }
    if( pipe || climb_back ) {
        body.set_activity_level( direction > 0 ? EXTRA_EXERCISE : ACTIVE_EXERCISE );
        slipped = x_in_y( climb_slip_chance( body, climbing_aid_id( "furn_CLIMBABLE" ), true ), 100 );
        if( slipped ) {
            body.add_msg_if_player( m_bad, _( "You slip while climbing and fall down." ) );
            if( direction > 0 ) {
                remote.move_ready = now + std::chrono::seconds( 1 );
                return false;
            }
        }
    }
    if( body.is_hauling() && ( !destination.can_put_items( p ) ||
                               destination.has_flag( flag::TFLAG_DEEP_WATER, p ) ) ) {
        return false;
    }
    const world_position landing{ target.x() + 0.5, target.y() + 0.5, target.z() };
    if( !core.set_position( remote.entity, landing ) ) {
        return false;
    }
    if( lift_cover ) {
        // Match native ascent only after the move succeeds. Descent still requires prying.
        destination.ter_set( p, ter_str_id( "t_manhole" ) );
        destination.spawn_item( p, itype_id( "manhole_cover" ) );
    }
    body.setpos( target, false );
    save_position( body, landing );
    remote.stop_travel();
    if( body.is_hauling() ) {
        // Keep the departure lease until the native actor has bound the original stacks.
        const swap_map origin_context( start );
        continue_hauling( body, start, start.get_bub( from ) );
    }
    remote.region = std::move( lease );
    guest_moved( body, destination, from );
    if( slipped ) {
        apply_fall_impact( destination, body, destination.get_bub( target ), 1 );
    }
    if( ( pipe || climb_back ) && direction > 0 ) {
        body.burn_energy_all( -cost );
    }
    remote.move_ready = now + std::chrono::milliseconds( 1000LL * cost / std::max( 1, body.get_speed() ) );
    actor_pose_changed = true;
    return true;
}

bool corpse_in_use( const item &corpse, const Character *except )
{
    const auto busy = [&]( const Character &other ) {
        if( &other == except ) {
            return false;
        }
        const auto &job = other.activity;
        // set_to_null can leave the previous actor attached until the next tick.
        if( !job || other.is_dead_state() ) {
            return false;
        }
        if( const auto *actor = dynamic_cast<const butchery_activity_actor *>( job.get_actor() ) ) {
            const auto *target = actor->current_corpse();
            return target && *target && &**target == &corpse;
        }
        return job.id().str() == "ACT_PULP" && !job.targets.empty() && job.targets.front() &&
               &*job.targets.front() == &corpse;
    };
    if( busy( get_avatar() ) ) {
        return true;
    }
    for( const auto &guest : realtime::online_guests() ) {
        if( busy( *guest.second ) ) {
            return true;
        }
    }
    return false;
}

static bool valid_butchery_target( avatar &who, map &here )
{
    const auto &act = who.activity;
    const auto *work = dynamic_cast<const butchery_activity_actor *>( act.get_actor() );
    const auto *target = work ? work->current_corpse() : nullptr;
    if( !target || !*target || !( *target )->is_corpse() ||
        !realtime_transfer_reachable( *target, who ) ) {
        return false;
    }
    if( act.get_str_value( 0 ) != butcher_zone_activity.str() ) {
        return true;
    }
    return !who.is_mounted() && !who.in_vehicle && !who.is_underwater() && !who.backlog.empty() &&
           who.backlog.front().id() == butcher_zone_activity && !( *target )->has_var( "activity_var" ) &&
           ( *target )->is_owned_by( who, true ) && target->where() == item_location::type::map &&
           target->pos_abs() == act.placement && !corpse_in_use( **target, &who ) &&
           valid_zone_site( butcher_zone_activity, who, here, act.placement );
}

std::optional<native_player_simulation::zone_walk> native_player_simulation::make_zone_walk(
    avatar &who, map &area, const player_activity &destination )
{
    zone_walk walk{ destination.id(), destination.placement, {}, {} };
    if( walk.job == fertilize_activity ) {
        walk.fertilizer = destination.get_str_value( 0 );
    } else if( vehicle_zone_job( walk.job ) ) {
        // Walking to a tool also depends on the original work site.
        const auto vp = area.veh_at( walk.site );
        const int index = who.activity_vehicle_part_index;
        if( !vp || !ensure_part_identity( vp->vehicle(), index ) ) {
            return std::nullopt;
        }
        walk.vehicle_id = vp->vehicle().realtime_entity_id;
        walk.part_id = vp->vehicle().part( index ).realtime_part_id;
    } else if( walk.job == blueprint_activity ) {
        const auto goal = blueprint_at( who, walk.site );
        if( !goal ) {
            return std::nullopt;
        }
        walk.blueprint = goal->obj().str_id.str();
    }
    return walk;
}

static bool original_corpse( const player_activity &work )
{
    if( work.targets.size() != 1 ) {
        return false;
    }
    const auto &loc = work.targets.front();
    return loc && loc->is_corpse() && loc.where() == item_location::type::map &&
           loc.pos_abs() == work.placement &&
           work.get_str_value( 1 ) == std::to_string( loc->realtime_item_id );
}

void interrupt_corpse_job( avatar &who )
{
    if( who.activity.get_str_value( 0 ) != "realtime_peer_corpse" ) {
        return;
    }
    if( original_corpse( who.activity ) ) {
        who.cancel_activity();
    } else {
        // The native cancel callback writes progress to its target. A replacement
        // in a restored map stack must not inherit the original corpse's work.
        who.activity = player_activity();
    }
    if( !who.backlog.empty() && who.backlog.front().get_str_value( 0 ) == "realtime_peer_corpse" ) {
        who.backlog.pop_front();
    }
}

void native_player_simulation::set_guest_active( player_id endpoint, bool active )
{
    const auto it = guests.find( endpoint );
    if( it == guests.end() || it->second.active == active ) {
        return;
    }
    auto &remote = it->second;
    remote.active = active;
    refresh_work_speed();
    avatar &body = *remote.body;
    if( !active ) {
        remote.pause_travel();
        remote.action.lower();
        leave_work( body );
        if( body.controlling_vehicle ) {
            const scoped_player_messages personal( &body );
            map &area = guest_map( endpoint );
            const swap_map context( area );
            if( body.activity.id() == autodrive_activity || body.activity.id() == start_engines_activity ) {
                body.cancel_activity();
            }
            if( auto *car = driven_vehicle( area, body ) ) {
                cancel_cruise( *car );
                car->stop_autodriving( false );
            }
            body.controlling_vehicle = false;
        }
    }
    core.set_player_asleep( endpoint, body.get_effect_dur( sleeping ) > 0_turns,
                            active && !body.is_dead_state() );
}

void native_player_simulation::release_guest_reservations( player_id endpoint )
{
    if( auto it = guests.find( endpoint ); it != guests.end() ) {
        avatar &body = *it->second.body;
        leave_work( body );
        const scoped_player_messages personal( &body );
        // A pending payment picker belongs to this connection. It must not
        // survive the departure checkpoint or be answered after a reconnect.
        if( spell_cast_ready( body.activity ) || activity_handlers::shared_game( body.activity ) ||
            body.activity.realtime_lesson() || body.activity.get_str_value( 0 ) == "realtime_animal" ||
            body.activity.get_str_value( 0 ) == butcher_zone_activity.str() ||
            ( is_realtime_disassembly( body.activity ) &&
              body.activity.get_str_value( 1 ) == disassembly_zone_activity.str() ) ) {
            const swap_map context( guest_map( endpoint ) );
            body.cancel_activity();
        }
        if( body.activity.get_str_value( 0 ) == "realtime_peer_corpse" ) {
            const swap_map context( guest_map( endpoint ) );
            interrupt_corpse_job( body );
        }
    }
}

void native_player_simulation::detach_guest( player_id endpoint )
{
    if( auto it = guests.find( endpoint ); it != guests.end() ) {
        release_guest_reservations( endpoint );
        avatar &body = *it->second.body;
        const scoped_player_messages personal( &body );
        if( body.is_hauling() ) {
            const swap_map context( guest_map( endpoint ) );
            body.stop_hauling();
        }
        if( body.get_grab_type() != object_type::NONE || body.activity.id() == furniture_activity ) {
            const swap_map context( guest_map( endpoint ) );
            if( body.activity.id() == furniture_activity ) {
                body.cancel_activity();
            }
            body.grab( object_type::NONE );
        }
        if( body.in_vehicle ) {
            map &area = guest_map( endpoint );
            const swap_map context( area );
            area.unboard_passenger( body, body.pos_bub( area ), body.is_dead_state() );
        }
        checkpoint_guest_progress( body );
        forget_body( &body );
        guests.erase( it );
        refresh_work_speed();
        monster_windows remaining;
        for( const auto &entry : guests ) {
            const auto &window = entry.second.region;
            if( window && !entry.second.body->is_dead_state() &&
                std::find( remaining.begin(), remaining.end(), window ) == remaining.end() ) {
                remaining.push_back( window );
            }
        }
        reconcile_windows( owner, std::move( remaining ) );
        // Release removed IDs before a reconnect can restore their overmap copies.
        sync_monsters();
        sync_npcs();
        core.retire_player( endpoint );
        actor_pose_changed = true;
    }
}

static void advance_work( avatar &actor, map &here, std::chrono::milliseconds game_elapsed,
                          std::chrono::milliseconds &craft_elapsed, std::int64_t &activity_move_credit )
{
    const activity_id work = actor.activity.id();
    const auto assignment = actor.activity.realtime_work_id;
    if( work == craft_activity && !valid_craft_bench( actor, here, actor.activity ) ) {
        actor.cancel_activity();
        activity_move_credit = 0;
        craft_elapsed = std::chrono::milliseconds::zero();
        actor.add_msg_if_player( m_info, _( "You can't continue this craft right now." ) );
        return;
    }
    if( is_realtime_disassembly( actor.activity ) &&
        actor.activity.get_str_value( 1 ) == "ACT_MULTIPLE_DIS" ) {
        static const activity_id zone( "ACT_MULTIPLE_DIS" );
        const auto *job = dynamic_cast<const disassemble_activity_actor *>( actor.activity.get_actor() );
        if( actor.in_vehicle || actor.is_mounted() || actor.backlog.empty() ||
            actor.backlog.front().id() != zone || !job || !job->target ||
            job->target.where() != item_location::type::map || job->target.pos_abs() != actor.activity.placement ||
            job->target->typeId().str() != "disassembly" || job->target->is_favorite ||
            !job->target->is_craft() || job->target->components.size() != 1 ||
            actor.activity.position < 1 || job->target->get_making_batch_size() != actor.activity.position ||
            job->target->get_var( "activity_var" ) != actor.name ||
            !valid_zone_site( zone, actor, here, actor.activity.placement ) ||
            !realtime_transfer_reachable( job->target, actor ) ) {
            actor.cancel_activity();
            activity_move_credit = 0;
            craft_elapsed = std::chrono::milliseconds::zero();
            return;
        }
    }
    if( work == build_activity ) {
        const auto site = here.get_bub( actor.activity.placement );
        const partial_con *pc = here.partial_con_at( site );
        if( pc && pc->id.is_valid() && pc->id->time == 0 && realtime_build_valid( actor, actor.activity ) ) {
            // Zero-duration projects still commit at the authority boundary.
            craft_elapsed = std::chrono::milliseconds::zero();
            activity_move_credit = 0;
            complete_construction( &actor );
            return;
        }
    }
    // Keep both elapsed time and speed-weighted moves across ticks and saves.
    // The native actor checks tools, failure and proficiency at each work interval.
    constexpr std::chrono::milliseconds interval{ 1000 };
    // On full intervals the native build handler performs the same validation.
    if( work == build_activity && craft_elapsed + game_elapsed < interval &&
        !realtime_build_valid( actor, actor.activity ) ) {
        actor.cancel_activity();
        activity_move_credit = 0;
        craft_elapsed = std::chrono::milliseconds::zero();
        add_msg( m_info, _( "You can't build that!" ) );
        return;
    }
    const int before = actor.get_moves();
    on_out_of_scope restore_moves( [&]() { actor.set_moves( before ); } );
    while( game_elapsed.count() > 0 ) {
        const auto slice = std::min( game_elapsed, interval - craft_elapsed );
        game_elapsed -= slice;
        craft_elapsed += slice;
        activity_move_credit += std::max( 1, actor.get_speed() ) * slice.count();
        if( craft_elapsed < interval ) {
            return;
        }
        craft_elapsed = std::chrono::milliseconds::zero();
        const auto budget = activity_move_credit / activity_units_per_move;
        activity_move_credit %= activity_units_per_move;
        actor.set_moves( static_cast<int>( budget ) );
        actor.activity.do_turn( actor, true );
        if( actor.activity.id() != work || !owns_work( actor.activity, assignment ) ||
            actor.is_dead_state() || actor.in_sleep_state() ) {
            activity_move_credit = 0;
            return;
        }
    }
}

// Single-player and connected avatars pay from distinct accounts on the same clock.
static void advance_fertilizing( avatar &actor, map &here, std::chrono::milliseconds work_elapsed,
                                 std::int64_t &activity_move_credit )
{
    player_activity &job = actor.activity;
    if( !valid_fertilizing( actor, here, job ) ) {
        actor.cancel_activity();
        activity_move_credit = 0;
        add_msg( m_info, _( "You can't do that right now." ) );
        return;
    }
    activity_move_credit += moves_per_turn * work_elapsed.count();
    const auto spent = std::min<std::int64_t>( job.moves_left,
                       activity_move_credit / activity_units_per_move );
    job.moves_left -= spent;
    activity_move_credit -= spent * activity_units_per_move;
    actor.set_activity_level( job.exertion_level() );
    if( job.moves_left == 0 ) {
        const itype_id type( job.str_values.front() );
        const auto tile = here.get_bub( job.placement );
        const int before = actor.get_moves();
        // The native function charges ten seconds. The work clock already paid for them.
        iexamine::fertilize_plant( actor, tile, type );
        actor.set_moves( before );
        activity_move_credit = 0;
        job = player_activity();
        if( here.i_at( tile ).size() > 1 && actor.has_amount( type, 1 ) ) {
            player_activity next( fertilize_activity );
            next.str_values = { type.str() };
            actor.assign_activity( next );
        } else if( !actor.has_amount( type, 1 ) ) {
            add_msg( m_info, _( "You have run out of %s." ), item::nname( type ) );
        }
    }
}

static void pay_atm_work( avatar &actor, map &here, std::chrono::milliseconds work_elapsed,
                          std::int64_t &activity_move_credit )
{
    actor.set_activity_level( actor.activity.exertion_level() );
    activity_move_credit += std::max( 1, actor.get_speed() ) * work_elapsed.count();
    const int paid = static_cast<int>( activity_move_credit / activity_units_per_move );
    advance_atm( actor, here, paid );
    activity_move_credit = is_atm_job( actor.activity ) ? activity_move_credit % activity_units_per_move : 0;
}

static void advance_actor_job( avatar &actor, std::chrono::milliseconds activity_elapsed,
                               std::int64_t &activity_move_credit, bool based_on_time,
                               bool repair, bool hauling )
{
    const activity_id running_activity = actor.activity.id();
    const int rate = based_on_time ? moves_per_turn : std::max( 1, actor.get_speed() );
    read_activity_actor::advance_realtime_reader( actor.activity,
            static_cast<int>( activity_elapsed.count() ) );
    activity_move_credit += rate * activity_elapsed.count();
    const int available_moves = static_cast<int>( activity_move_credit / activity_units_per_move );
    const int elapsed_turns = based_on_time ? available_moves / moves_per_turn : 0;
    const int budget = based_on_time ? elapsed_turns * moves_per_turn : available_moves;
    if( budget <= 0 ) {
        return;
    }
    const int before = actor.get_moves();
    on_out_of_scope restore_moves( [&]() {
        actor.set_moves( before );
    } );
    actor.set_moves( budget );
    std::int64_t spent;
    if( repair ) {
        const int applied = std::min( actor.activity.moves_left, budget );
        actor.activity.moves_left -= applied;
        // NEITHER activities keep their own budget. Do not run legacy auto-needs
        // repeatedly while the single attempt is pending.
        if( actor.activity.moves_left <= 0 ) {
            actor.activity.do_turn( actor, false, 1 );
        }
        spent = applied;
    } else {
        actor.activity.do_turn( actor, hauling, elapsed_turns );
        spent = based_on_time ? budget : budget - actor.get_moves();
    }
    activity_move_credit -= spent * activity_units_per_move;
    if( actor.activity.id() != running_activity ) {
        activity_move_credit = std::min<std::int64_t>( 0, activity_move_credit );
    }
}

// Throttle can arrive before the first simulation step finishes an instant start.
// Leave validation and fuel checks to advance_ignition, even for pedal power.
static bool instant_driver_start( const avatar &who )
{
    return who.controlling_vehicle && who.activity.id() == start_engines_activity &&
           who.activity.moves_left == 0 && who.activity.get_str_value( 3 ) == "driver";
}

static void advance_ignition( avatar &who, map &area, std::chrono::milliseconds work_elapsed,
                              std::int64_t &credit )
{
    if( !pending_engine_start( who, area, who.activity ) ) {
        who.cancel_activity();
        credit = 0;
        who.add_msg_if_player( m_info, _( "You can't take control of this vehicle right now." ) );
        return;
    }
    // Engine startup is based on time. A driver's speed must not change it.
    if( who.activity.moves_left > 0 ) {
        advance_actor_job( who, work_elapsed, credit, true, false, false );
        return;
    }
    // Instant-start engines still need the native fuel and fault checks.
    const int before = who.get_moves();
    who.activity.do_turn( who, false, 1 );
    who.set_moves( before );
    credit = 0;
}

static void pay_object_bash( avatar &who, map &area, creature_tracker &tracker,
                             std::chrono::milliseconds elapsed, std::int64_t &credit )
{
    credit += std::max( 1, who.get_speed() ) * elapsed.count();
    const int paid = static_cast<int>( std::min<std::int64_t>( who.activity.moves_left,
                                      credit / activity_units_per_move ) );
    advance_object_bash( who, area, tracker, paid );
    credit = who.activity.id().str() == "ACT_BASH" ?
             credit - static_cast<std::int64_t>( paid ) * activity_units_per_move : 0;
}

static void pay_toolmod_work( avatar &who, std::chrono::milliseconds elapsed,
                              std::int64_t &credit, bool guest, bool canceled )
{
    const auto &job = who.activity;
    if( canceled || who.is_underwater() || !valid_toolmod( who, job ) ||
        ( guest && ( !job.targets[0].held_by( who ) || !job.targets[0]->is_owned_by( who, true ) ||
                     !job.targets[1]->is_owned_by( who, true ) ) ) ) {
        who.cancel_activity();
        credit = 0;
        return;
    }
    // A one-move native installation consumes a whole work turn in a room.
    advance_actor_job( who, elapsed, credit, true, false, false );
}

static void advance_work_turns( avatar &actor, std::chrono::milliseconds work_elapsed,
                                std::int64_t &activity_move_credit )
{
    const auto running_activity = actor.activity.id();
    // Both per-turn actors and the infusion EOC need one call per native work second.
    activity_move_credit += moves_per_turn * work_elapsed.count();
    constexpr std::int64_t turn_cost = moves_per_turn * activity_units_per_move;
    const int before = actor.get_moves();
    on_out_of_scope restore_moves( [&]() { actor.set_moves( before ); } );
    while( activity_move_credit >= turn_cost && actor.activity.id() == running_activity &&
           !actor.is_dead_state() ) {
        // A single simulation step can cross several work seconds. Check
        // the source again after each XP award or reader power charge.
        if( running_activity == spell_study_activity && !valid_spell_study( actor, actor.activity ) ) {
            actor.cancel_activity();
            add_msg( m_info, _( "You stop reading." ) );
            break;
        }
        activity_move_credit -= turn_cost;
        actor.set_moves( moves_per_turn );
        actor.activity.do_turn( actor, false, 1 );
    }
    if( actor.activity.id() != running_activity ) {
        activity_move_credit = 0;
    }
}

static void advance_pulp_job( avatar &who, std::chrono::milliseconds elapsed, std::int64_t &credit )
{
    constexpr std::int64_t turn_cost = moves_per_turn * activity_units_per_move;
    credit += moves_per_turn * elapsed.count();
    const int before = who.get_moves();
    on_out_of_scope restore_moves( [&]() { who.set_moves( before ); } );
    while( credit >= turn_cost && who.activity.id() == pulp_activity && !who.is_dead_state() ) {
        credit -= turn_cost;
        who.set_moves( moves_per_turn );
        who.activity.do_turn( who, false, 0 );
    }
    if( who.activity.id() != pulp_activity ) {
        credit = 0;
    }
}

// Tool actors perform work, award XP or spend charges once per native
// work second. A simulation step can cross several such boundaries.
static void advance_liquid_job( avatar &actor, std::chrono::milliseconds elapsed,
                                std::int64_t &credit, bool guest )
{
    const int before = actor.get_moves();
    on_out_of_scope restore( [&]() { actor.set_moves( before ); } );
    constexpr std::int64_t turn_cost = moves_per_turn * activity_units_per_move;
    credit += moves_per_turn * elapsed.count();
    while( credit >= turn_cost && actor.activity.id() == liquid_activity && !actor.is_dead_state() ) {
        // Measured pours validate both bound sites and the destination pocket inside do_turn.
        if( guest && ( actor.is_mounted() || actor.controlling_vehicle || actor.is_underwater() ) ) {
            actor.activity.set_to_null();
            break;
        }
        // Map pours have a different target layout. Their native handler replans
        // the exact source and destination, including the fixture, on every batch.
        if( guest && !is_container_pour( actor.activity ) && !is_map_pour( actor.activity ) ) {
            const auto &targets = actor.activity.targets;
            const bool supply = actor.activity.get_str_value( 1 ) == measured_map_tag &&
                                actor.activity.get_str_value( 7 ) == "infinite";
            // Native fill_liquid_do_turn validates the actual tank, contents,
            // station or hose on every work second. Never accept an unbound tank.
            const bool tank = actor.activity.get_str_value( 1 ) == measured_tank_tag;
            const bool bound_tank = tank && targets.size() == 3 &&
                                    ( actor.activity.get_str_value( 9 ) == "peer_faucet" ||
                                      actor.activity.get_str_value( 9 ) == "peer_hose" );
            bool map_source = supply && targets.size() == 1;
            if( !supply && targets.size() == 2 && targets.back() &&
                targets.back().where() == item_location::type::map ) {
                if( actor.activity.get_str_value( 1 ) == measured_map_tag ) {
                    // Kegs, vats and fuel pumps use dedicated draws. Native transfer still
                    // checks the saved fixture, stack identity, owner and range.
                    map &area = get_map();
                    const auto tile = targets.back().pos_bub( area );
                    map_source = area.inbounds( tile ) && !actor.is_blind() && !actor.is_hauling() &&
                                 !area.veh_at( tile ) &&
                                 ( ( area.i_at( tile ).size() == 1 &&
                                     ( area.furn( tile )->keg_capacity > 0_ml ||
                                       vat_allows_draw( area, tile, *targets.back() ) ) ) ||
                                   ( can_reach_door( actor, area, area.get_abs( tile ) ) &&
                                     ( area.has_furn( tile ) ? area.furn( tile )->has_examine( iexamine::gaspump ) :
                                       area.ter( tile )->has_examine( iexamine::gaspump ) ) ) ||
                                   ( area.accessible_items( tile ) &&
                                     ( area.furn( tile )->has_examine( iexamine::finite_water_source ) ||
                                       area.ter( tile )->has_examine( iexamine::finite_water_source ) ) ) ) &&
                                 sees_tile( actor, area, tile );
                } else {
                    map_source = realtime_transfer_reachable( targets.back(), actor );
                }
            }
            if( ( tank ? !bound_tank : !map_source || actor.in_vehicle ) ||
                !targets.front() || !targets.front().held_by( actor ) ||
                !realtime_transfer_reachable( targets.front(), actor ) ) {
                actor.activity.set_to_null();
                break;
            }
        }
        credit -= turn_cost;
        actor.set_moves( moves_per_turn );
        actor.activity.do_turn( actor, true, 1 );
    }
    if( actor.activity.id() != liquid_activity ) {
        credit = 0;
    }
}

static bool advance_tool_job( avatar &actor, map &here, std::chrono::milliseconds elapsed,
                              std::int64_t &credit )
{
    const activity_id running = actor.activity.id();
    const int before = actor.get_moves();
    on_out_of_scope restore( [&]() { actor.set_moves( before ); } );
    constexpr std::int64_t turn_cost = moves_per_turn * activity_units_per_move;
    credit += moves_per_turn * elapsed.count();
    while( credit >= turn_cost && actor.activity.id() == running && !actor.is_dead_state() ) {
        credit -= turn_cost;
        actor.set_moves( running.str() == "ACT_OXYTORCH" ? moves_per_turn :
                         std::max( 1, actor.get_speed() ) );
        actor.activity.do_turn( actor, false, 1 );
        if( credit >= turn_cost && actor.activity.id() == running &&
            ( !realtime_tool_work( actor.activity ) || !validate_site_work( actor, here, actor.activity ) ) ) {
            return false;
        }
    }
    if( actor.activity.id() != running ) {
        credit = 0;
    }
    return true;
}

// Keep the native work cost and furniture mutation, but walk the intervening
// distance through the same swept collision path as normal player movement.
static void pay_furniture_work( avatar &actor, std::chrono::milliseconds work_elapsed,
                                std::int64_t &activity_move_credit )
{
    if( !dynamic_cast<const move_furniture_activity_actor *>( actor.activity.get_actor() ) ||
        actor.activity.moves_left < 0 || actor.activity.moves_left > actor.activity.moves_total ||
        actor.is_mounted() || actor.in_vehicle ) {
        actor.cancel_activity();
        activity_move_credit = 0;
        return;
    }
    actor.set_activity_level( actor.activity.exertion_level() );
    activity_move_credit += moves_per_turn * work_elapsed.count();
    const auto paid = std::min<std::int64_t>( actor.activity.moves_left,
                      activity_move_credit / activity_units_per_move );
    actor.activity.moves_left -= paid;
    activity_move_credit = actor.activity.moves_left == 0 ? 0 :
                           activity_move_credit - paid * activity_units_per_move;
}

static bool furniture_step_for( game &owner, map &here, avatar &actor, world_position from,
                                double &dx, double &dy, std::chrono::milliseconds now,
                                std::chrono::milliseconds &next_escape_attempt,
                                std::int64_t &activity_move_credit,
                                std::chrono::milliseconds work_elapsed )
{
    player_activity &job = actor.activity;
    const auto abort = [&]() {
        if( job.id() == furniture_activity ) {
            actor.cancel_activity();
        } else {
            actor.grab( object_type::NONE );
        }
        activity_move_credit = 0;
        return false;
    };
    if( actor.get_grab_type() != object_type::FURNITURE || actor.in_vehicle || actor.is_hauling() ||
        actor.grab_point.z() != 0 || actor.grab_point == tripoint_rel_ms::zero ||
        actor.has_flag( cannot_move ) ) {
        return abort();
    }
    const double norm = std::hypot( dx, dy );
    const tripoint_rel_ms intent = norm < 1e-7 ? tripoint_rel_ms::zero :
                                   tripoint_rel_ms( static_cast<int>( std::lround( dx / norm ) ),
                                           static_cast<int>( std::lround( dy / norm ) ), 0 );
    const auto start = [&]() {
        const auto origin = actor.pos_abs();
        const auto source = origin + actor.grab_point;
        if( !here.inbounds( source ) || square_dist( origin, source ) != 1 ||
            !here.has_furn( here.get_bub( source ) ) ||
            !here.furn( here.get_bub( source ) ).obj().is_movable() ) {
            return abort();
        }
        if( intent == tripoint_rel_ms::zero ) {
            return false;
        }
        const auto step = intent;
        const auto dest = source + step;
        if( !here.inbounds( dest ) || !here.inbounds( origin + step ) ||
            !can_move_furniture( actor, here.get_bub( dest ), step ) ) {
            return false;
        }
        if( now < next_escape_attempt ) {
            return false;
        }
        if( !actor.move_effects( false ) ) {
            next_escape_attempt = now +
                                  std::chrono::milliseconds( 100000 / std::max( 1, actor.get_speed() ) );
            return false;
        }
        player_activity work( move_furniture_activity_actor( step, false ) );
        work.placement = origin;
        work.coords = { source, dest };
        work.str_values = { "realtime_furniture", storage_fixture_key( here, here.get_bub( source ) ) };
        work.values = { 0 }; // 1 once a push has cleared the player's path.
        actor.assign_activity( work );
        return job.id() == furniture_activity;
    };
    if( !job ) {
        start();
        return false;
    }
    if( job.coords.size() != 2 || job.str_values.size() != 2 ||
        job.str_values.front() != "realtime_furniture" || job.values.size() != 1 ||
        !here.inbounds( job.placement ) || !here.inbounds( job.coords[0] ) ||
        !here.inbounds( job.coords[1] ) ) {
        return abort();
    }
    const auto source = job.coords[0];
    const auto dest = job.coords[1];
    const auto step = dest - source;
    const auto goal = job.placement + step;
    // Any stride away from the fixture (including a diagonal) must let
    // the player clear the old tile before the fixture can follow.
    const bool pull = step.x() * actor.grab_point.x() + step.y() * actor.grab_point.y() < 0;
    const bool committed = job.values.front() == 1;
    const auto furniture = here.get_bub( committed ? dest : source );
    const auto target = here.get_bub( dest );
    if( job.placement + actor.grab_point != source || step.z() != 0 ||
        square_dist( source, dest ) != 1 || square_dist( source, job.placement ) != 1 ||
        ( !committed && job.values.front() != 0 ) || ( committed && ( pull || job.moves_left != 0 ) ) ||
        ( actor.pos_abs() != job.placement && ( job.moves_left != 0 || ( !committed && !pull ) ||
          square_dist( actor.pos_abs(), goal ) > 1 || square_dist( actor.pos_abs(), job.placement ) > 1 ) ) ||
        !here.inbounds( goal ) || storage_fixture_key( here, furniture ) != job.str_values.back() ||
        !here.furn( furniture ).obj().is_movable() || here.veh_at( furniture ) ) {
        return abort();
    }
    // An ordinary obstruction is not a request to let go. Only discard
    // pending work while the original fixture is still within reach.
    const auto blocked = [&]() {
        if( committed || actor.pos_abs() != job.placement ) {
            return abort();
        }
        job.set_to_null();
        activity_move_credit = 0;
        return false;
    };
    if( !committed && actor.pos_abs() == job.placement && intent != tripoint_rel_ms::zero &&
        intent != step ) {
        blocked();
        start();
        return false;
    }
    const auto landing = here.get_bub( goal );
    if( here.veh_at( landing ) || !here.has_floor( landing ) ||
        swimming_tile( here, landing, actor ) || ( goal != source && here.impassable( landing ) ) ||
        ramp_step( here, goal ) || here.veh_at( target ) || !here.has_floor( target ) ||
        here.has_flag( ter_furn_flag::TFLAG_DEEP_WATER, target ) ||
        here.has_flag( ter_furn_flag::TFLAG_DESTROY_ITEM, target ) ||
        here.has_flag( ter_furn_flag::TFLAG_RAMP_UP, target ) ||
        here.has_flag( ter_furn_flag::TFLAG_RAMP_DOWN, target ) ||
        ( !committed && ( here.has_items( target ) || here.has_furn( target ) ||
                          here.impassable( target ) ) ) ) {
        return blocked();
    }
    if( !committed && step.x() != 0 && step.y() != 0 ) {
        // A full tile of furniture cannot cut through either inside corner.
        const auto corner_blocked = [&]( const tripoint_bub_ms &corner ) {
            return here.impassable( corner ) || here.has_furn( corner ) || here.veh_at( corner ) ||
                   get_creature_tracker().creature_at<monster>( corner ) || get_creature_tracker().creature_at<npc>( corner );
        };
        if( corner_blocked( furniture + tripoint_rel_ms( step.x(), 0, 0 ) ) ||
            corner_blocked( furniture + tripoint_rel_ms( 0, step.y(), 0 ) ) ) {
            return blocked();
        }
    }
    if( job.moves_left > 0 ) {
        return false;
    }
    const auto finish = [&]() {
        const int before = actor.get_moves();
        job.do_turn( actor, false, 1 );
        actor.set_moves( before );
        activity_move_credit = 0;
        return false;
    };
    const auto center = tile_center( goal );
    dx = center.x - from.x;
    dy = center.y - from.y;
    const bool arrived = std::hypot( dx, dy ) < 1e-7;
    if( !committed && ( !pull || arrived ) ) {
        // A neighboring body can overlap the destination even when its native
        // tile index is empty. Do not push scenery into that body.
        const auto overlaps = [&]( const Creature &other ) {
            return !other.is_dead_state() && !other.is_hallucination() &&
                   actor_overlaps_tile( saved_position( other ), dest );
        };
        if( actor_overlaps_tile( from, dest ) ||
            ( &actor != &get_avatar() && overlaps( get_avatar() ) ) ||
            std::any_of( remote_bodies.begin(), remote_bodies.end(), [&]( const auto &entry ) {
                return entry.second != &actor && overlaps( *entry.second );
            } ) ) {
            return blocked();
        }
        for( const auto &other : get_creature_tracker().get_monsters_list() ) {
            if( overlaps( *other ) ) {
                return blocked();
            }
        }
        for( const npc &other : owner.all_npcs() ) {
            if( overlaps( other ) ) {
                return blocked();
            }
        }
        const auto moved = here.furn( furniture );
        const bool stationary = move_furniture( actor, step, pull, true );
        if( stationary ) {
            if( pull ) {
                actor.grab( object_type::NONE );
            }
            return finish();
        }
        // A push or lateral move clears the way before the player's stride.
        // Follow the new square only once the original move actually succeeded.
        if( here.has_furn( furniture ) || here.furn( target ) != moved ) {
            return abort();
        }
        job.str_values.back() = storage_fixture_key( here, target );
        job.values.front() = 1;
    }
    if( arrived ) {
        finish();
        // No idle frame between strides. The completed job owed no work
        // this tick, so the next one may use this tick's payment once.
        if( actor.get_grab_type() != object_type::FURNITURE || job || !start() ) {
            return false;
        }
        pay_furniture_work( actor, work_elapsed, activity_move_credit );
        if( !job || job.moves_left > 0 ) {
            return false;
        }
        dx = intent.x();
        dy = intent.y();
        // The new goal is one tile away, so this cannot chain a second stride.
        return furniture_step_for( owner, here, actor, from, dx, dy, now, next_escape_attempt,
                                   activity_move_credit, std::chrono::milliseconds::zero() );
    }
    if( here.impassable( landing ) ) {
        return abort();
    }
    return true;
}

static bool valid_communion( const avatar &actor, map &here )
{
    const auto &job = actor.activity;
    return !( job.values.size() != 2 || job.values[0] < 0 || job.values[0] > job.values[1] ||
            job.values[1] < 1 || job.values[1] > to_turns<int>( 180_minutes ) ||
            job.moves_left < 0 || job.moves_left > job.moves_total ||
            job.moves_total != calendar::INDEFINITELY_LONG ||
            ( job.name != "TREE_COMMUNION" && job.name != "ARVORE_FOREST_MAPPING" ) ||
            !actor.has_trait( trait_id( job.name ) ) || job.placement != actor.pos_abs() ||
            actor.in_vehicle || actor.is_mounted() || actor.is_underwater() ||
            job.coords.size() != 1 || !here.inbounds( job.coords.front() ) ||
            job.coords.front().z() != actor.posz() || square_dist( job.coords.front(), actor.pos_abs() ) > 1 ||
            here.ter( here.get_bub( job.coords.front() ) ).id().str() != job.get_str_value( 0 ) ||
            !here.has_flag( ter_furn_flag::TFLAG_TREE, here.get_bub( job.coords.front() ) ) ||
            !overmap_buffer.ter( actor.pos_abs_omt() ).obj().is_wooded() );
}

static bool guest_step_allowed( avatar &body, std::chrono::milliseconds now,
                                std::chrono::milliseconds &ready )
{
    if( player_move_effects( body ) ) {
        return true;
    }
    // As for the host, a failed escape costs a base action, not a render frame.
    ready = now + std::chrono::milliseconds( 100000 / std::max( 1, body.get_speed() ) );
    return false;
}

bool native_player_simulation::saddle_input::held( const avatar &rider,
        const movement_intent &intent, std::chrono::milliseconds elapsed )
{
    if( !rider.in_vehicle || rider.controlling_vehicle || direction != point( intent.x, intent.y ) ) {
        direction = point::zero;
    }
    if( direction == point::zero ) {
        return false;
    }
    if( crossing ) {
        *crossing -= elapsed;
        if( crossing->count() <= 0 ) {
            direction = point::zero;
            return false;
        }
    }
    return true;
}

void native_player_simulation::saddle_input::boarded( map &area, const avatar &rider,
        const movement_intent &intent )
{
    const vehicle *veh = passenger_vehicle( area, rider );
    const int seat = veh ? passenger_seat( *veh, rider ) : -1;
    if( !veh || !cycle_saddle( *veh, seat ) ) {
        return;
    }
    direction = point( intent.x, intent.y );
    crossing.reset();
    // Allow a sustained walk across a bike with a clear far side. Against
    // a pannier the same input must not eject the rider back toward entry.
    const double angle = ( intent.heading_degrees - ground_vehicle_pose( *veh ).heading ) * pi / 180.;
    const double right = intent.x * std::sin( angle ) + intent.y * std::cos( angle );
    const auto across = veh->part( seat ).mount + point_rel_ms( 0, right > 0 ? 1 : -1 );
    if( std::abs( right ) > .01 && veh->parts_at_relative( across, true ).empty() ) {
        crossing = std::chrono::milliseconds( 400 );
    }
}

void native_player_simulation::update_guests( std::chrono::milliseconds elapsed,
        std::chrono::milliseconds base_work_elapsed,
        std::chrono::milliseconds game_elapsed )
{
    // Crossing floors may replace a guest region. Wait until the scoped map
    // for the current step has been restored before changing the lease.
    std::vector<std::pair<player_id, int>> arrivals;
    for( auto &[endpoint, remote] : guests ) {
        if( !remote.active ) {
            continue;
        }
        avatar &body = *remote.body;
        const scoped_player_messages personal( &body );
        const scoped_crafter crafter( body );
        map &area = guest_map( endpoint );
        // Keep the departure floor alive until the scoped map is restored.
        const auto before_step = body.pos_abs();
        const on_out_of_scope movement( [&] {
            if( body.pos_abs() != before_step ) {
                guest_moved( body, guest_map( endpoint ), before_step );
            }
        } );
        const auto departure_region = remote.region;
        const swap_map context( area );
        const auto bonus = spell_moves::advance( body, elapsed );
        if( bonus.count() && remote.action.next_attack > core.time().action_time ) {
            remote.action.next_attack = std::max( core.time().action_time, remote.action.next_attack - bonus );
        }
        bind_work( body.activity, remote.work_id, remote.work_credit, remote.work_time );
        const auto work_elapsed = work_budget( body, area, remote.pace, elapsed, base_work_elapsed,
                                               remote.work_time, remote.work_credit, remote.work_id );
        const auto input = core.player_input( endpoint );
        // Consume even while busy so a click cannot fire after waking or a job.
        auto combat = core.take_combat_input( endpoint );
        if( combat.ranged_mutation.empty() && weapon_mode::defense_selected( body ) ) {
            combat.primary_held = combat.primary_pressed = false;
        }
        if( flings.advance( remote.entity.value, body, body.pos_abs(), elapsed ) ) {
            remote.stop_travel();
            remote.action.lower();
            core.set_position( remote.entity, saved_position( body ) );
            actor_pose_changed = true;
            area.invalidate_visibility_cache();
            continue;
        }
        if( !input || !input->connected || !combat.aim_held || body.activity ||
            body.is_mounted() || body.is_dead_state() || body.in_sleep_state() ||
            !area.inbounds( body.pos_abs() ) ) {
            remote.action.lower();
        }
        const auto valid_zone_tool = [&]( const activity_id &order, const item_location &tool ) {
            if( body.in_vehicle || body.is_mounted() || body.is_underwater() || body.is_hauling() ||
                body.get_grab_type() != object_type::NONE || !tool || !tool.held_by( body ) ||
                !realtime_transfer_reachable( tool, body ) || tool->is_broken() ) {
                return false;
            }
            return zone_tool_supports( order == mop_activity ? mop_zone_activity : order, *tool, body );
        };
        if( remote.approach ) {
            const auto &trip = *remote.approach;
            const auto p = area.get_bub( trip.target );
            if( combat.cancel_pressed || body.is_blind() || body.is_underwater() || !area.inbounds( p ) ||
                area.ter( p ) != trip.terrain || area.furn( p ) != trip.furniture ||
                ( trip.check_vehicle ? !trip.check_vehicle( body, area, p ) : !!area.veh_at( p ) ) ||
                area.dangerous_field_at( p ) ||
                ( !trip.stairs && storage_revision( area, p ) != trip.revision ) ||
                ( ( trip.pickup_sequence || !trip.corpses.empty() ) && !trip.check_vehicle &&
                  !same_ground_item( body, area, p, trip.top, trip.corpses ) ) ) {
                remote.stop_travel();
            }
        }
        if( remote.loot && ( combat.cancel_pressed || body.is_underwater() ||
            !valid_loot_walk( *remote.loot, body, area ) ) ) {
            remote.stop_travel();
        }
        if( remote.zone ) {
            const auto &walk = remote.zone->walk;
            const bool needs_tool = uses_selected_zone_tool( walk.job ) && !remote.zone->automatic;
            const auto &tool = remote.zone->tool;
            const bool fetching = tool.where() == item_location::type::map;
            if( combat.cancel_pressed || body.is_underwater() ||
                ( fetching && ( !tool || !area.inbounds( tool.pos_abs() ) ||
                                !area.accessible_items( area.get_bub( tool.pos_abs() ) ) ) ) ||
                ( needs_tool && !valid_zone_tool( walk.job, tool ) ) ||
                !valid_zone_walk( walk.job, body, area, walk.site, walk.fertilizer, walk.blueprint,
                                  walk.vehicle_id, walk.part_id ) ) {
                remote.stop_travel();
            }
        }
        const bool hauling_to_stairs = remote.approach && remote.approach->stairs && body.is_hauling() &&
                                       ( !body.activity || ( body.activity.id() == move_items_activity &&
                                         body.activity.get_str_value( 0 ) == "realtime_haul" &&
                                         body.pos_abs() == remote.approach->target ) );
        if( remote.boarding ) {
            const auto &goal = remote.boarding->destination;
            auto *car = goal.chassis.get();
            const auto &pose = remote.boarding->pose;
            const auto now = car ? ground_vehicle_pose( *car ) : pose;
            const int seat = car ? car->part_with_feature( goal.mount, VPFLAG_BOARDABLE, true ) : -1;
            if( !car || !vehicle_stationary_for_work( *car ) || now.x != pose.x || now.y != pose.y ||
                now.heading != pose.heading || body.is_blind() || body.is_underwater() || seat < 0 ||
                !area.inbounds( car->abs_part_pos( seat ) ) ||
                area.dangerous_field_at( car->bub_part_pos( area, seat ) ) ||
                car->part( seat ).realtime_part_id != goal.part_id ||
                ( body.in_vehicle ? !remote.cabin_waypoint || goal.resolve( area, body ) < 0 :
                  remote.route.empty() || car->abs_part_pos( seat ) != remote.route.back() ||
                  !can_board_mount( area, *car, seat, body.posz() ) ) ) {
                remote.stop_travel();
            }
        }
        if( ( remote.boarding || remote.walking_to || remote.loot ||
              !remote.route.empty() || !remote.trip.empty() ) &&
            ( !input || !input->connected || combat.cancel_pressed || input->movement.x ||
            input->movement.y || ( ( body.activity || body.is_hauling() ) && !hauling_to_stairs ) ||
            ( body.in_vehicle && !remote.boarding ) || body.is_mounted() ||
            body.is_dead_state() || body.in_sleep_state() ||
            body.has_flag( cannot_move ) || body.get_grab_type() != object_type::NONE ) ) {
            remote.stop_travel();
        }
        if( body.activity.id() == autodrive_activity &&
            ( !input || !input->connected || combat.cancel_pressed || body.is_dead_state() ||
              body.in_sleep_state() || !area.inbounds( body.pos_abs() ) ||
              !driven_vehicle( area, body ) ) ) {
            body.cancel_activity();
        }
        if( !input || !input->connected || body.is_dead_state() || body.in_sleep_state() ||
            !area.inbounds( body.pos_abs() ) ) {
            continue;
        }
        // Guest-driven vehicles are excluded from the coasting pass. A personal
        // job (reload, eat, etc.) can finish this tick early, so advance the
        // chassis once even while the driver's hands are busy. Keep braking.
        bool stepped_while_busy = false;
        if( body.activity && body.activity.id() != autodrive_activity &&
            body.activity.id() != casting_activity && body.activity.id() != start_engines_activity ) {
            if( vehicle *veh = driven_vehicle( area, body ) ) {
                movement_intent busy;
                busy.brake = input->movement.brake &&
                             ( remote.sequence != input->acknowledged_sequence ||
                               core.time().action_time - remote.last_input <= std::chrono::milliseconds( 400 ) );
                step_vehicle( body, area, *veh, busy, elapsed );
                core.set_position( remote.entity, saved_position( body ) );
                stepped_while_busy = true;
            }
        }
        // Save-only jobs have no client action. Advance them on the same work
        // clock as the host, without replaying an old device operation.
        if( body.activity.id().str() == "ACT_MIGRATION_CANCEL" ) {
            remote.work_credit = 0;
            remote.work_time = {};
            if( is_instant_activity( body.activity ) ) {
                body.activity.do_turn( body, true );
            } else {
                body.activity.set_to_null();
                body.backlog.clear();
            }
            continue;
        }
        if( gunmod_work( body.activity.id() ) ) {
            if( combat.cancel_pressed || !valid_gunmod_work( body ) ) {
                body.cancel_activity();
                remote.work_credit = 0;
            } else {
                advance_actor_job( body, work_elapsed, remote.work_credit, false, false, false );
            }
            continue;
        }
        if( json_work_timer( body.activity ) ) {
            if( combat.cancel_pressed || !valid_data_delay( body.activity ) ) {
                body.cancel_activity();
                remote.work_credit = 0;
            } else {
                advance_work_turns( body, work_elapsed, remote.work_credit );
            }
            continue;
        }
        if( body.activity.id() == data_delay ) {
            remote.work_time = {};
            if( combat.cancel_pressed || !valid_data_delay( body.activity ) ) {
                body.cancel_activity();
                remote.work_credit = 0;
            } else {
                advance_actor_job( body, work_elapsed, remote.work_credit, true, false, false );
            }
            continue;
        }
        if( body.activity.id() == glide_activity ) {
            remote.stop_travel();
            update_glide( body, area, remote.entity, elapsed );
            actor_pose_changed = true;
            continue;
        }
        if( combat.cancel_pressed && ( body.activity.id() == furniture_activity ||
                                        ( !body.activity && body.get_grab_type() != object_type::NONE ) ) ) {
            if( body.activity ) {
                body.cancel_activity();
            } else {
                body.grab( object_type::NONE );
            }
            remote.work_credit = 0;
            continue;
        }
        if( body.activity.id() == move_items_activity && body.activity.get_str_value( 0 ) == "realtime_haul" ) {
            remote.work_time = {};
            if( combat.cancel_pressed || body.is_underwater() || body.is_dead_state() || body.in_sleep_state() ||
                !body.is_hauling() || !dynamic_cast<const move_items_activity_actor *>( body.activity.get_actor() ) ) {
                body.stop_hauling();
                remote.stop_travel();
                remote.work_credit = 0;
            } else {
                advance_actor_job( body, work_elapsed, remote.work_credit, false, false, true );
                if( !body.is_hauling() && remote.approach && remote.approach->stairs ) {
                    remote.stop_travel();
                }
            }
            continue;
        }
        const bool stop_site = combat.cancel_pressed && is_realtime_site_work( body.activity );
        if( body.activity && body.activity.id() != furniture_activity && body.activity.id() != casting_activity &&
            ( stop_site || ( !instant_driver_start( body ) &&
                             ( input->movement.x || input->movement.y ) &&
                             remote.sequence != input->acknowledged_sequence ) ) &&
            can_cancel_activity_by_input( body.activity ) ) {
            body.cancel_activity();
            remote.work_time = {};
            remote.work_credit = 0;
        }
        if( body.activity.id().str() == "ACT_INVOKE_ITEM" ) {
            // Never invoke the host's modal item action on a guest's behalf.
            if( combat.cancel_pressed || !fp3d_multiplayer::valid_peer_link( body ) ) {
                body.cancel_activity();
                remote.work_credit = 0;
            }
            continue;
        }
        if( body.activity.id() == unload_container_activity ||
            body.activity.id().str() == "ACT_REALTIME_MAPLE" || body.activity.id().str() == "ACT_REALTIME_VAT" ) {
            // Maple and vat handlers validate the site, tools and inputs both
            // during work and at completion. Unloading spends character moves.
            const bool unloading = body.activity.id() == unload_container_activity;
            remote.work_time = {};
            if( combat.cancel_pressed || ( unloading && !valid_container_unload( body, body.activity ) ) ) {
                body.cancel_activity();
                remote.work_credit = 0;
            } else {
                advance_actor_job( body, work_elapsed, remote.work_credit, !unloading, false, false );
            }
            continue;
        }
        if( body.activity.id().str() == "ACT_REALTIME_PROCESSOR" ) {
            const auto &job = body.activity;
            if( combat.cancel_pressed || body.in_vehicle || body.is_hauling() ||
                !can_reach_door( body, area, job.placement ) ||
                !valid_processor_transfer( job, body, area ) ) {
                body.cancel_activity();
                remote.work_credit = 0;
            } else {
                advance_actor_job( body, work_elapsed, remote.work_credit, true, false, false );
            }
            continue;
        }
        if( body.activity.id() == device_work ) {
            auto &job = body.activity;
            if( combat.cancel_pressed || body.in_vehicle || body.is_underwater() ||
                job.moves_total != to_moves<int>( 5_minutes ) || job.moves_left <= 0 ||
                job.moves_left > job.moves_total || job.targets.size() != 1 ||
                !valid_device_work( body, area, job ) || !job.targets.front()->is_owned_by( body, true ) ||
                !can_reach_door( body, area, job.placement ) || area.veh_at( area.get_bub( job.placement ) ) ) {
                body.cancel_activity();
                remote.work_credit = 0;
            } else {
                advance_actor_job( body, work_elapsed, remote.work_credit, true, false, false );
            }
            continue;
        }
        if( body.activity.id() == casting_activity ) {
            if( combat.cancel_pressed || !follow_spell_monster( body ) || !valid_peer_cast( body, body.activity ) ) {
                body.cancel_activity();
                remote.work_credit = 0;
            } else {
                advance_targeted_action( body, ( room_clock ? work_elapsed : elapsed ) + bonus,
                                         remote.work_credit );
                if( spell_cast_ready( body.activity ) ) {
                    const auto before = body.pos_abs();
                    const scoped_survey personal_map( body, remote.survey );
                    finish_spell_cast( body );
                    if( body.pos_abs() != before ) {
                        remote.stop_travel();
                        core.set_position( remote.entity, saved_position( body ) );
                        actor_pose_changed = true;
                        area.invalidate_visibility_cache();
                    }
                    remote.work_credit = 0;
                }
            }
            if( body.activity.id() != casting_activity ) {
                continue;
            }
        }
        if( body.activity.id() == pull_activity ) {
            if( combat.cancel_pressed || !valid_pull( body ) || body.in_vehicle || body.is_mounted() ) {
                body.cancel_activity();
                remote.work_credit = 0;
            } else {
                // Leave the paid action pending for this player's target picker.
                advance_targeted_action( body, room_clock ? work_elapsed : elapsed, remote.work_credit );
            }
            continue;
        }
        if( body.activity.id() == communion_activity ) {
            remote.work_time = {};
            if( combat.cancel_pressed || !remote.survey.known || !remote.survey.dirty ||
                !valid_communion( body, area ) ) {
                body.cancel_activity();
                remote.work_credit = 0;
            } else {
                const scoped_survey personal_map( body, remote.survey );
                const bool rooting = room_clock && body.activity.values.front() > 0;
                advance_actor_job( body, rooting ? work_elapsed : game_elapsed, remote.work_credit, true, false, false );
            }
            continue;
        }
        if( is_loot_job( body.activity.id() ) ) {
            remote.work_time = {};
            if( body.in_vehicle || body.is_mounted() || body.is_underwater() || body.is_hauling() ||
                body.get_grab_type() != object_type::NONE || combat.cancel_pressed ||
                input->movement.x || input->movement.y ) {
                body.activity = player_activity();
                remote.work_credit = 0;
                continue;
            }
            body.set_activity_level( body.activity.exertion_level() );
            remote.work_credit += std::max( 1, body.get_speed() ) * work_elapsed.count();
            const auto site = advance_loot_job( owner, body, area,
                              static_cast<int>( remote.work_credit / activity_units_per_move ) );
            remote.work_credit %= activity_units_per_move;
            if( site ) {
                // A trip retains the exact load. Manual input or an invalid route
                // discards the continuation without removing anything from the carrier.
                auto pending = std::make_shared<player_activity>( std::move( body.activity ) );
                body.activity = player_activity();
                if( valid_loot_walk( *pending, body, area ) && guest_travel( endpoint, *site, true ) ) {
                    remote.loot = std::move( pending );
                }
            }
            if( !body.activity ) {
                remote.work_credit = 0;
            }
            continue;
        }
        if( body.activity.id() == fertilize_activity &&
            body.activity.get_str_value( 1 ) == "realtime_fertilize" ) {
            remote.work_time = {};
            if( body.is_underwater() || body.is_hauling() || combat.cancel_pressed ||
                !can_reach_door( body, area, body.activity.placement ) ) {
                body.cancel_activity();
                remote.work_credit = 0;
            } else {
                advance_fertilizing( body, area, work_elapsed, remote.work_credit );
            }
            continue;
        }
        if( body.activity.id() == farm_activity || body.activity.id() == fertilize_activity ||
            body.activity.id() == blueprint_activity || body.activity.id() == disassembly_zone_activity ||
            body.activity.id() == butcher_zone_activity || vehicle_zone_job( body.activity.id() ) ||
            uses_selected_zone_tool( body.activity.id() ) ) {
            remote.work_time = {};
            const activity_id order = body.activity.id();
            // Only an explicit zone-menu order may choose or fetch a tool.
            // A vanished inventory selection must cancel, even after a walk.
            const bool fetching = body.activity.get_str_value( 0 ) == "realtime_peer_fetch";
            const bool automatic = ( order == mine_zone_activity || order == trees_zone_activity ||
                                     order == planks_zone_activity || order == fish_zone_activity ) &&
                                   ( fetching || ( body.activity.targets.empty() &&
                                                   body.activity.get_str_value( 0 ) == "realtime_auto_zone" ) );
            const bool needs_tool = uses_selected_zone_tool( order ) && !automatic;
            if( ( fetching && ( body.activity.targets.size() != 1 || !body.activity.targets.front() ||
                                body.activity.targets.front().where() != item_location::type::map ||
                                !realtime_transfer_reachable( body.activity.targets.front(), body ) ) ) ||
                ( needs_tool && ( body.activity.targets.size() != 1 ||
                                  !valid_zone_tool( order, body.activity.targets.front() ) ) ) ||
                body.in_vehicle || body.is_mounted() || body.is_underwater() || body.is_hauling() ||
                body.get_grab_type() != object_type::NONE || combat.cancel_pressed ||
                input->movement.x || input->movement.y ) {
                body.cancel_activity();
                remote.work_credit = 0;
                continue;
            }
            const item_location tool = ( needs_tool || fetching ) ? body.activity.targets.front() :
                                       item_location();
            if( order != mop_activity ) {
                // The native planner selects one faction-owned site. Only the existing
                // continuous guest route may move this character, never grid auto-move.
                remote.work_credit = 0;
                const int before = body.get_moves();
                body.set_moves( 1 );
                if( order == fertilize_activity ) {
                    plan_fertilizing( body, area );
                } else {
                    if( needs_tool ) {
                        body.activity.str_values = { "realtime_peer_zone" };
                    }
                    generic_multi_activity_handler( body.activity, body );
                    if( ( automatic || order == farm_activity || order == blueprint_activity ||
                          order == disassembly_zone_activity || order == butcher_zone_activity || vehicle_zone_job( order ) ) &&
                        body.activity.id().str() == "ACT_FETCH_REQUIRED" ) {
                        if( fetching ) {
                            body.activity.targets = { tool };
                        }
                        fetch_zone_tool( body, area );
                    }
                }
                body.set_moves( before );
                if( body.has_destination() ) {
                    const auto dest = body.get_destination_activity();
                    const auto path = body.get_auto_move_route();
                    body.clear_destination();
                    const auto walk = make_zone_walk( body, area, dest );
                    if( walk && walk->job == order && !path.empty() &&
                        valid_zone_walk( order, body, area, walk->site, walk->fertilizer, walk->blueprint,
                                         walk->vehicle_id, walk->part_id ) &&
                        guest_travel( endpoint, area.get_abs( path.back() ) ) ) {
                        item_location bound = needs_tool ? tool : item_location();
                        if( dest.get_str_value( 0 ) == "realtime_peer_fetch" && dest.targets.size() == 1 ) {
                            bound = dest.targets.front();
                        }
                        remote.zone = guest_actor::zone_trip{ *walk, bound, automatic };
                    }
                } else if( order == farm_activity && is_realtime_site_work( body.activity ) ) {
                    body.activity.str_values.push_back( order.str() );
                } else if( realtime_tool_work( body.activity ) && body.activity.str_values.size() == 4 ) {
                    body.activity.str_values.push_back( order.str() );
                } else if( body.activity.id() == mop_activity || body.activity.id() == order ) {
                    if( needs_tool ) {
                        body.activity.targets = { tool };
                    } else if( automatic && body.activity.id() == order && body.activity.targets.empty() ) {
                        body.activity.str_values = { "realtime_auto_zone" };
                    }
                } else if( body.activity && !realtime_tool_work( body.activity ) &&
                           !( vehicle_zone_job( order ) && body.activity.id() == vehicle_work_activity &&
                              body.activity.name == order.str() ) &&
                           !( order == butcher_zone_activity && is_butchery_activity( body.activity.id() ) ) &&
                           !( order == blueprint_activity && body.activity.id() == build_activity ) &&
                           !( order == disassembly_zone_activity && is_realtime_disassembly( body.activity ) ) ) {
                    // A selected tool must not silently fall back to an unrelated fetch.
                    body.cancel_activity();
                }
                if( vehicle_zone_job( order ) ) {
                    body.activity_vehicle_part_index = -1;
                }
            } else if( body.backlog.empty() || body.backlog.front().id() != mop_zone_activity ||
                       !dynamic_cast<const mop_activity_actor *>( body.activity.get_actor() ) ||
                       square_dist( body.activity.placement, body.pos_abs() ) > 1 ||
                       !valid_zone_site( mop_zone_activity, body, area, body.activity.placement ) ) {
                body.cancel_activity();
                remote.work_credit = 0;
            } else {
                advance_actor_job( body, work_elapsed, remote.work_credit, false, false, false );
                if( body.activity.id() == mop_zone_activity ) {
                    body.activity.targets = { tool };
                }
            }
            continue;
        }
        if( body.activity.id() == phone_basic_activity || body.activity.id() == phone_advanced_activity ) {
            remote.work_time = {};
            if( combat.cancel_pressed || !input || !input->connected || !valid_recovery( body ) ) {
                body.cancel_activity();
                remote.work_credit = 0;
            } else {
                body.set_activity_level( body.activity.exertion_level() );
                advance_actor_job( body, work_elapsed, remote.work_credit, true, false, false );
            }
            continue;
        }
        if( body.activity.id() == robot_control ) {
            remote.work_time = {};
            const auto &devices = body.activity.targets;
            if( combat.cancel_pressed || devices.size() != 1 || !devices.front() ||
                !devices.front().held_by( body ) || !devices.front()->is_owned_by( body, true ) ||
                devices.front()->is_broken() || !devices.front()->type->get_use( "ROBOTCONTROL" ) ||
                !can_read_robot_controller( body, *devices.front() ) ||
                !valid_robot_control( body.activity, body, creatures ) ) {
                body.cancel_activity();
                remote.work_credit = 0;
            } else {
                // The same activation is paid once when the host accepts the selection.
                advance_actor_job( body, work_elapsed, remote.work_credit, true, false, false );
            }
            continue;
        }
        if( body.activity.id() == robot_service ) {
            remote.work_time = {};
            if( combat.cancel_pressed || body.in_vehicle || body.is_underwater() ||
                !robot_work_target( body.activity, body, area, creatures ) ) {
                body.cancel_activity();
                remote.work_credit = 0;
            } else {
                advance_actor_job( body, work_elapsed, remote.work_credit, false, false, false );
                if( body.activity.id() != robot_service ) {
                    // Remove the retired body's motion before processing another player.
                    sync_monsters();
                }
            }
            continue;
        }
        if( body.activity.id() == shear_activity || body.activity.id() == play_pet_activity ||
            body.activity.id().str() == "ACT_MILK" || body.activity.id().str() == "ACT_STASH" ) {
            remote.work_time = {};
            if( body.is_mounted() || body.in_vehicle || body.is_underwater() ||
                !valid_animal_work( body.activity, body, area, creatures ) ) {
                body.cancel_activity();
                remote.work_credit = 0;
            } else if( is_instant_activity( body.activity ) ) {
                const int moves = body.get_moves();
                body.set_moves( 0 );
                body.activity.moves_left = 0;
                body.activity.do_turn( body, true );
                body.set_moves( moves );
                remote.work_credit = 0;
            } else {
                advance_actor_job( body, work_elapsed, remote.work_credit, timed_site_work( body.activity ),
                                   false, false );
            }
            continue;
        }
        if( leisure_activity( body.activity.id() ) ) {
            remote.work_time = {};
            const auto &targets = body.activity.targets;
            const auto valid_device = [&] {
                if( body.activity.get_str_value( 1 ) == "realtime_arcade" ) {
                    return body.activity.placement == body.pos_abs() && !body.in_vehicle &&
                           veh_utils::valid_arcade( body.activity, body, area );
                }
                return targets.size() == 1 && targets.front() && targets.front().held_by( body ) &&
                       realtime_transfer_reachable( targets.front(), body ) && !targets.front()->is_broken() &&
                       ( body.activity.id().str() != "ACT_GAME" ||
                         ( body.activity.placement == body.pos_abs() && !body.is_underwater() && !body.is_mounted() &&
                           targets.front()->type->get_use( "PORTABLE_GAME" ) && targets.front()->is_owned_by( body, true ) ) );
            };
            if( combat.cancel_pressed || !valid_device() || body.activity.moves_left <= 0 ||
                body.activity.moves_left > body.activity.moves_total ) {
                body.cancel_activity();
                remote.work_credit = 0;
            } else {
                body.set_activity_level( body.activity.exertion_level() );
                advance_actor_job( body, work_elapsed, remote.work_credit, true, false, false );
            }
            continue;
        }
        if( body.activity.id() == reel_activity || body.activity.id().str() == "ACT_LONGSALVAGE" ) {
            remote.work_time = {};
            auto &job = body.activity;
            const auto *reel = dynamic_cast<const reel_cable_activity_actor *>( job.get_actor() );
            const bool valid = job.id() == reel_activity ?
                               reel && reel->valid_realtime_cable( body ) :
                               longsalvage_activity_actor::valid_realtime( job, body ) &&
                               !job.targets.back()->is_favorite && job.targets.back()->is_owned_by( body, true ) &&
                               !job.targets.back()->has_var( "activity_var" ) &&
                               !body.in_vehicle && !body.is_mounted() && !body.is_underwater();
            if( combat.cancel_pressed || !valid || job.targets.empty() ||
                !realtime_transfer_reachable( job.targets.front(), body ) || job.targets.front()->is_broken() ) {
                body.cancel_activity();
                remote.work_credit = 0;
            } else {
                body.set_activity_level( job.exertion_level() );
                advance_actor_job( body, work_elapsed, remote.work_credit, false, false, false );
            }
            continue;
        }
        if( body.activity.id().str() == "ACT_MEND_ITEM" ) {
            remote.work_time = {};
            if( combat.cancel_pressed || !valid_mending( body, body.activity ) ||
                !body.activity.targets.front().held_by( body ) ||
                !body.activity.targets.front()->is_owned_by( body, true ) ) {
                body.cancel_activity();
                remote.work_credit = 0;
            } else {
                body.set_activity_level( body.activity.exertion_level() );
                advance_actor_job( body, work_elapsed, remote.work_credit, false, false, false );
            }
            continue;
        }
        // A form change is a personal timed action, not an NPC service.
        if( body.activity.id() == scripted_work && body.activity.name == "realtime_shapeshift" ) {
            remote.work_time = {};
            body.set_activity_level( body.activity.exertion_level() );
            advance_actor_job( body, work_elapsed, remote.work_credit, true, false, false );
            continue;
        }
        if( npc_service_activity( body.activity.id() ) || body.activity.id() == measure_activity ||
            body.activity.id() == scripted_work ) {
            remote.work_time = {};
            const int id = body.activity.index;
            const npc *person = id > 0 ? owner.find_npc( character_id( id ) ) : nullptr;
            const bool directions = body.activity.id() == scripted_work &&
                                    body.activity.get_str_value( 1 ) == "warehouse_directions";
            const auto receipt = directions ? npc_orders::warehouse_receipt( id ) : std::string();
            if( ( combat.cancel_pressed && can_cancel_activity_by_input( body.activity ) ) ||
                !person || body.activity.str_values.empty() || !can_interact_with_npc( body, *person, area ) ||
                ( directions && ( !person->get_faction() || body.activity.moves_total != to_moves<int>( 10_minutes ) ||
                                  body.get_value( receipt ).str() != "reported" ) ) ||
                ( body.activity.id() == scripted_work && !directions &&
                  ( body.activity.get_str_value( 1 ) != "sonia_performance" ||
                    body.activity.moves_total != to_moves<int>( 4_minutes ) ||
                    !person->has_amount( itype_id( "acoustic_guitar" ), 1 ) ) ) ) {
                body.cancel_activity();
                remote.work_credit = 0;
            } else {
                body.set_activity_level( body.activity.exertion_level() );
                advance_actor_job( body, work_elapsed, remote.work_credit, true, false, false );
            }
            continue;
        }
        if( body.activity.id() == saline_activity ) {
            remote.work_time = {};
            if( combat.cancel_pressed || !input || !input->connected || body.is_underwater() ||
                body.activity.placement != body.pos_abs() ) {
                body.cancel_activity();
                remote.work_credit = 0;
            } else {
                body.set_activity_level( body.activity.exertion_level() );
                advance_work_turns( body, work_elapsed, remote.work_credit );
            }
            continue;
        }
        if( body.activity.id() == crank_activity ) {
            remote.work_time = {};
            if( combat.cancel_pressed || !input || !input->connected ) {
                body.cancel_activity();
                remote.work_credit = 0;
            } else {
                body.set_activity_level( body.activity.exertion_level() );
                advance_work_turns( body, work_elapsed, remote.work_credit );
            }
            continue;
        }
        if( body.activity.id() == shave_activity || body.activity.id() == haircut_activity ||
            body.activity.id() == meditate_activity ) {
            remote.work_time = {};
            const auto &job = body.activity;
            const bool valid = job.id() == meditate_activity ?
                               dynamic_cast<const meditate_activity_actor *>( job.get_actor() ) &&
                               job.placement == body.pos_abs() && job.targets.size() == 1 &&
                               realtime_transfer_reachable( job.targets.front(), body ) &&
                               job.targets.front().held_by( body ) && !job.targets.front()->is_broken() &&
                               job.targets.front()->type->get_use( "MEDITATE" ) &&
                               body.has_trait( trait_id( "SPIRITUAL" ) ) : valid_grooming( body, job );
            if( !valid ) {
                body.cancel_activity();
                remote.work_credit = 0;
            } else {
                advance_actor_job( body, work_elapsed, remote.work_credit, false, false, false );
            }
            continue;
        }
        if( is_butchery_activity( body.activity.id() ) || body.activity.id() == pulp_activity ) {
            remote.work_time = {};
            const auto &work = body.activity;
            const bool pulp = work.id() == pulp_activity;
            const auto valid = [&]() {
                if( !pulp && work.get_str_value( 0 ) == butcher_zone_activity.str() ) {
                    return valid_butchery_target( body, area );
                }
                if( work.get_str_value( 0 ) != "realtime_peer_corpse" || work.targets.size() != 1 ||
                    body.is_mounted() || body.in_vehicle || body.is_underwater() ) {
                    return false;
                }
                const auto &loc = work.targets.front();
                if( !original_corpse( work ) || !realtime_transfer_reachable( loc, body ) ||
                    loc->has_var( "activity_var" ) ) {
                    return false;
                }
                if( corpse_in_use( *loc, &body ) ) {
                    return false;
                }
                if( pulp ) {
                    return dynamic_cast<const pulp_activity_actor *>( work.get_actor() ) != nullptr;
                }
                const auto *job = dynamic_cast<const butchery_activity_actor *>( work.get_actor() );
                const auto *target = job ? job->current_corpse() : nullptr;
                return target && *target && &**target == &*loc;
            };
            if( !valid() ) {
                if( work.get_str_value( 0 ) == "realtime_peer_corpse" ) {
                    interrupt_corpse_job( body );
                } else {
                    body.cancel_activity();
                }
                remote.work_credit = 0;
            } else if( pulp ) {
                advance_pulp_job( body, work_elapsed, remote.work_credit );
            } else {
                advance_actor_job( body, work_elapsed, remote.work_credit, false, false, false );
            }
            continue;
        }
        if( body.activity.id().str() == "ACT_BIKERACK_RACKING" ||
            body.activity.id().str() == "ACT_BIKERACK_UNRACKING" ) {
            remote.work_time = {};
            if( combat.cancel_pressed || !fp3d_multiplayer::check_peer_vehicle_job( body, area, body.activity, true ) ) {
                body.cancel_activity();
                remote.work_credit = 0;
            } else {
                advance_actor_job( body, work_elapsed, remote.work_credit, true, false, false );
            }
            continue;
        }
        const bool folding = body.activity.id().str() == "ACT_VEHICLE_FOLD";
        if( folding || body.activity.id().str() == "ACT_VEHICLE_UNFOLD" ) {
            remote.work_time = {};
            const auto &work = body.activity;
            const auto allowed = [&]() {
                if( folding ) {
                    if( !dynamic_cast<const vehicle_folding_activity_actor *>( work.get_actor() ) ||
                        !validate_fold_work( body, area, work ) ) {
                        return false;
                    }
                    const auto &car = area.veh_at( work.placement )->vehicle();
                    return !car.is_locked && car.is_owned_by( body, true );
                }
                return dynamic_cast<const vehicle_unfolding_activity_actor *>( work.get_actor() ) &&
                       work.get_str_value( 0 ) == "realtime_unfold" && work.targets.size() == 1 &&
                       work.targets.front() && work.targets.front()->is_owned_by( body, true );
            };
            if( !allowed() ) {
                body.cancel_activity();
                remote.work_credit = 0;
            } else {
                advance_actor_job( body, work_elapsed, remote.work_credit, false, false, false );
            }
            continue;
        }
        if( body.activity.id().str() == "ACT_HOTWIRE_CAR" ) {
            remote.work_time = {};
            vehicle *car = passenger_vehicle( area, body );
            if( combat.cancel_pressed || !car || car->get_driver( area ) ||
                !car->is_owned_by( body, true ) ||
                !dynamic_cast<const hotwire_car_activity_actor *>( body.activity.get_actor() ) ) {
                body.cancel_activity();
                remote.work_credit = 0;
            } else {
                advance_actor_job( body, work_elapsed, remote.work_credit, false, false, false );
            }
            continue;
        }
        if( body.activity.id() == vehicle_work_activity ) {
            remote.work_time = {};
            const auto budget = remote.work_credit + std::max( 1, body.get_speed() ) * work_elapsed.count();
            const bool finishing = budget / activity_units_per_move >= body.activity.moves_left;
            if( finishing ) {
                body.invalidate_crafting_inventory();
            }
            if( !fp3d_multiplayer::check_peer_vehicle_job( body, area, body.activity, finishing ) ) {
                body.cancel_activity();
                remote.work_credit = 0;
            } else {
                advance_actor_job( body, work_elapsed, remote.work_credit, false, false, false );
            }
            continue;
        }
        if( is_realtime_workout( body.activity ) ) {
            remote.work_time = {};
            advance_actor_job( body, room_clock ? work_elapsed : elapsed, remote.work_credit, true, false, false );
            continue;
        }
        if( realtime_tool_work( body.activity ) ) {
            remote.work_time = {};
            const auto id = body.activity.id();
            const auto &name = id.str();
            const bool fishing = name == "ACT_FISH";
            const bool own_log = name == "ACT_CHOP_PLANKS" && body.activity.placement == body.pos_abs();
            const auto order = body.activity.get_str_value( 4 );
            const bool zoned = order == mine_zone_activity.str() || order == trees_zone_activity.str() ||
                               order == planks_zone_activity.str();
            const auto selected = zoned && !body.activity.targets.empty() ?
                                  body.activity.targets.front() : item_location();
            const bool picking = name == "ACT_LOCKPICK" && body.activity.str_values.size() == 4 &&
                                 ( ( body.activity.targets.size() == 1 && body.activity.targets.front() &&
                                     body.activity.targets.front()->is_owned_by( body, true ) ) ||
                                   ( body.activity.targets.empty() &&
                                     body.activity.get_str_value( 3 ).compare( 0, 7, "bionic:" ) == 0 ) );
            const bool allowed = fishing || picking || name == "ACT_START_FIRE" || name == "ACT_PRYING" ||
                                 name == "ACT_CHOP_TREE" || name == "ACT_CHOP_PLANKS" ||
                                 name == "ACT_CHOP_LOGS" || name == "ACT_PICKAXE" ||
                                 name == "ACT_JACKHAMMER" || name == "ACT_HACKSAW" ||
                                 name == "ACT_BOLTCUTTING" || name == "ACT_OXYTORCH";
            if( !allowed || !validate_site_work( body, area, body.activity ) ||
                body.in_vehicle || body.is_underwater() || body.is_mounted() ||
                ( name == "ACT_OXYTORCH" && !body.has_quality( quality_id( "GLARE" ), 1 ) ) ||
                ( name == "ACT_CHOP_PLANKS" && ( body.activity.targets.size() != 2 ||
                  !body.activity.targets.back()->is_owned_by( body, true ) ) ) ||
                ( !fishing && !own_log && ( get_creature_tracker().creature_at( body.activity.placement ) ||
                                guest_at( body.activity.placement ) ) ) ||
                !can_reach_door( body, area, body.activity.placement ) ||
                !advance_tool_job( body, area, work_elapsed, remote.work_credit ) ) {
                const bool discard = body.activity.can_resume();
                body.cancel_activity();
                if( discard && !body.backlog.empty() && body.backlog.front().id() == id ) {
                    body.backlog.pop_front();
                }
                remote.work_credit = 0;
            } else if( zoned && body.activity.id().str() == order ) {
                body.activity.targets = { selected };
            }
            continue;
        }
        if( is_realtime_site_work( body.activity ) ) {
            remote.work_time = {};
            const auto &id = body.activity.id().str();
            if( ( id != "ACT_FORAGE" && id != "ACT_HARVEST" && id != "ACT_CLEAR_RUBBLE" &&
                  id != "ACT_CRACKING" &&
                  id != "ACT_OPEN_GATE" && id != "ACT_PLANT_SEED" && id != "ACT_CHURN" ) ||
                !validate_site_work( body, area, body.activity ) ||
                ( id == "ACT_PLANT_SEED" &&
                  !warm_enough_to_plant( area.get_bub( body.activity.placement ) ) ) ||
                ( ( id == "ACT_PLANT_SEED" || id == "ACT_CHURN" ) &&
                  ( body.is_mounted() || body.in_vehicle || body.is_underwater() ||
                    get_creature_tracker().creature_at( body.activity.placement ) || guest_at( body.activity.placement ) ) ) ||
                !can_reach_door( body, area, body.activity.placement ) ) {
                body.cancel_activity();
                remote.work_credit = 0;
            } else {
                advance_actor_job( body, work_elapsed, remote.work_credit, timed_site_work( body.activity ),
                                   false, false );
            }
            continue;
        }
        if( body.activity.id() == liquid_activity ) {
            remote.work_time = {};
            advance_liquid_job( body, work_elapsed, remote.work_credit, true );
            continue;
        }
        if( body.activity.id().str() == "ACT_TENT_PLACE" ||
            body.activity.id().str() == "ACT_TENT_DECONSTRUCT" ) {
            remote.work_time = {};
            if( combat.cancel_pressed || body.is_underwater() ||
                !valid_tent_site( body.activity, body, area, creatures ) ||
                ( body.activity.id().str() == "ACT_TENT_DECONSTRUCT" &&
                  !can_reach_door( body, area, body.activity.placement ) ) ) {
                body.cancel_activity();
                remote.work_credit = 0;
            } else {
                body.set_activity_level( body.activity.exertion_level() );
                advance_actor_job( body, work_elapsed, remote.work_credit, true, false, false );
            }
            continue;
        }
        if( body.activity.id().str() == "ACT_BASH" ) {
            remote.work_time = {};
            if( combat.cancel_pressed || &area != &get_map() || body.is_underwater() || body.is_hauling() ) {
                body.cancel_activity();
                remote.work_credit = 0;
            } else {
                pay_object_bash( body, area, creatures, room_clock ? work_elapsed : elapsed, remote.work_credit );
            }
            continue;
        }
        if( body.activity.id() == spell_study_activity ) {
            remote.work_time = {};
            const auto &targets = body.activity.targets;
            if( combat.cancel_pressed || body.is_underwater() || !valid_spell_study( body, body.activity ) ||
                !targets.back().held_by( body ) || !targets.back()->is_owned_by( body, true ) ||
                !targets.front()->is_owned_by( body, true ) ) {
                body.cancel_activity();
                remote.work_credit = 0;
            } else {
                advance_work_turns( body, work_elapsed, remote.work_credit );
            }
            continue;
        }
        if( body.activity.id() == toolmod_activity ) {
            remote.work_time = {};
            pay_toolmod_work( body, work_elapsed, remote.work_credit, true, combat.cancel_pressed );
            continue;
        }
        if( body.activity.id().str() == "ACT_ATM" ) {
            remote.work_time = {};
            if( combat.cancel_pressed || body.in_vehicle || body.is_underwater() ||
                !is_atm_job( body.activity ) || !can_reach_door( body, area, body.activity.placement ) ) {
                body.cancel_activity();
                remote.work_credit = 0;
            } else {
                pay_atm_work( body, area, work_elapsed, remote.work_credit );
            }
            continue;
        }
        if( body.activity.id().str() == "ACT_OUTFIT_SWAP" ) {
            remote.work_time = {};
            if( combat.cancel_pressed || body.activity.get_str_value( 0 ) != "realtime_outfit" ||
                !dynamic_cast<const outfit_swap_actor *>( body.activity.get_actor() ) ) {
                body.cancel_activity();
                remote.work_credit = 0;
            } else {
                body.set_activity_level( body.activity.exertion_level() );
                advance_actor_job( body, work_elapsed, remote.work_credit, false, false, false );
            }
            continue;
        }
        const bool files = file_work( body.activity );
        const bool transcription = body.activity.id() == binder_activity;
        if( files || transcription || body.activity.id() == scan_activity ) {
            remote.work_time = {};
            const auto &job = body.activity;
            if( job.targets.size() < ( transcription ? 1u : 2u ) || !job.get_actor() ||
                std::any_of( job.targets.begin(), job.targets.end(), [&]( const item_location &loc ) {
                if( job.id() == scan_activity && &loc != &job.targets.front() ) {
                    return !loc || loc->is_broken() || !realtime_transfer_reachable( loc, body ) ||
                           ( !loc.held_by( body ) && ( body.in_vehicle || loc.where() != item_location::type::map ) );
                }
                return !loc || !loc.held_by( body ) || !loc->is_owned_by( body, true );
            } ) ) {
                body.cancel_activity();
                remote.work_credit = 0;
            } else if( files ) {
                advance_work_turns( body, work_elapsed, remote.work_credit );
            } else {
                advance_actor_job( body, work_elapsed, remote.work_credit, false, false, false );
            }
            continue;
        }
        const bool heating_food = body.activity.id().str() == "ACT_HEATING" &&
                                  timed_site_work( body.activity );
        const bool single_food = heating_food && body.activity.get_str_value( 0 ) == "realtime_single_heat";
        const bool washing = body.activity.id() == wash_activity && body.activity.get_actor() &&
                             body.activity.get_value( 0 ) == 1;
        if( heating_food || washing ) {
            remote.work_time = {};
            if( body.is_underwater() || body.activity.targets.empty() ||
                ( washing && body.activity.targets.size() < 2 ) ||
                ( single_food && body.activity.targets.size() != 1 ) ||
                std::any_of( body.activity.targets.begin(), body.activity.targets.end(),
            [&]( const item_location &loc ) {
                return !realtime_transfer_reachable( loc, body ) || ( single_food && !loc.held_by( body ) );
            } ) ) {
                body.cancel_activity();
                remote.work_credit = 0;
            } else {
                advance_actor_job( body, work_elapsed, remote.work_credit, heating_food, false, false );
            }
            continue;
        }
        if( is_realtime_single_repair( body.activity ) ) {
            remote.work_time = {};
            if( !valid_carried_repair( body, body.activity ) ) {
                const bool discard = body.activity.can_resume();
                body.cancel_activity();
                if( discard && !body.backlog.empty() && is_realtime_single_repair( body.backlog.front() ) ) {
                    body.backlog.pop_front();
                }
                remote.work_credit = 0;
            } else {
                // The native attempt checks components at completion. Another player may have
                // taken the last material from a shared pile without changing this inventory.
                body.invalidate_crafting_inventory();
                advance_actor_job( body, work_elapsed, remote.work_credit, false, true, false );
            }
            continue;
        }
        const bool consuming = consume_activity_actor::is_realtime_consumption( body.activity, body );
        if( consuming || body.activity.id() == reload_activity ||
            read_activity_actor::is_realtime( body.activity ) ||
            firstaid_activity_actor::is_realtime( body.activity ) ) {
            remote.work_time = {};
            advance_actor_job( body, work_elapsed, remote.work_credit, consuming, false, false );
            continue;
        }
        if( is_realtime_disassembly( body.activity ) ) {
            const auto *job = dynamic_cast<const disassemble_activity_actor *>( body.activity.get_actor() );
            const auto site = body.activity.get_str_value( 2 );
            if( !job || !job->target ||
                ( site.empty() ? job->target.where() != item_location::type::map :
                  body.activity.get_str_value( 1 ) != "realtime_peer_disassembly" ||
                  disassembly_cargo_site( body, job->target ) != site ) ||
                ( body.activity.get_str_value( 1 ) != "realtime_peer_disassembly" &&
                  body.activity.get_str_value( 1 ) != disassembly_zone_activity.str() ) ||
                // The cargo site above binds a riding passenger to the same vehicle and part.
                ( site.empty() && job->target.pos_abs() != body.activity.placement ) ||
                !job->target->is_craft() || job->target->typeId() != itype_id( "disassembly" ) ||
                job->target->get_var( "activity_var" ) != body.name ||
                job->target->get_making_batch_size() != body.activity.position ||
                !realtime_transfer_reachable( job->target, body ) ) {
                body.cancel_activity();
                remote.work_time = {};
                remote.work_credit = 0;
                continue;
            }
            body.invalidate_crafting_inventory();
            advance_work( body, area, work_elapsed, remote.work_time, remote.work_credit );
            continue;
        }
        if( body.activity.id() == craft_activity || body.activity.id() == build_activity ) {
            advance_work( body, area, work_elapsed, remote.work_time, remote.work_credit );
            continue;
        }
        if( body.activity.id() == furniture_activity ) {
            pay_furniture_work( body, work_elapsed, remote.work_credit );
        } else if( body.activity.id() == start_engines_activity ) {
            advance_ignition( body, area, work_elapsed, remote.work_credit );
        } else if( body.activity.id() != casting_activity ) {
            remote.work_credit = 0;
        }
        remote.work_time = {};
        const bool fresh_input = remote.sequence != input->acknowledged_sequence;
        if( fresh_input ) {
            remote.sequence = input->acknowledged_sequence;
            remote.last_input = core.time().action_time;
        }
        recover_lost_seat( area, body );
        const bool driving = body.in_vehicle && body.controlling_vehicle;
        if( driving && !stepped_while_busy ) {
            if( vehicle *veh = driven_vehicle( area, body ) ) {
                const bool stale = core.time().action_time - remote.last_input > std::chrono::milliseconds( 400 );
                if( stale && body.activity.id() == autodrive_activity ) {
                    body.cancel_activity();
                }
                // Keep the driver's window for the route and the whole chassis. The nose
                // can leave the host map while the vehicle origin is still inside it.
                step_vehicle( body, area, *veh, stale ? movement_intent{} : input->movement, elapsed );
                core.set_position( remote.entity, saved_position( body ) );
            }
        }
        if( !( saved_position( body ) == core.position_of( remote.entity ).value() ) ) {
            core.set_position( remote.entity, saved_position( body ) );
        }
        // Keep a confirmed destination or load through a timeout before the departure save.
        if( core.time().action_time - remote.last_input > std::chrono::milliseconds( 400 ) ) {
            remote.pause_travel();
            remote.action.lower();
            continue;
        }
        if( combat.primary_pressed || combat.primary_held || combat.aim_held ) {
            remote.stop_travel();
        }
        if( combat.aim_held || combat.primary_pressed || combat.primary_held ||
            combat.cycle_fire_mode || combat.auto_melee ) {
            const auto previous_deadline = remote.action.next_attack;
            const auto previous_facing = body.facing;
            update_combat( body, area, remote.entity, remote.action, combat, elapsed + bonus, true );
            actor_pose_changed |= previous_facing != body.facing ||
                                  previous_deadline != remote.action.next_attack;
        }
        const auto &intent = input->movement;
        if( remote.saddle.held( body, intent, elapsed ) ) {
            continue;
        }
        if( driving ) {
            // Steering already consumed the axes. Keep posture and attacks independent.
            const auto &mode = requested_stance( intent.stance );
            if( !body.activity && body.current_movement_mode() != mode && body.can_switch_to( mode ) ) {
                body.set_movement_mode( mode );
            }
            continue;
        }
        const auto previous = saved_position( body );
        double mx = intent.x;
        double my = intent.y;
        double norm = std::hypot( mx, my );
        auto &water = remote.water;
        if( norm == 0 ) {
            water.declined = false;
        }
        if( water.origin != body.pos_abs() || core.time().action_time >= water.until ) {
            water.target.reset();
        }
        if( remote.loot && remote.route.empty() && fresh_input && remote.sequence ) {
            // Revalidate storage and plan a new route before moving again.
            body.activity = std::move( *remote.loot );
            remote.loot.reset();
            continue;
        }
        if( remote.walking_to && remote.route.empty() && remote.trip.empty() &&
            fresh_input && remote.sequence ) {
            // Recheck exploration and the current map after a stall or a new connection.
            // We may already be in the destination OMT but still far from its centre.
            const auto goal = *remote.walking_to;
            remote.walking_to.reset();
            if( goal != body.pos_abs_omt() ) {
                guest_overmap_walk( body, goal );
            } else if( remote.survey.knows( goal ) && !body.is_underwater() ) {
                if( square_dist( body.pos_abs(), midpoint( project_bounds<coords::ms>( goal ) ) ) <= 2 ) {
                    add_msg( m_info, _( "You have reached your destination." ) );
                } else {
                    remote.walking_to = goal;
                    remote.trip.push_back( goal );
                }
            }
        }
        if( remote.route.empty() && !remote.trip.empty() ) {
            next_guest_segment( remote, area );
        }
        while( !remote.route.empty() ) {
            const auto waypoint = remote.route.front();
            if( !area.inbounds( waypoint ) || waypoint.z() != body.posz() ||
                square_dist( body.pos_abs(), waypoint ) > 1 ) {
                remote.stop_travel();
                break;
            }
            mx = waypoint.x() + .5 - previous.x;
            my = waypoint.y() + .5 - previous.y;
            norm = std::hypot( mx, my );
            if( norm <= .02 ) {
                remote.route.pop_front();
                if( remote.walking_to && remote.route.empty() && remote.trip.empty() ) {
                    remote.walking_to.reset();
                    add_msg( m_info, _( "You have reached your destination." ) );
                }
                if( remote.route.empty() && remote.loot ) {
                    body.activity = std::move( *remote.loot );
                    remote.loot.reset();
                } else if( remote.route.empty() && remote.zone ) {
                    player_activity order( remote.zone->walk.job );
                    if( remote.zone->tool.where() == item_location::type::map ) {
                        order.str_values = { "realtime_peer_fetch" };
                        order.placement = remote.zone->walk.site;
                        order.targets = { remote.zone->tool };
                    } else if( order.id() == fertilize_activity ) {
                        order.str_values = { remote.zone->walk.fertilizer };
                    } else if( remote.zone->automatic ) {
                        order.str_values = { "realtime_auto_zone" };
                    } else if( uses_selected_zone_tool( order.id() ) ) {
                        order.targets = { remote.zone->tool };
                    }
                    remote.zone.reset();
                    body.assign_activity( order );
                }
                norm = 0;
                continue;
            }
            const auto next_tile = area.get_bub( waypoint );
            const auto *car = remote.boarding ? remote.boarding->destination.chassis.get() : nullptr;
            const bool edge = remote.route.size() == 1 && !remote.walking_to && !remote.zone &&
                              !remote.loot && !remote.approach && !car && remote.trip.empty() &&
                              ( open_drop( area, next_tile ) || ramp_step( area, waypoint ) ||
                                pit_trap( area, next_tile ) );
            if( ( !edge && unsafe_guest_step( area, body, next_tile, car ) ) ||
                ( waypoint != body.pos_abs() && get_creature_tracker().creature_at( waypoint ) ) ) {
                remote.stop_travel();
                norm = 0;
                break;
            }
            if( area.impassable( next_tile ) && body.get_pathfinding_settings().allow_open_doors &&
                walkable_door( area, next_tile ) && can_reach_door( body, area, waypoint ) ) {
                start_door_interaction( body, area, waypoint );
                if( body.activity.id() == door_activity_id() ) {
                    body.activity.do_turn( body, false );
                }
            }
            if( area.impassable( next_tile ) ) {
                remote.stop_travel();
                norm = 0;
            }
            break;
        }
        if( remote.route.empty() && remote.approach ) {
            const auto trip = std::move( *remote.approach );
            remote.stop_travel();
            if( trip.stairs ) {
                if( body.pos_abs() == trip.target ) {
                    arrivals.emplace_back( endpoint, trip.stairs );
                }
            } else if( trip.pickup_sequence ) {
                remote.pickup_arrival = trip;
            } else if( ( trip.check_vehicle ? square_dist( body.pos_abs(), trip.target ) == 1 &&
                         trip.check_vehicle( body, area, area.get_bub( trip.target ) ) :
                         can_reach_door( body, area, trip.target ) ) &&
                       sees_tile( body, area, area.get_bub( trip.target ) ) ) {
                if( trip.start ) {
                    if( !trip.start( body, area, area.get_bub( trip.target ) ) ) {
                        add_msg( m_info, _( "You can't do that here." ) );
                    }
                } else {
                    start_door_interaction( body, area, trip.target );
                    if( body.activity.id() == door_activity_id() ) {
                        body.activity.do_turn( body, false );
                    }
                }
            }
            continue;
        }
        const auto &desired = requested_stance( intent.stance );
        if( body.current_movement_mode() != desired && body.can_switch_to( desired ) ) {
            body.set_movement_mode( desired );
        }
        if( body.in_vehicle ) {
            // A passenger's input is relative to their view, just as on
            // foot. The shared cabin solver checks seats, crew and walls.
            if( remote.boarding ) {
                const auto goal = next_cabin_waypoint( area, body, remote.boarding->destination,
                                                       remote.cabin_waypoint, previous );
                if( !goal || !area.inbounds( containing_tile( *goal ) ) ||
                    area.dangerous_field_at( area.get_bub( containing_tile( *goal ) ) ) ) {
                    remote.stop_travel();
                    continue;
                }
                mx = goal->x - previous.x;
                my = goal->y - previous.y;
                norm = std::hypot( mx, my );
            } else {
                remote.stop_travel();
            }
            vehicle *car = passenger_vehicle( area, body );
            if( !car || !norm || ( body.activity && body.activity.id() != casting_activity ) || body.is_mounted() || body.has_flag( cannot_move ) ||
                core.time().action_time < remote.move_ready ||
                !guest_step_allowed( body, core.time().action_time, remote.move_ready ) ) {
                continue;
            }
            const int seat = passenger_seat( *car, body );
            const int cost = std::max( 1, body.run_cost( 50 * vpart_position( *car, seat ).get_movecost(), false ) );
            const double distance = std::min( remote.boarding ? std::min( norm, .5 ) : .5,
                                              human_travel_speed( body, cost ) *
                                              std::chrono::duration<double>( elapsed ).count() );
            const double angle = remote.boarding ? 0. :
                                 std::remainder( intent.heading_degrees, 360.0 ) * pi / 180.0;
            const double dx = ( mx * std::cos( angle ) - my * std::sin( angle ) ) / norm;
            const double dy = ( mx * std::sin( angle ) + my * std::cos( angle ) ) / norm;
            if( !remote.boarding && dismount_cycle( area, body, *car, dx, dy ) ) {
                core.set_position( remote.entity, saved_position( body ) );
                actor_pose_changed = true;
                continue;
            }
            if( !remote.boarding && !vehicle_in_motion( *car ) && !cabin_stride( *car, body, dx, dy ) ) {
                // A guest used to run only the cabin solver, which deliberately
                // stops at the last boardable mount even when the edge is open.
                const auto exit = containing_tile( { previous.x + dx, previous.y + dy, previous.z } );
                const auto tile = area.get_bub( exit );
                if( passenger_exit_clear( area, body, *car, tile ) ) {
                    const foot_collision terrain( area, body );
                    const auto step = core.move_actor( remote.entity, distance * dx, distance * dy, terrain );
                    if( !step ) {
                        continue;
                    }
                    const auto to = containing_tile( *step );
                    if( to != body.pos_abs() ) {
                        if( to != exit ) {
                            core.set_position( remote.entity, previous );
                            continue;
                        }
                        area.unboard_passenger( body, body.pos_bub( area ) );
                        body.setpos( area, tile );
                    }
                    save_position( body, *step );
                } else {
                    walk_in_vehicle( area, *car, body, distance * dx, distance * dy );
                }
            } else {
                walk_in_vehicle( area, *car, body, distance * dx, distance * dy );
            }
            const auto current = saved_position( body );
            if( remote.boarding && current == previous ) {
                remote.stop_travel();
            }
            if( !( current == previous ) ) {
                core.set_position( remote.entity, current );
                actor_pose_changed = true;
                if( advance_stride( body, std::hypot( current.x - previous.x, current.y - previous.y ),
                                    cost, false, remote.stride, remote.effort ) ) {
                    body.make_footstep_noise();
                }
            }
            continue;
        }
        const bool furniture = body.activity.id() == furniture_activity;
        if( ( !furniture && ( norm == 0 || ( body.activity && body.activity.id() != casting_activity ) ) ) || body.is_mounted() ||
            body.has_flag( cannot_move ) || core.time().action_time < remote.move_ready ) {
            continue;
        }
        const auto current = area.get_bub( body.pos_abs() );
        const auto cost = std::max( 1, body.run_cost( 50 * area.move_cost( current ), false ) );

        const double angle = remote.route.empty() ?
                             std::remainder( intent.heading_degrees, 360.0 ) * pi / 180.0 : 0.;
        double dx = mx * std::cos( angle ) - my * std::sin( angle );
        double dy = mx * std::sin( angle ) + my * std::cos( angle );
        const bool cart = body.get_grab_type() == object_type::VEHICLE;
        const bool grabbing = cart || furniture || body.get_grab_type() == object_type::FURNITURE;
        if( grabbing && !cart ) {
            if( !furniture_step_for( owner, area, body, previous, dx, dy, core.time().action_time,
                                     remote.move_ready, remote.work_credit, work_elapsed ) ) {
                continue;
            }
            norm = std::hypot( dx, dy );
        } else if( !guest_step_allowed( body, core.time().action_time, remote.move_ready ) ) {
            remote.stop_travel();
            continue;
        }
        if( norm < 1e-7 ) {
            continue;
        }
        const bool swimming = swimming_tile( area, current, body );
        const double speed = swimming ? grip_speed( body ) * human_stride_multiplier *
                             std::max( 1, body.get_speed() ) / std::clamp( body.swim_speed(), 1, 200 ) :
                             human_travel_speed( body, cost );
        const double distance = std::min( { .5, norm, speed *
                                           std::chrono::duration<double>( elapsed + bonus ).count() } );
        dx /= norm;
        dy /= norm;
        const bool manual_swim = remote.route.empty() && !remote.approach && !remote.boarding &&
                                 !grabbing && !body.activity && !body.is_hauling();
        const bool direct_edge = remote.route.size() == 1 && !remote.walking_to && !remote.zone &&
                                 !remote.loot && !remote.approach && !remote.boarding && remote.trip.empty() &&
                                 !grabbing && !body.activity && !body.is_hauling() &&
                                 open_drop( area, area.get_bub( remote.route.front() ) );
        if( manual_swim && !swimming && walk_onto_vehicle( area, body, dx * distance, dy * distance ) ) {
            remote.saddle.boarded( area, body, intent );
            core.set_position( remote.entity, saved_position( body ) );
            actor_pose_changed = true;
            continue;
        }
        const foot_collision terrain( area, body, manual_swim || direct_edge );
        const auto next = core.move_actor( remote.entity, dx * distance, dy * distance, terrain );
        if( !next || *next == previous ) {
            if( grabbing && body.activity.id() == furniture_activity ) {
                body.cancel_activity();
            }
            remote.stop_travel();
            continue;
        }
        const auto tile = containing_tile( *next );
        if( cart && !cart_step( area, body, previous, *next ) ) {
            core.set_position( remote.entity, previous );
            continue;
        }
        if( tile != body.pos_abs() ) {
            if( const int dz = ramp_step( area, tile ) ) {
                world_position landing = *next;
                landing.z += dz;
                const auto target = containing_tile( landing );
                if( grabbing || landing.z < -OVERMAP_DEPTH || landing.z > OVERMAP_HEIGHT ) {
                    core.set_position( remote.entity, previous );
                    remote.stop_travel();
                    continue;
                }
                // Check loaded terrain first. Pushing against a blocked ramp must not
                // repeatedly construct a separate lightmap for the floor above.
                if( here.inbounds( target - point( 1, 1 ) ) && here.inbounds( target + point( 1, 1 ) ) ) {
                    const swap_map primary_context( here );
                    const auto p = here.get_bub( target );
                    if( !guest_floor( here, p ) || here.impassable( p ) || here.veh_at( p ) ||
                        get_creature_tracker().creature_at( target ) ) {
                        core.set_position( remote.entity, previous );
                        remote.stop_travel();
                        continue;
                    }
                }
                auto lease = region_for( here, target );
                map &destination = lease ? *lease : here;
                const swap_map landing_context( destination );
                remote.stop_travel();
                if( !ramp_landing_clear( destination, body, landing ) ||
                    !core.set_position( remote.entity, landing ) ) {
                    core.set_position( remote.entity, previous );
                    continue;
                }
                remote.region = std::move( lease );
                water.target.reset();
                body.setpos( target, false );
                body.set_underwater( false );
                save_position( body, landing );
                if( body.is_hauling() ) {
                    const swap_map origin_context( area );
                    continue_hauling( body, area, current );
                }
                if( advance_stride( body, std::hypot( landing.x - previous.x, landing.y - previous.y ),
                                    cost, false, remote.stride, remote.effort ) ) {
                    body.make_footstep_noise();
                }
                destination.creature_on_trap( body );
                if( body.pos_abs() != target ) {
                    core.set_position( remote.entity, saved_position( body ) );
                }
                actor_pose_changed = true;
                continue;
            }
            // Transfer to the passenger solver on the first open mount, not
            // just at the destination. Never walk through the car as a free actor.
            if( area.inbounds( tile ) && area.veh_at( tile ) ) {
                const auto p = area.get_bub( tile );
                const auto entry = area.veh_at( p ).part_with_feature( VPFLAG_BOARDABLE, true );
                const bool manual = remote.route.empty() && !remote.approach && !remote.boarding;
                if( entry && ( manual || ( remote.boarding &&
                    remote.boarding->destination.chassis.get() == &entry->vehicle() ) ) &&
                    !grabbing && !body.is_hauling() && !body.is_underwater() &&
                    body.get_grab_type() == object_type::NONE && !get_creature_tracker().creature_at( tile ) &&
                    vehicle_stationary_for_work( entry->vehicle() ) && guest_floor( area, p ) &&
                    ensure_part_identity( entry->vehicle(), entry->part_index() ) &&
                    board_realtime_passenger( area, body, entry->vehicle(), p ) ) {
                    // Keep the actual stride at the threshold. The mount
                    // centre may still be half a tile ahead of the rider.
                    remote.saddle.boarded( area, body, intent );
                    if( body.pos_abs() == tile && !cycle_saddle( entry->vehicle(), entry->part_index() ) ) {
                        save_position( body, *next );
                    }
                    remote.route.clear();
                    if( remote.boarding ) {
                        remote.cabin_waypoint = cabin_destination{ remote.boarding->destination.chassis,
                                                entry->part().mount, entry->part().realtime_part_id };
                    }
                    core.set_position( remote.entity, saved_position( body ) );
                    actor_pose_changed = true;
                    continue;
                }
            }
            const bool swim_step = manual_swim && area.inbounds( tile ) &&
                                   swimming_tile( area, area.get_bub( tile ), body );
            const bool drop = ( manual_swim || ( direct_edge && tile == remote.route.front() ) ) &&
                              !swim_step && !body.is_mounted() && open_drop( area, area.get_bub( tile ) );
            if( !area.inbounds( tile ) || get_creature_tracker().creature_at( tile ) ||
                ( !drop && !swim_step && !guest_floor( area, area.get_bub( tile ) ) ) || area.veh_at( tile ) ) {
                remote.stop_travel();
                if( grabbing && body.activity.id() == furniture_activity ) {
                    body.cancel_activity();
                }
                core.set_position( remote.entity, previous );
                continue;
            }
            const auto origin = body.pos_abs();
            const auto landing = area.get_bub( tile );
            if( ( drop || ( swim_step && !swimming ) ) &&
                ( water.target != tile || water.drop != drop || !water.accepted ) ) {
                if( water.target && water.drop != drop ) {
                    water.target.reset();
                }
                core.set_position( remote.entity, previous );
                if( !water.declined && !water.target ) {
                    water.drop = drop;
                    water.origin = origin;
                    water.target = tile;
                    ++water.serial;
                    water.accepted = false;
                    water.until = core.time().action_time + std::chrono::seconds( 30 );
                }
                continue;
            }
            water.target.reset();
            if( drop ) {
                remote.stop_travel();
                const world_position column{ tile.x() + .5, tile.y() + .5, tile.z() };
                if( !descend_guest( body, remote.entity, column, true ) ) {
                    core.set_position( remote.entity, previous );
                    body.add_msg_if_player( m_info, _( "You can't go down here!" ) );
                } else {
                    remote.region = region_for( here, body.pos_abs() );
                    actor_pose_changed = true;
                }
                continue;
            }
            if( swim_step ) {
                const int moves = body.get_moves();
                avatar_action::swim( area, body, landing );
                body.set_moves( moves );
                if( body.pos_abs() == tile && !body.is_dead_state() ) {
                    area.creature_on_trap( body );
                }
                if( body.pos_abs() != tile || body.is_dead_state() ) {
                    core.set_position( remote.entity, saved_position( body ) );
                    continue;
                }
            } else {
                body.setpos( tile, false );
                if( swimming ) {
                    body.set_underwater( false );
                }
            }
            if( !swim_step && pit_trap( area, landing ) ) {
                area.creature_on_trap( body );
                if( body.pos_abs() != tile || body.is_dead_state() ) {
                    core.set_position( remote.entity, saved_position( body ) );
                    remote.stop_travel();
                    continue;
                }
            } else if( !swim_step && area.tr_at( landing ) == trap_str_id( "tr_temple_flood" ) ) {
                area.maybe_trigger_trap( landing, body, true );
            }
            if( body.is_hauling() ) {
                if( body.is_dead_state() || body.activity || body.pos_abs() != tile ||
                    !area.inbounds( origin ) || body.is_underwater() || area.veh_at( landing ) ||
                    !area.can_put_items( landing ) || area.impassable_field_at( landing ) ||
                    area.has_flag( ter_furn_flag::TFLAG_DEEP_WATER, landing ) ) {
                    body.stop_hauling();
                } else {
                    continue_hauling( body, area, area.get_bub( origin ) );
                }
#if defined(TILES) && defined(ENABLE_FP3D)
            } else if( !swim_step && !grabbing && !remote.zone && body.pos_abs() == tile ) {
                fp3d_multiplayer::guest_autopickup( body, area );
#endif
            }
        }
        save_position( body, *next );
        if( advance_stride( body, swimming || swimming_tile( area, body.pos_bub( area ), body ) ?
                            0.0 : std::hypot( next->x - previous.x, next->y - previous.y ),
                            cost, false, remote.stride, remote.effort ) ) {
            body.make_footstep_noise();
        }
        if( !combat.aim_held && std::abs( next->x - previous.x ) > 1e-7 ) {
            body.facing = next->x < previous.x ? FacingDirection::LEFT : FacingDirection::RIGHT;
        }
        actor_pose_changed = true;
    }
    for( const auto &[endpoint, direction] : arrivals ) {
        guest_stairs( endpoint, direction );
    }
}

void native_player_simulation::sync_sleep_state()
{
    core.set_player_asleep( player, actor.get_effect_dur( sleeping ) > 0_turns, !actor.is_dead_state() );
    for( const auto &[endpoint, remote] : guests ) {
        const avatar &body = *remote.body;
        core.set_player_asleep( endpoint, body.get_effect_dur( sleeping ) > 0_turns,
                                remote.active && !body.is_dead_state() );
    }
}

int native_player_simulation::sleep_rate() const
{
    return core.sleep_rate();
}

simulation_clock native_player_simulation::time() const
{
    return core.time();
}

std::uint64_t native_player_simulation::state_version() const
{
    return core.checkpoint().version;
}

save_checkpoint native_player_simulation::prepare_save()
{
    // A menu can commit inventory changes before the next fixed step. Assign
    // IDs before writing either the allocator watermark or any item locations.
    sync_vehicles();
    sync_key_items();
    return checkpoint();
}

save_checkpoint native_player_simulation::checkpoint() const
{
    save_checkpoint saved;
    saved.simulation = core.checkpoint();
    saved.day_minutes = day_minutes;
    saved.last_body_turn = to_turn<int>( last_body_calendar );
    if( actor.activity ) {
        saved.activity = actor.activity.id().str();
        saved.activity_moves_left = actor.activity.moves_left;
    }
    // UI actions may have replaced the job since the last fixed step.
    if( owns_work( actor.activity, work_id ) ) {
        saved.activity_move_credit = activity_move_credit;
        saved.craft_elapsed_ms = static_cast<int>( craft_elapsed.count() );
        if( room_clock && local_pace.assignment == work_id ) {
            const auto age = std::min( local_pace.age, work_pace::minimum );
            auto &pace = saved.activity_pace.emplace();
            pace.assignment = work_id;
            pace.moves_total = actor.activity.moves_total;
            pace.age_ms = static_cast<int>( age.count() );
            if( age < work_pace::minimum ) {
                pace.paid_ms = static_cast<int>( local_pace.paid.count() );
                pace.nominal_ms = local_pace.nominal.count();
            }
        }
    } else {
        saved.activity_move_credit = std::min<std::int64_t>( 0, activity_move_credit );
    }
    saved.next_attack_ms = local_combat.next_attack.count();
    saved.next_escape_ms = next_escape_attempt.count();
    saved.distance_since_footstep = distance_since_footstep;
    saved.stamina_effort = stamina_effort;
    saved.view_heading = core.player_input( player )->view_heading_degrees;
    saved.walking_overmap = walking_overmap;
    if( local_walk_target && !travel_route.empty() && !actor.activity && !actor.is_mounted() &&
        !actor.in_vehicle && !boarding && !zone_destination && !walking_overmap ) {
        const auto &target = *local_walk_target;
        saved.local_walk = std::array<int, 3>{ target.x(), target.y(), target.z() };
    }
    saved.travel_mount_id = walking_overmap ? travel_mount_id : 0;
    if( zone_destination && !actor.activity && !travel_route.empty() ) {
        const auto &site = zone_destination->site;
        saved.zone_walk = zone_walk_checkpoint{ zone_destination->job.str(), site.x(), site.y(),
                                                site.z(), zone_destination->fertilizer, zone_destination->blueprint,
                                                zone_destination->vehicle_id, zone_destination->part_id };
    }
    return saved;
}

world_position native_player_simulation::player_position() const
{
    return core.position_of( actor_id ).value();
}

std::optional<float> native_player_simulation::combat_state::fuse_progress( const avatar &who ) const
{
    const auto held = who.get_wielded_item();
    const bool armed = held && held->active && held->has_var( "modern_fuse_turns" ) &&
                       held->countdown_point != calendar::turn_max;
    if( !armed ) {
        return std::nullopt;
    }
    const auto end = held->countdown_point;
    const int duration = held->get_var( "modern_fuse_turns", 0 );
    if( duration <= 0 || end <= calendar::turn ) {
        return std::nullopt;
    }
    return std::min( 1.f, to_turns<int>( end - calendar::turn ) / static_cast<float>( duration ) );
}

modern_reach::feedback native_player_simulation::reach_feedback( player_id endpoint ) const
{
    if( endpoint == player ) {
        return local_combat.reach;
    }
    const auto it = guests.find( endpoint );
    return it == guests.end() ? modern_reach::feedback{} : it->second.action.reach;
}

static std::optional<float> spell_progress( const player_activity &job )
{
    if( job.id() != casting_activity || job.moves_total <= 0 || job.moves_total >= calendar::INDEFINITELY_LONG ) {
        return std::nullopt;
    }
    return std::clamp( 1.f - job.moves_left / static_cast<float>( job.moves_total ), 0.f, 1.f );
}

std::optional<float> native_player_simulation::guest_attack_progress( player_id endpoint ) const
{
    const auto it = guests.find( endpoint );
    if( it == guests.end() || it->second.body->is_dead_state() ) {
        return std::nullopt;
    }
    if( const auto progress = spell_progress( it->second.body->activity ) ) {
        return progress;
    }
    const auto &state = it->second.action;
    if( const auto fuse = state.fuse_progress( *it->second.body ) ) {
        return fuse;
    }
    return attack_progress( core.time().action_time, state.attack_started, state.next_attack );
}

std::optional<float> native_player_simulation::local_attack_progress() const
{
    if( const auto progress = spell_progress( actor.activity ) ) {
        return progress;
    }
    if( const auto fuse = local_combat.fuse_progress( actor ) ) {
        return fuse;
    }
    return attack_progress( core.time().action_time, local_combat.attack_started,
                            local_combat.next_attack );
}

std::optional<float> native_player_simulation::interaction_progress() const
{
    if( interaction_cost > 0 && activity_move_credit < 0 ) {
        return std::clamp( 1.f + static_cast<float>( activity_move_credit ) / interaction_cost,
                           0.f, 1.f );
    }
    // A short interaction may finish within one simulation tick.
    if( interaction_finished && core.time().action_time < *interaction_finished +
        std::chrono::milliseconds( 150 ) ) {
        return 1.f;
    }
    return std::nullopt;
}

std::optional<float> native_player_simulation::aim_steadiness() const
{
    return steadiness( actor, local_combat );
}

std::optional<float> native_player_simulation::guest_steadiness( player_id endpoint ) const
{
    const auto it = guests.find( endpoint );
    return it == guests.end() ? std::nullopt : steadiness( *it->second.body, it->second.action );
}

std::optional<float> native_player_simulation::steadiness( const avatar &who,
        const combat_state &state )
{
    if( !state.raised_weapon || who.is_dead_state() ) {
        return std::nullopt;
    }
    if( modern_throw::ready( state.raised_weapon ) ) {
        // Throws use the same reticle but have no firearm recoil to settle.
        return 1.f;
    }
    const gun_mode mode = state.raised_weapon->gun_current_mode();
    if( !mode || mode.melee() ) {
        return std::nullopt;
    }
    return fp3d_aim_reticle::progress( who.recoil, who.most_accurate_aiming_method_limit( *mode ),
                                      MAX_RECOIL );
}

void native_player_simulation::stage_local_interaction( std::uint64_t sequence,
        std::function<void( avatar &, map & )> execute, bool charge_native_moves )
{
    interaction_sequence = sequence;
    if( !charge_native_moves ) {
        local_interaction = std::move( execute );
        return;
    }
    local_interaction = [this, execute = std::move( execute )]( avatar & who, map & region ) {
        const int before = who.get_moves();
        execute( who, region );
        settle_interaction_moves( before );
    };
}

void native_player_simulation::settle_interaction_moves( int moves_before, bool scale_work )
{
    const auto spent = std::max<std::int64_t>( 0, static_cast<std::int64_t>( moves_before ) -
                       actor.get_moves() );
    actor.set_moves( moves_before );
    bind_work( actor.activity, work_id, activity_move_credit, craft_elapsed );
    // Direct interactions have no activity to advance. Store their real-time
    // debt in reference moves so a later speed change cannot shorten it.
    if( room_clock && spent > 0 ) {
        const int speed = std::max( 1, actor.get_speed() );
        const auto delay = scale_work ? interaction_delay( spent, speed ) :
                           work_clock::remaining( core.time().action_time, std::chrono::milliseconds(
                                   ( spent * activity_units_per_move + speed - 1 ) / speed ) );
        activity_move_credit -= delay.count() * moves_per_turn;
    } else {
        activity_move_credit -= spent * activity_units_per_move;
    }
    if( spent > 0 && activity_move_credit < 0 ) {
        interaction_cost = -activity_move_credit;
        interaction_finished.reset();
    }
    // Mounts can share the rider's projected tile but start at another offset.
    if( !( player_position() == saved_position( actor ) ) ) {
        cancel_local_travel();
        water_entry.reset();
        water_request.reset();
        declined_water = false;
        walk_direction = {};
        const auto landing = saved_position( actor );
        core.set_position( actor_id, landing );
        if( actor.is_mounted() && actor.mounted_creature->pos_abs() == actor.pos_abs() ) {
            save_position( *actor.mounted_creature, landing );
            const auto entry = monster_entries.find( actor.mounted_creature.get() );
            if( entry != monster_entries.end() ) {
                core.set_position( entry->second->second.id, landing );
            }
        }
        here.invalidate_visibility_cache();
    }
}

std::optional<item_location> native_player_simulation::take_link_request( bool interrupted )
{
    if( actor.activity.id().str() != "ACT_INVOKE_ITEM" ) {
        return std::nullopt;
    }
    const auto *invoke = dynamic_cast<const invoke_item_activity_actor *>( actor.activity.get_actor() );
    auto source = invoke ? invoke->link_target() : std::nullopt;
    if( !source ) {
        return std::nullopt;
    }
    if( interrupted || actor.is_dead_state() || actor.in_sleep_state() ||
        !*source || !source->held_by( actor ) || !( *source )->type->can_use( "link_up" ) ||
        ( *source )->link_has_state( link_state::needs_reeling ) ) {
        actor.cancel_activity();
        return std::nullopt;
    }
    if( activity_move_credit < 0 ) {
        return std::nullopt;
    }
    actor.cancel_activity();
    return source;
}

bool native_player_simulation::pull_ready() const
{
    return actor.activity.id() == pull_activity && actor.activity.moves_left == 0 && valid_pull( actor );
}

static int pull_range( const avatar &who )
{
    static const itype_id implement( "mut_longpull" );
    return who.throw_range( item( implement ) );
}

std::vector<native_player_simulation::pull_option> native_player_simulation::pull_targets() const
{
    return pull_targets( actor, here );
}

std::vector<native_player_simulation::pull_option> native_player_simulation::pull_targets(
    const avatar &who, map &area ) const
{
    std::vector<pull_option> options;
    if( !valid_pull( who ) || who.activity.moves_left != 0 ) {
        return options;
    }
    const auto origin = saved_position( who );
    const int range = pull_range( who );
    for( const Creature &target : owner.all_creatures() ) {
        if( can_pull( who, area, target, range ) ) {
            const auto position = saved_position( target );
            options.push_back( { entity_id{ target.realtime_entity_id() }, target.disp_name(),
                                 position.x - origin.x, position.y - origin.y } );
        }
    }
    return options;
}

bool native_player_simulation::can_pull( const avatar &who, map &area,
        const Creature &target, int range ) const
{
    if( &target == &who || target.is_avatar() || target.is_dead_state() || target.is_hallucination() ||
        target.posz() != who.posz() || !target.realtime_entity_id() || target.has_effect( ridden ) ||
        square_dist( who.pos_abs(), target.pos_abs() ) > range || !area.inbounds( target.pos_abs() ) ) {
        return false;
    }
    if( const Character *person = target.as_character();
        person && ( person->in_vehicle || person->is_mounted() ) ) {
        return false;
    }
    // Do not redirect a selection to a replacement occupant, even on the same tile.
    const entity_id id{ target.realtime_entity_id() };
    const auto position = core.position_of( id );
    if( !position || !( *position == saved_position( target ) ) ||
        !within_creature_reach( who, target, area, range ) ||
        !who.sees( area, target ) ) {
        return false;
    }
    // A nearer body can intercept the pull, but never silently transfer a
    // selected action to it. Query the projected cells, including co-occupants.
    const auto from = saved_position( who );
    const auto start = who.pos_abs();
    const auto end = target.pos_abs();
    std::vector<Creature *> occupants;
    for( int x = std::min( start.x(), end.x() ) - 1; x <= std::max( start.x(), end.x() ) + 1; ++x ) {
        for( int y = std::min( start.y(), end.y() ) - 1; y <= std::max( start.y(), end.y() ) + 1; ++y ) {
            creatures.projected_occupants( tripoint_abs_ms( x, y, start.z() ), occupants );
            for( const Creature *other : occupants ) {
                if( other != &who && other != &target && other != who.mounted_creature.get() &&
                    actor_intercepts_segment( from, *position, saved_position( *other ) ) ) {
                    return false;
                }
            }
        }
    }
    return true;
}

bool native_player_simulation::finish_pull( entity_id selected )
{
    return finish_pull( actor, here, selected );
}

bool native_player_simulation::finish_pull( avatar &who, map &area, entity_id selected )
{
    if( !valid_pull( who ) || who.activity.moves_left != 0 ) {
        return false;
    }
    Creature *target = nullptr;
    if( selected.value ) {
        for( Creature &candidate : owner.all_creatures() ) {
            if( candidate.realtime_entity_id() == selected.value &&
                can_pull( who, area, candidate, pull_range( who ) ) ) {
                target = &candidate;
                break;
            }
        }
    }
    if( !target ) {
        who.cancel_activity();
        return false;
    }
    // Claim this attempt once. The picker may have advanced the world for many ticks.
    const std::string name = who.activity.name;
    who.activity.set_to_null();
    resolve_creature_pull( who, *target, name, [&] {
        const auto start = saved_position( *target );
        const auto origin = saved_position( who );
        const double dx = origin.x - start.x;
        const double dy = origin.y - start.y;
        const double distance = std::hypot( dx, dy );
        if( distance <= 1.0 ) {
            return;
        }
        // Sweep the target's hull, including other occupants. Long pulls can exceed
        // the maximum displacement of one collision query. Stop at the first contact.
        const native_collision_map terrain( area );
        world_position result = start;
        double remaining = distance - 1.0;
        while( remaining > 1e-7 ) {
            const double step = std::min( 4.0, remaining );
            const auto next = core.move_actor( selected, dx * step / distance, dy * step / distance,
                                               terrain );
            if( !next ) {
                break;
            }
            const double moved = std::hypot( next->x - result.x, next->y - result.y );
            result = *next;
            if( moved + 1e-7 < step ) {
                break;
            }
            remaining -= step;
        }
        if( result == start ) {
            return;
        }
        const auto tile = containing_tile( result );
        if( tile != target->pos_abs() ) {
            target->move_to( tile );
        }
        save_position( *target, result );
        if( const monster *mon = target->as_monster() ) {
            sync_monster_position( *mon );
        } else if( const npc *person = target->as_npc() ) {
            auto it = npc_timings.find( person->getID().get_value() );
            if( it != npc_timings.end() ) {
                it->second.destination.reset();
                core.set_position( selected, saved_position( *target ) );
            }
        }
        actor_pose_changed = true;
    } );
    get_event_bus().send<event_type::character_finished_activity>( who.getID(), pull_activity, false );
    return true;
}

bool native_player_simulation::activity_menu_ready( bool interrupted )
{
    if( !is_live_picker( actor.activity.id() ) && !spell_cast_ready( actor.activity ) && !pull_ready() ) {
        return false;
    }
    if( interrupted || actor.is_dead_state() || actor.in_sleep_state() ) {
        if( spell_cast_ready( actor.activity ) || actor.activity.id() == pull_activity ) {
            actor.cancel_activity();
        } else {
            actor.activity.set_to_null();
        }
        return false;
    }
    return activity_move_credit >= 0;
}

bool native_player_simulation::can_start_interaction() const
{
    return !actor.activity && !actor.is_dead_state() && !actor.in_sleep_state() &&
           activity_move_credit >= 0;
}

bool can_cancel_activity_by_input( const player_activity &activity )
{
    if( activity.id() == operation_activity ) {
        return false;
    }
    if( activity.id() == glide_activity ) {
        return activity.is_interruptible_with_kb();
    }
    // These dialogues apply their effects up front. Respect the original
    // keyboard lock without suppressing Esc access to the system menu.
    return ( activity.id() != scripted_work && activity.id() != scripted_surgery ) ||
           activity.is_interruptible_with_kb();
}

static work_timing timing_for( const player_activity &job )
{
    // These combat preparations used the original fixed pace and minimum.
    const auto *reload = job.id() == reload_activity ?
                         dynamic_cast<const reload_activity_actor *>( job.get_actor() ) : nullptr;
    if( ( reload && reload->is_ammunition_reload() ) || job.id() == casting_activity ||
        job.id() == pull_activity ) {
        return work_timing::combat();
    }
    return {};
}

static std::optional<std::chrono::milliseconds> estimate_job_time(
    const local_simulation &core, game &owner, map &here, avatar &actor,
    std::chrono::milliseconds craft_elapsed, std::int64_t activity_move_credit, std::uint64_t bound_id,
    const work_pace *pace, int participants, bool raw = false )
{
    const player_activity &activity = actor.activity;
    if( !owns_work( activity, bound_id ) ) {
        craft_elapsed = {};
        activity_move_credit = std::min<std::int64_t>( 0, activity_move_credit );
    }
    if( !activity || actor.is_dead_state() ) {
        return std::nullopt;
    }
    if( activity.id() == operation_activity || activity.id() == scripted_surgery ) {
        using namespace std::chrono_literals;
        // These activities consume only complete calendar seconds. Include
        // the partial second accumulated since the previous calendar tick.
        const auto left = std::chrono::seconds( ( std::max( 0, activity.moves_left ) +
                          std::int64_t( moves_per_turn - 1 ) ) / moves_per_turn );
        const auto wall = core.real_time_for_calendar( left - core.time().calendar_elapsed % 1s );
        const auto step = fixed_step_scheduler::step_duration;
        const auto rate = step * core.sleep_rate();
        return step * std::max<std::int64_t>( 1, ( wall.count() + rate.count() - 1 ) / rate.count() );
    }
    if( actor.in_sleep_state() ) {
        return std::nullopt;
    }
    const auto remaining_time = [&]( std::chrono::milliseconds duration ) {
        if( raw ) {
            return duration;
        }
        auto wall_time = std::chrono::milliseconds::zero();
        if( duration.count() > 0 ) {
            if( pace && !calendar_phase( activity ) ) {
                wall_time = pace->remaining( activity.realtime_work_id, duration, participants,
                                             timing_for( activity ) );
                if( wall_time.count() == 0 ) {
                    return wall_time;
                }
            } else if( is_realtime_workout( activity ) || activity.id() == casting_activity ||
                activity.id() == pull_activity ||
                activity.id().str() == "ACT_BASH" ) {
                wall_time = duration;
            } else if( calendar_activity( activity.id() ) ) {
                wall_time = core.real_time_for_calendar( duration );
            } else {
                wall_time = work_clock::remaining( core.time().action_time, duration );
            }
        }
        const auto step = fixed_step_scheduler::step_duration;
        const auto steps = std::max<std::int64_t>( 1, ( wall_time.count() + step.count() - 1 ) / step.count() );
        return steps * step;
    };
    const activity_id id = activity.id();
    if( activity.realtime_lesson() ) {
        const auto duration = lesson_remaining_ms( owner, here, actor );
        if( !duration ) {
            return std::nullopt;
        }
        return remaining_time( std::chrono::milliseconds( *duration ) );
    }
    if( id == casting_activity || id == pull_activity ) {
        const auto rate = targeted_action_rate( actor, activity );
        const auto left = static_cast<std::int64_t>( activity.moves_left ) * activity_units_per_move -
                          activity_move_credit;
        return remaining_time( std::chrono::milliseconds( ( left + rate - 1 ) / rate ) );
    }
    if( id == communion_activity ) {
        if( activity.values.size() != 2 || activity.values.front() <= 0 ||
            activity.values.front() > to_turns<int>( 180_minutes ) ) {
            return std::nullopt;
        }
        return remaining_time( std::chrono::milliseconds( activity.values.front() * 1000 -
                               activity_move_credit / moves_per_turn ) );
    }
    if( is_butchery_activity( id ) && activity.moves_total == 0 ) {
        // The next corpse has not been evaluated yet. Its initial budget is a sentinel.
        return std::nullopt;
    }
    if( is_loot_job( id ) && ( activity.get_str_value( 1 ) != "live_loot" ||
                               activity.moves_total <= 0 ) ) {
        // A scan has no handling cost until it binds an item and a destination.
        return std::nullopt;
    }
    if( ( id.str() == "ACT_BASH" || is_atm_job( activity ) || is_loot_job( id ) ||
          ( id == move_items_activity && activity.get_str_value( 0 ) == "realtime_haul" ) ) &&
        activity.moves_left > 0 ) {
        // Handling and swing costs already include their applicable exertion modifiers.
        const auto left = static_cast<std::int64_t>( activity.moves_left ) * activity_units_per_move -
                          activity_move_credit;
        return remaining_time( std::chrono::milliseconds( left / std::max( 1, actor.get_speed() ) ) );
    }
    if( id == fertilize_activity && activity.get_str_value( 1 ) == "realtime_fertilize" ) {
        const auto left = static_cast<std::int64_t>( activity.moves_left ) * activity_units_per_move -
                          activity_move_credit;
        return remaining_time( std::chrono::milliseconds( left / moves_per_turn ) );
    }
    // Preserve sub-second precision until after the instant-action test.
    // Longer recipes are settled in complete native turns.
    const auto production_time = [&]( double seconds ) {
        using namespace std::chrono;
        const auto cost = ( raw || pace ) && seconds < 2.0 ?
                          ceil<milliseconds>( duration<double>( seconds ) ) :
                          duration_cast<milliseconds>( ceil<std::chrono::seconds>( duration<double>( seconds ) ) );
        return remaining_time( cost - craft_elapsed );
    };
    if( id == build_activity ) {
        const auto site = here.get_bub( activity.placement );
        const partial_con *pc = here.inbounds( site ) ? here.partial_con_at( site ) : nullptr;
        if( !pc || !pc->id.is_valid() ) {
            return std::nullopt;
        }
        if( pc->id->time == 0 ) {
            return std::chrono::milliseconds::zero();
        }
        const scoped_crafter worker( actor );
        const double progress = std::round( std::max( 1, actor.get_speed() ) * 10000000.0 /
                                           std::max( 100, pc->id->adjusted_time() ) );
        if( progress < 1 ) {
            return std::nullopt;
        }
        return production_time( ( 10000000.0 - pc->counter ) / progress );
    }
    if( id == craft_activity ) {
        const auto *craft = dynamic_cast<const craft_activity_actor *>( activity.get_actor() );
        if( craft ) {
            if( const auto seconds = craft->estimated_realtime_seconds( actor ) ) {
                return production_time( *seconds );
            }
        }
        return std::nullopt;
    }
    if( is_realtime_disassembly( activity ) ) {
        const auto *disassembly = dynamic_cast<const disassemble_activity_actor *>( activity.get_actor() );
        if( disassembly ) {
            if( const auto seconds = disassembly->estimated_work_seconds( actor ) ) {
                return production_time( *seconds );
            }
        }
        return std::nullopt;
    }
    if( id == pulp_activity ) {
        const auto *pulp = dynamic_cast<const pulp_activity_actor *>( activity.get_actor() );
        if( pulp ) {
            const auto work = pulp->estimated_work();
            return remaining_time( std::chrono::seconds( work.first ) -
                                   std::chrono::milliseconds( activity_move_credit / moves_per_turn ) );
        }
        return std::nullopt;
    }
    if( id == start_engines_activity && pace && activity.moves_left == 0 ) {
        return pace->remaining( activity.realtime_work_id, std::chrono::milliseconds::zero(), participants );
    }
    if( activity.moves_left <= 0 ) {
        return std::nullopt;
    }
    if( realtime_tool_work( activity ) ) {
        const auto tool_time = [&]( std::int64_t turns, std::int64_t per_turn ) {
            using ms = std::chrono::milliseconds;
            const std::int64_t moves = activity.moves_left;
            // The native tool handler consumes whole turns, but a partial
            // second turn still belongs to a sub-two-second assignment.
            const auto cost = ( raw || pace ) && turns == 2 && moves < 2 * per_turn ?
                              ms( ( moves * 1000 + per_turn - 1 ) / per_turn ) : ms( turns * 1000 );
            return remaining_time( cost - ms( activity_move_credit / moves_per_turn ) );
        };
        if( id.str() == "ACT_START_FIRE" ) {
            const int progress = activity_handlers::realtime_fire_progress( activity, actor );
            if( progress <= 0 ) {
                return std::nullopt;
            }
            const int turns = 1 + ( activity.moves_left - 1 ) / progress;
            return tool_time( turns, progress );
        }
        const bool timed_tool = id.str() == "ACT_OXYTORCH";
        const int speed = timed_tool ? moves_per_turn : std::max( 1, actor.get_speed() );
        const float mult = timed_tool ? 1.0f :
                           actor.exertion_adjusted_move_multiplier( activity.exertion_level() );
        if( mult <= 0 ) {
            return std::nullopt;
        }
        // SPEED spends a final partial turn without applying the exertion penalty.
        const std::int64_t delta = static_cast<int>( std::ceil( speed * mult ) );
        const std::int64_t full = activity.moves_left < speed ? 0 :
                                  ( activity.moves_left - speed ) / delta + 1;
        const auto turns = full + ( activity.moves_left > full * delta ? 1 : 0 );
        return tool_time( turns, delta );
    }
    if( id == spell_study_activity && activity.get_str_value( 0 ) == "gain_level" ) {
        return std::nullopt;
    }
    const bool timed = id == spell_study_activity || id == wait_activity || id == toolmod_activity ||
                       id == liquid_activity || timed_work_activity( id ) ||
                       timed_site_work( activity ) ||
                       is_realtime_workout( activity ) ||
                       file_work( activity ) || json_work_timer( activity ) ||
                       consume_activity_actor::is_realtime_consumption( activity, actor );
    if( !timed && !personal_work_activity( id ) && id != vehicle_work_activity && id != reload_activity &&
        !is_butchery_activity( id ) &&
        !firstaid_activity_actor::is_realtime( activity ) && !read_activity_actor::is_realtime( activity ) &&
        !is_realtime_site_work( activity ) && !is_realtime_single_repair( activity ) ) {
        return std::nullopt;
    }
    const int rate = timed ? moves_per_turn : std::max( 1, actor.get_speed() );
    const double multiplier = timed || is_realtime_single_repair( activity ) ? 1.0 :
                              actor.exertion_adjusted_move_multiplier( activity.exertion_level() );
    if( multiplier <= 0.0 ) {
        return std::nullopt;
    }
    const bool round_turns = timed && ( !( raw || pace ) || activity.moves_left >= 2 * moves_per_turn );
    const double moves_left = round_turns ? std::ceil( activity.moves_left /
                              static_cast<double>( moves_per_turn ) ) * moves_per_turn :
                              activity.moves_left / multiplier;
    const auto calendar_ms = static_cast<std::int64_t>( std::ceil(
                                 ( moves_left * activity_units_per_move - activity_move_credit ) / rate ) );
    return remaining_time( std::chrono::milliseconds( calendar_ms ) );
}

std::chrono::milliseconds native_player_simulation::work_budget(
    avatar &who, map &area, work_pace &pace, std::chrono::milliseconds elapsed,
    std::chrono::milliseconds base, std::chrono::milliseconds partial,
    std::int64_t credit, std::uint64_t assignment ) const
{
    const int count = crew_size( who );
    if( room_clock && credit < 0 && &who == &actor ) {
        return elapsed;
    }
    if( !room_clock || !who.activity || calendar_phase( who.activity ) ||
        who.activity.realtime_lesson() ) {
        return base * count;
    }
    using ms = std::chrono::milliseconds;
    ms duration{};
    // While the minimum is binding, speed changes can otherwise finish a
    // job early or leave unpaid moves after the displayed countdown expires.
    const bool refresh = pace.assignment == assignment && pace.age < work_pace::minimum &&
                         who.activity.id()->based_on() == based_on_type::SPEED;
    if( refresh || pace.assignment != assignment || pace.nominal == ms::zero() ) {
        duration = estimate_job_time( core, owner, area, who, partial, credit, assignment,
                                      nullptr, 1, true ).value_or( ms::zero() );
        if( refresh && duration > ms::zero() ) {
            pace.nominal = pace.paid + duration;
        }
    }
    const auto timing = timing_for( who.activity );
    const bool starting = pace.assignment != assignment || pace.age == ms::zero();
    const auto budget = pace.advance( assignment, elapsed, count, duration, timing );
    // TIME handlers accept whole turns. Classify before rounding so a cost
    // of 101..199 moves can finish in the very first simulation step.
    const auto &id = who.activity.id();
    if( starting && timing.instant_short && duration > ms::zero() && duration < work_pace::minimum &&
        ( id->based_on() == based_on_type::TIME || id == toolmod_activity ||
          id == build_activity || id == craft_activity || is_realtime_disassembly( who.activity ) ||
          realtime_tool_work( who.activity ) || timed_site_work( who.activity ) ||
          timed_work_activity( id ) || file_work( who.activity ) ||
          consume_activity_actor::is_realtime_consumption( who.activity, who ) ) ) {
        return std::chrono::ceil<std::chrono::seconds>( budget );
    }
    return budget;
}

std::optional<std::chrono::milliseconds> native_player_simulation::estimated_activity_time() const
{
    auto time = estimate_job_time( core, owner, here, actor, craft_elapsed, activity_move_credit,
                                   work_id, room_clock ? &local_pace : nullptr, crew_size( actor ) );
    if( time && !room_clock ) {
        *time /= crew_size( actor );
    }
    return time;
}

std::optional<std::chrono::milliseconds> native_player_simulation::guest_activity_time(
    player_id endpoint )
{
    const auto it = guests.find( endpoint );
    if( it == guests.end() ) {
        return std::nullopt;
    }
    const auto &remote = it->second;
    map &area = guest_map( endpoint );
    const swap_map context( area );
    auto time = estimate_job_time( core, owner, area, *remote.body, remote.work_time, remote.work_credit,
                                   remote.work_id, room_clock ? &remote.pace : nullptr, crew_size( *remote.body ) );
    if( time && !room_clock ) {
        *time /= crew_size( *remote.body );
    }
    return time;
}

void native_player_simulation::cancel_local_interaction()
{
    interaction_sequence = 0;
    local_interaction = {};
}

time_duration native_player_simulation::update_clocks(
    std::chrono::milliseconds previous_calendar_elapsed )
{
    const simulation_clock &clock = core.time();
    const auto calendar_seconds = std::chrono::duration_cast<std::chrono::seconds>( clock.calendar_elapsed ) -
                                  std::chrono::duration_cast<std::chrono::seconds>( previous_calendar_elapsed );
    const auto next_turn = std::min( to_turn<std::int64_t>( calendar::turn ) + calendar_seconds.count(),
                                    to_turn<std::int64_t>( calendar::turn_max ) );
    const time_point next_calendar = time_point::from_turn( static_cast<int>( next_turn ) );
    if( next_calendar != calendar::turn ) {
        const time_point previous = calendar::turn;
        calendar::turn = next_calendar;
        owner.reset_light_level();
        weather.update_weather();
        owner.advance_realtime_calendar( previous );
        for( const auto &entry : regions ) {
            if( auto region = entry.lock() ) {
                const swap_map context( *region );
                if( calendar::turn >= region->local_weather.nextweather ) {
                    sample_weather( *region, region->local_weather, weather );
                }
                region->process_realtime_crops( previous );
            }
        }
    }
    const auto action_seconds = std::chrono::duration_cast<std::chrono::seconds>( clock.action_time );
    // Charge only the calendar time that actually elapsed while sleeping.
    // Sleep can start or end between body updates, including across a save.
    const bool body_due = action_seconds > last_body_action;
    const auto advance_sleep = [&]( avatar &body ) {
        body.stomach.set_status_time( player_status_time( action_seconds ) );
        const auto turns = time_duration::from_turns( calendar_seconds.count() );
        advance_sleep_clock( body, turns, body_due );
    };
    if( !actor.is_dead_state() ) {
        advance_sleep( actor );
    }
    for( const auto &[endpoint, remote] : guests ) {
        avatar &body = *remote.body;
        if( !remote.active || body.is_dead_state() ) {
            continue;
        }
        const swap_map context( guest_map( endpoint ) );
        const scoped_player_messages personal( &body );
        advance_sleep( body );
        const auto &id = body.activity.id();
        const bool weather_wait = id == wait_weather_activity;
        if( weather_wait && body.activity.get_str_value( 0 ) != get_weather().weather_id.str() ) {
            activity_handlers::wait_weather_finish( &body.activity, &body );
        } else if( ( id == try_sleep_activity || id == wait_activity || weather_wait ||
                     id == update_stamina_activity ) && calendar_seconds.count() > 0 &&
                   !body.has_effect( sleeping ) ) {
            const int before = body.get_moves();
            const on_out_of_scope restore( [&]() { body.set_moves( before ); } );
            const int turns = static_cast<int>( calendar_seconds.count() );
            body.set_moves( turns * moves_per_turn );
            body.activity.do_turn( body, false, turns );
        }
    }
    if( body_due ) {
        const int action_turns = static_cast<int>( ( action_seconds - last_body_action ).count() );
        weather.temperature_cache.clear();
        const time_point status_from = player_status_time( last_body_action );
        if( !actor.is_dead_state() ) {
            actor.update_body( last_body_calendar, next_calendar, action_turns, status_from );
        }
        update_environment( status_from );
        last_body_calendar = next_calendar;
        last_body_action = action_seconds;
    }
    return time_duration::from_turns( calendar_seconds.count() );
}

void native_player_simulation::update_environment( const time_point &status_from )
{
    // A realtime idle second has no native pause action. Check for orphaned
    // grabs even when busy, but only spend stamina on a real idle attempt.
    const auto check_grabs = [&]( avatar &body, player_id id, std::chrono::milliseconds &ready ) {
        if( body.is_mounted() || !body.has_effect_with_flag( grab_effect ) ) {
            return;
        }
        const auto input = core.player_input( id );
        const auto now = core.time().action_time;
        if( input && input->connected && !body.activity && !body.in_sleep_state() &&
            !body.has_flag( cannot_move ) && now >= ready &&
            !input->combat.primary_pressed && !input->combat.primary_held && !input->combat.aim_held ) {
            if( input->movement.x || input->movement.y ) {
                body.try_remove_grab( false );
            } else {
                body.wait_effects();
            }
        } else {
            body.try_remove_grab( true );
        }
    };
    // Explicit timers compare against the world calendar. Native field,
    // item, and status passes also contain per-invocation work, so sample them
    // on the action clock with the original one-second cadence.
    // These samples are children of realtime_calendar_environment. Capture
    // the end before publishing so trace collection is outside each interval.
    const auto measure = [this]( const char *name, const auto &work ) {
        if( !sample_step ) {
            work();
            return;
        }
        using clock = std::chrono::steady_clock;
        const auto start = clock::now();
        work();
        const std::chrono::duration<double, std::milli> cost = clock::now() - start;
        sample_step( name, cost.count() );
    };
    timed_events.process( last_body_calendar );
    mission::process_all();
    measure( "realtime_floor_cache", [&]() {
        here.build_floor_caches();
    } );
    here.process_falling();
    const time_duration elapsed = calendar::turn - last_body_calendar;
    measure( "realtime_vehicle_environment", [&]() {
        here.process_realtime_vehicles( elapsed );
    } );
    measure( "realtime_fields", [&]() {
        here.process_fields();
    } );
    measure( "realtime_items", [&]() {
        here.process_items( to_turns<int>( elapsed ) );
    } );
    if( !guests.empty() ) {
        advance_regions( to_turns<int>( elapsed ) );
        for( auto &[endpoint, remote] : guests ) {
            avatar &body = *remote.body;
            if( !remote.active || body.is_dead_state() ) {
                continue;
            }
            map &area = guest_map( endpoint );
            const swap_map context( area );
            const scoped_player_messages personal( &body );
            weather_manager &local = get_weather();
            const auto turns = std::chrono::duration_cast<std::chrono::seconds>(
                                   core.time().action_time ) - last_body_action;
            body.update_body( last_body_calendar, calendar::turn, static_cast<int>( turns.count() ),
                              status_from );
            area.creature_in_field( body );
            check_grabs( body, endpoint, remote.move_ready );
            body.process_realtime_second( last_body_calendar );
            player_exposure( body, last_body_calendar );
            body.update_bodytemp( status_from );
            body.update_body_wetness( *local.weather_precise );
            body.apply_wetness_morale( local.temperature );
        }
    }
    if( !actor.is_dead_state() ) {
        here.creature_in_field( actor );
        if( actor.is_mounted() ) {
            actor.check_mount_is_spooked();
        }
    }
    if( !actor.is_dead_state() ) {
        check_grabs( actor, player, next_escape_attempt );
        actor.process_realtime_second( last_body_calendar );
    }
    if( actor.activity.realtime_stationary() && !actor.is_dead_state() &&
        !actor.in_sleep_state() ) {
        const int moves = actor.get_moves();
        actor.rooted();
        actor.pause();
        actor.set_moves( moves );
        if( read_activity_actor::is_realtime( actor.activity ) && !actor.activity.targets.empty() ) {
            const auto &book = actor.activity.targets.front();
            if( book && book->type->use_methods.count( "MA_MANUAL" ) && one_in( 3 ) ) {
                actor.burn_energy_all( -1 );
            }
        }
    }
    handle_realtime_weather( weather, here, actor, last_body_calendar );
    if( !actor.is_dead_state() ) {
        actor.update_bodytemp( status_from );
        actor.update_body_wetness( *weather.weather_precise );
        actor.apply_wetness_morale( weather.temperature );
        if( !actor.has_flag( no_scent ) ) {
            scent.set( actor.pos_bub(), actor.scent, actor.get_type_of_scent() );
            overmap_buffer.set_scent( actor.pos_abs_omt(), actor.scent );
        }
    }
    measure( "realtime_scent", [&]() {
        scent.update( actor.pos_bub(), here );
    } );
    measure( "realtime_map_cache", [&]() {
        // Work and vision must see the current daylight even without a draw call.
        here.build_map_cache( here.get_abs_sub().z() );
        here.invalidate_visibility_cache();
    } );
}

void native_player_simulation::sync_key_items()
{
    const auto track = [&]( item &it, world_position pos, std::optional<entity_id> carrier ) {
        if( it.is_null() ) {
            return;
        }
        entity_id id{ it.realtime_item_id };
        auto found = key_items.find( id );
        if( found == key_items.end() || ( found->second.source && found->second.source.get() != &it ) ) {
            // A still-live copy must not steal the original stack's ID. The
            // core also resolves claims already held by another entity kind.
            id = core.create_entity( entity_kind::item, pos, id );
            it.realtime_item_id = id.value;
            found = key_items.emplace( id, tracked_item{ it.get_safe_reference(), true } ).first;
        } else if( !found->second.source ) {
            // Native full-stack transfers can replace the underlying object.
            found->second.source = it.get_safe_reference();
        } else if( found->second.seen ) {
            return;
        }
        found->second.seen = true;
        core.set_item_state( id, pos, { it.typeId().str(), std::max( 0, it.count() ), carrier } );
    };

    const world_position pos = saved_position( actor );
    if( item_location held = actor.get_wielded_item() ) {
        track( *held, pos, actor_id );
    }
    actor.worn.visit_items( [&]( item *worn, item * ) {
        track( *worn, pos, actor_id );
        return VisitResponse::SKIP;
    } );
    // Nested contents only enter the active set when an action refers to them.
    const auto &targets = walking_loot ? actor.destination_activity_view().targets : actor.activity.targets;
    for( const item_location &target : targets ) {
        if( !target ) {
            continue;
        }
        std::optional<entity_id> holder;
        world_position location;
        if( Character *carrier = target.carrier() ) {
            holder = entity_id{ carrier->realtime_entity_id() };
            if( !core.position_of( *holder ) ) {
                continue;
            }
            location = saved_position( *carrier );
        } else {
            location = tile_center( target.pos_abs() );
        }
        // Each parent is part of the saved path. A reordered pocket must not
        // make the same index in a different container a valid target.
        for( item_location current = target; current; current = current.parent_item() ) {
            track( *current, location, holder );
            if( current.where() != item_location::type::container ) {
                break;
            }
        }
    }
    for( auto it = key_items.begin(); it != key_items.end(); ) {
        if( !it->second.seen ) {
            core.remove_entity( it->first );
            it = key_items.erase( it );
        } else {
            it->second.seen = false;
            ++it;
        }
    }
}

void native_player_simulation::sync_vehicles()
{
    bool added_chassis = false;
    bool pending_tow = false;
    const auto sync_level = [&]( map &area, int z ) {
        for( vehicle *veh : area.get_cache_ref( z ).vehicle_list ) {
            pending_tow = pending_tow || veh->tow_data.pending_tower_id != 0;
            auto [it, added] = vehicles_in_bubble.try_emplace( veh );
            tracked_vehicle &tracked = it->second;
            // A new chassis can occupy a just-freed address within a single step.
            if( !added && !tracked.source ) {
                core.remove_entity( tracked.id );
                added = true;
            }
            if( !added && tracked.seen ) {
                continue;
            }
            const auto pose = ground_vehicle_pose( *veh );
            const world_position position{ pose.x, pose.y, veh->pos_abs().z() };
            if( added ) {
                added_chassis = true;
                tracked.source = veh->get_safe_reference();
                tracked.id = core.create_entity( entity_kind::vehicle, position,
                                                entity_id{ veh->realtime_entity_id } );
                veh->realtime_entity_id = tracked.id.value;
            }
            tracked.seen = true;
            const vehicle_motion motion{ pose.heading, pose.speed };
            const auto bounds = veh->cached_mount_bounds();
            auto &last = tracked.published;
            // Ramp heights depend on individual parts. On flat ground the
            // mount bounds and pivot fully describe the interest footprint.
            if( !added && !veh->is_on_ramp && last && last->position == position &&
                last->motion == motion && last->low == bounds.p1 && last->high == bounds.p2 &&
                last->pivot == veh->pivot_anchor[0] ) {
                continue;
            }
            actor_pose_changed = true;
            last.reset();
            if( core.set_vehicle_state( tracked.id, position, motion,
                                        vehicle_interest_offsets( *veh, pose ) ) && !veh->is_on_ramp ) {
                last = flat_vehicle_state{ position, motion, bounds.p1, bounds.p2, veh->pivot_anchor[0] };
            }
        }
    };
    const int lowest = here.supports_zlevels() ? -OVERMAP_DEPTH : here.get_abs_sub().z();
    const int highest = here.supports_zlevels() ? OVERMAP_HEIGHT : lowest;
    for( int z = lowest; z <= highest; ++z ) {
        sync_level( here, z );
    }
    for( const auto &entry : regions ) {
        if( auto region = entry.lock() ) {
            region->refresh_vehicles();
            sync_level( *region, region->get_abs_sub().z() );
        }
    }
    if( added_chassis && pending_tow ) {
        // A saved pair can straddle the host's map edge or load in either
        // order. The tracking table already deduplicates overlapping views.
        std::vector<vehicle *> loaded;
        loaded.reserve( vehicles_in_bubble.size() );
        for( const auto &entry : vehicles_in_bubble ) {
            const auto &tracked = entry.second;
            if( tracked.seen && tracked.source ) {
                loaded.push_back( tracked.source.get() );
            }
        }
        restore_towing_links( here, loaded );
    }
    for( auto it = vehicles_in_bubble.begin(); it != vehicles_in_bubble.end(); ) {
        if( it->second.seen ) {
            it->second.seen = false;
            ++it;
        } else {
            core.remove_entity( it->second.id );
            actor_pose_changed = true;
            it = vehicles_in_bubble.erase( it );
        }
    }
}

void native_player_simulation::sync_npc_position( npc &person, npc_timing &timing,
        world_position position )
{
    if( core.position_of( timing.id ).value() == position ) {
        return;
    }
    actor_pose_changed = true;
    core.set_position( timing.id, position );
    map *local = here.inbounds( person.pos_abs() ) ? &here : window_at( active_windows, person.pos_abs() );
    // The driven chassis moves before NPC decisions, coasting ones after them.
    // Only a route on the same chassis survives either position update.
    if( timing.destination && ( !timing.destination->inside() || !timing.destination->chassis ||
                                !local || passenger_vehicle( *local, person ) != timing.destination->chassis.get() ) ) {
        timing.destination.reset();
    }
}

void native_player_simulation::sync_npcs()
{
    const simulation_clock &clock = core.time();
    for( npc &person : owner.all_npcs() ) {
        map *local = here.inbounds( person.pos_abs() ) ? &here : window_at( active_windows, person.pos_abs() );
        if( person.is_dead_state() || !local ) {
            continue;
        }
        auto &timing = npc_timings.try_emplace( person.getID().get_value(),
                       npc_timing{ {}, true, calendar::turn, std::nullopt } ).first->second;
        timing.seen = true;
        // Reserve only the animal selected by a live NPC task. The reservation
        // expires automatically on cancellation, even at a slow calendar rate.
        if( person.has_player_activity() && person.activity.id().str() == "ACT_FIND_MOUNT" &&
            !person.in_sleep_state() && !person.has_effect( npc_suspend ) ) {
            monster *target = mount_search_target( person.activity, creatures );
            const auto selected = monster_entries.find( target );
            if( target && selected != monster_entries.end() && target->posz() == person.posz() ) {
                selected->second->second.awaiting_rider = true;
            }
        }
        const world_position position = saved_position( person );
        if( person.is_mounted() && person.mounted_creature->mounted_player == &person &&
            person.mounted_creature->pos_abs() == person.pos_abs() ) {
            const auto mount = monster_entries.find( person.mounted_creature.get() );
            if( mount != monster_entries.end() ) {
                save_position( *person.mounted_creature, position );
                core.set_position( mount->second->second.id, position );
            }
        }
        if( timing.id.value == 0 ) {
            const swap_map context( *local );
            person.resume_realtime_actions( clock.action_time );
            if( person.is_dead_state() ) {
                npc_timings.erase( person.getID().get_value() );
                continue;
            }
            actor_pose_changed = true;
            timing.id = core.create_entity( entity_kind::npc, position,
                                            entity_id{ person.realtime_entity_id() } );
            person.set_realtime_entity_id( timing.id.value );
        } else {
            sync_npc_position( person, timing, position );
        }
    }
    for( auto it = npc_timings.begin(); it != npc_timings.end(); ) {
        if( !it->second.seen ) {
            core.remove_entity( it->second.id );
            actor_pose_changed = true;
            it = npc_timings.erase( it );
        } else {
            it->second.seen = false;
            ++it;
        }
    }
}

void native_player_simulation::update_npcs( std::chrono::milliseconds elapsed,
        std::chrono::milliseconds work_elapsed, time_duration calendar_turns )
{
    using namespace std::chrono_literals;
    const auto now = core.time().action_time;
    // Keep both sides of a lesson on the same map even when only the
    // guest's simulation window contains the meeting point.
    struct lesson_group {
        map *area = nullptr;
        std::vector<Character *> participants;
        std::chrono::milliseconds budget{};
    };
    std::map<int, lesson_group> classes;
    const auto enroll = [&]( avatar &who, map &area, work_pace &pace ) {
        auto &lesson = classes[who.activity.index];
        if( !lesson.area ) {
            lesson.area = &area;
            lesson.budget = work_elapsed;
            if( room_clock ) {
                const swap_map context( area );
                const auto id = who.activity.realtime_work_id;
                const auto duration = pace.assignment == id && pace.nominal.count() > 0 ?
                                      0 : lesson_remaining_ms( owner, area, who ).value_or( 0 );
                lesson.budget = pace.advance( id, elapsed, 1, std::chrono::milliseconds( duration ) );
            }
        }
        lesson.participants.push_back( &who );
    };
    if( actor.activity.realtime_lesson() ) {
        enroll( actor, here, local_pace );
    }
    for( auto &[endpoint, remote] : guests ) {
        if( remote.active && remote.body->activity.realtime_lesson() ) {
            enroll( *remote.body, guest_map( endpoint ), remote.pace );
        }
    }
    for( npc &person : owner.all_npcs() ) {
        if( person.activity.realtime_lesson() ) {
            auto &lesson = classes[person.activity.index];
            if( !lesson.area ) {
                lesson.area = &here;
                lesson.budget = work_elapsed;
            }
            lesson.participants.push_back( &person );
        }
        const auto entry = npc_timings.find( person.getID().get_value() );
        map *local = here.inbounds( person.pos_abs() ) ? &here : window_at( active_windows, person.pos_abs() );
        if( entry == npc_timings.end() || person.is_dead_state() || !local ) {
            continue;
        }
        const swap_map context( *local );
        npc_timing &timing = entry->second;
        if( flings.advance( timing.id.value, person, person.pos_abs(), elapsed ) ) {
            timing.destination.reset();
            core.set_position( timing.id, saved_position( person ) );
            actor_pose_changed = true;
            continue;
        }
        const int previous_moves = person.get_moves();
        const bool operating = person.activity.id() == operation_activity;
        const bool recovering = !person.activity && person.has_effect( narcosis ) &&
                                person.get_effect_dur( sleeping ) > 0_turns &&
                                person.get_effect_dur( sleeping ) == person.get_effect_dur( narcosis );
        if( ( operating || recovering ) && !person.has_effect( npc_suspend ) ) {
            timing.destination.reset();
            person.realtime_scheduled_work = activity_id::NULL_ID();
            person.realtime_next_decision = now;
            advance_sleep_clock( person, calendar_turns, now >= person.realtime_next_status );
            if( person.is_dead_state() ) {
                continue;
            }
            if( operating && !person.activity && person.has_activity() ) {
                person.finish_player_activity();
            }
            if( person.has_effect( sleeping ) && person.get_effect_dur( sleeping ) <= 0_turns ) {
                person.remove_effect( sleeping );
                person.recalc_sight_limits();
            }
        }
        if( now >= person.realtime_next_status ) {
            if( person.is_mounted() ) {
                person.check_mount_is_spooked();
            }
            get_map().creature_in_field( person );
            if( !person.is_dead_state() && !person.has_effect( npc_suspend ) ) {
                person.process_realtime_npc_second( timing.last_calendar );
                person.update_body( timing.last_calendar, calendar::turn, 1 );
                if( person.realtime_scheduled_work == person.activity.id() && person.has_player_activity() &&
                    person.activity.realtime_stationary() &&
                    !person.is_dead_state() && !person.in_sleep_state() ) {
                    person.rooted();
                    person.pause();
                }
                person.set_moves( previous_moves );
            }
            timing.last_calendar = calendar::turn;
            person.realtime_next_status += 1s;
        }
        const auto delay = spell_moves::advance( person, elapsed );
        if( delay.count() ) {
            person.realtime_next_decision = std::max( now - elapsed, person.realtime_next_decision ) + delay;
            if( delay == elapsed ) {
                continue;
            }
        }
        if( activity_handlers::shared_game( person.activity ) ) {
            const auto &game = person.activity;
            const bool playing = std::any_of( guests.begin(), guests.end(), [&]( const auto &entry ) {
                const auto &leader = *entry.second.body;
                return leader.getID().get_value() == game.get_value( 1 ) && !leader.is_dead_state() &&
                       activity_handlers::shared_game( leader.activity ) && leader.activity.values == game.values;
            } );
            if( !playing ) {
                if( person.has_player_activity() ) {
                    person.revert_after_activity();
                } else {
                    person.cancel_activity();
                }
            }
        }
        if( person.activity.realtime_lesson() || activity_handlers::shared_game( person.activity ) ) {
            timing.destination.reset();
            person.realtime_scheduled_work = activity_id::NULL_ID();
            person.realtime_next_decision = now;
            continue;
        }
        if( operating || person.is_dead_state() || person.has_effect( npc_suspend ) ||
            person.in_sleep_state() ) {
            timing.destination.reset();
            person.realtime_scheduled_work = activity_id::NULL_ID();
            continue;
        }
        sync_npc_position( person, timing, saved_position( person ) );
        if( timing.destination && ( person.in_vehicle != timing.destination->started_aboard ||
                                     person.controlling_vehicle ||
                                     timing.destination->riding_id != current_mount_id( person ) ||
                                     person.has_flag( cannot_move ) || person.has_movement_impairing_effect() ||
                                     person.get_attitude() != timing.walking_attitude ) ) {
            timing.destination.reset();
        }
        if( timing.destination ) {
            actor_pose_changed = true;
            advance_npc_walk( person, timing, elapsed );
            continue;
        }
        if( now < person.realtime_next_decision ) {
            if( !person.realtime_scheduled_work.is_null() ) {
                advance_npc_work( person, work_elapsed );
            }
            continue;
        }
        // Let native NPC AI pick one action and use its move cost to schedule the next.
        const int speed = std::max( 1, person.get_speed() );
        person.set_moves( speed );
        const creature_progress::decision observed( person );
        const auto decision = person.choose_realtime_action();
        const auto &walk = decision.walk;
        person.realtime_scheduled_work = walk ? activity_id::NULL_ID() : decision.work;
        const int spent = std::max( 25, speed - person.get_moves() );
        person.set_moves( previous_moves );
        if( walk ) {
            npc_walk step{ tile_center( walk->position ), {}, walk->mount, person.in_vehicle,
                           walk->mount.has_value() };
            step.riding_id = current_mount_id( person );
            vehicle *const cabin = passenger_vehicle( get_map(), person );
            const auto seat = get_map().veh_at( walk->position ).part_with_feature( VPFLAG_BOARDABLE, true );
            if( walk->mount && cabin ) {
                step.chassis = cabin->get_safe_reference();
            } else if( seat && ( !cabin || &seat->vehicle() == cabin ) ) {
                step.chassis = seat->vehicle().get_safe_reference();
                step.mount = seat->mount_pos();
            } else if( cabin ) {
                step.chassis = cabin->get_safe_reference();
            }
            if( step.mount ) {
                auto *veh = step.chassis.get();
                const int target = veh ? veh->part_with_feature( *step.mount, VPFLAG_BOARDABLE, true ) : -1;
                if( !veh || !ensure_part_identity( *veh, target ) ) {
                    person.realtime_next_decision = now + 150ms;
                    continue;
                }
                step.part_id = veh->part( target ).realtime_part_id;
            }
            creature_progress::actions.erase( timing.id.value );
            timing.destination = step;
            timing.walking_attitude = person.get_attitude();
            person.realtime_next_decision = now;
            actor_pose_changed = true;
            advance_npc_walk( person, timing, elapsed );
        } else {
            actor_pose_changed = true;
            core.set_position( timing.id, saved_position( person ) );
            // Food and medicine use their native timed duration, independent
            // of walking speed and day length. Do not scale unrelated AI costs.
            const auto delay = decision.consumption ?
                               work_pace{}.remaining( 0, std::chrono::seconds(
                                       to_seconds<std::int64_t>( *decision.consumption ) ), 1 ) :
                               std::chrono::milliseconds( static_cast<int>( std::ceil( 1000.0 * spent / speed ) ) );
            person.realtime_next_decision = std::max( person.realtime_next_decision, now - elapsed ) + delay;
            if( observed.completed() && !decision.consumption && decision.work.is_null() ) {
                creature_progress::cooldown( timing.id.value, now, person.realtime_next_decision );
            }
            if( !person.realtime_scheduled_work.is_null() ) {
                advance_npc_work( person, work_elapsed );
            }
        }
    }
    for( auto &[teacher, lesson] : classes ) {
        const swap_map context( *lesson.area );
        advance_lessons( lesson.participants, *lesson.area, lesson.budget.count() );
    }
}

void native_player_simulation::advance_npc_work( npc &person,
        std::chrono::milliseconds work_elapsed )
{
    auto &work = person.activity;
    const activity_id running = person.realtime_scheduled_work;
    const auto now = core.time().action_time;
    const auto release = [&]() {
        person.realtime_scheduled_work = activity_id::NULL_ID();
        person.realtime_next_decision = now;
    };
    if( work.id() != running || !person.has_player_activity() || person.is_dead_state() ||
        ( running.str() == "ACT_READ" && !read_activity_actor::is_realtime( work ) ) ) {
        release();
        return;
    }
    const int previous_moves = person.get_moves();
    on_out_of_scope restore( [&]() { person.set_moves( previous_moves ); } );
    const auto finished = [&]() {
        if( work.id() == running && !person.is_dead_state() && !person.in_sleep_state() ) {
            return false;
        }
        release();
        if( !person.is_dead_state() && person.has_activity() ) {
            if( work ) {
                person.current_activity_id = work.id();
            } else {
                person.finish_player_activity();
            }
        }
        return true;
    };
    if( read_activity_actor::is_realtime( work ) ) {
        // position is otherwise unused by ACT_READ. Keep fractional moves
        // on the saved activity, separate from the reader's battery timer.
        const auto credit = std::clamp( work.position, 0, activity_units_per_move - 1 ) +
                            std::max( 1, person.get_speed() ) * work_elapsed.count();
        work.position = static_cast<int>( credit % activity_units_per_move );
        read_activity_actor::advance_realtime_reader( work, static_cast<int>( work_elapsed.count() ) );
        if( credit >= activity_units_per_move ) {
            person.set_moves( static_cast<int>( credit / activity_units_per_move ) );
            work.do_turn( person );
            finished();
        }
        return;
    }
    if( running == craft_activity ) {
        // A work second can straddle ticks, speed changes and a save/load.
        // Never put an unfinished project's credit into the next project.
        constexpr std::chrono::milliseconds interval{ 1000 };
        // Pre-adaptation saves only stored the underlying in-progress item.
        if( work.values.empty() && work.str_values.empty() && work.targets.size() == 1 &&
            npc_craft_available( work.targets.front(), person ) ) {
            work.values = { 0, 0 };
            work.str_values = { work.targets.front()->get_making().ident().str() };
        }
        while( work_elapsed.count() > 0 ) {
            if( work.values.size() != 2 || work.values[0] < 0 || work.values[0] >= 1000 ||
                work.values[1] < 0 || work.targets.size() != 1 ||
                !npc_craft_available( work.targets.front(), person ) ||
                work.targets.front()->get_making().ident().str() != work.get_str_value( 0 ) ) {
                release();
                person.revert_after_activity();
                return;
            }
            const auto remaining = interval - std::chrono::milliseconds( work.values[0] );
            const auto slice = std::min( work_elapsed, remaining );
            work_elapsed -= slice;
            work.values[0] += static_cast<int>( slice.count() );
            const auto credit = work.values[1] + std::max( 1, person.get_speed() ) * slice.count();
            if( work.values[0] < interval.count() ) {
                work.values[1] = static_cast<int>( credit );
                return;
            }
            work.values[0] = 0;
            work.values[1] = static_cast<int>( credit % activity_units_per_move );
            person.set_moves( static_cast<int>( credit / activity_units_per_move ) );
            work.do_turn( person, true, 1 );
            if( finished() ) {
                return;
            }
        }
        return;
    }
    static const zone_type_id fishing_spot( "FISHING_SPOT" );
    const auto *fac = person.get_faction();
    if( running.str() != "ACT_FISH" || !realtime_tool_work( work ) ||
        !validate_site_work( person, get_map(), work ) ||
        !zone_manager::get_manager().has( fishing_spot, work.placement, fac ? fac->id : faction_id() ) ) {
        release();
        person.revert_after_activity();
        return;
    }
    const auto available = std::chrono::milliseconds( work.values[1] ) + work_elapsed;
    const auto seconds = std::chrono::duration_cast<std::chrono::seconds>( available );
    work.values[1] = static_cast<int>( ( available - seconds ).count() );
    for( auto i = seconds.count(); i > 0; --i ) {
        person.set_moves( std::max( 1, person.get_speed() ) );
        work.do_turn( person, false, 1 );
        if( finished() ) {
            break;
        }
    }
}

void native_player_simulation::advance_npc_walk( npc &person, npc_timing &timing,
        std::chrono::milliseconds elapsed )
{
    using namespace std::chrono_literals;
    constexpr double position_epsilon = 1e-7;
    const world_position start = core.position_of( timing.id ).value();
    const auto &step = *timing.destination;
    world_position goal = step.goal;
    const auto retry = [&] {
        timing.destination.reset();
        person.realtime_next_decision = core.time().action_time + 150ms;
    };
    const auto mount = person.is_mounted() ? person.mounted_creature : nullptr;
    entity_id mount_id;
    if( mount ) {
        const auto entry = monster_entries.find( mount.get() );
        if( !step.riding_id || mount->realtime_entity_id() != step.riding_id ||
            entry == monster_entries.end() || mount->mounted_player != &person ||
            mount->pos_abs() != person.pos_abs() || mount->is_dead() || !mount->has_effect( ridden ) ||
            mount->get_speed() <= 0 || step.started_aboard || step.mount ||
            mount->has_movement_impairing_effect() ||
            ( mount->has_flag( mon_flag_RIDEABLE_MECH ) && !mount->check_mech_powered() ) ) {
            retry();
            return;
        }
        mount_id = entry->second->second.id;
        if( !( core.position_of( mount_id ).value() == start ) ) {
            core.set_position( mount_id, start );
        }
    }
    vehicle *const cabin = step.chassis.get();
    const int from_seat = step.started_aboard && cabin ? passenger_seat( *cabin, person ) : -1;
    if( step.started_aboard || step.mount ) {
        if( !cabin || ( !step.inside() && vehicle_in_motion( *cabin ) ) ||
            ( step.following_aboard && passenger_vehicle( here, actor ) != cabin ) ||
            ( step.started_aboard && from_seat < 0 ) ) {
            retry();
            return;
        }
        if( step.mount ) {
            const int seat = cabin->part_with_feature( *step.mount, VPFLAG_BOARDABLE, true );
            const npc *const assigned = seat >= 0 && seat != from_seat ? cabin->part( seat ).crew() : nullptr;
            if( seat < 0 || !cabin->part( seat ).is_available() ||
                cabin->part( seat ).realtime_part_id != step.part_id ||
                ( assigned && assigned != &person ) ||
                ( seat != from_seat && cabin->part( seat ).has_flag( vp_flag::passenger_flag ) ) ||
                vpart_position( *cabin, seat ).obstacle_at_part() ||
                ( step.inside() ? !cabin_level_reachable( get_map(), *cabin, seat, person.posz() ) :
                  cabin->abs_part_pos( seat ).z() != person.posz() ) ) {
                retry();
                return;
            }
            if( step.inside() ) {
                goal = mount_position( *cabin, seat );
            } else if( cabin->abs_part_pos( cabin->part( seat ) ) != containing_tile( goal ) ) {
                retry();
                return;
            }
        }
    }
    const double dx = goal.x - start.x;
    const double dy = goal.y - start.y;
    const double distance = std::hypot( dx, dy );
    if( distance < position_epsilon ) {
        timing.destination.reset();
        return;
    }

    const int base_cost = step.inside() ? vpart_position( *cabin, from_seat ).get_movecost() :
                          get_map().move_cost( person.pos_bub( get_map() ) );
    const int ground_cost = mount ? person.mounted_move_cost( 50 * base_cost, false ) :
                            person.run_cost( 50 * base_cost, false );
    const double seconds = std::chrono::duration<double>( elapsed ).count();
    const double speed = mount && requires_swimming( get_map(), person.pos_bub( get_map() ), person ) ?
                         human_stride_multiplier * std::max( 1, person.get_speed() ) /
                         std::clamp( person.swim_speed(), 1, 200 ) : human_travel_speed( person, ground_cost );
    const double stride = std::min( { distance, 0.5, speed * seconds } );
    std::optional<world_position> next;
    if( step.inside() ) {
        walk_in_vehicle( get_map(), *cabin, person, stride * dx / distance, stride * dy / distance );
        next = saved_position( person );
        core.set_position( timing.id, *next );
        if( passenger_seat( *cabin, person ) != from_seat ) {
            person.make_footstep_noise();
        }
    } else {
        const npc_walk_collision collision( get_map(), person );
        const auto policy = !step.started_aboard && !step.mount ? stride_policy::avoid_peers :
                            stride_policy::direct;
        next = core.move_actor( timing.id, stride * dx / distance, stride * dy / distance,
                                collision, mount_id, policy );
    }
    if( !next || std::hypot( next->x - start.x, next->y - start.y ) < position_epsilon ) {
        retry();
        return;
    }

    const tripoint_abs_ms tile = containing_tile( *next );
    if( tile != person.pos_abs() ) {
        if( mount && !person.check_mount_will_move( get_map().get_bub( tile ) ) ) {
            core.set_position( timing.id, start );
            core.set_position( mount_id, start );
            retry();
            return;
        }
        const std::array<double, 2> offset{ next->x - tile.x(), next->y - tile.y() };
        person.finish_move_to( get_map(), get_map().get_bub( tile ), offset );
        if( mount ) {
            // Field and trap callbacks can unseat or relocate either member.
            if( !person.is_mounted() || person.mounted_creature != mount || mount->is_dead() ||
                mount->pos_abs() != person.pos_abs() || tile != person.pos_abs() ) {
                core.set_position( mount_id, saved_position( *mount ) );
                core.set_position( timing.id, saved_position( person ) );
                retry();
                return;
            }
            if( mount->has_flag( mon_flag_RIDEABLE_MECH ) ) {
                mount->use_mech_power( 1_kJ );
            }
        }
        if( tile != person.pos_abs() || person.in_vehicle || tile != containing_tile( goal ) ) {
            core.set_position( timing.id, saved_position( person ) );
            timing.destination.reset();
            return;
        }
    }
    save_position( person, *next );
    if( mount ) {
        save_position( *mount, *next );
    }
    if( std::hypot( next->x - goal.x, next->y - goal.y ) < position_epsilon ) {
        timing.destination.reset();
    }
}

void native_player_simulation::set_2d_vehicle_controls( bool enabled )
{
    vehicle_controls_2d = enabled;
}

bool native_player_simulation::start_overmap_walk( const tripoint_abs_omt &destination )
{
    const tripoint_abs_omt source = actor.pos_abs_omt();
    if( !can_start_interaction() || actor.in_vehicle || actor.is_hauling() ||
        actor.get_grab_type() != object_type::NONE || destination.is_invalid() ||
        destination.z() != source.z() || destination == source ||
        overmap_buffer.seen( destination ) == om_vision_level::unseen ) {
        return false;
    }
    auto path = overmap_buffer.get_travel_path( source, destination,
                overmap_path_params::for_player() ).points;
    if( path.size() < 2 || path.back() != source || path.front() != destination ||
        std::any_of( path.begin(), path.end(), [&]( const tripoint_abs_omt &p ) {
        return p.z() != source.z();
    } ) ) {
        return false;
    }
    cancel_local_travel();
    path.pop_back();
    actor.omt_path = std::move( path );
    walking_overmap = true;
    if( !plan_walk_segment() ) {
        cancel_local_travel();
        return false;
    }
    return true;
}

bool native_player_simulation::plan_walk_segment()
{
    if( actor.omt_path.empty() ) {
        return false;
    }
    // Only plan inside the current reality bubble. Keep waypoints absolute across map shifts.
    const auto next = actor.omt_path.back();
    constexpr int radius = 2;
    auto bounds = project_bounds<coords::ms>( next );
    // Keep the entire arrival radius inside the next OMT, even at diagonal crossings.
    bounds.shrink( tripoint( radius, radius, 0 ) );
    const tripoint_abs_ms center = actor.omt_path.size() == 1 ? midpoint( bounds ) :
                                   clamp( midpoint( project_bounds<coords::ms>( actor.pos_abs_omt() ) ), bounds );
    return plan_safe_segment( center, radius );
}

bool native_player_simulation::plan_safe_segment( const tripoint_abs_ms &center, int radius )
{
    if( !here.inbounds( center ) || center.z() != actor.posz() ||
        ( actor.is_mounted() && !current_mount_id( actor ) ) ) {
        return false;
    }
    const auto avoid = actor.get_path_avoid();
    const foot_collision collision( here, actor );
    const bool open_doors = !actor.is_mounted() && actor.get_pathfinding_settings().allow_open_doors;
    const auto blocked = [&]( const tripoint_bub_ms &p ) {
        const auto abs = here.get_abs( p );
        return p.z() != actor.posz() || !here.inbounds( p ) ||
               ( collision.blocks_actor( abs.x(), abs.y(), abs.z() ) &&
                 !( open_doors && walkable_door( here, p ) ) ) ||
               avoid( p ) || owner.is_dangerous_tile( p );
    };
    const auto target = pathfinding_target::radius( here.get_bub( center ), radius );
    const auto route = here.route( actor.pos_bub( here ), target, actor.get_pathfinding_settings(),
                                   blocked );
    if( route.empty() || !target.contains( route.back() ) ||
        std::any_of( route.begin(), route.end(), blocked ) ) {
        return false;
    }
    // The grid pathfinder can cut a corner that the swept rider cannot clear.
    // Insert the free side as a waypoint, or reject a diagonal squeeze.
    const auto mount_id = current_mount_id( actor );
    std::vector<tripoint_abs_ms> segment;
    segment.reserve( route.size() );
    for( size_t i = route.size(); i > 0; --i ) {
        const auto &to = route[i - 1];
        segment.push_back( here.get_abs( to ) );
        if( !mount_id ) {
            continue;
        }
        const auto from = i == 1 ? actor.pos_bub( here ) : route[i - 2];
        if( from.x() != to.x() && from.y() != to.y() ) {
            const tripoint_bub_ms side_x( to.x(), from.y(), to.z() );
            const tripoint_bub_ms side_y( from.x(), to.y(), to.z() );
            const bool blocked_x = blocked( side_x );
            const bool blocked_y = blocked( side_y );
            if( blocked_x && blocked_y ) {
                return false;
            }
            if( blocked_x || blocked_y ) {
                segment.push_back( here.get_abs( blocked_x ? side_y : side_x ) );
            }
        }
    }
    travel_mount_id = mount_id;
    travel_route = std::move( segment );
    remember_route_doors();
    return true;
}

void native_player_simulation::remember_route_doors()
{
    route_doors.clear();
    if( actor.is_mounted() || !actor.get_pathfinding_settings().allow_open_doors ) {
        return;
    }
    for( const auto &target : travel_route ) {
        const auto tile = here.get_bub( target );
        if( walkable_door( here, tile ) ) {
            route_doors.emplace( target, std::make_pair( here.ter( tile ), here.furn( tile ) ) );
        }
    }
}

bool native_player_simulation::start_cabin_travel( const cabin_destination &destination )
{
    cancel_local_travel();
    const int goal = destination.resolve( here, actor );
    if( goal < 0 || !can_start_interaction() || actor.is_hauling() ||
        actor.get_grab_type() != object_type::NONE || actor.is_mounted() ) {
        return false;
    }
    vehicle &veh = *destination.chassis;
    const int current = passenger_seat( veh, actor );
    if( ( current != goal && next_cabin_seat( here, veh, actor, { { 1, goal } }, 0 ) < 0 ) ||
        !ensure_part_identity( veh, current ) ) {
        return false;
    }
    cabin_goal = destination;
    // Start at the current centre so a partial manual stride cannot cut a corner.
    cabin_waypoint = cabin_destination{ destination.chassis, veh.part( current ).mount,
                                        veh.part( current ).realtime_part_id };
    return true;
}

std::optional<world_position> native_player_simulation::next_cabin_waypoint( map &here,
        avatar &actor, const cabin_destination &destination, std::optional<cabin_destination> &cabin_waypoint,
        world_position previous )
{
    const int goal = destination.resolve( here, actor );
    if( goal < 0 || !cabin_waypoint ) {
        return std::nullopt;
    }
    vehicle &veh = *destination.chassis;
    const int current = passenger_seat( veh, actor );
    // An aisle can be removed and replaced between ticks just like the
    // destination seat. Never continue onto a new part at the same mount.
    const int step = cabin_waypoint->resolve( here, actor );
    if( step < 0 ) {
        return std::nullopt;
    }
    const auto target = mount_position( veh, step );
    if( std::hypot( target.x - previous.x, target.y - previous.y ) > 1e-6 ) {
        return target;
    }
    if( current != step || step == goal ) {
        return std::nullopt;
    }
    // Only search again at a mount centre. Between centres, project the same
    // waypoint through the latest vehicle pose on every simulation tick.
    const int next = next_cabin_seat( here, veh, actor, { { 1, goal } }, 0 );
    if( next < 0 || !ensure_part_identity( veh, next ) ) {
        return std::nullopt;
    }
    cabin_waypoint = cabin_destination{ destination.chassis, veh.part( next ).mount,
                                        veh.part( next ).realtime_part_id };
    return mount_position( veh, next );
}

void native_player_simulation::start_local_walk( const tripoint_abs_ms &target )
{
    start_local_travel( target );
    // Interaction approaches use start_local_travel directly and are never replayed.
    if( !travel_route.empty() && !actor.in_vehicle && !actor.is_mounted() &&
        !boarding && !here.veh_at( target ) ) {
        local_walk_target = target;
    }
}

void native_player_simulation::start_local_travel( const tripoint_abs_ms &target, int reach )
{
    cancel_local_travel();
    if( !here.inbounds( target ) || reach < 0 ) {
        return;
    }
    if( actor.is_mounted() ) {
        if( !actor.sees( here, here.get_bub( target ) ) ) {
            add_msg( m_info, _( "You can't see the destination." ) );
        } else if( square_dist( actor.pos_abs(), target ) > reach &&
                   !plan_safe_segment( target, reach ) ) {
            add_msg( m_info, _( "You can't travel there." ) );
        }
        return;
    }
    if( actor.in_vehicle ) {
        const auto current = passenger_vehicle( here, actor );
        const auto destination = here.get_bub( target );
        if( reach == 0 && current && !vehicle_in_motion( *current ) &&
            !actor.controlling_vehicle && target.z() == actor.posz() &&
            square_dist( actor.pos_abs(), target ) == 1 &&
            passenger_exit_clear( here, actor, *current, destination ) ) {
            if( here.veh_at( destination ) ) {
                // A boardable open doorway would otherwise immediately reseat the player.
                here.unboard_passenger( actor, actor.pos_bub( here ) );
                place_disembarked_rider( here, actor, *current, destination );
                core.set_position( actor_id, saved_position( actor ) );
                actor_pose_changed = true;
                return;
            }
            // Walk through the same collision / passenger exit checks as manual movement.
            travel_route.push_back( target );
        }
        return;
    }
    std::optional<boarding_route> boarding_plan;
    // Boarding and riding are independent of the camera's driving controls.
    if( reach == 0 ) {
        const auto seat = here.veh_at( target ).part_with_feature( VPFLAG_BOARDABLE, true );
        if( seat ) {
            vehicle &veh = seat->vehicle();
            if( !can_board_mount( here, veh, seat->part_index(), actor.posz() ) ||
                !ensure_part_identity( veh, seat->part_index() ) ) {
                add_msg( m_info, _( "You can't travel there." ) );
                return;
            }
            boarding_plan = boarding_route{ { veh.get_safe_reference(), seat->part().mount,
                                         seat->part().realtime_part_id }, ground_vehicle_pose( veh ) };
        }
    }
    const auto route = owner.safe_route_to( actor, here.get_bub( target ), reach,
    []( const std::string &message ) {
        add_msg( m_info, message );
    } );
    if( route && std::all_of( route->begin(), route->end(), [&]( const tripoint_bub_ms & p ) {
    return p.z() == actor.posz() && ( here.passable( p ) ||
                                      ( actor.get_pathfinding_settings().allow_open_doors && walkable_door( here, p ) ) );
    } ) ) {
        for( auto it = route->rbegin(); it != route->rend(); ++it ) {
            travel_route.push_back( here.get_abs( *it ) );
        }
        if( !travel_route.empty() ) {
            boarding = boarding_plan;
            remember_route_doors();
        }
    } else if( route ) {
        add_msg( m_info, _( "You can't travel there." ) );
    }
}

void native_player_simulation::start_local_approach( const tripoint_abs_ms &target, int reach,
        const player_activity &job )
{
    const auto *goal = dynamic_cast<const approach_actor *>( job.get_actor() );
    if( !goal || !can_start_interaction() || goal->check( owner, actor, here ) != approach_state::walking ) {
        return;
    }
    start_local_travel( target, reach );
    if( !travel_route.empty() ) {
        approach = std::make_unique<player_activity>( job );
    }
}

void native_player_simulation::check_local_approach()
{
    const auto *goal = dynamic_cast<const approach_actor *>( approach->get_actor() );
    const auto state = goal ? goal->check( owner, actor, here ) : approach_state::invalid;
    if( state == approach_state::arrived ) {
        // Keep only the single-use arrival, even if there are several
        // simulation steps before the next input sample.
        travel_route.clear();
        route_doors.clear();
        boarding.reset();
        approach_ready = true;
    } else if( state == approach_state::invalid || travel_route.empty() ) {
        cancel_local_travel();
    }
}

std::unique_ptr<player_activity> native_player_simulation::take_local_arrival()
{
    if( !approach_ready ) {
        return nullptr;
    }
    check_local_approach();
    auto result = std::move( approach );
    cancel_local_travel();
    return result;
}

bool native_player_simulation::local_travel_active() const
{
    return approach || cabin_goal.has_value() || !travel_route.empty();
}

void native_player_simulation::cancel_local_travel()
{
    approach.reset();
    approach_ready = false;
    if( walking_loot ) {
        walking_loot = false;
        actor.clear_destination_activity();
    }
    boarding.reset();
    local_walk_target.reset();
    route_doors.clear();
    cabin_goal.reset();
    cabin_waypoint.reset();
    travel_route.clear();
    travel_mount_id = 0;
    zone_destination.reset();
    if( walking_overmap ) {
        actor.omt_path.clear();
        walking_overmap = false;
    }
}

void native_player_simulation::set_step_sampler( step_sampler sampler )
{
    sample_step = sampler;
}

std::size_t native_player_simulation::active_monster_count() const
{
    return monsters.size();
}

const std::array<float, 2> &native_player_simulation::player_walk_direction() const
{
    return walk_direction;
}

bool native_player_simulation::valid_encounter( const encounter_request &request ) const
{
    const auto entry = monsters.find( request.source );
    if( entry == monsters.end() ) {
        return false;
    }
    monster &source = *entry->second.actor;
    if( source.realtime_entity_id() != request.source.value || source.type->id != request.type ||
        !here.inbounds( source.pos_abs() ) || !mattack::encounter_valid( request.kind, source, actor ) ) {
        return false;
    }
    if( creatures.find( source.pos_abs() ).get() == &source ) {
        return true;
    }
    std::vector<Creature *> occupants;
    creatures.projected_occupants( source.pos_abs(), occupants );
    return std::find( occupants.begin(), occupants.end(), &source ) != occupants.end();
}

std::optional<native_player_simulation::encounter_request>
native_player_simulation::current_encounter() const
{
    if( encounters.empty() || !valid_encounter( encounters.front() ) ) {
        return std::nullopt;
    }
    return encounters.front();
}

bool native_player_simulation::answer_encounter( std::uint64_t sequence, mattack::response answer )
{
    if( encounters.empty() || encounters.front().sequence != sequence ) {
        return false;
    }
    const encounter_request request = encounters.front();
    encounters.pop_front();
    if( answer == mattack::response::cancel || !valid_encounter( request ) ) {
        return false;
    }
    monster_motion &motion = monsters.at( request.source );
    monster &source = *motion.actor;
    const int actor_before = actor.get_moves();
    const int source_before = source.get_moves();
    const bool resolved = mattack::resolve_encounter( request.kind, answer, source, actor );
    const int spent = std::max( 0, source_before - source.get_moves() );
    source.set_moves( source_before );
    if( spent > 0 ) {
        motion.destination.reset();
        const int speed = std::max( 1, source.get_speed() );
        const auto cost = std::chrono::milliseconds( ( 1000LL * spent + speed - 1 ) / speed );
        source.realtime_next_decision = std::max( source.realtime_next_decision,
                                        core.time().action_time + cost );
    }
    settle_interaction_moves( actor_before, false );
    return resolved;
}

bool native_player_simulation::guest_drop_request( player_id endpoint ) const
{
    return guest_water_request( endpoint ) && guests.at( endpoint ).water.drop;
}

std::uint64_t native_player_simulation::guest_water_request( player_id endpoint ) const
{
    const auto it = guests.find( endpoint );
    if( it == guests.end() ) {
        return 0;
    }
    const auto &water = it->second.water;
    return water.target && !water.accepted && water.origin == it->second.body->pos_abs() &&
           core.time().action_time < water.until ? water.serial : 0;
}

void native_player_simulation::answer_guest_water( player_id endpoint, std::uint64_t serial,
        bool accept )
{
    if( !serial || guest_water_request( endpoint ) != serial ) {
        return;
    }
    auto &water = guests.at( endpoint ).water;
    water.accepted = accept;
    water.declined = !accept;
    if( !accept ) {
        if( water.drop ) {
            guests.at( endpoint ).stop_travel();
        }
        water.target.reset();
    }
    water.until = core.time().action_time + std::chrono::seconds( 2 );
}

std::optional<tripoint_abs_ms> native_player_simulation::take_water_request()
{
    return std::exchange( water_request, std::nullopt );
}

void native_player_simulation::answer_water_request( const tripoint_abs_ms &target, bool accepted )
{
    declined_water = !accepted;
    water_entry = accepted ? std::make_optional( target ) : std::nullopt;
    water_entry_expires = core.time().action_time + std::chrono::seconds( 2 );
}

// The native actor spends half a second per heading step. Never use calendar
// or work time for this: changing the length of a day cannot change a flight.
bool native_player_simulation::guest_glide( avatar &who, map &area, const tripoint_abs_ms &target )
{
    const auto it = std::find_if( guests.begin(), guests.end(), [&]( const auto &entry ) {
        return entry.second.body == &who;
    } );
    if( it == guests.end() || !area.inbounds( target ) || !area.inbounds( who.pos_abs() ) ||
        target.z() != who.posz() || square_dist( who.pos_abs(), target ) != 1 ||
        who.activity || who.is_dead_state() || who.in_sleep_state() || who.is_underwater() ||
        who.in_vehicle || who.is_mounted() || who.is_hauling() || who.is_blind() ||
        who.get_grab_type() != object_type::NONE || who.has_flag( cannot_move ) ||
        who.has_destination() || !offers_glide( who ) ) {
        return false;
    }
    auto &remote = it->second;
    const auto tile = area.get_bub( target );
    if( worker_for( remote.entity.value ) != &who || core.time().action_time < remote.move_ready ||
        area.is_open_air( who.pos_bub( area ) ) || !area.is_open_air( tile ) ||
        !area.passable( tile ) || area.veh_at( tile ) || creatures.creature_at( target ) ||
        guest_at( target ) || actor.pos_abs() == target || !who.can_fly() ) {
        return false;
    }
    remote.stop_travel();
    launch_glide( who, area, tile, true );
    return who.activity.id() == glide_activity;
}

bool native_player_simulation::descend_guest( avatar &who, entity_id id, world_position next,
        bool falling )
{
    static const efftype_id gliding( "gliding" );
    const int start = next.z;
    while( next.z > -OVERMAP_DEPTH ) {
        --next.z;
        const auto target = containing_tile( next );
        auto lease = region_for( here, target );
        map &lower = lease ? *lease : here;
        const swap_map scope( lower );
        const auto tile = lower.get_bub( target );
        if( !lower.inbounds( tile ) || glide_collision( lower ).obstruction( next ) ||
            creatures.creature_at( target ) || guest_at( target ) || actor.pos_abs() == target ) {
            return false;
        }
        const bool landed = falling ? guest_floor( lower, tile ) ||
                            lower.has_flag( ter_furn_flag::TFLAG_SWIMMABLE, tile ) : !lower.is_open_air( tile );
        if( falling && !landed ) {
            continue;
        }
        if( !core.set_position( id, next ) ) {
            return false;
        }
        who.setpos( target, false );
        save_position( who, next );
        lower.invalidate_visibility_cache();
        if( falling ) {
            apply_fall_impact( lower, who, tile, start - next.z );
            if( !who.is_dead_state() && who.pos_abs() == target ) {
                lower.creature_on_trap( who );
            }
            core.set_position( id, saved_position( who ) );
        } else if( landed ) {
            who.activity = player_activity();
            who.remove_effect( gliding );
            who.add_msg_if_player( m_good, _( "You come to a gentle landing." ) );
            get_event_bus().send<event_type::character_finished_activity>( who.getID(), glide_activity, false );
            lower.creature_on_trap( who );
            core.set_position( id, saved_position( who ) );
        } else {
            who.activity.placement = target;
        }
        return true;
    }
    return false;
}

void native_player_simulation::update_glide( avatar &who, map &area, entity_id moving,
        std::chrono::milliseconds elapsed )
{
    static const efftype_id gliding( "gliding" );
    static const efftype_id stunned( "stunned" );
    static const species_id zombie( "ZOMBIE" );
    constexpr int step_ms = 500;
    const auto *flight = dynamic_cast<const glide_activity_actor *>( who.activity.get_actor() );
    const bool local = &who == &actor;
    const bool has_actor = flight != nullptr;
    const auto stop = [&]( bool landed ) {
        if( landed ) {
            who.activity = player_activity();
            who.remove_effect( gliding );
            who.add_msg_if_player( m_good, _( "You come to a gentle landing." ) );
            get_event_bus().send<event_type::character_finished_activity>( who.getID(), glide_activity, false );
            area.creature_on_trap( who );
        } else if( !local ) {
            // Native gravity moves the active camera. Resolve this body only.
            who.activity = player_activity();
            who.remove_effect( gliding );
            if( !who.is_dead_state() && area.is_open_air( who.pos_bub( area ) ) ) {
                descend_guest( who, moving, saved_position( who ), true );
            }
        } else {
            who.cancel_activity(); // The actor removes gliding before applying native gravity.
            if( !has_actor ) {
                who.remove_effect( gliding );
                who.gravity_check();
            }
        }
        core.set_position( moving, saved_position( who ) );
    };
    const auto &work = who.activity;
    if( !flight || !who.has_effect( gliding ) || who.is_dead_state() ||
        who.in_sleep_state() || who.in_vehicle || who.is_mounted() ||
        ( local && !area.supports_zlevels() ) || work.placement != who.pos_abs() || work.values.size() != 1 ||
        flight->heading() == tripoint_rel_ms::zero || flight->tiles_per_level() <= 0 ||
        flight->tiles_per_level() > std::numeric_limits<int>::max() / step_ms ||
        work.values[0] < -step_ms || work.values[0] >= flight->tiles_per_level() * step_ms ||
        ( work.values[0] < 0 && ( work.coords.size() != 1 || !area.inbounds( work.coords.front() ) ||
                                  square_dist( work.coords.front(), work.placement ) > 1 ||
                                  work.coords.front().z() != who.posz() ||
                                  !area.is_open_air( area.get_bub( work.coords.front() ) ) ) ) ) {
        stop( false );
        return;
    }
    const auto direction = flight->heading();
    const int period = flight->tiles_per_level() * step_ms;
    const glide_collision terrain( area );
    std::vector<Creature *> occupants;
    const auto obstacle = [&]( world_position position ) -> Creature * {
        const auto tile = containing_tile( position );
        for( const auto &nearby : area.points_in_radius( area.get_bub( tile ), 1, 0 ) ) {
            creatures.projected_occupants( area.get_abs( nearby ), occupants );
            for( Creature *other : occupants ) {
                if( other != &who && actors_overlap( position, saved_position( *other ) ) ) {
                    return other;
                }
            }
        }
        return nullptr;
    };
    while( elapsed.count() > 0 && who.activity.get_actor() == flight ) {
        int &clock = who.activity.values[0];
        const bool launching = clock < 0;
        if( !launching && !area.is_open_air( who.pos_bub( area ) ) ) {
            stop( true );
            return;
        }
        // can_fly can attempt an escape. Preserve its native frequency.
        if( who.has_effect( stunned ) || ( clock % step_ms == 0 && !who.can_fly() ) ) {
            stop( false );
            return;
        }
        const auto start = core.position_of( moving ).value();
        const int until_boundary = launching ? -clock : step_ms - clock % step_ms;
        const int ms = static_cast<int>( std::min( { elapsed.count(),
                           fixed_step_scheduler::step_duration.count(),
                           static_cast<std::chrono::milliseconds::rep>( until_boundary ) } ) );
        const auto aim = launching ? tile_center( work.coords.front() ) :
                         world_position{ start.x + direction.x(), start.y + direction.y(), start.z };
        const double fraction = static_cast<double>( ms ) / ( launching ? -clock : step_ms );
        const double dx = ( aim.x - start.x ) * fraction;
        const double dy = ( aim.y - start.y ) * fraction;
        if( launching && std::max( std::abs( dx ), std::abs( dy ) ) > 1.5 * ms / step_ms + 1e-6 ) {
            stop( false ); // A stale takeoff target must not pull the player across the map.
            return;
        }
        const world_position intended{ start.x + dx, start.y + dy, start.z };
        auto next = core.move_actor( moving, dx, dy, terrain );
        if( !next || std::hypot( next->x - intended.x, next->y - intended.y ) > 1e-6 ) {
            // An airborne actor cannot slide along a wall like a walker.
            core.set_position( moving, start );
            const auto solid = terrain.obstruction( intended );
            auto *other = solid ? nullptr : obstacle( intended );
            if( !other || launching ) {
                if( other || ( solid && area.inbounds( *solid ) ) ) {
                    who.add_msg_if_player( m_bad, _( "You collide with %s, bringing an abrupt halt to your glide." ),
                                             other ? other->disp_name() : area.name( area.get_bub( *solid ) ) );
                } else {
                    who.add_msg_if_player( m_bad, _( "You can't glide in your current state" ) );
                }
                stop( false );
                return;
            }
            const bool large = other->get_size() >= creature_size::medium &&
                               who.get_size() >= creature_size::medium;
            const std::string id = std::to_string( other->realtime_entity_id() );
            const bool first = work.get_str_value( 0 ) != id;
            const bool evade = !large || !first ||
                               ( who.dodge_check( 15, true ) &&
                                 ( other->in_species( zombie ) || other->dodge_check( 15, true ) ) );
            next.reset();
            if( evade ) {
                // Pick the shorter way around the creature. Spend the same
                // distance and time moving sideways, never phase through it.
                const auto peer = saved_position( *other );
                const double side = ( start.y - peer.y ) * dx - ( start.x - peer.x ) * dy;
                const double prefer = side < 0.0 ? -1.0 : 1.0;
                for( const double sign : { prefer, -prefer } ) {
                    next = core.move_actor( moving, -sign * dy, sign * dx, terrain );
                    if( next && std::hypot( next->x - start.x, next->y - start.y ) > 1e-6 ) {
                        break;
                    }
                    core.set_position( moving, start );
                    next.reset();
                }
            }
            if( !next ) {
                who.add_msg_if_player( m_bad, _( "You collide with %s, bringing an abrupt halt to your glide." ),
                                         other->disp_name() );
                if( large && other->get_size() < creature_size::huge ) {
                    other->add_effect( efftype_id( "downed" ), 2_turns, false );
                }
                stop( false );
                return;
            }
            if( first && large ) {
                who.add_msg_if_player( m_good, _( "You deftly maneuver around %s." ), other->disp_name() );
            }
            who.activity.str_values = { id };
        } else {
            who.activity.str_values.clear();
        }
        clock += ms;
        elapsed -= std::chrono::milliseconds( ms );
        if( launching && clock == 0 ) {
            who.activity.coords.clear();
        }
        const auto previous = who.pos_abs();
        auto tile = containing_tile( *next );
        const bool descending = clock == period && area.is_open_air( area.get_bub( tile ) );
        if( descending && !local ) {
            // A remote map may hold only one floor. Rebind on the next step.
            clock = 0;
            if( !descend_guest( who, moving, *next, false ) ) {
                core.set_position( moving, start );
                stop( false );
            }
            return;
        }
        if( descending ) {
            const auto below = tile + tripoint_rel_ms::below;
            world_position lower = *next;
            --lower.z;
            if( !area.inbounds( below ) || !area.valid_move( area.get_bub( tile ), area.get_bub( below ),
                    false, true ) || terrain.obstruction( lower ) || obstacle( lower ) ) {
                core.set_position( moving, start );
                stop( false );
                return;
            }
            clock = 0;
            *next = lower;
            core.set_position( moving, lower );
        }
        if( tile != previous ) {
            who.move_to( tile );
        }
        if( descending ) {
            owner.vertical_shift( next->z );
            tile = containing_tile( *next );
        }
        save_position( who, *next );
        if( local && tile != previous ) {
            owner.update_map( who, descending );
            area.invalidate_visibility_cache();
            cata_event_dispatch::avatar_moves( previous, who, area );
        }
        if( who.activity.get_actor() != flight || who.pos_abs() != tile ) {
            core.set_position( moving, saved_position( who ) );
            return;
        }
        who.activity.placement = tile;
        if( who.activity.values[0] >= 0 && !area.is_open_air( who.pos_bub( area ) ) ) {
            stop( true );
            return;
        }
    }
}

void native_player_simulation::update_player( std::chrono::milliseconds elapsed, vehicle *driven,
        std::chrono::milliseconds work_elapsed )
{
    walk_direction = {};
    const tripoint_abs_ms previous_tile = actor.pos_abs();
    world_position previous = core.position_of( actor_id ).value();
    // Follow authoritative teleports, knockback, and falls from native systems.
    if( containing_tile( previous ) != previous_tile ) {
        cancel_local_travel();
        // Native setpos already centres ordinary moves. A rigid transfer (elevator)
        // can explicitly restore the passenger's offset after changing floors.
        previous = saved_position( actor );
        core.set_position( actor_id, previous );
    }
    const player_state input = core.player_input( player ).value();
    if( local_saddle.held( actor, input.movement, elapsed ) ) {
        return;
    }
    double move_x = input.movement.x;
    double move_y = input.movement.y;
    double heading = input.movement.heading_degrees;
    if( move_x != 0 || move_y != 0 || actor.activity ||
        actor.is_dead_state() || actor.in_sleep_state() ||
        ( !travel_route.empty() && ( actor.is_mounted() != ( travel_mount_id != 0 ) ||
                                     travel_mount_id != current_mount_id( actor ) ) ) ||
        actor.is_hauling() || actor.get_grab_type() != object_type::NONE ) {
        cancel_local_travel();
    }
    if( actor.activity.id() == glide_activity ) {
        update_glide( actor, here, actor_id, elapsed );
        return;
    }
    if( approach ) {
        check_local_approach();
        if( approach_ready ) {
            return;
        }
    }
    if( walking_loot && !valid_loot_walk( actor.destination_activity_view(), actor, here ) ) {
        cancel_local_travel();
        add_msg( m_info, _( "You can't do that right now." ) );
        return;
    }
    if( zone_destination && !valid_zone_walk( zone_destination->job, actor, here,
            zone_destination->site, zone_destination->fertilizer, zone_destination->blueprint,
            zone_destination->vehicle_id, zone_destination->part_id ) ) {
        cancel_local_travel();
    }
    if( boarding ) {
        vehicle *veh = boarding->destination.chassis.get();
        const auto &pose = boarding->pose;
        if( !veh || vehicle_in_motion( *veh ) || travel_route.empty() ||
            !here.inbounds( travel_route.front() ) ) {
            cancel_local_travel();
            return;
        }
        const auto now = ground_vehicle_pose( *veh );
        const auto seat = here.veh_at( travel_route.front() ).part_with_feature( VPFLAG_BOARDABLE, true );
        if( now.x != pose.x || now.y != pose.y || now.heading != pose.heading ||
            !seat || &seat->vehicle() != veh || seat->part().mount != boarding->destination.mount ||
            seat->part().realtime_part_id != boarding->destination.part_id ||
            ( !actor.in_vehicle && !can_board_mount( here, *veh, seat->part_index(), actor.posz() ) ) ) {
            cancel_local_travel();
            return;
        }
        if( !actor.in_vehicle && here.inbounds( travel_route.back() ) ) {
            const auto entry = here.veh_at( travel_route.back() ).part_with_feature( VPFLAG_BOARDABLE, true );
            if( entry && &entry->vehicle() != veh ) {
                cancel_local_travel();
                return;
            }
        }
        if( actor.in_vehicle ) {
            // Entering a boardable aisle must not discard the selected seat.
            // Copy before start_cabin_travel clears the old map route.
            const auto destination = boarding->destination;
            if( !start_cabin_travel( destination ) ) {
                add_msg( m_info, _( "You can't travel there." ) );
                return;
            }
        }
    }
    if( actor.in_vehicle && !travel_route.empty() ) {
        // Revalidate a passenger's single-step exit until they cross the tile boundary.
        const auto chassis = passenger_vehicle( here, actor );
        if( walking_overmap || travel_route.size() != 1 || actor.controlling_vehicle ||
            !chassis || vehicle_in_motion( *chassis ) || !here.inbounds( travel_route.back() ) ||
            here.veh_at( here.get_bub( travel_route.back() ) ) ||
            !passenger_exit_clear( here, actor, *chassis, here.get_bub( travel_route.back() ) ) ) {
            cancel_local_travel();
        }
    }
    double waypoint_distance = std::numeric_limits<double>::infinity();
    if( cabin_goal ) {
        const auto waypoint = next_cabin_waypoint( here, actor, *cabin_goal, cabin_waypoint, previous );
        if( !waypoint ) {
            cancel_local_travel();
            return;
        }
        move_x = waypoint->x - previous.x;
        move_y = waypoint->y - previous.y;
        waypoint_distance = std::hypot( move_x, move_y );
        heading = 0;
    }
    while( !travel_route.empty() ) {
        const world_position waypoint = tile_center( travel_route.back() );
        if( waypoint.z != previous.z || !here.inbounds( travel_route.back() ) ||
            square_dist( previous_tile, travel_route.back() ) > 1 ) {
            cancel_local_travel();
            return;
        }
        move_x = waypoint.x - previous.x;
        move_y = waypoint.y - previous.y;
        heading = 0;
        waypoint_distance = std::hypot( move_x, move_y );
        if( waypoint_distance >= 1e-7 ) {
            if( travel_route.back() != previous_tile &&
                ( ( travel_mount_id && !mounted_travel_tile( here, actor, travel_route.back() ) ) ||
                  ( ( walking_overmap || zone_destination || walking_loot || travel_mount_id ) &&
                    owner.is_dangerous_tile( here.get_bub( travel_route.back() ) ) ) ) ) {
                cancel_local_travel();
                add_msg( m_info, _( "You can't travel there." ) );
                return;
            }
            break;
        }
        travel_route.pop_back();
        if( travel_route.empty() && approach ) {
            check_local_approach();
            return;
        }
        if( travel_route.empty() && walking_loot ) {
            const auto pending = actor.get_destination_activity();
            cancel_local_travel();
            if( is_loot_job( pending.id() ) && pending.get_str_value( 1 ) == "live_loot" ) {
                actor.activity = pending;
            }
            return;
        }
        if( travel_route.empty() && zone_destination ) {
            player_activity job( zone_destination->job );
            if( job.id() == fertilize_activity ) {
                job.str_values = { zone_destination->fertilizer };
            }
            zone_destination.reset();
            actor.assign_activity( job );
            return;
        }
        if( travel_route.empty() && walking_overmap ) {
            if( actor.omt_path.empty() || actor.omt_path.back() != actor.pos_abs_omt() ) {
                cancel_local_travel();
                return;
            }
            actor.omt_path.pop_back();
            if( actor.omt_path.empty() ) {
                cancel_local_travel();
                add_msg( m_info, _( "You have reached your destination." ) );
                return;
            }
            if( !plan_walk_segment() ) {
                cancel_local_travel();
                add_msg( m_info, _( "You cannot reach that destination." ) );
                return;
            }
        } else if( travel_route.empty() ) {
            local_walk_target.reset();
            travel_mount_id = 0;
            return;
        }
    }
    if( actor.in_vehicle && actor.controlling_vehicle && !actor.is_dead_state() &&
        !actor.in_sleep_state() && !actor.activity ) {
        const auto &mode = requested_stance( input.movement.stance );
        if( actor.current_movement_mode() != mode && actor.can_switch_to( mode ) ) {
            actor.set_movement_mode( mode );
        }
    }
    if( vehicle_controls_2d && actor.in_vehicle && actor.controlling_vehicle &&
        !actor.is_dead_state() ) {
        if( driven ) {
            if( step_vehicle( actor, here, *driven, input.movement, elapsed ) ) {
                core.set_position( actor_id, saved_position( actor ) );
            }
        }
        return;
    }
    vehicle *const cabin = passenger_vehicle( here, actor );
    bool cabin_step = cabin && ( cabin_goal || vehicle_in_motion( *cabin ) );
    if( actor.is_dead_state() || actor.in_sleep_state() || actor.controlling_vehicle ||
        ( actor.in_vehicle && !cabin ) ||
        activity_move_credit < 0 ||
        ( actor.activity && actor.activity.id() != furniture_activity && actor.activity.id() != casting_activity &&
          ( actor.activity.id() != reload_activity || actor.is_hauling() ||
            actor.get_grab_type() != object_type::NONE ) ) ) {
        return;
    }
    const auto mount = actor.is_mounted() ? actor.mounted_creature : nullptr;
    entity_id mount_id;
    if( mount ) {
        const auto entry = monster_entries.find( mount.get() );
        if( entry == monster_entries.end() || mount->is_dead() || mount->pos_abs() != previous_tile ||
            mount->mounted_player != &actor || !mount->has_effect( ridden ) ||
            mount->get_speed() <= 0 || actor.in_vehicle ) {
            cancel_local_travel();
            return;
        }
        mount_id = entry->second->second.id;
        if( !( core.position_of( mount_id ).value() == previous ) ) {
            core.set_position( mount_id, previous );
        }
    }
    const bool cart = actor.get_grab_type() == object_type::VEHICLE;
    const bool furniture_step = ( !cart && actor.get_grab_type() != object_type::NONE ) ||
                                actor.activity.id() == furniture_activity;
    if( furniture_step ) {
        const double yaw = std::remainder( heading, 360.0 ) * pi / 180.0;
        double dx = move_x * std::cos( yaw ) - move_y * std::sin( yaw );
        double dy = move_x * std::sin( yaw ) + move_y * std::cos( yaw );
        if( !furniture_step_for( owner, here, actor, previous, dx, dy, core.time().action_time,
                                 next_escape_attempt, activity_move_credit, work_elapsed ) ) {
            return;
        }
        move_x = dx;
        move_y = dy;
        heading = 0;
        waypoint_distance = std::hypot( dx, dy );
    }
    const move_mode_id &desired = mount && input.movement.stance != movement_stance::run ?
                                  walk_mode : requested_stance( input.movement.stance );
    const move_mode_id &available = actor.can_switch_to( desired ) &&
                                    !( actor.activity && desired == run_mode ) ? desired : walk_mode;
    if( actor.current_movement_mode() != available ) {
        actor.set_movement_mode( available );
    }

    const double norm = std::hypot( move_x, move_y );
    if( norm == 0.0 ) {
        declined_water = false;
    }
    if( core.time().action_time >= water_entry_expires || actor.activity ) {
        water_entry.reset();
    }
    if( norm == 0.0 || actor.has_flag( cannot_move ) ||
        core.time().action_time < next_escape_attempt ) {
        return;
    }
    const int speed = std::max( 1, actor.get_speed() );
    if( mount && mount->has_flag( mon_flag_RIDEABLE_MECH ) &&
        ( !mount->battery_item || mount->battery_item->ammo_remaining() <= 0 ) ) {
        cancel_local_travel();
        add_msg( m_bad, _( "Your %s refuses to move as its batteries have been drained." ),
                 mount->get_name() );
        next_escape_attempt = core.time().action_time + std::chrono::seconds( 1 );
        return;
    }
    if( mount && !mount->move_effects( false ) ) {
        cancel_local_travel();
        add_msg( m_bad, _( "You cannot move as your %s isn't able to move." ), mount->get_name() );
        next_escape_attempt = core.time().action_time +
                              std::chrono::milliseconds( 100000 / std::max( 1, mount->get_speed() ) );
        return;
    }
    if( !player_move_effects( actor ) ) {
        cancel_local_travel();
        // A failed escape consumes a base action's time.
        next_escape_attempt = core.time().action_time + std::chrono::milliseconds( 100000 / speed );
        return;
    }

    const double angle = std::remainder( heading, 360.0 ) * pi / 180.0;
    const double unit_x = ( move_x * std::cos( angle ) - move_y * std::sin( angle ) ) / norm;
    const double unit_y = ( move_x * std::sin( angle ) + move_y * std::cos( angle ) ) / norm;
    const tripoint_bub_ms current = here.get_bub( previous_tile );
    if( cabin && !cabin_step && travel_route.empty() ) {
        if( dismount_cycle( here, actor, *cabin, unit_x, unit_y ) ) {
            core.set_position( actor_id, saved_position( actor ) );
            owner.update_map( actor );
            actor_pose_changed = true;
            return;
        }
        cabin_step = cabin_stride( *cabin, actor, unit_x, unit_y );
    }
    const int base_cost = 50 * ( cabin_step ?
                                 vpart_position( *cabin, passenger_seat( *cabin, actor ) ).get_movecost() :
                                 here.move_cost( current ) );
    const bool swimming = !cabin && swimming_tile( here, current, actor );
    const int land_cost = mount ? actor.mounted_move_cost( base_cost, false ) :
                          actor.run_cost( base_cost, false );
    const int movement_cost = std::max( 1, swimming ? std::min( actor.swim_speed(), 200 ) : land_cost );
    const double travel_speed = swimming ? grip_speed( actor ) * human_stride_multiplier * speed / movement_cost :
                                human_travel_speed( actor, movement_cost );
    const double seconds = std::chrono::duration<double>( elapsed ).count();
    const double distance = std::min( { 0.5, waypoint_distance,
                                       travel_speed * seconds } );
    std::optional<world_position> next;
    if( !travel_route.empty() && !route_doors.empty() ) {
        const auto target = travel_route.back();
        const auto door = route_doors.find( target );
        if( door != route_doors.end() ) {
            const auto tile = here.get_bub( target );
            if( owner.is_dangerous_tile( tile ) || here.veh_at( tile ) ) {
                cancel_local_travel();
                return;
            }
            if( !here.passable( tile ) ) {
                if( door->second != std::make_pair( here.ter( tile ), here.furn( tile ) ) ||
                    !walkable_door( here, tile ) || !actor.get_pathfinding_settings().allow_open_doors ) {
                    cancel_local_travel();
                    return;
                }
                if( can_reach_door( actor, here, target ) ) {
                    start_door_interaction( actor, here, target );
                    complete_instant_activity();
                    if( !here.passable( tile ) || owner.is_dangerous_tile( tile ) ) {
                        cancel_local_travel();
                        return;
                    }
                }
            }
            if( here.passable( tile ) ) {
                route_doors.erase( door );
            }
        }
    }
    if( cabin_step ) {
        walk_in_vehicle( here, *cabin, actor, unit_x * distance, unit_y * distance );
        if( actor.posz() != previous.z ) {
            // project_rider has already moved the passenger. Match the map
            // transition used by displace_vehicle without moving twice.
            owner.vertical_shift( actor.posz() );
            owner.vertical_notes( previous.z, actor.posz() );
            owner.update_map( actor, true );
            here.invalidate_visibility_cache();
        }
        next = saved_position( actor );
        core.set_position( actor_id, *next );
    } else if( travel_route.empty() && !actor.activity && !swimming &&
               walk_onto_vehicle( here, actor, unit_x * distance, unit_y * distance ) ) {
        local_saddle.boarded( here, actor, input.movement );
        cabin_step = true;
        next = saved_position( actor );
        core.set_position( actor_id, *next );
    } else {
        const foot_collision collision( here, actor, travel_route.empty() && !actor.activity );
        next = core.move_actor( actor_id, unit_x * distance, unit_y * distance, collision, mount_id );
    }
    if( !next ) {
        if( furniture_step ) {
            actor.cancel_activity();
        }
        return;
    }

    tripoint_abs_ms tile = containing_tile( *next );
    const auto reject_step = [&]() {
        core.set_position( actor_id, previous );
        if( mount ) {
            core.set_position( mount_id, previous );
        }
    };
    if( cart && !( *next == previous ) && !cart_step( here, actor, previous, *next ) ) {
        reject_step();
        return;
    }
    if( !cabin_step && tile != previous_tile ) {
        if( const int dz = ramp_step( here, tile ) ) {
            next->z += dz;
            tile = containing_tile( *next );
            cancel_local_travel();
            if( furniture_step || !ramp_landing_clear( here, actor, *next ) ||
                !core.set_position( actor_id, *next ) ||
                ( mount && !core.set_position( mount_id, *next ) ) ) {
                reject_step();
                return;
            }
        }
    }
    if( mount && tile != previous_tile ) {
        const bool drained = mount->has_flag( mon_flag_RIDEABLE_MECH ) && !mount->check_mech_powered();
        if( drained || !actor.check_mount_will_move( here.get_bub( tile ) ) ) {
            if( drained ) {
                add_msg( m_bad, _( "Your %s refuses to move as its batteries have been drained." ),
                         mount->get_name() );
            }
            reject_step();
            cancel_local_travel();
            next_escape_attempt = core.time().action_time + std::chrono::milliseconds( drained ? 1000 : 200 );
            return;
        }
    }
    const bool swim_step = tile != previous_tile && !cabin_step &&
                           swimming_tile( here, here.get_bub( tile ), actor );
    const bool drop = !cabin_step && tile != previous_tile && tile.z() == previous_tile.z() &&
                      open_drop( here, here.get_bub( tile ) );
    if( ( drop || ( swim_step && !swimming ) ) && water_entry != tile ) {
        reject_step();
        if( !declined_water && !water_request && travel_route.empty() && can_start_interaction() ) {
            water_request = tile;
        }
        return;
    }
    const double traveled = std::hypot( next->x - previous.x, next->y - previous.y );
    if( furniture_step && traveled < 1e-7 ) {
        actor.cancel_activity();
        return;
    }
    if( local_travel_active() && traveled < 1e-7 ) {
        cancel_local_travel();
        add_msg( m_info, _( "You can't travel there." ) );
    }
    const bool footstep_due = advance_stride( actor, swimming || swim_step ? 0.0 : traveled,
                              movement_cost, !!mount, distance_since_footstep, stamina_effort );

    if( tile != previous_tile && !cabin_step ) {
        water_entry.reset();
        water_request.reset();
        if( swim_step ) {
            // Native swimming owns stamina, immersion, practice and the movement event.
            const int moves = actor.get_moves();
            avatar_action::swim( here, actor, here.get_bub( tile ) );
            actor.set_moves( moves );
            if( mount && actor.is_mounted() && actor.pos_abs() == tile && mount->pos_abs() != tile ) {
                mount->setpos( here, here.get_bub( tile ) );
                mount->process_triggers();
                here.creature_in_field( *mount );
            }
            // Swimming bypasses place_player. Check only on an accepted tile crossing,
            // using the actual entrant even when another creature shares the tile.
            if( actor.pos_abs() == tile && !actor.is_dead_state() ) {
                actor.search_surroundings();
                if( !mount ) {
                    here.creature_on_trap( actor );
                } else if( actor.mounted_creature == mount && !mount->is_dead() &&
                           mount->pos_abs() == tile ) {
                    here.creature_on_trap( *mount );
                }
            }
        } else {
            owner.place_player( here.get_bub( tile ), true );
            if( !cabin && actor.in_vehicle ) {
                local_saddle.boarded( here, actor, input.movement );
            }
        }
        if( actor.pos_abs() != previous_tile ) {
            if( !swim_step ) {
                if( swimming && actor.pos_abs() == tile ) {
                    actor.set_underwater( false );
                }
                cata_event_dispatch::avatar_moves( previous_tile, actor, here );
            }
            owner.on_move_effects();
        }
        // Native trap and gravity handlers can reject the placement or relocate the avatar.
        if( actor.pos_abs() != tile ) {
            if( furniture_step && actor.activity.id() == furniture_activity ) {
                actor.cancel_activity();
            }
            if( actor.is_hauling() && actor.pos_abs() != previous_tile ) {
                actor.stop_hauling();
            }
            cancel_local_travel();
            const auto landing = actor.pos_abs() == previous_tile ? previous : saved_position( actor );
            core.set_position( actor_id, landing );
            if( mount ) {
                const bool paired = actor.is_mounted() && actor.mounted_creature == mount &&
                                    mount->pos_abs() == actor.pos_abs();
                core.set_position( mount_id, paired ? landing : saved_position( *mount ) );
            }
            return;
        }
        if( !travel_route.empty() && ( actor.is_dead_state() || actor.has_movement_impairing_effect() ||
                                       ( mount && ( mount->is_dead() || actor.mounted_creature != mount ||
                                                    mount->has_movement_impairing_effect() ) ) ) ) {
            cancel_local_travel();
        }
        if( mount && !swim_step && actor.mounted_creature == mount && !mount->is_dead() &&
            mount->has_flag( mon_flag_RIDEABLE_MECH ) ) {
            mount->use_mech_power( actor.current_movement_mode()->mech_power_use() );
        }
        if( actor.is_hauling() ) {
            // Placement can shift the map bubble or trigger a trap. Only haul after a
            // successful crossing, using the old absolute tile in the new bubble.
            if( swim_step || actor.in_vehicle || actor.activity || actor.is_dead_state() ||
                actor.in_sleep_state() || !here.inbounds( previous_tile ) ) {
                actor.stop_hauling();
            } else {
                owner.start_hauling( here.get_bub( previous_tile ) );
            }
        }
        if( !actor.has_flag( no_scent ) ) {
            scent.set( actor.pos_bub( here ), actor.scent, actor.get_type_of_scent() );
        }
    }
    if( footstep_due ) {
        save_position( actor, *next );
        actor.make_footstep_noise();
    }
    if( traveled > 1e-7 ) {
        const double dx = next->x - previous.x;
        const double dy = next->y - previous.y;
        walk_direction = { static_cast<float>( dx / traveled ), static_cast<float>( dy / traveled ) };
        // Continuous motion bypasses avatar_action::move, which normally updates
        // the 2D sprite and its overlays. Use the resolved displacement even
        // before crossing a tile, and keep the previous facing on vertical steps.
        const double screen_dx = owner.is_tileset_isometric() ? dx + dy : dx;
        if( std::abs( screen_dx ) > 1e-7 ) {
            actor.facing = screen_dx < 0.0 ? FacingDirection::LEFT : FacingDirection::RIGHT;
        }
    }
}

void native_player_simulation::update_activity( const combat_intent &input,
        std::chrono::milliseconds game_elapsed, std::chrono::milliseconds work_elapsed,
        std::chrono::milliseconds elapsed )
{
    if( actor.activity.id() != craft_activity && actor.activity.id() != build_activity &&
        !is_realtime_disassembly( actor.activity ) ) {
        craft_elapsed = std::chrono::milliseconds::zero();
    }
    if( actor.activity.id() == scripted_surgery || actor.activity.id() == operation_activity ) {
        // Already advanced with sleep, including when the patient is unconscious.
        activity_move_credit = 0;
        return;
    }
    if( input.cancel_pressed && actor.get_effect_dur( sleeping ) > 0_turns ) {
        if( !actor.has_effect( narcosis ) ) {
            actor.wake_up();
        }
        return;
    }
    if( input.cancel_pressed && !actor.activity && actor.get_grab_type() != object_type::NONE ) {
        actor.grab( object_type::NONE );
        return;
    }
    const auto movement = core.player_input( player ).value().movement;
    if( actor.activity.id() == glide_activity ) {
        // Flight is a motion, not a calendar activity. The native actor is
        // uninterruptible by keyboard, including the normal walking bindings.
        activity_move_credit = std::min<std::int64_t>( activity_move_credit, 0 );
        return;
    }
    if( actor.activity.id() == autodrive_activity ) {
        // Steering, propulsion and braking consume the vehicle's sole physics step.
        // Any driver input takes over immediately, including a brake-only command.
        if( input.cancel_pressed || movement.x || movement.y || movement.brake ||
            !vehicle_controls_2d || actor.is_dead_state() || actor.in_sleep_state() ||
            !driven_vehicle( here, actor ) ) {
            actor.cancel_activity();
        }
        activity_move_credit = std::min<std::int64_t>( activity_move_credit, 0 );
        return;
    }
    const bool moving_to_interrupt = actor.activity && !actor.in_sleep_state() &&
                                     !instant_driver_start( actor ) &&
                                     actor.activity.id() != reload_activity && actor.activity.id() != casting_activity &&
                                     actor.activity.id() != furniture_activity &&
                                     !( actor.activity.id() == move_items_activity &&
                                        actor.activity.get_str_value( 0 ) == "realtime_haul" ) &&
                                     ( movement.x != 0 || movement.y != 0 );
    if( actor.activity && ( input.cancel_pressed || moving_to_interrupt ) &&
        can_cancel_activity_by_input( actor.activity ) ) {
        if( actor.activity.id() == overmap_travel_activity ) {
            actor.omt_path.clear();
        }
        // Cancel the pending work, not time owed for an earlier interaction.
        activity_move_credit = std::min<std::int64_t>( 0, activity_move_credit );
        actor.cancel_activity();
        craft_elapsed = std::chrono::milliseconds::zero();
        return;
    }
    if( actor.is_dead_state() || ( actor.in_sleep_state() && actor.activity.id() != try_sleep_activity ) ) {
        return;
    }
    if( activity_move_credit < 0 ) {
        activity_move_credit += ( room_clock ? moves_per_turn : std::max( 1, actor.get_speed() ) ) *
                                work_elapsed.count();
        activity_move_credit = std::min<std::int64_t>( 0, activity_move_credit );
        if( activity_move_credit == 0 && interaction_cost > 0 ) {
            interaction_cost = 0;
            interaction_finished = core.time().action_time;
        }
        return;
    }
    if( !actor.activity ) {
        activity_move_credit = 0;
        if( !input.reload_pressed ) {
            return;
        }
        const item_location weapon = actor.get_wielded_item();
        if( !weapon || ( !weapon->is_gun() && !mana_wand( *weapon->type ) &&
                         !mana_crystal( *weapon->type ) ) ) {
            return;
        }
        const gun_mode mode = weapon->is_gun() ? weapon->gun_current_mode() : gun_mode();
        const item_location reloadable = mode && !mode.melee() && mode.target != &*weapon ?
                                         item_location( weapon, mode.target ) : weapon;
        std::vector<item::reload_option> options;
        actor.list_ammo( reloadable, options, false );
        const item *magazine = reloadable->magazine_current();
        options.erase( std::remove_if( options.begin(), options.end(),
        [&]( const item::reload_option & option ) {
            return !option || ( option.target != reloadable && option.target.get_item() != magazine );
        } ), options.end() );
        const auto best = std::min_element( options.begin(), options.end(),
        []( const item::reload_option & a, const item::reload_option & b ) {
            return a.moves() < b.moves();
        } );
        if( best == options.end() ) {
            add_msg( m_info, _( "No ammunition available to reload." ) );
            return;
        }
        actor.assign_activity( reload_activity_actor( std::move( *best ) ) );
        // The current step elapsed before the command started the action.
        return;
    }
    const activity_id running_activity = actor.activity.id();
    if( ( running_activity == haircut_activity ||
          ( running_activity == shave_activity &&
            actor.activity.get_str_value( 0 ) == "realtime_grooming" ) ) &&
        !valid_grooming( actor, actor.activity ) ) {
        actor.cancel_activity();
        activity_move_credit = 0;
        return;
    }
    if( running_activity == wait_weather_activity ) {
        if( actor.activity.str_values.empty() ) {
            // Old saves had no record of the weather when waiting started.
            actor.activity.str_values.push_back( weather.weather_id.str() );
        } else if( actor.activity.str_values.front() != weather.weather_id.str() ) {
            activity_handlers::wait_weather_finish( &actor.activity, &actor );
            activity_move_credit = 0;
            return;
        }
    }
    if( running_activity == overmap_travel_activity ) {
        // A preview alone never starts travel. Consume the confirmed request
        // once, then keep only the continuous route and its checkpoint.
        const bool same_origin = actor.activity.get_str_value( 0 ) != "realtime_overmap" ||
                                 actor.activity.placement == actor.pos_abs();
        const auto path = std::exchange( actor.omt_path, {} );
        actor.activity = player_activity();
        activity_move_credit = 0;
        if( !same_origin || path.size() < 2 || path.back() != actor.pos_abs_omt() ||
            !start_overmap_walk( path.front() ) ) {
            add_msg( m_info, _( "You cannot reach that destination." ) );
        }
        return;
    }
    if( actor.activity.realtime_lesson() ) {
        activity_move_credit = 0;
        return; // Settle with the rest of the class after NPC status updates.
    }
    if( is_live_picker( running_activity ) ) {
        // Only the presentation loop opens a selector. A headless step leaves
        // this request pending, without spending moves or invoking a picker.
        activity_move_credit = 0;
        return;
    }
    if( json_work_timer( actor.activity ) ) {
        if( !valid_data_delay( actor.activity ) ) {
            actor.cancel_activity();
            activity_move_credit = 0;
        } else {
            advance_work_turns( actor, work_elapsed, activity_move_credit );
        }
        return;
    }
    if( ( running_activity == data_delay && !valid_data_delay( actor.activity ) ) ||
        ( gunmod_work( running_activity ) && !valid_gunmod_work( actor ) ) ) {
        actor.cancel_activity();
        activity_move_credit = 0;
        return;
    }
    if( running_activity.str() == "ACT_OUTFIT_SWAP" &&
        ( !dynamic_cast<const outfit_swap_actor *>( actor.activity.get_actor() ) ||
          actor.activity.get_str_value( 0 ) != "realtime_outfit" ||
          actor.activity.moves_left < 0 || actor.activity.moves_left > actor.activity.moves_total ) ) {
        actor.cancel_activity();
        activity_move_credit = 0;
        return;
    }
    if( running_activity == casting_activity || running_activity == pull_activity ) {
        const bool pulling = running_activity == pull_activity;
        if( pulling ? !valid_pull( actor ) : !follow_spell_monster( actor ) ||
            !valid_spell_cast( actor, actor.activity ) ) {
            actor.cancel_activity();
            activity_move_credit = 0;
            if( !pulling ) {
                add_msg( m_info, _( "You cannot cast spells at this moment." ) );
            }
            return;
        }
        // Keep a fully paid action pending until the presentation loop can
        // request a target without reentering step().
        advance_targeted_action( actor, elapsed, activity_move_credit );
        return;
    }
    if( running_activity.str() == "ACT_BASH" ) {
        pay_object_bash( actor, here, creatures, elapsed, activity_move_credit );
        return;
    }
    if( running_activity == toolmod_activity && room_clock ) {
        pay_toolmod_work( actor, work_elapsed, activity_move_credit, false, false );
        return;
    }
    if( running_activity.str() == "ACT_ATM" ) {
        pay_atm_work( actor, here, work_elapsed, activity_move_credit );
        return;
    }
    if( running_activity == furniture_activity ) {
        pay_furniture_work( actor, work_elapsed, activity_move_credit );
        return;
    }
    if( running_activity.str() == "ACT_FETCH_REQUIRED" && !actor.backlog.empty() &&
        supports_zone_job( actor.backlog.front().id() ) ) {
        // Old saves may refer to a requirement generated by the previous process.
        const auto job = actor.backlog.front().id();
        const auto site = actor.backlog.front().placement;
        actor.backlog.pop_front();
        actor.activity = player_activity();
        if( valid_zone_site( job, actor, here, site ) ) {
            actor.assign_activity( job );
        }
        activity_move_credit = 0;
        return;
    }
    if( running_activity == fertilize_activity &&
        actor.activity.get_str_value( 1 ) == "realtime_fertilize" ) {
        advance_fertilizing( actor, here, work_elapsed, activity_move_credit );
        return;
    }
    if( is_loot_job( running_activity ) ) {
        if( actor.in_vehicle || actor.is_mounted() || actor.is_underwater() || actor.is_hauling() ||
            actor.get_grab_type() != object_type::NONE ) {
            actor.activity = player_activity();
            activity_move_credit = 0;
            add_msg( m_info, _( "You can't do that right now." ) );
            return;
        }
        actor.set_activity_level( actor.activity.exertion_level() );
        activity_move_credit += std::max( 1, actor.get_speed() ) * work_elapsed.count();
        const auto target = advance_loot_job( owner, actor, here,
                                              static_cast<int>( activity_move_credit / activity_units_per_move ) );
        activity_move_credit %= activity_units_per_move;
        if( target ) {
            cancel_local_travel();
            if( plan_safe_segment( *target, 1 ) ) {
                actor.set_destination_activity( actor.activity );
                walking_loot = true;
            } else {
                add_msg( m_info, _( "You can't travel there." ) );
            }
            actor.activity = player_activity();
            activity_move_credit = 0;
        } else if( !actor.activity ) {
            activity_move_credit = 0;
        }
        return;
    }
    if( supports_zone_job( running_activity ) ) {
        activity_move_credit = 0;
        if( actor.is_mounted() || actor.in_vehicle || actor.is_underwater() ) {
            actor.cancel_activity();
            add_msg( m_info, _( "You can't do that right now." ) );
            return;
        }
        // Select at most one site per step. Never run the native grid movement loop.
        const int previous_moves = actor.get_moves();
        on_out_of_scope restore_moves( [&]() {
            actor.set_moves( previous_moves );
        } );
        actor.set_moves( 1 );
        if( running_activity == fertilize_activity ) {
            plan_fertilizing( actor, here );
        } else {
            generic_multi_activity_handler( actor.activity, actor );
        }
        if( actor.activity.id().str() == "ACT_FETCH_REQUIRED" ) {
            fetch_zone_tool( actor, here );
        }
        if( actor.has_destination() && actor.get_destination_activity().id() == running_activity ) {
            const auto &route = actor.get_auto_move_route();
            cancel_local_travel();
            if( std::all_of( route.begin(), route.end(), [&]( const tripoint_bub_ms &p ) {
                return p.z() == actor.posz() && here.inbounds( p ) && here.passable( p );
            } ) ) {
                for( auto it = route.rbegin(); it != route.rend(); ++it ) {
                    travel_route.push_back( here.get_abs( *it ) );
                }
                zone_destination = make_zone_walk( actor, here, actor.get_destination_activity() );
                if( !zone_destination ) {
                    cancel_local_travel();
                }
            } else {
                add_msg( m_info, _( "You can't travel there." ) );
            }
            actor.clear_destination();
        } else if( running_activity == farm_activity && is_realtime_site_work( actor.activity ) ) {
            actor.activity.str_values.push_back( farm_activity.str() );
        } else if( realtime_tool_work( actor.activity ) && actor.activity.str_values.size() == 4 ) {
            // Persist the parent separately from the backlog so loss of the parent cannot
            // turn an interrupted zone job into a manual action on the same tile.
            actor.activity.str_values.push_back( running_activity.str() );
        }
        if( vehicle_zone_job( running_activity ) ) {
            actor.activity_vehicle_part_index = -1;
        }
        return;
    }
    if( running_activity == mop_activity &&
        ( actor.is_mounted() || actor.in_vehicle ||
          !dynamic_cast<const mop_activity_actor *>( actor.activity.get_actor() ) ||
          !valid_zone_site( mop_zone_activity, actor, here, actor.activity.placement ) ||
          square_dist( actor.activity.placement, actor.pos_abs() ) > 1 ) ) {
        actor.cancel_activity();
        activity_move_credit = 0;
        return;
    }
    // Older batches did not persist their heat source or liquid destination.
    // They cannot safely enter the legacy interactive completion callback.
    if( running_activity.str() == "ACT_HEATING" && !timed_site_work( actor.activity ) ) {
        actor.activity.set_to_null();
        activity_move_credit = 0;
        add_msg( m_info, _( "You can't do that right now." ) );
        return;
    }
    if( running_activity == robot_control && !valid_robot_control( actor.activity, actor, creatures ) ) {
        actor.cancel_activity();
        activity_move_credit = 0;
        add_msg( m_info, _( "Target lost.  IFF override failed." ) );
        return;
    }
    if( running_activity == robot_service &&
        !robot_work_target( actor.activity, actor, here, creatures ) ) {
        actor.cancel_activity();
        activity_move_credit = 0;
        add_msg( m_info, _( "The robot has moved somewhere else." ) );
        return;
    }
    if( ( running_activity == shear_activity || running_activity == play_pet_activity ||
          running_activity.str() == "ACT_MILK" ) &&
        !valid_animal_work( actor.activity, actor, here, creatures ) ) {
        actor.cancel_activity();
        activity_move_credit = 0;
        add_msg( m_info, _( "You can't do that right now." ) );
        return;
    }
    if( ( running_activity.str() == "ACT_TENT_PLACE" || running_activity.str() == "ACT_TENT_DECONSTRUCT" ) &&
        !valid_tent_site( actor.activity, actor, here, creatures ) ) {
        actor.cancel_activity();
        activity_move_credit = 0;
        add_msg( m_info, _( "You can't do that right now." ) );
        return;
    }
    if( running_activity == reel_activity ) {
        const auto *reel = dynamic_cast<const reel_cable_activity_actor *>( actor.activity.get_actor() );
        if( !reel || !reel->valid_realtime_cable( actor ) ) {
            actor.cancel_activity();
            activity_move_credit = 0;
            add_msg( m_info, _( "You can't do that right now." ) );
            return;
        }
    }
    if( ( running_activity.str() == "ACT_HOTWIRE_CAR" &&
          !dynamic_cast<const hotwire_car_activity_actor *>( actor.activity.get_actor() ) ) ||
        ( running_activity.str() == "ACT_BIKERACK_RACKING" &&
          !dynamic_cast<const bikerack_racking_activity_actor *>( actor.activity.get_actor() ) ) ||
        ( running_activity.str() == "ACT_BIKERACK_UNRACKING" &&
          !dynamic_cast<const bikerack_unracking_activity_actor *>( actor.activity.get_actor() ) ) ||
        ( running_activity.str() == "ACT_VEHICLE_FOLD" &&
          ( !dynamic_cast<const vehicle_folding_activity_actor *>( actor.activity.get_actor() ) ||
            actor.activity.get_str_value( 0 ) != "realtime_fold" ) ) ||
        ( running_activity.str() == "ACT_VEHICLE_UNFOLD" &&
          ( !dynamic_cast<const vehicle_unfolding_activity_actor *>( actor.activity.get_actor() ) ||
            actor.activity.get_str_value( 0 ) != "realtime_unfold" ) ) ) {
        // Pre-adaptation unfold actors owned the item. Cancel through the actor
        // so that the legacy payload is returned exactly once.
        actor.cancel_activity();
        activity_move_credit = 0;
        return;
    }
    if( running_activity == communion_activity && !valid_communion( actor, here ) ) {
        actor.cancel_activity();
        activity_move_credit = 0;
        add_msg( m_info, _( "You can only do that next to a tree." ) );
        return;
    }
    if( running_activity == vehicle_work_activity && !validate_vehicle_work( actor, here, actor.activity ) ) {
        actor.cancel_activity();
        activity_move_credit = 0;
        add_msg( m_info, _( "You can't do that right now." ) );
        return;
    }
    if( running_activity.str() == "ACT_MEND_ITEM" && !valid_mending( actor, actor.activity ) ) {
        actor.cancel_activity();
        activity_move_credit = 0;
        add_msg( m_info, _( "You can't do that right now." ) );
        return;
    }
    const bool repair = is_realtime_single_repair( actor.activity );
    if( repair && ( actor.activity.targets.size() != 2 ||
                    std::any_of( actor.activity.targets.begin(), actor.activity.targets.end(),
    [&]( const item_location & loc ) {
        return !loc || !loc->is_owned_by( actor, true ) || loc.pos_abs().z() != actor.posz() ||
               square_dist( loc.pos_abs(), actor.pos_abs() ) > 1;
    } ) ) ) {
        actor.cancel_activity();
        activity_move_credit = 0;
        add_msg( m_info, _( "You can't do that right now." ) );
        return;
    }
    // Original lumber and construction callbacks consumed their log before
    // assigning this actor. Preserve that paid work, including old saves.
    if( running_activity.str() == "ACT_CHOP_PLANKS" && actor.activity.str_values.empty() &&
        actor.activity.targets.empty() && actor.activity.placement != player_activity::invalid_place ) {
        const auto tile = here.get_bub( actor.activity.placement );
        if( here.inbounds( tile ) ) {
            actor.activity.str_values = { "realtime_prepaid_log", here.ter( tile ).id().str(),
                                          here.furn( tile ).id().str() };
            actor.activity.values = { 0 };
        }
    }
    const bool site_work = is_realtime_site_work( actor.activity );
    const bool tool_work = tool_work_kind( running_activity );
    const auto invalid_site = [&]() {
        const bool discard = ( tool_work || is_butchery_activity( running_activity ) ) &&
                             actor.activity.can_resume();
        actor.cancel_activity();
        // A new attempt at this tile must not resume a stale tool or a replaced target.
        if( discard && !actor.backlog.empty() && actor.backlog.front().id() == running_activity ) {
            actor.backlog.pop_front();
        }
        activity_move_credit = 0;
        add_msg( m_info, _( "You can't do that right now." ) );
    };
    if( running_activity == unload_container_activity && !valid_container_unload( actor, actor.activity ) ) {
        invalid_site();
        return;
    }
    if( running_activity == device_work &&
        ( actor.activity.moves_left <= 0 || actor.activity.moves_left > actor.activity.moves_total ||
          actor.activity.moves_total != to_moves<int>( 5_minutes ) ||
          !valid_device_work( actor, here, actor.activity ) ) ) {
        invalid_site();
        return;
    }
    if( leisure_activity( running_activity ) ) {
        const auto &targets = actor.activity.targets;
        const bool installed = actor.activity.get_str_value( 1 ) == "realtime_arcade";
        if( targets.size() != 1 || ( installed ? !veh_utils::valid_arcade( actor.activity, actor, here ) :
                                      !realtime_transfer_reachable( targets.front(), actor ) ) ||
            targets.front()->is_broken() || actor.activity.moves_left <= 0 ||
            actor.activity.moves_left > actor.activity.moves_total ) {
            invalid_site();
            return;
        }
    }
    if( running_activity.str() == "ACT_LONGSALVAGE" &&
        !longsalvage_activity_actor::valid_realtime( actor.activity, actor ) ) {
        invalid_site();
        return;
    }
    if( is_butchery_activity( running_activity ) && !valid_butchery_target( actor, here ) ) {
        invalid_site();
        return;
    }
    if( ( site_work && !validate_site_work( actor, here, actor.activity ) ) ||
        ( ( tool_work || running_activity.str() == "ACT_FORAGE" ||
            running_activity.str() == "ACT_CRACKING" ) && !site_work ) ) {
        invalid_site();
        return;
    }
    const bool workout = is_realtime_workout( actor.activity );
    if( npc_service_activity( running_activity ) ) {
        // Legacy activities contain only a display name. Never guess the target from it.
        const int id = actor.activity.index;
        const npc *person = id > 0 ? owner.find_npc( character_id( id ) ) : nullptr;
        if( actor.activity.str_values.empty() ||
            ( id > 0 && ( !person || !can_interact_with_npc( actor, *person, here ) ) ) ) {
            actor.cancel_activity();
            activity_move_credit = 0;
            add_msg( m_info, _( "You can't do that right now." ) );
            return;
        }
    }
    if( running_activity == start_engines_activity ) {
        advance_ignition( actor, here, work_elapsed, activity_move_credit );
        return;
    }
    const bool follows_world_clock = calendar_activity( running_activity );
    const bool based_on_time = workout || follows_world_clock || timed_work_activity( running_activity ) ||
                               timed_site_work( actor.activity ) ||
                               consume_activity_actor::is_realtime_consumption( actor.activity, actor );
    if( running_activity == craft_activity || running_activity == build_activity ||
        is_realtime_disassembly( actor.activity ) ) {
        advance_work( actor, here, work_elapsed, craft_elapsed, activity_move_credit );
        return;
    }
    const bool processing_files = file_work( actor.activity );
    if( tool_work ) {
        if( !advance_tool_job( actor, here, work_elapsed, activity_move_credit ) ) {
            invalid_site();
        }
        return;
    }
    if( running_activity == liquid_activity ) {
        advance_liquid_job( actor, work_elapsed, activity_move_credit, false );
        return;
    }
    if( running_activity == pulp_activity ) {
        advance_pulp_job( actor, work_elapsed, activity_move_credit );
        return;
    }
    if( running_activity == spell_study_activity || processing_files ||
        running_activity == saline_activity || running_activity == crank_activity ) {
        advance_work_turns( actor, work_elapsed, activity_move_credit );
        return;
    }
    const bool hauling = running_activity == move_items_activity &&
                         actor.activity.get_str_value( 0 ) == "realtime_haul";
    if( hauling && !dynamic_cast<const move_items_activity_actor *>( actor.activity.get_actor() ) ) {
        invalid_site();
        return;
    }
    if( !based_on_time && !hauling && !personal_work_activity( running_activity ) &&
        running_activity != vehicle_work_activity && running_activity != reload_activity &&
        !is_butchery_activity( running_activity ) && !firstaid_activity_actor::is_realtime( actor.activity ) &&
        !read_activity_actor::is_realtime( actor.activity ) && !site_work && !repair ) {
        return;
    }
    const bool calendar_step = room_clock ? calendar_phase( actor.activity ) : follows_world_clock;
    const auto activity_elapsed = workout ? elapsed : calendar_step ? game_elapsed : work_elapsed;
    advance_actor_job( actor, activity_elapsed, activity_move_credit, based_on_time, repair, hauling );
}

void native_player_simulation::complete_instant_activity()
{
    const activity_id id = actor.activity.id();
    if( ( room_clock && id == toolmod_activity ) || !is_instant_activity( actor.activity ) ||
        actor.is_dead_state() || actor.in_sleep_state() ||
        activity_move_credit < 0 ) {
        return;
    }
    const int moves = actor.get_moves();
    on_out_of_scope restore_moves( [&]() {
        actor.set_moves( moves );
    } );
    activity_move_credit = 0;
    actor.set_moves( 0 );
    actor.activity.moves_left = 0;
    // Doors, tool mods and pocket insertion perform the operation in finish().
    if( id == toolmod_activity && !valid_toolmod( actor, actor.activity ) ) {
        actor.cancel_activity();
        return;
    }
    actor.activity.do_turn( actor, id != door_activity_id() && id != insert_item_activity &&
                            id != toolmod_activity );
}

void native_player_simulation::combat_state::lower()
{
    reach.status = modern_reach::cue::off;
    raised_weapon = item_location();
    last_aim_camera.reset();
    aim_moves = 0.0;
    pending_shots = 0;
}

void native_player_simulation::update_combat( avatar &attacker, map &area, entity_id source,
        combat_state &state, const combat_intent &input, std::chrono::milliseconds elapsed, bool ready )
{
    if( input.aim_held && !attacker.is_dead_state() && !attacker.in_sleep_state() ) {
        const double angle = std::remainder( input.heading_degrees, 360.0 ) * pi / 180.0;
        const auto origin = core.position_of( source ).value();
        const double dx = input.aim_point ? input.aim_point->x - origin.x : std::sin( angle );
        const double dy = input.aim_point ? input.aim_point->y - origin.y : -std::cos( angle );
        const double horizontal = owner.is_tileset_isometric() ? dx + dy : dx;
        if( std::abs( horizontal ) > 1e-7 ) {
            attacker.facing = horizontal < 0 ? FacingDirection::LEFT : FacingDirection::RIGHT;
        }
    }
    if( !input.ranged_mutation.empty() ) {
        state.lower();
#if defined(TILES) && defined(ENABLE_FP3D)
        if( ready && !input.cancel_pressed && input.primary_pressed && input.aim_held &&
            input.aim_point && core.time().action_time >= state.next_attack ) {
            const int before = attacker.get_moves();
            const bool fired = fp3d_abilities::fire_targeted_mutation( attacker, area,
                               trait_id( input.ranged_mutation ), containing_tile( *input.aim_point ) );
            const int spent = std::max( 1, before - attacker.get_moves() );
            attacker.set_moves( before );
            if( fired ) {
                state.next_attack = core.time().action_time + std::chrono::milliseconds(
                                        std::max( 50, spent * 1000 / std::max( 1, attacker.get_speed() ) ) );
            }
        }
#endif
        return;
    }
    if( weapon_mode::defense_selected( attacker ) ) {
        state.lower();
        return;
    }
    const bool able = ready && !attacker.is_dead_state() && !attacker.in_sleep_state() &&
                      !attacker.activity && !attacker.is_mounted();
    item_location weapon = attacker.get_wielded_item();
    if( able && input.cycle_fire_mode && weapon && weapon->is_gun() && !weapon->is_gunmod() ) {
        weapon->gun_cycle_mode();
        state.lower();
        return;
    }
    const auto previous = state.next_attack;
    state.reach.status = modern_reach::cue::off;
    if( able && input.aim_held && modern_reach::throw_on_aim( attacker, weapon ) ) {
        const bool entering_aim = state.raised_weapon != weapon;
        state.lower();
        if( input.cancel_pressed || !attacker.can_unwield( *weapon ).success() ||
            attacker.has_active_mutation( trait_id( "SHELL2" ) ) ||
            attacker.has_active_mutation( trait_id( "SHELL3" ) ) ||
            attacker.has_effect( efftype_id( "incorporeal" ) ) ||
            attacker.has_flag( json_character_flag( "CANNOT_ATTACK" ) ) ) {
            return;
        }
        state.raised_weapon = weapon;
        // Prime once per aim gesture on the authority. Reacquiring an active
        // item must never restart the timer or consume another ignition charge.
        if( !weapon->active && weapon->has_flag( flag_BOMB ) ) {
            const auto *method = weapon->type->get_use( "transform" );
            const auto *fuse = method ? dynamic_cast<const iuse_transform *>( method->get_actor_ptr() ) : nullptr;
            if( fuse && fuse->target_timer > 0_seconds ) {
                if( !entering_aim || weapon->is_broken() || !fuse->target.is_valid() ||
                    !weapon->is_owned_by( attacker, true ) ||
                    ( weapon->wetness && weapon->has_flag( flag_WATER_BREAK_ACTIVE ) ) ||
                    !weapon->ammo_sufficient( &attacker, "transform" ) ||
                    !method->can_call( attacker, *weapon, attacker.pos_bub( area ) ).success() ) {
                    return;
                }
                attacker.invoke_item( &*weapon, "transform", attacker.pos_bub( area ) );
                weapon = attacker.get_wielded_item();
                if( !weapon || !weapon->active || weapon->countdown_point == calendar::turn_max ) {
                    return;
                }
                state.raised_weapon = weapon;
            }
        }
        if( !input.primary_pressed || !input.aim_point || core.time().action_time < state.next_attack ) {
            return;
        }
        const auto target = containing_tile( *input.aim_point );
        const auto destination = area.get_bub( target );
        if( !area.inbounds( destination ) || target == attacker.pos_abs() ||
            target.z() != attacker.pos_abs().z() ||
            rl_dist( target, attacker.pos_abs() ) > attacker.throw_range( *weapon ) ||
            !attacker.try_break_relax_gas( _( "You concentrate mightily, and your body obeys!" ),
                                           _( "You can't muster up the effort to throw anything…" ) ) ) {
            return;
        }
        const int before = attacker.get_moves();
        state.lower();
        item thrown = *weapon;
        if( weapon->count_by_charges() && weapon->charges > 1 ) {
            --weapon->charges;
            thrown.charges = 1;
        } else {
            attacker.remove_weapon();
        }
        attacker.throw_item( destination, thrown );
        const int spent = std::max( 1, before - attacker.get_moves() );
        attacker.set_moves( before );
        state.next_attack = core.time().action_time + std::chrono::milliseconds(
                                std::max( 50, spent * 1000 / std::max( 1, attacker.get_speed() ) ) );
        if( thrown.has_var( "modern_fuse_turns" ) ) {
            // Preserve the attack cooldown without replacing the fuse bar.
            state.attack_started.reset();
            return;
        }
    } else if( able && input.aim_held && weapon && weapon->is_gun() &&
        !weapon->gun_current_mode().melee() ) {
        update_ranged( attacker, area, source, state, input, weapon, elapsed );
    } else {
        state.lower();
        // Only an idle weapon can acquire a target. Never turn a manual aim,
        // reload or selected target into an assisted attack.
        const bool assist = input.auto_melee && !input.aim_held && !input.aim_point &&
                            !input.melee_target.value && !input.reload_pressed && !input.cycle_fire_mode &&
                            !attacker.controlling_vehicle && ( !weapon || !weapon->is_gun() );
        const bool swing = ( input.primary_pressed || input.primary_held || assist ) &&
                           core.time().action_time >= state.next_attack;
        const bool braced = input.aim_held && modern_reach::range( attacker, weapon ) > 0;
        if( able && !input.cancel_pressed && ( swing || braced ) ) {
            if( const auto deadline = update_melee( attacker, area, source, input, state, swing ) ) {
                state.next_attack = *deadline;
            }
        }
    }
    if( state.next_attack != previous ) {
        state.attack_started = core.time().action_time;
    }
}

std::optional<std::chrono::milliseconds> native_player_simulation::update_melee(
    avatar &attacker, map &area, entity_id source, const combat_intent &input,
    combat_state &state, bool swing )
{
    using modern_reach::cue;
    const item_location weapon = attacker.get_wielded_item();
    const int range = modern_reach::range( attacker, weapon );
    const bool braced = range && input.aim_held;
    const bool automatic = swing && input.auto_melee && !input.primary_pressed && !input.primary_held;
    const melee_reach_profile reach = range ? polearm_attack( range, braced ) :
                                      weapon ? melee_reach_for( weapon->typeId().str(), weapon->reach_range( attacker ) ) :
                                      melee_reach_for( {}, 1 );
    const world_position origin = core.position_of( source ).value();
    const double facing = std::remainder( input.heading_degrees, 360.0 ) * pi / 180.0;
    const double forward_x = std::sin( facing );
    const double forward_y = -std::cos( facing );
    const double half_cone = reach.half_angle_degrees * pi / 180.0;
    const double cone_threshold = std::cos( half_cone );
    const native_collision_map terrain( area );
    Creature *target = nullptr;
    double nearest = reach.max_distance;
    // A sprite hit already supplied a corrected bearing. For bare camera
    // rays, reject candidates above or below the visible attack corridor.
    const auto pitch = braced ? input.aim_camera_pitch_degrees : std::nullopt;
    if( braced ) {
        // Sample from the physical actor, never the shoulder camera. No
        // hidden actor is queried for the out-of-range indicator.
        const world_position tip{ origin.x + range * forward_x, origin.y + range * forward_y, origin.z };
        state.reach.status = has_clear_segment( origin, tip, terrain ) ? cue::empty : cue::blocked;
    }
    const auto consider = [&]( Creature &candidate, const world_position &position ) {
        if( candidate.is_dead_state() ) {
            return;
        }
        const double sx = position.x - origin.x;
        const double sy = position.y - origin.y;
        const double distance = std::hypot( sx, sy );
        if( position.z != origin.z ||
            ( !automatic && sx * forward_x + sy * forward_y < distance * cone_threshold ) ) {
            return;
        }
        if( pitch ) {
            const double height = 1.6 - std::tan( *pitch * pi / 180.0 ) * distance;
            if( height < 0.0 || height > 2.2 ) {
                return;
            }
        }
        if( distance >= nearest ) {
            if( braced && state.reach.status == cue::empty && distance < range + 6.0 &&
                attacker.sees( area, candidate ) ) {
                state.reach.status = cue::distant;
            }
            return;
        }
        if( automatic && ( !area.inbounds( candidate.pos_abs() ) ||
                           attacker.attitude_to( candidate ) != Creature::Attitude::HOSTILE ) ) {
            return;
        }
        if( !has_clear_segment( origin, position, terrain ) ||
            ( ( automatic || braced || input.melee_target.value ) && !attacker.sees( area, candidate ) ) ) {
            return;
        }
        target = &candidate;
        nearest = distance;
        if( braced ) {
            state.reach.status = cue::ready;
        }
    };
    if( input.melee_target.value ) {
        // A rejected sprite pick is not a swing. Never redirect it to a
        // different creature or consume the next valid click's cooldown.
        const auto picked = monsters.find( input.melee_target );
        if( picked != monsters.end() ) {
            consider( *picked->second.actor, core.position_of( picked->first ).value() );
        } else if( !automatic ) {
            // Only a deliberate pick can initiate aggression. A player id,
            // stale pick or obscured NPC must never become a free swing.
            for( npc &person : owner.all_npcs() ) {
                if( person.realtime_entity_id() == input.melee_target.value &&
                    ( input.primary_pressed || ( input.primary_held && person.is_enemy() ) ) &&
                    !person.is_hallucination() && area.inbounds( person.pos_abs() ) ) {
                    consider( person, saved_position( person ) );
                    break;
                }
            }
        }
        if( !target ) {
#if defined(TILES) && defined(ENABLE_FP3D)
            if( input.primary_pressed && guest_at( attacker.pos_abs() ) == &attacker ) {
                add_msg( m_info, "%s", fp3d_ui::text(
                             "Can't reach that target. Check your position and try again.", "够不到目标，请调整位置后再试。" ) );
            }
#endif
            return std::nullopt;
        }
    } else {
        for( const auto &entry : monsters ) {
            consider( *entry.second.actor, core.position_of( entry.first ).value() );
        }
        // Aimed thrusts and directional swings may hit existing enemies.
        // Keep automatic melee and incidental swings away from bystanders.
        if( !automatic ) {
            for( npc &person : owner.all_npcs() ) {
                if( person.is_enemy() && !person.is_hallucination() && area.inbounds( person.pos_abs() ) &&
                    person.posz() == attacker.posz() && square_dist( attacker.pos_abs(), person.pos_abs() ) <=
                    static_cast<int>( std::ceil( reach.max_distance ) ) && attacker.sees( area, person ) ) {
                    consider( person, saved_position( person ) );
                }
            }
        }
    }

    if( !swing || ( automatic && !target ) ) {
        return std::nullopt;
    }
    if( braced ) {
        state.reach.strike = core.time().tick.value + 1;
#if defined(TILES) && defined(ENABLE_FP3D) && defined(_WIN32)
        const tripoint_bub_ms end = target ? target->pos_bub( area ) :
                                    attacker.pos_bub( area ) + tripoint_rel_ms(
                                        static_cast<int>( std::lround( range * forward_x ) ),
                                        static_cast<int>( std::lround( range * forward_y ) ), 0 );
        fp3d_multiplayer::render_native_strike( area, attacker.pos_bub( area ), end,
                                              fp3d_projectile_fx::kind::spike );
#endif
    }
    const int before = attacker.get_moves();
    on_out_of_scope restore_moves( [&]() {
        attacker.set_moves( before );
    } );
    if( target ) {
        if( automatic ) {
            const auto delta = target->pos_abs() - attacker.pos_abs();
            const int horizontal = owner.is_tileset_isometric() ? delta.x() + delta.y() : delta.x();
            if( horizontal != 0 ) {
                attacker.facing = horizontal < 0 ? FacingDirection::LEFT : FacingDirection::RIGHT;
            }
        }
        if( attacker.melee_attack_continuous( *target, braced || nearest > close_melee_distance ) &&
            target->is_npc() ) {
            target->as_npc()->on_attacked( attacker );
        }
    }
    const item_location current = attacker.get_wielded_item();
    const int spent = std::max( 0, before - attacker.get_moves() );
    const int cost = spent > 0 ? spent : attacker.attack_speed( current ? *current : null_item_reference() );
    const int speed = std::max( 1, attacker.get_speed() );
    return core.time().action_time + std::chrono::milliseconds(
               std::max( 1, static_cast<int>( std::ceil( cost * 1000.0 / speed ) ) ) );
}

void native_player_simulation::update_ranged( avatar &attacker, map &area, entity_id source,
        combat_state &state, const combat_intent &input,
        const item_location &weapon, std::chrono::milliseconds elapsed )
{
    const gun_mode_id mode_id = weapon->gun_get_mode_id();
    gun_mode mode = weapon->gun_current_mode();
    if( !mode ) {
        return;
    }
    if( state.raised_weapon != weapon || state.raised_mode != mode_id ) {
        state.raised_weapon = weapon;
        state.raised_mode = mode_id;
        state.pending_shots = 0;
        state.aim_moves = 0.0;
        attacker.recoil = MAX_RECOIL;
        state.last_aim_camera.reset();
    }

    double rotation = 0.0;
    if( input.aim_camera_pitch_degrees ) {
        const std::array<double, 2> camera{ input.heading_degrees, *input.aim_camera_pitch_degrees };
        if( state.last_aim_camera ) {
            rotation = camera_aim_arc( *state.last_aim_camera, camera );
        }
        state.last_aim_camera = camera;
    } else {
        state.last_aim_camera.reset();
    }
    const int speed = std::max( 1, attacker.get_speed() );
    if( rotation > 0.01 ) {
        // Change the same native recoil that firing reads; only the 3D camera can send this.
        attacker.recoil = camera_aim_recoil( attacker.recoil, MAX_RECOIL, rotation );
    } else {
        static const skill_id marksmanship( "gun" );
        // Keep the native recoil and sight limits: training adds real aim work,
        // rather than advancing only the reticle animation.
        const double skill = std::clamp( ( attacker.get_skill_level( marksmanship ) +
                                          attacker.get_skill_level( mode->gun_skill() ) ) / 2.0, 0.0, 10.0 );
        const double aim_rate = 1.0 + .075 * skill;
        state.aim_moves += speed * aim_rate * std::chrono::duration<double>( elapsed ).count();
        while( state.aim_moves >= 1.0 ) {
            attacker.recoil = std::max( 0.0, attacker.recoil - attacker.aim_per_move( *mode, attacker.recoil ) );
            state.aim_moves -= 1.0;
        }
    }

    const bool automatic = mode_id.str() == "AUTO" || mode.flags.count( "AUTO" ) != 0;
    if( !automatic && input.primary_pressed && state.pending_shots == 0 &&
        core.time().action_time >= state.next_attack ) {
        state.pending_shots = std::max( 1, mode.qty );
    }
    const bool fire = automatic ? input.primary_held || input.primary_pressed : state.pending_shots > 0;
    if( !fire || !input.aim_point || core.time().action_time < state.next_attack ) {
        return;
    }
    const world_position origin = core.position_of( source ).value();
    const world_position aim_point = *input.aim_point;
    const tripoint_abs_ms target = containing_tile( aim_point );
    const tripoint_bub_ms destination = area.get_bub( target );
    const double range = std::hypot( aim_point.x - origin.x, aim_point.y - origin.y,
                                     static_cast<double>( aim_point.z ) - origin.z );
    if( !area.inbounds( destination ) || target == attacker.pos_abs() ||
        range > mode->gun_range( &attacker ) ) {
        state.pending_shots = 0;
        return;
    }

    std::vector<std::string> messages;
    const bool usable = gunmode_checks_common( attacker, area, messages, mode ) &&
                        gunmode_checks_weapon( attacker, area, messages, mode );
    if( !usable || mode->shots_remaining( area, &attacker ) <= 0 ) {
        for( const std::string &message : messages ) {
            add_msg( m_info, message );
        }
        state.pending_shots = 0;
        state.next_attack = core.time().action_time + std::chrono::milliseconds( 500 );
        return;
    }
    if( !attacker.try_break_relax_gas( _( "Your eyes steel, and you raise your weapon!" ),
                                   _( "You can't fire your weapon, it's too heavy…" ) ) ) {
        state.pending_shots = 0;
        state.next_attack = core.time().action_time + std::chrono::milliseconds( 500 );
        return;
    }

    const int before = attacker.get_moves();
    on_out_of_scope restore_moves( [&]() {
        attacker.set_moves( before );
    } );
    const int fired = attacker.fire_gun( area, destination, 1, *mode );
    const int spent = std::max( 1, before - attacker.get_moves() );
    if( fired == 0 ) {
        state.pending_shots = 0;
    } else if( state.pending_shots > 0 ) {
        --state.pending_shots;
    }
    const int attack_duration = static_cast<int>( std::ceil( spent * 1000.0 / speed ) );
    const int burst_size = fired > 0 ? std::max( 1, mode.qty ) : 1;
    state.next_attack = core.time().action_time +
                  std::chrono::milliseconds( std::max( 50, attack_duration / burst_size ) );
}

void native_player_simulation::sync_monster_position( const monster &who )
{
    const auto entry = monster_entries.find( &who );
    if( entry == monster_entries.end() ) {
        return;
    }
    monster_motion &motion = entry->second->second;
    actor_pose_changed = true;
    core.set_position( motion.id, saved_position( who ) );
    motion.destination.reset();
    motion.idle_until.reset();
}

void native_player_simulation::sync_monsters()
{
    // Multiple scans may run within one tick. Count each live body once so
    // a stable population needs no second traversal to clear visit flags.
    const auto scan = ++monster_scan;
    size_t seen = 0;
    const auto *mount = actor.is_mounted() ? actor.mounted_creature.get() : nullptr;
    const simulation_clock &time = core.time();
    for( const shared_ptr_fast<monster> &mon : creatures.get_monsters_list() ) {
        if( mon->is_dead() || ( !here.inbounds( mon->pos_abs() ) &&
                               !monster_region_active( mon->pos_abs() ) ) ) {
            continue;
        }
        auto entry = monster_entries.find( mon.get() );
        if( entry == monster_entries.end() ) {
            const entity_id saved{ mon->realtime_entity_id() };
            // An animal can enter and leave a carrier between two scans. The
            // deserialized body replaces the removed one, but a live duplicate
            // must still receive a fresh ID from create_entity.
            const auto old = saved.value ? monsters.find( saved ) : monsters.end();
            if( old != monsters.end() && old->second.last_scan != scan &&
                old->second.actor->type == mon->type && !old->second.actor->is_dead() &&
                !creatures.shared_monster( *old->second.actor ) ) {
                monster_entries.erase( old->second.actor.get() );
                core.remove_entity( saved );
                monster_fall::active.erase( saved.value );
                monsters.erase( old );
            }
            const entity_id id = core.create_entity( entity_kind::monster, saved_position( *mon ), saved );
            mon->set_realtime_entity_id( id.value );
            monster_motion motion;
            motion.actor = mon;
            motion.id = id;
            mon->resume_realtime_actions( time.action_time );
            actor_pose_changed = true;
            const auto motion_entry = monsters.emplace( id, std::move( motion ) ).first;
            entry = monster_entries.emplace( mon.get(), motion_entry ).first;
        }
        monster_motion &motion = entry->second->second;
        if( motion.last_scan == scan ) {
            continue;
        }
        motion.last_scan = scan;
        ++seen;
        motion.awaiting_rider = false;
        if( mount == mon.get() && mon->pos_abs() == actor.pos_abs() ) {
            const auto pose = saved_position( actor );
            save_position( *mon, pose );
            core.set_position( motion.id, pose );
            motion.destination.reset();
            motion.idle_until.reset();
        } else if( const auto position = core.position_of( motion.id ).value();
                   containing_tile( position ) != mon->pos_abs() ||
                   ( !( position == saved_position( *mon ) ) && mon->has_effect( harnessed ) ) ) {
            // A coasting yoke updates its animal after the AI step, even if
            // neither has crossed a tile boundary since the previous scan.
            actor_pose_changed = true;
            core.set_position( motion.id, saved_position( *mon ) );
            motion.destination.reset();
            motion.idle_until.reset();
        }
    }
    if( seen == monsters.size() ) {
        return;
    }
    for( auto entry = monsters.begin(); entry != monsters.end(); ) {
        if( entry->second.last_scan != scan ) {
            actor_pose_changed = true;
            core.remove_entity( entry->second.id );
            monster_entries.erase( entry->second.actor.get() );
            monster_fall::active.erase( entry->second.id.value );
            entry = monsters.erase( entry );
        } else {
            ++entry;
        }
    }
}

void native_player_simulation::update_monster( monster_motion &motion,
        std::chrono::milliseconds elapsed )
{
    monster &who = *motion.actor;
    map *local = here.inbounds( who.pos_abs() ) ? &here : window_at( active_windows, who.pos_abs() );
    if( !local ) {
        return;
    }
    map &area = *local;
    const swap_map context( area );
    const auto interrupt_swing = [&] {
        if( motion.pending_melee ) {
            motion.pending_melee.reset();
            creature_progress::actions.erase( motion.id.value );
        }
    };
    if( flings.advance( motion.id.value, who, who.pos_abs(), elapsed ) ) {
        interrupt_swing();
        motion.destination.reset();
        core.set_position( motion.id, saved_position( who ) );
        actor_pose_changed = true;
        return;
    }
    if( who.is_dead() ) {
        interrupt_swing();
        motion.destination.reset();
        return;
    }
    const std::chrono::milliseconds now = core.time().action_time;
    if( now >= who.realtime_next_status ) {
        const int previous_moves = who.get_moves();
        who.process_realtime_second();
        who.set_moves( previous_moves );
        area.creature_in_field( who );
    }
    const auto delay = spell_moves::advance( who, elapsed );
    if( delay.count() ) {
        who.realtime_next_decision = std::max( now - elapsed, who.realtime_next_decision ) + delay;
        auto &bars = creature_progress::actions;
        const auto bar = bars.find( motion.id.value );
        if( bar != bars.end() ) {
            bar->second.started += delay;
            bar->second.ready += delay;
        }
        if( delay == elapsed ) {
            return;
        }
        elapsed -= delay;
    }
    const auto servicing = [&]( const avatar &worker ) {
        const auto &job = worker.activity;
        return job.id() == robot_service && job.monsters.size() == 1 &&
               job.monsters.front().lock().get() == &who;
    };
    const bool being_serviced = servicing( actor ) ||
                                std::any_of( guests.begin(), guests.end(), [&]( const auto &entry ) {
        return servicing( *entry.second.body );
    } );
    if( who.is_dead() || motion.awaiting_rider || who.has_effect( ridden ) ||
        who.has_effect( controlled ) || being_serviced ) {
        interrupt_swing();
        motion.destination.reset();
        motion.idle_until.reset();
        return;
    }

    if( motion.pending_melee ) {
        static const efftype_id stunned( "stunned" );
        static const efftype_id downed( "downed" );
        const auto &pending = *motion.pending_melee;
        if( who.has_effect( stunned ) || who.has_effect( downed ) ||
            who.type->id != pending.source_type ||
            ( pending.obstacle && pending.obstacle->interrupted( who ) ) ||
            ( !pending.special.empty() && ( !who.special_available( pending.special ) ||
                    who.has_effect( efftype_id( "pacified" ) ) || who.is_hallucination() ||
                    who.has_flag( json_character_flag( "CANNOT_ATTACK" ) ) ) ) ) {
            interrupt_swing();
            return;
        }
        if( now < who.realtime_next_decision ) {
            return;
        }
        const auto swing = *motion.pending_melee;
        motion.pending_melee.reset();
        if( swing.obstacle ) {
            // Respect the original move budget even if a tick crossed the deadline.
            who.realtime_next_decision = std::max( now + std::chrono::milliseconds( 1 ),
                                            who.realtime_next_decision + swing.recovery );
            monster_attack::flashes().erase( motion.id.value );
            creature_progress::cooldown( motion.id.value, now, who.realtime_next_decision,
                                         attack_animation( *who.type, {} ) );
            swing.obstacle->resolve( who );
            actor_pose_changed = true;
            return;
        }
        // Resolve the original entity, never a replacement standing in its tile.
        // Both a dodge and a hit spend the same recovery time.
        who.realtime_next_decision = now + swing.recovery;
        const int style = attack_animation( *who.type, swing.special );
        // A lost target still spends recovery, but must not emit a phantom shot.
        const bool ranged = style >= monster_attack::acid_spray;
        creature_progress::cooldown( motion.id.value, now, who.realtime_next_decision, ranged ? -1 : style );
        const auto position = core.position_of( entity_id{ swing.target } );
        if( !position ) {
            return;
        }
        std::vector<Creature *> occupants;
        creatures.projected_occupants( containing_tile( *position ), occupants );
        for( Creature *victim : occupants ) {
            if( victim->realtime_entity_id() != swing.target || victim->is_dead_state() ||
                who.attitude_to( *victim ) == Creature::Attitude::FRIENDLY ) {
                continue;
            }
            const auto origin = saved_position( who );
            const auto aim = saved_position( *victim );
            const double dx = aim.x - origin.x;
            const double dy = aim.y - origin.y;
            // A 90-degree arc fixed at the start of the tell.
            if( dx * swing.dx + dy * swing.dy < std::abs( dx * swing.dy - dy * swing.dx ) ) {
                break;
            }
            const int previous = who.get_moves();
            on_out_of_scope restore_moves( [&]() {
                who.set_moves( previous );
            } );
            const int speed = std::max( 1, who.get_speed() );
            who.set_moves( speed );
            if( swing.special.empty() ) {
                if( who.in_melee_range( *victim ) ) {
                    who.melee_attack( *victim );
                }
                break;
            }
            // Recheck the original target, line of sight and native skill conditions.
            // Never substitute a new occupant or force ranged attacks into melee reach.
            const tripoint_abs_ms start_tile = who.pos_abs();
            const bool used = creature_progress::decision::resolve_special( who, *victim, swing.special );
#if defined(TILES) && defined(ENABLE_FP3D)
            if( ( who.is_dead() || who.get_hp() <= 0 ) && style == monster_attack::disappear ) {
                fp3d_spell_fx::departure( start_tile, fp3d_spell_fx::element::shadow );
            }
#endif
            if( used && who.has_special( swing.special ) ) {
                who.reset_special( swing.special );
            }
            // The windup and recovery already include the base cost. Only charge
            // additional moves spent by the outcome (e.g. a successful drag).
            const int extra = speed - who.get_moves() - swing.cost;
            if( extra > 0 ) {
                who.realtime_next_decision += std::chrono::milliseconds( ( 1000LL * extra + speed - 1 ) / speed );
            }
            if( extra > 0 || ( ranged && used ) ) {
                creature_progress::cooldown( motion.id.value, now, who.realtime_next_decision,
                                             ranged && !used ? -1 : style );
            }
            if( who.pos_abs() != start_tile && !who.is_dead() ) {
                core.set_position( motion.id, saved_position( who ) );
                actor_pose_changed = true;
            }
            break;
        }
        return;
    }

    // A restraint can arrive midway through a pending stride. Return to native
    // decision timing so movement effects run once per action, not once per frame.
    if( motion.destination && ( who.has_effect( harnessed ) ||
                                ( who.movement_impaired() && who.has_movement_impairing_effect() ) ) ) {
        motion.destination.reset();
        motion.idle_until.reset();
    }
    if( !motion.destination && now < who.realtime_next_decision ) {
        return;
    }
    const int speed = std::max( 1, who.get_speed() );
    const tripoint_abs_ms start_tile = who.pos_abs();
    if( !motion.destination ) {
        using namespace std::chrono_literals;
        const auto idle_candidate = [&] {
            return local == &here && who.type->id == ordinary_zombie && !who.is_hallucination() &&
                   who.friendly == 0 && who.is_wandering() && who.wandf <= 0 &&
                   who.grabbed_limbs.empty() && !who.dragged_foe_id.is_valid() &&
                   ( !who.has_flag( mon_flag_SMELLS ) ||
                     scent.sample_realtime( area, who.pos_bub( area ), who.realtime_tile_position() ) == 0 );
        };
        const auto senses_danger = [&] {
            const auto tile = who.pos_bub( area );
            if( !area.has_floor_or_support( tile ) || area.is_divable( tile ) ||
                who.sees( area, actor ) ) {
                return true;
            }
            for( const auto &entry : guests ) {
                const avatar &guest = *entry.second.body;
                if( !guest.is_dead_state() && area.inbounds( guest.pos_abs() ) && who.sees( area, guest ) ) {
                    return true;
                }
            }
            for( const npc &person : owner.all_npcs() ) {
                if( !person.is_dead_state() && who.attitude_to( person ) == Creature::Attitude::HOSTILE &&
                    who.sees( area, person ) ) {
                    return true;
                }
            }
            return false;
        };
        const auto start_idle_wait = [&] {
            // Spread idle movement and perception checks across simulation steps.
            motion.idle_until = now + 8s + 200ms * ( motion.id.value % 41 );
            motion.next_idle_probe = now + 50ms * ( 1 + motion.id.value % 10 );
            motion.idle_hp = who.get_hp();
        };
        const bool was_idle = motion.idle_until.has_value();
        bool idle_step = false;
        if( motion.idle_until ) {
            bool alerted = !idle_candidate() || who.get_hp() < motion.idle_hp;
            if( !alerted && now >= motion.next_idle_probe ) {
                motion.next_idle_probe = now + 500ms;
                alerted = senses_danger();
            }
            if( !alerted && now < *motion.idle_until ) {
                return;
            }
            idle_step = !alerted;
            motion.idle_until.reset();
        }

        // Native decisions can spend moves on attacks or interaction. Use that cost
        // for readiness and leave the classic move ledger available to native code.
        const int previous_moves = who.get_moves();
        on_out_of_scope restore_moves( [&who, previous_moves]() {
            who.set_moves( previous_moves );
        } );
        who.set_moves( speed );
        who.made_footstep = false;
        who.plan();
        if( !was_idle && idle_candidate() && !senses_danger() ) {
            start_idle_wait();
            who.process_triggers();
            return;
        }
        idle_step = idle_step && idle_candidate() && !senses_danger();
        if( idle_step ) {
            start_idle_wait();
        }
        const creature_progress::decision observed( who );
        who.move_with_destination( [&]( const tripoint_bub_ms &tile, float ) {
            const int cost = who.calc_movecost( area, who.pos_bub( area ), tile );
            if( cost <= 0 ) {
                return false;
            }
            motion.destination = tile_center( area.get_abs( tile ) );
            if( motion.destination->z == start_tile.z() ) {
                if( idle_step ) {
                    // An idle shuffle covers a small part of a tile. Use full
                    // strides for pursuit, escape and responding to stimuli.
                    const world_position start = core.position_of( motion.id ).value();
                    const double dx = motion.destination->x - start.x;
                    const double dy = motion.destination->y - start.y;
                    const double fraction = std::min( 1.0, 0.18 / std::hypot( dx, dy ) );
                    motion.destination->x = start.x + dx * fraction;
                    motion.destination->y = start.y + dy * fraction;
                } else if( const Creature *target = who.attack_target() ) {
                    const world_position goal = target == &actor ? player_position() :
                                                saved_position( *target );
                    motion.destination = pursuit_waypoint( core.position_of( motion.id ).value(),
                                                           goal, *motion.destination );
                }
            }
            // The continuous step measures actual distance. Native stagger cost
            // scales grid steps by progress toward the target, which can be near zero.
            motion.movement_cost = cost;
            return true;
        }, idle_step );
        const int spent = std::max( 0, speed - who.get_moves() );
        if( observed.release_source() && !observed.target() && !observed.bash() ) {
            // A transformation can replace the entire special map inside call().
            const int style = attack_animation( *observed.release_source(), observed.released_id() );
            if( !who.is_dead() && who.get_hp() > 0 ) {
                monster_attack::play_instant( motion.id.value, style, now );
            }
#if defined(TILES) && defined(ENABLE_FP3D)
            // The old position is independently visibility-filtered per viewer.
            // Never transmit a hidden destination or a despawned monster ID.
            if( style == monster_attack::teleport && who.pos_abs() != start_tile ) {
                fp3d_spell_fx::departure( start_tile, fp3d_spell_fx::element::arcane );
            } else if( ( who.is_dead() || who.get_hp() <= 0 ) && style != monster_attack::detonate ) {
                using fp3d_spell_fx::element;
                fp3d_spell_fx::departure( start_tile, style == monster_attack::takeoff ? element::wind :
                                          style == monster_attack::fuse ? element::acid :
                                          style == monster_attack::spore_burst ? element::nature : element::shadow );
            }
#endif
        }
        if( observed.target() || observed.bash() ) {
            monster_attack::flashes().erase( motion.id.value );
            const auto origin = saved_position( who );
            const auto &obstacle = observed.bash();
            const auto aim = obstacle ? tile_center( obstacle->site ) : saved_position( *observed.target() );
            const auto total = std::chrono::milliseconds( std::max<long long>( 2,
                               ( 1000LL * std::max( 25, spent ) + speed - 1 ) / speed ) );
            // Native heavy bashes previously used fling_path at distance .45
            // (100 + 110 + 115 * .45 ms). Keep their earlier impact.
            const auto windup = obstacle && obstacle->heavy ? std::min( 262ms, total - 1ms ) :
                                std::max( 1ms, total * 2 / 5 );
            motion.pending_melee = monster_motion::swing{ obstacle ? 0 : observed.target()->realtime_entity_id(),
                                   aim.x - origin.x, aim.y - origin.y, total - windup,
                                   observed.special_id(), who.type->id, spent, obstacle };
            motion.destination.reset();
            motion.idle_until.reset();
            who.realtime_next_decision = now + windup;
            creature_progress::actions[motion.id.value] = {
                now, who.realtime_next_decision, 0.f, true,
                attack_animation( *who.type, observed.special_id() )
            };
            who.process_triggers();
            return;
        }
        const double wait_moves = motion.destination && motion.destination->z != start_tile.z() ?
                                  std::max( static_cast<double>( spent ), motion.movement_cost ) :
                                  motion.destination ? spent : std::max( 25, spent );
        who.realtime_next_decision = now + std::chrono::milliseconds(
                                   static_cast<int>( std::ceil( 1000.0 * wait_moves / speed ) ) );
        if( observed.completed() && spent > 0 && !motion.destination ) {
            creature_progress::cooldown( motion.id.value, now, who.realtime_next_decision );
        }
        who.process_triggers();
        if( who.pos_abs() != start_tile || who.is_dead() ) {
            core.set_position( motion.id, saved_position( who ) );
            motion.destination.reset();
            return;
        }
    }
    if( !motion.destination ) {
        return;
    }
    if( motion.destination->z != start_tile.z() ) {
        if( now >= who.realtime_next_decision ) {
            const tripoint_abs_ms target = containing_tile( *motion.destination );
            who.move_to( area.get_bub( target ), false, false, 1.0f, false );
            core.set_position( motion.id, tile_center( who.pos_abs() ) );
            motion.destination.reset();
        }
        return;
    }
    const world_position start = core.position_of( motion.id ).value();
    const double dx = motion.destination->x - start.x;
    const double dy = motion.destination->y - start.y;
    const double remaining = std::hypot( dx, dy );
    if( remaining < 1e-7 ) {
        motion.destination.reset();
        return;
    }
    const double seconds = std::chrono::duration<double>( elapsed ).count();
    // Keep monster locomotion independent of player and NPC speed tuning.
    // Native decisions, action costs and special attacks keep their original speed.
    const double stride = std::min( { remaining, 0.5,
                                      monster_stride_multiplier * seconds * speed / motion.movement_cost } );
    const monster_collision collision( area, who );
    const auto policy = !motion.idle_until && !who.is_wandering() ? stride_policy::avoid_peers :
                        stride_policy::direct;
    const std::optional<world_position> moved =
        core.move_actor( motion.id, stride * dx / remaining, stride * dy / remaining,
                         collision, {}, policy );
    if( !moved || std::hypot( moved->x - start.x, moved->y - start.y ) < 1e-7 ) {
        motion.destination.reset();
        return;
    }
    const tripoint_abs_ms tile = containing_tile( *moved );
    if( start_tile != tile ) {
        who.made_footstep = false;
        const std::array<double, 2> offset{ moved->x - tile.x(), moved->y - tile.y() };
        if( !who.move_to( area.get_bub( tile ), false, true, 1.0f, false, offset ) ) {
            core.set_position( motion.id, start );
            motion.destination.reset();
            return;
        }
        if( who.is_dead() ) {
            motion.destination.reset();
            return;
        }
        who.process_triggers();
        area.creature_in_field( who );
        if( who.pos_abs() != tile ) {
            core.set_position( motion.id, saved_position( who ) );
            motion.destination.reset();
        } else if( motion.destination && tile != containing_tile( *motion.destination ) ) {
            // A lateral crossing changes terrain costs and the native path origin.
            motion.destination.reset();
        }
    }
    if( motion.destination && std::hypot( moved->x - motion.destination->x,
                                         moved->y - motion.destination->y ) < 1e-7 ) {
        motion.destination.reset();
    }
}

} // namespace realtime
