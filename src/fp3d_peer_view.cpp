#include "modern_throw.h"
#include "fp3d_reach.h"
#include "fp3d_realtime_range.h"
#include "weapon_guard.h"
#include "weapon_mode.h"
#include "fp3d_fling.h"
#include "fp3d_attack_bar.h"
#include "realtime_fling.h"
#include "fp3d_peer_view.h"
#include "realtime_creature_progress.h"
#include "realtime_monster_attack.h"
#include "fp3d_job_page.h"
#include "fp3d_admission.h"
#include "realtime_corpse_work.h"
#include "uilist.h"
#include "fp3d_vehicle_status.h"
#include "butchery.h"
#include "realtime_item_work.h"
#include "realtime_sight.h"
#include "current_map.h"
#include "realtime_aircraft_sight.h"
#include "realtime_cabin_sight.h"
#include "realtime_spell_cast.h"
#include "realtime_spell_choice.h"
#include "scoped_crafter.h"
#include "bodypart.h"
#include "magic.h"
#include "scoped_rng.h"
#include "realtime_robot.h"
#include "fp3d_peer_impacts.h"
#include "fp3d_projectile_fx.h"
#include "fp3d_monster_hit.h"
#include "fp3d_ultica_walk.h"
#include "fp3d_zombie_fall.h"
#include "fp3d_player_hit.h"
#include "fp3d_hit_marker.h"
#include "realtime_messages.h"
#include "tile_variation.h"
#include "realtime_regions.h"
#include "fp3d_debris_motion.h"
#include <deque>
#include "realtime_hearing.h"
#include "fp3d_peer_inventory.h"
#include "iuse_software.h"
#include "fp3d_dialogue.h"
#include "fp3d_trade.h"
#include "fp3d_snapshot.h"
#include "fp3d_item_float.h"
#include "fp3d_compositor.h"
#include "fp3d_camera.h"
#include "fp3d_peer_scene.h"
#include "fp3d_peer_vehicles.h"
#include "game_constants.h"
#include "graffiti_tile.h"

#include <algorithm>
#include <atomic>
#include <array>
#include <cmath>
#include <sstream>
#include <unordered_set>

#include "avatar.h"
#include "crash.h"
#include "cached_options.h"
#include "options.h"
#include "cata_tiles.h"
#include "fp3d_creature_icons.h"
#include "fp3d_peer_grid.h"
#include "fp3d_peer_pixels.h"
#include "fp3d_zombie_speed.h"
#include <climits>
#include "cata_scope_helpers.h"
#include "fp3d_multiplayer.h"
#include "fp3d_room_chat.h"
#include "fp3d_vehicle_tile.h"
#include "fp3d_realtime_2d_pose.h"
#include "modern_2d_camera.h"
#include "output.h"
#include "fp3d_quick_menu.h"
#include "fp3d_window_actions.h"
#include "fp3d_curtain.h"
#include "fp3d_curtain_sight.h"
#include "fp3d_interaction.h"
#include "fp3d_nearby.h"
#include "fp3d_reload_wheel.h"
#include "fp3d_modern_ui.h"
#include "cata_imgui.h"
#include "fp3d_ui_language.h"
#include "fp3d_abilities.h"
#include "fp3d_vehicle_workbench.h"
#include "fp3d_simple_ui.h"
#include "fp3d_workout.h"
#include "fp3d_input.h"
#include "input.h"
#include "input_context.h"
#include "activity_type.h"
#include "realtime_player_simulation.h"
#include "imgui/imgui.h"
#include "fp3d_spell_map.h"
#include "json.h"
#include "json_loader.h"
#include "level_cache.h"
#include "lightmap.h"
#include "planar_visibility.h"
#include "map.h"
#include "mapbuffer.h"
#include "map_scale_constants.h"
#include "game.h"
#include "mapdata.h"
#include "activity_actor_definitions.h"
#include "flag.h"
#include "creature_tracker.h"
#include "gates.h"
#include "weather.h"
#include "iexamine.h"
#include "field.h"
#include "field_type.h"
#include "trap.h"
#include "mtype.h"
#include "monster.h"
#include "monster_attitude_ui.h"
#include "npc.h"
#include "realtime_collision.h"
#include "npc_speech.h"
#include "mutation.h"
#include "overlay_ordering.h"
#include "realtime_player_simulation.h"
#include "effect.h"
#include "item.h"
#include "item_info_viewer.h"
#include "catacharset.h"
#include "itype.h"
#include "iuse.h"
#include "iuse_actor.h"
#include "basecamp.h"
#include "overmap.h"
#include "overmapbuffer.h"
#include "map_selector.h"
#include "realtime_field_work.h"
#include "realtime_device_work.h"
#include "realtime_processor.h"
#include "item_location.h"
#include "realtime_door_activity.h"
#include "realtime_bash.h"
#include "realtime_climbing.h"
#include "realtime_vehicle.h"
#include "realtime_workbench.h"
#include "realtime_saved_seat.h"
#include "vpart_position.h"
#include "vehicle.h"
#include "veh_type.h"
#include "line.h"
#include "units_utility.h"
#include "cata_path.h"
#include "realtime_game_save.h"
#include "cata_utility.h"
#include "filesystem.h"
#include "fp3d_identity.h"
#include "sdltiles.h"
#include "string_formatter.h"
#include "world_simulation_settings.h"
#include <limits>

namespace fp3d_multiplayer
{
// Extend vpart_display's vp_id#variant key for drawing only. The logical ID
// and interaction target in the map snapshot never include a state suffix.
static std::string vehicle_tile_key( std::string key, bool open, bool broken )
{
    if( open || broken ) {
        if( key.find( vehicles::variant_separator ) == std::string::npos ) {
            key += vehicles::variant_separator;
        }
        key += vehicles::variant_separator;
        key += open ? "open" : "broken";
    }
    return key;
}

std::string working_name( const std::string &name, const realtime::work_status &work )
{
    if( work.activity.empty() ) {
        return name;
    }
    if( const char *title = fp3d_hud::personal_activity_title( work.activity, work.listening ) ) {
        return name + "  [" + title + "]";
    }
    const activity_id type( work.activity );
    if( !type.is_valid() || type->verb().empty() ) {
        return name;
    }
    std::string verb = type->verb().translated();
    if( fp3d_ui::uses_chinese() ) {
        if( work.activity == "ACT_CRAFT" ) {
            verb = "制作";
        } else if( work.activity == "ACT_BUTCHER" || work.activity == "ACT_BUTCHER_FULL" ) {
            verb = "屠宰";
        } else if( work.activity == "ACT_PULP" ) {
            verb = "砸碎尸体";
        }
        if( verb.rfind( "正在", 0 ) != 0 ) {
            verb = "正在" + verb;
        }
        if( work.activity != "ACT_PULP" && !string_ends_with( verb, "中" ) ) {
            verb += "中";
        }
    }
    if( work.helping ) {
        verb = fp3d_ui::text( "Assisting", "正在协助中" );
    }
    if( work.participants > 1 ) {
        verb += " ×" + std::to_string( work.participants );
    }
    return name + "  [" + verb + "]";
}

bool peer_activity_visible( const std::string &id )
{
    return id == "ACT_CRAFT" || id == "ACT_BUILD" || id == "ACT_VEHICLE" || id == "ACT_TRY_SLEEP" ||
           id == "ACT_OPERATION" || id == "ACT_CBM_SURGERY" || id == "ACT_RELOAD" ||
           id == "ACT_SPELLCASTING" || id == "ACT_PULL_CREATURE" ||
           id == "ACT_HACKING" || id == "ACT_LOCKPICK" || id == "ACT_HOTWIRE_CAR" ||
           id == "sleep" || id == "ACT_CONSUME" || id == "ACT_READ" ||
           id == "ACT_FIRSTAID" || id == "ACT_DISASSEMBLE" || id == "ACT_START_ENGINES" ||
           id == "ACT_FORAGE" || id == "ACT_HARVEST" || id == "ACT_CLEAR_RUBBLE" ||
           id == "ACT_PLANT_SEED" || id == "ACT_CHURN" || id == "ACT_FISH" ||
           id == "ACT_HACKSAW" || id == "ACT_BOLTCUTTING" || id == "ACT_OXYTORCH" ||
           id == "ACT_PICKAXE" || id == "ACT_JACKHAMMER" || id == "ACT_CHOP_LOGS" ||
           id == "ACT_UNLOAD" || id == "ACT_REALTIME_MAPLE" || id == "ACT_REALTIME_VAT" ||
           id == "ACT_REALTIME_PROCESSOR" || id == "ACT_START_FIRE" ||
           id == "ACT_PRYING" || id == "ACT_CHOP_TREE" ||
           id == "ACT_CHOP_PLANKS" || id == "ACT_REPAIR_ITEM" ||
           id == "ACT_HEATING" || id == "ACT_WASH" || id == "ACT_FILL_LIQUID" ||
           id == "ACT_FURNITURE_MOVE" || id == "ACT_TRAIN" || id == "ACT_TRAIN_TEACHER" ||
           id == "ACT_VEHICLE_FOLD" || id == "ACT_VEHICLE_UNFOLD" ||
           id == "ACT_BIKERACK_RACKING" || id == "ACT_BIKERACK_UNRACKING" ||
           id == "ACT_SHAVE" || id == "ACT_HAIRCUT" || id == "ACT_MEDITATE" ||
           id == "ACT_HAND_CRANK" || id == "ACT_GENERIC_GAME" || id == "ACT_GAME" ||
           id == "ACT_VIBE" ||
           id == "ACT_LONGSALVAGE" || id == "ACT_REEL_CABLE" || id == "ACT_MEND_ITEM" ||
           id == "ACT_DATA_HANDLING" || id == "ACT_EBOOKSAVE" || id == "ACT_E_FILE" ||
           id == "ACT_BINDER_COPY_RECIPE" ||
           id == "ACT_OUTFIT_SWAP" || id == "ACT_TREE_COMMUNION" ||
           id == "ACT_TENT_PLACE" || id == "ACT_TENT_DECONSTRUCT" || id == "ACT_CRACKING" ||
           id == "ACT_ATM" || id == "ACT_TOOLMOD_ADD" || id == "ACT_BASH" ||
           id == "ACT_GUNMOD_ADD" || id == "ACT_GUNMOD_REMOVE" ||
           id == "ACT_STUDY_SPELL" || id == "ACT_MOVE_ITEMS" ||
           id == "ACT_SOCIALIZE" || id == "ACT_WAIT_NPC" || id == "ACT_MEASURE" ||
           id == "ACT_GENERIC_EOC" || id == "ACT_SALINE_INFUSE" ||
           id == "ACT_PHONE_RECOVERY_BASIC" || id == "ACT_PHONE_RECOVERY_ADVANCED" ||
           id == "ACT_MOVE_LOOT" || id == "ACT_UNLOAD_LOOT" || id == "ACT_TIDY_UP" ||
           id == "ACT_MULTIPLE_FARM" || id == "ACT_FERTILIZE_PLOT" ||
           id == "ACT_MULTIPLE_CONSTRUCTION" || id == "ACT_MULTIPLE_DIS" ||
           id == "ACT_MULTIPLE_BUTCHER" ||
           id == "ACT_VEHICLE_REPAIR" || id == "ACT_VEHICLE_DECONSTRUCTION" ||
           id == "ACT_MULTIPLE_MINE" || id == "ACT_MULTIPLE_CHOP_TREES" ||
           id == "ACT_MULTIPLE_CHOP_PLANKS" ||
           id == "ACT_MULTIPLE_FISH" || id == "ACT_MULTIPLE_MOP" || id == "ACT_MOP" ||
           id == "ACT_PLAY_WITH_PET" || id == "ACT_MILK" || id == "ACT_SHEARING" ||
           id == "ACT_DISABLE" || id == "ACT_ROBOT_CONTROL" ||
           id == "ACT_PULP" || id == "ACT_BLEED" || id == "ACT_BUTCHER" ||
           id == "ACT_BUTCHER_FULL" || id == "ACT_FIELD_DRESS" || id == "ACT_SKIN" ||
           id == "ACT_QUARTER" || id == "ACT_DISMEMBER" || id == "ACT_DISSECT" ||
           id == "ACT_OPEN_GATE" || id == "ACT_WAIT" || id == "ACT_WAIT_STAMINA" ||
           id == "ACT_WAIT_WEATHER" || id == "ACT_WORKOUT_LIGHT" ||
           id == "ACT_WORKOUT_MODERATE" || id == "ACT_WORKOUT_ACTIVE" || id == "ACT_WORKOUT_HARD";
}

namespace
{
constexpr int radius_x = MAX_VIEW_DISTANCE;
constexpr int radius_y = MAX_VIEW_DISTANCE;
constexpr size_t max_tiles = ( 2 * radius_x + 1 ) * ( 2 * radius_y + 1 );

bool visible( const avatar &viewer, const tripoint_bub_ms &p, const map &here = get_map() )
{
    const auto from = viewer.pos_bub( here );
    if( p.z() != from.z() || !here.inbounds( p ) || !here.inbounds( from ) ||
        std::abs( p.x() - from.x() ) > radius_x || std::abs( p.y() - from.y() ) > radius_y ) {
        return false;
    }
    return realtime::sees_tile( viewer, here, p );
}

bool valid_coordinate( double v )
{
    return std::isfinite( v ) && std::abs( v ) < 1e9;
}
}

bool guest_sees_tile( const avatar &viewer, const tripoint_abs_ms &position )
{
    return !viewer.is_blind() && visible( viewer, get_map().get_bub( position ) );
}

bool guest_sees( const avatar &viewer, const avatar &other )
{
    return guest_sees_tile( viewer, other.pos_abs() );
}

bool peer_map::save_memory( const cata_path &dir, const std::string &id,
                            realtime::pending_game_save *pending )
{
    if( !memory_dirty ) {
        return true;
    }
    if( !fp3d_identity::valid_uuid( id ) ) {
        return false;
    }
    const auto path = dir / "multiplayer" / ( id + ".explored.json" );
    const auto serialize = [&]( std::ostream &stream ) {
        JsonOut out( stream );
        out.start_array();
        // Three-coordinate records are overmap knowledge only. They grant
        // no local terrain memory, line of sight, or permission to interact.
        for( const auto &pos : surveyed ) {
            out.start_array();
            out.write( pos.x() );
            out.write( pos.y() );
            out.write( pos.z() );
            out.end_array();
        }
        for( const auto &[position, art] : explored ) {
            const auto &[x, y, level] = position;
            out.start_array();
            out.write( x );
            out.write( y );
            out.write( level );
            out.write( art.first );
            out.write( art.second );
            out.end_array();
        }
        out.end_array();
    };
    if( pending ) {
        // The room only clears the dirty flag after the root archive is published.
        return pending->stage_multiplayer( path.get_unrelative_path(), serialize );
    }
    if( !write_to_file( path, serialize, nullptr ) ) {
        return false;
    }
    memory_dirty = false;
    return true;
}

bool peer_map::load_memory( const cata_path &dir, const std::string &id )
{
    if( !fp3d_identity::valid_uuid( id ) ) {
        return false;
    }
    const auto path = dir / "multiplayer" / ( id + ".explored.json" );
    decltype( explored ) restored;
    decltype( surveyed ) known;
    if( file_exist( path ) && !read_from_file_json( path, [&]( const JsonValue &value ) {
        for( const JsonArray row : value.get_array() ) {
            if( row.size() == 3 ) {
                known.emplace( row.get_int( 0 ), row.get_int( 1 ), row.get_int( 2 ) );
                continue;
            }
            restored[{ row.get_int( 0 ), row.get_int( 1 ), row.get_int( 2 ) }] =
                { row.get_string( 3 ), row.get_string( 4 ) };
        }
    } ) ) {
        return false;
    }
    explored.swap( restored );
    surveyed.swap( known );
    for( const auto &entry : explored ) {
        const auto &[x, y, z] = entry.first;
        surveyed.insert( project_to<coords::omt>( tripoint_abs_ms( x, y, z ) ) );
    }
    memory_dirty = false;
    return true;
}

bool peer_grid::lit() const
{
    return charge > 0 && std::any_of( parts.begin(), parts.end(), []( const auto &part ) {
        return part.second == ( enabled | available | lamp );
    } );
}

void peer_tile::capture_appliance( const vpart_position &mount, std::pair<int, int> power )
{
    const auto &appliance = mount.vehicle();
    grid.reset();
    if( !appliance.is_appliance() ) {
        return;
    }
    peer_grid &network = grid.emplace();
    network.id = appliance.realtime_entity_id;
    network.charge = power.first;
    network.capacity = power.second;
    // A merged appliance may have a cable at the same mount as the fixture.
    for( int index : appliance.parts_at_relative( mount.mount_pos(), true ) ) {
        const vehicle_part &part = appliance.part( index );
        if( !part.removed && !part.is_fake ) {
            const int flags = ( part.enabled ? peer_grid::enabled : 0 ) |
                              ( part.is_available() ? peer_grid::available : 0 ) |
                              ( part.is_light() ? peer_grid::lamp : 0 );
            network.parts.emplace_back( part.info().id.str(), flags );
        }
    }
    if( network.parts.empty() ) {
        grid.reset();
    }
}

bool peer_tile::is_atm() const
{
    return !remembered && !chassis && vehicle.empty() &&
           ( second.empty() ?
             ter_str_id( first ).is_valid() && ter_str_id( first )->has_examine( iexamine::atm ) :
             furn_str_id( second ).is_valid() && furn_str_id( second )->has_examine( iexamine::atm ) );
}

bool peer_tile::shows_corpse() const
{
    if( remembered || cargo || chassis || !vehicle.empty() || item.empty() ) {
        return false;
    }
    const auto corpse = []( const std::string &sprite ) {
        return sprite == "corpse" || sprite.rfind( "corpse_", 0 ) == 0;
    };
    return corpse( item ) || std::any_of( pile.begin(), pile.end(), [&]( const auto &row ) {
        return corpse( row.first );
    } );
}

item *peer_tile::capture_items( map_stack &stack )
{
    item.clear();
    item_variant.clear();
    pile.clear();
    ground_actions = 0;
    washable = false;
    revivable = false;
    stack_ids.clear();
    visible_top = {};
    token = 0;
    if( stack.empty() ) {
        return nullptr;
    }
    // Match maptile::get_uppermost_item(), retaining a mutable reference for pickup.
    auto &top = *std::prev( stack.end() );
    visible_top = top.get_safe_reference();
    item = fp3d_snapshot::item_sprite_id( top );
    if( top.has_itype_variant( false ) && top.itype_variant().id.size() <= 256 ) {
        item_variant = top.itype_variant().id;
    }
    washable = top.is_filthy() && !top.has_flag( flag_NO_CLEAN );
    revivable = top.can_revive();
    if( stack.size() > 1 || top.count() != 1 ) {
        pile.reserve( stack.size() );
        for( const auto &entry : stack ) {
            washable |= entry.is_filthy() && !entry.has_flag( flag_NO_CLEAN );
            revivable = revivable || entry.can_revive();
            pile.emplace_back( fp3d_snapshot::item_sprite_id( entry ), entry.count() );
        }
    }
    return &top;
}

// The wire value is the default interaction. A visible domestic window
// also supports closing its curtains, without changing the wire format.
static bool offers_curtain_close( const peer_tile &cell )
{
    const ter_str_id terrain( cell.first );
    return cell.door == 1 && !cell.remembered && cell.second.empty() &&
           cell.vehicle.empty() && terrain.is_valid() &&
           fp3d_window_actions::changes_curtains( terrain.obj(), false );
}

void peer_tile::capture_vehicle_door( const vpart_position &vp, bool outside )
{
    auto &car = vp.vehicle();
    if( !car.realtime_entity_id || car.is_appliance() ) {
        return;
    }
    const int opening = car.next_part_to_open( vp.part_index(), outside );
    const int index = opening >= 0 ? opening : car.next_part_to_close( vp.part_index(), outside );
    if( index >= 0 && realtime::ensure_part_identity( car, index ) ) {
        chassis = car.realtime_entity_id;
        door_part = car.part( index ).realtime_part_id;
        door = opening >= 0 ? 3 : 4;
    }
}

void peer_tile::capture_parked_access( map &here, const avatar &viewer, const vpart_position &vp )
{
    auto &car = vp.vehicle();
    if( viewer.in_vehicle || viewer.is_mounted() || viewer.is_hauling() ||
        viewer.get_grab_type() != object_type::NONE || !car.realtime_entity_id ||
        car.is_appliance() || car.part( vp.part_index() ).is_fake ||
        !realtime::vehicle_stationary_for_work( car ) ) {
        return;
    }
    capture_vehicle_door( vp, true );
    if( const auto hold = vp.cargo(); hold && !hold->part().is_cleaner_on() &&
        !hold->items().empty() && here.accessible_items( vp.pos_bub( here ) ) &&
        realtime::ensure_part_identity( car, hold->part_index() ) ) {
        cargo = true;
        chassis = car.realtime_entity_id;
        cargo_part = hold->part().realtime_part_id;
    }
    const auto mount = vp.part_with_feature( VPFLAG_BOARDABLE, true );
    if( mount && mount->has_feature( "SEAT" ) &&
        realtime::can_board_mount( here, car, mount->part_index(), viewer.posz() ) &&
        realtime::ensure_part_identity( car, mount->part_index() ) ) {
        chassis = car.realtime_entity_id;
        seat = mount->part().realtime_part_id;
    }
}

bool peer_tile::operate_vehicle_door( avatar &viewer, map &here, const vpart_position &vp ) const
{
    auto &car = vp.vehicle();
    const bool outside = !viewer.in_vehicle;
    if( !door_part || !chassis || car.realtime_entity_id != chassis ||
        ( !outside && realtime::passenger_vehicle( here, viewer ) != &car ) ) {
        return false;
    }
    const int index = door == 3 ? car.next_part_to_open( vp.part_index(), outside ) :
                      car.next_part_to_close( vp.part_index(), outside );
    if( index < 0 || car.part( index ).realtime_part_id != door_part ||
        ( door == 4 && !car.can_close( index, viewer ) ) ||
        !car.handle_potential_theft( viewer, true, false ) ) {
        return false;
    }
    if( door == 4 ) {
        car.close( here, index );
    } else if( outside ) {
        car.open_all_at( here, index );
    } else {
        car.open( here, index );
    }
    return ( car.part( index ).open != 0 ) == ( door == 3 );
}

static constexpr size_t max_writing_bytes = 8192;

void peer_tile::capture_surface( map &here, const tripoint_bub_ms &tile, const avatar &viewer )
{
    furniture_turns = second.empty() ? 0 : here.furniture_turns( tile );
    stair_directions = ( here.has_flag( ter_furn_flag::TFLAG_GOES_UP, tile ) ? 1 : 0 ) |
                       ( here.has_flag( ter_furn_flag::TFLAG_GOES_DOWN, tile ) ? 2 : 0 );
    climb_back = tile == viewer.pos_bub( here ) && !viewer.is_blind() && !viewer.in_vehicle &&
                 !viewer.is_mounted() && realtime::broken_stair_landing( here, tile );
    unfinished = here.partial_con_at( tile ) != nullptr;
    writing.clear();
    graffiti.clear();
    floor_mark = false;
    const bool marked = here.has_graffiti_at( tile );
    const bool sign = here.furn( tile )->has_flag( ter_furn_flag::TFLAG_SIGN );
    if( ( !marked && !sign ) || viewer.is_blind() ) {
        return;
    }
    static const trait_id illiterate( "ILLITERATE" );
    const bool can_read = !viewer.has_trait( illiterate );
    if( sign ) {
        const auto message = here.get_signage( tile );
        if( !message.empty() || here.furn( tile )->has_flag( ter_furn_flag::TFLAG_SIGN_ALWAYS ) ) {
            if( !can_read ) {
                writing = _( "There is a sign here, but you are unable to read it." );
            } else {
                writing = message.empty() ? _( "Nothing legible on the sign." ) :
                          string_format( _( "The sign says: %s" ), message );
            }
        }
    }
    if( marked ) {
        // The tileset key itself normally contains the beginning of the message.
        graffiti = can_read ? graffiti_tile_id( here.graffiti_at( tile ) ) : "graffiti_";
        floor_mark = here.passable( tile );
        if( !writing.empty() ) {
            writing += "\n";
        }
        writing += can_read ? string_format( _( "Written here: %s" ), here.graffiti_at( tile ) ) :
                   _( "Something is written here, but you are unable to read it." );
    }
    if( writing.size() > max_writing_bytes ) {
        size_t end = max_writing_bytes - 3;
        while( end && ( static_cast<unsigned char>( writing[end] ) & 0xc0 ) == 0x80 ) {
            --end;
        }
        writing.resize( end );
        writing += "...";
    }
}

void peer_tile::capture_fields( const field &effects )
{
    field_id.clear();
    intensity = 0;
    other_fields.clear();
    const auto primary = effects.displayed_field_type();
    for( const auto &[type, entry] : effects ) {
        if( !entry.is_field_alive() || !type->display_field ) {
            continue;
        }
        if( type == primary ) {
            field_id = type.id().str();
            intensity = entry.get_field_intensity();
        } else {
            other_fields.emplace_back( type.id().str(), entry.get_field_intensity() );
        }
    }
}

// Charge is live telemetry. Publish it, but keep the existing interaction
// revision while the same equipment remains powered and unchanged.
static void retain_power_revision( peer_tile &tile, const peer_tile &before )
{
    if( !tile.grid || !before.grid || !before.changed_at || !tile.grid->charge ||
        !before.grid->charge || tile.grid->charge == before.grid->charge ) {
        return;
    }
    const int charge = std::exchange( tile.grid->charge, before.grid->charge );
    if( tile == before ) {
        tile.changed_at = before.changed_at;
    }
    tile.grid->charge = charge;
}

void peer_map::write_cells( JsonOut &out, visible_map &next, bool full ) const
{
    out.member( "cells" );
    out.start_array();
    std::vector<const visible_map::value_type *> surfaces;
    std::vector<const visible_map::value_type *> stacks, seats;
    std::vector<const visible_map::value_type *> cell_art;
    std::vector<std::pair<int, int>> benches, revivals, washable;
    std::vector<std::tuple<int, int, std::uint64_t>> carts;
    std::vector<std::array<int, 3>> ground_actions;
    std::vector<std::array<int, 3>> stairs;
    std::vector<std::array<int, 3>> furniture_turns;
    std::optional<std::array<int, 2>> climb_back;
    // Both maps have the same column-major order. Merge their keys instead
    // of doing two tree searches per cell on every published frame. Removed
    // tiles must still be written after the replacements.
    auto old = cells.begin();
    for( auto &entry : next ) {
        auto &[pos, layers] = entry;
        while( old != cells.end() && old->first < pos ) {
            ++old;
        }
        const auto previous = old != cells.end() && old->first == pos ? old : cells.end();
        if( !full && previous != cells.end() && previous->second == layers &&
            previous->second.visible_top.get() == layers.visible_top.get() ) {
            layers.changed_at = previous->second.changed_at;
            continue;
        }
        layers.changed_at = version + 1;
        if( !full && previous != cells.end() && layers.grid ) {
            retain_power_revision( layers, previous->second );
        }
        if( !layers.remembered && ( ( !layers.item_variant.empty() && !layers.item.empty() ) ||
                                    layers.vehicle_state != peer_tile::part_state::normal ) ) {
            cell_art.push_back( &entry );
        }
        if( layers.washable && !layers.remembered && !layers.item.empty() ) {
            washable.push_back( pos );
        }
        if( layers.revivable && !layers.remembered && !layers.item.empty() ) {
            revivals.push_back( pos );
        }
        if( layers.climb_back && !layers.remembered ) {
            climb_back = { pos.first, pos.second };
        }
        if( layers.stair_directions && !layers.remembered ) {
            stairs.push_back( { pos.first, pos.second, layers.stair_directions } );
        }
        if( layers.furniture_turns && !layers.remembered && !layers.second.empty() ) {
            furniture_turns.push_back( { pos.first, pos.second, static_cast<int>( layers.furniture_turns ) } );
        }
        if( layers.cart && !layers.remembered ) {
            carts.emplace_back( pos.first, pos.second, layers.cart );
        }
        if( layers.vehicle_bench ) {
            benches.push_back( pos );
        }
        if( layers.seat ) {
            seats.push_back( &entry );
        }
        if( layers.ground_actions && layers.stack_ids.size() == 1 && !layers.remembered ) {
            ground_actions.push_back( { pos.first, pos.second, layers.ground_actions } );
        }
        if( !layers.stack_ids.empty() ) {
            stacks.push_back( &entry );
        }
        if( layers.unfinished || !layers.graffiti.empty() || !layers.inspection_text.empty() ||
            !layers.writing.empty() ) {
            surfaces.push_back( &entry );
        }
        out.start_array();
        out.write( pos.first );
        out.write( pos.second );
        out.write( layers.first );
        out.write( layers.second );
        out.write( layers.item );
        out.write( layers.token );
        out.write( layers.door );
        if( layers.sprite_vehicle ) {
            out.start_array();
            out.write( layers.vehicle );
            out.write( layers.sprite_vehicle );
            out.end_array();
        } else {
            out.write( layers.vehicle );
        }
        out.write( layers.rotation );
        out.write( layers.remembered );
        const bool extra = layers.grid || !layers.other_fields.empty() || !layers.pile.empty();
        if( extra || layers.controls || layers.cargo || !layers.trap_id.empty() || !layers.field_id.empty() ) {
            out.write( layers.trap_id );
            out.write( layers.field_id );
            out.write( layers.intensity );
            if( extra || layers.cargo || layers.controls ) {
                out.write( layers.cargo );
                if( extra || layers.controls ) {
                    out.write( layers.controls );
                }
                if( extra ) {
                    out.write( layers.other_fields );
                    if( layers.grid || !layers.pile.empty() ) {
                        out.write( layers.pile );
                    }
                    if( layers.grid ) {
                        out.start_array();
                        out.write( layers.grid->id );
                        out.write( layers.grid->charge );
                        out.write( layers.grid->capacity );
                        out.write( layers.grid->parts );
                        out.end_array();
                    }
                }
            }
        }
        out.end_array();
    }
    if( !full ) {
        auto current = next.begin();
        for( const auto &entry : cells ) {
            while( current != next.end() && current->first < entry.first ) {
                ++current;
            }
            if( current == next.end() || entry.first != current->first ) {
                out.start_array();
                out.write( entry.first.first );
                out.write( entry.first.second );
                out.end_array();
            }
        }
    }
    out.end_array();
    if( !ground_actions.empty() ) {
        out.member( "ground_actions", ground_actions );
    }
    if( !cell_art.empty() ) {
        out.member( "cell_art" );
        out.start_array();
        for( const auto *entry : cell_art ) {
            out.start_array();
            out.write( entry->first.first );
            out.write( entry->first.second );
            out.write( entry->second.item_variant );
            out.write( static_cast<int>( entry->second.vehicle_state ) );
            out.end_array();
        }
        out.end_array();
    }
    if( !washable.empty() ) {
        out.member( "washable", washable );
    }
    if( !revivals.empty() ) {
        out.member( "revivals", revivals );
    }
    if( climb_back ) {
        out.member( "climb_back", *climb_back );
    }
    if( !stairs.empty() ) {
        out.member( "stairs", stairs );
    }
    if( !furniture_turns.empty() ) {
        out.member( "furniture_turns", furniture_turns );
    }
    if( !carts.empty() ) {
        out.member( "carts" );
        out.start_array();
        for( const auto &[x, y, id] : carts ) {
            out.start_array();
            out.write( x );
            out.write( y );
            out.write( id );
            out.end_array();
        }
        out.end_array();
    }
    if( !benches.empty() ) {
        out.member( "benches", benches );
    }
    if( !seats.empty() ) {
        out.member( "seats" );
        out.start_array();
        for( const auto *entry : seats ) {
            out.start_array();
            out.write( entry->first.first );
            out.write( entry->first.second );
            out.write( entry->second.chassis );
            out.write( entry->second.seat );
            out.write( entry->second.exit_seat );
            out.end_array();
        }
        out.end_array();
    }
    if( !stacks.empty() ) {
        out.member( "stack_ids" );
        out.start_array();
        for( const auto *entry : stacks ) {
            out.start_array();
            out.write( entry->first.first );
            out.write( entry->first.second );
            out.write( entry->second.stack_ids );
            out.end_array();
        }
        out.end_array();
    }
    // Sparse decorations accompany replacement rows. A plain row clears any old marks.
    if( !surfaces.empty() ) {
        out.member( "surfaces" );
        out.start_array();
        for( const auto *entry : surfaces ) {
            out.start_array();
            out.write( entry->first.first );
            out.write( entry->first.second );
            out.write( entry->second.graffiti );
            out.write( entry->second.floor_mark );
            out.write( entry->second.unfinished );
            if( !entry->second.inspection_text.empty() || !entry->second.writing.empty() ) {
                out.write( entry->second.inspection_text );
            }
            if( !entry->second.writing.empty() ) {
                out.write( entry->second.writing );
            }
            out.end_array();
        }
        out.end_array();
    }
}

static bool is_panel_tool( const itype_id &type )
{
    static const quality_id panel( "HACK" );
    return type->qualities.count( panel ) || type->charged_qualities.count( panel );
}

static bool field_item( const itype_id &type )
{
    return type.is_valid() && ( type->seed || is_panel_tool( type ) || type->get_use( "MAKEMOUND" ) ||
                                type->get_use( "FISH_ROD" ) || type->get_use( "PICKAXE" ) ||
                                type->get_use( "JACKHAMMER" ) || type->get_use( "CHOP_LOGS" ) ||
                                type->get_use( "BOLTCUTTERS" ) || type->get_use( "HACKSAW" ) ||
                                type->get_use( "OXYTORCH" ) || type->get_use( "firestarter" ) ||
                                type->get_use( "CHOP_TREE" ) || type->get_use( "LUMBER" ) ||
                                type->get_use( "PICK_LOCK" ) ||
                                type->get_use( "CROWBAR" ) || type->get_use( "CROWBAR_WEAK" ) );
}

static bool field_item_available( const item &it, const avatar &viewer )
{
    return !it.is_broken() && it.is_owned_by( viewer, true ) &&
           ( !it.count_by_charges() || it.charges > 0 ) && field_item( it.typeId() );
}

static bool usable_tinder( const item_location &loc, const avatar &viewer )
{
    return loc && loc->has_flag( flag_TINDER ) && !loc->active && loc->empty() &&
           loc->count() > 0 && loc.held_by( viewer ) && realtime_transfer_reachable( loc, viewer );
}

static std::vector<std::pair<std::uint64_t, std::string>> tinder_choices(
    avatar &viewer, const std::vector<std::string> &tools )
{
    std::vector<std::pair<std::uint64_t, std::string>> result;
    if( std::none_of( tools.begin(), tools.end(), []( const std::string &id ) {
        return itype_id( id )->has_flag( flag_REQUIRES_TINDER );
    } ) ) {
        return result;
    }
    std::set<itype_id> seen;
    for( item_location loc : viewer.all_items_loc() ) {
        if( usable_tinder( loc, viewer ) && loc->typeId().str().size() <= 128 &&
            seen.insert( loc->typeId() ).second && admission_server::identify_item( *loc ) &&
            loc->realtime_item_id ) {
            result.emplace_back( loc->realtime_item_id, loc->typeId().str() );
            if( result.size() == 32 ) {
                break;
            }
        }
    }
    return result;
}

static std::vector<std::string> field_items( const avatar &viewer )
{
    std::set<std::string> result;
    for( const auto *it : viewer.items_with( [&]( const item &obj ) {
        return field_item_available( obj, viewer );
    } ) ) {
        result.insert( it->typeId().str() );
        if( result.size() >= 128 ) {
            break;
        }
    }
    return { result.begin(), result.end() };
}

enum class field_job { none, plant, till, fish, mine, drill, logs, saw, cut, torch, fire, tree, planks, pry, pick_lock, panel };

bool peer_tile::offers_vault() const
{
    return !remembered && vehicle.empty() && !chassis &&
           ( second.empty() ?
             ter_str_id( first ).is_valid() && ter_str_id( first )->has_examine( iexamine::chainfence ) :
             furn_str_id( second ).is_valid() && furn_str_id( second )->has_examine( iexamine::chainfence ) );
}

bool peer_tile::offers_stairs( int direction ) const
{
    if( remembered || !vehicle.empty() || chassis || ( direction != 1 && direction != -1 ) ) {
        return false;
    }
    if( climb_back ) {
        return direction == 1;
    }
    if( stair_directions ) {
        return ( stair_directions & ( direction > 0 ? 1 : 2 ) ) != 0;
    }
    // Older hosts only provide terrain IDs.
    const ter_str_id terrain( first );
    return terrain.is_valid() && terrain->has_flag( direction > 0 ? ter_furn_flag::TFLAG_GOES_UP :
            ter_furn_flag::TFLAG_GOES_DOWN );
}

static field_job field_operation( const peer_tile &cell, const itype_id &type )
{
    const ter_str_id ter( cell.first );
    const furn_str_id furn( cell.second );
    if( cell.remembered || !cell.vehicle.empty() || !ter.is_valid() || !field_item( type ) ||
        ( !cell.second.empty() && !furn.is_valid() ) ) {
        return field_job::none;
    }
    const auto has = [&]( ter_furn_flag flag ) {
        return ter->has_flag( flag ) || ( !cell.second.empty() && furn->has_flag( flag ) );
    };
    if( is_panel_tool( type ) && ( ter->has_examine( "cardreader" ) ||
        ter->has_examine( iexamine::gunsafe_el ) || ( !cell.second.empty() &&
        ( furn->has_examine( "cardreader" ) || furn->has_examine( iexamine::gunsafe_el ) ) ) ) ) {
        return field_job::panel;
    }
    if( type->get_use( "PICK_LOCK" ) && has( ter_furn_flag::TFLAG_PICKABLE ) &&
        ( cell.second.empty() ? !ter->lockpick_result.is_null() : !furn->lockpick_result.is_null() ) ) {
        return field_job::pick_lock;
    }
    if( type->seed && has( type->seed->required_terrain_flag ) &&
        ( cell.second.empty() ? ter->has_examine( iexamine::dirtmound ) :
          furn->has_examine( iexamine::dirtmound ) ) ) {
        return field_job::plant;
    }
    if( type->get_use( "MAKEMOUND" ) && has( ter_furn_flag::TFLAG_PLOWABLE ) &&
        !has( ter_furn_flag::TFLAG_PLANT ) ) {
        return field_job::till;
    }
    if( type->get_use( "FISH_ROD" ) && has( ter_furn_flag::TFLAG_FISHABLE ) ) {
        return field_job::fish;
    }
    if( type->get_use( "LUMBER" ) && !cell.stack_ids.empty() &&
        ( cell.item == "log" || std::any_of( cell.pile.begin(), cell.pile.end(), []( const auto &entry ) {
            return entry.first == "log";
        } ) ) ) {
        return field_job::planks;
    }
    if( type->get_use( "CHOP_TREE" ) && has( ter_furn_flag::TFLAG_TREE ) ) {
        return field_job::tree;
    }
    if( type->get_use( "CHOP_LOGS" ) && ( cell.first == "t_trunk" || cell.first == "t_stump" ) ) {
        return field_job::logs;
    }
    if( has( ter_furn_flag::TFLAG_MINEABLE ) ) {
        if( type->get_use( "JACKHAMMER" ) ) {
            return field_job::drill;
        }
        if( type->get_use( "PICKAXE" ) ) {
            return field_job::mine;
        }
    }
    if( type->get_use( "firestarter" ) && cell.field_id != "fd_fire" &&
        ( cell.second.empty() || realtime::heat_processor_at( furn.id() ) == realtime::heat_processor::none ) &&
        ( !cell.item.empty() || has( ter_furn_flag::TFLAG_FIRE_CONTAINER ) ||
          has( ter_furn_flag::TFLAG_FLAMMABLE ) || has( ter_furn_flag::TFLAG_FLAMMABLE_ASH ) ||
          has( ter_furn_flag::TFLAG_FLAMMABLE_HARD ) ) ) {
        return field_job::fire;
    }
    const auto cut = [&]( const auto &surface ) {
        if( ( type->get_use( "CROWBAR" ) || type->get_use( "CROWBAR_WEAK" ) ) &&
            surface.prying->valid() ) {
            return field_job::pry;
        }
        if( type->get_use( "HACKSAW" ) && surface.hacksaw->valid() ) {
            return field_job::saw;
        }
        if( type->get_use( "BOLTCUTTERS" ) && surface.boltcut->valid() ) {
            return field_job::cut;
        }
        if( type->get_use( "OXYTORCH" ) && surface.oxytorch->valid() ) {
            return field_job::torch;
        }
        return field_job::none;
    };
    return cell.second.empty() ? cut( ter.obj() ) : cut( furn.obj() );
}

static const char *field_verb( const peer_tile &cell, const itype_id &type )
{
    switch( field_operation( cell, type ) ) {
        case field_job::plant: return fp3d_ui::text( "Plant ", "播种 " );
        case field_job::till: return fp3d_ui::text( "Till soil with ", "翻土 " );
        case field_job::fish: return fp3d_ui::text( "Fish with ", "钓鱼 " );
        case field_job::logs: return fp3d_ui::text( "Chop logs with ", "劈木 " );
        case field_job::mine: return fp3d_ui::text( "Mine with ", "采掘 " );
        case field_job::drill: return fp3d_ui::text( "Drill with ", "钻掘 " );
        case field_job::saw: return fp3d_ui::text( "Saw with ", "锯切 " );
        case field_job::cut: return fp3d_ui::text( "Cut with ", "剪切 " );
        case field_job::torch: return fp3d_ui::text( "Torch cut with ", "气割 " );
        case field_job::fire: return fp3d_ui::text( "Light fire with ", "生火 " );
        case field_job::tree: return fp3d_ui::text( "Fell tree with ", "伐木 " );
        case field_job::planks: return fp3d_ui::text( "Cut planks with ", "锯木板 " );
        case field_job::pry: return fp3d_ui::text( "Pry with ", "撬开 " );
        case field_job::pick_lock: return fp3d_ui::text( "Pick lock with ", "开锁工具 " );
        case field_job::panel: return fp3d_ui::text( "Use panel with ", "操作面板 " );
        case field_job::none: break;
    }
    return nullptr;
}

static const std::array<point, 8> fall_directions = {
    point::north, point::north_east, point::east, point::south_east,
    point::south, point::south_west, point::west, point::north_west
};

static item *available_field_tool( avatar &viewer, const itype_id &type, field_job op )
{
    const auto held = viewer.items_with( [&]( const item &it ) {
        return it.typeId() == type && field_item_available( it, viewer ) &&
               ( op == field_job::plant || op == field_job::fish || it.ammo_sufficient( &viewer ) );
    } );
    return held.empty() ? nullptr : held.front();
}

static bool start_field_job( avatar &viewer, map &here, const tripoint_bub_ms &tile,
                             const peer_tile &cell, const itype_id &type, int direction,
                             const item *required, const std::optional<item_location> &tinder )
{
    const auto op = field_operation( cell, type );
    if( tinder && ( op != field_job::fire || !usable_tinder( *tinder, viewer ) ) ) {
        return false;
    }
    if( !get_creature_tracker().continuous_projection() || viewer.is_mounted() || viewer.in_vehicle ||
        viewer.is_underwater() || viewer.is_hauling() ||
        ( tile == viewer.pos_bub( here ) && op != field_job::planks ) ||
        ( op != field_job::tree && direction ) ||
        op == field_job::none || here.can_see_trap_at( tile, viewer ) ||
        ( tile != viewer.pos_bub( here ) && realtime::guest_at( here.get_abs( tile ) ) ) ) {
        return false;
    }
    item *selected_tool = available_field_tool( viewer, type, op );
    if( !selected_tool || ( required && selected_tool != required ) ) {
        return false;
    }
    item &tool = *selected_tool;
    if( op == field_job::fish ) {
        const int quality = tool.get_quality( quality_id( "FISHING_ROD" ) );
        return ( quality == 1 || quality == 2 ) &&
               realtime::fish_at( viewer, item_location( viewer, &tool ), tile );
    }
    if( tile != viewer.pos_bub( here ) && get_creature_tracker().creature_at( tile ) ) {
        return false;
    }
    if( op == field_job::plant ) {
        if( !here.i_at( tile ).empty() || !warm_enough_to_plant( tile ) ||
            !here.has_flag_ter_or_furn( type->seed->required_terrain_flag, tile ) ) {
            return false;
        }
        iexamine::plant_seed( viewer, tile, type );
    } else {
        const item_location loc( viewer, &tool );
        switch( op ) {
            case field_job::till:
                realtime::till_at( viewer, tool, tile );
                break;
            case field_job::mine:
                iuse::pickaxe( &viewer, &tool, tile );
                break;
            case field_job::drill:
                iuse::jackhammer( &viewer, &tool, tile );
                break;
            case field_job::panel:
                return !here.veh_at( tile ) && realtime::start_device_work( viewer, here, tile, loc, -1 );
            case field_job::pick_lock: {
                if( here.veh_at( tile ) || tool.get_quality( quality_id( "LOCKPICK" ) ) < 1 ) {
                    return false;
                }
                const auto spent = iuse::pick_lock( &viewer, &tool, tile );
                if( !spent || viewer.activity.id().str() != "ACT_LOCKPICK" ) {
                    return false;
                }
                if( *spent > 0 ) {
                    tool.activation_consume( *spent, viewer.pos_bub( here ), &viewer );
                }
                break;
            }
            case field_job::pry:
                iuse::crowbar( &viewer, &tool, tile );
                break;
            case field_job::tree: {
                if( direction < 1 || direction > static_cast<int>( fall_directions.size() ) ) {
                    return false;
                }
                const auto camp = overmap_buffer.find_camp( project_to<coords::omt>( here.get_abs( tile ) ).xy() );
                if( camp && !( *camp )->allowed_access_by( viewer ) ) {
                    return false;
                }
                const auto &dir = fall_directions[direction - 1];
                player_activity job( chop_tree_activity_actor( realtime::chop_moves( &viewer, &tool ), loc ) );
                realtime::remember_tool_site( job, viewer, here, tile, loc );
                job.values = { 0, dir.x, dir.y };
                viewer.assign_activity( job );
                break;
            }
            case field_job::planks: {
                if( !here.accessible_items( tile ) ) {
                    return false;
                }
                auto stack = here.i_at( tile );
                if( stack.size() != cell.stack_ids.size() || !here.sees_some_items( tile, viewer ) ) {
                    return false;
                }
                item *selected = nullptr;
                size_t index = 0;
                for( item &object : stack ) {
                    if( !object.realtime_item_id || object.realtime_item_id != cell.stack_ids[index++] ) {
                        return false;
                    }
                    if( !selected && object.typeId().str() == "log" && object.is_owned_by( viewer, true ) ) {
                        selected = &object;
                    }
                }
                if( !selected || !realtime::cut_planks_at( viewer, tool,
                        item_location( map_cursor( tile ), selected ), tile ) ) {
                    return false;
                }
                break;
            }
            case field_job::logs:
                realtime::chop_logs_at( viewer, tool, tile );
                break;
            case field_job::saw:
                viewer.assign_activity( hacksaw_activity_actor( tile, loc ) );
                break;
            case field_job::cut:
                viewer.assign_activity( boltcutting_activity_actor( tile, loc ) );
                break;
            case field_job::fire: {
                if( !here.is_flammable( tile ) ) {
                    return false;
                }
                const auto *use = type->get_use( "firestarter" );
                const auto *starter = dynamic_cast<const firestarter_actor *>( use->get_actor_ptr() );
                if( !starter ) {
                    return false;
                }
                const auto spent = starter->use_with_tinder( &viewer, tool, &here, tile,
                                   tinder.value_or( item_location() ) );
                if( !spent ) {
                    return false;
                }
                if( *spent > 0 ) {
                    tool.activation_consume( *spent, viewer.pos_bub( here ), &viewer );
                    return true;
                }
                break;
            }
            case field_job::torch:
                if( !viewer.has_quality( quality_id( "GLARE" ), 1 ) ) {
                    return false;
                }
                viewer.assign_activity( oxytorch_activity_actor( tile, loc ) );
                break;
            default:
                return false;
        }
    }
    if( viewer.activity && ( op == field_job::tree || op == field_job::logs ||
                            op == field_job::planks ) ) {
        tool.activation_consume( 1, viewer.pos_bub( here ), &viewer );
    }
    return viewer.activity && viewer.activity.placement == here.get_abs( tile );
}

// A late-game spellbook can exceed 128 entries in either category. Use the
// same bound for the room snapshot writer and reader, including modded books.
static constexpr size_t max_spell_offers = 1024;

std::map<std::string, int> peer_map::aimed_options( const avatar &viewer )
{
    const scoped_rng_restore preserve;
    std::map<std::string, int> result;
    for( const auto &id : viewer.magic->spells() ) {
        if( !id.is_valid() || id.str().size() > 256 ) {
            continue;
        }
        const spell &sp = viewer.magic->get_spell( id );
        if( !realtime::peer_aimed_spell( sp ) ) {
            continue;
        }
        const int range = sp.range( viewer );
        if( range > 0 ) {
            result.emplace( id.str(), range );
            if( result.size() == max_spell_offers ) {
                break;
            }
        }
    }
    return result;
}

std::uint64_t peer_map::atm_arrival_for( const avatar &viewer, const map &here ) const
{
    if( !visiting_atm || !visiting_atm->arrived || visiting_atm->arrived != last_action ||
        viewer.activity || viewer.in_vehicle || viewer.is_underwater() || viewer.is_hauling() ||
        viewer.get_grab_type() != object_type::NONE ||
        !realtime::atm_in_reach( viewer, here, visiting_atm->site ) ) {
        return 0;
    }
    const auto tile = here.get_bub( visiting_atm->site );
    return !here.veh_at( tile ) && visible( viewer, tile ) &&
           realtime::can_reach_door( viewer, here, visiting_atm->site ) &&
           realtime::storage_revision( here, tile ) == visiting_atm->fixture ? last_action : 0;
}

namespace
{
constexpr int peer_storey_depth = 2;
constexpr int peer_storey_radius = 12;
constexpr size_t peer_storey_limit = 2048;

// A short-lived, read-only sight lens, not a new simulation region.
// It borrows only resident submaps for the duration of this main-thread read.
class peer_sight_lens : public map
{
    public:
        peer_sight_lens() : map( 5, true ) {
            main_cleanup_override( false );
        }

        bool prepare( const tripoint_abs_ms &eye, const map &region ) {
            const auto origin = project_to<coords::sm>( eye ) - point( 2, 2 );
            set_abs_sub( origin );
            for( int z = -OVERMAP_DEPTH; z <= OVERMAP_HEIGHT; ++z ) {
                for( int y = 0; y < getmapsize(); ++y ) {
                    for( int x = 0; x < getmapsize(); ++x ) {
                        const tripoint_rel_sm grid( x, y, z );
                        const submap *sm = MAPBUFFER.find_loaded( origin.xy() + grid );
                        if( !sm ) {
                            return false; // never load, generate or assume missing floors
                        }
                        // map's grid stores mutable pointers; the methods used below
                        // only read the pointed-to submap and update this lens's caches.
                        setsubmap( get_nonant( grid ), const_cast<submap *>( sm ) );
                    }
                }
                invalidate_map_cache( z ); // allocate lens-only caches before populating
                build_outside_cache( z );
                build_transparency_cache( z );
            }
            // Floor construction can read the floor beneath, so attach every
            // borrowed level before constructing that cache.
            for( int z = -OVERMAP_DEPTH; z <= OVERMAP_HEIGHT; ++z ) {
                build_floor_cache( z );
                // A long vehicle can overhang the edge of the lens. Use the
                // existing gameplay window to find its origin, without loading.
                for( int y = 0; y < region.getmapsize(); ++y ) {
                    for( int x = 0; x < region.getmapsize(); ++x ) {
                        const tripoint_abs_sm p( region.get_abs_sub().xy() +
                                                tripoint_rel_sm( x, y, z ) );
                        if( const submap *sm = MAPBUFFER.find_loaded( p ) ) {
                            update_vehicle_list( sm, z );
                        }
                    }
                }
            }
            rebuild_vehicle_level_caches();
            for( int z = -OVERMAP_DEPTH; z <= OVERMAP_HEIGHT; ++z ) {
                do_vehicle_caching( z );
            }
            // Native sunlight uses verified roofs and transparency. Deliberately
            // omit dynamic light generation, which can modify character effects.
            // At night a detached guest therefore gets conservative visibility.
            build_sunlight_cache( eye.z() );
            return true;
        }
};

void write_storeys( JsonOut &out, const peer_storeys &storeys )
{
    std::vector<std::array<int, 4>> turns;
    // A replacement set ensures closed sight lines cannot leave stale live floors.
    out.member( "storeys" );
    out.start_array();
    for( const auto &[pos, tile] : storeys ) {
        out.start_array();
        out.write( pos.x() );
        out.write( pos.y() );
        out.write( pos.z() );
        out.write( tile.terrain );
        out.write( tile.furniture );
        out.write( tile.remembered );
        out.write( tile.covered );
        out.end_array();
        if( tile.furniture_turns && !tile.remembered && !tile.furniture.empty() ) {
            turns.push_back( { pos.x(), pos.y(), pos.z(), static_cast<int>( tile.furniture_turns ) } );
        }
    }
    out.end_array();
    if( !turns.empty() ) {
        out.member( "storey_turns", turns );
    }
}

bool read_storeys( const JsonArray &rows, int level, peer_storeys &storeys )
{
    if( rows.size() > peer_storey_limit ) {
        return false;
    }
    storeys.clear();
    for( const JsonArray row : rows ) {
        if( row.size() != 7 ) {
            return false;
        }
        const tripoint_abs_ms p( row.get_int( 0 ), row.get_int( 1 ), row.get_int( 2 ) );
        const auto terrain = row.get_string( 3 );
        const auto furniture = row.get_string( 4 );
        if( !valid_coordinate( p.x() ) || !valid_coordinate( p.y() ) ||
            p.z() < -OVERMAP_DEPTH || p.z() > OVERMAP_HEIGHT || p.z() == level ||
            std::abs( p.z() - level ) > peer_storey_depth || terrain.empty() || terrain.size() > 256 ||
            furniture.size() > 256 || !ter_str_id( terrain ).is_valid() ||
            ( !furniture.empty() && !furn_str_id( furniture ).is_valid() ) ) {
            return false;
        }
        if( !storeys.emplace( p, peer_storey_tile{ terrain, furniture, row[5].get_bool(),
                                                  row[6].get_bool() } ).second ) {
            return false;
        }
    }
    return true;
}
} // namespace

peer_storeys peer_map::capture_storeys( const avatar &viewer, const map &here ) const
{
    peer_storeys result;
    if( viewer.is_blind() || viewer.is_dead_state() ) {
        return result;
    }
    const auto eye = viewer.pos_abs();
    // The guest's simulation map may be one storey. The multilevel main map
    // can independently perform sight tests from the guest's own absolute eye.
    const map &loaded = here.supports_zlevels() ? here : reality_bubble();
    // Use the existing multilevel map only if it covers the entire requested patch.
    const point_rel_ms margin( peer_storey_radius, peer_storey_radius );
    const bool native = loaded.supports_zlevels() && loaded.inbounds( eye - margin ) &&
                        loaded.inbounds( eye + margin );
    std::unique_ptr<peer_sight_lens> lens;
    if( !native && realtime::is_guest_region( here ) ) {
        lens = std::make_unique<peer_sight_lens>();
        if( !lens->prepare( eye, here ) ) {
            lens.reset();
        }
    }
    const map *sight = native ? &loaded : lens.get();
    const auto cabin = sight ? realtime::aircraft_sight::project( *sight, viewer ) : nullptr;
    for( int distance = 0; distance <= peer_storey_radius; ++distance ) {
        for( int offset = 1; offset <= peer_storey_depth; ++offset ) {
            for( const int dz : { -offset, offset } ) {
                const int level = eye.z() + dz;
                if( level < -OVERMAP_DEPTH || level > OVERMAP_HEIGHT ) {
                    continue;
                }
                for( int dy = -distance; dy <= distance; ++dy ) {
                    for( int dx = -distance; dx <= distance; ++dx ) {
                        if( std::max( std::abs( dx ), std::abs( dy ) ) != distance ) {
                            continue;
                        }
                        const auto pos = eye + tripoint_rel_ms( dx, dy, dz );
                        // Do not call avatar's tile overload: for a guest it is
                        // intentionally same-floor, while for the host it uses
                        // the host's cached eye. Native Creature sight starts
                        // with this guest's eye and checks actual 3D occlusion.
                        const auto target = sight ? sight->get_bub( pos ) : tripoint_bub_ms::zero;
                        if( sight && sight->inbounds( target ) && !viewer.outside_realtime_view( pos ) &&
                            viewer.Creature::sees( *sight, target ) ) {
                            const auto terrain = sight->ter( target ).id().str();
                            const auto furniture = sight->has_furn( target ) ?
                                                   sight->furn( target ).id().str() : "";
                            const bool roof = level < OVERMAP_HEIGHT &&
                                              sight->get_cache_ref( level + 1 ).floor_cache[target.x()][target.y()];
                            result.emplace( pos, peer_storey_tile{ terrain, furniture, false, roof,
                                            furniture.empty() ? 0u : sight->furniture_turns( target ) } );
                        } else if( const auto known = explored.find( { pos.x(), pos.y(), level } );
                                   known != explored.end() ) {
                            // Only this survivor's own previously explored terrain.
                            result.emplace( pos, peer_storey_tile{ known->second.first, known->second.second,
                                                                  true, true } );
                        }
                        if( result.size() >= peer_storey_limit ) {
                            return result;
                        }
                    }
                }
            }
        }
    }
    return result;
}

bool peer_map::validate_peek( const avatar &viewer, const map &here )
{
    if( !peek_window ) {
        return false;
    }
    if( viewer.pos_abs() != peek_body || viewer.is_dead_state() || viewer.is_blind() ||
        viewer.in_sleep_state() || viewer.activity || viewer.in_vehicle || viewer.is_mounted() ||
        square_dist( peek_body, *peek_window ) != 1 ||
        !fp3d_interaction::can_peek_window( viewer, here, here.get_bub( *peek_window ) ) ) {
        peek_window.reset();
        peek_sequence = 0;
        return false;
    }
    return true;
}

bool peer_map::publish( avatar &viewer, const std::string &connection, std::uint64_t tick,
                        inventory_session *panel )
{
    const auto viewer_pos = viewer.pos_abs();
    const scoped_crash_stage stage( "host publishing guest map (ms)", viewer_pos.x(), viewer_pos.y(),
                                    viewer_pos.z() );
    auto &here = get_map();
    const auto center = viewer.pos_bub( here );
    if( !here.inbounds( center ) ) {
        return false;
    }
    std::optional<fp3d_curtain::sight> eye;
    if( validate_peek( viewer, here ) ) {
        eye.emplace( viewer, *peek_window );
    }
    const auto cabin = realtime::aircraft_sight::project( here, viewer );
    const bool full = force_full || !version || z != center.z();
    visible_map next;
    const bool goggles = viewer.get_vision_modes()[NV_GOGGLES];
    std::optional<realtime::atm_funds> funds;
    const auto *ceiling = center.z() == OVERMAP_HEIGHT ? nullptr :
                          &here.get_cache_ref( center.z() + 1 ).floor_cache;
    std::vector<std::array<int, 4>> illumination;
    std::vector<std::array<int, 3>> pixel_changes;
    const auto &light_cache = here.get_cache_ref( center.z() );
    std::set<tripoint_abs_omt> newly_visible;
    decltype( objects ) visible_items;
    vehicle *riding = realtime::passenger_vehicle( here, viewer );
    const int occupied = riding ? realtime::passenger_seat( *riding, viewer ) : -1;
    std::set<const vehicle *> chassis;
    std::map<const vehicle *, std::pair<int, int>> power;
    // A publication observes one viewer under one lighting state. Resolve
    // the range once per run of identical light levels. A completely clear
    // rectangle is sufficient for the native same-level, zero-slope ray.
    // Keep special eyes, vehicle cabins and obstructed rays on their usual path.
    const bool ordinary = !eye && !cabin &&
                          fp3d_curtain::eye( viewer, viewer_pos ) == viewer_pos &&
                          !realtime::aircraft_sight::at( here, center );
    const planar_visibility::clear_rectangles clear( ordinary ? here.getmapsize() * SEEX : 0,
            here.getmapsize() * SEEY, center.x() + 0.5, center.y() + 0.5, [&]( int x, int y ) {
        return light_cache.transparency_cache[x][y] > LIGHT_TRANSPARENCY_SOLID;
    } );
    float last_light = 0;
    int range = 0;
    const auto observed_tile = [&]( const tripoint_bub_ms &tile ) {
        if( !ordinary ) {
            return visible( viewer, tile, here );
        }
        if( !here.inbounds( tile ) ) {
            return false;
        }
        if( tile == center ) {
            return true;
        }
        const float level = here.ambient_light_at( tile );
        if( !range || level != last_light ) {
            last_light = level;
            range = std::max( 1, viewer.sight_range( level ) );
        }
        return !viewer.outside_realtime_view( here.get_abs( tile ) ) &&
               realtime::in_sight_radius( center, viewer.realtime_tile_position(), tile, range ) &&
               ( clear.contains( tile.x(), tile.y() ) || here.sees( center, tile, -1 ) );
    };
    // Preserve row order for interaction identities and light deltas. Each
    // column advances monotonically through the old and new ordered maps.
    std::array<visible_map::const_iterator, 2 * radius_x + 1> prior;
    std::array<visible_map::iterator, 2 * radius_x + 1> hints;
    hints.fill( next.end() );
    for( int dx = -radius_x; dx <= radius_x; ++dx ) {
        prior[dx + radius_x] = cells.lower_bound( { viewer_pos.x() + dx, viewer_pos.y() - radius_y } );
    }
    const auto insert_cell = [&]( const visible_map::key_type &key, int dx ) -> peer_tile & {
        auto &hint = hints[dx + radius_x];
        hint = next.try_emplace( hint, key );
        return hint->second;
    };
    for( int dy = -radius_y; dy <= radius_y; ++dy ) {
        for( int dx = -radius_x; dx <= radius_x; ++dx ) {
            const auto tile = center + point( dx, dy );
            const auto pos = here.get_abs( tile );
            const auto key = std::make_pair( pos.x(), pos.y() );
            const auto address = std::make_tuple( pos.x(), pos.y(), pos.z() );
            if( observed_tile( tile ) ) {
                auto &cell = insert_cell( key, dx );
                if( !funds && std::abs( dx ) <= 1 && std::abs( dy ) <= 1 &&
                    realtime::atm_in_reach( viewer, here, pos ) ) {
                    funds = realtime::atm_inventory( viewer );
                }
                cell.light = here.light_at( tile );
                cell.covered = ceiling && ( *ceiling )[tile.x()][tile.y()];
                auto &cursor = prior[dx + radius_x];
                while( cursor != cells.end() && cursor->first < key ) {
                    ++cursor;
                }
                const auto previous = cursor != cells.end() && cursor->first == key ? cursor : cells.end();
                const bool fresh = full || previous == cells.end() || previous->second.remembered;
                cell.pixel_light = fp3d_pixel_effects::sample_light( here, light_cache, tile );
                if( fresh || cell.pixel_light != previous->second.pixel_light ) {
                    pixel_changes.push_back( { pos.x(), pos.y(), cell.pixel_light } );
                }
                if( fresh ? cell.light != lit_level::LIT || cell.covered :
                    cell.light != previous->second.light || cell.covered != previous->second.covered ) {
                    illumination.push_back( { pos.x(), pos.y(), static_cast<int>( cell.light ), cell.covered } );
                }
                if( panel && fresh && !viewer.is_blind() && !viewer.in_sleep_state() ) {
                    newly_visible.insert( project_to<coords::omt>( pos ) );
                }
                cell.first = here.ter( tile ).id().str();
                cell.second = here.has_furn( tile ) ? here.furn( tile ).id().str() : "";
                auto &memory = explored[address];
                if( memory.first != cell.first || memory.second != cell.second ) {
                    memory = { cell.first, cell.second };
                    surveyed.insert( project_to<coords::omt>( pos ) );
                    memory_dirty = true;
                }
                if( const auto vp = here.veh_at( tile ) ) {
                    if( std::abs( dx ) <= 1 && std::abs( dy ) <= 1 ) {
                        const auto seat = vp.part_with_feature( VPFLAG_BOARDABLE, true );
                        if( !viewer.in_vehicle && seat && vp->vehicle().realtime_entity_id &&
                            realtime::can_reach_passenger_seat( here, viewer, vp->vehicle(), seat->part_index() ) &&
                            realtime::ensure_part_identity( vp->vehicle(), seat->part_index() ) ) {
                            cell.chassis = vp->vehicle().realtime_entity_id;
                            cell.seat = seat->part().realtime_part_id;
                        }
                        // A basket can share the driver's map cell without sharing its controls.
                        const bool own_mount = riding == &vp->vehicle() && occupied >= 0 &&
                                               riding->abs_part_pos( occupied ) == pos;
                        const int station = own_mount ? occupied :
                                            cell.seat && seat ? static_cast<int>( seat->part_index() ) : -1;
                        if( station >= 0 && vp->vehicle().avail_part_with_feature( station, VPFLAG_CONTROLS ) >= 0 ) {
                            cell.controls = vp->vehicle().realtime_entity_id;
                        }
                        if( !viewer.in_vehicle || riding == &vp->vehicle() ) {
                            cell.capture_vehicle_door( *vp, !viewer.in_vehicle );
                        }
                        if( !viewer.in_vehicle && realtime::hand_cart( vp->vehicle() ) &&
                            vp->vehicle().is_owned_by( viewer, true ) ) {
                            cell.cart = vp->vehicle().realtime_entity_id;
                        }
                        cell.vehicle_bench = vp->avail_part_with_feature( "WORKBENCH" ) &&
                                             !realtime::workbench_key( viewer, here, tile ).empty();
                        const auto cargo = vp.cargo();
                        cell.cargo = cargo && !cargo->part().is_cleaner_on() &&
                                     !cargo->items().empty() && here.accessible_items( tile );
                    } else {
                        cell.capture_parked_access( here, viewer, *vp );
                    }
                    const auto &veh = vp->vehicle();
                    if( veh.is_appliance() ) {
                        auto [entry, first] = power.try_emplace( &veh );
                        if( first ) {
                            entry->second = veh.connected_battery_power_level( here );
                        }
                        cell.capture_appliance( *vp, entry->second );
                    } else if( veh.realtime_entity_id ) {
                        chassis.insert( &veh );
                    }
                    // Fake parts fill grid gaps during a turn. They are collision
                    // proxies, not extra sprites outside the projected chassis.
                    if( !veh.part( vp->part_index() ).is_fake ) {
                        const auto part = veh.get_display_of_tile( vp->mount_pos() );
                        if( !part.id.is_null() ) {
                            cell.vehicle = part.get_tileset_id();
                            if( part.is_open || part.is_broken ) {
                                cell.vehicle_state = part.is_open ? peer_tile::part_state::open :
                                                     peer_tile::part_state::broken;
                            }
                            cell.inspection_text = part.is_broken ?
                                                   string_format( _( "%s (broken)" ), part.id->name() ) : part.id->name();
                            if( !veh.is_appliance() && !cell.vehicle.empty() ) {
                                cell.sprite_vehicle = veh.realtime_entity_id;
                            }
                            cell.rotation = angle_to_dir4( 270_degrees - veh.face.dir() );
                        }
                    }
                }
                if( occupied >= 0 && std::abs( dx ) <= 1 && std::abs( dy ) <= 1 &&
                    riding->realtime_entity_id && realtime::passenger_exit_clear( here, viewer, *riding, tile ) &&
                    realtime::ensure_part_identity( *riding, occupied ) ) {
                    cell.chassis = riding->realtime_entity_id;
                    cell.seat = riding->part( occupied ).realtime_part_id;
                    cell.exit_seat = true;
                }
                if( !cell.door && !viewer.in_vehicle ) {
                    if( here.ter( tile )->open || here.furn( tile )->open ) {
                        cell.door = 1;
                    } else if( here.ter( tile )->close || here.furn( tile )->close ) {
                        cell.door = 2;
                    }
                }
                cell.capture_surface( here, tile, viewer );
                const auto &hazard = here.tr_at( tile );
                if( hazard.can_see( tile, viewer ) ) {
                    cell.trap_id = hazard.loadid.id().str();
                }
                const auto &effects = here.field_at( tile );
                const auto fld = effects.displayed_field_type();
                cell.capture_fields( effects );
                if( ( !fld || fld->display_items ) && here.sees_some_items( tile, center ) ) {
                    auto stack = here.i_at( tile );
                    if( auto *visible_item = cell.capture_items( stack ) ) {
                        auto &top = *visible_item;
                        const scoped_item_viewer names( viewer );
                        if( !cell.inspection_text.empty() ) {
                            cell.inspection_text += "\n";
                        }
                        cell.inspection_text += remove_color_tags( top.tname() );
                        if( stack.size() > 1 ) {
                            cell.inspection_text += " +" + std::to_string( stack.size() - 1 );
                        }
                        if( std::abs( dx ) <= 1 && std::abs( dy ) <= 1 && here.accessible_items( tile ) ) {
                            for( auto &object : stack ) {
                                if( !admission_server::identify_item( object ) || !object.realtime_item_id ) {
                                    cell.stack_ids.clear();
                                    break;
                                }
                                cell.stack_ids.push_back( object.realtime_item_id );
                            }
                            if( cell.stack_ids.size() == 1 &&
                                !top.made_of( phase_id::LIQUID ) ) {
                                cell.ground_actions = viewer.can_wield( top ).success() ? peer_tile::can_hold : 0;
                                if( top.is_armor() && viewer.can_wear( top ).success() ) {
                                    cell.ground_actions |= peer_tile::can_wear;
                                }
                                const auto uses = fp3d_inventory::use_options(
                                                      item_location( map_cursor( tile ), &top ), viewer, here, true );
                                if( std::any_of( uses.begin(), uses.end(), []( const auto &use ) { return use.enabled; } ) ) {
                                    cell.ground_actions |= peer_tile::can_use;
                                }
                            }
                            const auto old = cells.find( key );
                            if( old != cells.end() && old->second.stack_ids == cell.stack_ids ) {
                                const auto it = objects.find( old->second.token );
                                if( it != objects.end() && it->second.get() == &top ) {
                                    cell.token = it->first;
                                }
                            }
                            if( !cell.token ) {
                                cell.token = ++last_object;
                            }
                            visible_items.emplace( cell.token, top.get_safe_reference() );
                        }
                    }
                }
                if( cell.inspection_text.size() > 8192 ) {
                    cell.inspection_text = utf8_truncate( cell.inspection_text, 1024 );
                }
            } else if( const auto it = explored.find( address ); it != explored.end() ) {
                auto &cell = insert_cell( key, dx );
                cell.first = it->second.first;
                cell.second = it->second.second;
                cell.remembered = true;
            }
        }
    }
    const auto now = std::chrono::steady_clock::now();
    // The authoritative map polls at 200 ms. Cross-storey visuals have their
    // own bounded budget and never participate in movement or interaction.
    const bool refresh_storeys = full || cabin || now >= next_storeys ||
                                  ( !storeys.empty() && !cells.count( { viewer_pos.x(), viewer_pos.y() } ) ) ||
                                 ( !storeys.empty() && ( viewer.is_blind() || viewer.is_dead_state() ) );
    auto vertical = refresh_storeys ? capture_storeys( viewer, here ) : peer_storeys{};
    const bool send_storeys = full || ( refresh_storeys && vertical != storeys );
    const auto schedule_storeys = [&]() {
        if( refresh_storeys ) {
            next_storeys = now + std::chrono::milliseconds( 600 );
        }
    };
    for( const auto &pos : newly_visible ) {
        panel->discover_extra( viewer, pos );
    }
    const bool refresh_observation = full || now >= next_observation;
    auto observed = refresh_observation ? fp3d_map::observe( viewer, &surveyed ) : fp3d_map::sightings{};
    const bool send_observation = full || ( refresh_observation && observed != sightings );
    auto cars = capture_vehicles( chassis, next, center.z(), vehicles );
    // Only the owner needs the list. Refresh with map observations, not every frame.
    auto tools = full || now >= next_observation ? field_items( viewer ) : field_tools;
    auto tinder = full || now >= next_observation ? tinder_choices( viewer, tools ) : fire_tinder;
    auto aimed = full || now >= next_observation ? aimed_options( viewer ) : aimed_spells;
    auto spells = self_spells;
    if( full || now >= next_observation ) {
        const scoped_rng_restore preserve;
        spells.clear();
        for( const auto &id : viewer.magic->spells() ) {
            if( !id.is_valid() || id.str().size() > 256 ) {
                continue;
            }
            const spell &sp = viewer.magic->get_spell( id );
            if( realtime::peer_personal_spell( sp ) || realtime::peer_random_spell( sp ) ||
                realtime::peer_centered_spell( viewer, sp ) ) {
                spells.push_back( id.str() );
                if( spells.size() == max_spell_offers ) {
                    break;
                }
            }
        }
        std::sort( spells.begin(), spells.end() );
    }
    const auto &previous_cast = viewer.magic->last_spell.str();
    const std::string last = aimed.count( previous_cast ) ||
                             std::binary_search( spells.begin(), spells.end(), previous_cast ) ?
                             previous_cast : "";
    // A second ATM may have been in reach already. Always pair arrival with fresh funds.
    const auto arrival = funds ? atm_arrival_for( viewer, here ) : 0;
    if( visiting_atm && !arrival && ( visiting_atm->arrived || visiting_atm.use_count() == 1 ) ) {
        visiting_atm.reset();
    }
    const bool inside = !here.is_outside( center ) && !viewer.is_blind() && !viewer.is_mounted();
    if( published_peek == peek_sequence && inside == peek_inside && !arrival && !full &&
        goggles == night_vision && underwater == viewer.is_underwater() &&
        illumination.empty() && pixel_changes.empty() &&
        !send_observation &&
        cars == vehicles && tools == field_tools && tinder == fire_tinder &&
        spells == self_spells && aimed == aimed_spells && last == last_spell &&
        circular_spell_range == trigdist &&
        funds == atm && next == cells && !send_storeys ) {
        schedule_storeys();
        if( now >= next_observation ) {
            next_observation = now + std::chrono::seconds( 1 );
        }
        return true;
    }
    std::ostringstream buffer;
    JsonOut out( buffer );
    out.start_object();
    out.member( "base", full ? 0 : version );
    out.member( "version", version + 1 );
    out.member( "z", center.z() );
    out.member( "peek_inside", inside );
    if( peek_sequence || published_peek ) {
        out.member( "peek", peek_sequence );
    }
    if( tick && ( !cars.empty() || !vehicles.empty() ) ) {
        out.member( "vehicle_tick", tick );
    }
    // Only the nearby machine user receives their own balances.
    if( arrival ) {
        out.member( "atm_ready", arrival );
    }
    const bool update_atm = arrival || !( funds == atm ) || ( full && funds );
    if( update_atm ) {
        out.member( "atm" );
        out.start_array();
        if( funds ) {
            out.write( funds->cards );
            out.write( funds->available );
            out.write( funds->currency );
            out.write( funds->balance );
        }
        out.end_array();
    }
    if( full || circular_spell_range != trigdist ) {
        out.member( "spell_circular", trigdist );
    }
    if( aimed != aimed_spells || ( full && !aimed.empty() ) ) {
        out.member( "aimed_spells" );
        out.start_array();
        for( const auto &[id, range] : aimed ) {
            out.start_array();
            out.write( id );
            out.write( range );
            out.end_array();
        }
        out.end_array();
    }
    if( full ? !last.empty() : last != last_spell ) {
        out.member( "last_spell", last );
    }
    if( spells != self_spells || ( full && !spells.empty() ) ) {
        out.member( "self_spells", spells );
    }
    if( tools != field_tools || ( full && !tools.empty() ) ) {
        out.member( "field_tools", tools );
    }
    if( tinder != fire_tinder || ( full && !tinder.empty() ) ) {
        out.member( "fire_tinder", tinder );
    }
    if( full || goggles != night_vision ) {
        out.member( "nv", goggles );
    }
    if( full || underwater != viewer.is_underwater() ) {
        out.member( "underwater", viewer.is_underwater() );
    }
    if( !pixel_changes.empty() ) {
        out.member( "pixel_light", pixel_changes );
    }
    if( !illumination.empty() ) {
        out.member( "lighting", illumination );
    }
    if( send_observation ) {
        out.member( "sightings" );
        out.start_array();
        const auto write = [&]( const tripoint_abs_omt &where, int flags ) {
            out.start_array();
            out.write( where.x() );
            out.write( where.y() );
            out.write( flags );
            out.end_array();
        };
        for( const auto &[p, flags] : observed ) {
            const auto old = sightings.find( p );
            if( full || old == sightings.end() || old->second != flags ) {
                write( p, flags );
            }
        }
        if( !full ) {
            for( const auto &entry : sightings ) {
                if( !observed.count( entry.first ) ) {
                    write( entry.first, 0 );
                }
            }
        }
        out.end_array();
    }
    if( send_storeys ) {
        write_storeys( out, vertical );
    }
    write_vehicles( out, vehicles, cars, full );
    write_cells( out, next, full );
    out.end_object();
    if( !send_message( connection, full ? fp3d_net::kind::snapshot : fp3d_net::kind::delta, buffer.str() ) ) {
        return false;
    }
    schedule_storeys();
    ++version;
    peek_inside = inside;
    published_peek = peek_sequence;
    force_full = false;
    night_vision = goggles;
    underwater = viewer.is_underwater();
    if( update_atm ) {
        atm = funds;
        atm_revision = version;
        if( arrival ) {
            visiting_atm.reset();
        }
    }
    if( send_observation ) {
        sightings = std::move( observed );
    }
    if( refresh_observation ) {
        next_observation = now + std::chrono::seconds( 1 );
    }
    objects = std::move( visible_items );
    vehicles = std::move( cars );
    field_tools = std::move( tools );
    fire_tinder = std::move( tinder );
    last_spell = last;
    self_spells = std::move( spells );
    aimed_spells = std::move( aimed );
    circular_spell_range = trigdist;
    z = center.z();
    cells = std::move( next );
    if( send_storeys ) {
        storeys = std::move( vertical );
    }
    return true;
}

// Preview packets are read-only, separately throttled, and cannot consume
// a command sequence, interrupt an activity or authorize a subsequent cast.
std::string peer_map::spell_preview( avatar &viewer, const std::string &request )
{
    const auto now = std::chrono::steady_clock::now();
    if( now < next_preview || request.size() > 512 || viewer.is_dead_state() ||
        viewer.in_sleep_state() || viewer.is_blind() || viewer.posz() != z ) {
        return {};
    }
    next_preview = now + std::chrono::milliseconds( 65 );
    try {
        const auto obj = json_loader::from_string( request.substr( 8 ) ).get_object();
        obj.allow_omitted_members();
        const auto serial = obj.get_member( "serial" ).get_uint64();
        const auto revision = obj.get_member( "version" ).get_uint64();
        const auto name = obj.get_string( "id" );
        const spell_id id( name );
        const tripoint_abs_ms target( obj.get_int( "x" ), obj.get_int( "y" ), z );
        const bool offered_self = std::binary_search( self_spells.begin(), self_spells.end(), name );
        const bool centered = target == viewer.pos_abs() && offered_self;
        const bool script = offered_self && realtime::script_aim( name );
        const auto type = obj.get_string( "wand", "" );
        const auto wand = type.empty() ? std::nullopt : realtime::wand_spell( viewer, type );
        if( !serial || obj.get_int( "z" ) != z || !id.is_valid() ||
            ( type.empty() ? ( !centered && !script && !aimed_spells.count( name ) ) || !viewer.magic->knows_spell( id ) :
              !wand || wand->id() != id ) ||
            !current_target( { target.x(), target.y() }, revision ) ||
            !get_map().inbounds( target ) || !guest_sees_tile( viewer, target ) ) {
            return {};
        }
        const scoped_rng_restore preserve;
        const auto &sp = wand ? *wand : viewer.magic->get_spell( id );
        // The origin of a self-centered effect need not be a legal pointer
        // target (e.g. Repulsion Wave). Match the published self offer.
        const bool allowed_center = centered && type.empty() &&
                                    ( realtime::peer_centered_spell( viewer, sp ) ||
                                      realtime::peer_random_spell( sp ) ||
                                      ( realtime::peer_self_spell( sp ) && realtime::peer_aimed_spell( sp ) ) );
        if( !script && !allowed_center && ( centered || !realtime::peer_aimed_spell( sp ) ) ) {
            return {};
        }
        const auto result = fp3d_spell_mode::footprint( viewer, sp, target, type );
        std::ostringstream buffer;
        JsonOut out( buffer );
        out.start_object();
        out.member( "serial", serial );
        out.member( "owner", viewer.realtime_entity_id() );
        out.member( "spell", name );
        out.member( "source", type );
        out.member( "target", target );
        out.member( "valid", result.valid );
        out.member( "variable", result.variable );
        // Clip before combining runs. A remembered square or a hole in the
        // viewer's map must split the row, even inside a large blast.
        const bool compact = result.area.size() > 4096;
        std::vector<std::pair<int, int>> rows;
        out.member( "area" );
        out.start_array();
        for( const auto &p : result.area ) {
            const auto found = cells.find( { p.x(), p.y() } );
            if( found == cells.end() || found->second.remembered || !guest_sees_tile( viewer, p ) ) {
                continue;
            }
            if( compact ) {
                rows.emplace_back( p.y(), p.x() );
            } else {
                out.start_array();
                out.write( p.x() );
                out.write( p.y() );
                out.end_array();
            }
        }
        out.end_array();
        const auto write_runs = [&]( const char *key ) {
            std::sort( rows.begin(), rows.end() );
            out.member( key );
            out.start_array();
            for( size_t i = 0; i < rows.size(); ) {
                const auto [y, x] = rows[i];
                size_t end = i + 1;
                while( end < rows.size() && rows[end].first == y &&
                       rows[end].second == static_cast<int64_t>( rows[end - 1].second ) + 1 ) {
                    ++end;
                }
                out.start_array();
                out.write( x );
                out.write( y );
                out.write( static_cast<int>( end - i ) );
                out.end_array();
                i = end;
            }
            out.end_array();
        };
        if( compact ) {
            write_runs( "runs" );
        }
        if( !result.wave.empty() ) {
            rows.clear();
            for( const auto &p : result.wave ) {
                const auto found = cells.find( { p.x(), p.y() } );
                if( found != cells.end() && !found->second.remembered && guest_sees_tile( viewer, p ) ) {
                    rows.emplace_back( p.y(), p.x() );
                }
            }
            write_runs( "wave" );
        }
        out.end_object();
        return "preview:" + buffer.str();
    } catch( const std::exception & ) {
        return {};
    }
}

std::string peer_map::look( avatar &viewer, map &here, const std::string &request )
{
    const auto now = std::chrono::steady_clock::now();
    if( now < next_look || request.size() > 256 || viewer.is_dead_state() ||
        viewer.in_sleep_state() || viewer.is_blind() || viewer.posz() != z ) {
        return {};
    }
    next_look = now + std::chrono::milliseconds( 150 );
    try {
        const auto obj = json_loader::from_string( request.substr( 5 ) ).get_object();
        obj.allow_omitted_members();
        const std::pair<int, int> key{ obj.get_int( "x" ), obj.get_int( "y" ) };
        const auto revision = obj.get_member( "version" ).get_uint64();
        const auto serial = obj.get_member( "serial" ).get_uint64();
        if( !serial || obj.get_int( "z" ) != z || !current_target( key, revision ) ) {
            return {};
        }
        const tripoint_abs_ms position( key.first, key.second, z );
        const auto tile = here.get_bub( position );
        if( !here.inbounds( tile ) || !visible( viewer, tile, here ) ) {
            return {};
        }
        // Resolve the shared overmap name only after validating this observer's sight.
        // A creature-only sprite never authorizes a query for the tile behind it.
        std::vector<fp3d_hud::data::message_entry> lines;
        const auto area = fp3d_hud::area_name( position );
        if( !area.empty() ) {
            lines.push_back( { area, c_yellow } );
        }
        fp3d_hud::describe_environment( lines, here, tile );
        std::ostringstream buffer;
        JsonOut out( buffer );
        out.start_object();
        out.member( "serial", serial );
        out.member( "lines" );
        out.start_array();
        for( const auto &line : lines ) {
            out.start_array();
            out.write( line.text );
            out.write( string_from_color( line.color ) );
            out.end_array();
        }
        out.end_array();
        out.end_object();
        return "look:" + buffer.str();
    } catch( const std::exception & ) {
        return {};
    }
}

bool peer_map::current_target( const std::pair<int, int> &key, std::uint64_t revision ) const
{
    // A delta on a different tile (e.g. a draining battery) must not cancel
    // an open door menu. Losing sight, changing floors or resyncing does.
    const auto found = cells.find( key );
    if( !revision || revision > version || force_full || found == cells.end() ||
        found->second.remembered ) {
        return false;
    }
    const auto changed = found->second.changed_at;
    return revision >= ( changed ? changed : version );
}

bool peer_map::same_vehicle( const std::pair<int, int> &key, std::uint64_t revision ) const
{
    const auto it = cells.find( key );
    return !force_full && revision <= version && it != cells.end() &&
           !it->second.remembered && it->second.sprite_vehicle && it->second.vehicle_since &&
           it->second.vehicle_since <= revision;
}

// Derive the action from the visible surface. The client never supplies
// a callback, duration, harvest contents or completion result.
static const char *site_action( const peer_tile &cell )
{
    const ter_str_id ter( cell.first );
    const furn_str_id furn( cell.second );
    if( cell.remembered || !ter.is_valid() || ( !cell.second.empty() && !furn.is_valid() ) ) {
        return nullptr;
    }
    const map_data_common_t &surface = cell.second.empty() ?
                                      static_cast<const map_data_common_t &>( ter.obj() ) : furn.obj();
    if( surface.has_examine( "appliance_convert" ) && cell.vehicle.empty() ) {
        return fp3d_ui::text( "Connect to power grid", "连接电网" );
    }
    if( surface.has_examine( "cardreader" ) ) {
        return fp3d_ui::text( "Swipe ID card (may consume it)", "刷门卡（可能消耗门卡）" );
    }
    if( !cell.second.empty() && surface.has_examine( iexamine::safe ) ) {
        return fp3d_ui::text( "Crack safe", "尝试打开保险柜" );
    }
    if( !cell.second.empty() && surface.has_examine( iexamine::portable_structure ) ) {
        return fp3d_ui::text( "Pack up tent", "收起帐篷" );
    }
    if( surface.has_examine( iexamine::shrub_wildveggies ) ) {
        return fp3d_ui::text( "Forage", "搜寻野菜" );
    }
    if( surface.has_examine( iexamine::rubble ) ) {
        return fp3d_ui::text( "Clear rubble", "清理瓦砾" );
    }
    if( surface.has_examine( iexamine::controls_gate ) ) {
        return fp3d_ui::text( "Operate gate", "操作大门" );
    }
    if( surface.has_examine( iexamine::harvest_plant_ex ) ) {
        return fp3d_ui::text( "Harvest Crops", "收割作物" );
    }
    if( surface.has_examine( iexamine::harvest_ter ) ||
        surface.has_examine( iexamine::harvest_furn ) ||
        surface.has_examine( iexamine::harvest_ter_nectar ) ||
        surface.has_examine( iexamine::harvest_furn_nectar ) ) {
        return fp3d_ui::text( "Gather Plant", "采摘植物" );
    }
    return nullptr;
}

static bool start_site_work( avatar &viewer, map &here, const tripoint_bub_ms &tile,
                             const peer_tile &cell )
{
    if( !get_creature_tracker().continuous_projection() || !site_action( cell ) ||
        ( tile != viewer.pos_bub( here ) && realtime::guest_at( here.get_abs( tile ) ) ) ||
        viewer.in_vehicle || viewer.is_mounted() || viewer.is_underwater() ||
        here.can_see_trap_at( tile, viewer ) ||
        ( tile == viewer.pos_bub( here ) &&
          ( !here.has_furn( tile ) || !here.furn( tile )->has_examine( iexamine::portable_structure ) ) ) ) {
        return false;
    }
    const auto *occupant = get_creature_tracker().creature_at( tile );
    if( occupant && occupant != &viewer ) {
        return false;
    }
    const map_data_common_t &surface = here.has_furn( tile ) ?
                                      static_cast<const map_data_common_t &>( here.furn( tile ).obj() ) :
                                      here.ter( tile ).obj();
    if( surface.has_examine( "appliance_convert" ) && &viewer != &get_avatar() ) {
        if( here.veh_at( tile ) || here.partial_con_at( tile ) || viewer.activity ||
            here.ter( tile ).id().str() != cell.first ||
            ( here.has_furn( tile ) ? here.furn( tile ).id().str() : "" ) != cell.second ||
            !realtime::can_reach_door( viewer, here, here.get_abs( tile ) ) ) {
            return false;
        }
        surface.examine( viewer, tile );
        const auto installed = here.veh_at( tile );
        return installed && installed->vehicle().is_appliance();
    }
    if( surface.has_examine( "cardreader" ) && &viewer != &get_avatar() ) {
        surface.examine( viewer, tile );
        return true;
    }
    if( here.has_furn( tile ) && surface.has_examine( iexamine::safe ) ) {
        if( viewer.is_deaf() || viewer.has_effect( efftype_id( "earphones" ) ) ) {
            return false;
        }
        player_activity job{ safecracking_activity_actor( tile ) };
        if( !viewer.has_flag( json_character_flag( "SAFECRACK_NO_TOOL" ) ) ) {
            for( const auto &loc : viewer.all_items_loc() ) {
                if( loc && loc->has_flag( flag_SAFECRACK ) && !loc->is_broken() &&
                    realtime_transfer_reachable( loc, viewer ) ) {
                    job.targets.push_back( loc );
                    break;
                }
            }
            if( job.targets.empty() ) {
                return false;
            }
        }
        viewer.assign_activity( job );
    } else if( here.has_furn( tile ) && surface.has_examine( iexamine::portable_structure ) ) {
        if( &viewer == &get_avatar() ) {
            return false;
        }
        iexamine::portable_structure( viewer, tile );
    } else if( surface.has_examine( iexamine::shrub_wildveggies ) ) {
        if( !here.i_at( tile ).empty() ) {
            return false;
        }
        iexamine::shrub_wildveggies( viewer, tile );
    } else if( surface.has_examine( iexamine::rubble ) ) {
        iexamine::rubble( viewer, tile );
    } else if( surface.has_examine( iexamine::controls_gate ) ) {
        gates::open_gate( tile, viewer );
    } else if( surface.has_examine( iexamine::harvest_plant_ex ) ) {
        const auto stack = here.i_at( tile );
        if( std::none_of( stack.begin(), stack.end(), []( const item &it ) { return it.is_seed(); } ) ) {
            return false;
        }
        iexamine::harvest_plant_ex( viewer, tile );
    } else {
        if( !iexamine::harvestable_now( tile ) ) {
            return false;
        }
        viewer.assign_activity( harvest_activity_actor( tile, false ) );
    }
    return viewer.activity && viewer.activity.placement == here.get_abs( tile );
}

// Bind only the selected surface and the objects required for this action.
// The terrain snapshot may be replaced many times before the walker arrives.
static realtime::native_player_simulation::tile_work bind_tile_work(
    avatar &viewer, map &here, const tripoint_bub_ms &tile, const peer_tile &cell,
    const std::string &field_tool, int direction, const std::optional<item_location> &tinder )
{
    peer_tile surface{ cell.first, cell.second, cell.item };
    surface.field_id = cell.field_id;
    if( field_tool.empty() ) {
        if( direction || !site_action( surface ) ) {
            return {};
        }
        const bool crop = here.has_furn( tile ) &&
                          here.furn( tile )->has_examine( iexamine::harvest_plant_ex );
        safe_reference<item> seed;
        if( crop ) {
            auto stack = here.i_at( tile );
            const auto it = std::find_if( stack.begin(), stack.end(), []( const item &obj ) {
                return obj.is_seed();
            } );
            if( it == stack.end() ) {
                return {};
            }
            seed = it->get_safe_reference();
        }
        // Moving the gate leaves the control itself unchanged.
        std::optional<std::string> gate;
        if( here.has_furn( tile ) ? here.furn( tile )->has_examine( iexamine::controls_gate ) :
            here.ter( tile )->has_examine( iexamine::controls_gate ) ) {
            gate = gates::gate_state( tile );
        }
        return [surface, crop, seed, gate]( avatar &worker, map &area, const tripoint_bub_ms &p ) {
            if( gate && *gate != gates::gate_state( p ) ) {
                return false;
            }
            if( crop ) {
                const auto stack = area.i_at( p );
                if( !seed || std::none_of( stack.begin(), stack.end(), [&]( const item &obj ) {
                    return &obj == seed.get() && obj.is_seed();
                } ) ) {
                    return false;
                }
            }
            return start_site_work( worker, area, p, surface );
        };
    }
    const itype_id type( field_tool );
    const auto op = field_operation( surface, type );
    if( op == field_job::none || op == field_job::planks ||
        ( op == field_job::tree ? direction < 1 || direction > static_cast<int>( fall_directions.size() ) :
          direction != 0 ) ) {
        return {};
    }
    auto *selected = available_field_tool( viewer, type, op );
    if( !selected ) {
        return {};
    }
    const auto tool = selected->get_safe_reference();
    const auto fuel = cell.visible_top;
    return [surface, tool, type, direction, op, fuel, tinder]( avatar &worker, map &area,
    const tripoint_bub_ms &p ) {
        if( !tool ) {
            return false;
        }
        if( op == field_job::fire ) {
            auto stack = area.i_at( p );
            if( area.get_field( p, fd_fire.id() ) ||
                ( surface.item.empty() ? !stack.empty() :
                  !fuel || stack.empty() || &*std::prev( stack.end() ) != fuel.get() ) ) {
                return false;
            }
        }
        return start_field_job( worker, area, p, surface, type, direction, tool.get(), tinder );
    };
}

void peer_map::publish_payment( avatar &viewer, JsonOut &out )
{
    const auto &job = viewer.activity;
    if( !realtime::spell_cast_ready( job ) || !job.realtime_work_id ) {
        payment.reset();
        return;
    }
    if( !payment || payment->assignment != job.realtime_work_id ||
        payment->owner != viewer.realtime_entity_id() ) {
        payment = realtime::offer_spell_payment( viewer );
    }
    if( !payment ) {
        return;
    }
    out.member( "spell_job", payment->assignment );
    out.member( "spell_choices" );
    out.start_array();
    for( const auto &group : payment->groups ) {
        out.start_array();
        out.write( group.kind );
        for( const auto &row : group.options ) {
            out.start_array();
            out.write( row.id );
            out.write( row.count );
            out.write( row.detail );
            out.write( row.hp );
            out.end_array();
        }
        out.end_array();
    }
    out.end_array();
}

static bool grab_tile_furniture( avatar &actor, map &area, const tripoint_bub_ms &tile )
{
    const auto target = area.get_abs( tile );
    if( actor.is_mounted() || actor.in_vehicle || actor.is_underwater() || actor.is_hauling() ||
        square_dist( target, actor.pos_abs() ) != 1 || !area.has_furn( tile ) ||
        !area.furn( tile )->is_movable() || !get_creature_tracker().continuous_projection() ||
        !realtime::can_reach_door( actor, area, target ) ) {
        return false;
    }
    if( actor.get_grab_type() == object_type::FURNITURE ) {
        actor.grab( object_type::NONE );
        return true;
    }
    const auto camp = overmap_buffer.find_camp( project_to<coords::omt>( target ).xy() );
    if( actor.get_grab_type() != object_type::NONE || ( camp && !( *camp )->allowed_access_by( actor ) ) ||
        realtime::guest_at( target ) || get_creature_tracker().creature_at( target ) ) {
        return false;
    }
    actor.grab( object_type::FURNITURE, target - actor.pos_abs() );
    return true;
}

void peer_map::expire_spell( avatar &viewer, bool disconnected )
{
    if( !held_spell_sequence ) {
        return;
    }
    if( viewer.activity.id().str() != "ACT_SPELLCASTING" || viewer.activity.moves_left <= 0 ) {
        held_spell_sequence = 0;
    } else if( disconnected || std::chrono::steady_clock::now() >= spell_deadline ) {
        held_spell_sequence = 0;
        viewer.cancel_activity();
    }
}

// Only the fixture is public at a distance. Use the same shelf/locker
// definitions as the local menu without consulting the client's own map.
static bool offers_empty_storage( const peer_tile &cell )
{
    if( cell.remembered || cell.token || !cell.vehicle.empty() || cell.chassis ) {
        return false;
    }
    const ter_str_id ground( cell.first );
    const furn_str_id furniture( cell.second );
    if( !ground.is_valid() || ( !cell.second.empty() && !furniture.is_valid() ) ) {
        return false;
    }
    const auto allowed = []( const map_data_common_t &surface ) {
        return !surface.has_flag( ter_furn_flag::TFLAG_SEALED ) &&
               !surface.has_flag( ter_furn_flag::TFLAG_NO_PICKUP_ON_EXAMINE );
    };
    const auto *fixture = cell.second.empty() ? nullptr : &furniture.obj();
    return allowed( *ground ) && ( !fixture || ( allowed( *fixture ) &&
           ( fixture->has_examine( iexamine::none ) || fixture->has_examine( iexamine::invalid ) ) ) ) &&
           realtime::fixed_pickup_storage( *ground, fixture, true );
}

// Both sockets must be within the character's reach, just like the two
// adjacent selections made by the native appliance "Plug in" action.
static bool plug_appliance( avatar &viewer, map &here, const tripoint_abs_ms &from,
                            const tripoint_abs_ms &to, const peer_grid &source, const peer_grid &dest )
{
    if( !source.id || !dest.id || source.id == dest.id || viewer.is_blind() ||
        viewer.is_underwater() || viewer.is_hauling() || !here.inbounds( to ) ||
        square_dist( viewer.pos_abs(), from ) > 1 || square_dist( viewer.pos_abs(), to ) > 1 ||
        !guest_sees_tile( viewer, from ) || !guest_sees_tile( viewer, to ) ) {
        return false;
    }
    const auto first = here.veh_at( from );
    const auto second = here.veh_at( to );
    const auto valid = [&]( const optional_vpart_position &mount, const peer_grid &snapshot ) {
        return mount && mount->vehicle().realtime_entity_id == snapshot.id &&
               mount->vehicle().is_appliance() && !mount->vehicle().is_locked &&
               mount->vehicle().is_owned_by( viewer, true ) &&
               mount->vehicle().avail_linkable_part( mount->mount_pos(), true ) != -1;
    };
    if( !valid( first, source ) || !valid( second, dest ) ) {
        return false;
    }
    vehicle &a = first->vehicle();
    vehicle &b = second->vehicle();
    if( a.search_connected_vehicles( here ).count( &b ) ) {
        realtime::queue_guest_notice( viewer, fp3d_ui::text( "Already connected.", "两端已在同一电网。" ), m_info );
        return false;
    }
    if( a.is_powergrid() && b.is_powergrid() && square_dist( from, to ) == 1 &&
        a.merge_appliance_into_grid( &here, b ) ) {
        a.part_removal_cleanup( here );
    } else {
        item cord( itype_id( "power_cord" ) );
        const auto linked = cord.link_to( first, second, link_state::vehicle_port );
        cord.reset_link( true, &viewer );
        if( !linked.success() ) {
            realtime::queue_guest_notice( viewer, linked.str(), m_warning );
            return false;
        }
    }
    realtime::queue_guest_notice( viewer, fp3d_ui::text( "Connected to power grid.", "已连接电网。" ), m_good );
    return true;
}

bool peer_map::interact( avatar &viewer, const std::string &payload, int *stairs,
                         std::optional<tripoint_abs_ms> *walk,
                         realtime::native_player_simulation *authority )
{
    const auto now = std::chrono::steady_clock::now();
    if( payload.size() > 512 || viewer.is_dead_state() ) {
        return false;
    }
    try {
        const auto obj = json_loader::from_string( payload ).get_object();
        const auto seq = obj.get_member( "sequence" ).get_uint64();
        // Adjusting an existing route must work during ACT_AUTODRIVE and must not
        // consume the cooldown for the next map destination.
        if( obj.has_member( "autodrive_kmh" ) ) {
            if( !authority || seq <= last_action || obj.size() != 3 || !obj.has_member( "drive" ) ) {
                obj.allow_omitted_members();
                return false;
            }
            const auto chassis = obj.get_member( "drive" ).get_uint64();
            const int kmh = obj.get_int( "autodrive_kmh" );
            last_action = seq;
            return realtime::set_autodrive_kmh( get_map(), viewer, chassis, kmh );
        }
        if( obj.has_member( "work_speed" ) ) {
            if( !authority || seq <= last_action || obj.size() != 2 ) {
                obj.allow_omitted_members();
                return false;
            }
            const auto offer = obj.get_member( "work_speed" ).get_uint64();
            last_action = seq;
            if( !authority->toggle_work_speed( viewer, offer ) ) {
                realtime::queue_guest_notice( viewer, fp3d_ui::text(
                    "Work or speed changed. Check the progress bar.", "工作或速度已变化，请查看进度条。" ), m_warning );
                return false;
            }
            return true;
        }
        if( viewer.is_mounted() ) {
            obj.allow_omitted_members();
            return false;
        }
        if( obj.has_member( "hold_spell" ) ) {
            if( seq <= last_action || !held_spell_sequence ||
                obj.get_member( "hold_spell" ).get_uint64() != held_spell_sequence ||
                now >= spell_deadline || viewer.activity.id().str() != "ACT_SPELLCASTING" ) {
                return false;
            }
            last_action = seq;
            spell_deadline = now + std::chrono::milliseconds( 750 );
            return true;
        }
        // A release can arrive before the first pose or during the interaction
        // cooldown. Only the originating press may stop this player's wind-up.
        if( obj.has_member( "release_spell" ) ) {
            const auto press = obj.get_member( "release_spell" ).get_uint64();
            if( seq <= last_action || !press || press != held_spell_sequence ) {
                return false;
            }
            last_action = seq;
            held_spell_sequence = 0;
            if( viewer.activity.id().str() != "ACT_SPELLCASTING" || viewer.activity.moves_left <= 0 ) {
                return false;
            }
            viewer.cancel_activity();
            return true;
        }
        if( ( obj.has_member( "approach_atm" ) || obj.has_member( "pulp_nearby" ) ) &&
            ( obj.size() != 6 || !obj.has_member( "token" ) ||
                !obj.has_member( "version" ) || !obj.has_member( "x" ) || !obj.has_member( "y" ) ) ) {
            obj.allow_omitted_members();
            return false;
        }
        if( obj.has_member( "spell_payment" ) ) {
            const auto assignment = obj.get_member( "assignment" ).get_uint64();
            const auto picks = obj.get_array( "spell_payment" );
            if( !authority || seq <= last_action || !payment || !assignment ||
                payment->assignment != assignment || picks.size() > 16 ||
                viewer.activity.realtime_work_id != assignment ) {
                obj.allow_omitted_members();
                return false;
            }
            std::vector<int> answers;
            for( const auto &row : picks ) {
                answers.push_back( row.get_int() );
            }
            if( obj.has_member( "spell_food" ) ) {
                if( payment->groups.empty() || payment->groups.back().kind != "food" ||
                    answers.size() + 1 != payment->groups.size() ) {
                    return false;
                }
                const std::string bits = obj.get_string( "spell_food" );
                if( bits.size() != payment->groups.back().options.size() ||
                    bits.find_first_not_of( "01" ) != std::string::npos || bits.find( '1' ) == std::string::npos ) {
                    return false;
                }
                for( size_t i = 0; i < bits.size(); ++i ) {
                    if( bits[i] == '1' ) {
                        answers.push_back( static_cast<int>( i + 1 ) );
                    }
                }
            }
            last_action = seq;
            realtime::spell_refusal reason;
            const auto before = viewer.pos_abs();
            const bool accepted = realtime::answer_spell_payment( viewer, *payment, answers, &reason );
            if( accepted && authority && viewer.pos_abs() != before ) {
                authority->sync_guest_spell_move( viewer, before );
            }
            if( reason != realtime::spell_refusal::none ) {
                payment_warning = reason;
            }
            if( viewer.activity.realtime_work_id != assignment || !viewer.activity ) {
                payment.reset();
            }
            return accepted;
        }
        if( obj.has_member( "link_from" ) ) {
            const auto assignment = obj.get_member( "assignment" ).get_uint64();
            const auto from = obj.get_member( "link_from" ).get_uint64();
            const bool forward = obj.get_bool( "link_next" );
            if( !authority || seq <= last_action || !assignment || viewer.in_vehicle ||
                viewer.activity.realtime_work_id != assignment ||
                !cabin.turn_link_page( viewer, from, forward ) ) {
                return false;
            }
            last_action = seq;
            return true;
        }
        if( obj.has_member( "pull" ) || obj.has_member( "link" ) ) {
            const bool cable = obj.has_member( "link" );
            const auto selected = obj.get_member( cable ? "link" : "pull" ).get_uint64();
            const auto assignment = obj.get_member( "assignment" ).get_uint64();
            if( !authority || seq <= last_action || !assignment ||
                viewer.activity.realtime_work_id != assignment || viewer.in_vehicle ) {
                return false;
            }
            last_action = seq;
            if( cable ) {
                return cabin.connect( viewer, get_map(), selected );
            }
            return authority->finish_pull( viewer, get_map(), realtime::entity_id{ selected } );
        }
        if( obj.has_member( "stop_peek" ) ) {
            if( seq <= last_action || obj.get_member( "stop_peek" ).get_uint64() != peek_sequence ) {
                return false;
            }
            last_action = seq;
            peek_sequence = 0;
            peek_window.reset();
            return true;
        }
        if( obj.get_bool( "stop_travel", false ) ) {
            if( !authority || seq <= last_action ) {
                return false;
            }
            last_action = seq;
            return authority->guest_overmap_walk( viewer, std::nullopt );
        }
        if( now < next_action ) {
            if( seq > last_action && obj.has_member( "x" ) && obj.has_member( "y" ) &&
                obj.has_member( "version" ) && !realtime::guest_notice( viewer ) ) {
                realtime::queue_guest_notice( viewer, fp3d_ui::text( "Please wait for the previous action.",
                                              "上一次操作还在处理中，请稍后再试。" ), m_warning );
            }
            obj.allow_omitted_members();
            return false;
        }
        if( obj.has_member( "assist" ) ) {
            const realtime::assist_target offer{ obj.get_member( "assist" ).get_uint64(),
                                                obj.get_member( "assignment" ).get_uint64() };
            const bool stop = obj.get_bool( "stop", false );
            if( !authority || seq <= last_action || !offer.entity || !offer.work ) {
                return false;
            }
            last_action = seq;
            next_action = now + std::chrono::milliseconds( 250 );
            return authority->assist( viewer, offer, stop );
        }
        if( obj.has_member( "dashboard" ) ) {
            const auto id = obj.get_member( "dashboard" ).get_uint64();
            const auto revision = obj.get_member( "revision" ).get_uint64();
            const int row = obj.get_int( "row" );
            if( seq <= last_action ) {
                return false;
            }
            last_action = seq;
            next_action = now + std::chrono::milliseconds( 250 );
            return cabin.execute( viewer, get_map(), id, revision, row );
        }
        if( obj.has_member( "cancel" ) ) {
            const auto id = obj.get_string( "cancel" );
            if( id == "ACT_GAME" && ( !obj.has_member( "assignment" ) ||
                                      obj.get_member( "assignment" ).get_uint64() != viewer.activity.realtime_work_id ) ) {
                return false;
            }
            if( seq <= last_action ) {
                return false;
            }
            if( id == "sleep" && viewer.get_effect_dur( efftype_id( "sleep" ) ) > 0_turns &&
                !viewer.has_effect( efftype_id( "narcosis" ) ) ) {
                last_action = seq;
                viewer.wake_up();
                return true;
            }
            if( !peer_activity_visible( id ) || id == "sleep" ||
                !realtime::can_cancel_activity_by_input( viewer.activity ) ||
                viewer.has_effect( efftype_id( "sleep" ) ) || viewer.activity.id().str() != id ) {
                return false;
            }
            last_action = seq;
            viewer.cancel_activity();
            return true;
        }
        const bool cast_request = obj.has_member( "aimed_spell" ) || obj.has_member( "ground_spell" ) ||
                                  obj.has_member( "self_spell" );
        if( viewer.activity || viewer.in_sleep_state() ||
            ( cast_request && ( obj.has_member( "destination" ) || obj.has_member( "slot" ) ||
                                obj.has_member( "peek" ) || obj.has_member( "approach_atm" ) ) ) ||
            ( viewer.in_vehicle && !cast_request && !obj.has_member( "controls" ) && !obj.has_member( "seat" ) &&
              !obj.has_member( "hatch" ) && !( !viewer.controlling_vehicle && obj.has_member( "slot" ) ) &&
              !( viewer.controlling_vehicle && obj.has_member( "destination" ) ) ) ) {
            obj.allow_omitted_members();
            return false;
        }
        if( obj.has_member( "destination" ) ) {
            tripoint_abs_omt from;
            tripoint_abs_omt target;
            const auto drive = obj.has_member( "drive" ) ? obj.get_member( "drive" ).get_uint64() : 0;
            if( !obj.read( "from", from ) || !obj.read( "destination", target ) ||
                !authority || seq <= last_action || from != viewer.pos_abs_omt() ||
                viewer.in_vehicle != ( drive != 0 ) || viewer.controlling_vehicle != ( drive != 0 ) ) {
                obj.allow_omitted_members();
                return false;
            }
            last_action = seq;
            next_action = now + std::chrono::milliseconds( 250 );
            return authority->guest_overmap_walk( viewer, target, drive );
        }
        if( obj.has_member( "slot" ) ) {
            const int slot = obj.get_int( "slot" );
            if( seq <= last_action || slot < 0 || slot >= 8 || viewer.controlling_vehicle ) {
                return false;
            }
            last_action = seq;
            next_action = now + std::chrono::milliseconds( 250 );
            const auto op = fp3d_inventory::select_slot( slot, viewer, false );
            return op && fp3d_inventory::wield_realtime( *op, viewer, get_map() ).empty();
        }
        const auto token = obj.get_member( "token" ).get_uint64();
        const auto key = std::make_pair( obj.get_int( "x" ), obj.get_int( "y" ) );
        // A freely placed effect can land outside the guest's current view.
        // Authorize just this cast, never an interaction on an unsurveyed cell.
        if( obj.has_member( "ground_spell" ) && obj.has_member( "ground_z" ) ) {
            const auto revision = obj.get_member( "version" ).get_uint64();
            const auto name = obj.get_string( "ground_spell" );
            const spell_id id( name );
            const tripoint_abs_ms site( key.first, key.second, obj.get_int( "ground_z" ) );
            auto &area = get_map();
            if( token || seq <= last_action || viewer.posz() != z || !revision || revision > version ||
                force_full || !area.inbounds( site ) || viewer.is_blind() || viewer.is_underwater() ||
                viewer.is_hauling() || obj.has_member( "wand" ) || realtime::guest_at( viewer.pos_abs() ) != &viewer ||
                !id.is_valid() || !aimed_spells.count( name ) || !viewer.magic->knows_spell( id ) ||
                !get_creature_tracker().continuous_projection() ) {
                return false;
            }
            last_action = seq;
            next_action = now + std::chrono::milliseconds( 250 );
            const scoped_crafter crafter( viewer );
            realtime::prepare_peer_spellbook( viewer );
            spell &sp = viewer.magic->get_spell( id );
            const auto place = area.get_bub( site );
            if( !realtime::free_ground_target( sp ) || !realtime::peer_ground_spell( sp ) ||
                get_creature_tracker().creature_at( place ) || !sp.can_cast( viewer ) ||
                !realtime::pointer_spell_target( viewer, sp, place ) || !viewer.cast_spell( sp, false, place ) ) {
                return false;
            }
            held_spell_sequence = obj.get_bool( "held_spell", false ) ? seq : 0;
            spell_deadline = now + std::chrono::milliseconds( 750 );
            viewer.magic->last_spell = id;
            return true;
        }
        if( seq <= last_action || viewer.posz() != z ||
            !current_target( key, obj.get_member( "version" ).get_uint64() ) ) {
            if( seq > last_action && !realtime::guest_notice( viewer ) ) {
                realtime::queue_guest_notice( viewer, fp3d_ui::text( "Target changed. Select it again.",
                                              "目标已变化，请重新选择。" ), m_warning );
            }
            obj.allow_omitted_members();
            return false;
        }
        last_action = seq;
        next_action = now + std::chrono::milliseconds( 250 );
        const auto &cell = cells.at( key );
        auto &here = get_map();
        const tripoint_abs_ms target( key.first, key.second, z );
        const auto tile = here.get_bub( target );
        if( !here.inbounds( tile ) ) {
            obj.allow_omitted_members();
            return false;
        }
        if( obj.has_member( "plug" ) ) {
            const auto coords = obj.get_array( "plug" );
            if( !authority || token || !cell.grid || obj.size() != 6 || coords.size() != 2 ||
                realtime::guest_at( viewer.pos_abs() ) != &viewer ) {
                return false;
            }
            const auto other = std::make_pair( coords.get_int( 0 ), coords.get_int( 1 ) );
            if( !current_target( other, obj.get_member( "version" ).get_uint64() ) || !cells.at( other ).grid ) {
                return false;
            }
            return plug_appliance( viewer, here, target, tripoint_abs_ms( other.first, other.second, z ),
                                   *cell.grid, *cells.at( other ).grid );
        }
        if( obj.has_member( "peek" ) ) {
            if( !obj.get_bool( "peek" ) || token || cell.remembered || viewer.is_blind() ||
                square_dist( viewer.pos_abs(), target ) != 1 || !visible( viewer, tile ) ||
                here.ter( tile ).id().str() != cell.first ||
                !fp3d_interaction::can_peek_window( viewer, here, tile ) ) {
                return false;
            }
            peek_window = target;
            peek_body = viewer.pos_abs();
            peek_sequence = seq;
            return true;
        }
        if( obj.has_member( "approach_atm" ) ) {
            if( !obj.get_bool( "approach_atm" ) || !authority || token || !cell.is_atm() ||
                viewer.activity || viewer.in_vehicle || viewer.is_underwater() || viewer.is_hauling() ||
                viewer.get_grab_type() != object_type::NONE || &viewer == &get_avatar() ||
                !get_creature_tracker().continuous_projection() || !visible( viewer, tile ) ||
                here.veh_at( tile ) || here.ter( tile ).id().str() != cell.first ||
                ( here.has_furn( tile ) ? here.furn( tile ).id().str() : "" ) != cell.second ) {
                return false;
            }
            // The route can outlive this map. It may only signal arrival, never start a transaction.
            auto visit = std::make_shared<atm_trip>( atm_trip{ target, realtime::storage_revision( here, tile ) } );
            const auto arrive = [visit, seq]( avatar &actor, map &area, const tripoint_bub_ms &p ) {
                if( area.get_abs( p ) != visit->site || !realtime::atm_in_reach( actor, area, visit->site ) ||
                    !realtime::can_reach_door( actor, area, visit->site ) ) {
                    return false;
                }
                visit->arrived = seq;
                return true;
            };
            if( square_dist( viewer.pos_abs(), target ) > 1 ?
                !authority->guest_approach_tile( viewer, here, target, arrive ) : !arrive( viewer, here, tile ) ) {
                return false;
            }
            visiting_atm = std::move( visit );
            return true;
        }
        if( obj.has_member( "aimed_spell" ) || obj.has_member( "ground_spell" ) || obj.has_member( "self_spell" ) ) {
            realtime::prepare_peer_spellbook( viewer );
        }
        const auto begin_cast = [&]( spell &sp, const std::optional<tripoint_bub_ms> &destination ) {
            if( !viewer.cast_spell( sp, false, destination ) ) {
                return false;
            }
            if( obj.has_member( "self_spell" ) && realtime::peer_centered_spell( viewer, sp ) &&
                !realtime::valid_peer_cast( viewer, viewer.activity ) ) {
                viewer.cancel_activity();
                viewer.add_msg_if_player( m_info, fp3d_ui::text(
                    "Check teammates and free space in the spell area.", "请检查范围内的队友和可用空位。" ) );
                return false;
            }
            held_spell_sequence = obj.get_bool( "held_spell", false ) ? seq : 0;
            spell_deadline = now + std::chrono::milliseconds( 750 );
            viewer.magic->last_spell = sp.id();
            return true;
        };
        if( obj.has_member( "aimed_spell" ) || obj.has_member( "ground_spell" ) ) {
            const bool ground = obj.has_member( "ground_spell" );
            const auto name = obj.get_string( ground ? "ground_spell" : "aimed_spell" );
            const auto entity = ground ? 0 : obj.get_member( "spell_entity" ).get_uint64();
            const spell_id id( name );
            const auto type = obj.get_string( "wand", "" );
            const auto wand = type.empty() ? std::nullopt : realtime::wand_spell( viewer, type );
            const bool locked = !ground && obj.get_bool( "monster_lock", false );
            tripoint_abs_ms cast_target = target;
            if( locked ) {
                const auto *mon = realtime::visible_spell_monster( viewer, entity );
                if( !mon || !obj.get_bool( "held_spell", false ) ) {
                    return false;
                }
                cast_target = mon->pos_abs();
            }
            const auto cast_key = std::make_pair( cast_target.x(), cast_target.y() );
            if( !current_target( cast_key, version ) ) {
                return false;
            }
            const auto &cast_cell = cells.at( cast_key );
            const auto cast_tile = here.get_bub( cast_target );
            const bool own_dose = ground && viewer.pos_abs() == cast_target && wand &&
                                  realtime::aimed_consumable( type ) && wand->is_valid_target( spell_target::self );
            if( token || ( !ground && !entity ) || cast_cell.remembered || ( viewer.pos_abs() == cast_target && !own_dose ) ||
                realtime::guest_at( viewer.pos_abs() ) != &viewer ||
                viewer.is_hauling() || viewer.is_underwater() || !get_creature_tracker().continuous_projection() ||
                !id.is_valid() || ( type.empty() ? !aimed_spells.count( name ) || !viewer.magic->knows_spell( id ) :
                                   !wand || wand->id() != id || !fp3d_modern_ui::magiclysm_enabled() ) ||
                !guest_sees_tile( viewer, cast_target ) ) {
                return false;
            }
            const auto *other = get_creature_tracker().creature_at( cast_tile );
            const auto vp = here.veh_at( cast_tile );
            const bool recharge = id->effect_name == "recharge_vehicle";
            if( ground ? ( own_dose ? other != &viewer : other != nullptr ) || recharge != static_cast<bool>( vp ) ||
                ( vp && ( !cast_cell.chassis || cast_cell.chassis != vp->vehicle().realtime_entity_id ) ) ||
                here.ter( cast_tile ).id().str() != cast_cell.first ||
                ( here.has_furn( cast_tile ) ? here.furn( cast_tile ).id().str() != cast_cell.second : !cast_cell.second.empty() ) :
                !other || other->realtime_entity_id() != entity ) {
                return false;
            }
            if( wand ) {
                if( !realtime::start_wand_cast( viewer, type, name, cast_tile ) ) {
                    return false;
                }
                held_spell_sequence = obj.get_bool( "held_spell", false ) ? seq : 0;
                spell_deadline = now + std::chrono::milliseconds( 750 );
            } else {
                const scoped_crafter crafter( viewer );
                spell &sp = viewer.magic->get_spell( id );
                if( !( ground ? realtime::peer_ground_spell( sp ) : realtime::peer_aimed_spell( sp ) ) ||
                    !sp.can_cast( viewer ) || !viewer.magic->has_enough_energy( viewer, sp ) ||
                    !begin_cast( sp, cast_tile ) ) {
                    return false;
                }
            }
            if( locked && !realtime::bind_spell_monster( viewer, entity ) ) {
                held_spell_sequence = 0;
                return false;
            }
            return true;
        }
        if( obj.has_member( "self_spell" ) ) {
            const auto name = obj.get_string( "self_spell" );
            const spell_id id( name );
            if( token || cell.remembered || viewer.pos_abs() != target ||
                realtime::guest_at( target ) != &viewer || viewer.is_mounted() ||
                viewer.is_hauling() || viewer.is_underwater() || !get_creature_tracker().continuous_projection() ||
                !std::binary_search( self_spells.begin(), self_spells.end(), name ) ||
                !id.is_valid() || !viewer.magic->knows_spell( id ) ) {
                return false;
            }
            const scoped_crafter crafter( viewer );
            spell &sp = viewer.magic->get_spell( id );
            if( !sp.can_cast( viewer ) || !viewer.magic->has_enough_energy( viewer, sp ) ||
                obj.has_member( "spell_entity" ) ) {
                return false;
            }
            if( realtime::peer_random_spell( sp ) ) {
                return !viewer.is_blind() && begin_cast( sp, std::nullopt );
            }
            const bool centered = realtime::peer_centered_spell( viewer, sp );
            if( ( !centered && !realtime::peer_personal_spell( sp ) ) ||
                get_creature_tracker().creature_at( tile ) != &viewer ) {
                return false;
            }
            if( realtime::script_aim( name ) ) {
                if( !obj.has_int( "aim_x" ) || !obj.has_int( "aim_y" ) ) {
                    return false;
                }
                const tripoint_abs_ms aimed( obj.get_int( "aim_x" ), obj.get_int( "aim_y" ), viewer.posz() );
                if( !here.inbounds( aimed ) || !guest_sees_tile( viewer, aimed ) ||
                    !realtime::valid_script_tile( viewer, sp, aimed ) || !begin_cast( sp, tile ) ) {
                    return false;
                }
                viewer.activity.coord_set.insert( aimed );
                return true;
            }
            if( !realtime::peer_recall_available( viewer, sp ) ) {
                viewer.add_msg_if_player( m_info, fp3d_ui::text(
                    "No usable mark. No energy spent.", "没有可用印记，未消耗能量。" ) );
                return false;
            }
            if( sp.is_valid_target( spell_target::none ) || ( centered && sp.range( viewer ) <= 0 ) ) {
                return begin_cast( sp, std::nullopt );
            }
            return sp.is_valid_target( viewer, tile ) && begin_cast( sp, tile );
        }
        if( obj.has_member( "glide" ) ) {
            if( !authority || token || !obj.get_bool( "glide" ) || cell.remembered ||
                cell.chassis || !cell.vehicle.empty() || cell.first != "t_open_air" ||
                here.ter( tile ).id().str() != cell.first || here.has_furn( tile ) ||
                !guest_sees_tile( viewer, target ) ) {
                return false;
            }
            return authority->guest_glide( viewer, here, target );
        }
        if( obj.get_bool( "approach_vehicle", false ) ) {
            const bool boarding = obj.has_member( "seat" );
            const auto part = boarding ? obj.get_member( "seat" ).get_uint64() : cell.door_part;
            const auto id = boarding ? obj.get_member( "chassis" ).get_uint64() : cell.chassis;
            const int hatch = obj.get_int( "hatch", 0 );
            if( !authority || token || !id || !part || id != cell.chassis || cell.exit_seat ||
                viewer.in_vehicle || viewer.controlling_vehicle || viewer.is_underwater() ||
                viewer.get_grab_type() != object_type::NONE || viewer.is_hauling() ||
                square_dist( target, viewer.pos_abs() ) <= 1 || !visible( viewer, tile ) ||
                ( boarding ? hatch != 0 || part != cell.seat :
                  ( hatch != 3 && hatch != 4 ) || hatch != cell.door ) ) {
                return false;
            }
            if( boarding ) {
                return authority->guest_board( viewer, here, target, id, part );
            }
            // Never retain a map pointer, part index or the peer's mutable view across ticks.
            const auto valid = [id, part, hatch]( avatar &actor, map &area, const tripoint_bub_ms &p ) {
                const auto vp = area.veh_at( p );
                if( !vp || actor.in_vehicle || actor.is_mounted() || actor.is_hauling() ||
                    actor.get_grab_type() != object_type::NONE || vp->vehicle().realtime_entity_id != id ||
                    !realtime::vehicle_stationary_for_work( vp->vehicle() ) ||
                    vp->vehicle().part( vp->part_index() ).is_fake ) {
                    return false;
                }
                auto &car = vp->vehicle();
                const int index = hatch == 3 ? car.next_part_to_open( vp->part_index(), true ) :
                                  car.next_part_to_close( vp->part_index(), true );
                return index >= 0 && car.part( index ).realtime_part_id == part;
            };
            const auto start = [id, part, hatch]( avatar &actor, map &area, const tripoint_bub_ms &p ) {
                const auto vp = area.veh_at( p );
                if( !vp || vp->vehicle().realtime_entity_id != id ) {
                    return false;
                }
                peer_tile offer;
                offer.chassis = id;
                offer.door_part = part;
                offer.door = hatch;
                return offer.operate_vehicle_door( actor, area, *vp );
            };
            return authority->guest_approach_tile( viewer, here, target, start, 0, {}, valid );
        }
        if( obj.has_member( "hatch" ) ) {
            if( token || cell.remembered || ( cell.door != 3 && cell.door != 4 ) ||
                cell.door != obj.get_int( "hatch" ) || square_dist( target, viewer.pos_abs() ) > 1 ||
                !visible( viewer, tile ) ) {
                return false;
            }
            const auto vp = here.veh_at( tile );
            return vp && cell.operate_vehicle_door( viewer, here, *vp );
        }
        if( obj.has_member( "seat" ) ) {
            const auto part = obj.get_member( "seat" ).get_uint64();
            const auto vehicle_id = obj.get_member( "chassis" ).get_uint64();
            if( !part || !vehicle_id || token || cell.remembered || part != cell.seat ||
                cell.chassis != vehicle_id || viewer.controlling_vehicle ||
                viewer.in_vehicle != cell.exit_seat || viewer.is_hauling() || viewer.is_underwater() ||
                viewer.get_grab_type() != object_type::NONE || square_dist( target, viewer.pos_abs() ) > 1 ||
                !visible( viewer, tile ) ) {
                return false;
            }
            if( cell.exit_seat ) {
                auto *car = realtime::passenger_vehicle( here, viewer );
                if( !car || car->realtime_entity_id != vehicle_id ||
                    !realtime::passenger_exit_clear( here, viewer, *car, tile ) ) {
                    return false;
                }
                const int seat = realtime::passenger_seat( *car, viewer );
                if( seat < 0 || car->part( seat ).realtime_part_id != part ) {
                    return false;
                }
                here.unboard_passenger( viewer, viewer.pos_bub( here ) );
                realtime::place_disembarked_rider( here, viewer, *car, tile );
                return true;
            }
            const auto seat = here.veh_at( tile ).part_with_feature( VPFLAG_BOARDABLE, true );
            return seat && seat->vehicle().realtime_entity_id == vehicle_id &&
                   seat->part().realtime_part_id == part &&
                   realtime::board_realtime_passenger( here, viewer, seat->vehicle(), tile );
        }
        if( obj.has_member( "walk" ) ) {
            if( !walk || !obj.get_bool( "walk" ) || token || obj.has_member( "controls" ) ||
                obj.has_member( "stairs" ) || obj.has_member( "sleep" ) ||
                !guest_sees_tile( viewer, target ) || target == viewer.pos_abs() ||
                here.ter( tile ).id().str() != cell.first ||
                ( here.has_furn( tile ) ? here.furn( tile ).id().str() : "" ) != cell.second ) {
                return false;
            }
            *walk = target;
            return true;
        }
        if( obj.has_member( "controls" ) ) {
            const auto chassis = obj.get_member( "controls" ).get_uint64();
            const auto part = here.veh_at( tile );
            if( !chassis || token || chassis != cell.controls || !part || cell.remembered ||
                part->vehicle().realtime_entity_id != chassis || !visible( viewer, tile ) ||
                square_dist( viewer.pos_abs(), target ) > 1 || viewer.is_hauling() || viewer.is_underwater() ||
                viewer.get_grab_type() != object_type::NONE ||
                viewer.in_vehicle ) {
                return false;
            }
            return realtime::interact_with_vehicle_controls( viewer, here, target );
        }
        if( obj.has_member( "farm_zone" ) || obj.has_member( "loot_zone" ) ||
            obj.has_member( "work_zone" ) ) {
            const bool farm = obj.get_bool( "farm_zone", false );
            const int loot = obj.get_int( "loot_zone", 0 );
            const int work = obj.get_int( "work_zone", 0 );
            if( farm + ( loot != 0 ) + ( work != 0 ) != 1 || loot < 0 || loot > 5 ||
                work < 0 || work > 9 || viewer.in_vehicle ||
                token || cell.remembered || target != viewer.pos_abs() ||
                viewer.is_underwater() || viewer.is_mounted() || viewer.is_hauling() || viewer.has_destination() ||
                viewer.get_grab_type() != object_type::NONE || !get_creature_tracker().continuous_projection() ||
                &viewer == &get_avatar() || here.ter( tile ).id().str() != cell.first ) {
                return false;
            }
            if( farm ) {
                viewer.assign_activity( activity_id( "ACT_MULTIPLE_FARM" ) );
            } else if( work >= 6 ) {
                static const activity_id jobs[] = {
                    activity_id( "ACT_MULTIPLE_MINE" ), activity_id( "ACT_MULTIPLE_CHOP_TREES" ),
                    activity_id( "ACT_MULTIPLE_CHOP_PLANKS" ), activity_id( "ACT_MULTIPLE_FISH" )
                };
                player_activity job( jobs[work - 6] );
                job.str_values = { "realtime_auto_zone" };
                viewer.assign_activity( job );
            } else if( work == 4 || work == 5 ) {
                viewer.assign_activity( activity_id( work == 4 ? "ACT_VEHICLE_REPAIR" :
                                                      "ACT_VEHICLE_DECONSTRUCTION" ) );
            } else if( work == 3 ) {
                viewer.assign_activity( activity_id( "ACT_MULTIPLE_BUTCHER" ) );
            } else if( work ) {
                viewer.assign_activity( activity_id( work == 1 ? "ACT_MULTIPLE_CONSTRUCTION" :
                                                      "ACT_MULTIPLE_DIS" ) );
            } else if( loot == 4 || loot == 5 ) {
                player_activity sort( activity_id( "ACT_MOVE_LOOT" ) );
                sort.str_values = { loot == 4 ? "static" : "personal" };
                viewer.assign_activity( sort );
            } else if( loot == 2 ) {
                viewer.assign_activity( unload_loot_activity_actor() );
            } else {
                viewer.assign_activity( activity_id( loot == 1 ? "ACT_MOVE_LOOT" : "ACT_TIDY_UP" ) );
            }
            return !!viewer.activity;
        }
        if( obj.has_member( "wait" ) || obj.has_member( "sleep" ) ) {
            const int wait = obj.get_int( "wait", 0 );
            const bool sleep = obj.get_bool( "sleep", false );
            if( ( sleep == ( wait != 0 ) ) || token || target != viewer.pos_abs() || cell.remembered ||
                viewer.is_underwater() || viewer.is_hauling() || viewer.controlling_vehicle ||
                viewer.get_grab_type() != object_type::NONE || here.ter( tile ).id().str() != cell.first ||
                ( here.has_furn( tile ) ? here.furn( tile ).id().str() : "" ) != cell.second ) {
                return false;
            }
            if( sleep ) {
                viewer.try_to_sleep( 24_hours );
                return true;
            }
            if( wait == 1 ) {
                viewer.assign_activity( activity_id( "ACT_WAIT" ), to_moves<int>( 5_minutes ), 0 );
            } else if( wait == 2 && viewer.get_stamina() < viewer.get_stamina_max() ) {
                viewer.assign_activity( wait_stamina_activity_actor() );
            } else if( wait == 3 && ( viewer.posz() >= 0 || viewer.has_watch() ) ) {
                player_activity job( activity_id( "ACT_WAIT_WEATHER" ), calendar::INDEFINITELY_LONG, 0 );
                job.str_values = { get_weather().weather_id.str() };
                viewer.assign_activity( job );
            } else {
                return false;
            }
            return !!viewer.activity;
        }
        if( obj.has_member( "disarm" ) ) {
            const auto &hazard = here.tr_at( tile );
            if( !authority || token || cell.remembered || cell.trap_id.empty() ||
                obj.get_string( "disarm" ) != cell.trap_id || hazard.loadid.id().str() != cell.trap_id ||
                viewer.is_blind() || viewer.is_mounted() || viewer.activity || viewer.in_vehicle ||
                square_dist( viewer.pos_abs(), target ) > 1 || !guest_sees_tile( viewer, target ) ||
                !hazard.can_see( tile, viewer ) || hazard.can_not_be_disarmed() ) {
                return false;
            }
            hazard.examine( viewer, tile, true );
            return true;
        }
        if( obj.has_member( "vault" ) ) {
            return authority && obj.get_bool( "vault" ) && !token && cell.offers_vault() &&
                   here.ter( tile ).id().str() == cell.first &&
                   ( here.has_furn( tile ) ? here.furn( tile ).id().str() : "" ) == cell.second &&
                   guest_sees_tile( viewer, target ) && authority->guest_vault( viewer, target );
        }
        if( obj.has_member( "stairs" ) ) {
            const int direction = obj.get_int( "stairs" );
            const bool returning = direction == 1 && cell.climb_back && target == viewer.pos_abs() &&
                                   !viewer.is_blind() && realtime::broken_stair_landing( here, tile );
            if( !stairs || token || ( direction != 1 && direction != -1 ) ||
                cell.remembered || here.ter( tile ).id().str() != cell.first ||
                ( obj.get_bool( "pipe", false ) ?
                  ( viewer.is_blind() || realtime::pipe_direction( cell.first ) != direction ||
                    !here.has_flag( ter_furn_flag::TFLAG_CLIMBABLE, tile ) ) :
                  !returning && !here.has_flag( direction > 0 ? ter_furn_flag::TFLAG_GOES_UP :
                                                ter_furn_flag::TFLAG_GOES_DOWN, tile ) ) ) {
                return false;
            }
            if( target != viewer.pos_abs() ) {
                if( !walk || viewer.is_blind() || viewer.is_underwater() ||
                    ( viewer.is_hauling() && square_dist( target, viewer.pos_abs() ) != 1 ) ||
                    ( here.has_furn( tile ) ? here.furn( tile ).id().str() : "" ) != cell.second ||
                    !visible( viewer, tile ) || here.veh_at( tile ) || here.dangerous_field_at( tile ) ) {
                    return false;
                }
                *walk = target;
            }
            *stairs = direction;
            return true;
        }
        if( obj.has_member( "haul" ) ) {
            const bool start = obj.get_bool( "haul" );
            if( token || target != viewer.pos_abs() || start == viewer.is_hauling() ||
                &viewer == &get_avatar() || !get_creature_tracker().continuous_projection() ) {
                return false;
            }
            if( !start ) {
                viewer.stop_hauling();
                return true;
            }
            if( cell.remembered || cell.stack_ids.empty() || viewer.is_underwater() ||
                viewer.get_grab_type() != object_type::NONE || !visible( viewer, tile ) ||
                !here.accessible_items( tile ) || !here.sees_some_items( tile, viewer ) ) {
                return false;
            }
            const auto stack = here.i_at( tile );
            if( stack.size() != cell.stack_ids.size() ) {
                return false;
            }
            size_t index = 0;
            for( const item &object : stack ) {
                if( !object.realtime_item_id || object.realtime_item_id != cell.stack_ids[index++] ) {
                    return false;
                }
            }
            const auto items = here.get_haulable_items( tile );
            if( items.empty() || std::any_of( items.begin(), items.end(), [&]( const item_location &it ) {
                return !it || !it->is_owned_by( viewer, true ) || !it->made_of_from_type( phase_id::SOLID ) ||
                       ( it->is_corpse() && realtime::corpse_in_use( *it ) );
            } ) ) {
                return false;
            }
            viewer.start_hauling( items );
            return viewer.is_hauling();
        }
        if( obj.has_member( "smash" ) || obj.get_bool( "grab", false ) ) {
            const bool grab = obj.get_bool( "grab", false );
            const int mode = obj.get_int( "smash", 0 );
            const bool approach = obj.get_bool( "approach_work", false );
            if( grab && cell.cart ) {
                const auto vp = here.veh_at( tile );
                if( !vp || token || approach || viewer.in_vehicle || viewer.is_underwater() ||
                    viewer.is_hauling() || square_dist( target, viewer.pos_abs() ) != 1 ||
                    !visible( viewer, tile ) || !here.sees( viewer.pos_bub( here ), tile, 2 ) ||
                    &viewer == &get_avatar() || !get_creature_tracker().continuous_projection() ||
                    cell.cart != vp->vehicle().realtime_entity_id || !realtime::hand_cart( vp->vehicle() ) ||
                    !vp->vehicle().is_owned_by( viewer, true ) ) {
                    return false;
                }
                if( viewer.get_grab_type() == object_type::VEHICLE ) {
                    viewer.grab( object_type::NONE );
                    return true;
                }
                if( viewer.get_grab_type() != object_type::NONE ) {
                    return false;
                }
                viewer.grab( object_type::VEHICLE, target - viewer.pos_abs() );
                return true;
            }
            if( ( grab ? obj.has_member( "smash" ) : mode != 1 && mode != 2 ) ||
                token || cell.remembered || cell.chassis || !cell.vehicle.empty() || here.veh_at( tile ) ||
                obj.has_member( "field_tool" ) || obj.has_member( "site" ) ||
                viewer.is_underwater() || viewer.is_hauling() || &viewer == &get_avatar() ||
                !visible( viewer, tile ) || here.ter( tile ).id().str() != cell.first ||
                ( here.has_furn( tile ) ? here.furn( tile ).id().str() : "" ) != cell.second ||
                ( ( approach || !grab ) && viewer.get_grab_type() != object_type::NONE ) ) {
                return false;
            }
            if( !approach || square_dist( target, viewer.pos_abs() ) <= 1 ) {
                return grab ? grab_tile_furniture( viewer, here, tile ) :
                       realtime::start_object_bash( viewer, here, get_creature_tracker(), tile, mode == 2 );
            }
            if( !authority || !get_creature_tracker().continuous_projection() ||
                ( grab ? !here.has_furn( tile ) || !here.furn( tile )->is_movable() :
                  !here.is_bashable_ter_furn( tile ) ) ) {
                return false;
            }
            // The route binds terrain and furniture. Bind the hand separately:
            // a lost tool must not turn a requested smash into a bare-handed one.
            auto held = viewer.get_wielded_item();
            const auto tool = !grab && held ? held->get_safe_reference() : safe_reference<item>();
            const auto start = [grab, mode, tool, had_tool = bool( tool )](
            avatar &actor, map &area, const tripoint_bub_ms &p ) {
                if( actor.get_grab_type() != object_type::NONE || actor.is_hauling() ||
                    actor.is_underwater() || actor.activity || realtime::guest_at( area.get_abs( p ) ) ) {
                    return false;
                }
                if( grab ) {
                    return grab_tile_furniture( actor, area, p );
                }
                const auto current = actor.get_wielded_item();
                if( had_tool ? !tool || !current || current.get_item() != tool.get() : !!current ) {
                    return false;
                }
                return realtime::start_object_bash( actor, area, get_creature_tracker(), p, mode == 2 );
            };
            return authority->guest_approach_tile( viewer, here, target, start );
        }
        if( obj.has_member( "atm" ) ) {
            const auto row = obj.get_array( "atm" );
            if( token || row.size() != 2 || !atm || !atm_revision ||
                obj.get_member( "version" ).get_uint64() < atm_revision ||
                &viewer == &get_avatar() || viewer.is_underwater() || viewer.is_hauling() ||
                !get_creature_tracker().continuous_projection() || !visible( viewer, tile ) ||
                !realtime::can_reach_door( viewer, here, target ) ||
                here.ter( tile ).id().str() != cell.first ||
                ( here.has_furn( tile ) ? here.furn( tile ).id().str() : "" ) != cell.second ||
                !( realtime::atm_inventory( viewer ) == *atm ) ) {
                return false;
            }
            using action = realtime::atm_action;
            const auto op = static_cast<action>( row.get_int( 0 ) );
            const int cents = row.get_int( 1 );
            const bool transfer = op == action::deposit || op == action::withdraw;
            if( op < action::purchase || op > action::consolidate || ( transfer ? cents <= 0 : cents != 0 ) ) {
                return false;
            }
            return realtime::start_atm( viewer, here, target, op, cents );
        }
        if( obj.has_member( "workout" ) ) {
            const auto choice = obj.get_array( "workout" );
            const bool approach = obj.get_bool( "approach_work", false );
            if( choice.size() != 2 || token || cell.remembered || viewer.is_hauling() ||
                viewer.is_underwater() || viewer.is_mounted() || viewer.get_grab_type() != object_type::NONE ||
                &viewer == &get_avatar() || !get_creature_tracker().continuous_projection() ||
                !visible( viewer, tile ) || here.veh_at( tile ) ||
                here.ter( tile ).id().str() != cell.first ||
                ( here.has_furn( tile ) ? here.furn( tile ).id().str() : "" ) != cell.second ||
                ( ( approach || target != viewer.pos_abs() ) &&
                  !here.furn( tile )->has_examine( iexamine::workout ) ) ) {
                return false;
            }
            const int intensity = choice.get_int( 0 );
            const int seconds = choice.get_int( 1 );
            if( !fp3d_workout::valid_choice( intensity, seconds ) ) {
                return false;
            }
            const auto start = [intensity, seconds]( avatar &actor, map &area, const tripoint_bub_ms &p ) {
                if( actor.activity || actor.is_hauling() || actor.get_grab_type() != object_type::NONE ||
                    actor.is_underwater() || actor.in_vehicle || actor.is_mounted() ||
                    !realtime::can_reach_door( actor, area, area.get_abs( p ) ) ) {
                    return false;
                }
                player_activity workout{ workout_activity_actor( p ) };
                workout.placement = area.get_abs( p );
                workout.str_values = { "peer_workout_choice" };
                workout.values = { intensity, seconds };
                actor.assign_activity( workout );
                return actor.activity.get_str_value( 0 ) == "realtime_workout";
            };
            if( approach && square_dist( target, viewer.pos_abs() ) > 1 ) {
                return authority && authority->guest_approach_tile( viewer, here, target, start );
            }
            return start( viewer, here, tile );
        }
        if( obj.has_member( "approach_pickup" ) || obj.has_member( "pulp_nearby" ) ) {
            const bool pulp = obj.get_bool( "pulp_nearby", false );
            const bool corpse_menu = pulp || obj.get_bool( "corpse_menu", false );
            if( ( !pulp && !obj.get_bool( "approach_pickup", false ) ) ||
                !authority || token || cell.remembered ||
                ( corpse_menu ? !cell.shows_corpse() : square_dist( target, viewer.pos_abs() ) <= 1 ) ||
                !guest_sees_tile( viewer, target ) ||
                here.ter( tile ).id().str() != cell.first ||
                ( here.has_furn( tile ) ? here.furn( tile ).id().str() : "" ) != cell.second ) {
                return false;
            }
            if( !corpse_menu && cell.cargo && cell.cargo_part && cell.chassis ) {
                const auto vp = here.veh_at( tile );
                const auto hold = vp.cargo();
                if( !hold || hold->vehicle().realtime_entity_id != cell.chassis ||
                    hold->part().realtime_part_id != cell.cargo_part ) {
                    return false;
                }
                const auto valid = [site = fp3d_inventory::pickup_site( here, tile ), id = cell.chassis](
                avatar &actor, map &area, const tripoint_bub_ms &p ) {
                    const auto current = area.veh_at( p );
                    const auto bay = current.cargo();
                    return bay && !actor.in_vehicle && !actor.is_mounted() && !actor.is_hauling() &&
                           actor.get_grab_type() == object_type::NONE &&
                           !current->vehicle().part( current->part_index() ).is_fake &&
                           bay->vehicle().realtime_entity_id == id && !bay->part().is_cleaner_on() &&
                           !bay->items().empty() && realtime::vehicle_stationary_for_work( bay->vehicle() ) &&
                           site.matches( area );
                };
                return authority->guest_approach_tile( viewer, here, target, {}, seq, {}, valid );
            }
            if( !corpse_menu && cell.item.empty() && offers_empty_storage( cell ) ) {
                // The trip binds the absolute tile, terrain, furniture and storage revision.
                // Do not send any contents until the player actually reaches the fixture.
                const auto valid = []( avatar &actor, map &area, const tripoint_bub_ms &p ) {
                    return !area.veh_at( p ) && !actor.in_vehicle && !actor.is_mounted() &&
                           !actor.is_hauling() && actor.get_grab_type() == object_type::NONE &&
                           area.accessible_items( p ) && realtime::fixed_pickup_storage( area, p ) &&
                           ( square_dist( actor.pos_bub( area ), p ) > 1 ||
                             area.could_see_items( p, actor ) );
                };
                return authority->guest_approach_tile( viewer, here, target, {}, seq, {}, valid );
            }
            if( !corpse_menu && cell.sprite_vehicle && cell.visible_top && !cell.cargo ) {
                // A parked seat or an empty trunk can cover a separate ground stack.
                // Bind both identities, never substitute cargo for the selected object.
                const auto valid = [id = cell.sprite_vehicle, top = cell.visible_top](
                avatar &actor, map &area, const tripoint_bub_ms &p ) {
                    const auto vp = area.veh_at( p );
                    const auto field = area.field_at( p ).displayed_field_type();
                    return vp && vp->vehicle().realtime_entity_id == id &&
                           realtime::vehicle_stationary_for_work( vp->vehicle() ) &&
                           !actor.in_vehicle && !actor.is_mounted() && !actor.is_hauling() &&
                           actor.get_grab_type() == object_type::NONE && top &&
                           ( !field || field->display_items ) && area.accessible_items( p ) &&
                           area.sees_some_items( p, actor ) && &*std::prev( area.i_at( p ).end() ) == top.get();
                };
                return authority->guest_approach_tile( viewer, here, target, {}, seq, {}, valid );
            }
            if( cell.item.empty() || !cell.visible_top || cell.chassis || !cell.vehicle.empty() ) {
                return false;
            }
            if( pulp ) {
                return authority->guest_approach_tile( viewer, here, target, fp3d_interaction::pulp_nearby,
                                                       0, cell.visible_top, {}, true );
            }
            return authority->guest_approach_tile( viewer, here, target, {}, seq, cell.visible_top,
                                                   {}, corpse_menu );
        }
        std::optional<bool> opening;
        if( obj.has_member( "approach_door" ) ) {
            const int operation = obj.get_int( "approach_door" );
            if( !authority || token || cell.remembered ||
                ( cell.door != operation && !( operation == 2 && offers_curtain_close( cell ) ) ) ||
                ( operation != 1 && operation != 2 ) || !guest_sees_tile( viewer, target ) ||
                here.ter( tile ).id().str() != cell.first ||
                ( here.has_furn( tile ) ? here.furn( tile ).id().str() : "" ) != cell.second ) {
                return false;
            }
            opening = operation == 1;
            if( square_dist( target, viewer.pos_abs() ) > 1 ) {
                return authority->guest_approach_tile( viewer, here, target,
                [opening]( avatar &body, map &area, const tripoint_bub_ms &pos ) {
                    realtime::start_door_interaction( body, area, area.get_abs( pos ), opening );
                    if( body.activity.id() != realtime::door_activity_id() ) {
                        return false;
                    }
                    body.activity.do_turn( body, false );
                    return true;
                } );
            }
        }
        const bool site = obj.get_bool( "site", false );
        const auto field_tool = obj.get_string( "field_tool", "" );
        const bool approach = obj.get_bool( "approach_work", false );
        if( !visible( viewer, tile ) || here.ter( tile ).id().str() != cell.first ||
            ( here.has_furn( tile ) ? here.furn( tile ).id().str() : "" ) != cell.second ) {
            obj.allow_omitted_members();
            return false;
        }
        std::optional<item_location> tinder;
        if( obj.has_member( "tinder" ) ) {
            const auto id = obj.get_member( "tinder" ).get_uint64();
            const auto row = std::find_if( fire_tinder.begin(), fire_tinder.end(), [&]( const auto &entry ) {
                return entry.first == id;
            } );
            const itype_id type( field_tool );
            if( !id || row == fire_tinder.end() || !type.is_valid() || !type->has_flag( flag_REQUIRES_TINDER ) ||
                field_operation( cell, type ) != field_job::fire || site || token ) {
                obj.allow_omitted_members();
                return false;
            }
            for( const auto &loc : viewer.all_items_loc() ) {
                if( loc && loc->realtime_item_id == id && loc->typeId().str() == row->second &&
                    usable_tinder( loc, viewer ) ) {
                    tinder = loc;
                    break;
                }
            }
            if( !tinder ) {
                obj.allow_omitted_members();
                return false;
            }
        }
        if( approach ) {
            const int direction = obj.get_int( "fall", 0 );
            if( token || site != field_tool.empty() || !authority || obj.has_member( "grab" ) ||
                cell.chassis || !cell.vehicle.empty() || !get_creature_tracker().continuous_projection() ||
                ( !site && !std::binary_search( field_tools.begin(), field_tools.end(), field_tool ) ) ) {
                return false;
            }
            if( square_dist( target, viewer.pos_abs() ) > 1 ) {
                auto start = bind_tile_work( viewer, here, tile, cell, field_tool, direction, tinder );
                return start && authority->guest_approach_tile( viewer, here, target, std::move( start ) );
            }
        }
        if( !realtime::can_reach_door( viewer, here, target ) ) {
            return false;
        }
        if( !field_tool.empty() ) {
            return !token && !site && std::binary_search( field_tools.begin(), field_tools.end(), field_tool ) &&
                   start_field_job( viewer, here, tile, cell, itype_id( field_tool ),
                                    obj.get_int( "fall", 0 ), nullptr, tinder );
        }
        if( site ) {
            return !token && start_site_work( viewer, here, tile, cell );
        }
        if( !token ) {
            if( !cell.door ) {
                return false;
            }
            realtime::start_door_interaction( viewer, here, target, opening );
            if( viewer.activity.id() != realtime::door_activity_id() ) {
                return false;
            }
            viewer.activity.do_turn( viewer, false );
            return here.ter( tile ).id().str() != cell.first ||
                   ( here.has_furn( tile ) ? here.furn( tile ).id().str() : "" ) != cell.second;
        }
        const auto ref = objects.find( token );
        if( cell.token != token || ref == objects.end() || !ref->second || !here.accessible_items( tile ) ||
            !here.sees_some_items( tile, viewer ) ) {
            return false;
        }
        auto stack = here.i_at( tile );
        if( stack.empty() || &*std::prev( stack.end() ) != ref->second.get() ) {
            return false;
        }
        if( !cell.stack_ids.empty() ) {
            if( stack.size() != cell.stack_ids.size() ) {
                return false;
            }
            size_t i = 0;
            for( const auto &object : stack ) {
                if( object.realtime_item_id != cell.stack_ids[i] ||
                    object.count() != ( cell.pile.empty() ? 1 : cell.pile[i].second ) ) {
                    return false;
                }
                ++i;
            }
        }
        for( item &candidate : stack ) {
            if( &candidate != ref->second.get() ) {
                continue;
            }
            if( fp3d_snapshot::item_sprite_id( candidate ) != cell.item || candidate.made_of( phase_id::LIQUID ) ||
                !candidate.is_owned_by( viewer, true ) || !viewer.can_pickWeight( candidate ) ||
                !viewer.try_add( candidate ) ) {
                return false;
            }
            here.i_rem( tile, &candidate );
            objects.erase( ref );
            return true;
        }
    } catch( const std::exception & ) {
        return false;
    }
    return false;
}

// Native connection bits are S,E,W,N. Furniture alignment uses N,E,S,W.
static constexpr std::array<std::pair<int, int>, 4> peer_offsets{ {
        { 0, 1 }, { 1, 0 }, { -1, 0 }, { 0, -1 }
    } };

static void connect_peer_cell( const visible_map &cells, const std::pair<int, int> &pos,
                               peer_tile &cell )
{
    const ter_str_id tid( cell.first );
    const furn_str_id fid( cell.second );
    const ter_t *ter = tid.is_valid() ? &tid.obj() : nullptr;
    const furn_t *furn = !cell.second.empty() && fid.is_valid() ? &fid.obj() : nullptr;
    const auto has = []( const ter_t *t, const furn_t *f, ter_furn_flag flag ) {
        return ( t && t->has_flag( flag ) ) || ( f && f->has_flag( flag ) );
    };
    const bool grouped = furn && furn->connect_to_groups.any();
    const bool align = furn && !grouped && has( ter, furn, ter_furn_flag::TFLAG_ALIGN_WORKBENCH );
    const bool self = !align && !has( ter, furn, ter_furn_flag::TFLAG_NO_SELF_CONNECT );
    int walls = 0;
    int benches = 0;
    int terrain_targets = ter && ter->rotate_to_groups.any() ? 0 : CHAR_MAX;
    int furniture_targets = furn && furn->rotate_to_groups.any() ? 0 : CHAR_MAX;
    cell.terrain_connections = 0;
    cell.furniture_connections = 0;
    for( size_t i = 0; i < peer_offsets.size(); ++i ) {
        const auto [dx, dy] = peer_offsets[i];
        const auto it = cells.find( { pos.first + dx, pos.second + dy } );
        if( it == cells.end() ) {
            continue;
        }
        const auto &other = it->second;
        const int bit = 1 << i;
        const ter_str_id neighbour( other.first );
        const ter_t *t = neighbour.is_valid() ? &neighbour.obj() : nullptr;
        if( ter && ter->connect_to_groups.any() ? t && t->in_connect_groups( ter->connect_to_groups ) :
            other.first == cell.first ) {
            cell.terrain_connections |= bit;
        }
        if( t && ter && t->in_connect_groups( ter->rotate_to_groups ) ) {
            terrain_targets |= bit;
        }
        if( !furn ) {
            continue;
        }
        const furn_str_id adjacent( other.second );
        const furn_t *f = !other.second.empty() && adjacent.is_valid() ? &adjacent.obj() : nullptr;
        if( grouped ? f && f->in_connect_groups( furn->connect_to_groups ) :
            self && other.second == cell.second ) {
            cell.furniture_connections |= bit;
        }
        if( ( t && t->in_connect_groups( furn->rotate_to_groups ) ) ||
            ( f && f->in_connect_groups( furn->rotate_to_groups ) ) ) {
            furniture_targets |= bit;
        }
        if( !grouped ) {
            static constexpr std::array<int, 4> alignment_bits{ 4, 2, 8, 1 };
            if( align && f && f->workbench ) {
                benches |= alignment_bits[i];
            }
            if( has( t, f, ter_furn_flag::TFLAG_WALL ) || has( t, f, ter_furn_flag::TFLAG_WINDOW ) ||
                has( t, f, ter_furn_flag::TFLAG_DOOR ) ) {
                walls |= alignment_bits[i];
            }
        }
    }
    int rotation = 0;
    int subtile = 0;
    cata_tiles::get_rotation_and_subtile( cell.terrain_connections, terrain_targets, rotation, subtile );
    cell.terrain_rotation = rotation;
    if( furn ) {
        cata_tiles::get_rotation_and_subtile( cell.furniture_connections, furniture_targets, rotation, subtile );
        if( !grouped && !cell.furniture_connections &&
            ( furniture_targets == 0 || furniture_targets == CHAR_MAX ) ) {
            rotation = cata_tiles::furniture_alignment( benches ? benches : walls, benches != 0,
                       furn->rotate_to_groups.any() );
        }
        cell.furniture_rotation = rotation;
    }
}

int peer_map::overlay_connections( const std::pair<int, int> &pos, const std::string &id,
                                   bool field ) const
{
    int mask = 0;
    for( size_t i = 0; i < peer_offsets.size(); ++i ) {
        const auto [dx, dy] = peer_offsets[i];
        const auto it = cells.find( { pos.first + dx, pos.second + dy } );
        if( it == cells.end() || it->second.remembered ) {
            continue;
        }
        const auto &other = it->second;
        if( field ? other.field_id == id || std::any_of( other.other_fields.begin(),
            other.other_fields.end(), [&]( const auto &entry ) { return entry.first == id; } ) :
            other.trap_id == id ) {
            mask |= 1 << i;
        }
    }
    return mask;
}

bool peer_map::apply( const std::string &payload, bool full )
{
    const scoped_crash_stage stage( "guest receiving map (z)", 0, 0, z );
    try {
        const auto obj = json_loader::from_string( payload ).get_object();
        // Network snapshots may have optional extensions or be rejected
        // before reaching them. Keep validation below, but never turn an
        // unread extension into a blocking content-authoring dialog.
        obj.allow_omitted_members();
        const auto base = obj.get_member( "base" ).get_uint64();
        const auto revision = obj.get_member( "version" ).get_uint64();
        const auto observed_tick = obj.has_member( "vehicle_tick" ) ?
                                   obj.get_member( "vehicle_tick" ).get_uint64() : 0;
        const auto level = obj.get_int( "z" );
        const auto rows = obj.get_array( "cells" );
        const bool inside = obj.get_bool( "peek_inside", false );
        const auto peek = obj.has_member( "peek" ) ? obj.get_member( "peek" ).get_uint64() : 0;
        if( observed_tick && observed_tick < vehicle_tick ) {
            return false;
        }
        if( rows.size() > 2 * max_tiles || !revision || level < -32 || level > 32 ||
            ( full ? base != 0 : ( !version || base != version || revision != base + 1 || level != z ) ) ) {
            return false;
        }
        // Storeys arrive as replacements. A vehicle-only delta carries
        // neither these cells nor a new local ground sprite list.
        const bool has_storeys = obj.has_member( "storeys" );
        peer_storeys vertical;
        if( has_storeys && !read_storeys( obj.get_array( "storeys" ), level, vertical ) ) {
            return false;
        }
        if( obj.has_member( "storey_turns" ) ) {
            const auto turns = obj.get_array( "storey_turns" );
            if( !has_storeys || turns.size() > vertical.size() ) { return false; }
            for( const JsonArray row : turns ) {
                if( row.size() != 4 ) { return false; }
                const auto it = vertical.find( tripoint_abs_ms( row.get_int( 0 ), row.get_int( 1 ), row.get_int( 2 ) ) );
                const int turn = row.get_int( 3 );
                if( it == vertical.end() || it->second.remembered || it->second.furniture.empty() ||
                    it->second.furniture_turns || turn < 1 || turn > 3 ) { return false; }
                it->second.furniture_turns = turn;
            }
        }
        bool terrain_changed = full || has_storeys || rows.size() != 0;
        const bool has_sightings = obj.has_member( "sightings" );
        auto observed = !full && has_sightings ? sightings : fp3d_map::sightings{};
        if( has_sightings ) {
            const auto changes = obj.get_array( "sightings" );
            if( changes.size() > 2 * max_tiles ) {
                return false;
            }
            for( const JsonArray change : changes ) {
                if( change.size() != 3 || !valid_coordinate( change.get_int( 0 ) ) ||
                    !valid_coordinate( change.get_int( 1 ) ) ) {
                    return false;
                }
                const tripoint_abs_omt p( change.get_int( 0 ), change.get_int( 1 ), level );
                const int flags = change.get_int( 2 );
                if( flags == 0 && !full ) {
                    observed.erase( p );
                } else if( flags > 0 && flags <= 6 && flags != 3 ) {
                    observed[p] = flags;
                } else {
                    return false;
                }
            }
            if( observed.size() > max_tiles ) {
                return false;
            }
        }
        // Most movement packets replace only a thin strip of the map. Keep
        // the original nodes for those keys until the whole packet validates,
        // instead of cloning every string, item and surface on every delta.
        // Large updates still use the independent replacement map.
        const bool sparse = !full && rows.size() * 5 < cells.size();
        visible_map scratch;
        if( !full && !sparse ) {
            scratch = cells;
        }
        visible_map &next = sparse ? cells : scratch;
        visible_map original;
        std::set<visible_map::key_type> touched;
        struct light_undo {
            peer_tile *cell;
            lit_level light;
            int pixel;
            bool covered;
        };
        std::vector<light_undo> lighting_undo;
        const auto save_light = [&]( peer_tile &cell ) {
            if( sparse ) {
                lighting_undo.push_back( { &cell, cell.light, cell.pixel_light, cell.covered } );
            }
        };
        on_out_of_scope rollback( [&]() {
            // Lighting arrives after all cell erases. Reverse order also
            // restores repeated writes to the same cell on a malformed delta.
            for( auto it = lighting_undo.rbegin(); it != lighting_undo.rend(); ++it ) {
                it->cell->light = it->light;
                it->cell->pixel_light = it->pixel;
                it->cell->covered = it->covered;
            }
            for( const auto &key : touched ) {
                cells.erase( key );
            }
            cells.merge( original );
        } );
        std::vector<std::pair<int, int>> grid_updates;
        std::vector<std::pair<int, int>> terrain_changes;
        for( const JsonArray row : rows ) {
            if( ( row.size() < 13 || row.size() > 18 ) && row.size() != 10 && row.size() != 7 &&
                row.size() != 4 &&
                ( full || row.size() != 2 ) ) {
                return false;
            }
            const auto pos = std::make_pair( row.get_int( 0 ), row.get_int( 1 ) );
            if( !valid_coordinate( pos.first ) || !valid_coordinate( pos.second ) ) {
                return false;
            }
            if( !full ) {
                terrain_changes.push_back( pos );
            }
            if( sparse && touched.insert( pos ).second ) {
                auto old = next.extract( pos );
                if( !old.empty() ) {
                    const auto saved = original.insert( std::move( old ) ).position;
                    if( row.size() != 2 ) {
                        // The replacement inherits lighting unless remembered.
                        auto &cell = next[pos];
                        cell.light = saved->second.light;
                        cell.pixel_light = saved->second.pixel_light;
                        cell.covered = saved->second.covered;
                    }
                }
            }
            if( row.size() == 2 ) {
                next.erase( pos );
            } else {
                auto &layers = next[pos];
                const auto light = layers.light;
                const bool covered = layers.covered;
                const int pixel_light = layers.pixel_light;
                layers = { row.get_string( 2 ), row.get_string( 3 ), {}, 0, 0 };
                layers.changed_at = revision;
                if( row.size() >= 10 ) {
                    if( row[7].test_array() ) {
                        const auto sprite = row.get_array( 7 );
                        if( sprite.size() != 2 ) {
                            return false;
                        }
                        layers.vehicle = sprite.get_string( 0 );
                        layers.sprite_vehicle = sprite[1].get_uint64();
                        if( !layers.sprite_vehicle || layers.vehicle.empty() || row[9].get_bool() ) {
                            return false;
                        }
                    } else {
                        layers.vehicle = row.get_string( 7 );
                    }
                    layers.rotation = row.get_int( 8 );
                    layers.remembered = row[9].get_bool();
                    if( layers.sprite_vehicle ) {
                        layers.vehicle_since = revision;
                        if( !full ) {
                            const auto &before = sparse ? original : cells;
                            const auto old = before.find( pos );
                            if( old != before.end() && !old->second.remembered &&
                                old->second.sprite_vehicle == layers.sprite_vehicle &&
                                old->second.vehicle == layers.vehicle && old->second.rotation == layers.rotation &&
                                old->second.vehicle_since ) {
                                layers.vehicle_since = old->second.vehicle_since;
                            }
                        }
                    }
                    if( layers.vehicle.size() > 256 || layers.rotation < 0 || layers.rotation > 3 ) {
                        return false;
                    }
                }
                if( !layers.remembered ) {
                    layers.light = light;
                    layers.covered = covered;
                    layers.pixel_light = pixel_light;
                }
                if( row.size() >= 13 ) {
                    layers.cargo = row.size() >= 14 && row[13].get_bool();
                    layers.controls = row.size() >= 15 ? row[14].get_uint64() : 0;
                    layers.trap_id = row.get_string( 10 );
                    layers.field_id = row.get_string( 11 );
                    layers.intensity = row.get_int( 12 );
                    if( layers.remembered || layers.trap_id.size() > 256 || layers.field_id.size() > 256 ||
                        layers.intensity < 0 || layers.intensity > 255 ||
                        layers.field_id.empty() != ( layers.intensity == 0 ) ) {
                        return false;
                    }
                }
                if( row.size() >= 16 ) {
                    const auto fields = row.get_array( 15 );
                    if( ( fields.empty() && row.size() == 16 ) || fields.size() > 256 ) {
                        return false;
                    }
                    std::set<std::string> seen{ layers.field_id };
                    for( const JsonArray effect : fields ) {
                        if( effect.size() != 2 ) {
                            return false;
                        }
                        const auto id = effect.get_string( 0 );
                        const int strength = effect.get_int( 1 );
                        if( id.empty() || id.size() > 256 || strength < 1 || strength > 255 ||
                            !seen.insert( id ).second ) {
                            return false;
                        }
                        layers.other_fields.emplace_back( id, strength );
                    }
                }
                if( row.size() >= 7 ) {
                    layers.item = row.get_string( 4 );
                    layers.token = row[5].get_uint64();
                    layers.door = row.get_int( 6 );
                    if( layers.item.size() > 256 || layers.door < 0 || layers.door > 4 ) {
                        return false;
                    }
                }
                if( row.size() == 18 ) {
                    const auto data = row.get_array( 17 );
                    if( data.size() != 4 ) {
                        return false;
                    }
                    if( !full ) {
                        grid_updates.push_back( pos );
                    }
                    auto &grid = layers.grid.emplace();
                    grid.id = data[0].get_uint64();
                    grid.charge = data.get_int( 1 );
                    grid.capacity = data.get_int( 2 );
                    const auto parts = data.get_array( 3 );
                    if( grid.charge < 0 || grid.charge > grid.capacity || parts.empty() || parts.size() > 256 ) {
                        return false;
                    }
                    for( const JsonArray part : parts ) {
                        if( part.size() != 2 ) {
                            return false;
                        }
                        const auto id = part.get_string( 0 );
                        const int flags = part.get_int( 1 );
                        if( id.empty() || id.size() > 256 || flags < 0 || flags > 7 ) {
                            return false;
                        }
                        grid.parts.emplace_back( id, flags );
                    }
                }
                if( row.size() == 17 || ( row.size() == 18 && !row.get_array( 16 ).empty() ) ) {
                    const auto pile = row.get_array( 16 );
                    if( pile.empty() || pile.size() > MAX_ITEM_IN_SQUARE || layers.item.empty() ) {
                        return false;
                    }
                    for( const JsonArray entry : pile ) {
                        if( entry.size() != 2 ) {
                            return false;
                        }
                        const auto sprite = entry.get_string( 0 );
                        const int quantity = entry.get_int( 1 );
                        if( sprite.empty() || sprite.size() > 256 || quantity < 0 ) {
                            return false;
                        }
                        layers.pile.emplace_back( sprite, quantity );
                    }
                    if( layers.pile.back().first != layers.item ) {
                        return false;
                    }
                }
                if( layers.first.empty() || layers.first.size() > 256 || layers.second.size() > 256 ) {
                    return false;
                }
            }
        }
        if( next.size() > max_tiles ) {
            return false;
        }
        if( obj.has_member( "cell_art" ) ) {
            const auto art = obj.get_array( "cell_art" );
            if( art.size() > rows.size() ) {
                return false;
            }
            for( const JsonArray row : art ) {
                if( row.size() != 4 ) {
                    return false;
                }
                const auto it = next.find( { row.get_int( 0 ), row.get_int( 1 ) } );
                if( it == next.end() || it->second.changed_at != revision || it->second.remembered ) {
                    return false;
                }
                auto &cell = it->second;
                const auto variant = row.get_string( 2 );
                const int state = row.get_int( 3 );
                if( !cell.item_variant.empty() || cell.vehicle_state != peer_tile::part_state::normal ||
                    variant.size() > 256 || ( !variant.empty() && cell.item.empty() ) ||
                    state < 0 || state > static_cast<int>( peer_tile::part_state::broken ) ||
                    ( state && cell.vehicle.empty() ) || ( !state && variant.empty() ) ) {
                    return false;
                }
                cell.item_variant = variant;
                cell.vehicle_state = static_cast<peer_tile::part_state>( state );
            }
        }
        for( const char *key : { "revivals", "washable" } ) {
            if( !obj.has_member( key ) ) {
                continue;
            }
            const auto revivals = obj.get_array( key );
            if( revivals.size() > next.size() ) {
                return false;
            }
            for( const JsonArray row : revivals ) {
                if( row.size() != 2 ) {
                    return false;
                }
                auto it = next.find( { row.get_int( 0 ), row.get_int( 1 ) } );
                if( it == next.end() || it->second.changed_at != revision || it->second.remembered ||
                    it->second.item.empty() ) {
                    return false;
                }
                bool &flag = std::string_view( key ) == "washable" ? it->second.washable : it->second.revivable;
                if( flag ) {
                    return false;
                }
                flag = true;
            }
        }
        if( obj.has_member( "furniture_turns" ) ) {
            const auto turns = obj.get_array( "furniture_turns" );
            if( turns.size() > rows.size() ) { return false; }
            for( const JsonArray row : turns ) {
                if( row.size() != 3 ) { return false; }
                const auto it = next.find( { row.get_int( 0 ), row.get_int( 1 ) } );
                const int turn = row.get_int( 2 );
                if( it == next.end() || it->second.changed_at != revision || it->second.remembered ||
                    it->second.second.empty() || it->second.furniture_turns || turn < 1 || turn > 3 ) {
                    return false;
                }
                it->second.furniture_turns = turn;
            }
        }
        if( obj.has_member( "stairs" ) ) {
            const auto stairs = obj.get_array( "stairs" );
            if( stairs.size() > next.size() ) {
                return false;
            }
            for( const JsonArray row : stairs ) {
                if( row.size() != 3 ) {
                    return false;
                }
                auto it = next.find( { row.get_int( 0 ), row.get_int( 1 ) } );
                const int mask = row.get_int( 2 );
                if( it == next.end() || it->second.stair_directions || it->second.remembered ||
                    it->second.changed_at != revision || mask < 1 || mask > 3 ) {
                    return false;
                }
                it->second.stair_directions = mask;
            }
        }
        if( obj.has_member( "climb_back" ) ) {
            const auto xy = obj.get_array( "climb_back" );
            if( xy.size() != 2 ) {
                return false;
            }
            auto it = next.find( { xy.get_int( 0 ), xy.get_int( 1 ) } );
            if( it == next.end() || it->second.remembered || it->second.stair_directions ||
                it->second.changed_at != revision ) {
                return false;
            }
            it->second.climb_back = true;
        }
        if( obj.has_member( "carts" ) ) {
            const auto carts = obj.get_array( "carts" );
            if( carts.size() > 9 ) {
                return false;
            }
            for( const JsonArray row : carts ) {
                if( row.size() != 3 ) {
                    return false;
                }
                auto it = next.find( { row.get_int( 0 ), row.get_int( 1 ) } );
                if( it == next.end() || it->second.cart || it->second.remembered ||
                    it->second.changed_at != revision || !row[2].get_uint64() ) {
                    return false;
                }
                it->second.cart = row[2].get_uint64();
            }
        }
        if( obj.has_member( "benches" ) ) {
            const auto benches = obj.get_array( "benches" );
            if( benches.size() > 9 ) {
                return false;
            }
            for( const JsonArray row : benches ) {
                if( row.size() != 2 ) {
                    return false;
                }
                auto it = next.find( { row.get_int( 0 ), row.get_int( 1 ) } );
                if( it == next.end() || it->second.vehicle_bench || it->second.remembered ||
                    it->second.changed_at != revision ) {
                    return false;
                }
                it->second.vehicle_bench = true;
            }
        }
        if( obj.has_member( "seats" ) ) {
            const auto seats = obj.get_array( "seats" );
            // The viewer can approach seats outside the adjacent 3x3. Each
            // entry still has to name a distinct, freshly updated map cell.
            if( seats.size() > next.size() ) {
                return false;
            }
            for( const JsonArray row : seats ) {
                if( row.size() != 5 ) {
                    return false;
                }
                auto it = next.find( { row.get_int( 0 ), row.get_int( 1 ) } );
                if( it == next.end() || it->second.seat || it->second.remembered ||
                    it->second.changed_at != revision ) {
                    return false;
                }
                auto &cell = it->second;
                cell.chassis = row[2].get_uint64();
                cell.seat = row[3].get_uint64();
                cell.exit_seat = row[4].get_bool();
                if( !cell.chassis || !cell.seat ) {
                    return false;
                }
            }
        }
        if( obj.has_member( "stack_ids" ) ) {
            const auto stacks = obj.get_array( "stack_ids" );
            if( stacks.size() > 9 ) {
                return false;
            }
            std::set<std::uint64_t> seen;
            for( const JsonArray row : stacks ) {
                if( row.size() != 3 ) {
                    return false;
                }
                const auto found = next.find( { row.get_int( 0 ), row.get_int( 1 ) } );
                if( found == next.end() ) {
                    return false;
                }
                auto &cell = found->second;
                const auto ids = row.get_array( 2 );
                if( cell.remembered || !cell.token || cell.changed_at != revision || cell.item.empty() ||
                    !cell.stack_ids.empty() || ids.size() != std::max<size_t>( 1, cell.pile.size() ) ) {
                    return false;
                }
                for( const JsonValue id : ids ) {
                    const auto value = id.get_uint64();
                    if( !value || !seen.insert( value ).second ) {
                        return false;
                    }
                    cell.stack_ids.push_back( value );
                }
            }
        }
        if( obj.has_member( "ground_actions" ) ) {
            const auto offers = obj.get_array( "ground_actions" );
            if( offers.size() > 9 ) {
                return false;
            }
            for( const JsonArray row : offers ) {
                if( row.size() != 3 || row.get_int( 2 ) <= 0 || row.get_int( 2 ) > 7 ) {
                    return false;
                }
                const auto it = next.find( { row.get_int( 0 ), row.get_int( 1 ) } );
                if( it == next.end() || it->second.stack_ids.size() != 1 || it->second.changed_at != revision ) {
                    return false;
                }
                it->second.ground_actions = row.get_int( 2 );
            }
        }
        if( obj.has_member( "surfaces" ) ) {
            const auto marks = obj.get_array( "surfaces" );
            if( marks.size() > next.size() ) {
                return false;
            }
            for( const JsonArray mark : marks ) {
                if( mark.size() < 5 || mark.size() > 7 ) {
                    return false;
                }
                const auto found = next.find( { mark.get_int( 0 ), mark.get_int( 1 ) } );
                if( found == next.end() || found->second.remembered || found->second.changed_at != revision ) {
                    return false;
                }
                auto &cell = found->second;
                if( cell.unfinished || !cell.graffiti.empty() || !cell.inspection_text.empty() ||
                    !cell.writing.empty() ) {
                    return false;
                }
                cell.graffiti = mark.get_string( 2 );
                cell.floor_mark = mark[3].get_bool();
                cell.unfinished = mark[4].get_bool();
                if( mark.size() >= 6 ) {
                    cell.inspection_text = mark.get_string( 5 );
                    if( ( mark.size() == 6 && cell.inspection_text.empty() ) || cell.inspection_text.size() > 8192 ) {
                        return false;
                    }
                }
                if( mark.size() == 7 ) {
                    cell.writing = mark.get_string( 6 );
                    if( cell.writing.empty() || cell.writing.size() > max_writing_bytes ) {
                        return false;
                    }
                }
                const bool no_text = cell.inspection_text.empty() && cell.writing.empty();
                if( cell.graffiti.empty() ? cell.floor_mark || ( !cell.unfinished && no_text ) :
                    cell.graffiti.size() > 41 || cell.graffiti.rfind( "graffiti_", 0 ) != 0 ) {
                    return false;
                }
            }
        }
        if( obj.has_member( "pixel_light" ) ) {
            const auto changes = obj.get_array( "pixel_light" );
            if( changes.size() > next.size() ) {
                return false;
            }
            for( const JsonArray change : changes ) {
                if( change.size() != 3 ) {
                    return false;
                }
                const auto found = next.find( { change.get_int( 0 ), change.get_int( 1 ) } );
                const int value = change.get_int( 2 );
                if( found == next.end() || found->second.remembered || value < 0 || value > 0x3fffff ) {
                    return false;
                }
                save_light( found->second );
                found->second.pixel_light = value;
            }
        }
        if( obj.has_member( "lighting" ) ) {
            const auto changes = obj.get_array( "lighting" );
            if( changes.size() > next.size() ) {
                return false;
            }
            for( const JsonArray change : changes ) {
                if( change.size() != 4 ) {
                    return false;
                }
                const auto found = next.find( { change.get_int( 0 ), change.get_int( 1 ) } );
                const int light = change.get_int( 2 );
                const int roof = change.get_int( 3 );
                if( found == next.end() || found->second.remembered || roof < 0 || roof > 1 ||
                    light < 0 || light > static_cast<int>( lit_level::BRIGHT ) ||
                    light == static_cast<int>( lit_level::BRIGHT_ONLY ) ) {
                    return false;
                }
                save_light( found->second );
                found->second.light = static_cast<lit_level>( light );
                terrain_changed |= found->second.covered != ( roof == 1 );
                found->second.covered = roof == 1;
            }
        }
        auto cars = full ? visible_vehicles{} : vehicles;
        if( !read_vehicles( obj, level, next, cars ) ) {
            return false;
        }
        const bool circular = obj.get_bool( "spell_circular", full ? trigdist : circular_spell_range );
        auto aimed = full ? std::map<std::string, int>() : aimed_spells;
        if( obj.has_member( "aimed_spells" ) ) {
            const auto rows = obj.get_array( "aimed_spells" );
            if( rows.size() > max_spell_offers ) {
                return false;
            }
            aimed.clear();
            for( const JsonArray row : rows ) {
                if( row.size() != 2 ) {
                    return false;
                }
                const auto id = row.get_string( 0 );
                const int range = row.get_int( 1 );
                if( id.empty() || id.size() > 256 || !spell_id( id ).is_valid() || range < 1 ||
                    !realtime::peer_aimed_spell( spell( spell_id( id ) ) ) ||
                    !aimed.emplace( id, range ).second ) {
                    return false;
                }
            }
        }
        auto spells = full ? std::vector<std::string>() : self_spells;
        if( obj.has_member( "self_spells" ) ) {
            const auto ids = obj.get_array( "self_spells" );
            if( ids.size() > max_spell_offers ) {
                return false;
            }
            spells.clear();
            for( const std::string id : ids ) {
                if( id.empty() || id.size() > 256 || !spell_id( id ).is_valid() ||
                    ( !spells.empty() && id <= spells.back() ) ) {
                    return false;
                }
                spells.push_back( id );
            }
        }
        const auto last = obj.get_string( "last_spell", full ? std::string() : last_spell );
        if( !last.empty() && !aimed.count( last ) && !std::binary_search( spells.begin(), spells.end(), last ) ) {
            return false;
        }
        auto tools = full ? std::vector<std::string>() : field_tools;
        if( obj.has_member( "field_tools" ) ) {
            const auto ids = obj.get_array( "field_tools" );
            if( ids.size() > 128 ) {
                return false;
            }
            tools.clear();
            for( const std::string id : ids ) {
                if( id.size() > 256 || !field_item( itype_id( id ) ) ||
                    ( !tools.empty() && tools.back() >= id ) ) {
                    return false;
                }
                tools.push_back( id );
            }
        }
        auto tinder = full ? decltype( fire_tinder )() : fire_tinder;
        if( obj.has_member( "fire_tinder" ) ) {
            const auto rows = obj.get_array( "fire_tinder" );
            if( rows.size() > 32 ) {
                return false;
            }
            tinder.clear();
            std::set<std::uint64_t> seen;
            for( const JsonArray row : rows ) {
                if( row.size() != 2 ) {
                    return false;
                }
                const auto id = row[0].get_uint64();
                const std::string type = row.get_string( 1 );
                if( !id || !seen.insert( id ).second || type.size() > 128 || !itype_id( type ).is_valid() ) {
                    return false;
                }
                tinder.emplace_back( id, type );
            }
        }
        auto funds = full ? std::optional<realtime::atm_funds>() : atm;
        if( obj.has_member( "atm" ) ) {
            const auto row = obj.get_array( "atm" );
            if( row.size() == 0 ) {
                funds.reset();
            } else if( row.size() == 4 && row.get_int( 0 ) >= 0 && row.get_int( 1 ) >= 0 ) {
                funds = realtime::atm_funds{ row.get_int( 0 ), row.get_int( 1 ), row[2].get_bool(), row.get_int( 3 ) };
            } else {
                return false;
            }
        }
        const auto arrival = obj.has_member( "atm_ready" ) ? obj.get_member( "atm_ready" ).get_uint64() : 0;
        if( obj.has_member( "atm_ready" ) && ( !arrival || !funds || !obj.has_member( "atm" ) ) ) {
            return false;
        }
        // Defer until the stack identities, seats and surface markers have
        // been checked against the incoming packet revision.
        const visible_map &before = sparse ? original : cells;
        for( const auto &pos : grid_updates ) {
            const auto previous = before.find( pos );
            const auto updated = next.find( pos );
            if( previous != before.end() && updated != next.end() ) {
                retain_power_revision( updated->second, previous->second );
            }
        }
        // Parse the last fallible wire fields before connecting neighbours.
        const bool submerged = obj.get_bool( "underwater", !full && underwater );
        const bool goggles = obj.get_bool( "nv", !full && night_vision );
        // Use only the delivered floor, including remembered neighbours. On a delta
        // both sides of an edge need updating, even when one cell disappeared.
        const auto connect = [&]( visible_map::iterator it ) {
            if( it != next.end() ) {
                connect_peer_cell( next, it->first, it->second );
            }
        };
        if( full || terrain_changes.size() * 5 >= next.size() ) {
            for( auto it = next.begin(); it != next.end(); ++it ) {
                connect( it );
            }
        } else if( !terrain_changes.empty() ) {
            // A moving strip contains many shared neighbours. Connections read
            // only the delivered ids, never another tile's output masks.
            std::vector<std::pair<int, int>> dirty;
            dirty.reserve( terrain_changes.size() * ( 1 + peer_offsets.size() ) );
            for( const auto &[x, y] : terrain_changes ) {
                dirty.emplace_back( x, y );
                for( const auto &[dx, dy] : peer_offsets ) {
                    dirty.emplace_back( x + dx, y + dy );
                }
            }
            std::sort( dirty.begin(), dirty.end() );
            dirty.erase( std::unique( dirty.begin(), dirty.end() ), dirty.end() );
            for( const auto &pos : dirty ) {
                connect( next.find( pos ) );
            }
        }
        night_vision = goggles;
        underwater = submerged;
        if( full || obj.has_member( "atm" ) ) {
            atm = funds;
            atm_revision = revision;
            atm_ready = arrival;
        }
        field_tools = std::move( tools );
        fire_tinder = std::move( tinder );
        last_spell = last;
        self_spells = std::move( spells );
        aimed_spells = std::move( aimed );
        circular_spell_range = circular;
        if( full || level != z ) {
            parked_art.clear();
        }
        if( full || level != z || cars != vehicles ) {
            update_parked_art( next, cars );
            previous_vehicles.clear();
            if( !full && level == z ) {
                previous_vehicles = std::move( vehicles );
            }
            vehicles = std::move( cars );
            vehicle_time = std::chrono::steady_clock::now();
        }
        vehicle_tick = std::max( vehicle_tick, observed_tick );
        if( full || has_sightings ) {
            sightings = std::move( observed );
        }
        rollback.cancel();
        if( !sparse ) {
            cells = std::move( scratch );
        }
        if( full || has_storeys ) {
            storeys = std::move( vertical );
        }
        z = level;
        version = revision;
        peek_inside = inside;
        published_peek = peek;
        if( terrain_changed || !received_map_serial ) {
            static std::atomic<std::uint64_t> next_serial{ 1 };
            received_map_serial = next_serial.fetch_add( 1, std::memory_order_relaxed );
            prepare_peer_terrain( *this, terrain_changes, full );
        }
        return true;
    } catch( const std::exception & ) {
        return false;
    }
}

namespace
{
struct witnessed_impact {
    creature_impact event;
    std::chrono::steady_clock::time_point expires;
    int level;
    std::vector<int> witnesses;
};
std::deque<witnessed_impact> recent_impacts;
// Animation events share the reliable creature frame watermark, including hits on players.
constexpr size_t caption_limit = 64;
struct witnessed_caption {
    combat_caption event;
    int level;
    std::chrono::steady_clock::time_point expires;
    std::vector<int> witnesses;
};
std::deque<witnessed_caption> recent_captions;
std::uint64_t impact_serial = 0;
struct witnessed_projectile {
    int viewer;
    projectile_visual visual;
};
std::deque<witnessed_projectile> recent_projectiles;
struct witnessed_spell {
    int viewer;
    fp3d_spell_fx::effect fx;
};
std::deque<witnessed_spell> recent_spells;
constexpr size_t max_path_points = 128;
constexpr auto trace_window = std::chrono::milliseconds( 500 );
} // namespace

} // namespace fp3d_multiplayer

namespace fp3d_debris
{
thread_local queue local;
static thread_local std::unordered_map<int, queue> pending;

bool pending_after( int viewer, int z, std::uint64_t last_impact )
{
    const auto entry = pending.find( viewer );
    if( entry == pending.end() ) {
        return false;
    }
    expire( entry->second, clock::now() );
    const auto &events = entry->second;
    for( auto it = events.rbegin(); it != events.rend() && it->serial > last_impact; ++it ) {
        if( it->pos.z() == z ) {
            return true;
        }
    }
    return false;
}

void reset()
{
    local.clear();
    pending.clear();
}

static bool enabled( bool shake )
{
    return get_option<bool>( shake ? "FP3D_2D_DOOR_SHAKE" : "FP3D_2D_DEBRIS" );
}

shifts prepare( queue &events, clock::time_point now, float size, bool demo )
{
    shifts doors;
    if( events.empty() ) {
        return doors;
    }
    const bool chips = demo || enabled( false );
    const bool shakes = demo || enabled( true );
    for( auto it = events.begin(); it != events.end(); ) {
        const float ms = std::chrono::duration<float, std::milli>( now - it->created ).count();
        if( it->shake ? !shakes || ms >= 240 : !chips || ms >= duration.count() ) {
            it = events.erase( it );
            continue;
        }
        if( it->shake ) {
            doors.push_back( { it->pos, it->tile, door_offset( ms, size ) } );
        }
        ++it;
    }
    return doors;
}

void broken( const map &here, const tripoint_bub_ms &p, const std::string &tile, bool shake )
{
    if( !g || ( &here != &get_map() && !realtime::is_guest_region( here ) ) ) {
        return;
    }
    const bool demo = is_native_menu_demo_worker();
    const bool host = demo || ( enabled( shake ) && !fp3d_compositor::view_3d() );
    const auto &guests = realtime::online_guests();
    if( !host && guests.empty() ) {
        return;
    }
    const auto pos = here.get_abs( p );
    const auto observes = [&]( const avatar &viewer ) {
        if( viewer.is_dead_state() || viewer.is_blind() || pos.z() != viewer.posz() ) {
            return false;
        }
        const map *view = realtime::active_view_map( viewer.pos_abs() );
        if( !view ) {
            view = &get_map();
        }
        return fp3d_multiplayer::visible( viewer, view->get_bub( pos ), *view );
    };
    burst fx{ pos, tile, 0, clock::now(), shake };
    if( demo || ( host && observes( get_avatar() ) ) ) {
        append( local, fx );
    }
    // The authoritative camera and preference never gate another viewer.
    for( const auto &[id, viewer] : guests ) {
        if( observes( *viewer ) ) {
            fx.serial = ++fp3d_multiplayer::impact_serial;
            append( pending[viewer->getID().get_value()], fx );
        }
    }
}
} // namespace fp3d_debris

namespace fp3d_spell_fx
{
void reset()
{
    local.clear();
    fp3d_multiplayer::recent_spells.clear();
}

static void publish( const effect &fx )
{
    using namespace fp3d_multiplayer;
    const auto observe = [&]( const avatar &viewer ) -> std::optional<effect> {
        if( viewer.is_dead_state() || viewer.is_blind() ) {
            return std::nullopt;
        }
        const map *view = realtime::active_view_map( viewer.pos_abs() );
        if( !view ) {
            view = &get_map();
        }
        return witnessed( fx, [&]( const tripoint_abs_ms &p ) {
            return visible( viewer, view->get_bub( p ), *view );
        } );
    };
    // Each client chooses whether to render. The host option must not gate delivery.
    for( const auto &[id, viewer] : realtime::online_guests() ) {
        if( auto seen = observe( *viewer ) ) {
            seen->serial = ++impact_serial;
            if( recent_spells.size() >= 256 ) {
                recent_spells.pop_front();
            }
            recent_spells.push_back( { id, *seen } );
        }
    }
    if( enabled( fx.shape ) ) {
        if( const auto seen = observe( get_avatar() ) ) {
            append( local, *seen );
        }
    }
}

void cast( const spell &sp, const Character &caster, const tripoint_bub_ms &target )
{
    publish( describe( sp, caster, get_map().get_abs( target ) ) );
}

void departure( const tripoint_abs_ms &where, element color )
{
    publish( { where, where, color, form::departure, 0, 0, clock::now() } );
}

void detonate( const tripoint_abs_ms &where, element color )
{
    // Remains visible after removal of the source. No monster ID, target,
    // damage, real blast radius or invisible path is sent to the peer.
    publish( { where, where, color, form::detonation, 0, 0, clock::now() } );
}
} // namespace fp3d_spell_fx

namespace fp3d_multiplayer
{
void record_projectile( const std::vector<tripoint_abs_ms> &path, fp3d_projectile_fx::kind type,
                        const fp3d_projectile_fx::trace_offsets &offsets )
{
    if( path.size() < 2 ) {
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    for( const auto &[id, viewer] : realtime::online_guests() ) {
        if( viewer->is_dead_state() || viewer->is_blind() ) {
            continue;
        }
        // An NPC may be ticking in a different region from the witness.
        // During guest entry the current window may be the only one available.
        const map *view = realtime::active_view_map( viewer->pos_abs() );
        if( !view ) {
            view = &get_map();
        }
        std::vector<tripoint_abs_ms> run;
        const auto flush = [&] {
            if( run.size() >= 2 ) {
                if( recent_projectiles.size() >= 256 ) {
                    recent_projectiles.pop_front();
                }
                const auto ends = offsets.clipped( run.front() == path.front(), run.back() == path.back() );
                recent_projectiles.push_back( { id, { ++impact_serial, type, std::move( run ), now, ends } } );
            }
            run.clear();
        };
        // Never interpolate through unseen tiles or disclose the hidden endpoints.
        for( const auto &p : path ) {
            if( !visible( *viewer, view->get_bub( p ), *view ) ) {
                flush();
                continue;
            }
            if( !run.empty() ) {
                if( p == run.back() ) {
                    continue;
                }
                if( square_dist( p, run.back() ) > 1 ) {
                    flush();
                } else if( run.size() == max_path_points ) {
                    const auto last = run.back();
                    flush();
                    run.push_back( last );
                }
            }
            run.push_back( p );
        }
        flush();
    }
}

static void publish_strike( std::vector<tripoint_abs_ms> path, fp3d_projectile_fx::kind type )
{
    if( path.size() >= 2 ) {
        record_projectile( path, type );
        if( get_option<bool>( "ANIMATION_PROJECTILES" ) ) {
            fp3d_compositor::queue_world_projectile( std::move( path ), type, true );
        }
    }
}

void render_native_strike( const map &area, const tripoint_bub_ms &origin,
                           const tripoint_bub_ms &target, fp3d_projectile_fx::kind type,
                           const std::vector<tripoint_bub_ms> *route )
{
    if( !get_creature_tracker().continuous_projection() || origin == target ||
        origin.z() != target.z() || !area.inbounds( origin ) || !area.inbounds( target ) ) {
        return;
    }
    std::vector<tripoint_abs_ms> path{ area.get_abs( origin ) };
    for( const auto &point : route ? *route : line_to( origin, target ) ) {
        if( !area.inbounds( point ) || point.z() != origin.z() || path.size() >= 13 ) {
            break;
        }
        path.push_back( area.get_abs( point ) );
        if( area.impassable( point ) || point == target ) {
            break;
        }
    }
    publish_strike( std::move( path ), type );
}

void render_native_monster_burst( const map &area, const tripoint_bub_ms &origin,
                                  const std::vector<tripoint_bub_ms> &actual_tiles,
                                  fp3d_projectile_fx::kind type,
                                  const std::vector<tripoint_bub_ms> *endpoints )
{
    if( !get_creature_tracker().continuous_projection() || !fp3d_projectile_fx::monster_trace( type ) ||
        actual_tiles.empty() ) {
        return;
    }
    const std::set<tripoint_bub_ms> footprint( actual_tiles.begin(), actual_tiles.end() );
    std::array<std::optional<tripoint_bub_ms>, 9> directions;
    for( const auto &point : endpoints ? *endpoints : actual_tiles ) {
        const auto delta = point - origin;
        if( point == origin || delta.z() != 0 || !footprint.count( point ) ||
            !area.inbounds( point ) || !area.passable( point ) ) {
            continue;
        }
        const int x = ( delta.x() > 0 ) - ( delta.x() < 0 );
        const int y = ( delta.y() > 0 ) - ( delta.y() < 0 );
        auto &best = directions[4 + x + 3 * y];
        if( !best || square_dist( point, origin ) > square_dist( *best, origin ) ) {
            best = point;
        }
    }
    for( const auto &point : directions ) {
        if( !point ) {
            continue;
        }
        std::vector<tripoint_abs_ms> path{ area.get_abs( origin ) };
        for( const auto &cell : line_to( origin, *point ) ) {
            if( !footprint.count( cell ) || !area.passable( cell ) || path.size() >= 12 ) {
                break;
            }
            path.push_back( area.get_abs( cell ) );
        }
        publish_strike( std::move( path ), type );
    }
}

static void add_caption( scrollingcombattext &text, const combat_caption &hit, const point &at )
{
    const auto dir = direction_from( hit.drift );
    if( !hit.part.empty() ) {
        text.add( at, dir, get_hp_bar( hit.damage, hit.maximum ).first, m_bad,
                  body_part_name( bodypart_str_id( hit.part ).id() ), m_neutral );
        return;
    }
    std::string suffix;
    switch( hit.quality ) {
        case m_headshot: suffix = _( "Critical!!" ); break;
        case m_critical: suffix = _( "Critical!" ); break;
        case m_good: suffix = _( "Good hit!" ); break;
        case m_grazing: suffix = _( "Grazing hit." ); break;
        default: break;
    }
    text.add( at, dir, get_hp_bar( hit.damage, hit.maximum, true ).first, m_good,
              suffix, hit.quality );
    if( hit.hp > 0 ) {
        text.add( at, dir, get_hp_bar( hit.hp, hit.maximum, true ).first, m_good,
                  _( "HP" ), m_neutral, "hp" );
    } else {
        text.removeCreatureHP();
    }
}

// A hit can be reported during a different region's turn. Never load a new
// region for feedback or use the attacker's local coordinates for the HUD.
static bool guest_witnesses_hit( const avatar &viewer, const Creature &target )
{
    const auto position = target.pos_abs();
    if( viewer.is_dead_state() || viewer.is_blind() || viewer.posz() != position.z() ||
        square_dist( viewer.pos_abs(), position ) > MAX_VIEW_DISTANCE ) {
        return false;
    }
    map *area = realtime::active_view_map( viewer.pos_abs() );
    if( !area ) {
        // The first movement step can precede registration of the active map.
        area = &get_map();
    }
    const swap_map context( *area );
    if( !guest_sees_tile( viewer, position ) ) {
        return false;
    }
    std::optional<realtime::cabin_sight> cabin;
    if( viewer.in_vehicle && get_creature_tracker().continuous_projection() &&
        !realtime::cabin_sight::at( *area, &viewer ) ) {
        cabin.emplace( *area, viewer );
    }
    return viewer.sees( *area, target );
}

static bool host_witnesses( const Creature &target )
{
    const auto &host = get_avatar();
    const auto position = target.pos_abs();
    map &home = reality_bubble();
    if( host.posz() != position.z() || host.is_dead_state() || !home.inbounds( position ) ) {
        return false;
    }
    const swap_map context( home );
    if( &target == &host || host.sees( home, target ) ) {
        return true;
    }
    // Between simulation and redraw the host visibility cache can disagree
    // with the displayed actor. Require the same entity at the same location
    // AND current line of sight. A visible floor alone never reveals a hit.
    const auto id = target.realtime_entity_id();
    if( !id || host.outside_realtime_view( position ) || !guest_sees_tile( host, position ) ) {
        return false;
    }
    return fp3d_compositor::view_3d() ? fp3d_compositor::host_has_sprite( id, position ) :
           tilecontext && tilecontext->has_realtime_sprite( id, position );
}

void share_combat_text( const Creature &source, const Creature &target, int damage,
                        game_message_type quality, const std::string &part, bool host_native )
{
    const auto &guests = realtime::online_guests();
    if( guests.empty() || damage <= 0 || target.is_hallucination() ||
        ( !source.is_avatar() && !target.is_avatar() ) ) {
        return;
    }
    const auto position = target.pos_abs();
    const auto dir = direction_from( source.pos_abs().xy().raw(), position.xy().raw() );
    const int maximum = part.empty() ? target.get_hp_max() :
                        target.get_hp_max( bodypart_str_id( part ).id() );
    combat_caption hit{ ++impact_serial, position.xy().raw(), displace_XY( dir ),
                        std::min( damage, 1000000 ), part.empty() ? std::clamp( target.get_hp(), 0, 1000000 ) : 0,
                        std::clamp( maximum, 1, 1000000 ), quality, part,
                        target.is_avatar() ? target.realtime_entity_id() : 0 };
    if( !host_native && host_witnesses( target ) ) {
        add_caption( SCT, hit, target.pos_bub( reality_bubble() ).xy().raw() );
    }
    std::vector<int> witnesses;
    for( const auto &[id, viewer] : guests ) {
        if( viewer == &target || guest_witnesses_hit( *viewer, target ) ) {
            witnesses.push_back( id );
        }
    }
    if( !witnesses.empty() ) {
        if( recent_captions.size() >= 256 ) {
            recent_captions.pop_front();
        }
        recent_captions.push_back( { std::move( hit ), position.z(), std::chrono::steady_clock::now() +
                                     std::chrono::seconds( 1 ), std::move( witnesses ) } );
    }
}

void record_creature_impact( const Creature &target, int damage, bool died, const Creature *source )
{
    if( damage > 0 ) {
        realtime::record_attack_contact( source, target );
    }
    const monster *body = died ? target.as_monster() : nullptr;
    const bool collapse = body && target.realtime_entity_id() && !body->is_hallucination() &&
                          !body->no_corpse_quiet && !body->has_special( "DISAPPEAR" ) &&
                          !body->has_flag( mon_flag_COPY_AVATAR_LOOK ) &&
                          !body->has_flag( mon_flag_COPY_SUMMONER_LOOK ) &&
                          get_creature_tracker().continuous_projection();
    if( collapse && get_option<bool>( "FP3D_CREATURE_ANIMATION" ) && host_witnesses( target ) ) {
        const auto &offset = body->realtime_tile_position();
        const int down = realtime::monster_fall::pose( body->realtime_entity_id() );
        realtime::life::append( realtime::life::local, { body->pos_abs(), body->type->id.str(),
                                body->realtime_entity_id(), body->facing == FacingDirection::LEFT,
                                realtime::life::clock::now(), down >= 23 && down <= 35,
                                float( offset[0] - .5 ), float( offset[1] - .5 ) } );
    }
    // Local feedback also applies in solo and turn-based games.
    if( damage > 0 && fp3d_compositor::view_3d() ) {
        if( const monster *mon = target.as_monster() ) {
            const unsigned roll = tile_variation::monster_roll( mon );
            fp3d_compositor::record_monster_hit( { target.realtime_entity_id(), roll },
                                                target.get_hp() <= 0 );
        }
    }
    const auto &guests = realtime::online_guests();
    if( guests.empty() || target.is_hallucination() || target.is_avatar() || ( !died && damage <= 0 ) ) {
        return;
    }
    if( !target.realtime_entity_id() ) {
        return;
    }
    std::vector<int> witnesses;
    for( const auto &[id, viewer] : guests ) {
        if( guest_witnesses_hit( *viewer, target ) ) {
            witnesses.push_back( id );
        }
    }
    if( witnesses.empty() ) {
        return;
    }
    if( recent_impacts.size() == 256 ) {
        recent_impacts.pop_front();
    }
    // Value copies only. The creature may already be gone when publishing.
    recent_impacts.push_back( { { ++impact_serial, target.realtime_entity_id(),
                                  std::clamp( damage, 0, 1000000 ), std::clamp( target.get_hp(), 0, 1000000 ),
                                  std::clamp( target.get_hp_max(), 0, 1000000 ), died, collapse },
                                std::chrono::steady_clock::now() + std::chrono::seconds( 1 ),
                                target.posz(), std::move( witnesses ) } );
}

creature_frame creature_frame::capture( const avatar &viewer, std::uint64_t tick,
                                        const creature_frame *defer_distant )
{
    const map &here = get_map();
    creature_frame frame;
    frame.tick = tick;
    frame.z = viewer.posz();
    const auto now = std::chrono::steady_clock::now();
    while( !recent_impacts.empty() && recent_impacts.front().expires <= now ) {
        recent_impacts.pop_front();
    }
    const auto id = viewer.getID().get_value();
    while( !recent_captions.empty() && recent_captions.front().expires <= now ) {
        recent_captions.pop_front();
    }
    for( auto it = recent_captions.rbegin(); it != recent_captions.rend(); ++it ) {
        if( defer_distant && it->event.serial <= defer_distant->last_impact ) {
            break;
        }
        if( it->level == frame.z && std::find( it->witnesses.begin(), it->witnesses.end(), id ) !=
            it->witnesses.end() ) {
            frame.captions.push_back( it->event );
            if( frame.captions.size() == caption_limit ) {
                break;
            }
        }
    }
    std::reverse( frame.captions.begin(), frame.captions.end() );
    for( const auto &impact : recent_impacts ) {
        if( impact.level == frame.z &&
            std::find( impact.witnesses.begin(), impact.witnesses.end(), id ) != impact.witnesses.end() ) {
            frame.impacts.push_back( impact.event );
        }
    }
    while( !recent_projectiles.empty() && recent_projectiles.front().visual.created + trace_window <= now ) {
        recent_projectiles.pop_front();
    }
    for( auto it = recent_projectiles.rbegin(); it != recent_projectiles.rend(); ++it ) {
        if( defer_distant && it->visual.serial <= defer_distant->last_impact ) {
            break;
        }
        if( it->viewer == id && it->visual.path.front().z() == frame.z ) {
            frame.projectiles.push_back( it->visual );
            if( frame.projectiles.size() == fp3d_projectile_fx::limit ) {
                break;
            }
        }
    }
    std::reverse( frame.projectiles.begin(), frame.projectiles.end() );
    while( !recent_spells.empty() && recent_spells.front().fx.created + trace_window <= now ) {
        recent_spells.pop_front();
    }
    for( auto it = recent_spells.rbegin(); it != recent_spells.rend(); ++it ) {
        if( defer_distant && it->fx.serial <= defer_distant->last_impact ) {
            break;
        }
        if( it->viewer == id && it->fx.to.z() == frame.z ) {
            frame.spell_effects.push_back( it->fx );
            if( frame.spell_effects.size() == fp3d_spell_fx::limit ) {
                break;
            }
        }
    }
    std::reverse( frame.spell_effects.begin(), frame.spell_effects.end() );
    if( auto found = fp3d_debris::pending.find( id ); found != fp3d_debris::pending.end() ) {
        fp3d_debris::expire( found->second, now );
        for( const auto &fx : found->second ) {
            if( fx.pos.z() == frame.z && fx.created + trace_window > now &&
                ( !defer_distant || fx.serial > defer_distant->last_impact ) ) {
                frame.debris.push_back( fx );
            }
        }
    }
    frame.last_impact = impact_serial;
    std::optional<realtime::cabin_sight> cabin;
    if( viewer.in_vehicle && get_creature_tracker().continuous_projection() ) {
        cabin.emplace( here, viewer );
    }
    size_t bytes = 0;
    for( const Creature &who : g->all_creatures() ) {
        const auto id = who.realtime_entity_id();
        if( !id || who.is_avatar() || who.is_dead_state() || who.is_hallucination() ||
            who.posz() != viewer.posz() ) {
            continue;
        }
        const bool actor_only = !visible( viewer, who.pos_bub( here ) );
        if( actor_only ? !realtime::sees_creature_sprite( viewer, here, who ) :
            !viewer.sees( here, who ) ) {
            continue;
        }
        const monster *mon = who.as_monster();
        const npc *person = who.as_npc();
        std::vector<std::string> layers;
        std::string stance;
        std::optional<player_outfit> outfit;
        if( mon ) {
            const bool disguised = mon->has_flag( mon_flag_COPY_AVATAR_LOOK ) ||
                                   mon->has_flag( mon_flag_COPY_SUMMONER_LOOK );
            layers.push_back( disguised ? "unknown_monster" : mon->type->id.str() );
        } else if( person ) {
            outfit = player_outfit::capture( *person );
            layers.push_back( outfit->base );
            stance = person->current_movement_mode().str();
        } else {
            continue;
        }
        const auto &offset = who.realtime_tile_position();
        std::ostringstream buffer;
        JsonOut out( buffer );
        out.start_array();
        out.write( id );
        sample position{ who.pos_abs().x() + offset[0], who.pos_abs().y() + offset[1],
                         who.get_hp(), who.facing == FacingDirection::LEFT };
        // Reuse only movement. Visibility, speech, injuries and changes to
        // allegiance or equipment are evaluated on every near update.
        // An attack can turn in place. Reusing distant movement would show
        // the attacker facing away from a door when its impact arrives.
        if( !actor_only && defer_distant && defer_distant->z == frame.z &&
            !realtime::fling_queue::height( who.realtime_entity_id() ) &&
            square_dist( viewer.pos_abs(), who.pos_abs() ) > 12 &&
            ( !mon || realtime::monster_attack::pose( id ) < 0 ) ) {
            const auto old = defer_distant->positions.find( id );
            if( old != defer_distant->positions.end() && position.hp == old->second.hp &&
                std::hypot( position.x - old->second.x, position.y - old->second.y ) < 2.0 ) {
                const tripoint_abs_ms prior( static_cast<int>( std::floor( old->second.x ) ),
                                             static_cast<int>( std::floor( old->second.y ) ), frame.z );
                if( square_dist( viewer.pos_abs(), prior ) > 12 &&
                    ( prior == who.pos_abs() || guest_sees_tile( viewer, prior ) ) ) {
                    position = old->second;
                }
            }
        }
        frame.positions.emplace( id, position );
        out.write( position.x );
        out.write( position.y );
        out.write( position.left );
        out.write( layers );
        out.write( position.hp );
        out.write( who.get_hp_max() );
        out.write( who.get_speed() );
        out.write( stance );
        out.start_array();
        int markers = 0;
        std::set<std::string> seen_effects;
        // Keep the body pose even when the status list reaches its wire limit.
        static const efftype_id ridden_pose( "ridden" );
        if( mon && layers.front() != "unknown_monster" && who.has_effect( ridden_pose ) ) {
            seen_effects.insert( "ridden" );
            out.write( "ridden" );
            ++markers;
        }
        static const efftype_id downed_pose( "downed" );
        if( mon && layers.front() != "unknown_monster" && who.has_effect( downed_pose ) ) {
            seen_effects.insert( "downed" );
            out.write( "downed" );
            ++markers;
        }
        for( const auto &ref : who.get_effects() ) {
            const auto &status = ref.get();
            const auto &effect = status.get_id().str();
            if( ( !status.disp_name().empty() || fp3d_creature_icons::known( effect ) ) &&
                seen_effects.insert( effect ).second ) {
                out.write( effect );
                if( ++markers >= 32 ) {
                    break;
                }
            }
        }
        out.end_array();
        out.start_object();
        // A viewer may have disabled falls. Transmit the change independently,
        // without sending the previous appearance to new observers.
        if( mon && layers.front() != "unknown_monster" &&
            realtime::evolution::lookup( id, layers.front(), false ) ) {
            out.member( "evolving", true );
        }
        if( mon && layers.front() != "unknown_monster" && seen_effects.count( "downed" ) ) {
            out.member( "fall_frame", realtime::monster_fall::pose( id ) );
            if( realtime::life::rising( realtime::life::pose( mon, id ) ) ) {
                out.member( "reviving", true );
            }
        } else if( mon && layers.front() != "unknown_monster" && !realtime::life::revived.empty() &&
                   realtime::life::rising( realtime::life::pose( mon, id ) ) ) {
            out.member( "emerging", realtime::life::pose( mon, id ) );
        } else if( mon && layers.front() != "unknown_monster" ) {
            const int frame = realtime::monster_attack::pose( id );
            if( frame >= 0 ) {
                out.member( "attack_frame", frame );
            }
        }
        if( const auto fraction = realtime::creature_progress::get( id ) ) {
            if( realtime::creature_progress::winding_up( id ) ) {
                out.member( "melee_windup", true );
            }
            out.member( "action_pct", static_cast<int>( std::round( *fraction * 100 ) ) );
        }
        if( mon ) {
            const auto size = mon->get_size();
            if( layers.front() != "unknown_monster" && size != mon->type->size ) {
                out.member( "body_size", static_cast<int>( size >= creature_size::tiny &&
                            size <= creature_size::huge ? size : creature_size::medium ) );
            }
            out.member( "posture", fp3d_fling::encode( realtime::fling_queue::height( who.realtime_entity_id() ) ) );
            if( const auto tether = realtime::seen_monster_tether( viewer, here, *mon ) ) {
                out.member( "grip_link" );
                out.start_array();
                out.write( tether->target );
                out.write( tether->extension );
                out.write( tether->tongue );
                out.end_array();
            }
        }
        if( !actor_only && ( person || ( mon && layers.front() != "unknown_monster" ) ) ) {
            out.member( "map_color", string_from_color( who.symbol_color() ) );
        }
        out.member( "attitude", Creature::attitude_raw_string( who.attitude_to( viewer ) ) );
        // Evaluate sight for this observer, independently of the host's icon preference.
        static const trait_id inattentive( "INATTENTIVE" );
        if( ( !mon || layers.front() != "unknown_monster" ) &&
            !viewer.has_trait( inattentive ) && who.sees( here, viewer ) ) {
            out.member( "sees_player", true );
        }
        if( mon ) {
            out.member( "hit_bar", mon->player_hit_bar_until() > now );
        }
        if( mon && layers.front() != "unknown_monster" ) {
            out.member( "behavior", static_cast<int>( mon->attitude( &viewer ) ) );
            const auto name = remove_color_tags( mon->name() );
            if( name != mon->type->nname() && name.size() <= 256 ) {
                out.member( "display_name", name );
            }
        } else if( person ) {
            out.member( "behavior", static_cast<int>( person->get_attitude() ) );
        }
        if( actor_only ) {
            out.member( "actor_only", true );
        }
        if( mon && mon->has_effect( efftype_id( "pet" ) ) && layers.front() != "unknown_monster" ) {
            out.member( "pet", true );
        }
        if( mon && layers.front() != "unknown_monster" && realtime::can_service_robot( viewer, *mon ) ) {
            out.member( "robot", true );
        }
        if( person ) {
            const auto name = remove_color_tags( person->disp_name() );
            if( name.size() <= 256 ) {
                out.member( "name", name );
            }
            outfit->write_changes( out, nullptr );
            out.member( "posture", peer_pose::posture( *person, here ) );
            out.member( "following", person->is_following() );
            out.member( "guarding", person->is_guarding() );
            out.member( "speaking", npc_orders::speaking( *person ) );
            if( !actor_only && !person->is_hallucination() && !npc_orders::speaking( *person ) &&
                realtime::can_speak_to_npc( viewer, *person, here ) ) {
                out.member( "can_talk", true );
            }
            const auto speech = npc_speech::heard_by( viewer, *person );
            if( !speech.empty() ) {
                out.member( "speech", speech );
            }
            if( person->is_player_ally() ) {
                out.member( "camp", person->assigned_camp.has_value() );
                out.member( "assignment", person->has_companion_mission() );
            }
            if( person->activity ) {
                out.member( "activity", person->activity.id().str() );
            }
        } else if( !mon->special_states().empty() && layers.front() != "unknown_monster" ) {
            out.member( "specials" );
            out.start_array();
            size_t sent = 0;
            for( const auto &[name, state] : mon->special_states() ) {
                if( name.empty() || name.size() > 128 ) {
                    continue;
                }
                out.start_array();
                out.write( name );
                out.write( std::max( 0, state.cooldown ) );
                out.write( state.enabled );
                out.end_array();
                if( ++sent == 64 ) {
                    break;
                }
            }
            out.end_array();
        }
        out.end_object();
        out.end_array();
        auto row = buffer.str();
        bytes += row.size();
        frame.rows.emplace( id, std::move( row ) );
        if( frame.rows.size() == 2048 || bytes > 1500000 ) {
            break;
        }
    }
    return frame;
}

std::string creature_frame::encode( const creature_frame &previous ) const
{
    const bool delta = previous.tick && previous.z == z;
    std::ostringstream buffer;
    JsonOut out( buffer );
    out.start_object();
    out.member( "tick", tick );
    out.member( "z", z );
    if( delta ) {
        out.member( "base", previous.tick );
        // A snapshot establishes a new baseline and never replays old events.
        if( !debris.empty() && debris.back().serial > previous.last_impact ) {
            out.member( "debris" );
            out.start_array();
            for( const auto &fx : debris ) {
                if( fx.serial > previous.last_impact ) {
                    out.start_array();
                    out.write( fx.pos.x() );
                    out.write( fx.pos.y() );
                    out.write( fx.tile );
                    if( fx.shake ) {
                        out.write( true );
                    }
                    out.end_array();
                }
            }
            out.end_array();
        }
        if( !spell_effects.empty() && spell_effects.back().serial > previous.last_impact ) {
            out.member( "spell_fx" );
            out.start_array();
            for( const auto &fx : spell_effects ) {
                if( fx.serial > previous.last_impact ) {
                    out.start_array();
                    out.write( static_cast<int>( fx.color ) );
                    out.write( static_cast<int>( fx.shape ) );
                    out.write( fx.radius );
                    out.write( fx.from.x() );
                    out.write( fx.from.y() );
                    out.write( fx.to.x() );
                    out.write( fx.to.y() );
                    out.end_array();
                }
            }
            out.end_array();
        }
        if( !projectiles.empty() && projectiles.back().serial > previous.last_impact ) {
            // Preserve the four-field trace rows and existing bullet type for
            // older peers. Only the rows emitted by this delta count toward the mask.
            static_assert( fp3d_projectile_fx::limit < 31 );
            int tracer_mask = 0;
            size_t trace_index = 0;
            std::vector<std::array<int, 4>> offsets;
            bool has_offsets = false;
            out.member( "traces" );
            out.start_array();
            for( const auto &fx : projectiles ) {
                if( fx.serial <= previous.last_impact ) {
                    continue;
                }
                // One digit per adjacent step, in row-major order around the previous tile.
                std::string steps;
                steps.reserve( fx.path.size() - 1 );
                for( size_t i = 1; i < fx.path.size(); ++i ) {
                    const auto d = fx.path[i] - fx.path[i - 1];
                    steps.push_back( static_cast<char>( '4' + d.x() + 3 * d.y() ) );
                }
                out.start_array();
                const bool npc_shot = fx.type == fp3d_projectile_fx::kind::npc_bullet;
                if( npc_shot ) {
                    tracer_mask |= 1 << trace_index;
                }
                ++trace_index;
                const auto &ends = fx.offsets;
                const auto pack = []( float value ) {
                    return static_cast<int>( std::lround( value * 1024 ) );
                };
                offsets.push_back( { pack( ends.start[0] ), pack( ends.start[1] ),
                                     pack( ends.end[0] ), pack( ends.end[1] ) } );
                has_offsets |= offsets.back() != std::array<int, 4>{};
                out.write( static_cast<int>( npc_shot ? fp3d_projectile_fx::kind::bullet : fx.type ) );
                out.write( fx.path.front().x() );
                out.write( fx.path.front().y() );
                out.write( steps );
                out.end_array();
            }
            out.end_array();
            if( tracer_mask ) {
                out.member( "tracer_mask", tracer_mask );
            }
            if( has_offsets ) {
                out.member( "trace_offsets", offsets );
            }
        }
        if( !captions.empty() && captions.back().serial > previous.last_impact ) {
            std::vector<std::uint64_t> player_hits;
            out.member( "sct" );
            out.start_array();
            for( const auto &hit : captions ) {
                if( hit.serial <= previous.last_impact ) {
                    continue;
                }
                out.start_array();
                out.write( hit.position.x );
                out.write( hit.position.y );
                out.write( hit.drift.x + 3 * hit.drift.y + 4 );
                out.write( hit.damage );
                out.write( hit.hp );
                out.write( hit.maximum );
                out.write( static_cast<int>( hit.quality ) );
                out.write( hit.part );
                out.end_array();
                if( hit.player ) {
                    player_hits.push_back( hit.player );
                }
            }
            out.end_array();
            if( !player_hits.empty() ) {
                out.member( "player_hits", player_hits );
            }
        }
        // No event may introduce an entity the client did not already see.
        if( !impacts.empty() && impacts.back().serial > previous.last_impact ) {
            out.member( "impacts" );
            out.start_array();
            for( const auto &event : impacts ) {
                if( event.serial <= previous.last_impact || !previous.rows.count( event.entity ) ) {
                    continue;
                }
                out.start_array();
                out.write( event.entity );
                out.write( event.damage );
                out.write( event.hp );
                out.write( event.maximum );
                out.write( event.died );
                out.end_array();
            }
            out.end_array();
            // Only reference an already-known actor, never serialize hidden art.
            out.member( "collapse" );
            out.start_array();
            for( const auto &event : impacts ) {
                if( event.collapse && event.died && event.serial > previous.last_impact &&
                    previous.rows.count( event.entity ) && !rows.count( event.entity ) ) {
                    out.write( event.entity );
                }
            }
            out.end_array();
        }
        out.member( "removed" );
        out.start_array();
        for( const auto &entry : previous.rows ) {
            if( !rows.count( entry.first ) ) {
                out.write( entry.first );
            }
        }
        out.end_array();
    }
    out.member( "actors" );
    out.start_array();
    // Each cached row was encoded by JsonOut above. Only advance the baseline
    // after the ordered channel has accepted the entire message.
    bool first = true;
    for( const auto &[id, row] : rows ) {
        if( delta ) {
            const auto old = previous.rows.find( id );
            if( old != previous.rows.end() && old->second == row ) {
                continue;
            }
        }
        if( !first ) {
            buffer << ',';
        }
        first = false;
        buffer << row;
    }
    out.end_array();
    out.end_object();
    return buffer.str();
}

std::string capture_creatures( const avatar &viewer, std::uint64_t tick )
{
    return creature_frame::capture( viewer, tick ).encode( {} );
}

void peer_view::add_hit( std::uint64_t entity, int damage, int hp, int maximum )
{
    if( entity && damage > 0 && fp3d_compositor::peer_world() ) {
        fp3d_compositor::record_monster_hit( { entity, std::nullopt }, hp <= 0 );
    }
    if( hits.size() >= 64 ) {
        hits.erase( hits.begin() );
    }
    hits.push_back( { entity, damage, hp, maximum, std::chrono::steady_clock::now(), {} } );
}

void apply_item_variant_option( const std::string &id, std::string &variant )
{
    if( variant.empty() || !item::type_is_defined( itype_id( id ) ) ) {
        return;
    }
    const auto kind = item::find_type( itype_id( id ) )->variant_kind;
    if( ( kind == itype_variant_kind::gun && !get_option<bool>( "SHOW_GUN_VARIANTS" ) ) ||
        ( kind == itype_variant_kind::drug && !get_option<bool>( "SHOW_DRUG_VARIANTS" ) ) ) {
        variant.clear();
    }
}

std::string peer_tile::visible_item_variant() const
{
    std::string result = item_variant;
    apply_item_variant_option( item, result );
    return result;
}

// Never send a player's private conditions as part of their outfit.
static const std::array<efftype_id, 7> public_badges = {{
    efftype_id( "onfire" ), efftype_id( "stunned" ), efftype_id( "downed" ),
    efftype_id( "grabbed" ), efftype_id( "webbed" ), efftype_id( "bleed" ), efftype_id( "sleep" )
}};

static bool read_character_appearance( const JsonObject &row, peer_pose &p )
{
    p.flags = row.get_int( "posture", 0 );
    if( row.has_string( "map_color" ) ) {
        const auto color = row.get_string( "map_color" );
        if( color.size() > 64 ) {
            return false;
        }
        p.map_color = color_from_string( color, report_color_error::no );
    }
    const int stance = p.flags & ( peer_pose::running | peer_pose::crouching | peer_pose::prone );
    if( p.flags < 0 || p.flags > 0xffff || ( stance & ( stance - 1 ) ) ||
        ( ( p.flags & peer_pose::driving ) && ( p.flags & peer_pose::passenger ) ) ) {
        return false;
    }
    if( row.has_member( "outfit" ) ) {
        auto &look = p.outfit.emplace();
        look.base = row.get_string( "base" );
        look.male = row.get_bool( "male" );
        if( row.has_member( "badges" ) ) {
            for( const std::string id : row.get_array( "badges" ) ) {
                const bool allowed = std::any_of( public_badges.begin(), public_badges.end(),
                [&]( const efftype_id &effect ) { return effect.str() == id; } );
                if( !allowed || look.badges.size() >= public_badges.size() ||
                    std::find( look.badges.begin(), look.badges.end(), id ) != look.badges.end() ) {
                    return false;
                }
                look.badges.push_back( id );
            }
        }
        if( look.base.empty() || look.base.size() > 256 ) {
            return false;
        }
        for( const JsonArray layer : row.get_array( "outfit" ) ) {
            if( layer.size() != 2 || look.overlays.size() >= player_outfit::layer_limit ) {
                return false;
            }
            auto &entry = look.overlays.emplace_back( layer.get_string( 0 ), layer.get_string( 1 ) );
            if( entry.first.empty() || entry.first.size() > 256 || entry.second.size() > 256 ) {
                return false;
            }
            if( !entry.second.empty() && entry.first.rfind( "wielded_", 0 ) == 0 ) {
                apply_item_variant_option( entry.first.substr( 8 ), entry.second );
            }
        }
    }
    return true;
}

std::pair<double, double> peer_view::creature_position( const creature_pose &actor, double age ) const
{
    const auto &motion = actor.motion;
    if( motion.started == std::chrono::steady_clock::time_point{} ) {
        return { actor.x, actor.y };
    }
    const double elapsed = age + std::chrono::duration<double>( creature_time - motion.started ).count();
    const auto pos = fp3d_realtime_2d_pose::blend( { motion.from_x, motion.from_y, actor.z },
                     { actor.x, actor.y, actor.z }, std::clamp( elapsed / motion.seconds, 0., 1. ) );
    return { pos.x, pos.y };
}

std::string creature_pose::attitude_icon() const
{
    if( attitude.empty() || layers.empty() || layers.front() == "unknown_monster" ) {
        return {};
    }
    return "overlay_" + attitude + ( sees_player ? "_sees_player" : "" );
}

bool peer_view::show_monster_health( const creature_pose &actor,
                                     std::chrono::steady_clock::time_point now ) const
{
    if( !actor.stance.empty() || actor.outfit || actor.health <= 0 || actor.max_health <= 0 ||
        now - creature_time >= std::chrono::seconds( 1 ) || !draw_creature_in_view( *this, actor ) ) {
        return false;
    }
    // The host flag also covers a first snapshot already taken after the hit.
    if( actor.hit_bar.has_value() ) {
        return *actor.hit_bar;
    }
    return std::any_of( hits.begin(), hits.end(), [&]( const auto &hit ) {
        return hit.entity == actor.id && hit.damage > 0 && now - hit.time < std::chrono::seconds( 3 );
    } );
}

bool peer_view::creature_sprite_visible( const creature_pose &actor ) const
{
    if( actor.z != terrain.z ) {
        return false;
    }
    if( actor.actor_only ) {
        return true;
    }
    const auto cell = terrain.cells.find( { static_cast<int>( std::floor( actor.x ) ),
                                            static_cast<int>( std::floor( actor.y ) ) } );
    return cell != terrain.cells.end() && !cell->second.remembered;
}

std::vector<realtime::monster_tether_line> peer_view::monster_tethers(
    const std::vector<peer_pose> &display, std::chrono::steady_clock::time_point now ) const
{
    std::vector<realtime::monster_tether_line> result;
    const double age = std::chrono::duration<double>( now - creature_time ).count();
    if( age > .35 || death_tick ) {
        return result;
    }
    for( const auto &entry : creatures ) {
        const auto &actor = entry.second;
        if( !actor.tether || !creature_sprite_visible( actor ) ) {
            continue;
        }
        const auto target = std::find_if( display.begin(), display.end(), [&]( const peer_pose &p ) {
            return p.id == actor.tether->target && p.z == actor.z && !( p.flags & peer_pose::dead );
        } );
        if( target == display.end() ) {
            continue;
        }
        const auto from = creature_position( actor, age );
        const double dx = target->x - from.first;
        const double dy = target->y - from.second;
        const double span = std::hypot( dx, dy );
        if( span < .05 || span > 12 ) {
            continue;
        }
        // Old visual metadata cannot reveal an actor through fog if a current
        // terrain update removes either endpoint or a piece of the chord.
        bool visible = true;
        const int n = static_cast<int>( std::ceil( span * 5 ) );
        for( int i = 0; i <= n; ++i ) {
            const double t = i / static_cast<double>( n );
            const auto cell = terrain.cells.find( { static_cast<int>( std::floor( from.first + dx * t ) ),
                                                    static_cast<int>( std::floor( from.second + dy * t ) ) } );
            if( cell == terrain.cells.end() || cell->second.remembered ) {
                visible = false;
                break;
            }
            // Cull an old drawable link immediately when a visible wall
            // replaces a clear chord tile before the next actor delta.
            if( !cell->second.first.empty() ) {
                const ter_str_id tile( cell->second.first );
                if( !tile.is_valid() || tile.obj().movecost <= 0 ) {
                    visible = false;
                    break;
                }
            }
        }
        if( visible ) {
            const double t = actor.tether->extension / 100.0;
            result.push_back( { from.first, from.second, from.first + dx * t, from.second + dy * t,
                                actor.z, actor.tether->tongue } );
            if( result.size() == realtime::monster_tether_limit ) {
                break;
            }
        }
    }
    return result;
}

bool peer_view::apply_creatures( const std::string &payload )
{
    try {
        const auto obj = json_loader::from_string( payload ).get_object();
        const auto stamp = obj.get_member( "tick" ).get_uint64();
        const int level = obj.get_int( "z" );
        const auto rows = obj.get_array( "actors" );
        const auto removed_ids = obj.get_array( "removed" );
        const auto impacts = obj.get_array( "impacts" );
        const auto ends = obj.get_array( "collapse" );
        const auto traces = obj.get_array( "traces" );
        const auto offsets = obj.get_array( "trace_offsets" );
        const auto spell_fx_rows = obj.get_array( "spell_fx" );
        const int tracer_mask = obj.get_int( "tracer_mask", 0 );
        const auto caption_rows = obj.get_array( "sct" );
        const auto player_hit_ids = obj.get_array( "player_hits" );
        const auto base = obj.has_member( "base" ) ? obj.get_member( "base" ).get_uint64() : 0;
        if( removed_ids.size() > 2048 || stamp <= creature_tick || level < -32 || level > 32 || rows.size() > 2048 ) {
            return false;
        }
        if( !obj.has_array( "actors" ) || ( base && ( base != creature_tick || level != creature_level ) ) ) {
            return false;
        }
        auto next = base ? creatures : decltype( creatures ){};
        for( auto &entry : next ) {
            auto &p = entry.second;
            if( p.reliable_position ) {
                p.x = p.reliable_position->x;
                p.y = p.reliable_position->y;
                p.left = p.reliable_position->left;
                p.reliable_position.reset();
                p.motion_tick = 0;
            }
        }
        std::set<std::uint64_t> changed;
        for( const JsonValue removed : removed_ids ) {
            const auto id = removed.get_uint64();
            if( !base || !changed.insert( id ).second || !next.erase( id ) ) {
                return false;
            }
        }
        for( const JsonArray row : rows ) {
            if( row.size() != 10 && row.size() != 11 ) {
                return false;
            }
            creature_pose p;
            p.id = row[0].get_uint64();
            p.x = row.get_float( 1 );
            p.y = row.get_float( 2 );
            p.z = level;
            p.left = row[3].get_bool();
            p.health = row.get_int( 5 );
            p.max_health = row.get_int( 6 );
            p.speed = row.get_int( 7 );
            p.stance = row.get_string( 8 );
            if( !p.id || !valid_coordinate( p.x ) || !valid_coordinate( p.y ) ||
                p.health < -1000000 || p.health > 1000000 || p.max_health < 0 ||
                p.max_health > 1000000 || p.stance.size() > 128 ) {
                return false;
            }
            for( const std::string layer : row[4].get_array() ) {
                if( layer.empty() || layer.size() > 256 || p.layers.size() >= 64 ) {
                    return false;
                }
                p.layers.push_back( layer );
            }
            for( const std::string effect : row[9].get_array() ) {
                if( effect.size() > 128 || p.effects.size() >= 32 ) {
                    return false;
                }
                p.effects.push_back( effect );
            }
            if( row.size() == 11 ) {
                const auto details = row.get_object( 10 );
                p.nickname = details.get_string( "name", "" );
                if( p.nickname.size() > 256 || ( !p.nickname.empty() && p.stance.empty() ) ) {
                    return false;
                }
                p.attitude = details.get_string( "attitude" );
                p.sees_player = details.get_bool( "sees_player", false );
                if( details.has_member( "body_size" ) ) {
                    p.size_override = details.get_int( "body_size" );
                    if( !p.stance.empty() || p.layers.empty() || p.layers.front() == "unknown_monster" ||
                        p.size_override < static_cast<int>( creature_size::tiny ) ||
                        p.size_override > static_cast<int>( creature_size::huge ) ) {
                        return false;
                    }
                }
                if( details.has_member( "hit_bar" ) ) {
                    p.hit_bar = details.get_bool( "hit_bar" );
                }
                if( details.has_member( "fall_frame" ) ) {
                    p.fall_frame = details.get_int( "fall_frame" );
                    if( p.fall_frame < realtime::monster_fall::first || p.fall_frame > realtime::monster_fall::last ||
                        !p.stance.empty() || std::find( p.effects.begin(), p.effects.end(), "downed" ) == p.effects.end() ) {
                        return false;
                    }
                }
                if( details.get_bool( "reviving", false ) ) {
                    if( p.fall_frame < 0 || p.layers.empty() || p.layers.front() == "unknown_monster" ) {
                        return false;
                    }
                    p.fall_frame += realtime::life::rise - realtime::monster_fall::first;
                }
                if( details.has_member( "emerging" ) ) {
                    const int phase = details.get_int( "emerging" );
                    if( !realtime::life::rising( phase ) || p.fall_frame >= 0 || !p.stance.empty() ||
                        p.layers.empty() || p.layers.front() == "unknown_monster" || details.has_member( "attack_frame" ) ) {
                        return false;
                    }
                    if( get_option<bool>( "FP3D_CREATURE_ANIMATION" ) ) {
                        p.fall_frame = phase;
                    }
                }
                if( details.has_member( "evolving" ) ) {
                    if( !p.stance.empty() || p.layers.empty() || p.layers.front() == "unknown_monster" ) {
                        return false;
                    }
                    p.evolving = details.get_bool( "evolving" );
                }
                if( details.has_member( "attack_frame" ) ) {
                    p.attack_frame = details.get_int( "attack_frame" );
                    if( p.attack_frame < realtime::monster_attack::first ||
                        p.attack_frame > realtime::monster_attack::maximum || p.fall_frame >= 0 ||
                        p.layers.empty() || p.layers.front() == "unknown_monster" || !p.stance.empty() ) {
                        return false;
                    }
                }
                if( details.has_member( "action_pct" ) ) {
                    const int percent = details.get_int( "action_pct" );
                    if( percent < 0 || percent > 100 ) {
                        return false;
                    }
                    p.action_progress = percent / 100.f;
                    p.melee_windup = details.get_bool( "melee_windup", false );
                }
                p.behavior = details.get_int( "behavior", -1 );
                p.display_name = details.get_string( "display_name", "" );
                if( p.display_name.size() > 256 || p.behavior < -1 ||
                    p.behavior >= ( p.stance.empty() ? static_cast<int>( NUM_MONSTER_ATTITUDES ) :
                                    static_cast<int>( NPCATT_END ) ) ) {
                    return false;
                }
                p.activity = details.get_string( "activity", "" );
                p.speech = details.get_string( "speech", "" );
                if( p.speech.size() > 4096 || ( !p.speech.empty() && p.stance.empty() ) ) {
                    return false;
                }
                p.pet = details.get_bool( "pet", false );
                p.serviceable = details.get_bool( "robot", false );
                p.following = details.get_bool( "following", false );
                p.guarding = details.get_bool( "guarding", false );
                p.speaking = details.get_bool( "speaking", false );
                p.can_talk = details.get_bool( "can_talk", false );
                p.at_camp = details.get_bool( "camp", false );
                p.on_assignment = details.get_bool( "assignment", false );
                p.actor_only = details.get_bool( "actor_only", false );
                if( details.has_member( "grip_link" ) ) {
                    const auto grip = details.get_array( "grip_link" );
                    if( grip.size() != 3 || !p.stance.empty() ) {
                        return false;
                    }
                    const auto target = grip[0].get_uint64();
                    const int extension = grip.get_int( 1 );
                    if( !target || target == p.id || extension < 0 || extension > 100 ) {
                        return false;
                    }
                    p.tether = realtime::monster_tether_ref{ target, extension, grip[2].get_bool() };
                }
                if( p.attitude.size() > 64 || p.activity.size() > 128 ||
                    !read_character_appearance( details, p ) ||
                    ( p.outfit.has_value() != !p.stance.empty() ) ||
                    ( p.outfit && ( p.layers.empty() || p.outfit->base != p.layers.front() ) ) ) {
                    return false;
                }
                for( const JsonArray special : details.get_array( "specials" ) ) {
                    if( special.size() != 3 || p.outfit || p.specials.size() >= 64 ) {
                        return false;
                    }
                    const auto name = special.get_string( 0 );
                    const creature_pose::special_state state{ special.get_int( 1 ), special[2].get_bool() };
                    if( name.empty() || name.size() > 128 || state.cooldown < 0 ||
                        !p.specials.emplace( name, state ).second ) {
                        return false;
                    }
                }
            }
            if( p.layers.empty() || !changed.insert( p.id ).second ) {
                return false;
            }
            next.insert_or_assign( p.id, std::move( p ) );
            if( next.size() > 2048 ) {
                return false;
            }
        }
        if( impacts.size() > 256 || ( !base && impacts.size() != 0 ) ) {
            return false;
        }
        std::set<std::uint64_t> deaths;
        std::set<std::uint64_t> damaged;
        std::vector<creature_impact> events;
        for( const JsonArray row : impacts ) {
            if( row.size() != 5 ) {
                return false;
            }
            const auto id = row[0].get_uint64();
            const int amount = row.get_int( 1 );
            const int hp = row.get_int( 2 );
            const int maximum = row.get_int( 3 );
            const bool died = row[4].get_bool();
            if( !creatures.count( id ) || deaths.count( id ) || amount < 0 || amount > 1000000 ||
                hp < 0 || hp > 1000000 || maximum < 0 || maximum > 1000000 ||
                ( died && ( next.count( id ) || amount ) ) || ( !died && !amount ) ) {
                return false;
            }
            if( died ) {
                deaths.insert( id );
            } else {
                damaged.insert( id );
                events.push_back( { 0, id, amount, hp, maximum, false } );
            }
        }
        std::set<std::uint64_t> collapsing;
        if( ends.size() > deaths.size() ) {
            return false;
        }
        for( const JsonValue value : ends ) {
            const auto id = value.get_uint64();
            if( !deaths.count( id ) || !collapsing.insert( id ).second ) {
                return false;
            }
        }
        std::vector<std::uint64_t> player_hits;
        if( obj.has_member( "player_hits" ) ) {
            if( !base || !obj.has_array( "player_hits" ) || player_hit_ids.size() > caption_rows.size() ||
                player_hit_ids.size() > caption_limit ) {
                return false;
            }
            for( const JsonValue id : player_hit_ids ) {
                player_hits.push_back( id.get_uint64() );
            }
        }
        std::vector<combat_caption> pending_captions;
        if( obj.has_member( "sct" ) ) {
            if( !base || !obj.has_array( "sct" ) || caption_rows.size() > caption_limit ) {
                return false;
            }
            for( const JsonArray row : caption_rows ) {
                if( row.size() != 8 ) {
                    return false;
                }
                const point at( row.get_int( 0 ), row.get_int( 1 ) );
                const int dir = row.get_int( 2 );
                const int damage = row.get_int( 3 );
                const int hp = row.get_int( 4 );
                const int maximum = row.get_int( 5 );
                const int kind = row.get_int( 6 );
                const auto part = row.get_string( 7 );
                if( !valid_coordinate( at.x ) || !valid_coordinate( at.y ) || dir < 0 || dir > 8 ||
                    damage < 1 || damage > 1000000 || hp < 0 || hp > 1000000 ||
                    maximum < 1 || maximum > 1000000 || part.size() > 128 ||
                    ( part.empty() ? ( kind != m_neutral && kind != m_good && kind != m_critical &&
                                      kind != m_headshot && kind != m_grazing ) :
                      ( kind != m_bad || hp || !bodypart_str_id( part ).is_valid() ) ) ) {
                    return false;
                }
                pending_captions.push_back( { stamp, at, point( dir % 3 - 1, dir / 3 - 1 ), damage, hp,
                                              maximum, static_cast<game_message_type>( kind ), part } );
            }
        }
        std::vector<fp3d_debris::burst> fragments;
        if( obj.has_member( "debris" ) ) {
            if( !base || !obj.has_array( "debris" ) ) {
                return false;
            }
            const auto events = obj.get_array( "debris" );
            if( events.size() > fp3d_debris::limit ) {
                return false;
            }
            for( const JsonArray row : events ) {
                if( row.size() != 3 && row.size() != 4 ) {
                    return false;
                }
                const bool shake = row.size() == 4 && row[3].get_bool();
                const tripoint_abs_ms pos( row.get_int( 0 ), row.get_int( 1 ), level );
                const std::string tile = row.get_string( 2 );
                if( !valid_coordinate( pos.x() ) || !valid_coordinate( pos.y() ) ||
                    tile.empty() || tile.size() > 256 ||
                    ( !ter_str_id( tile ).is_valid() && !furn_str_id( tile ).is_valid() &&
                      !( !shake && tile.compare( 0, 3, "vp_" ) == 0 &&
                         vpart_id( tile.substr( 3 ) ).is_valid() ) ) ) {
                    return false;
                }
                fragments.push_back( { pos, tile, stamp, {}, shake } );
            }
        }
        std::vector<fp3d_spell_fx::effect> spells;
        if( obj.has_member( "spell_fx" ) ) {
            using namespace fp3d_spell_fx;
            if( !base || !obj.has_array( "spell_fx" ) ) {
                return false;
            }
            if( spell_fx_rows.size() > fp3d_spell_fx::limit ) {
                return false;
            }
            for( const JsonArray row : spell_fx_rows ) {
                if( row.size() != 7 ) {
                    return false;
                }
                const int color = row.get_int( 0 ), shape = row.get_int( 1 ), radius = row.get_int( 2 );
                const tripoint_abs_ms from( row.get_int( 3 ), row.get_int( 4 ), level );
                const tripoint_abs_ms to( row.get_int( 5 ), row.get_int( 6 ), level );
                if( color < 0 || color >= static_cast<int>( element::count ) ||
                    shape < 0 || shape >= static_cast<int>( form::count ) ||
                    ( shape >= static_cast<int>( form::detonation ) && ( from != to || radius != 0 ) ) ||
                    radius < 0 || radius > max_radius ||
                    !valid_coordinate( from.x() ) || !valid_coordinate( from.y() ) ||
                    !valid_coordinate( to.x() ) || !valid_coordinate( to.y() ) ||
                    square_dist( from, to ) > max_span ) {
                    return false;
                }
                spells.push_back( { from, to, static_cast<element>( color ), static_cast<form>( shape ),
                                    radius, stamp } );
            }
        }
        std::vector<projectile_visual> incoming;
        if( obj.has_member( "traces" ) || tracer_mask || obj.has_member( "trace_offsets" ) ) {
            if( !base || !obj.has_array( "traces" ) ) {
                return false;
            }
            if( traces.size() > fp3d_projectile_fx::limit || tracer_mask < 0 ||
                ( tracer_mask >> traces.size() ) != 0 ) {
                return false;
            }
            for( const JsonArray row : traces ) {
                if( row.size() != 4 ) {
                    return false;
                }
                const int type = row.get_int( 0 );
                const int x = row.get_int( 1 );
                const int y = row.get_int( 2 );
                const auto steps = row.get_string( 3 );
                if( !fp3d_projectile_fx::valid_trace_kind( type ) ||
                    !valid_coordinate( x ) || !valid_coordinate( y ) ||
                    steps.empty() || steps.size() >= max_path_points ) {
                    return false;
                }
                projectile_visual fx{ stamp, static_cast<fp3d_projectile_fx::kind>( type ),
                                      { tripoint_abs_ms( x, y, level ) }, {} };
                if( tracer_mask & ( 1 << incoming.size() ) ) {
                    if( fx.type != fp3d_projectile_fx::kind::bullet ) {
                        return false;
                    }
                    fx.type = fp3d_projectile_fx::kind::npc_bullet;
                }
                for( const char step : steps ) {
                    if( step < '0' || step > '8' || step == '4' ) {
                        return false;
                    }
                    const int code = step - '0';
                    fx.path.push_back( fx.path.back() + point( code % 3 - 1, code / 3 - 1 ) );
                }
                incoming.push_back( std::move( fx ) );
            }
            // Optional for older hosts. Validate all endpoints before applying
            // this frame's damage, poses or visuals. Never extend a ray out of its tile.
            if( obj.has_member( "trace_offsets" ) ) {
                if( offsets.size() != incoming.size() ) {
                    return false;
                }
                size_t index = 0;
                for( const JsonArray row : offsets ) {
                    if( row.size() != 4 ) {
                        return false;
                    }
                    auto &fx = incoming[index++];
                    for( int i = 0; i < 4; ++i ) {
                        const int n = row.get_int( i );
                        if( n < -512 || n > 512 || ( n && !fp3d_projectile_fx::firearm_trace( fx.type ) ) ) {
                            return false;
                        }
                        auto &point = i < 2 ? fx.offsets.start : fx.offsets.end;
                        point[i % 2] = n / 1024.f;
                    }
                }
            }
        }
        // Do not mutate feedback until the complete frame has been validated.
        const auto now = std::chrono::steady_clock::now();
        if( !base || level != creature_level ) {
            collapses.clear();
        }
        realtime::life::expire( collapses, now );
        if( !collapsing.empty() && get_option<bool>( "FP3D_CREATURE_ANIMATION" ) ) {
            for( const auto id : collapsing ) {
                const auto &old = creatures.at( id );
                if( old.outfit || !old.stance.empty() || old.actor_only || old.z != level ||
                    old.layers.empty() || old.layers.front() == "unknown_monster" ) {
                    continue;
                }
                const tripoint_abs_ms pos( int( std::floor( old.x ) ), int( std::floor( old.y ) ), old.z );
                const int down = realtime::life::select( old.fall_frame, false, true );
                realtime::life::append( collapses, { pos, old.layers.front(), id, old.left, now,
                                        down >= 23 && down <= 35, float( old.x - pos.x() - .5 ),
                                        float( old.y - pos.y() - .5 ) } );
            }
        }
        for( const auto &event : events ) {
            if( next.count( event.entity ) || deaths.count( event.entity ) ) {
                add_hit( event.entity, event.damage, event.hp, event.maximum );
            }
        }
        for( const auto &[id, pose] : next ) {
            const auto old = creatures.find( id );
            if( !damaged.count( id ) && old != creatures.end() && old->second.z == pose.z &&
                old->second.max_health == pose.max_health && old->second.health > pose.health ) {
                add_hit( id, old->second.health - pose.health, pose.health, pose.max_health );
            }
        }
        for( auto &hit : hits ) {
            if( deaths.count( hit.entity ) ) {
                const auto &old = creatures.at( hit.entity );
                hit.last_position = std::make_pair( old.x, old.y );
            }
        }
        hits.erase( std::remove_if( hits.begin(), hits.end(), [&]( const auto &hit ) {
            return hit.entity && !next.count( hit.entity ) &&
                   ( !hit.last_position || creature_level != level );
        } ), hits.end() );
        for( auto &[id, pose] : next ) {
            const auto old = creatures.find( id );
            if( old == creatures.end() || old->second.z != pose.z ) {
                pose.motion = { pose.x, pose.y, .1, now };
                continue;
            }
            const auto &prior = old->second;
            if( pose.evolving ) {
                pose.evolution = {};
                if( get_option<bool>( "FP3D_CREATURE_ANIMATION" ) && prior.stance.empty() &&
                    now - creature_time < std::chrono::seconds( 1 ) && !prior.layers.empty() &&
                    prior.layers.front() != "unknown_monster" ) {
                    if( prior.layers.front() != pose.layers.front() ) {
                        pose.evolution = { prior.layers.front(), now };
                    } else {
                        pose.evolution = prior.evolution;
                    }
                }
            }
            if( prior.motion_tick >= stamp ) {
                // A reliable health/appearance delta may trail the latest transform.
                pose.reliable_position = creature_pose::transform{ pose.x, pose.y, pose.left };
                pose.x = prior.x;
                pose.y = prior.y;
                pose.left = prior.left;
                pose.motion_tick = prior.motion_tick;
            }
            if( pose.x == prior.x && pose.y == prior.y ) {
                pose.motion = prior.motion;
                continue;
            }
            const double gap = std::chrono::duration<double>( now - prior.motion.started ).count();
            const double span = !players.empty() && players.front().z == pose.z &&
                                std::max( std::abs( players.front().x - pose.x ),
                                          std::abs( players.front().y - pose.y ) ) > 12 ?
                                std::clamp( gap, .1, .3 ) : .1;
            const auto from = creature_position( prior, std::chrono::duration<double>( now - creature_time ).count() );
            pose.motion = { from.first, from.second, span, now };
        }
        if( !base ) {
            projectiles.clear();
            spell_effects.clear();
            debris.clear();
            captions.vSCT.clear();
        }
        for( const auto id : player_hits ) {
            if( std::any_of( players.begin(), players.end(), [id]( const peer_pose &pose ) {
                return pose.id == id;
            } ) ) {
                fp3d_player_hit::start( id, now );
            }
        }
        if( !pending_captions.empty() ) {
            caption_clock.advance( captions, now - caption_time );
            caption_time = now;
            for( const auto &hit : pending_captions ) {
                if( captions.vSCT.size() + 2 > 2 * caption_limit ) {
                    break;
                }
                add_caption( captions, hit, hit.position );
            }
            caption_clock.reveal_new( captions );
        }
        for( auto &fx : fragments ) {
            if( fp3d_debris::enabled( fx.shake ) ) {
                fx.created = now;
                fp3d_debris::append( debris, fx );
            }
        }
        for( auto &fx : spells ) {
            if( fp3d_spell_fx::enabled( fx.shape ) ) {
                fx.created = now;
                fp3d_spell_fx::append( spell_effects, fx );
            }
        }
        for( auto &fx : incoming ) {
            if( projectiles.size() >= fp3d_projectile_fx::limit ) {
                projectiles.pop_front();
            }
            fx.created = now;
            projectiles.push_back( std::move( fx ) );
        }
        creatures = std::move( next );
        creature_time = now;
        creature_tick = stamp;
        creature_level = level;
        return true;
    } catch( const std::exception & ) {
        return false;
    }
}

thread_local int rendering_season = -1;

void peer_environment::write_changes( JsonOut &out,
                                      const std::optional<peer_environment> &previous ) const
{
    // Keep clock revisions independent of terrain interaction tokens.
    const auto changed = [&]( const char *key, auto field ) {
        if( !previous || ( *previous ).*field != this->*field ) {
            out.member( key, this->*field );
        }
    };
    changed( "seed", &peer_environment::seed );
    changed( "day_minutes", &peer_environment::day_minutes );
    changed( "turn", &peer_environment::turn );
    changed( "season", &peer_environment::season );
    changed( "weather", &peer_environment::weather );
    changed( "temp_c100", &peer_environment::centigrade_hundredths );
    changed( "wind_dir", &peer_environment::wind_direction );
    changed( "wind_speed", &peer_environment::wind_speed );
    changed( "lightning", &peer_environment::lightning );
}

static bool public_mutation_overlay( const mutation_branch &mut )
{
    // Social visibility and vanity don't determine whether a trait has artwork.
    // Use the shared game/mod definitions, never the host's selected tileset.
    if( mut.vanity || mut.visibility > 0 || mut.override_look ) {
        return true;
    }
    if( !mut.player_display || mut.debug || mut.profession || mut.dummy ) {
        return false;
    }
    if( mut.threshold || base_mutation_overlay_ordering.count( mut.id.str() ) ) {
        return true;
    }
    static const std::unordered_set<std::string> appearance_types = {
        "hair_style", "facial_hair", "eye_color", "skin_tone", "EYES", "SKIN", "CLAWS", "BIOLUM"
    };
    for( const std::string &type : mut.types ) {
        if( appearance_types.count( type ) ) {
            return true;
        }
    }
    // These have sprites in shipped packs but lack an overlay_order entry or
    // cosmetic type. Don't expose arbitrary skills, debug traits or NPC flags.
    static const std::unordered_set<std::string> additional_overlays = {
        "ALCMET", "BURROW", "ELECTRORECEPTORS", "INFRARED", "NIGHTVISION3", "TERRIFYING", "TROGLO",
        "DEMON_POSSES", "DRAGON_MAGIC", "DRAGON_SPELLS", "EYEGLEAM", "MANA_LUM", "MANA_SEEKER_BOLTS",
        "MANA_SILENT_SPELL", "MANA_SIPHON_1", "MANA_SIPHON_2", "MANA_SIPHON_3", "MANA_SUBTLE_SPELL",
        "TOE_CLAWS", "WILDSHAPE:BEAR", "WILDSHAPE:DEER", "WILDSHAPE:FISH"
    };
    return additional_overlays.count( mut.id.str() ) != 0;
}

player_outfit player_outfit::capture( const Character &who )
{
    player_outfit result;
    result.male = who.male;
    if( who.is_avatar() ) {
        for( const auto &id : public_badges ) {
            if( who.has_effect( id ) ) {
                result.badges.push_back( id.str() );
            }
        }
    }
    const auto overrides = who.get_functioning_mutations( true, false,
    []( const mutation_branch &mut ) {
        return mut.override_look.has_value();
    } );
    if( !overrides.empty() ) {
        result.base = overrides.front()->override_look->id;
    } else if( who.is_avatar() ) {
        result.base = who.male ? "player_male" : "player_female";
    } else {
        result.base = who.male ? "npc_male" : "npc_female";
    }
    // Movement is explicit below. Do not publish private effect IDs as clothing.
    for( const auto &layer : overrides.empty() ? who.get_overlay_ids() :
         who.get_overlay_ids_when_override_look() ) {
        if( layer.first.rfind( "effect_", 0 ) == 0 || layer.first == who.current_movement_mode().str() ||
            layer.first.empty() || layer.first.size() > 256 || layer.second.size() > 256 ) {
            continue;
        }
        if( layer.first.rfind( "mutation_", 0 ) == 0 ) {
            const trait_id trait( layer.first.substr( layer.first.rfind( "mutation_active_", 0 ) == 0 ?
                                  16 : 9 ) );
            if( trait.is_valid() && !public_mutation_overlay( *trait ) ) {
                continue;
            }
        }
        result.overlays.push_back( layer );
        // get_overlay_ids() honors the host's brand display preferences.
        // Send the underlying style so each viewer can apply their own.
        if( layer.second.empty() && layer.first.rfind( "wielded_", 0 ) == 0 ) {
            if( const auto held = who.get_wielded_item(); held && held->has_itype_variant( false ) ) {
                result.overlays.back().second = held->itype_variant().id;
            }
        }
    }
    if( result.overlays.size() > layer_limit ) {
        // Clothing is ordered inner to outer and the weapon is last. Keep
        // the initial body layers when possible, then the outermost gear.
        auto &layers = result.overlays;
        const auto gear = std::find_if( layers.begin(), layers.end(), []( const auto &layer ) {
            return layer.first.rfind( "worn_", 0 ) == 0 || layer.first.rfind( "wielded_", 0 ) == 0;
        } );
        const auto excess = layers.size() - layer_limit;
        const auto end = std::max( gear, layers.begin() + excess );
        layers.erase( end - excess, end );
    }
    return result;
}

void player_outfit::write_changes( JsonOut &out, const player_outfit *previous ) const
{
    if( previous && *this == *previous ) {
        return;
    }
    out.member( "base", base );
    out.member( "male", male );
    out.member( "outfit", overlays );
    if( !badges.empty() ) {
        out.member( "badges", badges );
    }
}

int peer_pose::posture( const Character &who, const map &area )
{
    static const efftype_id downed( "downed" );
    const bool knocked_down = get_creature_tracker().continuous_projection() && who.has_effect( downed );
    int result = ( who.is_prone() || knocked_down ) ? prone :
                 who.is_crouching() ? crouching : who.is_running() ? running : 0;
    if( who.in_vehicle ) {
        result |= who.controlling_vehicle ? driving : passenger;
    } else if( who.as_avatar() ? realtime::swimming_tile( area, who.pos_bub( area ), *who.as_avatar() ) :
               who.is_underwater() ) {
        result |= swimming;
    }
    if( who.in_sleep_state() ) {
        result |= sleeping;
    }
    if( who.is_hauling() ) {
        result |= hauling;
    }
    if( realtime::offers_glide( who ) ) {
        result |= glider;
    }
    if( who.activity ) {
        result |= busy;
    }
    if( who.is_dead_state() ) {
        result |= dead;
    }
    const auto id = who.realtime_entity_id();
    return result | fp3d_fling::encode( realtime::fling_queue::height( id ),
                                        realtime::fling_queue::moves_on_ground( id ) );
}

fp3d_sprite_walk::gait peer_pose::walking_gait( int posture )
{
    using fp3d_sprite_walk::gait;
    if( posture & ( fp3d_fling::mask | passenger | driving | sleeping | dead | swimming | prone ) ) {
        return gait::idle;
    }
    return posture & running ? gait::run : gait::walk;
}

void peer_view::walk_preview::input( int horizontal, int vertical, double heading,
                                     std::uint64_t sequence )
{
    const double length = std::max( 1., std::hypot( horizontal, vertical ) );
    const double angle = heading * 0.017453292519943295;
    const double vx = ( horizontal * std::cos( angle ) - vertical * std::sin( angle ) ) / length;
    const double vy = ( horizontal * std::sin( angle ) + vertical * std::cos( angle ) ) / length;
    if( vx * dx + vy * dy < .9 ) {
        first_input = sequence;
        blocked = false;
    }
    dx = vx;
    dy = vy;
    if( pending.size() >= 32 ) {
        pending.pop_front();
    }
    pending.push_back( { sequence, dx, dy, std::chrono::steady_clock::now() } );
}

void peer_view::walk_preview::correct( const peer_pose &now, const peer_pose &old, std::uint64_t ack )
{
    if( ( ( now.flags | old.flags ) & fp3d_fling::mask ) || now.id != old.id || now.z != old.z || std::hypot( now.x - old.x, now.y - old.y ) > .85 ||
        now.chassis != old.chassis ) {
        *this = {};
        return;
    }
    if( first_input && ack >= first_input && ack > acknowledged ) {
        blocked = ( now.x - old.x ) * dx + ( now.y - old.y ) * dy <= 0.;
    }
    acknowledged = std::max( acknowledged, ack );
    while( !pending.empty() && pending.front().sequence <= acknowledged ) {
        pending.pop_front();
    }
}

void peer_view::walk_preview::project( peer_pose &pose, std::chrono::steady_clock::time_point now,
                                       double age, int ping )
{
    const double dt = std::chrono::duration<double>( now - frame ).count();
    frame = now;
    constexpr int stationary = fp3d_fling::mask | peer_pose::passenger | peer_pose::driving | peer_pose::sleeping |
                               peer_pose::busy | peer_pose::dead | peer_pose::hauling | peer_pose::swimming;
    if( pose.id != id || pose.z != level || pose.chassis || ( pose.flags & stationary ) ||
        age > .2 || dt > .2 || dt <= 0 || std::hypot( pose.x - x, pose.y - y ) > .85 ) {
        id = pose.id;
        level = pose.z;
        x = pose.x;
        y = pose.y;
        return;
    }
    // Lead by at most a quarter tile, never across the last confirmed tile edge.
    // A stationary acknowledgement suppresses the lead until movement resumes.
    const double lead = blocked ? 0. : std::min( .25, .10 + std::max( 0, ping ) * .001 );
    const auto advance = [lead, dt]( double position, double target, double direction ) {
        const double edge = std::floor( target );
        const double goal = std::clamp( target + direction * lead, edge, edge + .99999 );
        const double next = position + ( goal - position ) * ( 1. - std::exp( -dt * 32. ) );
        return std::abs( next - goal ) < .001 ? goal : next;
    };
    // Reintegrate only unacknowledged intervals from the new authority point.
    // The final projection is still clamped to a confirmed tile, never game state.
    double replay_x = 0, replay_y = 0;
    auto end = now;
    for( auto it = pending.rbegin(); it != pending.rend(); ++it ) {
        const double seconds = std::clamp( std::chrono::duration<double>( end - it->time ).count(),
                                           0., .12 );
        replay_x += it->dx * seconds * 2.4375;
        replay_y += it->dy * seconds * 2.4375;
        end = it->time;
    }
    const double scale = std::max( lead, std::hypot( replay_x, replay_y ) );
    pose.x = x = advance( x, pose.x, scale > 0 ? replay_x / scale : 0. );
    pose.y = y = advance( y, pose.y, scale > 0 ? replay_y / scale : 0. );
}

bool peer_view::input_changed( const fp3d_net::held_motion &held, bool primary, bool targeting ) const
{
    return !last_held || held.x != last_held->x || held.y != last_held->y ||
           held.stance != last_held->stance || held.brake != last_held->brake ||
           held.auto_melee != last_held->auto_melee || primary != sent_primary || targeting != sent_targeting;
}

bool peer_view::flush_motion( const std::string &connection )
{
    using namespace std::chrono_literals;
    const auto now = std::chrono::steady_clock::now();
    if( !sampled || now - sampled_at > 120ms || death_tick || input_ack < reliable_barrier ||
        !fp3d_multiplayer::hybrid( connection ) ) {
        return false;
    }
    auto held = *sampled;
    // service() may have just repeated the previous frame's held sample.
    // Let a newly drawn direction, stop or brake replace it immediately.
    const bool changed = input_changed( held, false, false );
    if( !changed && now < next_input ) {
        return true;
    }
    if( !changed && last_held && !held.x && !held.y && !held.brake &&
        held.camera == last_held->camera && now - last_input_sent < 150ms ) {
        return true;
    }
    held.sequence = sequence + 1;
    held.version = version;
    if( !fp3d_multiplayer::send_fast( connection, fp3d_net::fast_kind::input, std::max( tick, spatial_tick ),
                             fp3d_net::encode_input( held ) ) ) {
        return false;
    }
    ++sequence;
    const auto interval = fp3d_multiplayer::traffic_stats( connection ).loss > 5 ? 32ms : 25ms;
    next_input = changed ? now + interval : std::max( next_input + interval, now + 1ms );
    last_held = held;
    last_input_sent = now;
    preview.input( held.x, held.y, held.camera, sequence );
    return true;
}

void peer_view::apply_fast( const fp3d_net::fast_message &msg, double jitter_ms )
{
    using fp3d_net::fast_kind;
    if( !msg.tick || players.empty() || death_tick ) {
        return;
    }
    const auto batch = fp3d_net::decode_motion( msg.type, msg.bytes );
    if( !batch ) {
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    const double cushion = std::clamp( jitter_ms * .0015, 0., .10 );
    if( msg.type == fast_kind::actors ) {
        for( const auto &m : batch->rows ) {
            auto it = creatures.find( m.id );
            if( it == creatures.end() || it->second.z != m.z ||
                msg.tick <= std::max( creature_tick, it->second.motion_tick ) ) {
                continue;
            }
            auto &actor = it->second;
            if( !actor.reliable_position ) {
                actor.reliable_position = creature_pose::transform{ actor.x, actor.y, actor.left };
            }
            actor.motion_tick = msg.tick;
            actor.left = m.left;
            if( m.x == actor.x && m.y == actor.y ) {
                continue;
            }
            const auto from = creature_position( actor, std::chrono::duration<double>( now - creature_time ).count() );
            const bool distant = std::hypot( m.x - players.front().x, m.y - players.front().y ) > 12;
            actor.motion = { from.first, from.second, ( distant ? .15 : .05 ) + cushion, now };
            actor.x = m.x;
            actor.y = m.y;
        }
        return;
    }
    if( msg.type == fast_kind::vehicles ) {
        if( msg.tick <= std::max( tick, terrain.vehicle_tick ) ) {
            return;
        }
        // Packets contain independent subsets of the fleet. A later tick for
        // one chassis must not advance the clock of any other chassis.
        for( const auto &m : batch->rows ) {
            if( terrain.vehicles.count( m.id ) && m.z == terrain.z ) {
                record_chassis( m.id, { { m.x, m.y, m.heading }, m.z, m.pivot_x, m.pivot_y,
                                        msg.tick, now, {}, .05 + cushion } );
            }
        }
        for( auto &p : players ) {
            const auto car = current_chassis.find( p.chassis );
            if( car != current_chassis.end() && car->second.stamp == msg.tick ) {
                car->second.bind_rider( p );
            }
        }
        return;
    }
    if( msg.type != fast_kind::players || msg.tick <= std::max( tick, spatial_tick ) ||
        batch->rows.front().id != players.front().id || batch->rows.front().z != players.front().z ) {
        return;
    }
    const double gap = std::chrono::duration<double>( now - pose_time ).count();
    previous = players;
    for( const auto &m : batch->rows ) {
        for( auto &p : players ) {
            if( p.id == m.id && p.z == m.z && !( p.flags & peer_pose::dead ) ) {
                p.x = m.x;
                p.y = m.y;
                p.position_tick = msg.tick;
                const auto car = current_chassis.find( p.chassis );
                if( car != current_chassis.end() ) {
                    car->second.bind_rider( p );
                }
                p.left = m.left;
                constexpr int transient = fp3d_fling::mask | peer_pose::running | peer_pose::crouching | peer_pose::prone |
                                          peer_pose::swimming;
                p.flags = ( p.flags & ~transient ) | ( m.posture & transient );
            }
        }
    }
    input_ack = std::max( input_ack, batch->ack );
    preview.correct( players.front(), previous.front(), input_ack );
    const double interval = .05 + std::max( cushion, std::min( .08, std::abs( gap - .05 ) ) );
    interpolation_seconds = .8 * interpolation_seconds + .2 * interval;
    pose_time = now;
    spatial_tick = msg.tick;
}

static void update_guest_portrait( const peer_view &view, inventory_snapshot &menu )
{
    // The inventory also carries a legacy portrait resolved with the host's
    // tileset. Prefer the viewer's own logical outfit whenever available.
    if( !tilecontext || !tilecontext->is_valid() || view.players.empty() ||
        !view.players.front().outfit ) {
        return;
    }
    const auto &look = *view.players.front().outfit;
    auto &layers = menu.portrait_layers;
    layers.clear();
    layers.push_back( look.base );
    for( const auto &layer : look.overlays ) {
        std::string id;
        if( tilecontext->find_overlay_looks_like( look.male, layer.first, layer.second, id ) ) {
            layers.push_back( std::move( id ) );
        }
    }
}

static void update_guest_minimap( const peer_view &view, inventory_snapshot &menu )
{
    auto &frame = menu.minimap;
    frame.tiles.clear();
    frame.actors.clear();
    if( view.players.empty() ) {
        return;
    }
    const auto &self = view.players.front();
    const int cx = static_cast<int>( std::floor( self.x ) );
    const int cy = static_cast<int>( std::floor( self.y ) );
    frame.night_vision = view.terrain.night_vision;
    if( view.terrain.z == self.z ) {
        for( const auto &[pos, tile] : view.terrain.cells ) {
            if( std::abs( pos.first - cx ) > radius_x || std::abs( pos.second - cy ) > radius_y ) {
                continue;
            }
            const ter_str_id terrain( tile.first );
            nc_color color = terrain.is_valid() ? terrain->color() : c_dark_gray;
            if( !tile.second.empty() && furn_str_id( tile.second ).is_valid() ) {
                color = furn_str_id( tile.second )->color();
            }
            if( tile.vehicle.compare( 0, 3, "vp_" ) == 0 ) {
                const auto end = tile.vehicle.find( vehicles::variant_separator, 3 );
                const vpart_id part( tile.vehicle.substr( 3, end - 3 ) );
                if( part.is_valid() ) {
                    color = part->color;
                }
            }
            frame.tiles.push_back( { point( pos.first - cx, pos.second - cy ), color,
                                     tile.light == lit_level::LOW, tile.remembered } );
        }
    }
    for( const auto &player : view.players ) {
        if( player.z != self.z || ( player.flags & peer_pose::dead ) ) {
            continue;
        }
        const int x = static_cast<int>( std::floor( player.x ) );
        const int y = static_cast<int>( std::floor( player.y ) );
        if( &player != &self ) {
            const auto cell = view.terrain.cells.find( { x, y } );
            if( view.terrain.z != self.z || cell == view.terrain.cells.end() || cell->second.remembered ||
                std::abs( x - cx ) > radius_x || std::abs( y - cy ) > radius_y ) {
                continue;
            }
        }
        frame.actors.push_back( { point( x - cx, y - cy ), player.map_color.value_or( c_white ) } );
    }
    if( std::chrono::steady_clock::now() - view.creature_time > std::chrono::seconds( 1 ) ) {
        return;
    }
    for( const auto &entry : view.creatures ) {
        const auto &actor = entry.second;
        if( actor.actor_only || !view.creature_sprite_visible( actor ) || actor.z != self.z ) {
            continue;
        }
        const int x = static_cast<int>( std::floor( actor.x ) );
        const int y = static_cast<int>( std::floor( actor.y ) );
        if( x == cx && y == cy ) {
            continue;
        }
        nc_color color = c_light_red;
        if( actor.stance.empty() && !actor.layers.empty() && actor.layers.front() != "unknown_monster" ) {
            const mtype_id type( actor.layers.front() );
            if( type.is_valid() ) {
                color = type->color;
            }
        } else if( !actor.stance.empty() ) {
            color = actor.following ? c_light_green : c_pink;
        }
        if( std::abs( x - cx ) <= radius_x && std::abs( y - cy ) <= radius_y ) {
            const bool hostile = actor.stance.empty() &&
                                 ( actor.behavior == MATT_ATTACK || actor.behavior == MATT_FOLLOW );
            frame.actors.push_back( { point( x - cx, y - cy ), actor.map_color.value_or( color ), hostile } );
        }
    }
}

bool peer_view::apply_poses( const std::string &payload )
{
    try {
        const auto obj = json_loader::from_string( payload ).get_object();
        const auto next_tick = obj.get_member( "tick" ).get_uint64();
        vehicle_samples motions;
        if( obj.has_member( "chassis_motion" ) ) {
            const auto rows = obj.get_array( "chassis_motion" );
            if( rows.size() > 256 ) {
                return false;
            }
            for( const JsonArray row : rows ) {
                if( row.size() != 7 ) {
                    return false;
                }
                const auto id = row[0].get_uint64();
                motion_sample frame{ { row.get_float( 1 ), row.get_float( 2 ), row.get_float( 3 ) },
                                     row.get_int( 4 ), row.get_int( 5 ), row.get_int( 6 ) };
                if( !id || !valid_coordinate( frame.pose.x ) || !valid_coordinate( frame.pose.y ) ||
                    !std::isfinite( frame.pose.heading ) || std::abs( frame.pose.heading ) > 720 ||
                    frame.z < -OVERMAP_DEPTH || frame.z > OVERMAP_HEIGHT ||
                    frame.pivot_x < -512 || frame.pivot_x > 512 || frame.pivot_y < -512 || frame.pivot_y > 512 ||
                    !motions.emplace( id, frame ).second ) {
                    obj.allow_omitted_members();
                    return false;
                }
            }
        }
        std::optional<float> progress;
        if( obj.has_member( "attack_progress" ) ) {
            progress = obj.get_float( "attack_progress" );
            if( !std::isfinite( *progress ) || *progress < 0.f || *progress > 1.f ) {
                obj.allow_omitted_members();
                return false;
            }
        }
        const auto hit = obj.has_member( "hit_seq" ) ? obj.get_member( "hit_seq" ).get_uint64() : 0;
        const auto next_water = obj.has_member( "water_prompt" ) ?
                                obj.get_member( "water_prompt" ).get_uint64() : 0;
        const auto replies = obj.has_member( "respawn_replies" ) ?
                             obj.get_member( "respawn_replies" ).get_uint64() : 0;
        std::uint64_t next_death = 0;
        respawn_targets candidates;
        const bool use_room_start = obj.get_bool( "room_start", false );
        bool failed = false;
        if( obj.has_member( "death_tick" ) ) {
            next_death = obj.get_member( "death_tick" ).get_uint64();
            failed = obj.get_bool( "respawn_failed" );
            const auto choices = obj.get_array( "respawn_targets" );
            if( !next_death || next_death > next_tick || choices.size() > 64 ) {
                obj.allow_omitted_members();
                return false;
            }
            for( const JsonObject row : choices ) {
                const auto id = row.get_member( "id" ).get_uint64();
                const auto name = row.get_string( "name" );
                if( !id || name.empty() || name.size() > 256 ) {
                    obj.allow_omitted_members();
                    return false;
                }
                candidates.emplace_back( id, name );
            }
        }
        const int next_range = obj.get_int( "aim_range", 0 );
        const auto next_weapon = obj.get_string( "reach_weapon", "" );
        const int next_cue = obj.get_int( "reach_cue", 0 );
        const auto next_strike = obj.has_member( "reach_strike" ) ?
                                 obj.get_member( "reach_strike" ).get_uint64() : 0;
        if( next_weapon.size() > 256 || ( !next_weapon.empty() && next_range < 2 ) ||
            next_cue < 0 || next_cue > static_cast<int>( modern_reach::cue::blocked ) ||
            ( next_weapon.empty() && ( next_cue || next_strike ) ) ) {
            obj.allow_omitted_members();
            return false;
        }
        std::optional<float> next_steadiness;
        if( obj.has_member( "steadiness" ) ) {
            next_steadiness = obj.get_float( "steadiness" );
        }
        if( next_range < 0 || next_range > 64 || ( next_steadiness &&
            ( !std::isfinite( *next_steadiness ) || *next_steadiness < 0.f || *next_steadiness > 1.f ) ) ) {
            obj.allow_omitted_members();
            return false;
        }
        const auto next_version = obj.get_member( "version" ).get_uint64();
        const auto ack = obj.has_member( "ack" ) ? obj.get_member( "ack" ).get_uint64() : 0;
        std::vector<peer_pose> next;
        bool self_outfit_received = false;
        const auto actors = obj.get_array( "players" );
        if( actors.size() > fp3d_net::max_members ) {
            obj.allow_omitted_members();
            return false;
        }
        for( const JsonObject row : actors ) {
            peer_pose p;
            p.id = row.get_member( "id" ).get_uint64();
            p.x = row.get_float( "x" );
            p.y = row.get_float( "y" );
            p.z = row.get_int( "z" );
            p.nickname = row.get_string( "name" );
            if( row.has_member( "attack_progress" ) ) {
                const float value = row.get_float( "attack_progress" );
                if( !std::isfinite( value ) || value < 0.f || value > 1.f ) {
                    row.allow_omitted_members();
                    obj.allow_omitted_members();
                    return false;
                }
                p.attack_progress = value;
            }
            if( row.has_member( "job" ) ) {
                p.job.activity = row.get_string( "job" );
                p.job.work = row.get_member( "assignment" ).get_uint64();
                p.job.helping = row.get_member( "helping" ).get_uint64();
                p.job.participants = row.get_int( "crew" );
                p.job.listening = row.get_bool( "listening", false );
                if( p.job.activity.size() > 128 || p.job.participants < 1 ||
                    p.job.participants > static_cast<int>( fp3d_net::max_members ) ||
                    ( p.job.helping && p.job.work ) ) {
                    row.allow_omitted_members();
                    obj.allow_omitted_members();
                    return false;
                }
            }
            p.left = row.get_bool( "left" );
            if( !p.id || !valid_coordinate( p.x ) || !valid_coordinate( p.y ) ||
                p.nickname.size() > 96 || p.z < -32 || p.z > 32 ) {
                return false;
            }
            if( std::any_of( next.begin(), next.end(), [&]( const peer_pose &seen ) {
                return seen.id == p.id;
            } ) ) {
                return false;
            }
            if( !read_character_appearance( row, p ) ) {
                return false;
            }
            if( row.has_member( "drag" ) ) {
                const auto drag = row.get_array( "drag" );
                if( drag.size() != 4 || std::abs( drag.get_int( 0 ) + .5 - p.x ) > 2.51 ||
                    std::abs( drag.get_int( 1 ) + .5 - p.y ) > 2.51 ||
                    drag.get_int( 2 ) < -1 || drag.get_int( 2 ) > 1 ||
                    drag.get_int( 3 ) < -1 || drag.get_int( 3 ) > 1 ||
                    ( !drag.get_int( 2 ) && !drag.get_int( 3 ) ) ) {
                    row.allow_omitted_members();
                    obj.allow_omitted_members();
                    return false;
                }
                p.drag = realtime::furniture_drag{
                    tripoint_abs_ms( drag.get_int( 0 ), drag.get_int( 1 ), p.z ),
                    point( drag.get_int( 2 ), drag.get_int( 3 ) )
                };
            }
            if( row.has_member( "rider" ) ) {
                const auto seat = row.get_array( "rider" );
                if( !( p.flags & ( peer_pose::driving | peer_pose::passenger ) ) || seat.size() != 3 ) {
                    row.allow_omitted_members();
                    return false;
                }
                p.chassis = seat[0].get_uint64();
                p.mount_x = seat.get_int( 1 );
                p.mount_y = seat.get_int( 2 );
                if( !p.chassis || p.mount_x < -4096 || p.mount_x > 4096 ||
                    p.mount_y < -4096 || p.mount_y > 4096 ) {
                    row.allow_omitted_members();
                    return false;
                }
            }
            if( next.empty() ) {
                self_outfit_received = p.outfit.has_value();
            }
            if( !p.outfit ) {
                if( row.has_member( "layers" ) ) {
                    // Older rooms supply already resolved sprites.
                    for( const std::string layer : row.get_array( "layers" ) ) {
                        if( layer.empty() || layer.size() > 256 || p.layers.size() >= 64 ) {
                            return false;
                        }
                        p.layers.push_back( layer );
                    }
                    if( p.layers.empty() ) {
                        return false;
                    }
                } else {
                    const auto old = std::find_if( players.begin(), players.end(), [&]( const peer_pose &pose ) {
                        return pose.id == p.id;
                    } );
                    if( old == players.end() || !old->outfit || row.has_member( "base" ) || row.has_member( "male" ) ) {
                        return false;
                    }
                    p.outfit = old->outfit;
                }
            }
            next.push_back( std::move( p ) );
        }
        if( next.empty() || !next_tick || next_tick < tick || next_version < version ) {
            return false;
        }
        const auto refusal = obj.get_string( "spell_refusal", "" );
        const auto notice = obj.get_string( "notice", "" );
        const int notice_type = obj.get_int( "notice_type", m_neutral );
        if( notice.size() > 15000 || notice_type < 0 || notice_type >= num_game_message_type ) {
            return false;
        }
        std::vector<sounds::heard_effect> effects;
        std::uint64_t audio = 0;
        if( obj.has_member( "audio" ) || obj.has_member( "audio_seq" ) ) {
            audio = obj.get_member( "audio_seq" ).get_uint64();
            const auto batch = obj.get_array( "audio" );
            if( !audio || batch.size() == 0 || batch.size() > 24 ) {
                return false;
            }
            for( const JsonArray row : batch ) {
                if( row.size() != 7 ) {
                    return false;
                }
                sounds::heard_effect effect{ row.get_string( 0 ), row.get_string( 1 ), row.get_string( 2 ),
                                             row[3].get_bool(), row[4].get_bool(), row.get_int( 5 ), row.get_int( 6 ) };
                if( effect.id.empty() || effect.id.size() > 128 || effect.variant.size() > 256 ||
                    ( !effect.season.empty() && effect.season != "spring" && effect.season != "summer" &&
                      effect.season != "autumn" && effect.season != "winter" ) ||
                    effect.volume <= 0 || effect.volume > 100 || effect.bearing < -1 ||
                    effect.bearing >= 360 || ( effect.bearing >= 0 && effect.id != "plmove" ) ) {
                    return false;
                }
                effects.push_back( std::move( effect ) );
            }
        }
        auto updated = environment;
        if( obj.has_member( "seed" ) || updated ) {
            const bool full = obj.has_member( "seed" );
            peer_environment state = updated.value_or( peer_environment{} );
            if( full ) {
                const auto seed = obj.get_member( "seed" ).get_uint64();
                if( seed > std::numeric_limits<unsigned>::max() || ( updated && updated->seed != seed ) ) {
                    return false;
                }
                state.seed = static_cast<unsigned>( seed );
            }
            const auto read = [&]( const char *key, auto &value ) {
                return ( !full && !obj.has_member( key ) ) || obj.read( key, value );
            };
            if( !read( "day_minutes", state.day_minutes ) || !read( "turn", state.turn ) ||
                !read( "season", state.season ) || !read( "weather", state.weather ) ||
                !read( "temp_c100", state.centigrade_hundredths ) ||
                !read( "wind_dir", state.wind_direction ) || !read( "wind_speed", state.wind_speed ) ||
                !read( "lightning", state.lightning ) ||
                state.day_minutes < world_simulation_settings::min_day_minutes ||
                state.day_minutes > world_simulation_settings::max_day_minutes ||
                state.season < 0 || state.season >= NUM_SEASONS ||
                state.weather.empty() || state.weather.size() > 256 ||
                state.wind_direction < 0 || state.wind_direction > 360 || state.wind_speed < 0 ) {
                return false;
            }
            updated = std::move( state );
        }
        if( obj.has_object( "hud" ) ) {
            const auto wire = obj.get_object( "hud" );
            if( wire.has_member( "survey" ) ) {
                const auto survey = wire.get_member( "survey" ).get_uint64();
                if( inventory ) {
                    inventory->latest_survey = std::max( inventory->latest_survey, survey );
                }
            }
            wire.allow_omitted_members();
            fp3d_hud::data data;
            vehicle_dashboard next_dashboard;
            if( !next_dashboard.read( wire, data ) ) {
                return false;
            }
            const int latency = wire.get_int( "ping" );
            data.day_time = wire.get_string( "time" );
            data.temperature = wire.get_string( "temp" );
            data.status = wire.get_string( "summary", "" );
            if( wire.has_array( "classic_rows" ) ) {
                const JsonArray rows = wire.get_array( "classic_rows" );
                if( rows.size() > 32 ) {
                    return false;
                }
                for( const std::string row : rows ) {
                    data.expanded.push_back( remove_color_tags( row ) );
                }
            }
            data.mission = wire.get_string( "mission" );
            if( wire.has_array( "compass" ) ) {
                const auto markers = wire.get_array( "compass" );
                if( markers.size() > 64 ) {
                    return false;
                }
                for( const JsonArray row : markers ) {
                    if( row.size() != 7 || !std::isfinite( row.get_float( 0 ) ) ||
                        std::abs( row.get_float( 0 ) ) > 360 || row.get_int( 1 ) < 0 ||
                        row.get_int( 5 ) < 0 || row.get_int( 5 ) > 127 ) {
                        return false;
                    }
                    if( fp3d_hud::navigation_enabled() ) {
                        data.map_markers.push_back( { static_cast<float>( row.get_float( 0 ) ),
                                                      row.get_int( 1 ), static_cast<unsigned char>( row.get_int( 2 ) ),
                                                      static_cast<unsigned char>( row.get_int( 3 ) ),
                                                      static_cast<unsigned char>( row.get_int( 4 ) ),
                                                      static_cast<char>( row.get_int( 5 ) ), row[6].get_bool() } );
                    }
                }
            }
            data.movement_mode = wire.get_string( "movement" );
            data.nearby_sound = wire.get_string( "noise" );
            std::vector<sounds::realtime_sound_marker> heard;
            if( wire.has_member( "sounds" ) ) {
                const auto markers = wire.get_array( "sounds" );
                if( markers.size() > 128 ) {
                    return false;
                }
                for( const JsonArray row : markers ) {
                    if( row.size() != 4 ) {
                        return false;
                    }
                    const tripoint_abs_ms pos( row.get_int( 0 ), row.get_int( 1 ), row.get_int( 2 ) );
                    const double opacity = row.get_float( 3 );
                    if( pos.x() < -1000000000 || pos.x() > 1000000000 ||
                        pos.y() < -1000000000 || pos.y() > 1000000000 ||
                        pos.z() < -32 || pos.z() > 32 ||
                        !std::isfinite( opacity ) || opacity < 0 || opacity > 1 ) {
                        return false;
                    }
                    heard.push_back( { pos, static_cast<float>( opacity ) } );
                }
            }
            data.weapon_mode = wire.get_string( "weapon_mode", "" );
            std::vector<weapon_mode::option> next_choices;
            if( wire.has_array( "weapon_choices" ) ) {
                for( const JsonArray row : wire.get_array( "weapon_choices" ) ) {
                    if( row.size() != 4 || next_choices.size() >= 32 || row.get_string( 0 ).size() > 256 ||
                        row.get_string( 1 ).size() > 512 || row.get_string( 2 ).size() > 2048 ) {
                        return false;
                    }
                    const int state = row.get_int( 3 );
                    if( state < 0 || state > 2 ) {
                        return false;
                    }
                    next_choices.push_back( { row.get_string( 0 ), row.get_string( 1 ),
                                              row.get_string( 2 ), state == 1, state == 2 } );
                }
            }
            data.held_item_icon = { wire.get_string( "held" ), wire.get_string( "variant" ) };
            auto next_sprite = wire.get_string( "held_sprite", "" );
            if( data.held_item_icon.id.size() > 256 || data.held_item_icon.variant.size() > 256 ||
                next_sprite.size() > 256 || ( !next_sprite.empty() &&
                    ( data.held_item_icon.id != "corpse" || next_sprite.rfind( "corpse_", 0 ) != 0 ) ) ) {
                return false;
            }
            apply_item_variant_option( data.held_item_icon.id, data.held_item_icon.variant );
            data.held_two_handed.reset();
            if( !data.held_item_icon.id.empty() && wire.has_member( "held_two_handed" ) ) {
                data.held_two_handed = wire.get_bool( "held_two_handed" );
            }
            const bool wand_empty = wire.get_bool( "wand_empty", false );
            std::vector<std::string> spell_sources;
            if( wire.has_array( "spell_sources" ) ) {
                const auto sources = wire.get_array( "spell_sources" );
                if( sources.size() > 16 ) {
                    return false;
                }
                for( const std::string type : sources ) {
                    spell_sources.push_back( type );
                }
            }
            if( wire.has_array( "bar" ) ) {
                data.active_slot = wire.get_int( "active" );
                const auto bar = wire.get_array( "bar" );
                if( data.active_slot < 0 || data.active_slot >= 8 || bar.size() != 8 ) {
                    return false;
                }
                for( const JsonArray row : bar ) {
                    if( row.size() != 2 || row.get_string( 0 ).size() > 256 || row.get_string( 1 ).size() > 256 ) {
                        return false;
                    }
                    data.hotbar_icons.push_back( { row.get_string( 0 ), row.get_string( 1 ) } );
                    auto &icon = data.hotbar_icons.back();
                    apply_item_variant_option( icon.id, icon.variant );
                }
            }
            data.weapon_status = wire.get_string( "weapon" );
            data.weapon_empty = wire.get_bool( "empty" );
            for( const std::string warning : wire.get_array( "warnings" ) ) {
                if( warning.size() > 512 || data.warnings.size() >= 16 ) {
                    return false;
                }
                data.warnings.push_back( warning );
            }
            for( const JsonArray row : wire.get_array( "effects" ) ) {
                if( row.size() != 2 || data.effect_icons.size() >= 128 ) {
                    return false;
                }
                data.effect_icons.push_back( { row.get_string( 0 ), row.get_string( 1 ) } );
            }
            // Same anatomical order as capture_impl, also for older hosts.
            const bodypart_str_id *const parts[] = { &body_part_head, &body_part_torso, &body_part_arm_l,
                                                     &body_part_arm_r, &body_part_leg_l, &body_part_leg_r };
            for( const JsonArray row : wire.get_array( "body" ) ) {
                if( row.size() != 3 || row.get_int( 1 ) < 0 || row.get_int( 1 ) > 1000000 ||
                    row.get_int( 0 ) < -1000000 || row.get_int( 0 ) > 1000000 ) {
                    return false;
                }
                if( data.body_regions.size() >= std::size( parts ) ) {
                    return false;
                }
                const auto part = parts[data.body_regions.size()]->id();
                data.body_regions.push_back( { body_part_name( part ), row.get_int( 0 ), row.get_int( 1 ),
                    color_from_string( row.get_string( 2 ), report_color_error::no ) } );
            }
            for( const JsonArray row : wire.get_array( "status" ) ) {
                if( row.size() != 4 || !std::isfinite( row.get_float( 2 ) ) ||
                    row.get_float( 2 ) < 0 || row.get_float( 2 ) > 1 ) {
                    return false;
                }
                data.status_entries.push_back( { row.get_string( 0 ), row.get_string( 1 ),
                    static_cast<float>( row.get_float( 2 ) ), static_cast<unsigned>( row.get_int( 3 ) ) } );
            }
            if( data.body_regions.size() != 6 || data.status_entries.size() != 5 ) {
                return false;
            }
            if( wire.has_member( "mana" ) ) {
                const auto pool = wire.get_array( "mana" );
                if( pool.size() != 2 || !pool.has_int( 0 ) || !pool.has_int( 1 ) ||
                    pool.get_int( 1 ) < 0 ) {
                    return false;
                }
                data.append_mana( pool.get_int( 0 ), pool.get_int( 1 ) );
            }
            std::optional<fp3d_hud::activity_view> next_work;
            std::string next_id;
            if( wire.has_array( "work" ) ) {
                const auto row = wire.get_array( "work" );
                next_id = row.get_string( 0 );
                const float fraction = row.get_float( 2 );
                if( ( row.size() != 5 && row.size() != 6 && row.size() != 8 ) ||
                    ( row.size() != 8 && !peer_activity_visible( next_id ) && !wire.has_member( "work_speed" ) ) ||
                    next_id.empty() || next_id.size() > 256 ||
                    row.get_string( 1 ).size() > 4096 || row.get_string( 3 ).size() > 256 ||
                    !std::isfinite( fraction ) || fraction < -1 || fraction > 1 ) {
                    return false;
                }
                next_work = fp3d_hud::activity_view{ row.get_string( 1 ), "hammer", std::nullopt,
                            row.get_string( 3 ), row[4].get_bool() };
                if( wire.has_member( "work_speed" ) ) {
                    next_work->speed_offer = wire.get_member( "work_speed" ).get_uint64();
                    next_work->accelerated = wire.get_bool( "work_accelerated", false );
                }
                if( row.size() == 8 ) {
                    next_work->assisting = { row[6].get_uint64(), row[7].get_uint64() };
                    if( !next_work->assisting.entity || !next_work->assisting.work ) {
                        return false;
                    }
                }
                if( row.size() >= 6 ) {
                    next_work->icon = row.get_string( 5 );
                    if( next_work->icon.size() > 256 ) {
                        return false;
                    }
                }
                if( !next_work->assisting.entity ) {
                    if( const char *title = fp3d_hud::personal_activity_title( next_id,
                                             next_work->icon == "acoustic_guitar" ) ) {
                        next_work->title = title;
                    }
                }
                if( next_id == "sleep" || next_id == "ACT_TRY_SLEEP" ) {
                    next_work->sleeping = next_id == "sleep";
                    next_work->icon = "rollmat";
                }
                if( fraction >= 0 ) {
                    next_work->progress = fraction;
                }
            }
            selection_list offered;
            offered.cable = wire.has_member( "link_job" );
            if( offered.cable || wire.has_member( "pull_job" ) ) {
                offered.assignment = wire.get_member( offered.cable ? "link_job" : "pull_job" ).get_uint64();
                const auto options = wire.get_array( offered.cable ? "link_options" : "pull_options" );
                if( !offered.assignment || options.size() > 64 ) {
                    return false;
                }
                const bool paged = offered.cable && wire.has_member( "link_first" );
                if( paged ) {
                    offered.link_first = wire.get_member( "link_first" ).get_uint64();
                    offered.link_more = wire.get_bool( "link_more" );
                    constexpr auto width = vehicle_session::link_page_size;
                    if( offered.link_first % width || options.size() > width ||
                        ( offered.link_more && options.size() != width ) ||
                        ( offered.link_first && !options.size() ) ) {
                        return false;
                    }
                }
                for( const JsonArray option : options ) {
                    if( option.size() != 4 || !option[0].get_uint64() || option.get_string( 1 ).size() > 1024 ||
                        !std::isfinite( option.get_float( 2 ) ) || !std::isfinite( option.get_float( 3 ) ) ) {
                        return false;
                    }
                    if( paged && option[0].get_uint64() != offered.link_first + offered.options.size() + 1 ) {
                        return false;
                    }
                    offered.options.emplace_back( option[0].get_uint64(),
                                                  string_format( "%s  (%+.1f, %+.1f)", option.get_string( 1 ),
                                                          option.get_float( 2 ), option.get_float( 3 ) ) );
                }
            }
            if( wire.has_member( "spell_job" ) ) {
                if( offered.assignment || ( next_work && ( next_id != "ACT_SPELLCASTING" ||
                        next_work->assisting.entity ) ) ) {
                    return false;
                }
                offered.assignment = wire.get_member( "spell_job" ).get_uint64();
                const auto groups = wire.get_array( "spell_choices" );
                if( !offered.assignment || groups.size() > 16 ) {
                    return false;
                }
                size_t total = 0;
                for( const JsonArray group : groups ) {
                    if( group.size() < 2 ) {
                        return false;
                    }
                    const auto kind = group.get_string( 0 );
                    const bool picker = realtime::long_spell_picker( kind );
                    total += group.size() - 1;
                    if( ( picker && offered.steps.size() + 1 != groups.size() ) ||
                        group.size() - 1 > ( picker ? realtime::spell_picker_limit : 64u ) ||
                        total > ( picker ? realtime::spell_option_budget : 96u ) ) {
                        return false;
                    }
                    const bool script = picker || kind == "branch" || kind == "wound";
                    if( !script && kind != "hp" && kind != "item" && kind != "tool" ) {
                        return false;
                    }
                    payment_step step;
                    if( kind == "food" ) {
                        step.checked.assign( group.size() - 1, '0' );
                    }
                    step.title = kind == "food" ? fp3d_ui::text( "Select food and drinks", "勾选食物和饮料" ) :
                                 kind == "subject" ? fp3d_ui::text( "Choose target item", "选择法术作用物品" ) :
                                 kind == "branch" ? fp3d_ui::text( "Choose spell effect", "选择法术效果" ) :
                                 kind == "wound" ? fp3d_ui::text( "Choose wound", "选择净创部位" ) :
                                 kind == "gate" ? fp3d_ui::text( "Choose gate", "选择传送门" ) :
                                 kind == "hp" ? fp3d_ui::text( "Choose HP source", "选择扣除生命值的部位" ) :
                                 kind == "item" ? fp3d_ui::text( "Choose spell material", "选择施法材料" ) :
                                 fp3d_ui::text( "Choose spell tool", "选择施法工具" );
                    for( size_t i = 1; i < group.size(); ++i ) {
                        const auto row = group.get_array( i );
                        if( row.size() != 4 || row.get_string( 0 ).size() > 128 ) {
                            return false;
                        }
                        const auto id = row.get_string( 0 );
                        const int cost = row.get_int( 1 );
                        const int detail = row.get_int( 2 );
                        const int hp = row.get_int( 3 );
                        if( kind == "wound" ) {
                            if( !bodypart_str_id( id ).is_valid() ) {
                                return false;
                            }
                            step.labels.push_back( body_part_hp_bar_ui_text( bodypart_str_id( id ).id() ) +
                                                   "  " + std::to_string( hp ) + " HP" );
                        } else if( script ) {
                            if( id.empty() ) {
                                return false;
                            }
                            step.labels.push_back( kind == "food" ? "[ ] " + id : id );
                        } else if( kind == "hp" ) {
                            if( !bodypart_str_id( id ).is_valid() || cost < 0 || detail < 0 ||
                                hp <= std::max( cost, detail ) ) {
                                return false;
                            }
                            step.labels.push_back( string_format( fp3d_ui::text(
                                    "%s  %d HP  (cost %d, failure %d)", "%s  %d HP（消耗 %d，失败 %d）" ),
                                    body_part_hp_bar_ui_text( bodypart_str_id( id ).id() ), hp, cost, detail ) );
                        } else {
                            if( !itype_id( id ).is_valid() || cost < -1000000 || cost > 1000000 ||
                                detail < 0 || detail > 3 || hp != 0 ) {
                                return false;
                            }
                            std::string label = item::nname( itype_id( id ) );
                            if( kind == "item" ) {
                                label += " ×" + std::to_string( std::abs( cost ) );
                            } else if( cost > 0 ) {
                                const int charges = item::find_type( itype_id( id ) )->charge_factor() * cost;
                                label += string_format( fp3d_ui::text( " (%d charges)", "（消耗 %d 单位）" ), charges );
                            }
                            if( detail == 1 ) {
                                label += fp3d_ui::text( " · On tile", " · 脚下" );
                            } else if( detail == 2 ) {
                                label += fp3d_ui::text( " · Carried", " · 随身" );
                            } else if( detail == 3 ) {
                                label += fp3d_ui::text( " · Carried and on tile", " · 随身和脚下" );
                            }
                            step.labels.push_back( std::move( label ) );
                        }
                    }
                    offered.steps.push_back( std::move( step ) );
                }
                if( groups.empty() ) {
                    offered.steps.emplace_back();
                }
            }
            const auto assignment = wire.has_member( "game_job" ) ?
                                    wire.get_member( "game_job" ).get_uint64() : 0;
            const int software = wire.get_int( "program", 0 );
            if( ( assignment || software ) && ( !assignment || !portable_program( software ) ||
                                                next_id != "ACT_GAME" || next_work->assisting.entity ) ) {
                return false;
            }
            game_job = assignment;
            program = software;
            selection_offer = std::move( offered );
            work = std::move( next_work );
            work_id = std::move( next_id );
            data.messages = hud.messages;
            if( hud.body_regions.size() == data.body_regions.size() ) {
                for( size_t i = 0; i < data.body_regions.size(); ++i ) {
                    const auto &part = data.body_regions[i];
                    const int lost = hud.body_regions[i].current - part.current;
                    if( lost > 0 && part.maximum == hud.body_regions[i].maximum ) {
                        add_hit( 0, lost, part.current, part.maximum );
                        log_event( data, "-" + std::to_string( lost ) + " HP", c_red );
                    }
                }
            }
            if( inventory ) {
                inventory->update_sidebar( data );
            }
            sound_markers = std::move( heard );
            sound_deadline = std::chrono::steady_clock::now() + std::chrono::seconds( 1 );
            weapon_choices = std::move( next_choices );
            held_sprite = std::move( next_sprite );
            hud = std::move( data );
            auto &selected = fp3d_spell_mode::selected;
            if( selected && !selected->wand.empty() &&
                ( selected->wand.compare( 0, 5, "wand_" ) == 0 ?
                  wand_empty || hud.held_item_icon.id != selected->wand :
                  std::find( spell_sources.begin(), spell_sources.end(), selected->wand ) == spell_sources.end() ) ) {
                selected.reset();
                preview_target.reset();
                spell_overlay.reset();
                preview_visible = false;
                displayed_aim_range = 0;
            }
            dashboard = std::move( next_dashboard );
            ping = latency;
        }
        if( refusal == "tools" ) {
            log_event( hud, fp3d_ui::text( "Cast canceled. Not enough power for all tools.",
                                          "施法取消。电量不足，无法同时给所有工具供电。" ), c_yellow );
        } else if( refusal == "bionic" ) {
            log_event( hud, fp3d_ui::text( "Cast canceled. Not enough bionic power after powering tools.",
                                          "施法取消。给工具供电后，仿生电量不够施法。" ), c_yellow );
        } else if( refusal == "changed" ) {
            log_event( hud, fp3d_ui::text( "Cast canceled. Check your condition, materials and tool connections.",
                                          "施法条件已变。请检查身体状态、材料和工具接线。" ), c_yellow );
        }
        if( !notice.empty() ) {
            log_event( hud, remove_color_tags( notice ),
                       msgtype_to_color( static_cast<game_message_type>( notice_type ) ) );
        }
        environment = std::move( updated );
        for( auto &p : next ) {
            p.position_tick = next_tick;
            const auto car = motions.find( p.chassis );
            if( car != motions.end() ) {
                car->second.stamp = next_tick;
                car->second.bind_rider( p );
            }
        }
        const bool late = next_tick <= spatial_tick && next_death == death_tick && !players.empty() &&
                          players.front().id == next.front().id && players.front().z == next.front().z;
        if( late ) {
            // Apply reliable lifecycle and outfit fields even if UDP arrived first.
            for( auto &p : next ) {
                for( const auto &old : players ) {
                    // A fast packet may only contain the observer. It does not
                    // advance the position clock of teammates outside that packet.
                    if( old.id == p.id && old.z == p.z && old.position_tick >= next_tick &&
                        !( p.flags & peer_pose::dead ) ) {
                        p.x = old.x;
                        p.y = old.y;
                        p.position_tick = old.position_tick;
                        if( old.cabin_tick > next_tick && p.chassis && p.chassis == old.chassis &&
                            p.mount_x == old.mount_x && p.mount_y == old.mount_y && old.cabin_offset ) {
                            p.cabin_offset = old.cabin_offset;
                            p.cabin_tick = old.cabin_tick;
                        }
                        p.left = old.left;
                        constexpr int mask = fp3d_fling::mask | peer_pose::running | peer_pose::crouching |
                                             peer_pose::prone | peer_pose::swimming;
                        p.flags = ( p.flags & ~mask ) | ( old.flags & mask );
                    }
                }
            }
        } else {
            previous = std::move( players );
        }
        input_ack = std::max( input_ack, ack );
        attack_progress = progress;
        if( death_tick != next_death ) {
            if( death_tick ) {
                fp3d_compositor::cancel_player_death();
            }
            menu.reset();
            respawning.reset();
            device_menu.reset();
            talking.reset();
            inventory.reset();
            target.reset();
            inventory_deadline = {};
            pressed_action.reset();
            held_tile.reset();
            held_assist.reset();
            reload_started.reset();
            reload_request.clear();
            reload_labels.clear();
            primary_capture = false;
            death_tick = next_death;
        }
        water_prompt = next_death ? 0 : next_water;
        drop_prompt = water_prompt && obj.get_bool( "drop_prompt", false );
        if( next_death ) {
            if( !respawning ) {
                respawning = std::make_shared<respawn_picker>();
            }
            if( respawning->replies != replies ) {
                respawning->waiting_until = {};
                respawning->replies = replies;
            }
        }
        respawn_failed = failed;
        room_start = use_room_start;
        living = std::move( candidates );
        const bool next_throwing = obj.get_bool( "throwing", false );
        const bool next_armed = obj.get_bool( "armed_throw", false );
        if( next_throwing && ( !throwing || ( next_armed && !armed_throw ) ) && inventory && menu ) {
            menu.reset();
        }
        armed_throw = next_armed;
        throwing = next_throwing;
        aim_range = next_range;
        if( next_strike && next_strike > reach.strike && next_strike + 5 >= next_tick &&
            !next_death && !menu && !inventory ) {
            modern_reach::play_thrust();
        }
        reach_weapon = next_weapon;
        reach = { static_cast<modern_reach::cue>( next_cue ), next_strike };
        steadiness = next_steadiness;
        const auto arrival = std::chrono::steady_clock::now();
        const double interval = std::chrono::duration<double>( arrival - pose_time ).count();
        if( !late && !previous.empty() && interval < .25 && next_tick != tick ) {
            preview.correct( next.front(), previous.front(), input_ack );
            const double jitter = std::min( .05, std::abs( interval - .05 ) );
            interpolation_seconds = .85 * interpolation_seconds + .15 * ( .05 + jitter );
        } else if( !late && ( previous.empty() || interval >= .25 ) ) {
            preview = {};
            previous.clear();
            interpolation_seconds = .05;
        }
        // Reliable motion is a complete set. Keep only newer UDP samples
        // for cars absent from this particular baseline.
        for( auto it = current_chassis.begin(); it != current_chassis.end(); ) {
            if( it->second.stamp <= next_tick && !motions.count( it->first ) ) {
                it = current_chassis.erase( it );
            } else {
                ++it;
            }
        }
        for( auto &[id, frame] : motions ) {
            if( next_tick < terrain.vehicle_tick || ( terrain.version && !terrain.vehicles.count( id ) ) ) {
                continue;
            }
            frame.stamp = next_tick;
            frame.received = arrival;
            frame.seconds = interpolation_seconds;
            record_chassis( id, frame );
        }
        if( !late ) {
            pose_time = arrival;
        }
        players = std::move( next );
        if( inventory && !players.empty() ) {
            if( self_outfit_received ) {
                update_guest_portrait( *this, *inventory );
            }
            const auto &self = players.front();
            inventory->aboard = self.flags & ( peer_pose::driving | peer_pose::passenger );
            inventory->driver_vehicle = self.flags & peer_pose::driving ? self.chassis : 0;
        }
        if( inventory && obj.has_object( "hud" ) ) {
            update_guest_minimap( *this, *inventory );
        }
        version = next_version;
        tick = next_tick;
        if( hit > hit_sequence ) {
            hit_sequence = hit;
            if( !next_death && !inventory && !menu ) {
                fp3d_hit_marker::pending = true;
            }
        }
        if( audio > audio_sequence ) {
            audio_sequence = audio;
            for( const auto &effect : effects ) {
                effect.play();
            }
        }
        return true;
    } catch( const std::exception & ) {
        return false;
    }
}

peer_view *peer_view::presented = nullptr;

void inventory_snapshot::update_sidebar( const fp3d_hud::data &hud )
{
    // Slot names come from the viewer's inventory and character refreshes.
    sidebar.status = hud.status;
    sidebar.day_time = hud.day_time;
    sidebar.temperature = hud.temperature;
    sidebar.mission = hud.mission;
    sidebar.messages = hud.messages;
}

void peer_view::log_event( fp3d_hud::data &data, const std::string &text, nc_color color )
{
    const auto append = [&]( auto &rows ) {
        rows.push_back( { data.day_time, text, color } );
        if( rows.size() > 1000 ) {
            rows.erase( rows.begin() );
        }
    };
    append( history );
    if( inventory ) {
        append( inventory->history );
    }
    data.messages.push_back( { data.day_time + "  " + text, color } );
    if( data.messages.size() > 100 ) {
        data.messages.erase( data.messages.begin() );
    }
}

// Path points are offered by the host. The map underneath always comes from
// this visitor's ordinary read-only atlas, never from a local world.
struct follower_preview {
    std::vector<tripoint_abs_omt> points;
    std::set<tripoint_abs_omt> path;
    int cursor = 0;
    inventory_snapshot map;

    void draw() {
        const int last = static_cast<int>( points.size() ) - 1;
        ImGui::TextUnformatted( fp3d_ui::text( "Follower route", "随从路线" ) );
        ImGui::SameLine();
        ImGui::SetNextItemWidth( -1 );
        ImGui::SliderInt( "##travel_step", &cursor, 0, last, "%d", ImGuiSliderFlags_AlwaysClamp );
        const auto &center = points[cursor];
        const auto cell = map.atlas.find( center );
        const std::string name = cell != map.atlas.end() ? cell->second.name :
                                 fp3d_ui::text( "Unexplored", "未探索" );
        ImGui::TextWrapped( "%s  %s", center.to_string().c_str(), name.c_str() );
        const float size = ImGui::GetTextLineHeight() + 2;
        const ImVec2 start = ImGui::GetCursorScreenPos();
        const auto room = ImGui::GetContentRegionAvail();
        const int rx = std::clamp( static_cast<int>( room.x / size - 1 ) / 2, 1, 16 );
        const int ry = std::clamp( static_cast<int>( room.y / size - 1 ) / 2, 1, 8 );
        map.map_center = center;
        map.map_radius = std::max( { 4, rx, ry } );
        ImGui::Dummy( ImVec2( size * ( 2 * rx + 1 ), size * ( 2 * ry + 1 ) ) );
        auto *draw = ImGui::GetWindowDrawList();
        for( int y = -ry; y <= ry; ++y ) {
            for( int x = -rx; x <= rx; ++x ) {
                const auto p = center + point( x, y );
                const ImVec2 lo( start.x + ( x + rx ) * size, start.y + ( y + ry ) * size );
                const ImVec2 hi( lo.x + size, lo.y + size );
                const bool on_path = path.count( p );
                const auto found = map.atlas.find( p );
                const bool known = found != map.atlas.end();
                const auto color = on_path ? IM_COL32( 37, 99, 157, 255 ) :
                                   known ? IM_COL32( 45, 56, 57, 255 ) : IM_COL32( 23, 28, 34, 255 );
                draw->AddRectFilled( lo, hi, color );
                const char *symbol = p == points.front() ? "@" : p == points.back() ? "X" :
                                     known ? found->second.symbol.c_str() : on_path ? "." : "";
                const float width = ImGui::CalcTextSize( symbol ).x;
                draw->AddText( ImVec2( lo.x + ( size - width ) * .5f, lo.y + 1 ),
                               on_path ? IM_COL32_WHITE : IM_COL32( 174, 192, 177, 255 ), symbol );
                if( p == center ) {
                    draw->AddRect( lo, hi, IM_COL32( 255, 202, 96, 255 ), 0, 0, 2 );
                }
                if( known && ImGui::IsMouseHoveringRect( lo, hi ) ) {
                    ImGui::SetTooltip( "%s  %s", p.to_string().c_str(), found->second.name.c_str() );
                }
            }
        }
    }
};

struct peer_talk_ui {
    std::shared_ptr<follower_preview> route;
    bool closing = false;
    int selection = 0;
    std::uint64_t step = 0;
    std::shared_ptr<fp3d_dialogue::window> window;
    std::shared_ptr<fp3d_trade::window> trade;
    std::chrono::steady_clock::time_point heartbeat{};
    std::string pending;
};

void peer_view::request_dialogue( const std::string &connection, std::uint64_t entity )
{
    const auto it = creatures.find( entity );
    if( work || death_tick || it == creatures.end() || !it->second.can_talk || !it->second.outfit ||
        std::chrono::steady_clock::now() - creature_time > std::chrono::seconds( 1 ) ) {
        return;
    }
    // Use the normal companion offer so the host confirms the entity, range
    // and current dialogue revision both before opening and on every reply.
    std::ostringstream request;
    JsonOut out( request );
    out.start_object();
    out.member( "verb", "companion" );
    out.member( "entity", entity );
    out.member( "talk_now", true );
    out.end_object();
    if( send_message( connection, fp3d_net::kind::inventory, request.str() ) ) {
        inventory_deadline = std::chrono::steady_clock::now() + std::chrono::seconds( 2 );
    }
}

void peer_view::receive_talk( const std::string &payload )
{
    if( !inventory || !menu || !menu->get_is_open() || ( talking && talking->closing ) ) {
        return;
    }
    const auto end = "talk:end:" + std::to_string( inventory->revision );
    if( payload == end + ":work" ) {
        // A newly accepted service should reveal the same HUD as inventory work.
        inventory_deadline = {};
        menu.reset();
        talking.reset();
        inventory.reset();
        return;
    }
    if( payload == end ) {
        if( !talking ) {
            log_event( hud, fp3d_ui::text( "Conversation unavailable.", "当前无法交谈。" ), c_yellow );
        } else {
            // Opening a panel consumes inventory->view. Keep the dialogue alive
            // until a fresh post-trade inventory arrives, never reopen a moved view.
            talking->closing = true;
        }
        inventory->pending = "open";
        inventory->send_after = std::chrono::steady_clock::now() + std::chrono::milliseconds( 125 );
        inventory_deadline = {};
        return;
    }
    try {
        const auto obj = json_loader::from_string( payload.substr( 5 ) ).get_object();
        obj.allow_omitted_members();
        const auto step = obj.get_member( "step" ).get_uint64();
        if( obj.get_member( "revision" ).get_uint64() != inventory->revision || !step ||
            ( talking && step < talking->step ) ) {
            return;
        }
        std::vector<talk_data> lines;
        for( const auto &line : obj.get_array( "lines" ) ) {
            if( lines.size() >= 128 ) {
                return;
            }
            lines.push_back( { c_white, {}, line.get_string() } );
        }
        const auto history = obj.get_string( "history" );
        std::shared_ptr<follower_preview> route;
        if( obj.has_array( "travel_route" ) ) {
            const auto path = obj.get_array( "travel_route" );
            if( path.size() < 2 || path.size() > 65536 ) {
                return;
            }
            route = std::make_shared<follower_preview>();
            route->map.revision = inventory->revision;
            for( size_t i = path.size(); i > 0; --i ) {
                tripoint_abs_omt p;
                if( !path.read( i - 1, p ) || p.x() < -10000000 || p.x() > 10000000 ||
                    p.y() < -10000000 || p.y() > 10000000 || p.z() < -OVERMAP_DEPTH ||
                    p.z() > OVERMAP_HEIGHT ) {
                    return;
                }
                route->points.push_back( p );
                route->path.insert( p );
            }
        }
        if( obj.has_object( "trade" ) ) {
            fp3d_trade::offer offer;
            if( !talking || !offer.read( obj.get_object( "trade" ) ) ) {
                return;
            }
            if( !talking->trade ) {
                menu.reset();
                talking->window.reset();
                talking->trade = std::make_shared<fp3d_trade::window>( fp3d_modern_ui::scale_percent() );
                menu = talking->trade;
                chat::block_input_while_open( menu );
            }
            talking->trade->apply_offer( std::move( offer ) );
        } else if( !talking || talking->trade ) {
            const auto actor = creatures.find( obj.get_member( "entity" ).get_uint64() );
            const auto name = obj.get_string( "name" );
            fp3d_snapshot::sprite image;
            image.kind = fp3d_snapshot::sprite_kind::character;
            if( actor != creatures.end() && actor->second.outfit ) {
                const auto &outfit = *actor->second.outfit;
                image.id = outfit.base;
                image.male = outfit.male;
                image.overlays = outfit.overlays;
            } else {
                image.id = "npc_male";
            }
            menu.reset();
            talking.reset();
            talking = std::make_shared<peer_talk_ui>();
            talking->window = std::make_shared<fp3d_dialogue::window>( name, image, history,
                              talking->selection, true, fp3d_modern_ui::scale_percent() );
            menu = talking->window;
            chat::block_input_while_open( menu );
        }
        talking->step = step;
        talking->selection = 0;
        talking->route = route;
        if( talking->window ) {
            talking->window->route_preview = {};
            if( route ) {
                talking->window->route_preview = [route] { route->draw(); };
            }
            talking->window->ask_camp_name = obj.get_bool( "camp_name", false );
#if defined(_WIN32)
            talking->window->enable_free_dialogue( obj.get_bool( "ai_enabled", false ) );
            const auto state = obj.get_string( "ai_state", "" );
            if( state == "waiting" ) {
                talking->window->free_dialogue_pending();
            } else if( state == "answered" || state == "failed" ) {
                talking->window->free_dialogue_result( state == "answered" );
            }
#endif
            talking->window->set_history( history );
            talking->window->set_responses( lines, std::vector<bool>( lines.size(), true ) );
        }
        talking->pending.clear();
        talking->heartbeat = std::chrono::steady_clock::now() + std::chrono::seconds( 4 );
        inventory->send_after = std::chrono::steady_clock::now() + std::chrono::milliseconds( 125 );
        inventory_deadline = {};
    } catch( const std::exception & ) {
        return;
    }
}

void peer_view::service_talk( const std::string &connection )
{
    const auto now = std::chrono::steady_clock::now();
    auto &panel = *talking;
    if( panel.closing ) {
        if( !menu || !menu->get_is_open() || ImGui::IsKeyPressed( ImGuiKey_Escape, false ) ) {
            menu.reset();
            talking.reset();
            inventory.reset();
            inventory_deadline = {};
        } else if( now >= std::max( inventory_deadline, inventory->send_after ) ) {
            send_message( connection, fp3d_net::kind::inventory, "open" );
            inventory_deadline = now + std::chrono::seconds( 2 );
        }
        return;
    }
    std::string action;
    if( !menu || !menu->get_is_open() || ImGui::IsKeyPressed( ImGuiKey_Escape, false ) ) {
        action = "QUIT";
    } else if( ImGui::IsKeyPressed( ImGuiKey_Enter, false ) ) {
        action = "CONFIRM";
    } else if( ImGui::IsKeyPressed( ImGuiKey_UpArrow ) ) {
        action = "UP";
    } else if( ImGui::IsKeyPressed( ImGuiKey_DownArrow ) ) {
        action = "DOWN";
    }
    if( panel.window ) {
        panel.window->handle_action( action );
    } else if( panel.trade ) {
        panel.trade->handle_action( action );
        action.clear();
    }
    if( !menu || !menu->get_is_open() ) {
        send_message( connection, fp3d_net::kind::inventory,
                      dialogue_request( inventory->revision, panel.step, "QUIT" ) );
        menu.reset();
        talking.reset();
        inventory.reset();
        inventory_deadline = {};
        return;
    }
    if( inventory_deadline != std::chrono::steady_clock::time_point{} ) {
        if( now >= inventory_deadline ) {
            receive_talk( "talk:end:" + std::to_string( inventory->revision ) );
        }
        return;
    }
    if( panel.trade ) {
        const auto choice = panel.trade->take_choice();
        if( choice.command != fp3d_trade::action::none ) {
            panel.pending = trade_request( inventory->revision, panel.step,
                                           static_cast<int>( choice.command ), choice.token, choice.count );
        }
#if defined(_WIN32)
    } else if( action == "AI_FREE_DIALOGUE" && panel.window ) {
        panel.pending = dialogue_request( inventory->revision, panel.step, action, -1, -1,
                                          panel.window->free_input() );
        panel.window->free_dialogue_pending();
#endif
    } else if( action == "CONFIRM" || action == "QUIT" || action == "CHECK_OPINION" ||
        action == "LOOK_AT" || action == "ASSESS_PERSONALITY" || action == "SIZE_UP_STATS" ||
        action == "YELL" ) {
        panel.pending = dialogue_request( inventory->revision, panel.step, action, panel.selection,
                                          -1, panel.window && panel.window->ask_camp_name ?
                                          panel.window->camp_name.substr( 0, 101 ) : std::string() );
    }
    if( now >= inventory->send_after && !panel.pending.empty() ) {
        send_message( connection, fp3d_net::kind::inventory, panel.pending );
        panel.pending.clear();
        inventory_deadline = now + std::chrono::seconds( 3 );
    } else if( now >= panel.heartbeat ) {
        send_message( connection, fp3d_net::kind::inventory,
                      dialogue_request( inventory->revision, panel.step, "keep" ) );
        panel.heartbeat = now + std::chrono::seconds( 4 );
        inventory->send_after = now + std::chrono::milliseconds( 125 );
    } else if( panel.route && now >= panel.route->map.next_atlas ) {
        auto &atlas = panel.route->map;
        atlas.latest_survey = inventory->latest_survey;
        const auto request = atlas.atlas_request();
        if( !request.empty() ) {
            send_message( connection, fp3d_net::kind::inventory, request );
            atlas.next_atlas = now + std::chrono::milliseconds( 400 );
        }
    }
}

// Keep the host's offer indices intact, including disabled jobs and page links.
class peer_workbench final : public cataimgui::window
{
    public:
        peer_workbench() : window( fp3d_ui::text( "Vehicle workshop", "车辆工作台" ),
                                       ImGuiWindowFlags_NoNavInputs ) {}
        vehicle_workbench view;
        std::string car;
        point site = point::zero;
        point offset = point::zero;
        std::vector<int> targets;
        std::vector<fp3d_quick_menu::entry> options;
        std::optional<fp3d_quick_menu::entry> choice;
        std::vector<std::string> actions;
        std::vector<std::string> notes;
        std::string section;
        std::string search;

    private:
        char filter[128] = {};
        int selected_row = -1;

        void choose_part( float height ) {
            using fp3d_ui::text;
            const bool installing = section == "i";
            if( installing ) {
                ImGui::SetNextItemWidth( ImGui::GetContentRegionAvail().x * .35f );
                bool submit = ImGui::InputTextWithHint( "##filter", text( "Part name", "零件名称" ),
                              filter, sizeof( filter ), ImGuiInputTextFlags_EnterReturnsTrue );
                ImGui::SameLine();
                submit |= ImGui::Button( text( "Search parts", "搜索零件" ) );
                ImGui::SameLine();
                if( ImGui::Button( text( "Clear filter", "清除筛选" ) ) ) {
                    filter[0] = 0;
                    submit = true;
                }
                if( submit ) {
                    search = filter;
                    choice = fp3d_quick_menu::entry{ "", "", ACTION_NULL, "FP3D_GARAGE" };
                }
                height = std::max( 60.f, height - ImGui::GetFrameHeightWithSpacing() );
            }
            ImGui::BeginChild( "##parts", ImVec2( ImGui::GetContentRegionAvail().x * .43f, height ), true );
            for( size_t i = 0; i < options.size(); ++i ) {
                const auto &op = options[i];
                if( std::string_view( op.command ) != "FP3D_PART" || actions[op.switch_target] != section ) {
                    continue;
                }
                const int row = static_cast<int>( i );
                if( selected_row < 0 ) {
                    selected_row = row;
                }
                ImGui::PushID( row );
                if( !op.enabled ) {
                    ImGui::PushStyleColor( ImGuiCol_Text, ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ) );
                }
                if( ImGui::Selectable( op.label, selected_row == row ) ) {
                    selected_row = row;
                }
                if( !op.enabled ) {
                    ImGui::PopStyleColor();
                }
                ImGui::PopID();
            }
            if( selected_row < 0 ) {
                ImGui::TextWrapped( "%s", text( "No matching parts on this page.", "本页没有符合条件的零件。" ) );
            }
            ImGui::EndChild();
            ImGui::SameLine();
            ImGui::BeginChild( "##workinfo", ImVec2( 0, height ), true );
            if( selected_row >= 0 ) {
                const auto &op = options[selected_row];
                fp3d_simple_ui::accent_text( op.label );
                if( !op.enabled ) {
                    ImGui::TextWrapped( "%s", op.description );
                }
                cataimgui::draw_colored_text( notes[op.switch_target], c_white, ImGui::GetContentRegionAvail().x );
            }
            ImGui::EndChild();
            if( ImGui::Button( text( "Back", "返回" ) ) || ImGui::IsKeyPressed( ImGuiKey_Escape ) ) {
                section.clear();
                selected_row = -1;
            }
            if( selected_row >= 0 ) {
                const auto &op = options[selected_row];
                ImGui::SameLine();
                ImGui::BeginDisabled( !op.enabled );
                if( ImGui::Button( text( "Confirm", "确认" ) ) ) {
                    choice = op;
                }
                ImGui::EndDisabled();
            }
        }

    public:
        void restore_search() {
            std::copy( search.begin(), search.end(), filter );
        }

    private:
        cataimgui::bounds get_bounds() override {
            return { -1, -1, .9f, .85f };
        }

        void draw_controls() override {
            using fp3d_ui::text;
            fp3d_simple_ui::accent_text( car );
            ImGui::SameLine();
            ImGui::TextDisabled( "%s", text( "Select a part / Right-click for work", "左键定位  /  右键作业" ) );
            const float height = std::max( 80.f, ImGui::GetContentRegionAvail().y -
                                           ImGui::GetFrameHeightWithSpacing() * 2 );
            if( !section.empty() ) {
                choose_part( height );
                page_buttons();
                return;
            }
            const auto browse = [&]( const workbench_part &p ) {
                if( p.site_x == 99 ) {
                    ImGui::TextDisabled( "%s", text( "Move closer to this part.", "请走近该部位。" ) );
                } else if( ImGui::Button( text( "View available work", "查看此处作业" ) ) ) {
                    offset = point( p.site_x, p.site_y );
                    choice = fp3d_quick_menu::entry{ "", "", ACTION_NULL, "FP3D_GARAGE" };
                }
            };
            view.draw( height, false, []( point, int ) {}, [&]( int id ) {
                if( site != view.cursor ) {
                    if( id < 0 ) {
                        for( const auto &p : view.parts ) {
                            if( p.mount == view.cursor ) {
                                browse( p );
                                break;
                            }
                        }
                    }
                    return;
                }
                bool found = false;
                if( id < 0 && ImGui::MenuItem( text( "Install here...", "在此安装…" ) ) ) {
                    section = "i";
                }
                for( const auto &op : options ) {
                    if( std::string_view( op.command ) != "FP3D_PART" || targets[op.switch_target] != id ||
                        actions[op.switch_target] == "i" ) {
                        continue;
                    }
                    found = true;
                    ImGui::PushID( static_cast<int>( op.switch_target ) );
                    if( ImGui::MenuItem( op.label, nullptr, false, id >= 0 || op.enabled ) ) {
                        if( id >= 0 ) {
                            section = actions[op.switch_target];
                            selected_row = static_cast<int>( &op - options.data() );
                        } else if( op.enabled ) {
                            choice = op;
                        }
                    }
                    if( !op.enabled && ImGui::IsItemHovered( ImGuiHoveredFlags_AllowWhenDisabled ) ) {
                        ImGui::SetTooltip( "%s", op.description );
                    }
                    ImGui::PopID();
                }
                if( !found && id >= 0 ) {
                    ImGui::TextDisabled( "%s", text( "No work on this page", "本页无可用作业" ) );
                }
            } );
            if( ImGui::Button( text( "Back", "返回" ) ) ||
                ( ImGui::IsKeyPressed( ImGuiKey_Escape ) && !ImGui::IsPopupOpen( nullptr,
                        ImGuiPopupFlags_AnyPopupId ) ) ) {
                is_open = false;
            }
            if( site == view.cursor ) {
                ImGui::SameLine();
                if( ImGui::Button( text( "Install", "安装" ) ) ) {
                    section = "i";
                }
                ImGui::SameLine();
                if( ImGui::Button( text( "Repair", "修理" ) ) ) {
                    section = "r";
                }
                ImGui::SameLine();
                if( ImGui::Button( text( "Remove", "拆卸" ) ) ) {
                    section = "o";
                }
            } else {
                for( const auto &p : view.parts ) {
                    if( p.mount == view.cursor ) {
                        ImGui::SameLine();
                        browse( p );
                        break;
                    }
                }
            }
            page_buttons();
        }

        void page_buttons() {
            for( const auto &op : options ) {
                if( std::string_view( op.command ) == "FP3D_GARAGE" ) {
                    ImGui::SameLine();
                    if( ImGui::Button( op.label ) ) {
                        choice = op;
                    }
                }
            }
        }
};

void peer_view::receive_job_menu( const std::string &payload )
{
    const bool pet = payload.compare( 0, 7, "animal:" ) == 0;
    const bool heat = payload.compare( 0, 7, "heatui:" ) == 0;
    const bool camp = payload.compare( 0, 7, "campui:" ) == 0;
    const bool fuel = payload.compare( 0, 7, "fuelui:" ) == 0;
    if( !job_menu_target || std::chrono::steady_clock::now() >= inventory_deadline ) {
        return;
    }
    try {
        const auto obj = json_loader::from_string( payload.substr( 7 ) ).get_object();
        if( obj.get_member( "request" ).get_uint64() != job_menu_request ) {
            obj.allow_omitted_members();
            return;
        }
        const auto at = *job_menu_target;
        job_menu_target.reset();
        inventory_deadline = {};
        if( obj.has_member( "started" ) ) {
            const int choice = obj.get_int( "program", 0 );
            if( heat ) {
                const bool ok = obj.get_bool( "started" );
                log_event( hud, ok ? fp3d_ui::text( "Action accepted.", "操作已受理。" ) :
                           fp3d_ui::text( "Check the batch, capacity and supplies.", "请检查这一批原料、容量和燃料。" ),
                           ok ? c_green : c_yellow );
                return;
            }
            if( fuel ) {
                const bool ok = obj.get_bool( "started" );
                log_event( hud, ok ? fp3d_ui::text( "Pump request accepted.", "已受理油泵操作。" ) :
                           fp3d_ui::text( "Pump unavailable. Check the terminal again.", "油泵操作已失效，请重新查看终端。" ),
                           ok ? c_green : c_yellow );
                return;
            }
            if( camp ) {
                const bool ok = obj.get_bool( "started" );
                log_event( hud, ok ? fp3d_ui::text( "Camp updated.", "营地已更新。" ) :
                           fp3d_ui::text( "Camp action unavailable. Check the board again.", "营地操作已失效，请重新查看公告板。" ),
                           ok ? c_green : c_yellow );
                return;
            }
            if( !pet && obj.get_bool( "started" ) && portable_program( choice ) &&
                static_cast<size_t>( choice ) < job_menu_rows.size() && job_menu_rows[choice].action == "arcade" ) {
                requested_program = choice;
            }
            if( !obj.get_bool( "started" ) ) {
                log_event( hud, pet ? fp3d_ui::text( "Check the target and your supplies.", "请检查目标状态和随身物品。" ) :
                           fp3d_ui::text( "Vehicle work unavailable. Check the part and supplies.",
                                               "无法作业，请检查零件和工具材料。" ), c_yellow );
            }
            return;
        }
        job_menu_offer = obj.get_member( "offer" ).get_uint64();
        const auto rows = obj.get_array( "rows" );
        const int page = obj.get_int( "page", 0 );
        const bool more = obj.get_bool( "more", false );
        const auto entity = pet && obj.has_member( "entity" ) ? obj.get_member( "entity" ).get_uint64() : 0;
        const bool workshop = payload.compare( 0, 7, "garage:" ) == 0 && obj.has_array( "components" );
        if( page < 0 || page == std::numeric_limits<int>::max() ||
            ( more && rows.size() != job_page::limit ) || ( pet && ( page || more ) && !entity ) ||
            !job_menu_offer || rows.size() > job_page::limit || menu || target || inventory || work ) {
            obj.allow_omitted_members();
            return;
        }
        if( !terrain.current_target( { at.x, at.y }, at.revision ) &&
            !( workshop && terrain.same_vehicle( { at.x, at.y }, at.revision ) ) ) {
            // A late response can legitimately include a complete workshop we no longer need.
            obj.allow_omitted_members();
            log_event( hud, fp3d_ui::text( "Target changed. Select it again.", "目标已变化，请重新选择。" ), c_yellow );
            return;
        }
        job_menu_rows.clear();
        processor_limits.clear();
        install_types.clear();
        install_variant.reset();
        if( fuel ) {
            pump_rows.clear();
            std::vector<fp3d_quick_menu::entry> pumps;
            for( const JsonArray row : rows ) {
                if( row.size() != 6 || row.get_int( 0 ) < 1 || row.get_int( 0 ) > 96 ) {
                    return;
                }
                const int price = row.get_int( 2 );
                const int maximum = row.get_int( 3 );
                const int refund = row.get_int( 4 );
                const std::string tool = row.get_string( 5 );
                if( price < 1 || maximum < 0 || maximum > std::numeric_limits<int>::max() / price ||
                    refund < 0 || tool.size() > 256 || ( !tool.empty() && !itype_id( tool ).is_valid() ) ) {
                    return;
                }
                std::string label = fp3d_ui::text( "Pump #", "油泵 #" ) + std::to_string( row.get_int( 0 ) ) +
                                    ( row[1].get_bool() ? fp3d_ui::text( " Diesel ", " 柴油 " ) :
                                      fp3d_ui::text( " Gasoline ", " 汽油 " ) ) + format_money( price ) + "/L";
                pump_rows.push_back( { label, refund ? fp3d_ui::text( "Refund ", "退款 " ) +
                                       format_money( refund ) : std::string(),
                                       tool.empty() ? "" : fp3d_ui::text( "Use panel with ", "操作面板 " ) +
                                       item::nname( itype_id( tool ) ), price, maximum } );
            }
            for( size_t i = 0; i < pump_rows.size(); ++i ) {
                const auto &row = pump_rows[i];
                const bool available = row.maximum > 0 || !row.refund.empty() || !row.tool.empty();
                pumps.push_back( { row.label.c_str(), available ? "" :
                                  fp3d_ui::text( "Check fuel and cash cards.", "请检查油量和现金卡。" ),
                                  ACTION_NULL, "FP3D_PUMP", available, true, i } );
            }
            if( pumps.empty() ) {
                log_event( hud, fp3d_ui::text( "No available pumps.", "没有可用的油泵。" ), c_yellow );
                return;
            }
            target = at;
            menu = fp3d_quick_menu::create_dropdown( pumps, point( at.mouse_x, at.mouse_y ),
                    fp3d_modern_ui::scale_percent() );
            return;
        }
        for( const JsonArray row : rows ) {
            if( heat ) {
                if( row.size() == 3 ) {
                    const auto op = row.get_string( 0 );
                    const auto label = row.get_string( 1 );
                    const int limit = row.get_int( 2 );
                    if( ( op != "work" && op != "info" ) || label.empty() || label.size() > 1024 || limit < 1 ) {
                        return;
                    }
                    processor_limits.push_back( limit );
                    job_menu_rows.push_back( { op, label, op == "work" } );
                    continue;
                }
                if( row.size() != 5 ) {
                    return;
                }
                const auto op = row.get_string( 0 );
                const auto id = row.get_string( 1 );
                const auto tinder = row.get_string( 2 );
                const int number = row.get_int( 3 );
                const bool ground = row[4].get_bool();
                const bool supply = op == "load" || op == "fuel";
                if( id.size() > 256 || tinder.size() > 256 || number < 0 || ( supply && !number ) ||
                    ( ( supply || op == "light" ) && !itype_id( id ).is_valid() ) ||
                    ( !tinder.empty() && !itype_id( tinder ).is_valid() ) ) {
                    return;
                }
                std::string label;
                if( supply ) {
                    label = op == "fuel" ? fp3d_ui::text( "Add fuel: ", "加炭 " ) : fp3d_ui::text( "Load ", "装入 " );
                    label += item::nname( itype_id( id ) ) + " ×" + std::to_string( number );
                    label += ground ? fp3d_ui::text( " (ground)", "（地面）" ) : fp3d_ui::text( " (carried)", "（随身）" );
                } else if( op == "light" ) {
                    label = fp3d_ui::text( "Light with ", "点火 " ) + item::nname( itype_id( id ) );
                    if( !tinder.empty() ) {
                        label += " + " + item::nname( itype_id( tinder ) );
                    }
                } else if( op == "wait" ) {
                    label = fp3d_ui::text( "Firing, ", "烧制中，还需 " ) + std::to_string( number ) +
                            fp3d_ui::text( " in-game min", " 游戏分钟" );
                } else if( op == "open" ) {
                    label = fp3d_ui::text( "Open kiln", "开窑" );
                } else if( op == "rake" ) {
                    label = fp3d_ui::text( "Remove remaining charcoal", "取出剩余木炭" );
                } else if( op == "unload" ) {
                    label = fp3d_ui::text( "Unload at your feet", "取出原料或成品放到脚下" );
                } else if( op == "stop" ) {
                    label = fp3d_ui::text( "Stop smoking", "停止烟熏" );
                } else {
                    return;
                }
                processor_limits.push_back( supply ? number : 1 );
                job_menu_rows.push_back( { op, label, op != "wait" } );
                continue;
            }
            if( row.size() != 3 && ( pet || row.size() != 5 || row.get_string( 0 ) != "i" ) ) {
                return;
            }
            const auto op = row.get_string( 0 );
            if( camp ) {
                const auto name = row.get_string( 1 );
                const bool enabled = row[2].get_bool();
                if( row.size() != 3 || name.size() > 512 ) {
                    return;
                }
                const char *label = op == "board" ? "" :
                                    op == "meal" ? fp3d_ui::text( "Eat ", "取餐 " ) :
                                    op == "food" ? fp3d_ui::text( "Distribute food stacks: ", "分发食物，堆数 " ) :
                                    op == "all_food" ? fp3d_ui::text( "Include vitamins: ", "含零热量补充品，堆数 " ) :
                                    op == "build" ? fp3d_ui::text( "Build: ", "开工 " ) :
                                    op == "finish" ? ( enabled ? fp3d_ui::text( "Complete: ", "验收 " ) :
                                                       fp3d_ui::text( "Building: ", "施工中 " ) ) :
                                    op == "assign" ? fp3d_ui::text( "Assign to camp: ", "派驻营地 " ) :
                                    op == "relieve" ? ( enabled ? fp3d_ui::text( "Relieve from camp: ", "解除驻营 " ) :
                                                       fp3d_ui::text( "At camp: ", "驻营 " ) ) : nullptr;
                if( !label || ( op == "board" && enabled ) ) {
                    return;
                }
                job_menu_rows.push_back( { op, label + name, enabled } );
                continue;
            }
            if( pet ) {
                const auto name = row.get_string( 1 );
                if( op == "disable" || op == "follow" || op == "resume" ) {
                    const char *label = op == "disable" ? fp3d_ui::text( "Deactivate", "停用" ) :
                                        op == "follow" ? fp3d_ui::text( "Follow me", "跟随我" ) :
                                        fp3d_ui::text( "Resume normal mode", "恢复原有模式" );
                    job_menu_rows.push_back( { op, label, row[2].get_bool() } );
                    continue;
                }
                if( name.size() > 512 || ( op != "play" && op != "shear" && op != "milk" && op != "stash" ) ) {
                    return;
                }
                const char *label = op == "play" ? fp3d_ui::text( "Play with pet", "陪宠物玩耍" ) :
                                    op == "shear" ? fp3d_ui::text( "Shear", "剪毛" ) :
                                    op == "milk" ? fp3d_ui::text( "Milk into ", "挤奶至 " ) :
                                    "";
                job_menu_rows.push_back( { op, label + name, row[2].get_bool() } );
                continue;
            }
            if( op == "arcade" ) {
                const int choice = row.get_int( 1 );
                if( choice < 0 || choice > portable_program_count ||
                    static_cast<size_t>( choice ) != job_menu_rows.size() ) {
                    return;
                }
                job_menu_rows.push_back( { op, choice ? portable_program_name( choice ) :
                                           fp3d_ui::text( "Play for a while", "独自游玩" ), row[2].get_bool() } );
                continue;
            }
            if( op == "rack" || op == "unrack" ) {
                const auto name = row.get_string( 1 );
                if( name.empty() || name.size() > 512 ) {
                    return;
                }
                const char *label = op == "rack" ? fp3d_ui::text( "Load onto rack: ", "装上自行车架：" ) :
                                    fp3d_ui::text( "Unload from rack: ", "从自行车架卸下：" );
                job_menu_rows.push_back( { op, label + name, row[2].get_bool() } );
                continue;
            }
            if( op == "f" && row.get_string( 1 ).empty() ) {
                job_menu_rows.push_back( { op, fp3d_ui::text( "Fold vehicle", "折叠载具" ), row[2].get_bool() } );
                continue;
            }
            const vpart_id type( row.get_string( 1 ) );
            if( ( op != "r" && op != "i" && op != "o" ) || !type.is_valid() ) {
                return;
            }
            const char *verb = op == "i" ? fp3d_ui::text( "Install ", "安装 " ) :
                               op == "r" ? fp3d_ui::text( "Repair ", "修理 " ) :
                               fp3d_ui::text( "Remove ", "拆卸 " );
            std::string label = verb + type.obj().name();
            if( op == "i" ) {
                install_types.emplace( job_menu_rows.size(), type.str() );
                if( row.size() == 5 ) {
                    const int dx = row.get_int( 3 );
                    const int dy = row.get_int( 4 );
                    if( dx < -2 || dx > 2 || dy < -2 || dy > 2 || ( !dx && !dy ) ) {
                        return;
                    }
                    label += " (" + direction_name( direction_from( point( dx, dy ) ) ) + ")";
                }
            }
            job_menu_rows.push_back( { op, label, row[2].get_bool() } );
        }
        if( job_menu_rows.empty() && page == 0 && !workshop ) {
            log_event( hud, heat ? fp3d_ui::text( "Bring materials or check the fixture.", "请带上原料或检查设备。" ) :
                       camp ? fp3d_ui::text( "No accessible camp at this board.", "无法在此公告板管理营地。" ) :
                       pet ? fp3d_ui::text( "No actions available.", "目前没有可用的互动。" ) :
                       fp3d_ui::text( "No vehicle work available here.", "这里没有可进行的车辆作业。" ),
                       c_yellow );
            return;
        }
        std::vector<fp3d_quick_menu::entry> options;
        const char *browse = pet ? "FP3D_PET" : camp ? "FP3D_CAMP" :
                             heat ? "FP3D_HEAT" : "FP3D_GARAGE";
        if( page > 0 ) {
            options.push_back( { fp3d_ui::text( "Previous page", "上一页" ), "", ACTION_NULL, browse,
                                 true, true, entity, page - 1 } );
        }
        if( more ) {
            options.push_back( { fp3d_ui::text( "Next page", "下一页" ), "", ACTION_NULL, browse,
                                 true, true, entity, page + 1 } );
        }
        bool has_bag = false;
        for( size_t i = 0; i < job_menu_rows.size(); ++i ) {
            const auto &row = job_menu_rows[i];
            if( heat ) {
                options.push_back( { row.label.c_str(), "", ACTION_NULL, "FP3D_HEAT_CONFIRM", row.enabled, true, i } );
                continue;
            }
            if( camp ) {
                const char *hint = row.action == "food" || row.action == "all_food" ?
                                   fp3d_ui::text( "Requires food and storage zones. Uses the listed stacks.",
                                                  "需要营地食物区和储存区，确认后消耗所列数量的食物堆。" ) :
                                   row.action == "build" || row.action == "finish" ? row.label.c_str() :
                                   row.action == "relieve" ? fp3d_ui::text( "Available nearby workers will guard here.",
                                           "仅可解除附近空闲人员的驻营，解除后就地守卫。" ) : "";
                options.push_back( { row.label.c_str(), hint, ACTION_NULL, "FP3D_CAMP_CONFIRM", row.enabled, true, i } );
                continue;
            }
            if( pet && row.action == "stash" ) {
                has_bag = true;
                continue;
            }
            options.push_back( { row.label.c_str(), row.enabled ? "" :
                                 fp3d_ui::text( "Check skills, tools and materials.", "请检查技能、工具和材料。" ),
                                 ACTION_NULL, pet ? "FP3D_PET_JOB" : "FP3D_PART", row.enabled, true, i } );
        }
        if( has_bag ) {
            options.push_back( { fp3d_ui::text( "Stash in pet bag", "放入宠物背包" ),
                                fp3d_ui::text( "Choose a carried item.", "选择一件随身物品。" ),
                                ACTION_NULL, "FP3D_PET_BAG" } );
        }
        if( workshop ) {
            auto panel = std::make_shared<peer_workbench>();
            const auto components = obj.get_array( "components" );
            const auto targets = obj.get_array( "targets" );
            panel->car = obj.get_string( "car" );
            panel->site = point( obj.get_int( "mx" ), obj.get_int( "my" ) );
            const auto valid = []( int n ) { return n >= -4096 && n <= 4096; };
            if( components.size() > 4096 || targets.size() != rows.size() ||
                !valid( panel->site.x ) || !valid( panel->site.y ) || panel->car.size() > 1024 ) {
                return;
            }
            panel->view.cursor = panel->site;
            for( const JsonArray part : components ) {
                if( part.size() != 10 ) {
                    return;
                }
                workbench_part p{ part.get_int( 0 ), point( part.get_int( 1 ), part.get_int( 2 ) ),
                                  part.get_string( 3 ), part.get_string( 4 ), part.get_int( 5 ),
                                  part[6].get_bool(), part[7].get_bool(), part.get_int( 8 ), part.get_int( 9 ) };
                if( p.index < 0 || !valid( p.mount.x ) || !valid( p.mount.y ) ||
                    p.type.size() > 256 || p.variant.size() > 256 || !vpart_id( p.type ).is_valid() ||
                    ( p.site_x != 99 && ( p.site_x < -2 || p.site_x > 2 || p.site_y < -2 || p.site_y > 2 ) ) ) {
                    return;
                }
                panel->view.parts.push_back( std::move( p ) );
            }
            for( size_t i = 0; i < targets.size(); ++i ) {
                panel->targets.push_back( targets.get_int( i ) );
            }
            if( obj.has_array( "part_status" ) ) {
                const auto status = obj.get_array( "part_status" );
                panel->view.summary = obj.get_string( "summary", "" );
                if( status.size() != panel->view.parts.size() || panel->view.summary.size() > 2048 ) {
                    return;
                }
                for( size_t i = 0; i < status.size(); ++i ) {
                    const auto row = status.get_array( i );
                    if( row.size() != 3 ) {
                        return;
                    }
                    auto &p = panel->view.parts[i];
                    p.leaking = row[2].get_bool();
                    p.label = row.get_string( 0 );
                    p.detail = row.get_string( 1 );
                    if( p.label.size() > 2048 || p.detail.size() > 2048 ) {
                        return;
                    }
                }
            }
            panel->search = obj.get_string( "search", "" );
            panel->section = obj.get_string( "section", "" );
            if( panel->search.size() >= 128 || ( !panel->section.empty() && panel->section != "i" &&
                                                panel->section != "r" && panel->section != "o" ) ) {
                return;
            }
            panel->restore_search();
            panel->notes.resize( rows.size() );
            if( obj.has_array( "work_details" ) ) {
                const auto notes = obj.get_array( "work_details" );
                if( notes.size() != rows.size() ) {
                    return;
                }
                for( size_t i = 0; i < notes.size(); ++i ) {
                    panel->notes[i] = notes.get_string( i );
                }
            }
            for( const auto &row : job_menu_rows ) {
                panel->actions.push_back( row.action );
            }
            panel->options = std::move( options );
            target = at;
            menu = std::move( panel );
            return;
        }
        target = at;
        menu = fp3d_quick_menu::create_dropdown( options, point( at.mouse_x, at.mouse_y ),
                fp3d_modern_ui::scale_percent() );
    } catch( const std::exception & ) {
        return;
    }
}

static std::string browse_request( const tripoint_abs_ms &tile, bool workbench )
{
    std::ostringstream request;
    JsonOut out( request );
    out.start_object();
    out.member( "verb", "browse" );
    if( workbench ) {
        out.member( "workbench", true );
    }
    out.member( "x", tile.x() );
    out.member( "y", tile.y() );
    out.member( "z", tile.z() );
    out.end_object();
    return request.str();
}

std::string browse_request( const tripoint_abs_ms &tile )
{
    return browse_request( tile, false );
}

// Form changes can invalidate visibility and character caches on the host.
// Allow the reliable reply to arrive without resending a mutation request.
static constexpr auto inventory_reply_timeout = std::chrono::seconds( 10 );

void peer_view::request_inventory( const std::string &connection, int page, action_id action )
{
    if( send_message( connection, fp3d_net::kind::inventory, "open" ) ) {
        pending_pickup = pickup_request = 0;
        inventory_start_page = page;
        inventory_start_action = action;
        inventory_deadline = std::chrono::steady_clock::now() + inventory_reply_timeout;
    }
}

void peer_view::request_pickup( const std::string &connection, bool browse )
{
    const auto serial = ++action_sequence;
    if( send_message( connection, fp3d_net::kind::inventory,
                      ( browse ? "nearby_pickup:" : "quick_pickup:" ) + std::to_string( serial ) ) ) {
        pending_pickup = 0;
        pickup_request = serial;
        inventory_start_page = 0;
        inventory_deadline = std::chrono::steady_clock::now() + std::chrono::seconds( 2 );
    }
}

static tripoint_abs_ms spell_origin( const peer_pose &owner )
{
    return tripoint_abs_ms( static_cast<int>( std::floor( owner.x ) ),
                            static_cast<int>( std::floor( owner.y ) ), owner.z );
}

const fp3d_spell_mode::preview *peer_view::visible_spell_overlay() const
{
    const auto &selected = fp3d_spell_mode::selected;
    if( !preview_visible || !spell_overlay || players.empty() || !preview_owner ||
        preview_origin != spell_origin( players.front() ) ||
        ( selected && ( selected->id != preview_id || selected->wand != preview_wand ) ) ||
        !terrain.current_target( { spell_overlay->target.x(), spell_overlay->target.y() }, terrain.version ) ||
        players.front().id != preview_owner || players.front().z != terrain.z ||
        spell_overlay->target.z() != terrain.z || death_tick || menu || inventory ||
        std::chrono::steady_clock::now() >= preview_expiry ) {
        return nullptr;
    }
    for( const auto *layer : { &spell_overlay->area, &spell_overlay->wave } ) {
        for( const auto &p : *layer ) {
            if( !terrain.current_target( { p.x(), p.y() }, terrain.version ) ) {
                return nullptr;
            }
        }
    }
    return &*spell_overlay;
}

std::string peer_view::preview_request( const std::string &id, const tripoint_abs_ms &tile )
{
    const auto now = std::chrono::steady_clock::now();
    const auto &selected = fp3d_spell_mode::selected;
    const auto source = selected && selected->id == id ? selected->wand : std::string();
    const auto owner = players.empty() ? 0 : players.front().id;
    if( !owner || players.front().z != terrain.z ) {
        preview_target.reset();
        spell_overlay.reset();
        return {};
    }
    const auto origin = spell_origin( players.front() );
    if( preview_origin != origin || preview_target != tile || preview_id != id ||
        preview_wand != source || preview_owner != owner ) {
        preview_origin = origin;
        preview_owner = owner;
        preview_wand = source;
        accepted_preview = preview_serial;
        preview_target = tile;
        preview_id = id;
        spell_overlay.reset();
    }
    if( now >= preview_expiry ) {
        spell_overlay.reset();
    }
    const bool wand = !source.empty();
    if( now < next_preview || tile.z() != terrain.z ||
        ( !wand && !terrain.aimed_spells.count( id ) &&
          !std::binary_search( terrain.self_spells.begin(), terrain.self_spells.end(), id ) ) ||
        !terrain.current_target( { tile.x(), tile.y() }, terrain.version ) ) {
        return {};
    }
    next_preview = now + std::chrono::milliseconds( 110 );
    std::ostringstream buffer;
    JsonOut out( buffer );
    out.start_object();
    out.member( "serial", ++preview_serial );
    out.member( "version", terrain.version );
    out.member( "id", id );
    if( wand ) {
        out.member( "wand", selected->wand );
    }
    out.member( "x", tile.x() );
    out.member( "y", tile.y() );
    out.member( "z", tile.z() );
    out.end_object();
    return "preview:" + buffer.str();
}

void peer_view::receive_preview( const std::string &payload )
{
    if( !preview_target || preview_target->z() != terrain.z || menu || death_tick || inventory ||
        players.empty() || !preview_owner || players.front().id != preview_owner ||
        preview_origin != spell_origin( players.front() ) || players.front().z != terrain.z ||
        !terrain.current_target( { preview_target->x(), preview_target->y() }, terrain.version ) ) {
        return;
    }
    try {
        const auto obj = json_loader::from_string( payload.substr( 8 ) ).get_object();
        obj.allow_omitted_members();
        const auto serial = obj.get_member( "serial" ).get_uint64();
        tripoint_abs_ms target;
        if( serial <= accepted_preview || serial > preview_serial ||
            obj.get_member( "owner" ).get_uint64() != preview_owner ||
            obj.get_string( "spell" ) != preview_id || obj.get_string( "source" ) != preview_wand ||
            !obj.read( "target", target ) || target != *preview_target ) {
            return;
        }
        fp3d_spell_mode::preview result{ *preview_target, obj.get_bool( "valid" ),
                                        obj.get_bool( "variable" ), {} };
        const auto area = obj.get_array( "area" );
        if( area.size() > fp3d_spell_mode::max_preview_tiles ) {
            return;
        }
        for( const JsonArray row : area ) {
            if( row.size() != 2 ) {
                return;
            }
            const auto key = std::make_pair( row.get_int( 0 ), row.get_int( 1 ) );
            if( terrain.current_target( key, terrain.version ) ) {
                result.area.emplace_back( key.first, key.second, terrain.z );
            }
        }
        size_t remaining = fp3d_spell_mode::max_preview_tiles - area.size();
        const auto read_runs = [&]( const char *key, std::vector<tripoint_abs_ms> &layer ) {
            for( const JsonArray run : obj.get_array( key ) ) {
                if( run.size() != 3 ) {
                    return false;
                }
                const int x = run.get_int( 0 );
                const int y = run.get_int( 1 );
                const int count = run.get_int( 2 );
                if( count <= 0 || count > 2 * MAX_VIEW_DISTANCE + 1 ||
                    static_cast<size_t>( count ) > remaining ||
                    x > std::numeric_limits<int>::max() - ( count - 1 ) ) {
                    return false;
                }
                remaining -= count;
                for( int offset = 0; offset < count; ++offset ) {
                    if( terrain.current_target( { x + offset, y }, terrain.version ) ) {
                        layer.emplace_back( x + offset, y, terrain.z );
                    }
                }
            }
            return true;
        };
        if( obj.has_member( "runs" ) && ( area.size() != 0 || !read_runs( "runs", result.area ) ) ) {
            return;
        }
        if( obj.has_member( "wave" ) && ( preview_id != "storm_shipwrecker" ||
                                         !read_runs( "wave", result.wave ) ) ) {
            return;
        }
        accepted_preview = serial;
        spell_overlay = std::move( result );
        preview_expiry = std::chrono::steady_clock::now() + std::chrono::milliseconds( 450 );
    } catch( const std::exception & ) {
        return;
    }
}

std::string peer_view::look_request()
{
    const auto now = std::chrono::steady_clock::now();
    if( !inspection || !inspection->revision || now < next_look || menu ||
        !terrain.current_target( { inspection->position.x(), inspection->position.y() },
                                 inspection->revision ) ) {
        return {};
    }
    next_look = now + std::chrono::milliseconds( 350 );
    if( !look_target || *look_target != inspection->position || look_version != inspection->revision ) {
        look_target = inspection->position;
        look_version = inspection->revision;
        look_lines.clear();
        accepted_look = look_serial;
    }
    std::ostringstream buffer;
    JsonOut out( buffer );
    out.start_object();
    out.member( "serial", ++look_serial );
    out.member( "version", look_version );
    out.member( "x", look_target->x() );
    out.member( "y", look_target->y() );
    out.member( "z", look_target->z() );
    out.end_object();
    return "look:" + buffer.str();
}

void peer_view::receive_look( const std::string &payload )
{
    if( !inspection || !look_target || *look_target != inspection->position ||
        look_version != inspection->revision || terrain.z != look_target->z() ||
        !terrain.current_target( { look_target->x(), look_target->y() }, look_version ) ) {
        return;
    }
    try {
        const auto obj = json_loader::from_string( payload.substr( 5 ) ).get_object();
        obj.allow_omitted_members();
        const auto serial = obj.get_member( "serial" ).get_uint64();
        if( serial <= accepted_look || serial > look_serial ) {
            return;
        }
        std::vector<fp3d_hud::data::message_entry> rows;
        for( const JsonArray row : obj.get_array( "lines" ) ) {
            if( rows.size() >= 8 || row.size() != 2 || row.get_string( 0 ).size() > 8192 ) {
                return;
            }
            rows.push_back( { row.get_string( 0 ), color_from_string( row.get_string( 1 ),
                              report_color_error::no ) } );
        }
        accepted_look = serial;
        look_lines = std::move( rows );
        look_expiry = std::chrono::steady_clock::now() + std::chrono::seconds( 1 );
        inspection->expiry = {};
    } catch( const std::exception & ) {
        return;
    }
}

static void match_spell_offers( inventory_snapshot &inventory, const peer_map &terrain )
{
    for( auto &row : inventory.spell_book.spells ) {
        const bool self = std::binary_search( terrain.self_spells.begin(), terrain.self_spells.end(), row.id );
        const bool aimed = terrain.aimed_spells.count( row.id ) != 0;
        row.available = !row.wand.empty() || self || aimed;
        row.automatic = row.wand.empty() && self && ( row.automatic || !aimed );
        const auto refresh = [&]( auto &selected ) {
            if( !selected || selected->id != row.id || selected->wand != row.wand ) {
                return;
            }
            if( row.moves <= 0 || row.automatic ) {
                selected->locked_monster = 0;
            }
            static_cast<fp3d_spell_mode::entry &>( *selected ) = row;
            selected->price = std::to_string( row.cost ) + " " +
                              ( row.wand.empty() ? spell( spell_id( row.id ) ).energy_string() :
                                realtime::aimed_consumable( row.wand ) ? fp3d_ui::text( "unit", "份" ) :
                                fp3d_ui::text( "charge", "充能" ) );
        };
        refresh( fp3d_spell_mode::selected );
        for( auto &slot : fp3d_spell_mode::shortcuts ) {
            refresh( slot );
        }
    }
}

// A focused pickup snapshot supplies item identities and the host's method
// mask. Keep the ordinary inventory transport, without opening a backpack.
class peer_butchery final : public cataimgui::window
{
    public:
        explicit peer_butchery( std::shared_ptr<inventory_snapshot> data ) :
            window( fp3d_ui::text( "Process corpse", "处理尸体" ), ImGuiWindowFlags_NoCollapse ),
            items( std::move( data ) ) {}

    private:
        std::shared_ptr<inventory_snapshot> items;
        int confirm = -1;
        int hovered = -1;
        enum class scope { single, tile, nearby };
        scope selection = scope::single;
        size_t selected = 0;
        std::vector<uilist_entry> methods;

        cataimgui::bounds get_bounds() override {
            return { -1, -1, .85f, .82f };
        }

        void draw_controls() override {
            using fp3d_ui::text;
            using detail = inventory_snapshot::detail;
            auto &bag = *items;
            if( !bag.feedback.empty() ) {
                ImGui::TextWrapped( "%s", bag.feedback.c_str() );
            }
            ImGui::BeginDisabled( !bag.pending.empty() );
            const auto is_corpse = [&]( size_t i ) {
                return i < bag.details.size() && bag.view.entries[i].nearby &&
                       bag.details[i].sprite == "corpse";
            };
            while( selected < bag.details.size() && !is_corpse( selected ) ) {
                ++selected;
            }
            if( selected == bag.details.size() ) {
                ImGui::EndDisabled();
                is_open = false;
                return;
            }
            const auto scope_button = [&]( scope next, const std::string &caption ) {
                if( ImGui::RadioButton( caption.c_str(), selection == next ) ) {
                    selection = next;
                    confirm = hovered = -1;
                    methods.clear();
                }
            };
            scope_button( scope::single, text( "Single", "单具" ) );
            ImGui::SameLine();
            scope_button( scope::tile, string_format( text( "All on this tile (%d)", "本格全部（%d 具）" ),
                          bag.tile_corpses.back() ) );
            ImGui::SameLine();
            scope_button( scope::nearby, string_format( text( "All in pickup range (%d)", "附近全部（%d 具）" ),
                          bag.nearby_corpses.back() ) );
            const bool batch = selection != scope::single;
            if( batch ) {
                ImGui::TextWrapped( "%s", text( "Only eligible corpses. Choose individually for consent.",
                                                "仅处理符合条件的尸体，需要确认的请单独选择。" ) );
            } else {
                ImGui::SetNextItemWidth( -1 );
                if( ImGui::BeginCombo( "##corpse", bag.view.entries[selected].name.c_str() ) ) {
                    for( size_t i = 0; i < bag.details.size(); ++i ) {
                        if( is_corpse( i ) ) {
                            ImGui::PushID( static_cast<int>( i ) );
                            if( ImGui::Selectable( bag.view.entries[i].name.c_str(), selected == i ) ) {
                                selected = i;
                                confirm = hovered = -1;
                                methods.clear();
                            }
                            ImGui::PopID();
                        }
                    }
                    ImGui::EndCombo();
                }
            }
            const auto &row = bag.details[selected];
            if( methods.empty() ) {
                uilist list;
                if( batch ) {
                    realtime::batch_butchery_menu( list, selection == scope::tile ?
                                                   bag.tile_corpses : bag.nearby_corpses );
                } else {
                    realtime::butchery_menu( list, ( row.actions & detail::butcher_mask ) / detail::butcher,
                                             row.butcher_info );
                }
                methods = std::move( list.entries );
                const auto first = std::find_if( methods.begin(), methods.end(), []( const uilist_entry &e ) {
                    return e.enabled;
                } );
                hovered = first == methods.end() ? 0 : static_cast<int>( first - methods.begin() );
            }
            const float height = std::max( ImGui::GetFrameHeight(), ImGui::GetContentRegionAvail().y -
                                           ImGui::GetFrameHeightWithSpacing() * 1.5f );
            ImGui::BeginChild( "##methods", ImVec2( ImGui::GetContentRegionAvail().x * .58f, height ) );
            for( size_t i = 0; i < methods.size(); ++i ) {
                const auto &entry = methods[i];
                const int slot = entry.retval;
                const int warning = ( row.butcher_warnings >> ( 2 * slot ) ) & 3;
                ImGui::PushID( slot );
                const std::string caption = remove_color_tags( entry.txt + "\n" + entry.ctxt );
                ImGui::BeginDisabled( !entry.enabled );
                if( ImGui::Selectable( caption.c_str(), hovered == static_cast<int>( i ),
                                       0, ImVec2( 0, ImGui::GetTextLineHeight() * 2 + 12 ) ) ) {
                    confirm = !batch && warning ? slot : -1;
                    if( batch ) {
                        bag.request( selected, selection == scope::tile ? "corpse_tile" : "corpse_nearby", slot );
                    } else if( !warning ) {
                        bag.request( selected, "butcher", slot );
                    }
                }
                ImGui::EndDisabled();
                if( ImGui::IsItemHovered( ImGuiHoveredFlags_AllowWhenDisabled ) && confirm < 0 ) {
                    hovered = static_cast<int>( i );
                }
                ImGui::PopID();
            }
            if( !batch && ( row.actions & detail::pulp ) &&
                ImGui::Button( text( "Pulp corpse", "砸碎尸体" ), ImVec2( -1, 0 ) ) ) {
                confirm = -1;
                bag.request( selected, "pulp" );
            }
            ImGui::EndChild();
            ImGui::SameLine();
            ImGui::BeginChild( "##details", ImVec2( 0, height ) );
            if( !batch && !( row.actions & detail::butcher_mask ) ) {
                ImGui::TextWrapped( "%s", bag.view.entries[selected].corpse_busy ?
                                    text( "Already in use.", "已有玩家在处理这具尸体。" ) :
                                    text( "Check tools, reach and corpse condition.", "请检查工具、距离和尸体状态。" ) );
            }
            if( confirm >= 0 ) {
                const int slot = confirm;
                const int warning = ( row.butcher_warnings >> ( 2 * slot ) ) & 3;
                if( warning & 1 ) {
                    ImGui::TextWrapped( "%s", text( "This will hurt your morale.", "这样做会降低你的士气。" ) );
                }
                if( warning & 2 ) {
                    ImGui::TextWrapped( "%s", text( "Witnesses may turn hostile.", "目击者可能会对你产生敌意。" ) );
                }
                if( ImGui::Button( text( "Proceed", "确认继续" ) ) ) {
                    bag.request( selected, "butcher", slot, warning );
                    confirm = -1;
                }
                ImGui::SameLine();
                if( ImGui::Button( text( "Cancel", "取消" ) ) ) {
                    confirm = -1;
                }
                ImGui::Separator();
            }
            if( hovered >= 0 && hovered < static_cast<int>( methods.size() ) ) {
                const auto &entry = methods[hovered];
                fp3d_simple_ui::accent_text( remove_color_tags( entry.txt ) );
                ImGui::TextWrapped( "%s", remove_color_tags( entry.desc ).c_str() );
            }
            ImGui::EndChild();
            ImGui::EndDisabled();
            if( ImGui::Button( text( "Close", "关闭" ), ImVec2( -1, 0 ) ) ) {
                is_open = false;
            }
        }
};

void peer_view::receive_inventory( const std::string &payload )
{
    if( death_tick ) {
        return;
    }
    if( payload.compare( 0, 8, "preview:" ) == 0 ) {
        receive_preview( payload );
        return;
    }
    if( payload.compare( 0, 5, "look:" ) == 0 ) {
        receive_look( payload );
        return;
    }
    if( payload.compare( 0, 5, "ammo:" ) == 0 ) {
        const auto prefix = reload_request + ":";
        if( reload_request.empty() || payload.compare( 0, prefix.size(), prefix ) != 0 ||
            std::chrono::steady_clock::now() >= inventory_deadline || menu || inventory ||
            target || chat::typing() || fp3d_compositor::controls() == fp3d_input::mode::original_2d ) {
            return;
        }
        inventory_deadline = {};
        try {
            std::vector<std::string> labels;
            std::vector<itype_id> types;
            const auto rows = json_loader::from_string( payload.substr( prefix.size() ) ).get_array();
            for( const JsonValue row : rows ) {
                if( row.test_string() ) {
                    // Older hosts sent only the display label.
                    labels.push_back( row.get_string() );
                    types.emplace_back();
                } else {
                    const auto fields = row.get_array();
                    labels.push_back( fields.get_string( 0 ) );
                    types.emplace_back( fields.get_string( 1 ) );
                }
            }
            if( !labels.empty() ) {
                reload_labels = std::move( labels );
                menu = fp3d_quick_menu::create_context( fp3d_reload_wheel::entries( reload_labels, types ),
                        fp3d_reload_wheel::heading(), fp3d_modern_ui::scale_percent() );
            }
        } catch( const std::exception & ) {
            reload_request.clear();
        }
        return;
    }
    if( payload.compare( 0, 6, "atlas:" ) == 0 ) {
        auto *target_map = talking && talking->route ? &talking->route->map : inventory.get();
        if( target_map && target_map->read_atlas( payload ) ) {
            target_map->next_atlas = std::chrono::steady_clock::now() + std::chrono::milliseconds( 90 );
        }
        return;
    }
    if( payload.compare( 0, 7, "garage:" ) == 0 || payload.compare( 0, 7, "animal:" ) == 0 ||
        payload.compare( 0, 7, "heatui:" ) == 0 ||
        payload.compare( 0, 7, "campui:" ) == 0 || payload.compare( 0, 7, "fuelui:" ) == 0 ) {
        receive_job_menu( payload );
        return;
    }
    if( payload.compare( 0, 5, "talk:" ) == 0 ) {
        receive_talk( payload );
        return;
    }
    if( talking && !talking->closing ) {
        return;
    }
    if( payload.compare( 0, 8, "kitchen:" ) == 0 ) {
        if( inventory && menu && inventory->read_heaters( payload ) ) {
            inventory_deadline = {};
        }
        return;
    }
    if( payload.compare( 0, 6, "diary:" ) == 0 ) {
        if( inventory && menu && inventory->read_diary( payload ) ) {
            inventory_deadline = {};
        }
        return;
    }
    if( payload.compare( 0, 7, "health:" ) == 0 ) {
        if( inventory && menu && inventory->shows_health() ) {
            if( inventory->read_health( payload ) ) {
                update_guest_portrait( *this, *inventory );
                match_spell_offers( *inventory, terrain );
            }
        }
        return;
    }
    if( payload.compare( 0, 6, "zones:" ) == 0 ) {
        if( inventory && menu && inventory->shows_zones() ) {
            inventory->read_zones( payload );
        }
        return;
    }
    if( payload.compare( 0, 8, "journal:" ) == 0 ) {
        if( inventory && menu && ( inventory->shows_journal() ||
                                    ( inventory->page == 7 && inventory->more_section == 7 ) ) ) {
            inventory->read_journal( payload );
        }
        return;
    }
    if( payload.compare( 0, 6, "items:" ) == 0 ) {
        if( inventory && menu && !target && inventory->shows_items() &&
            std::chrono::steady_clock::now() >= inventory_deadline ) {
            inventory->read_items( payload );
        }
        return;
    }
    if( payload.compare( 0, 7, "people:" ) == 0 ) {
        if( inventory && menu ) {
            inventory->read_people( payload );
        }
        return;
    }
    // A walk may take longer than the ordinary request deadline. Only the
    // matching arrival can open a panel, and never over a newer interaction.
    size_t offset = 0;
    bool corpse_menu = dynamic_cast<peer_butchery *>( menu.get() ) != nullptr;
    const bool near_pickup = payload.compare( 0, 7, "nearby:" ) == 0;
    if( near_pickup ) {
        const auto prefix = "nearby:" + std::to_string( pickup_request ) + ":";
        if( !pickup_request || payload.compare( 0, prefix.size(), prefix ) != 0 ) {
            return;
        }
        pickup_request = 0;
        if( std::chrono::steady_clock::now() >= inventory_deadline || menu || target ||
            inventory || talking || chat::typing() ) {
            return;
        }
        inventory_deadline = {};
        offset = prefix.size();
        if( offset == payload.size() || payload[offset] != '{' ) {
            if( offset < payload.size() ) {
                log_event( hud, payload.substr( offset ), c_white );
            }
            return;
        }
    } else if( payload.compare( 0, 7, "pickup:" ) == 0 ) {
        const auto prefix = "pickup:" + std::to_string( pending_pickup ) + ":";
        if( !pending_pickup || payload.compare( 0, prefix.size(), prefix ) != 0 ) {
            return;
        }
        const bool current = pending_pickup == action_sequence;
        corpse_menu = pending_corpse_menu == pending_pickup;
        pending_corpse_menu = 0;
        pending_pickup = 0;
        if( !current || menu || target || inventory || talking || work || chat::typing() ||
            std::chrono::steady_clock::now() < inventory_deadline ) {
            return;
        }
        offset = prefix.size();
    } else if( std::chrono::steady_clock::now() >= inventory_deadline || target || ( inventory && !menu ) ) {
        return;
    }
    if( payload.compare( 0, 13, "craft-choice:" ) == 0 ) {
        if( inventory && menu && inventory->page == 2 && inventory->read_craft_offer( payload ) ) {
            inventory_deadline = {};
            inventory->send_after = std::chrono::steady_clock::now() + std::chrono::milliseconds( 125 );
        }
        return;
    }
    const bool build_preview = payload.compare( 0, 6, "build:" ) == 0;
    if( build_preview || payload.compare( 0, 7, "recipe:" ) == 0 ) {
        if( inventory && ( build_preview ? inventory->read_build( payload ) : inventory->read_recipe( payload ) ) ) {
            inventory_deadline = {};
            inventory->send_after = std::chrono::steady_clock::now() + std::chrono::milliseconds( 125 );
        }
        return;
    }
    auto next = std::make_shared<inventory_snapshot>();
    const bool valid = offset ? next->read( payload.substr( offset ) ) && ( near_pickup || next->focused ) :
                       next->read( payload );
    if( valid && ( !inventory || next->revision > inventory->revision ) ) {
        inventory_deadline = {};
        menu.reset();
        talking.reset();
        next->nearby_pickup = near_pickup ||
                              ( !next->focused && inventory && inventory->nearby_pickup );
        const int initial_page = std::exchange( inventory_start_page, 0 );
        const auto initial_action = std::exchange( inventory_start_action, ACTION_NULL );
        next->page = next->selected_person > 0 ? 6 : ( inventory ? inventory->page : initial_page );
        const auto ground_id = std::exchange( ground_action_id, 0 );
        if( ground_id && !inventory && next->focused && !corpse_menu &&
            ( initial_action == ACTION_WIELD || initial_action == ACTION_WEAR || initial_action == ACTION_USE ) ) {
            const auto match = std::find_if( next->details.begin(), next->details.end(),
            [ground_id]( const auto &row ) { return row.id == ground_id; } );
            const size_t index = std::distance( next->details.begin(), match );
            if( match == next->details.end() || !next->view.entries[index].nearby ) {
                log_event( hud, fp3d_ui::text( "Item moved. Select it again.", "物品已移动，请重新选择。" ), c_yellow );
                return;
            }
            next->request( index, initial_action == ACTION_WIELD ? "wield" :
                           initial_action == ACTION_WEAR ? "wear" : "use_options" );
        } else if( inventory ) {
            next->use_menu = inventory->use_menu;
            next->use_menu.quantities.clear();
        } else if( initial_action == ACTION_BIONICS && initial_page == 0 ) {
            const auto module = std::find_if( next->details.begin(), next->details.end(),
            []( const auto &row ) { return row.implant_risk >= 0; } );
            if( module == next->details.end() ) {
                log_event( hud, fp3d_ui::text( "No installable CBM. Check the couch, module and anesthetic.",
                                              "没有可安装的插件。请检查手术床位置、插件和麻醉剂。" ), c_yellow );
                return;
            }
            next->feedback = fp3d_ui::text( "Right-click a CBM and choose Install with Autodoc.",
                                            "右键仿生插件，选择「使用自动手术台安装」。" );
        } else if( initial_action == ACTION_USE ) {
            next->use_menu.active = true;
        } else if( initial_action == ACTION_DROP ) {
            next->use_menu.active = true;
            next->use_menu.dropping = true;
            next->use_menu.backpack_only = true;
        } else if( initial_action == ACTION_INVENTORY ) {
            next->use_menu.backpack_only = true;
        }
        if( !inventory && initial_page == 7 ) {
            if( initial_action == ACTION_AUTOPICKUP || initial_action == ACTION_AUTONOTES ||
                initial_action == ACTION_COLOR ) {
                next->more_section = 3;
                next->focus_setting = initial_action;
            } else {
                next->more_section = 6;
            }
        }
        if( inventory ) {
            if( next->selected_person < 0 ) {
                next->selected_person = inventory->selected_person;
            }
            next->more_section = inventory->more_section;
            next->favorites = std::move( inventory->favorites );
            next->filters = std::move( inventory->filters );
            next->spell_search = std::move( inventory->spell_search );
            next->favorite_spells_only = inventory->favorite_spells_only;
            if( next->inherit_pickup_view( *inventory ) ) {
                next->nearby_pickup = true;
            }
        }
        if( inventory && next->page == 4 ) {
            next->map_center = inventory->map_center;
            next->map_selection = inventory->map_selection;
            next->map_radius = inventory->map_radius;
            next->map_camera = inventory->map_camera;
        }
        if( !next->feedback.empty() ) {
            log_event( hud, next->feedback, c_white );
        }
        requested_program = next->activity_started && inventory ? inventory->requested_program : 0;
        if( next->activity_started ) {
            // Acknowledge only a newly accepted job. Reopening the panel
            // during ongoing work must not dismiss it again.
            inventory.reset();
            return;
        }
        next->send_after = std::chrono::steady_clock::now() + std::chrono::milliseconds( 125 );
        if( !players.empty() ) {
            const auto &self = players.front();
            next->aboard = self.flags & ( peer_pose::driving | peer_pose::passenger );
            if( self.flags & peer_pose::driving ) {
                next->driver_vehicle = self.chassis;
            }
        }
        if( corpse_menu ) {
            // Only a single unambiguous target may be preselected.
            size_t count = 0;
            for( size_t i = 0; i < next->details.size(); ++i ) {
                const auto &row = next->details[i];
                if( row.sprite == "corpse" && next->view.entries[i].nearby ) {
                    ++count;
                    next->corpse_menu_item = row.id;
                }
            }
            if( count != 1 ) {
                next->corpse_menu_item = 0;
                next->feedback = count ? fp3d_ui::text( "Choose a corpse or select a group.",
                                 "可选择单具尸体，也可以批量处理本格或附近的尸体。" ) :
                                 fp3d_ui::text( "No accessible corpse here.", "这里没有可接触的尸体。" );
            }
        }
        next->room_mods = room_mods;
        match_spell_offers( *next, terrain );
        next->sightings = terrain.sightings;
        next->history = history;
        next->update_sidebar( hud );
        update_guest_portrait( *this, *next );
        update_guest_minimap( *this, *next );
        inventory = std::move( next );
        if( corpse_menu ) {
            menu = std::make_shared<peer_butchery>( inventory );
        } else {
            menu = fp3d_modern_ui::open_peer_inventory( inventory );
        }
        chat::block_input_while_open( menu );
    }
}

static const char *dashboard_control_label( const vehicle_dashboard &station )
{
    return station.controls ? fp3d_ui::text( "Let go of controls", "松开驾驶控制" ) :
           fp3d_ui::text( "Take control", "接管驾驶" );
}

std::vector<fp3d_quick_menu::entry> vehicle_dashboard::device_choices( bool wheel ) const
{
    std::vector<fp3d_quick_menu::entry> choices;
    // Reorder only the presentation. switch_target remains the original server row.
    const auto add_device = [&]( size_t i ) {
        const auto &device = devices[i];
        choices.push_back( { device.label.c_str(), device.label.c_str(), ACTION_NULL,
                             nullptr, device.enabled, true, i } );
    };
    const auto up = wheel ? flight_row( true ) : std::nullopt;
    const auto down = wheel ? flight_row( false ) : std::nullopt;
    if( up ) {
        add_device( *up );
    }
    if( down ) {
        add_device( *down );
    }
    if( controls && autodrive_kmh ) {
        choices.push_back( { navigating ? fp3d_ui::text( "Cancel autodrive", "取消自动驾驶" ) :
                             fp3d_ui::text( "Autodrive", "自动驾驶" ),
                             navigating ? "" : fp3d_ui::text( "Choose a destination on the map", "在地图上选择目的地" ),
                             ACTION_NULL, navigating ? "FP3D_STOP_AUTODRIVE" : "FP3D_AUTODRIVE" } );
        choices.push_back( { fp3d_ui::text( "Speed limit", "自动驾驶限速" ), "",
                             ACTION_NULL, "FP3D_AUTODRIVE_SPEED" } );
    }
    if( wheel ) {
        choices.push_back( fp3d_quick_menu::auto_attack_entry() );
    }
    if( controls && autodrive_kmh && navigating ) {
        return choices;
    }
    if( wheel ) {
        choices.push_back( { fp3d_ui::text( "Vehicle controls", "车辆控制" ), "",
                             ACTION_CONTROL_VEHICLE, "FP3D_STATUS" } );
        choices.push_back( { dashboard_control_label( *this ), "",
                             ACTION_CONTROL_VEHICLE, "FP3D_STATION" } );
    }
    for( int i = 0; i < static_cast<int>( devices.size() ); ++i ) {
        if( i != up && i != down ) {
            add_device( i );
        }
    }
    if( choices.empty() ) {
        choices.push_back( { fp3d_ui::text( "No devices", "没有可用设备" ), "",
                             ACTION_NULL, nullptr, false } );
    }
    return choices;
}

static void open_dashboard_menu( peer_view &view, point anchor, bool show_status, bool wheel = false )
{
    view.device_menu = view.dashboard;
    if( show_status && view.hud.driving && !view.dashboard.navigating ) {
        view.menu = std::make_shared<fp3d_vehicle_status_window>( *view.hud.driving, !view.work );
        return;
    }
    const auto choices = view.device_menu->device_choices( wheel );
    const int scale = fp3d_modern_ui::scale_percent();
    view.menu = wheel ? fp3d_quick_menu::create_context( choices,
                fp3d_ui::text( "Vehicle devices", "载具设备" ), scale ) :
                fp3d_quick_menu::create_dropdown( choices, anchor, scale );
}

void peer_view::send_dashboard( const std::string &connection, int row )
{
    std::ostringstream request;
    JsonOut out( request );
    out.start_object();
    out.member( "sequence", ++action_sequence );
    out.member( "dashboard", dashboard.vehicle_id );
    out.member( "revision", dashboard.revision );
    out.member( "row", row );
    out.end_object();
    send_message( connection, fp3d_net::kind::interact, request.str() );
}

std::optional<peer_view::assist_option> peer_view::assist_for( std::uint64_t entity ) const
{
    if( players.empty() || death_tick || !entity || players.front().id == entity ||
        ( players.front().flags & ( peer_pose::sleeping | peer_pose::dead | peer_pose::driving ) ) ) {
        return std::nullopt;
    }
    const auto &self = players.front();
    for( const auto &other : players ) {
        if( other.id != entity || !other.job.work || other.z != self.z ||
            std::abs( std::floor( other.x ) - std::floor( self.x ) ) > 1 ||
            std::abs( std::floor( other.y ) - std::floor( self.y ) ) > 1 ) {
            continue;
        }
        const bool stop = self.job.helping == entity;
        if( stop || ( !work && ( self.job.activity.empty() || self.job.helping ) ) ) {
            return assist_option{ { entity, other.job.work }, stop };
        }
    }
    return std::nullopt;
}

void peer_view::send_assist( const std::string &connection )
{
    if( !assist_menu ) {
        return;
    }
    const auto current = assist_for( assist_menu->job.entity );
    if( !current || current->job.work != assist_menu->job.work || current->stop != assist_menu->stop ) {
        return;
    }
    std::ostringstream request;
    JsonOut out( request );
    out.start_object();
    out.member( "sequence", ++action_sequence );
    out.member( "assist", current->job.entity );
    out.member( "assignment", current->job.work );
    out.member( "stop", current->stop );
    out.end_object();
    send_message( connection, fp3d_net::kind::interact, request.str() );
}

static bool offers_pump( const ter_str_id &terrain, const furn_str_id &fixture )
{
    return !fixture.is_empty() && !fixture.is_null() ?
           fixture.is_valid() && fixture->has_examine( iexamine::gaspump ) :
           terrain.is_valid() && terrain->has_examine( iexamine::gaspump );
}

static bool offers_water( const ter_str_id &terrain, const furn_str_id &fixture )
{
    return ( terrain.is_valid() && ( terrain->has_examine( iexamine::finite_water_source ) ||
             ( !terrain->liquid_source_item_id.is_null() && terrain->liquid_source_count == std::make_pair( 0, 0 ) ) ) ) ||
           ( fixture.is_valid() && fixture->has_examine( iexamine::finite_water_source ) );
}

static bool offers_site_menu( const peer_tile &cell )
{
    const furn_str_id fixture( cell.second );
    return !cell.remembered && cell.vehicle.empty() &&
           ( !cell.trap_id.empty() || site_action( cell ) ||
             ( fixture.is_valid() && ( fixture->has_flag( ter_furn_flag::TFLAG_AUTODOC ) ||
                                       fixture->has_examine( iexamine::vending ) ) ) );
}

static bool offers_terminal_or_water( const peer_tile &cell )
{
    if( cell.remembered || !cell.vehicle.empty() ) {
        return false;
    }
    const ter_str_id terrain( cell.first );
    const furn_str_id fixture( cell.second );
    return offers_pump( terrain, fixture ) || offers_water( terrain, fixture ) ||
           ( terrain.is_valid() && terrain->has_flag( ter_furn_flag::TFLAG_CONSOLE ) ) ||
           ( !cell.second.empty() && fixture.is_valid() && fixture->has_flag( ter_furn_flag::TFLAG_CONSOLE ) );
}

static bool offers_smash( const peer_tile &cell )
{
    const ter_str_id ground( cell.first );
    const furn_str_id furniture( cell.second );
    return ( ground.is_valid() && ground->bash && !ground->bash->bash_below ) ||
           ( !cell.second.empty() && furniture.is_valid() && furniture->bash );
}

static bool offers_grab( const peer_tile &cell )
{
    const furn_str_id furniture( cell.second );
    return cell.cart || ( !cell.second.empty() && furniture.is_valid() && furniture->is_movable() );
}

// Inspect only the observer's published cells. A guest has no authoritative
// local map to pass to the single-player inspection query.
void peer_view::inspect_tile( const std::optional<tripoint_abs_ms> &position, bool perspective,
                              std::uint64_t entity, const fp3d_targeting::target *picked )
{
    if( !position || players.empty() || position->z() != terrain.z || players.front().z != terrain.z ) {
        inspection.reset();
        return;
    }
    const auto key = std::make_pair( position->x(), position->y() );
    const auto now = std::chrono::steady_clock::now();
    const bool part_hit = picked && picked->type == fp3d_targeting::kind::vehicle;
    const creature_pose *actor = nullptr;
    if( !part_hit && now - creature_time <= std::chrono::seconds( 1 ) ) {
        const auto match = std::find_if( creatures.begin(), creatures.end(), [&]( const auto &row ) {
            const auto &pose = row.second;
            return ( entity ? row.first == entity :
                     std::floor( pose.x ) == key.first && std::floor( pose.y ) == key.second ) &&
                   creature_sprite_visible( pose );
        } );
        if( match != creatures.end() ) {
            actor = &match->second;
        }
    }
    const bool show_tile = ( !actor || !actor->actor_only ) && terrain.current_target( key, terrain.version );
    if( ( entity && !actor ) || ( !show_tile && !actor ) ) {
        inspection.reset();
        return;
    }
    const auto &self = players.front();
    const int distance = square_dist( *position, tripoint_abs_ms( static_cast<int>( std::floor( self.x ) ),
                                      static_cast<int>( std::floor( self.y ) ), self.z ) );
    const auto environment = [&]( tile_inspection &info, const peer_tile &cell ) {
        const ter_str_id terrain_id( cell.first );
        const furn_str_id furnishing( cell.second );
        if( terrain_id.is_valid() ) {
            fp3d_hud::describe_tile( info.lines, terrain_id.obj(),
                                     !cell.second.empty() && furnishing.is_valid() ? &furnishing.obj() : nullptr );
        }
        if( look_target && *look_target == *position && look_version == cell.changed_at &&
            now < look_expiry && !look_lines.empty() ) {
            info.lines.insert( info.lines.end(), look_lines.begin(), look_lines.end() );
        } else {
            const bool dark = cell.light == lit_level::DARK;
            const bool dim = cell.light == lit_level::LOW;
            info.lines.push_back( { dark ? fp3d_ui::text( "Lighting: dark", "光照：黑暗" ) :
                                   dim ? fp3d_ui::text( "Lighting: dim", "光照：昏暗" ) :
                                   fp3d_ui::text( "Lighting: bright", "光照：明亮" ),
                                   dark ? c_red : dim ? c_light_gray : c_yellow } );
        }
    };
    // Sprite-only visibility must never reveal the tile behind an obstruction.
    if( actor ) {
        inspection = tile_inspection{ *position, distance, 0, lit_level::LOW, perspective, now };
        auto &info = *inspection;
        if( actor->can_talk && actor->outfit && !work && !dashboard.vehicle_id ) {
            info.prompt = fp3d_ui::text( "Press [E] to talk", "按[E]交谈" );
        }
        info.icon = actor->layers.empty() ? "" : actor->layers.front();
        const mtype_id type( info.icon );
        const bool known = !actor->outfit && info.icon != "unknown_monster" && type.is_valid();
        const auto name = actor->display_name.empty() && known ? type->nname() : actor->display_name;
        info.lines.push_back( { actor->outfit ? actor->nickname : known ? string_format( _( "the %s" ), name ) :
                                fp3d_ui::text( "Unknown creature", "未知生物" ), c_white } );
        if( actor->max_health > 0 ) {
            const auto bar = get_hp_bar( actor->health, actor->max_health, !actor->outfit );
            info.lines.push_back( { bar.first, bar.second } );
        }
        if( known && actor->behavior >= 0 ) {
            const auto label = monster_attitude_display( static_cast<monster_attitude>( actor->behavior ) );
            info.lines.push_back( { label.first, label.second } );
        } else if( actor->outfit && actor->behavior >= 0 ) {
            info.lines.push_back( { npc_attitude_name( static_cast<npc_attitude>( actor->behavior ) ), c_light_gray } );
        } else {
            for( const auto attitude : { Creature::Attitude::HOSTILE, Creature::Attitude::NEUTRAL,
                                         Creature::Attitude::FRIENDLY } ) {
                if( actor->attitude == Creature::attitude_raw_string( attitude ) ) {
                    const auto &label = Creature::get_attitude_ui_data( attitude );
                    info.lines.push_back( { label.first.translated(), label.second } );
                    break;
                }
            }
        }
        info.lines.push_back( { string_format( fp3d_ui::text( "Distance: %d tiles", "距离 %d 格" ),
                                              distance ), c_light_gray } );
        if( show_tile ) {
            const auto &cell = terrain.cells.at( key );
            info.revision = cell.changed_at;
            info.light = cell.light;
            const auto &underfoot = cell.inspection_text;
            if( !underfoot.empty() ) {
                info.lines.push_back( { underfoot, c_light_gray } );
            }
            environment( info, cell );
        }
        return;
    }
    const auto &cell = terrain.cells.at( key );
    if( !part_hit && inspection && inspection->position == *position && inspection->distance == distance &&
        inspection->revision == cell.changed_at && inspection->light == cell.light &&
        inspection->perspective == perspective && now < inspection->expiry ) {
        return;
    }
    inspection = tile_inspection{ *position, distance, cell.changed_at, cell.light, perspective,
                                 now + std::chrono::milliseconds( 200 ) };
    auto &info = *inspection;
    const ter_str_id ground( cell.first );
    if( !ground.is_valid() ) {
        inspection.reset();
        return;
    }
    const furn_str_id furniture( cell.second );
    const bool furnished = !cell.second.empty() && furniture.is_valid();
    info.icon = furnished ? cell.second : cell.first;
    if( part_hit ) {
        // The roof, seat and controls can occupy one tile. Resolve the drawn
        // component against the latest visible chassis, never the native map.
        const auto car = terrain.vehicles.find( picked->vehicle_entity_id );
        if( !picked->vehicle_entity_id || picked->position != *position ||
            car == terrain.vehicles.end() || !car->second || !picked->vehicle_origin ||
            car->second->origin != *picked->vehicle_origin || picked->vehicle_part < 0 ) {
            inspection.reset();
            return;
        }
        const auto &parts = car->second->parts;
        const auto part = std::find_if( parts.begin(), parts.end(), [&]( const auto &candidate ) {
            return !candidate.hidden && candidate.index == picked->vehicle_part &&
                   candidate.native_position == *position && candidate.id == picked->id &&
                   candidate.mount_x == picked->vehicle_mount_x && candidate.mount_y == picked->vehicle_mount_y;
        } );
        if( part == parts.end() || !vpart_id( part->id ).is_valid() ) {
            inspection.reset();
            return;
        }
        info.expiry = now;
        if( !car->second->name.empty() ) {
            info.lines.push_back( { car->second->name, c_yellow } );
        }
        info.lines.push_back( { vpart_id( part->id )->name(), part->broken ? c_light_red : c_white } );
        info.icon = "vp_" + part->id;
        if( !part->variant.empty() ) {
            info.icon += vehicles::variant_separator;
            info.icon += part->variant;
        }
    } else if( const auto car = terrain.vehicles.find( cell.sprite_vehicle );
               cell.sprite_vehicle && car != terrain.vehicles.end() && car->second ) {
        if( !car->second->name.empty() ) {
            info.lines.push_back( { car->second->name, c_yellow } );
        }
        info.icon = cell.vehicle;
    }
    if( !cell.writing.empty() ) {
        auto preview = utf8_truncate( cell.writing, 120 );
        if( preview.size() < cell.writing.size() ) {
            preview += "...";
        }
        info.lines.push_back( { preview, c_yellow } );
    }
    if( !part_hit && !cell.inspection_text.empty() ) {
        info.lines.push_back( { cell.inspection_text, c_white } );
        if( !cell.item.empty() ) {
            info.icon = cell.item.rfind( "corpse_", 0 ) == 0 ? "corpse" : cell.item;
        }
    } else if( !part_hit && !cell.item.empty() ) {
        const itype_id type( cell.item );
        if( type.is_valid() ) {
            info.lines.push_back( { type.obj().nname( 1 ), c_white } );
            info.icon = cell.item;
        } else if( cell.item.rfind( "corpse_", 0 ) == 0 ) {
            const mtype_id species( cell.item.substr( 7 ) );
            if( species.is_valid() ) {
                info.lines.push_back( { string_format( fp3d_ui::text( "%s corpse", "%s的尸体" ),
                                                       species->nname() ), c_white } );
                info.icon = "corpse";
            }
        }
    }
    info.lines.push_back( { string_format( _( fp3d_ui::text( "Distance: %d tiles", "距离 %d 格" ) ),
                                          distance ), c_light_gray } );
    environment( info, cell );
    if( !perspective ) {
        return;
    }
    if( !cell.writing.empty() && !cell.door && !cell.offers_stairs( 1 ) &&
        !cell.offers_stairs( -1 ) && !realtime::pipe_direction( cell.first ) ) {
        info.prompt = fp3d_ui::text( "Press [E] to read", "按[E]阅读" );
    } else if( cell.door || ( distance == 1 && cell.offers_vault() ) ||
               cell.offers_stairs( 1 ) || cell.offers_stairs( -1 ) ||
        realtime::pipe_direction( cell.first ) ) {
        info.prompt = fp3d_ui::text( "Press [E] to interact", "按[E]互动" );
    } else if( distance <= 1 && ( offers_terminal_or_water( cell ) || offers_site_menu( cell ) ||
                                   offers_empty_storage( cell ) ) ) {
        info.prompt = fp3d_ui::text( "Press [E] to interact", "按[E]互动" );
    } else if( distance <= 1 && ( cell.token || cell.cargo ) ) {
        info.prompt = fp3d_ui::text( "Tap [E] for quick pickup", "短按[E]简易拾取" );
    }
    const bool object_action = distance > 0 && !work && ( cell.cart || ( !cell.chassis && cell.vehicle.empty() ) ) &&
                               !( self.flags & ( peer_pose::hauling | peer_pose::driving | peer_pose::passenger ) ) &&
                               ( offers_smash( cell ) || offers_grab( cell ) );
    if( !info.prompt.empty() || object_action || cell.is_atm() || cell.seat || cell.cargo ||
        cell.shows_corpse() || ( distance <= 1 && !cell.trap_id.empty() ) ||
        ( distance > 1 && !cell.item.empty() ) ) {
        info.prompt += info.prompt.empty() ? fp3d_ui::text( "Hold [E] for context menu", "长按[E]打开智能菜单" ) :
                       fp3d_ui::text( " · Hold for context menu", " · 长按打开智能菜单" );
    }
}

peer_view::tile_gesture peer_view::poll_tile_press( const tripoint_abs_ms &position,
        bool pressed, bool released, std::chrono::steady_clock::time_point now, std::uint64_t entity )
{
    if( pressed ) {
        held_tile = tile_press{ position, terrain.version, now, entity };
    }
    if( !held_tile || entity != held_tile->entity || position.z() != terrain.z ||
        position != held_tile->position ||
        !terrain.current_target( { position.x(), position.y() }, held_tile->revision ) ) {
        held_tile.reset();
        return tile_gesture::none;
    }
    // Match world_gestures: a slow frame can delay the release event.
    // Only a key still held at poll time may open a wheel.
    if( released ) {
        held_tile.reset();
        // A creature under the reticle must not activate the tile behind it.
        const auto speaker = creatures.find( entity );
        return !entity || ( speaker != creatures.end() && speaker->second.can_talk &&
                            speaker->second.outfit ) ? tile_gesture::tap : tile_gesture::none;
    }
    const auto delay = std::chrono::milliseconds( fp3d_input::world_gestures().hold_delay() );
    if( now - held_tile->started >= delay ) {
        held_tile.reset();
        return tile_gesture::wheel;
    }
    return tile_gesture::none;
}

static std::string peer_spell_label( const spell_id &id )
{
    // The dropdown clips the end of long names. Keep both warnings visible.
    const bool target = id->spell_tags[spell_flag::RANDOM_TARGET];
    const bool area = id->spell_tags[spell_flag::RANDOM_AOE];
    std::string label;
    if( target && area ) {
        label = fp3d_ui::text( "(Random target & area) ", "（随机目标和范围）" );
    } else if( target ) {
        label = fp3d_ui::text( "(Random target) ", "（随机目标）" );
    } else if( area ) {
        label = fp3d_ui::text( "(Random area) ", "（随机范围）" );
    }
    return label + id->name.translated();
}

struct peer_spell_target {
    int distance;
    std::uint64_t entity;
    bool ally;
    bool teammate;
    bool character;
    bool vehicle = false;

    bool accepts( const spell &sp ) const {
        if( !entity ) {
            return vehicle == ( sp.effect() == "recharge_vehicle" ) && realtime::peer_ground_spell( sp );
        }
        const auto &effect = sp.id()->effect_name;
        return sp.is_valid_target( ally ? spell_target::ally : spell_target::hostile ) &&
               ( !teammate || realtime::peer_support_spell( sp ) ) && effect != "summon" &&
               ( !character || ( !sp.has_flag( spell_flag::SWAP_POS ) && !realtime::peer_monster_spell( sp ) ) ) &&
               ( character || ( effect != "recover_energy" && effect != "morale" && effect != "vomit" ) );
    }
};

static std::optional<peer_spell_target> spell_target_at( const peer_view &view,
        const peer_view::action_target &at )
{
    const auto &terrain = view.terrain;
    if( view.players.empty() || view.work || view.death_tick ||
        !terrain.current_target( { at.x, at.y }, at.revision ) ) {
        return std::nullopt;
    }
    const auto &owner = view.players.front();
    const auto origin = spell_origin( owner );
    const tripoint_abs_ms destination( at.x, at.y, terrain.z );
    const int distance = terrain.circular_spell_range ?
                         static_cast<int>( trig_dist( origin.raw(), destination.raw() ) ) :
                         square_dist( origin, destination );
    if( !distance || owner.z != terrain.z ||
        ( owner.flags & ( peer_pose::hauling | peer_pose::driving | peer_pose::passenger | peer_pose::dead ) ) ) {
        return std::nullopt;
    }
    const auto matches = [&]( const peer_pose &p ) {
        return p.id && ( !at.entity || p.id == at.entity ) && p.z == terrain.z &&
               std::floor( p.x ) == at.x && std::floor( p.y ) == at.y;
    };
    const auto player = std::find_if( view.players.begin() + 1, view.players.end(), matches );
    if( player != view.players.end() ) {
        if( player->flags & peer_pose::dead ) {
            return std::nullopt;
        }
        return peer_spell_target{ distance, player->id, true, true, true };
    }
    for( const auto &[id, actor] : view.creatures ) {
        if( matches( actor ) ) {
            return peer_spell_target{ distance, id, actor.attitude == "friendly", false, actor.outfit.has_value() };
        }
    }
    const auto &cell = terrain.cells.at( { at.x, at.y } );
    if( at.entity || ( !cell.chassis && !cell.vehicle.empty() ) ) {
        return std::nullopt;
    }
    return peer_spell_target{ distance, 0, false, false, false, cell.chassis != 0 };
}

spell_aim_result resolve_spell_aim( const peer_view &view, const fp3d_spell_mode::entry &selected,
                                    const std::optional<tripoint_abs_ms> &pos, std::uint64_t entity )
{
    if( view.players.empty() ) {
        return {};
    }
    const auto &terrain = view.terrain;
    const auto origin = spell_origin( view.players.front() );
    const auto &id = selected.id;
    const bool wand = !selected.wand.empty();
    const auto offered = terrain.aimed_spells.find( id );
    // Resolve automatic casts from the live offer, even with no cursor hit or a stale book row.
    if( !wand && std::binary_search( terrain.self_spells.begin(), terrain.self_spells.end(), id ) &&
        ( offered == terrain.aimed_spells.end() || pos == origin ||
          spell_id( id )->valid_targets.test( spell_target::none ) ) ) {
        return { true, !realtime::script_aim( id ) ||
                 ( pos && *pos != origin && pos->z() == origin.z() ), 0 };
    }
    if( pos && !entity && !wand && offered != terrain.aimed_spells.end() &&
        realtime::free_ground_target( spell( spell_id( id ) ) ) && *pos != origin ) {
        return { false, rl_dist( *pos, origin ) <= offered->second, 0 };
    }
    if( !pos || pos->z() != terrain.z || ( !wand && offered == terrain.aimed_spells.end() ) ) {
        return {};
    }
    if( wand && pos == origin && realtime::aimed_consumable( selected.wand ) &&
        spell_id( id )->valid_targets.test( spell_target::self ) ) {
        return { false, true, 0 };
    }
    const auto focus = spell_target_at( view, peer_view::action_target{ pos->x(), pos->y(), 0, 0, 0, 0,
                                        terrain.version, false, 0, false, false, entity } );
    if( !focus || focus->distance > ( wand ? selected.range : offered->second ) ||
        !focus->accepts( spell( spell_id( id ) ) ) ) {
        return {};
    }
    return { false, true, focus->entity };
}

std::uint64_t peer_view::collect_aimed_spells( const action_target &at )
{
    spell_rows.clear();
    spell_ground = false;
    spell_entity = 0;
    aimed_menu = spell_menu_state::none;
    const auto focus = spell_target_at( *this, at );
    if( !focus ) {
        return 0;
    }
    for( const auto &[name, range] : terrain.aimed_spells ) {
        if( focus->distance > range ) {
            continue;
        }
        const spell sp{ spell_id( name ) };
        if( focus->accepts( sp ) ) {
            spell_rows.emplace_back( name, peer_spell_label( sp.id() ) );
        } else if( focus->entity && realtime::peer_ground_spell( sp ) ) {
            aimed_menu = spell_menu_state::occupied;
        }
    }
    if( !spell_rows.empty() ) {
        aimed_menu = spell_menu_state::ready;
        spell_entity = focus->entity;
        spell_ground = !spell_entity;
    }
    return spell_entity;
}

std::optional<size_t> peer_view::recast_row() const
{
    if( terrain.last_spell.empty() || aimed_menu == spell_menu_state::expired ) {
        return std::nullopt;
    }
    for( size_t i = 0; i < spell_rows.size(); ++i ) {
        if( spell_rows[i].first == terrain.last_spell ) {
            return i;
        }
    }
    return std::nullopt;
}

void peer_view::refresh_aimed_spells( const action_target &at )
{
    // The dropdown owns pointers into spell_rows. Never reorder it, refresh its
    // labels or bind the old click to another occupant while it is open.
    if( aimed_menu != spell_menu_state::ready ) {
        return;
    }
    const auto focus = spell_target_at( *this, at );
    if( !focus || focus->entity != spell_entity ||
        std::any_of( spell_rows.begin(), spell_rows.end(), [&]( const auto &row ) {
            const auto offered = terrain.aimed_spells.find( row.first );
            return offered == terrain.aimed_spells.end() || focus->distance > offered->second ||
                   !focus->accepts( spell( spell_id( row.first ) ) );
        } ) ) {
        aimed_menu = spell_menu_state::expired;
    }
}

std::string peer_view::selection_list::reply( std::uint64_t sequence, std::uint64_t selected ) const
{
    std::ostringstream request;
    JsonOut out( request );
    out.start_object();
    out.member( "sequence", sequence );
    if( !steps.empty() ) {
        // Esc in the lobby can destroy the dropdown before service_menu sees it.
        // Closing at any intermediate step must send an explicit cancellation.
        if( answers.size() == steps.size() ) {
            if( !steps.back().checked.empty() ) {
                out.member( "spell_food", steps.back().checked );
                out.member( "spell_payment", std::vector<int>( answers.begin(), answers.end() - 1 ) );
            } else {
                out.member( "spell_payment", answers );
            }
        } else {
            out.member( "spell_payment", std::vector<int>() );
        }
    } else {
        out.member( cable ? "link" : "pull", selected );
    }
    out.member( "assignment", assignment );
    out.end_object();
    return request.str();
}

static std::string bank_summary( const realtime::atm_funds &funds )
{
    return fp3d_ui::text( "Account ", "账户 " ) + format_money( funds.balance ) +
           fp3d_ui::text( " · Cards ", " · 现金卡 " ) + format_money( funds.available );
}

std::optional<peer_view::action_target> peer_view::take_atm_arrival()
{
    const auto ready = std::exchange( terrain.atm_ready, 0 );
    if( !pending_atm ) {
        return std::nullopt;
    }
    if( action_sequence != pending_atm->first || target || menu || inventory || talking || work ||
        death_tick || chat::typing() || std::chrono::steady_clock::now() < inventory_deadline ) {
        pending_atm.reset();
        return std::nullopt;
    }
    if( ready != pending_atm->first ) {
        return std::nullopt;
    }
    auto at = pending_atm->second;
    pending_atm.reset();
    const auto key = std::make_pair( at.x, at.y );
    if( !terrain.atm || !terrain.current_target( key, terrain.atm_revision ) ||
        !terrain.cells.at( key ).is_atm() ) {
        return std::nullopt;
    }
    at.revision = terrain.atm_revision;
    at.distant = false;
    at.wheel = false;
    return at;
}

void peer_view::open_atm()
{
    using op = realtime::atm_action;
    target->banking = true;
    const auto &funds = *terrain.atm;
    atm_caption = bank_summary( funds );
    const point anchor( target->mouse_x, target->mouse_y );
    const int scale = fp3d_modern_ui::scale_percent();
    const auto row = [&]( const char *name, op action, bool enabled ) {
        const bool amount = action == op::deposit || action == op::withdraw;
        return fp3d_quick_menu::entry{ name, atm_caption.c_str(), ACTION_NULL,
                                      amount ? "FP3D_AMOUNT" : "FP3D_BANK", enabled, true,
                                      static_cast<unsigned>( action ) };
    };
    menu = fp3d_quick_menu::create_dropdown( {
        row( fp3d_ui::text( "Buy cash card ($10)", "购买现金卡（$10）" ), op::purchase, funds.balance >= 1000 ),
        row( fp3d_ui::text( "Deposit", "存款" ), op::deposit, funds.available > 0 ),
        row( fp3d_ui::text( "Withdraw", "取款" ), op::withdraw, funds.cards && funds.balance > 0 ),
        row( fp3d_ui::text( "Exchange cash (1% fee)", "兑换现金（手续费 1%）" ), op::exchange,
             funds.cards && funds.currency ),
        row( fp3d_ui::text( "Consolidate cards", "合并卡内余额" ), op::consolidate,
             funds.cards > 1 && funds.available > 0 )
    }, anchor, scale );
}

bool peer_view::open_writing( const action_target &at )
{
    if( !terrain.current_target( { at.x, at.y }, at.revision ) ) {
        return false;
    }
    const auto &message = terrain.cells.at( { at.x, at.y } ).writing;
    if( message.empty() ) {
        return false;
    }
    target = at;
    target->wheel = false;
    menu = fp3d_quick_menu::create_dropdown( {
        { fp3d_ui::text( "Close", "关闭" ), "", ACTION_NULL, "FP3D_CLOSE_WRITING" }
    }, point( at.mouse_x, at.mouse_y ), fp3d_modern_ui::scale_percent(), message );
    return true;
}

void peer_view::open_quick_actions()
{
    quick_spell.reset();
    const bool magiclysm = std::any_of( room_mods.begin(), room_mods.end(), []( const mod_id &id ) {
        return id.str() == "magiclysm";
    } );
    auto choices = fp3d_quick_menu::realtime_entries( magiclysm );
    for( auto &choice : choices ) {
        if( choice.action == ACTION_GRAB ) {
            choice.enabled = !work.has_value();
            choice.description = fp3d_ui::text( "Point at nearby furniture or a cart and use Interact.",
                                 "对准相邻家具或手推车，按交互键抓取或松开。" );
        } else if( choice.action == ACTION_RELOAD_WIELDED ) {
            choice.enabled = !work.has_value();
        }
    }
    menu = fp3d_quick_menu::create_context( choices,
            fp3d_ui::text( "Quick Actions", "快捷行动" ), fp3d_modern_ui::scale_percent(),
            fp3d_quick_menu::realtime_slots );
    quick_actions_menu = menu;
    chat::block_input_while_open( menu );
}

void peer_view::open_wait_menu()
{
    const std::vector<fp3d_quick_menu::entry> options{
        { fp3d_ui::text( "5 min", "5 分钟" ), "", ACTION_NULL, "FP3D_WAIT_FOR", true, true, 1 },
        { fp3d_ui::text( "Catch your breath", "恢复体力" ), "", ACTION_NULL, "FP3D_WAIT_FOR", true, true, 2 },
        { fp3d_ui::text( "Wait till weather changes", "等待天气变化" ),
          fp3d_ui::text( "Requires a watch underground.", "地下需要手表。" ), ACTION_NULL, "FP3D_WAIT_FOR", true, true, 3 }
    };
    menu = fp3d_quick_menu::create_dropdown( options, point( target->mouse_x, target->mouse_y ),
            fp3d_modern_ui::scale_percent() );
}

std::optional<peer_view::action_target> peer_view::activity_target( panel_action action,
        point anchor ) const
{
    if( players.empty() || work || death_tick || players.front().z != terrain.z ||
        ( players.front().flags & peer_pose::dead ) ) {
        return std::nullopt;
    }
    const auto &owner = players.front();
    const bool controls = action == panel_action::controls;
    if( ( !controls && ( owner.flags & ( peer_pose::driving | peer_pose::passenger ) ) ) ||
        ( ( owner.flags & peer_pose::hauling ) && action != panel_action::sleep &&
          action != panel_action::wait && action != panel_action::feet ) ) {
        return std::nullopt;
    }
    const int x = static_cast<int>( std::floor( owner.x ) );
    const int y = static_cast<int>( std::floor( owner.y ) );
    const auto candidate = [&]( int tx, int ty ) -> std::optional<action_target> {
        if( !terrain.current_target( { tx, ty }, terrain.version ) ) {
            return std::nullopt;
        }
        const auto &cell = terrain.cells.at( { tx, ty } );
        if( controls && !cell.controls ) {
            return std::nullopt;
        }
        return action_target{ tx, ty, anchor.x, anchor.y, 0, 0, terrain.version, false,
                              controls ? cell.controls : 0, false };
    };
    auto result = candidate( x, y );
    if( controls && !result ) {
        for( int dy = -1; dy <= 1; ++dy ) {
            for( int dx = -1; dx <= 1; ++dx ) {
                if( const auto next = candidate( x + dx, y + dy ) ) {
                    if( result ) {
                        // A context click can disambiguate two adjacent driving seats.
                        return std::nullopt;
                    }
                    result = next;
                }
            }
        }
    }
    return result;
}

bool peer_view::open_spell_list( bool recast )
{
    std::vector<fp3d_quick_menu::entry> options;
    const auto last = recast_row();
    for( size_t i = 0; i < spell_rows.size(); ++i ) {
        if( recast && last != i ) {
            continue;
        }
        const auto &label = spell_rows[i].second;
        options.push_back( { label.c_str(), label.c_str(), recast ? ACTION_RECAST_SPELL : ACTION_NULL,
                             "FP3D_CAST_SPELL", true, true, i } );
    }
    if( options.empty() || !target ) {
        return false;
    }
    menu = fp3d_quick_menu::create_dropdown( options, point( target->mouse_x, target->mouse_y ),
            fp3d_modern_ui::scale_percent() );
    return true;
}

static bool npc_enemy( const creature_pose &person )
{
    return person.behavior == NPCATT_KILL || person.behavior == NPCATT_FLEE ||
           person.behavior == NPCATT_FLEE_TEMP;
}

static std::unique_ptr<cataimgui::window> confirm_npc_attack( const creature_pose &person,
        const point &anchor )
{
    return fp3d_quick_menu::create_dropdown( {
        { fp3d_ui::text( "Cancel", "取消" ), "", ACTION_NULL, "FP3D_CANCEL_CONFIRM" },
        { fp3d_ui::text( "Confirm attack", "确认攻击" ), "", ACTION_NULL, "FP3D_STRIKE_NPC",
          true, true, person.id }
    }, anchor, fp3d_modern_ui::scale_percent(),
    person.nickname + fp3d_ui::text( " may turn hostile. Attack?", "可能会与你敌对，确定攻击？" ) );
}

void peer_view::service_menu( const std::string &connection )
{
    const auto send_speed = [&]( std::uint64_t chassis, int kmh ) {
        std::ostringstream request;
        JsonOut out( request );
        out.start_object();
        out.member( "sequence", ++action_sequence );
        out.member( "drive", chassis );
        out.member( "autodrive_kmh", kmh );
        out.end_object();
        send_message( connection, fp3d_net::kind::interact, request.str() );
    };
    if( pending_peek ) {
        const auto *peek = dynamic_cast<fp3d_curtain::panel *>( menu.get() );
        const bool acknowledged = terrain.published_peek == pending_peek;
        if( acknowledged ) {
            peek_deadline = {};
        }
        if( peek && peek->get_is_open() && !death_tick && !players.empty() &&
            ( acknowledged || std::chrono::steady_clock::now() < peek_deadline ) &&
            !ImGui::IsKeyPressed( ImGuiKey_Escape, false ) ) {
            return;
        }
        std::ostringstream request;
        JsonOut out( request );
        out.start_object();
        out.member( "sequence", ++action_sequence );
        out.member( "stop_peek", pending_peek );
        out.end_object();
        send_message( connection, fp3d_net::kind::interact, request.str() );
        pending_peek = 0;
        if( peek ) {
            menu.reset();
        }
        return;
    }
    if( water_menu && ( water_menu != water_prompt || !menu ) ) {
        menu.reset();
        water_menu = 0;
    }
    if( water_menu ) {
        const auto choice = fp3d_quick_menu::take_dropdown_choice( *menu );
        if( !choice && menu->get_is_open() ) {
            return;
        }
        const bool accept = choice && choice->switch_target == 1;
        if( send_message( connection, fp3d_net::kind::interact,
                          "water:" + std::to_string( water_menu ) + ( accept ? ":yes" : ":no" ) ) ) {
            water_answered = water_menu;
        }
        water_menu = 0;
        menu.reset();
        return;
    }
    if( water_prompt && water_answered != water_prompt && !menu && !inventory && !target &&
        !talking && !chat::typing() && !death_tick && !weapon_mode::wheel_open ) {
        const auto center = ImGui::GetMainViewport()->GetCenter();
        const auto hint = drop_prompt ?
                          fp3d_ui::text( "You may fall several floors and be severely injured or killed.",
                                         "下方可能有多层落差，坠落可能重伤或死亡。" ) :
                          fp3d_ui::text( "You may sink or damage your belongings.",
                                        "你可能下沉，随身物品也可能受损。" );
        menu = fp3d_quick_menu::create_dropdown( {
            { drop_prompt ? fp3d_ui::text( "Stay here", "留在原地" ) :
              fp3d_ui::text( "Stay on land", "留在岸上" ), hint, ACTION_NULL, "WATER_NO" },
            { drop_prompt ? fp3d_ui::text( "Step off the ledge", "确认跳下" ) :
              fp3d_ui::text( "Enter deep water", "进入深水" ), hint, ACTION_NULL, "WATER_YES", true, true, 1 }
        }, point( center.x - 120, center.y - 50 ), fp3d_modern_ui::scale_percent() );
        water_menu = water_prompt;
        return;
    }
    if( dynamic_cast<fp3d_nearby::live_list *>( menu.get() ) ) {
        if( !menu->get_is_open() || death_tick ) {
            menu.reset();
        }
        return;
    }
    if( const auto arrived = take_atm_arrival() ) {
        target = *arrived;
        open_atm();
        return;
    }
    constexpr size_t payment_page_size = 12;
    const auto open_payment_step = [&] {
        const auto &step = selection_menu->steps[selection_menu->answers.size()];
        std::vector<fp3d_quick_menu::entry> choices;
        choices.push_back( { step.title.c_str(), "", ACTION_NULL, nullptr, false } );
        if( !step.checked.empty() ) {
            const bool all = step.checked.find( '0' ) == std::string::npos;
            choices.push_back( { all ? fp3d_ui::text( "Clear all", "清空选择" ) :
                                 fp3d_ui::text( "Select all", "全选" ), "", ACTION_NULL, "SPELL_ALL" } );
            choices.push_back( { fp3d_ui::text( "Confirm selection", "确认选择" ), "", ACTION_NULL,
                                 "SPELL_DONE", step.checked.find( '1' ) != std::string::npos } );
        }
        if( step.first > 0 ) {
            choices.push_back( { fp3d_ui::text( "Previous page", "上一页" ), "", ACTION_NULL, "SPELL_PREV" } );
        }
        if( step.first + payment_page_size < step.labels.size() ) {
            choices.push_back( { fp3d_ui::text( "Next page", "下一页" ), "", ACTION_NULL, "SPELL_NEXT" } );
        }
        for( size_t i = step.first; i < std::min( step.labels.size(), step.first + payment_page_size ); ++i ) {
            const auto &label = step.labels[i];
            choices.push_back( { label.c_str(), label.c_str(), ACTION_NULL, nullptr, true, true, i } );
        }
        const auto at = ImGui::GetMainViewport()->GetCenter();
        menu = fp3d_quick_menu::create_dropdown( choices, point( at.x, at.y ),
                fp3d_modern_ui::scale_percent() );
    };
    if( selection_menu && selection_menu->cable && selection_offer.assignment == selection_menu->assignment &&
        !death_tick ) {
        const bool pending = selection_menu->link_wait_until != std::chrono::steady_clock::time_point{};
        if( selection_menu->link_first != selection_offer.link_first ||
            ( pending && std::chrono::steady_clock::now() >= selection_menu->link_wait_until ) ) {
            menu.reset();
            selection_menu.reset();
        } else if( pending ) {
            return;
        }
    }
    // Keep the labels and IDs stable while a dropdown is open, even if a
    // fresh HUD packet reorders the visible creatures under the pointer.
    if( !selection_menu && selection_offer.assignment && selection_offer.assignment != selection_answered &&
        !menu && !target && !inventory && !talking && !death_tick && !chat::typing() ) {
        selection_menu = selection_offer;
        if( !selection_menu->steps.empty() && !selection_menu->steps.front().labels.empty() ) {
            open_payment_step();
            return;
        }
        if( !selection_menu->options.empty() ) {
            std::vector<fp3d_quick_menu::entry> choices;
            choices.push_back( { selection_menu->cable ?
                                 fp3d_ui::text( "Connect cable to", "选择线缆接口" ) :
                                 fp3d_ui::text( "Choose a creature to pull", "选择要拉拽的生物" ),
                                 "", ACTION_NULL, nullptr, false } );
            if( selection_menu->link_first ) {
                choices.push_back( { fp3d_ui::text( "Previous page", "上一页" ), "",
                                     ACTION_NULL, "FP3D_LINK_PREV" } );
            }
            if( selection_menu->link_more ) {
                choices.push_back( { fp3d_ui::text( "Next page", "下一页" ), "",
                                     ACTION_NULL, "FP3D_LINK_NEXT" } );
            }
            for( size_t i = 0; i < selection_menu->options.size(); ++i ) {
                const auto &label = selection_menu->options[i].second;
                choices.push_back( { label.c_str(), label.c_str(), ACTION_NULL, nullptr, true, true, i } );
            }
            const auto at = ImGui::GetMainViewport()->GetCenter();
            menu = fp3d_quick_menu::create_dropdown( choices, point( at.x, at.y ),
                    fp3d_modern_ui::scale_percent() );
            return;
        }
        log_event( hud, !selection_menu->steps.empty() ?
                   fp3d_ui::text( "No valid spell payment.", "当前无法支付施法消耗。" ) :
                   selection_menu->cable ?
                   fp3d_ui::text( "No compatible sockets nearby.", "附近没有可用的线缆接口。" ) :
                   fp3d_ui::text( "No visible creatures in reach.", "范围内没有可见的生物。" ), c_yellow );
    }
    if( selection_menu ) {
        if( !death_tick && selection_offer.assignment == selection_menu->assignment ) {
            std::uint64_t selected = 0;
            if( menu ) {
                const auto choice = fp3d_quick_menu::take_dropdown_choice( *menu );
                if( choice && choice->enabled && choice->command && selection_menu->cable ) {
                    const bool forward = std::string_view( choice->command ) == "FP3D_LINK_NEXT";
                    std::ostringstream request;
                    JsonOut out( request );
                    out.start_object();
                    out.member( "sequence", ++action_sequence );
                    out.member( "assignment", selection_menu->assignment );
                    out.member( "link_from", selection_menu->link_first );
                    out.member( "link_next", forward );
                    out.end_object();
                    send_message( connection, fp3d_net::kind::interact, request.str() );
                    selection_menu->link_wait_until = std::chrono::steady_clock::now() + std::chrono::seconds( 2 );
                    menu.reset();
                    return;
                }
                if( choice && choice->enabled && !selection_menu->steps.empty() ) {
                    auto &step = selection_menu->steps[selection_menu->answers.size()];
                    const std::string_view action = choice->command ? choice->command : "";
                    if( action == "SPELL_PREV" || action == "SPELL_NEXT" ) {
                        step.first = action == "SPELL_PREV" ? step.first - payment_page_size :
                                     step.first + payment_page_size;
                        open_payment_step();
                        return;
                    }
                    if( !step.checked.empty() && action != "SPELL_DONE" ) {
                        const bool all = step.checked.find( '0' ) == std::string::npos;
                        for( size_t i = 0; i < step.checked.size(); ++i ) {
                            if( action == "SPELL_ALL" || choice->switch_target == i ) {
                                const bool mark = action == "SPELL_ALL" ? !all : step.checked[i] == '0';
                                step.checked[i] = mark ? '1' : '0';
                                step.labels[i][1] = mark ? 'x' : ' ';
                            }
                        }
                        open_payment_step();
                        return;
                    }
                    selection_menu->answers.push_back( static_cast<int>( choice->switch_target ) + 1 );
                    if( selection_menu->answers.size() < selection_menu->steps.size() ) {
                        open_payment_step();
                        return;
                    }
                } else if( choice && choice->enabled && choice->switch_target < selection_menu->options.size() ) {
                    selected = selection_menu->options[choice->switch_target].first;
                } else if( menu->get_is_open() ) {
                    return;
                }
            }
            const std::string request = selection_menu->reply( ++action_sequence, selected );
            if( send_message( connection, fp3d_net::kind::interact, request ) ) {
                selection_answered = selection_menu->assignment;
            }
        }
        menu.reset();
        selection_menu.reset();
        return;
    }
    if( !reload_labels.empty() ) {
        if( menu ) {
            if( const auto selected = fp3d_quick_menu::context_choice( *menu ) ) {
                send_message( connection, fp3d_net::kind::inventory,
                              reload_request + ":" + std::to_string( selected->switch_target ) );
            } else if( menu->get_is_open() ) {
                return;
            }
        }
        menu.reset();
        reload_labels.clear();
        reload_request.clear();
        return;
    }
    if( assist_wheel ) {
        const auto current = assist_menu ? assist_for( assist_menu->job.entity ) : std::nullopt;
        if( menu && current && current->job.work == assist_menu->job.work &&
            current->stop == assist_menu->stop ) {
            if( fp3d_quick_menu::context_choice( *menu ) ) {
                send_assist( connection );
            } else if( menu->get_is_open() ) {
                return;
            }
        }
        menu.reset();
        assist_menu.reset();
        assist_wheel = false;
        return;
    }
    if( death_tick ) {
        if( !fp3d_compositor::advance_room_death() ) {
            return;
        }
        if( !respawning ) {
            respawning = std::make_shared<respawn_picker>();
        }
        if( std::chrono::steady_clock::now() < respawning->waiting_until ) {
            return;
        }
        const auto choice = respawning->poll( living, respawn_failed, respawn_role::guest, room_start );
        menu = respawning->panel;
        if( choice ) {
            if( choice->leave ) {
                return_to_lobby = true;
            } else {
                std::ostringstream request;
                request << "respawn:";
                JsonOut out( request );
                out.start_object();
                out.member( "death", death_tick );
                out.member( "near", choice->endpoint );
                out.end_object();
                if( send_message( connection, fp3d_net::kind::interact, request.str() ) ) {
                    respawning->waiting_until = std::chrono::steady_clock::now() + std::chrono::seconds( 3 );
                }
            }
        }
        return;
    }
    if( menu && quick_actions_menu.lock() == menu ) {
        const auto choice = fp3d_quick_menu::context_choice( *menu );
        if( !choice && menu->get_is_open() ) {
            return;
        }
        menu.reset();
        quick_actions_menu.reset();
        if( choice && choice->enabled ) {
            const std::string_view command = choice->command ? choice->command : "";
            if( command == "FP3D_PICKUP_LONG" ) {
                request_pickup( connection, true );
            } else if( command == fp3d_quick_menu::auto_attack_command ) {
                log_event( hud, fp3d_quick_menu::toggle_auto_attack(), c_white );
            } else if( command == "FP3D_HELD_ITEM" ) {
                request_inventory( connection, fp3d_modern_ui::held_item_page );
            } else if( command == "FP3D_PANEL" ) {
                request_inventory( connection );
            } else if( command == "FP3D_MAGIC_MENU" ) {
                request_inventory( connection, 13 );
            } else if( command == "FP3D_QUICK_PAGE" ) {
                request_inventory( connection, static_cast<int>( choice->switch_target ) );
            } else if( choice->action == ACTION_MUTATIONS ) {
                request_inventory( connection, 9 );
            } else if( choice->action == ACTION_BIONICS ) {
                request_inventory( connection, 10 );
            } else if( choice->action == ACTION_RELOAD_WIELDED ) {
                send_message( connection, fp3d_net::kind::inventory, "reload" );
            } else if( choice->action == ACTION_GRAB ) {
                quick_grab = true;
                log_event( hud, fp3d_ui::text( "Point at nearby furniture or a cart and use Interact.",
                           "对准相邻家具或手推车，按交互键抓取或松开。" ), c_white );
            } else if( choice->action == ACTION_ACTIONMENU ) {
                menu = fp3d_quick_menu::create_context( {
                    { fp3d_ui::text( "Character", "\u4eba\u7269" ), "", ACTION_NULL, "FP3D_QUICK_PAGE", true, true, 1 },
                    { fp3d_ui::text( "Crafting", "\u5236\u4f5c" ), "", ACTION_NULL, "FP3D_QUICK_PAGE", true, true, 2 },
                    { fp3d_ui::text( "Map", "\u5730\u56fe" ), "", ACTION_NULL, "FP3D_QUICK_PAGE", true, true, 4 },
                    { fp3d_ui::text( "Missions", "\u4efb\u52a1" ), "", ACTION_NULL, "FP3D_QUICK_PAGE", true, true, 5 },
                    { fp3d_ui::text( "Companions", "\u961f\u53cb" ), "", ACTION_NULL, "FP3D_QUICK_PAGE", true, true, 6 },
                    { fp3d_ui::text( "Martial Arts", "\u6b66\u672f" ), "", ACTION_NULL, "FP3D_QUICK_PAGE", true, true, 11 },
                    { fp3d_ui::text( "Construction", "建造" ), "", ACTION_NULL, "FP3D_QUICK_PAGE", true, true, 3 },
                    { fp3d_ui::text( "Action List", "行动列表" ), "", ACTION_NULL, "FP3D_QUICK_PAGE", true, true, 7 }
                }, fp3d_ui::text( "More Actions", "\u66f4\u591a\u884c\u52a8" ), fp3d_modern_ui::scale_percent() );
                quick_actions_menu = menu;
            }
        }
        return;
    }
    if( device_menu ) {
        if( auto *status = dynamic_cast<fp3d_vehicle_status_window *>( menu.get() ) ) {
            // Read live speed and fuel, but never apply a click to a replacement station.
            if( hud.driving && !death_tick && device_menu->vehicle_id == dashboard.vehicle_id &&
                device_menu->revision == dashboard.revision ) {
                if( status->get_is_open() ) {
                    status->info = *hud.driving;
                    status->can_control = !work;
                    return;
                }
                if( status->result == fp3d_vehicle_popup_choice::devices ) {
                    const auto center = ImGui::GetMainViewport()->GetCenter();
                    open_dashboard_menu( *this, point( center.x, center.y ), false );
                    return;
                }
                if( !work && ( status->result == fp3d_vehicle_popup_choice::ascend ||
                               status->result == fp3d_vehicle_popup_choice::descend ) ) {
                    if( const auto row = dashboard.flight_row( status->result == fp3d_vehicle_popup_choice::ascend ) ) {
                        send_dashboard( connection, *row );
                    }
                } else if( !work && ( status->result == fp3d_vehicle_popup_choice::control ||
                               status->result == fp3d_vehicle_popup_choice::stop_driving ) ) {
                    send_dashboard( connection, -1 );
                }
            }
            menu.reset();
            device_menu.reset();
            return;
        }
        // Keep the labels alive until the dropdown is gone. A new HUD
        // snapshot can arrive between the press and the release.
        if( !menu || device_menu->vehicle_id != dashboard.vehicle_id ||
            device_menu->revision != dashboard.revision ) {
            menu.reset();
            device_menu.reset();
            return;
        }
        if( auto *speed = dynamic_cast<fp3d_autodrive_speed_window *>( menu.get() ) ) {
            if( speed->get_is_open() ) {
                return;
            }
            if( speed->confirmed && dashboard.autodrive_kmh && !death_tick ) {
                send_speed( dashboard.vehicle_id, speed->kmh );
            }
            menu.reset();
            device_menu.reset();
            return;
        }
        auto choice = fp3d_quick_menu::context_choice( *menu );
        if( !choice ) {
            choice = fp3d_quick_menu::take_dropdown_choice( *menu );
        }
        const std::string_view command = choice && choice->enabled && choice->command ? choice->command : "";
        if( command == "FP3D_AUTODRIVE_SPEED" ) {
            menu = std::make_shared<fp3d_autodrive_speed_window>( dashboard.autodrive_kmh );
            chat::block_input_while_open( menu );
            return;
        } else if( command == fp3d_quick_menu::auto_attack_command ) {
            log_event( hud, fp3d_quick_menu::toggle_auto_attack(), c_white );
        } else if( command == "FP3D_AUTODRIVE" ) {
            request_inventory( connection, 4 );
        } else if( command == "FP3D_STOP_AUTODRIVE" ) {
            send_message( connection, fp3d_net::kind::interact,
                          R"({"stop_travel":true,"sequence":)" + std::to_string( ++action_sequence ) + "}" );
        } else if( choice && choice->enabled && choice->action == ACTION_CONTROL_VEHICLE ) {
            if( choice->command && std::string_view( choice->command ) == "FP3D_STATUS" ) {
                open_dashboard_menu( *this, point::zero, true );
                return;
            }
            send_dashboard( connection, -1 );
        } else if( choice && choice->enabled && choice->switch_target < dashboard.devices.size() ) {
            send_dashboard( connection, static_cast<int>( choice->switch_target ) );
        }
        if( choice || !menu->get_is_open() ) {
            menu.reset();
            device_menu.reset();
        }
        return;
    }
    if( talking ) {
        service_talk( connection );
        return;
    }
    if( inventory && menu && menu->get_is_open() && inventory->activity_choice &&
        inventory->pending.empty() && std::chrono::steady_clock::now() >= inventory_deadline ) {
        const auto action = *std::exchange( inventory->activity_choice, std::nullopt );
        if( inventory->page != 7 || ( inventory->more_section != 2 && inventory->more_section != 6 ) ||
            inventory->craft_prompt_id ||
            inventory->target_implant ) {
            return;
        }
        const auto center = ImGui::GetMainViewport()->GetCenter();
        const point anchor( center.x, center.y );
        // A seated driver's map cell can change as the vehicle moves. Bind the menu
        // to the occupied station, just like the HUD. Releasing it must not disembark.
        if( action == panel_action::controls && !players.empty() && !work && !death_tick &&
            ( players.front().flags & ( peer_pose::driving | peer_pose::passenger ) ) ) {
            if( !dashboard.vehicle_id || dashboard.vehicle_id != players.front().chassis ||
                !dashboard.revision ) {
                inventory->activity_error = fp3d_ui::text( "No controls at this seat.", "当前座位没有可用的驾驶控制。" );
                return;
            }
            open_dashboard_menu( *this, anchor, true );
            inventory.reset();
            inventory_deadline = {};
            target.reset();
            return;
        }
        const auto selected = activity_target( action, anchor );
        const bool recast = action == panel_action::recast;
        const bool self_cast = action == panel_action::self_spell ||
                               ( recast && !terrain.aimed_spells.count( terrain.last_spell ) &&
                                 std::find( terrain.self_spells.begin(), terrain.self_spells.end(),
                                                      terrain.last_spell ) != terrain.self_spells.end() );
        const bool aim = action == panel_action::aim_spell || ( recast && !self_cast );
        const bool shortcut = action == panel_action::run || action == panel_action::grab ||
                              action == panel_action::reload || action == panel_action::pickup;
        const bool spell_missing = ( self_cast && terrain.self_spells.empty() ) ||
                                   ( aim && ( terrain.aimed_spells.empty() ||
                                     ( recast && !terrain.aimed_spells.count( terrain.last_spell ) ) ) );
        if( ( shortcut && ( work || players.empty() ||
                            ( dashboard.vehicle_id && action != panel_action::run &&
                              action != panel_action::reload ) ) ) ||
            ( !shortcut && action != panel_action::quick && ( !selected || spell_missing ) ) ) {
            inventory->activity_error = action == panel_action::controls ?
                fp3d_ui::text( "No unique controls in reach. Select a driving seat directly.",
                               "没有可直接操作的唯一驾驶位，请对准驾驶位互动。" ) :
                fp3d_ui::text( "This action is unavailable right now.", "当前无法进行此操作。" );
            return;
        }
        menu.reset();
        inventory.reset();
        inventory_deadline = {};
        target.reset();
        quick_grab = false;
        quick_spell.reset();
        held_tile.reset();
        if( shortcut ) {
            if( action == panel_action::pickup ) {
                request_pickup( connection, true );
            } else if( action == panel_action::grab ) {
                quick_grab = true;
                log_event( hud, fp3d_ui::text( "Point at adjacent furniture and press Interact. X cancels.",
                                             "对准相邻家具后按互动键，按 X 取消。" ), c_white );
            } else if( action == panel_action::reload ) {
                send_message( connection, fp3d_net::kind::inventory, "reload" );
            } else {
                const int run = static_cast<int>( realtime::movement_stance::run );
                preferred_stance = preferred_stance == run ? 0 : run;
            }
            return;
        }
        if( action == panel_action::quick ) {
            open_quick_actions();
            return;
        }
        if( aim ) {
            quick_spell = action;
            log_event( hud, fp3d_ui::text( "Point at the spell target and press Interact. X cancels.",
                                         "对准施法目标后按互动键，按 X 取消。" ), c_yellow );
            return;
        }
        target = selected;
        if( action == panel_action::feet ) {
            assist_menu.reset();
            return;
        }
        if( self_cast ) {
            collect_aimed_spells( *target );
            for( const auto &id : terrain.self_spells ) {
                if( realtime::script_aim( id ) ) {
                    continue; // These need an aimed tile from the spell reticle.
                }
                spell_rows.emplace_back( id, peer_spell_label( spell_id( id ) ) );
            }
            if( !open_spell_list( recast ) ) {
                target.reset();
            }
        } else if( action == panel_action::wait ) {
            open_wait_menu();
        } else {
            const bool controls = action == panel_action::controls;
            menu = fp3d_quick_menu::create_dropdown( {
                { controls ? fp3d_ui::text( "Take or release the controls", "接管或松开驾驶控制" ) :
                  fp3d_ui::text( "Try to sleep here", "在这里尝试入睡" ), "",
                  controls ? ACTION_CONTROL_VEHICLE : ACTION_SLEEP, nullptr }
            }, anchor, fp3d_modern_ui::scale_percent() );
        }
        return;
    }
    if( inventory ) {
        if( inventory->pending_speed_vehicle ) {
            send_speed( inventory->pending_speed_vehicle, inventory->autodrive_kmh );
            inventory->pending_speed_vehicle = 0;
        }
        if( !inventory->tree_pending.empty() ) {
            send_message( connection, fp3d_net::kind::inventory, inventory->tree_pending );
            inventory->tree_pending.clear();
        }
        if( menu && menu->get_is_open() && inventory->destination ) {
            std::ostringstream request;
            JsonOut out( request );
            out.start_object();
            out.member( "sequence", ++action_sequence );
            out.member( "from", inventory->player );
            out.member( "destination", *inventory->destination );
            if( inventory->driver_vehicle ) {
                out.member( "drive", inventory->driver_vehicle );
            }
            out.end_object();
            send_message( connection, fp3d_net::kind::interact, request.str() );
            menu.reset();
        }
        if( !menu || !menu->get_is_open() ) {
            if( inventory->craft_prompt_id || inventory->next_craft_request !=
                std::chrono::steady_clock::time_point{} ) {
                send_message( connection, fp3d_net::kind::inventory,
                              "craft-cancel:" + std::to_string( inventory->revision ) );
            }
            if( inventory->target_implant ) {
                send_message( connection, fp3d_net::kind::inventory,
                              "bionic-cancel:" + std::to_string( inventory->revision ) );
            }
            menu.reset();
            inventory.reset();
            inventory_deadline = {};
        } else if( !inventory->pending.empty() && std::chrono::steady_clock::now() >=
                   std::max( inventory_deadline, inventory->send_after ) ) {
            if( !send_message( connection, fp3d_net::kind::inventory, inventory->pending ) ) {
                // Backpressure is not an acknowledgement. Keep this exact
                // command until the reliable channel accepts it.
                inventory->send_after = std::chrono::steady_clock::now() + std::chrono::milliseconds( 100 );
                return;
            }
            inventory->refreshed.reset();
            inventory->pending.clear();
            inventory_deadline = std::chrono::steady_clock::now() + inventory_reply_timeout;
        } else if( inventory->shows_health() &&
                   inventory->pending.empty() &&
                   std::chrono::steady_clock::now() >= std::max( inventory_deadline, inventory->next_health ) ) {
            send_message( connection, fp3d_net::kind::inventory,
                          "health:" + std::to_string( inventory->health_revision ) );
            inventory->next_health = std::chrono::steady_clock::now() + std::chrono::milliseconds( 300 );
        } else if( !dynamic_cast<peer_butchery *>( menu.get() ) &&
                   inventory->shows_items() && inventory->pending.empty() &&
                   !inventory->refreshed && !ImGui::IsMouseDown( ImGuiMouseButton_Left ) &&
                   !ImGui::IsPopupOpen( nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel ) &&
                   std::chrono::steady_clock::now() >= std::max( inventory_deadline, inventory->next_items ) ) {
            send_message( connection, fp3d_net::kind::inventory,
                          "items:" + std::to_string( inventory->item_revision ) );
            inventory->next_items = std::chrono::steady_clock::now() + std::chrono::milliseconds( 225 );
        } else if( inventory->page == 4 && inventory->pending.empty() &&
                   std::chrono::steady_clock::now() >= std::max( inventory_deadline, inventory->next_atlas ) ) {
            const auto request = inventory->atlas_request();
            if( !request.empty() ) {
                send_message( connection, fp3d_net::kind::inventory, request );
                inventory->next_atlas = std::chrono::steady_clock::now() + std::chrono::milliseconds( 400 );
            }
        } else if( inventory->shows_zones() && inventory->pending.empty() &&
                   std::chrono::steady_clock::now() >= std::max( inventory_deadline, inventory->next_zones ) ) {
            send_message( connection, fp3d_net::kind::inventory,
                          "zones:" + std::to_string( inventory->revision ) + ":" +
                          std::to_string( inventory->zone_revision ) );
            inventory->next_zones = std::chrono::steady_clock::now() + std::chrono::milliseconds( 500 );
        } else if( ( inventory->shows_journal() || ( inventory->page == 7 && inventory->more_section == 7 ) ) &&
                   inventory->pending.empty() &&
                   std::chrono::steady_clock::now() >= std::max( inventory_deadline, inventory->next_journal ) ) {
            send_message( connection, fp3d_net::kind::inventory,
                          "journal:" + std::to_string( inventory->journal_revision ) );
            inventory->next_journal = std::chrono::steady_clock::now() + std::chrono::milliseconds( 500 );
        } else if( inventory->page == 6 && inventory->pending.empty() &&
                   std::chrono::steady_clock::now() >= std::max( inventory_deadline, inventory->next_people ) ) {
            send_message( connection, fp3d_net::kind::inventory, "people" );
            inventory->next_people = std::chrono::steady_clock::now() + std::chrono::milliseconds( 500 );
        }
        return;
    }
    if( !target ) {
        return;
    }
    const auto &at = *target;
    const auto expired_target = [&] {
        log_event( hud, fp3d_ui::text( "Target changed. Select it again.", "目标已变化，请重新选择。" ), c_yellow );
        menu.reset();
        target.reset();
    };
    const bool stale_tile = !terrain.current_target( { at.x, at.y }, at.revision );
    if( ( stale_tile && ( !menu || !terrain.same_vehicle( { at.x, at.y }, at.revision ) ) ) ||
        ( at.banking && ( !terrain.atm || terrain.atm_revision > at.revision ) ) ) {
        expired_target();
        return;
    }
    if( !menu ) {
        std::vector<fp3d_quick_menu::entry> choices;
        if( assist_menu ) {
            choices.push_back( fp3d_quick_menu::assist_entry( assist_menu->stop ) );
        }
        const bool self = !players.empty() && at.x == std::floor( players.front().x ) &&
                          at.y == std::floor( players.front().y );
        const auto &cell = terrain.cells.at( { at.x, at.y } );
        const bool aboard = !players.empty() &&
                            ( players.front().flags & ( peer_pose::driving | peer_pose::passenger ) );
        const bool near = !players.empty() && std::abs( at.x - std::floor( players.front().x ) ) <= 1 &&
                          std::abs( at.y - std::floor( players.front().y ) ) <= 1;
        if( near && !aboard && !work && !cell.remembered && !cell.trap_id.empty() ) {
            choices.push_back( { fp3d_ui::text( "Inspect / disarm trap", "检查 / 解除陷阱" ),
                                 "", ACTION_EXAMINE, "FP3D_TRAP" } );
        }
        if( near && !self && !aboard && !work && cell.offers_vault() ) {
            choices.push_back( { fp3d_ui::text( "Climb over obstacle", "翻越障碍物" ),
                                 fp3d_ui::text( "Free one hand first. You may slip.", "需空出一只手，可能滑落。" ),
                                 ACTION_EXAMINE, "FP3D_VAULT" } );
        }
        const ter_str_id curtain( cell.first );
        if( near && !self && !aboard && !work && terrain.peek_inside && !cell.remembered &&
            curtain.is_valid() && fp3d_window_actions::closed_curtains( curtain.obj() ) ) {
            choices.push_back( fp3d_window_actions::peek_entry() );
        }
        if( !cell.writing.empty() ) {
            choices.push_back( { fp3d_ui::text( "Read sign / inscription", "阅读告示牌或题字" ), "",
                                 ACTION_EXAMINE, "FP3D_READ_WRITING" } );
        }
        if( !near && !work && !aboard && !players.empty() && !cell.remembered &&
            !( players.front().flags & peer_pose::hauling ) ) {
            const auto car = terrain.vehicles.find( cell.sprite_vehicle );
            const bool parked = car != terrain.vehicles.end() && !car->second->velocity_vmi;
            const bool storage = cell.item.empty() && offers_empty_storage( cell );
            if( cell.cargo || storage || ( !cell.item.empty() &&
                                         ( parked || ( !cell.chassis && cell.vehicle.empty() ) ) ) ) {
                choices.push_back( { cell.cargo ? fp3d_ui::text( "Walk to cargo", "走近查看货舱" ) :
                                     storage ? fp3d_ui::text( "Approach and Browse", "走近并查看容器" ) :
                                     fp3d_ui::text( "Walk over and pick up", "走近拾取" ),
                                     fp3d_ui::text( "Walk over and choose items.", "走到附近后选择要拾取的物品。" ),
                                     ACTION_PICKUP, "FP3D_WALK_PICKUP" } );
            }
        }
        if( !work && !aboard && !players.empty() && !cell.chassis &&
            ( near || !( players.front().flags & peer_pose::hauling ) ) ) {
            if( cell.shows_corpse() && !( players.front().flags & peer_pose::hauling ) ) {
                choices.push_back( fp3d_interaction::pulp_nearby_entry() );
                choices.push_back( { near ? fp3d_ui::text( "Butcher / pulp corpse", "屠宰 / 砸碎尸体" ) :
                                     fp3d_ui::text( "Walk over and butcher", "走近屠宰 / 砸碎尸体" ),
                                     fp3d_ui::text( "Process one corpse, this tile or all in pickup range.",
                                                    "走近后处理单具、本格或拾取范围内的全部尸体。" ),
                                     ACTION_BUTCHER, nullptr } );
            }
            const int pipe = realtime::pipe_direction( cell.first );
            if( pipe && !cell.remembered && cell.vehicle.empty() ) {
                choices.push_back( { pipe > 0 ? fp3d_ui::text( "Climb Up", "爬上" ) :
                                    fp3d_ui::text( "Climb Down", "爬下" ),
                                    fp3d_ui::text( "Climb the pipe. You could slip and fall.",
                                                   "沿管道攀爬，可能失手跌落。" ),
                                    pipe > 0 ? ACTION_MOVE_UP : ACTION_MOVE_DOWN,
                                    pipe > 0 ? "FP3D_PIPE_UP" : "FP3D_PIPE_DOWN" } );
            }
            if( cell.offers_stairs( 1 ) ) {
                choices.push_back( { fp3d_ui::text( "Go Upstairs", "上楼" ),
                                    fp3d_ui::text( "Walk to the stairs and go up.", "走到楼梯并上楼。" ),
                                    ACTION_MOVE_UP, "FP3D_STAIRS_UP" } );
            }
            if( cell.offers_stairs( -1 ) ) {
                choices.push_back( { fp3d_ui::text( "Go Downstairs", "下楼" ),
                                    fp3d_ui::text( "Walk to the stairs and go down.", "走到楼梯并下楼。" ),
                                    ACTION_MOVE_DOWN, "FP3D_STAIRS_DOWN" } );
            }
        }
        if( !work && near && cell.vehicle_bench ) {
            choices.push_back( { fp3d_ui::text( "Craft at vehicle workbench", "在车载工作台制作" ),
                                 "", ACTION_PICKUP, "FP3D_WORKBENCH" } );
        }
        if( !work && !aboard && near && !cell.chassis ) {
            if( !self && !cell.remembered && cell.first == "t_open_air" && cell.vehicle.empty() &&
                ( players.front().flags & peer_pose::glider ) &&
                !( players.front().flags & peer_pose::hauling ) ) {
                choices.push_back( { fp3d_ui::text( "Glide away", "滑翔" ),
                                    fp3d_ui::text( "Glide from this ledge.", "向此处滑翔。" ),
                                    ACTION_NULL, "FP3D_GLIDE" } );
            }
            const ter_str_id terrain_type( cell.first );
            const furn_str_id fixture( cell.second );
            if( near && !work && !aboard && !cell.remembered && fixture.is_valid() &&
                fixture->has_flag( ter_furn_flag::TFLAG_AUTODOC ) ) {
                choices.push_back( { fp3d_ui::text( "Autodoc: install CBM", "自动医生：安装仿生插件" ),
                                     fp3d_ui::text( "Stand on the couch, then select a module.", "站在手术床上，选择待安装的插件。" ),
                                     ACTION_BIONICS, "FP3D_AUTODOC" } );
            }
            if( !cell.remembered && cell.washable && !offers_water( terrain_type, fixture ) ) {
                choices.push_back( { fp3d_ui::text( "Wash dirty items", "洗涤肮脏物品" ),
                                     fp3d_ui::text( "Right-click the dirty item to choose supplies.", "右键脏物品选择洗涤材料。" ),
                                     ACTION_PICKUP, nullptr } );
            }
            if( !cell.remembered && ( ( fixture.is_valid() && fixture->has_flag( ter_furn_flag::TFLAG_CONSOLE ) ) ||
                ( terrain_type.is_valid() && terrain_type->has_flag( ter_furn_flag::TFLAG_CONSOLE ) ) ) ) {
                choices.push_back( { fp3d_ui::text( "Use Terminal", "操作终端" ),
                                     fp3d_ui::text( "Choose a command in the nearby panel.", "在附近栏选择终端指令。" ),
                                     ACTION_PICKUP, nullptr } );
            }
            if( !cell.remembered && cell.vehicle.empty() &&
                ( cell.field_id == "fd_fire" ||
                  std::any_of( cell.other_fields.begin(), cell.other_fields.end(),
                               []( const auto &field ) { return field.first == "fd_fire"; } ) ||
                  ( terrain_type.is_valid() && ( terrain_type->has_examine( iexamine::fireplace ) ||
                    terrain_type->has_flag( ter_furn_flag::TFLAG_USABLE_FIRE ) ) ) ||
                  ( fixture.is_valid() && ( fixture->has_examine( iexamine::fireplace ) ||
                    fixture->has_flag( ter_furn_flag::TFLAG_USABLE_FIRE ) ) ) ) ) {
                choices.push_back( { fp3d_ui::text( "Cook / Craft", "烹饪 / 制作" ), "", ACTION_CRAFT, nullptr } );
            }
            if( !self && !cell.remembered && cell.vehicle.empty() &&
                ( cell.second.empty() ? terrain_type.is_valid() && terrain_type->has_examine( iexamine::pay_gas ) :
                  fixture.is_valid() && fixture->has_examine( iexamine::pay_gas ) ) ) {
                choices.push_back( { fp3d_ui::text( "Fuel terminal", "加油站终端" ), "",
                                     ACTION_NULL, "FP3D_FUEL" } );
            }
            if( !cell.remembered && cell.vehicle.empty() && !cell.second.empty() && fixture.is_valid() &&
                !self && realtime::heat_processor_at( fixture.id() ) != realtime::heat_processor::none ) {
                const auto device = realtime::heat_processor_at( fixture.id() );
                const bool kiln = device == realtime::heat_processor::kiln || device == realtime::heat_processor::firing;
                choices.push_back( { kiln ? fp3d_ui::text( "Charcoal kiln", "炭窑" ) :
                                     fp3d_ui::text( "Smoking rack", "烟熏架" ), "", ACTION_NULL, "FP3D_HEAT" } );
            }
            if( !self && !cell.remembered && cell.vehicle.empty() &&
                ( cell.second.empty() ? terrain_type.is_valid() : fixture.is_valid() ) ) {
                const map_data_common_t &surface = cell.second.empty() ?
                                                   static_cast<const map_data_common_t &>( terrain_type.obj() ) : fixture.obj();
                const char *label = nullptr;
                if( surface.has_examine( iexamine::workbench ) ) {
                    choices.push_back( { fp3d_ui::text( "Craft at workbench", "在工作台制作" ), "",
                                         ACTION_PICKUP, "FP3D_WORKBENCH" } );
                }
                if( surface.has_examine( iexamine::tree_maple ) || surface.has_examine( iexamine::tree_maple_tapped ) ) {
                    label = fp3d_ui::text( "Tap maple / collect sap", "枫树采汁与收集容器" );
                } else if( surface.has_examine( iexamine::compost_empty ) || surface.has_examine( iexamine::compost_full ) ) {
                    label = fp3d_ui::text( "Digester", "堆肥罐" );
                } else if( surface.has_examine( iexamine::fvat_empty ) || surface.has_examine( iexamine::fvat_full ) ) {
                    label = fp3d_ui::text( "Fermentation vat", "发酵桶" );
                } else if( surface.has_examine( iexamine::vending ) ) {
                    label = fp3d_ui::text( "Vending machine", "自动售货机" );
                } else if( surface.has_examine( iexamine::elevator ) ) {
                    label = fp3d_ui::text( "Elevator", "电梯选层" );
                } else if( surface.has_examine( iexamine::stook_empty ) || surface.has_examine( iexamine::stook_full ) ) {
                    label = fp3d_ui::text( "Grain stook", "晾谷架" );
                } else if( surface.has_examine( iexamine::quern_examine ) ) {
                    label = fp3d_ui::text( "Mill", "磨坊" );
                } else if( surface.has_examine( iexamine::arcfurnace_full ) ) {
                    label = fp3d_ui::text( "Arc furnace", "电弧炉" );
                }
                if( label ) {
                    choices.push_back( { label, "", ACTION_NULL, "FP3D_HEAT" } );
                }
                if( surface.has_examine( iexamine::fvat_full ) || surface.has_examine( iexamine::fvat_empty ) ||
                    surface.has_examine( iexamine::compost_full ) || surface.has_examine( iexamine::compost_empty ) ) {
                    choices.push_back( { fp3d_ui::text( "Bottle liquid", "取液装瓶" ),
                                         fp3d_ui::text( "Choose a carried container and quantity.", "选择随身容器和数量。" ),
                                         ACTION_PICKUP, nullptr } );
                }
            }
            if( !cell.remembered && cell.vehicle.empty() && !cell.second.empty() && fixture.is_valid() &&
                fixture->has_examine( iexamine::bulletin_board ) ) {
                choices.push_back( { fp3d_ui::text( "Camp bulletin board", "营地公告板" ),
                                   fp3d_ui::text( "View camp supplies and assignments.", "查看营地物资和驻营人员。" ),
                                   ACTION_NULL, "FP3D_CAMP" } );
            }
            if( !cell.remembered && cell.vehicle.empty() && !cell.second.empty() &&
                fixture.is_valid() && fixture->has_examine( iexamine::keg ) ) {
                choices.push_back( { fp3d_ui::text( "Examine keg", "检查储液桶" ),
                                     fp3d_ui::text( "Right-click a carried container or liquid to transfer.",
                                                   "右键随身容器取液，或右键液体倒入桶中。" ),
                                     ACTION_PICKUP, nullptr } );
            } else if( !cell.remembered && cell.vehicle.empty() &&
                       offers_pump( terrain_type, fixture ) ) {
                choices.push_back( { fp3d_ui::text( "Use Fuel Pump", "从加油机取油" ),
                                    fp3d_ui::text( "Choose a carried container and amount.", "选择随身容器和取油数量。" ),
                                    ACTION_PICKUP, nullptr } );
            } else if( !cell.remembered && cell.vehicle.empty() &&
                       offers_water( terrain_type, fixture ) ) {
                choices.push_back( { fp3d_ui::text( "Wash dirty items", "洗涤肮脏物品" ),
                                     fp3d_ui::text( "Select a dirty item and washing supplies.", "右键脏物品选择洗涤和材料。" ),
                                     ACTION_PICKUP, nullptr } );
                choices.push_back( { fp3d_ui::text( "Collect liquid", "收集水 / 装取液体" ),
                                     fp3d_ui::text( "Select a carried container and amount.", "选择随身容器和装取数量。" ),
                                     ACTION_PICKUP, nullptr } );
            }
        }
        if( !self && !work && !aboard && !players.empty() && !cell.remembered &&
            ( ( near && cell.cart ) || ( !cell.chassis && cell.vehicle.empty() ) ) &&
            !( players.front().flags & peer_pose::hauling ) ) {
            if( !cell.cart && offers_smash( cell ) ) {
                choices.push_back( { fp3d_ui::text( "Smash Object", "砸毁物体" ),
                                    near ? fp3d_ui::text( "Smash the terrain or furniture once.", "砸击地形或家具一次。" ) :
                                    fp3d_ui::text( "Walk over and smash once.", "走到附近后砸击一次。" ),
                                    ACTION_SMASH, "FP3D_OBJECT_SMASH" } );
                choices.push_back( { fp3d_ui::text( "Keep Smashing", "连续砸击" ),
                                    near ? fp3d_ui::text( "Stop when the obstacle breaks, or move to cancel.",
                                                          "持续砸击直到障碍物损坏，移动可取消。" ) :
                                    fp3d_ui::text( "Walk over and keep smashing. Move to cancel.",
                                                   "走到附近后持续砸击，移动可取消。" ),
                                    ACTION_SMASH, "FP3D_REPEAT_SMASH" } );
            }
            if( offers_grab( cell ) ) {
                choices.push_back( { near ? fp3d_ui::text( "Grab / Release", "拖拽 / 放开" ) :
                                     fp3d_ui::text( "Walk over and grab", "走近拖拽" ),
                                     near ? fp3d_ui::text( "Grab or release the target.", "执行原版拖拽操作。" ) :
                                     fp3d_ui::text( "Walk up to the furniture and grab it.", "走到家具旁边后开始拖拽。" ),
                                     ACTION_GRAB, nullptr } );
            }
        }
        if( !work && !aboard && !players.empty() && !cell.chassis &&
            ( near || ( cell.vehicle.empty() && !( players.front().flags & peer_pose::hauling ) ) ) ) {
            const auto hint = near ? "" : fp3d_ui::text( "Walk over and start work.", "走到附近后开始作业。" );
            field_rows.clear();
            for( const auto &id : terrain.field_tools ) {
                const itype_id type( id );
                if( self && field_operation( cell, type ) != field_job::planks ) {
                    continue;
                }
                if( const char *verb = field_verb( cell, type ) ) {
                    field_rows.emplace_back( id, verb + item::nname( type ) );
                }
            }
            if( !field_rows.empty() ) {
                choices.push_back( { field_rows.size() == 1 ? field_rows.front().second.c_str() :
                                    fp3d_ui::text( "Choose tool or seed", "选择工具或种子" ), hint,
                                    ACTION_NULL, field_rows.size() == 1 ? "FP3D_FIELD" : "FP3D_FIELD_MENU" } );
            }
            const furn_str_id furniture( cell.second );
            const bool pack_here = !cell.second.empty() && furniture.is_valid() &&
                                   furniture->has_examine( iexamine::portable_structure );
            if( const char *label = self && !pack_here ? nullptr : site_action( cell ) ) {
                const bool connect = cell.second.empty() ?
                                     ter_str_id( cell.first )->has_examine( "appliance_convert" ) :
                                     furniture->has_examine( "appliance_convert" );
                choices.push_back( { label, hint, ACTION_EXAMINE, connect ? "FP3D_CONNECT_GRID" : "FP3D_SITE" } );
            }
        }
        if( !work && cell.seat ) {
            choices.push_back( { cell.exit_seat ? fp3d_ui::text( "Exit vehicle", "下车" ) :
                                fp3d_ui::text( "Board vehicle", "上车" ),
                                cell.exit_seat ? fp3d_ui::text( "Step out here.", "从这里下车。" ) :
                                at.distant ? fp3d_ui::text( "Walk over and board.", "走到附近后上车。" ) :
                                fp3d_ui::text( "Ride as a passenger.", "作为乘客上车。" ),
                                ACTION_NULL, "FP3D_RIDE" } );
        }
        const bool ledge = cell.first == "t_open_air" && !cell.remembered && cell.vehicle.empty();
        if( ( !at.wheel || ledge ) && !self && !work && !aboard && ( !cell.seat || at.distant ) ) {
            choices.push_back( { ledge ? fp3d_ui::text( "Approach and jump down", "走近并跳下" ) :
                                fp3d_ui::text( "Travel Here", "前往此处" ),
                                ledge ? fp3d_ui::text( "Confirm at the edge. A fall can be fatal.", "到边缘后确认，坠落可能致命。" ) :
                                fp3d_ui::text( "Follow a safe route to this tile.", "沿原版安全路线前往此格。" ),
                                ACTION_NULL, "MODERN_2D_TRAVEL" } );
        }
        // Bind the first click, before a network update can replace the occupant.
        collect_aimed_spells( at );
        if( spell_entity || spell_ground ) {
            choices.push_back( { spell_ground ? fp3d_ui::text( "Cast on tile", "对地格施法" ) :
                                fp3d_ui::text( "Cast on target", "对目标施法" ), "",
                                ACTION_NULL, "FP3D_AIMED_SPELL_MENU" } );
        } else if( !at.wheel && aimed_menu == spell_menu_state::occupied ) {
            choices.push_back( { fp3d_ui::text( "Cast on tile", "对地格施法" ),
                                fp3d_ui::text( "This tile is occupied. Select empty ground.",
                                               "这个位置有玩家或生物，请选择空地。" ),
                                ACTION_NULL, nullptr, false } );
        }
        for( const auto &[id, actor] : creatures ) {
            if( ( actor.pet || actor.serviceable ) && !work && !aboard && actor.z == terrain.z &&
                !players.empty() &&
                at.x == std::floor( actor.x ) && at.y == std::floor( actor.y ) &&
                std::abs( at.x - std::floor( players.front().x ) ) <= 1 &&
                std::abs( at.y - std::floor( players.front().y ) ) <= 1 ) {
                choices.push_back( { actor.serviceable ? fp3d_ui::text( "Robot actions", "机器人互动" ) :
                                    fp3d_ui::text( "Pet actions", "宠物互动" ), "",
                                    ACTION_NULL, "FP3D_PET", true, true, id } );
            }
            if( actor.outfit && actor.z == terrain.z && at.x == std::floor( actor.x ) &&
                at.y == std::floor( actor.y ) ) {
                if( actor.can_talk && !work && ( !at.entity || at.entity == id ) ) {
                    choices.insert( choices.begin(), { fp3d_ui::text( "Talk", "交谈" ),
                                    fp3d_ui::text( "Talk to this person.", "与此人物交谈。" ),
                                    ACTION_CHAT, "FP3D_TALK", true, true, id } );
                }
                if( near && !work && !cell.remembered && !actor.actor_only &&
                    ( !at.entity || at.entity == id ) && !( players.front().flags & peer_pose::driving ) ) {
                    choices.push_back( { fp3d_ui::text( "Attack", "攻击" ),
                                        fp3d_ui::text( "Melee attack this person.", "近战攻击此人物。" ),
                                        ACTION_NULL, "FP3D_ATTACK_NPC", true, true, id } );
                }
                choices.push_back( { fp3d_ui::text( "Character Actions", "人物操作" ),
                                    fp3d_ui::text( "View this character in Companions.", "在队友页查看此人物。" ),
                                    ACTION_NULL, "FP3D_COMPANION", true, true, id } );
            }
        }
        if( !work && !aboard && ( self || ( !players.empty() && !cell.remembered &&
            !cell.chassis && cell.vehicle.empty() && !( players.front().flags & peer_pose::hauling ) &&
            furn_str_id( cell.second ).is_valid() &&
            furn_str_id( cell.second )->has_examine( iexamine::workout ) ) ) ) {
            choices.push_back( { fp3d_ui::text( "Work out", "健身" ),
                                at.distant ? fp3d_ui::text( "Walk over and use this machine.", "走到器械旁开始健身。" ) : "",
                                ACTION_NULL, "FP3D_WORKOUT" } );
        }
        if( !work && !aboard && !players.empty() && !( players.front().flags & peer_pose::hauling ) &&
            cell.is_atm() ) {
            if( near && terrain.atm && terrain.atm_revision <= at.revision ) {
                atm_caption = bank_summary( *terrain.atm );
                choices.push_back( { fp3d_ui::text( "ATM", "自动取款机" ), atm_caption.c_str(),
                                     ACTION_NULL, "FP3D_ATM" } );
            } else {
                choices.push_back( { fp3d_ui::text( "Walk to ATM", "走近自动取款机" ),
                                     fp3d_ui::text( "Choose a transaction on arrival.", "到达后查看余额并选择操作。" ),
                                     ACTION_NULL, "FP3D_WALK_ATM" } );
            }
        }
        if( self && !work && !aboard ) {
            if( !terrain.self_spells.empty() && !cell.remembered && !( players.front().flags & peer_pose::hauling ) ) {
                const bool automatic = std::any_of( terrain.self_spells.begin(), terrain.self_spells.end(),
                []( const std::string &id ) {
                    return spell_id( id )->spell_tags[spell_flag::RANDOM_TARGET];
                } );
                choices.push_back( { automatic ? fp3d_ui::text( "Cast spell", "施法" ) :
                                     fp3d_ui::text( "Cast on self", "对自己施法" ), "",
                                     ACTION_NULL, "FP3D_SELF_SPELL_MENU" } );
                for( const auto &name : terrain.self_spells ) {
                    spell_rows.emplace_back( name, peer_spell_label( spell_id( name ) ) );
                }
            }
            if( players.front().flags & peer_pose::hauling ) {
                choices.push_back( { fp3d_ui::text( "Stop hauling", "停止拖运" ), "", ACTION_NULL, "FP3D_HAUL_STOP" } );
            } else if( !cell.stack_ids.empty() && cell.vehicle.empty() && !cell.remembered ) {
                choices.push_back( { fp3d_ui::text( "Haul items", "拖运地面物品" ),
                                    fp3d_ui::text( "Move the current pile as you walk.", "移动时拖运脚下这组物品。" ),
                                    ACTION_NULL, "FP3D_HAUL" } );
            }
            choices.push_back( { fp3d_ui::text( "Zone work", "区域作业" ),
                                fp3d_ui::text( "Use existing zones.", "按已有区域的设置作业。" ),
                                ACTION_NULL, "FP3D_ZONE_MENU" } );
            choices.push_back( { fp3d_ui::text( "Wait", "等待" ), "", ACTION_NULL, "FP3D_WAIT" } );
            choices.push_back( { fp3d_ui::text( "Sleep", "睡眠" ),
                                fp3d_ui::text( "Try to sleep here.", "在这格尝试入睡。" ), ACTION_SLEEP, nullptr } );
        }
        if( at.controls && aboard && !work && at.controls == dashboard.vehicle_id &&
            dashboard.vehicle_id == players.front().chassis && dashboard.revision ) {
            choices.push_back( { fp3d_ui::text( "Vehicle controls", "车辆控制" ), "",
                                 ACTION_CONTROL_VEHICLE, "FP3D_STATUS", true, true, dashboard.revision } );
            choices.push_back( { dashboard_control_label( dashboard ), "", ACTION_CONTROL_VEHICLE,
                                 "FP3D_STATION", true, true, dashboard.revision } );
        } else if( at.controls && !aboard && !work ) {
            choices.push_back( { fp3d_ui::text( "Control vehicle", "控制载具" ),
                                fp3d_ui::text( "Take or release the controls.", "接管或松开驾驶控制。" ),
                                ACTION_CONTROL_VEHICLE, nullptr } );
        }
        if( !work && near && !cell.remembered && !cell.vehicle.empty() &&
            ( !aboard || ( cell.sprite_vehicle && cell.sprite_vehicle == players.front().chassis ) ) ) {
            if( cell.grid ) {
                if( cell.grid->id ) {
                    choices.push_back( { fp3d_ui::text( "Connect to power grid", "连接电网" ),
                                        fp3d_ui::text( "Plug into a nearby appliance or wiring.", "连接身边的电器或线路。" ),
                                        ACTION_NULL, "FP3D_PLUG" } );
                }
                const auto &parts = cell.grid->parts;
                const auto arcade = std::find_if( parts.begin(), parts.end(), []( const auto &part ) {
                    const vpart_id type( part.first );
                    return type.is_valid() && type.obj().has_flag( VPFLAG_ARCADE ) &&
                           ( part.second & peer_grid::available ) && ( part.second & peer_grid::enabled );
                } );
                if( arcade != parts.end() ) {
                    choices.push_back( { fp3d_ui::text( "Play arcade game", "玩街机" ),
                                        fp3d_ui::text( "Choose game", "选择游戏" ), ACTION_NULL, "FP3D_GARAGE" } );
                }
            } else {
                choices.push_back( { fp3d_ui::text( "Inspect / modify vehicle", "检查载具 / 改装" ),
                                    fp3d_ui::text( "Stop and release controls to repair, remove or install parts.",
                                                   "停车并松开驾驶控制后可修理、拆卸或安装零件。" ),
                                    ACTION_NULL, "FP3D_GARAGE" } );
            }
        }
        if( const auto row = recast_row() ) {
            choices.push_back( { fp3d_ui::text( "Recast last spell", "再次施放上个法术" ),
                                 spell_rows[*row].second.c_str(), ACTION_RECAST_SPELL,
                                 "FP3D_CAST_SPELL", true, true, *row } );
        }
        if( at.door == 3 || at.door == 4 ) {
            const bool open = at.door == 3;
            choices.push_back( { open ? fp3d_ui::text( "Open Vehicle Door", "打开车门" ) :
                                fp3d_ui::text( "Close Vehicle Door", "关闭车门" ),
                                at.distant ? fp3d_ui::text( "Walk over to the door.", "走到车门旁再操作。" ) : "",
                                open ? ACTION_OPEN : ACTION_CLOSE, "FP3D_VEHICLE_DOOR" } );
        } else if( at.door ) {
            const bool open = at.door == 1;
            choices.push_back( { open ? fp3d_ui::text( "Open", "打开" ) : fp3d_ui::text( "Close", "关闭" ),
                                open ? fp3d_ui::text( "Open door", "打开门" ) : fp3d_ui::text( "Close door", "关门" ),
                                open ? ACTION_OPEN : ACTION_CLOSE, nullptr } );
            const ter_str_id terrain_id( cell.first );
            if( cell.second.empty() && terrain_id.is_valid() ) {
                fp3d_window_actions::describe( choices.back(), terrain_id.obj() );
                if( offers_curtain_close( cell ) ) {
                    choices.push_back( { "", "", ACTION_CLOSE, nullptr } );
                    fp3d_window_actions::describe( choices.back(), terrain_id.obj() );
                }
            }
        }
        if( near && at.token && !work && !cell.remembered && cell.stack_ids.size() == 1 ) {
            const auto id = cell.stack_ids.front();
            if( cell.ground_actions & peer_tile::can_hold ) {
                choices.push_back( { fp3d_ui::text( "Wield item", "拿在手上" ), "",
                                     ACTION_WIELD, "FP3D_GROUND", true, true, id } );
            }
            if( cell.ground_actions & peer_tile::can_wear ) {
                choices.push_back( { fp3d_ui::text( "Wear item", "穿戴物品" ), "",
                                     ACTION_WEAR, "FP3D_GROUND", true, true, id } );
            }
            if( cell.ground_actions & peer_tile::can_use ) {
                choices.push_back( { fp3d_ui::text( "Use item", "使用物品" ), "",
                                     ACTION_USE, "FP3D_GROUND", true, true, id } );
            }
        }
        if( at.token || at.cargo || ( near && offers_empty_storage( cell ) ) ) {
            choices.push_back( { !at.token && !at.cargo ?
                                fp3d_ui::text( "Browse container", "查看容器" ) :
                                at.token && !cell.vehicle.empty() ?
                                fp3d_ui::text( "Ground under vehicle / cargo", "拾取车底物品 / 查看货舱" ) :
                                at.cargo ? fp3d_ui::text( "Browse Cargo / Pick Up", "查看货舱 / 拾取" ) :
                                fp3d_ui::text( "Pick Up Items", "拾取物品" ),
                                fp3d_ui::text( "Browse and pick up items on this tile.", "查看并拾取这格物品。" ),
                                ACTION_PICKUP, nullptr } );
        }
        if( !cell.remembered && !cell.inspection_text.empty() ) {
            choices.push_back( { fp3d_ui::text( "Inspect", "查看详情" ), "",
                                 ACTION_EXAMINE, "FP3D_INSPECT" } );
        }
        if( choices.empty() ) {
            target.reset();
            return;
        }
        if( at.wheel && at.entity ) {
            // A reticle hit opens only this actor's actions. Assistance has its own
            // hold gesture bound to a specific job, including the stop action.
            choices.erase( std::remove_if( choices.begin(), choices.end(), [&]( const auto &entry ) {
                const std::string_view cmd = entry.command ? entry.command : "";
                if( cmd == "FP3D_AIMED_SPELL_MENU" || entry.action == ACTION_RECAST_SPELL ) {
                    return spell_entity != at.entity;
                }
                return ( cmd != "FP3D_PET" && cmd != "FP3D_COMPANION" && cmd != "FP3D_TALK" &&
                         cmd != "FP3D_ATTACK_NPC" ) ||
                       entry.switch_target != at.entity;
            } ), choices.end() );
            if( choices.empty() ) {
                target.reset();
                return;
            }
        }
        if( at.wheel ) {
            // Keep the normal E action in the first sector, ahead of secondary actions.
            const auto primary = std::find_if( choices.begin(), choices.end(), []( const auto &entry ) {
                return entry.action == ACTION_OPEN || entry.action == ACTION_CLOSE ||
                       entry.action == ACTION_MOVE_UP || entry.action == ACTION_MOVE_DOWN;
            } );
            if( primary != choices.end() ) {
                std::rotate( choices.begin(), primary, primary + 1 );
            }
        }
        const int scale = fp3d_modern_ui::scale_percent();
        menu = at.wheel ? fp3d_quick_menu::create_context( choices,
               fp3d_ui::text( "Target Actions", "目标操作" ), scale ) :
               fp3d_quick_menu::create_dropdown( choices, point( at.mouse_x, at.mouse_y ), scale );
        return;
    }
    const bool was_ready = aimed_menu == spell_menu_state::ready;
    refresh_aimed_spells( at );
    const char *expired = fp3d_ui::text( "Spell target changed. Select it again.", "施法目标已变化，请重新选择。" );
    auto *workshop = dynamic_cast<peer_workbench *>( menu.get() );
    if( !workshop && was_ready && aimed_menu == spell_menu_state::expired && !at.wheel ) {
        fp3d_quick_menu::set_dropdown_available( *menu, "FP3D_AIMED_SPELL_MENU", false, expired );
        fp3d_quick_menu::set_dropdown_available( *menu, "FP3D_CAST_SPELL", false, expired );
    }
    auto choice = workshop ? workshop->choice :
                  at.wheel ? fp3d_quick_menu::context_choice( *menu ) :
                  fp3d_quick_menu::take_dropdown_choice( *menu );
    if( choice ) {
        const std::string_view cmd = choice->command ? choice->command : "";
        // Only vehicle inspection can survive a changed ground tile. The host
        // separately validates part identities, tools and access for a work offer.
        if( stale_tile && !workshop && cmd != "FP3D_GARAGE" ) {
            expired_target();
            return;
        }
        if( cmd == "FP3D_ATTACK_NPC" || cmd == "FP3D_STRIKE_NPC" ) {
            const auto it = creatures.find( choice->switch_target );
            if( !choice->enabled || work || death_tick || it == creatures.end() || !it->second.outfit ||
                it->second.actor_only || !creature_sprite_visible( it->second ) ||
                ( at.entity && at.entity != it->first ) ) {
                expired_target();
                return;
            }
            if( cmd == "FP3D_ATTACK_NPC" && !npc_enemy( it->second ) ) {
                target->wheel = false;
                target->entity = it->first;
                menu = confirm_npc_attack( it->second, point( at.mouse_x, at.mouse_y ) );
                return;
            }
            confirmed_npc_attack = it->first;
            menu.reset();
            target.reset();
            return;
        }
        if( cmd == "FP3D_PLUG" && !players.empty() ) {
            const auto &grid = terrain.cells.at( { at.x, at.y } ).grid;
            if( !grid ) {
                expired_target();
                return;
            }
            const int x = static_cast<int>( std::floor( players.front().x ) );
            const int y = static_cast<int>( std::floor( players.front().y ) );
            std::vector<fp3d_quick_menu::entry> options;
            grid_rows.clear();
            grid_rows.reserve( 9 );
            for( int dy = -1; dy <= 1; ++dy ) {
                for( int dx = -1; dx <= 1; ++dx ) {
                    const auto key = std::make_pair( x + dx, y + dy );
                    if( !terrain.current_target( key, at.revision ) ) {
                        continue;
                    }
                    const auto &dest = terrain.cells.at( key );
                    if( !dest.grid || !dest.grid->id || dest.grid->id == grid->id ) {
                        continue;
                    }
                    const auto label = dest.inspection_text.empty() ?
                                       fp3d_ui::text( "Appliance", "电器" ) : dest.inspection_text;
                    grid_rows.emplace_back( key, string_format( "%s (%+d, %+d)", label, dx, dy ) );
                    options.push_back( { grid_rows.back().second.c_str(), "", ACTION_NULL, "FP3D_PLUG_IN",
                                         true, true, dest.grid->id, static_cast<int>( grid_rows.size() - 1 ) } );
                }
            }
            if( options.empty() ) {
                log_event( hud, fp3d_ui::text( "Stand within reach of both appliances or wiring.",
                                              "请站在能同时够到两端电器或线路的位置。" ), c_yellow );
                menu.reset();
                target.reset();
                return;
            }
            target->wheel = false;
            menu = fp3d_quick_menu::create_dropdown( options, point( at.mouse_x, at.mouse_y ),
                    fp3d_modern_ui::scale_percent(), fp3d_ui::text( "Choose a connection", "选择接线目标（相对玩家坐标）" ) );
            return;
        }
        if( cmd == "FP3D_CONNECT_GRID" ) {
            target->wheel = false;
            menu = fp3d_quick_menu::create_dropdown( {
                { fp3d_ui::text( "Cancel", "取消" ), "", ACTION_NULL, "FP3D_CANCEL_CONFIRM" },
                { fp3d_ui::text( "Connect to power grid", "连接电网" ), "", ACTION_EXAMINE, "FP3D_SITE" }
            }, point( at.mouse_x, at.mouse_y ), fp3d_modern_ui::scale_percent(),
            fp3d_ui::text( "Convert this fixture to a powered appliance?", "将这件家具接入电网？" ) );
            return;
        }
        if( cmd == "FP3D_STATUS" ) {
            const bool current = choice->enabled && !work && !death_tick && at.controls == dashboard.vehicle_id &&
                                 dashboard.revision == choice->switch_target;
            const point anchor( at.mouse_x, at.mouse_y );
            menu.reset();
            target.reset();
            if( current ) {
                open_dashboard_menu( *this, anchor, true );
            }
            return;
        }
        if( cmd == "FP3D_STATION" ) {
            if( choice->enabled && !work && !death_tick && at.controls == dashboard.vehicle_id &&
                dashboard.revision == choice->switch_target ) {
                send_dashboard( connection, -1 );
            }
            menu.reset();
            target.reset();
            return;
        }
        if( cmd == "FP3D_INSPECT" || cmd == "FP3D_TRAP" ) {
            const auto &cell = terrain.cells.at( { at.x, at.y } );
            std::string message = cell.inspection_text;
            std::vector<fp3d_quick_menu::entry> options;
            if( cmd == "FP3D_TRAP" ) {
                const trap_str_id hazard( cell.trap_id );
                if( hazard.is_valid() ) {
                    message = hazard->name();
                    if( hazard->can_not_be_disarmed() ) {
                        message += fp3d_ui::text( " (cannot disarm)", "（无法解除）" );
                    } else {
                        options.push_back( { fp3d_ui::text( "Confirm disarm", "确认解除" ),
                                             fp3d_ui::text( "Failure can trigger the trap.", "失败时可能触发陷阱。" ),
                                             ACTION_EXAMINE, "FP3D_DISARM" } );
                    }
                }
            }
            options.push_back( { fp3d_ui::text( "Close", "关闭" ), "", ACTION_NULL, "FP3D_CLOSE_WRITING" } );
            target->wheel = false;
            menu = fp3d_quick_menu::create_dropdown( options, point( at.mouse_x, at.mouse_y ),
                    fp3d_modern_ui::scale_percent(), message );
            return;
        }
        if( cmd == "FP3D_AUTODOC" ) {
            request_inventory( connection, 0, ACTION_BIONICS );
            menu.reset();
            target.reset();
            return;
        }
        if( cmd == "FP3D_GROUND" ) {
            if( send_message( connection, fp3d_net::kind::inventory,
                              browse_request( tripoint_abs_ms( at.x, at.y, terrain.z ) ) ) ) {
                pending_pickup = pickup_request = 0;
                ground_action_id = choice->switch_target;
                inventory_start_page = 0;
                inventory_start_action = choice->action;
                inventory_deadline = std::chrono::steady_clock::now() + inventory_reply_timeout;
            } else {
                log_event( hud, fp3d_ui::text( "Item request failed.", "物品操作请求发送失败。" ), c_yellow );
            }
            menu.reset();
            target.reset();
            return;
        }
        if( cmd == "FP3D_READ_WRITING" || cmd == "FP3D_CLOSE_WRITING" ) {
            if( cmd == "FP3D_CLOSE_WRITING" || !open_writing( at ) ) {
                menu.reset();
                target.reset();
            }
            return;
        }
        if( choice->action == ACTION_RECAST_SPELL && recast_row() != choice->switch_target ) {
            log_event( hud, expired, c_yellow );
            menu.reset();
            target.reset();
            return;
        }
        if( cmd == "FP3D_AIMED_SPELL_MENU" || ( cmd == "FP3D_CAST_SPELL" && ( spell_entity || spell_ground ) ) ) {
            // The input event may already be queued, including on the hold-E wheel.
            if( aimed_menu != spell_menu_state::ready ) {
                log_event( hud, expired, c_yellow );
                menu.reset();
                target.reset();
                return;
            }
        } else {
            aimed_menu = spell_menu_state::none;
        }
        // Follow-up choices (direction, quantity, vehicle parts) are dropdowns.
        target->wheel = false;
    }
    std::optional<int> heading;
    if( choice && choice->enabled && choice->command && install_types.count( choice->switch_target ) ) {
        const std::string_view op( choice->command );
        const size_t row = choice->switch_target;
        const point anchor( at.mouse_x, at.mouse_y );
        const int scale = fp3d_modern_ui::scale_percent();
        if( op == "FP3D_CUSTOM_ANGLE" ) {
            menu = fp3d_quick_menu::create_angle_dropdown(
            { fp3d_ui::text( "Install", "安装" ), "", ACTION_NULL, "FP3D_HEADING", true, true, row },
            anchor, scale );
            return;
        }
        if( op == "FP3D_HEADING" ) {
            heading = choice->amount;
            choice->command = "FP3D_PART";
        } else if( op == "FP3D_PART" || op == "FP3D_VARIANT" ) {
            const auto &info = vpart_id( install_types.at( row ) ).obj();
            if( op == "FP3D_VARIANT" ) {
                if( choice->amount < 0 || static_cast<size_t>( choice->amount ) >= variant_rows.size() ) {
                    return;
                }
                install_variant = variant_rows[choice->amount].first;
                choice->command = "FP3D_PART";
            } else {
                install_variant.reset();
                if( info.variants.size() > 1 ) {
                    variant_rows.clear();
                    for( const auto &[id, variant] : info.variants ) {
                        auto label = variant.get_label();
                        if( label.empty() ) {
                            label = fp3d_ui::text( "Default", "默认" );
                        }
                        variant_rows.emplace_back( id, label );
                    }
                    std::vector<fp3d_quick_menu::entry> options;
                    for( size_t i = 0; i < variant_rows.size(); ++i ) {
                        options.push_back( { variant_rows[i].second.c_str(),
                                           fp3d_ui::text( "Choose cosmetic variant", "选择部件外观" ),
                                           ACTION_NULL, "FP3D_VARIANT", true, true, row, static_cast<int>( i ) } );
                    }
                    menu = fp3d_quick_menu::create_dropdown( options, anchor, scale );
                    return;
                }
            }
            if( info.has_flag( VPFLAG_CONE_LIGHT ) || info.has_flag( VPFLAG_WIDE_CONE_LIGHT ) ||
                info.has_flag( VPFLAG_HALF_CIRCLE_LIGHT ) ) {
                const std::array<const char *, 8> labels = {
                    fp3d_ui::text( "East", "东" ), fp3d_ui::text( "Southeast", "东南" ),
                    fp3d_ui::text( "South", "南" ), fp3d_ui::text( "Southwest", "西南" ),
                    fp3d_ui::text( "West", "西" ), fp3d_ui::text( "Northwest", "西北" ),
                    fp3d_ui::text( "North", "北" ), fp3d_ui::text( "Northeast", "东北" )
                };
                std::vector<fp3d_quick_menu::entry> options;
                for( size_t i = 0; i < labels.size(); ++i ) {
                    options.push_back( { labels[i], fp3d_ui::text( "Choose light direction", "选择照明方向" ),
                                       ACTION_NULL, "FP3D_HEADING", true, true, row, static_cast<int>( i ) * 45 } );
                }
                options.push_back( { fp3d_ui::text( "Custom angle", "自定义角度" ), "",
                                   ACTION_NULL, "FP3D_CUSTOM_ANGLE", true, true, row } );
                menu = fp3d_quick_menu::create_dropdown( options, anchor, scale );
                return;
            }
        }
    }
    if( choice && choice->command && std::string_view( choice->command ) == "FP3D_ASSIST" ) {
        send_assist( connection );
        menu.reset();
        target.reset();
        assist_menu.reset();
        return;
    }
    if( choice && choice->command && std::string_view( choice->command ) == "FP3D_FIELD" &&
        choice->switch_target < field_rows.size() &&
        field_operation( terrain.cells.at( { at.x, at.y } ),
                         itype_id( field_rows[choice->switch_target].first ) ) == field_job::tree ) {
        const std::array<const char *, 8> labels = {
            fp3d_ui::text( "North", "北" ), fp3d_ui::text( "Northeast", "东北" ),
            fp3d_ui::text( "East", "东" ), fp3d_ui::text( "Southeast", "东南" ),
            fp3d_ui::text( "South", "南" ), fp3d_ui::text( "Southwest", "西南" ),
            fp3d_ui::text( "West", "西" ), fp3d_ui::text( "Northwest", "西北" )
        };
        std::vector<fp3d_quick_menu::entry> options;
        for( size_t i = 0; i < labels.size(); ++i ) {
            options.push_back( { labels[i], fp3d_ui::text( "Tree fall direction", "树木倒向" ),
                                 ACTION_NULL, "FP3D_FELL", true, true, choice->switch_target * 8 + i } );
        }
        menu = fp3d_quick_menu::create_dropdown( options, point( at.mouse_x, at.mouse_y ),
                fp3d_modern_ui::scale_percent() );
        return;
    }
    if( choice && choice->command && std::string_view( choice->command ) == "FP3D_FIELD" &&
        choice->switch_target < field_rows.size() &&
        field_operation( terrain.cells.at( { at.x, at.y } ),
                         itype_id( field_rows[choice->switch_target].first ) ) == field_job::fire ) {
        const itype_id tool( field_rows[choice->switch_target].first );
        const bool needs_tinder = tool->has_flag( flag_REQUIRES_TINDER );
        const char *ignite = needs_tinder ?
                             fp3d_ui::text( "Use tinder on the ground", "用地上的引火物生火" ) :
                             fp3d_ui::text( "Light fire here", "在此处生火" );
        std::vector<fp3d_quick_menu::entry> options{
            { fp3d_ui::text( "Cancel", "取消" ), "", ACTION_NULL, "FP3D_CANCEL_FIRE" },
            { ignite, "", ACTION_NULL, "FP3D_LIGHT_FIRE", true, true, choice->switch_target }
        };
        // Freeze the displayed item identities until the user answers.
        tinder_rows.clear();
        if( needs_tinder ) {
            tinder_rows = terrain.fire_tinder;
            for( size_t i = 0; i < tinder_rows.size(); ++i ) {
                auto &label = tinder_rows[i].second;
                label = string_format( fp3d_ui::text( "Use %s ×1 from inventory", "用随身的%s ×1 生火" ),
                                       item::nname( itype_id( label ) ) );
                options.push_back( { label.c_str(), "", ACTION_NULL, "FP3D_LIGHT_FIRE", true, true,
                                     choice->switch_target, static_cast<int>( i + 1 ) } );
            }
        }
        menu = fp3d_quick_menu::create_dropdown( options, point( at.mouse_x, at.mouse_y ),
                fp3d_modern_ui::scale_percent() );
        return;
    }
    if( choice && choice->command && std::string_view( choice->command ) == "FP3D_CANCEL_FIRE" ) {
        menu.reset();
        target.reset();
        return;
    }
    if( choice && choice->command && std::string_view( choice->command ) == "FP3D_ZONE_MENU" ) {
        const std::vector<fp3d_quick_menu::entry> options{
            { fp3d_ui::text( "Work farm plots", "打理农田" ), "", ACTION_NULL, "FP3D_FARM_ZONE" },
            { fp3d_ui::text( "Sort loot (all zones)", "分类整理物品（全部区域）" ), "", ACTION_NULL, "FP3D_LOOT_ZONE", true, true, 1 },
            { fp3d_ui::text( "Sort loot (static zones)", "分类整理物品（仅固定区域）" ), "", ACTION_NULL, "FP3D_LOOT_ZONE", true, true, 4 },
            { fp3d_ui::text( "Sort loot (personal zones)", "分类整理物品（仅个人区域）" ), "", ACTION_NULL, "FP3D_LOOT_ZONE", true, true, 5 },
            { fp3d_ui::text( "Unload containers", "卸下容器物品" ), "", ACTION_NULL, "FP3D_LOOT_ZONE", true, true, 2 },
            { fp3d_ui::text( "Return work items", "归还作业物品" ), "", ACTION_NULL, "FP3D_LOOT_ZONE", true, true, 3 },
            { fp3d_ui::text( "Build blueprints", "按蓝图建造" ), "", ACTION_NULL, "FP3D_WORK_ZONE", true, true, 1 },
            { fp3d_ui::text( "Disassemble items", "区域拆解" ), "", ACTION_NULL, "FP3D_WORK_ZONE", true, true, 2 },
            { fp3d_ui::text( "Butcher corpses", "区域屠宰" ), "", ACTION_NULL, "FP3D_WORK_ZONE", true, true, 3 },
            { fp3d_ui::text( "Repair vehicles", "区域修车" ), "", ACTION_NULL, "FP3D_WORK_ZONE", true, true, 4 },
            { fp3d_ui::text( "Dismantle vehicles", "区域拆车" ), "", ACTION_NULL, "FP3D_WORK_ZONE", true, true, 5 },
            { fp3d_ui::text( "Mine", "区域采矿" ), "", ACTION_NULL, "FP3D_WORK_ZONE", true, true, 6 },
            { fp3d_ui::text( "Chop trees", "区域伐木" ), "", ACTION_NULL, "FP3D_WORK_ZONE", true, true, 7 },
            { fp3d_ui::text( "Cut planks", "区域制板" ), "", ACTION_NULL, "FP3D_WORK_ZONE", true, true, 8 },
            { fp3d_ui::text( "Fish", "区域钓鱼" ), "", ACTION_NULL, "FP3D_WORK_ZONE", true, true, 9 }
        };
        menu = fp3d_quick_menu::create_dropdown( options, point( at.mouse_x, at.mouse_y ),
                fp3d_modern_ui::scale_percent() );
        return;
    }
    if( choice && choice->command && choice->enabled && choice->switch_target < pump_rows.size() ) {
        const std::string_view op( choice->command );
        const size_t index = choice->switch_target;
        const auto &row = pump_rows[index];
        const point anchor( at.mouse_x, at.mouse_y );
        const int scale = fp3d_modern_ui::scale_percent();
        if( op == "FP3D_PUMP" ) {
            menu = fp3d_quick_menu::create_dropdown( {
                { fp3d_ui::text( "Buy fuel", "购买燃油" ), "", ACTION_NULL, "FP3D_BUY_FUEL",
                  row.maximum > 0, true, index },
                { row.refund.c_str(), "", ACTION_NULL, "FP3D_CHECK_PUMP", true, !row.refund.empty(), index, 0 },
                { row.tool.c_str(), "", ACTION_NULL, "FP3D_CHECK_PUMP", true, !row.tool.empty(), index, -1 }
            }, anchor, scale, row.label );
            return;
        }
        if( op == "FP3D_BUY_FUEL" && row.maximum > 0 ) {
            menu = fp3d_quick_menu::create_fuel_dropdown(
            { fp3d_ui::text( "Confirm purchase", "确认购买" ), "", ACTION_NULL, "FP3D_FUEL_APPLY",
              true, true, index }, row.maximum, row.price, anchor, scale, row.label );
            return;
        }
        if( op == "FP3D_CHECK_PUMP" ) {
            menu = fp3d_quick_menu::create_dropdown( {
                { fp3d_ui::text( "Cancel", "取消" ), "", ACTION_NULL, "FP3D_CANCEL_CONFIRM" },
                { fp3d_ui::text( "Confirm", "确认" ), "", ACTION_NULL, "FP3D_FUEL_APPLY",
                  true, true, index, choice->amount }
            }, anchor, scale, row.label + "\n" + ( choice->amount ? row.tool : row.refund ) );
            return;
        }
    }
    if( choice && choice->command && ( std::string_view( choice->command ) == "FP3D_CAMP_CONFIRM" ||
                                       std::string_view( choice->command ) == "FP3D_HEAT_CONFIRM" ) &&
        choice->enabled && choice->switch_target < job_menu_rows.size() ) {
        const auto &row = job_menu_rows[choice->switch_target];
        const bool heat = std::string_view( choice->command ) == "FP3D_HEAT_CONFIRM";
        const std::vector<fp3d_quick_menu::entry> options{
            { fp3d_ui::text( "Cancel", "取消" ), "", ACTION_NULL, "FP3D_CANCEL_CONFIRM" },
            { fp3d_ui::text( "Confirm", "确认" ), "", ACTION_NULL,
              heat ? "FP3D_HEAT_APPLY" : "FP3D_CAMP_APPLY", true, true, choice->switch_target }
        };
        if( heat && choice->switch_target < processor_limits.size() && processor_limits[choice->switch_target] > 1 ) {
            menu = fp3d_quick_menu::create_quantity_dropdown( options.back(), processor_limits[choice->switch_target],
                    point( at.mouse_x, at.mouse_y ), fp3d_modern_ui::scale_percent(), row.label );
            return;
        }
        menu = fp3d_quick_menu::create_dropdown( options, point( at.mouse_x, at.mouse_y ),
                fp3d_modern_ui::scale_percent(), row.label );
        return;
    }
    if( choice && choice->command && std::string_view( choice->command ) == "FP3D_CANCEL_CONFIRM" ) {
        menu.reset();
        target.reset();
        return;
    }
    if( choice && choice->command && std::string_view( choice->command ) == "FP3D_PET_BAG" ) {
        constexpr size_t page_size = 8;
        const size_t begin = choice->switch_target;
        std::vector<fp3d_quick_menu::entry> options;
        if( begin >= page_size ) {
            options.push_back( { fp3d_ui::text( "Previous Page", "上一页" ), "",
                                ACTION_NULL, "FP3D_PET_BAG", true, true, begin - page_size } );
        }
        size_t n = 0;
        for( size_t i = 0; i < job_menu_rows.size(); ++i ) {
            const auto &row = job_menu_rows[i];
            if( row.action != "stash" || n++ < begin ) {
                continue;
            }
            if( n > begin + page_size ) {
                options.push_back( { fp3d_ui::text( "Next Page", "下一页" ), "",
                                    ACTION_NULL, "FP3D_PET_BAG", true, true, begin + page_size } );
                break;
            }
            options.push_back( { row.label.c_str(), row.label.c_str(), ACTION_NULL,
                                "FP3D_PET_JOB", row.enabled, true, i } );
        }
        menu = fp3d_quick_menu::create_dropdown( options, point( at.mouse_x, at.mouse_y ),
                fp3d_modern_ui::scale_percent() );
        return;
    }
    if( choice && choice->command &&
        ( std::string_view( choice->command ) == "FP3D_SELF_SPELL_MENU" ||
          std::string_view( choice->command ) == "FP3D_AIMED_SPELL_MENU" ) ) {
        if( !open_spell_list( false ) ) {
            menu.reset();
            target.reset();
        }
        return;
    }
    if( choice && choice->command && std::string_view( choice->command ) == "FP3D_FIELD_MENU" ) {
        std::vector<fp3d_quick_menu::entry> options;
        for( size_t i = 0; i < field_rows.size(); ++i ) {
            options.push_back( { field_rows[i].second.c_str(), "", ACTION_NULL, "FP3D_FIELD", true, true, i } );
        }
        menu = fp3d_quick_menu::create_dropdown( options, point( at.mouse_x, at.mouse_y ),
                fp3d_modern_ui::scale_percent() );
        return;
    }
    if( choice && choice->command && ( std::string_view( choice->command ) == "FP3D_ATM" ||
                                      std::string_view( choice->command ) == "FP3D_AMOUNT" ) ) {
        if( !terrain.atm || terrain.atm_revision > at.revision ) {
            menu.reset();
            target.reset();
            return;
        }
        using op = realtime::atm_action;
        const auto &funds = *terrain.atm;
        const point anchor( at.mouse_x, at.mouse_y );
        const int scale = fp3d_modern_ui::scale_percent();
        if( std::string_view( choice->command ) == "FP3D_AMOUNT" ) {
            const bool deposit = choice->switch_target == static_cast<unsigned>( op::deposit );
            const auto label = deposit ? fp3d_ui::text( "Confirm deposit", "确认存款" ) :
                               fp3d_ui::text( "Confirm withdrawal", "确认取款" );
            menu = fp3d_quick_menu::create_money_dropdown(
            { label, atm_caption.c_str(), ACTION_NULL, "FP3D_BANK", true, true, choice->switch_target },
            deposit ? funds.available : funds.balance, anchor, scale );
        } else {
            open_atm();
        }
        return;
    }
    if( choice && choice->command && std::string_view( choice->command ) == "FP3D_WAIT" ) {
        open_wait_menu();
        return;
    }
    if( choice && choice->command && std::string_view( choice->command ) == "FP3D_WORKOUT" ) {
        std::vector<fp3d_quick_menu::entry> options;
        if( choice->switch_target == 0 ) {
            const char *labels[] = { fp3d_ui::text( "Light", "轻度" ), fp3d_ui::text( "Moderate", "中等" ),
                                     fp3d_ui::text( "Active", "活跃" ), fp3d_ui::text( "High", "高强度" ) };
            for( size_t i = 0; i < 4; ++i ) {
                options.push_back( { labels[i], "", ACTION_NULL, "FP3D_WORKOUT", true, true, i + 1 } );
            }
        } else {
            const auto level = choice->switch_target;
            const auto description = fp3d_ui::text( "Workout duration (real time)", "健身时长（现实时间）" );
            for( const auto &option : fp3d_workout::durations() ) {
                options.push_back( { option.label(), description, ACTION_NULL, "FP3D_EXERCISE", true, true,
                                     level * 1000 + option.seconds } );
            }
        }
        menu = fp3d_quick_menu::create_dropdown( options, point( at.mouse_x, at.mouse_y ),
                fp3d_modern_ui::scale_percent() );
        return;
    }
    if( choice && choice->action == ACTION_CHAT ) {
        request_dialogue( connection, choice->switch_target );
    } else if( choice && choice->command && std::string_view( choice->command ) == "FP3D_COMPANION" ) {
        if( creatures.count( choice->switch_target ) ) {
            std::ostringstream request;
            JsonOut out( request );
            out.start_object();
            out.member( "verb", "companion" );
            out.member( "entity", choice->switch_target );
            out.end_object();
            send_message( connection, fp3d_net::kind::inventory, request.str() );
            inventory_deadline = std::chrono::steady_clock::now() + std::chrono::seconds( 2 );
        }
    } else if( choice && choice->command && choice->enabled &&
               ( std::string_view( choice->command ) == "FP3D_PET" ||
                 std::string_view( choice->command ) == "FP3D_PET_JOB" ||
                 std::string_view( choice->command ) == "FP3D_HEAT" ||
                 std::string_view( choice->command ) == "FP3D_HEAT_APPLY" ||
                 std::string_view( choice->command ) == "FP3D_FUEL" ||
                 std::string_view( choice->command ) == "FP3D_FUEL_APPLY" ||
                 std::string_view( choice->command ) == "FP3D_CAMP" ||
                 std::string_view( choice->command ) == "FP3D_CAMP_APPLY" ||
                 std::string_view( choice->command ) == "FP3D_GARAGE" ||
                 std::string_view( choice->command ) == "FP3D_PART" ) ) {
        std::ostringstream request;
        JsonOut out( request );
        out.start_object();
        out.member( "request", ++job_menu_request );
        const std::string_view op( choice->command );
        if( op == "FP3D_GARAGE" ) {
            out.member( "workbench", true );
            if( workshop && workshop->offset == point::zero ) {
                out.member( "section", workshop->section );
                out.member( "search", workshop->search );
            }
            if( workshop && workshop->offset != point::zero ) {
                const auto next = std::make_pair( at.x + workshop->offset.x, at.y + workshop->offset.y );
                const auto cell = terrain.cells.find( next );
                if( cell == terrain.cells.end() || cell->second.remembered ||
                    cell->second.sprite_vehicle != terrain.cells.at( { at.x, at.y } ).sprite_vehicle ) {
                    expired_target();
                    return;
                }
                target->x = next.first;
                target->y = next.second;
                target->revision = terrain.version;
            }
        }
        if( choice->amount > 0 && ( op == "FP3D_PET" || op == "FP3D_HEAT" ||
                                    op == "FP3D_CAMP" || op == "FP3D_GARAGE" ) ) {
            out.member( "page", choice->amount );
        }
        if( op == "FP3D_PET" ) {
            out.member( "verb", "animal_jobs" );
            out.member( "entity", choice->switch_target );
        } else if( op == "FP3D_HEAT_APPLY" ) {
            out.member( "verb", "processor_job" );
            out.member( "offer", job_menu_offer );
            out.member( "row", choice->switch_target );
            out.member( "quantity", std::max( 1, choice->amount ) );
        } else if( op == "FP3D_FUEL_APPLY" ) {
            out.member( "verb", "fuel_job" );
            out.member( "offer", job_menu_offer );
            out.member( "row", choice->switch_target );
            out.member( "liters", choice->amount );
        } else if( op == "FP3D_PART" || op == "FP3D_PET_JOB" || op == "FP3D_CAMP_APPLY" ) {
            out.member( "verb", op == "FP3D_PART" ? "vehicle_job" :
                        op == "FP3D_CAMP_APPLY" ? "camp_job" : "animal_job" );
            out.member( "offer", job_menu_offer );
            out.member( "row", choice->switch_target );
            if( op == "FP3D_PART" && install_types.count( choice->switch_target ) ) {
                if( install_variant ) {
                    out.member( "variant", *install_variant );
                }
                if( heading ) {
                    out.member( "heading", *heading );
                }
            }
        } else {
            out.member( "verb", op == "FP3D_FUEL" ? "fuel_jobs" :
                        op == "FP3D_HEAT" ? "processor_jobs" :
                        op == "FP3D_CAMP" ? "camp_jobs" : "vehicle_jobs" );
            out.member( "x", at.x );
            out.member( "y", at.y );
            out.member( "z", terrain.z );
        }
        out.end_object();
        send_message( connection, fp3d_net::kind::inventory, request.str() );
        job_menu_target = at;
        inventory_deadline = std::chrono::steady_clock::now() + std::chrono::seconds( 2 );
    } else if( choice && choice->enabled && choice->action == ACTION_CRAFT ) {
        request_inventory( connection, 2 );
    } else if( choice && choice->action == ACTION_PICKUP &&
               ( !choice->command || std::string_view( choice->command ) != "FP3D_WALK_PICKUP" ) ) {
        pending_pickup = 0;
        const bool bench = choice->command && std::string_view( choice->command ) == "FP3D_WORKBENCH";
        inventory_start_page = bench ? 2 : 0;
        send_message( connection, fp3d_net::kind::inventory,
                      browse_request( tripoint_abs_ms( at.x, at.y, terrain.z ), bench ) );
        inventory_deadline = std::chrono::steady_clock::now() + std::chrono::seconds( 2 );
    } else if( choice ) {
        std::ostringstream request;
        JsonOut out( request );
        out.start_object();
        out.member( "sequence", ++action_sequence );
        out.member( "version", at.revision );
        if( choice->command && std::string_view( choice->command ) == "FP3D_PULP_NEARBY" ) {
            out.member( "pulp_nearby", true );
        } else if( choice->action == ACTION_PICKUP || choice->action == ACTION_BUTCHER ) {
            pending_pickup = action_sequence;
            out.member( "approach_pickup", true );
            if( choice->action == ACTION_BUTCHER ) {
                pending_corpse_menu = action_sequence;
                out.member( "corpse_menu", true );
            }
        }
        if( choice->command && std::string_view( choice->command ) == "MODERN_2D_TRAVEL" ) {
            out.member( "walk", true );
        }
        if( choice->command && std::string_view( choice->command ) == "FP3D_LOOT_ZONE" ) {
            out.member( "loot_zone", choice->switch_target );
        }
        if( choice->command && std::string_view( choice->command ) == "FP3D_CAST_SPELL" &&
            choice->switch_target < spell_rows.size() ) {
            out.member( spell_ground ? "ground_spell" : spell_entity ? "aimed_spell" : "self_spell",
                        spell_rows[choice->switch_target].first );
            if( spell_entity ) {
                out.member( "spell_entity", spell_entity );
            }
        }
        if( choice->command && std::string_view( choice->command ) == "FP3D_WORK_ZONE" ) {
            out.member( "work_zone", choice->switch_target );
        }
        if( choice->command && std::string_view( choice->command ) == "FP3D_FARM_ZONE" ) {
            out.member( "farm_zone", true );
        }
        if( choice->command && std::string_view( choice->command ) == "FP3D_WAIT_FOR" ) {
            out.member( "wait", choice->switch_target );
        }
        if( choice->command && std::string_view( choice->command ) == "FP3D_WALK_ATM" ) {
            pending_atm = std::make_pair( action_sequence, at );
            out.member( "approach_atm", true );
        }
        if( choice->command && std::string_view( choice->command ) == "FP3D_BANK" ) {
            out.member( "atm" );
            out.start_array();
            out.write( choice->switch_target );
            out.write( choice->amount );
            out.end_array();
        }
        if( choice->command && std::string_view( choice->command ) == "FP3D_EXERCISE" ) {
            out.member( "workout" );
            out.start_array();
            out.write( choice->switch_target / 1000 );
            out.write( choice->switch_target % 1000 );
            out.end_array();
        }
        if( at.distant && ( choice->action == ACTION_SMASH || choice->action == ACTION_GRAB ) ) {
            out.member( "approach_work", true );
        } else if( at.distant && choice->command ) {
            const std::string_view command( choice->command );
            if( command == "FP3D_SITE" || command == "FP3D_FIELD" || command == "FP3D_FELL" ||
                command == "FP3D_LIGHT_FIRE" || command == "FP3D_EXERCISE" ) {
                out.member( "approach_work", true );
            } else if( command == "FP3D_RIDE" || command == "FP3D_VEHICLE_DOOR" ) {
                out.member( "approach_vehicle", true );
            }
        }
        if( choice->command && std::string_view( choice->command ) == "FP3D_FELL" &&
            choice->switch_target / 8 < field_rows.size() ) {
            out.member( "field_tool", field_rows[choice->switch_target / 8].first );
            out.member( "fall", 1 + choice->switch_target % 8 );
        }
        if( choice->command && ( std::string_view( choice->command ) == "FP3D_FIELD" ||
                                 std::string_view( choice->command ) == "FP3D_LIGHT_FIRE" ) &&
            choice->switch_target < field_rows.size() ) {
            out.member( "field_tool", field_rows[choice->switch_target].first );
            if( std::string_view( choice->command ) == "FP3D_LIGHT_FIRE" && choice->amount > 0 &&
                static_cast<size_t>( choice->amount ) <= tinder_rows.size() ) {
                out.member( "tinder", tinder_rows[choice->amount - 1].first );
            }
        }
        if( choice->command && ( std::string_view( choice->command ) == "FP3D_HAUL" ||
                                 std::string_view( choice->command ) == "FP3D_HAUL_STOP" ) ) {
            out.member( "haul", std::string_view( choice->command ) == "FP3D_HAUL" );
        }
        if( choice->action == ACTION_SMASH && choice->command ) {
            out.member( "smash", std::string_view( choice->command ) == "FP3D_REPEAT_SMASH" ? 2 : 1 );
        }
        if( choice->command && std::string_view( choice->command ) == "FP3D_GLIDE" ) {
            out.member( "glide", true );
        }
        if( choice->command && std::string_view( choice->command ) == "FP3D_PLUG_IN" ) {
            if( choice->amount < 0 || static_cast<size_t>( choice->amount ) >= grid_rows.size() ) {
                expired_target();
                return;
            }
            const auto key = grid_rows[choice->amount].first;
            if( !terrain.current_target( key, at.revision ) || !terrain.cells.at( key ).grid ||
                terrain.cells.at( key ).grid->id != choice->switch_target ) {
                expired_target();
                return;
            }
            out.member( "plug" );
            out.start_array();
            out.write( key.first );
            out.write( key.second );
            out.end_array();
        }
        if( choice->command && std::string_view( choice->command ) == "FP3D_SITE" ) {
            out.member( "site", true );
        }
        if( choice->command && std::string_view( choice->command ) == "FP3D_RIDE" ) {
            const auto &cell = terrain.cells.at( { at.x, at.y } );
            out.member( "seat", cell.seat );
            out.member( "chassis", cell.chassis );
        }
        if( choice->command && std::string_view( choice->command ) == "FP3D_VEHICLE_DOOR" ) {
            out.member( "hatch", at.door );
        } else if( ( choice->action == ACTION_OPEN || choice->action == ACTION_CLOSE ) &&
                   ( at.door == 1 || at.door == 2 ) ) {
            out.member( "approach_door", choice->action == ACTION_OPEN ? 1 : 2 );
        }
        if( choice->action == ACTION_MOVE_UP || choice->action == ACTION_MOVE_DOWN ) {
            out.member( "stairs", choice->action == ACTION_MOVE_UP ? 1 : -1 );
            if( choice->command && ( std::string_view( choice->command ) == "FP3D_PIPE_UP" ||
                                     std::string_view( choice->command ) == "FP3D_PIPE_DOWN" ) ) {
                out.member( "pipe", true );
            }
        }
        if( choice->action == ACTION_GRAB ) {
            out.member( "grab", true );
        }
        if( choice->command && std::string_view( choice->command ) == "FP3D_DISARM" ) {
            out.member( "disarm", terrain.cells.at( { at.x, at.y } ).trap_id );
        }
        if( choice->command && std::string_view( choice->command ) == "FP3D_VAULT" ) {
            out.member( "vault", true );
        }
        if( choice->action == ACTION_CONTROL_VEHICLE ) {
            out.member( "controls", at.controls );
        }
        if( choice->action == ACTION_PEEK ) {
            out.member( "peek", true );
        }
        if( choice->action == ACTION_SLEEP ) {
            out.member( "sleep", true );
        }
        out.member( "x", at.x );
        out.member( "y", at.y );
        out.member( "token", 0 );
        out.end_object();
        if( !send_message( connection, fp3d_net::kind::interact, request.str() ) ) {
            log_event( hud, fp3d_ui::text( "Could not send interaction.", "互动请求未能发送。" ), c_yellow );
        } else if( choice->action == ACTION_PEEK && !players.empty() ) {
            const tripoint_abs_ms site( at.x, at.y, terrain.z );
            const tripoint_abs_ms body( static_cast<int>( std::floor( players.front().x ) ),
                                        static_cast<int>( std::floor( players.front().y ) ), terrain.z );
            pending_peek = action_sequence;
            peek_deadline = std::chrono::steady_clock::now() + std::chrono::seconds( 3 );
            target.reset();
            menu.reset();
            menu = std::make_shared<fp3d_curtain::panel>( site, body );
            return;
        }
    }
    if( choice || !menu->get_is_open() ) {
        menu.reset();
        target.reset();
    }
}

std::string peer_view::cancel_request()
{
    if( !work || !work->can_cancel || death_tick || ( !work->assisting.entity && work_id.empty() ) ) {
        return {};
    }
    std::ostringstream request;
    JsonOut out( request );
    out.start_object();
    out.member( "sequence", ++action_sequence );
    if( work->assisting.entity ) {
        out.member( "assist", work->assisting.entity );
        out.member( "assignment", work->assisting.work );
        out.member( "stop", true );
    } else {
        out.member( "cancel", work_id );
        if( work_id == "ACT_GAME" ) {
            out.member( "assignment", game_job );
        }
    }
    out.end_object();
    return request.str();
}

bool peer_view::cancel_work( const std::string &connection )
{
    const auto request = cancel_request();
    if( request.empty() ) {
        return false;
    }
    send_message( connection, fp3d_net::kind::interact, request );
    return true;
}

int peer_view::visible_aim_range( bool fresh_aim, bool pointer_mode, bool braced ) const
{
    const bool ready = !weapon_mode::defensive( hud.weapon_mode ) && ( reach_weapon.empty() || braced );
    return fp3d_realtime_range::visible_radius( fresh_aim, pointer_mode, ready, aim_range );
}

void peer_view::release_spell( const std::string &connection )
{
    held_spell_target.reset();
    if( held_spell_sequence ) {
        send_message( connection, fp3d_net::kind::interact,
                      R"({"release_spell":)" + std::to_string( std::exchange( held_spell_sequence, 0 ) ) +
                      R"(,"sequence":)" + std::to_string( ++action_sequence ) + "}" );
    }
}

void peer_view::suspend_local_input( const std::string &connection )
{
    release_spell( connection );
    preview_target.reset();
    spell_overlay.reset();
    preview_visible = false;
    modern_throw::preview_range = 0;
    modern_reach::reticle = modern_reach::cue::off;
    fp3d_compositor::set_realtime_aim_steadiness( std::nullopt, false );
    aim_anchor.reset();
    displayed_aim_range = 0;
    remote_bars.clear();
    sampled.reset();
    last_held.reset();
    sent_primary = sent_targeting = false;
    pressed_action.reset();
    primary_capture = cycle_mode = false;
    reload_started.reset();
    held_tile.reset();
    held_assist.reset();
    dashboard_press.reset();
    secondary_press.reset();
    map_drag.cancel();
    map_pan = {};
    inventory_start_page = 0;
    pickup_request = 0;
    movement_keys = {};
    quick_grab = false;
    quick_spell.reset();
    pending_pickup = 0;
    pending_corpse_menu = 0;
    inventory_deadline = {};
    // Stopping the host-authoritative walk and releasing held input affect only
    // our character. The room itself continues ticking under the local menu.
    send_message( connection, fp3d_net::kind::interact,
                  R"({"stop_travel":true,"sequence":)" + std::to_string( ++action_sequence ) + "}" );
    std::ostringstream buffer;
    JsonOut out( buffer );
    out.start_object();
    out.member( "sequence", ++sequence );
    out.member( "tick", tick );
    out.member( "version", version );
    out.member( "x", 0 );
    out.member( "y", 0 );
    out.member( "stance", preferred_stance );
    out.member( "camera", fp3d_compositor::view_3d() ? fp3d_compositor::movement_heading() : 0.f );
    out.member( "heading", 0. );
    out.end_object();
    send_message( connection, fp3d_net::kind::movement_sample, buffer.str() );
}

bool draw_peer_outfit( ImDrawList &list, const peer_pose &pose, ImVec2 top, float size,
                       lit_level light, bool night_vision, ImVec2 cursor, const fp3d_sprite_walk::pose &step )
{
    if( !pose.outfit ) {
        return false;
    }
    const auto transform = step.placement( size );
    const ImVec2 anchor( top.x + .5f * size, top.y + size );
    if( step.active ) {
        const auto local = transform.inverse( cursor.x - anchor.x, anchor.y - cursor.y );
        cursor = { anchor.x + local.x, anchor.y - local.y };
    }
    bool hit = false;
    const auto draw_layer = [&]( const std::string &id ) {
        hit |= tilecontext->draw_peer_tile( list, id, top.x, top.y, size, pose.left, light,
                                            night_vision, &cursor, TILE_CATEGORY::NONE, pose.id,
                                            -1, -1, -1, {}, nullptr, {}, step.active ? &transform : nullptr );
    };
    const auto &look = *pose.outfit;
    draw_layer( look.base );
    const auto overlay = [&]( const std::string &key, const std::string &variant ) {
        std::string id;
        if( tilecontext->find_overlay_looks_like( look.male, key, variant, id ) ) {
            draw_layer( id );
        }
    };
    for( const auto &layer : look.overlays ) {
        overlay( layer.first, layer.second );
    }
    if( show_creature_overlay_icons ) {
        for( const auto &effect : look.badges ) {
            overlay( "effect_" + effect, "" );
        }
        if( pose.flags & peer_pose::dead ) {
            overlay( "effect_downed", "" );
        } else if( pose.flags & peer_pose::sleeping ) {
            if( std::find( look.badges.begin(), look.badges.end(), "sleep" ) == look.badges.end() ) {
                overlay( "effect_sleep", "" );
            }
        } else if( pose.flags & peer_pose::swimming ) {
            overlay( "effect_wet", "" );
        } else if( pose.flags & peer_pose::prone ) {
            overlay( "prone", "" );
        } else if( pose.flags & peer_pose::crouching ) {
            overlay( "crouch", "" );
        } else if( pose.flags & peer_pose::running ) {
            overlay( "run", "" );
        }
    }
    return hit;
}

void peer_view::draw( const std::string &connection )
{
    presented = nullptr;
    preview_visible = false;
    modern_reach::reticle = modern_reach::cue::off;
    fp3d_compositor::set_realtime_aim_steadiness( std::nullopt, false );
    aim_anchor.reset();
    displayed_aim_range = 0;
    const ImGuiViewport *vp = ImGui::GetMainViewport();
    restore_on_out_of_scope restore_season( rendering_season );
    rendering_season = environment ? environment->season : -1;
    // Keep a real ImGui window active so the SDL backend routes key releases and presses.
    ImGui::SetNextWindowPos( vp->Pos );
    ImGui::SetNextWindowSize( vp->Size );
    ImGui::Begin( "##multiplayer-world", nullptr, ( menu ? ImGuiWindowFlags_NoInputs : 0 ) |
                  ImGuiWindowFlags_NoBackground |
                  ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoDecoration |
                  ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav );
    hud_in_overlay = false;
    const on_out_of_scope end_window( [this] {
        if( presented == this && menu && !inventory ) {
            queue_hud_below_menu();
        }
        ImGui::End();
    } );
    auto *list = ImGui::GetWindowDrawList();
    const auto background = [&]( int alpha = 255 ) {
        list->AddRectFilled( vp->Pos, ImVec2( vp->Pos.x + vp->Size.x, vp->Pos.y + vp->Size.y ),
                             IM_COL32( 12, 14, 16, alpha ) );
    };
    auto center = vp->GetCenter();
    auto &chosen_spell = fp3d_spell_mode::selected;
    auto &mutation = fp3d_abilities::aimed_mutation;
    if( death_tick || chosen_spell || work ) {
        mutation.reset();
    }
    if( death_tick ) {
        chosen_spell.reset();
    } else if( chosen_spell && chosen_spell->wand.empty() ) {
        const auto offer = terrain.aimed_spells.find( chosen_spell->id );
        if( offer != terrain.aimed_spells.end() ) {
            chosen_spell->range = offer->second;
            chosen_spell->automatic = spell_id( chosen_spell->id )->valid_targets.test( spell_target::none );
        } else if( std::binary_search( terrain.self_spells.begin(), terrain.self_spells.end(),
                                       chosen_spell->id ) ) {
            chosen_spell->automatic = true;
        }
    }
    if( !tilecontext || players.empty() || !terrain.version || terrain.z != players.front().z ) {
        release_spell( connection );
        dashboard_press.reset();
        background( is_main_menu_demo_active() ? 160 : 255 );
        list->AddText( center, IM_COL32_WHITE, fp3d_ui::text( "Receiving world...", "正在接收世界…" ) );
        return;
    }
    // Reconnect can bypass the normal world preparation path.
    if( is_main_menu_demo_active() ) {
        set_main_menu_demo_active( false );
    }
    const scoped_crash_stage stage( "guest drawing map (ms)", static_cast<int>( players.front().x ),
                                    static_cast<int>( players.front().y ), terrain.z );
    const auto controls = fp3d_compositor::controls();
    const bool camera_relative = controls == fp3d_input::mode::first_person_3d ||
                                 ( fp3d_compositor::view_3d() && !fp3d_compositor::overhead() );
    const bool classic = controls == fp3d_input::mode::original_2d;
    const std::string profile = camera_relative ? "FP3D" : "MODERN_2D";
    const bool keyboard_ready = !menu && !inventory && !target && !talking && !death_tick &&
                                !chat::typing() && !ImGui::GetIO().WantTextInput &&
                                SDL_GetKeyboardFocus() != nullptr &&
                                !ImGui::IsKeyPressed( ImGuiKey_Escape, false );
    if( !fp3d_compositor::peer_world() && keyboard_ready ) {
        const float wheel = ImGui::GetIO().MouseWheel;
        const input_event scroll( wheel > 0 ? MouseInput::ScrollWheelUp : MouseInput::ScrollWheelDown,
                                  input_event_t::mouse );
        const auto action = wheel == 0 ? std::string() :
                            classic ? get_default_mode_input_context().input_to_action( scroll ) :
                            fp3d_input::resolve( fp3d_input::mode::modern_2d, scroll, 0.f );
        const bool in = action == action_ident( ACTION_ZOOM_IN ) ||
                        ( classic ? fp3d_input::peer_shortcut_pressed( "DEFAULTMODE", action_ident( ACTION_ZOOM_IN ) ) :
                           fp3d_input::peer_shortcut_pressed( "MODERN_2D", "MODERN_2D_ZOOM_IN" ) ).has_value();
        const bool out = action == action_ident( ACTION_ZOOM_OUT ) ||
                         ( classic ? fp3d_input::peer_shortcut_pressed( "DEFAULTMODE", action_ident( ACTION_ZOOM_OUT ) ) :
                           fp3d_input::peer_shortcut_pressed( "MODERN_2D", "MODERN_2D_ZOOM_OUT" ) ).has_value();
        if( in != out ) {
            zoom = modern_2d_zoom_step( zoom, in );
        }
    }
    const float size = std::max( 1, tilecontext->get_tile_width() * zoom / 16 );
    presented = inventory ? nullptr : this;
    labels.clear();
    sound_labels.clear();
    if( std::chrono::steady_clock::now() >= sound_deadline ) {
        sound_markers.clear();
    }
    auto display = players;
    const auto render_time = std::chrono::steady_clock::now();
    const bool animated_life = fp3d_creature_walk::supports_falls( get_option<std::string>( "TILES" ) );
    const bool show_deaths = !collapses.empty() && animated_life && get_option<bool>( "FP3D_CREATURE_ANIMATION" );
    const auto age = std::chrono::duration<double>( render_time - pose_time ).count();
    const auto fraction = std::min( 1.0, age / interpolation_seconds );
    for( auto &pose : display ) {
        if( &pose == &display.front() && !pose.chassis && !( pose.flags & fp3d_fling::mask ) ) {
            preview.project( pose, render_time, age, ping );
            continue;
        }
        for( const auto &old : previous ) {
            if( pose.id == old.id ) {
                const auto blended = fp3d_realtime_2d_pose::blend( { old.x, old.y, old.z },
                                     { pose.x, pose.y, pose.z }, fraction );
                pose.x = blended.x;
                pose.y = blended.y;
            }
        }
    }
    project_vehicles( display, render_time );
    // Pose and terrain streams can arrive in either order at the edge of
    // sight. Keep the authoritative roster, but do not draw or hit-test a
    // remote body, its name or progress on another floor or a remembered tile.
    display.erase( std::remove_if( display.begin() + 1, display.end(), [&]( const peer_pose &p ) {
        const auto cell = terrain.cells.find( { static_cast<int>( std::floor( p.x ) ),
                                                static_cast<int>( std::floor( p.y ) ) } );
        return p.z != terrain.z || cell == terrain.cells.end() || cell->second.remembered;
    } ), display.end() );
    const auto mouse = ImGui::GetMousePos();
    const auto key_pressed = [&]( const std::string &command ) {
        return keyboard_ready && !classic ? fp3d_input::peer_shortcut_pressed( profile, command ) : std::nullopt;
    };
    const auto standard_pressed = [&]( action_id command ) {
        return keyboard_ready &&
               fp3d_input::peer_shortcut_pressed( "DEFAULTMODE", action_ident( command ) ).has_value();
    };
    const auto button_time = std::chrono::steady_clock::now();
    if( ground_action_id && button_time >= inventory_deadline ) {
        ground_action_id = 0;
        inventory_start_action = ACTION_NULL;
        log_event( hud, fp3d_ui::text( "Item request expired.", "物品操作请求已过期。" ), c_yellow );
    }
    if( button_time >= inventory_deadline ) {
        inventory_start_page = 0;
        pickup_request = 0;
    }
    const bool secondary = !death_tick && !menu && !target && !chat::typing() && !talking &&
                           button_time >= inventory_deadline && !ImGui::GetIO().WantTextInput;
    const bool map_input = !fp3d_compositor::peer_world() && secondary && keyboard_ready &&
                           !ImGui::GetIO().AppFocusLost;
    const bool right_down = ImGui::IsMouseDown( ImGuiMouseButton_Right );
    const bool released = ImGui::IsMouseReleased( ImGuiMouseButton_Right );
    const auto now_ms = SDL_GetTicks();
    bool click = false;
    if( held_spell_sequence && ( !chosen_spell || !keyboard_ready || ImGui::GetIO().AppFocusLost ||
                                 !ImGui::IsMouseDown( ImGuiMouseButton_Left ) ) ) {
        release_spell( connection );
    }
    const bool primary_click = ImGui::IsMouseClicked( ImGuiMouseButton_Left );
    if( !map_input || primary_click ) {
        // Firing suppresses the eventual context click, but a held right
        // button must keep the camera on the selected target.
        secondary_press.reset();
    }
    if( !map_input ) {
        map_drag.cancel();
    } else if( ImGui::IsMousePosValid( &mouse ) ) {
        const point cursor( mouse.x, mouse.y );
        if( ImGui::IsMouseClicked( ImGuiMouseButton_Right ) && !primary_click && !primary_capture &&
            !hud_hit( mouse.x, mouse.y ) ) {
            secondary_press = button_time;
            map_drag.begin( cursor, now_ms );
        }
        if( !released ) {
            map_drag.move( cursor );
        } else {
            click = map_drag.release_at( cursor ) && secondary_press && !hud_hit( mouse.x, mouse.y ) &&
                    ( ( !chosen_spell && !aim_range ) || button_time - *secondary_press <= std::chrono::milliseconds( 180 ) );
        }
    }
    if( !right_down ) {
        secondary_press.reset();
        map_drag.cancel();
    }
    // Use one origin for terrain, sprites, labels and inverse mouse picking.
    const point viewport( vp->Size.x, vp->Size.y );
    const bool dragging = reach_weapon.empty() && map_drag.realtime_dragging();
    const point cursor = map_drag.position() - point( vp->Pos.x, vp->Pos.y );
    map_pan.update_drag( map_input && zoom > 4, dragging, cursor, viewport, ImGui::GetIO().DeltaTime );
    const point pan = map_pan.pixels();
    center.x -= pan.x;
    center.y -= pan.y;
    const fp3d_peer_grid::axis grid_x( display.front().x, center.x, size );
    const fp3d_peer_grid::axis grid_y( display.front().y, center.y, size );
    const auto screen = [&]( double x, double y ) {
        return ImVec2( grid_x.screen( x ), grid_y.screen( y ) );
    };
    const auto interact_press = classic && keyboard_ready ?
                                fp3d_input::peer_shortcut_pressed( "DEFAULTMODE", action_ident( ACTION_EXAMINE ) ) :
                                key_pressed( "FP3D_INTERACT" );
    if( interact_press ) {
        interact_key = *interact_press;
    }
    const bool press_e = interact_press.has_value();
    const bool release_e = fp3d_input::peer_key_released( interact_key );
    const bool interact_held = fp3d_input::peer_key_down( interact_key );
    const int dashboard_camera = fp3d_compositor::view_3d() ?
                                 static_cast<int>( fp3d_compositor::preferred_camera() ) : -1;
    if( !death_tick && !menu && !target && !talking && !chat::typing() &&
        !ImGui::GetIO().WantTextInput ) {
        auto action = ImGui::IsMouseClicked( ImGuiMouseButton_Left ) ?
                      hud_action( mouse.x, mouse.y ) : std::nullopt;
        const bool quick_devices = dashboard.vehicle_id && ( key_pressed( "FP3D_ACTIONS" ) ||
                                   ( classic && standard_pressed( ACTION_ACTIONMENU ) ) );
        if( quick_devices ) {
            action = fp3d_hud::command::vehicle_devices;
            dashboard_press.reset();
        }
        if( action == fp3d_hud::command::work_speed && work && work->speed_offer &&
            work->speed_offer == fp3d_hud::displayed_work_offer ) {
            send_message( connection, fp3d_net::kind::interact,
                          R"({"sequence":)" + std::to_string( ++action_sequence ) +
                          R"(,"work_speed":)" + std::to_string( work->speed_offer ) + "}" );
        } else if( action == fp3d_hud::command::cancel_activity ||
            ( !ImGui::GetIO().KeyMods && ImGui::IsKeyPressed( ImGuiKey_X, false ) ) ) {
            if( held_spell_sequence ) {
                release_spell( connection );
            } else if( mutation ) {
                mutation.reset();
                pressed_action.reset();
            } else if( chosen_spell && !work ) {
                chosen_spell.reset();
            } else if( quick_grab || quick_spell ) {
                quick_grab = false;
                quick_spell.reset();
            } else if( !cancel_work( connection ) && !work ) {
                send_message( connection, fp3d_net::kind::interact,
                              R"({"stop_travel":true,"sequence":)" + std::to_string( ++action_sequence ) + "}" );
            }
        } else if( dashboard.vehicle_id && !work && ( action == fp3d_hud::command::vehicle_ascend ||
                   action == fp3d_hud::command::vehicle_descend ) ) {
            dashboard_press.reset();
            if( const auto row = dashboard.flight_row( action == fp3d_hud::command::vehicle_ascend ) ) {
                send_dashboard( connection, *row );
            }
        } else if( dashboard.vehicle_id && action == fp3d_hud::command::vehicle_control ) {
            dashboard_press.reset();
            open_dashboard_menu( *this, cursor, true );
        } else if( dashboard.vehicle_id && action == fp3d_hud::command::vehicle_devices ) {
            dashboard_press.reset();
            const auto at = ImGui::IsMousePosValid() ? mouse : vp->GetCenter();
            open_dashboard_menu( *this, point( at.x, at.y ), false, quick_devices );
        }
    }
    const auto select_tile = [&]( int x, int y, const peer_tile &cell, int mouse_x, int mouse_y,
                                  std::uint64_t entity = 0 ) {
        if( cell.remembered ) {
            return;
        }
        const bool near = std::abs( std::floor( players.front().x ) - x ) <= 1 &&
                          std::abs( std::floor( players.front().y ) - y ) <= 1;
        assist_menu = assist_for( entity );
        if( !entity && near ) {
            for( const auto &pose : display ) {
                if( std::floor( pose.x ) == x && std::floor( pose.y ) == y ) {
                    assist_menu = assist_for( pose.id );
                    if( assist_menu ) {
                        break;
                    }
                }
            }
        }
        const bool approach = !work && !( players.front().flags &
                              ( peer_pose::hauling | peer_pose::driving | peer_pose::passenger ) ) &&
                              ( cell.door >= 3 || ( !cell.chassis && cell.vehicle.empty() &&
                                                   ( cell.door == 1 || cell.door == 2 ) ) );
        target = action_target{ x, y, mouse_x, mouse_y, near || approach ? cell.door : 0, near ? cell.token : 0,
                                terrain.version, near && cell.cargo, near ? cell.controls : 0, !near, false, entity };
    };
    const bool three_d = fp3d_compositor::present_peer_scene( *this, display );
    // X is a world observation action in both control profiles. The drawn
    // inspection component already uses the correct classic or modern style,
    // so the key only needs to refresh the target under the current camera.
    const bool look_pressed = standard_pressed( ACTION_LOOK );
    if( !menu && standard_pressed( ACTION_LIST_ITEMS ) ) {
        menu = std::make_shared<fp3d_nearby::live_list>();
    }
    if( auto *list_view = dynamic_cast<fp3d_nearby::live_list *>( menu.get() ) ) {
        // Only use this guest's current authorized sprites, never the host map.
        std::vector<fp3d_nearby::entry> rows;
        const double elapsed = std::chrono::duration<double>( render_time - creature_time ).count();
        for( const auto &[entity, actor] : creatures ) {
            if( elapsed > 1.0 || !creature_sprite_visible( actor ) ) {
                continue;
            }
            const auto pos = creature_position( actor, elapsed );
            const auto &eye = display.front();
            const auto offset = []( double a, double b ) {
                return static_cast<int>( std::floor( a ) - std::floor( b ) );
            };
            fp3d_nearby::location at{ tripoint( offset( pos.first, eye.x ), offset( pos.second, eye.y ),
                                              actor.z - eye.z ), std::nullopt };
            if( three_d ) {
                if( const auto pixel = fp3d_compositor::project_peer( pos.first, pos.second, actor.z, .65f ) ) {
                    at.pixel = point( pixel->first, pixel->second );
                }
            } else {
                const auto pixel = screen( pos.first, pos.second );
                at.pixel = point( static_cast<int>( pixel.x ), static_cast<int>( pixel.y ) );
            }
            const mtype_id type( actor.layers.empty() ? "" : actor.layers.front() );
            const bool known = !actor.outfit && type.str() != "unknown_monster" && type.is_valid();
            const std::string name = actor.outfit ? actor.nickname : !known ?
                                     fp3d_ui::text( "Unknown creature", "未知生物" ) :
                                     actor.display_name.empty() ? type->nname() : actor.display_name;
            std::string attitude;
            for( const auto a : { Creature::Attitude::HOSTILE, Creature::Attitude::NEUTRAL,
                                  Creature::Attitude::FRIENDLY } ) {
                if( actor.attitude == Creature::attitude_raw_string( a ) ) {
                    attitude = Creature::get_attitude_ui_data( a ).first.translated();
                }
            }
            rows.push_back( { entity, name, at, actor.health, actor.max_health, attitude } );
        }
        list_view->update( std::move( rows ) );
    }
    if( inventory ) {
        // The inventory suppresses the regular HUD. Keep urgent warnings visible
        // in the top margin without installing any input targets over the menu.
        if( !death_tick && get_option<bool>( "FP3D_HUD_STATUS_VISIBLE" ) ) {
            auto *overlay = ImGui::GetForegroundDrawList();
            const float glyph = std::max( 1.f, ImGui::CalcTextSize( "M" ).x );
            float y = vp->Pos.y + 2.f;
            for( const auto &line : fp3d_hud::warning_rows( hud, static_cast<int>( ( vp->Size.x - 16 ) / glyph ), true ) ) {
                const ImVec2 extent = ImGui::CalcTextSize( line.c_str() );
                const float x = vp->GetCenter().x - extent.x * .5f;
                overlay->AddRectFilled( { x - 5, y }, { x + extent.x + 5, y + extent.y + 4 },
                                        IM_COL32( 29, 12, 10, 245 ) );
                overlay->AddText( { x, y + 2 }, IM_COL32( 255, 127, 127, 255 ), line.c_str() );
                y += extent.y + 4;
            }
        }
        inventory->map_tile_size = three_d ? 0.f : size;
        // Inventory outlines project from the viewport centre. The drag offset
        // can still be settling when the player opens the panel.
        inventory->map_eye_x = grid_x.world( vp->GetCenter().x );
        inventory->map_eye_y = grid_y.world( vp->GetCenter().y );
    }
    std::set<std::pair<int, int>> occupied;
    if( !three_d ) {
        for( const auto &entry : terrain.vehicles ) {
            for( const auto &part : entry.second->parts ) {
                occupied.emplace( part.native_position.x(), part.native_position.y() );
            }
        }
    }
    attack_anchor.reset();
    remote_bars.clear();
    if( !three_d && render_time - pose_time < std::chrono::milliseconds( 450 ) ) {
        for( const auto &pose : display ) {
            if( pose.id == display.front().id || !pose.attack_progress || pose.z != terrain.z ||
                ( pose.flags & peer_pose::dead ) ) {
                continue;
            }
            const auto foot = screen( pose.x, pose.y + .5 );
            remote_bars.push_back( { foot.x, foot.y, size, *pose.attack_progress } );
        }
    }
    if( attack_progress && std::chrono::steady_clock::now() - pose_time < std::chrono::milliseconds( 450 ) ) {
        attack_scale = size;
        if( !three_d ) {
            attack_anchor = { center.x, center.y + size * .5f };
        } else if( fp3d_compositor::preferred_camera() == fp3d_camera::view_mode::first_person ) {
            attack_anchor = { center.x, vp->Pos.y + vp->Size.y * .69f };
            attack_scale = vp->Size.y * .082f;
        } else {
            const auto &self = display.front();
            attack_anchor = fp3d_compositor::project_peer( self.x, self.y, self.z, .02f );
        }
    }
    if( three_d ) {
        point cursor;
        if( !menu && !chat::typing() && fp3d_compositor::take_secondary_select( &cursor ) ) {
            if( const auto picked = fp3d_compositor::take_secondary_select_target() ) {
                const auto &tile = picked->position;
                const auto it = terrain.cells.find( { tile.x(), tile.y() } );
                if( ( !fp3d_compositor::overhead() || !hud_hit( cursor.x, cursor.y ) ) &&
                    ( ( !chosen_spell && !aim_range ) || fp3d_compositor::peer_secondary_click() ) &&
                    tile.z() == terrain.z && it != terrain.cells.end() ) {
                    select_tile( tile.x(), tile.y(), it->second, cursor.x, cursor.y,
                                 picked->creature_entity_id );
                }
            }
        }
    } else {
        background();
    }
    std::optional<peer_pixels> pixels;
    if( three_d || death_tick ) {
        debris.clear();
    }
    const auto doors = fp3d_debris::prepare( debris, render_time, size );
    if( !three_d ) {
        static fp3d_pixel_effects::storm_clock storm;
        static thread_local fp3d_vegetation::wind plant_wind;
        const bool wind_exposed = terrain.z >= 0 && !terrain.underwater && !terrain.force_full;
        plant_wind.update( now_ms, environment ? environment->wind_speed : 0, wind_exposed );
        if( environment ) {
            pixels.emplace( *environment, terrain.z, size, storm );
        }
        const bool water = !terrain.underwater && get_option<bool>( "FP3D_2D_WATER" );
        const auto item_time = fp3d_item_float::clock_ms();
        for( const auto &sound : sound_markers ) {
            const auto &pos = sound.position;
            const auto at = screen( pos.x() + 0.5, pos.y() + 0.5 );
            if( at.x >= vp->Pos.x && at.x < vp->Pos.x + vp->Size.x &&
                at.y >= vp->Pos.y && at.y < vp->Pos.y + vp->Size.y ) {
                sound_labels.emplace_back( point( static_cast<int>( at.x ), static_cast<int>( at.y ) ),
                                           pos.z() - terrain.z, sound.opacity );
            }
        }
        std::vector<realtime::furniture_offset> dragged;
        for( const auto &actor : display ) {
            if( actor.drag && actor.drag->tile.z() == terrain.z ) {
                dragged.push_back( actor.drag->at( actor.x, actor.y ) );
            }
        }
        // Cells are ordered by column, then row. Skip offscreen columns and
        // rows even when a new delta arrives every frame.
        const int x0 = grid_x.pick( vp->Pos.x ) - 3;
        const int x1 = grid_x.pick( vp->Pos.x + vp->Size.x ) + 2;
        const int y0 = grid_y.pick( vp->Pos.y ) - 3;
        const int y1 = grid_y.pick( vp->Pos.y + vp->Size.y ) + 4;
        for( auto it = terrain.cells.lower_bound( { x0, y0 } );
             it != terrain.cells.end() && it->first.first <= x1; ) {
            const auto &[pos, layers] = *it;
            if( pos.second < y0 || pos.second > y1 ) {
                it = terrain.cells.lower_bound( { pos.first + ( pos.second > y1 ), y0 } );
                continue;
            }
            ++it;
            const auto top = screen( pos.first, pos.second );
            if( top.x + 2 * size < vp->Pos.x || top.x - size > vp->Pos.x + vp->Size.x ||
                top.y + 2 * size < vp->Pos.y || top.y - 3 * size > vp->Pos.y + vp->Size.y ) {
                continue;
            }
            const auto light = layers.remembered ? lit_level::MEMORIZED :
                               layers.light == lit_level::DARK ? lit_level::LOW : layers.light;
            const auto draw = [&]( const std::string &sprite ) {
                tilecontext->draw_peer_tile( *list, sprite, top.x, top.y, size, false, light, terrain.night_vision );
            };
            const point_abs_ms world( pos.first, pos.second );
            const point pixel( std::lround( top.x ), std::lround( top.y ) );
            const auto seed = fp3d_pixel_effects::mix( uint32_t( pos.first ) * 73856093u ^
                              uint32_t( pos.second ) * 19349663u );
            const auto door_x = [&]( const std::string &id ) {
                if( doors.empty() || layers.remembered || !terrain.current_target( pos, terrain.version ) ) {
                    return top.x;
                }
                return top.x + fp3d_debris::shift( doors, tripoint_abs_ms( pos.first, pos.second, terrain.z ), id );
            };
            tilecontext->draw_peer_tile( *list, layers.first, door_x( layers.first ), top.y, size, false, light,
                                         terrain.night_vision, nullptr, TILE_CATEGORY::TERRAIN, seed,
                                         layers.terrain_connections, layers.terrain_rotation, -1, {}, nullptr,
                                         peer_foliage( plant_wind, layers, world, false ) );
            if( water && !layers.remembered ) {
                tilecontext->draw_peer_water( *list, layers.first, world, pixel, size, light, terrain.night_vision );
            }
            if( pixels ) {
                pixels->add( layers, world, pixel );
            }
            const bool moving = !layers.remembered && !layers.second.empty() &&
                                std::any_of( dragged.begin(), dragged.end(), [&]( const auto &drag ) {
                return drag.tile.xy() == world;
            } );
            if( !layers.second.empty() && !moving ) {
                tilecontext->draw_peer_tile( *list, layers.second, door_x( layers.second ), top.y, size, false, light,
                                             terrain.night_vision, nullptr, TILE_CATEGORY::FURNITURE, seed,
                                             layers.furniture_connections, layers.furniture_rotation, -1, {}, nullptr,
                                             peer_foliage( plant_wind, layers, world, true ) );
            }
            if( layers.remembered ) {
                continue;
            }
            const auto rotate = [&]( int start, int turns ) {
                for( int v = start; v < list->VtxBuffer.Size; ++v ) {
                    auto &p = list->VtxBuffer[v].pos;
                    for( int i = 0; i < turns; ++i ) {
                        p = ImVec2( top.x + p.y - top.y, top.y + size - ( p.x - top.x ) );
                    }
                }
            };
            if( !layers.graffiti.empty() ) {
                const int start = list->VtxBuffer.Size;
                draw( layers.graffiti );
                if( list->VtxBuffer.Size == start ) {
                    draw( "graffiti" );
                }
                if( layers.floor_mark ) {
                    rotate( start, 1 );
                }
            }
            if( !layers.trap_id.empty() ) {
                tilecontext->draw_peer_tile( *list, layers.trap_id, top.x, top.y, size, false, light,
                                             terrain.night_vision, nullptr, TILE_CATEGORY::TRAP, 0,
                                             terrain.overlay_connections( pos, layers.trap_id, false ) );
            }
            if( layers.unfinished ) {
                draw( "tr_unfinished_construction" );
            }
            if( !layers.vehicle.empty() && !occupied.count( pos ) &&
                !terrain.vehicles.count( layers.sprite_vehicle ) ) {
                const int start = list->VtxBuffer.Size;
                draw( vehicle_tile_key( layers.vehicle, layers.vehicle_state == peer_tile::part_state::open,
                                        layers.vehicle_state == peer_tile::part_state::broken ) );
                rotate( start, layers.rotation );
            }
            bool covered_corpse = false;
            if( show_deaths && !layers.remembered && layers.light != lit_level::DARK ) {
                const tripoint_abs_ms spot( pos.first, pos.second, terrain.z );
                for( const auto &body : collapses ) {
                    if( body.position != spot || body.frame( render_time ) < 0 ) {
                        continue;
                    }
                    const float weight = std::max( 0.f, 1.f - ( body.frame( render_time ) - realtime::life::collapse ) / 12.f );
                    tilecontext->draw_peer_tile( *list, body.type, top.x + size * weight * body.offset_x,
                                                 top.y + size * weight * body.offset_y, size, body.left, light,
                                                 terrain.night_vision, nullptr, TILE_CATEGORY::MONSTER, body.entity,
                                                 -1, -1, body.frame( render_time ) );
                    covered_corpse |= body.covers( spot, layers.item, render_time );
                }
            }
            if( !moving && !covered_corpse && !layers.item.empty() ) {
                const int start = list->VtxBuffer.Size;
                const auto variant = layers.visible_item_variant();
                const auto &id = layers.item;
                tilecontext->draw_peer_tile( *list, variant.empty() ? id : id + vehicles::variant_separator + variant,
                                             top.x, top.y, size, false, light, terrain.night_vision,
                                             nullptr, TILE_CATEGORY::ITEM );
                if( layers.pile.size() > 1 ) {
                    draw( "highlight_item" );
                }
                if( water && layers.second.empty() && layers.vehicle.empty() ) {
                    const ter_str_id id( layers.first );
                    if( id.is_valid() && id->has_flag( ter_furn_flag::TFLAG_SWIMMABLE ) &&
                        !id->has_flag( ter_furn_flag::TFLAG_WATER_CUBE ) ) {
                        const auto wave = fp3d_item_float::overhead(
                                              tripoint_abs_ms( pos.first, pos.second, terrain.z ), item_time );
                        for( int v = start; v < list->VtxBuffer.Size; ++v ) {
                            list->VtxBuffer[v].pos.x += std::round( wave.x * size );
                            list->VtxBuffer[v].pos.y += std::round( wave.y * size );
                        }
                    }
                }
            }
            const auto draw_field = [&]( const std::string &id, int intensity ) {
                const int start = list->VtxBuffer.Size;
                const auto sprite = id + "_int" + std::to_string( intensity );
                const int mask = terrain.overlay_connections( pos, id, true );
                const auto draw_connected = [&]( const std::string &name ) {
                    tilecontext->draw_peer_tile( *list, name, top.x, top.y, size, false, light,
                                                 terrain.night_vision, nullptr, TILE_CATEGORY::FIELD, 0, mask );
                };
                draw_connected( sprite );
                if( start == list->VtxBuffer.Size ) {
                    draw_connected( id );
                }
            };
            for( const auto &[id, intensity] : layers.other_fields ) {
                draw_field( id, intensity );
            }
            if( !layers.field_id.empty() ) {
                draw_field( layers.field_id, layers.intensity );
            }
            if( layers.revivable && !covered_corpse ) {
                tilecontext->draw_peer_tile( *list, "zombie_revival_indicator", top.x, top.y, size,
                                             false, lit_level::LIT, false );
            }
            if( mouse.x >= top.x && mouse.x < top.x + size &&
                mouse.y >= top.y && mouse.y < top.y + size ) {
                list->AddRect( top, ImVec2( top.x + size, top.y + size ), IM_COL32( 255, 212, 93, 255 ) );
                if( click ) {
                    select_tile( pos.first, pos.second, layers, static_cast<int>( mouse.x ),
                                 static_cast<int>( mouse.y ) );
                }
            }
        }
        // Draw after the floor so a later column cannot cover a fractional sprite.
        for( const auto &drag : dragged ) {
            const auto &p = drag.tile;
            const auto it = terrain.cells.find( { p.x(), p.y() } );
            if( it == terrain.cells.end() || it->second.remembered || it->second.second.empty() ) {
                continue;
            }
            const auto &cell = it->second;
            const auto light = cell.light == lit_level::DARK ? lit_level::LOW : cell.light;
            const auto at = screen( p.x() + drag.shift[0], p.y() + drag.shift[1] );
            const auto seed = fp3d_pixel_effects::mix( uint32_t( p.x() ) * 73856093u ^
                              uint32_t( p.y() ) * 19349663u );
            tilecontext->draw_peer_tile( *list, cell.second, at.x, at.y, size, false, light,
                                         terrain.night_vision, nullptr, TILE_CATEGORY::FURNITURE, seed,
                                         cell.furniture_connections, cell.furniture_rotation );
            if( !cell.item.empty() ) {
                const auto variant = cell.visible_item_variant();
                const auto id = variant.empty() ? cell.item : cell.item + vehicles::variant_separator + variant;
                tilecontext->draw_peer_tile( *list, id, at.x, at.y, size, false, light,
                                             terrain.night_vision, nullptr, TILE_CATEGORY::ITEM );
                if( cell.pile.size() > 1 ) {
                    tilecontext->draw_peer_tile( *list, "highlight_item", at.x, at.y, size, false, light,
                                                 terrain.night_vision );
                }
            }
        }
    }
    if( !three_d ) {
        // Ground must be complete first: a rotated sprite straddles several cells.
        // Native positions still own light, visibility and interaction identities.
        for( const auto &[id, car] : terrain.vehicles ) {
            const auto &pose = visual_chassis.at( id );
            const double radians = pose.heading * 0.017453292519943295;
            const double c = std::cos( radians ), s = std::sin( radians );
            const auto pivot = screen( pose.x, pose.y );
            const auto art = terrain.parked_art.find( id );
            const bool aboard = display.front().chassis == id;
            const bool stationary = !aboard && art != terrain.parked_art.end() &&
                                    !car->velocity_vmi &&
                                    std::abs( std::remainder( pose.heading - car->angle_degrees, 360.0 ) ) < .001 &&
                                    std::abs( pose.x - car->origin.x() - .5 - car->root_offset[0] ) < .001 &&
                                    std::abs( pose.y - car->origin.y() - .5 - car->root_offset[1] ) < .001;
            const auto &body = stationary ? *art->second : *car;
            for( const auto *part : overhead_parts( body, aboard ) ) {
                const auto &pos = part->native_position;
                const auto cell = terrain.cells.find( { pos.x(), pos.y() } );
                if( cell == terrain.cells.end() || ( cell->second.remembered && !stationary ) ) {
                    continue;
                }
                const double dx = part->mount_x - car->pivot_x;
                const double dy = part->mount_y - car->pivot_y;
                const float x = pivot.x + size * ( dx * c - dy * s );
                const float y = pivot.y + size * ( dx * s + dy * c );
                if( x + 3 * size < vp->Pos.x || x - 3 * size > vp->Pos.x + vp->Size.x ||
                    y + 3 * size < vp->Pos.y || y - 3 * size > vp->Pos.y + vp->Size.y ) {
                    continue;
                }
                const auto light = cell->second.remembered ? lit_level::MEMORIZED :
                                   cell->second.light == lit_level::DARK ? lit_level::LOW : cell->second.light;
                const int start = list->VtxBuffer.Size;
                const auto sprite = vehicle_tile_key( "vp_" + part->id + vehicles::variant_separator +
                                                       part->variant, part->open, part->broken );
                tilecontext->draw_peer_tile( *list, sprite, -size * .5f, -size * .5f, size,
                                             false, light, terrain.night_vision, nullptr, TILE_CATEGORY::VEHICLE_PART );
                // The tileset's first frame faces north. Turn it east, then
                // rotate about the same pivot used for every mount.
                for( int i = start; i < list->VtxBuffer.Size; ++i ) {
                    auto &p = list->VtxBuffer[i].pos;
                    const auto vertex = fp3d_vehicle_tile::corner( pivot.x, pivot.y, size, size,
                                        dx, dy, c, s, p.x / size, p.y / size );
                    p = ImVec2( vertex.first, vertex.second );
                }
                const float mx = mouse.x - x, my = mouse.y - y;
                if( click && !cell->second.remembered && std::abs( mx * c + my * s ) < size * .5f &&
                    std::abs( my * c - mx * s ) < size * .5f ) {
                    select_tile( pos.x(), pos.y(), cell->second, static_cast<int>( mouse.x ),
                                 static_cast<int>( mouse.y ) );
                }
            }
        }
    }
    if( !three_d && click ) {
        // The visible body can extend over the tile to the north.
        for( auto it = display.rbegin(); it != display.rend(); ++it ) {
            const auto feet = screen( it->x, it->y );
            if( std::abs( mouse.x - feet.x ) > size * .45f ||
                mouse.y < feet.y - size || mouse.y > feet.y + size * .4f || !assist_for( it->id ) ) {
                continue;
            }
            const int x = static_cast<int>( std::floor( it->x ) );
            const int y = static_cast<int>( std::floor( it->y ) );
            const auto cell = terrain.cells.find( { x, y } );
            if( cell != terrain.cells.end() ) {
                select_tile( x, y, cell->second, static_cast<int>( mouse.x ),
                             static_cast<int>( mouse.y ), it->id );
            }
            break;
        }
    }
    caption_lines.clear();
    if( terrain.z != creature_level || !get_option<bool>( "ANIMATIONS" ) ||
        !get_option<bool>( "ANIMATION_SCT" ) ) {
        captions.vSCT.clear();
    }
    caption_clock.advance( captions, render_time - caption_time );
    caption_time = render_time;
    const bool perspective = three_d && !fp3d_compositor::overhead();
    for( const auto &line : captions.vSCT ) {
        const int dx = displace_XY( line.getDirection() ).x;
        const int width = utf8_width( line.getText() );
        const double x = line.getInitPosX() + .5;
        const double y = line.getInitPosY() + .5;
        point at;
        if( three_d ) {
            const bool self = perspective && ( line.getMsgType() == m_bad ||
                              line.getMsgType( "second" ) == m_bad ) &&
                              std::floor( players.front().x ) == line.getInitPosX() &&
                              std::floor( players.front().y ) == line.getInitPosY();
            if( self ) {
                at = point( center.x, vp->Pos.y + vp->Size.y * .625f );
            } else {
                const auto xy = fp3d_compositor::project_peer( perspective ? x : line.getPosX() + .5,
                                perspective ? y : line.getPosY() + .5, creature_level, perspective ? 1.f : .08f );
                if( !xy ) {
                    continue;
                }
                at = point( xy->first, xy->second );
            }
            if( perspective ) {
                at.y -= 3 * line.getStep() + 4 * std::min( 6, line.getStepOffset() ) +
                        ( line.getType() == "hp" ? 20 : 0 );
            }
        } else {
            const auto xy = screen( line.getPosX() + ( 1 - dx ) * width / 2 + .5, line.getPosY() + .5 );
            at = point( xy.x, xy.y );
        }
        const bool old = line.getStep() >= scrollingcombattext::iMaxSteps / 2;
        caption_lines.push_back( { at, line.getText( "first" ), line.getText( "second" ),
                                   msgtype_to_tilecolor( line.getMsgType(), old ),
                                   msgtype_to_tilecolor( line.getMsgType( "second" ), old ), three_d ? 0 : dx } );
    }
    // Retain impacts for legacy health bars, independently of native scrolling text.
    const auto cutoff = render_time - std::chrono::seconds( 3 );
    hits.erase( std::remove_if( hits.begin(), hits.end(), [&]( const auto &hit ) {
        return hit.time <= cutoff;
    } ), hits.end() );
    std::uint64_t pointed_actor = 0;
    const bool animate_steps = !three_d && get_option<bool>( fp3d_sprite_walk::option );
    if( animate_steps ) {
        steps.begin_frame();
    } else {
        steps.reset();
    }
    if( !three_d ) {
        const auto frame_time = SDL_GetTicks();
        const bool animate_creatures = get_option<bool>( "FP3D_CREATURE_ANIMATION" );
        const bool shadows = size >= 16 && get_option<bool>( "FP3D_2D_LIGHTING" );
        if( !animate_creatures ) {
            creature_steps.reset();
        }
        const auto draw_actor = [&]( const peer_pose &pose, const ImVec2 &top, lit_level light,
                                     double world_x, double world_y,
                                     int walk_frame = -1, const std::string &from = {}, bool ridden = false ) {
            if( shadows ) {
                const point base( std::lround( top.x ), std::lround( top.y ) );
                for( const auto &r : fp3d_pixel_effects::shadow_strips( base, size, size ) ) {
                    list->AddRectFilled( { r.x, r.y }, { r.x + r.w, r.y + r.h }, IM_COL32( 5, 6, 19, 100 ) );
                }
            }
            if( pose.outfit ) {
                const auto step = animate_steps ?
                                  steps.realtime( pose.id, world_x, world_y, pose.z, frame_time,
                                          peer_pose::walking_gait( pose.flags ) ) : fp3d_sprite_walk::pose{};
                if( draw_peer_outfit( *list, pose, top, size, light, terrain.night_vision, mouse, step ) ) {
                    // Player poses never enter the creature targeting table.
                    pointed_actor = creatures.count( pose.id ) ? pose.id : 0;
                }
                return;
            }
            for( size_t i = 0; i < pose.layers.size(); ++i ) {
                const auto &id = pose.layers[i];
                const bool rider = i == 0 && ridden && id != "unknown_monster";
                if( tilecontext->draw_peer_tile( *list, rider ? "rid_" + id : id, top.x, top.y, size,
                                                 pose.left, light, terrain.night_vision, &mouse,
                                                 i == 0 ? TILE_CATEGORY::MONSTER : TILE_CATEGORY::NONE,
                                                 pose.id, -1, -1, walk_frame, from ) ) {
                    pointed_actor = pose.id;
                }
            }
        };
        const double age = std::chrono::duration<double>( std::chrono::steady_clock::now() -
                           creature_time ).count();
        for( const auto &[id, actor] : creatures ) {
            if( age >= 1.0 || !draw_creature_in_view( *this, actor ) ) {
                continue;
            }
            const auto cell = terrain.cells.find( { static_cast<int>( std::floor( actor.x ) ),
                                                    static_cast<int>( std::floor( actor.y ) ) } );
            const auto pos = creature_position( actor, age );
            const auto top = screen( pos.first - 0.5, pos.second - 0.5 -
                                     fp3d_fling::sprite_scale * fp3d_fling::lift( actor.flags ) );
            if( top.x + size < vp->Pos.x || top.x > vp->Pos.x + vp->Size.x ||
                top.y + size < vp->Pos.y || top.y - size > vp->Pos.y + vp->Size.y ) {
                continue;
            }
            const auto light = cell == terrain.cells.end() || cell->second.remembered ||
                               cell->second.light == lit_level::DARK ? lit_level::LOW : cell->second.light;
            const int first = list->VtxBuffer.Size;
            int walk_frame = animate_creatures && !actor.outfit && !( actor.flags & fp3d_fling::mask ) ?
                                   creature_steps.update( id, pos.first, pos.second, actor.z, frame_time,
                                           fp3d_creature_walk::playback_rate( actor.speed ) ) : -1;
            if( actor.fall_frame >= 0 && animated_life ) {
                const int down = realtime::life::select( actor.fall_frame, animate_creatures, animate_creatures );
                if( realtime::life::opening( down ) && !actor.layers.empty() ) {
                    tilecontext->draw_peer_tile( *list, "corpse_" + actor.layers.front(), top.x, top.y,
                                                 size, false, light, terrain.night_vision, nullptr, TILE_CATEGORY::ITEM );
                    if( list->VtxBuffer.Size == first ) {
                        tilecontext->draw_peer_tile( *list, "corpse", top.x, top.y, size, false, light, terrain.night_vision );
                    }
                    continue;
                }
                if( down >= 0 ) {
                    walk_frame = down;
                }
            } else if( animate_creatures && actor.attack_frame >= 0 ) {
                walk_frame = actor.attack_frame;
            }
            if( animate_creatures && !actor.evolution.from.empty() &&
                !( animated_life && actor.fall_frame >= 0 ) ) {
                const int frame = actor.evolution.frame( render_time );
                if( frame >= 0 ) {
                    walk_frame = frame;
                }
            }
            draw_actor( actor, top, light, pos.first, pos.second, walk_frame, actor.evolution.from,
                        std::find( actor.effects.begin(), actor.effects.end(), "ridden" ) != actor.effects.end() );
            if( pointed_actor == id && !creature_sprite_visible( actor ) ) {
                pointed_actor = 0;
            }
            if( list->VtxBuffer.Size == first ) {
                continue;
            }
            if( show_monster_health( actor, render_time ) ) {
                float head = list->VtxBuffer[first].pos.y;
                for( int i = first + 1; i < list->VtxBuffer.Size; ++i ) {
                    head = std::min( head, list->VtxBuffer[i].pos.y );
                }
                const int width = std::clamp( static_cast<int>( size * .75f ), 5, 120 );
                const int height = std::clamp( static_cast<int>( size / 8 ), 3, 12 );
                const float x = std::round( top.x + size * .5f ) - width / 2;
                const float y = std::floor( head ) - height - 2;
                const float hp = std::min( 1.f, static_cast<float>( actor.health ) / actor.max_health );
                const auto color = fp3d_attack_bar::health_color( hp );
                list->AddRectFilled( ImVec2( x, y ), ImVec2( x + width, y + height ),
                                     IM_COL32( 22, 22, 23, 240 ) );
                list->AddRectFilled( ImVec2( x + 1, y + 1 ),
                                     ImVec2( x + 1 + std::ceil( hp * ( width - 2 ) ), y + height - 1 ),
                                     IM_COL32( color.r, color.g, color.b, color.a ) );
            }
            // Icon pixels must never expand the clickable silhouette of a monster.
            if( show_creature_overlay_icons ) {
                for( const auto &effect : actor.effects ) {
                    std::string icon;
                    if( tilecontext->find_overlay_looks_like( !actor.outfit || actor.outfit->male,
                            "effect_" + effect, "", icon ) ) {
                        tilecontext->draw_peer_tile( *list, icon, top.x, top.y, size, actor.left,
                                                     light, terrain.night_vision );
                    }
                }
                const auto icon = actor.attitude_icon();
                if( !icon.empty() ) {
                    tilecontext->draw_peer_tile( *list, icon, top.x, top.y, size, false, lit_level::LIT, false );
                }
            }
            if( const auto bar = fp3d_attack_bar::warning( size, actor.action_progress,
                                 actor.melee_windup && actor.health > 0 ) ) {
                const float x = top.x + ( size - bar->width ) * .5f;
                const float y = top.y + size + bar->height;
                list->AddRectFilled( ImVec2( x, y ), ImVec2( x + bar->width, y + bar->height ),
                                     IM_COL32( 19, 28, 42, 255 ) );
                const auto color = bar->color;
                list->AddRectFilled( ImVec2( x + 1, y + 1 ),
                                     ImVec2( x + 1 + bar->fill, y + bar->height - 1 ),
                                     IM_COL32( color.r, color.g, color.b, color.a ) );
            }
            if( !actor.speech.empty() ) {
                labels.push_back( { static_cast<int>( top.x + size / 2 ),
                                    static_cast<int>( top.y - size / 2 ), {}, actor.speech } );
            }
        }
        for( const auto &pose : display ) {
            const auto top = screen( pose.x - 0.5, pose.y - 0.5 -
                                     fp3d_fling::sprite_scale * fp3d_fling::lift( pose.flags ) );
            const auto cell = terrain.cells.find( { static_cast<int>( std::floor( pose.x ) ),
                                                    static_cast<int>( std::floor( pose.y ) ) } );
            const auto light = cell == terrain.cells.end() ? lit_level::LIT : cell->second.light;
            draw_actor( pose, top, light, pose.x, pose.y );
            if( fp3d_player_hit::active( pose.id, render_time ) ) {
                tilecontext->draw_peer_tile( *list, "animation_hit", top.x, top.y, size, false,
                                             lit_level::LIT, false );
            }
            labels.push_back( { static_cast<int>( top.x + size / 2 ),
                                static_cast<int>( top.y - 1.5f * size ), working_name( pose.nickname, pose.job ),
                                chat::bubble( pose.id ), pose.id, static_cast<int>( top.y + size / 2 ) } );
        }
    }
    if( !three_d ) {
        for( const auto &link : monster_tethers( display, render_time ) ) {
            const ImVec2 a = screen( link.from_x, link.from_y );
            const ImVec2 b = screen( link.to_x, link.to_y );
            const float width = std::clamp( size * .075f, 2.0f, 5.0f );
            list->AddLine( a, b, IM_COL32( 42, 19, 30, 190 ), width + 2 );
            list->AddLine( a, b, link.tongue ? IM_COL32( 232, 116, 162, 225 ) :
                           IM_COL32( 164, 90, 116, 220 ), width );
        }
    }
    if( pixels ) {
        pixels->draw( *list );
    }
    if( !debris.empty() ) {
        for( const auto &fx : debris ) {
            if( fx.shake ) {
                continue;
            }
            const auto key = std::make_pair( fx.pos.x(), fx.pos.y() );
            if( fx.pos.z() != terrain.z || !terrain.current_target( key, terrain.version ) ) {
                continue;
            }
            const auto pt = screen( fx.pos.x() + .5, fx.pos.y() + .5 );
            const auto light = terrain.cells.at( key ).light;
            tilecontext->draw_debris( fx.tile, pt.x, pt.y, size,
                std::chrono::duration<float, std::milli>( render_time - fx.created ).count(),
                fp3d_debris::seed_for( fx.pos.x(), fx.pos.y(), fx.tile ),
                light == lit_level::LOW || light == lit_level::DARK, list );
        }
    }
    if( death_tick ) {
        spell_effects.clear();
    } else if( !three_d && !spell_effects.empty() ) {
        fp3d_spell_fx::draw( spell_effects, nullptr, list, {}, terrain.z,
        [&]( const tripoint_abs_ms &p, float ) {
            const auto pt = screen( p.x() + .5, p.y() + .5 );
            return SDL_FPoint{ pt.x, pt.y };
        }, [&]( const tripoint_abs_ms &p ) {
            return terrain.current_target( { p.x(), p.y() }, terrain.version );
        }, size );
    }
    if( !projectiles.empty() && ( death_tick || !get_option<bool>( "ANIMATION_PROJECTILES" ) ) ) {
        projectiles.clear();
    }
    for( auto it = projectiles.begin(); it != projectiles.end(); ) {
        if( !it->presented && fp3d_projectile_fx::firearm_trace( it->type ) &&
            render_time - it->created < trace_window ) {
            it->created = render_time;
            it->presented = true;
        }
        const auto elapsed = render_time - it->created;
        const auto index = elapsed / std::chrono::milliseconds( 18 );
        if( it->path.front().z() != terrain.z || ( three_d && elapsed >= trace_window ) ) {
            it = projectiles.erase( it );
        } else if( three_d ) {
            fp3d_compositor::queue_world_projectile( std::move( it->path ), it->type, true, it->offsets );
            it = projectiles.erase( it );
        } else if( fp3d_projectile_fx::uses_tracer( it->type, true ) ) {
            const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>( elapsed ).count();
            if( ms >= fp3d_projectile_fx::duration( it->type, it->path.size() - 1, true, true ) ) {
                it = projectiles.erase( it );
                continue;
            }
            const auto strip = [&]( const auto &a, const auto &b, const auto &c, const auto &d,
                                    int green, int blue, int alpha ) {
                const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
                const int red = 255 * fp3d_projectile_fx::trace_color( it->type )[0];
                const ImU32 tail = IM_COL32( red, green, blue, 0 );
                const ImU32 head = IM_COL32( red, green, blue, alpha );
                list->PrimReserve( 6, 6 );
                list->PrimVtx( { a[0], a[1] }, uv, tail );
                list->PrimVtx( { b[0], b[1] }, uv, head );
                list->PrimVtx( { c[0], c[1] }, uv, head );
                list->PrimVtx( { a[0], a[1] }, uv, tail );
                list->PrimVtx( { c[0], c[1] }, uv, head );
                list->PrimVtx( { d[0], d[1] }, uv, tail );
            };
            fp3d_projectile_fx::visible_runs( it->path, [&]( const tripoint_abs_ms &p ) {
                const auto cell = terrain.cells.find( { p.x(), p.y() } );
                return cell != terrain.cells.end() && !cell->second.remembered;
            }, [&]( size_t first, size_t last ) {
                const auto &p = it->path[first];
                const auto &q = it->path[last];
                const auto ends = it->offsets.clipped( first == 0, last + 1 == it->path.size() );
                const auto a = screen( p.x() + .5 + ends.start[0], p.y() + .5 + ends.start[1] );
                const auto b = screen( q.x() + .5 + ends.end[0], q.y() + .5 + ends.end[1] );
                fp3d_projectile_fx::tracer_strips( a.x, a.y, b.x, b.y, size,
                                                 fp3d_projectile_fx::tracer_at( ms, it->type, true ), strip, it->type );
            } );
            ++it;
        } else if( static_cast<size_t>( index ) >= it->path.size() ) {
            it = projectiles.erase( it );
        } else {
            const auto &p = it->path[index];
            const auto cell = terrain.cells.find( { p.x(), p.y() } );
            if( cell != terrain.cells.end() && !cell->second.remembered ) {
                const auto top = screen( p.x(), p.y() );
                const auto sprite = it->type == fp3d_projectile_fx::kind::stream ?
                                    "animation_bullet_flame" : "animation_bullet_normal";
                tilecontext->draw_peer_tile( *list, sprite, top.x, top.y, size, false, lit_level::LIT,
                                             terrain.night_vision );
            }
            ++it;
        }
    }
    if( death_tick ) {
        if( respawning && std::chrono::steady_clock::now() < respawning->waiting_until ) {
            list->AddText( center, IM_COL32_WHITE, fp3d_ui::text( "Respawning...", "正在重生…" ) );
        }
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    if( !weapon_mode::peer_request.empty() ) {
        if( !menu && !inventory && !target && !talking && !chat::typing() ) {
            send_message( connection, fp3d_net::kind::inventory, weapon_mode::peer_request );
        }
        weapon_mode::peer_request.clear();
    }
    const bool can_reload = !menu && !inventory && !target && !talking && !work &&
                            !chat::typing() && !ImGui::GetIO().WantTextInput && !ImGui::GetIO().AppFocusLost &&
                            fp3d_compositor::controls() != fp3d_input::mode::original_2d &&
                            now >= inventory_deadline && !ImGui::IsKeyPressed( ImGuiKey_Escape, false );
    if( !can_reload ) {
        reload_started.reset();
    } else if( const auto key = key_pressed( "FP3D_RELOAD" ) ) {
        reload_key = *key;
        reload_started = now;
    }
    if( reload_started ) {
        if( now - *reload_started >= std::chrono::milliseconds( fp3d_input::world_gestures().hold_delay() ) ) {
            const auto serial = std::to_string( ++action_sequence );
            if( send_message( connection, fp3d_net::kind::inventory, "reload:" + serial ) ) {
                reload_request = "ammo:" + serial;
                inventory_deadline = now + std::chrono::seconds( 2 );
            }
            reload_started.reset();
        } else if( fp3d_input::peer_key_released( reload_key ) ) {
            send_message( connection, fp3d_net::kind::inventory, "reload" );
            reload_started.reset();
        } else if( !fp3d_input::peer_key_down( reload_key ) ) {
            reload_started.reset();
        }
    }
    if( keyboard_ready ) {
        const bool map_pressed = !classic && camera_relative ? key_pressed( "FP3D_MAP" ).has_value() :
                                 standard_pressed( ACTION_MAP );
        if( now >= inventory_deadline ) {
            if( controls == fp3d_input::mode::original_2d && standard_pressed( ACTION_USE ) ) {
                request_inventory( connection, 0, ACTION_USE );
            } else if( standard_pressed( ACTION_DROP ) &&
                       ( controls == fp3d_input::mode::original_2d || !ImGui::IsKeyDown( ImGuiKey_D ) ) ) {
                request_inventory( connection, 0, ACTION_DROP );
            } else if( classic && standard_pressed( ACTION_CRAFT ) ) {
                request_inventory( connection, 2 );
            } else if( classic && standard_pressed( ACTION_CONSTRUCT ) ) {
                request_inventory( connection, 3 );
            } else if( classic && standard_pressed( ACTION_PL_INFO ) ) {
                request_inventory( connection, 1 );
            } else if( classic && standard_pressed( ACTION_MISSIONS ) ) {
                request_inventory( connection, 5 );
            } else if( classic && standard_pressed( ACTION_MUTATIONS ) ) {
                request_inventory( connection, 9 );
            } else if( classic && standard_pressed( ACTION_BIONICS ) ) {
                request_inventory( connection, 10 );
            } else if( standard_pressed( ACTION_INVENTORY ) || ( classic &&
                       ( standard_pressed( ACTION_WIELD ) || standard_pressed( ACTION_WEAR ) ||
                         standard_pressed( ACTION_TAKE_OFF ) || standard_pressed( ACTION_READ ) ) ) ) {
                request_inventory( connection, 0, ACTION_INVENTORY );
            } else if( map_pressed || key_pressed( "FP3D_PANEL" ) ) {
                request_inventory( connection, map_pressed ? 4 : 0 );
            } else if( key_pressed( "FP3D_PICKUP" ) || standard_pressed( ACTION_PICKUP ) ) {
                request_pickup( connection, false );
            }
        }
        if( classic && !work && now >= inventory_deadline && ( standard_pressed( ACTION_RELOAD_WIELDED ) ||
                         standard_pressed( ACTION_RELOAD_WEAPON ) || standard_pressed( ACTION_RELOAD_ITEM ) ) ) {
            send_message( connection, fp3d_net::kind::inventory, "reload" );
        }
        for( int i = 0; !classic && i < 8; ++i ) {
            if( fp3d_input::peer_shortcut_pressed( "FP3D", "FP3D_SLOT_" + std::to_string( i + 1 ) ) ) {
                if( !work && fp3d_spell_mode::select_shortcut( i ) ) {
                    mutation.reset();
                    break;
                }
                std::ostringstream request;
                JsonOut out( request );
                out.start_object();
                out.member( "sequence", ++action_sequence );
                out.member( "slot", i );
                out.end_object();
                send_message( connection, fp3d_net::kind::interact, request.str() );
                break;
            }
        }
    }
    if( keyboard_ready ) {
        const int stairs = static_cast<int>( standard_pressed( ACTION_MOVE_UP ) ) -
                           static_cast<int>( standard_pressed( ACTION_MOVE_DOWN ) );
        if( stairs && dashboard.controls ) {
            if( !work ) {
                if( const auto row = dashboard.flight_row( stairs > 0 ) ) {
                    dashboard_press.reset();
                    send_dashboard( connection, *row );
                }
            }
        } else if( stairs ) {
            std::ostringstream request;
            JsonOut out( request );
            out.start_object();
            out.member( "sequence", ++action_sequence );
            out.member( "version", terrain.version );
            out.member( "x", static_cast<int>( std::floor( players.front().x ) ) );
            out.member( "y", static_cast<int>( std::floor( players.front().y ) ) );
            out.member( "token", 0 );
            out.member( "stairs", stairs );
            out.end_object();
            send_message( connection, fp3d_net::kind::interact, request.str() );
        }
    }
    // A tap can begin and end between two command packets. Only a press
    // originating in the world may start a held action.
    const bool pointer_mode = !three_d || fp3d_compositor::overhead();
    // The readout itself may appear under the pointer. Keep observing the
    // same tile across frames, but never activate it through the readout.
    const bool keyboard_world_input = classic || !pointer_mode;
    const bool observe_input = !weapon_mode::wheel_open && !menu && !target && !chat::typing() && !talking &&
                               now >= inventory_deadline && !ImGui::GetIO().WantTextInput &&
                               ( keyboard_world_input || ( ImGui::IsMousePosValid() &&
                                 ImGui::IsWindowHovered() && !hud_hit( mouse.x, mouse.y, false ) ) );
    const bool world_input = observe_input &&
                             ( ( keyboard_world_input && !fp3d_hud::displayed_work_offer ) ||
                               !hud_hit( mouse.x, mouse.y ) );
    std::optional<tripoint_abs_ms> observed;
    std::uint64_t observed_entity = 0;
    std::optional<tripoint_abs_ms> actor_position;
    std::uint64_t inspected_entity = 0;
    std::optional<fp3d_targeting::target> hover_target;
    if( observe_input && !death_tick ) {
        if( three_d ) {
            hover_target = pointer_mode ? fp3d_compositor::overhead_context_target() :
                           fp3d_compositor::interaction_target();
            if( hover_target && hover_target->creature_entity_id ) {
                actor_position = hover_target->position;
                inspected_entity = hover_target->creature_entity_id;
            }
            if( hover_target && ( !hover_target->creature_entity_id ||
                                ( creatures.count( inspected_entity ) && creatures.at( inspected_entity ).outfit ) ||
                                ( !pointer_mode &&
                        !assist_for( hover_target->creature_entity_id ) ) ) ) {
                observed = hover_target->position;
                observed_entity = hover_target->creature_entity_id;
            }
        } else if( classic && look_pressed ) {
            // Classic X observes the tile nearest the player in the 2D peer
            // view, matching the shared realtime keyboard path.
            const int px = static_cast<int>( std::floor( players.front().x ) );
            const int py = static_cast<int>( std::floor( players.front().y ) );
            observed = tripoint_abs_ms( px, py, terrain.z );
        } else if( classic ) {
            // In original UI mode E follows the native nearby interaction
            // convention. Do not require the mouse to be moved over an item.
            const int px = static_cast<int>( std::floor( players.front().x ) );
            const int py = static_cast<int>( std::floor( players.front().y ) );
            for( int radius = 0; radius <= 1 && !observed; ++radius ) {
                for( int dy = -radius; dy <= radius && !observed; ++dy ) {
                    for( int dx = -radius; dx <= radius; ++dx ) {
                        if( std::max( std::abs( dx ), std::abs( dy ) ) != radius ) {
                            continue;
                        }
                        const auto it = terrain.cells.find( { px + dx, py + dy } );
                        if( it == terrain.cells.end() || it->second.remembered ) {
                            continue;
                        }
                        const auto &cell = it->second;
                        if( cell.token || cell.cargo || cell.door || cell.offers_vault() || offers_site_menu( cell ) ||
                            offers_empty_storage( cell ) || offers_terminal_or_water( cell ) ||
                            cell.offers_stairs( 1 ) ||
                            cell.offers_stairs( -1 ) || realtime::pipe_direction( cell.first ) ||
                            !cell.writing.empty() ) {
                            observed = tripoint_abs_ms( px + dx, py + dy, terrain.z );
                            break;
                        }
                    }
                }
            }
        } else {
            observed = tripoint_abs_ms( grid_x.pick( mouse.x ), grid_y.pick( mouse.y ), terrain.z );
        }
    }
    // An NPC's head may be over another tile. Match the drawn sprite for
    // the context menu as well as for attack and ranged targeting.
    if( !three_d && click && pointed_actor && !assist_menu ) {
        const auto it = creatures.find( pointed_actor );
        if( it != creatures.end() && it->second.outfit && !it->second.actor_only &&
            creature_sprite_visible( it->second ) ) {
            const int x = static_cast<int>( std::floor( it->second.x ) );
            const int y = static_cast<int>( std::floor( it->second.y ) );
            select_tile( x, y, terrain.cells.at( { x, y } ), mouse.x, mouse.y, pointed_actor );
        }
    }
    // Route E only after the current frame's pick is available. The HUD
    // buttons and Q still address the dashboard regardless of the reticle.
    const bool aimed_door = hover_target && fp3d_interaction::vehicle_door_hit( *hover_target );
    const bool dashboard_door = aimed_door && dashboard.vehicle_id &&
                                 hover_target->vehicle_entity_id == dashboard.vehicle_id;
    const auto dashboard_e = dashboard_press.update( dashboard, dashboard_camera,
                             keyboard_ready && !work && !death_tick && !menu && !target &&
                             !talking && !chat::typing() && !ImGui::GetIO().WantTextInput &&
                             button_time >= inventory_deadline && !dashboard_door && !held_tile,
                             press_e, interact_held, release_e, button_time,
                             std::chrono::milliseconds( fp3d_input::world_gestures().hold_delay() ) );
    if( dashboard_e == dashboard_interact_press::result::control ) {
        send_dashboard( connection, -1 );
    } else if( dashboard_e == dashboard_interact_press::result::devices ) {
        const auto at = ImGui::IsMousePosValid() ? mouse : vp->GetCenter();
        open_dashboard_menu( *this, point( at.x, at.y ), false, true );
    }
    inspect_tile( actor_position ? actor_position : observed, !pointer_mode && !work &&
                  ( !dashboard.vehicle_id || dashboard_door ), inspected_entity,
                  hover_target ? &*hover_target : nullptr );
    if( const auto request = look_request(); !request.empty() ) {
        send_message( connection, fp3d_net::kind::inventory, request );
    }
    if( !menu && !dashboard.vehicle_id && now >= inventory_deadline &&
        ( key_pressed( "FP3D_ACTIONS" ) || ( classic && standard_pressed( ACTION_ACTIONMENU ) ) ) ) {
        // Q is a player-action shortcut, not an action on the tile under the cursor.
        suspend_local_input( connection );
        open_quick_actions();
        return;
    }
    const bool use_input = world_input && keyboard_ready && !dashboard.vehicle_id && !work;
    if( quick_spell && use_input && press_e ) {
        const auto pos = actor_position ? actor_position : observed;
        if( pos && pos->z() == terrain.z ) {
            const auto anchor = pointer_mode ? mouse : center;
            target = action_target{ pos->x(), pos->y(), static_cast<int>( anchor.x ),
                                    static_cast<int>( anchor.y ), 0, 0, terrain.version, false,
                                    0, false, false, inspected_entity };
            collect_aimed_spells( *target );
            if( open_spell_list( *quick_spell == panel_action::recast ) ) {
                quick_spell.reset();
                held_tile.reset();
                return;
            }
            target.reset();
        }
        log_event( hud, fp3d_ui::text( "No matching spell for that target. X cancels.",
                                     "该目标没有适用法术，按 X 取消。" ), c_yellow );
        return;
    }
    if( quick_grab && use_input && press_e ) {
        const auto &self = players.front();
        const tripoint_abs_ms feet( static_cast<int>( std::floor( self.x ) ),
                                   static_cast<int>( std::floor( self.y ) ), self.z );
        const auto cell = observed ? terrain.cells.find( { observed->x(), observed->y() } ) :
                          terrain.cells.end();
        if( observed && square_dist( *observed, feet ) == 1 && cell != terrain.cells.end() &&
            !cell->second.remembered && offers_grab( cell->second ) ) {
            std::ostringstream request;
            JsonOut out( request );
            out.start_object();
            out.member( "sequence", ++action_sequence );
            out.member( "version", terrain.version );
            out.member( "x", observed->x() );
            out.member( "y", observed->y() );
            out.member( "token", 0 );
            out.member( "grab", true );
            out.end_object();
            if( send_message( connection, fp3d_net::kind::interact, request.str() ) ) {
                quick_grab = false;
            }
        } else {
            log_event( hud, fp3d_ui::text( "No movable furniture or cart within reach.",
                               "触及范围内没有可移动的家具或手推车。" ), c_yellow );
        }
        return;
    }
    const bool tile_input = use_input || ( dashboard_door && world_input && keyboard_ready && !work );
    if( !tile_input || pointer_mode || ( !interact_held && !release_e ) ) {
        held_tile.reset();
    }
    if( tile_input && ( press_e || held_tile ) ) {
        const auto &self = players.front();
        // Use the host's current footing, even if the view ray hits a wall.
        const tripoint_abs_ms landing( static_cast<int>( std::floor( self.x ) ),
                                       static_cast<int>( std::floor( self.y ) ), terrain.z );
        const auto stair = terrain.cells.find( { landing.x(), landing.y() } );
        const bool climb_back = !aimed_door && stair != terrain.cells.end() && stair->second.climb_back &&
                                stair->second.offers_stairs( 1 );
        if( climb_back && !observed ) {
            observed = landing;
        }
        const auto use = [&]( int x, int y ) {
            if( climb_back ) {
                x = landing.x();
                y = landing.y();
            }
            if( !climb_back && observed_entity ) {
                request_dialogue( connection, observed_entity );
                return true;
            }
            for( const auto &[id, actor] : creatures ) {
                if( !climb_back && actor.can_talk && actor.z == terrain.z && std::floor( actor.x ) == x &&
                    std::floor( actor.y ) == y && ( !three_d || !hover_target ) ) {
                    request_dialogue( connection, id );
                    return true;
                }
            }
            const auto it = terrain.cells.find( { x, y } );
            if( it == terrain.cells.end() || it->second.remembered ) {
                return false;
            }
            const auto &cell = it->second;
            if( aimed_door && ( cell.door < 3 || cell.sprite_vehicle != hover_target->vehicle_entity_id ) ) {
                return false;
            }
            const bool near = std::abs( x - std::floor( self.x ) ) <= 1 &&
                              std::abs( y - std::floor( self.y ) ) <= 1;
            if( !cell.writing.empty() && !cell.door && !cell.offers_stairs( 1 ) &&
                !cell.offers_stairs( -1 ) && !realtime::pipe_direction( cell.first ) ) {
                const auto anchor = pointer_mode ? mouse : center;
                return open_writing( { x, y, static_cast<int>( anchor.x ), static_cast<int>( anchor.y ),
                                       0, 0, terrain.version, false, 0, !near } );
            }
            if( !near && ( ( cell.door < 3 && ( cell.chassis || !cell.vehicle.empty() ) ) ||
                           ( self.flags & ( peer_pose::hauling | peer_pose::driving | peer_pose::passenger ) ) ) ) {
                return false;
            }
            const bool up = !aimed_door && cell.offers_stairs( 1 );
            const bool down = !aimed_door && cell.offers_stairs( -1 );
            if( ( up && down ) || ( !aimed_door && realtime::pipe_direction( cell.first ) ) ||
                ( !aimed_door && near && cell.offers_vault() ) ||
                ( near && !up && !down && !cell.door && !cell.token && !cell.cargo && offers_site_menu( cell ) ) ) {
                const auto anchor = pointer_mode ? mouse : center;
                select_tile( x, y, cell, anchor.x, anchor.y );
                if( target ) {
                    target->wheel = !pointer_mode;
                }
                return true;
            }
            if( !up && !down && !cell.door ) {
                if( near && ( offers_terminal_or_water( cell ) || offers_empty_storage( cell ) ||
                    ( ( classic || !pointer_mode ) && ( cell.token || cell.cargo ) ) ) ) {
                    pending_pickup = 0;
                    send_message( connection, fp3d_net::kind::inventory,
                                  browse_request( tripoint_abs_ms( x, y, terrain.z ) ) );
                    inventory_deadline = now + std::chrono::seconds( 2 );
                    return true;
                }
                return false;
            }
            std::ostringstream request;
            JsonOut out( request );
            out.start_object();
            out.member( "sequence", ++action_sequence );
            out.member( "version", terrain.version );
            out.member( "x", x );
            out.member( "y", y );
            out.member( "token", 0 );
            if( up || down ) {
                out.member( "stairs", up ? 1 : -1 );
            } else if( cell.door >= 3 ) {
                out.member( "hatch", cell.door );
                if( !near ) {
                    out.member( "approach_vehicle", true );
                }
            } else if( !near ) {
                out.member( "approach_door", cell.door );
            }
            out.end_object();
            send_message( connection, fp3d_net::kind::interact, request.str() );
            return true;
        };
        if( three_d ) {
            if( !observed || observed->z() != terrain.z ) {
                held_tile.reset();
            } else if( !pointer_mode ) {
                const auto gesture = poll_tile_press( *observed, press_e, release_e, now, observed_entity );
                const auto key = std::make_pair( observed->x(), observed->y() );
                if( gesture == tile_gesture::wheel ) {
                    select_tile( key.first, key.second, terrain.cells.at( key ), center.x, center.y,
                                 observed_entity );
                    if( target ) {
                        target->wheel = true;
                    }
                } else if( gesture == tile_gesture::tap ) {
                    use( key.first, key.second );
                }
            } else {
                const bool handled = use( observed->x(), observed->y() );
                // An adjacent wall can occlude the stair under the avatar in a narrow shaft.
                // Only retry a centre tap, and never replace an actionable hit.
                const int x = static_cast<int>( std::floor( self.x ) );
                const int y = static_cast<int>( std::floor( self.y ) );
                const auto feet = terrain.cells.find( { x, y } );
                const float radius = std::min( vp->Size.x, vp->Size.y ) * 0.01f;
                if( !handled && std::hypot( mouse.x - center.x, mouse.y - center.y ) <= radius &&
                    square_dist( *observed, tripoint_abs_ms( x, y, terrain.z ) ) == 1 &&
                    feet != terrain.cells.end() && !feet->second.remembered && feet->second.vehicle.empty() &&
                    ( feet->second.offers_stairs( 1 ) || feet->second.offers_stairs( -1 ) ||
                      realtime::pipe_direction( feet->second.first ) ) ) {
                    use( x, y );
                }
            }
        } else if( observed ) {
            use( observed->x(), observed->y() );
        }
    }
    if( !world_input || !keyboard_ready || pointer_mode || dashboard.vehicle_id || !interact_held ) {
        held_assist.reset();
    } else {
        const auto hit = fp3d_compositor::interaction_target();
        const auto current = hit ? assist_for( hit->creature_entity_id ) : std::nullopt;
        if( press_e ) {
            held_assist = current;
            assist_started = now;
        }
        if( !current || !held_assist || current->job.entity != held_assist->job.entity ||
            current->job.work != held_assist->job.work || current->stop != held_assist->stop ) {
            held_assist.reset();
        } else if( now - assist_started >=
                   std::chrono::milliseconds( fp3d_input::world_gestures().hold_delay() ) ) {
            assist_menu = held_assist;
            held_assist.reset();
            assist_wheel = true;
            menu = fp3d_quick_menu::create_context( { fp3d_quick_menu::assist_entry( current->stop ) },
                    fp3d_ui::text( "Target Actions", "目标操作" ), fp3d_modern_ui::scale_percent() );
        }
    }
    if( !world_input || assist_wheel ) {
        primary_capture = false;
        pressed_action.reset();
        cycle_mode = false;
        secondary_press.reset();
    }
    if( world_input && key_pressed( "FP3D_FIRE_MODE" ) ) {
        cycle_mode = true;
    }
    const bool tapped = world_input && ImGui::IsMouseClicked( ImGuiMouseButton_Left );
    if( !ImGui::IsMouseDown( ImGuiMouseButton_Left ) ) {
        primary_capture = false;
    }
    const bool pending_click = ( throwing || !reach_weapon.empty() ) && secondary_press && !tapped &&
                               button_time - *secondary_press <= std::chrono::milliseconds( 180 );
    auto &spell_buttons = fp3d_spell_mode::buttons;
    const bool spell_left = ImGui::IsMouseDown( ImGuiMouseButton_Left );
    spell_buttons.sample( tapped, spell_left, chosen_spell && right_down );
    // After the press the cast owns the pointer. A tooltip or HUD element
    // moving under the cursor must not cancel an otherwise uninterrupted hold.
    const bool spell_aim = chosen_spell && ( world_input || held_spell_sequence ) && keyboard_ready &&
                           !weapon_mode::wheel_open &&
                           spell_buttons.aiming( right_down, spell_left, held_spell_sequence != 0 ) &&
                           !ImGui::GetIO().AppFocusLost;
    const bool mutation_aim = mutation && keyboard_ready && world_input;
    const bool aiming = !mutation && !chosen_spell && world_input && aim_range && !pending_click &&
                        ( three_d ? fp3d_compositor::peer_secondary_held() : right_down );
    const bool braced = aiming && !reach_weapon.empty() && keyboard_ready &&
                        !weapon_mode::defensive( hud.weapon_mode ) && now - pose_time < std::chrono::milliseconds( 450 );
    if( braced ) {
        modern_reach::reticle = reach.status == modern_reach::cue::off ? modern_reach::cue::empty : reach.status;
        fp3d_compositor::set_realtime_aim_steadiness( 1.f, true );
    }
    const bool fresh_aim = aiming && now - pose_time < std::chrono::milliseconds( 450 );
    if( spell_aim || mutation_aim ) {
        fp3d_compositor::set_realtime_aim_steadiness( 1.f, true );
    }
    const int radius = mutation_aim ? mutation->range : spell_aim ?
                       ( chosen_spell->automatic && !realtime::script_aim( chosen_spell->id ) ? 0 : chosen_spell->range ) :
                       visible_aim_range( fresh_aim, pointer_mode, braced );
    displayed_aim_range = radius;
    displayed_square_spell = ( ( spell_aim || mutation_aim ) && !terrain.circular_spell_range ) ||
                             ( spell_aim && realtime::adjacent_script_aim( chosen_spell->id ) );
    if( !three_d && radius > 0 ) {
        for( int i = 0; i < 128; i += 2 ) {
            const auto a = fp3d_realtime_range::point_at( radius * size, i, 128, displayed_square_spell );
            const auto b = fp3d_realtime_range::point_at( radius * size, i + 1, 128, displayed_square_spell );
            list->AddLine( ImVec2( center.x + a.x, center.y + a.y ),
                           ImVec2( center.x + b.x, center.y + b.y ), IM_COL32( 236, 187, 93, 180 ) );
        }
    }
    modern_throw::preview_range = throwing && aiming && !pointer_mode ? aim_range : 0;
    aim_anchor.reset();
    if( spell_aim || radius > 0 || ( fresh_aim && steadiness ) ) {
        aim_anchor = pointer_mode ? std::make_pair( mouse.x, mouse.y ) :
                     std::make_pair( center.x, center.y );
    }
    const auto origin = spell_origin( players.front() );
    auto pos = actor_position ? actor_position : observed;
    if( chosen_spell && !spell_aim ) {
        chosen_spell->locked_monster = 0;
    }
    fp3d_spell_mode::sample_layer( spell_aim, terrain.z );
    if( spell_aim && chosen_spell->locked_monster ) {
        inspected_entity = chosen_spell->locked_monster;
        const auto it = creatures.find( inspected_entity );
        if( it == creatures.end() || it->second.outfit || it->second.z != terrain.z ) {
            pos.reset();
            chosen_spell->locked_monster = 0;
        } else {
            pos = tripoint_abs_ms( static_cast<int>( std::floor( it->second.x ) ),
                                   static_cast<int>( std::floor( it->second.y ) ), it->second.z );
        }
    } else if( held_spell_sequence ) {
        // A cast keeps its original target even if the pointer crosses the caster.
        pos = held_spell_target.value_or( origin );
    } else if( spell_aim && three_d && chosen_spell->layer_aim ) {
        pos = fp3d_compositor::spell_floor_target( chosen_spell->range );
        inspected_entity = 0;
    } else if( ( spell_aim || mutation_aim ) && !pointer_mode ) {
        pos = fp3d_compositor::firing_target( mutation_aim ? mutation->range : chosen_spell->range );
        if( pos != actor_position ) {
            inspected_entity = 0;
        }
    } else if( ( spell_aim || mutation_aim ) && three_d && !actor_position ) {
        // An overhead floor hit need not provide an interaction prompt.
        pos = fp3d_compositor::pointer_tile();
        inspected_entity = 0;
    } else if( ( spell_aim || mutation_aim ) && !three_d && pointed_actor && creatures.count( pointed_actor ) ) {
        const auto &actor = creatures.at( pointed_actor );
        pos = tripoint_abs_ms( static_cast<int>( std::floor( actor.x ) ),
                               static_cast<int>( std::floor( actor.y ) ), actor.z );
        inspected_entity = pointed_actor;
    }
    if( spell_aim && chosen_spell->layer_aim && pos && !held_spell_sequence ) {
        pos->z() = terrain.z + chosen_spell->layer;
        if( chosen_spell->layer ) {
            inspected_entity = 0;
        }
    }
    const std::string id = spell_aim ? chosen_spell->id : std::string();
    const bool wand = spell_aim && !chosen_spell->wand.empty();
    const auto aim = spell_aim ? resolve_spell_aim( *this, *chosen_spell, pos, inspected_entity ) :
                     spell_aim_result{};
    const bool self = aim.self;
    const bool valid_target = aim.valid;
    const auto script_tile = pos;
    if( self ) {
        pos = origin;
    }
    // resolve_spell_aim already checked the live self offer. Purely personal
    // buffs have no footprint. Random and centered spells use the player's tile.
    const bool show_center = self && ( terrain.aimed_spells.count( id ) ||
                                       !realtime::peer_personal_spell( spell( spell_id( id ) ) ) );
    const bool script = self && realtime::script_aim( id );
    const auto aim_tile = script ? script_tile : pos;
    if( spell_aim && ( !self || show_center || script ) && aim_tile && aim_tile->z() == terrain.z &&
        ( valid_target || held_spell_sequence ) ) {
        const auto request = preview_request( id, *aim_tile );
        if( !request.empty() ) {
            send_message( connection, fp3d_net::kind::inventory, request );
        }
        preview_visible = true;
    } else {
        preview_target.reset();
        spell_overlay.reset();
        if( spell_aim && ( !self || script ) && aim_tile && aim_tile->z() == terrain.z ) {
            preview_owner = players.front().id;
            preview_origin = origin;
            preview_id = id;
            preview_wand = chosen_spell->wand;
            spell_overlay = fp3d_spell_mode::preview{ *aim_tile, false, false, {} };
            preview_expiry = now + std::chrono::milliseconds( 450 );
            preview_visible = true;
        }
    }
    if( const auto *area = three_d ? nullptr : visible_spell_overlay() ) {
        fp3d_realtime_range::draw_spell_map( *list, *area, size, screen );
    }
    std::optional<pointer_action> live;
    if( mutation ) {
        primary_capture = false;
        if( mutation_aim && tapped && !pressed_action ) {
            const bool in_range = pos && *pos != origin && pos->z() == origin.z() &&
                                  ( terrain.circular_spell_range ?
                                    static_cast<int>( trig_dist( origin.raw(), pos->raw() ) ) :
                                    square_dist( origin, *pos ) ) <= mutation->range;
            if( in_range ) {
                pointer_action shot;
                shot.ranged_mutation = mutation->id.str();
                shot.aim = *pos;
                shot.bearing = std::atan2( pos->x() + .5 - players.front().x,
                                          players.front().y - pos->y() - .5 ) * 57.295779513;
                pressed_action = shot;
            } else {
                log_event( hud, fp3d_ui::text( "Choose a target within range.", "请选择射程内的目标。" ), c_yellow );
            }
        }
    } else if( spell_buttons.casting || spell_aim ) {
        primary_capture = false;
        pressed_action.reset();
        if( !spell_aim ) {
            release_spell( connection );
        } else if( held_spell_sequence && now >= next_spell_hold ) {
            send_message( connection, fp3d_net::kind::interact,
                          R"({"hold_spell":)" + std::to_string( held_spell_sequence ) +
                          R"(,"sequence":)" + std::to_string( ++action_sequence ) + "}" );
            next_spell_hold = now + std::chrono::milliseconds( 150 );
        } else if( tapped && world_input && keyboard_ready && !work && !held_spell_sequence ) {
            const bool acquired = valid_target && aim.entity && creatures.count( aim.entity ) &&
                                  !creatures.at( aim.entity ).outfit && chosen_spell->lock_on_press( aim.entity );
            if( !acquired && valid_target &&
                ( chosen_spell->instant() || ImGui::IsMouseDown( ImGuiMouseButton_Left ) ) ) {
                std::ostringstream request;
                JsonOut out( request );
                out.start_object();
                out.member( "sequence", ++action_sequence );
                out.member( "version", terrain.version );
                out.member( "x", pos->x() );
                out.member( "y", pos->y() );
                out.member( "token", 0 );
                if( !self && !aim.entity && chosen_spell->layer_aim ) {
                    out.member( "ground_z", pos->z() );
                }
                out.member( "held_spell", !chosen_spell->instant() );
                if( wand ) {
                    out.member( "wand", chosen_spell->wand );
                }
                if( self && realtime::script_aim( id ) && script_tile ) {
                    out.member( "aim_x", script_tile->x() );
                    out.member( "aim_y", script_tile->y() );
                }
                out.member( self ? "self_spell" : aim.entity ? "aimed_spell" : "ground_spell", id );
                if( aim.entity ) {
                    out.member( "spell_entity", aim.entity );
                    if( chosen_spell->locked_monster == aim.entity ) {
                        out.member( "monster_lock", true );
                    }
                }
                out.end_object();
                if( send_message( connection, fp3d_net::kind::interact, request.str() ) ) {
                    held_spell_sequence = chosen_spell->instant() ? 0 : action_sequence;
                    held_spell_target = aim_tile;
                    next_spell_hold = now + std::chrono::milliseconds( 150 );
                }
            } else if( !valid_target ) {
                log_event( hud, fp3d_ui::text( "Invalid spell target or out of range.",
                                               "法术目标无效、受阻或超出射程。" ), c_yellow );
            }
        }
    } else if( weapon_mode::defensive( hud.weapon_mode ) ) {
        // A raised weapon has no aim point. Keep sending the hold even when
        // the pointer leaves the map, and send a release on loss of focus.
        pressed_action.reset();
        primary_capture = ( tapped || primary_capture ) && keyboard_ready &&
                          !weapon_mode::wheel_open && ImGui::IsMouseDown( ImGuiMouseButton_Left );
        if( primary_capture ) {
            live = pointer_action{};
        }
    } else if( tapped || primary_capture || aiming ) {
        const auto &origin = display.front();
        pointer_action sample;
        sample.thrust = braced;
        if( !pointer_mode ) {
            sample.bearing = std::remainder( fp3d_compositor::movement_heading(), 360.f );
            if( braced ) {
                if( hover_target && hover_target->type == fp3d_targeting::kind::creature &&
                    hover_target->position.z() == origin.z ) {
                    sample.bearing = modern_reach::bearing( *hover_target, origin.x, origin.y );
                } else {
                    sample.pitch = fp3d_compositor::aim_camera_pitch();
                }
            } else if( aiming && reach_weapon.empty() ) {
                sample.aim = fp3d_compositor::firing_target( aim_range );
                sample.pitch = fp3d_compositor::aim_camera_pitch();
            }
            if( !aiming && !braced && hover_target && hover_target->creature_entity_id ) {
                const auto person = creatures.find( hover_target->creature_entity_id );
                if( person != creatures.end() && person->second.outfit ) {
                    sample.melee_target = person->first;
                    sample.bearing = std::atan2( person->second.x - origin.x,
                                                origin.y - person->second.y ) * 57.295779513;
                }
            }
            if( braced || !aiming || ( sample.aim && sample.aim->z() == origin.z ) ) {
                live = sample;
            }
        } else {
            const auto point_at = [&]( int x, int y ) {
                sample.bearing = std::atan2( x + .5 - origin.x, origin.y - y - .5 ) * 57.295779513;
                if( braced && !three_d ) {
                    sample.bearing = std::atan2( mouse.x - center.x, center.y - mouse.y ) * 57.295779513;
                } else if( aiming && !braced ) {
                    sample.aim = tripoint_abs_ms( x, y, origin.z );
                }
                live = sample;
            };
            if( three_d ) {
                if( const auto hit = fp3d_compositor::interaction_target(); hit &&
                    hit->position.z() == origin.z && fp3d_compositor::overhead_tile_visible( hit->position ) ) {
                    pointed_actor = hit->creature_entity_id;
                }
            }
            const auto actor = creatures.find( pointed_actor );
            if( actor != creatures.end() && actor->second.z == origin.z ) {
                // A tall sprite can extend into the next row. Use its actual
                // position, not the floor behind the cursor or the tile centre.
                const auto &who = actor->second;
                sample.bearing = std::atan2( who.x - origin.x, origin.y - who.y ) * 57.295779513;
                if( aiming && !braced ) {
                    sample.aim = tripoint_abs_ms( static_cast<int>( std::floor( who.x ) ),
                                                 static_cast<int>( std::floor( who.y ) ), origin.z );
                } else if( !braced ) {
                    sample.melee_target = pointed_actor;
                }
                live = sample;
            } else if( three_d ) {
                if( const auto tile = fp3d_compositor::pointer_tile(); tile && tile->z() == origin.z ) {
                    point_at( tile->x(), tile->y() );
                }
            } else {
                const int x = grid_x.pick( mouse.x );
                const int y = grid_y.pick( mouse.y );
                if( terrain.cells.count( { x, y } ) ) {
                    point_at( x, y );
                }
            }
        }
        if( live && live->melee_target ) {
            const auto person = creatures.find( live->melee_target );
            if( person != creatures.end() && person->second.outfit && !npc_enemy( person->second ) ) {
                const auto &who = person->second;
                const int x = static_cast<int>( std::floor( who.x ) );
                const int y = static_cast<int>( std::floor( who.y ) );
                if( tapped && !who.actor_only && creature_sprite_visible( who ) && !work && !target && !menu ) {
                    const auto anchor = pointer_mode ? mouse : center;
                    select_tile( x, y, terrain.cells.at( { x, y } ), anchor.x, anchor.y, person->first );
                    menu = confirm_npc_attack( who, point( anchor.x, anchor.y ) );
                }
                live.reset();
                primary_capture = false;
            }
        }
        if( tapped && live ) {
            pressed_action = live;
            primary_capture = ImGui::IsMouseDown( ImGuiMouseButton_Left );
        }
    }
    if( const auto id = std::exchange( confirmed_npc_attack, 0 ) ) {
        primary_capture = false;
        live.reset();
        pressed_action.reset();
        const auto it = creatures.find( id );
        if( !work && !death_tick && !menu && !target && !players.empty() && it != creatures.end() &&
            it->second.outfit && !it->second.actor_only && creature_sprite_visible( it->second ) ) {
            auto &strike = pressed_action.emplace();
            strike.melee_target = id;
            strike.bearing = std::atan2( it->second.x - players.front().x,
                                         players.front().y - it->second.y ) * 57.295779513;
        }
    }
    {
        using stance = realtime::movement_stance;
        const auto toggle = [&]( stance next ) {
            const int requested = static_cast<int>( next );
            preferred_stance = preferred_stance == requested ? 0 : requested;
        };
        if( classic ? standard_pressed( ACTION_TOGGLE_RUN ) :
            key_pressed( camera_relative ? "FP3D_RUN" : "MODERN_2D_RUN" ).has_value() ) {
            toggle( stance::run );
        } else if( classic ? standard_pressed( ACTION_TOGGLE_CROUCH ) : key_pressed( "FP3D_CROUCH" ).has_value() ) {
            toggle( stance::crouch );
        } else if( classic ? standard_pressed( ACTION_TOGGLE_PRONE ) : key_pressed( "FP3D_PRONE" ).has_value() ) {
            toggle( stance::prone );
        }
        const double camera = three_d ? std::remainder( fp3d_compositor::heading(), 360.f ) : 0.;
        // Include the round trip between G and the host's pickup list. Sample
        // during the panel too, so held navigation keys cannot leak on close.
        const bool capturing = classic && ( pickup_request || inventory || menu );
        auto motion = keyboard_ready || capturing ?
                      movement_keys.sample( controls, camera, preferred_stance == static_cast<int>( stance::run ),
                                            capturing ) : realtime::movement_intent{};
        if( !keyboard_ready ) {
            motion = {};
        }
        const int dx = motion.x;
        const int dy = motion.y;
        if( dx || dy ) {
            release_spell( connection );
        }
        const int requested_stance = motion.stance == stance::crouch ? static_cast<int>( stance::crouch ) :
                                     preferred_stance;
        const bool brake = motion.brake && ( players.front().flags & peer_pose::driving );
        const bool auto_melee = get_option<bool>( "FP3D_REALTIME_AUTO_ATTACK" ) && keyboard_ready &&
                                !menu && !inventory && !work && !mutation && !chosen_spell &&
                                !weapon_mode::wheel_open && !interact_held && !primary_capture &&
                                !live && !pressed_action && !ImGui::IsMouseDown( ImGuiMouseButton_Right );
        const fp3d_net::held_motion held{ 0, 0, dx, dy, requested_stance, brake, camera, auto_melee };
        const bool primary = primary_capture && live.has_value();
        const bool targeting = live.has_value();
        const peer_sight sight = !get_option<bool>( "REALTIME_DIRECTIONAL_VISION" ) ? peer_sight::all :
                                 !three_d ? peer_sight::planar :
                                 fp3d_compositor::overhead() ? peer_sight::overhead : peer_sight::camera;
        const bool sight_changed = sent_sight != sight;
        const bool assist_changed = auto_melee != ( last_held && last_held->auto_melee );
        const bool discrete_input = cycle_mode || pressed_action.has_value() || sight_changed || assist_changed;
        sampled.reset();
        // Never let a later UDP sequence invalidate a reliable edge still in flight.
        // Fast UDP packets in this protocol carry walk/run only. Use the existing
        // command representation for crouch/prone, including with hybrid LAN.
        if( requested_stance <= static_cast<int>( stance::run ) && !discrete_input &&
            !live && !primary_capture && !death_tick && !sent_primary && !sent_targeting ) {
            sampled = held;
            sampled_at = now;
            if( flush_motion( connection ) ) {
                return;
            }
        }
        // Rate-limit repeats, never a new press, release, direction or stance.
        if( !discrete_input && !input_changed( held, primary, targeting ) && now < next_input ) {
            return;
        }
        std::ostringstream buffer;
        JsonOut out( buffer );
        out.start_object();
        out.member( "sequence", ++sequence );
        out.member( "tick", tick );
        out.member( "version", version );
        out.member( "x", dx );
        out.member( "y", dy );
        out.member( "stance", requested_stance );
        if( brake ) {
            out.member( "brake", true );
        }
        out.member( "camera", camera );
        if( sight_changed ) {
            out.member( "sight", static_cast<int>( sight ) );
        }
        if( cycle_mode ) {
            out.member( "cycle_mode", true );
        }
        if( auto_melee ) {
            out.member( "auto_melee", true );
        }
        const auto &action = pressed_action ? pressed_action : live;
        if( action ) {
            out.member( "primary" );
            out.start_array();
            out.write( action->bearing );
            out.write( pressed_action.has_value() );
            out.write( primary );
            out.end_array();
            if( action->thrust ) {
                out.member( "thrust", true );
                if( action->pitch ) {
                    out.member( "thrust_pitch", *action->pitch );
                }
            }
            if( action->melee_target ) {
                out.member( "melee_target", action->melee_target );
            }
            if( !action->ranged_mutation.empty() ) {
                out.member( "ranged_mutation", action->ranged_mutation );
            }
            if( action->aim ) {
                out.member( "aim" );
                out.start_array();
                out.write( action->aim->x() );
                out.write( action->aim->y() );
                out.write( action->aim->z() );
                if( action->pitch ) {
                    out.write( *action->pitch );
                }
                out.end_array();
            }
        }
        out.member( "heading", std::remainder( std::atan2( dy, dx ) * 57.295779513 + camera, 360. ) );
        out.end_object();
        if( send_message( connection, discrete_input ? fp3d_net::kind::command :
                          fp3d_net::kind::movement_sample, buffer.str() ) ) {
            sent_sight = sight;
            if( discrete_input || action || sent_primary || sent_targeting ) {
                reliable_barrier = sequence;
            }
            last_held = held;
            sent_primary = primary;
            sent_targeting = targeting;
            last_input_sent = now;
            next_input = now + std::chrono::milliseconds( 40 );
            cycle_mode = false;
            if( pressed_action && !pressed_action->ranged_mutation.empty() ) {
                mutation.reset();
            }
            pressed_action.reset();
            preview.input( dx, dy, camera, sequence );
        } else {
            preview = {};
        }
    }
}
}
