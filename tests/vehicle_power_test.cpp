#include <cstdlib>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "calendar.h"
#include "cata_catch.h"
#include "cata_scope_helpers.h"
#include "character.h"
#include "coordinates.h"
#include "creature_tracker.h"
#include "debug.h"
#include "flag.h"
#include "item.h"
#include "json.h"
#include "json_loader.h"
#include "map.h"
#include "map_helpers.h"
#include "messages.h"
#include "options_helpers.h"
#include "point.h"
#include "type_id.h"
#include "units.h"
#include "veh_type.h"
#include "vehicle.h"
#include "vpart_position.h"
#include "weather_type.h"

static const efftype_id effect_blind( "blind" );

static const itype_id fuel_type_battery( "battery" );
static const itype_id itype_test_power_cord_25_loss( "test_power_cord_25_loss" );

static const vpart_id vpart_frame( "frame" );
static const vpart_id vpart_small_storage_battery( "small_storage_battery" );

static const vproto_id vehicle_prototype_none( "none" );
static const vproto_id vehicle_prototype_scooter_electric_test( "scooter_electric_test" );
static const vproto_id vehicle_prototype_scooter_test( "scooter_test" );
static const vproto_id vehicle_prototype_solar_panel_test( "solar_panel_test" );

// TODO: Move this into player_helpers to avoid character include.
static void reset_player()
{
    map &here = get_map();

    Character &player_character = get_player_character();
    // Move player somewhere safe
    REQUIRE( !player_character.in_vehicle );
    player_character.setpos( here, tripoint_bub_ms::zero );
    // Blind the player to avoid needless drawing-related overhead
    player_character.add_effect( effect_blind, 1_turns, true );
}

TEST_CASE( "realtime_vehicle_accessories_use_calendar_energy", "[vehicle][power][realtime_native]" )
{
    clear_vehicles();
    reset_player();
    build_test_map( ter_id( "t_pavement" ) );
    map &here = get_map();
    vehicle *veh = here.add_vehicle( vehicle_prototype_none, tripoint_bub_ms( 12, 12, 0 ),
                                     0_degrees, 0, 0 );
    REQUIRE( veh );
    const point_rel_ms mount = point_rel_ms::zero;
    REQUIRE( veh->install_part( here, mount, vpart_frame ) >= 0 );
    const int battery = veh->install_part( here, mount, vpart_small_storage_battery );
    REQUIRE( battery >= 0 );
    const point_rel_ms rear( -1, 0 );
    REQUIRE( veh->install_part( here, rear, vpart_frame ) >= 0 );
    const int fridge = veh->install_part( here, rear, vpart_id( "minifridge" ) );
    REQUIRE( fridge >= 0 );
    veh->refresh();
    here.add_vehicle_to_cache( veh );
    veh->part( fridge ).enabled = true;
    REQUIRE( veh->part( battery ).ammo_set( fuel_type_battery, 100 ) == 100 );
    REQUIRE( veh->total_accessory_epower() == -45_W );
    SECTION( "one thousand calendar seconds cost exactly 45 kJ" ) {
        here.process_realtime_vehicles( 1000_seconds );
        CHECK( veh->part( battery ).ammo_remaining() == 55 );
        here.process_realtime_vehicles( 0_seconds );
        CHECK( veh->part( battery ).ammo_remaining() == 55 );
    }
    SECTION( "default day clock and irregular intervals bill the same 45 kJ" ) {
        // A 50 minute day advances 144 calendar seconds every five action seconds.
        for( int i = 0; i < 6; ++i ) {
            for( int j = 0; j < 4; ++j ) {
                here.process_realtime_vehicles( 29_seconds );
            }
            here.process_realtime_vehicles( 28_seconds );
        }
        here.process_realtime_vehicles( 136_seconds );
        CHECK( veh->part( battery ).ammo_remaining() == 55 );
        CHECK( veh->realtime_power_credit_mj == 0 );
    }
    SECTION( "credit survives switching off, zero time and a save in mid-charge" ) {
        auto &tracker = get_creature_tracker();
        const bool previous = tracker.continuous_projection();
        on_out_of_scope cleanup( [&] {
            tracker.set_continuous_projection( previous );
        } );
        tracker.set_continuous_projection( true );
        here.process_realtime_vehicles( 1_seconds );
        REQUIRE( veh->part( battery ).ammo_remaining() == 99 );
        REQUIRE( veh->realtime_power_credit_mj == 955000 );
        veh->part( fridge ).enabled = false;
        here.process_realtime_vehicles( 20_seconds );
        veh->part( fridge ).enabled = true;
        here.process_realtime_vehicles( 0_seconds );
        CHECK( veh->realtime_power_credit_mj == 955000 );

        const auto save = [&]() {
            std::ostringstream buffer;
            JsonOut out( buffer );
            veh->serialize( out );
            return buffer.str();
        };
        const std::string data = save();
        vehicle loaded( vproto_id( "" ) );
        loaded.deserialize( json_loader::from_string( data ).get_object() );
        REQUIRE( loaded.realtime_power_credit_mj == 955000 );
        loaded.power_parts( here, 199_seconds );
        CHECK( loaded.battery_power_level().first == 91 );
        CHECK( loaded.realtime_power_credit_mj == 0 );

        tracker.set_continuous_projection( false );
        CHECK( save().find( "realtime_power_credit_mj" ) == std::string::npos );
        loaded.deserialize( json_loader::from_string( data ).get_object() );
        CHECK( loaded.realtime_power_credit_mj == 0 );
        CHECK( loaded.part_count_real_cached() == veh->part_count_real() );
        CHECK( loaded.part_count() == veh->part_count() );
    }
    SECTION( "last charge pays for 22 seconds, then power fails without leaving credit" ) {
        REQUIRE( veh->discharge_battery( here, 99 ) == 0 );
        here.process_realtime_vehicles( 1_seconds );
        REQUIRE( veh->part( battery ).ammo_remaining() == 0 );
        here.process_realtime_vehicles( 21_seconds );
        CHECK( veh->part( fridge ).enabled );
        CHECK( veh->realtime_power_credit_mj == 10000 );
        here.process_realtime_vehicles( 1_seconds );
        CHECK_FALSE( veh->part( fridge ).enabled );
        CHECK( veh->realtime_power_credit_mj == 0 );
        veh->part( fridge ).enabled = true;
        here.process_realtime_vehicles( 1_seconds );
        CHECK_FALSE( veh->part( fridge ).enabled );
        CHECK( veh->realtime_power_credit_mj == 0 );
    }
    SECTION( "disabled loads stay off" ) {
        veh->part( fridge ).enabled = false;
        here.process_realtime_vehicles( 1000_seconds );
        CHECK( veh->part( battery ).ammo_remaining() == 100 );
    }
    SECTION( "insufficient energy disables the fridge" ) {
        here.process_realtime_vehicles( 1_hours );
        CHECK( veh->part( battery ).ammo_remaining() == 0 );
        CHECK_FALSE( veh->part( fridge ).enabled );
    }
    SECTION( "classic idle consumes at most one rounded charge" ) {
        veh->realtime_power_credit_mj = 950000;
        veh->idle( here, true );
        CHECK( veh->part( battery ).ammo_remaining() >= 99 );
        CHECK( veh->realtime_power_credit_mj == 950000 );
    }
}

TEST_CASE( "realtime_cleaner_bills_only_the_active_cycle", "[vehicle][power][realtime_native]" )
{
    clear_vehicles();
    reset_player();
    build_test_map( ter_id( "t_pavement" ) );
    map &here = get_map();
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    const time_point start = calendar::turn;
    on_out_of_scope cleanup( [&] {
        clear_vehicles();
        tracker.set_continuous_projection( previous );
        calendar::turn = start;
    } );
    tracker.set_continuous_projection( true );
    calendar::turn = calendar::turn_zero + 2_days + 14_minutes + 55_seconds;
    vehicle *veh = here.add_vehicle( vehicle_prototype_none, tripoint_bub_ms( 12, 12, 0 ),
                                     0_degrees, 0, 0 );
    REQUIRE( veh );
    REQUIRE( veh->install_part( here, point_rel_ms::zero, vpart_frame ) >= 0 );
    const int battery = veh->install_part( here, point_rel_ms::zero, vpart_small_storage_battery );
    REQUIRE( battery >= 0 );
    const point_rel_ms rear( -1, 0 );
    REQUIRE( veh->install_part( here, rear, vpart_frame ) >= 0 );
    const int washer = veh->install_part( here, rear, vpart_id( "washing_machine" ) );
    REQUIRE( washer >= 0 );
    veh->refresh();
    here.add_vehicle_to_cache( veh );
    REQUIRE( veh->part( battery ).ammo_set( fuel_type_battery, 100 ) == 100 );
    auto &machine = veh->part( washer );
    machine.enabled = false;
    item shirt( itype_id( "tshirt" ), calendar::turn );
    shirt.set_flag( flag_FILTHY );
    REQUIRE( veh->add_item( here, machine, shirt ) );
    machine.enabled = true;
    REQUIRE( veh->total_accessory_epower() == -400_W );
    auto load = veh->get_items( machine );
    SECTION( "a ten second sample straddles the start and a reminder boundary" ) {
        calendar::turn += 5_seconds;
        veh->power_parts( here, 10_seconds );
        CHECK( veh->part( battery ).ammo_remaining() == 98 );
        const size_t count = Messages::size();
        here.process_items( 10 );
        CHECK( Messages::size() == count + 1 );
        here.process_items( 0 );
        CHECK( Messages::size() == count + 1 );
        CHECK( machine.enabled );
        CHECK( load.begin()->has_flag( flag_FILTHY ) );
    }
    SECTION( "an irregular sample crosses a quarter hour without landing on it" ) {
        calendar::turn += 13_seconds;
        const size_t count = Messages::size();
        here.process_items( 13 );
        CHECK( Messages::size() == count + 1 );
        CHECK( machine.enabled );
    }
    SECTION( "only five seconds remain in a longer final sample" ) {
        load.begin()->set_age( 90_minutes - 5_seconds );
        calendar::turn += 33_seconds;
        veh->power_parts( here, 33_seconds );
        CHECK( veh->part( battery ).ammo_remaining() == 98 );
        here.process_items( 33 );
        CHECK_FALSE( machine.enabled );
        CHECK_FALSE( load.begin()->has_flag( flag_FILTHY ) );
        calendar::turn += 20_seconds;
        veh->power_parts( here, 20_seconds );
        CHECK( veh->part( battery ).ammo_remaining() == 98 );
    }
    SECTION( "empty machine stops without drawing a charge" ) {
        load.erase( load.begin() );
        veh->power_parts( here, 10_seconds );
        CHECK_FALSE( machine.enabled );
        CHECK( veh->part( battery ).ammo_remaining() == 100 );
    }
}

TEST_CASE( "realtime_vehicle_charger_tracks_elapsed_energy", "[vehicle][power][realtime_native]" )
{
    clear_vehicles();
    reset_player();
    build_test_map( ter_id( "t_pavement" ) );
    map &here = get_map();
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    const time_point start = calendar::turn;
    on_out_of_scope cleanup( [&] {
        clear_vehicles();
        tracker.set_continuous_projection( previous );
        calendar::turn = start;
    } );
    tracker.set_continuous_projection( true );
    vehicle *veh = here.add_vehicle( vehicle_prototype_none, tripoint_bub_ms( 12, 12, 0 ),
                                     0_degrees, 0, 0 );
    REQUIRE( veh );
    const point_rel_ms mount = point_rel_ms::zero;
    REQUIRE( veh->install_part( here, mount, vpart_frame ) >= 0 );
    const int battery = veh->install_part( here, mount, vpart_small_storage_battery );
    REQUIRE( battery >= 0 );
    const point_rel_ms rear( -1, 0 );
    REQUIRE( veh->install_part( here, rear, vpart_frame ) >= 0 );
    const int cargo = veh->install_part( here, rear, vpart_id( "cargo_space" ) );
    REQUIRE( cargo >= 0 );
    const int charger = veh->install_part( here, rear, vpart_id( "recharge_station" ) );
    REQUIRE( charger >= 0 );
    veh->refresh();
    here.add_vehicle_to_cache( veh );
    vehicle_part &station = veh->part( charger );
    station.enabled = true;
    station.last_charged = start;
    REQUIRE( station.info().bonus == 600 );
    REQUIRE( veh->part( battery ).ammo_set( fuel_type_battery, 100 ) == 100 );
    const auto advance = [&]( time_duration elapsed ) {
        calendar::turn += elapsed;
        here.process_items( to_turns<int>( elapsed ) );
    };
    advance( 1_seconds );
    CHECK( station.realtime_recharge_j == 0 );
    item cell( itype_id( "light_cell_rechargeable" ) );
    cell.ammo_unset();
    const auto stored = veh->add_item( here, veh->part( cargo ), cell );
    REQUIRE( stored );
    item &target = **stored;
    REQUIRE( target.ammo_remaining() == 0 );

    SECTION( "a single interval and several small steps transfer the same amount" ) {
        advance( 12_seconds );
        CHECK( target.ammo_remaining() == 6 );
        CHECK( veh->battery_power_level().first == 93 );
        CHECK( station.realtime_recharge_j == 200 );
        CHECK( station.realtime_recharge_sevenths == 0 );
    }
    SECTION( "same timestamp never repeats a draw and both fractions survive saving" ) {
        advance( 1_seconds );
        REQUIRE( station.realtime_recharge_j == 600 );
        advance( 1_seconds );
        advance( 0_seconds );
        REQUIRE( veh->battery_power_level().first == 99 );
        REQUIRE( station.realtime_recharge_j == 200 );
        REQUIRE( station.realtime_recharge_sevenths == 6 );
        std::ostringstream buffer;
        JsonOut out( buffer );
        veh->serialize( out );
        vehicle loaded( vproto_id( "" ) );
        loaded.deserialize( json_loader::from_string( buffer.str() ).get_object() );
        CHECK( loaded.part( charger ).last_charged == calendar::turn );
        CHECK( loaded.part( charger ).realtime_recharge_j == 200 );
        CHECK( loaded.part( charger ).realtime_recharge_sevenths == 6 );

        for( int i = 0; i < 10; ++i ) {
            advance( 1_seconds );
        }
        CHECK( target.ammo_remaining() == 6 );
        CHECK( veh->battery_power_level().first == 93 );
        CHECK( station.realtime_recharge_j == 200 );
        CHECK( station.realtime_recharge_sevenths == 0 );
    }
    SECTION( "one station shares a single budget between two cells" ) {
        target.ammo_set( fuel_type_battery, 9 );
        REQUIRE( target.ammo_remaining() == 9 );
        const auto second = veh->add_item( here, veh->part( cargo ), cell );
        REQUIRE( second );
        advance( 12_seconds );
        CHECK( target.ammo_remaining() == 10 );
        CHECK( ( **second ).ammo_remaining() == 5 );
        CHECK( veh->battery_power_level().first == 93 );
        CHECK( station.realtime_recharge_j == 200 );
        CHECK( station.realtime_recharge_sevenths == 0 );
    }
    SECTION( "classic charging does not consume or serialize realtime progress" ) {
        tracker.set_continuous_projection( false );
        station.realtime_recharge_j = 600;
        station.realtime_recharge_sevenths = 4;
        advance( 5_seconds );
        CHECK( veh->battery_power_level().first == 97 );
        CHECK( target.ammo_remaining() >= 2 );
        CHECK( target.ammo_remaining() <= 3 );
        CHECK( station.realtime_recharge_j == 600 );
        CHECK( station.realtime_recharge_sevenths == 4 );
        std::ostringstream buffer;
        JsonOut out( buffer );
        veh->serialize( out );
        CHECK( buffer.str().find( "realtime_recharge_" ) == std::string::npos );
    }
    SECTION( "unpowered time earns no charging progress" ) {
        REQUIRE( veh->discharge_battery( here, 100 ) == 0 );
        advance( 10_minutes );
        CHECK( target.ammo_remaining() == 0 );
        CHECK( station.realtime_recharge_j == 0 );
        REQUIRE( veh->charge_battery( here, 10 ) == 0 );
        advance( 1_seconds );
        CHECK( veh->battery_power_level().first == 10 );
        CHECK( station.realtime_recharge_j == 600 );
    }
    SECTION( "repairing a charger never bills the broken interval" ) {
        advance( 1_seconds );
        REQUIRE( station.realtime_recharge_j == 600 );
        veh->set_hp( station, 0, false );
        REQUIRE( station.is_broken() );
        advance( 1_hours );
        veh->set_hp( station, station.info().durability, false );
        REQUIRE_FALSE( station.is_broken() );
        station.enabled = true;
        advance( 1_seconds );
        CHECK( veh->battery_power_level().first == 100 );
        CHECK( target.ammo_remaining() == 0 );
        CHECK( station.realtime_recharge_j == 600 );
    }
    SECTION( "long unload stops at capacity even when elapsed watts exceed INT_MAX" ) {
        advance( 60_days );
        CHECK( target.ammo_remaining() == 10 );
        CHECK( veh->battery_power_level().first == 88 );
        CHECK( station.realtime_recharge_j == 0 );
        advance( 2_minutes );
        CHECK( veh->battery_power_level().first == 88 );
    }
}

TEST_CASE( "power_loss_to_cables", "[vehicle][power]" )
{
    clear_vehicles();
    reset_player();
    build_test_map( ter_id( "t_pavement" ) );
    map &here = get_map();

    const auto connect_debug_cord = [&here]( const tripoint_bub_ms & source,
    const tripoint_bub_ms & target ) {
        const optional_vpart_position target_vp = here.veh_at( target );
        const optional_vpart_position source_vp = here.veh_at( source );

        item cord( itype_test_power_cord_25_loss );
        cord.set_var( "source_x", source.x() );
        cord.set_var( "source_y", source.y() );
        cord.set_var( "source_z", source.z() );
        cord.set_var( "state", "pay_out_cable" );
        cord.active = true;

        if( !target_vp ) {
            debugmsg( "missing target at %s", target.to_string() );
        }
        vehicle *const target_veh = &target_vp->vehicle();
        vehicle *const source_veh = &source_vp->vehicle();
        if( source_veh == target_veh ) {
            debugmsg( "source same as target" );
        }

        tripoint_abs_ms target_global = here.get_abs( target );
        const vpart_id vpid( cord.typeId().str() );

        point_rel_ms vcoords = source_vp->mount_pos();
        vehicle_part source_part( vpid, item( cord ) );
        source_part.target.first = target_global;
        source_part.target.second = target_veh->pos_abs();
        source_veh->install_part( here, vcoords, std::move( source_part ) );

        vcoords = target_vp->mount_pos();
        vehicle_part target_part( vpid, item( cord ) );
        tripoint_bub_ms source_global( cord.get_var( "source_x", 0 ),
                                       cord.get_var( "source_y", 0 ),
                                       cord.get_var( "source_z", 0 ) );
        target_part.target.first = here.get_abs( source_global );
        target_part.target.second = source_veh->pos_abs();
        target_veh->install_part( here, vcoords, std::move( target_part ) );
    };

    const std::vector<tripoint_bub_ms> placements { { 4, 10, 0 }, { 6, 10, 0 }, { 8, 10, 0 } };
    std::vector<vpart_reference> batteries;
    for( const tripoint_bub_ms &p : placements ) {
        REQUIRE( !here.veh_at( p ).has_value() );
        vehicle *veh = here.add_vehicle( vehicle_prototype_none, p, 0_degrees, 0, 0 );
        REQUIRE( veh != nullptr );
        const int frame_part_idx = veh->install_part( here, point_rel_ms::zero, vpart_frame );
        REQUIRE( frame_part_idx != -1 );
        const int bat_part_idx = veh->install_part( here, point_rel_ms::zero, vpart_small_storage_battery );
        REQUIRE( bat_part_idx != -1 );
        veh->refresh( );
        here.add_vehicle_to_cache( veh );
        batteries.emplace_back( *veh, bat_part_idx );
    }
    // connect first to second and second to third, each cord is 25% lossy
    // third battery will on average take twice as many charges to charge as the first
    for( size_t i = 0; i < placements.size() - 1; i++ ) {
        connect_debug_cord( placements[i], placements[i + 1] );
    }
    const optional_vpart_position ovp_first = here.veh_at( placements[0] );
    REQUIRE( ovp_first.has_value() );
    vehicle &v = ovp_first->vehicle(); // charge first battery
    struct preset_t {
        const int charge;                // how much charge to expect
        const int max_charge_excess;     // minimum expect to spill out
        const int max_charge_in_battery; // max charge expected in each battery
        const int discharge;             // how much to discharge
        const int min_discharge_deficit; // minimum deficit after discharge
    };
    const std::vector<preset_t> presets {
        { 1000,    0,  250, 3000, 2000 },
        { 3000,    0,  750, 5000, 3000 },
        { 9000, 5500, 1000, 9000, 6000 },
    };
    for( const preset_t &preset : presets ) {
        REQUIRE( v.fuel_left( here, fuel_type_battery ) == 0 ); // ensure empty batteries
        const int remainder = v.charge_battery( here, preset.charge );
        CHECK( remainder <= preset.max_charge_excess );
        for( size_t i = 0; i < batteries.size(); i++ ) {
            CAPTURE( i );
            CHECK( preset.max_charge_in_battery >= batteries[i].part().ammo_remaining( ) );
        }
        const int deficit = v.discharge_battery( here, preset.discharge );
        CHECK( deficit >= preset.min_discharge_deficit );
    }
}

TEST_CASE( "Solar_power", "[vehicle][power]" )
{
    clear_vehicles();
    reset_player();
    build_test_map( ter_id( "t_pavement" ) );
    map &here = get_map();

    const tripoint_bub_ms solar_origin{ 5, 5, 0 };
    vehicle *veh_ptr = here.add_vehicle( vehicle_prototype_solar_panel_test, solar_origin, 0_degrees, 0,
                                         0 );
    REQUIRE( veh_ptr != nullptr );
    REQUIRE_FALSE( veh_ptr->solar_panels.empty() );
    scoped_weather_override clear_weather( WEATHER_CLEAR );

    SECTION( "Summer day noon" ) {
        calendar::turn = calendar::turn_zero + calendar::season_length() + 1_days + 12_hours;
        veh_ptr->update_time( here,  calendar::turn );
        veh_ptr->discharge_battery( here, 100000 );
        REQUIRE( veh_ptr->fuel_left( here, fuel_type_battery ) == 0 );
        WHEN( "30 minutes elapse" ) {
            veh_ptr->update_time( here, calendar::turn + 30_minutes );
            int power = veh_ptr->fuel_left( here, fuel_type_battery );
            CHECK( power == Approx( 425 ).margin( 1 ) );
        }
    }

    SECTION( "Summer before sunrise" ) {
        calendar::turn = calendar::turn_zero + calendar::season_length() + 1_days;
        calendar::turn = sunrise( calendar::turn ) - 1_hours;
        veh_ptr->update_time( here, calendar::turn );
        veh_ptr->discharge_battery( here, 100000 );
        REQUIRE( veh_ptr->fuel_left( here, fuel_type_battery ) == 0 );
        WHEN( "30 minutes elapse" ) {
            veh_ptr->update_time( here, calendar::turn + 30_minutes );
            int power = veh_ptr->fuel_left( here, fuel_type_battery );
            CHECK( power == 0 );
        }
    }

    SECTION( "Winter noon" ) {
        calendar::turn = calendar::turn_zero + 3 * calendar::season_length() + 1_days + 12_hours;
        veh_ptr->update_time( here, calendar::turn );
        veh_ptr->discharge_battery( here, 100000 );
        REQUIRE( veh_ptr->fuel_left( here, fuel_type_battery ) == 0 );
        WHEN( "30 minutes elapse" ) {
            veh_ptr->update_time( here, calendar::turn + 30_minutes );
            int power = veh_ptr->fuel_left( here, fuel_type_battery );
            CHECK( power == Approx( 184 ).margin( 1 ) );
        }
    }

    SECTION( "2x 30 minutes produces same power as 1x 60 minutes" ) {
        const tripoint_bub_ms solar_origin_2{ 10, 10, 0 };
        vehicle *veh_2_ptr = here.add_vehicle( vehicle_prototype_solar_panel_test, solar_origin_2,
                                               0_degrees, 0,
                                               0 );
        REQUIRE( veh_ptr != nullptr );
        REQUIRE( veh_2_ptr != nullptr );

        calendar::turn = calendar::turn_zero + 1_days;
        veh_ptr->update_time( here, calendar::turn );
        veh_2_ptr->update_time( here, calendar::turn );

        veh_ptr->discharge_battery( here, 100000 );
        veh_2_ptr->discharge_battery( here, 100000 );
        REQUIRE( veh_ptr->fuel_left( here, fuel_type_battery ) == 0 );
        REQUIRE( veh_2_ptr->fuel_left( here, fuel_type_battery ) == 0 );

        // Vehicle 1 does 2x 30 minutes while vehicle 2 does 1x 60 minutes
        veh_ptr->update_time( here, calendar::turn + 30_minutes );
        veh_ptr->update_time( here, calendar::turn + 60_minutes );
        veh_2_ptr->update_time( here, calendar::turn + 60_minutes );

        int power = veh_ptr->fuel_left( here, fuel_type_battery );
        int power_2 = veh_2_ptr->fuel_left( here, fuel_type_battery );
        CHECK( power == Approx( power_2 ).margin( 1 ) );
    }
}

TEST_CASE( "Daily_solar_power", "[vehicle][power]" )
{
    clear_vehicles();
    reset_player();
    build_test_map( ter_id( "t_pavement" ) );
    map &here = get_map();

    const tripoint_bub_ms solar_origin{ 5, 5, 0 };
    vehicle *veh_ptr = here.add_vehicle( vehicle_prototype_solar_panel_test, solar_origin, 0_degrees, 0,
                                         0 );
    REQUIRE( veh_ptr != nullptr );
    scoped_weather_override clear_weather( WEATHER_CLEAR );

    SECTION( "Spring day 2" ) {
        calendar::turn = calendar::turn_zero + 1_days;
        veh_ptr->update_time( here, calendar::turn );
        veh_ptr->discharge_battery( here, 100000 );
        REQUIRE( veh_ptr->fuel_left( here, fuel_type_battery ) == 0 );
        WHEN( "24 hours pass" ) {
            veh_ptr->update_time( here, calendar::turn + 24_hours );
            int power = veh_ptr->fuel_left( here, fuel_type_battery );
            CHECK( power == Approx( 5259 ).margin( 1 ) );
        }
    }

    SECTION( "Summer day 1" ) {
        calendar::turn = calendar::turn_zero + calendar::season_length();
        veh_ptr->update_time( here, calendar::turn );
        veh_ptr->discharge_battery( here, 100000 );
        REQUIRE( veh_ptr->fuel_left( here, fuel_type_battery ) == 0 );
        WHEN( "24 hours pass" ) {
            veh_ptr->update_time( here, calendar::turn + 24_hours );
            int power = veh_ptr->fuel_left( here, fuel_type_battery );
            CHECK( power == Approx( 7925 ).margin( 1 ) );
        }
    }

    SECTION( "Autum day 1" ) {
        calendar::turn = calendar::turn_zero + 2 * calendar::season_length();
        veh_ptr->update_time( here, calendar::turn );
        veh_ptr->discharge_battery( here, 100000 );
        REQUIRE( veh_ptr->fuel_left( here, fuel_type_battery ) == 0 );
        WHEN( "24 hours pass" ) {
            veh_ptr->update_time( here, calendar::turn + 24_hours );
            int power = veh_ptr->fuel_left( here, fuel_type_battery );
            CHECK( power == Approx( 5138 ).margin( 1 ) );
        }
    }

    SECTION( "Winter day 1" ) {
        calendar::turn = calendar::turn_zero + 3 * calendar::season_length();
        veh_ptr->update_time( here, calendar::turn );
        veh_ptr->discharge_battery( here, 100000 );
        REQUIRE( veh_ptr->fuel_left( here, fuel_type_battery ) == 0 );
        WHEN( "24 hours pass" ) {
            veh_ptr->update_time( here, calendar::turn + 24_hours );
            int power = veh_ptr->fuel_left( here, fuel_type_battery );
            CHECK( power == Approx( 2137 ).margin( 1 ) );
        }
    }
}

TEST_CASE( "maximum_reverse_velocity", "[vehicle][power][reverse]" )
{
    clear_map();
    reset_player();
    build_test_map( ter_id( "t_pavement" ) );
    clear_vehicles();
    map &here = get_map();

    GIVEN( "a scooter with combustion engine and charged battery" ) {
        const tripoint_bub_ms origin{ 10, 0, 0 };
        vehicle *veh_ptr = here.add_vehicle( vehicle_prototype_scooter_test, origin, 0_degrees, 0, 0 );
        REQUIRE( veh_ptr != nullptr );
        veh_ptr->charge_battery( here, 450 );
        REQUIRE( veh_ptr->fuel_left( here, fuel_type_battery ) == 450 );

        WHEN( "the engine is started" ) {
            veh_ptr->start_engines( here );

            THEN( "it can go in both forward and reverse" ) {
                int max_fwd = veh_ptr->max_velocity( here, false );
                int max_rev = veh_ptr->max_reverse_velocity( here, false );

                CHECK( max_rev < 0 );
                CHECK( max_fwd > 0 );

                AND_THEN( "its maximum reverse velocity is 1/4 of the maximum forward velocity" ) {
                    CHECK( std::abs( max_fwd / max_rev ) == 4 );
                }
            }

        }
    }

    GIVEN( "a scooter with an electric motor and charged battery" ) {
        const tripoint_bub_ms origin{ 15, 0, 0 };
        vehicle *veh_ptr = here.add_vehicle( vehicle_prototype_scooter_electric_test, origin,
                                             0_degrees, 0, 0 );
        REQUIRE( veh_ptr != nullptr );
        veh_ptr->charge_battery( here, 5000 );
        REQUIRE( veh_ptr->fuel_left( here, fuel_type_battery ) == 5000 );

        WHEN( "the engine is started" ) {
            veh_ptr->start_engines( here );

            THEN( "it can go in both forward and reverse" ) {
                int max_fwd = veh_ptr->max_velocity( here, false );
                int max_rev = veh_ptr->max_reverse_velocity( here, false );

                CHECK( max_rev < 0 );
                CHECK( max_fwd > 0 );

                AND_THEN( "its maximum reverse velocity is equal to maximum forward velocity" ) {
                    CHECK( std::abs( max_rev ) == std::abs( max_fwd ) );
                }
            }
        }
    }
}

