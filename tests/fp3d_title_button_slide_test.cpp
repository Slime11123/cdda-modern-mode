#include "cata_catch.h"
#include "fp3d_main_menu_buttons.h"

TEST_CASE( "title_buttons_slide_right_in_row_order", "[title_button_slide]" )
{
    using namespace fp3d_menu;

    CHECK( title_slide_x_offset( title_slide_remaining( 0, 0 ), 248 ) == -249 );
    CHECK( title_slide_x_offset( title_slide_remaining( 32, 1 ), 248 ) == -249 );
    CHECK( title_slide_remaining( 16, 0 ) < title_slide_remaining( 16, 1 ) );
    CHECK( title_slide_remaining( 80, 0 ) < title_slide_remaining( 80, 1 ) );
    CHECK( title_slide_remaining( 80, 1 ) < title_slide_remaining( 80, 2 ) );
    CHECK( title_slide_remaining( 240, 0 ) == 0 );
    CHECK( title_slide_remaining( 240, 8 ) > 0 );
    CHECK( title_slide_remaining( 496, 8 ) == 0 );

    int previous_x = -249;
    for( int ms = 1; ms <= 240; ++ms ) {
        const int x = title_slide_x_offset( title_slide_remaining( ms, 0 ), 248 );
        CHECK( x >= previous_x );
        CHECK( x <= 0 );
        previous_x = x;
    }
    CHECK( previous_x == 0 );
}

#if defined(TILES)
#include "fp3d_eos_lobby.h"
#include "fp3d_multiplayer.h"

TEST_CASE( "eos_lobby_validates_names_and_room_codes", "[eos_lobby]" )
{
    CHECK( fp3d_eos::normalize_name( "  Guest  " ) == "Guest" );
    CHECK( fp3d_eos::normalize_name( "   " ).empty() );
    CHECK( fp3d_eos::normalize_name( "test\tname" ).empty() );
    CHECK( fp3d_eos::normalize_code( "ab23-cd45wz" ) == "AB23CD45WZ" );
    CHECK( fp3d_eos::normalize_code( "A123CD45WZ" ).empty() );
    CHECK( fp3d_eos::normalize_code( "22222222222" ).empty() );
}


TEST_CASE( "multiplayer_requires_a_saved_name", "[direct_lobby]" )
{
    using fp3d_multiplayer::has_saved_name;
    CHECK_FALSE( has_saved_name( "", "" ) );
    CHECK_FALSE( has_saved_name( "", "Guest" ) );
    CHECK_FALSE( has_saved_name( "Guest", "" ) );
    CHECK_FALSE( has_saved_name( "Guest", "New Guest" ) );
    CHECK( has_saved_name( "Guest", "Guest" ) );
    CHECK( has_saved_name( "Guest", " Guest " ) );
}

TEST_CASE( "lan_discovery_reports_current_room_occupancy", "[direct_lobby][mp_room_count]" )
{
    fp3d_eos::lobby_view lobby;
    lobby.code = "27580";
    REQUIRE( fp3d_lan::discovery_response( lobby ).empty() );
    lobby.members.push_back( { "小镇", true, true } );
    CHECK( fp3d_lan::discovery_response( lobby ) == "CDDA-MODERN-LAN-3!27580\t[1/10] 小镇" );
    lobby.members.push_back( { "GuestQA" } );
    CHECK( fp3d_lan::discovery_response( lobby ) == "CDDA-MODERN-LAN-3!27580\t[2/10] 小镇" );
    lobby.members.resize( 4 );
    CHECK( fp3d_lan::discovery_response( lobby ) == "CDDA-MODERN-LAN-3!27580\t[4/10] 小镇" );
    lobby.members.pop_back();
    lobby.members.front().name.assign( 96, 'x' );
    CHECK( fp3d_lan::discovery_response( lobby ) == "CDDA-MODERN-LAN-3!27580\t[3/10] CDDA" );
    lobby.members.resize( 10 );
    CHECK( fp3d_lan::discovery_response( lobby ) == "CDDA-MODERN-LAN-3!27580\t[10/10] CDDA" );
    lobby.members.resize( 11 );
    CHECK( fp3d_lan::discovery_response( lobby ).empty() );
}

TEST_CASE( "direct_lobby_validates_ipv4_and_ports", "[direct_lobby]" )
{
    const auto local = fp3d_lan::parse_endpoint( "192.168.1.5" );
    REQUIRE( local );
    CHECK( local->port == fp3d_lan::default_port );
    const auto custom = fp3d_lan::parse_endpoint( "192.168.1.5:40000" );
    REQUIRE( custom );
    CHECK( custom->port == 40000 );
    CHECK_FALSE( fp3d_lan::parse_endpoint( "192.168.1.5:0" ) );
    CHECK_FALSE( fp3d_lan::parse_endpoint( "192.168.1.5:65536" ) );
    CHECK_FALSE( fp3d_lan::parse_endpoint( "192.168.1.256" ) );
    CHECK_FALSE( fp3d_lan::parse_endpoint( "example.test" ) );
    CHECK_FALSE( fp3d_lan::parse_endpoint( "0.0.0.0" ) );
    CHECK_FALSE( fp3d_lan::parse_endpoint( "224.0.0.1" ) );
}
#endif
