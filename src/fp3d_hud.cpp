#include "fp3d_ui_language.h"
#include "fp3d_hud.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include <cmath>
#include "activity_actor_definitions.h"
#include "activity_type.h"
#include "avatar.h"
#include "bodypart.h"
#include "catacharset.h"
#include "construction.h"
#include "creature_tracker.h"
#include "fp3d_inventory.h"
#include "fp3d_input.h"
#include "fp3d_map.h"
#include "fp3d_snapshot.h"
#include "fp3d_targeting.h"
#include "item.h"
#include "item_location.h"
#include "lightmap.h"
#include "calendar.h"
#include "display.h"
#include "debug.h"
#include "game.h"
#include "messages.h"
#include "mission.h"
#include "map.h"
#include "monster.h"
#include "npc.h"
#include "vehicle.h"
#include "veh_type.h"
#include "vpart_position.h"
#include "omdata.h"
#include "output.h"
#include "overmapbuffer.h"
#include "string_formatter.h"
#include "submap.h"
#include "timed_event.h"
#include "weather.h"
#include "translations.h"
#include "units_utility.h"
#include "vpart_range.h"
namespace fp3d_hud
{
namespace
{
bool show_navigation = true;
const json_character_flag flag_pain_immune( "PAIN_IMMUNE" );
}

bool is_waiting( const avatar &you )
{
    const auto &id = you.activity.id().str();
    return id == "ACT_WAIT" || id == "ACT_WAIT_WEATHER" || id == "ACT_WAIT_STAMINA" ||
           id == "ACT_WAIT_NPC";
}

std::optional<activity_view> activity_status( const avatar &you, map &here )
{
    static const efftype_id sleeping( "sleep" );
    if( you.has_effect( sleeping ) ) {
        return activity_view{ _( "Sleeping" ), "rollmat", std::nullopt, {}, false };
    }
    const player_activity &act = you.activity;
    if( !act || ( act.moves_left <= 0 && act.id()->based_on() != based_on_type::NEITHER ) ) {
        return std::nullopt;
    }
    const auto &id = act.id().str();
    const auto message = id == "ACT_READ" && act.targets.empty() ?
                         std::optional<std::string>( act.get_verb().translated() ) :
                         act.get_progress_message( you );
    if( !message ) { return std::nullopt; }
    activity_view result{ *message, "wristwatch", std::nullopt, {},
                          act.is_interruptible() && act.is_interruptible_with_kb() };
    const auto counter_progress = [&]( int counter ) {
        result.progress = std::clamp( counter / 10000000.0f, 0.f, 1.f );
    };
    if( id == "ACT_CRAFT" ) {
        result.icon = "hammer";
        if( !act.targets.empty() && act.targets.front() ) {
            counter_progress( act.targets.front()->item_counter );
        }
    } else if( id == "ACT_DISASSEMBLE" ) {
        result.icon = "screwdriver";
        const auto *actor = dynamic_cast<const disassemble_activity_actor *>( act.get_actor() );
        if( actor && actor->target ) { counter_progress( actor->target->item_counter ); }
    } else if( id == "ACT_BUILD" ) {
        result.icon = "hammer";
        const auto p = here.get_bub( act.placement );
        if( here.inbounds( p ) ) {
            if( const partial_con *partial = here.partial_con_at( p ) ) {
                counter_progress( partial->counter );
            }
        }
    } else if( id != "ACT_TRY_SLEEP" && id != "ACT_WAIT_WEATHER" && id != "ACT_WAIT_STAMINA" &&
               id != "ACT_WAIT_NPC" && act.id()->based_on() != based_on_type::NEITHER &&
               act.moves_total > 0 && act.moves_total < calendar::INDEFINITELY_LONG ) {
        result.progress = std::clamp( 1.f - act.moves_left / static_cast<float>( act.moves_total ), 0.f, 1.f );
        const float moves_per_turn = act.id()->based_on() == based_on_type::TIME ? 100.f : you.get_speed();
        const float rate = moves_per_turn * you.exertion_adjusted_move_multiplier( act.exertion_level() );
        if( rate >= 1.f ) {
            const auto turns = static_cast<int>( std::ceil( act.moves_left / rate ) );
            result.remaining = to_string_clipped( time_duration::from_turns( turns ) );
        }
    }
    if( id == "ACT_READ" ) {
        result.icon = !act.targets.empty() && act.targets.front() ?
                      act.targets.front()->typeId().str() : "manual_mechanics";
    } else if( id == "ACT_TRY_SLEEP" ) {
        result.icon = "rollmat";
    } else if( id == "ACT_RELOAD" ) {
        result.icon = "9mm";
    } else if( id == "ACT_FIRSTAID" ) {
        result.icon = "bandages";
    } else if( id.compare( 0, 11, "ACT_BUTCHER" ) == 0 ) {
        result.icon = "knife_butcher";
    }
    return result;
}

std::optional<vehicle_view> vehicle_status( const avatar &you, map &here )
{
    const vehicle *car = fp3d_input::vehicle_controls_at( you, here );
    if( !car ) { return std::nullopt; }
    return vehicle_status( you, here, *car );
}

vehicle_view vehicle_status( const avatar &you, map &here, const vehicle &vehicle_data )
{
    const vehicle *car = &vehicle_data;
    vehicle_view result;
    result.name = car->name;
    result.controlling = you.controlling_vehicle && car->player_in_control( here, you );
    const auto velocity = []( int speed ) {
        return string_format( "%d %s", static_cast<int>( convert_velocity( speed, VU_VEHICLE ) ),
                              velocity_units( VU_VEHICLE ) );
    };
    result.speed = velocity( car->velocity );
    result.cruise = velocity( car->cruise_velocity );
    const auto max_speed = car->max_velocity( here, false );
    result.speed_fraction = max_speed > 0 ?
                            std::clamp( std::abs( car->velocity ) / static_cast<float>( max_speed ), 0.f, 1.f ) : 0.f;

    if( !car->engines.empty() ) {
        result.status.push_back( car->engine_on ? _( fp3d_ui::text( "Engine running", "发动机运行" ) ) : _( fp3d_ui::text( "Engine stopped", "发动机停止" ) ) );
    }
    static const itype_id battery( "battery" );
    std::set<itype_id> fuels;
    for( const int index : car->engines ) {
        const auto &engine = car->part( index );
        if( !engine.removed && !car->is_perpetual_type( engine ) ) { fuels.insert( engine.fuel_current() ); }
    }
    if( car->has_part( "BATTERY" ) ) { fuels.insert( battery ); }
    for( const auto &fuel : fuels ) {
        if( fuel.is_null() || !fuel.is_valid() ) { continue; }
        const int capacity = car->fuel_capacity( here, fuel );
        if( capacity <= 0 && fuel != battery ) {
            result.status.push_back( string_format( "%s %d", item::nname( fuel ), car->fuel_left( here, fuel ) ) );
        } else if( capacity > 0 ) {
            result.status.push_back( string_format( "%s %d/%d", item::nname( fuel ),
                                                    car->fuel_left( here, fuel ), capacity ) );
        }
    }
    int broken = 0;
    int faulty = 0;
    for( const vpart_reference &part : car->get_all_parts() ) {
        if( !part.part().is_fake ) {
            broken += part.part().is_broken();
            faulty += !part.part().faults().empty();
        }
    }
    if( broken || faulty ) {
        result.status.push_back( string_format( _( fp3d_ui::text( "Damaged parts %d · Faults %d", "损坏部件 %d · 故障 %d" ) ), broken, faulty ) );
    }
    const std::vector<std::string> light_flags{ "CONE_LIGHT", "WIDE_CONE_LIGHT", "HALF_CIRCLE_LIGHT",
                                                "CIRCLE_LIGHT", "AISLE_LIGHT", "DOME_LIGHT", "ATOMIC_LIGHT" };
    if( car->has_parts( light_flags ).any() ) {
        result.status.push_back( car->has_parts( light_flags, true ).any() ? _( fp3d_ui::text( "Headlights on", "车灯开" ) ) : _( fp3d_ui::text( "Headlights off", "车灯关" ) ) );
    }
    if( car->has_part( "LOCKABLE_DOOR" ) || car->is_locked ) {
        result.status.push_back( car->is_locked ? _( fp3d_ui::text( "Vehicle locked", "车辆已锁" ) ) : _( fp3d_ui::text( "Vehicle unlocked", "车辆未锁" ) ) );
    }
    for( const auto &device : { std::pair{ "STEREO", _( fp3d_ui::text( "Stereo", "音响" ) ) }, std::pair{ "REACTOR", _( fp3d_ui::text( "Reactor", "反应堆" ) ) },
                                std::pair{ "FRIDGE", _( fp3d_ui::text( "Fridge", "冰箱" ) ) }, std::pair{ "FREEZER", _( fp3d_ui::text( "Freezer", "冷冻柜" ) ) },
                                std::pair{ "RECHARGE", _( fp3d_ui::text( "Charger", "充电器" ) ) }, std::pair{ "SPACE_HEATER", _( fp3d_ui::text( "Heater", "加热器" ) ) },
                                std::pair{ "COOLER", _( fp3d_ui::text( "Cooler", "制冷器" ) ) } } ) {
        if( car->has_part( device.first ) ) {
            result.status.push_back( device.second + std::string( car->has_part( device.first, true ) ?
                                     _( fp3d_ui::text( "On", "开" ) ) : _( fp3d_ui::text( "Off", "关" ) ) ) );
        }
    }
    return result;
}

bool navigation_enabled()
{
    return show_navigation;
}
void set_navigation_enabled( bool enabled )
{
    show_navigation = enabled;
}

std::string health_text( const avatar &you, const bodypart_id &part )
{
    const int current = you.get_part_hp_cur( part );
    const int maximum = you.get_part_hp_max( part );
    if( maximum <= 0 ) {
        return "—";
    }
    if( you.is_limb_broken( part ) ) {
        return "==%==";
    }
    if( you.has_flag( flag_pain_immune ) ) {
        const float fraction = current / static_cast<float>( maximum );
        return fraction < .125f ? _( "Very Bad" ) : fraction < .375f ? _( "Bad" ) :
               fraction < .625f ? _( "So-so" ) : fraction < .875f ? _( "Okay" ) : _( "Good" );
    }
    if( debug_mode ) {
        return std::to_string( current ) + "/" + std::to_string( maximum );
    }
    const auto bar = get_hp_bar( current, maximum );
    return bar.first + std::string( std::max( 0, 5 - utf8_width( bar.first ) ), '.' );
}

std::string stamina_text( const avatar &you )
{
    if( debug_mode ) {
        return std::to_string( you.get_stamina() ) + "/" + std::to_string( you.get_stamina_max() );
    }
    const auto bar = get_stamina_bar( you.get_stamina(), you.get_stamina_max() );
    return bar.first + std::string( std::max( 0, 5 - utf8_width( bar.first ) ), '.' );
}

std::vector<data::message_entry> inspect( const avatar &you, const map &here,
        const fp3d_targeting::target &target )
{
    const auto position = here.get_bub( target.position );
    const auto &visibility = here.get_visibility_variables_cache();
    if( target.origin != you.pos_abs() || you.is_blind() || !here.inbounds( position ) ) {
        return {};
    }
    // The tile itself must be clearly visible for terrain/furniture/item text,
    // exactly as before. A creature gets its own rule further down.
    const bool clearly_visible =
        here.get_visibility( here.apparent_light_at( position, visibility ),
                             visibility ) == visibility_type::CLEAR;

    const auto area_position = coords::project_to<coords::omt>( target.position );
    std::string area = uppercase_first_letter( overmap_buffer.ter( area_position )->get_name(
                           overmap_buffer.seen( area_position ) ) );
    if( const timed_event *event = get_timed_events().get( timed_event_type::OVERRIDE_PLACE ) ) {
        area = event->string_id;
    }
    std::vector<data::message_entry> lines{ { area, c_yellow } };
    // A visible creature standing on the inspected tile is the primary subject,
    // whether the pick landed on the actor itself or on the tile under it. Its
    // name, wounds and attitude come from the native monster/NPC accessors
    // only, so nothing is invented and nothing unseen is revealed. The
    // visibility test is the same light-ignoring native check the 3D snapshot
    // uses to decide that this actor is actually drawn, so the panel can never
    // describe a creature the view does not show, and never hides one it does.
    const Creature *creature = get_creature_tracker().creature_at( position, true );
    bool described_creature = false;
    if( creature && !creature->is_avatar() && you.Creature::sees( here, *creature, true ) ) {
        described_creature = true;
        lines.push_back( { creature->disp_name(), c_white } );
        if( const monster *mon = creature->as_monster() ) {
            nc_color bar_color = c_white;
            std::string bar_text;
            mon->get_HP_Bar( bar_color, bar_text );
            if( !bar_text.empty() ) {
                lines.push_back( { bar_text, bar_color } );
            }
            const std::pair<std::string, nc_color> attitude = mon->get_attitude();
            if( !attitude.first.empty() ) {
                lines.push_back( { attitude.first, attitude.second } );
            }
        } else if( creature->as_character() ) {
            const auto bar = get_hp_bar( creature->get_hp(), creature->get_hp_max() );
            lines.push_back( { bar.first, bar.second } );
            if( const npc *guy = creature->as_npc() ) {
                lines.push_back( { npc_attitude_name( guy->get_attitude() ), c_light_gray } );
            }
        }
        // Items the creature is standing on stay readable as secondary
        // information instead of disappearing behind the actor.
        const auto floor = here.maptile_at( position );
        if( floor.get_item_count() > 0 && floor.get_field().displayed_field_type()->display_items &&
            here.could_see_items( position, you ) ) {
            std::string underfoot = floor.get_uppermost_item().tname();
            if( floor.get_item_count() > 1 ) {
                underfoot += " +" + std::to_string( floor.get_item_count() - 1 );
            }
            lines.push_back( { std::move( underfoot ), c_light_gray } );
        }
    } else if( clearly_visible && target.type == fp3d_targeting::kind::vehicle &&
               target.vehicle_origin && target.vehicle_part >= 0 ) {
        const auto vp = here.veh_at( position );
        if( vp && vp->vehicle().pos_abs() == *target.vehicle_origin &&
            target.vehicle_part < vp->vehicle().part_count() ) {
            const vehicle_part &part = vp->vehicle().part( target.vehicle_part );
            if( !part.removed && !part.is_fake && !part.hidden &&
                part.mount.x() == target.vehicle_mount_x &&
                part.mount.y() == target.vehicle_mount_y &&
                part.info().id.str() == target.id ) {
                lines.push_back( { vp->vehicle().name, c_yellow } );
                lines.push_back( { part.info().name(), part.is_broken() ? c_light_red : c_white } );
            }
        }
    } else if( clearly_visible && target.type == fp3d_targeting::kind::item &&
               here.could_see_items( position, you ) ) {
        const auto tile = here.maptile_at( position );
        if( tile.get_item_count() > 0 && tile.get_field().displayed_field_type()->display_items ) {
            const item &object = tile.get_uppermost_item();
            if( fp3d_snapshot::item_sprite_id( object ) == target.id ) {
                lines.push_back( { object.tname(), c_white } );
            }
        }
    }
    // Terrain, furniture and the tile details keep the original rule: the
    // avatar must be able to make out the tile itself. A creature the 3D view
    // really draws is already named above, even in a dark room.
    if( !clearly_visible ) {
        return described_creature ? lines : std::vector<data::message_entry>{};
    }
    lines.push_back( { uppercase_first_letter( here.tername( position ) ), c_white } );
    lines.push_back( { here.ter( position ).obj().description.translated(), c_light_gray } );
    if( here.has_furn( position ) ) {
        const auto &furniture = here.furn( position ).obj();
        lines.push_back( { uppercase_first_letter( furniture.name() ), c_white } );
        lines.push_back( { furniture.description.translated(), c_light_gray } );
    }
    lines.push_back( { string_format( _( "Concealment: %d%%" ), here.coverage( position ) ), c_light_gray } );
    if( std::string features = here.features( position ); !features.empty() ) {
        lines.push_back( { std::move( features ), c_light_gray } );
    }
    if( here.impassable( position ) ) {
        lines.push_back( { _( "Impassable" ), c_light_red } );
    } else {
        lines.push_back( { string_format( _( "Move cost: %d" ), here.move_cost( position ) * 50 ),
                           c_light_gray } );
    }
    const auto light = get_light_level( std::max( 1.0,
                                        LIGHT_AMBIENT_LIT - here.ambient_light_at( position ) + 1.0 ) );
    lines.push_back( { _( "Lighting: " ) + light.first, light.second } );
    return lines;
}

std::vector<data::message_entry> message_rows( const std::vector<data::message_entry> &messages,
        int columns, int rows )
{
    std::vector<data::message_entry> result;
    if( columns <= 0 || rows <= 0 ) {
        return result;
    }
    // Collect backwards so wrapping an old message never hides a newer one.
    for( auto message = messages.rbegin(); message != messages.rend() &&
         static_cast<int>( result.size() ) < rows; ++message ) {
        auto folded = foldstring( message->text, columns );
        for( auto line = folded.rbegin(); line != folded.rend() &&
             static_cast<int>( result.size() ) < rows; ++line ) {
            result.push_back( { *line, message->color } );
        }
    }
    std::reverse( result.begin(), result.end() );
    return result;
}

data capture( avatar &you )
{
    data result;
    result.driving = vehicle_status( you, get_map() );
    result.status = fp3d_ui::text( "Stamina ", "耐力 " ) + stamina_text( you ) + " | " +
                    ( you.is_running() ? fp3d_ui::text( "Running", "奔跑" ) : you.is_crouching() ? fp3d_ui::text( "Crouching", "蹲姿" ) : fp3d_ui::text( "Walking", "行走" ) );
    result.day_time = fp3d_ui::text( "Day ", "第 " ) + std::to_string( to_days<int>( calendar::turn - calendar::turn_zero ) + 1 ) +
                      fp3d_ui::text( "  ", " 天  " ) + display::time_string( you );
    result.temperature = display::get_temp( you );
    if( const mission *active = you.get_active_mission() ) {
        result.mission = active->name();
    } else {
        result.mission = fp3d_ui::text( "No active mission", "暂无活动任务" );
    }
    if( const auto weapon = you.get_wielded_item(); weapon && weapon->is_gun() ) {
        result.status += fp3d_ui::text( " | Ammo ", " | 弹药 " ) + std::to_string( weapon->ammo_remaining() );
    }
    const auto &weariness = display::weariness_text_color( you );
    result.status_entries.push_back( { fp3d_ui::text( "Weariness", "疲惫" ), weariness.first, weariness.second } );
    const auto activity = display::activity_text_color( you );
    result.status_entries.push_back( { fp3d_ui::text( "Activity", "活动" ), activity.first, activity.second } );
    const auto weariness_progress = you.weariness_transition_progress();
    const int weariness_percent = weariness_progress.second > 0 ? std::clamp( 100 -
                                  weariness_progress.first * 100 / weariness_progress.second, 0, 100 ) : 0;
    result.status_entries.push_back( { fp3d_ui::text( "Weariness Progress", "疲惫进程" ), debug_mode ? std::to_string( weariness_percent ) + "%" :
                                      get_bar( weariness_percent, 100, 5, false ).first, c_yellow } );
    const auto fatigue_penalty = display::weary_malus_text_color( you );
    result.status_entries.push_back( { fp3d_ui::text( "Weariness Penalty", "疲惫惩罚" ), fatigue_penalty.first, fatigue_penalty.second } );
    const auto pain = display::pain_text_color( you );
    result.status_entries.push_back( { fp3d_ui::text( "Pain", "疼痛" ), pain.first.empty() ? fp3d_ui::text( "None", "无" ) : pain.first, pain.second } );
    const auto thirst = display::thirst_text_color( you );
    result.status_entries.push_back( { fp3d_ui::text( "Thirst", "口渴" ), thirst.first, thirst.second } );
    const auto sleepiness = display::sleepiness_text_color( you );
    result.status_entries.push_back( { fp3d_ui::text( "Sleepiness", "睡意" ), sleepiness.first.empty() ? fp3d_ui::text( "Alert", "清醒" ) : sleepiness.first,
                                       sleepiness.second } );
    const auto hunger = display::hunger_text_color( you );
    result.status_entries.push_back( { fp3d_ui::text( "Hunger", "饥饿" ), hunger.first, hunger.second } );
    const auto warmth = display::temp_text_color( you );
    result.status_entries.push_back( { fp3d_ui::text( "Warmth", "保暖" ), warmth.first, warmth.second } );
    const auto weight = display::weight_text_color( you );
    result.status_entries.push_back( { fp3d_ui::text( "Weight", "重量" ), weight.first, weight.second } );
    // Keep opposite limbs independent so damage to one side is never averaged away.
    for( const bodypart_str_id &id : { body_part_head, body_part_torso, body_part_arm_l,
                                     body_part_arm_r, body_part_leg_l, body_part_leg_r } ) {
        const bodypart_id part = id.id();
        const bool present = you.has_part( part, body_part_filter::equivalent );
        result.body_regions.push_back( { body_part_name( part ), present ? you.get_part_hp_cur( part ) : 0,
                                         present ? you.get_part_hp_max( part ) : 0,
                                         display::get_bodygraph_bp_color( you, part, bodygraph_var::hp ) } );
    }
    // The compact effect column sits immediately below the anatomical HP
    // figure. Match actual native effect IDs to tileset overlay art.
    for( const auto &reference : you.get_effects() ) {
        const effect &state = reference.get();
        const std::string id = state.get_id().str();
        if( id.empty() ) {
            continue;
        }
        const std::string tile = "overlay_effect_" + id;
        if( std::none_of( result.effect_icons.begin(), result.effect_icons.end(),
            [&]( const data::effect_icon & entry ) { return entry.tile_id == tile; } ) ) {
            result.effect_icons.push_back( { tile, state.disp_name() } );
        }
    }
    result.slots = fp3d_inventory::slot_names( you );
    result.hotbar_icons = fp3d_inventory::slot_icons( you );
    if( const auto held = you.get_wielded_item() ) {
        result.held_item_icon = { held->typeId().str(),
                                 held->has_itype_variant() ? held->itype_variant().id : std::string() };
    }
    result.active_slot = fp3d_inventory::active_slot();
    for( const auto &message : Messages::recent_messages_with_color( 64 ) ) {
        std::string line = message.timestamp + "  " + remove_color_tags( message.text );
        std::replace( line.begin(), line.end(), '\n', ' ' );
        std::replace( line.begin(), line.end(), '\r', ' ' );
        result.messages.push_back( { std::move( line ), message.color } );
    }
    result.expanded.push_back( fp3d_ui::text( "Str ", "力量 " ) + std::to_string( you.get_str() ) + fp3d_ui::text( " Dex ", " 敏捷 " ) +
                               std::to_string( you.get_dex() ) +
                               fp3d_ui::text( " Int ", " 智力 " ) + std::to_string( you.get_int() ) + fp3d_ui::text( " Per ", " 感知 " ) + std::to_string( you.get_per() ) );
    result.expanded.push_back( fp3d_ui::text( "Hunger ", "饥饿 " ) + hunger.first + fp3d_ui::text( " Thirst ", " 口渴 " ) + thirst.first );
    for( const auto &part : you.get_all_body_parts() ) {
        const int maximum = you.get_part_hp_max( part );
        if( maximum > 0 ) {
            result.expanded.push_back( body_part_name( part ) + " " + health_text( you, part ) );
        }
    }
    auto destination = you.get_active_mission_target();
    if( !you.omt_path.empty() ) {
        destination = you.omt_path.front();
    }
    if( !destination.is_invalid() ) {
        const auto offset = destination - you.pos_abs_omt();
        if( offset.x() != 0 || offset.y() != 0 || offset.z() != 0 ) {
            result.navigation_heading = std::atan2( static_cast<float>( offset.x() ),
                                                    static_cast<float>( -offset.y() ) ) * 180 / 3.14159265f;
            result.navigation_distance = square_dist( destination.xy(), you.pos_abs_omt().xy() );
            result.navigation_z = offset.z();
        }
    }
    if( show_navigation ) {
        const tripoint_abs_omt player = you.pos_abs_omt();
        for( const fp3d_map::compass_marker &marker : fp3d_map::compass_markers( player ) ) {
            const auto offset = marker.position - player;
            if( offset.x() == 0 && offset.y() == 0 ) {
                continue;
            }
            const float bearing = std::atan2( static_cast<float>( offset.x() ),
                                             static_cast<float>( -offset.y() ) ) * 180.0f / 3.14159265f;
            result.map_markers.push_back( { bearing,
                                            square_dist( marker.position.xy(), player.xy() ),
                                            marker.tint.red, marker.tint.green, marker.tint.blue } );
        }
    }
    return result;
}
}
#endif
