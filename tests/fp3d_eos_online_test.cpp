#include "cata_catch.h"

#include "fp3d_eos_directory.h"
#include "fp3d_eos_lobby.h"

TEST_CASE( "eos_directory_status_is_separate_from_room_membership", "[eos_lobby]" )
{
    using namespace fp3d_eos;
    for( const auto mode : { activity::online, activity::solo, activity::multiplayer } ) {
        const auto value = encode_status( " 测试:QA ", mode );
        const auto guest = decode_status( value, false );
        REQUIRE( guest );
        CHECK( guest->name == "测试:QA" );
        CHECK( guest->playing == mode );
        CHECK_FALSE( guest->self );
        CHECK( decode_status( value, true )->self );
    }
    CHECK_FALSE( decode_status( "X:Unknown", false ) );
    CHECK_FALSE( decode_status( "M:", false ) );
    CHECK_FALSE( decode_status( "O:Name\nOther", false ) );
    CHECK_FALSE( decode_status( "S:" + std::string( 97, 'A' ), false ) );
}

#if defined(TILES) && defined(_WIN64)
#include <chrono>
#include <cstdlib>
#include <string>
#include <thread>

// Explicit opt-in. A successful search alone misses TLS failures on the
// separate WebSocket used for room creation and membership changes.
TEST_CASE( "eos_live_create_publish_and_close", "[.eos_live]" )
{
    const char *opt_in = std::getenv( "CDDA_EOS_LIVE_TEST" );
    if( !opt_in || std::string( opt_in ) != "1" ) {
        return;
    }
    using namespace fp3d_eos;
    using namespace std::chrono_literals;
    const auto wait_for = []( auto ready ) {
        const auto until = std::chrono::steady_clock::now() + 20s;
        do {
            tick();
            if( ready() ) {
                return true;
            }
            std::this_thread::sleep_for( 16ms );
        } while( std::chrono::steady_clock::now() < until );
        return false;
    };
    struct cleanup {
        ~cleanup() {
            fp3d_eos::stop();
            fp3d_eos::close_directory();
        }
    } guard;
    open_directory( {} );
    CHECK( directory_requested() );
    REQUIRE( wait_for( [] { return view().status != connection::connecting; } ) );
    REQUIRE( view().status == connection::authenticated );
    REQUIRE( view().error == issue::none );
    REQUIRE( wait_for( [] {
        const auto &players = directory().players;
        return !players.empty() && players.front().self && !players.front().name.empty();
    } ) );
    const std::string temporary = directory().players.front().name;
    CHECK( view().code.empty() );
    CHECK( view().members.empty() );
    CHECK_FALSE( view().host );
    CHECK( directory().players.front().playing == activity::online );
    open_directory( {} );
    CHECK( directory().players.front().name == temporary );
    const auto visible = []( activity mode ) {
        const auto &players = directory().players;
        return !players.empty() && players.front().self && players.front().playing == mode &&
               players.front().name == "CDDA QA";
    };
    set_directory_name( "CDDA QA" );
    CHECK( temporary != "CDDA QA" );
    REQUIRE( wait_for( [&] { return visible( activity::online ); } ) );
    CHECK( view().members.empty() );
    open_directory( "CDDA QA" );
    CHECK( view().status == connection::authenticated );
    set_activity( activity::solo );
    REQUIRE( wait_for( [&] { return visible( activity::solo ); } ) );
    set_activity( activity::online );
    REQUIRE( wait_for( [&] { return visible( activity::online ); } ) );
    create( "CDDA QA" );
    REQUIRE( wait_for( [] { return !view().pending; } ) );
    REQUIRE( view().error == issue::none );
    REQUIRE( view().status == connection::connected );
    REQUIRE( view().host );
    REQUIRE( view().code.size() == 10 );
    REQUIRE( normalize_code( view().code ) == view().code );
    REQUIRE( view().members.size() == 1 );
    const auto self = view().members.front();
    CHECK( self.self );
    CHECK( self.host );
    CHECK( self.name == "CDDA QA" );
    CHECK_FALSE( self.connection_id.empty() );
    choose_save( "QA preview" );
    REQUIRE( wait_for( [] { return !view().pending; } ) );
    CHECK( view().save_label == "QA preview" );
    set_activity( activity::multiplayer );
    REQUIRE( wait_for( [&] { return visible( activity::multiplayer ); } ) );
    CHECK( view().members.front().connection_id == self.connection_id );
    leave();
    REQUIRE( wait_for( [] { return !view().pending; } ) );
    CHECK( view().error == issue::none );
    CHECK( view().code.empty() );
    CHECK( view().members.empty() );
    CHECK( view().session_id.empty() );
    set_activity( activity::online );
    REQUIRE( wait_for( [&] { return visible( activity::online ); } ) );
    set_directory_name( {} );
    REQUIRE( wait_for( [] { return directory().players.empty(); } ) );
}
#endif
