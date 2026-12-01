#include "fp3d_input.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include "cata_catch.h"
#include "cata_scope_helpers.h"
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
