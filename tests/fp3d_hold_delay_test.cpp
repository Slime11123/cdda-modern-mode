#include "fp3d_input.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include "cata_catch.h"
#include "cata_scope_helpers.h"
#include "fp3d_peer_vehicle.h"
#include "input.h"
#include "path_info.h"

TEST_CASE( "fp3d_modern_2d_interact_uses_the_current_binding_for_tap_and_hold", "[fp3d][input]" )
{
    const std::string command = "FP3D_INTERACT";
    restore_on_out_of_scope restore_manager( inp_mngr );
    const auto preferences = PATH_INFO::user_keybindings().get_unrelative_path();
    const bool existed = std::filesystem::exists( preferences );
    std::ifstream previous_file( preferences, std::ios::binary );
    const std::string previous( ( std::istreambuf_iterator<char>( previous_file ) ), {} );
    previous_file.close();
    on_out_of_scope restore( [&]() {
        if( existed ) {
            std::ofstream( preferences, std::ios::binary ) << previous;
        } else {
            std::filesystem::remove( preferences );
        }
    } );
    const auto profile = fp3d_input::mode::modern_2d;
    const input_event e( 'e', input_event_t::keyboard_code );
    const input_event rebound( 'j', input_event_t::keyboard_code );
    fp3d_input::gestures gesture;
    REQUIRE( gesture.event( e, true, 100, profile ) );
    REQUIRE( gesture.event( e, false, 120, profile ) );
    CHECK( gesture.poll( 120 ) == command );
    std::filesystem::create_directories( preferences.parent_path() );
    std::ofstream( preferences ) << R"([{"id":"FP3D_INTERACT","category":"MODERN_2D","version":3,
        "bindings":[{"input_method":"keyboard_code","key":"j"}]}])";
    inp_mngr = input_manager();
    inp_mngr.init();
    CHECK_FALSE( gesture.event( e, true, 200, profile ) );
    REQUIRE( gesture.event( rebound, true, 200, profile ) );
    CHECK( gesture.poll( 449 ).empty() );
    CHECK( gesture.poll( 450 ) == "FP3D_INTERACT_LONG" );
    REQUIRE( gesture.event( rebound, false, 470, profile ) );
    CHECK( gesture.poll( 470 ).empty() );
}

TEST_CASE( "fp3d_realtime_interaction_uses_the_release_timestamp_on_slow_frames",
           "[fp3d][input][realtime]" )
{
    const input_event key( 'e', input_event_t::keyboard_code );
    for( const auto profile : { fp3d_input::mode::first_person_3d, fp3d_input::mode::modern_2d } ) {
        fp3d_input::gestures input;
        input.set_hold_delay( 250 );
        for( const unsigned duration : { 249u, 250u, 500u } ) {
            REQUIRE( input.event( key, true, 1000, profile ) );
            const auto released = 1000 + duration;
            const auto held = input.poll( released );
            REQUIRE( input.event( key, false, released ) );
            const auto tap = input.poll( released );
            CHECK( held == ( duration >= 250 ? "FP3D_INTERACT_LONG" : "" ) );
            CHECK( tap == ( duration < 250 ? "FP3D_INTERACT" : "" ) );
            CHECK( input.poll( 2000 ).empty() );
        }
        // Movement keys can be released between the two E events in a
        // single slow frame. Releasing E after pressing Shift still ends the
        // original gesture, even when its modifiers changed.
        const input_event movement( 'w', input_event_t::keyboard_code );
        input_event shifted = key;
        shifted.modifiers.emplace( keymod_t::shift );
        for( const unsigned duration : { 249u, 250u } ) {
            REQUIRE( input.event( key, true, 1700, profile ) );
            CHECK( input.poll( 1800 ).empty() );
            CHECK_FALSE( input.event( movement, false, 1800, profile ) );
            REQUIRE( input.holding() );
            const auto released = 1700 + duration;
            CHECK( input.poll( released ) == ( duration == 250 ? "FP3D_INTERACT_LONG" : "" ) );
            REQUIRE( input.event( shifted, false, released, profile ) );
            CHECK( input.poll( released ) == ( duration == 249 ? "FP3D_INTERACT" : "" ) );
            CHECK_FALSE( input.holding() );
        }
        // A long press on a site with no actions leaves the world input
        // active. Its release must finish before capturing the next site.
        REQUIRE( input.event( key, true, 2100, profile ) );
        REQUIRE( input.poll( 2350 ) == "FP3D_INTERACT_LONG" );
        REQUIRE( input.event( key, false, 2400 ) );
        CHECK_FALSE( input.holding() );
        CHECK( input.poll( 2400 ).empty() );
        REQUIRE( input.event( key, true, 2401, profile ) );
        REQUIRE( input.event( key, false, 2440 ) );
        CHECK( input.poll( 2440 ) == "FP3D_INTERACT" );
        CHECK( input.poll( 2440 ).empty() );
        REQUIRE( input.event( key, true, 3000, profile ) );
        input.cancel();
        CHECK_FALSE( input.event( key, false, 3300 ) );
        CHECK( input.poll( 3300 ).empty() );
    }
}

TEST_CASE( "peer dashboard separates taking control and holding for devices",
           "[fp3d_vehicle_interact][nogame]" )
{
    using namespace std::chrono_literals;
    using fp3d_multiplayer::dashboard_interact_press;
    using fp3d_multiplayer::vehicle_dashboard;
    using result = dashboard_interact_press::result;
    dashboard_interact_press input;
    vehicle_dashboard dashboard;
    dashboard.vehicle_id = 58;
    dashboard.revision = 12;
    auto now = dashboard_interact_press::clock::time_point{};
    const auto poll = [&]( bool ready, bool press, bool held, bool release, int camera = 0 ) {
        return input.update( dashboard, camera, ready, press, held, release, now, 250ms );
    };

    SECTION( "a tap sends one control request on release, not on key down" ) {
        CHECK( poll( true, true, true, false ) == result::none );
        now += 100ms;
        CHECK( poll( true, false, false, true ) == result::control );
        CHECK( poll( true, false, false, true ) == result::none );
    }
    SECTION( "a hold has one local device menu and never sends a control request" ) {
        CHECK( poll( true, true, true, false ) == result::none );
        now += 249ms;
        CHECK( poll( true, true, true, false ) == result::none );
        now += 1ms;
        CHECK( poll( true, false, true, false ) == result::devices );
        now += 500ms;
        CHECK( poll( true, false, true, false ) == result::none );
        CHECK( poll( true, false, false, true ) == result::none );
        CHECK( poll( true, true, true, false ) == result::none );
        CHECK( poll( true, false, false, true ) == result::control );
    }
    SECTION( "a late release is still a hold without an extra control request" ) {
        CHECK( poll( true, true, true, false ) == result::none );
        now += 250ms;
        CHECK( poll( true, false, false, true ) == result::devices );
        CHECK( poll( true, false, false, true ) == result::none );
    }
    SECTION( "loss of input, station, or camera cancels the original press" ) {
        CHECK( poll( true, true, true, false ) == result::none );
        CHECK( poll( false, false, true, false ) == result::none );
        CHECK( poll( true, false, false, true ) == result::none );
        CHECK( poll( true, true, true, false ) == result::none );
        ++dashboard.revision;
        CHECK( poll( true, false, false, true ) == result::none );
        CHECK( poll( true, true, true, false ) == result::none );
        ++dashboard.vehicle_id;
        CHECK( poll( true, false, false, true ) == result::none );
        CHECK( poll( true, true, true, false ) == result::none );
        CHECK( poll( true, false, false, true, 1 ) == result::none );
        dashboard.vehicle_id = 0;
        CHECK( poll( true, true, true, false ) == result::none );
    }
}

TEST_CASE( "fp3d_hold_delay_changes_interaction_boundaries_while_preserving_attack_timing",
           "[fp3d][input]" )
{
    fp3d_input::gestures input;
    const input_event interact( 'e', input_event_t::keyboard_code );
    const input_event pickup( 'f', input_event_t::keyboard_code );
    const input_event attack( MouseInput::LeftButtonPressed, input_event_t::mouse );
    CHECK( input.hold_delay() == 250 );
    input.set_hold_delay( 150 );
    REQUIRE( input.event( interact, true, 100 ) );
    CHECK( input.poll( 249 ).empty() );
    CHECK( input.poll( 250 ) == "FP3D_INTERACT_LONG" );
    CHECK( input.poll( 251 ).empty() );
    REQUIRE( input.event( interact, false, 260 ) );
    CHECK( input.poll( 260 ).empty() );

    input.set_hold_delay( 750 );
    REQUIRE( input.event( pickup, true, 1000 ) );
    CHECK( input.poll( 1749 ).empty() );
    REQUIRE( input.event( pickup, false, 1749 ) );
    CHECK( input.poll( 1749 ) == "FP3D_PICKUP" );
    CHECK( input.poll( 1750 ).empty() );
    REQUIRE( input.event( pickup, true, 2000 ) );
    CHECK( input.poll( 2749 ).empty() );
    CHECK( input.poll( 2750 ) == "FP3D_PICKUP_LONG" );
    REQUIRE( input.event( pickup, false, 2800 ) );
    CHECK( input.poll( 2800 ).empty() );

    REQUIRE( input.event( interact, true, 3000 ) );
    input.set_hold_delay( 1000 );
    CHECK( input.poll( 5000 ).empty() );
    CHECK_FALSE( input.event( interact, false, 5000 ) );
    REQUIRE( input.event( attack, true, 6000 ) );
    CHECK( input.poll( 6000 ) == "FP3D_ATTACK" );
    CHECK( input.poll( 6249 ).empty() );
    CHECK( input.poll( 6250 ) == "FP3D_ATTACK" );
    REQUIRE( input.event( attack, false, 6300 ) );
    CHECK( input.poll( 7000 ).empty() );

    input.set_hold_delay( -1 );
    CHECK( input.hold_delay() == 100 );
    input.set_hold_delay( 99999 );
    CHECK( input.hold_delay() == 1000 );
    input.cancel();
    CHECK( input.hold_delay() == 1000 );
    REQUIRE( input.event( interact, true, 8000 ) );
    input.set_hold_delay( 1000 );
    CHECK( input.poll( 8999 ).empty() );
    CHECK( input.poll( 9000 ) == "FP3D_INTERACT_LONG" );
    input.cancel();
    REQUIRE( input.event( interact, true, std::numeric_limits<unsigned>::max() - 499 ) );
    CHECK( input.poll( 499 ).empty() );
    CHECK( input.poll( 500 ) == "FP3D_INTERACT_LONG" );
}
#endif
