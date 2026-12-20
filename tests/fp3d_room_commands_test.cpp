#if defined(_WIN32) && defined(TILES) && defined(ENABLE_FP3D)

#include <SDL3/SDL.h>
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <thread>

#include "avatar.h"
#include "cata_catch.h"
#include "cata_scope_helpers.h"
#include "creature_tracker.h"
#include "current_map.h"
#include "fp3d_admission.h"
#include "fp3d_fast.h"
#include "fp3d_fling.h"
#include "fp3d_peer_view.h"
#include "fp3d_peer_scene.h"
#include "fp3d_snapshot.h"
#include "units.h"
#include "fp3d_room_chat.h"
#include "game.h"
#include "map.h"
#include "map_helpers.h"
#include "monster.h"
#include "mtype.h"
#include "mattack_common.h"
#include "path_info.h"
#include "player_helpers.h"
#include "realtime_player_simulation.h"
#include "realtime_regions.h"
#include "realtime_session.h"
#include "scent_map.h"
#include "timed_event.h"
#include "weather.h"

namespace
{
void enter_room_chat( const char *text )
{
    namespace chat = fp3d_multiplayer::chat;
    SDL_Event enter{};
    enter.type = SDL_EVENT_KEY_DOWN;
    enter.key.key = SDLK_RETURN;
    REQUIRE( chat::input( enter ) );
    SDL_Event input{};
    input.type = SDL_EVENT_TEXT_INPUT;
    input.text.text = text;
    REQUIRE( chat::input( input ) );
    REQUIRE( chat::input( enter ) );
    REQUIRE_FALSE( chat::typing() );
}
}

TEST_CASE( "room_commands_resolve_unique_connections_and_reject_guest_input",
           "[mp_chat][mp_commands]" )
{
    namespace chat = fp3d_multiplayer::chat;
    fp3d_eos::lobby_view room;
    room.host = true;
    room.members = { { "房主", true, true, "a", "host" },
        { "小明", false, false, "b", "one" }, { "Blue Fox", false, false, "c", "two" }
    };
    CHECK_FALSE( chat::parse_command( "hello /tp 小明", room ) );
    CHECK_FALSE( chat::parse_command( "/tps hello", room ) );
    auto cmd = chat::parse_command( "/tp 小明", room );
    REQUIRE( cmd );
    CHECK_FALSE( cmd->kick );
    CHECK( cmd->source == "host" );
    CHECK( cmd->destination == "one" );
    cmd = chat::parse_command( "/tp   Blue Fox   小明 ", room );
    REQUIRE( cmd );
    CHECK( cmd->source == "two" );
    CHECK( cmd->destination == "one" );
    cmd = chat::parse_command( "/tp 小明 房主", room );
    REQUIRE( cmd );
    CHECK( cmd->source == "one" );
    CHECK( cmd->destination == "host" );
    cmd = chat::parse_command( "/kick Blue Fox", room );
    REQUIRE( cmd );
    CHECK( cmd->kick );
    CHECK( cmd->destination == "two" );
    const auto denied = [&]( const std::string &input ) {
        CAPTURE( input );
        auto invalid = chat::parse_command( input, room );
        REQUIRE( invalid );
        CHECK_FALSE( invalid->error.empty() );
        CHECK( invalid->destination.empty() );
    };
    denied( "/kick 房主" );
    denied( "/tp 房主" );
    denied( "/tp 小明 小明" );
    denied( "/tp nobody" );
    denied( "/kick" );
    denied( "/tp  " );
    room.members.push_back( { "Blue Fox 小明", false, false, "d", "three" } );
    denied( "/tp Blue Fox 小明" );
    cmd = chat::parse_command( R"(/tp "Blue Fox" "小明")", room );
    REQUIRE( cmd );
    CHECK( cmd->destination == "one" );
    room.members.push_back( { "小明", false, false, "e", "four" } );
    denied( "/kick 小明" );
    denied( "/tp 小明" );
    room.host = false;
    denied( "/kick Blue Fox" );
    denied( "/tp Blue Fox" );
    const on_out_of_scope clear( [] { chat::clear(); } );
    chat::begin( "host" );
    enter_room_chat( "/kick Blue Fox" );
    CHECK_FALSE( chat::take_command() );
    CHECK_FALSE( chat::lines( 100 ).empty() );
    chat::begin( {} );
    chat::add( "one", 12 );
    chat::accept( "one", "/tp 房主 小明" );
    CHECK_FALSE( chat::take_command() );
    CHECK( chat::lines( 100 ).empty() );
}

TEST_CASE( "realtime_fling_moves_in_ticks_and_replicates_height", "[realtime_fling]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    using namespace fp3d_multiplayer;
    restore_on_out_of_scope restore( calendar::turn );
    clear_map();
    clear_avatar();
    map &area = get_map();
    avatar &host = get_avatar();
    const tripoint_bub_ms center( 65, 65, 0 );
    host.setpos( area, center );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setpos( area, center + point( 0, 3 ) );
    const player_id local{ 1 }, remote{ 2 };
    native_player_simulation sim( *g, area, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), local, 50 );
    const auto start = host.pos_abs();
    SECTION( "brute launches the solo player across a map shift" ) {
        monster &brute = spawn_test_monster( "mon_zombie_brute", center + point( -1, 0 ) );
        brute.set_dest( host.pos_abs() );
        host.set_dodges_left( 0 );
        REQUIRE( brute.type->special_attacks.at( "smash" )->call( brute ) );
        REQUIRE( fling_queue::active()->contains( host.realtime_entity_id() ) );
        clear_creatures();
        CHECK( host.pos_abs() == start );
        double last = start.x() + .5;
        float peak = 0;
        for( int i = 0; i < 17; ++i ) {
            sim.step( 50ms, {} );
            const auto p = sim.player_position();
            CHECK( p.x >= last );
            CHECK( p.x - last < .65 );
            CHECK( p.x == Approx( host.pos_abs().x() + host.realtime_tile_position()[0] ) );
            last = p.x;
            peak = std::max( peak, fling_queue::height( host.realtime_entity_id() ) );
        }
        CHECK( peak > 1.f );
        CHECK( last == Approx( start.x() + 7.5 ) );
        CHECK( fling_queue::height( host.realtime_entity_id() ) == 0 );
    }
    SECTION( "hulk launches a guest independently of the host" ) {
        guest.setID( character_id( 85288 ) );
        REQUIRE( sim.attach_guest( remote, guest, 0 ) );
        const auto origin = guest.pos_abs();
        monster &hulk = spawn_test_monster( "mon_zombie_hulk", center + point( -1, 3 ) );
        hulk.set_dest( origin );
        guest.set_dodges_left( 0 );
        REQUIRE( hulk.type->special_attacks.at( "smash" )->call( hulk ) );
        REQUIRE( fling_queue::active()->contains( guest.realtime_entity_id() ) );
        clear_creatures();
        for( int i = 0; i < 10; ++i ) {
            sim.step( 50ms, {} );
        }
        CHECK( guest.pos_abs().x() > origin.x() );
        CHECK( guest.pos_abs().x() < origin.x() + 9 );
        fp3d_net::motion_batch packet;
        auto &row = packet.rows.emplace_back();
        row.id = guest.realtime_entity_id();
        row.posture = peer_pose::posture( guest, area );
        auto decoded = fp3d_net::decode_motion( fp3d_net::fast_kind::players,
                       fp3d_net::encode_motion( fp3d_net::fast_kind::players, packet ) );
        REQUIRE( decoded );
        REQUIRE( decoded->rows.size() == 1 );
        CHECK( fp3d_fling::lift( decoded->rows.front().posture ) > 1.f );
        peer_view view;
        view.terrain.z = 0;
        peer_pose pose;
        pose.id = row.id;
        view.players.push_back( pose );
        view.apply_fast( { fp3d_net::fast_kind::players, 1,
                           fp3d_net::encode_motion( fp3d_net::fast_kind::players, packet ) }, 0 );
        pose = view.players.front();
        REQUIRE( fp3d_fling::lift( pose.flags ) > 1.f );
        for( const bool overhead : { false, true } ) {
            auto scene = capture_peer_scene( view, { pose }, overhead );
            REQUIRE( !scene.sprites.empty() );
            CHECK( scene.sprites.front().elevation > 1.f );
            view.terrain.cells[{ 0, 0 }].covered = true;
            CHECK( update_peer_offsets( scene, view, { pose } ) );
            CHECK( scene.sprites.front().elevation > .25f );
            CHECK( scene.sprites.front().elevation < .4f );
            view.terrain.cells.clear();
            auto grounded = pose;
            grounded.flags = 0;
            CHECK( update_peer_offsets( scene, view, { grounded } ) );
            CHECK( scene.sprites.front().elevation == 0.f );
        }
        for( int i = 0; i < 12; ++i ) {
            sim.step( 50ms, {} );
        }
        CHECK( guest.pos_abs().x() == origin.x() + 9 );
        CHECK( host.pos_abs() == start );
        CHECK( fp3d_fling::lift( peer_pose::posture( guest, area ) ) == 0 );
        sim.detach_guest( remote );
    }
    SECTION( "a teleport cancels flight without pulling the player back" ) {
        REQUIRE( g->fling_creature( &host, 45_degrees, 96 ) );
        sim.step( 50ms, {} );
        sim.step( 50ms, {} );
        CHECK( host.pos_abs() == start + tripoint_rel_ms( 1, 1, 0 ) );
        host.setpos( area, center + point( -3, 0 ) );
        sim.step( 50ms, {} );
        CHECK( host.pos_abs() == start + tripoint_rel_ms( -3, 0, 0 ) );
        CHECK( fling_queue::height( host.realtime_entity_id() ) == 0 );
    }
    SECTION( "a solid wall stops the launch early" ) {
        area.ter_set( center + point( 3, 0 ), ter_id( "t_rock" ) );
        REQUIRE( g->fling_creature( &host, 0_degrees, 72 ) );
        for( int i = 0; i < 9; ++i ) {
            sim.step( 50ms, {} );
        }
        CHECK( host.pos_abs().x() == start.x() + 2 );
        CHECK( fling_queue::height( host.realtime_entity_id() ) == 0 );
    }
}

TEST_CASE( "room_teleport_moves_only_the_source_and_preserves_life", "[mp_commands]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    restore_on_out_of_scope restore( calendar::turn );
    clear_map();
    clear_avatar();
    map &area = get_map();
    avatar &host = get_avatar();
    const tripoint_bub_ms center( 65, 65, 0 );
    host.setpos( area, center );
    avatar first;
    avatar second;
    first.set_body();
    first.normalize();
    second.set_body();
    second.normalize();
    first.setpos( area, center + point( 10, 0 ) );
    second.setpos( area, center + point( 0, 12 ) );
    const player_id local{ 1 }, a{ 2 }, b{ 3 };
    native_player_simulation sim( *g, area, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), local, 50 );
    REQUIRE( sim.attach_guest( a, first, 0 ) );
    REQUIRE( sim.attach_guest( b, second, 0 ) );
    const auto original = host.pos_abs();
    const auto target = second.pos_abs();
    const auto start = first.pos_abs();
    SECTION( "host to guest, guest to guest and guest to host" ) {
        host.set_pain( 25 );
        first.set_pain( 19 );
        const auto id = first.realtime_entity_id();
        REQUIRE( sim.teleport_player( local, a ) );
        const auto landing = host.pos_abs();
        CHECK( landing != start );
        CHECK( square_dist( landing, start ) == 1 );
        CHECK( host.get_pain() == 25 );
        CHECK( first.pos_abs() == start );
        REQUIRE( sim.teleport_player( a, b ) );
        CHECK( first.pos_abs() != target );
        CHECK( square_dist( first.pos_abs(), target ) == 1 );
        CHECK( first.get_pain() == 19 );
        CHECK( first.realtime_entity_id() == id );
        CHECK( second.pos_abs() == target );
        CHECK( host.pos_abs() == landing );
        REQUIRE( sim.teleport_player( b, local ) );
        sim.step( 50ms, {} );
        CHECK( square_dist( second.pos_abs(), landing ) == 1 );
        CHECK( second.pos_abs() != landing );
        CHECK( host.pos_abs() == landing );
        const auto pos = sim.snapshot( b, {} ).entities.at( sim.player_input( b )->entity ).position;
        CHECK( pos.x == Approx( second.pos_abs().x() + 0.5 ) );
        CHECK( pos.y == Approx( second.pos_abs().y() + 0.5 ) );
    }
    SECTION( "crossing a remote region and floor as guest and host" ) {
        const auto home = area.get_abs_sub();
        const auto far = original + tripoint( 150, 0, -1 );
        auto region = region_for( area, far );
        REQUIRE( region );
        avatar distant;
        distant.set_body();
        distant.normalize();
        {
            const swap_map context( *region );
            const auto tile = region->get_bub( far );
            for( const auto &p : region->points_in_radius( tile, 4 ) ) {
                region->ter_set( p, ter_id( "t_floor" ) );
                region->furn_set( p, furn_id( "f_null" ) );
            }
            distant.setpos( *region, tile );
        }
        const player_id c{ 4 };
        REQUIRE( sim.attach_guest( c, distant, 0 ) );
        REQUIRE( sim.teleport_player( a, c ) );
        sim.step( 50ms, {} );
        CHECK( first.pos_abs().z() == far.z() );
        CHECK( square_dist( first.pos_abs(), far ) == 1 );
        CHECK( sim.guest_map( a ).inbounds( first.pos_abs() ) );
        CHECK( area.get_abs_sub() == home );
        REQUIRE( sim.teleport_player( a, local ) );
        CHECK( square_dist( first.pos_abs(), original ) == 1 );
        CHECK( area.get_abs_sub() == home );
        const auto back = first.pos_abs();
        REQUIRE( sim.teleport_player( local, c ) );
        sim.step( 50ms, {} );
        CHECK( host.pos_abs().z() == far.z() );
        CHECK( square_dist( host.pos_abs(), far ) == 1 );
        CHECK( area.inbounds( host.pos_abs() ) );
        CHECK( first.pos_abs() == back );
        CHECK( sim.guest_map( a ).inbounds( back ) );
        REQUIRE( sim.teleport_player( local, a ) );
        CHECK( host.pos_abs().z() == back.z() );
        CHECK( square_dist( host.pos_abs(), back ) == 1 );
        CHECK( area.inbounds( host.pos_abs() ) );
        CHECK( distant.pos_abs() == far );
        sim.detach_guest( c );
    }
    SECTION( "no safe tile, no connection or no living player" ) {
        CHECK_FALSE( sim.teleport_player( a, a ) );
        CHECK_FALSE( sim.teleport_player( a, player_id{ 9 } ) );
        sim.set_guest_active( b, false );
        CHECK_FALSE( sim.teleport_player( a, b ) );
        CHECK_FALSE( sim.teleport_player( b, a ) );
        sim.set_guest_active( b, true );
        for( const auto &p : area.points_in_radius( center, 3 ) ) {
            if( p != center ) {
                area.ter_set( p, ter_id( "t_wall" ) );
            }
        }
        CHECK_FALSE( sim.teleport_player( a, local ) );
        CHECK( first.pos_abs() == start );
        second.set_part_hp_cur( bodypart_id( "torso" ), 0 );
        CHECK_FALSE( sim.teleport_player( b, a ) );
        CHECK_FALSE( sim.teleport_player( a, b ) );
        CHECK( host.pos_abs() == original );
        CHECK( second.is_dead_state() );
    }
    sim.detach_guest( b );
    sim.detach_guest( a );
}

// Opt-in integration test. Start host, removed and observer with distinct
// --user-dir roots and a common loopback TCP port.
TEST_CASE( "room_kick_loopback", "[.mp_command_loopback]" )
{
    using namespace fp3d_multiplayer;
    using namespace std::chrono_literals;
    using test_clock = std::chrono::steady_clock;
    REQUIRE( std::getenv( "CDDA_CHAT_TEST_ROLE" ) );
    REQUIRE( std::getenv( "CDDA_CHAT_TEST_PORT" ) );
    const std::string role = std::getenv( "CDDA_CHAT_TEST_ROLE" );
    const std::string port = std::getenv( "CDDA_CHAT_TEST_PORT" );
    const auto folder = PATH_INFO::user_dir_path().get_unrelative_path();
    select_method( method::ip );
    fp3d_lan::configure( { false, 0, {} } );
    fp3d_lan::set_identity_directory( folder );
    const on_out_of_scope cleanup( [] { fp3d_multiplayer::stop(); } );
    const auto wait_for = [&]( const auto &ready ) {
        const auto until = test_clock::now() + 35s;
        while( test_clock::now() < until ) {
            fp3d_multiplayer::tick();
            if( ready() ) {
                return true;
            }
            std::this_thread::sleep_for( 5ms );
        }
        return false;
    };
    if( role == "host" ) {
        create( "Host", static_cast<std::uint16_t>( std::stoi( port ) ) );
        REQUIRE( view().host );
        REQUIRE( begin_loading( folder ) );
        finish_loading( true );
        clear_map();
        clear_avatar();
        auto &area = get_map();
        auto &host = get_avatar();
        host.setpos( area, tripoint_bub_ms( 65, 65, 0 ) );
        realtime::native_player_simulation sim( *g, area, host, get_creature_tracker(), get_weather(),
                get_timed_events(), get_scent(), realtime::player_id{ 1 }, 50 );
        realtime::local_transport transport;
        realtime::game_session session( sim, transport );
        admission_server server( sim, session );
        sim.step( 50ms, {} );
        server.initialize( sim.snapshot( realtime::player_id{ 1 }, {} ) );
        REQUIRE( server.initialized() );
        REQUIRE( wait_for( [] { return view().members.size() == 3; } ) );
        REQUIRE_FALSE( fp3d_lan::kick( view().members.front().connection_id ) );
        // Both guests must have observed the full roster before we remove one.
        // A slow observer could otherwise process both updates in a single tick.
        bool removed_ready = false;
        bool observer_ready = false;
        REQUIRE( wait_for( [&]() {
            for( const auto &peer : view().members ) {
                if( peer.host ) {
                    continue;
                }
                const auto packet = receive_message( peer.connection_id );
                if( packet && packet->type == fp3d_net::kind::chat && packet->payload == "ready" ) {
                    removed_ready |= peer.name == "removed";
                    observer_ready |= peer.name == "observer";
                }
            }
            return removed_ready && observer_ready;
        } ) );
        const auto observer = std::find_if( view().members.begin(), view().members.end(),
        []( const auto &m ) { return m.name == "observer"; } );
        REQUIRE( observer != view().members.end() );
        const std::string key = observer->connection_id;
        chat::add( key, 17 );
        chat::accept( key, "/kick removed" );
        CHECK_FALSE( chat::take_command() );
        CHECK( chat::lines( 100 ).empty() );
        enter_room_chat( "/kick removed" );
        server.checkpoint_changes( false );
        REQUIRE( view().members.size() == 2 );
        CHECK( view().members.back().connection_id == key );
        REQUIRE( wait_for( [&]() {
            const auto packet = receive_message( key );
            return packet && packet->type == fp3d_net::kind::chat && packet->payload == "still here";
        } ) );
    } else {
        REQUIRE( ( role == "removed" || role == "observer" ) );
        fp3d_multiplayer::join( "127.0.0.1:" + port, role );
        REQUIRE( wait_for( [] { return view().members.size() == 3; } ) );
        const auto key = view().members.front().connection_id;
        CHECK_FALSE( fp3d_lan::kick( key ) );
        REQUIRE( send_message( key, fp3d_net::kind::chat, "ready" ) );
        if( role == "removed" ) {
            REQUIRE( wait_for( [] { return view().error == issue::kicked; } ) );
            CHECK( view().members.empty() );
        } else {
            REQUIRE( wait_for( [] { return view().members.size() == 2; } ) );
            CHECK( view().members.back().self );
            REQUIRE( send_message( key, fp3d_net::kind::chat, "still here" ) );
            REQUIRE( wait_for( [] { return view().error == issue::closed; } ) );
        }
    }
}

#endif
