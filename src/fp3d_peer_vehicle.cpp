#include "fp3d_peer_vehicle.h"
#include "fp3d_vehicle_workbench.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "activity_actor_definitions.h"
#include "avatar.h"
#include "creature_tracker.h"
#include "fp3d_peer_inventory.h"
#include "fp3d_job_page.h"
#include "fp3d_peer_view.h"
#include "inventory.h"
#include "flag.h"
#include "item_contents.h"
#include "item_pocket.h"
#include "iuse_actor.h"
#include "iuse_software.h"
#include "itype.h"
#include "realtime_item_work.h"
#include "fp3d_ui_language.h"
#include "map_selector.h"
#include "mapdata.h"
#include "player_activity.h"
#include "vehicle_selector.h"
#include <sstream>
#include "flexbuffer_json.h"
#include "json.h"
#include "map.h"
#include "output.h"
#include "realtime_vehicle.h"
#include "realtime_work_display.h"
#include "skill.h"
#include "cata_utility.h"
#include "veh_utils.h"
#include "veh_type.h"
#include "vehicle.h"

namespace fp3d_multiplayer
{
static const link_up_actor *cable_method( const item_location &loc )
{
    const auto *use = loc ? loc->type->get_use( "link_up" ) : nullptr;
    return use ? dynamic_cast<const link_up_actor *>( use->get_actor_ptr() ) : nullptr;
}

using terminal = vehicle_session::socket::kind;

static int tow_point( vehicle &car, const point_rel_ms &mount )
{
    if( car.has_tow_attached() || car.is_towed() || car.is_towing() || !car.is_external_part( mount ) ) {
        return -1;
    }
    const int index = car.part_at( car.coord_translate( mount ) );
    if( index < 0 ) {
        return -1;
    }
    const auto &part = car.part( index );
    return part.mount == mount && !part.is_fake && !part.removed && !part.is_broken() &&
           part.carried_stack.empty() ? index : -1;
}

static bool original_socket( const avatar &viewer, const item &cord )
{
    const auto &end = cord.link();
    auto *car = end.t_veh.get();
    if( !car ) {
        return false;
    }
    const int index = cord.link_has_state( link_state::vehicle_tow ) ? tow_point( *car, end.t_mount ) :
                      car->avail_linkable_part( end.t_mount, end.target == link_state::vehicle_port );
    return veh_utils::original_link_part( viewer, cord, index );
}

cable_action peer_cable_action( const avatar &viewer, const item_location &loc )
{
    const auto *method = cable_method( loc );
    if( !method || !get_creature_tracker().continuous_projection() || viewer.in_vehicle ||
        viewer.is_mounted() || viewer.is_underwater() || viewer.in_sleep_state() ||
        viewer.is_dead_state() || loc->is_broken() || !loc.held_by( viewer ) ||
        !loc->is_owned_by( viewer, true ) || !realtime_transfer_reachable( loc, viewer ) ||
        !( method->targets.count( link_state::vehicle_port ) ||
           method->targets.count( link_state::vehicle_battery ) ||
           method->targets.count( link_state::vehicle_tow ) ||
           method->targets.count( link_state::bio_cable ) ) ) {
        return cable_action::none;
    }
    if( loc->has_no_links() || loc->link_has_state( link_state::needs_reeling ) ) {
        return cable_action::connect;
    }
    if( loc->link_has_state( link_state::bio_cable ) ) {
        return loc->link_has_state( link_state::no_link ) && !viewer.get_remote_fueled_bionic().is_empty() ?
               cable_action::loose_end : cable_action::disconnect;
    }
    if( loc->link_has_state( link_state::ups ) || loc->link_has_state( link_state::solarpack ) ) {
        const bool solar = loc->link_has_state( link_state::solarpack );
        const bool attached = viewer.cache_has_item_with( solar ? flag_SOLARPACK_ON : flag_IS_UPS,
        [&]( const item &it ) {
            return it.realtime_item_id && it.realtime_item_id == loc->link().realtime_supply &&
                   it.get_var( "cable" ) == "plugged_in" && !it.is_broken() &&
                   ( !solar || viewer.is_worn( it ) );
        } );
        return attached && loc->link_has_state( link_state::no_link ) &&
               !viewer.get_remote_fueled_bionic().is_empty() ? cable_action::loose_end : cable_action::disconnect;
    }
    if( loc->link_has_states( link_state::no_link, link_state::vehicle_port ) ||
        loc->link_has_states( link_state::no_link, link_state::vehicle_battery ) ||
        loc->link_has_states( link_state::no_link, link_state::vehicle_tow ) ||
        loc->link_has_states( link_state::vehicle_tow, link_state::no_link ) ) {
        return loc->has_flag( flag_CABLE_SPOOL ) && original_socket( viewer, *loc ) ?
               cable_action::loose_end : cable_action::disconnect;
    }
    return cable_action::none;
}

static item_location link_source( const avatar &viewer )
{
    const auto &job = viewer.activity;
    const auto *invoke = dynamic_cast<const invoke_item_activity_actor *>( job.get_actor() );
    if( !invoke || job.placement != viewer.pos_abs() ) {
        return {};
    }
    const auto loc = invoke->link_target();
    if( !loc || !*loc || ( *loc )->typeId().str() != job.get_str_value( 0 ) ) {
        return {};
    }
    const auto action = peer_cable_action( viewer, *loc );
    if( action == cable_action::loose_end ) {
        const auto &end = ( *loc )->link();
        return job.get_str_value( 1 ) == std::to_string( end.realtime_chassis ) &&
               job.get_str_value( 2 ) == std::to_string( end.realtime_socket ) &&
               job.get_str_value( 3 ) == std::to_string( end.realtime_supply ) &&
               job.get_str_value( 4 ) == std::to_string( static_cast<int>( end.source ) ) &&
               job.get_str_value( 5 ) == std::to_string( static_cast<int>( end.target ) ) ? *loc : item_location{};
    }
    return action == cable_action::connect && ( *loc )->has_no_links() && job.str_values.size() == 1 ?
           *loc : item_location{};
}

bool valid_peer_link( const avatar &viewer )
{
    return static_cast<bool>( link_source( viewer ) );
}

static std::optional<vehicle_session::socket> cable_socket( const avatar &viewer, map &area,
        const item &cord, const link_up_actor &method, const tripoint_abs_ms &at, terminal kind )
{
    const bool tow = kind == terminal::towing || kind == terminal::towed;
    const bool port = kind == terminal::port;
    const auto state = tow ? link_state::vehicle_tow :
                       port ? link_state::vehicle_port : link_state::vehicle_battery;
    if( !method.targets.count( state ) ||
        at.z() != viewer.posz() || rl_dist( viewer.pos_abs(), at ) > 1 ||
        !area.inbounds( at ) || !guest_sees_tile( viewer, at ) ) {
        return std::nullopt;
    }
    const auto vp = area.veh_at( area.get_bub( at ) );
    if( !vp ) {
        return std::nullopt;
    }
    auto &car = vp->vehicle();
    if( cord.link_has_state( link_state::ups ) || cord.link_has_state( link_state::solarpack ) ||
        ( tow && cord.link_has_state( link_state::bio_cable ) ) ) {
        return std::nullopt;
    }
    if( !cord.has_no_links() && !cord.link_has_state( link_state::bio_cable ) ) {
        const auto &end = cord.link();
        if( end.realtime_chassis == car.realtime_entity_id ||
            tow != cord.link_has_state( link_state::vehicle_tow ) ||
            ( tow && ( kind == terminal::towing ) != ( end.target == link_state::vehicle_tow ) ) ||
            rl_dist( at, end.t_abs_pos + end.t_veh->coord_translate( end.t_mount ) ) > end.max_length ) {
            return std::nullopt;
        }
    }
    const int index = tow ? tow_point( car, vp->mount_pos() ) : car.avail_linkable_part( vp->mount_pos(), port );
    if( index < 0 || !car.realtime_entity_id || car.is_locked ||
        !car.is_owned_by( viewer, true ) || !realtime::vehicle_stationary_for_work( car ) ||
        !realtime::ensure_part_identity( car, index ) ) {
        return std::nullopt;
    }
    const auto &part = car.part( index );
    return vehicle_session::socket{ at, vp->mount_pos(), car.realtime_entity_id, part.realtime_part_id,
                                   kind, remove_color_tags( part.name( false ) ) };
}

static bool can_plug_in( const avatar &viewer, const item &cord, const item &device, bool solar )
{
    return &device != &cord && device.realtime_item_id && !device.is_broken() &&
           device.is_owned_by( viewer, true ) && device.get_var( "cable" ) != "plugged_in" &&
           ( !solar || viewer.is_worn( device ) );
}

static bool personal_connection( const avatar &viewer, const item &cord,
                                 const link_up_actor &method, terminal kind )
{
    if( !cord.has_flag( flag_CABLE_SPOOL ) || cord.link_has_state( link_state::vehicle_tow ) ) {
        return false;
    }
    if( kind == terminal::charger ) {
        return method.targets.count( link_state::bio_cable ) && !viewer.get_remote_fueled_bionic().is_empty() &&
               !cord.link_has_state( link_state::bio_cable );
    }
    return method.targets.count( kind == terminal::solar ? link_state::solarpack : link_state::ups ) &&
           ( cord.has_no_links() || cord.link_has_states( link_state::no_link, link_state::bio_cable ) );
}

static bool extension_fits( const avatar &viewer, const item &base, const item &extra )
{
    if( &base == &extra || !base.has_no_links() || !extra.has_no_links() ||
        !extra.realtime_item_id || extra.is_broken() || !extra.has_flag( flag_CABLE_SPOOL ) ||
        !extra.is_owned_by( viewer, true ) || viewer.is_worn( extra ) ) {
        return false;
    }
    const auto *use = extra.type->get_use( "link_up" );
    const auto *method = use ? dynamic_cast<const link_up_actor *>( use->get_actor_ptr() ) : nullptr;
    return method && method->can_extend.count( base.has_flag( flag_CABLE_SPOOL ) ?
            base.typeId().str() : "ELECTRICAL_DEVICES" );
}

static bool edit_extension( avatar &viewer, item_location base, std::uint64_t extension_id )
{
    if( !base || !base->has_no_links() ) {
        return false;
    }
    const auto pockets = base->get_contents().get_pockets( []( const item_pocket &p ) {
        return p.is_type( pocket_type::CABLE );
    } );
    if( pockets.size() != 1 ) {
        return false;
    }
    auto &pocket = *pockets.front();
    if( !extension_id ) {
        auto pieces = base->cables();
        if( pieces.empty() || pieces.size() != pocket.all_items_top().size() ) {
            return false;
        }
        item detached( *pieces.back() );
        pieces.pop_back();
        for( const item *piece : pieces ) {
            if( !detached.get_contents().insert_item( *piece, pocket_type::CABLE ).success() ) {
                return false;
            }
        }
        detached.update_link_traits();
        // Reserve the new location before removing any of the attached pieces.
        // The native inventory may otherwise spill the item into a full tile.
        if( !viewer.i_add( std::move( detached ), false, base.get_item(), nullptr, false, false ) ) {
            return false;
        }
        base->get_contents().clear_pockets_if( []( const item_pocket &p ) {
            return p.is_type( pocket_type::CABLE );
        } );
    } else {
        auto held = viewer.all_items_loc();
        held.push_back( viewer.get_wielded_item() );
        item_location extra;
        for( const auto &loc : held ) {
            if( loc && loc->realtime_item_id == extension_id ) {
                if( extra ) {
                    return false;
                }
                extra = loc;
            }
        }
        if( !extra || !extension_fits( viewer, *base, *extra ) ||
            !realtime_transfer_reachable( extra, viewer ) || base.eventually_contains( extra ) ||
            extra.eventually_contains( base ) ) {
            return false;
        }
        if( base.has_parent() && base.parent_pocket() != extra.parent_pocket() &&
            ( base.volume_capacity() < extra->volume() || base.weight_capacity() < extra->weight() ) ) {
            return false;
        }
        // Stage just the cable pocket. Do not replace the device or invalidate
        // unrelated contents when a segment fails to fit.
        item_pocket staged( pocket );
        for( const item *piece : extra->cables() ) {
            if( !staged.insert_item( *piece ).success() ) {
                return false;
            }
        }
        item segment( *extra );
        segment.get_contents().clear_pockets_if( []( const item_pocket &p ) {
            return p.is_type( pocket_type::CABLE );
        } );
        segment.reset_link();
        if( !staged.insert_item( segment ).success() ) {
            return false;
        }
        pocket = std::move( staged );
        extra.remove_item();
    }
    base->update_link_traits();
    base.on_contents_changed();
    viewer.invalidate_inventory_validity_cache();
    return true;
}

void vehicle_session::publish_links( const avatar &viewer, map &area, JsonOut &out )
{
    const auto loc = link_source( viewer );
    if( !loc || !viewer.activity.realtime_work_id ) {
        return;
    }
    // Freeze the row order until this invocation is answered. A replacement
    // part at the same mount must not inherit a pending selection.
    if( link_assignment != viewer.activity.realtime_work_id ) {
        link_assignment = viewer.activity.realtime_work_id;
        link_first = 0;
        sockets.clear();
        const auto *method = cable_method( loc );
        for( const auto &tile : area.points_in_radius( viewer.pos_bub( area ), 1 ) ) {
            for( const auto kind : { terminal::port, terminal::battery, terminal::towing, terminal::towed } ) {
                if( auto found = cable_socket( viewer, area, *loc, *method, area.get_abs( tile ), kind ) ) {
                    sockets.push_back( *found );
                }
            }
        }
        if( loc->has_no_links() ) {
            if( !loc->cables().empty() ) {
                sockets.push_back( { viewer.pos_abs(), point_rel_ms::zero, 0, 0, terminal::detach,
                                   fp3d_ui::text( "Remove cable extensions", "拆下延长线" ) } );
            }
            for( const item *extra : viewer.cache_get_items_with( flag_CABLE_SPOOL ) ) {
                if( extension_fits( viewer, *loc, *extra ) ) {
                    sockets.push_back( { viewer.pos_abs(), point_rel_ms::zero, 0, extra->realtime_item_id,
                                       terminal::extend, fp3d_ui::text( "Extend with ", "加接 " ) +
                                       remove_color_tags( extra->tname() ) } );
                }
            }
        }
        if( personal_connection( viewer, *loc, *method, terminal::charger ) ) {
            sockets.push_back( { viewer.pos_abs(), point_rel_ms::zero, 0, 0, terminal::charger,
                               fp3d_ui::text( "Cable Charger System", "仿生线缆充电系统" ) } );
        }
        for( const auto kind : { terminal::ups, terminal::solar } ) {
            if( !personal_connection( viewer, *loc, *method, kind ) ) {
                continue;
            }
            const bool solar = kind == terminal::solar;
            for( const item *device : viewer.cache_get_items_with( solar ? flag_SOLARPACK_ON : flag_IS_UPS ) ) {
                if( can_plug_in( viewer, *loc, *device, solar ) ) {
                    sockets.push_back( { viewer.pos_abs(), point_rel_ms::zero, 0, device->realtime_item_id,
                                       kind, remove_color_tags( device->tname() ) } );
                }
            }
        }
    }
    out.member( "link_job", link_assignment );
    const size_t end = std::min( link_first + link_page_size, sockets.size() );
    out.member( "link_first", link_first );
    out.member( "link_more", end < sockets.size() );
    out.member( "link_options" );
    out.start_array();
    for( size_t i = link_first; i < end; ++i ) {
        const auto &row = sockets[i];
        const auto offset = row.position - viewer.pos_abs();
        out.start_array();
        out.write( i + 1 );
        const char *role = !row.chassis ? "" :
                           row.terminal == terminal::towing ? fp3d_ui::text( " (towing)", "（牵引车）" ) :
                           row.terminal == terminal::towed ? fp3d_ui::text( " (towed)", "（被牵引车）" ) :
                           row.terminal == terminal::port ? fp3d_ui::text( " (port)", "（接口）" ) :
                           fp3d_ui::text( " (battery)", "（电池）" );
        out.write( row.name + role );
        out.write( offset.x() );
        out.write( offset.y() );
        out.end_array();
    }
    out.end_array();
}

bool vehicle_session::turn_link_page( const avatar &viewer, std::uint64_t from, bool forward )
{
    if( !link_assignment || viewer.activity.realtime_work_id != link_assignment ||
        from != link_first || !valid_peer_link( viewer ) ||
        ( forward ? link_first + link_page_size >= sockets.size() : link_first == 0 ) ) {
        return false;
    }
    link_first = forward ? link_first + link_page_size : link_first - link_page_size;
    return true;
}

bool vehicle_session::connect( avatar &viewer, map &area, std::uint64_t choice )
{
    // A delayed click on an old page cannot consume or cancel the current invocation.
    if( !link_assignment || viewer.activity.realtime_work_id != link_assignment ||
        ( choice && ( choice <= link_first || choice > link_first + link_page_size ||
                      choice > sockets.size() ) ) ) {
        return false;
    }
    auto loc = link_source( viewer );
    link_assignment = 0;
    viewer.cancel_activity();
    if( !choice || !loc ) {
        return !choice;
    }
    const auto &row = sockets[choice - 1];
    const auto *method = cable_method( loc );
    if( row.terminal == terminal::extend || row.terminal == terminal::detach ) {
        if( !edit_extension( viewer, loc, row.part ) ) {
            viewer.add_msg_if_player( m_info, fp3d_ui::text( "Check cable compatibility and storage space.",
                                      "请检查线缆兼容性和背包剩余空间。" ) );
            return false;
        }
        viewer.mod_moves( -method->move_cost );
        return true;
    }
    if( !row.chassis ) {
        if( !personal_connection( viewer, *loc, *method, row.terminal ) ) {
            return false;
        }
        if( row.terminal == terminal::charger ) {
            if( loc->has_no_links() || loc->link().realtime_supply ) {
                loc->link().target = link_state::bio_cable;
            } else {
                loc->link().source = link_state::bio_cable;
            }
        } else {
            const bool solar = row.terminal == terminal::solar;
            item *supply = nullptr;
            for( item *it : viewer.cache_get_items_with( solar ? flag_SOLARPACK_ON : flag_IS_UPS ) ) {
                if( it->realtime_item_id == row.part && can_plug_in( viewer, *loc, *it, solar ) ) {
                    if( supply ) {
                        return false;
                    }
                    supply = it;
                }
            }
            if( !supply || !realtime_transfer_reachable( item_location( viewer, supply ), viewer ) ) {
                return false;
            }
            loc->link().source = solar ? link_state::solarpack : link_state::ups;
            loc->link().realtime_supply = row.part;
            supply->set_var( "cable", "plugged_in" );
        }
        loc->update_link_traits();
        loc->process( area, &viewer, viewer.pos_bub( area ) );
        viewer.mod_moves( -method->move_cost );
        return true;
    }
    const auto now = cable_socket( viewer, area, *loc, *method, row.position, row.terminal );
    if( !now || row.chassis != now->chassis || row.part != now->part || row.mount != now->mount ) {
        return false;
    }
    const bool second = !loc->has_no_links() && !loc->link_has_state( link_state::bio_cable );
    if( second ) {
        const auto &parts = vehicles::parts::get_all();
        if( std::none_of( parts.begin(), parts.end(), [&]( const vpart_info &info ) {
            return info.base_item == loc->typeId();
        } ) ) {
            return false;
        }
    }
    const auto state = row.terminal == terminal::port ? link_state::vehicle_port :
                       row.terminal == terminal::battery ? link_state::vehicle_battery : link_state::vehicle_tow;
    const auto link = loc->link_to( area.veh_at( area.get_bub( row.position ) ), state );
    if( !link.success() ) {
        return false;
    }
    viewer.mod_moves( -method->move_cost );
    if( second ) {
        // The native vehicle pair now owns the two cable parts.
        loc.remove_item();
    } else {
        auto &end = loc->link();
        end.realtime_chassis = row.chassis;
        end.realtime_socket = row.part;
        if( row.terminal == terminal::towing ) {
            end.source = link_state::vehicle_tow;
            end.target = link_state::no_link;
        }
        loc->process( area, &viewer, viewer.pos_bub( area ) );
    }
    return true;
}

namespace
{
// Only immediate native switches. Dialogs and other nested menus must never
// run on the host's display on behalf of another player.
bool simple_switch( const std::string &action )
{
    static const std::vector<std::string> switches = {
        "TOGGLE_CAMERA", "TOGGLE_REACTOR", "TOGGLE_HEADLIGHT", "TOGGLE_WIDE_HEADLIGHT",
        "TOGGLE_HALF_OVERHEAD_LIGHT", "TOGGLE_OVERHEAD_LIGHT", "TOGGLE_AISLE_LIGHT",
        "TOGGLE_DOME_LIGHT", "TOGGLE_ATOMIC_LIGHT", "TOGGLE_STEREO", "TOGGLE_CHIMES",
        "TOGGLE_FRIDGE", "TOGGLE_FREEZER", "TOGGLE_ARCADE", "TOGGLE_SPACE_HEATER", "TOGGLE_HEATED_TANK",
        "TOGGLE_COOLER", "TOGGLE_RECHARGER", "TOGGLE_PLOW", "TOGGLE_REAPER",
        "TOGGLE_PLANTER", "TOGGLE_SCOOP", "TOGGLE_WATER_PURIFIER", "TOGGLE_SMART_ENGINE_CONTROLLER"
    };
    return std::find( switches.begin(), switches.end(), action ) != switches.end();
}

// The dashboard station binds both the occupied seat and its controls.
// Keep the activity row after the immediate switches so their indices stay stable.
static int locked_station( vehicle &car, map &area, const avatar &viewer )
{
    if( !car.is_locked || !viewer.in_vehicle || viewer.controlling_vehicle ||
        viewer.is_underwater() || viewer.is_mounted() || !car.is_owned_by( viewer, true ) ||
        !realtime::vehicle_stationary_for_work( car ) || car.get_driver( area ) ) {
        return -1;
    }
    const int seat = realtime::passenger_seat( car, viewer );
    return seat < 0 ? -1 : car.avail_part_with_feature( car.part( seat ).mount, "CONTROLS" );
}

std::vector<vehicle_device> devices_for( vehicle &car, map &area, const avatar &viewer,
        std::vector<veh_menu_item> *actions = nullptr )
{
    veh_menu menu( car, "" );
    car.build_electronics_menu( area, menu );
    std::vector<vehicle_device> result;
    for( const auto &entry : menu.get_items() ) {
        if( entry._hotkey_action && entry._on_submit && simple_switch( *entry._hotkey_action ) ) {
            result.push_back( { *entry._hotkey_action, remove_color_tags( entry._text ),
                                entry._enabled && !( entry._check_locked && car.is_locked ) } );
            if( actions ) {
                actions->push_back( entry );
            }
        }
    }
    if( realtime::driven_vehicle( area, viewer ) == &car ) {
        if( car.engine_on && !car.skidding && !car.is_towed() ) {
            if( !car.rotors.empty() ) {
                result.push_back( { "FLIGHT_UP", fp3d_ui::text( "Take off / ascend", "起飞 / 上升" ), true } );
                if( car.is_flying_in_air() ) {
                    result.push_back( { "FLIGHT_DOWN", fp3d_ui::text( "Descend / land", "下降 / 着陆" ), true } );
                }
            }
            result.push_back( { "CRUISE_UP", fp3d_ui::text( "Increase cruise speed", "提高巡航目标速度" ), true } );
            result.push_back( { "CRUISE_DOWN", fp3d_ui::text( "Decrease cruise speed", "降低巡航目标速度" ), true } );
        }
        if( car.realtime_cruise_controls ) {
            result.push_back( { "CRUISE_CANCEL", fp3d_ui::text( "Cancel cruise", "取消巡航" ), true } );
        }
    }
    if( locked_station( car, area, viewer ) >= 0 ) {
        result.push_back( { "HOTWIRE", fp3d_ui::text( "Hotwire", "车辆接线" ),
                            !viewer.activity && hotwire_car_activity_actor::has_tools( viewer ) } );
    }
    return result;
}
}

namespace
{
bool access_work_site( const avatar &you, map &here, const tripoint_abs_ms &site )
{
    if( !get_creature_tracker().continuous_projection() || you.is_mounted() ||
        you.is_hauling() || you.is_underwater() || you.is_dead_state() || you.in_sleep_state() ||
        site.z() != you.posz() || !here.inbounds( site ) || square_dist( site, you.pos_abs() ) > 1 ||
        !guest_sees_tile( you, site ) ) {
        return false;
    }
    const auto vp = here.veh_at( site );
    if( !vp ) {
        return false;
    }
    const auto &car = vp->vehicle();
    return ( !you.in_vehicle || &car == realtime::passenger_vehicle( here, you ) ) &&
           car.realtime_entity_id && !car.is_appliance() && !car.is_locked &&
           car.is_owned_by( you, true ) && realtime::vehicle_stationary_for_work( car );
}

bool lift_available( avatar &you, map &here, vehicle &car, const vpart_info &info,
                     const tripoint_bub_ms &tile )
{
    if( !info.has_flag( "NEEDS_JACKING" ) ) {
        item base( info.base_item );
        return you.can_lift( base ) || you.best_nearby_lifting_assist( tile ) >= base.weight();
    }
    if( here.ter( tile )->has_flag( ter_furn_flag::TFLAG_LIQUID ) ) {
        return false;
    }
    const units::quantity<double, units::mass::unit_type> mass =
        std::min( car.total_mass( here ), 8500_kilogram );
    const int needed = std::ceil( mass / lifting_quality_to_mass( 1 ) );
    const quality_id jack( "JACK" );
    const auto from = you.pos_bub( here );
    if( you.can_lift( car, here ) || you.max_quality( jack ) >= needed ||
        map_selector( from, PICKUP_RANGE ).max_quality( jack ) >= needed ||
        vehicle_selector( here, from, 2, true, car ).max_quality( jack ) >= needed ) {
        return true;
    }
    for( const vpart_reference &vp : car.get_avail_parts( "SELF_JACK" ) ) {
        if( vp.part().get_base().has_quality( quality_id( "SELF_JACK" ), needed ) ) {
            return true;
        }
    }
    return false;
}

// Apply the manual workbench rules to the requesting character. Never prompt
// the local player to authorize theft, damage aircraft, or choose components.
bool install_allowed( const avatar &you, vehicle &car, const point_rel_ms &mount,
                      const vpart_info &info )
{
    if( info.has_flag( "NO_INSTALL_PLAYER" ) || car.has_engine_conflict( info ) ||
        car.would_install_prevent_flyable( info, you ) ) {
        return false;
    }
    bool tank = false;
    for( int index : car.parts_at_relative( mount, true ) ) {
        const auto &part = car.part( index );
        if( part.has_flag( vp_flag::carried_flag ) ||
            ( info.has_flag( "TURRET" ) && part.is_turret() ) ) {
            return false;
        }
        tank |= part.is_tank();
    }
    if( !tank && info.has_flag( "FUNNEL" ) ) {
        return false;
    }
    const auto skill = you.get_knowledge_level( skill_id( "mechanics" ) );
    if( info.has_flag( "ENGINE" ) && info.has_flag( "E_HIGHER_SKILL" ) ) {
        int count = 0;
        for( const vpart_reference &engine : car.get_avail_parts( "ENGINE" ) ) {
            if( engine.has_feature( "E_HIGHER_SKILL" ) ) {
                ++count;
            }
        }
        if( count > 1 || ( count && skill < 8 ) ) {
            return false;
        }
    }
    if( info.has_flag( "STEERABLE" ) ) {
        std::set<int> axles;
        for( int p : car.steering ) {
            if( !car.part( p ).info().has_flag( "TRACKED" ) ) {
                axles.insert( car.part( p ).mount.x() );
            }
        }
        if( !axles.empty() && !axles.count( mount.x() ) &&
            skill < static_cast<int>( axles.size() ) + 5 ) {
            return false;
        }
    }
    return true;
}
} // namespace

bool check_peer_vehicle_job( avatar &you, map &here, player_activity &work, bool requirements )
{
    if( work.id().str() == "ACT_BIKERACK_RACKING" || work.id().str() == "ACT_BIKERACK_UNRACKING" ) {
        // The native actor binds chassis, exact rack and part IDs, and both poses.
        // Keep checking guest access as well, including the separate vehicle before loading.
        if( you.in_vehicle || &here != &get_map() || !access_work_site( you, here, work.placement ) ) {
            return false;
        }
        if( work.id().str() == "ACT_BIKERACK_UNRACKING" ) {
            return dynamic_cast<const bikerack_unracking_activity_actor *>( work.get_actor() ) != nullptr;
        }
        if( !dynamic_cast<const bikerack_racking_activity_actor *>( work.get_actor() ) ||
            work.coords.size() != 1 || !here.inbounds( work.coords.front() ) ) {
            return false;
        }
        const auto load = here.veh_at( work.coords.front() );
        return load && !load->vehicle().is_locked && load->vehicle().is_owned_by( you, true ) &&
               realtime::vehicle_stationary_for_work( load->vehicle() );
    }
    if( ( work.index != 'r' && work.index != 'i' && work.index != 'o' ) ||
        !access_work_site( you, here, work.placement ) ||
        !realtime::validate_vehicle_work( you, here, work ) ) {
        return false;
    }
    auto &car = here.veh_at( work.placement )->vehicle();
    const auto &part = car.part( work.values[6] );
    const auto &info = vpart_id( work.str_values[0] ).obj();
    const bool install = work.index == 'i';
    const bool remove = work.index == 'o';
    const bool replace = work.index == 'r' && part.is_broken();
    const point_rel_ms mount( work.values[4], work.values[5] );
    if( install && mount != part.mount ) {
        // Bind an extension to a real supporting frame and the adjacent empty
        // mount, even on a rotated chassis whose world tiles are rounded.
        const auto offset = mount - part.mount;
        if( info.location != "structure" || part.info().location != "structure" ||
            std::abs( offset.x() ) + std::abs( offset.y() ) != 1 ||
            !car.parts_at_relative( mount, true ).empty() ||
            !guest_sees_tile( you, work.coords.front() ) ) {
            return false;
        }
    }
    if( part.has_flag( vp_flag::carried_flag ) ||
        ( car.has_part( "NO_MODIFY_VEHICLE" ) && !info.has_flag( "SIMPLE_PART" ) &&
          !( remove && info.has_flag( "SMASH_REMOVE" ) ) ) ||
        ( install && !install_allowed( you, car, mount, info ) ) ||
        ( remove && ( info.has_flag( "NO_UNINSTALL" ) ||
                      car.would_removal_prevent_flyable( part, you ) ) ) ||
        ( work.index == 'r' && car.would_repair_prevent_flyable( part, you ) ) ) {
        return false;
    }
    if( !requirements || you.has_trait( trait_id( "DEBUG_HS" ) ) ) {
        return true;
    }
    if( !you.meets_skill_requirements( install || replace ? info.install_skills :
                                      remove ? info.removal_skills : info.repair_skills ) ||
        ( ( install || remove || ( replace && info.has_flag( "NEEDS_JACKING" ) ) ) &&
          !lift_available( you, here, car, info, here.get_bub( install ? work.coords.front() : work.placement ) ) ) ) {
        return false;
    }
    const auto req = install || replace ? info.install_requirements() :
                     remove ? info.removal_requirements() :
                     info.repair_requirements() * part.get_base().repairable_levels();
    return req.can_make_with_inventory( you.crafting_inventory(), is_crafting_component, 1,
                                        craft_flags::none, false );
}

// Store only the installed part identity across menu frames. A grid may
// be rebuilt while the player is choosing a game.
static item_location peer_arcade( avatar &viewer, map &here, const tripoint_abs_ms &site )
{
    if( viewer.in_vehicle || viewer.is_hauling() || site.z() != viewer.posz() ||
        square_dist( viewer.pos_abs(), site ) > 1 || !here.inbounds( site ) ||
        !guest_sees_tile( viewer, site ) ) {
        return {};
    }
    const auto vp = here.veh_at( site );
    if( !vp || !vp->vehicle().is_appliance() || !vp->vehicle().is_owned_by( viewer, true ) ) {
        return {};
    }
    const auto arcade = vp->avail_part_with_feature( "ARCADE" );
    return arcade ? arcade->vehicle().part_base( arcade->part_index() ) : item_location();
}

static bool select_install_options( player_activity &job, const JsonObject &obj )
{
    if( job.id().str() != "ACT_VEHICLE" || job.index != 'i' ) {
        return !obj.has_member( "variant" ) && !obj.has_member( "heading" );
    }
    const auto &info = vpart_id( job.str_values[0] ).obj();
    if( obj.has_member( "variant" ) ) {
        const auto variant = obj.get_string( "variant" );
        if( !info.variants.count( variant ) ) {
            return false;
        }
        job.str_values[1] = variant;
    }
    if( info.has_flag( VPFLAG_CONE_LIGHT ) || info.has_flag( VPFLAG_WIDE_CONE_LIGHT ) ||
        info.has_flag( VPFLAG_HALF_CIRCLE_LIGHT ) ) {
        const int heading = obj.get_int( "heading", -1 );
        if( heading < 0 || heading >= 360 ) {
            return false;
        }
        job.values[7] = heading;
    } else if( obj.has_member( "heading" ) ) {
        return false;
    }
    return true;
}

struct vehicle_work_offer {
    tripoint_abs_ms site;
    std::string arcade;
    std::vector<player_activity> jobs;
};

std::string inventory_session::vehicle_work( avatar &viewer, map &here, const JsonObject &obj,
        bool start )
{
    const auto request = obj.get_member( "request" ).get_uint64();
    std::ostringstream response;
    response << "garage:";
    JsonOut out( response );
    out.start_object();
    out.member( "request", request );
    if( start ) {
        const auto revision = obj.get_member( "offer" ).get_uint64();
        const int row = obj.get_int( "row" );
        bool accepted = false;
        if( garage && revision == garage_revision && !garage->arcade.empty() ) {
            auto offered = std::move( garage );
            const auto cabinet = peer_arcade( viewer, here, offered->site );
            if( !viewer.activity && row >= 0 && row <= portable_program_count &&
                veh_utils::arcade_site( viewer, here, cabinet ) == offered->arcade ) {
                player_activity job( activity_id( row ? "ACT_GAME" : "ACT_GENERIC_GAME" ),
                                     to_moves<int>( row ? 15_minutes : 1_hours ), row ? -1 : 0, 0, "gaming" );
                job.values = { row };
                job.placement = viewer.pos_abs();
                if( veh_utils::bind_arcade( job, viewer, here, cabinet, row ? portable_program( row ) : "null" ) ) {
                    viewer.assign_activity( job );
                    accepted = viewer.activity.id() == job.id();
                    if( accepted && row ) {
                        out.member( "program", row );
                    }
                }
            }
        } else if( garage && revision == garage_revision && row >= 0 &&
                   static_cast<size_t>( row ) < garage->jobs.size() ) {
            // Consume once even if another player changed the mount or the tools.
            auto offered = std::move( garage );
            auto &job = offered->jobs[row];
            viewer.invalidate_crafting_inventory();
            if( !viewer.activity && job.id() == activity_id( "ACT_VEHICLE_FOLD" ) ) {
                if( !viewer.in_vehicle && access_work_site( viewer, here, offered->site ) &&
                    realtime::validate_fold_work( viewer, here, job ) &&
                    &here.veh_at( offered->site )->vehicle() == &here.veh_at( job.placement )->vehicle() ) {
                    viewer.assign_activity( vehicle_folding_activity_actor( here.veh_at( job.placement )->vehicle() ) );
                    accepted = viewer.activity.id() == job.id();
                }
            } else if( !viewer.activity && select_install_options( job, obj ) &&
                       check_peer_vehicle_job( viewer, here, job, true ) ) {
                viewer.assign_activity( job );
                accepted = viewer.activity.id() == job.id();
            }
        }
        out.member( "started", accepted );
        out.end_object();
        return response.str();
    }
    const tripoint_abs_ms site( obj.get_int( "x" ), obj.get_int( "y" ), obj.get_int( "z" ) );
    garage = std::make_shared<vehicle_work_offer>();
    job_page window( obj );
    const bool workbench = obj.get_bool( "workbench", false );
    const std::string search = workbench ? obj.get_string( "search", "" ) : "";
    const std::string section = workbench ? obj.get_string( "section", "" ) : "";
    if( search.size() >= 128 || ( !section.empty() && section != "i" && section != "r" && section != "o" ) ) {
        return {};
    }
    std::vector<std::string> details;
    out.member( "offer", ++garage_revision );
    out.member( "rows" );
    out.start_array();
    if( !viewer.activity ) {
        const auto cabinet = peer_arcade( viewer, here, site );
        garage->arcade = veh_utils::arcade_site( viewer, here, cabinet );
        if( !garage->arcade.empty() ) {
            garage->site = site;
            for( int choice = 0; choice <= portable_program_count; ++choice ) {
                out.start_array();
                out.write( "arcade" );
                out.write( choice );
                out.write( true );
                out.end_array();
            }
        }
    }
    const bool available = garage->arcade.empty() && !viewer.activity &&
                           access_work_site( viewer, here, site );
    if( available ) {
        const auto vp = here.veh_at( site );
        auto &car = vp->vehicle();
        const auto mount = vp->mount_pos();
        viewer.invalidate_crafting_inventory();
        const auto &inv = viewer.crafting_inventory();
        if( !viewer.in_vehicle && car.is_foldable() ) {
            player_activity fold( activity_id( "ACT_VEHICLE_FOLD" ), to_moves<int>( car.folding_time() ) );
            if( realtime::bind_fold_work( viewer, here, car, fold ) && window.take() ) {
                garage->site = site;
                garage->jobs.emplace_back( std::move( fold ) );
                out.start_array();
                out.write( "f" );
                out.write( "" );
                out.write( true );
                out.end_array();
            }
        }
        const auto rack = vp->avail_part_with_feature( "BIKE_RACK_VEH" );
        if( rack && &here == &get_map() ) {
            const auto offer_rack = [&]( player_activity job, const std::string &name, vehicle *load ) {
                if( window.full() || name.empty() || name.size() > 512 ) {
                    return;
                }
                job.placement = site;
                if( load ) {
                    job.coords = { load->abs_part_pos( load->part( 0 ) ) };
                }
                if( !check_peer_vehicle_job( viewer, here, job, true ) || !window.take() ) {
                    return;
                }
                out.start_array();
                out.write( load ? "rack" : "unrack" );
                out.write( name );
                out.write( true );
                out.end_array();
                garage->jobs.emplace_back( std::move( job ) );
            };
            const int index = rack->part_index();
            for( const auto &candidate : car.find_vehicles_to_unrack( index, false ) ) {
                offer_rack( player_activity( bikerack_unracking_activity_actor( car, candidate.parts,
                                             candidate.racks ) ), candidate.name, nullptr );
            }
            for( const auto &candidate : car.find_vehicles_to_rack( &here, index ) ) {
                if( !candidate.veh || !candidate.veh->realtime_entity_id ) {
                    continue;
                }
                bool duplicate = false;
                for( const auto &part : car.get_any_parts( "BIKE_RACK_VEH" ) ) {
                    for( const auto &existing : car.find_vehicles_to_unrack( part.part_index(), false ) ) {
                        duplicate |= existing.name == candidate.name;
                    }
                }
                if( !duplicate ) {
                    offer_rack( player_activity( bikerack_racking_activity_actor( car, *candidate.veh,
                                                 candidate.racks ) ), candidate.name, candidate.veh );
                }
            }
        }
        const auto add = [&]( char op, int idx, const vpart_info &info, time_duration duration,
                              const point_rel_ms &where ) {
            if( window.full() || duration < 0_seconds ) {
                return;
            }
            if( viewer.has_trait( trait_id( "DEBUG_HS" ) ) ) {
                duration = 1_seconds;
            }
            player_activity job( activity_id( "ACT_VEHICLE" ), std::max( 1, to_moves<int>( duration ) ), op );
            job.values = { 0, 0, -where.x(), -where.y(), where.x(), where.y(), idx };
            job.str_values = { info.id.str(), info.variant_default };
            if( op == 'i' ) {
                job.values.push_back( 0 );
            }
            if( !realtime::bind_vehicle_work( viewer, here, car, job ) || job.placement != site ||
                !check_peer_vehicle_job( viewer, here, job, false ) || !window.take() ) {
                return;
            }
            const bool enabled = check_peer_vehicle_job( viewer, here, job, true );
            if( workbench ) {
                const auto &part = car.part( idx );
                const bool replace = op == 'i' || ( op == 'r' && part.is_broken() );
                const auto &skills = replace ? info.install_skills :
                                     op == 'o' ? info.removal_skills : info.repair_skills;
                const auto req = replace ? info.install_requirements() :
                                 op == 'o' ? info.removal_requirements() :
                                 info.repair_requirements() * part.get_base().repairable_levels();
                std::string note = realtime::work_time_text( job.moves_total, viewer.get_speed() );
                for( const auto &skill : skills ) {
                    note += "\n" + colorize( skill.first->name() + " " + std::to_string( skill.second ),
                                             viewer.get_knowledge_level( skill.first ) >= skill.second ? c_green : c_red );
                }
                req.can_make_with_inventory( inv, is_crafting_component, 1, craft_flags::none, false );
                for( const auto &line : req.get_folded_tools_list( 46, c_white, inv ) ) {
                    note += "\n" + line;
                }
                for( const auto &line : req.get_folded_components_list( 46, c_white, inv, is_crafting_component ) ) {
                    note += "\n" + line;
                }
                if( !enabled && ( op == 'i' || op == 'o' || ( replace && info.has_flag( "NEEDS_JACKING" ) ) ) &&
                    !lift_available( viewer, here, car, info, here.get_bub( op == 'i' ? job.coords.front() : site ) ) ) {
                    note += "\n" + colorize( fp3d_ui::text( "Insufficient lifting capacity.", "起重能力不足。" ), c_red );
                }
                details.resize( garage->jobs.size() );
                details.emplace_back( std::move( note ) );
            }
            out.start_array();
            out.write( std::string( 1, op ) );
            out.write( info.id.str() );
            out.write( enabled );
            if( where != mount ) {
                const auto delta = job.coords.front() - site;
                out.write( delta.x() );
                out.write( delta.y() );
            }
            out.end_array();
            garage->jobs.emplace_back( std::move( job ) );
        };
        for( const int idx : car.parts_at_relative( mount, true ) ) {
            const auto &part = car.part( idx );
            if( part.hidden || part.removed || part.is_fake ) {
                continue;
            }
            const auto &info = part.info();
            if( part.is_broken() || part.is_repairable() ) {
                add( 'r', idx, info, part.is_broken() ? info.install_time( viewer ) :
                     info.repair_time( viewer ) * part.get_base().repairable_levels(), mount );
            }
            add( 'o', idx, info, info.removal_time( viewer ), mount );
        }
        // Keep usable parts and adjacent frame extensions on the first pages.
        // Missing parts are still inspectable in the full workshop.
        std::vector<const vpart_info *> missing;
        int support = -1;
        for( const int idx : car.parts_at_relative( mount, true ) ) {
            const auto &part = car.part( idx );
            if( !part.removed && !part.is_fake && part.info().location == "structure" ) {
                support = idx;
                break;
            }
        }
        std::vector<const vpart_info *> frames;
        for( const auto &info : vehicles::parts::get_all() ) {
            if( info.has_flag( "NO_INSTALL_HIDDEN" ) || info.has_flag( VPFLAG_APPLIANCE ) ||
                ( !search.empty() && !lcmatch( info.name(), search ) ) ) {
                continue;
            }
            if( !inv.has_amount( info.base_item, 1, false ) ) {
                if( workbench ) {
                    missing.push_back( &info );
                }
                continue;
            }
            if( car.can_mount( mount, info ).success() ) {
                add( 'i', vp->part_index(), info, info.install_time( viewer ), mount );
            }
            if( support >= 0 && info.location == "structure" ) {
                frames.push_back( &info );
            }
        }
        for( const auto &delta : { point_rel_ms::north, point_rel_ms::east,
                                   point_rel_ms::south, point_rel_ms::west } ) {
            const auto next = mount + delta;
            if( frames.empty() || !car.parts_at_relative( next, true ).empty() ) {
                continue;
            }
            const auto dest = realtime::vehicle_work_site( here, car, next );
            if( !here.inbounds( dest ) || here.get_abs( dest ) == site ||
                square_dist( viewer.pos_bub( here ), dest ) > 1 ) {
                continue;
            }
            for( const auto *info : frames ) {
                if( car.can_mount( next, *info ).success() ) {
                    add( 'i', support, *info, info->install_time( viewer ), next );
                }
            }
        }
        for( const auto *info : missing ) {
            if( window.full() ) {
                break;
            }
            if( car.can_mount( mount, *info ).success() ) {
                add( 'i', vp->part_index(), *info, info->install_time( viewer ), mount );
            }
        }
    }
    out.end_array();
    if( available && workbench ) {
        const auto vp = here.veh_at( site );
        const auto &car = vp->vehicle();
        vehicle_workbench view;
        view.read_vehicle( here, car );
        if( view.parts.size() <= 4096 ) {
            out.member( "car", car.name );
            out.member( "mx", vp->mount_pos().x() );
            out.member( "my", vp->mount_pos().y() );
            out.member( "components" );
            out.start_array();
            for( const auto &p : view.parts ) {
                const auto pos = here.get_abs( car.bub_part_pos( here, p.index ) );
                const auto cell = here.inbounds( pos ) ? here.veh_at( pos ) : optional_vpart_position( std::nullopt );
                const bool reach = cell && &cell->vehicle() == &car && cell->mount_pos().raw() == p.mount &&
                                   square_dist( viewer.pos_abs(), pos ) <= 1 && guest_sees_tile( viewer, pos );
                out.start_array();
                out.write( p.index );
                out.write( p.mount.x );
                out.write( p.mount.y );
                out.write( p.type );
                out.write( p.variant );
                out.write( p.hp );
                out.write( p.broken );
                out.write( p.open );
                out.write( reach ? pos.x() - site.x() : 99 );
                out.write( reach ? pos.y() - site.y() : 99 );
                out.end_array();
            }
            out.end_array();
            // Keep the ten component fields intact for older clients.
            out.member( "summary", view.summary );
            out.member( "part_status" );
            out.start_array();
            for( const auto &p : view.parts ) {
                out.start_array();
                out.write( p.label );
                out.write( p.detail );
                out.write( p.leaking );
                out.end_array();
            }
            out.end_array();
            details.resize( garage->jobs.size() );
            out.member( "work_details", details );
            out.member( "search", search );
            out.member( "section", section );
            out.member( "targets" );
            out.start_array();
            for( const auto &job : garage->jobs ) {
                out.write( job.id() == activity_id( "ACT_VEHICLE" ) && job.values.size() >= 7 &&
                           ( job.index == 'r' || job.index == 'o' ) ? job.values[6] : -1 );
            }
            out.end_array();
        }
    }
    window.write( out );
    out.end_object();
    return response.str();
}

void vehicle_session::publish( avatar &viewer, map &area, JsonOut &out, const fp3d_hud::data &hud )
{
    if( !hud.driving || viewer.is_dead_state() ) {
        station.reset();
        current.vehicle_id = 0;
        return;
    }
    const fp3d_interaction::vehicle_panel_target target( viewer, area, viewer.pos_bub( area ), true );
    vehicle *car = target.resolve( viewer, area );
    if( !car || !car->realtime_entity_id ) {
        station.reset();
        current.vehicle_id = 0;
        return;
    }
    const auto &status = *hud.driving;
    auto devices = devices_for( *car, area, viewer );
    const int kmh = status.controlling && !car->is_flying_in_air() ? realtime::autodrive_kmh( viewer ) : 0;
    const bool navigating = kmh && fp3d_interaction::navigating( viewer );
    if( !station || station->resolve( viewer, area ) != car ||
        current.vehicle_id != car->realtime_entity_id ||
        current.controls != status.controlling || devices != current.devices ||
        current.navigating != navigating || ( current.autodrive_kmh == 0 ) != ( kmh == 0 ) ) {
        ++current.revision;
        current.vehicle_id = car->realtime_entity_id;
        current.controls = status.controlling;
        current.devices = std::move( devices );
        station = target;
    }
    current.autodrive_kmh = kmh;
    current.navigating = navigating;
    out.member( "dashboard" );
    out.start_object();
    out.member( "id", current.vehicle_id );
    out.member( "revision", current.revision );
    out.member( "name", status.name );
    out.member( "speed", status.speed );
    out.member( "cruise", status.cruise );
    out.member( "fraction", status.speed_fraction );
    out.member( "controlling", status.controlling );
    if( kmh ) {
        out.member( "autodrive_kmh", kmh );
        out.member( "navigating", navigating );
    }
    out.member( "status", status.status );
    // Leave the device rows backward compatible. Bind flight controls to the
    // same revision-checked rows as the device menu, never to translated text.
    for( size_t i = 0; i < current.devices.size(); ++i ) {
        const auto &device = current.devices[i];
        if( device.enabled && ( device.action == "FLIGHT_UP" || device.action == "FLIGHT_DOWN" ) ) {
            out.member( device.action, static_cast<int>( i ) );
        }
    }
    out.member( "devices" );
    out.start_array();
    for( const auto &device : current.devices ) {
        out.start_array();
        out.write( device.label );
        out.write( device.enabled );
        out.end_array();
    }
    out.end_array();
    out.end_object();
}

bool vehicle_session::execute( avatar &viewer, map &area, std::uint64_t vehicle_id,
                               std::uint64_t revision, int row )
{
    if( !vehicle_id || vehicle_id != current.vehicle_id || revision != current.revision ||
        !station || viewer.is_dead_state() || viewer.in_sleep_state() || viewer.activity ) {
        return false;
    }
    vehicle *car = station->resolve( viewer, area );
    if( !car || car->realtime_entity_id != vehicle_id ||
        current.controls != ( realtime::driven_vehicle( area, viewer ) == car ) ) {
        return false;
    }
    if( row == -1 ) {
        // As in the native Let go action, release only this driver's
        // controls. The regular interact key may also eject a parked rider.
        if( current.controls ) {
            realtime::cancel_cruise( *car );
            viewer.controlling_vehicle = false;
            car->stop_autodriving( false );
            station.reset();
            return true;
        }
        const auto at = area.get_abs( station->position( viewer, area ) );
        station.reset();
        return realtime::interact_with_vehicle_controls( viewer, area, at );
    }
    if( row < 0 || static_cast<size_t>( row ) >= current.devices.size() ||
        !current.devices[row].enabled ) {
        return false;
    }
    std::vector<veh_menu_item> actions;
    if( devices_for( *car, area, viewer, &actions ) != current.devices ) {
        return false;
    }
    const auto &id = current.devices[row].action;
    if( id == "FLIGHT_UP" || id == "FLIGHT_DOWN" ) {
        using fp3d_interaction::driving_action;
        return station->apply_driving_action( viewer, area, id == "FLIGHT_UP" ?
                                             driving_action::ascend : driving_action::descend );
    }
    if( id == "CRUISE_UP" || id == "CRUISE_DOWN" || id == "CRUISE_CANCEL" ) {
        using fp3d_interaction::driving_action;
        const auto change = id == "CRUISE_UP" ? driving_action::cruise_up :
                            id == "CRUISE_DOWN" ? driving_action::cruise_down : driving_action::cancel_cruise;
        return station->apply_driving_action( viewer, area, change );
    }
    if( id == "HOTWIRE" ) {
        const int control = locked_station( *car, area, viewer );
        if( control < 0 ) {
            return false;
        }
        station.reset();
        viewer.assign_activity( hotwire_car_activity_actor(
                                    hotwire_car_activity_actor::work_cost( viewer ), *car, control ) );
        return viewer.activity.id().str() == "ACT_HOTWIRE_CAR";
    }
    const auto &item = actions.at( row );
    if( item._check_theft && !car->handle_potential_theft( viewer, true, false ) ) {
        return false;
    }
    station.reset();
    item._on_submit();
    car->refresh();
    area.invalidate_visibility_cache();
    area.invalidate_map_cache( viewer.posz() );
    return true;
}

std::optional<int> vehicle_dashboard::flight_row( bool up ) const
{
    if( controls ) {
        for( size_t i = 0; i < devices.size(); ++i ) {
            if( devices[i].enabled && devices[i].action == ( up ? "FLIGHT_UP" : "FLIGHT_DOWN" ) ) {
                return static_cast<int>( i );
            }
        }
    }
    return std::nullopt;
}

bool vehicle_dashboard::read( const JsonObject &hud, fp3d_hud::data &data )
{
    if( !hud.has_member( "dashboard" ) ) {
        *this = {};
        data.driving.reset();
        return true;
    }
    const auto obj = hud.get_object( "dashboard" );
    obj.allow_omitted_members();
    fp3d_hud::vehicle_view status;
    vehicle_dashboard next;
    next.vehicle_id = obj.get_member( "id" ).get_uint64();
    next.revision = obj.get_member( "revision" ).get_uint64();
    status.name = obj.get_string( "name" );
    status.speed = obj.get_string( "speed" );
    status.cruise = obj.get_string( "cruise" );
    status.speed_fraction = obj.get_float( "fraction" );
    status.controlling = obj.get_bool( "controlling" );
    next.controls = status.controlling;
    next.autodrive_kmh = obj.get_int( "autodrive_kmh", 0 );
    next.navigating = obj.get_bool( "navigating", false );
    if( ( next.autodrive_kmh && ( !next.controls || !realtime::valid_autodrive_kmh( next.autodrive_kmh ) ) ) ||
        ( next.navigating && !next.autodrive_kmh ) ) {
        return false;
    }
    if( !next.vehicle_id || !next.revision || !std::isfinite( status.speed_fraction ) ||
        status.speed_fraction < 0.f || status.speed_fraction > 1.f || status.name.size() > 512 ||
        status.speed.size() > 128 || status.cruise.size() > 128 ) {
        return false;
    }
    for( const std::string line : obj.get_array( "status" ) ) {
        if( line.size() > 512 || status.status.size() >= 128 ) {
            return false;
        }
        status.status.push_back( line );
    }
    for( const JsonArray row : obj.get_array( "devices" ) ) {
        if( row.size() != 2 || next.devices.size() >= 64 || row.get_string( 0 ).size() > 512 ) {
            return false;
        }
        next.devices.push_back( { {}, row.get_string( 0 ), row[1].get_bool() } );
    }
    for( const char *key : { "FLIGHT_UP", "FLIGHT_DOWN" } ) {
        if( obj.has_member( key ) ) {
            const int row = obj.get_int( key );
            if( !next.controls || row < 0 || static_cast<size_t>( row ) >= next.devices.size() ||
                !next.devices[row].enabled || !next.devices[row].action.empty() ) {
                return false;
            }
            next.devices[row].action = key;
        }
    }
    status.flight_ready = next.flight_row( true ).has_value();
    status.airborne = next.flight_row( false ).has_value();
    if( status.airborne && !status.flight_ready ) {
        return false;
    }
    *this = std::move( next );
    data.driving = std::move( status );
    return true;
}
}
