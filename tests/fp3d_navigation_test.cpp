#include "fp3d_hud.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include <chrono>
#include <sstream>
#include "json.h"
#include "json_loader.h"
#include "realtime_vehicle.h"
#include "vehicle.h"
#include "vpart_range.h"
#include <string>
#include <vector>
#include "action.h"
#include "avatar.h"
#include "avatar_action.h"
#include "calendar.h"
#include "cata_catch.h"
#include "cata_scope_helpers.h"
#include "fp3d_input.h"
#include "game.h"
#include "input.h"
#include "map.h"
#include "map_helpers.h"
#include "overmap.h"
#include "overmapbuffer.h"
#include "overmap_ui.h"
#include "monster.h"
#include "player_activity.h"
#include "player_helpers.h"
#include "rng.h"
#include "creature_tracker.h"
#include "realtime_modal_input.h"
#include "realtime_player_simulation.h"
#include "scent_map.h"
#include "timed_event.h"
#include "weather.h"

TEST_CASE( "fp3d_navigation_display_preserves_native_route_and_move_costs", "[fp3d][navigation]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    g->set_safe_mode( SAFE_MODE_OFF );
    on_out_of_scope restore_mode( []() {
        g->set_safe_mode( SAFE_MODE_ON );
    } );
    const auto start = you.pos_bub( here );
    const std::vector<tripoint_bub_ms> route = {
        start + tripoint_rel_ms::north,
        start + tripoint_rel_ms( 0, -2, 0 ),
        start + tripoint_rel_ms( 0, -3, 0 )
    };
    for( const auto &p : route ) {
        here.ter_set( p, ter_str_id( "t_pavement" ) );
    }
    you.set_destination( route );
    you.omt_path = { you.pos_abs_omt() + tripoint_rel_omt( 3, 0, 0 ) };
    const auto old_omt_path = you.omt_path;
    you.set_moves( 1000 );
    const auto clock = calendar::turn;
    const auto engine = rng_get_engine();
    const auto hunger = you.get_hunger();
    const auto thirst = you.get_thirst();
    fp3d_hud::data hud;
    for( int frame = 0; frame < 1000; ++frame ) {
        hud = fp3d_hud::capture( you );
    }
    REQUIRE( hud.navigation_heading );
    CHECK( *hud.navigation_heading == Approx( 90.0f ) );
    CHECK( hud.navigation_distance == 3 );
    CHECK( you.get_auto_move_route() == route );
    CHECK( you.omt_path == old_omt_path );
    CHECK( you.pos_bub( here ) == start );
    CHECK( you.get_moves() == 1000 );
    CHECK( rng_get_engine() == engine );
    CHECK( calendar::turn == clock );
    CHECK( you.get_hunger() == hunger );
    CHECK( you.get_thirst() == thirst );
    for( const auto &position : route ) {
        REQUIRE( you.has_destination() );
        const auto action = you.get_next_auto_move_direction();
        REQUIRE( action != ACTION_NULL );
        const int before_moves = you.get_moves();
        const auto delta = get_delta_from_movement_action( action, iso_rotate::yes );
        REQUIRE( avatar_action::move( you, here, tripoint_rel_ms( delta, 0 ) ) );
        CHECK( you.pos_bub( here ) == position );
        CHECK( you.get_moves() < before_moves );
    }
    CHECK_FALSE( you.has_destination() );
    you.clear_destination();
}

TEST_CASE( "fp3d_native_auto_route_stops_at_enemy_without_attacking", "[fp3d][navigation]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    g->set_safe_mode( SAFE_MODE_OFF );
    on_out_of_scope restore_mode( []() {
        g->set_safe_mode( SAFE_MODE_ON );
    } );
    const auto start = you.pos_bub( here );
    monster &enemy = spawn_test_monster( "mon_zombie", start + tripoint_rel_ms::north );
    const int hp = enemy.get_hp();
    you.set_destination( { start + tripoint_rel_ms::north, start + tripoint_rel_ms( 0, -2, 0 ) } );
    you.set_moves( 1000 );
    const auto clock = calendar::turn;
    const auto engine = rng_get_engine();
    const auto action = you.get_next_auto_move_direction();
    const auto delta = get_delta_from_movement_action( action, iso_rotate::yes );
    CHECK_FALSE( avatar_action::move( you, here, tripoint_rel_ms( delta, 0 ) ) );
    CHECK_FALSE( you.has_destination() );
    CHECK_FALSE( you.is_auto_moving() );
    CHECK( you.pos_bub( here ) == start );
    CHECK( enemy.get_hp() == hp );
    CHECK( you.get_moves() == 1000 );
    CHECK( rng_get_engine() == engine );
    CHECK( calendar::turn == clock );
}

TEST_CASE( "fp3d_walk_commands_obey_native_safemode_and_laser_lock", "[fp3d][navigation]" )
{
    clear_avatar();
    clear_map();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    on_out_of_scope restore_mode( []() {
        g->set_safe_mode( SAFE_MODE_ON );
    } );
    SECTION( "native safe mode stops movement" ) {
        g->set_safe_mode( SAFE_MODE_STOP );
    }
    SECTION( "laser lock blocks even with normal safe mode off" ) {
        g->set_safe_mode( SAFE_MODE_OFF );
        you.add_effect( efftype_id( "laserlocked" ), 1_minutes );
    }
    you.set_moves( 1000 );
    const auto start = you.pos_abs();
    const auto clock = calendar::turn;
    const auto engine = rng_get_engine();
    const auto action = look_up_action( fp3d_input::resolve( fp3d_input::mode::first_person_3d,
                                        input_event( 'w', input_event_t::keyboard_code ), 0 ) );
    const auto delta = get_delta_from_movement_action( action, iso_rotate::yes );
    REQUIRE( delta != point_rel_ms::zero );
    CHECK_FALSE( avatar_action::move( you, here, tripoint_rel_ms( delta, 0 ) ) );
    CHECK( you.pos_abs() == start );
    CHECK( you.get_moves() == 1000 );
    CHECK( rng_get_engine() == engine );
    CHECK( calendar::turn == clock );
}

TEST_CASE( "fp3d_map_uses_native_travel_confirmation_and_activity_routes", "[fp3d][navigation]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    // clear_avatar preserves travel metadata; this fixture starts without an older route.
    you.abort_automove();
    you.cancel_activity();
    you.omt_path.clear();
    const auto source = you.pos_abs_omt();
    const auto destination = source + tripoint_rel_omt( 1, 0, 0 );
    struct saved_cell {
        tripoint_abs_omt position;
        oter_id terrain;
        om_vision_level vision;
    };
    std::vector<saved_cell> saved;
    for( const auto &position : {
             source, destination
         } ) {
        saved.push_back( { position, overmap_buffer.ter( position ), overmap_buffer.seen( position ) } );
        overmap_buffer.ter_set( position, oter_str_id( "road_nesw" ).id() );
        const auto existing = overmap_buffer.get_existing_om_global( position );
        REQUIRE( existing );
        existing.om->set_seen( existing.local, om_vision_level::full, true );
    }
    on_out_of_scope restore( [&]() {
        you.abort_automove();
        you.cancel_activity();
        you.omt_path.clear();
        g->set_safe_mode( SAFE_MODE_ON );
        for( const auto &row : saved ) {
            overmap_buffer.ter_set( row.position, row.terrain );
            const auto existing = overmap_buffer.get_existing_om_global( row.position );
            existing.om->set_seen( existing.local, row.vision, true );
        }
    } );
    const auto path = overmap_buffer.get_travel_path( source, destination,
                      overmap_path_params::for_player() ).points;
    REQUIRE_FALSE( path.empty() );
    REQUIRE( path.front() == destination );
    REQUIRE( path.back() == source );
    you.set_moves( 20000 );
    const auto clock = calendar::turn;
    SECTION( "cancel native confirmation with no previous route" ) {
        // Native query_popup returns ERROR in test mode: no fake keyboard or accepted prompt.
        const auto engine = rng_get_engine();
        REQUIRE( you.omt_path.empty() );
        CHECK_FALSE( overmap_ui::try_travel_to_destination( you, destination, destination, false ) );
        CHECK( you.omt_path.empty() );
        CHECK_FALSE( you.activity );
        CHECK( you.get_moves() == 20000 );
        CHECK( calendar::turn == clock );
        CHECK( rng_get_engine() == engine );
    }
    SECTION( "cancel native confirmation preserves existing destination" ) {
        you.omt_path = { destination, source + tripoint_rel_omt( 0, 1, 0 ), source };
        const auto previous = you.omt_path;
        CHECK_FALSE( overmap_ui::try_travel_to_destination( you, destination, destination, false ) );
        CHECK( you.omt_path == previous );
        CHECK_FALSE( you.activity );
        CHECK( you.get_moves() == 20000 );
    }
    SECTION( "confirmed ground navigation uses one continuous chassis step" ) {
        using namespace realtime;
        using namespace std::chrono_literals;
        restore_on_out_of_scope restore_calendar( calendar::turn );
        const std::string outcome = GENERATE( "arrive", "brake", "steer", "cancel", "control",
                                             "wall", "view", "turn", "blind", "slow", "fast_turn", "fast_wall", "lower" );
        CAPTURE( outcome );
        const bool fast = outcome == "fast_turn" || outcome == "fast_wall" || outcome == "lower";
        const bool turn = outcome == "turn" || outcome == "fast_turn";
        const bool wall = outcome == "wall" || outcome == "fast_wall";
        const int wall_x = fast ? 27 : 10;
        const auto origin = here.get_bub( midpoint( project_bounds<coords::ms>( source ) ) );
        for( int x = -6; x <= ( fast ? 54 : 32 ); ++x ) {
            for( int y = -6; y <= ( turn ? 32 : 6 ); ++y ) {
                here.ter_set( origin + tripoint_rel_ms( x, y, 0 ), ter_id( "t_pavement" ) );
            }
        }
        you.setpos( here, origin + tripoint_rel_ms::north * 5 );
        auto *car = here.add_vehicle( vproto_id( "car" ), origin, 0_degrees, 100, 0, false );
        REQUIRE( car );
        on_out_of_scope cleanup( [&] {
            you.remove_value( "fp3d_autodrive_kmh" );
            you.remove_effect( efftype_id( "blind" ) );
            if( you.in_vehicle ) {
                here.unboard_vehicle( you.pos_bub( here ) );
            }
            you.controlling_vehicle = false;
            clear_vehicles();
        } );
        const auto controls = car->get_avail_parts( "CONTROLS" );
        REQUIRE( controls.begin() != controls.end() );
        const auto driver = *controls.begin();
        here.board_vehicle( driver.pos_bub( here ), &you );
        you.controlling_vehicle = true;
        car->engine_on = true;
        car->is_locked = false;
        here.build_map_cache( 0, true );
        here.update_visibility_cache( 0 );
        REQUIRE( driven_vehicle( here, you ) == car );
        REQUIRE( driving_path( here, you, destination ).empty() );
        constexpr player_id player{ 1 };
        native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                            get_timed_events(), get_scent(), player, 50 );
        authority.set_2d_vehicle_controls( true );
        car->engine_on = false;
        REQUIRE( driving_path( here, you, destination ).empty() );
        car->engine_on = true;
        auto route = driving_path( here, you, destination );
        REQUIRE( route.size() == 2 );
        REQUIRE( route.back() == source );
        if( fast ) {
            route.insert( route.begin(), destination + tripoint_rel_omt::east );
        }
        if( turn ) {
            const auto bend = route.front();
            route.insert( route.begin(), bend + tripoint_rel_omt::south );
        }
        const auto finish = route.front();
        const auto id = car->realtime_entity_id;
        REQUIRE( autodrive_kmh( you ) == 40 );
        CHECK_FALSE( set_autodrive_kmh( here, you, id + 1, 80 ) );
        CHECK_FALSE( set_autodrive_kmh( here, you, id, 101 ) );
        if( fast || outcome == "slow" ) {
            REQUIRE( set_autodrive_kmh( here, you, id, fast ? 100 : 10 ) );
        }
        const auto start = ground_vehicle_pose( *car );
        // The driver's active map can shift both before departure and while braking.
        const auto barrier = car->pos_abs() + tripoint_rel_ms( wall_x, 0, 0 );
        you.omt_path = route;
        authority.step( 50ms, {} );
        CHECK( ground_vehicle_pose( *car ).x == start.x );
        CHECK_FALSE( you.activity );
        REQUIRE( begin_autodrive( here, you, route ) );
        REQUIRE( you.activity.id() == activity_id( "ACT_AUTODRIVE" ) );
        REQUIRE_FALSE( car->is_autodriving );
        const auto dashboard = fp3d_hud::vehicle_status( you, here, *car );
        REQUIRE_FALSE( dashboard.status.empty() );
        CHECK( dashboard.status.front().find( std::to_string( autodrive_kmh( you ) ) ) != std::string::npos );
        if( fast ) {
            // Start at 98 km/h, well beyond the old six-tile stopping preview.
            car->realtime_pose = start;
            car->realtime_pose->speed = car->velocity = 6100;
        }
        if( wall ) {
            for( int y = -6; y <= 6; ++y ) {
                here.ter_set( here.get_bub( barrier ) + tripoint_rel_ms( 0, y, 0 ), ter_id( "t_wall" ) );
            }
            REQUIRE( here.ter( here.get_bub( barrier ) ) == ter_id( "t_wall" ) );
        }
        authority.step( 50ms, {} );
        const auto moved = ground_vehicle_pose( *car );
        REQUIRE( moved.x > start.x );
        if( fast ) {
            CHECK( moved.speed >= 6100 );
        }
        if( outcome == "lower" ) {
            REQUIRE( set_autodrive_kmh( here, you, id, 10 ) );
            REQUIRE( you.activity );
        }
        CHECK( moved.x - start.x <= ( fast ? 1.39 : 0.25 ) );
        CHECK( moved.y == Approx( start.y ) );
        REQUIRE( you.activity );
        CHECK_FALSE( authority.checkpoint().walking_overmap );
        if( outcome == "brake" || outcome == "steer" || outcome == "cancel" ) {
            player_command command;
            command.sequence = 1;
            command.movement.brake = outcome == "brake";
            command.movement.x = outcome == "steer" ? 1 : 0;
            command.combat.cancel_pressed = outcome == "cancel";
            authority.step( 50ms, { { player, command } } );
            if( outcome == "brake" ) {
                CHECK( ground_vehicle_pose( *car ).speed < moved.speed );
            }
        } else if( outcome == "control" || outcome == "view" ) {
            if( outcome == "control" ) {
                car->part( driver.part_index() ).realtime_part_id = ++car->realtime_last_part;
            } else {
                authority.set_2d_vehicle_controls( false );
            }
            authority.step( 50ms, {} );
        } else {
            std::ostringstream data;
            JsonOut out( data );
            you.activity.serialize( out );
            player_activity loaded;
            loaded.deserialize( json_loader::from_string( data.str() ).get_object() );
            REQUIRE( loaded.id() == you.activity.id() );
            REQUIRE( loaded.coords == you.activity.coords );
            REQUIRE( loaded.str_values == you.activity.str_values );
            you.activity = loaded;
            if( outcome == "blind" ) {
                you.add_effect( efftype_id( "blind" ), 1_hours );
            }
            double fastest = 0;
            for( int tick = 0; tick < 650 && you.activity; ++tick ) {
                const auto before = ground_vehicle_pose( *car );
                authority.step( 50ms, {} );
                const auto after = ground_vehicle_pose( *car );
                const double kmh = after.speed * 0.01609344;
                fastest = std::max( kmh, fastest );
                // Lowering a limit takes effect at the physical braking rate.
                if( outcome == "lower" && tick < 23 ) {
                    CHECK( after.speed <= before.speed );
                    CHECK( after.speed >= before.speed - 250.001 );
                } else {
                    CHECK( kmh <= autodrive_kmh( you ) + 0.001 );
                    CHECK( after.x - before.x <= autodrive_kmh( you ) / 72.0 + 0.001 );
                }
                if( turn && after.heading > 1.0 && after.heading < 75.0 ) {
                    CHECK( kmh < 12.0 );
                }
            }
            if( outcome == "arrive" ) {
                CHECK( fastest > 18.0 );
            } else if( outcome == "slow" ) {
                CHECK( fastest > 9.0 );
            }
            CHECK( car->velocity == 0 );
            if( wall ) {
                CHECK( ground_vehicle_pose( *car ).x < start.x + wall_x - 1.0 );
                CHECK( here.ter( here.get_bub( barrier ) ) == ter_id( "t_wall" ) );
            } else if( outcome == "blind" ) {
                CHECK( car->pos_abs_omt() == source );
            } else {
                CHECK( car->pos_abs_omt() == finish );
                if( turn ) {
                    CHECK( ground_vehicle_pose( *car ).heading == Approx( 90.0 ).margin( 6.0 ) );
                }
            }
        }
        CHECK_FALSE( you.activity );
        CHECK( you.omt_path.empty() );
        CHECK( you.in_vehicle );
        CHECK( you.controlling_vehicle );
    }
    SECTION( "live full map only hands off confirmed routes to continuous movement" ) {
        using namespace realtime;
        using namespace std::chrono_literals;
        restore_on_out_of_scope restore_calendar( calendar::turn );
        REQUIRE( native_menu_action( ACTION_MAP ) );
        here.build_map_cache( 0, true );
        constexpr player_id player{ 1 };
        you.omt_path = path;
        const std::string outcome = GENERATE( "stale", "level", "cancel", "arrive" );
        save_checkpoint saved;
        {
            native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                                get_timed_events(), get_scent(), player, 50 );
            const auto start = authority.player_position();
            authority.step( 50ms, {} );
            CHECK_FALSE( authority.local_travel_active() );
            CHECK_FALSE( authority.checkpoint().walking_overmap );
            CHECK( authority.player_position() == start );
            CHECK( you.omt_path == path );
            player_activity request( activity_id( "ACT_TRAVELLING" ) );
            request.str_values = { "realtime_overmap" };
            request.placement = you.pos_abs();
            if( outcome == "stale" ) {
                request.placement += tripoint_rel_ms::east;
                you.assign_activity( request );
                authority.step( 50ms, {} );
                CHECK_FALSE( you.activity );
                CHECK_FALSE( authority.local_travel_active() );
                CHECK( you.omt_path.empty() );
                CHECK( authority.player_position() == start );
                return;
            }
            if( outcome == "level" ) {
                you.omt_path.front().z() += 1;
                you.assign_activity( request );
                authority.step( 50ms, {} );
                CHECK_FALSE( you.activity );
                CHECK_FALSE( authority.local_travel_active() );
                CHECK( you.omt_path.empty() );
                return;
            }
            you.assign_activity( request );
            authority.step( 50ms, {} );
            REQUIRE_FALSE( you.activity );
            REQUIRE_FALSE( you.has_destination() );
            REQUIRE( authority.local_travel_active() );
            REQUIRE_FALSE( you.omt_path.empty() );
            CHECK( you.omt_path.front() == destination );
            CHECK_FALSE( authority.player_position() == start );
            CHECK( you.pos_abs() == request.placement );
            saved = authority.checkpoint();
            REQUIRE( saved.walking_overmap );
        }
        native_player_simulation resumed( *g, here, you, get_creature_tracker(), get_weather(),
                                          get_timed_events(), get_scent(), player, 50, &saved );
        REQUIRE( resumed.local_travel_active() );
        if( outcome == "cancel" ) {
            player_command cancel;
            cancel.sequence = 1;
            cancel.combat.cancel_pressed = true;
            resumed.step( 50ms, { { player, cancel } } );
            CHECK_FALSE( resumed.local_travel_active() );
            CHECK_FALSE( resumed.checkpoint().walking_overmap );
            CHECK( you.omt_path.empty() );
        } else {
            for( int tick = 0; tick < 500 && resumed.local_travel_active(); ++tick ) {
                resumed.step( 50ms, {} );
            }
            CHECK_FALSE( resumed.local_travel_active() );
            CHECK_FALSE( resumed.checkpoint().walking_overmap );
            CHECK_FALSE( you.has_destination() );
            CHECK( you.omt_path.empty() );
            CHECK( you.pos_abs_omt() == destination );
        }
    }
    SECTION( "native travelling hands off to local route and resumes at arrival" ) {
        g->set_safe_mode( SAFE_MODE_OFF );
        you.omt_path = path;
        you.assign_activity( activity_id( "ACT_TRAVELLING" ) );
        you.activity.do_turn( you );
        REQUIRE_FALSE( you.activity );
        REQUIRE( you.has_destination() );
        const auto starting_position = you.pos_abs();
        const int starting_moves = you.get_moves();
        int steps = 0;
        while( you.has_destination() ) {
            REQUIRE( ++steps < 80 );
            const auto action = you.get_next_auto_move_direction();
            REQUIRE( action != ACTION_NULL );
            const auto delta = get_delta_from_movement_action( action, iso_rotate::yes );
            REQUIRE( avatar_action::move( you, here, tripoint_rel_ms( delta, 0 ) ) );
        }
        CHECK( steps > 0 );
        CHECK( you.pos_abs() != starting_position );
        CHECK( you.get_moves() < starting_moves );
        CHECK( you.pos_abs_omt() == destination );
        REQUIRE( you.has_destination_activity() );
        you.start_destination_activity();
        REQUIRE( you.has_activity( activity_id( "ACT_TRAVELLING" ) ) );
        you.activity.do_turn( you );
        CHECK_FALSE( you.activity );
        CHECK_FALSE( you.has_destination() );
        CHECK( you.omt_path.empty() );
    }
    SECTION( "unreachable local waypoint cancels the native travel activity" ) {
        const auto position = you.pos_bub( here );
        for( int y = -1; y <= 1; ++y ) {
            for( int x = -1; x <= 1; ++x ) {
                if( x || y ) {
                    here.ter_set( position + tripoint_rel_ms( x, y, 0 ), ter_str_id( "t_concrete_wall" ) );
                }
            }
        }
        you.omt_path = path;
        you.assign_activity( activity_id( "ACT_TRAVELLING" ) );
        you.activity.do_turn( you );
        CHECK_FALSE( you.activity );
        CHECK_FALSE( you.has_destination() );
        CHECK( you.pos_bub( here ) == position );
        CHECK( you.get_moves() == 20000 );
        CHECK( calendar::turn == clock );
    }
}
#endif
