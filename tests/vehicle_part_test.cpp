#include <algorithm>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "avatar.h"
#include "calendar.h"
#include "cata_catch.h"
#include "cata_scope_helpers.h"
#include "character.h"
#include "coordinates.h"
#include "creature_tracker.h"
#include "flag.h"
#include "inventory.h"
#include "item.h"
#include "item_location.h"
#include "itype.h"
#include "json.h"
#include "json_loader.h"
#include "map.h"
#include "map_helpers.h"
#include "line.h"
#include "memory_fast.h"
#include "monster.h"
#include "realtime_collision.h"
#include "realtime_session.h"
#include "realtime_vehicle.h"
#include "player_activity.h"
#include "player_helpers.h"
#include "point.h"
#include "realtime_modal_input.h"
#include "recipe.h"
#include "requirements.h"
#include "type_id.h"
#include "units.h"
#include "value_ptr.h"
#include "veh_type.h"
#include "veh_utils.h"
#include "vehicle.h"
#include "vpart_position.h"
#include "vpart_range.h"

static const activity_id ACT_CRAFT( "ACT_CRAFT" );

static const ammotype ammo_flammable( "flammable" );
static const ammotype ammo_water( "water" );

static const damage_type_id damage_bash( "bash" );

static const itype_id itype_backpack( "backpack" );
static const itype_id itype_fridge_test( "fridge_test" );
static const itype_id itype_metal_tank_test( "metal_tank_test" );
static const itype_id itype_oatmeal( "oatmeal" );
static const itype_id itype_water_clean( "water_clean" );
static const itype_id itype_water_faucet( "water_faucet" );

static const recipe_id recipe_oatmeal_cooked( "oatmeal_cooked" );

static const trait_id trait_DEBUG_CNF( "DEBUG_CNF" );

static const vpart_id vpart_ap_fridge_test( "ap_fridge_test" );
static const vpart_id vpart_halfboard( "halfboard" );
static const vpart_id vpart_tank_test( "tank_test" );

static const vproto_id vehicle_prototype_test_rv( "test_rv" );

static time_point midnight = calendar::turn_zero;
static time_point midday = midnight + 12_hours;

TEST_CASE( "live_vehicle_menu_revalidates_parts_across_input_waits", "[vehicle][realtime_vehicle]" )
{
    clear_map();
    map &here = get_map();
    auto previous = realtime::exchange_modal_input( {} );
    on_out_of_scope restore( [&] {
        realtime::exchange_modal_input( std::move( previous ) );
        clear_vehicles();
    } );
    vehicle *car = here.add_vehicle( vproto_id( "none" ), tripoint_bub_ms( 65, 65, 0 ),
                                    0_degrees, 0, 0, false );
    REQUIRE( car );
    REQUIRE( car->install_part( here, point_rel_ms::zero, vpart_id( "frame" ) ) >= 0 );
    const int index = car->install_part( here, point_rel_ms::zero, vpart_id( "door" ) );
    REQUIRE( index >= 0 );
    vehicle_part &door = car->part( index );
    const auto before = door.realtime_part_id;
    veh_menu classic( car, "classic" );
    classic.watch_part( index );
    CHECK( door.realtime_part_id == before );
    realtime::modal_input_state state;
    state.idle = [] { return true; };
    realtime::exchange_modal_input( std::move( state ) );
    veh_menu menu( *car, "live" );
    menu.watch_part( index );
    REQUIRE( menu.live_targets_valid() );
    REQUIRE( door.realtime_part_id != 0 );
    SECTION( "same mount and index but a new part" ) {
        door.realtime_part_id = ++car->realtime_last_part;
    }
    SECTION( "open state changed" ) {
        door.open = !door.open;
    }
    SECTION( "lock state changed" ) {
        door.locked = !door.locked;
    }
    SECTION( "device switched during input" ) {
        door.enabled = !door.enabled;
    }
    SECTION( "removed while another menu was open" ) {
        here.destroy_vehicle( car );
        CHECK_FALSE( menu.live_targets_valid() );
        return;
    }
    CHECK_FALSE( menu.live_targets_valid() );
    CHECK( classic.live_targets_valid() );
    menu.reset();
    menu.watch_part( index );
    CHECK( menu.live_targets_valid() );
}

TEST_CASE( "live_part_groups_keep_single_part_identity_order_after_a_grid_merge",
           "[vehicle][realtime_vehicle]" )
{
    clear_map();
    on_out_of_scope cleanup( [] { clear_vehicles(); } );
    map &here = get_map();
    vehicle *car = here.add_vehicle( vproto_id( "none" ), tripoint_bub_ms( 65, 65, 0 ),
                                    0_degrees, 0, 0, false );
    REQUIRE( car );
    std::vector<int> frames;
    for( int x = 0; x < 6; ++x ) {
        const int index = car->install_part( here, point_rel_ms( x, 0 ), vpart_id( "frame" ) );
        REQUIRE( index >= 0 );
        frames.push_back( index );
    }
    const std::vector<std::uint64_t> initial = { 8, 8, 0, 12, 12, 23 };
    const auto reset = [&] {
        car->realtime_last_part = 0;
        for( size_t i = 0; i < frames.size(); ++i ) {
            car->part( frames[i] ).realtime_part_id = initial[i];
        }
    };
    reset();
    const std::vector<int> group = { frames[1], frames[2], frames[0], frames[3], frames[1] };
    for( const int index : group ) {
        REQUIRE( realtime::ensure_part_identity( *car, index ) );
    }
    std::vector<std::uint64_t> expected;
    for( const int index : frames ) {
        expected.push_back( car->part( index ).realtime_part_id );
    }
    const auto last = car->realtime_last_part;
    reset();
    REQUIRE( realtime::ensure_part_identities( *car, group ) );
    CHECK( car->realtime_last_part == last );
    CHECK( car->part( frames[4] ).realtime_part_id == 12 );
    CHECK( car->part( frames[5] ).realtime_part_id == 23 );
    for( size_t i = 0; i < frames.size(); ++i ) {
        CHECK( car->part( frames[i] ).realtime_part_id == expected[i] );
    }
    reset();
    CHECK_FALSE( realtime::ensure_part_identities( *car, { frames[2], car->part_count() } ) );
    CHECK( car->part( frames[2] ).realtime_part_id == 0 );
    CHECK( realtime::ensure_part_identities( *car, {} ) );
}

TEST_CASE( "live_vehicle_switches_apply_only_to_the_displayed_group",
           "[vehicle][realtime_vehicle][power]" )
{
    clear_map();
    clear_avatar();
    map &here = get_map();
    auto previous = realtime::exchange_modal_input( {} );
    on_out_of_scope restore( [&] {
        realtime::exchange_modal_input( std::move( previous ) );
        clear_vehicles();
        clear_avatar();
    } );
    vehicle *car = here.add_vehicle( vproto_id( "none" ), tripoint_bub_ms( 65, 65, 0 ),
                                    0_degrees, 0, 0, false );
    REQUIRE( car );
    car->is_locked = false;
    car->set_owner( get_avatar() );
    const auto install = [&]( int x, const char *type ) {
        const point_rel_ms mount( x, 0 );
        REQUIRE( car->install_part( here, mount, vpart_id( "frame" ) ) >= 0 );
        const int index = car->install_part( here, mount, vpart_id( type ) );
        REQUIRE( index >= 0 );
        car->part( index ).enabled = false;
        return index;
    };
    const int battery = install( 0, "small_storage_battery" );
    const int first = install( 1, "minifridge" );
    const int second = install( 2, "minifridge" );
    car->refresh();
    here.add_vehicle_to_cache( car );
    REQUIRE( car->part( battery ).ammo_set( itype_id( "battery" ), 100 ) == 100 );

    veh_menu_item classic;
    classic.watch_devices( *car, "FRIDGE" );
    realtime::modal_input_state state;
    state.idle = [] { return true; };
    realtime::exchange_modal_input( std::move( state ) );
    veh_menu menu( *car, "electronics" );
    car->build_electronics_menu( here, menu );
    const auto rows = menu.get_items();
    const auto row = std::find_if( rows.begin(), rows.end(), []( const veh_menu_item &entry ) {
        return entry._hotkey_action == "TOGGLE_FRIDGE";
    } );
    REQUIRE( row != rows.end() );
    REQUIRE( row->_enabled );
    REQUIRE( row->devices_valid() );
    const size_t index = row - rows.begin();
    SECTION( "same label and hotkey after replacing only the second fridge" ) {
        car->part( second ).realtime_part_id = ++car->realtime_last_part;
        veh_menu rebuilt( *car, "electronics" );
        car->build_electronics_menu( here, rebuilt );
        const auto current = rebuilt.get_items();
        REQUIRE( index < current.size() );
        CHECK( current[index]._text == row->_text );
        CHECK( current[index]._hotkey_action == row->_hotkey_action );
        CHECK( current[index].devices_valid() );
    }
    SECTION( "a third fridge joined the group during input" ) {
        const int third = install( 3, "minifridge" );
        car->refresh();
        CHECK_FALSE( menu.submit( index ) );
        CHECK_FALSE( car->part( third ).enabled );
    }
    SECTION( "installed device moved to a different mount" ) {
        std::swap( car->part( first ).mount, car->part( second ).mount );
    }
    SECTION( "a group member switched independently" ) {
        car->part( second ).enabled = true;
        CHECK_FALSE( row->devices_valid() );
        CHECK_FALSE( menu.submit( index ) );
        CHECK_FALSE( car->part( first ).enabled );
        CHECK( car->part( second ).enabled );
        return;
    }
    SECTION( "an unrelated charge change does not invalidate the switch" ) {
        car->discharge_battery( here, 1 );
        REQUIRE( row->devices_valid() );
        CHECK( menu.submit( index ) );
        CHECK( car->part( first ).enabled );
        CHECK( car->part( second ).enabled );
        CHECK_FALSE( row->devices_valid() );
        return;
    }
    SECTION( "destroying the chassis invalidates copied menu rows" ) {
        here.destroy_vehicle( car );
        CHECK_FALSE( row->devices_valid() );
        CHECK_FALSE( menu.submit( index ) );
        return;
    }
    CHECK_FALSE( row->devices_valid() );
    CHECK( classic.devices_valid() );
    CHECK_FALSE( menu.submit( index ) );
    CHECK_FALSE( car->part( first ).enabled );
    CHECK_FALSE( car->part( second ).enabled );
}

TEST_CASE( "live_tank_purifier_conserves_water_and_requires_full_payment",
           "[vehicle][realtime_vehicle][power]" )
{
    clear_map();
    clear_avatar();
    map &here = get_map();
    avatar &you = get_avatar();
    auto &tracker = get_creature_tracker();
    const bool projection = tracker.continuous_projection();
    realtime::modal_input_state state;
    state.idle = [] { return true; };
    auto previous = realtime::exchange_modal_input( std::move( state ) );
    on_out_of_scope restore( [&] {
        realtime::exchange_modal_input( std::move( previous ) );
        tracker.set_continuous_projection( projection );
        clear_vehicles();
        clear_avatar();
    } );
    tracker.set_continuous_projection( true );
    const tripoint_bub_ms pos( 60, 60, 0 );
    you.setpos( here, pos + tripoint_rel_ms::north );
    vehicle *car = here.add_vehicle( vproto_id( "none" ), pos, 0_degrees, 0, 0, false );
    REQUIRE( car );
    const auto install = [&]( int x, const vpart_id &part ) {
        const point_rel_ms mount( x, 0 );
        REQUIRE( car->install_part( here, mount, vpart_id( "frame" ) ) >= 0 );
        const int index = car->install_part( here, mount, part );
        REQUIRE( index >= 0 );
        return index;
    };
    const int tank = install( 0, vpart_tank_test );
    const int station = car->install_part( here, point_rel_ms::zero, vpart_id( "water_purifier" ) );
    REQUIRE( station >= 0 );
    const int funnel = car->install_part( here, point_rel_ms::zero, vpart_id( "funnel" ) );
    REQUIRE( funnel >= 0 );
    const int battery = install( 1, vpart_id( "small_storage_battery" ) );
    car->refresh();
    here.add_vehicle_to_cache( car );
    here.build_map_cache( 0, true );
    car->is_locked = false;
    const itype_id water( "water" );
    const itype_id electricity( "battery" );
    const int cost = itype_id( "water_purifier" )->charges_to_use();
    REQUIRE( cost > 0 );
    auto &reservoir = car->part( tank );
    auto &power = car->part( battery );
    REQUIRE( reservoir.ammo_set( water, 3 ) == 3 );
    REQUIRE( power.ammo_set( electricity, 3 * cost ) == 3 * cost );
    using veh_utils::water_result;
    const auto collect = [&]( int rain ) {
        return veh_utils::process_tank_water( here, *car, funnel, tank, rain );
    };

    SECTION( "the single tank menu can use the last unit of energy" ) {
        veh_menu selector( *car, "tank" );
        selector.purify_tank( you, here, station );
        CHECK( reservoir.ammo_current() == itype_water_clean );
        CHECK( reservoir.ammo_remaining() == 3 );
        CHECK( power.ammo_remaining() == 0 );
    }
    SECTION( "insufficient power leaves both resources untouched" ) {
        REQUIRE( power.ammo_set( electricity, 3 * cost - 1 ) == 3 * cost - 1 );
        CHECK( veh_utils::process_tank_water( here, *car, station, tank ) ==
               water_result::insufficient_power );
        CHECK( reservoir.ammo_current() == water );
        CHECK( reservoir.ammo_remaining() == 3 );
        CHECK( power.ammo_remaining() == 3 * cost - 1 );
    }
    SECTION( "an identical refill invalidates an open selector" ) {
        veh_menu selector( *car, "tank" );
        selector.watch_reservoir( tank );
        REQUIRE( selector.live_targets_valid() );
        REQUIRE( reservoir.ammo_set( water, 3 ) == 3 );
        CHECK_FALSE( selector.live_targets_valid() );
    }
    SECTION( "old untreated water and rain are purified together" ) {
        REQUIRE( power.ammo_set( electricity, 5 * cost ) == 5 * cost );
        CHECK( collect( 2 ) == water_result::purified );
        CHECK( reservoir.ammo_current() == itype_water_clean );
        CHECK( reservoir.ammo_remaining() == 5 );
        CHECK( power.ammo_remaining() == 0 );
    }
    SECTION( "unpowered collection preserves previous contents without a partial debit" ) {
        CHECK( collect( 2 ) == water_result::collected );
        CHECK( reservoir.ammo_current() == water );
        CHECK( reservoir.ammo_remaining() == 5 );
        CHECK( power.ammo_remaining() == 3 * cost );
    }
    SECTION( "only incoming rain that fits costs power" ) {
        const int capacity = reservoir.item_capacity( itype_water_clean );
        REQUIRE( capacity > 1 );
        REQUIRE( reservoir.ammo_set( itype_water_clean, capacity - 1 ) == capacity - 1 );
        CHECK( collect( 5 ) == water_result::purified );
        CHECK( collect( 1 ) == water_result::unavailable );
        CHECK( reservoir.ammo_current() == itype_water_clean );
        CHECK( reservoir.ammo_remaining() == capacity );
        CHECK( power.ammo_remaining() == 2 * cost );
    }
    SECTION( "empty tank receives only collected rain" ) {
        reservoir.ammo_unset();
        CHECK( collect( 2 ) == water_result::purified );
        CHECK( reservoir.ammo_current() == itype_water_clean );
        CHECK( reservoir.ammo_remaining() == 2 );
        CHECK( power.ammo_remaining() == cost );
    }
    SECTION( "no live processing in classic worlds" ) {
        tracker.set_continuous_projection( false );
        CHECK( collect( 1 ) == water_result::unavailable );
        CHECK( veh_utils::process_tank_water( here, *car, station, tank ) == water_result::unavailable );
        CHECK( reservoir.ammo_current() == water );
        CHECK( reservoir.ammo_remaining() == 3 );
        CHECK( power.ammo_remaining() == 3 * cost );
    }
}

TEST_CASE( "live_vehicle_cleaners_require_the_original_load_and_current_resources",
           "[vehicle][realtime_vehicle][power]" )
{
    clear_map();
    clear_avatar();
    map &here = get_map();
    avatar &you = get_avatar();
    auto &tracker = get_creature_tracker();
    const bool projection = tracker.continuous_projection();
    realtime::modal_input_state state;
    state.idle = [] { return true; };
    auto previous = realtime::exchange_modal_input( std::move( state ) );
    on_out_of_scope restore( [&] {
        realtime::exchange_modal_input( std::move( previous ) );
        tracker.set_continuous_projection( projection );
        clear_vehicles();
        clear_avatar();
    } );
    tracker.set_continuous_projection( true );
    const tripoint_bub_ms pos( 60, 60, 0 );
    you.setpos( here, pos + tripoint_rel_ms::north );
    you.wear_item( item( itype_backpack ) );
    vehicle *car = here.add_vehicle( vproto_id( "none" ), pos, 0_degrees, 0, 0, false );
    REQUIRE( car );
    const auto install = [&]( int x, const vpart_id &part ) {
        const point_rel_ms mount( x, 0 );
        REQUIRE( car->install_part( here, mount, vpart_id( "frame" ) ) >= 0 );
        const int index = car->install_part( here, mount, part );
        REQUIRE( index >= 0 );
        return index;
    };
    const int washer = install( 0, vpart_id( "washing_machine" ) );
    const int tank = install( 1, vpart_tank_test );
    const int battery = install( 2, vpart_id( "small_storage_battery" ) );
    const int fridge = install( 3, vpart_id( "minifridge" ) );
    car->refresh();
    here.add_vehicle_to_cache( car );
    here.build_map_cache( 0, true );
    car->is_locked = false;
    car->part( washer ).enabled = false;
    car->part( fridge ).enabled = false;
    const itype_id electricity( "battery" );
    const itype_id soap( "soap_flakes" );
    REQUIRE( car->part( battery ).ammo_set( electricity, 100 ) == 100 );
    car->part( tank ).ammo_set( itype_water_clean, 30 );
    REQUIRE( car->fuel_left( here, itype_water_clean ) == 30 );
    REQUIRE( you.i_add( item( soap, calendar::turn, 7 ) ) );
    // Item birthdays cannot precede turn zero, even when another test reset the clock.
    restore_on_out_of_scope restore_turn( calendar::turn );
    calendar::turn = std::max( calendar::turn, calendar::turn_zero + 1_days );
    item shirt( itype_id( "tshirt" ) );
    shirt.set_flag( flag_FILTHY );
    shirt.set_age( 1_days );
    REQUIRE( shirt.age() == 1_days );
    REQUIRE( car->add_item( here, car->part( washer ), shirt ) );
    veh_menu menu( *car, "cleaner" );
    menu.watch_part( washer );
    REQUIRE( menu.live_targets_valid() );
    SECTION( "replacing the contents with another identical shirt invalidates the choice" ) {
        auto items = car->get_items( car->part( washer ) );
        items.erase( items.begin() );
        REQUIRE( car->add_item( here, car->part( washer ), shirt ) );
        CHECK_FALSE( menu.live_targets_valid() );
    }
    SECTION( "power lost after opening the device menu" ) {
        car->build_electronics_menu( here, menu );
        const auto actions = menu.get_items();
        const auto turn_on = std::find_if( actions.begin(), actions.end(), []( const auto &entry ) {
            return entry._hotkey_action == "TOGGLE_FRIDGE";
        } );
        REQUIRE( turn_on != actions.end() );
        REQUIRE( turn_on->_enabled );
        car->discharge_battery( here, 100 );
        turn_on->_on_submit();
        CHECK_FALSE( car->part( fridge ).enabled );
        car->use_washing_machine( here, washer );
        CHECK_FALSE( car->part( washer ).enabled );
        CHECK( car->fuel_left( here, itype_water_clean ) == 30 );
        CHECK( you.charges_of( soap ) == 7 );
        CHECK( car->get_items( car->part( washer ) ).begin()->age() == 1_days );
    }
    SECTION( "changing tank contents invalidates only the material selector" ) {
        veh_menu selector( *car, "tank" );
        selector.watch_reservoir( tank );
        menu.watch_part( tank );
        REQUIRE( selector.live_targets_valid() );
        REQUIRE( menu.live_targets_valid() );
        REQUIRE( car->drain( here, itype_water_clean, 1 ) == 1 );
        CHECK_FALSE( selector.live_targets_valid() );
        CHECK( menu.live_targets_valid() );
        selector.reset();
        selector.watch_reservoir( tank );
        REQUIRE( selector.live_targets_valid() );
        car->part( tank ).ammo_set( itype_id( "water" ), 29 );
        CHECK_FALSE( selector.live_targets_valid() );
    }
    SECTION( "insufficient water consumes no detergent" ) {
        car->drain( here, itype_water_clean, 7 );
        car->use_washing_machine( here, washer );
        CHECK_FALSE( car->part( washer ).enabled );
        CHECK( car->fuel_left( here, itype_water_clean ) == 23 );
        CHECK( you.charges_of( soap ) == 7 );
    }
    SECTION( "starting consumes one batch and stopping does not pay again" ) {
        car->use_washing_machine( here, washer );
        REQUIRE( car->part( washer ).enabled );
        CHECK_FALSE( menu.live_targets_valid() );
        CHECK( car->get_items( car->part( washer ) ).begin()->age() == 0_turns );
        CHECK( car->fuel_left( here, itype_water_clean ) == 6 );
        CHECK( you.charges_of( soap ) == 2 );
        car->use_washing_machine( here, washer );
        CHECK_FALSE( car->part( washer ).enabled );
        CHECK( car->fuel_left( here, itype_water_clean ) == 6 );
        CHECK( you.charges_of( soap ) == 2 );
    }
}

TEST_CASE( "live_vehicle_adjacent_targets_are_bound_until_submission", "[vehicle][realtime_vehicle]" )
{
    clear_map();
    clear_avatar();
    avatar &you = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms origin( 65, 65, 0 );
    const auto site = origin + tripoint_rel_ms::east;
    const auto source = origin + tripoint_rel_ms::north;
    you.setpos( here, origin );
    creature_tracker &tracker = get_creature_tracker();
    const bool projection = tracker.continuous_projection();
    realtime::modal_input_state state;
    state.idle = [] { return true; };
    auto previous = realtime::exchange_modal_input( std::move( state ) );
    on_out_of_scope cleanup( [&] {
        realtime::exchange_modal_input( std::move( previous ) );
        tracker.set_continuous_projection( projection );
        clear_map();
    } );
    tracker.set_continuous_projection( true );
    vehicle *car = here.add_vehicle( vproto_id( "none" ), site, 0_degrees, 0, 0, false );
    REQUIRE( car );
    car->realtime_pose = realtime::ground_vehicle_pose( *car );

    SECTION( "seed drill checks the original inventory piles before moving any seeds" ) {
        const int drill = car->install_part( here, point_rel_ms::zero, vpart_id( "seed_drill" ) );
        REQUIRE( drill >= 0 );
        here.rebuild_vehicle_level_caches();
        REQUIRE( you.wear_item( item( itype_backpack ), false ) );
        const itype_id type( "seed_wheat" );
        item seed( type );
        seed.charges = 1;
        REQUIRE( you.i_add( seed ) );
        REQUIRE( you.i_add( seed ) );
        const auto sources = veh_utils::planter_seeds( you );
        REQUIRE_FALSE( sources.empty() );
        const auto load = [&]( int amount ) {
            return veh_utils::load_planter( you, here, *car, drill, sources, type, amount );
        };
        const auto carried = [&] {
            int total = 0;
            for( const auto &pile : veh_utils::planter_seeds( you ) ) {
                total += pile.count;
            }
            return total;
        };
        REQUIRE( carried() == 2 );
        auto cargo = car->get_items( car->part( drill ) );
        SECTION( "cancel and oversized requests leave both inventories intact" ) {
            CHECK( load( 0 ) == 0 );
            CHECK( load( 3 ) == 0 );
            CHECK( cargo.empty() );
            CHECK( carried() == 2 );
        }
        SECTION( "a missing pile cannot be substituted or partially billed" ) {
            auto *last = sources.back().seed.get();
            REQUIRE( last );
            const int count = last->count();
            for( auto &loc : you.all_items_loc() ) {
                if( loc.get_item() == last ) {
                    loc.remove_item();
                    break;
                }
            }
            REQUIRE_FALSE( sources.back().seed );
            for( int i = 0; i < count; ++i ) {
                REQUIRE( you.i_add( seed ) );
            }
            REQUIRE( carried() == 2 );
            CHECK( load( 2 ) == 0 );
            CHECK( cargo.empty() );
            CHECK( carried() == 2 );
        }
        SECTION( "the drill moves while choosing a quantity" ) {
            car->realtime_pose->speed = 0.1;
            CHECK( load( 1 ) == 0 );
            CHECK( cargo.empty() );
            CHECK( carried() == 2 );
        }
        SECTION( "one seed moves exactly once" ) {
            sources.front().seed->realtime_item_id = 724;
            REQUIRE( load( 1 ) == 1 );
            CHECK( load( 1 ) == 0 );
            CHECK( carried() == 1 );
            REQUIRE( cargo.size() == 1 );
            CHECK( cargo.begin()->count() == 1 );
            CHECK( cargo.begin()->realtime_item_id == ( sources.front().count > 1 ? 0 : 724 ) );
        }
    }

    SECTION( "capture and release preserve the chosen occupant" ) {
        REQUIRE( car->install_part( here, point_rel_ms::zero, vpart_id( "frame" ) ) >= 0 );
        const int locker = car->install_part( here, point_rel_ms::zero, vpart_id( "animal_compartment" ) );
        REQUIRE( locker >= 0 );
        here.rebuild_vehicle_level_caches();
        auto a = make_shared_fast<monster>( mtype_id( "mon_dog" ), source );
        auto b = make_shared_fast<monster>( mtype_id( "mon_dog" ), source );
        a->nickname = "Snow";
        b->nickname = "Ash";
        a->friendly = b->friendly = -1;
        a->set_realtime_entity_id( 721 );
        b->set_realtime_entity_id( 722 );
        REQUIRE( tracker.add( a ) );
        REQUIRE( tracker.add( b ) );
        veh_menu capture( *car, "capture" );
        capture.add_carrier_targets( you, here, locker );
        const auto choices = capture.get_items();
        REQUIRE( choices.size() == 2 );
        const auto selected = std::find_if( choices.begin(), choices.end(), []( const auto &entry ) {
            return entry._text.find( "Ash" ) != std::string::npos;
        } );
        REQUIRE( selected != choices.end() );
        auto &part = car->part( locker );
        SECTION( "selection becomes stale" ) {
            tracker.remove( *b );
            selected->_on_submit();
            CHECK( tracker.shared_monster( *a ) );
            CHECK_FALSE( part.has_flag( vp_flag::animal_flag ) );
        }
        SECTION( "an animal becomes harnessed" ) {
            b->add_effect( efftype_id( "harnessed" ), 1_turns, true );
            selected->_on_submit();
            CHECK( tracker.shared_monster( *b ) );
            CHECK_FALSE( part.has_flag( vp_flag::animal_flag ) );
        }
        SECTION( "only the chosen animal is serialized" ) {
            selected->_on_submit();
            REQUIRE( tracker.shared_monster( *a ) );
            REQUIRE_FALSE( tracker.shared_monster( *b ) );
            REQUIRE( part.has_flag( vp_flag::animal_flag ) );
            REQUIRE( part.get_base().has_var( "contained_json" ) );
            CHECK_FALSE( capture.live_targets_valid() );
            veh_menu release( *car, "release" );
            release.add_carrier_targets( you, here, locker );
            const auto dest = origin + tripoint_rel_ms::south;
            const auto prefix = direction_name( direction_from( origin, dest ) ) + " - ";
            const auto locations = release.get_items();
            const auto target = std::find_if( locations.begin(), locations.end(), [&]( const auto &row ) {
                return row._text.rfind( prefix, 0 ) == 0;
            } );
            REQUIRE( target != locations.end() );
            SECTION( "a new occupant encroaches from the adjacent tile" ) {
                a->setpos( here, dest + tripoint_rel_ms::south );
                a->set_realtime_tile_position( 0.5, 0.03 );
                target->_on_submit();
                CHECK( part.has_flag( vp_flag::animal_flag ) );
                CHECK( part.get_base().has_var( "contained_json" ) );
                CHECK_FALSE( tracker.creature_at<monster>( dest ) );
            }
            SECTION( "release at the chosen tile restores the entity once" ) {
                target->_on_submit();
                REQUIRE_FALSE( part.has_flag( vp_flag::animal_flag ) );
                CHECK_FALSE( part.get_base().has_var( "contained_json" ) );
                CHECK_FALSE( release.live_targets_valid() );
                const monster *restored = tracker.creature_at<monster>( dest );
                REQUIRE( restored );
                CHECK( restored->nickname == "Ash" );
                CHECK( restored->realtime_entity_id() == 722 );
                CHECK( restored->realtime_tile_position()[0] == Approx( 0.5 ) );
                target->_on_submit();
                CHECK( tracker.get_monsters_list().size() == 2 );
            }
        }
    }

    SECTION( "a tiedown selection cannot change direction or overwrite another load" ) {
        REQUIRE( car->install_part( here, point_rel_ms::zero, vpart_id( "frame" ) ) >= 0 );
        const int rack = car->install_part( here, point_rel_ms::zero, vpart_id( "cargo_space" ) );
        REQUIRE( rack >= 0 );
        here.rebuild_vehicle_level_caches();
        const furn_str_id chair( "f_chair" );
        here.furn_set( source, chair );
        veh_menu load( *car, "load" );
        load.add_furniture_targets( you, here, rack, false );
        REQUIRE( load.live_targets_valid() );
        const auto entries = load.get_items();
        REQUIRE( entries.size() == 1 );
        const auto &take = entries.front()._on_submit;
        const auto stored = [&] {
            return car->part( rack ).get_base().get_var( "tied_down_furniture" );
        };
        SECTION( "different furniture at the source" ) {
            here.furn_set( source, furn_str_id( "f_table" ) );
            take();
            CHECK( here.furn( source ) == furn_str_id( "f_table" ) );
            CHECK( stored().empty() );
        }
        SECTION( "the vehicle begins moving or shifts inside its tile" ) {
            car->realtime_pose->speed = 0.1;
            CHECK_FALSE( load.live_targets_valid() );
            car->realtime_pose->speed = 0.0;
            car->realtime_pose->x += 0.05;
            CHECK_FALSE( load.live_targets_valid() );
            take();
            CHECK( here.furn( source ) == chair );
        }
        SECTION( "an item occupies the tiedown" ) {
            item shirt( itype_id( "tshirt" ) );
            REQUIRE( car->add_item( here, car->part( rack ), shirt ) );
            CHECK_FALSE( load.live_targets_valid() );
            take();
            CHECK( here.furn( source ) == chair );
            CHECK( stored().empty() );
        }
        SECTION( "a loaded chair can be placed on clear ground" ) {
            take();
            REQUIRE( stored() == chair.str() );
            CHECK_FALSE( here.has_furn( source ) );
            CHECK_FALSE( load.live_targets_valid() );

            veh_menu unload( *car, "unload" );
            unload.add_furniture_targets( you, here, rack, true );
            REQUIRE( unload.live_targets_valid() );
            const auto targets = unload.get_items();
            const auto prefix = direction_name( direction_from( origin, source ) ) + " - ";
            const auto target = std::find_if( targets.begin(), targets.end(), [&]( const auto &row ) {
                return row._text.rfind( prefix, 0 ) == 0;
            } );
            REQUIRE( target != targets.end() );
            SECTION( "intrusion from the next tile" ) {
                auto visitor = make_shared_fast<monster>( mtype_id( "mon_zombie" ), source + tripoint_rel_ms::north );
                REQUIRE( tracker.add( visitor ) );
                on_out_of_scope remove( [&] { tracker.remove( *visitor ); } );
                visitor->set_realtime_tile_position( 0.5, 0.95 );
                target->_on_submit();
                CHECK( stored() == chair.str() );
                CHECK_FALSE( here.has_furn( source ) );
            }
            SECTION( "a rotated vehicle clips an otherwise empty ground tile" ) {
                const auto ground = site + tripoint_rel_ms::north;
                CHECK( realtime::furniture_destination_clear( here, ground ) );
                car->realtime_pose->heading = 45;
                CHECK_FALSE( realtime::furniture_destination_clear( here, ground ) );
            }
            SECTION( "unload to the selected ground tile" ) {
                target->_on_submit();
                CHECK( here.furn( source ) == chair );
                CHECK( stored().empty() );
                CHECK_FALSE( unload.live_targets_valid() );
            }
        }
    }

    SECTION( "select an individual animal in a shared cell" ) {
        const int yoke = car->install_part( here, point_rel_ms::zero, vpart_id( "yoke_harness" ) );
        REQUIRE( yoke >= 0 );
        here.rebuild_vehicle_level_caches();
        auto first = make_shared_fast<monster>( mtype_id( "mon_horse" ), source );
        auto second = make_shared_fast<monster>( mtype_id( "mon_horse" ), source );
        first->nickname = "Willow";
        second->nickname = "Hazel";
        first->friendly = second->friendly = -1;
        REQUIRE( tracker.add( first ) );
        on_out_of_scope remove_first( [&] { tracker.remove( *first ); } );
        REQUIRE( tracker.add( second ) );
        on_out_of_scope remove_second( [&] { tracker.remove( *second ); } );
        veh_menu harness( *car, "harness" );
        harness.add_harness_targets( you, here, yoke );
        REQUIRE( harness.live_targets_valid() );
        const auto entries = harness.get_items();
        REQUIRE( entries.size() == 2 );
        const auto selected = std::find_if( entries.begin(), entries.end(), []( const auto &row ) {
            return row._text.find( "Hazel" ) != std::string::npos;
        } );
        REQUIRE( selected != entries.end() );
        const efftype_id harnessed( "harnessed" );
        SECTION( "one leaves while the other stays" ) {
            second->setpos( here, origin + tripoint_rel_ms::west );
            selected->_on_submit();
            CHECK_FALSE( first->has_effect( harnessed ) );
            CHECK_FALSE( second->has_effect( harnessed ) );
        }
        SECTION( "friendliness changes" ) {
            second->friendly = 0;
            selected->_on_submit();
            CHECK_FALSE( second->has_effect( harnessed ) );
        }
        SECTION( "a body crosses the edge of the yoke" ) {
            you.set_realtime_tile_position( 0.9, 0.5 );
            selected->_on_submit();
            CHECK_FALSE( second->has_effect( harnessed ) );
        }
        SECTION( "the selected animal moves to the yoke" ) {
            selected->_on_submit();
            REQUIRE( second->has_effect( harnessed ) );
            CHECK_FALSE( first->has_effect( harnessed ) );
            CHECK( first->pos_bub( here ) == source );
            REQUIRE( second->pos_bub( here ) == site );
            CHECK_FALSE( harness.live_targets_valid() );
            SECTION( "a later occupant is not the draft animal" ) {
                first->setpos( here, site );
                CHECK( car->get_monster( here, yoke ) == second.get() );
            }
            SECTION( "the attached animal follows a sub-tile step" ) {
                car->velocity = 1000;
                car->realtime_pose->speed = 1000;
                REQUIRE( realtime::step_vehicle( you, here, *car, {}, std::chrono::milliseconds( 20 ) ) );
                const auto center = realtime::mount_position( *car, yoke );
                CHECK( center.x > here.get_abs( site ).x() + 0.5 );
                CHECK( second->pos_abs().x() + second->realtime_tile_position()[0] == Approx( center.x ) );
            }
        }
    }
}

TEST_CASE( "live_workstation_moves_only_the_selected_tool", "[vehicle][realtime_vehicle][inventory]" )
{
    clear_map();
    clear_avatar();
    map &here = get_map();
    avatar &you = get_avatar();
    auto &tracker = get_creature_tracker();
    const bool projection = tracker.continuous_projection();
    realtime::modal_input_state state;
    state.idle = [] { return true; };
    auto previous = realtime::exchange_modal_input( std::move( state ) );
    on_out_of_scope restore( [&] {
        realtime::exchange_modal_input( std::move( previous ) );
        tracker.set_continuous_projection( projection );
        clear_vehicles();
        clear_avatar();
    } );
    tracker.set_continuous_projection( true );
    const tripoint_bub_ms pos( 65, 65, 0 );
    you.setpos( here, pos + tripoint_rel_ms::north );
    you.wear_item( item( itype_backpack ) );
    vehicle *car = here.add_vehicle( vproto_id( "none" ), pos, 0_degrees, 0, 0, false );
    REQUIRE( car );
    REQUIRE( car->install_part( here, point_rel_ms::zero, vpart_id( "frame" ) ) >= 0 );
    const int station = car->install_part( here, point_rel_ms::zero, vpart_id( "veh_tools_workshop" ) );
    REQUIRE( station >= 0 );
    car->refresh();
    here.add_vehicle_to_cache( car );
    auto &tools = car->get_tools( car->part( station ) );
    REQUIRE( tools.empty() );
    const itype_id type( "tongs" );
    item_location source = you.i_add( item( type ) );
    REQUIRE( source );
    source->realtime_item_id = 4321;
    veh_menu menu( *car, "workshop" );
    menu.watch_part( station );
    REQUIRE( menu.live_targets_valid() );
    SECTION( "an incompatible item stays with the player" ) {
        item_location shirt = you.i_add( item( itype_id( "tshirt" ) ) );
        REQUIRE( shirt );
        CHECK_FALSE( veh_utils::attach_tool( you, *car, station, shirt ) );
        CHECK( shirt );
        CHECK( tools.empty() );
        CHECK( menu.live_targets_valid() );
        return;
    }
    SECTION( "moving away cancels an attachment" ) {
        you.setpos( here, pos + tripoint_rel_ms::north * 3 );
        CHECK_FALSE( veh_utils::attach_tool( you, *car, station, source ) );
        CHECK( source );
        CHECK( tools.empty() );
        return;
    }
    REQUIRE( veh_utils::attach_tool( you, *car, station, source ) );
    CHECK_FALSE( source );
    REQUIRE( tools.size() == 1 );
    CHECK( tools.front().realtime_item_id == 4321 );
    CHECK_FALSE( menu.live_targets_valid() );
    menu.reset();
    menu.watch_part( station );
    REQUIRE( menu.live_targets_valid() );
    const auto selected = tools.front().get_safe_reference();
    SECTION( "claiming an unowned workstation preserves the choice" ) {
        car->set_owner( faction_id::NULL_ID() );
        menu.reset();
        menu.watch_part( station );
        REQUIRE( car->handle_potential_theft( you ) );
        REQUIRE( car->is_owned_by( you ) );
        CHECK( menu.live_targets_valid() );
        car->set_owner( faction_id::NULL_ID() );
        menu.reset();
        menu.watch_part( station );
        car->set_owner( faction_id( "free_merchants" ) );
        CHECK_FALSE( menu.live_targets_valid() );
    }
    SECTION( "saving preserves the tool ID without redirecting the selection" ) {
        std::ostringstream buffer;
        JsonOut out( buffer );
        car->serialize( out );
        vehicle loaded( vproto_id( "" ) );
        loaded.deserialize( json_loader::from_string( buffer.str() ).get_object() );
        const auto &restored = loaded.get_tools( loaded.part( station ) );
        REQUIRE( restored.size() == 1 );
        CHECK( restored.front().typeId() == type );
        CHECK( restored.front().realtime_item_id == 4321 );
        CHECK_FALSE( veh_utils::detach_tool( you, loaded, station, selected ) );
        CHECK( restored.size() == 1 );
    }
    SECTION( "a duplicate tool stays with the player" ) {
        item_location duplicate = you.i_add( item( type ) );
        REQUIRE( duplicate );
        CHECK_FALSE( veh_utils::attach_tool( you, *car, station, duplicate ) );
        CHECK( duplicate );
        CHECK( tools.size() == 1 );
    }
    SECTION( "same type in the same slot cannot inherit the old selection" ) {
        tools.front() = item( type );
        CHECK_FALSE( menu.live_targets_valid() );
        CHECK_FALSE( veh_utils::detach_tool( you, *car, station, selected ) );
        CHECK( tools.size() == 1 );
    }
    SECTION( "part replacement invalidates the menu" ) {
        car->part( station ).realtime_part_id = ++car->realtime_last_part;
        CHECK_FALSE( menu.live_targets_valid() );
    }
    SECTION( "detachment cannot replay" ) {
        REQUIRE( veh_utils::detach_tool( you, *car, station, selected ) );
        CHECK( tools.empty() );
        CHECK_FALSE( menu.live_targets_valid() );
        CHECK_FALSE( veh_utils::detach_tool( you, *car, station, selected ) );
        CHECK( you.amount_of( type ) == 1 );
    }
}

TEST_CASE( "verify_copy_from_gets_damage_reduction", "[vehicle]" )
{
    // Picking halfboard_horizontal as a vpart which is likely to remain
    // defined via copy-from, and which should have non-zero damage reduction.
    CHECK( vpart_halfboard->damage_reduction.at( damage_bash ) != 0.f );
}

TEST_CASE( "vehicle_parts_seats_and_beds_have_beltable_flags", "[vehicle][vehicle_parts]" )
{
    // this checks all seats and beds either BELTABLE or NONBELTABLE but not both

    for( const vpart_info &vpi : vehicles::parts::get_all() ) {
        if( !vpi.has_flag( "BED" ) && !vpi.has_flag( "SEAT" ) ) {
            continue;
        }
        CAPTURE( vpi.id.str() );
        CHECK( ( vpi.has_flag( "BELTABLE" ) ^ vpi.has_flag( "NONBELTABLE" ) ) );
    }
}

TEST_CASE( "vehicle_parts_boardable_openable_parts_have_door_flag", "[vehicle][vehicle_parts]" )
{
    // this checks all BOARDABLE and OPENABLE parts have DOOR flag

    for( const vpart_info &vpi : vehicles::parts::get_all() ) {
        if( !vpi.has_flag( "BOARDABLE" ) || !vpi.has_flag( "OPENABLE" ) ) {
            continue;
        }
        CAPTURE( vpi.id.str() );
        CHECK( vpi.has_flag( "DOOR" ) );
    }
}

TEST_CASE( "vehicle_parts_have_at_least_one_category", "[vehicle][vehicle_parts]" )
{
    // check parts have at least one category
    const std::vector<vpart_category> categories = vpart_category::all();
    std::set<std::string> all_cat_ids;
    for( const vpart_category &cat : categories ) {
        all_cat_ids.insert( cat.get_id() );
    }

    for( const vpart_info &vpi : vehicles::parts::get_all() ) {
        CAPTURE( vpi.id.str() );

        bool part_has_category = false;
        for( const vpart_category &cat : categories ) {
            if( vpi.has_category( cat.get_id() ) ) {
                part_has_category = true;
                break;
            }
        }
        for( const std::string &cat : vpi.get_categories() ) {
            const bool no_unknown_categories = all_cat_ids.find( cat ) == all_cat_ids.cend();
            CHECK_FALSE( no_unknown_categories );
        }
        CHECK( part_has_category );
    }
}

static void test_craft_via_rig( const std::vector<item> &items, int give_battery,
                                int expect_battery, int give_water, int expect_water, const recipe &recipe, bool expect_success )
{
    map &here = get_map();
    clear_avatar();
    clear_map();
    clear_vehicles();
    set_time_to_day();

    const tripoint_bub_ms test_origin( 60, 60, 0 );
    Character &character = get_player_character();
    character.toggle_trait( trait_DEBUG_CNF );
    const item backpack( itype_backpack );
    character.wear_item( backpack );
    for( const item &i : items ) {
        character.i_add( i );
    }
    // Shift skill levels by one to ensure successful crafting
    // after the change in https://github.com/CleverRaven/Cataclysm-DDA/pull/61985
    character.set_skill_level( recipe.skill_used, recipe.difficulty + 1 );
    for( const std::pair<const skill_id, int> &req : recipe.required_skills ) {
        character.set_skill_level( req.first, req.second + 1 );
    }
    for( const recipe_proficiency &prof : recipe.proficiencies ) {
        character.add_proficiency( prof.id );
    }
    character.learn_recipe( &recipe );

    here.add_vehicle( vehicle_prototype_test_rv, test_origin, -90_degrees, 0, 0 );
    const optional_vpart_position ovp = here.veh_at( test_origin );
    REQUIRE( ovp.has_value() );
    vehicle &veh = ovp->vehicle();

    REQUIRE( veh.fuel_left( here, itype_water_clean ) == 0 );
    for( const vpart_reference &tank : veh.get_avail_parts( vpart_bitflags::VPFLAG_FLUIDTANK ) ) {
        tank.part().ammo_set( itype_water_clean, give_water );
        break;
    }
    for( const vpart_reference &p : ovp->vehicle().get_all_parts() ) {
        if( p.has_feature( "DOOR" ) ) {
            veh.open( here, p.part_index() );
        }
        // seems it's not needed but just in case
        if( p.has_feature( "SOLAR_PANEL" ) ) {
            veh.set_hp( p.part(), 0, true );
        }
    }
    here.board_vehicle( test_origin, &character );

    veh.discharge_battery( here, 500000 );
    veh.charge_battery( here, give_battery );

    character.invalidate_crafting_inventory();
    const inventory &crafting_inv = character.crafting_inventory();
    bool can_craft = recipe
                     .deduped_requirements()
                     .can_make_with_inventory( crafting_inv, recipe.get_component_filter() );

    if( expect_success ) {
        REQUIRE( can_craft );

        REQUIRE_FALSE( character.is_armed() );
        character.make_craft( recipe.ident(), 1 );
        REQUIRE( character.activity );
        REQUIRE( character.activity.id() == ACT_CRAFT );
        while( character.activity.id() == ACT_CRAFT ) {
            character.set_moves( 100 );
            character.activity.do_turn( character );
        }

        REQUIRE( character.get_wielded_item()->type->get_id() == recipe.result() );
    } else {
        REQUIRE_FALSE( can_craft );
    }

    CHECK( veh.battery_power_level( ).first == expect_battery );
    CHECK( veh.fuel_left( here, itype_water_clean ) == expect_water );

    veh.unboard_all( here );
}

TEST_CASE( "faucet_offers_cold_water", "[vehicle][vehicle_parts]" )
{
    clear_avatar();
    clear_map();
    clear_vehicles();
    set_time( midday );
    map &here = get_map();

    const tripoint_bub_ms test_origin( 60, 60, 0 );
    const int water_charges = 8;
    Character &character = get_player_character();
    const item backpack( itype_backpack );
    character.wear_item( backpack );
    here.add_vehicle( vehicle_prototype_test_rv, test_origin, -90_degrees, 0, 0 );
    const optional_vpart_position ovp = here.veh_at( test_origin );
    REQUIRE( ovp.has_value() );
    vehicle &veh = ovp->vehicle();

    REQUIRE( veh.fuel_left( here, itype_water_clean ) == 0 );
    item *tank_it = nullptr;
    for( const vpart_reference &tank : veh.get_avail_parts( vpart_bitflags::VPFLAG_FLUIDTANK ) ) {
        tank.part().ammo_set( itype_water_clean, water_charges );
        tank_it = const_cast<item *>( &tank.part().get_base() );
        tank_it->only_item().cold_up();
        break;
    }
    REQUIRE( tank_it != nullptr );
    REQUIRE( veh.fuel_left( here, itype_water_clean ) == static_cast<int64_t>( water_charges ) );

    std::optional<vpart_reference> faucet;
    for( const vpart_reference &vpr : veh.get_all_parts() ) {
        faucet = vpr.part_with_tool( here, itype_water_faucet );
        if( faucet.has_value() ) {
            break;
        }
    }
    REQUIRE( faucet.has_value() );
    here.board_vehicle( faucet->pos_bub( here ) + tripoint::east, &character );
    veh_menu menu( veh, "TEST" );
    for( int i = 0; i < water_charges; i++ ) {
        CAPTURE( i, veh.fuel_left( here, itype_water_clean ) );
        menu.reset();
        veh.build_interact_menu( menu, &here, faucet->pos_bub( here ), false );
        const std::vector<veh_menu_item> items = menu.get_items();
        const bool stomach_should_be_full = i == water_charges - 1;
        const auto drink_item_it = std::find_if( items.begin(), items.end(),
        []( const veh_menu_item & it ) {
            return it._text == "Have a drink";
        } );
        REQUIRE( veh.fuel_left( here, itype_water_clean ) == ( water_charges - i ) );
        REQUIRE( drink_item_it != items.end() );
        REQUIRE( drink_item_it->_enabled == !stomach_should_be_full ); // stomach should be full
        REQUIRE( character.get_morale_level() == ( i != 0 ? 1 : 0 ) ); // bonus morale from cold water
        if( stomach_should_be_full ) {
            clear_avatar(); // clear stomach
        }
        drink_item_it->_on_submit();
        character.clear_morale();
        process_activity( character );
        REQUIRE( character.get_morale_level() == 1 );
    }
    REQUIRE( veh.fuel_left( here, itype_water_clean ) == 0 );
    REQUIRE( tank_it->empty_container() );
    here.destroy_vehicle( &veh );
}

TEST_CASE( "craft_available_via_vehicle_rig", "[vehicle][vehicle_craft]" )
{
    SECTION( "cook oatmeal without oatmeal" ) {
        std::vector<item> items;

        test_craft_via_rig( items, 105, 105, 1, 1, recipe_oatmeal_cooked.obj(), false );
    }
    SECTION( "cook oatmeal without battery" ) {
        std::vector<item> items;
        items.emplace_back( itype_oatmeal );

        test_craft_via_rig( items, 0, 0, 1, 1, recipe_oatmeal_cooked.obj(), false );
    }
    SECTION( "cook oatmeal without water" ) {
        std::vector<item> items;
        items.emplace_back( itype_oatmeal );

        test_craft_via_rig( items, 105, 105, 0, 0, recipe_oatmeal_cooked.obj(), false );
    }
    SECTION( "cook oatmeal successfully" ) {
        std::vector<item> items;
        items.emplace_back( itype_oatmeal );

        test_craft_via_rig( items, 105, 0, 1, 0, recipe_oatmeal_cooked.obj(), true );
    }
}

static void check_part_ammo_capacity( vpart_id part_type, itype_id item_type, ammotype ammo_type,
                                      int expected_count )
{
    CAPTURE( part_type );
    CAPTURE( item_type );
    CAPTURE( ammo_type );
    vehicle_part test_part( part_type, item( item_type ) );
    CHECK( expected_count == test_part.ammo_capacity( ammo_type ) );
}

TEST_CASE( "verify_vehicle_tank_refill", "[vehicle]" )
{
    check_part_ammo_capacity( vpart_ap_fridge_test, itype_fridge_test, ammo_water, 1600 );
    check_part_ammo_capacity( vpart_ap_fridge_test, itype_fridge_test, ammo_flammable, 444444 );
    check_part_ammo_capacity( vpart_tank_test, itype_metal_tank_test, ammo_water, 240 );
    check_part_ammo_capacity( vpart_tank_test, itype_metal_tank_test, ammo_flammable, 60000 );
}

TEST_CASE( "check_capacity_fueltype_handling", "[vehicle]" )
{
    GIVEN( "tank is empty" ) {
        vehicle_part vp( vpart_tank_test, item( itype_metal_tank_test ) );
        REQUIRE( vp.ammo_remaining( ) == 0 );
        THEN( "ammo_current ammotype is always null" ) {
            CHECK( vp.ammo_current().is_null() );
            CHECK( !item::find_type( vp.ammo_current() )->ammo );
            // Segmentation fault:
            //vp.ammo_capacity( item::find_type( vp.ammo_current() )->ammo->type );
        }
        THEN( "using explicit ammotype for ammo_capacity returns expected value" ) {
            CHECK( vp.ammo_capacity( ammo_flammable ) == 60000 );
        }
    }

    GIVEN( "tank is not empty" ) {
        vehicle_part vp( vpart_tank_test, item( itype_metal_tank_test ) );
        item tank( itype_metal_tank_test );
        REQUIRE( tank.fill_with( item( itype_water_clean ), 100 ) == 100 );
        vp.set_base( std::move( tank ) );
        REQUIRE( vp.ammo_remaining( ) == 100 );

        THEN( "ammo_current is not null" ) {
            CHECK( vp.ammo_current() == itype_water_clean );
            CHECK( !!item::find_type( vp.ammo_current() )->ammo );
            CHECK( vp.ammo_capacity( item::find_type( vp.ammo_current() )->ammo->type ) == 240 );
        }
    }
}
