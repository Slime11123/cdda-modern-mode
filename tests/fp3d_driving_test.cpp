#include "fp3d_input.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include "action.h"
#include "fp3d_hud.h"
#include "fp3d_menu_demo.h"
#include "fp3d_peer_vehicle.h"
#include "fp3d_quick_menu.h"
#include "options.h"
#include "options_helpers.h"
#include "fp3d_ui_language.h"
#include "veh_utils.h"
#include "fp3d_peer_scene.h"
#include "fp3d_peer_view.h"
#include "fp3d_peer_inventory.h"
#include "fp3d_map.h"
#include "realtime_sight.h"
#include "overmapbuffer.h"
#include "map_scale_constants.h"
#include "json_loader.h"
#include "fp3d_vehicle_panel.h"
#include "creature_tracker.h"
#include "realtime_modal_input.h"
#include "realtime_notifications.h"
#include "fp3d_spell_mode.h"
#include "realtime_session.h"
#include "realtime_player_simulation.h"
#include "game.h"
#include "weather.h"
#include "scent_map.h"
#include "timed_event.h"
#include "realtime_vehicle.h"
#include "realtime_saved_seat.h"
#include "realtime_aircraft_sight.h"
#include "realtime_cabin_sight.h"
#include "level_cache.h"
#include "realtime_regions.h"
#include "current_map.h"
#include "realtime_monster_motion.h"
#include <algorithm>
#include <cmath>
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
#include "monster.h"
#include "fp3d_snapshot.h"
#include "player_helpers.h"
#include "rng.h"
#include "veh_type.h"
#include "vehicle.h"
#include "vpart_range.h"

TEST_CASE( "walk_through_angled_passenger_door_after_stopping", "[mp_car_exit]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    const int role = GENERATE( 0, 1, 2 );
    CAPTURE( role );
    clear_map();
    clear_avatar();
    clear_npcs();
    auto &here = get_map();
    auto &host = get_avatar();
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81276 ) );
    const tripoint_bub_ms tile( 65, 65, 0 );
    auto *car = here.add_vehicle( vproto_id( "car_coupe_luxury_v6" ), tile, 45_degrees, 100, 0, false );
    REQUIRE( car );
    const on_out_of_scope remove( [&] { here.destroy_vehicle( car ); } );
    car->is_locked = false;
    car->realtime_entity_id = 8615;
    const int door = car->part_with_feature( point_rel_ms( 0, 2 ), VPFLAG_OPENABLE, true );
    const int seat = car->part_with_feature( point_rel_ms( 0, 1 ), VPFLAG_BOARDABLE, true );
    REQUIRE( door >= 0 );
    REQUIRE( seat >= 0 );
    if( !car->part( door ).open ) {
        car->open( here, door );
    }
    here.rebuild_vehicle_level_caches();
    auto &rider = role == 2 ? guest : host;
    auto &driver = role == 2 ? host : guest;
    rider.setpos( here, tile + point( -5, 5 ) );
    driver.setpos( here, tile + point( 5, 5 ) );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    sim.set_2d_vehicle_controls( true );
    if( role ) {
        REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    }
    const on_out_of_scope leave( [&] {
        for( avatar *who : { &guest, &host } ) {
            if( who->in_vehicle ) {
                here.unboard_passenger( *who, who->pos_bub( here ) );
            }
        }
        if( role ) {
            sim.detach_guest( player_id{ 2 } );
        }
    } );
    if( role ) {
        here.board_vehicle( tile, &driver );
        REQUIRE( driver.in_vehicle );
    }
    car->realtime_pose = ground_vehicle_pose( *car );
    car->realtime_pose->x += .42;
    car->realtime_pose->y -= .39;
    const auto center = mount_position( *car, door );
    const double x = center.x - 1.15 / std::sqrt( 2. );
    const double y = center.y + 1.15 / std::sqrt( 2. );
    const tripoint_abs_ms outside( static_cast<int>( x ), static_cast<int>( y ), 0 );
    rider.setpos( here, here.get_bub( outside ) );
    rider.set_realtime_tile_position( x - outside.x(), y - outside.y() );
    car->close( here, door );
    CHECK_FALSE( walk_onto_vehicle( here, rider, .1, -.1 ) );
    car->open( here, door );
    car->velocity = 100;
    CHECK_FALSE( walk_onto_vehicle( here, rider, .1, -.1 ) );
    car->velocity = 0;
    REQUIRE_FALSE( rider.in_vehicle );
    const player_id id = role == 2 ? player_id{ 2 } : player_id{ 1 };
    player_command cmd;
    const auto step = [&]( int mx, int my ) {
        ++cmd.sequence;
        cmd.movement.x = mx;
        cmd.movement.y = my;
        const auto before = rider.pos_abs();
        const auto offset = rider.realtime_tile_position();
        sim.step( 50ms, { { id, cmd } } );
        CHECK( std::hypot( rider.pos_abs().x() - before.x() + rider.realtime_tile_position()[0] - offset[0],
                           rider.pos_abs().y() - before.y() + rider.realtime_tile_position()[1] - offset[1] ) <= .50001 );
    };
    for( int i = 0; i < 90 && passenger_seat( *car, rider ) != seat; ++i ) {
        step( 1, -1 );
    }
    CAPTURE( rider.pos_abs(), car->realtime_pose->heading );
    REQUIRE( passenger_seat( *car, rider ) == seat );
    SECTION( "normal exit with engine disabled" ) {
        car->engine_on = false;
        for( int i = 0; i < 120 && rider.in_vehicle; ++i ) {
            step( 0, 1 );
        }
        CHECK_FALSE( rider.in_vehicle );
    }
    SECTION( "lost seat after an impact" ) {
        car->part( seat ).remove_flag( vp_flag::passenger_flag );
        step( 0, 1 );
        CHECK_FALSE( rider.in_vehicle );
        CHECK_FALSE( rider.controlling_vehicle );
    }
    if( role ) {
        CHECK( driver.in_vehicle );
    }
}

TEST_CASE( "fractional_cabin_impact_keeps_the_registered_passenger", "[cabin_impact]" )
{
    using namespace realtime;
    const int mode = GENERATE( 0, 1, 2 );
    CAPTURE( mode );
    clear_map();
    clear_avatar();
    clear_npcs();
    auto &here = get_map();
    auto &host = get_avatar();
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81276 ) );
    const tripoint_bub_ms tile( 65, 65, 0 );
    auto *car = here.add_vehicle( vproto_id( "car_coupe_luxury_v6" ), tile, 0_degrees, 100, 0, false );
    REQUIRE( car );
    here.rebuild_vehicle_level_caches();
    auto &rider = mode == 2 ? guest : host;
    host.setpos( here, mode == 2 ? tile + point( 0, 5 ) : tile );
    guest.setpos( here, mode == 2 ? tile : tile + point( 0, 5 ) );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    if( mode ) {
        REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    }
    const on_out_of_scope cleanup( [&] {
        if( rider.in_vehicle ) {
            here.unboard_passenger( rider, rider.pos_bub( here ) );
        }
        if( mode ) {
            sim.detach_guest( player_id{ 2 } );
        }
        here.destroy_vehicle( car );
    } );
    here.board_vehicle( tile, &rider );
    const int seat = passenger_seat( *car, rider );
    REQUIRE( seat >= 0 );
    car->realtime_pose = ground_vehicle_pose( *car );
    car->realtime_pose->y += .4;
    rider.setpos( here, tile + point::south, false );
    rider.set_realtime_tile_position( .5, .1 );
    REQUIRE( rider.in_vehicle );
    REQUIRE( rider.pos_bub( here ) != car->bub_part_pos( here, seat ) );
    REQUIRE_FALSE( car->get_riders( true ).empty() );
    here.shake_vehicle( *car, 100, 0_degrees, true );
    CHECK( passenger_seat( *car, rider ) == seat );
    CHECK( rider.in_vehicle );
    const auto empty = car->get_display_of_tile( point_rel_ms( -80, -80 ) );
    CHECK( empty.id.is_null() );
    CHECK( empty.get_tileset_id().empty() );
}

TEST_CASE( "realtime_notification_and_spell_gestures_are_scoped", "[mp_spell][rt_notifications]" )
{
    CHECK_FALSE( realtime::notification_queue::defer( "classic" ) );
    {
        realtime::notification_queue events;
        REQUIRE( realtime::notification_queue::defer( "first" ) );
        REQUIRE( realtime::notification_queue::defer( "second", true ) );
        const auto first = events.pop();
        CHECK( first.text == "first" );
        CHECK_FALSE( first.dialogue );
        const auto second = events.pop();
        CHECK( second.text == "second" );
        CHECK( second.dialogue );
        CHECK( events.empty() );
    }
    CHECK_FALSE( realtime::notification_queue::defer( "outside" ) );
    using namespace fp3d_spell_mode;
    restore_on_out_of_scope restore_selected( selected );
    restore_on_out_of_scope restore_bindings( shortcuts );
    shortcuts = {};
    CHECK_FALSE( select_shortcut( 0 ) );
    selection quick;
    quick.id = "test";
    quick.locked_monster = 543;
    shortcuts[7] = quick;
    REQUIRE( select_shortcut( 7 ) );
    CHECK( selected->id == quick.id );
    CHECK( selected->locked_monster == 0 );
    CHECK_FALSE( selected->lock_on_press( 20 ) );
    gesture input;
    for( int i = 0; i < 2; ++i ) {
        input.sample( true, true, true );
        CHECK( input.aiming( true, true, false ) );
        input.sample( false, false, true );
        CHECK( input.aiming( true, false, false ) );
    }
}

TEST_CASE( "hand_cart_and_angled_bicycle_for_each_player", "[realtime_handcart]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    const int role = GENERATE( 0, 1, 2 );
    const int angle = GENERATE( -1, 0, 30, 45, 75, 135 );
    CAPTURE( role, angle );
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81991 ) );
    const tripoint_bub_ms tile( 65, 65, 0 );
    for( const auto &p : here.points_in_radius( tile, 9, 0 ) ) {
        here.ter_set( p, ter_id( "t_pavement" ) );
        here.furn_set( p, furn_id( "f_null" ) );
    }
    const auto away = tile + point( 0, 6 );
    const auto start = angle == 0 ? tile + point::south : tile;
    host.setpos( here, role == 2 ? away : start );
    guest.setpos( here, role == 2 ? start : away );
    auto &rider = role == 2 ? guest : host;
    rider.set_realtime_tile_position( .5, .5 );
    const auto site = angle < 0 ? tile + point::east : tile;
    auto *car = here.add_vehicle( vproto_id( angle < 0 ? "shopping_cart" : "bicycle" ),
                                 site, units::from_degrees( std::max( 0, angle ) ), 0, 0, false );
    REQUIRE( car );
    const on_out_of_scope remove( [&] { here.destroy_vehicle( car ); } );
    car->realtime_entity_id = 92817;
    here.rebuild_vehicle_level_caches();
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    sim.set_2d_vehicle_controls( true );
    if( role ) {
        REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    }
    const on_out_of_scope leave( [&] {
        rider.grab( object_type::NONE );
        if( rider.in_vehicle ) {
            here.unboard_passenger( rider, rider.pos_bub( here ) );
        }
        if( role ) {
            sim.detach_guest( player_id{ 2 } );
        }
    } );
    player_command cmd;
    const auto move = [&]( int x, int y ) {
        ++cmd.sequence;
        cmd.movement.x = x;
        cmd.movement.y = y;
        sim.step( 50ms, { { player_id{ role == 2 ? 2u : 1u }, cmd } } );
    };
    if( angle == 0 ) {
        move( 0, -1 );
        REQUIRE( rider.in_vehicle );
        move( 0, -1 );
        CHECK( rider.in_vehicle );
        for( int i = 0; i < 20 && rider.in_vehicle; ++i ) {
            move( 0, -1 );
        }
        CHECK_FALSE( rider.in_vehicle );
        CHECK( rider.pos_bub( here ) == tile + point::north );
    } else if( angle < 0 ) {
        REQUIRE( hand_cart( *car ) );
        const auto pos = here.get_abs( site );
        if( role == 2 ) {
            fp3d_multiplayer::peer_map controls;
            auto &cell = controls.cells[{ pos.x(), pos.y() }];
            cell.first = here.ter( site ).id().str();
            cell.cart = car->realtime_entity_id;
            std::ostringstream data;
            JsonOut out( data );
            out.start_object();
            out.member( "base", 0 );
            out.member( "version", 1 );
            out.member( "z", 0 );
            controls.write_cells( out, controls.cells, true );
            ++controls.version;
            out.end_object();
            fp3d_multiplayer::peer_view client;
            REQUIRE( client.apply_terrain( data.str(), true ) );
            CHECK( client.terrain.cells.at( { pos.x(), pos.y() } ).cart == car->realtime_entity_id );
            CHECK( here.sees( guest.pos_bub( here ), site, 2 ) );
            CHECK( sees_tile( guest, here, site ) );
            CHECK( car->is_owned_by( guest, true ) );
            CHECK( get_creature_tracker().continuous_projection() );
            CHECK( guest.get_grab_type() == object_type::NONE );
            CHECK( here.veh_at( site ) );
            REQUIRE( controls.interact( guest, R"({"sequence":1,"version":1,"grab":true,"token":0,"x":)" +
                                        std::to_string( pos.x() ) + R"(,"y":)" + std::to_string( pos.y() ) + "}" ) );
        } else {
            rider.grab( object_type::VEHICLE, tripoint_rel_ms::east );
        }
        REQUIRE( rider.get_grab_type() == object_type::VEHICLE );
        const auto check_cart = [&] {
            const auto pose = ground_vehicle_pose( *car );
            CHECK( pose.x == Approx( rider.pos_abs().x() + rider.realtime_tile_position()[0] + 1.0 ) );
            CHECK( pose.y == Approx( rider.pos_abs().y() + rider.realtime_tile_position()[1] ) );
            CHECK( car->pos_abs() == rider.pos_abs() + tripoint_rel_ms::east );
        };
        const auto initial = ground_vehicle_pose( *car );
        move( 0, -1 );
        check_cart();
        const auto sideways = ground_vehicle_pose( *car );
        CHECK( sideways.y < initial.y );
        CHECK( sideways.y >= initial.y - 0.5 );
        move( 0, 0 );
        CHECK( ground_vehicle_pose( *car ).y == Approx( sideways.y ) );
        move( 0, 1 );
        check_cart();
        for( int i = 0; i < 20 && rider.pos_abs() != pos; ++i ) {
            move( 1, 0 );
            check_cart();
        }
        REQUIRE( rider.pos_abs() == pos );
        REQUIRE( car->pos_abs() == pos + tripoint_rel_ms::east );
        for( int i = 0; i < 20 && rider.pos_abs() == pos; ++i ) {
            move( -1, 0 );
        }
        CHECK( rider.pos_abs() == pos - tripoint_rel_ms::east );
        CHECK( car->pos_abs() == pos );
        here.ter_set( site + point::east, ter_id( "t_wall" ) );
        for( int i = 0; i < 10; ++i ) {
            move( 1, 0 );
        }
        CHECK( car->pos_abs() == pos );
        CHECK_FALSE( rider.in_vehicle );
        overmap_buffer.add_vehicle( car );
        const on_out_of_scope untrack( [&] { overmap_buffer.remove_vehicle( car ); } );
        const auto omt = project_to<coords::omt>( pos );
        CHECK( fp3d_map::tracked_vehicles( omt ).find( car->name ) != std::string::npos );
        CHECK( fp3d_map::tracked_vehicles( omt + tripoint_rel_omt( 0, 0, 1 ) ).empty() );
        if( role == 2 ) {
            fp3d_multiplayer::inventory_session server;
            fp3d_multiplayer::inventory_snapshot client;
            REQUIRE( client.read( server.handle( guest, here, "open", { omt } ) ) );
            REQUIRE( client.atlas.count( omt ) );
            CHECK( client.atlas.at( omt ).vehicles.find( car->name ) != std::string::npos );
        }
    } else {
        here.board_vehicle( tile, &rider );
        REQUIRE( rider.in_vehicle );
        car->realtime_pose = ground_vehicle_pose( *car );
        car->realtime_pose->x += .34;
        car->realtime_pose->y -= .25;
        rider.set_realtime_tile_position( .84, .25 );
        const bool driving = GENERATE( false, true );
        CAPTURE( driving );
        if( driving ) {
            rider.controlling_vehicle = true;
            REQUIRE( interact_with_vehicle_controls( rider, here, rider.pos_abs() ) );
        } else {
            move( 0, -1 );
        }
        CHECK_FALSE( rider.controlling_vehicle );
        CHECK_FALSE( rider.in_vehicle );
        CHECK( passenger_seat( *car, rider ) < 0 );
        CHECK( rider.pos_bub( here ) != tile );
    }
}

TEST_CASE( "realtime_bicycle_starts_from_rest_at_the_saddle", "[realtime_bicycle]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    const int role = GENERATE( 0, 1, 2 );
    CAPTURE( role );
    clear_map();
    clear_avatar();
    clear_npcs();
    map &here = get_map();
    avatar &host = get_avatar();
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81275 ) );
    const tripoint_bub_ms tile( 65, 65, 0 );
    for( const auto &p : here.points_in_radius( tile, 9, 0 ) ) {
        here.ter_set( p, ter_id( "t_pavement" ) );
        here.furn_set( p, furn_id( "f_null" ) );
    }
    const std::string water = GENERATE( "", "t_water_dp", "t_water_moving_dp", "t_water_sh" );
    const bool paddle = !water.empty();
    CAPTURE( water );
    if( paddle ) {
        for( const auto &p : here.points_in_radius( tile, 12, 0 ) ) {
            here.ter_set( p, ter_id( water ) );
        }
    }
    auto *bike = here.add_vehicle( vproto_id( paddle ? "kayak" : "bicycle" ), tile, 0_degrees, 0, 0, false );
    REQUIRE( bike );
    bike->is_locked = false;
    here.rebuild_vehicle_level_caches();
    const auto away = tile + tripoint( 0, 5, 0 );
    const auto dock = tile + point::south;
    if( paddle ) {
        here.ter_set( dock, ter_id( "t_pavement" ) );
    }
    const auto boarding = paddle ? dock : tile;
    host.setpos( here, role == 2 ? away : boarding );
    guest.setpos( here, role == 2 ? boarding : away );
    auto &rider = role == 2 ? guest : host;
    const player_id id = role == 2 ? player_id{ 2 } : player_id{ 1 };
    const on_out_of_scope remove( [&] { here.destroy_vehicle( bike ); } );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    sim.set_2d_vehicle_controls( true );
    if( role ) {
        REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    }
    const on_out_of_scope leave( [&] {
        if( rider.in_vehicle ) {
            here.unboard_passenger( rider, rider.pos_bub( here ) );
        }
        if( role ) {
            sim.detach_guest( player_id{ 2 } );
        }
    } );
    if( paddle ) {
        REQUIRE( board_realtime_passenger( here, rider, *bike, tile ) );
    } else {
        here.board_vehicle( tile, &rider );
    }
    REQUIRE( rider.in_vehicle );
    REQUIRE( interact_with_vehicle_controls( rider, here, rider.pos_abs() ) );
    REQUIRE( rider.controlling_vehicle );
    player_command cmd;
    const int wait_ticks = GENERATE( 0, 40 );
    CAPTURE( wait_ticks );
    for( int i = 0; i < wait_ticks; ++i ) {
        ++cmd.sequence;
        sim.step( 50ms, { { id, cmd } } );
    }
    CAPTURE( bike->engine_on, rider.controlling_vehicle, bike->fuel_left( here, itype_id( "muscle" ) ),
             bike->ground_acceleration( here, true, 0 ), bike->valid_wheel_config( here ) );
    const auto start = bike->pos_abs();
    // An orbiting 3D camera must not rotate throttle into steering.
    cmd.movement.heading_degrees = wait_ticks == 0 ? 90.0 : 0.0;
    cmd.movement.y = -1;
    for( int i = 0; i < 80 && bike->pos_abs().x() < start.x() + 4; ++i ) {
        ++cmd.sequence;
        sim.step( 50ms, { { id, cmd } } );
    }
    CHECK( bike->engine_on );
    CHECK( driven_vehicle( here, rider ) == bike );
    REQUIRE( bike->pos_abs().x() >= start.x() + 4 );

    cmd.movement.y = 0;
    cmd.movement.brake = true;
    for( int i = 0; i < 80 && bike->velocity != 0; ++i ) {
        ++cmd.sequence;
        sim.step( 50ms, { { id, cmd } } );
    }
    REQUIRE( bike->velocity == 0 );
    const auto stopped = bike->pos_abs();
    cmd.movement.brake = false;
    cmd.movement.y = -1;
    for( int i = 0; i < 80 && bike->pos_abs() == stopped; ++i ) {
        ++cmd.sequence;
        sim.step( 50ms, { { id, cmd } } );
    }
    CHECK( bike->pos_abs().x() > stopped.x() );
    if( !paddle ) {
        const auto wall = bike->pos_abs() + tripoint_rel_ms( 4, 0, 0 );
        here.ter_set( here.get_bub( wall ), ter_id( "t_wall" ) );
        bike->realtime_pose->speed = bike->velocity = 1800;
        for( int i = 0; i < 100 && bike->velocity != 0; ++i ) {
            ++cmd.sequence;
            sim.step( 50ms, { { id, cmd } } );
        }
        REQUIRE( bike->velocity == 0 );
        REQUIRE( rider.in_vehicle );
        REQUIRE( fp3d_hud::vehicle_status( rider, here ) );
        cmd.movement.y = 1;
        const auto impact = bike->pos_abs();
        for( int i = 0; i < 80 && bike->pos_abs() == impact; ++i ) {
            ++cmd.sequence;
            sim.step( 50ms, { { id, cmd } } );
        }
        CHECK( bike->pos_abs().x() < impact.x() );
    }
}

static fp3d_multiplayer::vehicle_dashboard transport_dashboard(
    fp3d_multiplayer::vehicle_session &server, avatar &rider, map &here, const vehicle &car, bool driving )
{
    fp3d_hud::data hud;
    hud.driving = fp3d_hud::vehicle_status( rider, here );
    REQUIRE( hud.driving );
    REQUIRE( hud.driving->controlling == driving );
    std::ostringstream wire;
    JsonOut out( wire );
    out.start_object();
    server.publish( rider, here, out, hud );
    out.end_object();
    fp3d_multiplayer::vehicle_dashboard view;
    fp3d_hud::data client;
    REQUIRE( view.read( json_loader::from_string( wire.str() ).get_object(), client ) );
    REQUIRE( client.driving );
    REQUIRE( client.driving->controlling == driving );
    REQUIRE( view.vehicle_id == car.realtime_entity_id );
    CHECK( client.driving->flight_ready == hud.driving->flight_ready );
    CHECK( view.flight_row( true ).has_value() == hud.driving->flight_ready );
    CHECK( view.flight_row( false ).has_value() == ( hud.driving->flight_ready && car.is_flying_in_air() ) );
    if( hud.driving->flight_ready ) {
        CHECK( client.driving->airborne == car.is_flying_in_air() );
        CHECK( client.driving->flight_label( true ) == hud.driving->flight_label( true ) );
    }
    return view;
}

TEST_CASE( "tandem_saddles_with_side_baskets", "[tandem_entry]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    const int role = GENERATE( 0, 1, 2 );
    const int angle = GENERATE( 270, 245, 225 );
    const bool front = GENERATE( false, true );
    CAPTURE( role, angle, front );
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81991 ) );
    const tripoint_bub_ms tile( 65, 65, 0 );
    for( const auto &p : here.points_in_radius( tile, 9, 0 ) ) {
        here.ter_set( p, ter_id( "t_pavement" ) );
        here.furn_set( p, furn_id( "f_null" ) );
    }
    auto *car = here.add_vehicle( vproto_id( "tandem" ), tile, units::from_degrees( angle ), 0, 0, false );
    REQUIRE( car );
    const on_out_of_scope remove( [&] { here.destroy_vehicle( car ); } );
    car->realtime_entity_id = 92818;
    car->is_locked = false;
    REQUIRE( car->install_part( here, point_rel_ms( 1, 0 ), vpart_id( "basketlg" ) ) >= 0 );
    REQUIRE( car->install_part( here, point_rel_ms( 0, 1 ), vpart_id( "basketsm_external" ) ) >= 0 );
    REQUIRE( car->install_part( here, point_rel_ms( -1, 1 ), vpart_id( "basketlg_external" ) ) >= 0 );
    const point_rel_ms back( -1, 0 );
    const point_rel_ms driver( 0, 0 );
    const int seat = car->part_with_feature( front ? driver : back, VPFLAG_BOARDABLE, true );
    const int second = car->part_with_feature( front ? back : driver, VPFLAG_BOARDABLE, true );
    REQUIRE( second >= 0 );
    REQUIRE( seat >= 0 );
    for( int i : car->parts_at_relative( back, true ) ) {
        auto &p = car->part( i );
        car->set_hp( p, p.info().durability * ( p.info().has_flag( "SEAT" ) ? 8 : 3 ) / 10, false );
    }
    here.rebuild_vehicle_level_caches();
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    car->realtime_pose = ground_vehicle_pose( *car );
    car->realtime_pose->heading = angle;
    car->realtime_pose->x += .20;
    car->realtime_pose->y -= .22;
    auto &rider = role == 2 ? guest : host;
    auto &other = role == 2 ? host : guest;
    const auto center = mount_position( *car, seat );
    const double x = center.x + std::sin( angle * 0.01745329252 ) * 1.05;
    const double y = center.y - std::cos( angle * 0.01745329252 ) * 1.05;
    const tripoint_abs_ms start( static_cast<int>( std::floor( x ) ), static_cast<int>( std::floor( y ) ), 0 );
    rider.setpos( here, here.get_bub( start ) );
    rider.set_realtime_tile_position( x - start.x(), y - start.y() );
    const auto other_tile = car->bub_part_pos( here, second );
    other.setpos( here, other_tile );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    sim.set_2d_vehicle_controls( true );
    if( role ) {
        REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    }
    const on_out_of_scope leave( [&] {
        if( other.in_vehicle ) {
            here.unboard_passenger( other, other.pos_bub( here ) );
        }
        if( rider.in_vehicle ) {
            here.unboard_passenger( rider, rider.pos_bub( here ) );
        }
        if( role ) {
            sim.detach_guest( player_id{ 2 } );
        }
    } );
    player_command cmd;
    const auto move = [&]( int x, int y ) {
        ++cmd.sequence;
        cmd.movement.x = x;
        cmd.movement.y = y;
        sim.step( 50ms, { { player_id{ role == 2 ? 2u : 1u }, cmd } } );
    };
    if( role ) {
        here.board_vehicle( other_tile, &other );
        REQUIRE( other.in_vehicle );
    }
    REQUIRE( can_board_mount( here, *car, seat, 0 ) );
    const auto landing = here.get_bub( tripoint_abs_ms( static_cast<int>( std::floor( center.x ) ),
                                       static_cast<int>( std::floor( center.y ) ), 0 ) );
    here.ter_set( landing, ter_id( "t_wall" ) );
    CHECK_FALSE( can_reach_passenger_seat( here, rider, *car, seat ) );
    here.ter_set( landing, ter_id( "t_pavement" ) );
    CHECK( can_reach_passenger_seat( here, rider, *car, seat ) );
    for( int i = 0; i < 9 && !rider.in_vehicle; ++i ) {
        move( 1, angle == 225 ? -1 : 0 );
    }
    REQUIRE( rider.in_vehicle );
    REQUIRE( passenger_seat( *car, rider ) == seat );
    for( int i = 0; i < 12; ++i ) {
        move( 1, angle == 225 ? -1 : 0 );
    }
    CHECK( passenger_seat( *car, rider ) == seat );
    CHECK_FALSE( can_board_mount( here, *car, seat, 0 ) );
    move( 0, 0 );
    move( -1, 0 );
    CHECK_FALSE( rider.in_vehicle );
    CHECK( passenger_seat( *car, rider ) < 0 );
    CHECK( other.in_vehicle == ( role != 0 ) );
    const bool by_menu = GENERATE( true, false );
    CAPTURE( by_menu );
    if( by_menu ) {
        REQUIRE( board_realtime_passenger( here, rider, *car, car->bub_part_pos( here, seat ) ) );
    } else {
        move( 0, 0 );
        move( 1, angle == 225 ? -1 : 0 );
        REQUIRE( passenger_seat( *car, rider ) == seat );
    }
    if( !front ) {
        CHECK_FALSE( fp3d_hud::vehicle_status( rider, here ) );
        return;
    }
    fp3d_multiplayer::vehicle_session server;
    for( bool control : { true, false, true } ) {
        for( int i = 0; i < 40 && rider.activity; ++i ) {
            move( 0, 0 );
        }
        CAPTURE( control, rider.activity.id().str(), rider.controlling_vehicle, car->engine_on,
                 car->is_locked, can_take_vehicle_controls( rider, here, *car ) );
        REQUIRE( fp3d_hud::vehicle_status( rider, here ) );
        if( role == 2 ) {
            const auto view = transport_dashboard( server, rider, here, *car, !control );
            REQUIRE( server.execute( rider, here, view.vehicle_id, view.revision, -1 ) );
        } else {
            const fp3d_interaction::vehicle_panel_target panel( rider, here, rider.pos_bub( here ), true );
            if( control ) {
                REQUIRE( panel.apply_driving_action( rider, here, fp3d_interaction::driving_action::take_control ) );
            } else {
                REQUIRE( panel.stop_driving( rider, here ) );
            }
        }
        CHECK( rider.controlling_vehicle == control );
        CHECK( passenger_seat( *car, rider ) == seat );
    }
}

TEST_CASE( "angled_cycle_saddle_behind_the_front_wheel", "[bike_overlap]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    using fp3d_interaction::driving_action;
    const int role = GENERATE( 0, 1, 2, 3 );
    const bool same_cell = GENERATE( false, true );
    const bool rear = same_cell && GENERATE( false, true );
    CAPTURE( role, same_cell, rear );
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    map &primary = get_map();
    avatar &host = get_avatar();
    host.setpos( primary, tripoint_bub_ms( 60, 69, 0 ) );
    const auto host_start = host.pos_abs();
    const auto origin = host_start + point( role == 3 ? 2947 : 7, 0 );
    auto region = region_for( primary, origin );
    REQUIRE( static_cast<bool>( region ) == ( role == 3 ) );
    map &area = region ? *region : primary;
    if( region ) {
        clear_vehicles( &area );
    }
    const auto tile = area.get_bub( origin );
    for( const auto &p : area.points_in_radius( tile, 9, 0 ) ) {
        area.ter_set( p, ter_id( "t_pavement" ) );
        area.furn_set( p, furn_id( "f_null" ) );
        area.clear_fields( p );
    }
    auto *car = area.add_vehicle( vproto_id( "tandem" ), tile, 245_degrees, 0, 0, false );
    REQUIRE( car );
    const on_out_of_scope remove( [&] { area.destroy_vehicle( car ); } );
    car->is_locked = false;
    const int basket = car->install_part( area, point_rel_ms( 1, 0 ), vpart_id( "basketlg" ) );
    REQUIRE( basket >= 0 );
    REQUIRE( car->install_part( area, point_rel_ms( 0, 1 ), vpart_id( "basketsm_external" ) ) >= 0 );
    REQUIRE( car->install_part( area, point_rel_ms( -1, 1 ), vpart_id( "basketlg_external" ) ) >= 0 );
    const int driver = car->part_with_feature( point_rel_ms::zero, VPFLAG_BOARDABLE, true );
    REQUIRE( driver >= 0 );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 82990 ) );
    guest.setpos( primary, tripoint_bub_ms( 62, 64, 0 ) );
    avatar &rider = role >= 2 ? guest : host;
    const player_id endpoint{ role >= 2 ? 2u : 1u };
    // Either the front basket or the second saddle rounds onto the driver tile.
    car->realtime_pose = ground_vehicle_pose( *car );
    car->realtime_pose->heading = -114.68919267;
    car->realtime_pose->x += same_cell ? -.4 : .3686993;
    car->realtime_pose->y += same_cell ? -.46 : .4772847;
    const int target = rear ?
                       car->part_with_feature( point_rel_ms( -1, 0 ), VPFLAG_BOARDABLE, true ) : driver;
    REQUIRE( target >= 0 );
    const auto center = mount_position( *car, target );
    const double x = center.x - 2.45;
    const double y = center.y - .04;
    const tripoint_abs_ms start( static_cast<int>( std::floor( x ) ), static_cast<int>( std::floor( y ) ), 0 );
    rider.setpos( area, area.get_bub( start ) );
    rider.set_realtime_tile_position( x - start.x(), y - start.y() );
    native_player_simulation sim( *g, primary, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    sim.set_2d_vehicle_controls( true );
    car->precalc_mounts( 0, 245_degrees, point_rel_ms::zero );
    if( region ) {
        refresh_region( area );
    } else {
        area.rebuild_vehicle_level_caches();
        area.build_map_cache( 0, true );
    }
    const int overlap = same_cell ?
                        car->part_with_feature( point_rel_ms( -1, 0 ), VPFLAG_BOARDABLE, true ) :
                        car->part_with_feature( point_rel_ms( 1, 0 ), VPFLAG_WHEEL, true );
    REQUIRE( overlap >= 0 );
    REQUIRE( car->abs_part_pos( driver ) == car->abs_part_pos( overlap ) );
    if( role ) {
        REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    }
    const on_out_of_scope leave( [&] {
        if( rider.in_vehicle ) {
            area.unboard_passenger( rider, rider.pos_bub( area ) );
        }
        if( role ) {
            sim.detach_guest( player_id{ 2 } );
        }
    } );
    player_command cmd;
    const auto walk = [&]( int dx ) {
        ++cmd.sequence;
        cmd.movement.x = dx;
        sim.step( 50ms, { { endpoint, cmd } } );
    };
    for( int n = 0; n < 40 && !rider.in_vehicle; ++n ) {
        walk( 1 );
    }
    walk( 0 );
    const swap_map context( area );
    const auto vp = area.veh_at( car->bub_part_pos( area, driver ) );
    REQUIRE( vp );
    CAPTURE( vp->mount_pos(), rider.pos_abs(), center.x, center.y, car->realtime_entity_id,
             can_board_mount( area, *car, target, 0 ), can_reach_passenger_seat( area, rider, *car, target ) );
    REQUIRE( passenger_seat( *car, rider ) == target );
    if( !same_cell ) {
        REQUIRE( vp.cargo() );
        CHECK( vp.cargo()->mount_pos() == point_rel_ms( 1, 0 ) );
    }
    CHECK_FALSE( can_board_mount( area, *car, target, 0 ) );
    CHECK( rider.pos_abs() == car->abs_part_pos( target ) );
    CHECK( rider.pos_abs().x() + rider.realtime_tile_position()[0] == Approx( center.x ) );
    CHECK( rider.pos_abs().y() + rider.realtime_tile_position()[1] == Approx( center.y ) );
    if( rear ) {
        CHECK_FALSE( fp3d_hud::vehicle_status( rider, area ) );
        return;
    }
    REQUIRE( fp3d_hud::vehicle_status( rider, area ) );
    if( role >= 2 ) {
        fp3d_multiplayer::vehicle_session server;
        const auto view = transport_dashboard( server, rider, area, *car, false );
        REQUIRE( server.execute( rider, area, view.vehicle_id, view.revision, -1 ) );
        CHECK( transport_dashboard( server, rider, area, *car, true ).controls );
        CHECK( host.pos_abs() == host_start );
        CHECK_FALSE( host.in_vehicle );
    } else {
        const fp3d_interaction::vehicle_panel_target panel( rider, area, rider.pos_bub( area ), true );
        REQUIRE( panel.apply_driving_action( rider, area, driving_action::take_control ) );
    }
    CHECK( car->get_driver( area ) == &rider );
}

TEST_CASE( "aircraft_device_wheel_preserves_server_rows", "[flight_wheel]" )
{
    fp3d_multiplayer::vehicle_dashboard dashboard;
    dashboard.controls = true;
    for( int i = 0; i < 12; ++i ) {
        dashboard.devices.push_back( { {}, std::to_string( i ), i != 3 } );
    }
    dashboard.devices.push_back( { "FLIGHT_UP", "up", true } );
    dashboard.devices.push_back( { "FLIGHT_DOWN", "down", true } );
    const auto wheel = dashboard.device_choices( true );
    REQUIRE( wheel.size() == 17 );
    CHECK( wheel[0].switch_target == 12 );
    CHECK( wheel[1].switch_target == 13 );
    REQUIRE( wheel[2].command );
    CHECK( std::string( wheel[2].command ) == fp3d_quick_menu::auto_attack_command );
    CHECK( wheel[3].action == ACTION_CONTROL_VEHICLE );
    CHECK( wheel[4].action == ACTION_CONTROL_VEHICLE );
    for( size_t i = 0; i < 12; ++i ) {
        CHECK( wheel[i + 5].switch_target == i );
        CHECK( wheel[i + 5].enabled == ( i != 3 ) );
    }
    const auto dropdown = dashboard.device_choices( false );
    REQUIRE( dropdown.size() == 14 );
    for( size_t i = 0; i < dropdown.size(); ++i ) {
        CHECK( dropdown[i].switch_target == i );
    }
}

TEST_CASE( "continuous_driving_across_vehicle_types", "[realtime_transport]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    using fp3d_interaction::driving_action;
    const int role = GENERATE( 0, 1, 2 );
    const std::string type = GENERATE( "2seater2", "SmallFlier1", "Medevac1",
                                      "motorcycle_rail", "motorized_draisine_2seats", "motorized_draisine_6seats",
                                      "miniature_train_loco", "miniature_train_loco_steerable",
                                      "train_diesel_locomotive", "train_electrical_loco1300",
                                      "boat_motor_single", "wood_rowboat_double", "inflatable_boat",
                                      "kayak_racing", "cabin_cruiser_wood", "DUKW" );
    CAPTURE( role, type );
    const bool flight = type == "2seater2" || type == "SmallFlier1" || type == "Medevac1";
    const bool rail = type == "motorcycle_rail" || type.find( "motorized_draisine" ) == 0 ||
                      type.find( "train_" ) != std::string::npos;
    clear_map();
    clear_avatar();
    clear_npcs();
    map &here = get_map();
    avatar &host = get_avatar();
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81277 ) );
    const tripoint_bub_ms start( 65, 65, 0 );
    const ter_id terrain( flight ? "t_pavement" : rail ? "t_railroad_track" : "t_water_dp" );
    for( const auto &p : here.points_in_radius( start, 21, 0 ) ) {
        here.ter_set( p, terrain );
        here.furn_set( p, furn_id( "f_null" ) );
        if( flight ) {
            here.ter_set( p + tripoint::above, ter_id( "t_open_air" ) );
        }
    }
    const auto heading = type == "SmallFlier1" ? 30_degrees : 0_degrees;
    vehicle *car = here.add_vehicle( vproto_id( type ), start, heading, 100, 0, false );
    REQUIRE( car );
    const on_out_of_scope cleanup( [&] { here.destroy_vehicle( car ); } );
    car->is_locked = false;
    car->engine_on = true;
    for( int engine : car->engines ) {
        car->part( engine ).enabled = true;
    }
    here.rebuild_vehicle_level_caches();
    const auto controls = car->get_avail_parts( "CONTROLS" );
    REQUIRE( controls.begin() != controls.end() );
    const auto station = ( *controls.begin() ).pos_bub( here );
    avatar &rider = role == 2 ? guest : host;
    avatar &other = role == 2 ? host : guest;
    rider.setpos( here, station );
    const bool tandem = role && ( type == "2seater2" || type == "motorized_draisine_2seats" );
    const auto second = tandem ? start + point( 0, flight ? 1 : 2 ) : start + point( 25, 25 );
    other.setpos( here, second );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    sim.set_2d_vehicle_controls( true );
    if( role ) {
        REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    }
    const on_out_of_scope leave( [&] {
        if( rider.in_vehicle ) {
            here.unboard_passenger( rider, rider.pos_bub( here ) );
        }
        if( tandem && other.in_vehicle ) {
            here.unboard_passenger( other, other.pos_bub( here ) );
        }
        if( role ) {
            sim.detach_guest( player_id{ 2 } );
        }
    } );
    here.board_vehicle( station, &rider );
    REQUIRE( rider.in_vehicle );
    if( tandem ) {
        here.board_vehicle( second, &other );
        REQUIRE( other.in_vehicle );
    }
    const int second_seat = passenger_seat( *car, other );
    const int seat = passenger_seat( *car, rider );
    REQUIRE( seat >= 0 );
    fp3d_multiplayer::vehicle_session server;
    const auto control = [&]( driving_action action ) {
        if( role == 2 ) {
            const auto view = transport_dashboard( server, rider, here, *car, rider.controlling_vehicle );
            if( action == driving_action::ascend || action == driving_action::descend ) {
                // A guest has only the decoded dashboard, not the host's action list.
                const auto row = view.flight_row( action == driving_action::ascend );
                REQUIRE( row );
                const auto wheel = view.device_choices( true );
                const size_t slot = action == driving_action::ascend ? 0 : 1;
                REQUIRE( wheel.size() > slot );
                REQUIRE( wheel[slot].switch_target == static_cast<size_t>( *row ) );
                return server.execute( rider, here, view.vehicle_id, view.revision,
                                       static_cast<int>( wheel[slot].switch_target ) );
            }
            return server.execute( rider, here, view.vehicle_id, view.revision, -1 );
        }
        const fp3d_interaction::vehicle_panel_target panel( rider, here, rider.pos_bub( here ), true );
        if( action == driving_action::ascend || action == driving_action::descend ) {
            veh_menu menu( *car, "" );
            driving_action selected = driving_action::none;
            REQUIRE( panel.build_device_menu( rider, here, true, menu, selected ) );
            const size_t slot = action == driving_action::ascend ? 0 : 1;
            REQUIRE( menu.get_items_size() > slot );
            const char *label = action == driving_action::ascend ?
                                fp3d_ui::text( "Take off / ascend", "起飞 / 上升" ) :
                                fp3d_ui::text( "Descend / land", "下降 / 着陆" );
            REQUIRE( menu.get_items()[slot]._text == label );
            menu.submit( slot );
            REQUIRE( selected == action );
            return panel.apply_driving_action( rider, here, selected );
        }
        return action == driving_action::none ? panel.stop_driving( rider, here ) :
               panel.apply_driving_action( rider, here, action );
    };
    REQUIRE( control( driving_action::take_control ) );
    REQUIRE( car->get_driver( here ) == &rider );
    if( flight ) {
        car->set_flyable( true );
        const auto grounded = fp3d_hud::vehicle_status( rider, here, *car );
        REQUIRE( grounded.flight_ready );
        CHECK_FALSE( grounded.airborne );
        CHECK_FALSE( fp3d_hud::vehicle_status( other, here, *car ).flight_ready );
        REQUIRE_FALSE( control( driving_action::ascend ) );
        rider.add_proficiency( proficiency_id( "prof_helicopter_pilot" ) );
        REQUIRE( car->can_control_in_air( rider ) );
        REQUIRE( car->is_rotorcraft( here ) );
        here.ter_set( start + tripoint::above, ter_id( "t_concrete_wall" ) );
        REQUIRE_FALSE( control( driving_action::ascend ) );
        here.ter_set( start + tripoint::above, ter_id( "t_open_air" ) );
        REQUIRE( control( driving_action::ascend ) );
        REQUIRE( car->is_flying_in_air() );
        REQUIRE( rider.posz() == 1 );
        const auto airborne = fp3d_hud::vehicle_status( rider, here, *car );
        REQUIRE( airborne.flight_ready );
        CHECK( airborne.airborne );
        CHECK( grounded.flight_label( true ) != airborne.flight_label( true ) );
        CHECK( other.posz() == ( tandem ? 1 : 0 ) );
    }
    if( rail ) {
        REQUIRE( car->can_use_rails( here ) );
    }
    player_command cmd;
    const player_id id = role == 2 ? player_id{ 2 } : player_id{ 1 };
    const auto tick = [&] {
        ++cmd.sequence;
        sim.step( 50ms, { { id, cmd } } );
    };
    const auto from = ground_vehicle_pose( *car );
    cmd.movement.y = -1;
    cmd.movement.x = rail ? 1 : 0;
    tick();
    const auto first = ground_vehicle_pose( *car );
    REQUIRE( first.x > from.x );
    REQUIRE( first.x < from.x + 1.0 );
    REQUIRE( control( driving_action::none ) );
    REQUIRE_FALSE( rider.controlling_vehicle );
    REQUIRE( car->engine_on );
    REQUIRE( control( driving_action::take_control ) );
    REQUIRE( passenger_seat( *car, rider ) == seat );
    if( flight ) {
        CHECK_FALSE( control( driving_action::descend ) );
    }
    // A moving helicopter crosses tile edges at different instants for
    // every part. On a fixed heading the view through the cabin must not
    // alternately open and close onto the same unobstructed sky.
    std::vector<bool> previous_view;
    for( int i = 0; i < 100 && ground_vehicle_pose( *car ).x < from.x + 1.25; ++i ) {
        tick();
        if( !flight ) {
            continue;
        }
        const auto eye = rider.pos_bub( here );
        here.build_map_cache( host.posz() );
        const auto &sky = here.get_cache_ref( eye.z() );
        const auto &ground = here.get_cache_ref( eye.z() - 1 );
        const auto cabin = role == 2 ? aircraft_sight::project( here, rider ) : nullptr;
        REQUIRE( ( role != 2 || cabin != nullptr ) );
        std::vector<bool> visible;
        for( int x = -10; x <= 10; ++x ) {
            for( int y = -10; y <= 10; ++y ) {
                const auto p = eye + point( x, y );
                visible.push_back( role == 2 ? here.sees( eye, p, 20 ) : sky.seen_cache[p.x()][p.y()] > .1f );
                visible.push_back( role == 2 ? here.sees( eye, p + tripoint::below, 20 ) :
                                   ground.seen_cache[p.x()][p.y()] > .1f );
            }
        }
        CHECK( std::count( visible.begin(), visible.end(), true ) > 40 );
        if( !previous_view.empty() ) {
            CHECK( ( previous_view == visible ) );
        }
        previous_view = std::move( visible );
    }
    CHECK_FALSE( aircraft_sight::at( here, rider.pos_bub( here ) ) );
    REQUIRE( ground_vehicle_pose( *car ).x >= from.x + 1.25 );
    CHECK( car->get_driver( here ) == &rider );
    if( rail ) {
        CHECK( ground_vehicle_pose( *car ).heading == Approx( from.heading ) );
        CHECK( ground_vehicle_pose( *car ).y == Approx( from.y ) );
    }
    cmd.movement = {};
    cmd.movement.brake = true;
    for( int i = 0; i < 60 && vehicle_in_motion( *car ); ++i ) {
        tick();
    }
    REQUIRE_FALSE( vehicle_in_motion( *car ) );
    if( type == "2seater2" || type == "motorized_draisine_2seats" || type == "boat_motor_single" ) {
        int front = 0;
        for( const auto &part : car->get_all_parts() ) {
            front = std::max( front, part.pos_bub( here ).x() );
        }
        const int z = rider.posz();
        for( int y = 55; y <= 75; ++y ) {
            // A free-standing wall on z=1 will collapse on the next physics tick.
            here.ter_set( tripoint_bub_ms( front + 2, y, 0 ), ter_id( "t_concrete_wall" ) );
            if( flight ) {
                here.ter_set( tripoint_bub_ms( front + 2, y, z ), ter_id( "t_concrete_wall" ) );
            }
        }
        cmd.movement = {};
        cmd.movement.y = -1;
        const double before = ground_vehicle_pose( *car ).x;
        tick();
        for( int n = 0; n < 100 && vehicle_in_motion( *car ); ++n ) {
            tick();
        }
        const double contact = ground_vehicle_pose( *car ).x;
        CAPTURE( before, contact, car->velocity, front, z );
        REQUIRE_FALSE( vehicle_in_motion( *car ) );
        REQUIRE( contact > before );
        REQUIRE( contact < before + 2.0 );
        REQUIRE( car->get_driver( here ) == &rider );
        cmd.movement.y = 1;
        for( int n = 0; n < 65 && ground_vehicle_pose( *car ).x > contact - 0.5; ++n ) {
            tick();
        }
        REQUIRE( ground_vehicle_pose( *car ).x <= contact - 0.5 );
        cmd.movement = {};
        cmd.movement.brake = true;
        for( int n = 0; n < 60 && vehicle_in_motion( *car ); ++n ) {
            tick();
        }
        REQUIRE_FALSE( vehicle_in_motion( *car ) );
        for( int y = 55; y <= 75; ++y ) {
            here.ter_set( tripoint_bub_ms( front + 2, y, 0 ), terrain );
            if( flight ) {
                here.ter_set( tripoint_bub_ms( front + 2, y, z ), ter_id( "t_open_air" ) );
            }
        }
    }
    if( tandem ) {
        REQUIRE( other.in_vehicle );
        CHECK( passenger_seat( *car, other ) == second_seat );
        CHECK( other.posz() == rider.posz() );
    }
    if( rail ) {
        // At a fork both directions are diagonal. Keep a fractional turn,
        // and don't re-snap the heading when an axle crosses into the curve.
        for( const auto &p : here.points_in_radius( start, 21, 0 ) ) {
            here.ter_set( p, ter_id( "t_railroad_track_d" ) );
        }
        cmd.movement = {};
        cmd.movement.x = 1;
        cmd.movement.y = -1;
        for( int i = 0; i < 100 && ground_vehicle_pose( *car ).heading == 0; ++i ) {
            tick();
        }
        const auto curve = ground_vehicle_pose( *car );
        REQUIRE( curve.heading > 0.0 );
        REQUIRE( curve.heading < 45.0 );
        for( int i = 0; i < 100 && ground_vehicle_pose( *car ).heading < 45.0; ++i ) {
            tick();
        }
        CHECK( ground_vehicle_pose( *car ).heading == Approx( 45.0 ) );
        CHECK( ground_vehicle_pose( *car ).y > curve.y );
        CHECK( passenger_seat( *car, rider ) == seat );
    }
    if( !rail ) {
        cmd.movement = {};
        cmd.movement.x = -1;
        tick();
        const auto turned = ground_vehicle_pose( *car ).heading;
        CHECK( turned < from.heading );
        CHECK( turned > from.heading - 5.0 );
    }
    if( flight ) {
        REQUIRE( car->is_flying_in_air() );
        REQUIRE( car->is_rotorcraft( here ) );
        REQUIRE_FALSE( car->is_falling );
        for( const auto &p : car->get_points( true ) ) {
            REQUIRE( p.z() == rider.posz() );
        }
        if( tandem ) {
            // A damaged frame prevents another takeoff but never traps a crew in midair.
            car->set_flyable( false );
            REQUIRE_FALSE( control( driving_action::ascend ) );
        }
        REQUIRE( control( driving_action::descend ) );
        CHECK_FALSE( car->is_flying_in_air() );
        CHECK( rider.posz() == 0 );
        CHECK( other.posz() == 0 );
        if( tandem ) {
            CHECK_FALSE( control( driving_action::ascend ) );
            CHECK( passenger_seat( *car, other ) == second_seat );
        }
        CHECK( passenger_seat( *car, rider ) == seat );
    }
}

TEST_CASE( "remote_aircraft_changes_level_without_moving_host", "[realtime_transport][remote_flight]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    map &primary = get_map();
    auto &host = get_avatar();
    host.setpos( primary, tripoint_bub_ms( 64, 64, 0 ) );
    const auto host_pos = host.pos_abs();
    const auto base = primary.get_abs_sub();
    const auto far = host_pos + point( 165, 0 );
    auto lower = region_for( primary, far );
    auto upper = region_for( primary, far + tripoint::above );
    REQUIRE( lower );
    REQUIRE( upper );
    for( map *area : { lower.get(), upper.get() } ) {
        clear_vehicles( area );
        const int z = area->get_abs_sub().z();
        const auto center = area->get_bub( tripoint_abs_ms( far.xy(), z ) );
        for( const auto &pt : area->points_in_radius( center, 12, 0 ) ) {
            area->ter_set( pt, ter_id( z ? "t_open_air" : "t_pavement" ) );
            area->furn_set( pt, furn_id( "f_null" ) );
            area->clear_fields( pt );
        }
    }
    vehicle *heli = lower->add_vehicle( vproto_id( "2seater2" ), lower->get_bub( far ),
                                      0_degrees, 100, 0, false );
    REQUIRE( heli );
    heli->set_flyable( true );
    heli->engine_on = true;
    heli->is_locked = false;
    for( int e : heli->engines ) {
        heli->part( e ).enabled = true;
    }
    refresh_region( *lower );
    const auto controls = heli->get_avail_parts( "CONTROLS" );
    REQUIRE( controls.begin() != controls.end() );
    const auto station = ( *controls.begin() ).pos_bub( *lower );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81279 ) );
    guest.add_proficiency( proficiency_id( "prof_helicopter_pilot" ) );
    guest.setpos( *lower, station );
    const player_id endpoint{ 2 };
    native_player_simulation sim( *g, primary, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    sim.set_2d_vehicle_controls( true );
    REQUIRE( sim.attach_guest( endpoint, guest, 0 ) );
    const on_out_of_scope cleanup( [&] {
        auto &area = heli->pos_abs().z() ? *upper : *lower;
        refresh_region( area );
        if( guest.in_vehicle ) {
            area.unboard_passenger( guest, guest.pos_bub( area ) );
        }
        sim.detach_guest( endpoint );
        area.destroy_vehicle( heli );
    } );
    {
        const swap_map context( *lower );
        lower->board_vehicle( station, &guest );
        REQUIRE( guest.in_vehicle );
        REQUIRE( interact_with_vehicle_controls( guest, *lower, guest.pos_abs() ) );
        REQUIRE( change_altitude( guest, *lower, *heli, 1 ) );
    }
    REQUIRE( guest.posz() == 1 );
    REQUIRE( heli->is_flying_in_air() );
    REQUIRE( host.pos_abs() == host_pos );
    REQUIRE( primary.get_abs_sub() == base );
    player_command cmd;
    cmd.movement.y = -1;
    cmd.sequence = 1;
    const auto from = ground_vehicle_pose( *heli );
    sim.step( 50ms, { { endpoint, cmd } } );
    CHECK( ground_vehicle_pose( *heli ).x > from.x );
    cmd.movement = {};
    cmd.movement.brake = true;
    for( int n = 0; n < 20 && vehicle_in_motion( *heli ); ++n ) {
        ++cmd.sequence;
        sim.step( 50ms, { { endpoint, cmd } } );
    }
    {
        map &area = sim.guest_map( endpoint );
        const swap_map context( area );
        REQUIRE( driven_vehicle( area, guest ) == heli );
        REQUIRE( heli->is_flying_in_air() );
        REQUIRE( heli->is_rotorcraft( area ) );
        for( const auto &p : heli->get_points( true ) ) {
            REQUIRE( p.z() == 1 );
        }
        REQUIRE( change_altitude( guest, area, *heli, -1 ) );
    }
    CHECK( guest.posz() == 0 );
    CHECK( host.pos_abs() == host_pos );
    CHECK( primary.get_abs_sub() == base );
}

TEST_CASE( "diagonal_canoe_keeps_paddle_power_and_dashboard_after_releasing_controls",
           "[realtime_boats][canoe_retake]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    const int role = GENERATE( 0, 1, 2 );
    CAPTURE( role );
    clear_map();
    clear_avatar();
    clear_npcs();
    map &here = get_map();
    avatar &host = get_avatar();
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81276 ) );
    const tripoint_bub_ms start( 65, 65, 0 );
    for( const auto &p : here.points_in_radius( start, 30, 0 ) ) {
        here.ter_set( p, ter_id( "t_water_dp" ) );
        here.furn_set( p, furn_id( "f_null" ) );
    }
    // Keep the observer and dry tile outside the swept turning circle.
    const auto away = start + tripoint( 18, 18, 0 );
    here.ter_set( away, ter_id( "t_pavement" ) );
    const int steering = GENERATE( 0, -1, 1 );
    const std::string hull = GENERATE( "canoe", "kayak", "raft" );
    CAPTURE( steering, hull );
    vehicle *boat = here.add_vehicle( vproto_id( hull ), start,
                                     steering ? 0_degrees : 45_degrees, 0, 0, false );
    REQUIRE( boat );
    boat->is_locked = false;
    here.rebuild_vehicle_level_caches();
    const auto controls = boat->get_avail_parts( "CONTROLS" );
    REQUIRE( controls.begin() != controls.end() );
    const auto seat_tile = ( *controls.begin() ).pos_bub( here );
    const bool tandem = role && hull == "canoe" && !steering;
    const auto other_tile = tandem ? seat_tile + point::south_east : away;
    host.setpos( here, role == 2 ? other_tile : seat_tile );
    guest.setpos( here, role == 2 ? seat_tile : other_tile );
    auto &rider = role == 2 ? guest : host;
    auto &other = role == 2 ? host : guest;
    const player_id id = role == 2 ? player_id{ 2 } : player_id{ 1 };
    const on_out_of_scope cleanup( [&] { here.destroy_vehicle( boat ); } );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    sim.set_2d_vehicle_controls( true );
    if( role ) {
        REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    }
    const on_out_of_scope leave( [&] {
        if( rider.in_vehicle ) {
            here.unboard_passenger( rider, rider.pos_bub( here ) );
        }
        if( tandem && other.in_vehicle ) {
            here.unboard_passenger( other, other.pos_bub( here ) );
        }
        if( role ) {
            sim.detach_guest( player_id{ 2 } );
        }
    } );
    here.board_vehicle( seat_tile, &rider );
    if( tandem ) {
        here.board_vehicle( other_tile, &other );
        REQUIRE( other.in_vehicle );
    }
    const int seat = passenger_seat( *boat, rider );
    REQUIRE( seat >= 0 );
    fp3d_multiplayer::vehicle_session server;
    const auto dashboard = [&]( bool driving ) {
        return transport_dashboard( server, rider, here, *boat, driving );
    };
    const auto toggle = [&]( bool driving ) {
        if( role == 2 ) {
            const auto view = dashboard( driving );
            REQUIRE( server.execute( rider, here, view.vehicle_id, view.revision, -1 ) );
        } else {
            const fp3d_interaction::vehicle_panel_target panel( rider, here, rider.pos_bub( here ), true );
            REQUIRE( panel.resolve( rider, here ) == boat );
            if( driving ) {
                REQUIRE( panel.stop_driving( rider, here ) );
            } else {
                REQUIRE( panel.apply_driving_action( rider, here, fp3d_interaction::driving_action::take_control ) );
            }
        }
        REQUIRE( rider.controlling_vehicle != driving );
        REQUIRE( passenger_seat( *boat, rider ) == seat );
    };
    toggle( false );
    player_command cmd;
    const auto tick = [&]( int y ) {
        cmd.movement.y = y;
        ++cmd.sequence;
        sim.step( 50ms, { { id, cmd } } );
    };
    const itype_id muscle( "muscle" );
    SECTION( "the helm cannot pin the boat against a parallel bank" ) {
        if( steering ) {
            int edge = start.y();
            for( const auto &part : boat->get_all_parts() ) {
                edge = std::max( edge, part.pos_bub( here ).y() );
            }
            for( int x = start.x() - 10; x < start.x() + 15; ++x ) {
                here.ter_set( tripoint_bub_ms( x, edge + 1, 0 ), ter_id( "t_pavement" ) );
            }
            const auto before = ground_vehicle_pose( *boat );
            cmd.movement.x = steering;
            for( int i = 0; i < 100 && ground_vehicle_pose( *boat ).x < before.x + 2; ++i ) {
                tick( -1 );
            }
            CHECK( ground_vehicle_pose( *boat ).x >= before.x + 2 );
            CHECK( boat->get_driver( here ) == &rider );
            for( const auto &part : boat->get_all_parts() ) {
                CHECK( part.pos_bub( here ).y() <= edge );
            }
        }
        return;
    }
    SECTION( "sustained steering keeps propulsion through two revolutions" ) {
        if( steering ) {
            cmd.movement.x = steering;
            const auto start = ground_vehicle_pose( *boat );
            for( int i = 0; i < 10; ++i ) {
                tick( 0 );
            }
            const auto pivot = ground_vehicle_pose( *boat );
            CHECK( steering * std::remainder( pivot.heading - start.heading, 360.0 ) > 10 );
            CHECK( pivot.x == Approx( start.x ) );
            CHECK( pivot.y == Approx( start.y ) );
            double travelled = 0;
            double prior = pivot.heading;
            for( int i = 0; i < 2000 && travelled < 720; ++i ) {
                tick( -1 );
                const auto pose = ground_vehicle_pose( *boat );
                CAPTURE( i, pose.heading, pose.x, pose.y, pose.speed, boat->engine_on, rider.in_vehicle );
                REQUIRE( boat->get_driver( here ) == &rider );
                REQUIRE( pose.speed > 0 );
                travelled += steering * std::remainder( pose.heading - prior, 360.0 );
                prior = pose.heading;
            }
            CHECK( travelled >= 720 );
        }
        return;
    }
    SECTION( "release and retake" ) {
        if( steering ) {
            // Start straight, turn under power, then continue on the new heading.
            const auto from = boat->pos_abs();
            for( int i = 0; i < 100 && boat->pos_abs().x() < from.x() + 2; ++i ) {
                tick( -1 );
            }
            REQUIRE( boat->pos_abs().x() >= from.x() + 2 );
            cmd.movement.x = steering;
            for( int i = 0; i < 120 && ground_vehicle_pose( *boat ).heading * steering < 43; ++i ) {
                tick( -1 );
                REQUIRE( boat->fuel_left( here, muscle ) > 0 );
                REQUIRE( boat->engine_on );
            }
            REQUIRE( ground_vehicle_pose( *boat ).heading * steering >= 43 );
            cmd.movement.x = 0;
        } else {
            // Two adjacent mounts periodically round to the same cell at 45 degrees.
            bool shared = false;
            for( int i = 0; i < 100 && !shared; ++i ) {
                tick( -1 );
                const auto vp = here.veh_at( rider.pos_bub( here ) );
                shared = vp && vp->mount_pos() != boat->part( seat ).mount;
            }
            REQUIRE( shared );
        }
        REQUIRE( boat->get_driver( here ) == &rider );
        CHECK( boat->fuel_left( here, muscle ) > 0 );
        boat->idle( here, true, true );
        CHECK( boat->engine_on );
        const bool stopped = GENERATE( false, true );
        CAPTURE( stopped );
        if( stopped ) {
            boat->stop( here );
        } else {
            REQUIRE( change_cruise( rider, here, *boat, cruise_change::increase ) );
        }
        toggle( true );
        CHECK_FALSE( boat->realtime_cruise_controls );
        CHECK( boat->fuel_left( here, muscle ) == 0 );
        for( int i = 0; i < 60; ++i ) {
            tick( 0 );
        }
        REQUIRE_FALSE( rider.controlling_vehicle );
        REQUIRE( rider.in_vehicle );
        if( tandem ) {
            REQUIRE( other.in_vehicle );
            CHECK_FALSE( fp3d_input::vehicle_controls_at( other, here ) );
            CHECK_FALSE( interact_with_vehicle_controls( other, here, other.pos_abs() ) );
            CHECK_FALSE( other.controlling_vehicle );
        }
        if( stopped && !steering ) {
            const auto vp = here.veh_at( rider.pos_bub( here ) );
            REQUIRE( vp );
            REQUIRE( vp->mount_pos() != boat->part( seat ).mount );
        }
        toggle( false );
        const auto from = boat->pos_abs();
        for( int i = 0; i < 400 && boat->pos_abs().x() < from.x() + 12; ++i ) {
            tick( -1 );
            REQUIRE( boat->get_driver( here ) == &rider );
            REQUIRE( boat->fuel_left( here, muscle ) > 0 );
        }
        CHECK( boat->engine_on );
        CHECK( boat->pos_abs().x() >= from.x() + 12 );
        if( tandem ) {
            REQUIRE( passenger_seat( *boat, other ) >= 0 );
            CHECK( passenger_vehicle( here, other ) == boat );
            CHECK( square_dist( other.pos_abs(), rider.pos_abs() ) <= 2 );
            CHECK( host.pos_bub( here ).x() >= HALF_MAPSIZE_X );
            CHECK( host.pos_bub( here ).x() < HALF_MAPSIZE_X + SEEX );
            CHECK( host.pos_bub( here ).y() >= HALF_MAPSIZE_Y );
            CHECK( host.pos_bub( here ).y() < HALF_MAPSIZE_Y + SEEY );
        }
        if( role == 2 ) {
            dashboard( true );
        }
    }
}

TEST_CASE( "realtime_hulls_move_continuously_and_back_away_from_bridges", "[realtime_boats]" )
{
    using namespace std::chrono_literals;
    const std::string type = GENERATE( "canoe", "kayak", "kayak_racing", "raft", "inflatable_boat",
                                      "wood_rowboat_double", "boat_motor_single", "cabin_cruiser_wood", "DUKW" );
    CAPTURE( type );
    clear_map();
    clear_avatar();
    clear_npcs();
    map &here = get_map();
    avatar &pilot = get_avatar();
    const tripoint_bub_ms center( 65, 65, 0 );
    for( const auto &p : here.points_in_radius( center, 18, 0 ) ) {
        here.ter_set( p, ter_id( "t_water_dp" ) );
        here.furn_set( p, furn_id( "f_null" ) );
    }
    auto *boat = here.add_vehicle( vproto_id( type ), center, 0_degrees, 100, 0, false );
    REQUIRE( boat );
    const on_out_of_scope cleanup( [&] {
        if( pilot.in_vehicle ) {
            here.unboard_passenger( pilot, pilot.pos_bub( here ) );
        }
        here.destroy_vehicle( boat );
    } );
    here.rebuild_vehicle_level_caches();
    boat->check_falling_or_floating();
    REQUIRE( boat->is_watercraft() );
    REQUIRE( boat->can_float( here ) );
    int bow = center.x();
    for( const auto &p : boat->get_points() ) {
        bow = std::max( bow, here.get_bub( p ).x() );
    }
    for( int y = 50; y <= 80; ++y ) {
        here.ter_set( tripoint_bub_ms( bow + 2, y, 0 ), ter_id( "t_concrete_wall" ) );
    }
    auto controls = boat->get_avail_parts( "CONTROLS" );
    REQUIRE( controls.begin() != controls.end() );
    const auto seat = boat->bub_part_pos( here, ( *controls.begin() ).part_index() );
    pilot.setpos( here, seat );
    here.board_vehicle( seat, &pilot );
    REQUIRE( pilot.in_vehicle );
    pilot.controlling_vehicle = true;
    boat->engine_on = true;
    boat->is_locked = false;
    for( int engine : boat->engines ) {
        boat->part( engine ).enabled = true;
    }
    const auto start = realtime::ground_vehicle_pose( *boat );
    realtime::movement_intent input;
    input.y = -1;
    for( int i = 0; i < 150; ++i ) {
        REQUIRE( realtime::step_vehicle( pilot, here, *boat, input, 20ms ) );
        if( boat->velocity == 0 && i > 10 ) {
            break;
        }
    }
    REQUIRE( boat->realtime_pose );
    const double stopped = boat->realtime_pose->x;
    REQUIRE( boat->velocity == 0 );
    REQUIRE( boat->pos_abs().x() == static_cast<int>( std::floor( start.x + 1.05 ) ) );
    CHECK( stopped > start.x + 0.05 );
    CHECK( stopped <= start.x + 1.00001 );
    // Simulate a saved hull projected slightly into the side of the bridge.
    boat->realtime_pose->x = start.x + 1.05;
    boat->realtime_pose->speed = 0;
    boat->velocity = 0;
    input.y = 1;
    for( int i = 0; i < 100; ++i ) {
        REQUIRE( realtime::step_vehicle( pilot, here, *boat, input, 20ms ) );
    }
    CHECK( boat->realtime_pose->x < start.x + 1.0 );
}

TEST_CASE( "realtime_driver_keeps_a_stable_view_of_creatures", "[vehicle_sprite]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    const int role = GENERATE( 0, 1, 2 );
    const std::string type = GENERATE( "car", "rv", "armored_car" );
    CAPTURE( role, type );
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81276 ) );
    avatar &rider = role == 2 ? guest : host;
    const tripoint_bub_ms tile( 65, 65, 0 );
    vehicle *car = here.add_vehicle( vproto_id( type ), tile, 30_degrees, 100, 0, false );
    REQUIRE( car );
    const on_out_of_scope remove( [&] { here.destroy_vehicle( car ); } );
    car->is_locked = false;
    car->engine_on = true;
    for( const vpart_reference &vp : car->get_avail_parts( "OPENABLE" ) ) {
        if( vp.part().open ) {
            car->close( here, vp.part_index() );
        }
    }
    here.rebuild_vehicle_level_caches();
    const auto controls = car->get_avail_parts( "CONTROLS" );
    REQUIRE( controls.begin() != controls.end() );
    const auto station = ( *controls.begin() ).pos_bub( here );
    host.setpos( here, tile + point( -6, 6 ) );
    guest.setpos( here, tile + point( -6, 7 ) );
    rider.setpos( here, station );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    sim.set_2d_vehicle_controls( true );
    if( role ) {
        REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    }
    const on_out_of_scope leave( [&] {
        if( rider.in_vehicle ) {
            here.unboard_passenger( rider, rider.pos_bub( here ) );
        }
        if( role ) {
            sim.detach_guest( player_id{ 2 } );
        }
    } );
    here.board_vehicle( station, &rider );
    REQUIRE( rider.in_vehicle );
    rider.controlling_vehicle = true;
    car->velocity = 4500;
    car->realtime_pose = ground_vehicle_pose( *car );
    car->realtime_pose->speed = car->velocity;
    auto &mon = spawn_test_monster( "mon_zombie", tile + point( 12, 0 ), false );
    mon.set_realtime_entity_id( 7319 );
    rider.recalc_sight_limits();
    const auto has_sprite = []( const fp3d_snapshot::scene_snapshot &scene ) {
        return std::any_of( scene.sprites.begin(), scene.sprites.end(), []( const auto &img ) {
            return img.creature_entity_id == 7319;
        } );
    };
    fp3d_multiplayer::peer_view client;
    fp3d_multiplayer::creature_frame previous_frame;
    const auto published = [&]( int tick ) {
        if( role == 2 ) {
            using namespace fp3d_multiplayer;
            // Simulate the reliable map lagging behind a moving rider. No terrain
            // has arrived at the actor position, even when the actor is in sight.
            peer_pose self;
            self.flags = tick % 2 ? peer_pose::passenger : peer_pose::driving;
            self.x = rider.pos_abs().x() + rider.realtime_tile_position()[0];
            self.y = rider.pos_abs().y() + rider.realtime_tile_position()[1];
            client.terrain.vehicle_tick = tick;
            auto frame = creature_frame::capture( rider, tick + 1 );
            REQUIRE( client.apply_creatures( frame.encode( previous_frame ) ) );
            previous_frame = std::move( frame );
            const bool drawn = has_sprite( capture_peer_scene( client, { self }, tick % 2 != 0 ) );
            if( drawn && !client.creatures.at( 7319 ).actor_only ) {
                client.terrain.vehicle_tick = client.creature_tick;
                CHECK_FALSE( has_sprite( capture_peer_scene( client, { self }, false ) ) );
            }
            return drawn;
        }
        fp3d_snapshot::prepare_view( rider, here );
        return has_sprite( fp3d_snapshot::capture_camera( rider, here, 0, 0, tick % 2 != 0 ) );
    };
    std::vector<bool> previous;
    int changed = 0;
    const auto start = ground_vehicle_pose( *car );
    for( int frame = 0; frame < 10; ++frame ) {
        REQUIRE( step_vehicle( rider, here, *car, {}, 50ms ) );
        here.build_map_cache( host.posz() );
        const auto eye = rider.pos_bub( here );
        const auto offset = rider.realtime_tile_position();
        if( type != "car" ) {
            mon.setpos( here, eye + point( 12, 6 ) );
            mon.set_realtime_tile_position( offset[0], offset[1] );
            CHECK( published( frame + 1 ) );
            CHECK_FALSE( cabin_sight::at( here, &rider ) );
        }
        const cabin_sight cabin( here, rider );
        // Same bearing and range relative to a translating cabin, sampled all around the car.
        std::vector<bool> seen;
        for( int x = -12; x <= 12; ++x ) {
            for( int y = -12; y <= 12; ++y ) {
                if( std::max( std::abs( x ), std::abs( y ) ) != 12 ) {
                    continue;
                }
                mon.setpos( here, eye + point( x, y ) );
                mon.set_realtime_tile_position( offset[0], offset[1] );
                seen.push_back( rider.Creature::sees( here, mon, true ) );
                if( !previous.empty() && seen.back() != previous[seen.size() - 1] ) {
                    ++changed;
                }
            }
        }
        REQUIRE( std::count( seen.begin(), seen.end(), true ) > 0 );
        previous = std::move( seen );
    }
    CHECK( ground_vehicle_pose( *car ).x > start.x + 4.0 );
    CHECK( changed == 0 );
    if( type == "armored_car" ) {
        // Looking back through the opaque rear door at mount (-3, 1), rotated 30 degrees.
        int door = -1;
        for( const vpart_reference &vp : car->get_avail_parts( "OPENABLE" ) ) {
            if( vp.part().mount.raw() == point( -3, 1 ) ) {
                door = vp.part_index();
                break;
            }
        }
        REQUIRE( door >= 0 );
        const auto eye = rider.pos_bub( here );
        mon.setpos( here, eye + point( -12, -2 ) );
        CHECK_FALSE( published( 11 ) );
        car->open( here, door );
        here.build_map_cache( rider.posz() );
        CHECK( published( 12 ) );
        const auto wall = eye + point( -6, -1 );
        here.ter_set( wall, ter_id( "t_wall" ) );
        here.build_map_cache( rider.posz() );
        CHECK_FALSE( published( 13 ) );
        here.ter_set( wall, ter_id( "t_grass" ) );
        here.build_map_cache( rider.posz() );
        CHECK( published( 14 ) );
        const field_type_id smoke( "fd_smoke" );
        REQUIRE( here.add_field( wall, smoke, 3 ) );
        here.build_map_cache( rider.posz() );
        CHECK_FALSE( published( 15 ) );
        here.remove_field( wall, smoke );
        here.build_map_cache( rider.posz() );
        CHECK( published( 16 ) );
        car->close( here, door );
        here.build_map_cache( rider.posz() );
        CHECK_FALSE( published( 17 ) );
    }
}

TEST_CASE( "realtime_rv_survives_a_parking_impact_and_can_reverse", "[realtime_boats][realtime_vehicle]" )
{
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    map &here = get_map();
    avatar &driver = get_avatar();
    const tripoint_bub_ms center( 65, 65, 0 );
    for( const auto &p : here.points_in_radius( center, 16, 0 ) ) {
        here.ter_set( p, ter_id( "t_pavement" ) );
        here.furn_set( p, furn_id( "f_null" ) );
    }
    auto *rv = here.add_vehicle( vproto_id( "rv" ), center, 0_degrees, 100, 0, false );
    REQUIRE( rv );
    const on_out_of_scope cleanup( [&] {
        if( driver.in_vehicle ) {
            here.unboard_passenger( driver, driver.pos_bub( here ) );
        }
        here.destroy_vehicle( rv );
    } );
    here.rebuild_vehicle_level_caches();
    int front = center.x();
    for( const auto &p : rv->get_points() ) {
        front = std::max( front, here.get_bub( p ).x() );
    }
    for( int y = 50; y <= 80; ++y ) {
        here.ter_set( tripoint_bub_ms( front + 1, y, 0 ), ter_id( "t_concrete_wall" ) );
    }
    auto controls = rv->get_avail_parts( "CONTROLS" );
    REQUIRE( controls.begin() != controls.end() );
    here.board_vehicle( ( *controls.begin() ).pos_bub( here ), &driver );
    REQUIRE( driver.in_vehicle );
    driver.controlling_vehicle = true;
    rv->engine_on = true;
    rv->is_locked = false;
    for( int engine : rv->engines ) {
        rv->part( engine ).enabled = true;
    }
    const auto hp = [&] {
        int sum = 0;
        for( const vpart_reference &part : rv->get_all_parts() ) {
            sum += part.part().hp();
        }
        return sum;
    };
    SECTION( "one clipped wheel leaves traction on the remaining wheels" ) {
        realtime::native_player_simulation sim( *g, here, driver, get_creature_tracker(), get_weather(),
                                                get_timed_events(), get_scent(), realtime::player_id{ 1 }, 30 );
        sim.set_2d_vehicle_controls( true );
        rv->realtime_pose = realtime::ground_vehicle_pose( *rv );
        REQUIRE( rv->wheelcache.size() > 1 );
        const auto wheel = rv->bub_part_pos( here, rv->wheelcache.front() );
        const float initial = here.vehicle_wheel_traction( *rv );
        here.ter_set( wheel, ter_id( "t_concrete_wall" ) );
        CHECK( here.vehicle_wheel_traction( *rv ) > 0 );
        CHECK( here.vehicle_wheel_traction( *rv ) < initial );
        return;
    }
    SECTION( "impact and reverse" ) {
        const int intact = hp();
        rv->velocity = 800;
        REQUIRE( realtime::step_vehicle( driver, here, *rv, {}, 50ms ) );
        REQUIRE( rv->velocity == 0 );
        const int after = hp();
        CHECK( after > intact * 95 / 100 );
        CHECK( rv->valid_wheel_config( here ) );
        realtime::movement_intent input;
        input.y = -1;
        for( int i = 0; i < 20; ++i ) {
            REQUIRE( realtime::step_vehicle( driver, here, *rv, input, 50ms ) );
        }
        CHECK( hp() == after );
        REQUIRE( rv->realtime_pose );
        rv->realtime_pose->x += 0.05;
        const double clipped = rv->realtime_pose->x;
        input.y = 1;
        for( int i = 0; i < 30; ++i ) {
            REQUIRE( realtime::step_vehicle( driver, here, *rv, input, 50ms ) );
        }
        CHECK( rv->realtime_pose->x < clipped - 0.05 );
        CHECK( hp() == after );
    }
}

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

    SECTION( "the driver wheel keeps the route and its speed limit on the first page" ) {
        using fp3d_interaction::driving_action;
        const override_option disabled( "FP3D_REALTIME_AUTO_ATTACK", "false" );
        car->realtime_entity_id = 419;
        fp3d_multiplayer::vehicle_session server;
        const auto verify = [&]( bool active, int limit ) {
            const auto first = active ? driving_action::stop_navigation : driving_action::navigate;
            veh_menu menu( *car, "" );
            driving_action selected = driving_action::none;
            REQUIRE( panel.build_device_menu( you, here, true, menu, selected ) );
            REQUIRE( menu.get_items_size() >= 3 );
            REQUIRE( menu.get_items()[2]._text == fp3d_quick_menu::auto_attack_entry().label );
            menu.submit( 0 );
            CHECK( selected == first );
            menu.submit( 1 );
            CHECK( selected == driving_action::speed_limit );
            const bool before = get_option<bool>( "FP3D_REALTIME_AUTO_ATTACK" );
            selected = driving_action::none;
            menu.submit( 2 );
            CHECK( selected == driving_action::none );
            CHECK( get_option<bool>( "FP3D_REALTIME_AUTO_ATTACK" ) != before );
            CHECK( car->player_in_control( here, you ) );
            const auto view = transport_dashboard( server, you, here, *car, true );
            CHECK( view.navigating == active );
            CHECK( view.autodrive_kmh == limit );
            for( const bool wheel : { true, false } ) {
                const auto items = view.device_choices( wheel );
                REQUIRE( items.size() >= 2 );
                REQUIRE( items[0].command );
                REQUIRE( items[1].command );
                CHECK( std::string( items[0].command ) == ( active ? "FP3D_STOP_AUTODRIVE" : "FP3D_AUTODRIVE" ) );
                CHECK( std::string( items[1].command ) == "FP3D_AUTODRIVE_SPEED" );
            }
        };
        on_out_of_scope stop( [&] {
            you.cancel_activity();
            you.remove_value( "fp3d_autodrive_kmh" );
        } );
        verify( false, realtime::autodrive_default_kmh );
        const auto from = car->pos_abs_omt();
        REQUIRE( realtime::begin_autodrive( here, you, { from + tripoint_rel_omt::east, from } ) );
        REQUIRE( realtime::set_autodrive_kmh( here, you, car->realtime_entity_id, 45 ) );
        verify( true, 45 );
        you.cancel_activity();
        verify( false, 45 );
    }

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
