#include "cata_catch.h"

#include "fp3d_eos_directory.h"
#include "fp3d_eos_lobby.h"
#include "fp3d_room_link.h"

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
    CHECK( encode_status( "QA", activity::syncing ).empty() );
    CHECK_FALSE( decode_status( "X:Unknown", false ) );
    CHECK_FALSE( decode_status( "M:", false ) );
    CHECK_FALSE( decode_status( "O:Name\nOther", false ) );
    CHECK_FALSE( decode_status( "S:" + std::string( 97, 'A' ), false ) );
}

TEST_CASE( "eos_and_direct_motion_use_the_same_delivery_rules", "[eos_lobby][mp_hybrid]" )
{
    using namespace fp3d_net;
    using namespace std::chrono_literals;
    namespace transport = fp3d_net::motion_link;
    transport::link host, guest;
    const auto exchange = []( transport::link &from, transport::link &to, bool to_host ) {
        const auto now = transport::clock::now();
        std::string packet;
        transport::append( packet, from, fast_kind::pulse, 0, {}, now );
        transport::sent( from, fast_kind::pulse, packet.size(), now );
        REQUIRE( transport::valid( to, to_host, packet ) );
        transport::accept( to, packet, packet.size(), now );
        CHECK_FALSE( transport::valid( to, to_host, packet ) );
    };
    CHECK_FALSE( host.active() );
    exchange( host, guest, false );
    exchange( guest, host, true );
    exchange( host, guest, false );
    REQUIRE( host.active() );
    REQUIRE( guest.active() );
    const auto now = transport::clock::now();
    std::string input;
    const auto sample = encode_input( { 2, 1, -1, 0, 0, false, 0 } );
    transport::append( input, guest, fast_kind::input, 10, sample, now );
    transport::sent( guest, fast_kind::input, input.size(), now );
    CHECK_FALSE( transport::valid( host, false, input ) );
    REQUIRE( transport::valid( host, true, input ) );
    transport::accept( host, input, input.size(), now );
    CHECK_FALSE( transport::receive( host, true ) );
    const auto move = transport::receive( host, false );
    REQUIRE( move );
    CHECK( move->bytes == sample );
    CHECK( move->tick == 10 );
    CHECK_FALSE( transport::valid( host, true, input ) );
    std::string actors;
    transport::append( actors, host, fast_kind::actors, 10, std::string( fast_limit, 'x' ), now );
    CHECK( transport::valid( guest, false, actors ) );
    CHECK_FALSE( transport::valid( guest, false, actors + "x" ) );
    host.confirmed -= 2s;
    CHECK_FALSE( host.active() );
    CHECK( room_save_label( "地图\t世界\n" ) == "地图世界" );
    CHECK( room_save_label( std::string( 383, 'a' ) + "中" ) == std::string( 383, 'a' ) );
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
    choose_save( "QA\tpreview\n" );
    CHECK( view().save_label == "QApreview" );
    set_activity( activity::multiplayer );
    REQUIRE( wait_for( [&] { return visible( activity::multiplayer ); } ) );
    CHECK( view().members.front().connection_id == self.connection_id );
    leave();
    REQUIRE( wait_for( [] { return !view().pending; } ) );
    CHECK( view().error == issue::none );
    CHECK( view().code.empty() );
    CHECK( view().members.empty() );
    CHECK( view().session_id.empty() );
    CHECK( view().save_label.empty() );
    set_activity( activity::online );
    REQUIRE( wait_for( [&] { return visible( activity::online ); } ) );
    set_directory_name( {} );
    REQUIRE( wait_for( [] { return directory().players.empty(); } ) );
}
#endif
