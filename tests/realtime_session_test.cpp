#include <chrono>
#include <cmath>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <utility>
#include <vector>

#include "cata_catch.h"
#include "json.h"
#include "json_loader.h"
#include "realtime_attack_progress.h"
#include "realtime_collision.h"
#include "realtime_scheduler.h"
#include "realtime_session.h"

using namespace std::chrono_literals;

TEST_CASE( "realtime_work_clock_has_no_frame_rounding_drift", "[realtime]" )
{
    using realtime::work_clock;
    CHECK( work_clock::elapsed( 0ms, 50min ) == 24h );
    CHECK( work_clock::elapsed( 0ms, 50ms ) == 1440ms );
    for( int phase = 0; phase < 5; ++phase ) {
        const auto now = std::chrono::milliseconds( phase );
        const auto required = 12345ms;
        const auto delay = work_clock::remaining( now, required );
        CHECK( work_clock::elapsed( now, now + delay ) >= required );
        CHECK( work_clock::elapsed( now, now + delay - 1ms ) < required );
        CHECK( work_clock::elapsed( now, now + 17ms ) +
               work_clock::elapsed( now + 17ms, now + 50ms ) == 1440ms );
    }
}

namespace
{

class open_terrain : public realtime::collision_map
{
    public:
        bool blocks_actor( int, int, int ) const override {
            return false;
        }
};

} // namespace

TEST_CASE( "realtime_room_admission_and_recovery", "[realtime_session][nogame]" )
{
    using namespace realtime;
    local_simulation authority;
    local_transport connection;
    const player_id first{ 1 };
    const player_id second{ 2 };
    const auto actor = authority.create_entity( entity_kind::player, { 3.25, 1, 0 } );
    REQUIRE( authority.bind_player( first, actor ) );
    REQUIRE( authority.bind_player( second, authority.create_entity( entity_kind::player, {} ) ) );
    room_config room;
    room.world_save_id = "world-a";
    room.data.game_version = "test";
    room.data.mods = { { "core", "1" }, { "extension", "2" } };
    room.roster[first] = { "save-a", "asset-a" };
    room.roster[second] = { "save-b", "asset-b" };
    SECTION( "admission matches the host manifest and roster" ) {
        game_session session( authority, connection, room );
        CHECK_FALSE( session.join( { player_id{ 3 } }, room.data, {} ) );
        auto mismatch = room.data;
        ++mismatch.protocol;
        CHECK_FALSE( session.join( { first }, mismatch, {} ) );
        mismatch = room.data;
        std::swap( mismatch.mods[0], mismatch.mods[1] );
        CHECK_FALSE( session.join( { first }, mismatch, {} ) );
        mismatch = room.data;
        mismatch.mods.back().second = "3";
        CHECK_FALSE( session.join( { first }, mismatch, {} ) );
        REQUIRE( session.join( { first }, room.data, {} ) );
        CHECK_FALSE( session.join( { first }, room.data, {} ) );
        CHECK_FALSE( session.join( { first, 1 }, room.data, {} ) );
        CHECK( session.room()->roster.at( first ).model_asset_id == "asset-a" );
    }
    SECTION( "room settings do not change the world clock or share player saves" ) {
        auto invalid = room;
        invalid.day_minutes = 30;
        CHECK_THROWS_AS( game_session( authority, connection, invalid ), std::invalid_argument );
        invalid = room;
        invalid.roster[second].save_id = "save-a";
        CHECK_THROWS_AS( game_session( authority, connection, invalid ), std::invalid_argument );
    }
    SECTION( "network routes are opt-in data only" ) {
        const connection_target discovery{ connection_route::lan_discovery, "", 0 };
        const connection_target lan{ connection_route::lan_direct, "192.168.0.5", 1234 };
        const connection_target remote{ connection_route::public_direct, "room.example", 1234 };
        CHECK_FALSE( room.accepts( lan ) );
        CHECK_FALSE( room.accepts( remote ) );
        room.allow_lan = true;
        CHECK( room.accepts( lan ) );
        CHECK_FALSE( room.accepts( discovery ) );
        room.advertise_lan = true;
        room.allow_public = true;
        CHECK( room.accepts( discovery ) );
        CHECK( room.accepts( remote ) );
        CHECK_FALSE( room.accepts( { connection_route::public_direct, "", 1234 } ) );
        CHECK_FALSE( room.accepts( { connection_route::lan_direct, "192.168.0.5", 0 } ) );
    }
    SECTION( "queued input cannot transfer to a replacement actor" ) {
        game_session session( authority, connection, room );
        const auto initial = session.join( { first }, room.data, {} );
        REQUIRE( initial );
        const session_endpoint old{ first, initial->scope.connection };
        REQUIRE( session.submit_from( old, { 20, {}, 0, { 1, 0 } } ) );
        REQUIRE( authority.remove_entity( actor ) );
        REQUIRE( authority.bind_player( first, authority.create_entity( entity_kind::player, {} ) ) );
        CHECK_FALSE( session.submit_from( old, { 21, {}, 0, { 1, 0 } } ) );
        REQUIRE( session.join( old, room.data, {} ) );
        fixed_step_scheduler scheduler;
        session_interface &driver = session;
        REQUIRE( scheduler.advance( driver, 50ms, false ).steps == 1 );
        CHECK( driver.receive_events().empty() );
        CHECK( driver.snapshot( first, {} ).viewer->movement.x == 0 );
    }
    SECTION( "future observations do not consume a sequence" ) {
        game_session session( authority, connection, room );
        auto initial = session.join( { first }, room.data, {} );
        REQUIRE( initial );
        const session_endpoint endpoint{ first, initial->scope.connection };
        player_command command;
        command.sequence = 1;
        command.observed_tick.value = initial->clock.tick.value + 1;
        REQUIRE( session.submit_from( endpoint, command ) );
        command.observed_tick = initial->clock.tick;
        command.observed_version = initial->version + 1;
        REQUIRE( session.submit_from( endpoint, command ) );
        session.step( 50ms );
        CHECK( session.receive_events().empty() );
        command.observed_version = initial->version;
        REQUIRE( session.submit_from( endpoint, command ) );
        session.step( 50ms );
        const auto delta = difference( *initial, session.snapshot( first, {} ) );
        REQUIRE( delta );
        REQUIRE( delta->viewer );
        auto corrupt = *delta;
        ++corrupt.viewer->connection;
        CHECK_FALSE( apply_delta( *initial, corrupt ) );
        corrupt = *delta;
        corrupt.removals.push_back( actor );
        CHECK_FALSE( apply_delta( *initial, corrupt ) );
        REQUIRE( apply_delta( *initial, *delta ) );
        CHECK( initial->viewer->acknowledged_sequence == 1 );
    }
    SECTION( "rejoin drops delayed input and events but preserves sequence and sleep state" ) {
        game_session session( authority, connection, room );
        const auto initial = session.join( { first }, room.data, {} );
        REQUIRE( initial );
        const session_endpoint old{ first, initial->scope.connection };
        REQUIRE( session.join( { second }, room.data, {} ) );
        REQUIRE( authority.set_player_asleep( second, true ) );
        player_command move;
        move.sequence = 5;
        move.movement.x = 1;
        move.combat.primary_held = true;
        CHECK_FALSE( session.submit( first, move ) );
        REQUIRE( session.submit_from( old, move ) );
        session.step( 50ms );
        REQUIRE( authority.player_input( first )->movement.x == 1 );
        move.sequence = 100;
        REQUIRE( session.submit_from( old, move ) );
        REQUIRE( session.disconnect( old ) );
        CHECK_FALSE( session.submit_from( old, move ) );
        // The disconnected player's awake body is retained for reconnect only.
        CHECK( authority.all_players_asleep() );
        CHECK( authority.player_input( first )->movement.x == 0 );
        CHECK_FALSE( authority.take_combat_input( first ).primary_held );
        REQUIRE( authority.set_player_asleep( first, true ) );
        CHECK( authority.all_players_asleep() );
        CHECK_FALSE( session.join( { first }, room.data, {} ) );
        const auto resumed = session.join( old, room.data, {} );
        REQUIRE( resumed );
        REQUIRE( resumed->viewer );
        CHECK( resumed->viewer->acknowledged_sequence == 5 );
        CHECK( resumed->viewer->entity == actor );
        CHECK( resumed->viewer->asleep );
        CHECK_FALSE( difference( *initial, *resumed ) );
        CHECK_FALSE( session.disconnect( old ) );
        CHECK( session.receive_events().empty() );
        const session_endpoint current{ first, resumed->scope.connection };
        REQUIRE( authority.set_player_asleep( first, false ) );
        move.sequence = 6;
        move.movement.x = -1;
        REQUIRE( session.submit_from( current, move ) );
        session.step( 50ms );
        const auto events = session.receive_events();
        REQUIRE( events.size() == 1 );
        CHECK( events.front().command_sequence == 6 );
        CHECK( authority.player_input( first )->movement.x == -1 );
    }
}

TEST_CASE( "realtime_pull_interception_uses_the_actual_body_not_its_tile", "[realtime_collision][nogame]" )
{
    using namespace realtime;
    const world_position from{ 0.75, 0.25, 0 };
    const world_position to{ 4.25, 0.25, 0 };
    CHECK( actor_intercepts_segment( from, to, { 2.5, 0.3, 0 } ) );
    CHECK_FALSE( actor_intercepts_segment( from, to, { 2.5, 0.95, 0 } ) );
    CHECK_FALSE( actor_intercepts_segment( from, to, { 2.5, 0.3, 1 } ) );
    CHECK_FALSE( actor_intercepts_segment( from, to, { 4.9, 0.25, 0 } ) );
    CHECK( actor_intercepts_segment( from, { 4.75, 4.25, 0 }, { 2.75, 2.25, 0 } ) );
}

TEST_CASE( "realtime_tile_overlap_respects_contact_and_floor", "[realtime_collision][nogame]" )
{
    using namespace realtime;
    CHECK_FALSE( actor_overlaps_tile( { 0.7, 0.5, 0 }, 1, 0, 0 ) );
    CHECK( actor_overlaps_tile( { 0.71, 0.5, 0 }, 1, 0, 0 ) );
    CHECK_FALSE( actor_overlaps_tile( { 0.71, 0.5, 0 }, 1, 0, 1 ) );
}

TEST_CASE( "realtime_session_routes_two_local_players", "[realtime_session][nogame]" )
{
    using namespace realtime;
    local_simulation authority;
    local_transport connection;
    game_session session( authority, connection );
    const player_id first{ 1 };
    const player_id second{ 2 };
    const entity_id a = authority.create_entity( entity_kind::player, { 5, 5, 0 } );
    const entity_id b = authority.create_entity( entity_kind::player, { 6, 5, 0 } );
    REQUIRE( authority.bind_player( first, a ) );
    REQUIRE( authority.bind_player( second, b ) );
    CHECK_FALSE( authority.bind_player( player_id{ 3 }, a ) );

    REQUIRE( session.submit( first, { 2, {}, 0, { 1, 0 } } ) );
    REQUIRE( session.submit( first, { 2, {}, 0, { 0, -1 } } ) );
    REQUIRE( session.submit( first, { 1, {}, 0, { -1, 0 } } ) );
    REQUIRE( session.submit( second, { 8, {}, 0, { 4, 0 } } ) );
    REQUIRE( session.submit( second, { 1, {}, 0, { 0, 1 } } ) );
    REQUIRE( session.submit( player_id{ 3 }, { 5, {}, 0, { 1, 1 } } ) );
    CHECK_THROWS_AS( session.step( 0ms ), std::invalid_argument );
    session.step( 50ms );

    const auto result = session.receive_events();
    REQUIRE( result.size() == 2 );
    CHECK( result[0].entity == a );
    CHECK( result[0].command_sequence == 2 );
    CHECK( result[1].entity == b );
    CHECK( result[1].tick.value == 1 );
    CHECK( session.receive_events().empty() );
    const world_snapshot first_view = session.snapshot( first, {} );
    REQUIRE( first_view.viewer );
    CHECK( first_view.viewer->movement.x == 1 );
    CHECK( first_view.viewer->movement.y == 0 );
    CHECK( first_view.entities.count( a ) == 1 );
    CHECK( first_view.entities.count( b ) == 0 );
    const world_snapshot second_view = session.snapshot( second, {} );
    REQUIRE( second_view.viewer );
    CHECK( second_view.viewer->acknowledged_sequence == 1 );
    CHECK( second_view.viewer->movement.y == 1 );
    CHECK( second_view.clock.action_time == 50ms );
}

TEST_CASE( "realtime_item_changes_replicate_without_motion", "[realtime_session][nogame]" )
{
    using namespace realtime;
    local_simulation authority;
    const world_position pos{ 1.25, 2.5, 0 };
    const entity_id first = authority.create_entity( entity_kind::player, pos );
    const entity_id second = authority.create_entity( entity_kind::npc, pos );
    const entity_id stack = authority.create_entity( entity_kind::item, pos );
    const std::vector<region_bounds> area{ { { 0, 0, 0 }, { 4, 4, 0 } } };
    REQUIRE( authority.set_item_state( stack, pos, { "mod_supplies", 8, first } ) );
    auto replica = authority.snapshot( {}, area );
    CHECK_FALSE( authority.set_item_state( first, pos, { "mod_supplies", 8, second } ) );
    CHECK_FALSE( authority.set_item_state( stack, pos, { "mod_supplies", 1, stack } ) );
    CHECK_FALSE( authority.set_item_state( stack, pos, { "", 1, first } ) );
    CHECK_FALSE( authority.set_item_state( stack, pos, { "mod_supplies", -1, first } ) );
    REQUIRE( authority.set_item_state( stack, pos, { "mod_supplies", 8, first } ) );
    CHECK( authority.snapshot( {}, area ).version == replica.version );
    REQUIRE( authority.set_item_state( stack, pos, { "mod_supplies", 3, second } ) );
    const auto delta = difference( replica, authority.snapshot( {}, area ) );
    REQUIRE( delta );
    REQUIRE( delta->upserts.size() == 1 );
    auto bad = *delta;
    bad.upserts.at( stack ).inventory_item->quantity = -1;
    CHECK_FALSE( apply_delta( replica, bad ) );
    bad = *delta;
    bad.removals.push_back( second );
    CHECK_FALSE( apply_delta( replica, bad ) );
    bad = *delta;
    bad.removals.push_back( stack );
    CHECK_FALSE( apply_delta( replica, bad ) );
    REQUIRE( apply_delta( replica, *delta ) );
    const auto &details = replica.entities.at( stack ).inventory_item;
    REQUIRE( details );
    CHECK( details->quantity == 3 );
    CHECK( details->carrier == second );
    const world_position moved{ 2.75, 3.1, 0 };
    REQUIRE( authority.set_position( first, moved ) );
    CHECK( authority.position_of( stack ) == pos );
    CHECK_FALSE( authority.set_position( stack, moved ) );
    REQUIRE( authority.set_position( second, moved ) );
    CHECK( authority.position_of( stack ) == moved );
    REQUIRE( authority.remove_entity( second ) );
    const auto dropped = authority.snapshot( {}, area );
    CHECK_FALSE( dropped.entities.at( stack ).inventory_item->carrier );
    CHECK( dropped.entities.at( stack ).position == moved );
}

TEST_CASE( "realtime_vehicle_deltas_include_rotation_and_braking_without_translation",
           "[realtime_session][nogame]" )
{
    using namespace realtime;
    local_simulation authority;
    const world_position center{ 4.25, 5.75, 0 };
    const auto car = authority.create_entity( entity_kind::vehicle, center );
    const auto npc = authority.create_entity( entity_kind::npc, center );
    const std::vector<region_bounds> regions{ { { 0, 0, 0 }, { 9, 9, 0 } } };
    REQUIRE( authority.set_vehicle_state( car, center, { -90, -250 } ) );
    auto replica = authority.snapshot( {}, regions );
    REQUIRE( replica.entities.at( car ).motion );
    CHECK( replica.entities.at( car ).motion->heading_degrees == 270 );
    CHECK( replica.entities.at( car ).motion->velocity == -250 );
    CHECK_FALSE( authority.set_vehicle_state( npc, center, { 45, 300 } ) );
    CHECK_FALSE( authority.set_vehicle_state( car, center,
                 { 45, std::numeric_limits<double>::infinity() } ) );
    CHECK_FALSE( authority.set_vehicle_state( car, center,
                 { std::numeric_limits<double>::quiet_NaN(), 0 } ) );
    CHECK( authority.set_vehicle_state( car, center, { 270, -250 } ) );
    CHECK( authority.snapshot( {}, regions ).version == replica.version );
    for( const auto motion : { vehicle_motion{ 270, 0 }, vehicle_motion{ 12.5, 0 } } ) {
        REQUIRE( authority.set_vehicle_state( car, center, motion ) );
        const auto delta = difference( replica, authority.snapshot( {}, regions ) );
        REQUIRE( delta );
        REQUIRE( delta->upserts.size() == 1 );
        CHECK( delta->upserts.at( car ).motion == motion );
        auto corrupt = *delta;
        corrupt.removals.push_back( npc );
        auto &state = corrupt.upserts.at( car );
        state.kind = entity_kind::npc;
        CHECK_FALSE( apply_delta( replica, corrupt ) );
        state.kind = entity_kind::vehicle;
        state.motion->heading_degrees = 360;
        CHECK_FALSE( apply_delta( replica, corrupt ) );
        state.motion->heading_degrees = std::numeric_limits<double>::quiet_NaN();
        CHECK_FALSE( apply_delta( replica, corrupt ) );
        state.motion->heading_degrees = 0;
        state.motion->velocity = std::numeric_limits<double>::infinity();
        CHECK_FALSE( apply_delta( replica, corrupt ) );
        CHECK( replica.entities.count( npc ) == 1 );
        CHECK( replica.version == delta->base_version );
        REQUIRE( apply_delta( replica, *delta ) );
        CHECK( replica.entities.at( car ).position == center );
        CHECK( replica.entities.at( car ).motion == motion );
    }
}

TEST_CASE( "realtime_vehicle_interest_includes_the_body_across_region_edges",
           "[realtime_session][nogame]" )
{
    using namespace realtime;
    local_simulation authority;
    const world_position pivot{ 9.5, 2.5, 0 };
    const auto car = authority.create_entity( entity_kind::vehicle, pivot );
    const region_bounds long_body{ { -4.5, -0.5, 0 }, { 0.5, 0.5, 0 } };
    const region_bounds short_body{ { -1.5, -0.5, 0 }, { 0.5, 0.5, 0 } };
    const region_bounds edge{ { 0, 0, 0 }, { 5, 3, 0 } };
    const region_bounds upstairs{ { 0, 0, 1 }, { 10, 4, 1 } };
    const std::vector<region_bounds> view{
        { { 4, 0, 0 }, { 6, 3, 0 } }, { { 5, 2, 0 }, { 7, 4, 0 } }
    };
    REQUIRE( authority.set_vehicle_state( car, pivot, {}, long_body ) );
    CHECK( authority.snapshot( {}, { edge, upstairs } ).entities.empty() );
    auto ramp = long_body;
    ramp.max.z = 1;
    REQUIRE( authority.set_vehicle_state( car, pivot, {}, ramp ) );
    CHECK( authority.snapshot( {}, { upstairs } ).entities.count( car ) == 1 );
    REQUIRE( authority.set_vehicle_state( car, pivot, {}, long_body ) );
    auto replica = authority.snapshot( {}, view );
    REQUIRE( replica.entities.size() == 1 );
    REQUIRE( replica.entities.count( car ) == 1 );
    REQUIRE( authority.set_vehicle_state( car, pivot, {}, short_body ) );
    auto delta = difference( replica, authority.snapshot( {}, view ) );
    REQUIRE( delta );
    REQUIRE( apply_delta( replica, *delta ) );
    CHECK( replica.entities.empty() );
    REQUIRE( authority.set_position( car, { 7.25, 2.5, 0 } ) );
    delta = difference( replica, authority.snapshot( {}, view ) );
    REQUIRE( delta );
    REQUIRE( apply_delta( replica, *delta ) );
    CHECK( replica.entities.count( car ) == 1 );
    REQUIRE( authority.remove_entity( car ) );
    REQUIRE( authority.create_entity( entity_kind::vehicle, { 7.25, 2.5, 0 }, car ) == car );
    CHECK( authority.snapshot( {}, view ).entities.empty() );
}

TEST_CASE( "realtime_session_deduplicates_overlapping_regions",
           "[realtime_session][nogame]" )
{
    using namespace realtime;
    local_simulation authority;
    const entity_id zombie = authority.create_entity( entity_kind::monster, { 5, 5, 0 } );
    const entity_id vehicle = authority.create_entity( entity_kind::vehicle, { 11, 5, 0 } );
    const entity_id item = authority.create_entity( entity_kind::item, { 5, 5, 1 } );
    const entity_id npc = authority.create_entity( entity_kind::npc, { 17, 5, 0 } );
    const std::vector<region_bounds> bubbles{
        { { 0, 0, 0 }, { 10, 10, 0 } },
        { { 4, 0, 0 }, { 14, 10, 0 } }
    };
    const world_snapshot before = authority.snapshot( player_id{}, bubbles );
    CHECK( before.entities.size() == 2 );
    CHECK( before.entities.count( zombie ) == 1 );
    CHECK( before.entities.count( item ) == 0 );
    CHECK( before.entities.count( npc ) == 0 );
    REQUIRE( authority.remove_entity( zombie ) );
    REQUIRE( authority.set_position( vehicle, { 11, 5.5, 0 } ) );
    CHECK( authority.create_entity( entity_kind::monster, { 20, 20, 0 } ).value > zombie.value );
    const world_snapshot after = authority.snapshot( player_id{}, bubbles );
    const auto delta = difference( before, after );
    REQUIRE( delta );
    CHECK( delta->base_version == before.version );
    CHECK( delta->version > delta->base_version );
    REQUIRE( delta->removals.size() == 1 );
    CHECK( delta->removals.front() == zombie );
    REQUIRE( delta->upserts.size() == 1 );
    CHECK( delta->upserts.at( vehicle ).position.y == 5.5 );
}

TEST_CASE( "realtime_deltas_require_the_viewers_exact_baseline", "[realtime_session][nogame]" )
{
    using namespace realtime;
    local_simulation authority;
    local_transport connection;
    game_session session( authority, connection );
    const player_id first{ 1 };
    const player_id second{ 2 };
    const entity_id a = authority.create_entity( entity_kind::player, { 2, 2, 0 } );
    const entity_id b = authority.create_entity( entity_kind::player, { 14, 2, 0 } );
    const entity_id zombie = authority.create_entity( entity_kind::monster, { 4, 2, 0 } );
    REQUIRE( authority.bind_player( first, a ) );
    REQUIRE( authority.bind_player( second, b ) );
    const std::vector<region_bounds> near_first{ { { 0, 0, 0 }, { 8, 8, 0 } } };
    const std::vector<region_bounds> near_second{ { { 8, 0, 0 }, { 16, 8, 0 } } };

    world_snapshot replica = session.snapshot( first, near_first );
    world_snapshot other_viewer = session.snapshot( second, near_first );
    world_snapshot other_interest = session.snapshot( first, near_second );
    REQUIRE( replica.entities.count( zombie ) == 1 );
    CHECK( replica.version == other_viewer.version );
    CHECK( replica.version == other_interest.version );

    REQUIRE( authority.set_position( zombie, { 9, 2, 0 } ) );
    player_command command;
    command.sequence = 1;
    command.observed_tick = replica.clock.tick;
    command.observed_version = replica.version;
    command.movement.y = 1;
    REQUIRE( session.submit( first, command ) );
    session.step( 50ms );
    const world_snapshot between = session.snapshot( first, near_first );

    REQUIRE( authority.set_position( zombie, { 4.5, 2, 0 } ) );
    session.step( 50ms );
    const world_snapshot latest = session.snapshot( first, near_first );
    const auto leave = difference( replica, between );
    const auto enter = difference( between, latest );
    REQUIRE( leave );
    REQUIRE( enter );
    CHECK_FALSE( difference( latest, latest ) );
    CHECK_FALSE( difference( latest, between ) );
    CHECK_FALSE( difference( other_viewer, latest ) );
    CHECK_FALSE( difference( other_interest, latest ) );
    CHECK_FALSE( apply_delta( other_viewer, *leave ) );
    CHECK_FALSE( apply_delta( other_interest, *leave ) );
    CHECK_FALSE( apply_delta( replica, *enter ) );
    CHECK( replica.entities.count( zombie ) == 1 );

    REQUIRE( apply_delta( replica, *leave ) );
    CHECK( replica.entities.count( zombie ) == 0 );
    CHECK_FALSE( apply_delta( replica, *leave ) );
    REQUIRE( apply_delta( replica, *enter ) );
    CHECK( replica.version == latest.version );
    CHECK( replica.clock.tick.value == latest.clock.tick.value );
    CHECK( replica.clock.action_time == 100ms );
    REQUIRE( replica.viewer );
    CHECK( replica.viewer->acknowledged_sequence == 1 );
    CHECK( replica.viewer->movement.y == 1 );
    REQUIRE( replica.entities.count( zombie ) == 1 );
    CHECK( replica.entities.at( zombie ).position.x == 4.5 );
    CHECK( replica.entities.count( b ) == 0 );
}

TEST_CASE( "realtime_session_keeps_sequence_on_actor_replacement", "[realtime_session][nogame]" )
{
    using namespace realtime;
    local_simulation authority;
    local_transport connection;
    game_session session( authority, connection );
    const player_id player{ 1 };
    const entity_id retired = authority.create_entity( entity_kind::player, {} );
    REQUIRE( authority.bind_player( player, retired ) );
    REQUIRE( session.submit( player, { 9, {}, 0, { 0, 1 } } ) );
    session.step( 50ms );
    REQUIRE( session.receive_events().size() == 1 );
    REQUIRE( authority.remove_entity( retired ) );
    const entity_id replacement = authority.create_entity( entity_kind::player, {} );
    REQUIRE( authority.bind_player( player, replacement ) );
    REQUIRE( session.submit( player, { 9, {}, 0, { 1, 1 } } ) );
    session.step( 50ms );
    CHECK( session.receive_events().empty() );
    const auto snapshot = session.snapshot( player, {} );
    REQUIRE( snapshot.viewer );
    CHECK( snapshot.viewer->entity == replacement );
    CHECK( snapshot.viewer->movement.y == 0 );
    CHECK( snapshot.viewer->acknowledged_sequence == 9 );
}

TEST_CASE( "realtime_session_accepts_commands_from_a_delayed_transport", "[realtime_session][nogame]" )
{
    using namespace realtime;
    class delayed_transport : public local_transport
    {
        public:
            bool deliver = false;
            std::vector<command_envelope> receive_commands() override {
                return deliver ? local_transport::receive_commands() : std::vector<command_envelope>{};
            }
    } connection;
    local_simulation authority;
    game_session session( authority, connection );
    const player_id player{ 1 };
    const entity_id actor = authority.create_entity( entity_kind::player, {} );
    REQUIRE( authority.bind_player( player, actor ) );

    player_command command;
    command.sequence = 1;
    command.observed_version = session.snapshot( player, {} ).version;
    command.combat.primary_held = true;
    REQUIRE( session.submit( player, command ) );
    session.step( 50ms );
    CHECK( session.receive_events().empty() );

    connection.deliver = true;
    REQUIRE( session.submit( player, command ) );
    session.step( 50ms );
    const auto events = session.receive_events();
    REQUIRE( events.size() == 1 );
    CHECK( events.front().tick.value == 2 );
    CHECK( events.front().entity == actor );
    CHECK( events.front().command_sequence == 1 );

    world_snapshot pending = session.snapshot( player, {} );
    REQUIRE( pending.viewer );
    CHECK( pending.viewer->combat.primary_pressed );
    CHECK( authority.take_combat_input( player ).primary_pressed );
    CHECK_FALSE( authority.take_combat_input( player ).primary_pressed );
    const auto consumed = difference( pending, session.snapshot( player, {} ) );
    REQUIRE( consumed );
    REQUIRE( apply_delta( pending, *consumed ) );
    CHECK( pending.clock.tick.value == 2 );
    REQUIRE( pending.viewer );
    CHECK( pending.viewer->combat.primary_held );
    CHECK_FALSE( pending.viewer->combat.primary_pressed );
}

TEST_CASE( "realtime_autosave_waits_for_both_intervals_and_retries", "[realtime_scheduler][nogame]" )
{
    realtime::autosave_schedule schedule;
    const auto start = realtime::autosave_schedule::clock::time_point{};
    schedule.advance( 48s );
    CHECK_FALSE( schedule.due( 50s, true, start ) );
    schedule.advance( 384s );
    CHECK_FALSE( schedule.due( 50s, false, start ) );
    CHECK( schedule.due( 50s, true, start + 5min ) );
    schedule.completed( false, start + 5min );
    CHECK_FALSE( schedule.due( 50s, true, start + 329s ) );
    CHECK( schedule.due( 50s, true, start + 330s ) );
    schedule.completed( true, start + 330s );
    CHECK_FALSE( schedule.due( 50s, true, start + 1h ) );
    schedule.advance( 50s );
    CHECK( schedule.due( 50s, true, start + 1h ) );
}

TEST_CASE( "realtime_input_deadlines_share_one_budget_across_players", "[realtime_scheduler][nogame]" )
{
    using namespace realtime;
    local_simulation authority;
    local_transport queue;
    game_session session( authority, queue );
    fixed_step_scheduler scheduler;
    const player_id host{ 1 }, guest{ 2 };
    for( const auto id : { host, guest } ) {
        REQUIRE( authority.bind_player( id, authority.create_entity( entity_kind::player, {} ) ) );
    }
    const auto edge = [&] {
        return queue.has_input_edge( authority, authority.time().tick, authority.checkpoint().version );
    };
    player_command move;
    move.sequence = 1;
    move.movement.x = 1;
    REQUIRE( session.submit( guest, move ) );
    REQUIRE( edge() );
    CHECK( scheduler.advance( session, 24ms, false, edge() ).steps == 0 );
    CHECK( scheduler.time_until_input_window() == 1ms );
    CHECK( authority.player_input( guest )->acknowledged_sequence == 0 );
    const auto early = scheduler.advance( session, 1ms, false, edge() );
    REQUIRE( early.steps == 1 );
    CHECK( early.remainder == -25ms );
    CHECK( scheduler.presentation_fraction() == 0. );
    CHECK( scheduler.time_until_step() == 55ms );
    CHECK( authority.player_input( guest )->acknowledged_sequence == 1 );
    CHECK_FALSE( edge() );
    move.sequence = 2;
    move.movement.heading_degrees = 15;
    REQUIRE( session.submit( guest, move ) );
    CHECK_FALSE( edge() );
    player_command attack;
    attack.sequence = 1;
    attack.combat.primary_pressed = true;
    REQUIRE( session.submit( host, attack ) );
    REQUIRE( edge() );
    CHECK( scheduler.advance( session, 10s, true, edge() ).steps == 0 );
    CHECK( scheduler.advance( session, 49ms, false, edge() ).steps == 0 );
    CHECK( scheduler.presentation_fraction() > 0. );
    CHECK( scheduler.presentation_fraction() < 1. );
    CHECK( scheduler.advance( session, 1ms, false, edge() ).steps == 1 );
    CHECK( authority.take_combat_input( host ).primary_pressed );
    CHECK_FALSE( authority.take_combat_input( host ).primary_pressed );
    CHECK( authority.player_input( guest )->acknowledged_sequence == 2 );
    CHECK( session.receive_events().size() == 3 );
    for( int i = 0; i < 5; ++i ) {
        CHECK( scheduler.time_until_step() == 55ms );
        CHECK( scheduler.advance( session, 55ms, false ).steps == 1 );
    }
    CHECK( scheduler.time_until_step() == 50ms );
    CHECK( authority.time().action_time == 350ms );
    // A stale press or a future observation cannot retime anybody's step.
    REQUIRE( session.submit( host, attack ) );
    attack.sequence = 2;
    attack.observed_tick.value = authority.time().tick.value + 1;
    REQUIRE( session.submit( host, attack ) );
    CHECK_FALSE( edge() );
    CHECK( scheduler.advance( session, 25ms, false, edge() ).steps == 0 );
    CHECK( scheduler.advance( session, 25ms, false, edge() ).steps == 1 );
    CHECK_FALSE( authority.take_combat_input( host ).primary_pressed );
}

TEST_CASE( "realtime_input_bursts_never_accelerate_the_clock", "[realtime_scheduler][nogame]" )
{
    using namespace realtime;
    local_simulation authority;
    local_transport queue;
    game_session session( authority, queue );
    fixed_step_scheduler scheduler;
    std::chrono::nanoseconds elapsed{};
    for( int i = 0; i < 2000; ++i ) {
        const auto dt = i % 97 == 0 ? 780ms : std::chrono::milliseconds( 1 + ( i * 17 ) % 31 );
        const auto update = scheduler.advance( session, dt, false, true );
        elapsed += update.admitted;
        REQUIRE( update.steps <= fixed_step_scheduler::max_steps_per_frame );
        REQUIRE( authority.time().action_time + update.remainder == elapsed );
        REQUIRE( update.remainder >= -fixed_step_scheduler::input_lead_limit );
        REQUIRE( update.remainder < fixed_step_scheduler::step_duration );
        REQUIRE( scheduler.presentation_fraction() >= 0. );
        REQUIRE( scheduler.presentation_fraction() < 1. );
    }
    const auto settle = 300ms - elapsed % 50ms;
    scheduler.advance( session, 150ms, false );
    scheduler.advance( session, settle - 150ms, false );
    CHECK( authority.time().action_time == elapsed + settle );
}

TEST_CASE( "realtime_scheduler_consumes_elapsed_time_at_a_fixed_rate", "[realtime_scheduler][nogame]" )
{
    using namespace realtime;
    local_simulation authority;
    local_transport connection;
    game_session session( authority, connection );
    fixed_step_scheduler scheduler;

    CHECK( scheduler.advance( session, 16ms + 666us, false ).steps == 0 );
    CHECK( scheduler.advance( session, 16ms + 666us, false ).steps == 0 );
    CHECK( scheduler.advance( session, 16ms + 666us, false ).steps == 0 );
    CHECK( scheduler.advance( session, 2us, false ).steps == 1 );
    CHECK( session.snapshot( player_id{}, {} ).clock.action_time == 50ms );
    CHECK( scheduler.advance( session, 150ms, false ).steps == 3 );
    CHECK( scheduler.advance( session, 0ms, false ).steps == 0 );
    const auto snapshot = session.snapshot( player_id{}, {} );
    CHECK( snapshot.clock.action_time == 200ms );
    CHECK( snapshot.clock.tick.value == 4 );
}

TEST_CASE( "realtime_scheduler_bounds_stalls_and_excludes_paused_time", "[realtime_scheduler][nogame]" )
{
    using namespace realtime;
    local_simulation authority;
    local_transport connection;
    game_session session( authority, connection );
    fixed_step_scheduler scheduler;

    CHECK( scheduler.advance( session, 40ms, false ).steps == 0 );
    const frame_update stall = scheduler.advance( session, 2s, false );
    CHECK( stall.steps == fixed_step_scheduler::max_steps_per_frame );
    CHECK( stall.dropped == 1750ms );
    CHECK( scheduler.advance( session, 10s, true ).steps == 0 );
    CHECK( scheduler.advance( session, -4ms, false ).steps == 0 );
    CHECK( scheduler.advance( session, 10ms, false ).steps == 1 );
    CHECK( scheduler.advance( session, 49ms, false ).steps == 0 );
    CHECK( scheduler.advance( session, 1ms, false ).steps == 1 );
    CHECK( session.snapshot( player_id{}, {} ).clock.action_time == 350ms );
}

TEST_CASE( "realtime_scheduler_accounts_for_partial_ticks_and_repeated_stalls",
           "[realtime_scheduler][nogame]" )
{
    using namespace realtime;
    local_simulation authority;
    local_transport connection;
    game_session session( authority, connection );
    fixed_step_scheduler scheduler;
    std::chrono::nanoseconds carry{};
    std::chrono::nanoseconds simulated{};
    const auto poll = [&]( std::chrono::nanoseconds elapsed, bool paused ) {
        const auto update = scheduler.advance( session, elapsed, paused );
        const auto work = update.steps * fixed_step_scheduler::step_duration;
        CHECK( update.steps <= fixed_step_scheduler::max_steps_per_frame );
        CHECK( update.admitted + update.dropped == ( paused || elapsed < 0ns ? 0ns : elapsed ) );
        CHECK( carry + update.admitted == work + update.remainder );
        CHECK( update.remainder >= 0ns );
        CHECK( update.remainder < fixed_step_scheduler::step_duration );
        CHECK( scheduler.time_until_step() + update.remainder == fixed_step_scheduler::step_duration );
        carry = update.remainder;
        simulated += work;
        return update.steps;
    };
    CHECK( poll( 50ms - 1ns, false ) == 0 );
    CHECK( poll( 1h, true ) == 0 );
    CHECK( poll( -1ns, false ) == 0 );
    CHECK( poll( std::chrono::nanoseconds::max(), false ) == 5 );
    CHECK( poll( 1ns, false ) == 1 );
    for( int i = 0; i < 10; ++i ) {
        CHECK( poll( 251ms, false ) == 5 );
        CHECK( poll( 0ns, false ) == 0 );
        CHECK( poll( 7ms, false ) == 0 );
        CHECK( poll( 43ms, false ) == 1 );
    }
    CHECK( carry == 0ns );
    CHECK( session.snapshot( player_id{}, {} ).clock.action_time == simulated );
}

TEST_CASE( "realtime_calendar_scales_without_affecting_action_time", "[realtime_calendar][nogame]" )
{
    using namespace realtime;
    local_simulation default_day;
    local_simulation custom_day( 31 );

    for( int frame = 0; frame < 31; ++frame ) {
        default_day.step( 50ms, {} );
        custom_day.step( 50ms, {} );
    }
    const auto default_clock = default_day.snapshot( player_id{}, {} ).clock;
    const auto custom_clock = custom_day.snapshot( player_id{}, {} ).clock;
    CHECK( default_clock.tick.value == 31 );
    CHECK( custom_clock.tick.value == 31 );
    CHECK( default_clock.action_time == 1550ms );
    CHECK( custom_clock.action_time == 1550ms );
    CHECK( default_clock.calendar_elapsed == 44640ms );
    CHECK( custom_clock.calendar_elapsed == 72s );
    CHECK_THROWS_AS( local_simulation( 0 ), std::invalid_argument );
}

TEST_CASE( "sleep_ignores_loading_respawning_and_disconnected_players", "[realtime_session][mp_sleep]" )
{
    using namespace realtime;
    local_simulation sim( 30 );
    const player_id host{ 1 };
    const player_id guest{ 2 };
    REQUIRE( sim.bind_player( host, sim.create_entity( entity_kind::player, { .5, .5, 0 } ) ) );
    REQUIRE( sim.bind_player( guest, sim.create_entity( entity_kind::player, { 3.5, .5, 0 } ) ) );
    REQUIRE( sim.set_player_asleep( host, true ) );
    REQUIRE( sim.set_player_asleep( guest, false, false ) );
    CHECK( sim.all_players_asleep() );
    REQUIRE( sim.set_player_asleep( guest, false, true ) );
    CHECK_FALSE( sim.all_players_asleep() );
    REQUIRE( sim.set_connection( guest, 1, true ) );
    REQUIRE( sim.set_connection( guest, 1, false ) );
    CHECK( sim.all_players_asleep() );
    REQUIRE( sim.set_player_asleep( host, false, false ) );
    CHECK( sim.sleep_rate() == 1 );
    REQUIRE( sim.set_connection( guest, 2, true ) );
    REQUIRE( sim.set_player_asleep( guest, true ) );
    CHECK( sim.all_players_asleep() );
    REQUIRE( sim.reset_after_respawn( host, { 1.5, 1.5, 0 } ) );
    CHECK( sim.sleep_rate() == 1 );
}

TEST_CASE( "realtime_sleep_accelerates_calendar_only_after_all_players_fall_asleep",
           "[realtime_calendar][nogame]" )
{
    using namespace realtime;
    local_simulation sim( 30 );
    const player_id first{ 1 };
    const player_id second{ 2 };
    CHECK_FALSE( sim.all_players_asleep() );
    REQUIRE( sim.bind_player( first, sim.create_entity( entity_kind::player, { 0.5, 0.5, 0 } ) ) );
    REQUIRE( sim.bind_player( second, sim.create_entity( entity_kind::player, { 3.5, 0.5, 0 } ) ) );
    REQUIRE( sim.set_player_asleep( first, true ) );
    CHECK_FALSE( sim.all_players_asleep() );
    sim.step( 50ms, {} );
    CHECK( sim.time().calendar_elapsed == 2400ms );

    REQUIRE( sim.set_player_asleep( second, true ) );
    CHECK( sim.all_players_asleep() );
    CHECK( sim.sleep_rate() == local_simulation::sleep_calendar_multiplier );
    sim.step( 50ms, {} );
    CHECK( sim.time().calendar_elapsed == 88800ms );
    CHECK( sim.time().action_time == 100ms );

    REQUIRE( sim.set_player_asleep( first, false ) );
    CHECK_FALSE( sim.all_players_asleep() );
    CHECK( sim.sleep_rate() == 1 );
    sim.step( 50ms, {} );
    CHECK( sim.time().calendar_elapsed == 91200ms );
    CHECK( sim.time().action_time == 150ms );
}

TEST_CASE( "realtime_sleep_resumes_old_and_mixed_speed_saves", "[realtime_calendar][nogame]" )
{
    using namespace realtime;
    // 51 ms at the original 8x speed in a 50-minute world.
    simulation_checkpoint old;
    old.clock.action_time = 51ms;
    old.clock.calendar_elapsed = 11750ms;
    old.calendar_remainder = 20;
    REQUIRE( old.valid_clock( 50 ) );
    local_simulation sim( 50, old );
    constexpr player_id player{ 1 };
    REQUIRE( sim.bind_player( player, sim.create_entity( entity_kind::player, { .5, .5, 0 } ) ) );
    REQUIRE( sim.set_player_asleep( player, true ) );
    sim.step( 1s, {} );
    CHECK( sim.time().calendar_elapsed == old.clock.calendar_elapsed + 1036800ms );
    auto mixed = sim.checkpoint();
    REQUIRE( mixed.valid_clock( 50 ) );
    CHECK( local_simulation( 50, mixed ).time().calendar_elapsed == sim.time().calendar_elapsed );
    // Four old bonus units cannot have accrued during just one millisecond.
    simulation_checkpoint impossible;
    impossible.clock.action_time = 1ms;
    impossible.clock.calendar_elapsed = 29ms;
    CHECK_FALSE( impossible.valid_clock( 1440 ) );
}

TEST_CASE( "realtime_sleep_checkpoint_preserves_calendar_phase_after_waking",
           "[realtime_session][realtime_calendar][nogame]" )
{
    using namespace realtime;
    constexpr int day_minutes = 31;
    constexpr player_id player{ 1 };
    local_simulation sim( day_minutes );
    const auto id = sim.create_entity( entity_kind::player, { 0.5, 0.5, 0 } );
    REQUIRE( sim.bind_player( player, id ) );
    sim.step( 50ms, {} );
    REQUIRE( sim.set_player_asleep( player, true ) );
    sim.step( 50ms, {} );
    SECTION( "save while asleep" ) {
        CHECK( sim.all_players_asleep() );
    }
    SECTION( "save after waking" ) {
        REQUIRE( sim.set_player_asleep( player, false ) );
        sim.step( 50ms, {} );
    }
    save_checkpoint saved;
    saved.day_minutes = day_minutes;
    saved.simulation = sim.checkpoint();
    std::ostringstream out;
    JsonOut json( out );
    saved.serialize( json );
    const auto restored = save_checkpoint::load( json_loader::from_string( out.str() ).get_object(),
                          day_minutes );
    REQUIRE( restored );
    local_simulation resumed( day_minutes, restored->simulation );
    REQUIRE( resumed.bind_player( player, resumed.create_entity( entity_kind::player, { 0.5, 0.5, 0 }, id ) ) );
    REQUIRE( resumed.set_player_asleep( player, sim.all_players_asleep() ) );
    for( int i = 0; i < 31; ++i ) {
        sim.step( 50ms, {} );
        resumed.step( 50ms, {} );
        CHECK( resumed.time().action_time == sim.time().action_time );
        CHECK( resumed.time().calendar_elapsed == sim.time().calendar_elapsed );
        CHECK( resumed.checkpoint().calendar_remainder == sim.checkpoint().calendar_remainder );
    }
    auto invalid = restored->simulation;
    invalid.clock.calendar_elapsed += 1ms;
    CHECK_FALSE( invalid.valid_clock( day_minutes ) );
    invalid = restored->simulation;
    invalid.clock.action_time = 1ms;
    CHECK_FALSE( invalid.valid_clock( day_minutes ) );
}

TEST_CASE( "realtime_checkpoint_retains_mount_only_for_active_overmap_travel", "[realtime_session][nogame]" )
{
    using namespace realtime;
    constexpr int day_minutes = 30;
    local_simulation original( day_minutes );
    const entity_id retained = original.create_entity( entity_kind::monster, { 4.25, 5, 0 } );
    save_checkpoint saved;
    saved.simulation = original.checkpoint();
    saved.day_minutes = day_minutes;
    saved.travel_mount_id = retained.value;
    for( bool active : { true, false } ) {
        saved.walking_overmap = active;
        std::ostringstream encoded;
        JsonOut writer( encoded );
        saved.serialize( writer );
        const auto restored = save_checkpoint::load(
                                  json_loader::from_string( encoded.str() ).get_object(), day_minutes );
        REQUIRE( restored );
        CHECK( restored->walking_overmap == active );
        CHECK( restored->travel_mount_id == ( active ? retained.value : 0 ) );
    }
}

TEST_CASE( "realtime_checkpoint_restores_clock_phase_and_entity_ids", "[realtime_session][nogame]" )
{
    using namespace realtime;
    constexpr int day_minutes = 31;
    local_simulation original( day_minutes );
    const entity_id retained = original.create_entity( entity_kind::monster, { 4.25, 5, 0 } );
    const entity_id retired = original.create_entity( entity_kind::monster, { 9, 9, 0 } );
    REQUIRE( original.remove_entity( retired ) );
    original.step( 50ms, {} );

    save_checkpoint saved;
    saved.simulation = original.checkpoint();
    saved.day_minutes = day_minutes;
    saved.activity = "ACT_WAIT";
    saved.activity_moves_left = 300;
    saved.activity_move_credit = 750;
    std::ostringstream out;
    JsonOut json( out );
    saved.serialize( json );
    const JsonObject data = json_loader::from_string( out.str() ).get_object();
    CHECK_FALSE( save_checkpoint::load( data, 0 ) );
    const auto changed = save_checkpoint::load( data, 30 );
    REQUIRE( changed );
    CHECK( changed->day_minutes == 30 );
    CHECK( changed->simulation.valid_clock( 30 ) );
    CHECK( changed->simulation.clock.action_time == saved.simulation.clock.action_time );
    CHECK( changed->simulation.clock.tick.value == saved.simulation.clock.tick.value );
    CHECK( changed->simulation.last_entity == saved.simulation.last_entity );
    CHECK( changed->simulation.clock.calendar_elapsed.count() * 30 + changed->simulation.calendar_remainder ==
           saved.simulation.clock.calendar_elapsed.count() * day_minutes + saved.simulation.calendar_remainder );
    const auto restored = save_checkpoint::load( data, day_minutes );
    REQUIRE( restored );
    CHECK( restored->activity == saved.activity );
    CHECK( restored->activity_moves_left == 300 );
    CHECK( restored->activity_move_credit == 750 );

    local_simulation reloaded( day_minutes, restored->simulation );
    CHECK( reloaded.create_entity( entity_kind::monster, { 4.25, 5, 0 }, retained ) == retained );
    const entity_id duplicate = reloaded.create_entity( entity_kind::monster, { 6, 5, 0 }, retained );
    CHECK( duplicate.value > retired.value );
    CHECK( reloaded.checkpoint().version > saved.simulation.version );
    reloaded.step( 50ms, {} );
    original.step( 50ms, {} );
    CHECK( reloaded.time().tick.value == original.time().tick.value );
    CHECK( reloaded.time().action_time == original.time().action_time );
    CHECK( reloaded.time().calendar_elapsed == 4645ms );
    CHECK( reloaded.time().calendar_elapsed == original.time().calendar_elapsed );
}

TEST_CASE( "realtime_overlapping_region_snapshot_benchmark",
           "[.][benchmark][realtime_performance][nogame]" )
{
    using namespace realtime;
    local_simulation authority;
    std::vector<entity_id> moved;
    for( int y = 0; y < 32; ++y ) {
        for( int x = 0; x < 64; ++x ) {
            const entity_id entity = authority.create_entity( entity_kind::monster,
                                     { x + 0.5, y + 0.5, 0 } );
            if( x < 32 && y < 4 ) {
                moved.push_back( entity );
            }
        }
    }
    const std::vector<region_bounds> interest{
        { { 0, 0, 0 }, { 40, 32, 0 } },
        { { 24, 0, 0 }, { 56, 32, 0 } }
    };
    const world_snapshot before = authority.snapshot( {}, interest );
    REQUIRE( before.entities.size() == 1792 );
    for( entity_id entity : moved ) {
        world_position pos = before.entities.at( entity ).position;
        pos.x += 0.25;
        REQUIRE( authority.set_position( entity, pos ) );
    }
    const world_snapshot after = authority.snapshot( {}, interest );
    const auto delta = difference( before, after );
    REQUIRE( delta );
    REQUIRE( delta->upserts.size() == 128 );
    CHECK( delta->removals.empty() );

    BENCHMARK( "snapshot 2048 entities across two overlapping regions" ) {
        return authority.snapshot( {}, interest );
    };
    BENCHMARK( "build a delta for 128 changes within 1792 visible entities" ) {
        return difference( before, after );
    };
}

TEST_CASE( "realtime_peers_detour_within_a_single_stride_budget",
           "[realtime_collision][nogame][crowd]" )
{
    using namespace realtime;
    local_simulation authority;
    const auto kind = GENERATE( entity_kind::npc, entity_kind::monster );
    const world_position start{ 0.89999, 0.5, 0 };
    const world_position blocker{ 1.5, 0.5, 0 };
    const auto walker = authority.create_entity( kind, start );
    const auto peer = authority.create_entity( kind, blocker );
    class passage : public collision_map
    {
        public:
            bool above = false;
            bool below = false;
            bool unsafe_exit = false;
            bool blocks_actor( int, int y, int ) const override {
                return ( above && y < 0 ) || ( below && y > 0 );
            }
            bool blocks_detour( int x, int y, int z ) const override {
                return blocks_actor( x, y, z ) || ( unsafe_exit && x == 1 && y > 0 );
            }
    } terrain;
    SECTION( "sidesteps recheck hazards on tiles already queried for direct motion" ) {
        class guarded_passage : public passage
        {
            public:
                mutable int checks = 0;
                bool blocks_detour( int x, int y, int ) const override {
                    if( x == 0 && y == 0 ) {
                        ++checks;
                        return true;
                    }
                    return false;
                }
        } guarded;
        const auto next = authority.move_actor( walker, 0.1, 0, guarded, {}, stride_policy::avoid_peers );
        REQUIRE( next );
        CHECK( guarded.checks == 1 );
        CHECK( next->y == start.y );
        CHECK( next->x <= 0.900001 );
    }
    SECTION( "a queue in a single tile corridor stays put" ) {
        terrain.above = terrain.below = true;
        for( int i = 0; i < 6; ++i ) {
            const auto next = authority.move_actor( walker, 0.1, 0, terrain, {}, stride_policy::avoid_peers );
            REQUIRE( next );
            CHECK( next->x <= 0.900001 );
            CHECK( next->y == start.y );
        }
    }
    SECTION( "direct motion never gains an unrequested side step" ) {
        const auto next = authority.move_actor( walker, 0.1, 0, terrain );
        REQUIRE( next );
        CHECK( next->y == start.y );
        CHECK( next->x <= 0.900001 );
    }
    SECTION( "a player in the way does not count as a peer" ) {
        REQUIRE( authority.remove_entity( peer ) );
        authority.create_entity( entity_kind::player, blocker );
        const auto next = authority.move_actor( walker, 0.1, 0, terrain, {}, stride_policy::avoid_peers );
        REQUIRE( next );
        CHECK( next->y == start.y );
        CHECK( next->x <= 0.900001 );
    }
    SECTION( "a second occupant closes one side of a shared tile" ) {
        REQUIRE( authority.set_position( peer, { 1.5, 0.18, 0 } ) );
        authority.create_entity( kind, { 1.5, 0.84, 0 } );
        const auto next = authority.move_actor( walker, 0.1, 0, terrain, {}, stride_policy::avoid_peers );
        REQUIRE( next );
        CHECK( next->y == start.y );
        CHECK( next->x <= 0.900001 );
    }
    SECTION( "detour around a stationary peer without overlap or teleportation" ) {
        const int layout = GENERATE( 0, 1, 2, 3 );
        terrain.above = layout == 1;
        terrain.below = layout == 2;
        terrain.unsafe_exit = layout == 3;
        auto previous = start;
        for( int i = 0; i < 40 && previous.x < 2.5; ++i ) {
            const auto next = authority.move_actor( walker, 0.1, 0, terrain, {}, stride_policy::avoid_peers );
            REQUIRE( next );
            CHECK( std::hypot( next->x - previous.x, next->y - previous.y ) <= 0.100001 );
            CHECK( std::max( std::abs( next->x - blocker.x ),
                             std::abs( next->y - blocker.y ) ) >= 0.599999 );
            if( terrain.above ) {
                CHECK( next->y > start.y );
            } else if( terrain.below || terrain.unsafe_exit ) {
                CHECK( next->y < start.y );
            }
            previous = *next;
        }
        CHECK( previous.x >= 2.5 );
        CHECK( authority.position_of( peer ) == blocker );
        CHECK( authority.position_of( walker ) == previous );
    }
}

TEST_CASE( "realtime_rider_shares_only_its_mount_sweep", "[realtime_collision][nogame]" )
{
    using namespace realtime;
    local_simulation authority;
    const open_terrain terrain;
    const world_position start{ 0.5, 0.5, 0 };
    const auto kind = GENERATE( entity_kind::player, entity_kind::npc );
    const auto rider = authority.create_entity( kind, start );
    const auto horse = authority.create_entity( entity_kind::monster, start );
    const auto obstacle = authority.create_entity( entity_kind::monster, { 2.1, 0.5, 0 } );
    CHECK_FALSE( authority.move_actor( rider, 1.0, 0.0, terrain, obstacle ) );
    CHECK_FALSE( authority.move_actor( horse, 1.0, 0.0, terrain, rider ) );
    const auto moved = authority.move_actor( rider, 2.0, 0.0, terrain, horse );
    REQUIRE( moved );
    CHECK( moved->x == Approx( 1.5 ).margin( 1e-6 ) );
    CHECK( authority.position_of( horse ) == moved );
    CHECK( authority.position_of( rider ) == moved );
    REQUIRE( authority.remove_entity( horse ) );
    CHECK_FALSE( authority.move_actor( rider, -0.5, 0.0, terrain, horse ) );
    CHECK( authority.position_of( rider ) == moved );
}

TEST_CASE( "realtime_collision_tracks_actors_within_and_across_cells",
           "[realtime_session][realtime_collision][nogame]" )
{
    using namespace realtime;
    local_simulation authority;
    const open_terrain terrain;
    const entity_id player = authority.create_entity( entity_kind::player, { 0.5, 0.5, 0 } );
    const entity_id first = authority.create_entity( entity_kind::monster, { 1.45, 0.25, 0 } );
    const entity_id second = authority.create_entity( entity_kind::npc, { 1.82, 0.88, 0 } );

    auto moved = authority.move_actor( player, 1.0, 0.0, terrain );
    REQUIRE( moved );
    CHECK( moved->x == Approx( 0.85 ).margin( 1e-6 ) );

    REQUIRE( authority.set_position( first, { 1.6, 0.25, 0 } ) );
    moved = authority.move_actor( player, 1.0, 0.0, terrain );
    REQUIRE( moved );
    CHECK( moved->x == Approx( 1.0 ).margin( 1e-6 ) );

    REQUIRE( authority.set_position( first, { 3.2, 0.25, 0 } ) );
    moved = authority.move_actor( player, 1.0, 0.0, terrain );
    REQUIRE( moved );
    CHECK( moved->x == Approx( 1.22 ).margin( 1e-6 ) );

    REQUIRE( authority.remove_entity( second ) );
    moved = authority.move_actor( player, 2.0, 0.0, terrain );
    REQUIRE( moved );
    CHECK( moved->x == Approx( 2.6 ).margin( 1e-6 ) );

    REQUIRE( authority.remove_entity( first ) );
    moved = authority.move_actor( player, 1.0, 0.0, terrain );
    REQUIRE( moved );
    CHECK( moved->x == Approx( 3.6 ).margin( 1e-6 ) );
}

TEST_CASE( "realtime_sweeps_query_only_reachable_terrain_but_keep_neighboring_actors",
           "[realtime_session][realtime_performance][nogame]" )
{
    using namespace realtime;
    class counted_terrain : public collision_map
    {
        public:
            mutable int calls = 0;
            bool blocks_actor( int x, int, int ) const override {
                ++calls;
                return x == -1;
            }
    } terrain;
    local_simulation authority;
    const auto walker = authority.create_entity( entity_kind::monster, { -1.5, -1.5, -2 } );
    SECTION( "subtile stride checks one tile even at negative coordinates" ) {
        const auto next = authority.move_actor( walker, 0.08, 0.06, terrain );
        REQUIRE( next );
        CHECK( terrain.calls == 1 );
        CHECK( next->x == Approx( -1.42 ) );
        CHECK( next->y == Approx( -1.44 ) );
    }
    SECTION( "a wall arrests the leading edge before the center crosses" ) {
        const auto next = authority.move_actor( walker, 0.25, 0, terrain );
        REQUIRE( next );
        CHECK( terrain.calls == 2 );
        CHECK( next->x == Approx( -1.3 ).margin( 1e-6 ) );
    }
    SECTION( "a slide reuses wall queries only until the stride ends" ) {
        const auto next = authority.move_actor( walker, 0.40, 0.18, terrain );
        REQUIRE( next );
        CHECK( terrain.calls == 2 );
        CHECK( next->x == Approx( -1.3 ).margin( 1e-6 ) );
        CHECK( next->y == Approx( -1.32 ) );
        const int previous = terrain.calls;
        REQUIRE( authority.move_actor( walker, 0.05, 0, terrain ) );
        CHECK( terrain.calls > previous );
    }
    SECTION( "neighboring centers remain eligible outside the terrain footprint" ) {
        authority.create_entity( entity_kind::npc, { -0.85, -1.5, -2 } );
        const auto next = authority.move_actor( walker, 0.12, 0, terrain );
        REQUIRE( next );
        CHECK( terrain.calls == 1 );
        CHECK( next->x == Approx( -1.45 ).margin( 1e-6 ) );
    }
}

TEST_CASE( "realtime_sweep_finds_occupants_across_sparse_columns",
           "[realtime_session][realtime_performance][nogame]" )
{
    using namespace realtime;
    local_simulation authority;
    const open_terrain terrain;
    const auto walker = authority.create_entity( entity_kind::npc, { 0.5, 0.5, 0 } );
    const auto blocker = authority.create_entity( entity_kind::monster, { 5.5, 0.5, 0 } );
    const int layout = GENERATE( 0, 1, 2, 3 );
    if( layout == 1 ) {
        authority.create_entity( entity_kind::npc, { 0.5, 10.5, 0 } );
    } else if( layout == 2 ) {
        authority.create_entity( entity_kind::npc, { 5.5, -7.5, 0 } );
    } else if( layout == 3 ) {
        authority.create_entity( entity_kind::npc, { 2.5, 0.5, 1 } );
    }
    const auto next = authority.move_actor( walker, 7, 0, terrain );
    REQUIRE( next );
    CHECK( next->x == Approx( 4.9 ).margin( 1e-6 ) );
    REQUIRE( authority.remove_entity( blocker ) );
    const auto free_stride = authority.move_actor( walker, 2, 0, terrain );
    REQUIRE( free_stride );
    CHECK( free_stride->x == Approx( 6.9 ).margin( 1e-6 ) );
}

TEST_CASE( "realtime_actor_columns_survive_entity_table_growth_and_relocation",
           "[realtime_session][realtime_performance][nogame]" )
{
    using namespace realtime;
    local_simulation authority;
    const open_terrain terrain;
    const auto walker = authority.create_entity( entity_kind::npc, { 0.5, -3.5, 2 } );
    const auto blocker = authority.create_entity( entity_kind::monster, { 0.5, 1.1, 2 } );
    // Sweep the whole column, including empty rows and co-occupants.
    authority.create_entity( entity_kind::monster, { 0.5, -2.5, 1 } );
    authority.create_entity( entity_kind::monster, { 0.5, -2.5, 3 } );
    const auto second = authority.create_entity( entity_kind::monster, { 0.5, 1.9, 2 } );
    for( int i = 0; i < 1024; ++i ) {
        authority.create_entity( entity_kind::monster, { 10.5 + i, 0.5, 2 } );
    }
    auto next = authority.move_actor( walker, 0, 8, terrain );
    REQUIRE( next );
    CHECK( next->y == Approx( 0.5 ).margin( 1e-6 ) );
    REQUIRE( authority.remove_entity( blocker ) );
    next = authority.move_actor( walker, 0, 2, terrain );
    REQUIRE( next );
    CHECK( next->y == Approx( 1.3 ).margin( 1e-6 ) );
    REQUIRE( authority.set_position( second, { 0.5, 1.9, -1 } ) );
    next = authority.move_actor( walker, 0, 2, terrain );
    REQUIRE( next );
    CHECK( next->y == Approx( 3.3 ).margin( 1e-6 ) );
    const region_bounds region{ { -1, -5, -2 }, { 2, 5, 4 } };
    const auto result = authority.snapshot( {}, { region } );
    REQUIRE( result.entities.size() == 4 );
    CHECK( result.entities.count( blocker ) == 0 );
    CHECK( result.entities.at( second ).position.z == -1 );
    CHECK( result.entities.at( walker ).position == *next );
}

TEST_CASE( "realtime_dense_actor_collision_benchmark", "[.][benchmark][realtime_performance][nogame]" )
{
    using namespace realtime;
    local_simulation authority;
    const open_terrain terrain;
    std::vector<std::pair<entity_id, world_position>> movers;
    for( int y = 0; y < 32; ++y ) {
        for( int x = 0; x < 32; x += 2 ) {
            const world_position start{ x + 0.5, y + 0.5, 0 };
            const entity_id actor = authority.create_entity( entity_kind::monster, start );
            authority.create_entity( entity_kind::monster, { x + 1.5, y + 0.5, 0 } );
            movers.emplace_back( actor, start );
        }
    }
    const auto &[first, start] = movers.front();
    const auto moved = authority.move_actor( first, 0.5, 0.0, terrain );
    REQUIRE( moved );
    REQUIRE( moved->x == Approx( start.x + 0.4 ).margin( 1e-6 ) );
    REQUIRE( authority.set_position( first, start ) );

    BENCHMARK( "512 sweeps and position resets among 1024 packed actors" ) {
        double travel = 0;
        for( const auto &[actor, origin] : movers ) {
            const auto end = authority.move_actor( actor, 0.5, 0.0, terrain );
            travel += end->x - origin.x;
            authority.set_position( actor, origin );
        }
        return travel;
    };
}


// Screen presentation samples the existing simulation action clock and deadline.
TEST_CASE( "realtime_attack_bar_reaches_ready_at_the_native_deadline", "[realtime_attack_bar]" )
{
    using namespace std::chrono_literals;
    CHECK_FALSE( realtime::attack_progress( 100ms, std::nullopt, 700ms ) );
    CHECK_FALSE( realtime::attack_progress( 100ms, 100ms, 100ms ) );
    CHECK( realtime::attack_progress( 100ms, 100ms, 700ms ) == 0.f );
    CHECK( realtime::attack_progress( 400ms, 100ms, 700ms ) == .5f );
    CHECK( realtime::attack_progress( 700ms, 100ms, 700ms ) == 1.f );
    CHECK( realtime::attack_progress( 849ms, 100ms, 700ms ) == 1.f );
    CHECK_FALSE( realtime::attack_progress( 850ms, 100ms, 700ms ) );
    CHECK( realtime::attack_progress( 700ms, 700ms, 750ms ) == 0.f );
}
