#if defined(TILES) && defined(ENABLE_FP3D)

#include "modern_throw.h"
#include "modern_reach.h"
#include "fp3d_reach.h"
#include "weapon_guard.h"
#include "game.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <ctime>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <SDL3/SDL.h>

#include "action.h"
#include "avatar.h"
#include "avatar_action.h"
#include "activity_actor_definitions.h"
#include "activity_type.h"
#include "cached_options.h"
#include "calendar.h"
#include "cata_imgui.h"
#include "cata_scope_helpers.h"
#include "cata_tiles.h"
#include "crafting.h"
#include "creature_tracker.h"
#include "realtime_item_work.h"
#include "fp3d_drink.h"
#include "realtime_craft_output.h"
#include "mutation.h"
#include "options.h"
#include "fp3d_attack_bar.h"
#include "fp3d_reload_ring.h"
#include "fp3d_realtime_range.h"
#include "fp3d_realtime_sct.h"
#include "fp3d_realtime_2d_pose.h"
#include "fp3d_compositor.h"
#include "fp3d_construction.h"
#include "construction.h"
#include "fp3d_crafting.h"
#include "fp3d_hud.h"
#include "fp3d_input.h"
#include "fp3d_performance.h"
#include "fp3d_interaction.h"
#include "fp3d_vehicle_panel.h"
#include "fp3d_realtime_approach.h"
#include "fp3d_journal.h"
#include "fp3d_modern_ui.h"
#include "fp3d_spell_mode.h"
#include "fp3d_abilities.h"
#include "fp3d_spell_preview.h"
#include "fp3d_spell_fx.h"
#include "magic_spell_effect_helpers.h"
#include "scoped_rng.h"
#include "magic.h"
#include "event_bus.h"
#include "flag.h"
#include "fp3d_use_menu.h"
#include "fp3d_multiplayer.h"
#include "fp3d_npc_dialogue.h"
#include "effect_on_condition.h"
#include "fp3d_room_chat.h"
#include "fp3d_admission.h"
#include "fp3d_respawn.h"
#include "fp3d_respawn_picker.h"
#include "fp3d_spawn.h"
#include "main_menu.h"
#include "fp3d_item_registry.h"
#include "worldfactory.h"
#include "fp3d_map.h"
#include "fp3d_quick_menu.h"
#include "fp3d_nearby.h"
#include "fp3d_reload_wheel.h"
#include "fp3d_regression.h"
#include "fp3d_ui_language.h"
#include "gun_mode.h"
#include "input_context.h"
#include "item.h"
#include "item_location.h"
#include "level_cache.h"
#include "map.h"
#include "messages.h"
#include "npc.h"
#include "output.h"
#include "realtime_modal_input.h"
#include "realtime_notifications.h"
#include "realtime_regions.h"
#include "realtime_spell_study.h"
#include "realtime_spell_cast.h"
#include "realtime_spell_choice.h"
#include "realtime_pull.h"
#include "realtime_robot.h"
#include "monattack.h"
#include "monster.h"
#include "monexamine.h"
#include "realtime_player_simulation.h"
#include "realtime_world_session.h"
#include "realtime_collision.h"
#include "realtime_interaction_watch.h"
#include "pathfinding.h"
#include "realtime_door_activity.h"
#include "realtime_vehicle.h"
#include "realtime_scheduler.h"
#include "ret_val.h"
#include "sdltiles.h"
#include "talker.h"
#include "talker_topic.h"
#include "translations.h"
#include "ui_manager.h"
#include "uilist.h"
#include "veh_type.h"
#include "vehicle.h"
#include "vpart_position.h"

namespace
{
// Show geometry, not the occupied squares consulted by random_spell_targets.
// A missing dot must not give away a creature the caster cannot see.
std::set<tripoint_bub_ms> random_search_area( spell_effect::override_parameters params,
        const tripoint_bub_ms &center )
{
    params.aoe_radius = params.range;
    auto area = spell_effect::spell_effect_blast( params, center, center );
    area.erase( center );
    return area;
}

std::set<tripoint_bub_ms> random_cast_area( const spell &sp, avatar &caster )
{
    const auto origin = caster.pos_bub();
    const spell_effect::override_parameters params( sp, caster );
    auto centers = random_search_area( params, origin );
    if( sp.effect() != "summon" ) {
        return centers;
    }
    // A random summon first chooses a ground tile, then scatters around it.
    // This union is an envelope. Occupancy is resolved only during casting.
    std::set<tripoint_bub_ms> area;
    map &here = get_map();
    for( const auto &p : centers ) {
        if( here.inbounds( p ) && caster.sees( here, p ) && !here.veh_at( p ) ) {
            area.merge( spell_effect::spell_effect_blast( params, origin, p ) );
        }
    }
    area.erase( origin );
    return area;
}

// The eight vortex effects pick a random hostile around the aimed square.
// Draw the union of their search areas, never the list of actual occupants.
std::set<tripoint_bub_ms> vortex_search_area( const spell &sp, avatar &caster,
        const tripoint_bub_ms &center )
{
    std::set<tripoint_bub_ms> area;
    std::set<std::pair<int, bool>> shapes;
    for( const auto &extra : sp.id()->additional_spells ) {
        if( !extra.id.is_valid() || extra.self ) {
            continue;
        }
        const spell child = extra.get_spell( caster, sp.get_effective_level() );
        if( !child.has_flag( spell_flag::RANDOM_TARGET ) || child.has_flag( spell_flag::RANDOM_AOE ) ) {
            continue;
        }
        const spell_effect::override_parameters params( child, caster );
        if( shapes.emplace( params.range, params.ignore_walls ).second ) {
            area.merge( random_search_area( params, center ) );
        }
    }
    return area;
}

// area_push walks passable neighbours from the target, independently of
// the parent's cone. The repeated push covers the same ground both times.
void preview_pressure_wave( fp3d_spell_mode::preview &result, const spell &sp, avatar &caster,
                            const tripoint_bub_ms &center, const std::set<tripoint_bub_ms> &cone )
{
    map &here = get_map();
    for( const auto &extra : sp.id()->additional_spells ) {
        if( extra.id.str() != "shipwrecker_push" || !extra.id.is_valid() ||
            extra.id->effect_name != "area_push" ) {
            continue;
        }
        area_expander wave;
        wave.max_range = extra.get_spell( caster, sp.get_effective_level() ).aoe( caster );
        if( wave.max_range <= 0 ) {
            return;
        }
        wave.run( center );
        // A guest's daylight sight can extend beyond its synchronized map.
        // Intersect the unique expansion nodes with the same square as peer_map
        // before counting or sending them. Do not truncate a row mid-wave.
        const auto origin = caster.pos_bub();
        for( const auto &node : wave.area ) {
            const auto &p = node.position;
            if( std::abs( p.x() - origin.x() ) <= MAX_VIEW_DISTANCE &&
                std::abs( p.y() - origin.y() ) <= MAX_VIEW_DISTANCE &&
                !cone.count( p ) && here.inbounds( p ) && caster.sees( here, p ) ) {
                result.wave.push_back( here.get_abs( p ) );
            }
        }
        break;
    }
}
} // namespace

fp3d_spell_mode::preview fp3d_spell_mode::footprint( avatar &caster, const spell &sp,
        const tripoint_abs_ms &target, const std::string &source_type )
{
    const scoped_rng_restore preserve;
    preview result{ target, false, false, {} };
    map &here = get_map();
    const auto tile = here.get_bub( target );
    const bool automatic = tile == caster.pos_bub() && realtime::peer_centered_spell( caster, sp ) &&
                           ( sp.range( caster ) <= 0 || sp.is_valid_target( spell_target::none ) );
    if( realtime::peer_random_spell( sp ) ) {
        if( tile != caster.pos_bub() || caster.is_blind() || !source_type.empty() ) {
            return result;
        }
        result.variable = true;
        for( const auto &p : random_cast_area( sp, caster ) ) {
            if( here.inbounds( p ) && caster.sees( here, p ) &&
                ( sp.effect() != "summon" || ( here.passable( p ) && !here.veh_at( p ) ) ) ) {
                result.area.push_back( here.get_abs( p ) );
            }
        }
        result.valid = !result.area.empty();
        return result;
    }
    if( sp.id().str() == "druid_summon_brambles" ) {
        if( !realtime::valid_script_tile( caster, sp, target ) ) {
            return result;
        }
        result.valid = true;
        result.variable = true;
        std::set<tripoint_bub_ms> branches;
        for( const auto &child : { "druid_summon_brambles_arc", "druid_summon_brambles_line" } ) {
            const spell branch{ spell_id( child ) };
            if( branch.is_target_in_range( caster, tile ) && branch.is_valid_target( caster, tile ) ) {
                auto area = calculate_spell_effect_area( branch, tile, caster );
                include_spell_impacts( branch, tile, caster, area );
                branches.insert( area.begin(), area.end() );
            }
        }
        for( const auto &p : branches ) {
            if( p.z() == tile.z() && here.inbounds( p ) && caster.sees( here, p ) ) {
                result.area.push_back( here.get_abs( p ) );
            }
        }
        return result;
    }
    if( realtime::script_aim( sp.id().str() ) ) {
        result.valid = realtime::valid_script_tile( caster, sp, target );
        if( result.valid ) {
            result.area.push_back( target );
        }
        return result;
    }
    if( !automatic && ( sp.has_flag( spell_flag::RANDOM_TARGET ) || sp.is_valid_target( spell_target::none ) ||
                        !realtime::pointer_spell_target( caster, sp, tile ) ) ) {
        return result;
    }
    result.valid = true;
    // An item spell can have a valid pointer but still overlap another
    // player. Keep the affected tiles visible and mark the aim as invalid.
    if( !source_type.empty() ) {
        result.valid = realtime::equipped_spell_target( caster, sp, tile );
    }
    // Never pre-roll a variable area or a teleport landing site.
    const bool vortex = sp.id().str() == "voidmage_horizon_vortex" &&
                        sp.get_src().str() == "magiclysm" && sp.has_flag( spell_flag::WONDER );
    const bool shipwrecker = sp.id().str() == "storm_shipwrecker" && sp.get_src().str() == "magiclysm";
    result.variable = sp.has_flag( spell_flag::RANDOM_AOE ) || sp.has_flag( spell_flag::WONDER );
    if( sp.effect() == "dash" && realtime::peer_ground_spell( sp ) ) {
        for( const auto &p : realtime::spell_dash_path( caster, tile ) ) {
            result.area.push_back( here.get_abs( p ) );
        }
        result.valid = !result.area.empty();
        return result;
    }
    if( result.variable && !vortex ) {
        return result;
    }
    if( sp.effect() == "short_range_teleport" && sp.has_flag( spell_flag::TARGET_TELEPORT ) &&
        sp.aoe( caster ) > 0 ) {
        result.variable = true;
    }
    auto area = vortex ? vortex_search_area( sp, caster, tile ) :
                calculate_spell_effect_area( sp, tile, caster );
    include_spell_impacts( sp, tile, caster, area, true );
    // A moving enemy can carry the secondary blast beyond the first circle.
    // Keep the visible footprint and flag danger without exposing hidden actors.
    const bool check_party = !realtime::online_guests().empty() &&
                             ( automatic || shipwrecker || sp.id().str() == "kelvinist_set_everyone_on_fire" ) &&
                             !realtime::peer_support_spell( sp );
    if( sp.effect() == "summon" ) {
        filter_peer_summon_sites( sp, tile, area );
    }
    for( const auto &p : area ) {
        if( p.z() == tile.z() && here.inbounds( p ) && caster.sees( here, p ) ) {
            if( check_party ) {
                const Creature *other = get_creature_tracker().creature_at( p );
                if( other && other != &caster && other->is_avatar() && caster.sees( here, *other ) ) {
                    result.valid = false;
                }
            }
            if( result.area.size() == max_preview_tiles ) {
                // An incomplete footprint would suggest false safe spots.
                result.area.clear();
                break;
            }
            result.area.push_back( here.get_abs( p ) );
        }
    }
    // Actor-only blasts and beams lose their empty tiles in
    // calculate_spell_effect_area. Show the whole shape without treating
    // those extra tiles as victims in the party check above.
    if( sp.get_src().str() == "magiclysm" && !sp.is_valid_target( spell_target::ground ) &&
        ( sp.is_valid_target( spell_target::hostile ) || sp.is_valid_target( spell_target::ally ) ) &&
        ( sp.shape() == spell_shape::line || sp.aoe( caster ) > 0 ) ) {
        for( const auto &p : sp.effect_area( caster.pos_bub(), tile, caster ) ) {
            if( !area.count( p ) && p.z() == tile.z() && here.inbounds( p ) && caster.sees( here, p ) ) {
                result.area.push_back( here.get_abs( p ) );
            }
        }
    }
    if( shipwrecker && !result.area.empty() ) {
        preview_pressure_wave( result, sp, caster, tile, area );
    }
    return result;
}

namespace
{

const activity_id wait_activity( "ACT_WAIT" );
const activity_id reload_activity( "ACT_RELOAD" );

bool is_reload_menu( action_id action )
{
    return action == ACTION_RELOAD_ITEM || action == ACTION_RELOAD_WEAPON ||
           action == ACTION_RELOAD_WIELDED;
}


gun_mode ranged_mode( avatar &actor )
{
    const item_location weapon = actor.get_wielded_item();
    const gun_mode mode = weapon && weapon->is_gun() ? weapon->gun_current_mode() : gun_mode();
    return mode && !mode.melee() ? mode : gun_mode();
}

std::vector<fp3d_quick_menu::entry> realtime_tile_entries( const avatar &actor, map &here,
        const fp3d_targeting::target &target, bool vehicle_controls )
{
    const tripoint_bub_ms tile = here.get_bub( target.position );
    auto entries = fp3d_interaction::context_2d_entries( tile, actor, here, &target );
    const auto seat = here.veh_at( tile ).part_with_feature( VPFLAG_BOARDABLE, true );
    const bool blocked_boarding = !actor.in_vehicle && seat &&
                                  !realtime::can_board_mount( here, seat->vehicle(), seat->part_index(), actor.posz() );
    if( actor.is_mounted() && tile == actor.pos_bub( here ) ) {
        entries.insert( entries.begin(), { fp3d_ui::text( "Dismount", "下坐骑" ),
                        fp3d_ui::text( "Choose where to dismount.", "选择下坐骑的位置。" ),
                        ACTION_NULL, "REALTIME_DISMOUNT" } );
    }
    entries.erase( std::remove_if( entries.begin(), entries.end(), [&]( const auto & entry ) {
        switch( entry.action ) {
            case ACTION_NULL:
                if( entry.command && std::string_view( entry.command ) == "FP3D_EXIT_SEAT" ) {
                    const auto chassis = realtime::passenger_vehicle( here, actor );
                    return !chassis || !realtime::passenger_exit_clear( here, actor, *chassis, tile );
                }
                return !entry.command || std::string_view( entry.command ) == "FP3D_ATTACK" ||
                       ( blocked_boarding && std::string_view( entry.command ) == "FP3D_BOARD_SEAT" );
            case ACTION_FIRE:
                return true;
            case ACTION_GRAB:
                return actor.get_grab_type() == object_type::NONE &&
                       ( ( here.veh_at( tile ) && !realtime::hand_cart( here.veh_at( tile )->vehicle() ) ) ||
                         actor.in_vehicle || actor.is_hauling() );
            case ACTION_CONTROL_VEHICLE:
                return !vehicle_controls;
            default:
                return false;
        }
    } ), entries.end() );
    if( blocked_boarding ) {
        for( auto &entry : entries ) {
            if( entry.action == ACTION_CONTROL_VEHICLE ) {
                entry.enabled = false;
                entry.description = fp3d_ui::text( "The vehicle must be stopped and the seat free.",
                                                   "车辆须停稳，且座位须可用。" );
            }
        }
    }
    if( !entries.empty() && entries.front().command &&
        std::string_view( entries.front().command ) == "MODERN_2D_TRAVEL" ) {
        auto &travel = entries.front();
        travel.enabled &= !actor.in_vehicle && ( here.passable( tile ) ||
                          ( !actor.is_mounted() && actor.get_pathfinding_settings().allow_open_doors &&
                            realtime::walkable_door( here, tile ) ) );
        if( travel.enabled && blocked_boarding ) {
            travel.enabled = false;
            travel.description = fp3d_ui::text( "The vehicle must be stopped and the seat free.",
                                               "车辆须停稳，且座位须可用。" );
        }
        if( travel.enabled && actor.is_mounted() &&
            !realtime::mounted_travel_tile( here, actor, target.position ) ) {
            travel.enabled = false;
            travel.description = fp3d_ui::text( "Your mount cannot travel here.", "坐骑无法自动前往此处。" );
        }
        if( travel.enabled ) {
            travel.description = actor.is_mounted() ?
                                 fp3d_ui::text( "Ride to this tile in real time.", "实时骑乘前往此地块。" ) :
                                 fp3d_ui::text( "Walk to this tile in real time.", "实时步行前往此地块。" );
        }
    }
    if( !actor.in_vehicle && !actor.is_mounted() && tile != actor.pos_bub() &&
        here.partial_con_at( tile ) && actor.sees( here, tile ) ) {
        entries.insert( entries.begin(), {
            fp3d_ui::text( "Unfinished construction", "未完工的工地" ),
            fp3d_ui::text( "Resume work or recover materials.", "继续施工或取回材料。" ),
            ACTION_EXAMINE, "REALTIME_BUILD_SITE"
        } );
    }
    return entries;
}

std::string_view tile_command( const fp3d_quick_menu::entry &entry )
{
    return entry.command ? entry.command : "";
}

using fp3d_interaction::driving_action;
using fp3d_interaction::tile_interaction;
using fp3d_interaction::tile_npc;
using fp3d_interaction::interaction_in_range;
using fp3d_interaction::tile_action_reach;
using fp3d_interaction::vertical_approach;

std::optional<realtime::cabin_cargo> pointed_cabin_cargo( const map &here, avatar &you,
        const point *click, std::optional<realtime::cabin_destination> *walk )
{
    const auto *car = realtime::passenger_vehicle( here, you );
    std::array<double, 2> fraction;
    const auto local = modern_2d_pointer_hit( fraction, click );
    if( !car || !local ) {
        return std::nullopt;
    }
    const auto abs = here.get_abs( *local );
    const auto pose = fp3d_realtime_2d_pose::rendered_vehicle( *car );
    const realtime::world_position hit{ abs.x() + fraction[0], abs.y() + fraction[1], abs.z() };
    if( walk ) {
        *walk = realtime::pick_cabin_destination( here, you, pose, hit );
    }
    return realtime::pick_cabin_cargo( here, you, pose, hit );
}

std::string execute_panel_operation( const fp3d_modern_ui::realtime_operation &operation,
                                     avatar &actor, map &here )
{
    if( const auto *note = std::get_if<fp3d_modern_ui::map_note_edit>( &operation ) ) {
        std::string feedback;
        fp3d_map::write_note( note->position, note->text, feedback );
        return feedback;
    }

    if( const auto *change = std::get_if<fp3d_modern_ui::recipe_favorite>( &operation ) ) {
        return fp3d_crafting::set_favorite( actor, change->id, change->favorite ) ?
               std::string() : fp3d_ui::text( "This recipe is no longer available. Refresh the Crafting tab.",
                       "配方已不在可用列表中，请刷新制作页。" );
    }
    if( const auto *ability = std::get_if<fp3d_abilities::ability_request>( &operation ) ) {
        // Only requests with all choices already made can run inside a simulation step.
        const auto *bio = std::get_if<fp3d_abilities::bionic_request>( ability );
        const auto *trait = std::get_if<trait_id>( ability );
        if( ( trait && !fp3d_abilities::direct_mutation( actor, *trait ) ) ||
            ( bio && ( bio->control != fp3d_abilities::bionic_control::fuel || !bio->fuel_percent ) ) ) {
            return fp3d_ui::text( "This action is unavailable in the realtime preview.",
                                   "实时预览暂不支持此操作。" );
        }
        bool close = false;
        return fp3d_abilities::execute( actor, *ability, close ) ? std::string() :
               fp3d_ui::text( "This ability is no longer available.", "该能力当前不可用。" );
    }
    if( const auto *install = std::get_if<fp3d_modern_ui::gunmod_install>( &operation ) ) {
        if( fp3d_inventory::accessible( install->mod, actor, here ) &&
            fp3d_inventory::accessible( install->gun, actor, here ) &&
            realtime::start_gunmod( actor, install->gun, install->mod, install->method, install->shown ) ) {
            return {};
        }
        return fp3d_ui::text( "The selected modification can no longer be installed.",
                              "\u9009\u4e2d\u7684\u914d\u4ef6\u73b0\u5728\u65e0\u6cd5\u5b89\u88c5\u3002" );
    }
    if( const auto *aid = std::get_if<fp3d_modern_ui::self_treatment>( &operation ) ) {
        return firstaid_activity_actor::start_realtime( actor, aid->supply, aid->part ) ?
               std::string() : fp3d_ui::text( "You can no longer apply this treatment.", "当前无法继续治疗该部位。" );
    }
    if( const auto *pour = std::get_if<realtime::liquid_pour>( &operation ) ) {
        return realtime::start_liquid_pour( actor, *pour ) ? std::string() :
               fp3d_ui::text( "The liquid or destination has changed.", "液体或倒入地点已变化。" );
    }
    if( const auto *seal = std::get_if<realtime::open_seal>( &operation ) ) {
        return realtime::open_container_seal( actor, *seal ) ? std::string() :
               fp3d_ui::text( "You can no longer open this seal.", "当前无法拆封该容器。" );
    }
    if( const auto *unload = std::get_if<realtime::container_unload>( &operation ) ) {
        return realtime::start_container_unload( actor, *unload ) ? std::string() :
               fp3d_ui::text( "The container or its contents are no longer available.",
                              "容器或其中的物品已不可用。" );
    }
    if( const auto *job = std::get_if<realtime::device_job>( &operation ) ) {
        return realtime::start_device_job( actor, *job ) ? std::string() :
               fp3d_ui::text( "The device or selected files are no longer available.",
                              "设备或选中的文件已不可用。" );
    }
    if( const auto *browse = std::get_if<fp3d_modern_ui::browse_device>( &operation ) ) {
        return efile_activity_actor::start_realtime_browse( actor, browse->device ) ?
               std::string() : fp3d_ui::text( "Cannot browse this device now.", "当前无法浏览此设备。" );
    }
    if( const auto *study = std::get_if<fp3d_modern_ui::study_book>( &operation ) ) {
        item_location book = study->book;
        if( !read_activity_actor::valid_realtime_source( actor, book, study->device ) ||
            ( study->goal != realtime::reading_goal::once && !actor.can_study_until_level( *book ) ) ) {
            return fp3d_ui::text( "You can no longer study this book.", "当前无法继续研读这本书。" );
        }
        realtime::start_reading( actor, book, study->device, study->goal );
        return std::string();
    }
    const auto &items = std::get<fp3d_inventory::operation>( operation );
    if( items.kind == fp3d_inventory::operation_kind::place ) {
        for( const auto &part : items.items ) {
            if( !fp3d_inventory::accessible( part.first, actor, here ) ||
                !part.first->is_owned_by( actor, true ) ||
                ( realtime::would_spill_on_stow( *part.first ) &&
                  ( items.to_vehicle || !actor.is_wielding( *part.first ) ) ) ) {
                return fp3d_ui::text( "Only accessible items that won't spill can be moved.",
                                       "只能移动有权取用且不会洒出的物品。" );
            }
            const bool single_held_drop = items.strict_destination && items.items.size() == 1 &&
                                          actor.can_drop( *part.first ).success();
            if( actor.is_worn( *part.first ) ||
                ( part.first == actor.get_wielded_item() && !single_held_drop ) ) {
                return fp3d_ui::text( "Stow equipped items before moving them.",
                                       "请先将装备收进背包再移动。" );
            }
        }
        auto transfer = items;
        transfer.strict_destination = true;
        std::string feedback;
        fp3d_inventory::execute( transfer, actor, here, &feedback );
        return feedback;
    }
    if( items.kind == fp3d_inventory::operation_kind::insert ) {
        if( !items.destination || !items.destination->is_owned_by( actor, true ) ||
            std::any_of( items.items.begin(), items.items.end(), [&]( const auto &part ) {
        return !part.first || !part.first->is_owned_by( actor, true ) || realtime::would_spill_on_stow( *part.first );
        } ) ) {
            return fp3d_ui::text( "Only available items that won't spill can be moved into an available container.",
                                 "只能将有权取用且不会洒出的物品放入有权使用的容器。" );
        }
    }
    if( items.kind == fp3d_inventory::operation_kind::use ) {
        if( items.items.size() != 1 ) {
            return _( "The item is no longer available." );
        }
        item_location target = items.items.front().first;
        if( items.use_method == fp3d_inventory::drink_contents ||
            items.use_method == fp3d_inventory::purify_selected ) {
            std::string feedback;
            fp3d_inventory::execute( items, actor, here, &feedback );
            return feedback;
        }
        if( items.use_method.rfind( realtime::craft_tank_prefix, 0 ) == 0 ) {
            if( !items.activate_relic && fp3d_inventory::accessible( target, actor, here ) &&
                fp3d_crafting::resume( actor, target, items.use_method ) ) {
                return {};
            }
            return fp3d_ui::text( "The craft or tank is no longer available.",
                                  "半成品或所选储罐已不可用。" );
        }
        if( items.use_method == fp3d_inventory::eject_cell ) {
            if( fp3d_inventory::remove_cell( target, actor, here ) ) {
                return {};
            }
            return fp3d_ui::text( "Cannot unload this tool.", "目前无法卸下此工具的供能部件。" );
        }
        if( items.use_method == fp3d_inventory::wash_selected ) {
            if( fp3d_inventory::wash_one( target, actor, here ) ) {
                return {};
            }
            return fp3d_ui::text( "Check light, washing tool, water and soap.", "请检查光照、洗涤工具、水和清洁剂。" );
        }
        if( items.use_method == fp3d_inventory::reload_from_inventory ) {
            if( fp3d_inventory::start_realtime_inventory_reload( items, actor, here ) ) {
                return {};
            }
            return fp3d_ui::text( "The selected item can no longer be loaded.",
                                  "选中的物品现在无法装填。" );
        }
        if( items.use_method == "MEDITATE" && !items.activate_relic ) {
            if( !target || !target.held_by( actor ) || !target->is_owned_by( actor, true ) ||
                !fp3d_inventory::accessible( target, actor, here ) ||
                ( target->wetness && target->has_flag( flag_id( "WATER_BREAK_ACTIVE" ) ) ) ) {
                return _( "The item is no longer available." );
            }
            std::string feedback;
            if( !fp3d_inventory::execute( items, actor, here, &feedback ) && feedback.empty() ) {
                return _( "The item operation could not be started." );
            }
            return feedback;
        }
        if( target && !items.activate_relic &&
            consume_activity_actor::supports_realtime_consumption( *target, items.use_method ) ) {
            consume_activity_actor::start_realtime_consumption( actor, target );
            return std::string();
        }
        if( !fp3d_inventory::accessible( target, actor, here ) || !target->is_owned_by( actor, true ) ||
            items.activate_relic || !items.use_method.empty() ) {
            return _( "The item is no longer available." );
        }
        if( target->is_book() ) {
            actor.read( target );
            return std::string();
        }
        if( !target->is_craft() ) {
            return _( "The item is no longer available." );
        }
        return fp3d_crafting::resume( actor, target ) ? std::string() :
               _( "You can't continue this craft right now." );
    }
    if( items.kind == fp3d_inventory::operation_kind::wield ) {
        return fp3d_inventory::wield_realtime( items, actor, here );
    }
    if( items.kind == fp3d_inventory::operation_kind::wear ||
        items.kind == fp3d_inventory::operation_kind::takeoff ) {
        return fp3d_inventory::change_realtime_attire( items, actor, here );
    }

    std::string feedback;
    if( !fp3d_inventory::execute( items, actor, here, &feedback ) && feedback.empty() ) {
        feedback = _( "The item operation could not be started." );
    }
    return feedback;
}

std::optional<tripoint_bub_ms> spell_pointer_base( map &here, int range )
{
    const auto &mode = fp3d_spell_mode::selected;
    if( mode && mode->locked_monster ) {
        const auto *mon = realtime::visible_spell_monster( get_avatar(), mode->locked_monster );
        return mon ? std::optional<tripoint_bub_ms>( mon->pos_bub() ) : std::nullopt;
    }
    if( mode && mode->layer_aim && fp3d_compositor::view_3d() ) {
        const auto tile = fp3d_compositor::spell_floor_target( range );
        return tile ? std::optional<tripoint_bub_ms>( here.get_bub( *tile ) ) : std::nullopt;
    }
    if( fp3d_compositor::view_3d() && !fp3d_compositor::overhead() ) {
        const auto tile = fp3d_compositor::firing_target( range );
        return tile ? std::optional<tripoint_bub_ms>( here.get_bub( *tile ) ) : std::nullopt;
    }
    const bool overhead = fp3d_compositor::view_3d();
    const auto hit = overhead ? fp3d_compositor::overhead_context_target() :
                     fp3d_compositor::cursor_context_target();
    if( hit && hit->type == fp3d_targeting::kind::creature ) {
        return here.get_bub( hit->position );
    }
    if( !overhead ) {
        return modern_2d_pointer_tile();
    }
    const auto tile = fp3d_compositor::pointer_tile();
    return tile ? std::optional<tripoint_bub_ms>( here.get_bub( *tile ) ) : std::nullopt;
}

std::optional<tripoint_bub_ms> spell_pointer( map &here, int range )
{
    auto tile = spell_pointer_base( here, range );
    const auto &mode = fp3d_spell_mode::selected;
    if( tile && mode && mode->layer_aim ) {
        tile->z() = get_avatar().posz() + mode->layer;
    }
    return tile;
}

} // namespace

bool fp3d_spell_mode::begin_pointer_spell( avatar &who, const std::string &name,
        const std::optional<tripoint_bub_ms> &pointer )
{
    const spell_id id( name );
    if( !id.is_valid() ) {
        return false;
    }
    map &here = get_map();
    who.magic->clear_opens_spellbook_data();
    get_event_bus().send<event_type::opens_spellbook>( who.getID() );
    who.magic->evaluate_opens_spellbook_data();
    if( who.activity || !who.magic->knows_spell( id ) ||
        who.has_flag( json_character_flag( "CANNOT_ATTACK" ) ) ) {
        return false;
    }
    spell &sp = who.magic->get_spell( id );
    if( !sp.can_cast( who ) ) {
        add_msg( m_info, _( "You cannot cast spells at this moment." ) );
        return false;
    }
    std::optional<tripoint_bub_ms> destination;
    if( sp.range( who ) > 0 && !sp.is_valid_target( spell_target::none ) &&
        !sp.has_flag( spell_flag::RANDOM_TARGET ) ) {
        destination = pointer;
        if( !destination || !realtime::pointer_spell_target( who, sp, *destination ) ) {
            add_msg( m_info, fp3d_ui::text( "Invalid spell target or out of range.", "法术目标无效、受阻或超出射程。" ) );
            return false;
        }
    }
    std::optional<tripoint_abs_ms> script_tile;
    if( realtime::script_aim( id.str() ) && sp.get_src().str() == "magiclysm" ) {
        const auto &tile = pointer;
        if( !tile || !realtime::valid_script_tile( who, sp, here.get_abs( *tile ) ) ) {
            add_msg( m_info, fp3d_ui::text( "Invalid spell target or out of range.", "法术目标无效、受阻或超出射程。" ) );
            return false;
        }
        script_tile = here.get_abs( *tile );
    }
    if( !who.cast_spell( sp, false, destination ) ) {
        return false;
    }
    if( script_tile ) {
        who.activity.coord_set.insert( *script_tile );
    }
    who.magic->last_spell = id;
    if( destination && who.activity.str_values.size() == 2 ) {
        const auto *target = get_creature_tracker().creature_at( *destination );
        who.activity.str_values[1] = "pointer:" + std::to_string( target ? target->realtime_entity_id() : 0 );
    }
    return true;
}

namespace
{
realtime::combat_intent sample_combat( avatar &actor, const map &here,
                                      realtime::world_position origin, const realtime_frame_input &input )
{
    realtime::combat_intent command;
    command.heading_degrees = fp3d_compositor::movement_heading();
    command.primary_held = input.primary_held;
    command.primary_pressed = input.primary_pressed;
    if( weapon_mode::defense_selected( actor ) ) {
        command.primary_pressed = false;
        return command;
    }
    command.reload_pressed = input.reload_pressed;
    command.cancel_pressed = input.cancel_pressed;
    command.cycle_fire_mode = input.cycle_fire_mode;
    const gun_mode mode = input.aim_held ? ranged_mode( actor ) : gun_mode();
    const auto held = actor.get_wielded_item();
    const bool throwing = modern_reach::throw_on_aim( actor, held );
    // A short secondary click opens the tile menu. Wait until that
    // gesture is resolved before arming a throwable or bracing a spear.
    const bool pending_click = input.aim_pressed_at && !input.primary_pressed &&
                               SDL_GetTicksNS() - *input.aim_pressed_at <= SDL_MS_TO_NS( 180 );
    const bool braced = ( input.aim_held || ( input.primary_pressed && input.primary_with_aim ) ) &&
                         !pending_click && modern_reach::range( actor, held );
    command.aim_held = braced || mode || ( throwing && input.aim_held && !pending_click );
    if( !command.aim_held && !command.primary_held && !command.primary_pressed ) {
        return command;
    }

    std::optional<tripoint_abs_ms> tile;
    const bool pointer_view = !fp3d_compositor::view_3d() || fp3d_compositor::overhead();
    std::array<double, 2> fraction{ .5, .5 };
    if( braced ) {
        const auto hit = fp3d_compositor::view_3d() ? fp3d_compositor::interaction_target() :
                         fp3d_compositor::cursor_context_target();
        if( hit && hit->type == fp3d_targeting::kind::creature && hit->position.z() == origin.z ) {
            command.heading_degrees = modern_reach::bearing( *hit, origin.x, origin.y );
            command.aim_point = realtime::world_position{ hit->position.x() + .5, hit->position.y() + .5, origin.z };
            return command;
        }
    }
    if( pointer_view ) {
        if( fp3d_compositor::view_3d() ) {
            tile = fp3d_compositor::pointer_tile();
        } else if( braced ) {
            if( const auto local = modern_2d_pointer_hit( fraction, nullptr ) ) {
                tile = here.get_abs( *local );
            }
        } else if( const auto local = modern_2d_pointer_tile() ) {
            tile = here.get_abs( *local );
        }
        if( !tile ) {
            command.primary_held = false;
            command.primary_pressed = false;
        }
    } else if( braced ) {
        command.aim_camera_pitch_degrees = fp3d_compositor::aim_camera_pitch();
    } else if( command.aim_held ) {
        command.aim_camera_pitch_degrees = fp3d_compositor::aim_camera_pitch();
        tile = fp3d_compositor::firing_target( throwing ? actor.throw_range( *held ) :
                mode->gun_range( &actor ) );
    }
    if( tile ) {
        command.aim_point = realtime::world_position{ tile->x() + fraction[0], tile->y() + fraction[1], tile->z() };
        if( pointer_view ) {
            constexpr double degrees_per_radian = 180.0 / 3.14159265358979323846;
            command.heading_degrees = std::atan2( command.aim_point->x - origin.x,
                                      origin.y - command.aim_point->y ) * degrees_per_radian;
        }
    }
    return command;
}

} // namespace

bool game::run_realtime_world( int day_minutes )
{
    constexpr realtime::player_id local_player{ 1 };
    on_out_of_scope clear_projection( [&] {
        critter_tracker->set_continuous_projection( false );
    } );
    if( new_game ) {
        initialize_turn_weather();
    }
    const bool hosting = fp3d_multiplayer::session_phase() == fp3d_multiplayer::phase::hosting;
    if( hosting && world_generator->active_world ) {
        // The first actor can be registered in the constructor, before the
        // lobby services any requests. Honor independent guest saves first.
        std::uint64_t floor = 0;
        if( !realtime::room_item_index::read_floor( world_generator->active_world->folder_path(),
                fp3d_multiplayer::world_id(), floor ) ) {
            add_msg( m_bad, fp3d_ui::text( "Cannot read room item IDs. Guest saves are blocked.",
                                          "读取房间物品编号失败，已阻止客机存档。" ) );
        } else if( floor ) {
            if( !realtime_checkpoint ) {
                realtime_checkpoint.emplace();
                realtime_checkpoint->day_minutes = day_minutes;
            }
            auto &last = realtime_checkpoint->simulation.last_entity;
            last = std::max( last, floor );
        }
    }
    realtime_world_session world_session( *this, local_player, day_minutes );
    auto &authority = world_session.authority;
    realtime::local_transport transport;
    realtime::game_session session( authority, transport );
    realtime::fixed_step_scheduler scheduler;
    fp3d_multiplayer::admission_server admissions( authority, session );
    fp3d_multiplayer::respawn_picker respawn;
    bool respawn_failed = false;
    const auto entry_position = u.pos_abs();
    const auto local_origin = fp3d_multiplayer::restore_origin( u,
                              world_generator->active_world->folder_path() );
    std::optional<std::chrono::steady_clock::time_point> solo_checkpoint_due;
    // A saved death has already run its effects and settled the inventory.
    if( !hosting && fp3d_multiplayer::awaiting_respawn( u ) && u.is_dead_state() ) {
        uquit = QUIT_WATCH;
    }
    // Keep ownership of the world until an explicit save/exit. QUIT_DIED and
    // QUIT_SUICIDE must never reach the classic graveyard / WORLD_END cleanup.
    const auto session_finished = [&]() {
        if( uquit == QUIT_WATCH ) {
            return false;
        }
        if( uquit == QUIT_NO && u.is_dead_state() ) {
            effect_on_conditions::prevent_death();
            if( !hosting && u.is_dead_state() ) {
                effect_on_conditions::avatar_death();
            }
        }
        if( uquit == QUIT_DIED || uquit == QUIT_SUICIDE ||
            ( uquit == QUIT_NO && u.is_dead_state() ) ) {
            if( hosting && u.in_vehicle ) {
                m.unboard_passenger( u, u.pos_bub( m ) );
            }
            authority.cancel_local_travel();
            authority.cancel_local_interaction();
            if( !u.is_dead_state() ) {
                u.set_part_hp_cur( bodypart_id( "torso" ), 0 );
            }
            uquit = QUIT_WATCH;
            if( hosting ) {
                add_msg( m_bad, fp3d_ui::text( "You have died. The room remains open.",
                                              "你已死亡，联机房间仍保持开启。" ) );
            } else {
                const bool keep = world_generator->active_world->simulation_settings().keep_inventory_on_death;
                if( !m.inbounds( u.pos_abs() ) ) {
                    update_map( u, true );
                }
                if( !fp3d_multiplayer::settle_death( u, m, keep ) ) {
                    // A full tile must not strand the player or destroy the inventory.
                    add_msg( m_warning, fp3d_ui::text( "Cannot place a corpse. Keeping your inventory.",
                                                       "无法放置遗体，已保留随身物品。" ) );
                    fp3d_multiplayer::settle_death( u, m, true );
                }
                solo_checkpoint_due = std::chrono::steady_clock::now() + std::chrono::seconds( 3 );
            }
            return false;
        }
        return uquit != QUIT_NO;
    };
    realtime_frame_input input;
    std::optional<fp3d_targeting::target> pressed_target;
    struct assist_choice {
        realtime::assist_target target;
        bool stop;
    };
    std::optional<assist_choice> pressed_assist;
    std::optional<assist_choice> tile_assist;
    const auto assistance = [&]( std::uint64_t entity,
                                 const tripoint_abs_ms &site ) -> std::optional<assist_choice> {
        if( !hosting ) {
            return std::nullopt;
        }
        for( const auto &guest : fp3d_multiplayer::admission_server::visible_guests() ) {
            const auto &who = *guest.first;
            if( who.pos_abs() != site || ( entity && entity != who.realtime_entity_id() ) ) {
                continue;
            }
            const realtime::assist_target offer{ who.realtime_entity_id(), authority.work_for( who ).work };
            if( offer.work && authority.can_assist( u, offer ) ) {
                return assist_choice{ offer, authority.work_for( u ).helping == offer.entity };
            }
        }
        return std::nullopt;
    };
    std::optional<fp3d_inventory::pickup_site> pressed_site;
    std::optional<realtime::cabin_cargo> pressed_cargo;
    std::optional<realtime::cabin_destination> pressed_cabin;
    std::optional<fp3d_interaction::target_binding> pressed_binding;
    bool running = u.is_running();
    using stance = realtime::movement_stance;
    stance posture = u.is_prone() ? stance::prone : u.is_crouching() ? stance::crouch : stance::walk;
    std::unique_ptr<cataimgui::window> panel;
    std::vector<fp3d_targeting::target> tile_menu_targets;
    std::vector<std::string> tile_menu_labels;
    point tile_menu_anchor;
    std::unique_ptr<cataimgui::window> tile_menu;
    std::optional<int> tile_wheel_camera;
    bool tile_wheel_movement_ready = false;
    bool tile_wheel_restore_no_mouse = false;
    std::optional<fp3d_targeting::target> tile_menu_target;
    std::optional<character_id> tile_menu_person;
    std::optional<realtime::cabin_destination> tile_menu_cabin;
    std::optional<realtime::cabin_cargo> tile_menu_cargo;
    std::optional<realtime::cabin_cargo> pending_cargo;
    std::optional<realtime::cabin_cargo> pickup_cargo;
    std::optional<fp3d_interaction::target_binding> menu_binding;
    std::optional<fp3d_inventory::pickup_site> menu_storage;
    std::optional<tile_interaction> native_action;
    shared_ptr_fast<monster> pending_dismount;
    std::optional<action_id> native_panel_action;
    std::vector<fp3d_interaction::vehicle_panel_target> panel_stations;
    std::optional<std::pair<fp3d_interaction::vehicle_panel_target, driving_action>> pending_drive;
    std::optional<character_id> pending_dialogue;
    std::optional<construction_group_str_id> pending_construction;
    std::optional<fp3d_inventory::operation> pending_deployment;
    std::optional<fp3d_inventory::operation> pending_craft;
    std::optional<fp3d_modern_ui::study_book> pending_spell;
    std::optional<action_id> shortcut;
    bool categories_requested = false;
    std::optional<tripoint_abs_ms> pickup_target;
    std::optional<fp3d_inventory::pickup_site> pickup_source;
    const auto pickup_valid = [&] {
        if( pickup_cargo ) {
            return pickup_cargo->resolve( m, u ).has_value();
        }
        if( !pickup_target ) {
            return true;
        }
        const auto tile = m.get_bub( *pickup_target );
        return square_dist( u.pos_abs(), *pickup_target ) <= 1 &&
               fp3d_interaction::context_visible( tile, u, m ) &&
               ( !pickup_source || ( pickup_source->matches( m ) && m.could_see_items( tile, u ) ) );
    };
    bool nearby_pickup = false;
    std::optional<fp3d_inventory::operation> single_pickup;
    bool pickup_movement_ready = false;
    std::optional<std::string> panel_feedback;
    std::uint64_t sequence = 0;
    using wall_clock = std::chrono::steady_clock;
    fp3d_realtime_sct::clock combat_text_clock;
    SCT.vSCT.clear();
    auto &mutation = fp3d_abilities::aimed_mutation;
    mutation.reset();
    fp3d_spell_mode::selected.reset();
    fp3d_spell_mode::load_shortcuts( world_generator->active_world ?
                                    "local/" + world_generator->active_world->world_name + "/" + u.get_save_id() :
                                    std::string() );
    fp3d_spell_fx::reset();
    std::string held_spell;
    wall_clock::time_point next_spell_stats{};
    on_out_of_scope clear_presentation( [] {
        fp3d_abilities::aimed_mutation.reset();
        fp3d_spell_mode::selected.reset();
        fp3d_spell_mode::buttons = {};
        fp3d_spell_mode::overlay.reset();
        fp3d_spell_fx::reset();
        SCT.vSCT.clear();
        fp3d_compositor::clear_realtime_player_position();
        modern_throw::preview_range = 0;
        modern_reach::reticle = modern_reach::cue::off;
        fp3d_attack_bar::progress.reset();
        fp3d_reload_ring::progress.reset();
        fp3d_realtime_range::radius = 0;
        fp3d_realtime_2d_pose::clear();
        fp3d_compositor::set_realtime_aim_steadiness( std::nullopt, false );
        fp3d_hud::set_realtime_activity_time( std::nullopt );
        fp3d_hud::displayed_work_offer = 0;
        set_realtime_pointer_reticle( std::nullopt );
    } );
    // Only interpolate confirmed on-foot positions. The map origin can change
    // between ticks, so interpolate in absolute coordinates before rebasing.
    using camera_point = fp3d_realtime_2d_pose::position;
    const auto player_point = [&]() {
        const auto p = authority.player_position();
        return camera_point{ p.x, p.y, p.z };
    };
    const auto camera_mode = []() {
        return fp3d_compositor::view_3d() ? static_cast<int>( fp3d_compositor::preferred_camera() ) : -1;
    };
    int previous_camera = camera_mode();
    bool previous_riding = u.in_vehicle;
    bool previous_alive = uquit == QUIT_NO && !u.is_dead_state();
    camera_point camera_to = player_point();
    camera_point camera_from = camera_to;
    const auto publish_camera = [&]( bool advanced ) {
        const auto position = fp3d_realtime_2d_pose::blend( camera_from, camera_to,
                              scheduler.presentation_fraction() );
        const std::array<float, 2> direction = advanced ? authority.player_walk_direction() :
                                              std::array<float, 2>{};
        fp3d_compositor::set_realtime_player_position( position.x, position.y, position.z, direction,
                u.is_running(), u.is_crouching() );
    };
    std::uint64_t last_thrust = 0;
    wall_clock::time_point next_spell_preview{};
    std::string preview_spell;
    std::string preview_source;
    std::optional<tripoint_abs_ms> preview_origin;
    const auto publish_presentation = [&]( bool weapon_raised, bool advanced = false ) {
        if( !advanced ) {
            camera_from = camera_to = player_point();
        }
        publish_camera( advanced );
        const auto reach = authority.reach_feedback( local_player );
        const bool spell_aim = weapon_raised && fp3d_spell_mode::selected && !fp3d_spell_mode::buttons.weapon;
        modern_reach::reticle = weapon_raised && !spell_aim ? reach.status : modern_reach::cue::off;
        if( reach.strike != last_thrust ) {
            last_thrust = reach.strike;
            if( last_thrust ) {
                modern_reach::play_thrust();
            }
        }
        const auto steadiness = ( weapon_raised && mutation ) || spell_aim || modern_reach::active() ? std::optional<float>( 1.f ) :
                                weapon_raised ? authority.aim_steadiness() : std::nullopt;
        fp3d_hud::set_realtime_activity_time( authority.estimated_activity_time(), authority.sleep_rate() );
        fp3d_attack_bar::progress = authority.local_attack_progress();
        if( fp3d_compositor::view_3d() ) {
            const auto interaction = authority.interaction_progress();
            const auto held = u.get_wielded_item();
            const bool burning = held && held->active && held->has_var( "modern_fuse_turns" ) &&
                                 held->countdown_point > calendar::turn && held->countdown_point != calendar::turn_max;
            if( !burning && held_spell.empty() && interaction && ( !fp3d_attack_bar::progress || *interaction < 1.f ) ) {
                fp3d_attack_bar::progress = interaction;
            }
        }
        const auto *reload = u.activity.id() == reload_activity ?
                             dynamic_cast<const reload_activity_actor *>( u.activity.get_actor() ) : nullptr;
        fp3d_reload_ring::progress = fp3d_reload_ring::fraction( reload && reload->is_ammunition_reload(),
                u.activity.moves_total, u.activity.moves_left );
        fp3d_compositor::set_realtime_aim_steadiness( steadiness, weapon_raised );
        set_realtime_pointer_reticle( steadiness );
        const bool overhead = !fp3d_compositor::view_3d() || fp3d_compositor::overhead();
        const gun_mode mode = weapon_raised && overhead ? ranged_mode( u ) : gun_mode();
        auto &overlay = fp3d_spell_mode::overlay;
        const auto &selected = fp3d_spell_mode::selected;
        const auto wand = spell_aim && !selected->wand.empty() ?
                          realtime::wand_spell( u, selected->wand ) : std::nullopt;
        if( spell_aim && ( wand || ( selected->wand.empty() && u.magic->knows_spell( spell_id( selected->id ) ) &&
            ( !selected->automatic || realtime::script_aim( selected->id ) ||
              realtime::peer_random_spell( u.magic->get_spell( spell_id( selected->id ) ) ) ||
              realtime::peer_centered_spell( u, u.magic->get_spell( spell_id( selected->id ) ) ) ) ) ) ) {
            const auto &sp = wand ? *wand : u.magic->get_spell( spell_id( selected->id ) );
            std::optional<tripoint_bub_ms> tile;
            if( realtime::script_aim( selected->id ) ) {
                tile = !held_spell.empty() && !u.activity.coord_set.empty() ?
                       std::optional<tripoint_bub_ms>( m.get_bub( *u.activity.coord_set.begin() ) ) :
                       spell_pointer( m, selected->range );
            } else if( selected->automatic ) {
                tile = u.pos_bub();
            } else if( !held_spell.empty() && !u.activity.coords.empty() ) {
                tile = m.get_bub( u.activity.coords.front() );
            } else {
                tile = spell_pointer( m, selected->range );
            }
            const auto now = wall_clock::now();
            if( !tile ) {
                overlay.reset();
            } else if( !overlay || overlay->target != m.get_abs( *tile ) || preview_spell != selected->id ||
                       preview_source != selected->wand || preview_origin != u.pos_abs() || now >= next_spell_preview ) {
                overlay = fp3d_spell_mode::footprint( u, sp, m.get_abs( *tile ), selected->wand );
                preview_origin = u.pos_abs();
                preview_spell = selected->id;
                preview_source = selected->wand;
                next_spell_preview = now + std::chrono::milliseconds( 100 );
            }
        } else {
            overlay.reset();
        }
        const int radius = mutation ? mutation->range : spell_aim ? ( selected->automatic && !realtime::script_aim( selected->id ) ?
                                               0 : selected->range ) :
                           modern_reach::active() ? modern_reach::range( u, u.get_wielded_item() ) :
                           mode ? mode->gun_range( &u ) : modern_throw::preview_range;
        fp3d_realtime_range::square_spell = ( ( mutation || spell_aim ) && !trigdist ) ||
                                           ( spell_aim && realtime::adjacent_script_aim( selected->id ) );
        fp3d_realtime_range::radius = fp3d_realtime_range::visible_radius(
                                         weapon_raised, overhead || spell_aim || mutation, radius > 0, radius );
    };
    fp3d_compositor::set_input_context( "DEFAULTMODE" );
    fp3d_compositor::set_realtime_scene_time( authority.time().tick.value, 1.0, true );
    publish_presentation( false );
    const auto capture_2d = [&]( bool contiguous ) {
        fp3d_realtime_2d_pose::capture( all_creatures(), contiguous );
        // Match the local tile renderer, including the next ramp segment.
        for( const int z : { u.posz(), u.posz() - 1, u.posz() + 1 } ) {
            if( !m.inbounds_z( z ) ) {
                continue;
            }
            for( const vehicle *car : m.get_cache_ref( z ).vehicle_list ) {
                if( z == u.posz() || car->is_on_ramp ) {
                    fp3d_realtime_2d_pose::capture_vehicle( *car );
                }
            }
        }
    };
    if( !fp3d_compositor::view_3d() ) {
        capture_2d( false );
    }
    ui_manager::invalidate_all_ui_adaptors();
    fp3d_regression::realtime_world_ready();
    refresh_realtime_display();
    auto previous_frame = wall_clock::now();
    auto next_panel_refresh = previous_frame;
    fp3d_performance::idle_snapshot_gate idle_snapshots;
    bool pending_action = false;
    realtime::autosave_schedule save_schedule;
    realtime::notification_queue notifications;
    bool advancing_world = false;
    const auto advance_world = [&]( std::chrono::nanoseconds elapsed, bool live_menu ) {
        restore_on_out_of_scope restore_advancing( advancing_world );
        advancing_world = true;
        if( combat_text_clock.advance( SCT, elapsed ) ) {
            invalidate_main_ui_adaptor();
        }
        const time_point before = calendar::turn;
        const bool was_riding = previous_riding;
        // Both the main loop and live menus advance this scheduler.
        const bool sampling = fp3d_regression::sampling_realtime_frames();
        authority.set_step_sampler( sampling ? &fp3d_regression::stage_sample : nullptr );
        // Both local and admitted remote commands enter this same queue.
        // Collect UDP and ordered input before deciding whether to step early.
        const bool in_window = elapsed >= scheduler.time_until_input_window();
        if( in_window && admissions.initialized() &&
            fp3d_multiplayer::session_phase() == fp3d_multiplayer::phase::hosting ) {
            admissions.collect_motion();
        }
        const bool input_edge = in_window && elapsed < scheduler.time_until_step() &&
                                transport.has_input_edge( authority, authority.time().tick, authority.state_version() );
        const auto update = scheduler.advance( session, elapsed, false, input_edge );
        if( sampling ) {
            fp3d_regression::realtime_frame_finished( update, authority.active_monster_count(),
                    authority.time().tick.value, live_menu );
        }
        const int mode = camera_mode();
        const bool alive = uquit == QUIT_NO && !u.is_dead_state();
        const bool reset_motion = previous_camera != mode || was_riding != u.in_vehicle ||
                                  update.steps > 1 || previous_alive != alive;
        if( update.steps > 0 || reset_motion ) {
            ++fp3d_realtime_2d_pose::presentation_generation;
        }
        previous_alive = alive;
        previous_camera = mode;
        previous_riding = u.in_vehicle;
        fp3d_compositor::set_realtime_scene_time( authority.time().tick.value,
                scheduler.presentation_fraction(), reset_motion );
        if( update.steps > 0 || reset_motion ) {
            const auto next = player_point();
            camera_from = !reset_motion && alive && !u.in_vehicle && mode >= 0 &&
                          fp3d_realtime_2d_pose::smooth_between( camera_to, next ) ? camera_to : next;
            camera_to = next;
            if( reset_motion ) {
                idle_snapshots = {};
                if( !update.steps ) {
                    publish_camera( false );
                    invalidate_main_ui_adaptor();
                }
            }
        }
        if( combat_text_clock.reveal_new( SCT ) ) {
            invalidate_main_ui_adaptor();
        }
        if( fp3d_multiplayer::session_phase() == fp3d_multiplayer::phase::hosting ) {
            if( update.steps > 0 && !admissions.initialized() ) {
                admissions.initialize( session.snapshot( local_player, {} ) );
            }
            admissions.service();
        }
#if defined(_WIN32)
        if( fp3d_npc_dialogue::on_realtime() ) {
            invalidate_main_ui_adaptor();
        }
#endif
        if( !fp3d_compositor::view_3d() ) {
            if( update.steps > 0 || reset_motion ) {
                capture_2d( !reset_motion );
            }
            fp3d_realtime_2d_pose::fraction = scheduler.presentation_fraction();
            if( fp3d_realtime_2d_pose::moving && update.steps == 0 ) {
                invalidate_main_ui_adaptor();
            }
        } else if( reset_motion ) {
            fp3d_realtime_2d_pose::clear();
        }
        if( update.steps > 0 && uquit == QUIT_NO && !u.is_dead_state() ) {
            if( !moves_since_last_save ) {
                // A quicksave from the system menu also starts a new interval.
                save_schedule = {};
            }
            if( moves_since_last_save < std::numeric_limits<int>::max() ) {
                ++moves_since_last_save;
            }
            if( get_option<bool>( "AUTOSAVE" ) ) {
                save_schedule.advance( std::chrono::seconds( to_turns<int>( calendar::turn - before ) ) );
            } else {
                save_schedule = {};
            }
        }
        return update;
    };
    const auto close_tile_menu = [&] {
        if( tile_menu ) {
            tile_menu.reset();
            tile_menu_labels.clear();
            tile_menu_targets.clear();
            tile_wheel_camera.reset();
            tile_wheel_movement_ready = false;
            if( std::exchange( tile_wheel_restore_no_mouse, false ) ) {
                ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NoMouse;
            }
            tile_menu_target.reset();
            tile_assist.reset();
            menu_binding.reset();
            menu_storage.reset();
            tile_menu_person.reset();
            tile_menu_cabin.reset();
            tile_menu_cargo.reset();
            fp3d_compositor::set_input_context( "DEFAULTMODE" );
            invalidate_main_ui_adaptor();
        }
    };
    const auto close_panel = [&] {
        if( panel ) {
            panel.reset();
            pickup_target.reset();
            pickup_source.reset();
            pickup_cargo.reset();
            nearby_pickup = false;
            panel_feedback.reset();
            authority.cancel_local_interaction();
            fp3d_compositor::set_input_context( "DEFAULTMODE" );
            invalidate_main_ui_adaptor();
        }
    };
    const auto open_panel = [&]( int page, bool nearby = false ) {
        if( pickup_target && !pickup_cargo ) {
            pickup_source.emplace( m, m.get_bub( *pickup_target ) );
        }
        nearby_pickup = nearby;
        panel = fp3d_modern_ui::open_realtime( u, m, page, pickup_target, nearby,
                                               pickup_cargo.has_value() );
        pickup_movement_ready = false;
        authority.cancel_local_travel();
        transport.receive_commands();
        input.primary_held = false;
        input.primary_pressed = false;
        input.aim_held = false;
        input.aim_pressed_at.reset();
        publish_presentation( false );
        fp3d_compositor::set_input_context( "REALTIME_PANEL" );
    };
    const auto report_lost_storage = []() {
        add_msg( m_info, fp3d_ui::text( "The target is no longer available.", "目标已失效或超出范围。" ) );
    };
    const auto request_pickup = [&]( std::optional<tripoint_abs_ms> target = std::nullopt ) {
        if( !authority.can_start_interaction() ) {
            add_msg( m_info, _( "You can't pick up anything right now." ) );
            return;
        }
        if( target ) {
            const auto tile = m.get_bub( *target );
            if( !m.inbounds( tile ) || tile.z() != u.posz() || square_dist( u.pos_abs(), *target ) > 1 ||
                !fp3d_interaction::context_visible( tile, u, m ) || !m.accessible_items( tile ) ||
                !m.could_see_items( tile, u ) ) {
                report_lost_storage();
                return;
            }
            // A targeted container always opens its contents, even when empty
            // or holding a single object. G keeps its existing quick pickup.
            if( fp3d_interaction::browse_pickup_target( m, tile ) ) {
                pickup_cargo = realtime::bind_cabin_cargo( m, u, tile );
                pickup_target = target;
                open_panel( -1 );
                return;
            }
        }
        const auto nearby = fp3d_inventory::capture( u, m, target, true );
        fp3d_inventory::operation pick;
        pick.kind = fp3d_inventory::operation_kind::pickup;
        for( const fp3d_inventory::group &group : nearby.groups ) {
            // A bag with contents is one object, not one entry per nested pocket.
            if( !group.nearby || !group.tile || group.container ) {
                continue;
            }
            for( const size_t index : group.entries ) {
                const auto &loc = nearby.entries[index].location;
                if( !fp3d_inventory::accessible( loc, u, m ) ) {
                    continue;
                }
                if( !pick.items.empty() ) {
                    pickup_target = target;
                    open_panel( -1, !target );
                    return;
                }
                pick.items.emplace_back( loc, loc->count() );
            }
        }
        if( pick.items.empty() ) {
            add_msg( m_info, _( "There is nothing to pick up." ) );
        } else {
            single_pickup = std::move( pick );
        }
    };
    fp3d_input::movement_keys movement_keys;
    const auto sample_movement = [&]( bool in_menu ) {
        return movement_keys.sample( fp3d_compositor::controls(),
                                     fp3d_compositor::movement_heading(), running, in_menu );
    };
    const auto run_live_menu = [&]( const auto &show, const auto &still_reachable,
                                  bool interrupt_by_moving = true ) {
        transport.receive_commands();
        // Keep the driver's brake live while choosing a device. Releasing
        // it must also reach the simulation if the menu stays open.
        const auto initial = sample_movement( true );
        const auto brake_held = [&]( const realtime::movement_intent &motion ) {
            return u.controlling_vehicle && motion.brake && !ImGui::GetIO().WantTextInput;
        };
        realtime::player_command idle;
        const auto submit_idle = [&]( bool braking ) {
            idle.sequence = ++sequence;
            idle.observed_tick = authority.time().tick;
            idle.observed_version = authority.state_version();
            idle.movement.brake = braking;
            session.submit( local_player, idle );
        };
        submit_idle( brake_held( initial ) );
        // A live menu shares the last consumed timestamp with the outer
        // loop. Closing between polls must not discard a partial frame.
        // Require fresh movement if a movement key was still down as the dialog opened.
        bool movement_ready = !initial.x && !initial.y;
        realtime::modal_input_state menu;
        menu.resume = [&] {
            previous_frame = wall_clock::now();
            const auto motion = sample_movement( true );
            movement_ready = !motion.x && !motion.y;
        };
        menu.idle = [&] {
            // A native prompt raised from inside a tick can itself poll input.
            // Don't enter the scheduler or dereference the outer menu target twice.
            if( advancing_world ) {
                return true;
            }
            const auto valid = [&] {
                return !realtime_interaction_interrupted && uquit == QUIT_NO &&
                       !u.is_dead_state() && still_reachable();
            };
            if( !valid() ) {
                return false;
            }
            const auto motion = sample_movement( true );
            const bool braking = brake_held( motion );
            if( idle.movement.brake != braking ) {
                submit_idle( braking );
            }
            if( interrupt_by_moving ) {
                if( !motion.x && !motion.y ) {
                    movement_ready = true;
                } else if( movement_ready && !ImGui::GetIO().WantTextInput &&
                           !ImGui::GetDragDropPayload() ) {
                    realtime_interaction_interrupted = true;
                    return false;
                }
            }
            const auto now = wall_clock::now();
            const auto modal_elapsed = now - std::exchange( previous_frame, now );
            const auto update = advance_world(
                                    std::chrono::duration_cast<std::chrono::nanoseconds>( modal_elapsed ), true );
            if( update.steps > 0 ) {
                session.receive_events();
                publish_presentation( false, true );
                invalidate_main_ui_adaptor();
            }
            return valid();
        };
        auto previous_menu = realtime::exchange_modal_input( std::move( menu ) );
        on_out_of_scope close_native_menu( [&] {
            // A key can close the selector between two idle polls.
            sample_movement( true );
            realtime::exchange_modal_input( std::move( previous_menu ) );
            idle_snapshots = {};
            input = {};
            fp3d_compositor::set_input_context( "DEFAULTMODE" );
            invalidate_main_ui_adaptor();
        } );
        fp3d_compositor::set_input_context( "UILIST" );
        return show();
    };
    const auto no_target = [] { return true; };
    const auto vertical_action = [&]( action_id action ) {
        const auto origin = u.pos_abs();
        const int before = u.get_moves();
        authority.cancel_local_travel();
        run_live_menu( [&] {
            do_regular_action( action, u, std::nullopt );
        }, [&] {
            return u.pos_abs() == origin && authority.can_start_interaction();
        } );
        authority.settle_interaction_moves( before, false );
    };
    const auto open_dialogue = [&]( character_id id ) {
        npc *person = fp3d_journal::realtime_dialogue_target( u, m, id.get_value() );
        if( !person || !authority.can_start_interaction() ) {
            const auto message = fp3d_ui::text( "That character is out of speaking range.",
                                     "该人物已超出交谈范围。" );
            if( panel ) {
                panel_feedback = message;
            } else {
                add_msg( m_info, message );
            }
            return;
        }
        const auto keep_person = shared_from( *person );
        if( !keep_person ) {
            return;
        }
        close_panel();
        realtime::interaction_watch damage( get_event_bus(), u.getID(), id );
        int previous_hp = keep_person->get_hp();
        run_live_menu( [&] { u.talk_to( get_talker_for( *keep_person ) ); }, [&] {
            const int hp = keep_person->get_hp();
            if( damage.interrupted() || hp < std::exchange( previous_hp, hp ) ) {
                realtime_interaction_interrupted = true;
                return false;
            }
            return fp3d_journal::realtime_dialogue_target( u, m, id.get_value() ) == keep_person.get();
        } );
    };
    const auto current_target = [&]( const tile_interaction &interaction ) {
        return fp3d_interaction::current_target( interaction, *this, u, m );
    };
    const auto refresh_mount_hit = [&]( fp3d_targeting::target &hit,
                                        const std::optional<realtime::cabin_cargo> &cargo,
                                        const std::optional<realtime::cabin_destination> &cabin,
                                        const std::optional<fp3d_inventory::pickup_site> &site ) {
        // A cargo bay and a walkable mount may share a tile. Bind the exact
        // selected part, even while the chassis moves.
        if( cargo ) {
            const auto current = cargo->resolve( m, u );
            if( !current || hit.vehicle_mount_x != cargo->mount.x() ||
                hit.vehicle_mount_y != cargo->mount.y() ) {
                return false;
            }
            hit.position = *current;
            hit.vehicle_origin = cargo->chassis->pos_abs();
        } else if( cabin ) {
            const int seat = cabin->resolve( m, u );
            if( seat < 0 ) {
                return false;
            }
            const auto current = cabin->chassis->abs_part_pos( seat );
            if( site && ( !site->matches( m ) || current != hit.position ) ) {
                return false;
            }
            hit.position = current;
            hit.vehicle_origin = cabin->chassis->pos_abs();
        } else {
            return false;
        }
        hit.origin = u.pos_abs();
        return fp3d_interaction::context_target_valid( hit, u, m );
    };
    const auto capture_stations = [&]( action_id action ) {
        return action == ACTION_CONTROL_VEHICLE ? fp3d_interaction::vehicle_panels( u, m ) :
               std::vector<fp3d_interaction::vehicle_panel_target>{};
    };
    const auto stage_cabin_walk = [&]( realtime::player_command &command,
    const realtime::cabin_destination &destination ) {
        command.local_interaction = true;
        authority.stage_local_interaction( command.sequence, [&, destination]( avatar &, map & ) {
            if( !realtime_interaction_interrupted && !authority.start_cabin_travel( destination ) ) {
                add_msg( m_info, _( "You can't travel there." ) );
            }
        } );
    };
    const auto stage_cargo = [&]( realtime::player_command &command, realtime::cabin_cargo cargo ) {
        command.local_interaction = true;
        authority.stage_local_interaction( command.sequence, [&, cargo]( avatar &actor, map &here ) {
            if( !realtime_interaction_interrupted && authority.can_start_interaction() ) {
                if( cargo.resolve( here, actor ) ) {
                    pending_cargo = cargo;
                } else {
                    report_lost_storage();
                }
            }
        } );
    };
    const auto stage_tile_action = [&]( realtime::player_command &command,
    const tile_interaction &interaction, bool may_approach, bool vehicle_controls, bool arrival = false ) {
        command.local_interaction = true;
        authority.stage_local_interaction( command.sequence, [&, interaction, may_approach, arrival,
        vehicle_controls]( avatar & actor, map & here ) {
            // A render frame may submit input without advancing a simulation
            // tick. Keep the arrival cancellable until its command is accepted.
            if( ( arrival && !authority.take_local_arrival() ) ||
                realtime_interaction_interrupted || !authority.can_start_interaction() ) {
                return;
            }
            const auto target = current_target( interaction );
            if( !target ) {
                if( interaction.storage ) {
                    report_lost_storage();
                }
                return;
            }
            const auto choices = realtime_tile_entries( actor, here, *target, vehicle_controls );
            const auto selected = std::find_if( choices.begin(), choices.end(), [&]( const auto &entry ) {
                return entry.enabled && entry.action == interaction.action.action &&
                       tile_command( entry ) == interaction.action.command;
            } );
            if( selected == choices.end() ) {
                if( interaction.storage ) {
                    report_lost_storage();
                }
                return;
            }
            const std::string_view kind = tile_command( *selected );
            if( kind == "REALTIME_DISMOUNT" && actor.is_mounted() ) {
                pending_dismount = actor.mounted_creature;
                return;
            }
            if( kind == "MODERN_2D_TRAVEL" ) {
                authority.start_local_walk( target->position );
                return;
            }
            if( kind == "FP3D_BOARD_SEAT" || kind == "FP3D_EXIT_SEAT" ) {
                authority.start_local_travel( target->position );
                return;
            }
            const int reach = tile_action_reach( *selected );
            if( !interaction_in_range( actor, here, *target, *selected ) ) {
                if( may_approach && square_dist( actor.pos_abs(), target->position ) > reach ) {
                    authority.start_local_approach( target->position, reach,
                                                    fp3d_interaction::make_approach( interaction ) );
                } else {
                    add_msg( m_info, fp3d_ui::text( "Move closer to interact.", "请靠近后再互动。" ) );
                }
                return;
            }
            const auto tile = here.get_bub( target->position );
            if( ( selected->action == ACTION_OPEN || selected->action == ACTION_CLOSE ) &&
                !here.veh_at( tile ) ) {
                realtime::start_door_interaction( actor, here, target->position,
                                                  selected->action == ACTION_OPEN );
            } else if( selected->action == ACTION_CONTROL_VEHICLE ) {
                realtime::interact_with_vehicle_controls( actor, here, target->position );
            } else if( kind == "FP3D_PULP" ) {
                actor.assign_activity( pulp_activity_actor( target->position ) );
            } else if( kind == "FP3D_ITEM_HOLD" || kind == "FP3D_PULP_NEARBY" ) {
                fp3d_interaction::execute_context_command( kind, tile, actor, here, true );
            } else if( kind == "FP3D_GUARD" || kind == "FP3D_FOLLOW" ) {
                if( interaction.person ) {
                    fp3d_inventory::operation order;
                    order.kind = fp3d_inventory::operation_kind::follower_order;
                    order.talking_npc_id = interaction.person->get_value();
                    order.destination_tile = target->position;
                    order.follower_command = kind == "FP3D_GUARD" ? npc_orders::kind::guard :
                                             npc_orders::kind::follow;
                    fp3d_inventory::execute( order, actor, here );
                }
            } else if( selected->action == ACTION_CHAT && interaction.person ) {
                pending_dialogue = interaction.person;
            } else {
                // Native menus wait for input. Open them after the current simulation step returns.
                native_action = tile_interaction{ *target, *selected, interaction.person,
                                                  interaction.short_interact, interaction.storage,
                                                  interaction.binding };
            }
        } );
    };
    bool close_application = false;
    for( ;; ) {
        const auto frame_start = wall_clock::now();
        // A nested live menu may have advanced the simulation past death.
        if( !hosting && session_finished() ) {
            break;
        }
        if( !notifications.empty() && input.focused && !panel && !tile_menu && !respawn.panel &&
            !u.is_dead_state() && !u.in_sleep_state() && !u.activity ) {
            const auto motion = sample_movement( false );
            if( !motion.x && !motion.y && !motion.brake && !ImGui::GetIO().WantTextInput &&
                !ImGui::IsMouseDown( ImGuiMouseButton_Left ) && !ImGui::IsMouseDown( ImGuiMouseButton_Right ) ) {
                const auto notice = notifications.pop();
                const fp3d_compositor::scoped_native_modal_hud notice_hud( true );
                run_live_menu( [&] {
                    if( notice.dialogue ) {
                        u.talk_to( get_talker_for( std::vector<std::string> { notice.text } ), false, false, true );
                    } else {
                        popup( notice.text );
                    }
                }, no_target, false );
                previous_frame = wall_clock::now();
                continue;
            }
        }
        const auto elapsed = frame_start - previous_frame;
        previous_frame = frame_start;
        const bool previously_focused = input.focused;
        const bool was_holding_interact = input.interact_gesture.holding();
        poll_realtime_frame_input( input, panel || tile_menu || respawn.panel,
                                   mutation || fp3d_spell_mode::selected || ranged_mode( u ) || modern_throw::ready( u.get_wielded_item() ) ||
                                   modern_reach::range( u, u.get_wielded_item() ) );
        const auto throwable = u.get_wielded_item();
        const bool can_throw = modern_reach::throw_on_aim( u, throwable );
        if( input.hotbar_slot && !panel && !tile_menu && !u.activity && input.focused &&
            !fp3d_multiplayer::chat::typing() && fp3d_spell_mode::select_shortcut( *input.hotbar_slot ) ) {
            input.hotbar_slot.reset();
            next_spell_stats = {};
        }
        auto &chosen_spell = fp3d_spell_mode::selected;
        if( mutation && ( u.is_dead_state() || u.activity || chosen_spell || !u.has_trait( mutation->id ) ) ) {
            mutation.reset();
        }
        if( mutation && !panel && !tile_menu && !input.window_close &&
            ( input.cancel_pressed || input.system_menu_pressed ) ) {
            mutation.reset();
            input.system_menu_pressed = false;
            input.primary_held = input.primary_pressed = false;
        }
        if( chosen_spell && !chosen_spell->wand.empty() ) {
            const auto source = realtime::equipped_cast_source( u, chosen_spell->wand );
            if( u.is_dead_state() || !source || source->typeId().str() != chosen_spell->wand ) {
                chosen_spell.reset();
            }
        } else if( chosen_spell && ( u.is_dead_state() || !u.magic->knows_spell( spell_id( chosen_spell->id ) ) ) ) {
            chosen_spell.reset();
        } else if( chosen_spell && frame_start >= next_spell_stats ) {
            const scoped_rng_restore preserve;
            const auto &sp = u.magic->get_spell( spell_id( chosen_spell->id ) );
            chosen_spell->level = sp.get_level();
            chosen_spell->range = realtime::ui_spell_range( u, sp );
            chosen_spell->automatic = realtime::script_aim( chosen_spell->id ) ||
                                      chosen_spell->range <= 0 || sp.is_valid_target( spell_target::none ) ||
                                      sp.has_flag( spell_flag::RANDOM_TARGET );
            chosen_spell->failure = static_cast<int>( std::round( 100 * sp.spell_fail( u ) ) );
            chosen_spell->moves = sp.casting_time( u );
            if( chosen_spell->instant() ) {
                chosen_spell->locked_monster = 0;
            }
            chosen_spell->cost = sp.energy_cost( u );
            chosen_spell->price = std::to_string( chosen_spell->cost ) + " " + sp.energy_string();
            next_spell_stats = frame_start + std::chrono::milliseconds( 250 );
        }
        fp3d_spell_mode::sample_layer( input.focused && input.aim_held && !panel && !tile_menu &&
                                      !fp3d_multiplayer::chat::typing(), u.posz() );
        auto &spell_buttons = fp3d_spell_mode::buttons;
        spell_buttons.sample( input.primary_pressed, input.primary_held, chosen_spell && input.primary_with_aim );
        modern_throw::preview_range = !mutation && !chosen_spell && can_throw && input.aim_held ? u.throw_range( *throwable ) : 0;
        if( uquit == QUIT_WATCH && !input.window_close ) {
            close_panel();
            close_tile_menu();
            const bool focused = input.focused;
            input = {};
            input.focused = focused;
            if( fp3d_multiplayer::awaiting_respawn( u ) && fp3d_compositor::advance_room_death() ) {
                fp3d_compositor::set_input_context( "MODERN_2D_CONTEXT" );
                using fp3d_multiplayer::respawn_role;
                const auto choice = hosting ?
                                    respawn.poll( admissions.living_players(), respawn_failed, respawn_role::host,
                                                  admissions.using_room_start() ) :
                                    respawn.poll( {}, respawn_failed, respawn_role::solo, !local_origin );
                if( choice && choice->leave ) {
                    if( save() ) {
                        uquit = QUIT_SAVED;
                        if( hosting ) {
                            fp3d_multiplayer::queue_lobby_return();
                        } else if( choice->new_character ) {
                            main_menu::queued_world_for_new_character = world_generator->active_world->world_name;
                        }
                        break;
                    }
                    add_msg( m_bad, fp3d_ui::text( "Save failed. Please try again.", "保存失败，请重试。" ) );
                } else if( choice ) {
                    if( hosting ) {
                        respawn_failed = !admissions.try_respawn( local_player.value, choice->endpoint );
                    } else {
                        respawn_failed = !authority.respawn_player( local_player,
                                         local_origin.value_or( entry_position ), realtime::respawn_search::near_solo_origin );
                        if( !respawn_failed ) {
                            solo_checkpoint_due = wall_clock::now() + std::chrono::seconds( 1 );
                        }
                    }
                    if( !respawn_failed ) {
                        uquit = QUIT_NO;
                        respawn = {};
                        fp3d_compositor::cancel_player_death();
                        fp3d_compositor::set_input_context( "DEFAULTMODE" );
                        transport.receive_commands();
                        input = {};
                        input.focused = focused;
                        if( !fp3d_compositor::view_3d() ) {
                            capture_2d( false );
                        }
                        publish_presentation( false );
                        invalidate_main_ui_adaptor();
                    }
                }
            }
        }
        // Bind the storage at key-down, including a tap delivered in one poll.
        // Keep its identity until the queued action reaches the simulation.
        if( !was_holding_interact || !fp3d_compositor::view_3d() ) {
            pressed_target.reset();
            pressed_assist.reset();
            pressed_site.reset();
            pressed_cargo.reset();
            pressed_cabin.reset();
            pressed_binding.reset();
            if( ( input.interact_gesture.holding() || input.interact_pressed || input.interact_long ) &&
                !panel && !tile_menu && input.focused && fp3d_compositor::view_3d() ) {
                if( input.interact_hit && !fp3d_compositor::overhead() &&
                    input.interact_hit->creature_entity_id ) {
                    pressed_assist = assistance( input.interact_hit->creature_entity_id,
                                                 input.interact_hit->position );
                }
                pressed_target = fp3d_interaction::realtime_camera_target( m, u,
                                 std::move( input.interact_hit ) );
                const auto &picked = pressed_target;
                if( picked && picked->type == fp3d_targeting::kind::vehicle ) {
                    if( u.in_vehicle && !fp3d_interaction::vehicle_door_hit( *picked ) ) {
                        pressed_cabin = fp3d_interaction::camera_cabin_destination( m, u, *picked );
                    } else {
                        pressed_binding.emplace( m, *picked );
                    }
                } else if( picked && ( picked->type == fp3d_targeting::kind::terrain ||
                                       picked->type == fp3d_targeting::kind::furniture ) ) {
                    pressed_binding.emplace( m, *picked );
                }
                if( picked && picked->type != fp3d_targeting::kind::creature &&
                    !fp3d_interaction::vehicle_door_hit( *picked ) &&
                    square_dist( u.pos_abs(), picked->position ) <= 1 ) {
                    const auto tile = m.get_bub( picked->position );
                    if( m.accessible_items( tile ) && m.could_see_items( tile, u ) &&
                        fp3d_interaction::browse_pickup_target( m, tile ) ) {
                        if( picked->type == fp3d_targeting::kind::vehicle ) {
                            pressed_cargo = realtime::bind_cabin_cargo( m, u, tile );
                        }
                        if( !pressed_cargo ) {
                            pressed_site.emplace( m, tile );
                        }
                    }
                }
            }
        }
        const auto interact_target = [&]( bool &sprite_hit ) -> std::optional<fp3d_targeting::target> {
            if( !fp3d_compositor::view_3d() ) {
                const auto targets = fp3d_interaction::pointer_targets( u, m, nullptr, &sprite_hit );
                return targets.empty() ? std::nullopt : std::optional<fp3d_targeting::target>( targets.front() );
            }
            // Never fall back to a different object after losing the original.
            if( !pressed_target ) {
                return std::nullopt;
            }
            auto target = *pressed_target;
            if( pressed_cargo || pressed_cabin ) {
                if( !refresh_mount_hit( target, pressed_cargo, pressed_cabin, pressed_site ) ) {
                    return std::nullopt;
                }
            } else if( ( pressed_site && !pressed_site->matches( m ) ) ||
                       ( pressed_binding && !pressed_binding->matches( m, target, {} ) ) ||
                       !fp3d_interaction::refresh_realtime_fixture( target, u, m ) ) {
                return std::nullopt;
            }
            return target;
        };
        if( !input.focused && previously_focused ) {
            single_pickup.reset();
            pending_drive.reset();
            transport.receive_commands();
            authority.cancel_local_interaction();
            authority.cancel_local_travel();
            close_tile_menu();
        }
        const auto movement = fp3d_multiplayer::chat::typing() ? realtime::movement_intent{} :
                              sample_movement( panel != nullptr );
        const bool moving = movement.x != 0 || movement.y != 0;
        if( panel && ( pickup_target || nearby_pickup ) && input.focused ) {
            if( !moving ) {
                pickup_movement_ready = true;
            } else if( pickup_movement_ready && !ImGui::GetIO().WantTextInput &&
                       !ImGui::GetDragDropPayload() &&
                       !ImGui::IsPopupOpen( nullptr, ImGuiPopupFlags_AnyPopupId ) ) {
                close_panel();
            }
        }
        if( tile_wheel_camera && *tile_wheel_camera != camera_mode() ) {
            close_tile_menu();
        }
        if( tile_menu && !moving ) {
            tile_wheel_movement_ready = true;
        }
        // Arrow keys browse the list even with classic movement bindings.
        const bool browsing = dynamic_cast<fp3d_nearby::live_list *>( tile_menu.get() ) != nullptr;
        if( browsing && input.system_menu_pressed && !input.window_close ) {
            close_tile_menu();
            input.system_menu_pressed = false;
        }
        if( tile_menu && !browsing && moving && input.focused && !ImGui::GetIO().WantTextInput &&
            ( !tile_wheel_camera || tile_wheel_movement_ready ) ) {
            close_tile_menu();
        }
        const bool working = u.activity && u.activity.id() != reload_activity;
        const bool approaching = !u.activity && authority.local_travel_active();
        if( input.system_menu_pressed && !input.window_close &&
            ( ( working && realtime::can_cancel_activity_by_input( u.activity ) ) || approaching ||
              &authority.work_owner( u ) != &u ) ) {
            input.system_menu_pressed = false;
            input.cancel_pressed = true;
            if( panel ) {
                close_panel();
            }
            close_tile_menu();
            authority.cancel_local_travel();
            authority.cancel_local_interaction();
        } else if( panel && working && moving && input.focused &&
                   u.activity.id().str() != "ACT_FURNITURE_MOVE" &&
                   !ImGui::GetIO().WantTextInput && !ImGui::GetDragDropPayload() ) {
            close_panel();
        }
        if( tile_menu && ( input.system_menu_pressed || input.panel_pressed ) && !input.window_close ) {
            close_tile_menu();
            input.system_menu_pressed = false;
            input.panel_pressed = false;
        }
        if( panel && ( input.system_menu_pressed || input.panel_pressed ) && !input.window_close ) {
            if( !fp3d_modern_ui::close_realtime_popup( *panel ) ) {
                close_panel();
            }
            input.system_menu_pressed = false;
            input.panel_pressed = false;
        }
        if( input.system_menu_pressed || input.settings_pressed || input.window_close ) {
            idle_snapshots = {};
            close_tile_menu();
            close_panel();
            transport.receive_commands();
            authority.cancel_local_interaction();
            authority.cancel_local_travel();
            shortcut.reset();
            pending_drive.reset();
            const bool close_window = input.window_close;
            publish_presentation( false );
            fp3d_compositor::set_input_context( "UILIST" );
            action_id selected = ACTION_NULL;
            const auto save_and_exit = [&]() {
                if( save() ) {
                    uquit = QUIT_SAVED;
                    close_application = close_window;
                } else {
                    add_msg( m_bad, fp3d_ui::text( "Save failed. Please try again.", "保存失败，请重试。" ) );
                }
            };
            if( close_window && ( hosting || uquit == QUIT_WATCH ) ) {
                save_and_exit();
            } else if( close_window ) {
                if( query_yn( _( "Save and quit?" ) ) && save() ) {
                    uquit = QUIT_SAVED;
                    close_application = true;
                }
            } else {
                selected = input.settings_pressed ? ACTION_KEYBINDINGS : handle_main_menu();
                if( selected == ACTION_SAVE && hosting ) {
                    save_and_exit();
                } else if( selected == ACTION_KEYBINDINGS ) {
                    auto bindings = get_default_mode_input_context();
                    fp3d_input::display_bindings( bindings );
                    idle_snapshots = {};
                } else if( selected != ACTION_NULL && selected != ACTION_ACTIONMENU ) {
                    do_regular_action( selected, u, std::nullopt );
                }
            }
            if( session_finished() ) {
                break;
            }
            transport.receive_commands();
            input = {};
            fp3d_compositor::set_input_context( "DEFAULTMODE" );
            if( selected == ACTION_ACTIONMENU ) {
                categories_requested = true;
            }
            previous_frame = wall_clock::now();
            continue;
        }
        // Settings apply to the local player only. Native menus must still be
        // staged at the simulation boundary, just like actions from the wheel.
        const bool modern_ui = fp3d_compositor::uses_hud();
        if( !panel && !tile_menu && input.focused && uquit != QUIT_WATCH &&
            !fp3d_multiplayer::chat::typing() && !ImGui::GetIO().WantTextInput ) {
            if( u.controlling_vehicle && ( input.classic_action == ACTION_MOVE_UP ||
                                          input.classic_action == ACTION_MOVE_DOWN ) ) {
                // Both control profiles and the HUD use the station-bound device
                // path. Never run the on-foot vertical movement action as a pilot.
                const auto *car = fp3d_input::vehicle_controls_at( u, m );
                if( car && !car->rotors.empty() && !pending_drive && authority.can_start_interaction() ) {
                    pending_drive.emplace( fp3d_interaction::vehicle_panel_target( u, m, u.pos_bub( m ), true ),
                                           input.classic_action == ACTION_MOVE_UP ? driving_action::ascend :
                                           driving_action::descend );
                }
            } else if( input.classic_action == ACTION_LOOK && ( u.activity || authority.local_travel_active() ) ) {
                input.cancel_pressed = true;
            } else if( input.classic_action == ACTION_USE && modern_ui ) {
                open_panel( fp3d_modern_ui::use_item_page );
            } else if( input.classic_action ) {
                shortcut = input.classic_action;
            } else if( !modern_ui ) {
                if( input.inventory_pressed || input.panel_pressed ) {
                    shortcut = ACTION_INVENTORY;
                } else if( input.drop_pressed ) {
                    shortcut = ACTION_DROP;
                } else if( input.map_pressed ) {
                    shortcut = ACTION_MAP;
                } else if( input.pickup_pressed ) {
                    shortcut = ACTION_PICKUP;
                } else if( input.nearby_pressed ) {
                    shortcut = ACTION_LIST_ITEMS;
                }
            }
        }
        if( modern_ui && input.nearby_pressed && !panel && !tile_menu && input.focused && uquit != QUIT_WATCH &&
            !fp3d_multiplayer::chat::typing() && !ImGui::GetIO().WantTextInput ) {
            tile_menu = std::make_unique<fp3d_nearby::live_list>();
            tile_wheel_restore_no_mouse = ( ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_NoMouse ) != 0;
            ImGui::GetIO().ConfigFlags &= ~ImGuiConfigFlags_NoMouse;
            fp3d_compositor::set_input_context( "REALTIME_PANEL" );
            publish_presentation( false );
        }
        if( modern_ui && !panel && !tile_menu && input.focused && uquit != QUIT_WATCH &&
            ( input.panel_pressed || input.inventory_pressed || input.drop_pressed || input.map_pressed || input.pickup_pressed ) ) {
            if( input.pickup_pressed ) {
                request_pickup();
            } else {
                const int page = input.map_pressed ? 4 : input.inventory_pressed ? fp3d_modern_ui::backpack_page :
                                 input.drop_pressed ? fp3d_modern_ui::drop_item_page : -1;
                open_panel( page );
            }
        }

        // In 3D only a driver station should take E away from the camera target.
        const bool tile_vehicle_controls = !fp3d_compositor::view_3d() && use_tiles &&
                                           tilecontext && !tilecontext->is_isometric();
        const bool vehicle_controls = tile_vehicle_controls ||
                                      ( fp3d_compositor::view_3d() &&
                                        ( !u.in_vehicle || fp3d_input::vehicle_controls_at( u, m ) ) );
        const auto show_tile_target = [&]( const fp3d_targeting::target &target ) {
            if( !fp3d_interaction::context_target_valid( target, u, m ) ) {
                return false;
            }
            auto choices = realtime_tile_entries( u, m, target, vehicle_controls );
            fp3d_interaction::add_cabin_actions( choices, m, u, target.position, tile_menu_cabin,
                                                tile_menu_cargo );
            if( choices.empty() ) {
                return false;
            }
            tile_menu.reset();
            tile_menu_target = target;
            menu_binding.emplace( m, target );
            menu_storage.reset();
            if( std::any_of( choices.begin(), choices.end(), []( const auto &entry ) {
                return entry.action == ACTION_PICKUP;
            } ) ) {
                menu_storage.emplace( m, m.get_bub( target.position ) );
            }
            tile_menu_person = tile_npc( target );
            // The dropdown stores label pointers. Keep the strings stable until it is destroyed.
            tile_menu_labels.clear();
            if( tile_menu_targets.size() > 1 ) {
                tile_menu_labels.reserve( tile_menu_targets.size() );
                std::vector<fp3d_quick_menu::entry> selectors;
                int index = 0;
                for( const auto &candidate : tile_menu_targets ) {
                    ++index;
                    if( !fp3d_interaction::context_target_valid( candidate, u, m ) ) {
                        continue;
                    }
                    const auto *who = fp3d_interaction::context_creature( candidate );
                    if( !who ) {
                        continue;
                    }
                    const bool active = candidate.creature_entity_id == target.creature_entity_id;
                    const auto &label = tile_menu_labels.emplace_back(
                                            std::string( active ? "> " : "  " ) + std::to_string( index ) + ". " +
                                            remove_color_tags( who->disp_name() ) );
                    selectors.push_back( { label.c_str(), active ?
                        fp3d_ui::text( "Actions below apply to this target.", "下方操作针对当前目标。" ) :
                        fp3d_ui::text( "Show actions for this target.", "切换到这个目标的操作。" ),
                        ACTION_NULL, "REALTIME_SELECT_OCCUPANT", !active, true, candidate.creature_entity_id } );
                }
                choices.insert( choices.begin(), selectors.begin(), selectors.end() );
            }
            auto &io = ImGui::GetIO();
            io.ClearInputMouse();
            io.AddMousePosEvent( tile_menu_anchor.x, tile_menu_anchor.y );
            tile_menu = fp3d_quick_menu::create_dropdown( choices, tile_menu_anchor,
                        fp3d_modern_ui::scale_percent() );
            fp3d_compositor::set_input_context( "MODERN_2D_CONTEXT" );
            publish_presentation( false );
            return true;
        };
        if( !panel && !tile_menu && input.focused && uquit != QUIT_WATCH && input.tile_menu_click ) {
            tile_menu_anchor = *input.tile_menu_click;
            if( fp3d_compositor::view_3d() ) {
                tile_menu_targets.clear();
                if( const auto picked = fp3d_compositor::take_secondary_select_target() ) {
                    tile_menu_targets.push_back( *picked );
                    tile_assist = assistance( picked->creature_entity_id, picked->position );
                }
            } else {
                tile_menu_targets = fp3d_interaction::pointer_targets( u, m, &tile_menu_anchor );
                if( hosting && tilecontext ) {
                    const auto hits = tilecontext->realtime_sprite_hits( tile_menu_anchor );
                    if( !hits.empty() ) {
                        tile_assist = assistance( hits.front().second, hits.front().first );
                    } else if( const auto p = modern_2d_pointer_tile( tile_menu_anchor ) ) {
                        tile_assist = assistance( 0, m.get_abs( *p ) );
                    }
                }
            }
            tile_menu_cabin.reset();
            tile_menu_cargo.reset();
            if( vehicle_controls && u.in_vehicle && !u.controlling_vehicle &&
                !tile_menu_targets.empty() && !tile_menu_targets.front().creature_entity_id ) {
                tile_menu_cargo = pointed_cabin_cargo( m, u, &tile_menu_anchor, &tile_menu_cabin );
            }
            if( tile_assist ) {
                auto &io = ImGui::GetIO();
                io.ClearInputMouse();
                io.AddMousePosEvent( tile_menu_anchor.x, tile_menu_anchor.y );
                tile_menu = fp3d_quick_menu::create_dropdown(
                                { fp3d_quick_menu::assist_entry( tile_assist->stop ) },
                                tile_menu_anchor, fp3d_modern_ui::scale_percent() );
                fp3d_compositor::set_input_context( "MODERN_2D_CONTEXT" );
                publish_presentation( false );
            }
            if( tile_assist || ( !tile_menu_targets.empty() && show_tile_target( tile_menu_targets.front() ) ) ) {
                authority.cancel_local_travel();
                input.primary_held = false;
                input.primary_pressed = false;
                input.aim_held = false;
            }
        }

        std::optional<fp3d_targeting::target> wheel_target;
        std::optional<assist_choice> assist_wheel;
        std::optional<fp3d_interaction::vehicle_panel_target> device_menu;
        bool show_vehicle_status = input.vehicle_control_pressed;
        bool choose_station = false;
        realtime::player_command command;
        if( input.focused && !panel && !tile_menu ) {
            if( !u.is_mounted() && ( input.crouch_pressed || input.prone_pressed ) ) {
                const stance requested = input.prone_pressed ? stance::prone : stance::crouch;
                posture = posture == requested ? stance::walk : requested;
                running = false;
            } else if( input.run_pressed ) {
                running = !running && ( u.is_mounted() || u.can_run() );
                posture = stance::walk;
            }
        }
        command.movement.stance = running ? stance::run : posture;
        authority.set_2d_vehicle_controls( vehicle_controls );
        command.sequence = ++sequence;
        command.observed_tick = authority.time().tick;
        command.observed_version = authority.state_version();
        command.combat.cancel_pressed = input.cancel_pressed;
        if( auto *list = dynamic_cast<fp3d_nearby::live_list *>( tile_menu.get() ) ) {
            if( !list->get_is_open() || input.cancel_pressed || u.is_dead_state() ) {
                close_tile_menu();
            } else {
                // Do not enter the blocking turn-based list while the world is ticking.
                std::vector<fp3d_nearby::entry> rows;
                for( const Creature *who : u.get_visible_creatures( MAX_VIEW_DISTANCE ) ) {
                    const auto attitude = Creature::get_attitude_ui_data( who->attitude_to( u ) ).first.translated();
                    rows.push_back( { who->realtime_entity_id(), remove_color_tags( who->disp_name() ),
                                      fp3d_nearby::local_position( who->pos_bub( m ), who->realtime_tile_position() ),
                                      who->get_hp(), who->get_hp_max(), attitude } );
                }
                list->update( std::move( rows ) );
            }
        } else if( tile_menu && tile_wheel_camera ) {
            // Stay in the outer scheduler, render and network loops while
            // choosing. In particular, no generic UILIST transition/readback.
            command.movement.brake = u.controlling_vehicle && movement.brake &&
                                     !ImGui::GetIO().WantTextInput;
            const auto choice = fp3d_quick_menu::context_choice( *tile_menu );
            const bool available = input.focused && !input.cancel_pressed &&
                                   authority.can_start_interaction() && !u.is_dead_state();
            if( tile_assist ) {
                const auto offer = *tile_assist;
                const bool valid = available && authority.can_assist( u, offer.target );
                if( choice || !tile_menu->get_is_open() || !valid ) {
                    close_tile_menu();
                }
                if( valid && choice && choice->enabled ) {
                    authority.assist( u, offer.target, offer.stop );
                }
            } else {
                auto target = *tile_menu_target;
                const bool valid = available && ( tile_menu_cargo || tile_menu_cabin ?
                                   refresh_mount_hit( target, tile_menu_cargo, tile_menu_cabin, menu_storage ) :
                                   ( !menu_storage || menu_storage->matches( m ) ) &&
                                   ( !menu_binding || menu_binding->matches( m, target, {} ) ) &&
                                   fp3d_interaction::context_target_valid( target, u, m ) );
                if( valid && choice && choice->enabled ) {
                    if( tile_menu_cabin && tile_command( *choice ) == "REALTIME_CABIN_WALK" ) {
                        stage_cabin_walk( command, *tile_menu_cabin );
                    } else if( tile_menu_cargo && tile_command( *choice ) == "REALTIME_CABIN_CARGO" ) {
                        stage_cargo( command, *tile_menu_cargo );
                    } else {
                        const tile_interaction selection{ target, *choice, tile_menu_person, false,
                                                         menu_storage, menu_binding };
                        stage_tile_action( command, selection, vertical_approach( u, target, *choice ),
                                           vehicle_controls );
                    }
                }
                if( choice || !tile_menu->get_is_open() || !valid ) {
                    close_tile_menu();
                }
            }
        } else if( tile_menu && tile_assist ) {
            const auto choice = fp3d_quick_menu::take_dropdown_choice( *tile_menu );
            const auto offer = *tile_assist;
            if( choice || !tile_menu->get_is_open() || !authority.can_assist( u, offer.target ) ) {
                close_tile_menu();
            }
            if( choice && input.focused && !input.cancel_pressed ) {
                authority.assist( u, offer.target, offer.stop );
            }
        } else if( tile_menu ) {
            const auto target = *tile_menu_target;
            const auto person = tile_menu_person;
            const auto choice = fp3d_quick_menu::take_dropdown_choice( *tile_menu );
            if( choice && tile_command( *choice ) == "REALTIME_CABIN_CARGO" ) {
                const auto cargo = tile_menu_cargo;
                close_tile_menu();
                if( input.focused && cargo && !input.cancel_pressed ) {
                    stage_cargo( command, *cargo );
                }
            } else if( choice && tile_command( *choice ) == "REALTIME_CABIN_WALK" ) {
                const auto destination = tile_menu_cabin;
                close_tile_menu();
                if( input.focused && destination && !input.cancel_pressed ) {
                    stage_cabin_walk( command, *destination );
                }
            } else if( choice && choice->switch_target ) {
                const auto selected = std::find_if( tile_menu_targets.begin(), tile_menu_targets.end(),
                [&]( const auto &candidate ) {
                    return candidate.creature_entity_id == choice->switch_target;
                } );
                if( !input.focused || selected == tile_menu_targets.end() || !show_tile_target( *selected ) ) {
                    close_tile_menu();
                }
            } else {
                tile_interaction selection{ target, {}, person, false, std::nullopt, menu_binding };
                if( choice ) {
                    selection.action = *choice;
                    if( choice->action == ACTION_PICKUP || tile_command( *choice ) == "FP3D_PULP_NEARBY" ) {
                        selection.storage = menu_storage;
                    }
                }
                if( choice || !tile_menu->get_is_open() ||
                    ( tile_menu_cargo && !tile_menu_cargo->resolve( m, u ) ) ||
                    ( tile_menu_cabin && tile_menu_cabin->resolve( m, u ) < 0 ) ||
                    ( !tile_menu_cargo && !tile_menu_cabin && !current_target( selection ) ) ) {
                    close_tile_menu();
                }
                if( choice && input.focused ) {
                    stage_tile_action( command, selection, true, vehicle_controls );
                }
            }
        } else if( pending_drive && input.focused ) {
            const auto request = *std::exchange( pending_drive, std::nullopt );
            if( vehicle_controls && !input.cancel_pressed && !panel ) {
                if( u.controlling_vehicle ) {
                    command.movement = movement;
                }
                command.local_interaction = true;
                authority.stage_local_interaction( command.sequence, [&, request]( avatar &actor, map &here ) {
                    if( !realtime_interaction_interrupted && authority.can_start_interaction() ) {
                        request.first.apply_driving_action( actor, here, request.second );
                    }
                } );
            }
        } else if( single_pickup && input.focused ) {
            auto operation = std::exchange( single_pickup, std::nullopt );
            if( !input.cancel_pressed ) {
                command.local_interaction = true;
                authority.stage_local_interaction( command.sequence,
                [&, operation = std::move( *operation )]( avatar & actor, map & here ) {
                    if( !realtime_interaction_interrupted && authority.can_start_interaction() ) {
                        const auto feedback = execute_panel_operation( operation, actor, here );
                        if( !feedback.empty() ) {
                            add_msg( m_info, "%s", feedback );
                        }
                    }
                } );
            }
        } else if( panel && input.focused ) {
            command.combat.cancel_pressed = input.cancel_pressed;
            if( auto operation = fp3d_modern_ui::take_realtime_operation( *panel ) ) {
                const auto *panel_items = std::get_if<fp3d_inventory::operation>( &*operation );
                const bool timed = panel_items && ( panel_items->kind == fp3d_inventory::operation_kind::wear ||
                                                    panel_items->kind == fp3d_inventory::operation_kind::takeoff );
                command.local_interaction = true;
                auto stations = capture_stations( panel_items ? panel_items->native_action : ACTION_NULL );
                // A general inventory panel has no bound pickup source. Keep its
                // selected destination stable until the authority accepts the drop.
                std::optional<fp3d_inventory::pickup_site> placement;
                if( !pickup_cargo && panel_items && panel_items->kind == fp3d_inventory::operation_kind::place &&
                    panel_items->destination_tile && m.inbounds( *panel_items->destination_tile ) ) {
                    placement.emplace( m, m.get_bub( *panel_items->destination_tile ) );
                }
                authority.stage_local_interaction( command.sequence,
                [&, vehicle_controls, stations = std::move( stations ), operation = std::move( *operation ),
                 placement = std::move( placement ), cargo = pickup_cargo, displayed = pickup_target](
                    avatar &actor, map &here ) mutable {
                    if( realtime_interaction_interrupted || !authority.can_start_interaction() ||
                        ( placement && !placement->matches( here ) ) ||
                        !pickup_valid() || ( cargo && ( !pickup_cargo || !displayed ||
                                cargo->chassis.get() != pickup_cargo->chassis.get() ||
                                cargo->part_id != pickup_cargo->part_id ) ) ) {
                        panel_feedback = _( "You can't do that right now." );
                        return;
                    }
                    if( auto *transfer = std::get_if<fp3d_inventory::operation>( &operation );
                        cargo && transfer && transfer->kind == fp3d_inventory::operation_kind::place &&
                        !fp3d_inventory::follow_cabin_cargo( *transfer, *cargo, *displayed, actor, here ) ) {
                        panel_feedback = _( "You can't do that right now." );
                        return;
                    }
                    if( const auto *travel = std::get_if<fp3d_modern_ui::map_travel>( &operation ) ) {
                        const auto *veh = realtime::driven_vehicle( here, actor );
                        const bool started = travel->chassis_id ?
                                             ( veh && veh->realtime_entity_id == travel->chassis_id &&
                                               vehicle_controls && realtime::begin_autodrive( here, actor,
                                                       realtime::driving_path( here, actor, travel->destination ) ) ) :
                                             authority.start_overmap_walk( travel->destination );
                        if( started ) {
                            close_panel();
                        } else {
                            panel_feedback = _( "You cannot reach that destination." );
                        }
                        return;
                    }
                    if( const auto *study = std::get_if<fp3d_modern_ui::study_book>( &operation );
                        study && study->goal == realtime::reading_goal::once && study->book && study->book->type->can_use( "learn_spell" ) ) {
                        pending_spell = *study;
                        return;
                    }
                    const auto *items = std::get_if<fp3d_inventory::operation>( &operation );
                    if( items && items->kind == fp3d_inventory::operation_kind::craft ) {
                        // Ingredient prompts pump world updates. Never open one from a fixed step.
                        pending_craft = *items;
                    } else if( items && fp3d_inventory::is_realtime_native_use( *items ) ) {
                        pending_deployment = *items;
                    } else if( items && items->kind == fp3d_inventory::operation_kind::native ) {
                        if( items->native_action == ACTION_CONSTRUCT && items->construction_group ) {
                            pending_construction = items->construction_group;
                        } else if( items->native_action == ACTION_CHAT && items->talking_npc_id ) {
                            pending_dialogue = character_id( *items->talking_npc_id );
                        } else {
                            panel_stations = std::move( stations );
                            native_panel_action = items->native_action;
                        }
                    } else {
                        panel_feedback = execute_panel_operation( operation, actor, here );
                        if( ( items && items->kind == fp3d_inventory::operation_kind::wield &&
                              modern_throw::ready( actor.get_wielded_item() ) && panel_feedback->empty() ) ||
                            actor.activity.id().str() == "ACT_PULL_CREATURE" ) {
                            close_panel();
                        }
                    }
                }, timed );
            }
        } else if( input.focused && uquit != QUIT_WATCH ) {
            command.movement = movement;
            if( posture != stance::walk ) {
                command.movement.stance = posture;
            } else if( movement.stance != stance::crouch ) {
                command.movement.stance = running ? stance::run : stance::walk;
            }
            if( mutation ) {
                // This one-shot selection owns the click even if the wielded item is a gun.
                if( input.primary_pressed && !fp3d_multiplayer::chat::typing() ) {
                    input.primary_held = false;
                    const auto tile = spell_pointer_base( m, mutation->range );
                    if( tile && tile->z() == u.posz() && *tile != u.pos_bub( m ) &&
                        rl_dist( *tile, u.pos_bub( m ) ) <= mutation->range ) {
                        const auto target = m.get_abs( *tile );
                        auto &shot = command.combat;
                        shot.ranged_mutation = mutation->id.str();
                        shot.aim_held = shot.primary_pressed = true;
                        shot.aim_point = realtime::world_position{ target.x() + .5, target.y() + .5, target.z() };
                        const auto origin = authority.player_position();
                        shot.heading_degrees = std::atan2( shot.aim_point->x - origin.x,
                                                          origin.y - shot.aim_point->y ) * 57.295779513;
                        mutation.reset();
                    } else {
                        add_msg( m_info, fp3d_ui::text( "Choose a target within range.", "请选择射程内的目标。" ) );
                    }
                }
            } else if( spell_buttons.casting || ( chosen_spell && !spell_buttons.weapon && input.aim_held ) ||
                ( chosen_spell && input.cancel_pressed ) ) {
                if( input.cancel_pressed && !u.activity ) {
                    chosen_spell.reset();
                } else if( chosen_spell && input.aim_held && input.primary_with_aim && input.primary_pressed &&
                           !input.cancel_pressed &&
                           !fp3d_multiplayer::chat::typing() && authority.can_start_interaction() ) {
                    authority.cancel_local_travel();
                    const auto tile = chosen_spell->automatic && !realtime::script_aim( chosen_spell->id ) ?
                                      std::nullopt : spell_pointer( m, chosen_spell->range );
                    const auto *mon = tile && !chosen_spell->automatic ?
                                      get_creature_tracker().creature_at<monster>( *tile ) : nullptr;
                    bool acquired = false;
                    if( mon && !chosen_spell->locked_monster && !mon->is_hallucination() && u.sees( m, *mon ) ) {
                        const auto wand = chosen_spell->wand.empty() ? std::nullopt :
                                          realtime::wand_spell( u, chosen_spell->wand );
                        if( wand || chosen_spell->wand.empty() ) {
                            const auto &sp = wand ? *wand : u.magic->get_spell( spell_id( chosen_spell->id ) );
                            if( realtime::pointer_spell_target( u, sp, *tile ) ) {
                                acquired = chosen_spell->lock_on_press( mon->realtime_entity_id() );
                            }
                        }
                    }
                    if( !acquired && ( chosen_spell->instant() || input.primary_held ) &&
                        ( chosen_spell->wand.empty() ?
                        fp3d_spell_mode::begin_pointer_spell( u, chosen_spell->id, tile ) :
                        tile && realtime::start_wand_cast( u, chosen_spell->wand, chosen_spell->id, *tile ) ) &&
                        ( !chosen_spell->locked_monster || realtime::bind_spell_monster( u, chosen_spell->locked_monster ) ) ) {
                        if( u.activity.moves_left > 0 ) {
                            held_spell = chosen_spell->id;
                        }
                    }
                }
            } else if( chosen_spell && spell_buttons.weapon && input.aim_held ) {
                auto weapon_input = input;
                weapon_input.aim_held = false;
                weapon_input.primary_with_aim = false;
                command.combat = sample_combat( u, m, authority.player_position(), weapon_input );
            } else {
                command.combat = sample_combat( u, m, authority.player_position(), input );
            }
            auto quick_action = std::exchange( shortcut, std::nullopt );
            if( input.sleep_pressed ) {
                quick_action = ACTION_SLEEP;
            } else if( input.zones_pressed ) {
                quick_action = ACTION_ZONES;
            } else if( input.loot_pressed ) {
                quick_action = ACTION_LOOT;
            }
            command.combat.reload_pressed |= quick_action == ACTION_RELOAD_WIELDED;
            command.combat.auto_melee = get_option<bool>( "FP3D_REALTIME_AUTO_ATTACK" ) &&
                                        !quick_action && !mutation && !chosen_spell && !weapon_mode::wheel_open &&
                                        !input.aim_held && !( SDL_GetMouseState( nullptr, nullptr ) & SDL_BUTTON_RMASK ) &&
                                        !input.interact_pressed && !input.interact_gesture.holding() &&
                                        !input.reload_gesture.holding() && !input.actions_pressed &&
                                        !input.wait_pressed && !fp3d_multiplayer::chat::typing();
            if( fp3d_compositor::view_3d() && !fp3d_compositor::overhead() ) {
                command.view_heading_degrees = fp3d_compositor::movement_heading();
            } else if( command.combat.aim_point ) {
                command.view_heading_degrees = command.combat.heading_degrees;
            } else if( command.movement.x != 0 || command.movement.y != 0 ) {
                constexpr double degrees_per_radian = 180.0 / 3.14159265358979323846;
                command.view_heading_degrees = command.movement.heading_degrees + degrees_per_radian *
                                               std::atan2( command.movement.x, -command.movement.y );
            }
            if( moving || input.interact_pressed || input.cancel_pressed ||
                command.combat.primary_pressed || command.combat.aim_held ) {
                authority.cancel_local_travel();
            }
            if( quick_action && *quick_action != ACTION_RELOAD_WIELDED && !input.cancel_pressed ) {
                if( *quick_action == ACTION_CONTROL_VEHICLE ) {
                    authority.cancel_local_travel();
                    command.movement = {};
                    command.combat = {};
                }
                command.local_interaction = true;
                authority.stage_local_interaction( command.sequence,
                [&, action = *quick_action, stations = capture_stations( *quick_action )]( avatar &, map & ) mutable {
                    if( !realtime_interaction_interrupted && authority.can_start_interaction() ) {
                        panel_stations = std::move( stations );
                        native_panel_action = action;
                    }
                } );
            } else if( input.hotbar_slot && !input.cancel_pressed ) {
                command.local_interaction = true;
                authority.stage_local_interaction( command.sequence, [&, slot = *input.hotbar_slot](
                avatar & actor, map & here ) {
                    if( realtime_interaction_interrupted || !authority.can_start_interaction() ) {
                        return;
                    }
                    const int index = slot < 8 ? slot :
                                      ( fp3d_inventory::active_slot() + ( slot == 8 ? 1 : 7 ) ) % 8;
                    if( const auto op = fp3d_inventory::select_slot( index, actor, false ) ) {
                        const std::string feedback = fp3d_inventory::wield_realtime( *op, actor, here );
                        if( !feedback.empty() ) {
                            add_msg( m_info, "%s", feedback );
                        }
                    }
                } );
            } else if( !input.cancel_pressed && ( input.vehicle_control_pressed ||
                       input.vehicle_devices_pressed || ( input.actions_pressed && u.controlling_vehicle ) ) ) {
                authority.cancel_local_travel();
                command.movement = {};
                command.movement.brake = u.controlling_vehicle && movement.brake;
                command.combat = {};
                input.actions_pressed = false;
                // Capture the station before advancing the world. Even a same-car
                // seat or control replacement invalidates the queued HUD action.
                const fp3d_interaction::vehicle_panel_target station( u, m, u.pos_bub( m ), true );
                if( station.resolve( u, m ) ) {
                    if( input.vehicle_control_pressed && vehicle_controls && !u.controlling_vehicle ) {
                        command.local_interaction = true;
                        authority.stage_local_interaction( command.sequence, [&, station]( avatar &actor, map &here ) {
                            if( !actor.controlling_vehicle && !realtime_interaction_interrupted &&
                                authority.can_start_interaction() && station.resolve( actor, here ) ) {
                                realtime::interact_with_vehicle_controls( actor, here, actor.pos_abs() );
                            }
                        } );
                    } else {
                        device_menu = station;
                    }
                }
            } else if( ( input.interact_long || input.interact_pressed ) && !input.cancel_pressed &&
                       fp3d_compositor::view_3d() && !authority.can_start_interaction() ) {
                add_msg( m_info, fp3d_ui::text( "Finish or cancel your current action first.",
                                               "请先完成或取消当前动作。" ) );
            } else if( input.interact_long && !input.cancel_pressed && pressed_assist ) {
                authority.cancel_local_travel();
                assist_wheel = pressed_assist;
            } else if( input.interact_long && !input.cancel_pressed ) {
                authority.cancel_local_travel();
                bool sprite_hit = false;
                wheel_target = interact_target( sprite_hit );
                if( !wheel_target && ( pressed_site || pressed_cargo || pressed_cabin ) ) {
                    report_lost_storage();
                } else if( !wheel_target ) {
                    add_msg( m_info, fp3d_ui::text( "Look at a nearby target.", "请对准附近目标。" ) );
                }
                command.movement = {};
                command.combat = {};
            } else if( input.interact_pressed && !input.cancel_pressed ) {
                authority.cancel_local_travel();
                const auto at_tile = [&]( const std::optional<fp3d_targeting::target> &target )
                -> std::optional<tile_interaction> {
                    if( !target || square_dist( u.pos_abs(), target->position ) > realtime::dialogue_range ) {
                        return std::nullopt;
                    }
                    const auto choices = realtime_tile_entries( u, m, *target, vehicle_controls );
                    const auto drive = std::find_if( choices.begin(), choices.end(), []( const auto &entry ) {
                        return entry.enabled && entry.action == ACTION_CONTROL_VEHICLE;
                    } );
                    const auto *choice = drive == choices.end() || fp3d_interaction::vehicle_door_hit( *target ) ?
                                         fp3d_interaction::default_context_entry( choices,
                                                 fp3d_interaction::prefer_pickup_on_interact( m, *target ) ) :
                                         &*drive;
                    if( !choice || ( !interaction_in_range( u, m, *target, *choice ) &&
                                     !vertical_approach( u, *target, *choice ) ) ) {
                        return std::nullopt;
                    }
                    const auto binding = pressed_binding ? *pressed_binding :
                                         fp3d_interaction::target_binding( m, *target );
                    return tile_interaction{ *target, *choice, tile_npc( *target ), true, pressed_site, binding };
                };
                // Bind a direct 3D door hit before checking the driver's station.
                // An invalidated door press must never toggle driving or grab cargo.
                const bool door_press = fp3d_compositor::view_3d() && pressed_target &&
                                        fp3d_interaction::vehicle_door_hit( *pressed_target );
                if( u.is_mounted() ) {
                    command.local_interaction = true;
                    authority.stage_local_interaction( command.sequence, [&]( avatar &rider, map & ) {
                        if( !realtime_interaction_interrupted && authority.can_start_interaction() &&
                            rider.is_mounted() ) {
                            pending_dismount = rider.mounted_creature;
                        }
                    } );
                } else if( door_press ) {
                    bool sprite_hit = false;
                    const auto choice = at_tile( interact_target( sprite_hit ) );
                    if( choice && ( choice->action.action == ACTION_OPEN || choice->action.action == ACTION_CLOSE ) ) {
                        stage_tile_action( command, *choice, false, vehicle_controls );
                    } else {
                        add_msg( m_info, fp3d_ui::text( "Check the door, clearance and distance.",
                                                       "请检查车门状态、门口是否有阻挡及互动距离。" ) );
                    }
                } else if( vehicle_controls && u.in_vehicle && !u.controlling_vehicle &&
                           !fp3d_input::vehicle_controls_at( u, m ) ) {
                    // E at a driver station retains its control binding. Passengers
                    // can directly browse the bay under the pointer.
                    const auto targets = fp3d_interaction::pointer_targets( u, m );
                    if( !targets.empty() && !targets.front().creature_entity_id ) {
                        if( const auto cargo = pointed_cabin_cargo( m, u, nullptr, nullptr ) ) {
                            stage_cargo( command, *cargo );
                        }
                    }
                } else if( vehicle_controls && u.in_vehicle ) {
                    command.local_interaction = true;
                    authority.stage_local_interaction( command.sequence, [&]( avatar &actor, map &here ) {
                        if( !realtime_interaction_interrupted && authority.can_start_interaction() ) {
                            realtime::interact_with_vehicle_controls( actor, here, actor.pos_abs() );
                        }
                    } );
                } else if( const auto climb = fp3d_interaction::climb_back_on_tap( u, m ) ) {
                    command.movement = {};
                    command.combat = {};
                    stage_tile_action( command, *climb, false, vehicle_controls );
                } else {
                    bool sprite_hit = false;
                    const bool original_ui = fp3d_compositor::controls() == fp3d_input::mode::original_2d;
                    // Classic input must not depend on the modern pointer ray.
                    // The native E interaction operates on nearby tiles.
                    const auto pointed = original_ui && !fp3d_compositor::view_3d() ? std::optional<fp3d_targeting::target>() :
                                        interact_target( sprite_hit );
                    // Browsing a fixed container is a read-only UI operation like G.
                    // Do not queue it behind movement or rebuild the action list on a
                    // later tick. Transfers and moving cargo still go through authority.
                    const bool browse = pointed && ( pressed_site || pressed_cargo ) &&
                                        fp3d_interaction::can_browse_on_tap( u, m, *pointed );
                    auto choice = browse ? std::nullopt : at_tile( pointed );
                    if( !choice && !fp3d_compositor::view_3d() && !sprite_hit &&
                        ( !pointed || !pointed->creature_entity_id ) ) {
                        for( const auto &nearby : m.points_in_radius( u.pos_bub( m ), 1, 0 ) ) {
                            choice = at_tile( fp3d_interaction::tile_target( nearby, u, m ) );
                            if( choice ) {
                                break;
                            }
                        }
                        // Preserve adjacent object priority. Sub-tile offsets can put
                        // a person two tile indices away within actual speaking range.
                        if( !choice ) {
                            for( const auto &nearby : m.points_in_radius( u.pos_bub( m ), 2, 0 ) ) {
                                if( square_dist( nearby, u.pos_bub( m ) ) != 2 ) {
                                    continue;
                                }
                                const auto candidate = fp3d_interaction::tile_target( nearby, u, m );
                                if( candidate && candidate->type == fp3d_targeting::kind::creature ) {
                                    choice = at_tile( candidate );
                                    if( choice ) {
                                        break;
                                    }
                                }
                            }
                        }
                    }
                    if( browse ) {
                        command.movement = {};
                        command.combat = {};
                        if( pressed_cargo ) {
                            stage_cargo( command, *pressed_cargo );
                        } else {
                            request_pickup( pointed->position );
                        }
                    } else if( choice && pressed_cargo && choice->action.action == ACTION_PICKUP ) {
                        stage_cargo( command, *pressed_cargo );
                    } else if( choice ) {
                        stage_tile_action( command, *choice, vertical_approach( u, choice->target, choice->action ),
                                           vehicle_controls );
                    } else if( fp3d_compositor::view_3d() ) {
                        if( !pointed && ( pressed_site || pressed_cargo || pressed_cabin ) ) {
                            report_lost_storage();
                        } else if( pointed && square_dist( u.pos_abs(), pointed->position ) > 1 ) {
                            add_msg( m_info, fp3d_ui::text( "Move closer to interact.", "请靠近后再互动。" ) );
                        } else {
                            add_msg( m_info, fp3d_ui::text( "Look at a nearby target.", "请对准附近目标。" ) );
                        }
                    } else {
                        add_msg( m_info, fp3d_ui::text( "Point at a nearby object or person to interact.",
                                                      "将鼠标指向附近的物体或人物以互动。" ) );
                    }
                }
            } else if( input.wait_pressed && !input.cancel_pressed ) {
                command.local_interaction = true;
                authority.stage_local_interaction( command.sequence, [&]( avatar &actor, map & ) {
                    if( !realtime_interaction_interrupted && authority.can_start_interaction() &&
                        !actor.in_vehicle ) {
                        actor.assign_activity( wait_activity, to_moves<int>( 5_minutes ) );
                    }
                } );
            } else if( const auto *arrived = authority.local_arrival() ) {
                if( const auto *choice = fp3d_interaction::arrival_choice( *arrived ) ) {
                    stage_tile_action( command, *choice, false, vehicle_controls, true );
                }
            }
        }
        const bool spell_aim = chosen_spell && input.focused && !panel &&
                               spell_buttons.aiming( input.aim_held, input.primary_held, !held_spell.empty() ) &&
                               !tile_menu && !respawn.panel && !fp3d_multiplayer::chat::typing();
        if( !held_spell.empty() ) {
            if( u.activity.id().str() != "ACT_SPELLCASTING" || u.activity.name != held_spell ) {
                held_spell.clear();
            } else if( !spell_aim || !input.primary_held || input.cancel_pressed ||
                       chosen_spell->id != held_spell ) {
                u.cancel_activity();
                held_spell.clear();
            }
        }
        if( chosen_spell && chosen_spell->locked_monster &&
            ( !spell_aim || !realtime::visible_spell_monster( u, chosen_spell->locked_monster ) ) ) {
            chosen_spell->locked_monster = 0;
        }
        pending_action |= spell_aim;
        // A hold can span several steps before it produces a command.
        // Keep the target outline and pickup hint live for the whole gesture.
        pending_action |= input.reload_gesture.holding() || input.reload_long ||
                          input.interact_gesture.holding() || input.interact_pressed || input.interact_long ||
                          command.local_interaction || command.movement.x || command.movement.y ||
                          command.combat.primary_pressed || command.combat.primary_held ||
                          command.combat.aim_held || command.combat.cancel_pressed ||
                          command.combat.reload_pressed || command.combat.cycle_fire_mode;
        if( command.local_interaction ) {
            command.combat.auto_melee = false;
        }
        session.submit( local_player, command );
        const realtime::frame_update frame = advance_world(
                std::chrono::duration_cast<std::chrono::nanoseconds>( elapsed ), false );
        const bool sampling = fp3d_regression::sampling_realtime_frames();
        const bool interrupted_this_frame = realtime_interaction_interrupted;
        if( frame.steps > 0 ) {
            session.receive_events();
            if( std::exchange( realtime_interaction_interrupted, false ) ) {
                authority.cancel_local_travel();
                native_action.reset();
                pending_cargo.reset();
                wheel_target.reset();
                pending_dismount.reset();
                native_panel_action.reset();
                pending_drive.reset();
                panel_stations.clear();
                pending_dialogue.reset();
                pending_construction.reset();
                pending_deployment.reset();
                pending_craft.reset();
                pending_spell.reset();
                shortcut.reset();
                categories_requested = false;
                close_tile_menu();
                close_panel();
            }
            if( uquit != QUIT_WATCH && session_finished() ) {
                close_panel();
                break;
            }
            publish_presentation( spell_aim || command.combat.aim_held ||
                                  ( mutation && input.focused && !panel && !tile_menu ), true );
            const bool idle = fp3d_compositor::view_3d() && !pending_action && !interrupted_this_frame &&
                              !panel && !tile_menu && !u.activity && !u.in_vehicle &&
                              !authority.local_travel_active() && !authority.has_dynamic_actors();
            const bool reuse_camera = !idle_snapshots.publish( idle, frame.steps );
            if( sampling ) {
                fp3d_regression::turn_probe reason( reuse_camera ? "snapshot_idle_reuse" :
                        idle ? "snapshot_idle_full" : pending_action ? "snapshot_input" :
                        authority.has_dynamic_actors() ? "snapshot_actors" : "snapshot_other" );
            }
            pending_action = false;
            invalidate_main_ui_adaptor();
        } else if( !( camera_from == camera_to ) ) {
            // Render between ticks without restarting the walk animation or
            // rebuilding the world snapshot at display frequency.
            publish_camera( false );
        }
        // A nested menu may be moving items between containers. Save only after
        // it has returned and the authority has finished the current frame.
        // Handle an explicitly bound single-player quickload before autosave
        // can overwrite the checkpoint the player is trying to restore.
        const bool manual_load = input.focused && input.quickload_pressed && !hosting &&
                                 !panel && !tile_menu && uquit == QUIT_NO && !u.is_dead_state();
        if( manual_load ) {
            quickload();
            if( uquit == QUIT_NOSAVED ) {
                break;
            }
            previous_frame = wall_clock::now();
        }
        const bool manual_save = input.focused && input.quicksave_pressed;
        const bool automatic_save = frame.steps > 0 && moves_since_last_save &&
                                    get_option<bool>( "AUTOSAVE" ) && save_schedule.due(
                                        std::chrono::seconds( get_option<int>( "AUTOSAVE_TURNS" ) ),
                                        std::time( nullptr ) >= last_save_timestamp +
                                        60 * get_option<int>( "AUTOSAVE_MINUTES" ), frame_start );
        auto checkpoint = admissions.checkpoint_changes( uquit == QUIT_WATCH );
        if( solo_checkpoint_due && frame_start >= *solo_checkpoint_due ) {
            checkpoint = save();
            if( *checkpoint ) {
                solo_checkpoint_due.reset();
            } else {
                solo_checkpoint_due = std::chrono::steady_clock::now() + std::chrono::seconds( 3 );
                add_msg( m_bad, fp3d_ui::text( "Saving failed. Retrying in three seconds.",
                                              "保存失败，三秒后自动重试。" ) );
            }
        }
        if( checkpoint ) {
            previous_frame = wall_clock::now();
            if( *checkpoint ) {
                moves_since_last_save = 0;
                last_save_timestamp = std::time( nullptr );
            }
            save_schedule.completed( *checkpoint, previous_frame );
        } else if( !manual_load && ( manual_save || automatic_save ) &&
                   uquit == QUIT_NO && !u.is_dead_state() ) {
            const bool saved = quicksave();
            previous_frame = wall_clock::now();
            save_schedule.completed( saved, previous_frame );
        }
        if( const auto cargo = std::exchange( pending_cargo, std::nullopt );
            cargo && !interrupted_this_frame && input.focused && !panel && !tile_menu &&
            uquit == QUIT_NO && authority.can_start_interaction() ) {
            if( const auto position = cargo->resolve( m, u ) ) {
                pickup_cargo = cargo;
                pickup_target = position;
                open_panel( -1 );
            } else {
                report_lost_storage();
            }
        }
        if( interrupted_this_frame ) {
            while( const auto request = authority.current_encounter() ) {
                authority.answer_encounter( request->sequence, mattack::response::cancel );
            }
        } else if( input.focused && !panel && !tile_menu && !native_action && !native_panel_action &&
                   !pending_dialogue && !pending_dismount && !pending_construction && !pending_deployment &&
                   !pending_craft && !pending_spell && uquit == QUIT_NO && authority.can_start_interaction() ) {
            if( const auto request = authority.current_encounter() ) {
                const auto valid = [&] {
                    const auto current = authority.current_encounter();
                    return current && current->sequence == request->sequence && authority.can_start_interaction();
                };
                authority.cancel_local_travel();
                const auto answer = run_live_menu( [&] {
                    const auto choice = mattack::ask_encounter( request->kind, true );
                    return realtime::modal_input_interrupted() ? mattack::response::cancel : choice;
                }, valid );
                authority.answer_encounter( request->sequence,
                                            valid() && !realtime_interaction_interrupted ? answer : mattack::response::cancel );
            }
        }
        if( const auto water = authority.take_water_request() ) {
            const auto origin = u.pos_abs();
            const auto valid = [&] {
                return u.pos_abs() == origin && square_dist( origin, *water ) == 1 &&
                       origin.z() == water->z() && authority.can_start_interaction();
            };
            const bool allow = input.focused && !panel && !tile_menu && valid() &&
                               run_live_menu( [&] {
                const auto tile = get_map().get_bub( *water );
                return get_map().has_flag( ter_furn_flag::TFLAG_SWIMMABLE, tile ) ?
                       avatar_action::confirm_water_entry( u ) :
                       query_yn( fp3d_ui::text( "Step off this ledge? The fall could kill you.",
                                                "确认跳下？坠落可能重伤或死亡。" ) );
            }, valid );
            authority.answer_water_request( *water, allow && valid() && !realtime_interaction_interrupted );
        }
        if( auto mount = std::exchange( pending_dismount, nullptr ) ) {
            const auto valid = [&] {
                return u.is_mounted() && u.mounted_creature == mount && !mount->is_dead() &&
                       mount->pos_abs() == u.pos_abs() && authority.can_start_interaction();
            };
            if( valid() ) {
                const int before = u.get_moves();
                run_live_menu( [&] { u.dismount(); }, valid );
                authority.settle_interaction_moves( before, false );
            }
        }
        if( native_action ) {
            const auto interaction = std::exchange( native_action, std::nullopt );
            const auto target = current_target( *interaction );
            const int reach = tile_action_reach( interaction->action );
            if( target && interaction_in_range( u, m, *target, interaction->action ) &&
                authority.can_start_interaction() ) {
                const auto tile = m.get_bub( target->position );
                action_id action = interaction->action.action;
                const auto choices = realtime_tile_entries( u, m, *target, vehicle_controls );
                const bool action_available = std::any_of( choices.begin(), choices.end(),
                [&]( const auto &entry ) {
                    return entry.enabled && entry.action == action &&
                           tile_command( entry ) == interaction->action.command;
                } );
                if( action_available && action == ACTION_CRAFT && modern_ui ) {
                    open_panel( 2 );
                } else if( action_available && action == ACTION_PICKUP ) {
                    request_pickup( target->position );
                } else if( action_available && ( action == ACTION_MOVE_UP || action == ACTION_MOVE_DOWN ) ) {
                    vertical_action( action );
                } else if( action_available ) {
                    // Keep the selected NPC alive until the native dialogue or trade unwinds.
                    auto *person = interaction->person ? find_npc( *interaction->person ) : nullptr;
                    const auto keep_person = person ? shared_from( *person ) : shared_ptr_fast<npc>();
                    auto *chosen = fp3d_interaction::context_creature( *target );
                    const auto pet = chosen && chosen->as_monster() ?
                                     get_creature_tracker().shared_monster( *chosen->as_monster() ) :
                                     shared_ptr_fast<monster>();
                    const auto selected = m.veh_at( tile );
                    const bool vehicle_menu = target->type == fp3d_targeting::kind::vehicle ||
                                              target->type == fp3d_targeting::kind::appliance;
                    const auto chassis = vehicle_menu && selected ? selected->vehicle().get_safe_reference() :
                                         safe_reference<vehicle>();
                    const int part_count = chassis ? chassis->part_count() : 0;
                    std::optional<realtime::interaction_watch> damage;
                    const bool social = keep_person && chosen == keep_person.get() &&
                                        realtime::can_interact_with_npc( u, *keep_person, m );
                    if( keep_person && chosen == keep_person.get() ) {
                        damage.emplace( get_event_bus(), u.getID(), keep_person->getID() );
                    }
                    const auto still_reachable = [&] {
                        if( damage && damage->interrupted() ) {
                            realtime_interaction_interrupted = true;
                            return false;
                        }
                        if( social && !realtime::can_interact_with_npc( u, *keep_person, m ) ) {
                            return false;
                        }
                        if( creature_action( interaction->action ) && chosen ) {
                            const auto current = current_target( *interaction );
                            return current && fp3d_interaction::context_creature( *current ) == chosen &&
                                   realtime::within_interaction_reach( u, *chosen, m );
                        }
                        if( vehicle_menu ) {
                            const auto now = m.veh_at( target->position );
                            if( !chassis || !now || chassis.get() != &now->vehicle() ||
                                chassis->part_count() != part_count ) {
                                return false;
                            }
                        }
                        const auto current = current_target( *interaction );
                        return current && square_dist( u.pos_abs(), current->position ) <= reach;
                    };
                    const bool was_mounted = u.is_mounted();
                    const int previous_level = u.posz();
                    const int before = u.get_moves();
                    run_live_menu( [&] {
                        if( !still_reachable() ) {
                            return;
                        }
                        if( interaction->action.command == "REALTIME_ROBOT" ) {
                            if( pet ) {
                                realtime::show_robot_menu( u, *pet, m, get_creature_tracker() );
                            }
                        } else if( action == ACTION_EXAMINE && interaction->action.command.empty() &&
                                   target->type == fp3d_targeting::kind::creature ) {
                            // Never let native tile lookup substitute another occupant.
                            if( keep_person && chosen == keep_person.get() && !u.is_mounted() ) {
                                npc_menu( *keep_person );
                            } else if( pet && pet->has_effect( efftype_id( "pet" ) ) && !u.is_mounted() ) {
                                monexamine::pet_menu( *pet );
                            }
                        } else if( action == ACTION_EXAMINE && vehicle_menu &&
                                   fp3d_compositor::view_3d() && interaction->action.command.empty() &&
                                   fp3d_interaction::show_live_vehicle_menu( u, m, tile,
                                           interaction->short_interact, false ) ) {
                            return;
                        } else if( interaction->action.command == "REALTIME_BUILD_SITE" ) {
                            examine_realtime_construction( u, tile );
                        } else if( !fp3d_interaction::execute_context_command( interaction->action.command,
                                tile, u, m, true ) ) {
                            do_regular_action( action, u, reach == 0 ? std::nullopt :
                                               std::optional<tripoint_bub_ms>( tile ) );
                        }
                    }, still_reachable, action != ACTION_PEEK && !is_reload_menu( action ) );
                    if( previous_level != u.posz() || ( !was_mounted && u.is_mounted() ) ) {
                        authority.settle_interaction_moves( before, false );
                    } else if( u.get_moves() < before && !u.activity ) {
                        authority.settle_interaction_moves( before );
                    }
                } else if( interaction->storage ) {
                    report_lost_storage();
                }
            } else if( interaction->storage && authority.can_start_interaction() ) {
                report_lost_storage();
            }
        }
        if( const auto study = std::exchange( pending_spell, std::nullopt ) ) {
            const auto available = [&] {
                return authority.can_start_interaction() &&
                       realtime::spell_source_available( u, study->book, study->device );
            };
            if( available() ) {
                close_panel();
                authority.cancel_local_travel();
                run_live_menu( [&] {
                    realtime::choose_spell_study( u, study->book, study->device );
                }, available );
            } else {
                panel_feedback = _( "The item is no longer available." );
            }
        }
        if( const auto craft = std::exchange( pending_craft, std::nullopt ) ) {
            const auto origin = u.pos_abs();
            const auto valid = [&] {
                return panel && panel->get_is_open() && uquit == QUIT_NO && !u.is_dead_state() &&
                       !realtime_interaction_interrupted && authority.can_start_interaction() &&
                       u.pos_abs() == origin && pickup_valid();
            };
            if( valid() ) {
                authority.cancel_local_travel();
                const int before = u.get_moves();
                std::string feedback;
                run_live_menu( [&] {
                    fp3d_inventory::execute( *craft, u, m, &feedback );
                }, valid );
                authority.settle_interaction_moves( before );
                if( realtime_interaction_interrupted || u.is_dead_state() ) {
                    close_panel();
                } else if( panel ) {
                    fp3d_compositor::set_input_context( "REALTIME_PANEL" );
                    panel_feedback = std::move( feedback );
                    next_panel_refresh = {};
                }
            } else if( panel ) {
                panel_feedback = _( "You can't do that right now." );
            }
        }
        if( const auto deploy = std::exchange( pending_deployment, std::nullopt ) ) {
            const auto &source = deploy->items.front().first;
            const bool needs_stable_footing = fp3d_inventory::is_deployment( *deploy ) ||
                                             fp3d_inventory::is_single_repair( *deploy );
            if( authority.can_start_interaction() && fp3d_inventory::is_realtime_native_use( *deploy ) &&
                fp3d_inventory::accessible( source, u, m ) && source->is_owned_by( u, true ) &&
                ( !needs_stable_footing || ( !u.in_vehicle && !u.is_mounted() ) ) ) {
                close_panel();
                authority.cancel_local_travel();
                const auto origin = u.pos_abs();
                const int before = u.get_moves();
                std::string feedback;
                run_live_menu( [&] {
                    fp3d_inventory::execute( *deploy, u, m, &feedback );
                }, [&] {
                    return u.pos_abs() == origin && authority.can_start_interaction() &&
                           fp3d_inventory::accessible( source, u, m ) && source->is_owned_by( u, true );
                } );
                if( !feedback.empty() ) {
                    add_msg( m_info, "%s", feedback );
                }
                authority.settle_interaction_moves( before );
            } else {
                panel_feedback = _( "You can't do that right now." );
            }
        }
        // The original cable action queues a follow-up menu. Consume it outside
        // the authority step so its idle callback can advance the same session.
        if( auto request = authority.take_link_request( interrupted_this_frame ||
                           realtime_interaction_interrupted || uquit != QUIT_NO ) ) {
            item_location &source = *request;
            const auto reachable = [&] {
                return source && source.held_by( u ) && source->type->can_use( "link_up" ) &&
                       !source->link_has_state( link_state::needs_reeling ) &&
                       fp3d_inventory::accessible( source, u, m ) && source->is_owned_by( u, true );
            };
            if( authority.can_start_interaction() && reachable() ) {
                close_panel();
                authority.cancel_local_travel();
                const int before = u.get_moves();
                run_live_menu( [&] { u.invoke_item( source.get_item(), "link_up" ); }, reachable );
                authority.settle_interaction_moves( before );
            }
        }
        if( const auto group = std::exchange( pending_construction, std::nullopt ) ) {
            close_panel();
            authority.cancel_local_travel();
            const auto origin = u.pos_abs();
            if( authority.can_start_interaction() ) {
                run_live_menu( [&] { fp3d_construction::begin( *group ); }, [&] {
                    return u.pos_abs() == origin && authority.can_start_interaction();
                } );
            }
        }
        if( const auto id = std::exchange( pending_dialogue, std::nullopt ) ) {
            open_dialogue( *id );
        }
        if( auto action = std::exchange( native_panel_action, std::nullopt ) ) {
            close_panel();
            if( *action == ACTION_ACTIONMENU ) {
                categories_requested = true;
            } else if( *action == ACTION_CRAFT && fp3d_compositor::uses_hud() ) {
                open_panel( 2 );
            } else if( *action == ACTION_PICKUP && fp3d_compositor::uses_hud() ) {
                request_pickup();
            } else if( *action == ACTION_CONTROL_VEHICLE ) {
                authority.cancel_local_travel();
                choose_station = true;
                show_vehicle_status = true;
            } else if( *action == ACTION_DEBUG || realtime::settings_menu_action( *action ) ) {
                transport.receive_commands();
                authority.cancel_local_travel();
                publish_presentation( false );
                fp3d_compositor::set_input_context( "UILIST" );
                if( *action == ACTION_KEYBINDINGS ) {
                    auto bindings = get_default_mode_input_context();
                    fp3d_input::display_bindings( bindings );
                    idle_snapshots = {};
                } else {
                    do_regular_action( *action, u, std::nullopt );
                }
                previous_frame = wall_clock::now();
                input = {};
                fp3d_compositor::set_input_context( "DEFAULTMODE" );
            } else if( authority.can_start_interaction() ) {
                if( *action == ACTION_LOOK ) {
                    run_live_menu( [&] { look_around(); }, no_target, false );
                } else if( *action == ACTION_EAT ) {
                    // Request only the picker here. Native eat_here can transform
                    // a grazing tile before the consumption actor accepts it.
                    u.assign_activity( activity_id( "ACT_EAT_MENU" ) );
                } else if( *action == ACTION_SORT_ARMOR ) {
                    u.assign_activity( activity_id( "ACT_ARMOR_LAYERS" ) );
                } else if( *action == ACTION_OPEN_CONSUME ) {
                    run_live_menu( [&] { open_consume_item_menu(); }, no_target, false );
                } else if( *action == ACTION_MOVE_UP || *action == ACTION_MOVE_DOWN ) {
                    vertical_action( *action );
                } else {
                    run_live_menu( [&] { do_regular_action( *action, u, std::nullopt ); }, no_target,
                                   *action != ACTION_MAP && *action != ACTION_CAST_SPELL &&
                                   !is_reload_menu( *action ) );
                }
            }
        }
        // Also handles a completed serving or a saved menu. Neither a selector
        // nor a nested input loop may be entered from a fixed simulation step.
        if( authority.activity_menu_ready( interrupted_this_frame ||
                                           realtime_interaction_interrupted || uquit != QUIT_NO ) &&
            input.focused && !panel && !tile_menu ) {
            authority.cancel_local_travel();
            if( authority.pull_ready() ) {
                // Keep only IDs across a live selector. The original targets may
                // move, disappear or be replaced while the world keeps ticking.
                const auto candidates = authority.pull_targets();
                uilist menu;
                menu.text = fp3d_ui::text( "Choose a creature to pull", "选择要拉拽的生物" );
                for( size_t i = 0; i < candidates.size(); ++i ) {
                    const auto &target = candidates[i];
                    menu.addentry( static_cast<int>( i ), true, MENU_AUTOASSIGN,
                                   string_format( "%s  (%+.1f, %+.1f)", target.name, target.dx, target.dy ) );
                }
                realtime::entity_id selected;
                if( candidates.empty() ) {
                    add_msg( m_info, fp3d_ui::text( "No visible creatures in reach.", "范围内没有可见的生物。" ) );
                } else {
                    run_live_menu( [&] { menu.query(); }, [&] { return authority.pull_ready(); }, false );
                    if( !realtime_interaction_interrupted && uquit == QUIT_NO && menu.ret >= 0 &&
                        static_cast<size_t>( menu.ret ) < candidates.size() ) {
                        selected = candidates[menu.ret].id;
                    }
                }
                if( !authority.finish_pull( selected ) && selected.value ) {
                    add_msg( m_info, fp3d_ui::text( "The target is no longer available.", "目标已失效或超出范围。" ) );
                }
            } else if( realtime::spell_cast_ready( u.activity ) ) {
                const bool keep_aim = input.aim_held && fp3d_spell_mode::selected;
                run_live_menu( [&] { realtime::finish_spell_cast( u ); }, no_target, false );
                // A completed spell resets menu input. Restore only the original
                // right-button hold, never a click that belonged to the menu.
                if( keep_aim && fp3d_spell_mode::selected && SDL_GetKeyboardFocus() &&
                    ( SDL_GetMouseState( nullptr, nullptr ) & SDL_BUTTON_RMASK ) ) {
                    input.aim_held = true;
                }
            } else {
                const auto menu = u.activity.id();
                const int before = u.get_moves();
                run_live_menu( [&] {
                    menu->call_do_turn( &u.activity, &u );
                }, no_target, false );
                const bool armor = menu.str() == "ACT_ARMOR_LAYERS";
                const bool resume = armor && u.get_moves() < before && !realtime_interaction_interrupted;
                if( armor ) {
                    authority.settle_interaction_moves( before );
                }
                if( !resume && u.activity.id() == menu ) {
                    u.activity.set_to_null();
                }
            }
        }
        // The driver's own route may keep ticking while its limit is being edited.
        // Do not admit other work or unrelated device callbacks through this exception.
        const bool route_menu = device_menu && !choose_station && u.controlling_vehicle &&
                                fp3d_interaction::navigating( u );
        if( ( choose_station || device_menu ) && input.focused && !panel && !tile_menu &&
            uquit == QUIT_NO && !interrupted_this_frame && ( route_menu || authority.can_start_interaction() ) ) {
            const int before = u.get_moves();
            const auto drive = run_live_menu( [&] {
                if( choose_station ) {
                    device_menu = fp3d_interaction::choose_vehicle_panel( u, m, panel_stations );
                }
                return device_menu && device_menu->resolve( u, m ) ?
                       device_menu->show( u, m, show_vehicle_status && !route_menu, vehicle_controls ) : driving_action::none;
            }, no_target );
            authority.settle_interaction_moves( before );
            if( drive != driving_action::none && !realtime_interaction_interrupted && uquit == QUIT_NO ) {
                if( drive == driving_action::navigate ) {
                    open_panel( 4 );
                } else if( drive == driving_action::stop_navigation ) {
                    if( fp3d_interaction::navigating( u ) ) {
                        u.cancel_activity();
                    }
                } else {
                    pending_drive.emplace( *device_menu, drive );
                }
            }
        }
        if( choose_station ) {
            panel_stations.clear();
        }
        if( input.reload_long && input.focused && !input.cancel_pressed && !panel && !tile_menu &&
            uquit == QUIT_NO && !interrupted_this_frame && authority.can_start_interaction() ) {
            const auto options = fp3d_reload_wheel::collect( u, m );
            if( !options.types.empty() ) {
                authority.cancel_local_travel();
                const auto valid = [&] {
                    return options.target && authority.can_start_interaction() && options.target.held_by( u );
                };
                const auto selected = run_live_menu( [&] {
                    return fp3d_reload_wheel::choose( options );
                }, valid, false );
                if( selected && valid() && !realtime_interaction_interrupted ) {
                    options.start( u, m, *selected, true );
                }
            }
        }
        const auto open_hold_wheel = [&]( const std::vector<fp3d_quick_menu::entry> &entries ) {
            if( !fp3d_compositor::survival_menu_available() ) {
                return false;
            }
            input.interact_gesture.cancel();
            fp3d_input::world_gestures().cancel();
            auto &io = ImGui::GetIO();
            tile_wheel_restore_no_mouse = ( io.ConfigFlags & ImGuiConfigFlags_NoMouse ) != 0;
            io.ConfigFlags &= ~ImGuiConfigFlags_NoMouse;
            io.ClearInputMouse();
            tile_menu = fp3d_quick_menu::create_context( entries,
                        fp3d_ui::text( "Target Actions", "\u76ee\u6807\u64cd\u4f5c" ),
                        fp3d_modern_ui::scale_percent() );
            tile_wheel_camera = camera_mode();
            tile_wheel_movement_ready = !moving;
            fp3d_compositor::set_input_context( fp3d_compositor::view_3d() ? "FP3D_WHEEL" :
                                               "MODERN_2D_CONTEXT" );
            publish_presentation( false );
            invalidate_main_ui_adaptor();
            return true;
        };
        if( assist_wheel && input.focused && !panel && !tile_menu && uquit == QUIT_NO &&
            !interrupted_this_frame && authority.can_assist( u, assist_wheel->target ) &&
            open_hold_wheel( { fp3d_quick_menu::assist_entry( assist_wheel->stop ) } ) ) {
            tile_assist = assist_wheel;
        }
        if( wheel_target && input.focused && !panel && !tile_menu && uquit == QUIT_NO &&
            authority.can_start_interaction() && !interrupted_this_frame ) {
            auto target = *wheel_target;
            // A passenger's destination or cargo follows its mount for the whole gesture.
            const bool refreshed = ( pressed_cargo || pressed_cabin ) ?
                                   refresh_mount_hit( target, pressed_cargo, pressed_cabin, pressed_site ) :
                                   !fp3d_compositor::view_3d() || target.origin == u.pos_abs() ||
                                   fp3d_interaction::refresh_realtime_fixture( target, u, m );
            if( refreshed && ( !pressed_site || pressed_site->matches( m ) ) &&
                ( !pressed_binding || pressed_binding->matches( m, target, {} ) ) &&
                fp3d_interaction::context_target_valid( target, u, m ) ) {
                const auto binding = pressed_binding ? *pressed_binding :
                                     fp3d_interaction::target_binding( m, target );
                auto entries = realtime_tile_entries( u, m, target, vehicle_controls );
                entries.erase( std::remove_if( entries.begin(), entries.end(), [&]( const auto &entry ) {
                    return tile_command( entry ) == "MODERN_2D_TRAVEL" ||
                           ( tile_command( entry ) == "FP3D_BOARD_SEAT" && !binding.matches( m, target, entry ) ) ||
                           ( !interaction_in_range( u, m, target, entry ) &&
                             !vertical_approach( u, target, entry ) );
                } ), entries.end() );
                fp3d_interaction::add_cabin_actions( entries, m, u, target.position, pressed_cabin,
                                                    pressed_cargo );
                if( std::none_of( entries.begin(), entries.end(), []( const auto &entry ) {
                    return entry.visible && entry.enabled;
                } ) ) {
                    add_msg( m_info, fp3d_ui::text( "No actions within reach.",
                                                   "\u5f53\u524d\u8303\u56f4\u5185\u6ca1\u6709\u53ef\u7528\u64cd\u4f5c\u3002" ) );
                } else {
                    // Some transient entry labels (e.g. creature/item info)
                    // belong to collectors. The frame-owned menu retains them.
                    tile_menu_labels.clear();
                    tile_menu_labels.reserve( 2 * entries.size() );
                    for( auto &entry : entries ) {
                        if( entry.label ) {
                            entry.label = tile_menu_labels.emplace_back( entry.label ).c_str();
                        }
                        if( entry.description ) {
                            entry.description = tile_menu_labels.emplace_back( entry.description ).c_str();
                        }
                    }
                    if( open_hold_wheel( entries ) ) {
                        tile_menu_target = target;
                        tile_menu_person = tile_npc( target );
                        tile_menu_cabin = pressed_cabin;
                        tile_menu_cargo = pressed_cargo;
                        menu_storage = pressed_site;
                        menu_binding = binding;
                    }
                }
            } else if( pressed_site || pressed_cargo || pressed_cabin ) {
                report_lost_storage();
            }
        }
        if( input.actions_pressed && input.focused && !panel && !tile_menu && uquit == QUIT_NO &&
            !u.is_dead_state() ) {
            authority.cancel_local_travel();
            publish_presentation( false );
            const auto entries = fp3d_quick_menu::realtime_entries( fp3d_modern_ui::magiclysm_enabled() );
            const auto choice = run_live_menu( [&] {
                return fp3d_quick_menu::show_context( entries,
                                                      fp3d_ui::text( "Quick Actions", "快捷行动" ),
                                                      fp3d_quick_menu::realtime_slots );
            }, no_target );
            if( choice && !realtime_interaction_interrupted && !u.is_dead_state() ) {
                if( tile_command( *choice ) == "FP3D_PICKUP_LONG" || choice->action == ACTION_PICKUP ) {
                    request_pickup();
                } else if( tile_command( *choice ) == fp3d_quick_menu::auto_attack_command ) {
                    add_msg( m_info, "%s", fp3d_quick_menu::toggle_auto_attack() );
                } else if( tile_command( *choice ) == "FP3D_HELD_ITEM" ) {
                    open_panel( fp3d_modern_ui::held_item_page );
                } else if( tile_command( *choice ) == "FP3D_PANEL" ) {
                    if( fp3d_compositor::uses_hud() ) {
                        open_panel( -1 );
                    } else {
                        shortcut = ACTION_INVENTORY;
                    }
                } else if( tile_command( *choice ) == "FP3D_MAGIC_MENU" ) {
                    if( fp3d_compositor::uses_hud() ) {
                        open_panel( 13 );
                    } else {
                        shortcut = ACTION_INVENTORY;
                    }
                } else if( choice->action == ACTION_ACTIONMENU ) {
                    categories_requested = true;
                } else if( choice->action != ACTION_NULL ) {
                    shortcut = choice->action;
                }
            }
        }
        if( std::exchange( categories_requested, false ) && !realtime_interaction_interrupted &&
            uquit == QUIT_NO && !u.is_dead_state() ) {
            authority.cancel_local_travel();
            publish_presentation( false );
            const action_id selected = run_live_menu( [&] {
                return realtime::show_action_categories( m );
            }, no_target );
            if( !realtime_interaction_interrupted ) {
                if( !fp3d_compositor::uses_hud() &&
                    ( selected == ACTION_PICKUP || selected == ACTION_MAP || selected == ACTION_USE ||
                      selected == ACTION_INVENTORY || selected == ACTION_DROP ) ) {
                    shortcut = selected;
                } else if( selected == ACTION_PICKUP ) {
                    request_pickup();
                } else if( selected == ACTION_MAP ) {
                    open_panel( 4 );
                } else if( selected == ACTION_USE || selected == ACTION_INVENTORY || selected == ACTION_DROP ) {
                    open_panel( selected == ACTION_USE ? fp3d_modern_ui::use_item_page :
                                selected == ACTION_DROP ? fp3d_modern_ui::drop_item_page : fp3d_modern_ui::backpack_page );
                } else if( selected == ACTION_TOGGLE_RUN ) {
                    running = !running && ( u.is_mounted() || u.can_run() );
                    posture = stance::walk;
                } else if( selected == ACTION_RELOAD_WIELDED || realtime::native_menu_action( selected ) ||
                           realtime::settings_menu_action( selected ) ) {
                    shortcut = selected;
                }
            }
        }
        if( panel && pickup_cargo ) {
            pickup_target = pickup_cargo->resolve( m, u );
        }
        if( panel && ( !panel->get_is_open() || ( pickup_cargo ? !pickup_target : !pickup_valid() ) ) ) {
            close_panel();
        }
        if( panel ) {
            const bool refresh = frame_start >= next_panel_refresh;
            fp3d_modern_ui::update_realtime( *panel, !authority.can_start_interaction(), refresh,
                                            std::exchange( panel_feedback, std::nullopt ),
                                            pickup_cargo ? pickup_target : std::nullopt );
            if( refresh ) {
                next_panel_refresh = frame_start + std::chrono::milliseconds( 250 );
            }
        }
        {
            if( pending_action || panel || tile_menu || !input.focused || !fp3d_compositor::view_3d() ) {
                idle_snapshots = {};
            }
            restore_on_out_of_scope restore_idle( fp3d_performance::camera_gate );
            fp3d_performance::camera_gate = &idle_snapshots;
            refresh_realtime_display();
        }
        // Rendering and nested menus can consume the entire remaining tick.
        const auto since_poll = std::chrono::duration_cast<std::chrono::nanoseconds>(
                                    wall_clock::now() - previous_frame );
        // Wake once at the early boundary, then keep the normal idle wait
        // if no input arrived. Never spin through the second half of a tick.
        const auto window = scheduler.time_until_input_window();
        const auto wake = window.count() > 0 ? window : scheduler.time_until_step();
        fp3d_performance::wait_for_realtime_input( wake - since_poll );
    }
    respawn.panel.reset();
    if( fp3d_multiplayer::awaiting_respawn( u ) ) {
        fp3d_compositor::cancel_player_death();
    }
    close_tile_menu();
    close_panel();
    return close_application;
}

#endif // TILES && ENABLE_FP3D
