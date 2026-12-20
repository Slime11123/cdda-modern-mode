#include "fp3d_input.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include "action.h"
#include "fp3d_hud.h"
#include "fp3d_menu_demo.h"
#include "fp3d_vehicle_panel.h"
#include "creature_tracker.h"
#include "realtime_modal_input.h"
#include "realtime_session.h"
#include "realtime_vehicle.h"
#include "realtime_monster_motion.h"
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include "avatar.h"
#include "calendar.h"
#include "cata_catch.h"
#include "cata_scope_helpers.h"
#include "input.h"
#include "json.h"
#include "map.h"
#include "map_helpers.h"
#include "player_helpers.h"
#include "rng.h"
#include "vehicle.h"
#include "vpart_range.h"

TEST_CASE( "native_shove_rotates_only_an_off_center_skid", "[monster_motion][realtime_vehicle]" )
{
    using namespace std::chrono_literals;
    clear_avatar();
    clear_map();
    clear_vehicles();
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    tracker.set_continuous_projection( true );
    const on_out_of_scope reset( [&] {
        clear_vehicles();
        tracker.set_continuous_projection( previous );
    } );
    map &here = get_map();
    vehicle *car = here.add_vehicle( vproto_id( "car" ), tripoint_bub_ms( 45, 65, 0 ),
                                     0_degrees, 100, 0 );
    REQUIRE( car );
    car->skidding = true;
    car->velocity = 1200;
    car->move = car->face;
    car->realtime_pose = realtime::ground_vehicle_pose( *car );
    const double lever = GENERATE( -4.0, 0.0, 4.0 );
    realtime::set_shove_turn( *car, lever );
    for( int i = 0; i < 8; ++i ) {
        realtime::step_coasting_vehicles( here, nullptr, 50ms );
    }
    REQUIRE( car->realtime_pose );
    const double angle = car->realtime_pose->heading;
    CHECK( std::abs( angle ) <= 12.001 );
    CHECK( ( lever == 0 ? angle == 0 : angle * lever > 0 ) );
}

TEST_CASE( "only the title camera car maintains its speed without player input", "[fp3d_menu_startup][realtime_vehicle]" )
{
    using namespace std::chrono_literals;
    clear_avatar();
    clear_map();
    clear_vehicles();
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    tracker.set_continuous_projection( true );
    const on_out_of_scope reset( [&] {
        clear_vehicles();
        tracker.set_continuous_projection( previous );
    } );
    map &here = get_map();
    vehicle *car = here.add_vehicle( vproto_id( "car" ), tripoint_bub_ms( 45, 65, 0 ),
                                     0_degrees, 100, 0 );
    REQUIRE( car );
    car->engine_on = true;
    car->velocity = car->cruise_velocity = 1200;
    car->realtime_pose = realtime::ground_vehicle_pose( *car );
    const double start = car->realtime_pose->x;
    {
        const restore_on_out_of_scope<safe_reference<vehicle>> restore( fp3d_menu::cruise_vehicle );
        fp3d_menu::cruise_vehicle = car->get_safe_reference();
        for( int step = 0; step < 40; ++step ) {
            realtime::step_coasting_vehicles( here, nullptr, 50ms );
        }
        REQUIRE( car->realtime_pose );
        CHECK( car->realtime_pose->x > start + 9 );
        CHECK( car->realtime_pose->speed == 1200 );
    }
    realtime::step_coasting_vehicles( here, nullptr, 50ms );
    CHECK( car->velocity < 1200 );
}

TEST_CASE( "fp3d_driver_station_and_control_are_independent", "[fp3d][driver_hud]" )
{
    clear_avatar();
    clear_map();
    clear_vehicles();
    map &here = get_map();
    avatar &you = get_avatar();
    vehicle *car = here.add_vehicle( vproto_id( "car" ), tripoint_bub_ms( 65, 65, 0 ),
                                     0_degrees, 100, 0 );
    REQUIRE( car );
    on_out_of_scope reset( [&]() {
        if( you.in_vehicle ) { here.unboard_vehicle( you.pos_bub( here ) ); }
        you.controlling_vehicle = false;
        clear_vehicles();
    } );
    CHECK_FALSE( fp3d_hud::vehicle_status( you, here ) );
    const auto controls = car->get_avail_parts( "CONTROLS" );
    REQUIRE( controls.begin() != controls.end() );
    const auto driver = *controls.begin();
    const auto position = driver.pos_bub( here );
    here.board_vehicle( position, &you );
    REQUIRE( fp3d_hud::vehicle_status( you, here ) );
    CHECK_FALSE( fp3d_input::vehicle_controls() );
    CHECK_FALSE( fp3d_hud::vehicle_status( you, here )->controlling );
    for( const auto mode : { fp3d_input::mode::modern_2d, fp3d_input::mode::first_person_3d } ) {
        const auto key = []( char c ) { return input_event( c, input_event_t::keyboard_code ); };
        CHECK( fp3d_input::resolve( mode, key( 'e' ), 0, false ).empty() );
        CHECK( look_up_action( fp3d_input::resolve( mode, key( 'e' ), 0, true ) ) == ACTION_CONTROL_VEHICLE );
        CHECK( look_up_action( fp3d_input::resolve( mode, key( ' ' ), 0, true ) ) == ACTION_PAUSE );
        CHECK( look_up_action( fp3d_input::resolve( mode, key( 'h' ), 0, true ) ) == ACTION_SMASH );
        CHECK( fp3d_input::resolve( mode, key( 'h' ), 0, false ).empty() );
        CHECK( fp3d_input::resolve( mode, key( 'q' ), 0, true ) == "FP3D_VEHICLE_DEVICES" );
    }
    you.controlling_vehicle = true;
    CHECK( fp3d_input::vehicle_controls() );
    CHECK( fp3d_hud::vehicle_status( you, here )->controlling );
    you.controlling_vehicle = false;
    CHECK_FALSE( fp3d_input::vehicle_controls() );
    CHECK( fp3d_hud::vehicle_status( you, here ) );
    car->set_hp( car->part( driver.part_index() ), 0, true );
    CHECK_FALSE( fp3d_hud::vehicle_status( you, here ) );
}

TEST_CASE( "realtime_vehicle_panel_keeps_the_selected_driver_station",
           "[realtime_vehicle][fp3d][driver_hud]" )
{
    clear_avatar();
    clear_map();
    clear_vehicles();
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    tracker.set_continuous_projection( true );
    map &here = get_map();
    avatar &you = get_avatar();
    on_out_of_scope reset( [&] {
        if( you.in_vehicle ) {
            here.unboard_passenger( you, you.pos_bub( here ) );
        }
        you.controlling_vehicle = false;
        clear_vehicles();
        tracker.set_continuous_projection( previous );
    } );
    vehicle *car = here.add_vehicle( vproto_id( "car" ), tripoint_bub_ms( 65, 65, 0 ),
                                     0_degrees, 100, 0 );
    REQUIRE( car );
    const auto controls = car->get_avail_parts( "CONTROLS" );
    REQUIRE( controls.begin() != controls.end() );
    const auto driver = *controls.begin();
    const auto position = driver.pos_bub( here );
    here.board_vehicle( position, &you );
    REQUIRE( you.in_vehicle );
    const int seat = realtime::passenger_seat( *car, you );
    REQUIRE( seat >= 0 );
    const fp3d_interaction::vehicle_panel_target panel( you, here, position, true );
    REQUIRE( panel.resolve( you, here ) == car );
    CHECK_FALSE( panel.stop_driving( you, here ) );
    you.controlling_vehicle = true;
    car->is_locked = false;
    car->engine_on = true;
    REQUIRE( car->player_in_control( here, you ) );

    SECTION( "the vehicle panel distinguishes waiting, following and patrolling" ) {
        you.controlling_vehicle = false;
        const auto status = [&] { return fp3d_hud::vehicle_status( you, here, *car ).status; };
        const auto off = status();
        car->autopilot_on = true;
        car->is_following = true;
        const auto waiting = status();
        REQUIRE( waiting.size() == off.size() + 2 );
        car->velocity = 100;
        const auto following = status();
        CHECK( following.front() != waiting.front() );
        car->is_following = false;
        car->is_patrolling = true;
        const auto patrolling = status();
        CHECK( patrolling.front() != following.front() );
        car->precollision_on = !car->precollision_on;
        CHECK( status()[1] != patrolling[1] );
        car->stop_autodriving();
        CHECK( status() == off );
    }

    SECTION( "a driver uses the wheel to cruise on the continuous clock" ) {
        using fp3d_interaction::driving_action;
        using namespace std::chrono_literals;
        REQUIRE( car->valid_wheel_config( here ) );
        REQUIRE( car->max_ground_velocity( here ) > 800 );
        REQUIRE( panel.apply_driving_action( you, here, driving_action::cruise_up ) );
        REQUIRE( car->cruise_velocity == 400 );
        REQUIRE( car->realtime_cruise_controls == car->part( driver.part_index() ).realtime_part_id );
        REQUIRE( car->realtime_cruise_driver == you.getID() );
        const auto before = realtime::ground_vehicle_pose( *car );
        REQUIRE( realtime::step_vehicle( you, here, *car, {}, 50ms ) );
        REQUIRE( car->realtime_pose );
        CHECK( car->realtime_pose->x > before.x );
        CHECK( car->realtime_pose->x < before.x + 1.0 );
        CHECK( car->realtime_pose->speed > 0 );
        CHECK( car->realtime_pose->speed <= 400 );
        CHECK( car->realtime_drive_ms > 0 );
        CHECK( car->realtime_drive_ms <= 50 );
        SECTION( "steering keeps the target and holding speed costs power" ) {
            car->velocity = 400;
            car->realtime_pose->speed = 400;
            const int used = car->realtime_drive_ms;
            realtime::movement_intent turn;
            turn.x = 1;
            REQUIRE( realtime::step_vehicle( you, here, *car, turn, 50ms ) );
            REQUIRE( car->realtime_pose );
            CHECK( car->realtime_pose->heading != before.heading );
            CHECK( car->realtime_pose->speed == 400 );
            CHECK( car->cruise_velocity == 400 );
            CHECK( car->realtime_drive_ms > used );
            CHECK( car->realtime_drive_ms < used + 50 );
            REQUIRE( panel.apply_driving_action( you, here, driving_action::cruise_up ) );
            CHECK( car->cruise_velocity == 800 );
            REQUIRE( panel.apply_driving_action( you, here, driving_action::cruise_down ) );
            CHECK( car->cruise_velocity == 400 );
            REQUIRE( panel.apply_driving_action( you, here, driving_action::cancel_cruise ) );
            CHECK( car->cruise_velocity == 0 );
            CHECK( car->realtime_cruise_controls == 0 );
            CHECK( you.controlling_vehicle );
            CHECK( car->velocity == 400 );
        }
        SECTION( "a manual throttle or brake overrides the target immediately" ) {
            realtime::movement_intent manual;
            manual.y = GENERATE( -1, 0, 1 );
            manual.brake = manual.y == 0;
            REQUIRE( realtime::step_vehicle( you, here, *car, manual, 50ms ) );
        }
        SECTION( "replacing controls invalidates active cruise and queued input" ) {
            car->part( driver.part_index() ).realtime_part_id = ++car->realtime_last_part;
            CHECK_FALSE( panel.apply_driving_action( you, here, driving_action::cruise_up ) );
            REQUIRE( realtime::step_vehicle( you, here, *car, {}, 50ms ) );
        }
        SECTION( "a new driver cannot inherit cruise" ) {
            car->realtime_cruise_driver = character_id( you.getID().get_value() + 1 );
            REQUIRE( realtime::step_vehicle( you, here, *car, {}, 50ms ) );
        }
        SECTION( "letting go of the controls clears cruise" ) {
            REQUIRE( realtime::interact_with_vehicle_controls( you, here, you.pos_abs() ) );
            CHECK_FALSE( you.controlling_vehicle );
        }
        SECTION( "a projected rider brakes the actual chassis and its saved speed" ) {
            car->velocity = 3000;
            car->realtime_pose->speed = 3000;
            car->last_turn = 0_degrees;
            you.setpos( here, position + tripoint_rel_ms( 6, 0, 0 ), false );
            REQUIRE_FALSE( here.veh_at( you.pos_bub( here ) ) );
            handbrake( here );
            CHECK( car->velocity == 500 );
            CHECK( car->realtime_pose->speed == 500 );
            you.setpos( here, position, false );
        }
        CHECK( car->cruise_velocity == 0 );
        CHECK_FALSE( car->realtime_cruise_driver.is_valid() );
        CHECK( car->realtime_cruise_controls == 0 );
    }
    SECTION( "cruise can reverse from rest and does not overshoot in reverse" ) {
        REQUIRE( panel.apply_driving_action( you, here, fp3d_interaction::driving_action::cruise_down ) );
        REQUIRE( car->cruise_velocity == -400 );
        const auto before = realtime::ground_vehicle_pose( *car );
        REQUIRE( realtime::step_vehicle( you, here, *car, {}, std::chrono::milliseconds( 50 ) ) );
        REQUIRE( car->realtime_pose );
        CHECK( car->realtime_pose->x < before.x );
        CHECK( car->realtime_pose->speed < 0 );
        CHECK( car->realtime_pose->speed >= -400 );
    }
    SECTION( "the survival menu selects the occupied station and rechecks the lock" ) {
        REQUIRE( realtime::native_menu_action( ACTION_CONTROL_VEHICLE ) );
        CHECK_FALSE( realtime::native_menu_action( ACTION_SAFEMODE ) );
        CHECK_FALSE( panel.can_start_driving( you, here ) );
        you.controlling_vehicle = false;
        const auto stations = fp3d_interaction::vehicle_panels( you, here );
        REQUIRE( stations.size() == 1 );
        const auto choice = fp3d_interaction::choose_vehicle_panel( you, here, stations );
        REQUIRE( choice );
        REQUIRE( choice->can_start_driving( you, here ) );
        car->is_locked = true;
        CHECK_FALSE( choice->can_start_driving( you, here ) );
        car->is_locked = false;
        REQUIRE( realtime::interact_with_vehicle_controls( you, here, you.pos_abs() ) );
        CHECK( you.controlling_vehicle );
        CHECK( realtime::passenger_seat( *car, you ) == seat );
    }
    SECTION( "stop from status leaves the driver aboard" ) {
        REQUIRE( panel.stop_driving( you, here ) );
        CHECK_FALSE( you.controlling_vehicle );
        CHECK_FALSE( car->engine_on );
        CHECK( you.in_vehicle );
        CHECK( realtime::passenger_seat( *car, you ) == seat );
        CHECK( panel.resolve( you, here ) == car );
        CHECK_FALSE( panel.stop_driving( you, here ) );
    }
    SECTION( "locked controls still allow the driver to release the wheel" ) {
        car->is_locked = true;
        REQUIRE( panel.stop_driving( you, here ) );
        CHECK_FALSE( you.controlling_vehicle );
        CHECK( car->engine_on );
        CHECK( car->is_locked );
        CHECK( you.in_vehicle );
    }
    SECTION( "a world-position panel is read only for driving" ) {
        const fp3d_interaction::vehicle_panel_target outside( you, here, position, false );
        REQUIRE( outside.resolve( you, here ) == car );
        CHECK_FALSE( outside.stop_driving( you, here ) );
        CHECK_FALSE( outside.apply_driving_action( you, here, fp3d_interaction::driving_action::cruise_up ) );
        CHECK( car->cruise_velocity == 0 );
        CHECK( you.controlling_vehicle );
    }
    SECTION( "same mount and part count cannot mask a changed target" ) {
        const int replaced = GENERATE( 0, 1 ) == 0 ? seat : static_cast<int>( driver.part_index() );
        car->part( replaced ).realtime_part_id = ++car->realtime_last_part;
        CHECK_FALSE( panel.resolve( you, here ) );
        CHECK_FALSE( panel.stop_driving( you, here ) );
        CHECK( you.controlling_vehicle );
        CHECK( car->engine_on );
    }
    SECTION( "a projected rider still operates the original station" ) {
        const auto next = position + tripoint_rel_ms::east;
        you.setpos( here, next, false );
        REQUIRE( you.pos_bub( here ) == next );
        REQUIRE( panel.resolve( you, here ) == car );
        CHECK( panel.position( you, here ) == position );
        const fp3d_interaction::vehicle_panel_target reopened( you, here, next, true );
        REQUIRE( reopened.resolve( you, here ) == car );
        CHECK( reopened.position( you, here ) == position );
        CHECK( reopened.stop_driving( you, here ) );
        CHECK_FALSE( car->engine_on );
        CHECK( you.in_vehicle );
    }
    SECTION( "broken controls close the panel" ) {
        car->set_hp( car->part( driver.part_index() ), 0, true );
        CHECK_FALSE( panel.resolve( you, here ) );
        CHECK_FALSE( panel.stop_driving( you, here ) );
    }
    SECTION( "leaving the driver seat invalidates the old menu" ) {
        here.unboard_passenger( you, position );
        REQUIRE_FALSE( you.in_vehicle );
        CHECK_FALSE( panel.resolve( you, here ) );
        CHECK_FALSE( panel.stop_driving( you, here ) );
    }
    SECTION( "an interrupted dialog cannot stop the engine" ) {
        auto before = realtime::exchange_modal_input( { {}, {}, true } );
        on_out_of_scope restore( [&] { realtime::exchange_modal_input( std::move( before ) ); } );
        CHECK_FALSE( panel.resolve( you, here ) );
        CHECK_FALSE( panel.stop_driving( you, here ) );
        CHECK( car->engine_on );
    }
}

TEST_CASE( "realtime_external_control_panels_require_a_stationary_target",
           "[realtime_vehicle][fp3d][driver_hud]" )
{
    restore_on_out_of_scope restore_time( calendar::turn );
    clear_avatar();
    clear_map();
    clear_vehicles();
    set_time_to_day();
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    tracker.set_continuous_projection( true );
    on_out_of_scope reset( [&] {
        clear_vehicles();
        tracker.set_continuous_projection( previous );
    } );
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    you.setpos( here, origin );
    for( const auto &offset : { tripoint_rel_ms::east, tripoint_rel_ms::west } ) {
        const auto tile = origin + offset;
        here.ter_set( tile, ter_id( "t_pavement" ) );
        auto *car = here.add_vehicle( vproto_id( "none" ), tile, 0_degrees, 0, 0, false );
        REQUIRE( car );
        REQUIRE( car->install_part( here, point_rel_ms::zero, vpart_id( "frame" ) ) >= 0 );
        REQUIRE( car->install_part( here, point_rel_ms::zero, vpart_id( "seat" ) ) >= 0 );
        REQUIRE( car->install_part( here, point_rel_ms::zero, vpart_id( "controls" ) ) >= 0 );
    }
    here.rebuild_vehicle_level_caches();
    here.build_map_cache( 0, true );
    const auto stations = fp3d_interaction::vehicle_panels( you, here );
    REQUIRE( stations.size() == 2 );
    auto *first = stations.front().resolve( you, here );
    REQUIRE( first );
    CHECK_FALSE( stations.front().can_start_driving( you, here ) );
    SECTION( "fractional motion" ) {
        first->realtime_pose = realtime::ground_vehicle_pose( *first );
        first->realtime_pose->speed = 0.25;
    }
    SECTION( "vertical motion" ) {
        first->vertical_velocity = -1;
    }
    CHECK_FALSE( stations.front().resolve( you, here ) );
    const auto remaining = fp3d_interaction::vehicle_panels( you, here );
    REQUIRE( remaining.size() == 1 );
    CHECK( remaining.front().resolve( you, here ) == stations.back().resolve( you, here ) );
}

// Same native physics in both modes; only the driver's command translation differs.
// This deliberately runs vehmove/idle, not a synthetic velocity calculation.
TEST_CASE( "fp3d_driving_physics_comparison_export", "[.fp3d_driving_compare]" )
{
    const char *mode = std::getenv( "CDDA_FP3D_COMBAT_MODE" );
    const char *report = std::getenv( "CDDA_FP3D_COMBAT_REPORT" );
    REQUIRE( mode );
    REQUIRE( report );
    const bool modern = std::string( mode ) == "modern";
    REQUIRE( ( modern || std::string( mode ) == "native" ) );
    std::ofstream output( report );
    REQUIRE( output.good() );
    JsonOut json( output );
    json.start_array();
    for( const std::string scenario : {
             "car-road", "car-wall", "bicycle-road"
         } ) {
        CAPTURE( scenario, mode );
        clear_avatar();
        clear_map();
        clear_vehicles();
        set_time_to_day();
        avatar &you = get_avatar();
        map &here = get_map();
        for( int y = 35; y <= 95; ++y ) {
            for( int x = 35; x <= 110; ++x ) {
                here.ter_set( tripoint_bub_ms( x, y, 0 ), ter_str_id( "t_pavement" ) );
            }
        }
        const bool wall = scenario == "car-wall";
        if( wall ) {
            for( int y = 50; y <= 80; ++y ) {
                here.ter_set( tripoint_bub_ms( 75, y, 0 ), ter_str_id( "t_concrete_wall" ) );
            }
        }
        vehicle *veh = here.add_vehicle( vproto_id( scenario == "bicycle-road" ? "bicycle" : "car" ),
                                         tripoint_bub_ms( 65, 65, 0 ), 0_degrees, 100, 0 );
        REQUIRE( veh );
        bool boarded = false;
        for( const vpart_reference &part : veh->get_avail_parts( "CONTROLS" ) ) {
            here.board_vehicle( part.pos_bub( here ), &you );
            boarded = true;
            break;
        }
        REQUIRE( boarded );
        you.controlling_vehicle = true;
        REQUIRE( fp3d_input::vehicle_controls() );
        veh->engine_on = true;
        const auto start = veh->pos_abs();
        const auto clock = calendar::turn;
        const int initial_fuel = veh->fuel_left( here, itype_id( "gasoline" ) );
        const auto total_hp = [&]() {
            int result = 0;
            for( const vpart_reference &part : veh->get_all_parts() ) {
                result += part.part().hp();
            }
            return result;
        };
        const int initial_hp = total_hp();
        int distance = 0;
        int peak_velocity = 0;
        rng_set_engine_seed( 424242 );
        json.start_object();
        json.member( "scenario", scenario );
        json.member( "trace" );
        json.start_array();
        for( int turn = 0; turn < 12; ++turn ) {
            CAPTURE( turn );
            const char key = turn < 2 ? 'w' : turn == 4 && !wall ? 'd' : turn == 5 && !wall ? 'a' :
                             turn >= 8 && turn <= 9 && !wall ? 's' : '.';
            you.set_moves( 100 );
            const auto before_rng = rng_get_engine();
            if( key != '.' && you.controlling_vehicle && you.in_vehicle ) {
                point_rel_ms delta( key == 'a' ? -1 : key == 'd' ? 1 : 0,
                                    key == 'w' ? -1 : key == 's' ? 1 : 0 );
                if( modern ) {
                    const auto command = look_up_action( fp3d_input::resolve(
                            fp3d_input::mode::first_person_3d,
                            input_event( key, input_event_t::keyboard_code ), 135,
                            fp3d_input::vehicle_controls() ) );
                    delta = get_delta_from_movement_action( command, iso_rotate::no );
                }
                CHECK( rng_get_engine() == before_rng );
                CHECK( you.get_moves() == 100 );
                veh->pldrive( here, you, delta.x(), delta.y() );
            }
            const int command_moves = 100 - you.get_moves();
            // Explicit fixture clock: this is a physics integration check, not do_turn/UI acceptance.
            calendar::turn += 1_seconds;
            const auto before = veh->pos_abs();
            here.vehmove();
            veh->idle( here, true );
            distance += square_dist( before, veh->pos_abs() );
            peak_velocity = std::max( peak_velocity, std::abs( veh->velocity ) );
            json.start_object();
            json.member( "turn", turn );
            json.member( "key", std::string( 1, key ) );
            json.member( "command_moves", command_moves );
            json.member( "x", veh->pos_abs().x() );
            json.member( "y", veh->pos_abs().y() );
            json.member( "velocity", veh->velocity );
            json.member( "cruise_velocity", veh->cruise_velocity );
            json.member( "gasoline", veh->fuel_left( here, itype_id( "gasoline" ) ) );
            json.member( "battery", veh->fuel_left( here, itype_id( "battery" ) ) );
            json.member( "vehicle_hp", total_hp() );
            json.member( "player_hp", you.get_hp() );
            json.member( "stamina", you.get_stamina() );
            json.member( "in_vehicle", you.in_vehicle );
            json.end_object();
            REQUIRE( here.inbounds( veh->pos_bub( here ) ) );
        }
        json.end_array();
        CHECK( distance > 0 );
        CHECK( peak_velocity > 0 );
        if( scenario != "bicycle-road" ) {
            CHECK( veh->fuel_left( here, itype_id( "gasoline" ) ) < initial_fuel );
        }
        if( wall ) {
            CHECK( total_hp() < initial_hp );
        }
        std::ostringstream engine;
        engine << rng_get_engine();
        json.member( "distance", distance );
        json.member( "displacement", square_dist( start, veh->pos_abs() ) );
        json.member( "peak_velocity", peak_velocity );
        json.member( "fuel_used", initial_fuel - veh->fuel_left( here, itype_id( "gasoline" ) ) );
        json.member( "damage", initial_hp - total_hp() );
        json.member( "elapsed_seconds", to_seconds<int>( calendar::turn - clock ) );
        json.member( "rng", engine.str() );
        json.end_object();
        if( you.in_vehicle ) {
            here.unboard_vehicle( you.pos_bub( here ) );
        }
        you.controlling_vehicle = false;
    }
    json.end_array();
    output.flush();
    REQUIRE( output.good() );
}
#endif
