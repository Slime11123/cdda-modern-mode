#include "cata_catch.h"

#include "fp3d_eos_directory.h"
#include "fp3d_eos_lobby.h"
#include "fp3d_eos_rooms.h"
#include "fp3d_eos_roster.h"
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

TEST_CASE( "eos_manual_refresh_blocks_repeated_requests_for_three_seconds", "[eos_lobby][mp_rooms]" )
{
    using namespace std::chrono_literals;
    fp3d_eos::room_browser list;
    const auto now = fp3d_eos::room_browser::clock::now();
    list.busy = true;
    CHECK_FALSE( list.request_refresh( now ) );
    list.busy = false;
    CHECK( list.request_refresh( now ) );
    CHECK( list.refresh_seconds( now ) == 3 );
    CHECK( list.refresh_seconds( now + 1s ) == 2 );
    CHECK_FALSE( list.request_refresh( now + 2999ms ) );
    CHECK( list.refresh_seconds( now + 2999ms ) == 1 );
    CHECK( list.refresh_seconds( now + 3s ) == 0 );
    CHECK( list.request_refresh( now + 3s ) );
}

TEST_CASE( "eos_public_directory_combines_full_pages_and_expires_old_names", "[eos_lobby]" )
{
    using namespace fp3d_eos;
    using namespace directory_pages;
    using namespace std::chrono_literals;
    const std::string home = std::string( prefix ) + "1";
    const std::string away = std::string( prefix ) + "2";
    CHECK( valid_page( home ) );
    CHECK_FALSE( valid_page( std::string( prefix ) + "01" ) );
    CHECK_FALSE( valid_page( away + "x" ) );
    CHECK_FALSE( valid_page( "cddamodernroomv1ABCDE23456" ) );

    std::vector<player_status> guests( 63, { std::string( 96, 'x' ), activity::multiplayer, false } );
    guests.push_back( { "old name", activity::online, true } );
    const auto full = pack( guests, encode_status( "同名:QA", activity::solo ) );
    const auto remote = unpack( full, 64 );
    REQUIRE( remote.size() == 64 );
    CHECK( remote.front().name == "同名:QA" );
    CHECK( remote.front().playing == activity::solo );
    CHECK_FALSE( remote.front().self );
    CHECK( remote.back().playing == activity::multiplayer );
    CHECK( unpack( full, 63 ).empty() );
    auto broken = full;
    broken.back() = "1\nX:invalid";
    CHECK( unpack( broken, 64 ).empty() );
    broken.back() = "1\nO:" + std::string( 97, 'y' );
    CHECK( unpack( broken, 64 ).empty() );

    cache pages;
    const auto now = cache::clock::now();
    directory_view view;
    pages.local = { { "同名:QA", activity::online, true }, { "Guest", activity::multiplayer, false } };
    pages.replace( { { home, remote }, { away, remote }, { away, remote } }, now );
    pages.merge( view, home, now );
    REQUIRE( view.players.size() == 66 );
    CHECK( view.players.front().self );
    CHECK( view.players.back().name == "同名:QA" );
    CHECK_FALSE( view.players.back().self );
    CHECK( view.players.back().playing == activity::solo );

    const auto renamed = pack( { { "Pending", activity::syncing, false } },
                               encode_status( "Renamed", activity::multiplayer ) );
    pages.replace( { { away, unpack( renamed, 1 ) } }, now + 10s );
    pages.merge( view, home, now + 20s );
    REQUIRE( view.players.size() == 3 );
    CHECK( view.players.back().name == "Renamed" );
    CHECK( view.players.back().playing == activity::multiplayer );
    pages.update_local( view, home, pages.local, now + 40s );
    CHECK( view.players.size() == 2 );
    pages.replace( { { away, remote } }, now + 41s );
    pages.replace( {}, now + 42s );
    pages.merge( view, home, now + 42s );
    CHECK( view.players.size() == 2 );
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

TEST_CASE( "slow_motion_recovers_per_peer_without_rejoining", "[mp_hybrid][eos_lobby]" )
{
    using namespace fp3d_net;
    namespace transport = fp3d_net::motion_link;
    transport::link slow, other;
    slow.confirmed = other.confirmed = transport::clock::now();
    slow.rtt = 509;
    other.rtt = 59;
    slow.echoed = 1;
    slow.update_route( 60, 1, 0 );
    ++slow.echoed;
    slow.update_route( 60, 1, 0 );
    REQUIRE( slow.send_motion() ); // polling a single heartbeat does not count twice
    slow.update_route( 60, 2, 0 );
    CHECK_FALSE( slow.send_motion() );
    CHECK( slow.active() );
    CHECK( other.send_motion() );
    traffic stats;
    transport::statistics( slow, stats );
    CHECK( stats.prefer_reliable );
    CHECK( stats.udp_rtt == 509 );
    // Selection affects outbound traffic only. The other end can recover first.
    slow.inbox.push_back( { fast_kind::players, 23, "pose" } );
    CHECK( transport::receive( slow, false ) );
    SECTION( "real-time probes recover" ) {
        slow.rtt = 70;
        slow.update_route( 60, 2, 0 );
    }
    SECTION( "both channels slow" ) {
        slow.update_route( 510, 3, 0 );
    }
    SECTION( "reliable heartbeat timeout" ) {
        slow.update_route( -1, 0, 0 );
    }
    SECTION( "bulk data in flight" ) {
        slow.update_route( 60, 2, 70000 );
    }
    CHECK( slow.send_motion() );
}

TEST_CASE( "eos_room_list_tracks_the_selected_room_by_code", "[eos_lobby][mp_rooms]" )
{
    using namespace fp3d_eos;
    CHECK( default_title( "  小明  " ) == "小明的游戏房间" );
    CHECK_FALSE( valid_password( "" ) );
    CHECK_FALSE( valid_password( "    " ) );
    CHECK_FALSE( valid_password( "one\ntwo" ) );
    CHECK( valid_password( "测试 123" ) );
    room_browser list;
    list.rooms = { { "AAAAAAAAAA", "相同名字", 2, 10, false },
        { "BBBBBBBBBB", "相同名字", 10, 10, true } };
    REQUIRE( list.find( "AAAAAAAAAA" ) );
    CHECK_FALSE( list.find( "AAAAAAAAAA" )->full() );
    CHECK( list.find( "BBBBBBBBBB" )->full() );
    list.rooms.erase( list.rooms.begin() );
    CHECK_FALSE( list.find( "AAAAAAAAAA" ) );
    CHECK( list.find( "BBBBBBBBBB" )->locked );
}

#if defined(TILES) && defined(_WIN64)
#include "fp3d_eos_password.h"

TEST_CASE( "eos_private_room_checks_both_peers_and_each_new_join", "[eos_lobby][mp_rooms]" )
{
    fp3d_eos::room_key host;
    fp3d_eos::room_key guest;
    REQUIRE( host.derive( "room", "房间 密码" ) );
    REQUIRE( guest.derive( "room", "房间 密码" ) );
    const auto proof = guest.proof( "room", "owner/A", "player/B" );
    CHECK( host.accepts( "room", "owner/A", "player/B", proof ) );
    CHECK_FALSE( host.accepts( "room", "owner/A", "player/B", {} ) );
    CHECK_FALSE( host.accepts( "room", "owner/A", "other/B", proof ) );
    CHECK_FALSE( host.accepts( "room", "owner/A", "player/C", proof ) );
    CHECK_FALSE( host.accepts( "room", "owner/C", "player/B", proof ) );
    CHECK_FALSE( host.accepts( "different", "owner/A", "player/B", proof ) );
    REQUIRE( guest.derive( "room", "错误密码" ) );
    CHECK_FALSE( host.accepts( "room", "owner/A", "player/B",
                               guest.proof( "room", "owner/A", "player/B" ) ) );
    host.clear();
    CHECK_FALSE( host.accepts( "room", "owner/A", "player/B", proof ) );
}

#include <chrono>
#include <cstdlib>
#include <fstream>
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
    const auto check_listing = [&]( const std::string &title, bool locked ) {
        const auto code = view().code;
        REQUIRE_FALSE( code.empty() );
        REQUIRE( wait_for( [&] {
            const auto &list = browse_rooms();
            const auto *row = list.find( code );
            return row && row->title == title && row->locked == locked &&
                   row->players == 1 && row->capacity == fp3d_net::max_members;
        } ) );
    };
    host_room( "CDDA QA", "", true, "  " );
    CHECK( room_error() == access_error::invalid_settings );
    CHECK( view().code.empty() );
    create( "CDDA QA" );
    REQUIRE( wait_for( [] { return !view().pending; } ) );
    REQUIRE( view().error == issue::none );
    REQUIRE( view().status == connection::connected );
    REQUIRE( view().host );
    REQUIRE( view().code.size() == 10 );
    REQUIRE( normalize_code( view().code ) == view().code );
    REQUIRE( view().session_id == "eos:cddamodernroomv1" + view().code );
    REQUIRE( view().members.size() == 1 );
    const auto self = view().members.front();
    CHECK( self.self );
    CHECK( self.host );
    CHECK( self.name == "CDDA QA" );
    CHECK_FALSE( self.connection_id.empty() );
    check_listing( "CDDA QA的游戏房间", false );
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
    host_room( "CDDA QA", "  QA 私密测试  ", true, "qa-test-only" );
    REQUIRE( wait_for( [] { return !view().pending; } ) );
    REQUIRE( view().host );
    CHECK( room_locked() );
    check_listing( "QA 私密测试", true );
    leave();
    REQUIRE( wait_for( [] { return !view().pending; } ) );
    CHECK( view().code.empty() );
    CHECK_FALSE( room_locked() );
    set_directory_name( {} );
    REQUIRE( wait_for( [] { return directory().players.empty(); } ) );
}

// Run with a fresh, shared scratch path in CDDA_EOS_REJOIN_FILE. Two processes
// using one Device ID must find the room both times but may never replace its owner.
TEST_CASE( "eos_live_find_same_room_twice", "[.eos_rejoin_live]" )
{
    using namespace fp3d_eos;
    using namespace std::chrono_literals;
    const char *file = std::getenv( "CDDA_EOS_REJOIN_FILE" );
    const char *role = std::getenv( "CDDA_ROOM_TEST_ROLE" );
    REQUIRE( file );
    REQUIRE( role );
    const std::string done = std::string( file ) + ".done";
    const auto wait = []( auto ready ) {
        const auto until = std::chrono::steady_clock::now() + 45s;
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
        }
    } guard;
    start();
    REQUIRE( wait( [] { return view().status != connection::connecting; } ) );
    REQUIRE( view().status == connection::authenticated );
    if( std::string( role ) == "host" ) {
        create( "Host QA" );
        REQUIRE( wait( [] { return !view().pending; } ) );
        REQUIRE( view().host );
        REQUIRE( view().members.size() == 1 );
        const auto original = view().members.front().connection_id;
        std::ofstream( file ) << view().code;
        REQUIRE( wait( [&] { return std::ifstream( done ).good(); } ) );
        REQUIRE( view().host );
        REQUIRE_FALSE( view().members.empty() );
        CHECK( view().members.front().connection_id == original );
        leave();
        REQUIRE( wait( [] { return !view().pending; } ) );
        CHECK( view().code.empty() );
        std::ofstream( done + ".closed" ) << "ok";
        return;
    }
    std::string code;
    REQUIRE( wait( [&] {
        std::ifstream( file ) >> code;
        return normalize_code( code ).size() == 10;
    } ) );
    std::string first;
    for( int attempt = 0; attempt < 2; ++attempt ) {
        join( code, "Guest QA" );
        REQUIRE( wait( [] { return !view().pending; } ) );
        CAPTURE( attempt, static_cast<int>( view().error ) );
        if( std::getenv( "CDDA_EOS_SAME_DEVICE" ) ) {
            REQUIRE( view().error == issue::identity_in_use );
            REQUIRE( view().code.empty() );
            continue;
        }
        REQUIRE( view().error == issue::none );
        REQUIRE( view().code == code );
        REQUIRE( wait( [] {
            return view().members.size() == 2 && transport_open( view().members.front().connection_id );
        } ) );
        REQUIRE( view().members.back().self );
        CHECK( view().members.back().connection_id != first );
        first = view().members.back().connection_id;
        leave();
        REQUIRE( wait( [] { return !view().pending; } ) );
        REQUIRE( view().code.empty() );
    }
    std::ofstream( done ) << "ok";
    REQUIRE( wait( [&] { return std::ifstream( done + ".closed" ).good(); } ) );
    join( code, "Guest QA" );
    REQUIRE( wait( [] { return !view().pending; } ) );
    CHECK( view().error == issue::not_found );
    CHECK( view().code.empty() );
}
#endif
