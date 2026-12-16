#include "handle_liquid.h"
#include "realtime_item_work.h"
#include "realtime_vat.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include "fp3d_compositor.h"
#endif

#include <algorithm>
#include <cstddef>
#include <functional>
#include <iterator>
#include <list>
#include <optional>
#include <ostream>
#include <set>
#include <string>
#include <vector>

#include "action.h"
#include "activity_actor_definitions.h"
#include "cached_options.h"
#include "cata_utility.h"
#include "character.h"
#include "color.h"
#include "coordinates.h"
#include "creature_tracker.h"
#include "debug.h"
#include "enums.h"
#include "fp3d_ui_language.h"
#include "game_inventory.h"
#include "iexamine.h"
#include "item.h"
#include "item_location.h"
#include "itype.h"
#include "line.h"
#include "map.h"
#include "map_iterator.h"
#include "mapdata.h"
#include "map_selector.h"
#include "messages.h"
#include "monster.h"
#include "output.h"
#include "player_activity.h"
#include "realtime_modal_input.h"
#include "realtime_vehicle.h"
#include "string_formatter.h"
#include "translations.h"
#include "type_id.h"
#include "uilist.h"
#include "units.h"
#include "units_utility.h"
#include "veh_interact.h"
#include "veh_utils.h"
#include "vehicle.h"
#include "vehicle_selector.h"
#include "vpart_position.h"
#include "vpart_range.h"

#define dbg(x) DebugLog((x),D_GAME) << __FILE__ << ":" << __LINE__ << ": "

static const activity_id ACT_FILL_LIQUID( "ACT_FILL_LIQUID" );
static const flag_id json_flag_FROM_FROZEN_LIQUID( "FROM_FROZEN_LIQUID" );

// Keep the original serialized liquid at slot zero. The next fields describe
// the source and destination independently of stack order and vehicle indices.
static void bind_liquid_vehicle( player_activity &act, const vehicle &veh, int index )
{
    map &here = get_map();
    vehicle *live = here.realtime_vehicle_by_id( veh.realtime_entity_id );
    if( live != &veh || ( index != -1 && !realtime::ensure_part_identity( *live, index ) ) ) {
        return;
    }
    act.str_values.push_back( std::to_string( veh.realtime_entity_id ) );
    act.str_values.push_back( index == -1 ? "all" :
                              std::to_string( veh.part( index ).realtime_part_id ) );
    if( index >= 0 ) {
        act.coords.back() = here.get_abs( veh.bub_part_pos( here, index ) );
    } else {
        // A chassis pivot isn't necessarily occupied by a part.
        for( int i = 0; i < veh.part_count(); ++i ) {
            if( !veh.part( i ).removed && !veh.part( i ).is_fake ) {
                act.coords.back() = here.get_abs( veh.bub_part_pos( here, i ) );
                break;
            }
        }
    }
}

static void bind_liquid_tile( player_activity &act, const map &here, const tripoint_bub_ms &tile )
{
    if( here.inbounds( tile ) ) {
        act.str_values.push_back( here.ter( tile ).id().str() );
        act.str_values.push_back( realtime::storage_fixture_key( here, tile ) );
    }
}

static void begin_realtime_liquid( player_activity &act, const item &liquid )
{
    // The first validated step replaces the native indefinite duration.
    act.moves_total = 0;
    act.moves_left = 0;
    act.str_values.push_back( "realtime_liquid" );
    act.str_values.push_back( liquid.typeId().str() );
}

// All serialize_liquid_source functions should add the same number of elements to the vectors of
// the activity. This makes it easier to distinguish the values of the source and the values of the target.
static void serialize_liquid_source( player_activity &act, const vehicle &veh, const int part_num,
                                     const item &liquid )
{
    map &here = get_map();
    act.values.push_back( static_cast<int>( liquid_source_type::VEHICLE ) );
    act.values.push_back( part_num );
    if( part_num != -1 ) {
        act.coords.push_back( here.get_abs( veh.bub_part_pos( here, part_num ) ) );
    } else {
        act.coords.push_back( veh.pos_abs() );
    }
    act.str_values.push_back( serialize( liquid ) );
    if( get_creature_tracker().continuous_projection() ) {
        begin_realtime_liquid( act, liquid );
        bind_liquid_vehicle( act, veh, part_num );
    }
}

static void serialize_liquid_source( player_activity &act, const tripoint_bub_ms &pos,
                                     const item &liquid )
{
    map &here = get_map();

    map_stack stack = here.i_at( pos );
    // Need to store the *index* of the item on the ground, but it may be a virtual item from
    // an infinite liquid source.
    const auto iter = std::find_if( stack.begin(), stack.end(), [&]( const item & i ) {
        return &i == &liquid;
    } );
    if( iter == stack.end() ) {
        act.values.push_back( static_cast<int>( liquid_source_type::INFINITE_MAP ) );
        act.values.push_back( 0 ); // dummy
    } else {
        act.values.push_back( static_cast<int>( liquid_source_type::MAP_ITEM ) );
        act.values.push_back( std::distance( stack.begin(), iter ) );
    }
    act.coords.push_back( here.get_abs( pos ) );
    act.str_values.push_back( serialize( liquid ) );
    if( get_creature_tracker().continuous_projection() ) {
        begin_realtime_liquid( act, liquid );
        bind_liquid_tile( act, here, pos );
        if( iter != stack.end() ) {
            act.targets.emplace_back( map_cursor( pos ), &*iter );
        }
    }
}

static void serialize_liquid_target( player_activity &act, const vpart_reference &vp )
{
    map &here = get_map();
    act.values.push_back( static_cast<int>( liquid_target_type::VEHICLE ) );
    act.values.push_back( 0 ); // dummy
    act.coords.push_back( here.get_abs( vp.vehicle().bub_part_pos( here,  0 ) ) );
    act.values.push_back( vp.part_index() ); // tank part index
    if( get_creature_tracker().continuous_projection() ) {
        bind_liquid_vehicle( act, vp.vehicle(), vp.part_index() );
    }
}

static void serialize_liquid_target( player_activity &act, const item_location &container_item )
{
    act.values.push_back( static_cast<int>( liquid_target_type::CONTAINER ) );
    act.values.push_back( 0 ); // dummy
    act.targets.insert( act.targets.begin(), container_item );
    act.coords.emplace_back( ); // dummy
    if( get_creature_tracker().continuous_projection() && container_item ) {
        act.str_values.push_back( container_item->typeId().str() );
        act.str_values.push_back( "container" );
    }
}

static void serialize_liquid_target( player_activity &act, const tripoint_bub_ms &pos )
{
    act.values.push_back( static_cast<int>( liquid_target_type::MAP ) );
    act.values.push_back( 0 ); // dummy
    act.coords.push_back( get_map().get_abs( pos ) );
    if( get_creature_tracker().continuous_projection() ) {
        bind_liquid_tile( act, get_map(), pos );
    }
}

bool realtime::fill_carried_container( Character &who, const item_location &source,
                                      const item_location &container )
{
    auto &here = get_map();
    if( who.activity || !get_creature_tracker().continuous_projection() ||
        !source || source.where() != item_location::type::map || !container ||
        !container.held_by( who ) || !realtime_transfer_reachable( source, who ) ||
        !realtime_transfer_reachable( container, who ) || !source->made_of( phase_id::LIQUID ) ||
        !source->made_of_from_type( phase_id::LIQUID ) || source->charges <= 0 ||
        container->get_remaining_capacity_for_liquid( *source, who ) <= 0 ) {
        return false;
    }
    player_activity transfer( ACT_FILL_LIQUID );
    serialize_liquid_source( transfer, source.pos_bub( here ), *source );
    serialize_liquid_target( transfer, container );
    if( transfer.targets.size() != 2 ||
        !liquid_handler::validate_realtime_transfer( transfer, who, here ) ) {
        return false;
    }
    // The first progress snapshot can precede the first native transfer tick.
    transfer.moves_total = liquid_moves( transfer, who, here, *source );
    transfer.moves_left = transfer.moves_total;
    if( transfer.moves_left <= 0 ) {
        return false;
    }
    who.assign_activity( transfer );
    return who.activity.id() == ACT_FILL_LIQUID;
}

std::string realtime::tank_site( const vehicle &veh )
{
    const auto pose = realtime::ground_vehicle_pose( veh );
    return std::to_string( pose.x ) + "/" + std::to_string( pose.y ) + "/" +
           std::to_string( pose.heading ) + "/" + veh.get_owner().str();
}

namespace liquid_handler
{
static bool adjacent_vehicle( const Character &who, map &here, const vehicle &car )
{
    // The native siphon menu can reach tanks anywhere on an adjacent vehicle.
    for( const auto &tile : here.points_in_radius( who.pos_bub( here ), 1 ) ) {
        if( veh_pointer_or_null( here.veh_at( tile ) ) == &car ) {
            return true;
        }
    }
    return false;
}

static bool valid_faucet( const Character &who, map &here, vehicle &car, const item_location &station )
{
    const auto *cursor = station ? station.veh_cursor() : nullptr;
    if( !cursor || &cursor->veh != &car || cursor->part < 0 || cursor->part >= car.part_count() ||
        who.is_mounted() || station.pos_abs().z() != who.posz() ||
        square_dist( station.pos_abs(), who.pos_abs() ) > 1 ) {
        return false;
    }
    const auto &part = car.part( cursor->part );
    if( part.removed || part.is_fake || !part.is_available() || &part.get_base() != station.get_item() ) {
        return false;
    }
    static const itype_id faucet( "water_faucet" );
    const auto tool = vpart_position( car, cursor->part ).part_with_tool( here, faucet );
    return tool && &tool->part() == &part;
}

static bool bind_faucet( player_activity &job, const Character &who, map &here, vehicle &car,
                         int faucet )
{
    if( !realtime::ensure_part_identity( car, faucet ) ) {
        return false;
    }
    item_location station = car.part_base( faucet );
    if( !valid_faucet( who, here, car, station ) ) {
        return false;
    }
    job.targets.push_back( station );
    return true;
}

static vehicle *resolve_tank( player_activity &act, const Character &who, map &here, bool source )
{
    const size_t key = source ? 3 : 5;
    int &index = act.values[source ? 1 : 4];
    const auto &where = act.coords[source ? 0 : 1];
    if( !here.inbounds( where ) || where.z() != who.posz() ) {
        return nullptr;
    }
    vehicle *veh = veh_pointer_or_null( here.veh_at( where ) );
    if( !veh || !veh->realtime_entity_id || !realtime::vehicle_stationary_for_work( *veh ) ||
        std::to_string( veh->realtime_entity_id ) != act.str_values[key] ||
        ( ( act.str_values[1] == realtime::measured_tank_tag ||
            act.str_values[1] == realtime::measured_map_tag ) &&
          realtime::tank_site( *veh ) != act.str_values[source ? 7 : 8] ) ) {
        return nullptr;
    }
    if( !adjacent_vehicle( who, here, *veh ) ) {
        return nullptr;
    }
    if( source && index == -1 && act.str_values[key + 1] == "all" ) {
        return veh;
    }
    int match = -1;
    for( int i = 0; i < veh->part_count(); ++i ) {
        const auto &part = veh->part( i );
        if( part.removed || part.is_fake || !part.realtime_part_id ||
            std::to_string( part.realtime_part_id ) != act.str_values[key + 1] ) {
            continue;
        }
        if( match != -1 || !part.is_tank() || part.is_broken() ||
            here.get_abs( veh->bub_part_pos( here, i ) ) != where ) {
            return nullptr;
        }
        match = i;
    }
    if( match < 0 ) {
        return nullptr;
    }
    index = match;
    return veh;
}

bool realtime_source_tank( const vehicle_part &part, const vehicle_part *excluded )
{
    return &part != excluded && !part.removed && !part.is_fake && !part.is_broken() &&
           part.is_tank() && part.get_base().num_item_stacks() == 1 && part.contains_liquid();
}

bool valid_tank_drink( const player_activity &act, const Character &who, map &here,
                       const item_location &drink )
{
    if( act.str_values.size() != 4 || act.targets.empty() || !drink || !drink.has_parent() ||
        !act.targets.front() || act.targets.front().get_item() != drink.get_item() ||
        who.is_dead_state() || who.in_sleep_state() || who.is_mounted() ||
        !consume_activity_actor::supports_realtime_consumption( *drink ) ||
        drink->charges <= 0 || !drink->is_owned_by( who, true ) ||
        drink->typeId().str() != act.str_values.back() ) {
        return false;
    }
    const auto tank = drink.parent_item();
    const auto *cursor = tank ? tank.veh_cursor() : nullptr;
    if( !cursor || cursor->part < 0 || cursor->part >= cursor->veh.part_count() ) {
        return false;
    }
    vehicle &car = cursor->veh;
    const auto &part = car.part( cursor->part );
    if( !part.is_available() || !realtime_source_tank( part, nullptr ) ||
        &part.get_base() != tank.get_item() || &part.get_base().only_item() != drink.get_item() ||
        !realtime::vehicle_stationary_for_work( car ) || realtime::tank_site( car ) != act.str_values[2] ||
        !adjacent_vehicle( who, here, car ) ) {
        return false;
    }
    if( act.str_values[1] == "faucet" ) {
        return act.targets.size() == 2 && drink->typeId() == itype_id( "water_clean" ) &&
               valid_faucet( who, here, car, act.targets.back() );
    }
    return act.str_values[1] == "tank" && act.targets.size() == 1;
}

bool start_tank_drink( Character &who, map &here, vehicle &car, int tank, int faucet )
{
    if( !who.is_avatar() || who.activity || !get_creature_tracker().continuous_projection() ||
        here.realtime_vehicle_by_id( car.realtime_entity_id ) != &car || faucet < -1 ||
        !realtime::ensure_part_identity( car, tank ) || !realtime_source_tank( car.part( tank ), nullptr ) ) {
        return false;
    }
    auto base = car.part_base( tank );
    item_location drink( base, &base->only_item() );
    const auto type = drink->typeId();
    player_activity job{ consume_activity_actor( drink ) };
    // The simulation tracks activity targets when assigning persistent IDs
    // before a save. Include the liquid as well as the actor's own location.
    job.targets.push_back( drink );
    job.str_values = { "realtime_food", faucet < 0 ? "tank" : "faucet", realtime::tank_site( car ),
                       type.str() };
    if( faucet >= 0 && !bind_faucet( job, who, here, car, faucet ) ) {
        return false;
    }
    if( !valid_tank_drink( job, who, here, drink ) ) {
        return false;
    }
    // Native consumption removes one serving from this exact item only at finish.
    who.assign_activity( job );
    if( !consume_activity_actor::is_realtime_consumption( who.activity, who ) ) {
        return false;
    }
    who.last_item = type;
    return true;
}

// A map source is either a particular live stack or a terrain supply.
// Never reinterpret a lost stack as an infinite source on the same tile.
static bool map_supply_available( const Character &who, map &here, const tripoint_abs_ms &where,
                                  const item_location &stack, const itype_id &type, bool infinite )
{
    if( !here.inbounds( where ) || where.z() != who.posz() || square_dist( who.pos_abs(), where ) > 1 ||
        who.is_dead_state() || who.in_sleep_state() || who.is_mounted() ||
        who.controlling_vehicle || who.is_underwater() ) {
        return false;
    }
    if( who.in_vehicle ) {
        const vehicle *ride = realtime::passenger_vehicle( here, who );
        if( !ride || !realtime::vehicle_stationary_for_work( *ride ) ) {
            return false;
        }
    }
    const auto tile = here.get_bub( where );
    if( !here.accessible_items( tile ) &&
        ( infinite || !stack || !realtime::vat_allows_draw( here, tile, *stack ) ) ) {
        return false;
    }
    if( infinite ) {
        const auto &terrain = here.ter( tile ).obj();
        return terrain.liquid_source_item_id == type && !type.is_null() &&
               terrain.liquid_source_count == std::make_pair( 0, 0 );
    }
    return stack && stack.where() == item_location::type::map && stack.pos_abs() == where &&
           stack->typeId() == type && stack->made_of( phase_id::LIQUID ) &&
           stack->made_of_from_type( phase_id::LIQUID ) && stack->charges > 0 &&
           !stack->has_infinite_charges() && stack->is_owned_by( who, true );
}

bool validate_realtime_transfer( player_activity &act, const Character &who, map &here )
{
    // Older measured jobs have only the two sites. New jobs also bind the
    // liquid itself and, when applicable, the faucet used to draw it.
    const bool bound = act.str_values.size() == 10;
    const bool peer_tap = bound && act.str_values[9] == "peer_faucet";
    const bool peer_hose = bound && act.str_values[9] == "peer_hose";
    const bool faucet = peer_tap || ( bound && act.str_values[9] == "faucet" );
    const bool from_map = act.str_values.size() == 9 && act.str_values[1] == realtime::measured_map_tag;
    const bool from_tank = ( act.str_values.size() == 9 || bound ) &&
                           act.str_values[1] == realtime::measured_tank_tag;
    const bool measured = from_map || from_tank;
    if( bound && !faucet && !peer_hose && act.str_values[9] != "tank" ) {
        return false;
    }
    if( act.coords.size() != 2 || act.values.size() < 4 ||
        ( !measured && ( act.str_values.size() != 7 || act.str_values[1] != "realtime_liquid" ) ) ||
        !itype_id( act.str_values[2] ).is_valid() ) {
        return false;
    }
    const auto source = static_cast<liquid_source_type>( act.values[0] );
    const auto target = static_cast<liquid_target_type>( act.values[2] );
    const bool infinite = source == liquid_source_type::INFINITE_MAP;
    if( ( measured && ( act.index <= 0 || act.index > item::INFINITE_CHARGES ) ) ||
        ( from_tank && ( source != liquid_source_type::VEHICLE || act.values[1] < 0 ) ) ||
        ( from_map && ( ( !infinite && source != liquid_source_type::MAP_ITEM ) ||
                        act.str_values[7] != ( infinite ? "infinite" : "finite" ) ) ) ) {
        return false;
    }
    const size_t expected = ( source == liquid_source_type::MAP_ITEM ? 1 : 0 ) +
                            ( target == liquid_target_type::CONTAINER ? 1 : 0 );
    const size_t extra_targets = ( faucet || peer_hose ) ? 2 : bound ? 1 : 0;
    if( act.targets.size() != expected + extra_targets ) {
        return false;
    }
    const auto same_tile = [&]( size_t endpoint, size_t field ) {
        const auto &pos = act.coords[endpoint];
        if( !here.inbounds( pos ) || pos.z() != who.posz() || square_dist( who.pos_abs(), pos ) > 1 ) {
            return false;
        }
        const auto tile = here.get_bub( pos );
        return here.ter( tile ).id().str() == act.str_values[field] &&
               realtime::storage_fixture_key( here, tile ) == act.str_values[field + 1];
    };
    vehicle *destination = nullptr;
    if( target == liquid_target_type::CONTAINER ) {
        const auto &container = act.targets.front();
        if( !realtime_transfer_reachable( container, who ) ||
            container->typeId().str() != act.str_values[5] ||
            ( measured && ( container->any_pockets_sealed() || act.str_values[8].empty() ||
                            realtime::container_work_site( who, container ) != act.str_values[8] ) ) ) {
            return false;
        }
    } else if( target == liquid_target_type::MAP ) {
        if( !same_tile( 1, 5 ) || act.coords[0] == act.coords[1] ) {
            return false;
        }
        const auto tile = here.get_bub( act.coords[1] );
        if( iexamine::has_keg( tile ) ) {
            const auto stack = here.i_at( tile );
            if( !stack.empty() ) {
                const item &stored = *stack.begin();
                if( stack.size() != 1 || stored.typeId().str() != act.str_values[2] ||
                    ( measured && ( !stored.made_of( phase_id::LIQUID ) || !stored.is_owned_by( who, true ) ) ) ) {
                    return false;
                }
            }
        } else if( infinite || !here.can_put_items_ter_furn( tile ) ||
                   ( from_map && ( here.veh_at( tile ) || here.has_flag( ter_furn_flag::TFLAG_DESTROY_ITEM, tile ) ||
                                   here.has_flag( ter_furn_flag::TFLAG_NO_FLOOR, tile ) ||
                                   here.has_flag( ter_furn_flag::TFLAG_SWIMMABLE, tile ) ||
                                   here.has_flag( ter_furn_flag::TFLAG_LIQUIDCONT, tile ) ) ) ) {
            return false;
        }
    } else if( target == liquid_target_type::VEHICLE && act.values.size() == 5 ) {
        destination = resolve_tank( act, who, here, false );
        if( !destination ) {
            return false;
        }
    } else {
        return false;
    }
    // Slot three was reserved by the native serializer. Recompute available
    // charges before each transfer, including leaks and other consumers.
    if( source == liquid_source_type::VEHICLE ) {
        vehicle *veh = resolve_tank( act, who, here, true );
        if( !veh ) {
            return false;
        }
        const int index = act.values[1];
        const vehicle_part *excluded = veh == destination ? &veh->part( act.values[4] ) : nullptr;
        const itype_id type( act.str_values[2] );
        if( index == -1 ) {
            act.values[3] = static_cast<int>( std::min<int64_t>( item::INFINITE_CHARGES,
                            veh->fuel_left( here, type, [&]( const vehicle_part &part ) {
                return realtime_source_tank( part, excluded );
            } ) ) );
        } else {
            if( !realtime_source_tank( veh->part( index ), excluded ) ||
                veh->part( index ).ammo_current() != type ) {
                return false;
            }
            if( measured && ( !veh->part( index ).is_available() ||
                              ( destination && !destination->part( act.values[4] ).can_reload(
                                    veh->part( index ).get_base().only_item() ) ) ) ) {
                return false;
            }
            if( bound && ( !act.targets[expected] ||
                           act.targets[expected].get_item() != &veh->part( index ).get_base().only_item() ) ) {
                return false;
            }
            if( peer_tap || peer_hose ) {
                if( !from_tank || target != liquid_target_type::CONTAINER ||
                    !act.targets.front().held_by( who ) || !act.targets[expected]->is_owned_by( who, true ) ||
                    veh->is_locked || !veh->is_owned_by( who, true ) || who.is_blind() ||
                    who.is_underwater() || who.is_mounted() || who.controlling_vehicle ||
                    who.is_hauling() || who.in_sleep_state() || who.is_dead_state() ) {
                    return false;
                }
                if( peer_hose ) {
                    const auto &hose = act.targets.back();
                    if( !hose || !hose.held_by( who ) || !realtime_transfer_reachable( hose, who ) ||
                        hose->is_broken() || !hose->is_owned_by( who, true ) ||
                        !hose->has_quality_nonrecursive( quality_id( "HOSE" ) ) ) {
                        return false;
                    }
                }
            }
            if( faucet && ( type != itype_id( "water_clean" ) ||
                            !valid_faucet( who, here, *veh, act.targets.back() ) ) ) {
                return false;
            }
            act.values[3] = veh->part( index ).ammo_remaining();
        }
        return act.values[3] > 0;
    }
    if( !same_tile( 0, 3 ) ) {
        return false;
    }
    if( from_map && !map_supply_available( who, here, act.coords[0],
            infinite ? item_location() : act.targets.back(), itype_id( act.str_values[2] ), infinite ) ) {
        return false;
    }
    if( from_map && destination ) {
        const auto &tank = destination->part( act.values[4] );
        if( !tank.is_available() || !( infinite ?
                tank.can_reload( here.liquid_from( here.get_bub( act.coords[0] ) ) ) :
                tank.can_reload( *act.targets.back() ) ) ) {
            return false;
        }
    }
    if( source == liquid_source_type::INFINITE_MAP ) {
        act.values[3] = item::INFINITE_CHARGES;
        return true;
    }
    if( source != liquid_source_type::MAP_ITEM ) {
        return false;
    }
    const auto &liquid = act.targets.back();
    if( !liquid || liquid.pos_abs() != act.coords[0] || liquid->typeId().str() != act.str_values[2] ||
        !liquid->made_of( phase_id::LIQUID ) || liquid->charges <= 0 ) {
        return false;
    }
    const auto stack = here.i_at( here.get_bub( act.coords[0] ) );
    const auto entry = std::find_if( stack.begin(), stack.end(), [&]( const item &candidate ) {
        return &candidate == liquid.get_item();
    } );
    if( entry == stack.end() ) {
        return false;
    }
    act.values[1] = std::distance( stack.begin(), entry );
    act.values[3] = liquid->charges;
    return true;
}

void handle_all_liquid( item liquid, const int radius, const item *const avoid )
{
    while( liquid.charges > 0 && can_handle_liquid( liquid ) ) {
        // handle_liquid allows to pour onto the ground, which will handle all the liquid and
        // set charges to 0. This allows terminating the loop.
        // The result of handle_liquid is ignored, the player *has* to handle all the liquid.
        liquid_dest_opt liquid_target;
        handle_liquid( liquid, liquid_target, avoid, radius );
    }
}

void handle_npc_liquid( item liquid, Character &who )
{
    if( !liquid.count_by_charges() ) {
        debugmsg( "Attempted to run handle_npc_liquid on an item that doesn't have count_by_charges: %s",
                  liquid.type_name() );
        return;
    }
    if( liquid.charges <= 0 ) {
        return;
    }

    std::vector<item_location> container_locs;
    std::vector<int> capacities;
    std::vector<int> priorities;

    map &here = get_map();
    const tripoint_bub_ms char_pos = who.pos_bub();
    // Look for containers in adjacent tiles or in the character's inventory
    for( const tripoint_bub_ms &pos : closest_points_first( char_pos, 1 ) ) {
        for( item &it : here.i_at( pos ) ) {
            if( it.is_watertight_container() ) {
                container_locs.emplace_back( map_cursor( pos ), &it );
            }
        }
        const std::optional<vpart_reference> ovp = here.veh_at( pos ).cargo();
        if( ovp ) {
            for( item &it : ovp->items() ) {
                if( it.is_watertight_container() ) {
                    container_locs.emplace_back( vehicle_cursor( ovp->vehicle(), ovp->part_index() ), &it );
                }
            }
        }
    }
    for( item_location &item_loc : who.all_items_loc() ) {
        if( item_loc->is_watertight_container() ) {
            container_locs.push_back( item_loc );
        }
    }
    for( item_location &container_loc : container_locs ) {
        const bool is_carried = container_loc.carrier() != nullptr;
        const bool allow_buckets = container_loc.where() == item_location::type::map;
        // The amount of liquid that can fit into the container
        const int capacity = container_loc->get_remaining_capacity_for_liquid( liquid, allow_buckets );
        capacities.push_back( capacity );
        int priority = 0;
        if( capacity > 0 ) {
            // Adding to a partially filled container is ideal
            if( !container_loc->empty() ) {
                priority += 40;
            }
            // Prefer containers that are not being carried
            if( !is_carried ) {
                priority += 20;
            }
            // Prefer containers that don't spill
            if( !container_loc->will_spill() ) {
                priority += 10;
            }
        }
        priorities.push_back( priority );
    }
    const int num_containers = container_locs.size();
    while( liquid.charges > 0 ) {
        int best_idx = -1;
        for( int idx = 0; idx < num_containers; idx++ ) {
            if( capacities[idx] <= 0 ) {
                continue;
            }
            if( best_idx < 0 ) {
                // This is the first valid container we have seen so far
                best_idx = idx;
            } else if( priorities[idx] != priorities[best_idx] ) {
                // Prefer containers with higher priority
                if( priorities[idx] > priorities[best_idx] ) {
                    best_idx = idx;
                }
            } else if( capacities[idx] != capacities[best_idx] ) {
                // Within the same priority, prefer containers that can fit more
                if( capacities[idx] > capacities[best_idx] ) {
                    best_idx = idx;
                }
            } else if( container_locs[idx]->base_volume() != container_locs[best_idx]->base_volume() ) {
                // For the same [remaining] capacity, prefer the smallest container
                if( container_locs[idx]->base_volume() < container_locs[best_idx]->base_volume() ) {
                    best_idx = idx;
                }
            }
        }
        if( best_idx < 0 ) {
            // No suitable container, spill on the ground
            here.add_item_or_charges( char_pos, liquid );
            liquid.charges = 0;
            break;
        }
        const int amount = std::min( liquid.charges, capacities[best_idx] );
        liquid.charges -= container_locs[best_idx]->fill_with( liquid, amount );
        capacities[best_idx] = 0;
    }
    who.invalidate_weight_carried_cache();
}

bool consume_liquid( item &liquid, const int radius, const item *const avoid )
{
    const int original_charges = liquid.charges;
    liquid_dest_opt liquid_target;
    while( liquid.charges > 0 && handle_liquid( liquid, liquid_target, avoid, radius ) ) {
        liquid_target.dest_opt = LD_NULL;
        // try again with the remaining charges
    }
    return original_charges != liquid.charges;
}

bool handle_all_liquids_from_container( item_location &container, int radius )
{
    bool handled = false;
    for( item *contained : container->all_items_top() ) {
        item_location loc( container, contained );
        if( handle_liquid( loc, &*container, radius ) ) {
            handled = true;
        }
    }
    return handled;
}

// todo: remove in favor of the item_location version
static bool get_liquid_target( item &liquid, const item *const source, const int radius,
                               const tripoint_bub_ms *const source_pos,
                               const vehicle *const source_veh,
                               const monster *const source_mon,
                               liquid_dest_opt &target, int source_tank = -1 )
{
    if( !liquid.made_of_from_type( phase_id::LIQUID ) ) {
        dbg( D_ERROR ) << "game:handle_liquid: Tried to handle_liquid a non-liquid!";
        debugmsg( "Tried to handle_liquid a non-liquid!" );
        // "canceled by the user" because we *can* not handle it.
        return false;
    }

    Character &player_character = get_player_character();
    if( test_mode ) {
        switch( test_mode_spilling_action ) {
            case test_mode_spilling_action_t::spill_all:
                target.pos = player_character.pos_bub();
                target.dest_opt = LD_GROUND;
                return true;
            case test_mode_spilling_action_t::cancel_spill:
                return false;
        }
    }

    uilist menu;

    map &here = get_map();
    const bool live_supply = source_pos && get_creature_tracker().continuous_projection() &&
                             liquid.has_infinite_charges();
    const std::string liquid_name = live_supply ? liquid.tname() : liquid.display_name( liquid.charges );
    if( source_pos != nullptr ) {
        //~ %1$s: liquid name, %2$s: terrain name
        menu.text = string_format( pgettext( "liquid", "What to do with the %1$s from %2$s?" ), liquid_name,
                                   here.name( *source_pos ) );
    } else if( source_veh != nullptr ) {
        //~ %1$s: liquid name, %2$s: vehicle name
        menu.text = string_format( pgettext( "liquid", "What to do with the %1$s from %2$s?" ), liquid_name,
                                   source_veh->disp_name() );
    } else if( source_mon != nullptr ) {
        //~ %1$s: liquid name, %2$s: monster name
        menu.text = string_format( pgettext( "liquid", "What to do with the %1$s from the %2$s?" ),
                                   liquid_name, source_mon->get_name() );
    } else if( source != nullptr ) {
        if( source->is_bucket_nonempty() ) {
            menu.text = string_format( pgettext( "liquid",
                                                 //~ %1$s: liquid name, %2$s: container name
                                                 "The %1$s would spill.\nWhat to do with the %2$s inside it?" ),
                                       source->display_name(), liquid_name );
        } else {
            //~ %1$s: liquid name, %2$s: container name
            menu.text = string_format( pgettext( "liquid", "What to do with the %1$s in the %2$s?" ),
                                       liquid_name, source->display_name() );
        }
    } else {
        //~ %s: liquid name
        menu.text = string_format( pgettext( "liquid", "What to do with the %s?" ), liquid_name );
    }
    std::vector<std::function<void()>> actions;
    if( player_character.can_consume_as_is( liquid ) && !source_mon && ( source_veh || source_pos ) ) {
        menu.addentry( -1, true, 'e', _( "Consume it" ) );
        actions.emplace_back( [&]() {
            target.dest_opt = LD_CONSUME;
        } );
    }
    // This handles containers found anywhere near the player, including on the map and in vehicle storage.
    menu.addentry( -1, true, 'c', _( "Pour into a container" ) );
    actions.emplace_back( [&]() {
        target.item_loc = game_menus::inv::container_for( player_character, liquid,
                          radius, /*avoid=*/source );
        item *const cont = target.item_loc.get_item();

        if( cont == nullptr || cont->is_null() ) {
            add_msg( _( "Never mind." ) );
            return;
        }
        // Sometimes the cont parameter is omitted, but the liquid is still within a container that counts
        // as valid target for the liquid. So check for that.
        if( cont == source || ( !cont->empty() && cont->has_item( liquid ) ) ) {
            add_msg( m_info, _( "That's the same container!" ) );
            return; // The user has intended to do something, but mistyped.
        }
        target.dest_opt = LD_ITEM;
    } );
    // This handles liquids stored in vehicle parts directly (e.g. tanks).
    std::set<vehicle *> opts;
    for( const tripoint_bub_ms &e : here.points_in_radius( player_character.pos_bub(), 1 ) ) {
        vehicle *veh = veh_pointer_or_null( here.veh_at( e ) );
        if( veh ) {
            vehicle_part_range vpr = veh->get_all_parts();
            const auto veh_accepts_liquid = [&]( const vpart_reference & pt ) {
                const bool measured = source_tank >= 0 ||
                                      ( source_pos && get_creature_tracker().continuous_projection() &&
                                        realtime::live_menu_active() );
                if( measured && ( !pt.part().is_tank() || !pt.part().is_available() ||
                                  !realtime::vehicle_stationary_for_work( *veh ) ||
                                  ( source_veh == veh && static_cast<int>( pt.part_index() ) == source_tank ) ) ) {
                    return false;
                }
                return pt.part().can_reload( liquid );
            };
            if( std::any_of( vpr.begin(), vpr.end(), veh_accepts_liquid ) ) {
                opts.insert( veh );
            }
        }
    }
    for( vehicle *veh : opts ) {
        const auto choose_vehicle = [&target, ref = veh->get_safe_reference()] {
            if( ref ) {
                target.veh = ref.get();
                target.dest_opt = LD_VEH;
            }
        };
        if( veh == source_veh && veh->has_part( "FLUIDTANK", false ) ) {
            for( const vpart_reference &vp : veh->get_avail_parts( "FLUIDTANK" ) ) {
                if( ( source_tank < 0 || static_cast<int>( vp.part_index() ) != source_tank ) &&
                    vp.part().get_base().can_reload_with( liquid, true ) ) {
                    menu.addentry( -1, true, MENU_AUTOASSIGN, _( "Fill available tank" ) );
                    actions.emplace_back( choose_vehicle );
                    break;
                }
            }
        } else {
            menu.addentry( -1, true, MENU_AUTOASSIGN, _( "Fill nearby vehicle %s" ), veh->name );
            actions.emplace_back( choose_vehicle );
        }
    }

    for( const tripoint_bub_ms &target_pos : here.points_in_radius( player_character.pos_bub(), 1 ) ) {
        if( !iexamine::has_keg( target_pos ) ) {
            continue;
        }
        if( source_pos != nullptr && *source_pos == target_pos ) {
            continue;
        }
        const std::string dir = direction_name( direction_from( player_character.pos_bub(), target_pos ) );
        menu.addentry( -1, true, MENU_AUTOASSIGN, _( "Pour into an adjacent keg (%s)" ), dir );
        const auto where = here.get_abs( target_pos );
        const auto revision = realtime::storage_revision( here, target_pos );
        actions.emplace_back( [&, target_pos, where, revision]() {
            if( get_creature_tracker().continuous_projection() &&
                ( here.get_abs( target_pos ) != where || !iexamine::has_keg( target_pos ) ||
                  realtime::storage_revision( here, target_pos ) != revision ) ) {
                add_msg( m_info, _( "You can't do that right now." ) );
                return;
            }
            target.pos = target_pos;
            target.dest_opt = LD_KEG;
        } );
    }

    if( !live_supply ) {
        menu.addentry( -1, true, 'g', _( "Pour on the ground" ) );
        actions.emplace_back( [&]() {
            // From infinite source to the ground somewhere else. The target has
            // infinite space and the liquid can not be used from there anyway.
            if( liquid.has_infinite_charges() && source_pos != nullptr ) {
                add_msg( m_info, _( "Clearing out the %s would take forever." ), here.name( *source_pos ) );
                return;
            }

            const std::string liqstr = string_format( _( "Pour %s where?" ), liquid_name );

            const std::optional<tripoint_bub_ms> target_pos_ = choose_adjacent( liqstr );
            if( !target_pos_ ) {
                return;
            }
            target.pos = *target_pos_;

            if( source_pos != nullptr && *source_pos == target.pos ) {
                add_msg( m_info, _( "That's where you took it from!" ) );
                return;
            }
            if( !here.can_put_items_ter_furn( target.pos ) ) {
                add_msg( m_info, _( "You can't pour there!" ) );
                return;
            }
            target.dest_opt = LD_GROUND;
        } );
    }

    if( liquid.rotten() ) {
        // Pre-select this one as it is the most likely one for rotten liquids
        menu.selected = menu.entries.size() - 1;
    }

    if( menu.entries.empty() ) {
        return false;
    }

    while( target.dest_opt == LD_NULL ) {
        menu.query();
        if( realtime::modal_input_interrupted() || menu.ret < 0 ||
            static_cast<size_t>( menu.ret ) >= actions.size() ) {
            add_msg( _( "Never mind." ) );
            // Explicitly canceled all options (container, drink, pour).
            return false;
        }

        actions[menu.ret]();
    }
    return true;
}

static bool get_liquid_target( item_location &liquid, const item *const source, const int radius,
                               liquid_dest_opt &target )
{
    const map &here = get_map();

    const tripoint_bub_ms *source_pos = nullptr;
    const vehicle *source_veh = nullptr;
    const monster *source_mon = nullptr;

    tripoint_bub_ms pos;
    switch( liquid.where() ) {
        case item_location::type::container:
            // intentionally empty
            break;
        case item_location::type::map:
            pos = liquid.pos_bub( here );
            source_pos = &pos;
            break;
        case item_location::type::vehicle:
            source_veh = &liquid.veh_cursor()->veh;
            break;
        default:
            debugmsg( "Tried to get liquid target %s from invalid location %s", liquid->display_name(),
                      liquid.where() );
            return false;
    }

    return get_liquid_target( *liquid, source, radius, source_pos, source_veh, source_mon, target );
}

static bool handle_keg_or_ground_target( Character &player_character, item &liquid,
        liquid_dest_opt &target, const std::function<bool()> &create_activity, bool silent )
{
    if( create_activity() ) {
        serialize_liquid_target( player_character.activity, target.pos );
    } else {
        if( target.dest_opt == LD_KEG ) {
            iexamine::pour_into_keg( target.pos, liquid, silent );
        } else {
            get_map().add_item_or_charges( target.pos, liquid );
#if defined(TILES) && defined(ENABLE_FP3D)
            fp3d_compositor::player_water_poured( liquid, target.pos );
#endif
            liquid.charges = 0;
        }
        player_character.mod_moves( -100 );
    }
    return true;
}

static bool handle_item_target( Character &player_character, item &liquid, liquid_dest_opt &target,
                                const std::function<bool()> &create_activity, bool silent )
{
    // Currently activities can only store item position in the players inventory,
    // not on ground or similar. TODO: implement storing arbitrary container locations.
    if( target.item_loc && create_activity() ) {
        serialize_liquid_target( player_character.activity, target.item_loc );
    } else if( player_character.pour_into( target.item_loc, liquid, true, silent ) ) {
        target.item_loc.make_active();
        player_character.mod_moves( -100 );
    }
    return true;
}

static std::optional<vpart_reference> select_liquid_tank( const item &liquid, vehicle &dest,
        const vehicle_part *exclude = nullptr )
{
    auto sel = [&]( const map &, const vehicle_part & pt ) {
        return &pt != exclude && pt.is_tank() && pt.can_reload( liquid );
    };

    if( get_creature_tracker().continuous_projection() && liquid.has_infinite_charges() ) {
        // The infinite supply sentinel is not a volume. The chosen tank
        // determines the limit shown by the following amount prompt.
        const auto title = string_format( fp3d_ui::text( "Select a tank for %s", "选择盛放%s的储罐" ),
                                          liquid.tname() );
        return veh_interact::select_part( get_map(), dest, sel, title );
    }
    const units::volume stack = 250_ml / liquid.type->stack_size;
    const std::string title = string_format( _( "Select target tank for <color_%s>%.1fL %s</color>" ),
                              get_all_colors().get_name( liquid.color() ),
                              round_up( to_liter( liquid.charges * stack ), 1 ),
                              liquid.tname() );

    return veh_interact::select_part( get_map(), dest, sel, title );
}

static bool handle_vehicle_target( Character &player_character, item &liquid,
                                   liquid_dest_opt &target, const std::function<bool()> &create_activity )
{
    if( target.veh == nullptr ) {
        return false;
    }
    const auto vpr = select_liquid_tank( liquid, *target.veh );
    if( !vpr ) {
        return false;
    }

    if( create_activity() ) {
        serialize_liquid_target( player_character.activity, *vpr );
        return true;
    } else if( player_character.pour_into( *vpr, liquid ) ) {
        // this branch is used in milking and magiclysm butchery blood draining
        player_character.mod_moves( -1000 ); // consistent with veh_interact::do_refill activity
        return true;
    } else {
        // unclear what can reach this branch but return false just in case
        return false;
    }
}

static bool check_liquid( item &liquid )
{
    if( !liquid.made_of_from_type( phase_id::LIQUID ) ) {
        dbg( D_ERROR ) << "game:handle_liquid: Tried to handle_liquid a non-liquid!";
        debugmsg( "Tried to handle_liquid a non-liquid!" );
        return false;
    }
    return true;
}

bool perform_liquid_transfer( item_location &liquid, liquid_dest_opt &target )
{
    map &here = get_map();

    if( !check_liquid( *liquid ) ) {
        // "canceled by the user" because we *can* not handle it.
        return false;
    }

    // todo: migrate ACT_FILL_LIQUID to activity_actor
    Character &player_character = get_player_character();
    const auto create_activity = [&]() {
        if( liquid.where() == item_location::type::vehicle ) {
            player_character.assign_activity( ACT_FILL_LIQUID );
            const vehicle_cursor *veh_cur = liquid.veh_cursor();
            serialize_liquid_source( player_character.activity, veh_cur->veh, veh_cur->part, *liquid );
            return true;
        } else if( liquid.where() == item_location::type::map ) {
            player_character.assign_activity( ACT_FILL_LIQUID );
            serialize_liquid_source( player_character.activity, liquid.pos_bub( here ), *liquid );
            return true;
        } else {
            return false;
        }
    };

    switch( target.dest_opt ) {
        case LD_CONSUME:
            player_character.assign_activity( consume_activity_actor( liquid ) );
            return true;
        case LD_ITEM: {
            return handle_item_target( player_character, *liquid, target, create_activity, false );
        }
        case LD_VEH: {
            return handle_vehicle_target( player_character, *liquid, target, create_activity );
        }
        case LD_KEG:
        case LD_GROUND:
            return handle_keg_or_ground_target( player_character, *liquid, target, create_activity, false );
        case LD_NULL:
        default:
            return false;
    }
}

// todo: Remove in favor of the item_location version.
bool perform_liquid_transfer( item &liquid, const tripoint_bub_ms *const source_pos,
                              const vehicle *const source_veh, const int part_num,
                              const monster *const /*source_mon*/, liquid_dest_opt &target, bool silent )
{
    if( !check_liquid( liquid ) ) {
        // "canceled by the user" because we *can* not handle it.
        return false;
    }

    Character &player_character = get_player_character();
    const auto create_activity = [&]() {
        if( source_veh != nullptr ) {
            player_character.assign_activity( ACT_FILL_LIQUID );
            serialize_liquid_source( player_character.activity, *source_veh, part_num, liquid );
            return true;
        } else if( source_pos != nullptr ) {
            player_character.assign_activity( ACT_FILL_LIQUID );
            serialize_liquid_source( player_character.activity, *source_pos, liquid );
            return true;
        } else {
            return false;
        }
    };

    switch( target.dest_opt ) {
        case LD_CONSUME:
            if( source_veh && part_num >= 0 && get_creature_tracker().continuous_projection() ) {
                map &here = get_map();
                vehicle *live = here.realtime_vehicle_by_id( source_veh->realtime_entity_id );
                return live == source_veh && part_num < live->part_count() &&
                       live->part( part_num ).ammo_current() == liquid.typeId() &&
                       start_tank_drink( player_character, here, *live, part_num );
            }
            player_character.assign_activity( consume_activity_actor( liquid ) );
            liquid.charges--;
            return true;
        case LD_ITEM: {
            return handle_item_target( player_character, liquid, target, create_activity, silent );
        }
        case LD_VEH: {
            return handle_vehicle_target( player_character, liquid, target, create_activity );
        }
        case LD_KEG:
        case LD_GROUND:
            return handle_keg_or_ground_target( player_character, liquid, target, create_activity, silent );
        case LD_NULL:
        default:
            return false;
    }
}

bool can_handle_liquid( const item &liquid )
{
    if( liquid.made_of_from_type( phase_id::SOLID ) ) {
        dbg( D_ERROR ) << "game:handle_liquid: Tried to handle_liquid a non-liquid!";
        debugmsg( "Tried to handle_liquid a non-liquid!" );
        // "canceled by the user" because we *can* not handle it.
        return false;
    }
    if( !liquid.made_of( phase_id::LIQUID ) ) {
        add_msg( _( "The %s froze solid before you could finish." ), liquid.tname() );
        return false;
    }
    return true;
}

static int transfer_amount( int limit )
{
    int amount = limit;
    do {
        if( !query_int( amount, true, fp3d_ui::text( "Amount to transfer (1–%d)", "转移数量（1–%d）" ),
                        limit ) || realtime::modal_input_interrupted() ) {
            return 0;
        }
    } while( amount < 1 || amount > limit );
    return amount;
}

static bool choose_measured_transfer( Character &who, map &here, const item &sample,
                                      const liquid_dest_opt &target, const std::function<bool()> &valid,
                                      const std::function<int( player_activity &, int )> &prepare,
                                      const vehicle_part *exclude = nullptr )
{
    int destination_tank = -1;
    if( target.dest_opt == LD_VEH ) {
        vehicle &dest = *target.veh;
        veh_menu tanks( dest, "" );
        for( int i = 0; i < dest.part_count(); ++i ) {
            const auto &part = dest.part( i );
            if( !part.removed && !part.is_fake && part.is_tank() ) {
                tanks.watch_part( i );
            }
        }
        realtime::scoped_menu_target destination_guard( [&, site = realtime::tank_site( dest )] {
            return tanks.live_targets_valid() && realtime::vehicle_stationary_for_work( dest ) &&
                   realtime::tank_site( dest ) == site;
        } );
        const auto selected = select_liquid_tank( sample, dest, exclude );
        if( !selected || !valid() || !tanks.live_targets_valid() ) {
            return false;
        }
        destination_tank = selected->part_index();
    }
    player_activity draft;
    if( !valid() ) {
        return false;
    }
    const int limit = prepare( draft, destination_tank );
    if( limit <= 0 ) {
        add_msg( m_info, _( "You can't do that right now." ) );
        return false;
    }
    // Do not run any part of the activity while the amount box is open.
    int amount;
    {
        realtime::scoped_menu_target endpoints( [&] {
            return validate_realtime_transfer( draft, who, here );
        } );
        amount = transfer_amount( limit );
    }
    if( !amount || !valid() ) {
        return false;
    }
    const bool started = draft.get_str_value( 1 ) == realtime::measured_map_tag ?
                         realtime::start_map_transfer( who, here, std::move( draft ), amount ) :
                         realtime::start_tank_transfer( who, here, std::move( draft ), amount );
    if( !started ) {
        add_msg( m_info, _( "You can't do that right now." ) );
    }
    return started;
}

static bool choose_tank_transfer( item &liquid, liquid_dest_opt &target, const item *source,
                                  int radius, const vehicle &veh, int tank, int faucet = -1 )
{
    map &here = get_map();
    Character &who = get_player_character();
    vehicle *live = here.realtime_vehicle_by_id( veh.realtime_entity_id );
    if( live != &veh || tank >= veh.part_count() || !realtime_source_tank( veh.part( tank ), nullptr ) ) {
        return false;
    }
    veh_menu watch( *live, "" );
    watch.watch_reservoir( tank );
    item_location station;
    if( faucet >= 0 ) {
        watch.watch_part( faucet );
        if( !watch.live_targets_valid() ) {
            return false;
        }
        station = live->part_base( faucet );
    }
    const auto valid = [&, site = realtime::tank_site( veh ), ref = liquid.get_safe_reference()] {
        return watch.live_targets_valid() && ref && realtime::vehicle_stationary_for_work( veh ) &&
               realtime::tank_site( veh ) == site &&
               ( faucet < 0 || valid_faucet( who, here, *live, station ) );
    };
    realtime::scoped_menu_target guard( valid );
    if( !valid() ) {
        add_msg( m_info, _( "You can't do that right now." ) );
        return false;
    }
    // A faucet can pass the actual tank contents. Keep the selector's sample
    // alive even when the vehicle disappears during a nested menu.
    item sample( liquid );
    if( !get_liquid_target( sample, source, radius, nullptr, &veh, nullptr, target, tank ) ||
        !valid() ) {
        return false;
    }
    if( target.dest_opt == LD_CONSUME ) {
        return start_tank_drink( who, here, *live, tank, faucet );
    }
    return choose_measured_transfer( who, here, sample, target, valid,
    [&]( player_activity &draft, int destination_tank ) {
        return realtime::prepare_tank_transfer( draft, who, here, veh, tank, target, destination_tank, faucet );
    }, &veh.part( tank ) );
}

bool fill_from_faucet( vehicle &car, int tank, int faucet )
{
    if( !realtime::live_menu_active() || !get_creature_tracker().continuous_projection() ||
        tank < 0 || tank >= car.part_count() || faucet < 0 || faucet >= car.part_count() ||
        !realtime_source_tank( car.part( tank ), nullptr ) ||
        car.part( tank ).ammo_current() != itype_id( "water_clean" ) ) {
        return false;
    }
    auto base = car.part_base( tank );
    liquid_dest_opt target;
    return choose_tank_transfer( base->only_item(), target, base.get_item(), 1, car, tank, faucet );
}

bool handle_liquid( item &liquid, liquid_dest_opt &liquid_target, const item *const source,
                    const int radius,
                    const tripoint_bub_ms *const source_pos,
                    const vehicle *const source_veh, const int part_num,
                    const monster *const source_mon, bool silent )
{
    bool success = false;
    if( !can_handle_liquid( liquid ) ) {
        return false;
    }
    if( source_veh && part_num >= 0 && liquid_target.dest_opt == LD_NULL &&
        realtime::live_menu_active() && get_creature_tracker().continuous_projection() ) {
        return choose_tank_transfer( liquid, liquid_target, source, radius, *source_veh, part_num );
    }
    if( liquid_target.dest_opt != LD_NULL ||
        get_liquid_target( liquid, source, radius, source_pos, source_veh, source_mon,
                           liquid_target ) ) {
        success = perform_liquid_transfer( liquid, source_pos, source_veh, part_num, source_mon,
                                           liquid_target, silent );
        if( success && ( ( liquid_target.dest_opt == LD_ITEM &&
                           liquid_target.item_loc->is_watertight_container() ) || liquid_target.dest_opt == LD_KEG ) ) {
            liquid.unset_flag( flag_id( json_flag_FROM_FROZEN_LIQUID ) );
        }
        return success;
    }
    return false;
}

bool handle_liquid( item_location &liquid, const item *const source, const int radius )
{
    bool success = false;
    if( !can_handle_liquid( *liquid ) ) {
        return false;
    }
    struct liquid_dest_opt liquid_target;
    if( get_liquid_target( liquid, source, radius, liquid_target ) ) {
        success = perform_liquid_transfer( liquid, liquid_target );
        if( success && ( ( liquid_target.dest_opt == LD_ITEM &&
                           liquid_target.item_loc->is_watertight_container() ) || liquid_target.dest_opt == LD_KEG ) ) {
            liquid->unset_flag( flag_id( json_flag_FROM_FROZEN_LIQUID ) );
            if( liquid.where() == item_location::type::container ) {
                liquid.parent_item().on_contents_changed();
            }
            if( liquid->charges == 0 ) {
                liquid.remove_item();
            }
        }
        return success;
    }
    return false;
}

liquid_dest_opt select_liquid_target( item &liquid, const int radius )
{
    liquid_dest_opt target;

    if( !liquid.made_of_from_type( phase_id::LIQUID ) ) {
        dbg( D_ERROR ) << "select_liquid_target: Tried to handle_liquid a non-liquid!";
        debugmsg( "Tried to handle_liquid a non-liquid!" );
        return target;
    }

    Character &player_character = get_player_character();

    uilist menu;

    map &here = get_map();
    const std::string liquid_name = liquid.display_name( liquid.charges );
    //~ %s: liquid name
    menu.text = string_format( pgettext( "liquid", "What to do with the %s?" ), liquid_name );

    std::vector<std::function<void()>> actions;
    // This handles containers found anywhere near the player, including on the map and in vehicle storage.
    menu.addentry( -1, true, 'c', _( "Select a container" ) );
    actions.emplace_back( [&]() {
        target.item_loc = game_menus::inv::container_for( player_character, liquid,
                          radius );
        item *const cont = target.item_loc.get_item();

        if( cont == nullptr || cont->is_null() ) {
            add_msg( _( "Never mind." ) );
            return;
        }
        target.dest_opt = LD_ITEM;
    } );

    for( const tripoint_bub_ms &target_pos : here.points_in_radius( player_character.pos_bub(), 1 ) ) {
        if( !iexamine::has_keg( target_pos ) ) {
            continue;
        }
        const std::string dir = direction_name( direction_from( player_character.pos_bub(), target_pos ) );
        menu.addentry( -1, true, MENU_AUTOASSIGN, _( "Select an adjacent keg (%s)" ), dir );
        actions.emplace_back( [ &, target_pos]() {
            target.pos = target_pos;
            target.dest_opt = LD_KEG;
        } );
    }

    if( menu.entries.empty() ) {
        return target;
    }

    while( target.dest_opt == LD_NULL ) {
        menu.query();
        if( menu.ret < 0 || static_cast<size_t>( menu.ret ) >= actions.size() ) {
            add_msg( _( "Never mind." ) );
            // Explicitly canceled all options (container, drink, pour).
            return target;
        }

        actions[menu.ret]();
    }
    return target;
}

} // namespace liquid_handler

namespace realtime
{
bool valid_map_drink( const player_activity &act, const Character &who, map &here,
                      const item_location &location, const item &sample )
{
    if( act.str_values.size() != 5 || act.str_values[0] != "realtime_map_drink" ) {
        return false;
    }
    const bool infinite = act.str_values[1] == "infinite";
    if( infinite ? ( !act.targets.empty() || location || sample.charges != 1 ) :
        ( act.str_values[1] != "finite" || act.targets.size() != 1 || !location ||
          !act.targets.front() || act.targets.front() != location ) ) {
        return false;
    }
    const item &drink = infinite ? sample : *location;
    if( drink.typeId().str() != act.str_values[4] || !drink.made_of( phase_id::LIQUID ) ||
        !consume_activity_actor::supports_realtime_consumption( drink ) ||
        !liquid_handler::map_supply_available( who, here, act.placement, location, drink.typeId(), infinite ) ) {
        return false;
    }
    const auto tile = here.get_bub( act.placement );
    return here.ter( tile ).id().str() == act.str_values[2] &&
           storage_fixture_key( here, tile ) == act.str_values[3] &&
           ( !infinite || here.liquid_from( tile ).made_of( phase_id::LIQUID ) );
}

bool start_map_drink( Character &who, map &here, const tripoint_bub_ms &tile,
                      const item_location &liquid )
{
    if( !get_creature_tracker().continuous_projection() || !who.is_avatar() || who.activity ||
        !here.inbounds( tile ) ) {
        return false;
    }
    item sample;
    if( !liquid ) {
        sample = here.liquid_from( tile );
        if( !sample.has_infinite_charges() ) {
            return false;
        }
        sample.charges = 1;
    }
    const auto type = liquid ? liquid->typeId() : sample.typeId();
    player_activity job{ liquid ? consume_activity_actor( liquid ) : consume_activity_actor( sample ) };
    job.placement = here.get_abs( tile );
    job.str_values = { "realtime_map_drink", liquid ? "finite" : "infinite",
                       here.ter( tile ).id().str(), storage_fixture_key( here, tile ), type.str() };
    if( liquid ) {
        job.targets.push_back( liquid );
    }
    if( !valid_map_drink( job, who, here, liquid, sample ) ) {
        return false;
    }
    who.assign_activity( job );
    if( !consume_activity_actor::is_realtime_consumption( who.activity, who ) ) {
        return false;
    }
    who.last_item = type;
    return true;
}

void draw_map_liquid( Character &who, map &here, const tripoint_bub_ms &tile,
                      const item_location &source )
{
    if( !live_menu_active() || !here.inbounds( tile ) || who.activity ) {
        return;
    }
    const auto where = here.get_abs( tile );
    const bool infinite = !source;
    item sample = infinite ? here.liquid_from( tile ) : *source;
    if( sample.is_null() || !liquid_handler::can_handle_liquid( sample ) ) {
        return;
    }
    const auto valid = [&, revision = storage_revision( here, tile )] {
        return !modal_input_interrupted() && !who.activity && here.get_abs( tile ) == where &&
               storage_revision( here, tile ) == revision &&
               liquid_handler::map_supply_available( who, here, where, source, sample.typeId(), infinite );
    };
    scoped_menu_target guard( valid );
    liquid_dest_opt target;
    if( !valid() || !liquid_handler::get_liquid_target( sample, nullptr, 0, &tile, nullptr, nullptr,
            target ) || !valid() ) {
        return;
    }
    if( target.dest_opt == LD_CONSUME ) {
        if( !start_map_drink( who, here, tile, source ) ) {
            who.add_msg_if_player( m_info, _( "You can't do that right now." ) );
        }
        return;
    }
    liquid_handler::choose_measured_transfer( who, here, sample, target, valid,
    [&]( player_activity &draft, int destination_tank ) {
        return prepare_map_transfer( draft, who, here, tile, infinite ? sample : *source, target, destination_tank );
    } );
}

void examine_keg( Character &who, map &here, const tripoint_bub_ms &tile )
{
    if( !live_menu_active() || !here.inbounds( tile ) || who.activity || !iexamine::has_keg( tile ) ) {
        return;
    }
    const auto where = here.get_abs( tile );
    auto items = here.i_at( tile );
    if( items.size() > 1 || ( !items.empty() && !items.begin()->made_of_from_type( phase_id::LIQUID ) ) ) {
        who.add_msg_if_player( m_info, fp3d_ui::text( "Remove the other items first.", "请先移走桶内的其他物品。" ) );
        return;
    }
    const bool empty = items.empty();
    item_location drink;
    if( !empty ) {
        drink = item_location( map_cursor( tile ), &*items.begin() );
    }
    const auto valid = [&, revision = storage_revision( here, tile ), count = empty ? 0 : drink->charges] {
        if( modal_input_interrupted() || who.activity || here.get_abs( tile ) != where ||
            square_dist( who.pos_abs(), where ) > 1 || who.posz() != where.z() ||
            storage_revision( here, tile ) != revision || !iexamine::has_keg( tile ) ) {
            return false;
        }
        const auto stack = here.i_at( tile );
        return empty ? stack.empty() : ( drink && stack.size() == 1 &&
                                         drink.get_item() == &*stack.begin() && drink->charges == count );
    };
    scoped_menu_target guard( valid );
    if( !empty ) {
        enum { dispense, consume, refill };
        uilist options;
        const auto capacity = here.furn( tile )->keg_capacity;
        options.text = string_format( _( "%1$s with %2$s (%3$d)    %4$s / %5$s" ),
                                      here.name( tile ), drink->tname(), drink->charges,
                                      vol_to_string( drink->volume(), true, true ), vol_to_string( capacity, true, true ) );
        const bool available = drink->made_of( phase_id::LIQUID ) && drink->is_owned_by( who, true );
        options.addentry( dispense, available, MENU_AUTOASSIGN, _( "Dispense or dump %s" ), drink->tname() );
        options.addentry( consume, available && drink->is_food(), MENU_AUTOASSIGN, _( "Have a drink" ) );
        options.addentry( refill, available && drink->volume() < capacity, MENU_AUTOASSIGN, _( "Refill" ) );
        options.query();
        if( !valid() ) {
            return;
        }
        if( options.ret == dispense ) {
            draw_map_liquid( who, here, tile, drink );
            return;
        }
        if( options.ret == consume ) {
            if( !start_map_drink( who, here, tile, drink ) ) {
                who.add_msg_if_player( m_info, _( "You can't do that right now." ) );
            }
            return;
        }
        if( options.ret != refill ) {
            return;
        }
    }
    // Use one explicit source. Bulk use_charges could drain a sealed bottle
    // or a different pocket of the same type while a live menu is open.
    std::vector<liquid_pour> offers;
    uilist bottles;
    bottles.text = _( "Store which drink?" );
    for( const auto &loc : who.all_items_loc() ) {
        if( !loc || !loc.has_parent() || !loc->made_of( phase_id::LIQUID ) ) {
            continue;
        }
        auto plan = plan_map_pour( who, here, loc, where );
        if( plan && plan->destination_type == "keg" ) {
            bottles.addentry( static_cast<int>( offers.size() ), true, MENU_AUTOASSIGN, "%s — %s",
                              loc.parent_item()->display_name(), loc->display_name() );
            offers.push_back( std::move( *plan ) );
        }
    }
    if( offers.empty() ) {
        who.add_msg_if_player( m_info, _( "You don't have any drinks to fill the %s with." ), here.name( tile ) );
        return;
    }
    bottles.query();
    if( !valid() || bottles.ret < 0 || static_cast<size_t>( bottles.ret ) >= offers.size() ) {
        return;
    }
    auto &plan = offers[bottles.ret];
    scoped_menu_target bottle( [&] {
        return plan.source && plan.source->charges == plan.available &&
               container_work_site( who, plan.source ) == plan.source_site;
    } );
    plan.requested = liquid_handler::transfer_amount( plan.amount );
    if( plan.requested && valid() && !start_liquid_pour( who, plan ) ) {
        who.add_msg_if_player( m_info, _( "You can't do that right now." ) );
    }
}

static bool bind_measured_destination( player_activity &job, Character &who, map &here,
                                       const liquid_dest_opt &target, int destination_tank,
                                       const item &liquid, const char *tag, const std::string &source_site )
{
    std::string destination_site;
    switch( target.dest_opt ) {
        case LD_ITEM:
            destination_site = container_work_site( who, target.item_loc );
            if( destination_site.empty() ) {
                return false;
            }
            serialize_liquid_target( job, target.item_loc );
            break;
        case LD_VEH:
            if( !target.veh || destination_tank < 0 || destination_tank >= target.veh->part_count() ||
                !target.veh->part( destination_tank ).is_available() ||
                !target.veh->part( destination_tank ).is_tank() ||
                !target.veh->part( destination_tank ).can_reload( liquid ) ) {
                return false;
            }
            destination_site = tank_site( *target.veh );
            serialize_liquid_target( job, vpart_reference( *target.veh, destination_tank ) );
            break;
        case LD_KEG:
        case LD_GROUND:
            if( !here.inbounds( target.pos ) ||
                iexamine::has_keg( target.pos ) != ( target.dest_opt == LD_KEG ) ) {
                return false;
            }
            serialize_liquid_target( job, target.pos );
            break;
        default:
            return false;
    }
    if( job.str_values.size() != 7 ) {
        return false;
    }
    job.str_values[1] = tag;
    job.str_values.push_back( source_site );
    job.str_values.push_back( destination_site );
    return true;
}

static int finish_transfer_draft( player_activity &draft, player_activity &job, Character &who,
                                  map &here, const item &liquid )
{
    job.index = liquid.charges;
    if( !liquid_handler::validate_realtime_transfer( job, who, here ) ) {
        return 0;
    }
    job.index = liquid_transfer_limit( job, who, here, liquid );
    if( job.index <= 0 ) {
        return 0;
    }
    draft = std::move( job );
    return draft.index;
}

int prepare_map_transfer( player_activity &draft, Character &who, map &here,
                          const tripoint_bub_ms &tile, const item &liquid,
                          const liquid_dest_opt &target, int destination_tank )
{
    draft = player_activity();
    if( !get_creature_tracker().continuous_projection() || !who.is_avatar() ||
        !here.inbounds( tile ) || !liquid.made_of( phase_id::LIQUID ) || liquid.charges <= 0 ) {
        return 0;
    }
    player_activity job( ACT_FILL_LIQUID );
    serialize_liquid_source( job, tile, liquid );
    const bool infinite = liquid.has_infinite_charges();
    if( infinite != job.targets.empty() ||
        !bind_measured_destination( job, who, here, target, destination_tank, liquid,
                                    measured_map_tag, infinite ? "infinite" : "finite" ) ) {
        return 0;
    }
    return finish_transfer_draft( draft, job, who, here, liquid );
}

int prepare_tank_transfer( player_activity &draft, Character &who, map &here,
                           const vehicle &source, int tank, const liquid_dest_opt &target,
                           int destination_tank, int faucet )
{
    draft = player_activity();
    if( !get_creature_tracker().continuous_projection() || !who.is_avatar() ||
        tank < 0 || tank >= source.part_count() ||
        !liquid_handler::realtime_source_tank( source.part( tank ), nullptr ) ) {
        return 0;
    }
    const item &liquid = source.part( tank ).get_base().only_item();
    player_activity job( ACT_FILL_LIQUID );
    serialize_liquid_source( job, source, tank, liquid );
    if( !bind_measured_destination( job, who, here, target, destination_tank, liquid,
                                    measured_tank_tag, tank_site( source ) ) ) {
        return 0;
    }
    vehicle *live = here.realtime_vehicle_by_id( source.realtime_entity_id );
    if( live != &source || faucet < -1 ) {
        return 0;
    }
    // Leave the native destination container in slot zero.
    auto base = live->part_base( tank );
    job.targets.emplace_back( base, &base->only_item() );
    job.str_values.push_back( faucet < 0 ? "tank" : "faucet" );
    if( faucet >= 0 && !liquid_handler::bind_faucet( job, who, here, *live, faucet ) ) {
        return 0;
    }
    return finish_transfer_draft( draft, job, who, here, liquid );
}

static bool start_measured_transfer( Character &who, map &here, player_activity &draft, int amount,
                                     const char *tag )
{
    if( !get_creature_tracker().continuous_projection() || !who.is_avatar() || who.activity ||
        who.is_dead_state() || who.in_sleep_state() || draft.id() != ACT_FILL_LIQUID ||
        draft.get_str_value( 1 ) != tag || amount <= 0 || amount > draft.index ||
        !liquid_handler::validate_realtime_transfer( draft, who, here ) ) {
        return false;
    }
    item portion;
    switch( static_cast<liquid_source_type>( draft.values[0] ) ) {
        case liquid_source_type::VEHICLE: {
            const auto source = here.veh_at( draft.coords[0] );
            portion = source->vehicle().part( draft.values[1] ).get_base().only_item();
            break;
        }
        case liquid_source_type::MAP_ITEM:
            portion = *draft.targets.back();
            break;
        case liquid_source_type::INFINITE_MAP:
            portion = here.liquid_from( here.get_bub( draft.coords[0] ) );
            break;
        default:
            return false;
    }
    if( !portion.made_of( phase_id::LIQUID ) || portion.typeId().str() != draft.str_values[2] ||
        amount > liquid_transfer_limit( draft, who, here, portion ) ) {
        return false;
    }
    portion.charges = amount;
    draft.index = amount;
    draft.moves_left = draft.moves_total = liquid_moves( draft, who, here, portion );
    who.assign_activity( std::move( draft ) );
    return who.activity.id() == ACT_FILL_LIQUID;
}

bool start_map_transfer( Character &who, map &here, player_activity draft, int amount )
{
    return start_measured_transfer( who, here, draft, amount, measured_map_tag );
}

bool start_tank_transfer( Character &who, map &here, player_activity draft, int amount )
{
    return start_measured_transfer( who, here, draft, amount, measured_tank_tag );
}

} // namespace realtime
