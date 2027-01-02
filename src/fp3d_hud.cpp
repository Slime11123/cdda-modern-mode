#include "weapon_mode.h"
#include "effect.h"
#include "fp3d_ui_language.h"
#include "fp3d_hud.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include <cmath>
#include "activity_actor_definitions.h"
#include "activity_type.h"
#include "avatar.h"
#include "bodypart.h"
#include "character_martial_arts.h"
#include "catacharset.h"
#include "construction.h"
#include "creature_tracker.h"
#include "fp3d_inventory.h"
#include "fp3d_modern_ui.h"
#include "magic.h"
#include "fp3d_interaction.h"
#include "fp3d_input.h"
#include "action.h"
#include "input_context.h"
#include "fp3d_map.h"
#include "fp3d_snapshot.h"
#include "fp3d_targeting.h"
#include "item.h"
#include "item_location.h"
#include "lightmap.h"
#include "calendar.h"
#include "realtime_work_display.h"
#include "display.h"
#include "debug.h"
#include "field.h"
#include "game.h"
#include "gun_mode.h"
#include "itype.h"
#include "messages.h"
#include "mission.h"
#include "map.h"
#include "monster.h"
#include "npc.h"
#include "realtime_player_simulation.h"
#include "realtime_hazards.h"
#include "realtime_vehicle.h"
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
std::optional<std::chrono::milliseconds> realtime_activity_time;
int realtime_sleep_rate = 1;
const json_character_flag flag_pain_immune( "PAIN_IMMUNE" );
}

std::string format_remaining( std::chrono::milliseconds duration )
{
    return realtime::real_seconds( duration );
}

void set_realtime_activity_time( std::optional<std::chrono::milliseconds> remaining, int sleep_rate )
{
    realtime_activity_time = remaining;
    realtime_sleep_rate = sleep_rate;
}

bool is_waiting( const avatar &you )
{
    const auto &id = you.activity.id().str();
    return id == "ACT_WAIT" || id == "ACT_WAIT_WEATHER" || id == "ACT_WAIT_STAMINA" ||
           id == "ACT_WAIT_NPC";
}

const char *personal_activity_title( const std::string &id, bool listening )
{
    if( id == "ACT_GENERIC_EOC" && listening ) {
        return fp3d_ui::text( "Listening to music", "正在聆听演奏" );
    }
    if( id == "ACT_PHONE_RECOVERY_BASIC" || id == "ACT_PHONE_RECOVERY_ADVANCED" ) {
        return fp3d_ui::text( "Recovering phones", "正在恢复手机" );
    }
    if( id == "ACT_SALINE_INFUSE" ) {
        return fp3d_ui::text( "Infusing saline", "正在输注生理盐水" );
    }
    return nullptr;
}

std::optional<activity_view> room_activity_status( realtime::native_player_simulation &authority,
        const avatar &viewer, map &here )
{
    // Project one real activity into each participant's HUD. Helpers never own a copy.
    const avatar &worker = authority.work_owner( viewer );
    auto view = activity_status( worker, here );
    const auto status = authority.work_for( worker );
    if( !view && ( status.work || ( authority.work_speed_offer() && worker.activity ) ) ) {
        view = activity_view{ worker.activity.get_verb().translated(), "wristwatch", std::nullopt, {},
                              realtime::can_cancel_activity_by_input( worker.activity ) };
    }
    if( !view ) {
        return std::nullopt;
    }
    if( const char *title = personal_activity_title( status.activity, status.listening ) ) {
        view->title = title;
        view->icon = status.listening ? "acoustic_guitar" :
                     status.activity == "ACT_SALINE_INFUSE" ? "saline_bag_250" : "smart_phone_locked";
    }
    view->speed_offer = authority.work_speed_offer();
    view->accelerated = authority.work_accelerated();
    if( const auto remaining = authority.remaining_for( worker ) ) {
        const int rate = view->accelerated ? realtime::native_player_simulation::work_speed_factor : 1;
        view->remaining = format_remaining( *remaining / rate );
        // Single-move work has no intermediate move count. Use the room timer.
        if( status.work && worker.activity.moves_total == 1 ) {
            view->progress = std::clamp( 1.f - remaining->count() /
                                         static_cast<float>( realtime::work_pace::minimum.count() ), 0.f, 1.f );
        }
    }
    if( const auto progress = authority.liquid_progress( worker ) ) {
        view->progress = *progress;
    }
    if( status.work && !view->progress ) {
        const auto &act = worker.activity;
        if( act.moves_total > 0 && act.moves_total < calendar::INDEFINITELY_LONG ) {
            view->progress = std::clamp( 1.f - act.moves_left / static_cast<float>( act.moves_total ),
                                         0.f, 1.f );
        }
    }
    if( &worker != &viewer ) {
        view->assisting = { worker.realtime_entity_id(), status.work };
        view->can_cancel = true;
        view->title = fp3d_ui::text( "Assisting ", "正在协助 " ) + view->title;
    }
    if( status.participants > 1 ) {
        view->title += " ×" + std::to_string( status.participants );
    }
    return view;
}

std::optional<activity_view> activity_status( const avatar &you, map &here )
{
    static const efftype_id sleeping( "sleep" );
    const bool realtime = g && get_creature_tracker().continuous_projection();
    if( you.has_effect( sleeping ) ) {
        static const efftype_id narcosis( "narcosis" );
        activity_view view{ _( "Sleeping" ), "rollmat", std::nullopt, {}, false };
        if( realtime ) {
            view.sleeping = true;
            view.can_cancel = !you.has_effect( narcosis ) && you.get_effect_dur( sleeping ) > 0_turns &&
                              realtime::can_cancel_activity_by_input( you.activity );
            const player_activity &job = you.activity;
            if( ( job.id().str() == "ACT_CBM_SURGERY" || job.id().str() == "ACT_OPERATION" ) &&
                job.moves_total > 0 ) {
                view.title = job.get_verb().translated();
                if( realtime_activity_time && &you == &get_avatar() ) {
                    view.remaining = format_remaining( *realtime_activity_time );
                }
                view.progress = std::clamp( 1.f - job.moves_left / static_cast<float>( job.moves_total ),
                                            0.f, 1.f );
            }
            if( realtime_sleep_rate > 1 ) {
                view.title += " ×" + std::to_string( realtime_sleep_rate );
            }
        }
        return view;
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
                          realtime ? realtime::can_cancel_activity_by_input( act ) :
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
    } else if( realtime && id == "ACT_PULP" ) {
        result.icon = "knife_butcher";
        if( const auto *pulp = dynamic_cast<const pulp_activity_actor *>( act.get_actor() ) ) {
            // Pulping has an indefinite move budget. Its generic activity text
            // stays at 0% even when the work estimate has nearly finished.
            result.progress = pulp->estimated_work().second;
            result.title = string_format( _( "%s: %s" ), act.get_verb().translated(),
                                          string_format( "%d%%", static_cast<int>( *result.progress * 100 ) ) );
        }
    } else if( !( realtime && id == "ACT_STUDY_SPELL" && act.get_str_value( 0 ) == "gain_level" ) &&
               id != "ACT_TRY_SLEEP" && id != "ACT_WAIT_WEATHER" && id != "ACT_WAIT_STAMINA" &&
               ( id != "ACT_WAIT_NPC" || ( realtime && act.index > 0 && !act.str_values.empty() ) ) &&
               ( act.id()->based_on() != based_on_type::NEITHER ||
                       ( realtime && ( id == "ACT_REPAIR_ITEM" ||
                                       ( ( id == "ACT_MOVE_LOOT" || id == "ACT_UNLOAD_LOOT" ||
                                           id == "ACT_TIDY_UP" ) && act.get_str_value( 1 ) == "live_loot" ) ||
                                       ( id == "ACT_FERTILIZE_PLOT" &&
                                         act.get_str_value( 1 ) == "realtime_fertilize" ) ||
                                       ( id == "ACT_ATM" && act.get_str_value( 0 ) == "realtime_atm" ) ||
                                       ( id == "ACT_BASH" && act.get_str_value( 0 ) == "realtime_bash" ) ) ) ) &&
               act.moves_total > 0 && act.moves_total < calendar::INDEFINITELY_LONG ) {
        result.progress = std::clamp( 1.f - act.moves_left / static_cast<float>( act.moves_total ), 0.f, 1.f );
        const float moves_per_turn = act.id()->based_on() == based_on_type::TIME ? 100.f : you.get_speed();
        const float rate = moves_per_turn * you.exertion_adjusted_move_multiplier( act.exertion_level() );
        if( !realtime && rate >= 1.f ) {
            const auto turns = static_cast<int>( std::ceil( act.moves_left / rate ) );
            result.remaining = to_string_clipped( time_duration::from_turns( turns ) );
        }
    }
    auto remaining = realtime_activity_time;
    if( realtime && &you != &get_avatar() ) {
        remaining.reset();
        if( const auto *craft = dynamic_cast<const craft_activity_actor *>( act.get_actor() ) ) {
            if( const auto seconds = craft->estimated_realtime_seconds( you ) ) {
                const auto work = std::chrono::ceil<std::chrono::milliseconds>(
                                      std::chrono::duration<double>( *seconds ) );
                remaining = realtime::work_pace{}.remaining( 0, work, 1 );
            }
        }
    }
    if( realtime && remaining ) {
        result.remaining = format_remaining( *remaining );
    }
    if( id == "ACT_READ" ) {
        result.icon = !act.targets.empty() && act.targets.front() ?
                      act.targets.front()->typeId().str() : "manual_mechanics";
    } else if( id == "ACT_TRY_SLEEP" ) {
        result.icon = "rollmat";
    } else if( id == "ACT_RELOAD" ) {
        result.icon = "9mm";
    } else if( realtime && id == "ACT_START_ENGINES" ) {
        result.icon = "wrench";
    } else if( realtime && consume_activity_actor::is_realtime_consumption( act, you ) ) {
        result.icon = act.str_values.back();
    } else if( realtime && firstaid_activity_actor::is_realtime( act ) && !act.targets.empty() &&
               act.targets.front() ) {
        result.icon = act.targets.front()->typeId().str();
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

std::string vehicle_view::flight_label( bool up ) const
{
    const input_context keys( "DEFAULTMODE", keyboard_mode::keycode );
    const auto key = keys.get_desc( action_ident( up ? ACTION_MOVE_UP : ACTION_MOVE_DOWN ), 1 );
    const char *label = !up ? fp3d_ui::text( "Descend / land", "下降 / 着陆" ) :
                        airborne ? fp3d_ui::text( "Ascend", "上升" ) : fp3d_ui::text( "Take off", "起飞" );
    return string_format( "%s [%s]", label, key );
}

vehicle_view vehicle_status( const avatar &you, map &here, const vehicle &vehicle_data )
{
    const vehicle *car = &vehicle_data;
    vehicle_view result;
    result.name = car->name;
    result.controlling = you.controlling_vehicle && car->player_in_control( here, you );
    if( !car->rotors.empty() && get_creature_tracker().continuous_projection() ) {
        result.airborne = car->is_flying_in_air();
        result.flight_ready = result.controlling && car->engine_on && !car->skidding && !car->is_towed();
        result.status.emplace_back( string_format( fp3d_ui::text( "Level %d", "高度 %d 层" ),
                                    car->pos_abs().z() ) );
    }
    const auto velocity = []( int speed ) {
        return string_format( "%d %s", static_cast<int>( convert_velocity( speed, VU_VEHICLE ) ),
                              velocity_units( VU_VEHICLE ) );
    };
    result.speed = velocity( car->velocity );
    result.cruise = velocity( car->cruise_velocity );
    if( you.activity.id().str() == "ACT_AUTODRIVE" && you.activity.get_str_value( 0 ) == "realtime_drive" &&
        you.activity.get_str_value( 1 ) == std::to_string( car->realtime_entity_id ) ) {
        result.status.emplace_back( string_format( fp3d_ui::text( "Autodrive limit %d km/h",
                                    "自动驾驶限速 %d 公里/小时" ), realtime::autodrive_kmh( you ) ) );
    }
    if( car->autopilot_on && get_creature_tracker().continuous_projection() ) {
        if( car->is_following ) {
            result.status.emplace_back( car->velocity ?
                                        fp3d_ui::text( "Autopilot · Following", "自动驾驶 · 跟随中" ) :
                                        fp3d_ui::text( "Autopilot · Waiting to follow", "自动驾驶 · 等待跟随" ) );
        } else if( car->is_patrolling ) {
            result.status.emplace_back( fp3d_ui::text( "Autopilot · Patrolling", "自动驾驶 · 巡逻中" ) );
        }
        result.status.emplace_back( car->precollision_on ?
                                    fp3d_ui::text( "Pre-collision system on", "预碰撞系统已开启" ) :
                                    fp3d_ui::text( "Pre-collision system off", "预碰撞系统已关闭" ) );
    }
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

void describe_tile( std::vector<data::message_entry> &lines, const ter_t &terrain,
                    const furn_t *furniture )
{
    lines.push_back( { uppercase_first_letter( terrain.name() ), c_white } );
    lines.push_back( { terrain.description.translated(), c_light_gray } );
    if( furniture ) {
        lines.push_back( { uppercase_first_letter( furniture->name() ), c_white } );
        lines.push_back( { furniture->description.translated(), c_light_gray } );
    }
}

std::string area_name( const tripoint_abs_ms &position )
{
    const auto area_position = coords::project_to<coords::omt>( position );
    std::string area = uppercase_first_letter( overmap_buffer.ter( area_position )->get_name(
                           overmap_buffer.seen( area_position ) ) );
    if( const timed_event *event = get_timed_events().get( timed_event_type::OVERRIDE_PLACE ) ) {
        area = event->string_id;
    }
    return area;
}

void describe_environment( std::vector<data::message_entry> &lines, const map &here,
                           const tripoint_bub_ms &position )
{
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

    const auto area = area_name( target.position );
    std::vector<data::message_entry> lines{ { area, c_yellow } };
    // A visible creature standing on the inspected tile is the primary subject,
    // whether the pick landed on the actor itself or on the tile under it. Its
    // name, wounds and attitude come from the native monster/NPC accessors
    // only, so nothing is invented and nothing unseen is revealed. The
    // visibility test is the same light-ignoring native check the 3D snapshot
    // uses to decide that this actor is actually drawn, so the panel can never
    // describe a creature the view does not show, and never hides one it does.
    const Creature *creature = target.creature_entity_id ? fp3d_interaction::context_creature( target ) :
                               get_creature_tracker().creature_at( position, true );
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
            ( !target.vehicle_entity_id || target.vehicle_entity_id == vp->vehicle().realtime_entity_id ) &&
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
    describe_tile( lines, here.ter( position ).obj(),
                   here.has_furn( position ) ? &here.furn( position ).obj() : nullptr );
    describe_environment( lines, here, position );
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

data::effect_icon data::effect_icon::hostile()
{
    return { hostile_id, fp3d_ui::text( "Hostile nearby", "附近有敌人" ) };
}

std::vector<std::string> warning_rows( const data &hud, int columns, bool effects_hidden )
{
    std::vector<std::string> rows;
    if( columns <= 0 ) {
        return rows;
    }
    // Interactive menus suppress the entire effect column while time still runs.
    if( effects_hidden && !hud.effect_icons.empty() && hud.effect_icons.front().is_hostile_alert() ) {
        rows.push_back( utf8_truncate( hud.effect_icons.front().label, columns ) );
    }
    for( const std::string &warning : hud.warnings ) {
        if( !rows.empty() && utf8_width( rows.back() ) + 3 + utf8_width( warning ) <= columns ) {
            rows.back() += " | " + warning;
        } else {
            rows.push_back( utf8_truncate( warning, columns ) );
        }
    }
    return rows;
}

static void capture_mission_markers( avatar &you, data &result )
{
    const tripoint_abs_omt player = you.pos_abs_omt();
    for( const mission *task : you.get_active_missions() ) {
        if( !task || !task->has_target() || task->get_target().is_invalid() ) {
            continue;
        }
        const auto offset = task->get_target() - player;
        const bool here = offset.x() == 0 && offset.y() == 0;
        const float bearing = here ? 0.f : std::atan2( static_cast<float>( offset.x() ),
                              static_cast<float>( -offset.y() ) ) * 180.f / 3.14159265f;
        char icon = '!';
        unsigned char red = 250;
        unsigned char green = 204;
        unsigned char blue = 88;
        switch( task->get_type().goal ) {
            case MGOAL_FIND_ITEM:
            case MGOAL_FIND_ANY_ITEM:
            case MGOAL_FIND_ITEM_GROUP:
                icon = '+';
                red = 115; green = 223; blue = 160;
                break;
            case MGOAL_FIND_NPC:
            case MGOAL_TALK_TO_NPC:
            case MGOAL_RECRUIT_NPC:
            case MGOAL_RECRUIT_NPC_CLASS:
            case MGOAL_FIND_MONSTER:
                icon = '?';
                red = 108; green = 191; blue = 255;
                break;
            case MGOAL_ASSASSINATE:
            case MGOAL_KILL_MONSTER:
            case MGOAL_KILL_MONSTERS:
            case MGOAL_KILL_MONSTER_TYPE:
            case MGOAL_KILL_MONSTER_SPEC:
            case MGOAL_KILL_NEMESIS:
                icon = 'X';
                red = 250; green = 106; blue = 111;
                break;
            case MGOAL_COMPUTER_TOGGLE:
                icon = '#';
                red = 204; green = 139; blue = 255;
                break;
            default:
                break;
        }
        result.map_markers.push_back( { bearing, square_dist( task->get_target().xy(), player.xy() ),
                                        red, green, blue, icon, task == you.get_active_mission() } );
    }
    std::stable_sort( result.map_markers.begin(), result.map_markers.end(),
    []( const data::map_marker &lhs, const data::map_marker &rhs ) {
        if( lhs.tracked != rhs.tracked ) {
            return lhs.tracked;
        }
        return lhs.distance < rhs.distance;
    } );
}

void data::append_mana( int current, int maximum )
{
    mana = mana_pool{ current, maximum };
    const float fraction = maximum > 0 ? std::clamp( static_cast<float>( current ) / maximum,
                           0.f, 1.f ) : 0.f;
    status_entries.push_back( { fp3d_ui::text( "Mana", "法力" ),
        std::to_string( static_cast<int>( fraction * 100.f + .5f ) ) + "%", fraction, 0xb48aff } );
}

static data capture_impl( avatar &you, bool remote )
{
    data result;
    const bool realtime = g && get_creature_tracker().continuous_projection();
    result.driving = vehicle_status( you, get_map() );
    result.movement_mode = realtime && you.is_prone() ? fp3d_ui::text( "Prone", "卧倒" ) :
                           you.is_running() ? fp3d_ui::text( "Running", "奔跑" ) :
                           you.is_crouching() ? fp3d_ui::text( "Crouching", "蹲伏" ) :
                           fp3d_ui::text( "Walking", "行走" );
    result.status = fp3d_ui::text( "Stamina ", "耐力 " ) + stamina_text( you ) + " | " +
                    result.movement_mode;
    if( realtime ) {
        result.nearby_sound = you.is_deaf() ? fp3d_ui::text( "Deaf", "失聪" ) :
                              fp3d_ui::text( "Noise ", "音量 " ) + std::to_string( you.volume );
        result.status += " | " + result.nearby_sound;
    }
    result.day_time = fp3d_ui::text( "Day ", "第 " ) + std::to_string( to_days<int>( calendar::turn - calendar::turn_zero ) + 1 ) +
                      fp3d_ui::text( "  ", " 天  " ) + display::time_string( you );
    result.temperature = display::get_temp( you );
    if( const mission *active = you.get_active_mission() ) {
        result.mission = active->name();
    } else {
        result.mission = fp3d_ui::text( "No active mission", "暂无活动任务" );
    }
    if( const auto weapon = you.get_wielded_item(); weapon && weapon->is_gun() ) {
        if( realtime ) {
            const gun_mode mode = weapon->gun_current_mode();
            if( mode ) {
                result.weapon_status = mode.tname();
                if( !mode.melee() && mode->ammo_required() > 0 ) {
                    const int loaded = mode->ammo_remaining();
                    const itype *ammo = mode->ammo_data();
                    if( !ammo || !ammo->ammo ) {
                        ammo = item::find_type( mode->ammo_default() );
                    }
                    const int capacity = ammo && ammo->ammo ? mode->ammo_capacity( ammo->ammo->type ) : 0;
                    std::string count = std::to_string( loaded );
                    if( capacity > 0 ) {
                        count += "/" + std::to_string( capacity );
                    }
                    result.weapon_status = fp3d_ui::text( "Ammo ", "弹药 " ) + count + " · " +
                                           result.weapon_status;
                    result.weapon_empty = loaded < mode->ammo_required();
                }
            }
        } else {
            result.status += fp3d_ui::text( " | Ammo ", " | 弹药 " ) + std::to_string( weapon->ammo_remaining() );
        }
    }
    if( realtime ) {
        const int oxygen_max = you.get_oxygen_max();
        if( oxygen_max > 0 && !you.can_recover_oxygen() && you.oxygen <= oxygen_max / 2 ) {
            result.warnings.push_back( string_format( fp3d_ui::text( "Low oxygen %d%%", "缺氧 %d%%" ),
                                       std::max( 0, you.oxygen ) * 100 / oxygen_max ) );
        }
        static const efftype_id bleeding( "bleed" );
        if( you.has_effect( bleeding ) ) {
            result.warnings.emplace_back( fp3d_ui::text( "Bleeding", "流血" ) );
        }
        if( const field_entry *field = realtime::dangerous_field( you ) ) {
            result.warnings.push_back( string_format( fp3d_ui::text( "Hazard: %s", "危险环境：%s" ),
                                       remove_color_tags( field->name() ) ) );
        }
        if( realtime::nearby_hostile( you ) ) {
            result.effect_icons.push_back( data::effect_icon::hostile() );
        }
    }
    const auto meter = [&]( const char *label, float fraction, unsigned int rgb ) {
        fraction = std::clamp( fraction, 0.f, 1.f );
        result.status_entries.push_back( { label,
            std::to_string( static_cast<int>( fraction * 100.f + .5f ) ) + "%", fraction, rgb } );
    };
    meter( fp3d_ui::text( "Stamina", "耐力" ),
           static_cast<float>( you.get_stamina() ) / std::max( 1, you.get_stamina_max() ), 0xf4cb4c );
    meter( fp3d_ui::text( "Pain", "疼痛" ), you.get_perceived_pain() / 100.f, 0xec575b );
    if( you.has_effect( efftype_id( "got_checked" ) ) && you.get_perceived_pain() > 0 ) {
        result.status_entries.back().value = display::pain_text_color( you ).first;
    }
    // Read the instantaneous thirst, as the classic display does, so drinking
    // gives immediate feedback. Clamp both reserves at their normal full value.
    meter( fp3d_ui::text( "Hunger", "饥饿" ), 1.f - you.get_hunger() / 300.f, 0xf09443 );
    meter( fp3d_ui::text( "Thirst", "口渴" ), 1.f - you.get_instant_thirst() / 520.f, 0x54a9f2 );
    const auto warmth = display::temp_text_color( you );
    const int heat_step = warmth.second == c_blue ? 1 : warmth.second == c_cyan ? 2 :
                          warmth.second == c_light_blue ? 3 : warmth.second == c_green ? 4 :
                          warmth.second == c_yellow ? 5 : warmth.second == c_light_red ? 6 : 7;
    result.status_entries.push_back( { fp3d_ui::text( "Warmth", "保暖" ), warmth.first,
        heat_step / 7.f, heat_step < 4 ? 0x54a9f2u : heat_step == 4 ? 0x63c69au : 0xf09443u } );
    if( fp3d_modern_ui::magiclysm_enabled() ) {
        result.append_mana( you.magic->available_mana(), you.magic->max_mana( you ) );
    }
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
            std::string label = state.disp_name();
            if( ( id == "stunned" || id == "downed" || id == "disarmed" || id == "maimed_arm" ) &&
                !state.is_permanent() && ( !realtime || weapon_mode::timed( you, id ) ) ) {
                label += " " + std::to_string( to_turns<int>( state.get_duration() ) ) +
                         ( realtime ? fp3d_ui::text( "s", "秒" ) : fp3d_ui::text( "t", "回合" ) );
            }
            result.effect_icons.push_back( { tile, label } );
        }
    }
    if( !remote ) {
        result.slots = fp3d_inventory::slot_names( you );
        result.hotbar_icons = fp3d_inventory::slot_icons( you );
    }
    result.weapon_mode = weapon_mode::selected( you );
    if( const auto held = you.get_wielded_item() ) {
        result.held_two_handed = held->is_two_handed( you );
        result.held_item_icon = { held->typeId().str(),
                                 held->has_itype_variant() ? held->itype_variant().id : std::string() };
    }
    if( remote ) {
        // Only the authority has this avatar. Never evaluate guest widgets
        // against the local player or forward the host's message log.
        auto &rows = result.expanded;
        rows.push_back( fp3d_ui::text( "Str ", "力量 " ) + std::to_string( you.get_str() ) +
                        fp3d_ui::text( "  Dex ", "  敏捷 " ) + std::to_string( you.get_dex() ) +
                        fp3d_ui::text( "  Int ", "  智力 " ) + std::to_string( you.get_int() ) +
                        fp3d_ui::text( "  Per ", "  感知 " ) + std::to_string( you.get_per() ) );
        rows.push_back( fp3d_ui::text( "Speed ", "速度 " ) + std::to_string( you.get_speed() ) +
                        fp3d_ui::text( "  Focus ", "  专注 " ) + std::to_string( you.get_focus() ) +
                        fp3d_ui::text( "  Morale ", "  士气 " ) + std::to_string( you.get_morale_level() ) );
        rows.push_back( fp3d_ui::text( "Sleepiness ", "困倦 " ) + display::sleepiness_text_color( you ).first +
                        fp3d_ui::text( "  Weariness ", "  疲劳 " ) + display::weariness_text_color( you ).first );
        rows.push_back( fp3d_ui::text( "Activity ", "活动 " ) + display::activity_text_color( you ).first +
                        fp3d_ui::text( "  Load ", "  负重 " ) + display::carry_weight_text_color( you ).first );
        if( you.get_max_power_level() > 0_kJ ) {
            rows.push_back( fp3d_ui::text( "Power ", "电量 " ) + display::power_text_color( you ).first );
        }
        rows.push_back( fp3d_ui::text( "Wielding ", "手持 " ) + you.weapname() );
        const char *const moon[] = { _( "New moon" ), _( "Waxing crescent" ), _( "Half moon" ),
                                     _( "Waxing gibbous" ), _( "Full moon" ), _( "Waning gibbous" ),
                                     _( "Half moon" ), _( "Waning crescent" ) };
        const int phase = get_moon_phase( calendar::turn );
        rows.push_back( display::date_string() + ( phase >= 0 && phase < MOON_PHASE_MAX ?
                        std::string( "  " ) + moon[phase] : std::string() ) );
        rows.push_back( fp3d_ui::text( "Style ", "武术 " ) + you.martial_arts_data->selected_style_name( you ) );
        map &area = get_map();
        if( area.inbounds( you.pos_bub( area ) ) ) {
            rows.push_back( display::current_position_text( you.pos_abs_omt() ) );
            rows.push_back( display::weather_text_color( you ).first + "  " + display::wind_text_color( you ).first );
            rows.push_back( _( "Lighting: " ) + get_light_level( std::max( 1.0,
                            LIGHT_AMBIENT_LIT - area.ambient_light_at( you.pos_bub( area ) ) + 1.0 ) ).first );
        }
        // Match the outer armor slots of the classic sidebar.
        for( const auto &slot : { body_part_head, body_part_torso, body_part_arm_r,
                                  body_part_hand_r, body_part_leg_r, body_part_foot_r } ) {
            const auto part = slot.id();
            const auto armor = you.worn.get_armor_display( part );
            if( armor != "-" ) {
                rows.push_back( body_part_name( part ) + "  " + armor );
            }
        }
        capture_mission_markers( you, result );
        return result;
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
    result.expanded.push_back( fp3d_ui::text( "Hunger ", "饥饿 " ) + display::hunger_text_color( you ).first + fp3d_ui::text( " Thirst ", " 口渴 " ) + display::thirst_text_color( you ).first );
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
        capture_mission_markers( you, result );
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

data capture( avatar &you )
{
    return capture_impl( you, false );
}

data capture_peer( avatar &you )
{
    return capture_impl( you, true );
}
}
#endif
