#if defined(_WIN32) && defined(TILES) && defined(ENABLE_FP3D)

#include "cata_catch.h"
#include "cata_scope_helpers.h"
#include "fp3d_identity.h"
#include "flexbuffer_cache.h"
#include "fp3d_admission.h"
#include "worldfactory.h"
#include "mod_manager.h"
#include "magic.h"
#include "magic_spell_effect_helpers.h"
#include "cached_options.h"
#include "damage.h"
#include "options_helpers.h"
#include "projectile.h"
#include "messages.h"
#include "fp3d_snapshot.h"
#include "fp3d_iris_block_light.h"
#include "fp3d_peer_scene.h"
#include "fp3d_peer_vehicles.h"
#include "fp3d_net_channel.h"
#include "path_info.h"
#include "cata_path.h"
#include "fp3d_multiplayer_characters.h"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>

#include "fp3d_spawn.h"

#include "activity_actor_definitions.h"
#include "clzones.h"
#include "auto_pickup.h"
#include "basecamp.h"
#include "event_bus.h"
#include "event_subscriber.h"
#include "field_type.h"
#include "avatar.h"
#include "fp3d_hotbar.h"
#include "fp3d_light_lab.h"
#include "veh_appliance.h"
#include "veh_type.h"
#include "fp3d_peer_inventory.h"
#include "cata_imgui.h"
#include "fp3d_modern_ui.h"
#include "fp3d_trade.h"
#include "character_id.h"
#include "character_martial_arts.h"
#include "bionics.h"
#include "faction.h"
#include "global_vars.h"
#include "mutation.h"
#include "fp3d_guest.h"
#include "json_loader.h"
#include "json.h"
#include <sstream>
#include "flexbuffer_json.h"
#include "profession.h"
#include "scenario.h"

#include "construction.h"
#include "map.h"
#include "pocket_type.h"
#include "map_helpers.h"
#include "monster.h"
#include "npc.h"
#include "npc_speech.h"
#include "npctalk.h"
#include "realtime_hearing.h"
#include "realtime_item_work.h"
#include "realtime_spell_cast.h"
#include "realtime_robot.h"
#include "recipe.h"
#include "uistate.h"
#include "skill.h"
#include "mission.h"
#include "mission_companion.h"
#include "output.h"
#include "mapdata.h"
#include "omdata.h"
#include "overmap.h"
#include "overmapbuffer.h"
#include "mapbuffer.h"
#include "vehicle.h"
#include "vehicle_selector.h"
#include "vpart_position.h"

#include "game.h"
#include "player_helpers.h"
#include "realtime_messages.h"
#include "realtime_player_simulation.h"
#include "realtime_regions.h"
#include "fp3d_projectile_fx.h"
#include "current_map.h"
#include "scent_map.h"
#include "realtime_scent.h"
#include "sounds.h"
#include "timed_event.h"
#include "trap.h"
#include "weather.h"
#include "weather_type.h"
#include "weather_gen.h"
#include "realtime_weather.h"
#include "rng.h"
#include "creature_tracker.h"

#include "fp3d_peer_view.h"
#include "fp3d_input.h"
#include "fp3d_respawn.h"
#include "fp3d_item_registry.h"

#include "fp3d_room_chat.h"
#include <SDL3/SDL.h>

TEST_CASE( "gameplay_digest_covers_world_options_and_ordered_mods", "[direct_lobby][mp_rules]" )
{
    using fp3d_multiplayer::room_rules;
    WORLD world( "mp-digest-" + fp3d_identity::uuid() );
    world.active_mod_order = { mod_id( "dda" ), mod_id( "test_data" ) };
    CHECK( room_rules( world ).empty() );
    world.load_options( json_loader::from_string( R"([
        {"name":"WORLD_SIMULATION_MODE","value":"modern_realtime"},
        {"name":"REALTIME_DAY_MINUTES","value":"50"},
        {"name":"CITY_SIZE","value":"4"}
    ])" ).get_array() );
    const auto base = room_rules( world );
    REQUIRE_FALSE( base.empty() );
    world.WORLD_OPTIONS.rehash( world.WORLD_OPTIONS.bucket_count() * 2 );
    CHECK( room_rules( world ) == base );
    world.WORLD_OPTIONS.at( "CITY_SIZE" ).setValue( 6 );
    CHECK( room_rules( world ) != base );
    world.WORLD_OPTIONS.at( "CITY_SIZE" ).setValue( 4 );
    std::swap( world.active_mod_order[0], world.active_mod_order[1] );
    CHECK( room_rules( world ) != base );
    world.active_mod_order = { mod_id( "missing_realtime_test_mod" ) };
    CHECK( room_rules( world ).empty() );
}

TEST_CASE( "rejoin_only_resumes_the_original_room_and_character", "[direct_lobby][mp_rejoin]" )
{
    using namespace fp3d_multiplayer;
    const auto provider = GENERATE( method::lan, method::ip, method::eos );
    const rejoin_target target{ provider, "endpoint", "session", "host", "owner", "nickname",
                                "world", "character", "rules" };
    lobby_view lobby;
    lobby.code = target.code;
    lobby.session_id = target.session;
    lobby.members = { { "one", true, false, target.host, "host-connection" },
                      { "two", false, true, target.owner, "new-connection" } };
    REQUIRE( target.matches( provider, lobby ) );
    CHECK_FALSE( target.matches( provider == method::eos ? method::lan : method::eos, lobby ) );
    auto other = lobby;
    other.session_id = "reopened";
    CHECK_FALSE( target.matches( provider, other ) );
    other = lobby;
    other.members[0].player_id = "replacement";
    CHECK_FALSE( target.matches( provider, other ) );
    other = lobby;
    other.members[1].player_id = "different";
    CHECK_FALSE( target.matches( provider, other ) );
    other = lobby;
    other.members[1].self = false;
    CHECK_FALSE( target.matches( provider, other ) );
    character_record own;
    own.id = target.character;
    own.awaiting_respawn = true;
    CHECK( target.offered( target.world, { own } ) );
    CHECK_FALSE( target.offered( target.world, { own, own } ) );
    CHECK_FALSE( target.offered( "other", { own } ) );
    CHECK_FALSE( target.offered( target.world, {} ) );
    own.id = "new";
    CHECK_FALSE( target.offered( target.world, { own } ) );
}

TEST_CASE( "guest_vehicle_and_rider_share_the_pose_clock", "[direct_lobby][mp_car]" )
{
    using namespace fp3d_multiplayer;
    peer_view view;
    auto car = std::make_shared<fp3d_vehicle::vehicle_view>();
    car->origin = tripoint_abs_ms( 10, 10, 0 );
    car->render_identity = 17;
    car->continuous = true;
    view.terrain.vehicles.emplace( 17, car );
    const auto packet = [&]( int tick, const std::string &rows ) {
        return view.apply_poses( "{\"tick\":" + std::to_string( tick ) +
                                 R"(,"version":49,"players":[{"id":3,"x":12.5,"y":10.5,"z":0,"name":"QA","left":false,"layers":["player_male"],"posture":32,"rider":[17,1,0]}],"chassis_motion":)" +
                                 rows + "}" );
    };
    REQUIRE( packet( 1, "[[17,10.5,10.5,350,0,0,0]]" ) );
    REQUIRE( packet( 2, "[[17,11.5,10.5,10,0,0,0]]" ) );
    REQUIRE_FALSE( packet( 3, "[[17,12,10,5,0,0,0],[17,12,10,5,0,0,0]]" ) );
    REQUIRE( view.tick == 2 );
    auto display = view.players;
    const auto &sample = view.current_chassis.at( 17 );
    const auto duration = std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                              std::chrono::duration<double>( sample.seconds ) );
    view.project_vehicles( display, sample.received + duration / 2 );
    const auto &pose = view.visual_chassis.at( 17 );
    CHECK( pose.x == Approx( 11.0 ) );
    CHECK( pose.heading == Approx( 360.0 ) );
    CHECK( std::hypot( display.front().x - pose.x, display.front().y - pose.y ) == Approx( 1.0 ) );
    CHECK( view.players.front().x == Approx( 12.5 ) );
    auto scene = capture_peer_scene( view, display, true );
    REQUIRE( scene.vehicles.size() == 1 );
    CHECK( scene.vehicles.front().root_offset[0] == Approx( .5 ) );
    view.project_vehicles( display, sample.received + 2 * duration );
    REQUIRE( update_peer_offsets( scene, view, display ) );
    CHECK( scene.vehicles.front().root_offset[0] == Approx( 1.0 ) );
    CHECK( car->root_offset[0] == 0.0f );
    CHECK( car->angle_degrees == 0.0f );
}

TEST_CASE( "split_vehicle_packets_keep_separate_clocks_and_seated_offsets",
           "[mp_view][mp_car][mp_convoy][mp_channel]" )
{
    using namespace fp3d_multiplayer;
    using namespace fp3d_net;
    using namespace std::chrono_literals;
    peer_view view;
    for( int i = 0; i < 3; ++i ) {
        auto car = std::make_shared<fp3d_vehicle::vehicle_view>();
        car->origin = tripoint_abs_ms( 10, 10 + 5 * i, 0 );
        car->render_identity = 17 + i;
        car->continuous = true;
        view.terrain.vehicles.emplace( 17 + i, car );
    }
    const auto reliable = [&]( int tick, const std::string &rows ) {
        return view.apply_poses( "{\"tick\":" + std::to_string( tick ) +
                                 R"(,"version":49,"players":[{"id":3,"x":11.75,"y":10.5,"z":0,"name":"QA","left":false,"layers":["player_male"],"posture":32,"rider":[17,1,0]}],"chassis_motion":)" +
                                 rows + "}" );
    };
    REQUIRE( reliable( 1, "[[17,10.5,10.5,0,0,0,0],[18,10.5,15.5,0,0,0,0],[19,10.5,20.5,0,0,0,0]]" ) );
    auto display = view.players;
    const auto send = [&]( fast_kind kind, std::uint64_t tick, motion row ) {
        motion_batch batch;
        batch.rows.push_back( row );
        view.apply_fast( { kind, tick, encode_motion( kind, batch ) }, 0 );
    };
    const auto car = fast_kind::vehicles;
    send( car, 5, { 17, 12.5, 10.5, 0, false, 0, 90 } );
    const auto arrival = view.current_chassis.at( 17 ).received;
    send( car, 3, { 18, 11.5, 15.5 } );
    send( car, 5, { 19, 13, 20.5 } );
    send( car, 5, { 17, 10, 10 } );
    send( car, 4, { 17, 11, 10 } );
    send( car, 6, { 99, 11, 10 } );
    REQUIRE( view.current_chassis.size() == 3 );
    CHECK( view.current_chassis.at( 17 ).received == arrival );
    CHECK( view.current_chassis.at( 18 ).stamp == 3 );
    view.project_vehicles( display, arrival + 1s );
    CHECK( view.visual_chassis.at( 17 ).heading == Approx( 90 ) );
    CHECK( view.visual_chassis.at( 18 ).x == Approx( 11.5 ) );
    CHECK( view.visual_chassis.at( 19 ).x == Approx( 13 ) );
    // Lost rider packet: a 90-degree turn must rotate the fractional cabin offset too.
    CHECK( display.front().x == Approx( 12.5 ) );
    CHECK( display.front().y == Approx( 11.75 ) );
    CHECK( view.players.front().x == Approx( 11.75 ) );
    // A late reliable baseline must still repair the missed update for the second car.
    REQUIRE( reliable( 4, "[[17,10.5,10.5,0,0,0,0],[18,12,15.5,0,0,0,0]]" ) );
    CHECK( view.current_chassis.at( 17 ).stamp == 5 );
    CHECK( view.current_chassis.at( 18 ).stamp == 4 );
    CHECK( view.current_chassis.at( 19 ).stamp == 5 );
    send( fast_kind::players, 5, { 3, 12.5, 11.875 } );
    send( fast_kind::players, 6, { 3, 13, 11.625 } );
    view.project_vehicles( display, arrival + 1s );
    CHECK( display.front().x == Approx( 12.5 ) );
    CHECK( display.front().y == Approx( 11.875 ) );
    send( car, 6, { 17, 13, 10.5, 0, false, 0, 90 } );
    view.project_vehicles( display, arrival + 1s );
    CHECK( display.front().x == Approx( 13 ) );
    CHECK( display.front().y == Approx( 11.625 ) );
    REQUIRE( reliable( 7, "[]" ) );
    CHECK( view.current_chassis.empty() );
    // A new driver can appear before the first vehicle datagram. Do not
    // treat a stale player coordinate as a walking offset at the controls.
    REQUIRE( view.apply_poses(
                 R"({"tick":8,"version":49,"players":[{"id":3,"x":11.45,"y":10.5,"z":0,"name":"QA","left":false,"layers":["player_male"],"posture":64,"rider":[17,1,0]}]})" ) );
    send( car, 9, { 17, 11.5, 10.5, 0, false, 0, 90 } );
    display = view.players;
    view.project_vehicles( display, view.current_chassis.at( 17 ).received + 1s );
    CHECK( display.front().x == Approx( 11.5 ) );
    CHECK( display.front().y == Approx( 11.5 ) );
    CHECK( view.players.front().x == Approx( 11.45 ) );
}

TEST_CASE( "distant_creature_movement_defers_without_delaying_damage_or_visibility",
           "[direct_lobby][mp_view]" )
{
    using namespace fp3d_multiplayer;
    clear_map();
    clear_avatar();
    set_time_to_day();
    auto &here = get_map();
    const tripoint_bub_ms tile( 61, 60, 0 );
    auto &viewer = get_avatar();
    viewer.setpos( here, tile );
    auto &animal = spawn_test_monster( "mon_zombie", tile + tripoint( 14, 0, 0 ) );
    animal.set_realtime_entity_id( 73 );
    animal.set_realtime_tile_position( .25, .5 );
    viewer.recalc_sight_limits();
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    const auto first = creature_frame::capture( viewer, 1 );
    REQUIRE( first.rows.count( 73 ) == 1 );
    animal.set_realtime_tile_position( .75, .5 );
    const auto deferred = creature_frame::capture( viewer, 2, &first );
    CHECK( deferred.rows == first.rows );
    const auto fresh = creature_frame::capture( viewer, 3 );
    CHECK( fresh.rows != first.rows );
    peer_view client;
    REQUIRE( client.apply_creatures( first.encode( {} ) ) );
    peer_pose player;
    player.x = viewer.pos_abs().x() + .5;
    player.y = viewer.pos_abs().y() + .5;
    client.players.push_back( player );
    client.creatures.at( 73 ).motion.started -= std::chrono::milliseconds( 300 );
    REQUIRE( client.apply_creatures( fresh.encode( first ) ) );
    const auto started = client.creatures.at( 73 ).motion.started;
    CHECK( client.creature_position( client.creatures.at( 73 ), .15 ).first ==
           Approx( animal.pos_abs().x() + .5 ) );
    animal.set_realtime_tile_position( .85, .5 );
    const auto unchanged = creature_frame::capture( viewer, 4, &fresh );
    REQUIRE( client.apply_creatures( unchanged.encode( fresh ) ) );
    CHECK( client.creatures.at( 73 ).motion.started == started );
    animal.set_hp( animal.get_hp() - 1 );
    const auto hurt = creature_frame::capture( viewer, 5, &unchanged );
    REQUIRE( hurt.positions.count( 73 ) );
    CHECK( hurt.positions.at( 73 ).x == Approx( animal.pos_abs().x() + .85 ) );
    here.ter_set( tile + tripoint::east, ter_id( "t_wall" ) );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    CHECK( creature_frame::capture( viewer, 6, &hurt ).rows.count( 73 ) == 0 );
    clear_map();
}

TEST_CASE( "multiplayer_visible_creature_updates_are_atomic_and_personal", "[direct_lobby][mp_view]" )
{
    using namespace fp3d_multiplayer;
    clear_map();
    clear_avatar();
    auto &here = get_map();
    const tripoint_bub_ms tile( 61, 60, 0 );
    get_avatar().setpos( here, tripoint_bub_ms( 40, 40, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setpos( here, tile );
    here.ter_set( tile, ter_id( "t_floor" ) );
    here.ter_set( tile + tripoint::east, ter_id( "t_floor" ) );
    here.build_map_cache( 0, true );
    auto &animal = spawn_test_monster( "mon_cat", tile + tripoint::east );
    animal.set_realtime_entity_id( 75 );
    animal.set_realtime_tile_position( .35, .5 );
    REQUIRE( animal.has_special( "scratch" ) );
    animal.set_special( "scratch", 7 );
    peer_view client;
    const auto baseline = creature_frame::capture( guest, 12 );
    const auto first = baseline.encode( {} );
    REQUIRE( client.apply_creatures( first ) );
    peer_view cache;
    REQUIRE( cache.apply_creatures( first ) );
    const auto still = creature_frame::capture( guest, 13 );
    const auto idle = still.encode( baseline );
    CHECK( idle.find( "mon_cat" ) == std::string::npos );
    CHECK( idle.size() < first.size() );
    REQUIRE( cache.apply_creatures( idle ) );
    REQUIRE( cache.creatures.count( 75 ) == 1 );
    CHECK_FALSE( cache.apply_creatures( R"({"tick":14,"base":12,"z":0,"actors":[],"removed":[75]})" ) );
    CHECK_FALSE( cache.apply_creatures( R"({"tick":14,"base":13,"z":0,"actors":[],"removed":[75,75]})" ) );
    CHECK_FALSE( cache.apply_creatures( R"({"tick":14,"base":13,"z":1,"actors":[]})" ) );
    CHECK( cache.creature_tick == 13 );
    REQUIRE( cache.creatures.count( 75 ) == 1 );
    REQUIRE( client.creatures.count( 75 ) == 1 );
    CHECK( client.creatures.at( 75 ).layers.front() == "mon_cat" );
    CHECK( client.creatures.at( 75 ).x == Approx( animal.pos_abs().x() + .35 ) );
    const auto &sample = client.creatures.at( 75 );
    CHECK( sample.attitude == Creature::attitude_raw_string( animal.attitude_to( guest ) ) );
    REQUIRE( sample.specials.count( "scratch" ) );
    CHECK( sample.specials.at( "scratch" ).cooldown == 7 );
    CHECK( sample.specials.at( "scratch" ).enabled );
    animal.disable_special( "scratch" );
    animal.set_realtime_tile_position( .65, .5 );
    animal.set_hp( animal.get_hp() - 2 );
    REQUIRE( client.apply_creatures( capture_creatures( guest, 13 ) ) );
    const auto &moved = client.creatures.at( 75 );
    CHECK_FALSE( moved.specials.at( "scratch" ).enabled );
    CHECK( client.creature_position( moved, .05 ).first == Approx( animal.pos_abs().x() + .5 ) );
    CHECK( client.creature_position( moved, .3 ).first == Approx( moved.x ) );
    CHECK_FALSE( client.apply_creatures( R"({"tick":14,"z":0,"actors":[
        [75,1,1,false,["mon_cat"],12,12,150,"",[],{"attitude":"neutral","specials":[["scratch",-3,true]]}]]})" ) );
    CHECK( client.creature_tick == 13 );
    const auto changed = creature_frame::capture( guest, 14 );
    REQUIRE( cache.apply_creatures( changed.encode( still ) ) );
    REQUIRE( cache.hits.size() == 1 );
    CHECK( cache.hits.front().damage == 2 );
    REQUIRE( client.hits.size() == 1 );
    CHECK( client.hits.front().damage == 2 );
    CHECK( client.hits.front().entity == 75 );
    client.add_hit( 0, 3, 50, 60 );
    CHECK( client.hits.size() == 2 );
    CHECK_FALSE( client.apply_creatures( first ) );
    CHECK_FALSE( client.apply_creatures( R"({"tick":14,"z":0,"actors":[[1]]})" ) );
    CHECK( client.creature_tick == 13 );
    REQUIRE( client.creatures.count( 75 ) == 1 );
    guest.setpos( here, tile + tripoint::west );
    here.ter_set( tile, ter_id( "t_wall" ) );
    here.build_map_cache( 0, true );
    REQUIRE( client.apply_creatures( capture_creatures( guest, 14 ) ) );
    const auto hidden = creature_frame::capture( guest, 15 );
    REQUIRE( cache.apply_creatures( hidden.encode( changed ) ) );
    CHECK( cache.creatures.empty() );
    CHECK( cache.hits.empty() );
    CHECK( client.creatures.empty() );
    REQUIRE( client.hits.size() == 1 );
    CHECK( client.hits.front().entity == 0 );
    guest.setpos( here, tile + tripoint::below );
    const auto underground = creature_frame::capture( guest, 16 );
    CHECK( underground.encode( hidden ).find( "base" ) == std::string::npos );
    REQUIRE( cache.apply_creatures( underground.encode( hidden ) ) );
    REQUIRE( client.apply_creatures( capture_creatures( guest, 15 ) ) );
    CHECK( client.creatures.empty() );
    clear_map();
}

TEST_CASE( "multiplayer_npc_appearance_uses_viewer_tiles_and_visibility", "[direct_lobby][mp_npc]" )
{
    using namespace fp3d_multiplayer;
    clear_avatar();
    clear_map();
    clear_npcs();
    const on_out_of_scope cleanup( []() { clear_npcs(); } );
    set_time_to_day();
    auto &here = get_map();
    auto &viewer = get_avatar();
    viewer.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    npc &ally = spawn_npc( point_bub_ms( 64, 65 ), "test_talker" );
    ally.set_realtime_entity_id( 351 );
    ally.set_wielded_item( item( itype_id( "rock" ) ) );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    peer_view peer;
    REQUIRE( peer.apply_creatures( capture_creatures( viewer, 51 ) ) );
    REQUIRE( peer.creatures.count( 351 ) == 1 );
    const auto &actor = peer.creatures.at( 351 );
    REQUIRE( actor.outfit );
    CHECK( actor.outfit->base == ( ally.male ? "npc_male" : "npc_female" ) );
    CHECK( actor.attitude == Creature::attitude_raw_string( ally.attitude_to( viewer ) ) );
    CHECK( actor.following == ally.is_following() );
    CHECK( actor.guarding == ally.is_guarding() );
    CHECK( std::any_of( actor.outfit->overlays.begin(), actor.outfit->overlays.end(),
    []( const auto &layer ) {
        return layer.first == "wielded_rock";
    } ) );
    peer_pose self;
    self.id = 1;
    self.layers = { "player_male" };
    self.x = viewer.pos_abs().x() + .5;
    self.y = viewer.pos_abs().y() + .5;
    const auto pos = ally.pos_abs();
    auto &tile = peer.terrain.cells[{ pos.x(), pos.y() }];
    tile.first = "t_floor";
    const auto scene = capture_peer_scene( peer, { self }, true );
    REQUIRE( scene.sprites.size() == 2 );
    const auto &image = scene.sprites.back();
    CHECK_FALSE( image.is_avatar );
    CHECK( image.creature_entity_id == 351 );
    CHECK( image.overlays == actor.outfit->overlays );
    tile.remembered = true;
    CHECK( capture_peer_scene( peer, { self }, true ).sprites.size() == 1 );
}

TEST_CASE( "multiplayer_live_layers_are_removed_in_memory", "[direct_lobby][mp_map]" )
{
    fp3d_multiplayer::peer_map state;
    REQUIRE( state.apply( R"({"base":0,"version":1,"z":0,"cells":[
        [3,4,"t_floor","","",0,0,"",0,false,"tr_beartrap","fd_smoke",2]]})", true ) );
    const auto pos = std::make_pair( 3, 4 );
    CHECK( state.cells.at( pos ).intensity == 2 );
    CHECK( state.cells.at( pos ).trap_id == "tr_beartrap" );
    CHECK_FALSE( state.apply( R"({"base":1,"version":2,"z":0,"cells":[
        [3,4,"t_floor","","",0,0,"",0,true,"tr_beartrap","fd_smoke",2]]})", false ) );
    CHECK( state.version == 1 );
    REQUIRE( state.apply( R"({"base":1,"version":2,"z":0,"cells":[
        [3,4,"t_floor","","",0,0,"",0,true]]})", false ) );
    CHECK( state.cells.at( pos ).trap_id.empty() );
    CHECK( state.cells.at( pos ).field_id.empty() );
    CHECK( state.cells.at( pos ).intensity == 0 );
}

TEST_CASE( "player_markers_are_distinct_and_relative_to_the_camera", "[mp_chat][mp_marker]" )
{
    namespace chat = fp3d_multiplayer::chat;
    const on_out_of_scope close( [] { chat::clear(); } );
    chat::begin( "host" );
    std::vector<chat::player_row> rows{
        { "QA", true, false, chat::presence::online, 0, 0, 71, 57.1f, 0.f },
        { "QA", false, true, chat::presence::online, 10, 0, 72 },
        { "远方", false, false, chat::presence::asleep, 11, 0, 73, 0.f, 0.f, -1 },
        { "Away", false, false, chat::presence::respawn, 8, 0, 74 }
    };
    chat::assign_colors( rows );
    for( size_t i = 0; i < rows.size(); ++i ) {
        REQUIRE( rows[i].color > 0 );
        for( size_t j = 0; j < i; ++j ) {
            CHECK( rows[i].color != rows[j].color );
        }
    }
    const auto first = rows[0].color;
    chat::assign_colors( rows );
    REQUIRE( chat::receive_players( chat::encode_players( rows ) ) );
    const auto &players = chat::players();
    REQUIRE( players.size() == 4 );
    CHECK( players[0].color == first );
    CHECK( players[0].trackable() );
    CHECK( players[0].entity == 71 );
    CHECK_FALSE( players[1].trackable() );
    CHECK( players[2].trackable() );
    CHECK_FALSE( players[3].trackable() );
    CHECK( players[3].entity == 0 );
    CHECK( chat::screen_direction( players[0], 0 )[0] == Approx( 1.0 ) );
    CHECK( chat::screen_direction( players[0], 90 )[1] == Approx( -1.0 ) );
    CHECK( chat::screen_direction( players[0], 180 )[0] == Approx( -1.0 ) );
    CHECK( chat::screen_direction( players[2], 0 )[1] == Approx( 1.0 ) );
    rows[0].floors = 512;
    CHECK_FALSE( chat::receive_players( chat::encode_players( rows ) ) );
    CHECK( chat::players()[0].color == first );
}

TEST_CASE( "multiplayer_room_capacity_matches_roster_work_and_motion", "[direct_lobby][mp_room_count]" )
{
    using namespace fp3d_net;
    namespace chat = fp3d_multiplayer::chat;
    const on_out_of_scope close( [] { chat::clear(); } );
    chat::begin( "host" );
    std::vector<chat::player_row> rows;
    motion_batch batch;
    REQUIRE( max_members == 10 );
    for( unsigned i = 0; i < max_members; ++i ) {
        rows.push_back( { "QA" + std::to_string( i ), i == 0, i == 1, chat::presence::online, 20 } );
        batch.rows.push_back( { i + 1, i + .5, 5.5 } );
    }
    chat::assign_colors( rows );
    REQUIRE( chat::receive_players( chat::encode_players( rows ) ) );
    std::set<int> colors;
    for( const auto &player : chat::players() ) {
        CHECK( player.color != 0 );
        CHECK( colors.insert( player.color ).second );
    }
    CHECK( colors.size() == max_members );
    rows.push_back( { "extra", false, false, chat::presence::waiting, -1 } );
    CHECK_FALSE( chat::receive_players( chat::encode_players( rows ) ) );
    CHECK( chat::players().size() == max_members );

    const auto packet = encode_motion( fast_kind::players, batch );
    REQUIRE( packet.size() == 316 );
    const auto unpacked = decode_motion( fast_kind::players, packet );
    REQUIRE( unpacked );
    CHECK( unpacked->rows.size() == max_members );
    CHECK( unpacked->rows.back().id == max_members );
    batch.rows.push_back( { 11, 11.5, 5.5 } );
    CHECK( encode_motion( fast_kind::players, batch ).empty() );
    CHECK_FALSE( decode_motion( fast_kind::players, packet + packet.substr( 16, 30 ) ) );

    const auto poses = []( int count, int crew, int tick ) {
        std::ostringstream out;
        out << R"({"tick":)" << tick << R"(,"version":1,"players":[)";
        for( int i = 1; i <= count; ++i ) {
            if( i > 1 ) {
                out << ",";
            }
            out << R"({"id":)" << i << R"(,"x":)" << i << R"(,"y":5,"z":0,"name":"QA","left":false,)"
                << R"("job":"ACT_CRAFT","assignment":1,"helping":0,"crew":)" << crew
                << R"(,"base":"player_male","male":true,"outfit":[]})";
        }
        return out.str() + "]}";
    };
    fp3d_multiplayer::peer_view view;
    REQUIRE( view.apply_poses( poses( 10, 10, 1 ) ) );
    REQUIRE( view.players.size() == max_members );
    CHECK( view.players.back().job.participants == 10 );
    CHECK_FALSE( view.apply_poses( poses( 10, 11, 2 ) ) );
    CHECK_FALSE( view.apply_poses( poses( 11, 10, 2 ) ) );
    CHECK( view.players.size() == max_members );
}

TEST_CASE( "multiplayer_chat_is_scoped_and_filters_input", "[direct_lobby][mp_chat]" )
{
    namespace chat = fp3d_multiplayer::chat;
    const on_out_of_scope clear( [] { chat::clear(); } );
    chat::begin( "host" );
    const std::vector<chat::player_row> roster{
        { "QA", true, false, chat::presence::online, 0 },
        { "QA", false, true, chat::presence::asleep, 51 },
        { "Guest", false, false, chat::presence::creating, 82 }
    };
    REQUIRE( chat::receive_players( chat::encode_players( roster ) ) );
    REQUIRE( chat::players().size() == 3 );
    CHECK( chat::players().front().host );
    CHECK( chat::players()[1].self );
    CHECK( chat::players()[1].ping == 51 );
    CHECK( chat::players()[2].status == chat::presence::creating );
    auto invalid = roster;
    invalid[2].self = true;
    CHECK_FALSE( chat::receive_players( chat::encode_players( invalid ) ) );
    CHECK_FALSE( chat::receive_players( "[]" ) );
    CHECK( chat::valid_text( "你好，世界！中文 + English" ) );
    CHECK_FALSE( chat::valid_text( "  " ) );
    CHECK_FALSE( chat::valid_text( "line\nbreak" ) );
    CHECK_FALSE( chat::valid_text( std::string( 193, 'a' ) ) );
    const auto msg = R"({"name":"QA","time":"11:30","text":"hello"})";
    chat::accept( "host", R"({"name":"QA","time":"11:30","text":"你好","spoken":true,"entity":42})" );
    CHECK( chat::bubble( 42 ) == "你好" );
    CHECK( chat::bubble( 43 ).empty() );
    chat::accept( "host", R"({"name":"QA","time":"11:30","text":"同名","spoken":true,"entity":43})" );
    CHECK( chat::bubble( 43 ) == "同名" );
    CHECK( chat::bubble( 42 ) == "你好" );
    chat::begin( "host" );
    CHECK( chat::players().empty() );
    chat::accept( "forged", msg );
    CHECK( chat::lines( 60 ).empty() );
    for( int i = 0; i < 7; ++i ) {
        chat::accept( "host", msg );
    }
    CHECK( chat::lines( 60 ).size() == 5 );
    SDL_Event event{};
    event.type = SDL_EVENT_KEY_DOWN;
    event.key.key = SDLK_RETURN;
    {
        const auto panel = std::make_shared<int>( 0 );
        chat::block_input_while_open( panel );
        CHECK_FALSE( chat::input( event ) );
        event.key.key = SDLK_KP_ENTER;
        CHECK_FALSE( chat::input( event ) );
        CHECK_FALSE( chat::typing() );
    }
    event.key.key = SDLK_RETURN;
    REQUIRE( chat::input( event ) );
    CHECK( chat::typing() );
    event = {};
    event.type = SDL_EVENT_TEXT_EDITING;
    event.edit.text = "中文";
    REQUIRE( chat::input( event ) );
    CHECK( chat::lines( 60 ).back().text == "> 中文_" );
    event = {};
    event.type = SDL_EVENT_KEY_DOWN;
    event.key.key = SDLK_ESCAPE;
    CHECK( chat::input( event ) );
    CHECK_FALSE( chat::typing() );
    chat::clear();
    CHECK( chat::lines( 60 ).empty() );
}

TEST_CASE( "multiplayer_rejoin_and_life_events_belong_to_one_room", "[direct_lobby][mp_chat][mp_roster]" )
{
    namespace chat = fp3d_multiplayer::chat;
    const on_out_of_scope clear( [] { chat::clear(); } );
    chat::begin( {} );
    chat::joined( "owner-a", "character-a", "QA" );
    chat::departed( "owner-a", "character-a", "QA" );
    CHECK( chat::returning( "owner-a" ) );
    CHECK_FALSE( chat::returning( "owner-b" ) );
    chat::joined( "owner-b", "character-b", "QA" );
    CHECK( chat::returning( "owner-a" ) );
    chat::joined( "owner-a", "character-a", "改名" );
    CHECK_FALSE( chat::returning( "owner-a" ) );
    auto lines = chat::lines( 120, 15 );
    REQUIRE( lines.size() == 4 );
    CHECK( lines.back().text.find( "改名" ) != std::string::npos );
    CHECK( lines.back().text.find( "owner-a" ) == std::string::npos );
    CHECK( lines.back().text.find( "character-a" ) == std::string::npos );
    chat::observe_life( "owner-a", "改名", false );
    chat::observe_life( "owner-a", "改名", true );
    chat::observe_life( "owner-a", "改名", true );
    CHECK( chat::lines( 120, 15 ).size() == 5 );
    chat::observe_life( "owner-a", "改名", false );
    chat::observe_life( "owner-a", "改名", false );
    CHECK( chat::lines( 120, 15 ).size() == 6 );
    chat::departed( "owner-a", "character-a", "改名" );
    chat::begin( {} );
    CHECK_FALSE( chat::returning( "owner-a" ) );
    CHECK( chat::lines( 120, 15 ).empty() );
}

TEST_CASE( "room_chat_reconnect_restores_only_completed_lines", "[direct_lobby][mp_chat]" )
{
    namespace chat = fp3d_multiplayer::chat;
    const on_out_of_scope cleanup( [] { chat::clear(); } );
    chat::begin( "old" );
    const auto msg = R"({"name":"QA","time":"11:30","text":"你好","spoken":true,"entity":42})";
    chat::accept( "old", msg );
    REQUIRE( chat::bubble( 42 ) == "你好" );
    SDL_Event key{};
    key.type = SDL_EVENT_KEY_DOWN;
    key.key.key = SDLK_RETURN;
    REQUIRE( chat::input( key ) );
    REQUIRE( chat::typing() );
    auto history = chat::take_history();
    CHECK_FALSE( chat::active() );
    CHECK( chat::lines( 60 ).empty() );
    chat::begin( "reconnected", std::move( history ) );
    CHECK_FALSE( chat::typing() );
    CHECK( chat::bubble( 42 ).empty() );
    chat::accept( "old", msg );
    REQUIRE( chat::lines( 60 ).size() == 1 );
    CHECK( chat::lines( 60 ).front().text == "11:30  QA  你好" );
    chat::accept( "reconnected", msg );
    REQUIRE( chat::lines( 60 ).size() == 2 );
    chat::begin( "different" );
    CHECK( chat::lines( 60 ).empty() );
}

TEST_CASE( "multiplayer_chat_keeps_wrapped_history_outside_text_entry", "[direct_lobby][mp_chat]" )
{
    namespace chat = fp3d_multiplayer::chat;
    const on_out_of_scope clear( [] { chat::clear(); } );
    chat::begin( "host" );
    chat::accept( "host", R"({"name":"QA","time":"11:30","text":"abcdefghijklmno"})" );
    SDL_Event wheel{};
    wheel.type = SDL_EVENT_MOUSE_WHEEL;
    wheel.wheel.y = 1;
    CHECK_FALSE( chat::input( wheel ) );
    const auto recent = chat::lines( 8, 2 );
    REQUIRE( recent.size() == 2 );
    CHECK( recent.back().text == "no" );
    SDL_Event key{};
    key.type = SDL_EVENT_KEY_DOWN;
    key.key.key = SDLK_RETURN;
    REQUIRE( chat::input( key ) );
    REQUIRE( chat::input( wheel ) );
    const auto older = chat::lines( 8, 2 );
    REQUIRE( older.size() == 3 );
    CHECK( older.front().text != recent.front().text );
    chat::accept( "host", R"({"name":"QA","time":"11:31","text":"中文"})" );
    CHECK( chat::lines( 8, 2 ).front().text == older.front().text );
    key.key.key = SDLK_ESCAPE;
    REQUIRE( chat::input( key ) );
    CHECK_FALSE( chat::typing() );
    const auto idle = chat::lines( 60 );
    REQUIRE( idle.size() == 2 );
    CHECK( idle.front().text == "11:30  QA  abcdefghijklmno" );
    CHECK( idle.back().text == "11:31  QA  中文" );
    chat::clear();
    CHECK( chat::lines( 60 ).empty() );
}

TEST_CASE( "multiplayer_tile_memory_is_character_specific", "[direct_lobby][mp_view]" )
{
    using namespace fp3d_multiplayer;
    const auto id = fp3d_identity::uuid();
    const auto dir = PATH_INFO::user_dir_path() / ( "qa-memory-" + id );
    const auto folder = dir.get_unrelative_path();
    REQUIRE( std::filesystem::create_directories( folder / "multiplayer" ) );
    const on_out_of_scope cleanup( [&] {
        std::error_code ec;
        std::filesystem::remove_all( folder, ec );
    } );
    peer_map source;
    source.explored[{ 3, -4, -1 }] = { "t_floor", "f_chair" };
    source.explored[{ 3, -4, 0 }] = { "t_grass", "" };
    const tripoint_abs_omt distant( 70, -22, 0 );
    source.surveyed.insert( distant );
    source.memory_dirty = true;
    REQUIRE_FALSE( source.save_memory( dir, "../other" ) );
    REQUIRE( source.save_memory( dir, id ) );
    CHECK_FALSE( source.memory_dirty );
    peer_map restored;
    REQUIRE( restored.load_memory( dir, fp3d_identity::uuid() ) );
    CHECK( restored.explored.empty() );
    REQUIRE( restored.load_memory( dir, id ) );
    CHECK( restored.explored == source.explored );
    CHECK( restored.surveyed.size() == 3 );
    CHECK( restored.surveyed.count( distant ) == 1 );
    const auto data = R"({"base":0,"version":1,"z":0,"cells":[[3,-4,"t_grass","","",0,0,"",0,true],[3,-3,"t_pavement","","",0,0,"vp_frame#vertical",2,false]]})";
    REQUIRE( restored.apply( data, true ) );
    CHECK( restored.cells.at( { 3, -4 } ).remembered );
    CHECK( restored.cells.at( { 3, -3 } ).vehicle == "vp_frame#vertical" );
    CHECK( restored.cells.at( { 3, -3 } ).rotation == 2 );
}

TEST_CASE( "multiplayer_lighting_changes_preserve_the_action_target", "[direct_lobby][mp_view]" )
{
    fp3d_multiplayer::peer_map view;
    const std::pair<int, int> target{ 2, 3 };
    const auto full = R"({"base":0,"version":1,"z":-1,"cells":[[2,3,"t_floor",""]],"lighting":[[2,3,1,1]],"nv":true})";
    REQUIRE( view.apply( full, true ) );
    CHECK( view.night_vision );
    CHECK( view.cells.at( target ).covered );
    CHECK( view.cells.at( target ).light == lit_level::LOW );
    REQUIRE( view.apply( R"({"base":1,"version":2,"z":-1,"cells":[],"lighting":[[2,3,4,0]]})", false ) );
    CHECK( view.current_target( target, 1 ) );
    CHECK_FALSE( view.cells.at( target ).covered );
    CHECK( view.cells.at( target ).light == lit_level::BRIGHT );
    CHECK_FALSE( view.apply( R"({"base":2,"version":3,"z":-1,"cells":[],"lighting":[[2,3,5,1]]})", false ) );
    CHECK_FALSE( view.apply( R"({"base":2,"version":3,"z":-1,"cells":[],"lighting":[[7,3,1,1]]})", false ) );
    CHECK( view.version == 2 );
    REQUIRE( view.apply( R"({"base":2,"version":3,"z":-1,"cells":[[2,3,"t_wall",""]],"nv":false})", false ) );
    CHECK_FALSE( view.night_vision );
    CHECK( view.cells.at( target ).light == lit_level::BRIGHT );
    CHECK_FALSE( view.current_target( target, 1 ) );
    REQUIRE( view.apply( R"({"base":3,"version":4,"z":-1,"cells":[[2,3,"t_wall","","",0,0,"",0,true]]})", false ) );
    CHECK( view.cells.at( target ).light == lit_level::LIT );
    CHECK_FALSE( view.apply( R"({"base":4,"version":5,"z":-1,"cells":[],"lighting":[[2,3,1,1]]})", false ) );
}

TEST_CASE( "multiplayer_overmap_sightings_follow_map_deltas", "[direct_lobby][mp_view]" )
{
    fp3d_multiplayer::peer_map view;
    const tripoint_abs_omt a( -5, 7, 0 );
    const auto b = a + point( 1, 0 );
    REQUIRE( view.apply( R"({"base":0,"version":1,"z":0,"cells":[],"sightings":[[-5,7,5]]})", true ) );
    CHECK( view.sightings.at( a ) == ( fp3d_map::person | fp3d_map::horde ) );
    REQUIRE( view.apply( R"({"base":1,"version":2,"z":0,"cells":[],"sightings":[[-5,7,0],[-4,7,2]]})", false ) );
    CHECK_FALSE( view.sightings.count( a ) );
    CHECK( view.sightings.at( b ) == fp3d_map::large_horde );
    CHECK_FALSE( view.apply( R"({"base":2,"version":3,"z":0,"cells":[],"sightings":[[-4,7,0],[1,2,3]]})", false ) );
    CHECK( view.sightings.at( b ) == fp3d_map::large_horde );
    REQUIRE( view.apply( R"({"base":0,"version":4,"z":1,"cells":[]})", true ) );
    CHECK( view.sightings.empty() );
}

TEST_CASE( "multiplayer_visible_map_delta_and_recovery", "[direct_lobby][mp_view]" )
{
    fp3d_multiplayer::peer_map map;
    const auto full = R"({"base":0,"version":1,"z":0,"cells":[[9,-1,"t_floor",""],[10,-1,"t_wall",""]]})";
    const auto diff = R"({"base":1,"version":2,"z":0,"cells":[[9,-1],[10,-1,"t_door_o",""]]})";
    CHECK_FALSE( map.apply( diff, false ) );
    REQUIRE( map.apply( full, true ) );
    CHECK( map.cells.size() == 2 );
    REQUIRE( map.apply( diff, false ) );
    CHECK( map.cells.size() == 1 );
    CHECK( map.cells.at( { 10, -1 } ).first == "t_door_o" );
    const auto before = map.cells;
    CHECK_FALSE( map.apply( diff, false ) );
    CHECK_FALSE( map.apply( R"({"base":2,"version":3,"z":1,"cells":[]})", false ) );
    CHECK_FALSE( map.apply( R"({"base":2,"version":3,"z":0,"cells":[[10,-1],[1,2,""]]})", false ) );
    CHECK( map.version == 2 );
    CHECK( map.cells == before );
    REQUIRE( map.apply( full, true ) );
    CHECK( map.cells.size() == 2 );
    CHECK( map.version == 1 );

    fp3d_multiplayer::peer_view view;
    const auto poses = R"({"tick":42,"version":49,"players":[{"id":3,"x":1.25,"y":-0.5,"z":0,"name":"QA","left":false,"layers":["player_male"]}]})";
    REQUIRE( view.apply_poses( poses ) );
    const auto passenger = [&]( const std::string &extra ) {
        auto packet = std::string( poses );
        packet.insert( packet.find( R"("layers")" ), extra );
        return view.apply_poses( packet );
    };
    REQUIRE( passenger( R"("posture":32,"rider":[4295032834,-2,3],)" ) );
    CHECK( view.players.front().chassis == 4295032834ULL );
    CHECK( view.players.front().mount_x == -2 );
    CHECK_FALSE( passenger( R"("rider":[4,0,0],)" ) );
    CHECK_FALSE( passenger( R"("posture":64,"rider":[0,0,0],)" ) );
    CHECK_FALSE( passenger( R"("posture":32,"rider":[1,1,5000],)" ) );
    CHECK_FALSE( passenger( R"("posture":32,"rider":[1,1],)" ) );
    CHECK( view.players.front().chassis == 4295032834ULL );
    REQUIRE( view.apply_poses( poses ) );
    CHECK_FALSE( view.players.front().chassis );
    CHECK( view.players.front().x == 1.25 );
    REQUIRE( view.apply_poses( std::string( R"({"aim_range":12,"steadiness":0.75,)" ) +
                               ( poses + 1 ) ) );
    CHECK( view.aim_range == 12 );
    REQUIRE( view.steadiness );
    CHECK( *view.steadiness == 0.75f );
    CHECK_FALSE( view.apply_poses( std::string( R"({"aim_range":65,)" ) + ( poses + 1 ) ) );
    CHECK_FALSE( view.apply_poses( std::string( R"({"steadiness":-0.1,)" ) + ( poses + 1 ) ) );
    CHECK( view.aim_range == 12 );
    REQUIRE( view.apply_poses( std::string( R"({"attack_progress":0.25,)" ) + ( poses + 1 ) ) );
    CHECK_FALSE( view.steadiness );
    CHECK( view.aim_range == 0 );
    REQUIRE( view.attack_progress );
    CHECK( *view.attack_progress == .25f );
    CHECK_FALSE( view.apply_poses( std::string( R"({"attack_progress":1.1,)" ) + ( poses + 1 ) ) );
    CHECK( *view.attack_progress == .25f );
    REQUIRE( view.apply_poses( poses ) );
    CHECK_FALSE( view.attack_progress );
    REQUIRE( view.apply_poses( std::string( R"({"death_tick":1,"respawn_failed":false,"room_start":true,)" ) +
                               R"("respawn_targets":[{"id":3,"name":"Ally"}],)" + ( poses + 1 ) ) );
    CHECK( view.death_tick == 1 );
    CHECK( view.room_start );
    REQUIRE( view.living.size() == 1 );
    CHECK( view.living.front().first == 3 );
    CHECK( view.living.front().second == "Ally" );
    CHECK_FALSE( view.apply_poses( std::string( R"({"death_tick":9999,"respawn_failed":false,)" ) +
                                   R"("respawn_targets":[],)" + ( poses + 1 ) ) );
    CHECK( view.death_tick == 1 );
    CHECK( view.living.size() == 1 );
    REQUIRE( view.apply_poses( poses ) );
    CHECK_FALSE( view.death_tick );
    CHECK( view.living.empty() );
    CHECK_FALSE( view.room_start );
    CHECK_FALSE( view.apply_poses( R"({"tick":40,"version":47,"players":[]})" ) );
    CHECK( view.tick == 42 );
    const auto packet = []( const std::string &markers ) {
        return std::string( R"({"tick":43,"version":50,"players":[{"id":3,"x":1.25,"y":-0.5,
        "z":0,"name":"QA","left":false,"layers":["player_male"]}],"hud":{"ping":12,"time":"",
        "temp":"","mission":"","movement":"","noise":"","held":"","variant":"","weapon":"",
        "empty":true,"warnings":[],"effects":[],"body":[[1,1,"white"],[1,1,"white"],[1,1,"white"],
        [1,1,"white"],[1,1,"white"],[1,1,"white"]],"status":[["","",0,0],["","",0,0],
        ["","",0,0],["","",0,0],["","",0,0]],"sounds":)" ) + markers + "}}";
    };
    REQUIRE( view.apply_poses( packet( R"([],"pull_job":23,"pull_options":[[407,"cat",3.5,0]])" ) ) );
    REQUIRE( view.selection_offer.options.size() == 1 );
    CHECK( view.selection_offer.assignment == 23 );
    CHECK( view.selection_offer.options.front().first == 407 );
    CHECK( view.selection_offer.options.front().second.find( "cat" ) != std::string::npos );
    CHECK_FALSE( view.apply_poses( packet( R"([],"pull_job":24,"pull_options":[[0,"cat",2,0]])" ) ) );
    CHECK( view.selection_offer.assignment == 23 );
    REQUIRE( view.apply_poses( packet( "[[-8,19,1,0.5]]" ) ) );
    CHECK_FALSE( view.selection_offer.assignment );
    REQUIRE( view.apply_poses( packet( R"([],"spell_job":26,"spell_choices":[["hp",["arm_l",5,1,40]],["item",["rock",1,1,0]],["tool",["scissors",-1,0,0]]])" ) ) );
    REQUIRE( view.selection_offer.steps.size() == 3 );
    REQUIRE( view.selection_offer.steps[0].labels.size() == 1 );
    CHECK( view.selection_offer.steps[0].labels.front().find( "40" ) != std::string::npos );
    CHECK_FALSE( view.apply_poses( packet( R"([],"spell_job":27,"spell_choices":[["hp",["arm_l",5,1,5]]])" ) ) );
    CHECK_FALSE( view.apply_poses( packet( R"([],"spell_job":27,"spell_choices":[["tool",["invalid_spell_tool",-1,0,0]]])" ) ) );
    CHECK( view.selection_offer.assignment == 26 );
    REQUIRE( view.apply_poses( packet( R"([],"link_job":29,"link_options":[[1,"port",1,0]])" ) ) );
    REQUIRE( view.selection_offer.cable );
    CHECK( view.selection_offer.assignment == 29 );
    REQUIRE( view.selection_offer.options.size() == 1 );
    CHECK( view.selection_offer.options.front().first == 1 );
    REQUIRE( view.apply_poses( packet( R"([],"work":["ACT_GAME","playing",0.3,"50",true],"game_job":45,"program":3)" ) ) );
    CHECK( view.program == 3 );
    REQUIRE( view.game_job == 45 );
    CHECK_FALSE( view.apply_poses( packet( R"([],"game_job":45,"program":6)" ) ) );
    CHECK( view.game_job == 45 );
    REQUIRE( view.apply_poses( packet( "[[-8,19,1,0.5]]" ) ) );
    CHECK_FALSE( view.selection_offer.assignment );
    REQUIRE( view.sound_markers.size() == 1 );
    CHECK( view.sound_markers.front().position == tripoint_abs_ms( -8, 19, 1 ) );
    CHECK( view.sound_markers.front().opacity == 0.5f );
    CHECK_FALSE( view.apply_poses( packet( "[[0,1,0,2]]" ) ) );
    CHECK_FALSE( view.apply_poses( packet( "[[0,1,99,1]]" ) ) );
    CHECK_FALSE( view.apply_poses( packet( "[[0,1]]" ) ) );
    CHECK( view.sound_markers.size() == 1 );
    REQUIRE( view.apply_poses( packet( "[]" ) ) );
    CHECK( view.sound_markers.empty() );
    const auto sound_packet = []( const std::string &audio ) {
        return std::string( R"({"tick":44,"version":51,"players":[{"id":3,"x":1.25,"y":-0.5,
        "z":0,"name":"QA","left":false,"layers":["player_male"]}],"audio_seq":5,"audio":)" ) +
               audio + "}";
    };
    const auto valid = sound_packet( R"([["plmove","walk_water","summer",true,false,85,90]])" );
    CHECK_FALSE( view.apply_poses( sound_packet( R"([["speech","voice","winter",false,true,101,-1]])" ) ) );
    CHECK_FALSE( view.apply_poses( sound_packet( R"([["plmove","step","winter",false,true,99,360]])" ) ) );
    CHECK_FALSE( view.apply_poses( sound_packet( R"([["speech","step","wrong",false,true,99,-1]])" ) ) );
    CHECK( view.audio_sequence == 0 );
    REQUIRE( view.apply_poses( valid ) );
    CHECK( view.audio_sequence == 5 );
    REQUIRE( view.apply_poses( valid ) );
    CHECK( view.audio_sequence == 5 );
}

#include "item.h"
#include "item_location.h"

TEST_CASE( "multiplayer_3d_vehicle_parts_are_visible_delta_and_local",
           "[direct_lobby][mp_car][mp_vehicle_sight]" )
{
    using namespace fp3d_multiplayer;
    using namespace fp3d_vehicle;
    clear_map();
    clear_avatar();
    auto &here = get_map();
    vehicle *car = here.add_vehicle( vproto_id( "car" ), tripoint_bub_ms( 65, 65, 0 ),
                                     0_degrees, 100, 0 );
    REQUIRE( car );
    car->realtime_entity_id = 123;
    car->name = "private vehicle name";
    peer_map host;
    peer_view peer;
    visible_map cells;
    for( int dx = -8; dx <= 8; ++dx ) {
        for( int dy = -8; dy <= 8; ++dy ) {
            cells[{ car->pos_abs().x() + dx, car->pos_abs().y() + dy }].first = "t_pavement";
        }
    }
    auto cars = capture_vehicles( { car }, cells, 0, {} );
    REQUIRE( cars.size() == 1 );
    REQUIRE( cars.count( 123 ) );
    CHECK( capture_vehicles( { car }, cells, 0, cars ) == cars );
    CHECK( capture_vehicles( { car }, cells, -1, cars ).empty() );
    CHECK( capture_vehicles( { car }, {}, 0, cars ).empty() );
    const auto send = [&]( const visible_vehicles &current ) {
        std::ostringstream buffer;
        JsonOut out( buffer );
        out.start_object();
        out.member( "base", host.version );
        out.member( "version", host.version + 1 );
        out.member( "z", 0 );
        out.member( "vehicle_tick", ( host.version + 1 ) * 10 );
        host.write_cells( out, cells, !host.version );
        write_vehicles( out, host.vehicles, current, !host.version );
        out.end_object();
        const auto data = buffer.str();
        REQUIRE( data.find( "private vehicle name" ) == std::string::npos );
        REQUIRE( peer.apply_terrain( data, !host.version ) );
        host.vehicles = current;
        host.cells = cells;
        ++host.version;
        return data;
    };
    const auto alias = cells.begin()->first;
    cells.at( alias ).vehicle = "vp_frame";
    cells.at( alias ).sprite_vehicle = 123;
    send( cars );
    CHECK( peer.terrain.cells.at( alias ).sprite_vehicle == 123 );
    CHECK( peer.terrain.cells.at( alias ).vehicle == "vp_frame" );
    const auto &first = *cars.at( 123 );
    // A rounded grid alias may describe more than one physical mount.
    const int occlusion = GENERATE( 0, 1, 2 );
    if( occlusion == 2 ) {
        using namespace fp3d_net;
        using namespace std::chrono_literals;
        REQUIRE( peer.terrain.vehicle_tick == 10 );
        peer_pose spectator;
        spectator.id = 7;
        spectator.x = first.origin.x() + .5;
        spectator.y = first.origin.y() + .5;
        peer.players.push_back( spectator );
        const double base = spectator.x + first.root_offset[0];
        const auto vehicle_packet = [&]( std::uint64_t stamp, double dx ) {
            motion_batch batch;
            motion m;
            m.id = 123;
            m.x = base + dx;
            m.y = spectator.y + first.root_offset[1];
            m.pivot_x = first.pivot_x;
            m.pivot_y = first.pivot_y;
            batch.rows.push_back( m );
            peer.apply_fast( { fast_kind::vehicles, stamp, encode_motion( fast_kind::vehicles, batch ) }, 0 );
        };
        const auto draw = [&] {
            auto display = peer.players;
            peer.project_vehicles( display, std::chrono::steady_clock::now() + 1s );
            return capture_peer_scene( peer, display, false );
        };
        vehicle_packet( 22, 2 );
        REQUIRE( draw().vehicles.size() == 1 );
        REQUIRE( peer.visual_chassis.at( 123 ).x == Approx( base + 2 ) );
        send( cars );
        REQUIRE( peer.current_chassis.at( 123 ).stamp == 22 );
        // No final UDP sample: a newer map corrects the extrapolated location.
        send( cars );
        REQUIRE( draw().vehicles.size() == 1 );
        CHECK( peer.visual_chassis.at( 123 ).x == Approx( base ) );
        vehicle_packet( 34, 3 );
        REQUIRE_FALSE( peer.apply_terrain(
                           R"({"base":3,"version":4,"z":0,"cells":[],"vehicles":[[123]],"vehicle_tick":29})", false ) );
        CHECK( peer.current_chassis.at( 123 ).stamp == 34 );
        CHECK( peer.terrain.version == 3 );
        send( {} );
        CHECK( peer.current_chassis.empty() );
        CHECK( peer.visual_chassis.empty() );
        CHECK( peer.terrain.parked_art.empty() );
        CHECK( draw().vehicles.empty() );
        vehicle_packet( 45, 4 );
        CHECK( peer.current_chassis.empty() );
        send( cars );
        vehicle_packet( 49, 6 );
        REQUIRE( draw().vehicles.size() == 1 );
        CHECK( peer.visual_chassis.at( 123 ).x == Approx( base ) );
        vehicle_packet( 51, 1 );
        REQUIRE( draw().vehicles.size() == 1 );
        CHECK( peer.visual_chassis.at( 123 ).x == Approx( base + 1 ) );
        return;
    }
    if( occlusion == 1 ) {
        INFO( "a parked body remembers only previously visible exterior art" );
        const auto sprites = overhead_parts( first, false );
        REQUIRE( sprites.size() > 1 );
        const auto pos = sprites.front()->native_position;
        const auto hidden = std::make_pair( pos.x(), pos.y() );
        cells.at( hidden ).remembered = true;
        const auto clipped = capture_vehicles( { car }, cells, 0, cars );
        send( clipped );
        const auto &live = *peer.terrain.vehicles.at( 123 );
        REQUIRE( overhead_parts( live, false ).size() < sprites.size() );
        CHECK( overhead_parts( *peer.terrain.parked_art.at( 123 ), false ).size() == sprites.size() );
        CHECK_FALSE( peer.terrain.current_target( hidden, host.version ) );
        auto moved = std::make_shared<vehicle_view>( *clipped.at( 123 ) );
        const auto change = GENERATE( 0, 1, 2 );
        CAPTURE( change );
        if( change == 0 ) {
            moved->velocity_vmi = 100;
        } else if( change == 1 ) {
            moved->angle_degrees += 10;
        } else {
            moved->root_offset[0] += .25f;
        }
        send( { { 123, moved } } );
        CHECK( peer.terrain.parked_art.at( 123 ) == peer.terrain.vehicles.at( 123 ) );
        send( {} );
        CHECK( peer.terrain.parked_art.empty() );
        return;
    }
    const auto &received = *peer.terrain.vehicles.at( 123 );
    for( const bool aboard : { false, true } ) {
        std::set<point_rel_ms> seen;
        const auto sprites = overhead_parts( received, aboard );
        REQUIRE_FALSE( sprites.empty() );
        for( const auto *p : sprites ) {
            const point_rel_ms mount( p->mount_x, p->mount_y );
            CHECK( seen.insert( mount ).second );
            CHECK( p->index == car->part_displayed_at( mount, false, true, !aboard ) );
        }
    }
    const auto seat = std::find_if( first.parts.begin(), first.parts.end(), []( const part_view &p ) {
        return p.kind == role::seat;
    } );
    REQUIRE( seat != first.parts.end() );
    peer_pose local;
    local.id = 77;
    local.x = seat->native_position.x() + .5;
    local.y = seat->native_position.y() + .5;
    local.flags = peer_pose::driving;
    local.layers = { "player_male" };
    const auto scene = capture_peer_scene( peer, { local }, false );
    REQUIRE( scene.rider );
    CHECK( scene.rider->driver );
    CHECK( scene.rider->mount_x == seat->mount_x );
    auto offset = local;
    offset.x += 1.0;
    offset.chassis = 123;
    offset.mount_x = seat->mount_x;
    offset.mount_y = seat->mount_y;
    const auto rotated = capture_peer_scene( peer, { offset }, false );
    REQUIRE( rotated.rider );
    CHECK( rotated.rider->mount_x == seat->mount_x );
    CHECK( rotated.rider->mount_y == seat->mount_y );
    offset.chassis = 124;
    CHECK_FALSE( capture_peer_scene( peer, { offset }, false ).rider );
    REQUIRE( scene.vehicles.size() == 1 );
    CHECK( scene.visible_vehicle_parts == first.parts.size() );
    CHECK( scene.vehicles[0].render_identity == 123 );
    CHECK( topology_signature( scene.vehicles[0] ) == topology_signature( first ) );
    auto moved = std::make_shared<vehicle_view>( first );
    moved->origin += point( 1, 0 );
    moved->velocity_vmi = 1500;
    for( auto &part : moved->parts ) {
        part.native_position += point( 1, 0 );
    }
    const auto motion = send( { { 123, moved } } );
    CHECK( motion.size() < 200 );
    CHECK( peer.terrain.vehicles.at( 123 )->velocity_vmi == 1500 );
    CHECK( peer.terrain.vehicles.at( 123 )->parts.front().native_position == moved->parts.front().native_position );
    auto opened = std::make_shared<vehicle_view>( *moved );
    auto door = std::find_if( opened->parts.begin(), opened->parts.end(), []( const part_view &p ) {
        return p.kind == role::door;
    } );
    REQUIRE( door != opened->parts.end() );
    door->open = true;
    send( { { 123, opened } } );
    CHECK( peer.terrain.vehicles.at( 123 )->parts[door - opened->parts.begin()].open );
    CHECK_FALSE( peer.terrain.apply( R"({"base":3,"version":4,"z":0,"cells":[],"vehicles":[[123],[123]]})", false ) );
    CHECK_FALSE( peer.terrain.apply( R"({"base":3,"version":4,"z":0,"cells":[],"vehicles":[[123,0,0,0,0,0,0,0,false,0,0,false]]})", false ) );
    CHECK( peer.terrain.version == 3 );
    CHECK( peer.terrain.vehicles.size() == 1 );
    send( {} );
    CHECK( peer.terrain.vehicles.empty() );
    clear_map();
}

TEST_CASE( "multiplayer_iris_lighting_uses_only_the_received_scene", "[mp_scene][mp_shader_profile]" )
{
    using namespace fp3d_multiplayer;
    using namespace fp3d_iris;
    peer_view view;
    REQUIRE( view.terrain.apply( R"({"base":0,"version":1,"z":0,"cells":[
        [10,20,"t_floor",""],[11,20,"t_floor",""],[12,20,"t_floor","","",0,0,"",0,true]],
        "lighting":[[11,20,3,1]]})", true ) );
    peer_pose self;
    self.id = 1;
    self.x = 10.5;
    self.y = 20.5;
    self.z = 0;
    for( bool overhead : { false, true } ) {
        const auto scene = capture_peer_scene( view, { self }, overhead );
        auto sky = peer_sky_exposure( scene );
        REQUIRE( sky.size() == 1 );
        CHECK( sky.front().position == scene.origin );
        scene_light_cache cache;
        const auto &lights = cache.update( scene, 15.f, {}, std::move( sky ) );
        CHECK( light_level_at( lights.sky, scene.origin ) == max_block_light );
        CHECK( light_level_at( lights.sky, tripoint_abs_ms( 11, 20, 0 ) ) < max_block_light );
        CHECK( light_level_at( lights.sky, tripoint_abs_ms( 12, 20, 0 ) ) == 0 );
    }
    self.z = -1;
    view.terrain.z = -1;
    CHECK( peer_sky_exposure( capture_peer_scene( view, { self }, false ) ).empty() );
}

TEST_CASE( "multiplayer_3d_scene_uses_visible_layers_and_one_local_model", "[direct_lobby][mp_scene]" )
{
    using namespace fp3d_multiplayer;
    peer_view view;
    REQUIRE( view.terrain.apply( R"({"base":0,"version":1,"z":-1,"cells":[
        [10,20,"t_floor",""],[11,20,"t_floor","f_bed","rock",0,0,"",0,false,"","fd_smoke",1],
        [12,20,"t_wall","","",0,0,"",0,true]],"lighting":[[10,20,3,1]]})", true ) );
    REQUIRE( view.apply_poses( R"({"tick":4,"version":10,"players":[
        {"id":9,"x":10.75,"y":20.25,"z":-1,"name":"Self","left":false,"posture":2,
         "base":"player_male","male":true,"outfit":[]},
        {"id":3,"x":11.5,"y":20.5,"z":-1,"name":"Guest","left":true,"posture":1,
         "base":"player_female","male":false,"outfit":[["worn_backpack","red"],["wielded_rock",""]]},
        {"id":5,"x":12.5,"y":20.5,"z":-1,"name":"Hidden","left":true,
         "base":"player_male","male":true,"outfit":[]}]})" ) );
    const auto scene = capture_peer_scene( view, view.players, true );
    CHECK( scene.origin == tripoint_abs_ms( 10, 20, -1 ) );
    CHECK( scene.visible == 2 );
    CHECK( scene.remembered == 1 );
    REQUIRE( scene.cells.size() == 3 );
    CHECK( scene.cells[0].cutaway_ceiling );
    CHECK_FALSE( scene.cells[0].ceiling_present );
    CHECK( scene.cells[2].kind == fp3d_snapshot::terrain_kind::wall );
    CHECK( scene.player_offset[0] == Approx( .25 ) );
    CHECK( scene.player_offset[1] == Approx( -.25 ) );
    CHECK( scene.player_crouching );
    REQUIRE( scene.sprites.size() == 4 );
    int owners = 0;
    int visitors = 0;
    for( const auto &sprite : scene.sprites ) {
        if( sprite.is_avatar ) {
            CHECK( sprite.creature_entity_id == 9 );
            ++owners;
        } else if( sprite.kind == fp3d_snapshot::sprite_kind::character ) {
            ++visitors;
            CHECK( sprite.creature_entity_id == 3 );
            CHECK( sprite.id == "player_female" );
            CHECK( sprite.overlays == view.players[1].outfit->overlays );
            CHECK( sprite.mirrored );
            CHECK( sprite.walk_eligible );
        }
    }
    CHECK( owners == 1 );
    CHECK( visitors == 1 );
    auto eye = capture_peer_scene( view, view.players, false );
    CHECK_FALSE( update_peer_offsets( eye, view, view.players ) );
    auto display = view.players;
    display[0].x += .125;
    display[1].y -= .25;
    CHECK( update_peer_offsets( eye, view, display ) );
    CHECK( eye.player_offset[0] == Approx( .375 ) );
    REQUIRE( eye.sprites.back().realtime_offset );
    CHECK( eye.sprites.back().realtime_offset->at( 1 ) == Approx( -.25 ) );
    CHECK_FALSE( update_peer_offsets( eye, view, display ) );
    CHECK( player_sprite_height( peer_pose::dead ) < player_sprite_height( peer_pose::swimming ) );
    CHECK( player_sprite_height( peer_pose::sleeping ) == player_sprite_height( peer_pose::prone ) );
    CHECK( player_sprite_height( peer_pose::crouching ) < player_sprite_height( peer_pose::running ) );
    CHECK( eye.cells.front().ceiling_present );
    CHECK_FALSE( eye.cells.front().cutaway_ceiling );
    view.players.front().z = 0;
    CHECK( capture_peer_scene( view, view.players, false ).cells.empty() );
}

TEST_CASE( "multiplayer_players_resolve_equipment_locally", "[direct_lobby][mp_outfit]" )
{
    using namespace fp3d_multiplayer;
    clear_map();
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.male = false;
    REQUIRE( guest.wear_item( item( itype_id( "backpack" ) ), false ) );
    guest.set_wielded_item( item( itype_id( "rock" ) ) );
    guest.set_mutation( trait_id( "personality_brave" ) );
    guest.set_mutation( trait_id( "NPC_STATIC_NPC" ) );
    guest.set_mutation( trait_id( "SKIN_LIGHT" ) );
    auto look = player_outfit::capture( guest );
    CHECK( look.base == "player_female" );
    CHECK_FALSE( look.male );
    const auto has = [&]( const std::string &name ) {
        return std::any_of( look.overlays.begin(), look.overlays.end(), [&]( const auto &layer ) {
            return layer.first == name;
        } );
    };
    CHECK( has( "worn_backpack" ) );
    CHECK( has( "wielded_rock" ) );
    CHECK_FALSE( has( "mutation_personality_brave" ) );
    CHECK_FALSE( has( "mutation_NPC_STATIC_NPC" ) );
    CHECK( has( "mutation_SKIN_LIGHT" ) );
    look.overlays.emplace_back( "mutation_HAIR", "red" );
    const auto pose = [&]( int tick, int actor, int posture, const player_outfit *old ) {
        std::ostringstream buffer;
        JsonOut out( buffer );
        out.start_object();
        out.member( "tick", tick );
        out.member( "version", tick );
        out.member( "players" );
        out.start_array();
        out.start_object();
        out.member( "id", actor );
        out.member( "x", tick );
        out.member( "y", 61 );
        out.member( "z", 0 );
        out.member( "name", "Test" );
        out.member( "left", true );
        out.member( "posture", posture );
        look.write_changes( out, old );
        out.end_object();
        out.end_array();
        out.end_object();
        return buffer.str();
    };
    peer_view view;
    REQUIRE( view.apply_poses( pose( 1, 18, 0, nullptr ) ) );
    REQUIRE( view.players.front().outfit );
    CHECK( *view.players.front().outfit == look );
    const auto move = pose( 2, 18, peer_pose::running, &look );
    CHECK( move.find( "outfit" ) == std::string::npos );
    REQUIRE( view.apply_poses( move ) );
    CHECK( view.players.front().flags == peer_pose::running );
    CHECK( view.players.front().left );
    CHECK( *view.players.front().outfit == look );
    CHECK_FALSE( view.apply_poses( pose( 3, 19, 0, &look ) ) );
    CHECK_FALSE( view.apply_poses( pose( 3, 18, peer_pose::prone | peer_pose::running, &look ) ) );
    CHECK( view.tick == 2 );
    const auto old = look;
    look.overlays.clear();
    REQUIRE( view.apply_poses( pose( 3, 18, peer_pose::sleeping, &old ) ) );
    CHECK( view.players.front().outfit->overlays.empty() );
    CHECK( view.players.front().flags == peer_pose::sleeping );
    look.overlays.resize( 65, { "worn_backpack", "" } );
    CHECK_FALSE( view.apply_poses( pose( 4, 18, 0, nullptr ) ) );
    CHECK( view.tick == 3 );
}

TEST_CASE( "multiplayer_player_postures_use_authoritative_body", "[direct_lobby][mp_outfit]" )
{
    using fp3d_multiplayer::peer_pose;
    clear_map();
    clear_avatar();
    auto &here = get_map();
    avatar guest;
    guest.set_body();
    guest.normalize();
    const tripoint_bub_ms tile( 62, 60, 0 );
    guest.setpos( here, tile );
    here.ter_set( tile, ter_id( "t_floor" ) );
    const auto posture = [&]() { return peer_pose::posture( guest, here ); };
    CHECK( posture() == 0 );
    guest.set_movement_mode( move_mode_id( "run" ) );
    CHECK( posture() == peer_pose::running );
    guest.set_movement_mode( move_mode_id( "crouch" ) );
    CHECK( posture() == peer_pose::crouching );
    guest.set_movement_mode( move_mode_id( "prone" ) );
    CHECK( posture() == peer_pose::prone );
    guest.set_movement_mode( move_mode_id( "walk" ) );
    here.ter_set( tile, ter_id( "t_water_dp" ) );
    CHECK( posture() == peer_pose::swimming );
    guest.in_vehicle = true;
    CHECK( posture() == peer_pose::passenger );
    guest.controlling_vehicle = true;
    CHECK( posture() == peer_pose::driving );
    guest.in_vehicle = guest.controlling_vehicle = false;
    here.ter_set( tile, ter_id( "t_floor" ) );
}

TEST_CASE( "multiplayer_appearance_updates_keep_pose_order", "[direct_lobby][mp_outfit]" )
{
    using namespace fp3d_net;
    channel sender;
    channel receiver;
    const std::string large( 45000, 'a' );
    CHECK_FALSE( sender.enqueue( kind::chat, large ) );
    CHECK_FALSE( sender.enqueue( kind::poses, std::string( 160 * 1024 + 1, 'b' ) ) );
    REQUIRE( sender.enqueue( kind::poses, large ) );
    REQUIRE( sender.enqueue( kind::poses, "move" ) );
    for( auto part = sender.next_packet(); !part.empty(); part = sender.next_packet() ) {
        REQUIRE( receiver.accept( part ) );
    }
    const auto full = receiver.receive();
    REQUIRE( full );
    CHECK( full->payload == large );
    const auto move = receiver.receive();
    REQUIRE( move );
    CHECK( move->payload == "move" );
}

TEST_CASE( "multiplayer_interaction_only_expires_on_target_change", "[direct_lobby][mp_view]" )
{
    fp3d_multiplayer::peer_map state;
    const std::pair<int, int> key{ 2, 3 };
    REQUIRE( state.apply( R"({"base":0,"version":1,"z":0,"cells":[[2,3,"t_door_c",""]]})", true ) );
    REQUIRE( state.apply( R"({"base":1,"version":2,"z":0,"cells":[[9,9,"t_floor",""]]})", false ) );
    CHECK( state.current_target( key, 1 ) );
    CHECK_FALSE( state.current_target( key, 0 ) );
    CHECK_FALSE( state.current_target( key, 3 ) );
    REQUIRE( state.apply( R"({"base":2,"version":3,"z":0,"cells":[[2,3,"t_door_o",""]]})", false ) );
    REQUIRE( state.apply( R"({"base":3,"version":4,"z":0,"cells":[[2,3,"t_door_c",""]]})", false ) );
    CHECK_FALSE( state.current_target( key, 1 ) );
    CHECK( state.current_target( key, 4 ) );
    REQUIRE( state.apply( R"({"base":4,"version":5,"z":0,"cells":[[2,3,"t_door_c","","",0,0,"",0,true]]})", false ) );
    CHECK_FALSE( state.current_target( key, 5 ) );
    REQUIRE( state.apply( R"({"base":0,"version":6,"z":1,"cells":[[2,3,"t_door_c",""]]})", true ) );
    CHECK_FALSE( state.current_target( key, 4 ) );
    CHECK( state.current_target( key, 6 ) );
    state.force_full = true;
    CHECK_FALSE( state.current_target( key, 6 ) );
}

TEST_CASE( "a_subtile_doorway_needs_more_than_the_nominal_exit_step", "[mp_car][mp_exit]" )
{
    using namespace realtime;
    clear_map();
    clear_avatar();
    auto &here = get_map();
    auto &host = get_avatar();
    const tripoint_bub_ms tile( 65, 65, 0 );
    host.setpos( here, tile + point( 5, 0 ) );
    auto *car = here.add_vehicle( vproto_id( "car" ), tile, 270_degrees, 100, 0, false );
    REQUIRE( car );
    const on_out_of_scope cleanup( [&] { here.destroy_vehicle( car ); } );
    car->is_locked = false;
    car->refresh();
    car->realtime_pose = ground_vehicle_pose( *car );
    car->realtime_pose->x += .45;
    const int door = car->part_with_feature( point_rel_ms( 0, -1 ), VPFLAG_OPENABLE, true );
    REQUIRE( door >= 0 );
    if( !car->part( door ).open ) {
        car->open( here, door );
    }
    here.rebuild_vehicle_level_caches();
    here.build_map_cache( 0, true );
    const auto entrance = car->bub_part_pos( here, door );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81396 ) );
    guest.setpos( here, entrance );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const on_out_of_scope leave( [&] { sim.detach_guest( remote ); } );
    here.board_vehicle( entrance, &guest );
    REQUIRE( guest.in_vehicle );
    guest.set_realtime_tile_position( .95, .5 );
    const auto outside = entrance + point::west;
    const auto floor = here.ter( outside );
    here.ter_set( outside, ter_str_id( "t_wall" ) );
    for( int i = 0; i < 14; ++i ) {
        walk_in_vehicle( here, *car, guest, -.10, 0 );
    }
    CHECK( guest.in_vehicle );
    CHECK( guest.pos_bub( here ) == entrance );
    here.ter_set( outside, floor );
    for( int i = 0; i < 14 && guest.in_vehicle; ++i ) {
        walk_in_vehicle( here, *car, guest, -.10, 0 );
    }
    CHECK_FALSE( guest.in_vehicle );
    CHECK( guest.pos_bub( here ) == outside );
    CHECK( car->boarded_parts().empty() );
}

TEST_CASE( "guest_exit_rechecks_the_whole_open_door_mount", "[mp_car][mp_exit]" )
{
    using namespace realtime;
    clear_map();
    clear_avatar();
    auto &here = get_map();
    auto &host = get_avatar();
    const tripoint_bub_ms tile( 65, 65, 0 );
    host.setpos( here, tile + point( -5, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81395 ) );
    guest.setpos( here, tile );
    guest.recalc_sight_limits();
    const bool slanted = GENERATE( false, true );
    CAPTURE( slanted );
    auto *car = here.add_vehicle( vproto_id( slanted ? "car" : "none" ), tile,
                                  slanted ? 255_degrees : 0_degrees, 100, 0, false );
    REQUIRE( car );
    const on_out_of_scope cleanup( [&] {
        if( guest.in_vehicle ) {
            here.unboard_passenger( guest, guest.pos_bub( here ) );
        }
        here.destroy_vehicle( car );
    } );
    int door = -1;
    if( slanted ) {
        car->is_locked = false;
        car->refresh();
        car->realtime_pose = ground_vehicle_pose( *car );
        door = car->part_with_feature( point_rel_ms( 0, -1 ), VPFLAG_OPENABLE, true );
    } else {
        for( const point_rel_ms mount : { point_rel_ms::zero, point_rel_ms( 1, 0 ) } ) {
            REQUIRE( car->install_part( here, mount, vpart_id( "frame" ) ) >= 0 );
        }
        REQUIRE( car->install_part( here, point_rel_ms::zero, vpart_id( "seat" ) ) >= 0 );
        door = car->install_part( here, point_rel_ms( 1, 0 ), vpart_id( "door" ) );
    }
    REQUIRE( door >= 0 );
    here.rebuild_vehicle_level_caches();
    here.build_map_cache( 0, true );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const on_out_of_scope leave( [&] { sim.detach_guest( remote ); } );
    here.board_vehicle( tile, &guest );
    REQUIRE( guest.in_vehicle );
    const auto direction = slanted ? point::west : point::east;
    const auto dest = tile + direction;
    if( car->part( door ).open ) {
        car->close( here, door );
    }
    REQUIRE_FALSE( passenger_exit_clear( here, guest, *car, dest ) );
    car->open( here, door );
    REQUIRE( passenger_exit_clear( here, guest, *car, dest ) );
    car->velocity = 100;
    CHECK_FALSE( passenger_exit_clear( here, guest, *car, dest ) );
    car->velocity = 0;
    host.setpos( here, dest, false );
    CHECK_FALSE( passenger_exit_clear( here, guest, *car, dest ) );
    host.setpos( here, tile + point( -5, 0 ), false );
    car->close( here, door );
    CHECK_FALSE( passenger_exit_clear( here, guest, *car, dest ) );
    car->open( here, door );
    player_command move;
    move.movement.x = direction.x;
    const bool menu = GENERATE( false, true );
    CAPTURE( menu );
    if( menu ) {
        REQUIRE( passenger_exit_clear( here, guest, *car, dest ) );
        here.unboard_passenger( guest, tile );
        place_disembarked_rider( here, guest, *car, dest );
        REQUIRE_FALSE( guest.in_vehicle );
    }
    // Continue straight past the first outside cell. Ending on a grid
    // corner of the door post must not trap an already unboarded player.
    const auto beyond = dest + direction + direction;
    for( int i = 1; i <= 160 && guest.pos_bub( here ) != beyond; ++i ) {
        move.sequence = i;
        sim.step( std::chrono::milliseconds( 50 ), { { remote, move } } );
        if( i == 1 && !menu ) {
            CHECK( guest.in_vehicle );
        }
    }
    CAPTURE( guest.realtime_tile_position()[0], guest.realtime_tile_position()[1] );
    CHECK_FALSE( guest.in_vehicle );
    CHECK( guest.pos_bub( here ) == beyond );
    CHECK( car->boarded_parts().empty() );
}

TEST_CASE( "monster_can_leave_a_tile_covered_by_a_moving_vehicle", "[mp_car]" )
{
    clear_map();
    clear_avatar();
    clear_npcs();
    map &here = get_map();
    const tripoint_bub_ms tile( 65, 65, 0 );
    const auto outside = tile + tripoint::east;
    monster &zombie = spawn_test_monster( "mon_zombie", tile );
    const int normal = zombie.calc_movecost( here, tile, outside );
    REQUIRE( normal > 0 );
    auto *car = here.add_vehicle( vproto_id( "none" ), tile, 0_degrees, 0, 0, false );
    REQUIRE( car );
    const on_out_of_scope remove( [&] { here.destroy_vehicle( car ); } );
    REQUIRE( car->install_part( here, point_rel_ms::zero, vpart_id( "frame" ) ) >= 0 );
    const int door = car->install_part( here, point_rel_ms::zero, vpart_id( "door" ) );
    REQUIRE( door >= 0 );
    here.rebuild_vehicle_level_caches();
    REQUIRE_FALSE( here.passable( tile ) );
    CHECK( zombie.calc_movecost( here, tile, outside ) == normal );
    REQUIRE( zombie.move_to( outside ) );
    CHECK( zombie.calc_movecost( here, outside, tile ) == 0 );
    CHECK_FALSE( zombie.move_to( tile ) );
    car->open( here, door );
    CHECK( zombie.calc_movecost( here, outside, tile ) > 0 );
    CHECK( zombie.move_to( tile ) );
}

TEST_CASE( "multiplayer_guest_vehicle_door_requires_the_same_unblocked_part", "[direct_lobby][mp_car]" )
{
    using namespace fp3d_multiplayer;
    clear_map();
    clear_avatar();
    auto &here = get_map();
    const tripoint_bub_ms tile( 62, 60, 0 );
    get_avatar().setpos( here, tile + point( -4, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81386 ) );
    guest.setpos( here, tile + tripoint::east );
    auto *car = here.add_vehicle( vproto_id( "none" ), tile, 0_degrees, 0, 0, false );
    REQUIRE( car );
    const on_out_of_scope remove( [&] { here.destroy_vehicle( car ); } );
    REQUIRE( car->install_part( here, point_rel_ms::zero, vpart_id( "frame" ) ) >= 0 );
    const int door = car->install_part( here, point_rel_ms::zero, vpart_id( "door" ) );
    REQUIRE( door >= 0 );
    car->realtime_entity_id = 658;
    here.rebuild_vehicle_level_caches();
    here.build_map_cache( 0, true );
    const auto vp = here.veh_at( tile );
    REQUIRE( vp );
    const auto pos = here.get_abs( tile );
    peer_map source;
    source.version = 1;
    auto &cell = source.cells[{ pos.x(), pos.y() }];
    cell.capture_vehicle_door( *vp, true );
    REQUIRE( cell.door == 3 );
    const auto submit = [&]( int kind, int seq ) {
        source.next_action = {};
        return source.interact( guest, R"({"version":1,"token":0,"x":)" + std::to_string( pos.x() ) +
                                R"(,"y":)" + std::to_string( pos.y() ) + R"(,"hatch":)" +
                                std::to_string( kind ) + R"(,"sequence":)" + std::to_string( seq ) + "}" );
    };
    ++car->part( door ).realtime_part_id;
    CHECK_FALSE( submit( 3, 1 ) );
    CHECK_FALSE( car->part( door ).open );
    cell.capture_vehicle_door( *vp, true );
    REQUIRE( submit( 3, 2 ) );
    CHECK( car->part( door ).open );
    cell.capture_vehicle_door( *vp, true );
    REQUIRE( cell.door == 4 );
    get_avatar().setpos( here, tile, false );
    CHECK_FALSE( submit( 4, 3 ) );
    CHECK( car->part( door ).open );
    get_avatar().setpos( here, tile + point( -4, 0 ), false );
    CHECK( submit( 4, 4 ) );
    CHECK_FALSE( car->part( door ).open );
}

TEST_CASE( "guest_crosses_an_open_car_door_to_the_selected_seat", "[direct_lobby][mp_car][mp_board_walk]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    restore_on_out_of_scope restore( calendar::turn );
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &area = get_map();
    auto &host = get_avatar();
    const tripoint_bub_ms tile( 65, 65, 0 );
    host.setpos( area, tile + point( -6, -4 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81745 ) );
    guest.setpos( area, tile + point( 0, -5 ) );
    guest.recalc_sight_limits();
    auto *car = area.add_vehicle( vproto_id( "car" ), tile, 0_degrees, 100, 0, false );
    REQUIRE( car );
    const on_out_of_scope remove( [&] {
        if( guest.in_vehicle ) {
            area.unboard_passenger( guest, guest.pos_bub( area ) );
        }
        area.destroy_vehicle( car );
    } );
    car->is_locked = false;
    car->refresh();
    car->realtime_entity_id = 8615;
    car->realtime_pose = ground_vehicle_pose( *car );
    const int door = car->part_with_feature( point_rel_ms( 0, -1 ), VPFLAG_OPENABLE, true );
    const int seat = car->part_with_feature( point_rel_ms::zero, VPFLAG_BOARDABLE, true );
    REQUIRE( door >= 0 );
    REQUIRE( seat >= 0 );
    if( !car->part( door ).open ) {
        car->open( area, door );
    }
    area.rebuild_vehicle_level_caches();
    area.build_map_cache( 0, true );
    area.update_visibility_cache( 0 );
    native_player_simulation sim( *g, area, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const on_out_of_scope leave( [&] { sim.detach_guest( remote ); } );
    player_command input;
    const auto step = [&]( int dy = 0 ) {
        ++input.sequence;
        input.movement.y = dy;
        sim.step( 50ms, { { remote, input } } );
        input.combat = {};
    };
    const auto walk = [&] {
        REQUIRE( ensure_part_identity( *car, seat ) );
        REQUIRE( sim.guest_board( guest, area, area.get_abs( tile ), car->realtime_entity_id,
                                  car->part( seat ).realtime_part_id ) );
    };
    SECTION( "ordinary travel cannot board a car" ) {
        CHECK_FALSE( sim.guest_travel( remote, area.get_abs( tile ), false ) );
    }
    SECTION( "walk through the doorway, finish in the seat, then walk out" ) {
        walk();
        bool crossed = false;
        const auto y = [&] { return guest.pos_abs().y() + guest.realtime_tile_position()[1]; };
        for( int i = 0; i < 130; ++i ) {
            const auto before = y();
            step();
            CHECK( std::abs( y() - before ) <= .50001 );
            crossed |= passenger_seat( *car, guest ) == door;
        }
        CHECK( crossed );
        REQUIRE( passenger_seat( *car, guest ) == seat );
        CHECK_FALSE( car->part( door ).has_flag( vp_flag::passenger_flag ) );
        CHECK_FALSE( guest.controlling_vehicle );
        // A door and its seat can both cost more than pavement. Allow
        // enough strides for the full distance, checking the exit itself.
        for( int i = 0; i < 130 && guest.in_vehicle; ++i ) {
            step( -1 );
        }
        CHECK_FALSE( guest.in_vehicle );
        CHECK( guest.pos_bub( area ).y() < tile.y() - 1 );
    }
    SECTION( "manual movement through an open doorway" ) {
        for( int i = 0; i < 100 && !guest.in_vehicle; ++i ) {
            step( 1 );
        }
        REQUIRE( passenger_seat( *car, guest ) == door );
    }
    SECTION( "door closes during approach" ) {
        walk();
        step();
        car->close( area, door );
        for( int i = 0; i < 110; ++i ) {
            step();
        }
        CHECK_FALSE( guest.in_vehicle );
        CHECK( guest.pos_bub( area ).y() < tile.y() - 1 );
        CHECK_FALSE( car->part( door ).open );
    }
    SECTION( "cancel after entering the aisle" ) {
        walk();
        for( int i = 0; i < 100 && !guest.in_vehicle; ++i ) {
            step();
        }
        REQUIRE( passenger_seat( *car, guest ) == door );
        input.combat.cancel_pressed = true;
        for( int i = 0; i < 50; ++i ) {
            step();
        }
        CHECK( passenger_seat( *car, guest ) == door );
    }
}

TEST_CASE( "visible_seat_offers_are_bounded_by_the_updated_tiles",
           "[direct_lobby][mp_car][mp_board_walk]" )
{
    using namespace fp3d_multiplayer;
    peer_map host;
    peer_map client;
    visible_map next;
    for( int n = 0; n < 14; ++n ) {
        auto &cell = next[{ 72 + n, 67 }];
        cell.first = "t_pavement";
        cell.chassis = 701;
        cell.seat = 100 + n;
    }
    const auto wire = [&]( bool full ) {
        std::ostringstream data;
        JsonOut out( data );
        out.start_object();
        out.member( "version", host.version + 1 );
        out.member( "base", host.version );
        out.member( "z", 0 );
        host.write_cells( out, next, full );
        out.end_object();
        return data.str();
    };
    REQUIRE( client.apply( wire( true ), true ) );
    REQUIRE( client.cells.size() == 14 );
    host.version = 1;
    host.cells = next;
    next.begin()->second.seat = 0;
    next.begin()->second.chassis = 0;
    const auto delta = wire( false );
    REQUIRE( client.apply( delta, false ) );
    CHECK( client.cells.begin()->second.seat == 0 );
    CHECK( client.cells.rbegin()->second.seat == 113 );
    CHECK_FALSE( client.apply( delta, false ) );
    CHECK_FALSE( client.apply( R"({"base":2,"version":3,"z":0,"cells":[],"seats":[[74,67,701,102,false]]})",
                               false ) );
    CHECK( client.version == 2 );
}

TEST_CASE( "guest_walks_to_the_same_parked_door_or_free_seat",
           "[direct_lobby][mp_car][mp_approach][mp_board_walk]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    restore_on_out_of_scope restore( calendar::turn );
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &area = get_map();
    auto &host = get_avatar();
    const tripoint_bub_ms tile( 65, 65, 0 );
    const auto pos = area.get_abs( tile );
    const auto key = std::make_pair( pos.x(), pos.y() );
    host.setpos( area, tile + point( -4, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81742 ) );
    guest.setpos( area, tile + point( 5, 0 ) );
    guest.recalc_sight_limits();
    const bool boarding = GENERATE( true, false );
    CAPTURE( boarding );
    auto *car = area.add_vehicle( vproto_id( "none" ), tile, 0_degrees, 0, 0, false );
    REQUIRE( car );
    const on_out_of_scope remove( [&] {
        if( guest.in_vehicle ) {
            area.unboard_passenger( guest, guest.pos_bub( area ) );
        }
        area.destroy_vehicle( car );
    } );
    REQUIRE( car->install_part( area, point_rel_ms::zero, vpart_id( "frame" ) ) >= 0 );
    const int index = car->install_part( area, point_rel_ms::zero, vpart_id( boarding ? "seat" : "door" ) );
    REQUIRE( index >= 0 );
    car->realtime_entity_id = 8374;
    area.rebuild_vehicle_level_caches();
    area.build_map_cache( 0, true );
    area.update_visibility_cache( 0 );
    native_player_simulation sim( *g, area, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const on_out_of_scope leave( [&] { sim.detach_guest( remote ); } );
    player_command input;
    const auto advance = [&]( int ticks ) {
        for( int i = 0; i < ticks; ++i ) {
            ++input.sequence;
            sim.step( 50ms, { { remote, input } } );
            input.combat = {};
            input.movement = {};
        }
    };
    peer_map source;
    const auto begin = [&] {
        const auto vp = area.veh_at( tile );
        REQUIRE( vp );
        auto &cell = source.cells[key];
        cell.first = area.ter( tile ).id().str();
        cell.capture_parked_access( area, guest, *vp );
        REQUIRE( cell.chassis == car->realtime_entity_id );
        REQUIRE( ( boarding ? cell.seat : cell.door_part ) == car->part( index ).realtime_part_id );
        std::ostringstream wire;
        JsonOut out( wire );
        out.start_object();
        out.member( "version", 1 );
        out.member( "base", 0 );
        out.member( "z", 0 );
        source.write_cells( out, source.cells, true );
        out.end_object();
        peer_map client;
        REQUIRE( client.apply( wire.str(), true ) );
        source.version = 1;
        const auto &row = client.cells.at( key );
        const auto base = string_format( R"({"sequence":4,"version":1,"x":%d,"y":%d,"token":0,)",
                                         pos.x(), pos.y() );
        const std::string op = boarding ? R"("seat":)" + std::to_string( row.seat ) +
                               R"(,"chassis":)" + std::to_string( row.chassis ) + "}" :
                               R"("hatch":)" + std::to_string( row.door ) + "}";
        auto near_only = source;
        CHECK_FALSE( near_only.interact( guest, base + op, nullptr, nullptr, &sim ) );
        const auto action = base + R"("approach_vehicle":true,)" + op;
        auto expired = source;
        expired.cells.at( key ).remembered = true;
        CHECK_FALSE( expired.interact( guest, action, nullptr, nullptr, &sim ) );
        REQUIRE( source.interact( guest, action, nullptr, nullptr, &sim ) );
        CHECK_FALSE( guest.in_vehicle );
        CHECK( square_dist( guest.pos_abs(), pos ) == 5 );
        source.next_action = {};
        CHECK_FALSE( source.interact( guest, action, nullptr, nullptr, &sim ) );
        advance( 8 );
        REQUIRE( square_dist( guest.pos_abs(), pos ) > 1 );
    };
    SECTION( "walk before operating" ) {
        begin();
        advance( 130 );
        CHECK( guest.in_vehicle == boarding );
        CHECK( square_dist( guest.pos_abs(), pos ) == ( boarding ? 0 : 1 ) );
        if( boarding ) {
            CHECK( passenger_vehicle( area, guest ) == car );
        } else {
            CHECK( car->part( index ).open );
        }
        CHECK_FALSE( host.in_vehicle );
    }
    if( !boarding ) {
        SECTION( "approach from outside and close a door" ) {
            car->open( area, index );
            begin();
            REQUIRE( car->part( index ).open );
            advance( 130 );
            CHECK_FALSE( car->part( index ).open );
            CHECK( square_dist( guest.pos_abs(), pos ) == 1 );
        }
    }
    SECTION( "cancel the trip before arrival" ) {
        SECTION( "swap the part" ) {
            begin();
            ++car->part( index ).realtime_part_id;
        }
        SECTION( "manual cancel" ) {
            begin();
            input.combat.cancel_pressed = true;
        }
        SECTION( "vehicle starts moving then stops" ) {
            begin();
            car->velocity = 500;
            advance( 1 );
            car->velocity = 0;
        }
        SECTION( "the other player uses the part first" ) {
            begin();
            if( boarding ) {
                car->part( index ).set_flag( vp_flag::passenger_flag );
                advance( 1 );
                car->part( index ).remove_flag( vp_flag::passenger_flag );
            } else {
                car->open( area, index );
                advance( 1 );
                car->close( area, index );
            }
        }
        advance( 130 );
        CHECK_FALSE( guest.in_vehicle );
        CHECK_FALSE( car->part( index ).open );
        CHECK( square_dist( guest.pos_abs(), pos ) > 1 );
    }
}

TEST_CASE( "guest_waiting_observes_the_calendar_without_pausing_other_players",
           "[direct_lobby][mp_guest][mp_job]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    const tripoint_bub_ms tile( 63, 60, 0 );
    host.setpos( here, tile + tripoint::west );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81736 ) );
    guest.setpos( here, tile );
    const auto pos = here.get_abs( tile );
    const auto key = std::make_pair( pos.x(), pos.y() );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const auto start = [&]( int which ) {
        peer_map controls;
        controls.version = 1;
        controls.cells[key].first = here.ter( tile ).id().str();
        const auto request = std::string( R"({"sequence":1,"version":1,"token":0,"wait":)" ) +
                             std::to_string( which ) + R"(,"x":)" + std::to_string( pos.x() ) +
                             R"(,"y":)" + std::to_string( pos.y() ) + "}";
        return controls.interact( guest, request );
    };
    CHECK_FALSE( start( 4 ) );
    SECTION( "five calendar minutes" ) {
        REQUIRE( start( 1 ) );
        CHECK( sim.guest_activity_time( remote ) == 6250ms );
        const auto before = host.realtime_tile_position();
        player_command move;
        move.sequence = 1;
        move.movement.y = 1;
        sim.step( 50ms, { { player_id{ 1 }, move } } );
        CHECK( host.realtime_tile_position()[1] > before[1] );
        player_command stop;
        stop.sequence = 2;
        sim.step( 50ms, { { player_id{ 1 }, stop } } );
        for( int i = 2; i < 124; ++i ) {
            sim.step( 50ms, {} );
        }
        REQUIRE( guest.activity );
        sim.step( 50ms, {} );
        CHECK_FALSE( guest.activity );
    }
    SECTION( "fresh movement interrupts" ) {
        REQUIRE( start( 1 ) );
        player_command move;
        move.sequence = 1;
        move.movement.x = 1;
        sim.step( 50ms, { { remote, move } } );
        CHECK_FALSE( guest.activity );
    }
    SECTION( "caught breath" ) {
        guest.set_stamina( guest.get_stamina_max() / 2 );
        REQUIRE( start( 2 ) );
        sim.step( 50ms, {} );
        REQUIRE( guest.activity );
        guest.set_stamina( guest.get_stamina_max() );
        sim.step( 50ms, {} );
        CHECK_FALSE( guest.activity );
    }
    SECTION( "a world weather update wakes only the waiting guest" ) {
        auto &weather = get_weather();
        const auto original = weather.weather_override;
        const on_out_of_scope reset( [&] {
            weather.weather_override = original;
            weather.set_nextweather( calendar::turn );
            weather.update_weather();
        } );
        const auto change = [&]( const weather_type_id &id ) {
            weather.weather_override = id;
            weather.set_nextweather( calendar::turn );
            weather.update_weather();
            REQUIRE( weather.weather_id == id );
        };
        change( WEATHER_CLEAR );
        REQUIRE( start( 3 ) );
        sim.step( 50ms, {} );
        REQUIRE( guest.activity.id() == activity_id( "ACT_WAIT_WEATHER" ) );
        change( weather_type_id( "cloudy" ) );
        sim.step( 50ms, {} );
        CHECK_FALSE( guest.activity );
        CHECK_FALSE( host.activity );
    }
    SECTION( "weather changed since request" ) {
        REQUIRE( start( 3 ) );
        REQUIRE( guest.activity.id() == activity_id( "ACT_WAIT_WEATHER" ) );
        guest.activity.str_values[0] = "previous_weather";
        sim.step( 50ms, {} );
        CHECK_FALSE( guest.activity );
    }
    CHECK_FALSE( host.activity );
    sim.detach_guest( remote );
}

TEST_CASE( "guest_exercise_uses_real_seconds_and_validated_choices",
           "[direct_lobby][mp_guest][mp_job]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    const tripoint_bub_ms tile( 63, 60, 0 );
    host.setpos( here, tile + tripoint::west );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81735 ) );
    guest.setpos( here, tile );
    const auto pos = here.get_abs( tile );
    const auto key = std::make_pair( pos.x(), pos.y() );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    const int level = GENERATE( 1, 2, 3, 4 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, level == 1 ? 30 : 90 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const auto start = [&]( int intensity, int seconds ) {
        peer_map controls;
        controls.version = 1;
        controls.cells[key].first = here.ter( tile ).id().str();
        const auto request = std::string( R"({"sequence":1,"version":1,"token":0,"workout":[)" ) +
                             std::to_string( intensity ) + "," + std::to_string( seconds ) +
                             R"(],"x":)" + std::to_string( pos.x() ) + R"(,"y":)" + std::to_string( pos.y() ) + "}";
        return controls.interact( guest, request );
    };
    CHECK_FALSE( start( 5, 30 ) );
    CHECK_FALSE( start( level, -1 ) );
    CHECK_FALSE( guest.activity );
    REQUIRE( start( level, 30 ) );
    const char *ids[] = { "ACT_WORKOUT_LIGHT", "ACT_WORKOUT_MODERATE",
                          "ACT_WORKOUT_ACTIVE", "ACT_WORKOUT_HARD" };
    CHECK( guest.activity.id().str() == ids[level - 1] );
    CHECK( sim.guest_activity_time( remote ) == 30s );
    for( int i = 0; i < 20; ++i ) {
        sim.step( 50ms, {} );
    }
    CHECK( sim.guest_activity_time( remote ) == 29s );
    CHECK_FALSE( host.activity );
    peer_map cancel;
    CHECK( cancel.interact( guest, std::string( R"({"sequence":2,"cancel":")" ) +
                           ids[level - 1] + R"("})" ) );
    CHECK_FALSE( guest.activity );
    sim.detach_guest( remote );
}

TEST_CASE( "guest_camp_board_rechecks_the_pantry_and_visible_site", "[mp_camp][mp_job]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    const tripoint_bub_ms board( 65, 65, 0 );
    const auto site = here.get_abs( board );
    const auto center = project_to<coords::omt>( site );
    auto &host = get_avatar();
    host.setpos( here, board + tripoint::west );
    avatar guest;
    avatar other;
    guest.setID( character_id( 81980 ) );
    other.setID( character_id( 81981 ) );
    for( avatar *body : { &guest, &other } ) {
        body->set_body();
        body->normalize();
        body->stomach.empty();
        body->recalc_sight_limits();
    }
    guest.setpos( here, board + tripoint::south );
    other.setpos( here, board + tripoint::east );
    auto &pantry = *guest.get_faction();
    restore_on_out_of_scope stock( pantry.debug_food_supply() );
    restore_on_out_of_scope consumption( pantry.consumes_food );
    pantry.consumes_food = true;
    pantry.empty_food_supply();
    REQUIRE_FALSE( overmap_buffer.find_camp( center.xy() ) );
    basecamp camp( "Visitors", center );
    camp.set_owner( pantry.id );
    camp.set_bb_pos( site );
    overmap_buffer.add_camp( camp );
    auto &zones = zone_manager::get_manager();
    const on_out_of_scope cleanup( [&] {
        zones.clear();
        overmap_buffer.remove_camp( camp );
    } );
    here.furn_set( board, furn_id( "f_bulletin" ) );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    REQUIRE( sim.attach_guest( player_id{ 3 }, other, 0 ) );
    const on_out_of_scope leave( [&] {
        sim.detach_guest( player_id{ 3 } );
        sim.detach_guest( player_id{ 2 } );
    } );
    pantry.add_kcal( 500, calendar::turn_zero );
    REQUIRE( pantry.food_supply().kcal() == 500 );
    inventory_session first;
    inventory_session second;
    const auto offer = [&]( inventory_session &session, avatar &viewer, const std::string &verb ) {
        session.next_request = {};
        const auto reply = session.handle( viewer, here, R"({"verb":"camp_jobs","request":1,"x":)" +
                                           std::to_string( site.x() ) + R"(,"y":)" +
                                           std::to_string( site.y() ) + R"(,"z":0})" );
        INFO( reply );
        REQUIRE( reply.find( "campui:" ) == 0 );
        const auto obj = json_loader::from_string( reply.substr( 7 ) ).get_object();
        CHECK( obj.get_int( "request" ) == 1 );
        int index = 0;
        for( const JsonArray row : obj.get_array( "rows" ) ) {
            if( row.get_string( 0 ) == verb && row[2].get_bool() ) {
                return R"({"verb":"camp_job","request":2,"offer":)" +
                       std::to_string( obj.get_member( "offer" ).get_uint64() ) +
                       R"(,"row":)" + std::to_string( index ) + "}";
            }
            ++index;
        }
        FAIL( "Missing camp action" );
        return std::string();
    };
    const auto submit = [&]( inventory_session &session, avatar &viewer, const std::string &message ) {
        session.next_request = {};
        const auto reply = session.handle( viewer, here, message );
        REQUIRE( reply.find( "campui:" ) == 0 );
        const auto result = json_loader::from_string( reply.substr( 7 ) ).get_object();
        CHECK( result.get_int( "request" ) == 2 );
        return result.get_bool( "started" );
    };
    SECTION( "camp facilities draw only the spare fuel in the selected storage" ) {
        const auto found = overmap_buffer.find_camp( center.xy() );
        REQUIRE( found );
        basecamp &base = **found;
        base.add_expansion( "faction_base_shelter_0", center, base_camps::base_dir );
        const auto tile = board + tripoint::north;
        const auto pos = here.get_abs( tile );
        zones.add( "store", zone_type_id( "CAMP_STORAGE" ), pantry.id, false, true, pos, pos );
        const auto facility = tile + tripoint::east;
        here.furn_set( facility, furn_id( "f_forge" ) );
        const itype_id tool( "fake_forge" );
        const itype_id fuel = item( tool ).ammo_default();
        REQUIRE_FALSE( fuel.is_null() );
        const int per_use = tool->charge_factor();
        REQUIRE( per_use > 0 );
        const recipe &plan = recipe_id( "faction_base_modular_shelter_brazier" ).obj();
        const requirement_data reqs( { { tool_comp( tool, 1 ) }, { tool_comp( tool, 1 ) } },
                                     {}, { { item_comp( fuel, 1 ) } } );
        const auto refill = [&]( int amount ) {
            here.i_clear( tile );
            here.add_item_or_charges( tile, item( fuel, calendar::turn, amount ) );
        };
        refill( 2 * per_use );
        basecamp::board_project short_order;
        CHECK_FALSE( base.project_supplies( guest ).reserve( plan, reqs, short_order ) );
        const int total = 2 * per_use + 1;
        refill( total );
        const auto supplies = base.project_supplies( guest );
        REQUIRE( supplies.facilities.count( tool ) );
        CHECK( supplies.facilities.at( tool ) == fuel );
        const requirement_data powered( { { tool_comp( tool, 2 ) } }, {}, {} );
        CHECK( powered.can_make_with_inventory( supplies.crafting, plan.get_component_filter(),
                                                1, craft_flags::none, false ) );
        basecamp::board_project selected;
        REQUIRE( supplies.reserve( plan, reqs, selected ) );
        REQUIRE( selected.materials.size() == 1 );
        CHECK( selected.materials.front().type == fuel );
        CHECK( selected.materials.front().count == total );
        CHECK( selected.materials.front().source->charges == total );
        const requirement_data component( {}, {}, { { item_comp( tool, 1 ) } } );
        basecamp::board_project invalid;
        CHECK_FALSE( supplies.reserve( plan, component, invalid ) );
        refill( total );
        basecamp::board_project replaced;
        REQUIRE( base.project_supplies( guest ).reserve( plan, reqs, replaced ) );
        CHECK( replaced.materials != selected.materials );
        here.furn_set( facility, furn_id( "f_null" ) );
        basecamp::board_project removed;
        const auto missing = base.project_supplies( guest );
        CHECK_FALSE( powered.can_make_with_inventory( missing.crafting, plan.get_component_filter(),
                     1, craft_flags::none, false ) );
        CHECK_FALSE( missing.reserve( plan, reqs, removed ) );
        CHECK( here.i_at( tile ).begin()->charges == total );

        base.add_expansion( "faction_base_modular_shelter_brazier", center, base_camps::base_dir );
        const auto completed = base.project_supplies( guest );
        const itype_id pot( "pot" );
        const requirement_data reusable( { { tool_comp( pot, -1 ) } }, {}, {} );
        REQUIRE( completed.facilities.count( pot ) );
        CHECK( reusable.can_make_with_inventory( completed.crafting, plan.get_component_filter(),
                                                1, craft_flags::none, false ) );
        basecamp::board_project cooking;
        REQUIRE( completed.reserve( plan, reusable, cooking ) );
        CHECK( cooking.materials.empty() );
        CHECK( cooking.charges.empty() );
        const requirement_data consume( {}, {}, { { item_comp( pot, 1 ) } } );
        CHECK_FALSE( completed.reserve( plan, consume, cooking ) );
    }
    SECTION( "the selected storage and worker must survive confirmation, and only one crew is dispatched" ) {
        const auto found = overmap_buffer.find_camp( center.xy() );
        REQUIRE( found );
        basecamp &base = **found;
        base.add_expansion( "faction_base_shelter_0", center, base_camps::base_dir );
        const auto tile = board + tripoint::north;
        const auto pos = here.get_abs( tile );
        zones.add( "store", zone_type_id( "CAMP_STORAGE" ), pantry.id, false, true, pos, pos );
        const auto supply = [&] {
            here.add_item_or_charges( tile, item( itype_id( "brazier" ) ) );
            here.add_item_or_charges( tile, item( itype_id( "pot" ) ) );
            // The mapgen update places a table, adding a construction requirement
            // to the two components named in the recipe.
            here.add_item_or_charges( tile, item( itype_id( "w_table" ) ) );
        };
        supply();
        pantry.add_kcal( 50000, calendar::turn_zero );
        npc &worker = spawn_npc( point_bub_ms( 66, 66 ), "test_talker" );
        worker.set_fac( pantry.id );
        worker.set_skill_level( skill_id( "fabrication" ), 7 );
        base.add_assignee( worker.getID() );
        const auto ptr = overmap_buffer.find_npc( worker.getID() );
        REQUIRE( ptr );
        comp_list team{ ptr };
        const bool pair = GENERATE( false, true );
        CAPTURE( pair );
        if( pair ) {
            npc &second_worker = spawn_npc( point_bub_ms( 67, 66 ), "test_talker" );
            second_worker.set_fac( pantry.id );
            second_worker.set_skill_level( skill_id( "fabrication" ), 7 );
            base.add_assignee( second_worker.getID() );
            team.push_back( overmap_buffer.find_npc( second_worker.getID() ) );
            REQUIRE( team.back() );
        }
        const auto project = [&]( bool returning ) {
            for( const auto &job : base.board_projects( guest, team ) ) {
                if( job.job.parameters == "faction_base_modular_shelter_brazier" &&
                    job.returning == returning && job.crew.size() == team.size() ) {
                    return job;
                }
            }
            FAIL( "Missing shelter brazier project" );
            return basecamp::board_project{};
        };
        CAPTURE( base.available_calories(), team.size(), worker.is_active(), worker.has_companion_mission(),
                 worker.assigned_camp == center, base.allowed_access_by( worker ) );
        const auto old = project( false );
        REQUIRE( old.materials.size() == 3 );
        here.i_clear( tile );
        supply();
        CHECK_FALSE( base.apply_project( guest, team, old ) );
        CHECK_FALSE( worker.has_companion_mission() );
        const auto fresh = project( false );
        CHECK_FALSE( base.apply_project( guest, {}, fresh ) );
        if( pair ) {
            const auto solo = base.board_projects( guest, { ptr } );
            CHECK( std::any_of( solo.begin(), solo.end(), [&]( const auto &job ) {
                return job.job.parameters == fresh.job.parameters && job.work > fresh.work;
            } ) );
            CHECK_FALSE( base.apply_project( guest, { ptr }, fresh ) );
            CHECK_FALSE( worker.has_companion_mission() );
        }
        CHECK( here.i_at( tile ).size() == 3 );
        REQUIRE( base.apply_project( guest, team, fresh ) );
        CHECK( here.i_at( tile ).empty() );
        CHECK( worker.has_companion_mission() );
        CHECK_FALSE( base.apply_project( other, team, fresh ) );
        const auto early = project( true );
        CHECK_FALSE( early.ready );
        CHECK_FALSE( base.apply_project( guest, {}, early ) );
        worker.companion_mission_time_ret = calendar::turn;
        if( pair ) {
            REQUIRE( team.back()->has_companion_mission() );
            CHECK_FALSE( project( true ).ready );
            team.back()->companion_mission_time_ret = calendar::turn;
        }
        const auto ready = project( true );
        REQUIRE( ready.ready );
        REQUIRE( base.apply_project( other, {}, ready ) );
        CHECK_FALSE( worker.has_companion_mission() );
        CHECK( base.has_provides( "fbmc_shelter_fire" ) );
        CHECK_FALSE( base.apply_project( guest, {}, ready ) );
        for( const auto &member : team ) {
            CHECK_FALSE( member->has_companion_mission() );
            base.remove_assignee( member->getID() );
        }
    }
    SECTION( "one remaining meal" ) {
        const auto a = offer( first, guest, "meal" );
        const auto b = offer( second, other, "meal" );
        REQUIRE( submit( first, guest, a ) );
        CHECK_FALSE( submit( second, other, b ) );
        CHECK_FALSE( submit( first, guest, a ) );
        CHECK( pantry.food_supply().kcal() == 0 );
    }
    SECTION( "board removed before confirmation" ) {
        const auto a = offer( first, guest, "meal" );
        here.furn_set( board, furn_id( "f_null" ) );
        CHECK_FALSE( submit( first, guest, a ) );
        CHECK( pantry.food_supply().kcal() == 500 );
    }
    SECTION( "only the original food from the designated zone" ) {
        const auto tile = board + tripoint::north;
        const auto pos = here.get_abs( tile );
        for( const char *id : { "CAMP_STORAGE", "CAMP_FOOD" } ) {
            zones.add( id, zone_type_id( id ), pantry.id, false, true, pos, pos );
        }
        const item food( itype_id( "test_100_kcal" ) );
        here.add_item_or_charges( tile, food );
        const auto old = offer( first, guest, "food" );
        here.i_clear( tile );
        here.add_item_or_charges( tile, food );
        CHECK_FALSE( submit( first, guest, old ) );
        CHECK( pantry.food_supply().kcal() == 500 );
        const auto fresh = offer( first, guest, "food" );
        REQUIRE( submit( first, guest, fresh ) );
        CHECK_FALSE( submit( first, guest, fresh ) );
        CHECK( pantry.food_supply().kcal() == 600 );
        CHECK( here.i_at( tile ).empty() );
    }
    CHECK_FALSE( host.activity );
}

TEST_CASE( "guest_vehicle_zones_keep_the_selected_chassis_and_part", "[mp_zone][mp_garage][mp_job]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 60, 65, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81991 ) );
    guest.name = "Mechanic";
    guest.recalc_sight_limits();
    const tripoint_bub_ms start( 65, 65, 0 );
    guest.setpos( here, start );

    const auto site = start + point( 3, 0 );
    const int op = GENERATE( 4, 5 );
    CAPTURE( op );
    const bool repair = op == 4;
    guest.set_skill_level( skill_id( "mechanics" ), 2 );
    auto &zones = zone_manager::get_manager();
    on_out_of_scope clear_zone( [&]() { zones.clear(); } );
    here.ter_set( site, ter_str_id( "t_floor" ) );
    vehicle *car = here.add_vehicle( vproto_id( "none" ), site, 270_degrees, 0, 0, false );
    REQUIRE( car );
    REQUIRE( car->install_part( here, point_rel_ms::zero, vpart_id( "frame_wood_light" ) ) == 0 );
    car->is_locked = false;
    car->set_owner( faction_id( "your_followers" ) );
    here.add_vehicle_to_cache( car );
    auto &frame = car->part( 0 );
    item_location supplies;
    if( repair ) {
        car->set_hp( frame, frame.info().durability / 2, false );
        item tape( itype_id( "duct_tape" ) );
        tape.charges = 25 * frame.get_base().repairable_levels();
        REQUIRE( tape.charges > 0 );
        supplies = here.add_item_or_charges_ret_loc( start, tape );
    }
    const int damage = frame.damage();
    zones.add( "Work", zone_type_id( repair ? "VEHICLE_REPAIR" : "VEHICLE_DECONSTRUCT" ),
               faction_id( "your_followers" ), false, true, here.get_abs( site ), here.get_abs( site ) );
    guest.invalidate_crafting_inventory();
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    peer_map terrain;
    terrain.version = 2;
    const auto p = guest.pos_abs();
    auto &tile = terrain.cells[{ p.x(), p.y() }];
    tile.first = here.ter( start ).id().str();
    tile.changed_at = 2;
    std::ostringstream wire;
    wire << R"({"work_zone":)" << op << R"(,"token":0,"sequence":1,"version":2,"x":)" << p.x()
         << ",\"y\":" << p.y() << "}";
    REQUIRE( terrain.interact( guest, wire.str() ) );
    REQUIRE( guest.activity );
    CHECK( peer_activity_visible( guest.activity.id().str() ) );
    const auto status = fp3d_hud::activity_status( guest, here );
    REQUIRE( status );
    CHECK( status->remaining.empty() );
    player_command input;
    const auto advance = [&]( int count ) {
        for( int i = 0; i < count; ++i ) {
            ++input.sequence;
            sim.step( 50ms, { { remote, input } } );
        }
    };

    advance( 1 );
    REQUIRE( frame.realtime_part_id );
    SECTION( "replacement part en route" ) {
        ++frame.realtime_part_id;
        advance( 100 );
        CHECK( guest.pos_bub( here ) == start );
        CHECK( frame.damage() == damage );
    }
    SECTION( "arrive and work" ) {
        const activity_id child( "ACT_VEHICLE" );
        for( int i = 0; i < 120 && guest.activity.id() != child; ++i ) {
            advance( 1 );
        }
        REQUIRE( guest.activity.id() == child );
        REQUIRE( sim.guest_activity_time( remote ) );
        CHECK( guest.activity.name == ( repair ? "ACT_VEHICLE_REPAIR" : "ACT_VEHICLE_DECONSTRUCTION" ) );
        const int cost = guest.activity.moves_left;
        advance( 1 );
        REQUIRE( guest.activity.id() == child );
        CHECK( guest.activity.moves_left < cost );
        SECTION( "removed zone" ) {
            zones.clear();
            guest.activity.moves_left = 1;
            advance( 1 );
            CHECK( frame.damage() == damage );
            if( repair ) {
                CHECK( supplies );
            }
        }
        SECTION( "complete and replan" ) {
            guest.activity.moves_left = 1;
            advance( 2 );
            if( repair ) {
                CHECK( frame.damage() < damage );
                CHECK_FALSE( supplies );
            } else {
                CHECK_FALSE( here.veh_at( site ) );
            }
        }
    }
    CHECK_FALSE( guest.activity );
    CHECK_FALSE( host.activity );
}

TEST_CASE( "guest_work_zones_bind_the_project_and_release_incomplete_work", "[mp_zone][mp_site][mp_job]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 60, 65, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81991 ) );
    guest.name = "Builder";
    guest.recalc_sight_limits();
    const tripoint_bub_ms start( 65, 65, 0 );
    guest.setpos( here, start );

    const auto site = start + point( 3, 0 );
    const int op = GENERATE( 1, 2, 3 );
    const bool distant = op == 1 && GENERATE( false, true );
    const auto supply = start + point( 0, 10 );
    item_location stock;
    CAPTURE( op, distant );
    auto &zones = zone_manager::get_manager();
    on_out_of_scope clear_zone( [&]() { zones.clear(); } );
    const auto add_plan = [&]( const construction_str_id &id ) {
        zones.clear();
        zones.add( "Plan", zone_type_id( "CONSTRUCTION_BLUEPRINT" ), faction_id( "your_followers" ),
                   false, true, here.get_abs( site ), here.get_abs( site ),
                   make_shared_fast<blueprint_options>( id->post_terrain, id->group, id->id ) );
    };
    item_location source;
    item_location busy;
    if( op == 1 ) {
        guest.set_skill_level( skill_id( "fabrication" ), 3 );
        here.ter_set( site, ter_str_id( "t_floor" ) );
        for( int i = 0; i < 4; ++i ) {
            here.add_item_or_charges( start, item( itype_id( "2x4" ) ) );
        }
        for( const char *id : { "wood_panel", "wood_sheet", "hammer", "saw" } ) {
            here.add_item_or_charges( start, item( itype_id( id ) ) );
        }
        item nails( itype_id( "nail" ) );
        nails.charges = distant ? 3 : 8;
        source = here.add_item_or_charges_ret_loc( start, nails );
        add_plan( construction_str_id( "constr_table" ) );
        if( distant ) {
            REQUIRE( guest.wear_item( item( itype_id( "backpack" ) ), false ) );
            nails.charges = 20;
            stock = here.add_item_or_charges_ret_loc( supply, nails );
            REQUIRE( stock );
            stock->realtime_item_id = 82315;
            zones.add( "Stock", zone_type_id( "LOOT_UNSORTED" ), faction_id( "your_followers" ),
                       false, true, here.get_abs( supply ), here.get_abs( supply ) );
        }
    } else if( op == 3 ) {
        guest.set_wielded_item( item( itype_id( "knife_huge" ) ) );
        source = here.add_item_or_charges_ret_loc( site,
                 item::make_corpse( mtype_id( "mon_rabbit" ), calendar::turn ) );
        zones.add( "Work", zone_type_id( "LOOT_CORPSE" ), faction_id( "your_followers" ),
                   false, true, here.get_abs( site ), here.get_abs( site ) );
    } else {
        zones.add( "Disassemble", zone_type_id( "DISASSEMBLE" ), faction_id( "your_followers" ),
                   false, true, here.get_abs( site ), here.get_abs( site ) );
        const itype_id bundle( "test_rag_bundle" );
        busy = here.add_item_or_charges_ret_loc( site, item( bundle ) );
        REQUIRE( busy );
        busy->set_var( "activity_var", host.name );
        source = here.add_item_or_charges_ret_loc( site, item( bundle ) );
    }
    REQUIRE( source );
    guest.invalidate_crafting_inventory();
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    peer_map terrain;
    terrain.version = 2;
    const auto p = guest.pos_abs();
    auto &tile = terrain.cells[{ p.x(), p.y() }];
    tile.first = here.ter( start ).id().str();
    tile.changed_at = 2;
    std::ostringstream wire;
    wire << R"({"work_zone":)" << op << R"(,"token":0,"sequence":1,"version":2,"x":)" << p.x()
         << ",\"y\":" << p.y() << "}";
    REQUIRE( terrain.interact( guest, wire.str() ) );
    REQUIRE( guest.activity );
    CHECK( peer_activity_visible( guest.activity.id().str() ) );
    const auto status = fp3d_hud::activity_status( guest, here );
    REQUIRE( status );
    CHECK( status->remaining.empty() );
    player_command input;
    const auto advance = [&]( int count ) {
        for( int i = 0; i < count; ++i ) {
            ++input.sequence;
            sim.step( 50ms, { { remote, input } } );
        }
    };

    advance( 2 );
    REQUIRE( source );
    CHECK_FALSE( source->has_var( "activity_var" ) );
    if( distant ) {
        REQUIRE( stock );
        REQUIRE( stock->charges == 20 );
        SECTION( "do not take a replacement supply" ) {
            stock.remove_item();
            auto other = here.add_item_or_charges_ret_loc( supply,
                         item( itype_id( "nail" ), calendar::turn, 20 ) );
            advance( 500 );
            REQUIRE( other );
            CHECK( other->charges == 20 );
            REQUIRE( source );
            CHECK( source->charges == 3 );
            CHECK_FALSE( here.partial_con_at( site ) );
            CHECK_FALSE( guest.activity );
        }
        SECTION( "pay only the deficit still outstanding at pickup" ) {
            const int local = GENERATE( 3, 6, 8 );
            source->charges = local;
            for( int i = 0; i < 500 && !here.partial_con_at( site ); ++i ) {
                advance( 1 );
            }
            CAPTURE( local, guest.pos_bub( here ), guest.activity.id().str() );
            REQUIRE( stock );
            CHECK( stock->realtime_item_id == 82315 );
            CHECK( stock->charges == 20 - ( 8 - local ) );
            REQUIRE( guest.activity.id().str() == "ACT_BUILD" );
            REQUIRE_FALSE( source );
            const auto *partial = here.partial_con_at( site );
            REQUIRE( partial );
            int paid = 0;
            for( const item &component : partial->components ) {
                if( component.typeId() == itype_id( "nail" ) ) {
                    paid += component.charges;
                    CHECK( component.realtime_item_id != 82315 );
                }
            }
            CHECK( paid == 8 );
            CHECK_FALSE( host.activity );
        }
        return;
    }
    SECTION( "replacement or removal en route" ) {
        if( op == 1 ) {
            add_plan( construction_str_id( "constr_veh" ) );
        } else {
            zones.clear();
        }
        advance( 100 );
        CHECK( guest.pos_bub( here ) == start );
        CHECK( source );
        CHECK_FALSE( here.partial_con_at( site ) );
    }
    if( op == 1 ) {
        SECTION( "finish the last blueprint tile once and stop planning" ) {
            sim.set_room_work_clock( true );
            for( int i = 0; i < 120 && guest.activity.id().str() != "ACT_BUILD"; ++i ) {
                advance( 1 );
            }
            REQUIRE( guest.activity.id().str() == "ACT_BUILD" );
            REQUIRE_FALSE( source );
            auto *partial = here.partial_con_at( site );
            REQUIRE( partial );
            REQUIRE( partial->id == construction_str_id( "constr_table" ).id() );
            partial->counter = 9999999;
            REQUIRE( sim.guest_activity_time( remote ) == 2s );
            advance( 39 );
            REQUIRE( here.partial_con_at( site ) );
            CHECK_FALSE( here.has_furn( site ) );
            advance( 1 );
            CHECK_FALSE( here.partial_con_at( site ) );
            REQUIRE( here.furn( site ).id().str() == "f_table" );
            advance( 20 );
            CHECK_FALSE( guest.activity );
            CHECK_FALSE( host.activity );
            CHECK_FALSE( here.partial_con_at( site ) );
            CHECK( here.furn( site ).id().str() == "f_table" );
        }
    }
    SECTION( "withdraw the zone while working" ) {
        const activity_id child( op == 1 ? "ACT_BUILD" :
                                 op == 3 ? "ACT_BUTCHER_FULL" : "ACT_DISASSEMBLE" );
        for( int i = 0; i < 120 && guest.activity.id() != child; ++i ) {
            advance( 1 );
        }
        REQUIRE( guest.activity.id() == child );
        CHECK_FALSE( host.activity );
        advance( op == 1 ? 21 : 1 );
        REQUIRE( sim.guest_activity_time( remote ) );
        REQUIRE( guest.activity.id() == child );
        if( op == 3 ) {
            REQUIRE( source );
            SECTION( "the same corpse cannot be claimed by a second player" ) {
                host.setpos( here, site + point::north );
                host.set_wielded_item( item( itype_id( "knife_huge" ) ) );
                host.assign_activity( activity_id( "ACT_MULTIPLE_BUTCHER" ) );
                advance( 2 );
                CHECK_FALSE( host.activity );
                REQUIRE( guest.activity.id() == child );
                zones.clear();
                advance( 1 );
                REQUIRE( source );
                CHECK( butcher_get_progress( *source, butcher_type::FULL ) > 0.0 );
            }
            SECTION( "replaced corpse has no progress" ) {
                source.remove_item();
                auto replacement = here.add_item_or_charges_ret_loc( site,
                                   item::make_corpse( mtype_id( "mon_rabbit" ), calendar::turn ) );
                advance( 1 );
                REQUIRE( replacement );
                CHECK( butcher_get_progress( *replacement, butcher_type::FULL ) == 0.0 );
            }
            SECTION( "disconnect saves the original work" ) {
                sim.detach_guest( remote );
                REQUIRE( source );
                CHECK( butcher_get_progress( *source, butcher_type::FULL ) > 0.0 );
            }
            SECTION( "lost tool at completion" ) {
                guest.get_wielded_item().remove_item();
                guest.activity.moves_left = 1;
                advance( 1 );
                CHECK( source );
            }
        } else {
            REQUIRE_FALSE( source );
        }
        if( op == 1 ) {
            const auto *partial = here.partial_con_at( site );
            REQUIRE( partial );
            const int progress = partial->counter;
            CHECK( progress > 0 );
            zones.clear();
            advance( 21 );
            REQUIRE( here.partial_con_at( site ) );
            CHECK( here.partial_con_at( site )->counter == progress );
        } else if( op == 2 ) {
            const auto *job = dynamic_cast<const disassemble_activity_actor *>( guest.activity.get_actor() );
            REQUIRE( job );
            item_location partial = job->target;
            REQUIRE( partial );
            CHECK( partial->get_var( "activity_var" ) == guest.name );
            const int progress = partial->item_counter;
            CHECK( progress > 0 );
            SECTION( "zone removed" ) {
                zones.clear();
                advance( 2 );
                REQUIRE( partial );
                CHECK_FALSE( partial->has_var( "activity_var" ) );
                CHECK( partial->item_counter == progress );
            }
            SECTION( "disconnect and hand off to host" ) {
                sim.release_guest_reservations( remote );
                REQUIRE( partial );
                CHECK_FALSE( partial->has_var( "activity_var" ) );
                sim.detach_guest( remote );
                host.setpos( here, site + point::north );
                host.assign_activity( activity_id( "ACT_MULTIPLE_DIS" ) );
                sim.step( 50ms, {} );
                REQUIRE( host.activity.id() == child );
                REQUIRE( partial );
                CHECK( partial->get_var( "activity_var" ) == host.name );
                CHECK( partial->item_counter == progress );
                sim.step( 50ms, {} );
                REQUIRE( partial );
                CHECK( partial->item_counter > progress );
                host.cancel_activity();
            }
            REQUIRE( busy );
            CHECK( busy->get_var( "activity_var" ) == host.name );
        }
    }
    CHECK_FALSE( guest.activity );
}

TEST_CASE( "guest_auto_pickup_uses_the_walkers_own_rules", "[mp_job][mp_loot][mp_auto]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    using rules = auto_pickup::guest_rules;
    clear_map();
    clear_avatar();
    set_time_to_day();
    auto &host = get_avatar();
    auto &here = get_map();
    const tripoint_bub_ms tile( 65, 65, 0 );
    host.setpos( here, tile + tripoint::north );
    avatar guest;
    avatar other;
    for( auto *who : { &guest, &other } ) {
        who->set_body();
        who->normalize();
        who->setID( character_id( who == &guest ? 81001 : 81002 ) );
        who->recalc_sight_limits();
        who->setpos( here, tile + ( who == &guest ? tripoint::west : tripoint::east ) );
        REQUIRE( who->wear_item( item( itype_id( "backpack" ) ), false ) );
    }
    const itype_id fruit( "apple" );
    auto apple = here.add_item_or_charges_ret_loc( tile, item( fruit ) );
    REQUIRE( apple );
    apple->realtime_item_id = 10209001;
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    REQUIRE( sim.attach_guest( player_id{ 3 }, other, 0 ) );
    const on_out_of_scope cleanup( [&] {
        zone_manager::get_manager().clear();
        sim.detach_guest( player_id{ 3 } );
        sim.detach_guest( remote );
    } );
    inventory_session server;
    const auto configure = [&]( int choice ) {
        inventory_snapshot panel;
        server.next_request = {};
        REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
        const auto row = std::find_if( panel.details.begin(), panel.details.end(),
        []( const auto &entry ) { return entry.sprite == "apple"; } );
        REQUIRE( row != panel.details.end() );
        panel.request( row - panel.details.begin(), "pickup_rule", choice );
        server.next_request = {};
        inventory_snapshot fresh;
        REQUIRE( fresh.read( server.handle( guest, here, panel.pending ) ) );
        CAPTURE( choice, fresh.feedback, panel.pending );
        REQUIRE( fresh.feedback.empty() );
    };
    configure( 0 );
    REQUIRE( rules( guest ).includes( *apple ) );
    CHECK_FALSE( rules( other ).includes( *apple ) );
    CHECK_FALSE( rules( host ).includes( *apple ) );
    CHECK( guest_autopickup( guest, here ) == 0 );
    SECTION( "wildcards use stable IDs and later exclusions stay personal" ) {
        configure( 0 );
        rules policy( guest );
        REQUIRE( policy.append( "+app*" ) );
        CHECK_FALSE( policy.append( "+app*" ) );
        CHECK_FALSE( policy.append( "+a\n-b" ) );
        CHECK_FALSE( policy.append( "-" ) );
        CHECK( policy.match( *apple ) == rule_state::WHITELISTED );
        REQUIRE( policy.append( "-apple" ) );
        policy.flags |= rules::adjacent;
        policy.save( guest );
        CHECK( rules( guest ).match( *apple ) == rule_state::BLACKLISTED );
        CHECK( rules( other ).match( *apple ) == rule_state::NONE );
        CHECK( guest_autopickup( guest, here ) == 0 );
        configure( 33 );
        CHECK( rules( guest ).match( *apple ) == rule_state::WHITELISTED );
        CHECK( guest_autopickup( guest, here ) == 1 );
    }
    SECTION( "a container holding excluded contents is left intact" ) {
        configure( rules::adjacent );
        item bag( itype_id( "backpack" ) );
        REQUIRE( bag.put_in( item( itype_id( "rock" ) ), pocket_type::CONTAINER ).success() );
        here.i_clear( tile );
        auto dropped = here.add_item_or_charges_ret_loc( tile, bag );
        REQUIRE( dropped );
        rules::set_item( guest, *dropped, true );
        rules policy( guest );
        REQUIRE( policy.append( "-rock" ) );
        policy.save( guest );
        CHECK( guest_autopickup( guest, here ) == 0 );
        REQUIRE( dropped );
        CHECK( dropped->only_item().typeId() == itype_id( "rock" ) );
        CHECK( here.i_at( tile ).size() == 1 );
    }
    SECTION( "walking onto an eligible stack picks it up" ) {
        player_command move;
        move.movement.x = 1;
        for( int i = 1; i <= 20 && guest.pos_bub( here ) != tile; ++i ) {
            move.sequence = i;
            sim.step( 50ms, { { remote, move } } );
        }
        REQUIRE( guest.pos_bub( here ) == tile );
        CHECK( guest.amount_of( fruit ) == 1 );
        CHECK( here.i_at( tile ).empty() );
    }
    SECTION( "two adjacent players cannot claim the same stack" ) {
        configure( rules::adjacent );
        rules::set_item( other, *apple, true );
        rules policy( other );
        policy.flags |= rules::enabled | rules::adjacent;
        policy.save( other );
        CHECK( guest_autopickup( other, here ) == 1 );
        CHECK( guest_autopickup( guest, here ) == 0 );
        CHECK( other.amount_of( fruit ) == 1 );
        CHECK( guest.amount_of( fruit ) == 0 );
    }
    SECTION( "zone vetoes a match and the master switch retains rules" ) {
        configure( rules::adjacent );
        const auto pos = here.get_abs( tile );
        zone_manager::get_manager().add( "skip", zone_type_id( "NO_AUTO_PICKUP" ),
                                        guest.get_faction()->id, false, true, pos, pos );
        CHECK( guest_autopickup( guest, here ) == 0 );
        configure( rules::enabled );
        zone_manager::get_manager().clear();
        REQUIRE( apple );
    apple->realtime_item_id = 10209001;
        CHECK( rules( guest ).includes( *apple ) );
        CHECK( guest_autopickup( guest, here ) == 0 );
        configure( 0 );
        CHECK_FALSE( rules( guest ).includes( *apple ) );
    }
    CHECK( host.amount_of( fruit ) == 0 );
}

TEST_CASE( "guest_loot_orders_recheck_the_load_and_live_zone_at_each_stop", "[mp_zone][mp_loot][mp_job]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 60, 65, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81991 ) );
    guest.name = "Sorter";
    guest.recalc_sight_limits();
    const tripoint_bub_ms start( 65, 65, 0 );
    guest.setpos( here, start );
    REQUIRE( guest.wear_item( item( itype_id( "backpack" ) ), false ) );
    const auto source = start + point( 4, 0 );
    const auto dest = start + point( -3, 0 );
    const itype_id rock( "rock" );
    const faction_id allies( "your_followers" );
    auto &zones = zone_manager::get_manager();
    on_out_of_scope clear_zone( [&]() { zones.clear(); } );
    const int op = GENERATE( 1, 2, 3 );
    CAPTURE( op );
    item_location load;
    if( op == 2 ) {
        const zone_type_id unload( "UNLOAD_ALL" );
        zones.add( "Unpack", unload, allies, false, true, here.get_abs( source ),
                   here.get_abs( source ), zone_options::create( unload ) );
        item pack( itype_id( "backpack" ) );
        pack.force_insert_item( item( rock ), pocket_type::CONTAINER );
        load = here.add_item_or_charges_ret_loc( source, pack );
    } else {
        item object( rock );
        if( op == 1 ) {
            zones.add( "From", zone_type_id( "LOOT_UNSORTED" ), allies, false, true,
                       here.get_abs( source ), here.get_abs( source ) );
        } else {
            object.set_var( "activity_var", host.name );
            here.add_item_or_charges( source, object );
            object.set_var( "activity_var", guest.name );
        }
        load = here.add_item_or_charges_ret_loc( source, object );
        zones.add( "To", zone_type_id( op == 1 ? "LOOT_DEFAULT" : "LOOT_UNSORTED" ), allies,
                   false, true, here.get_abs( dest ), here.get_abs( dest ) );
    }
    REQUIRE( load );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    peer_map terrain;
    terrain.version = 2;
    const auto p = guest.pos_abs();
    auto &tile = terrain.cells[{ p.x(), p.y() }];
    tile.first = here.ter( start ).id().str();
    tile.changed_at = 2;
    std::ostringstream wire;
    wire << R"({"loot_zone":)" << op << R"(,"token":0,"sequence":1,"version":2,"x":)" << p.x()
         << ",\"y\":" << p.y() << "}";
    REQUIRE( terrain.interact( guest, wire.str() ) );
    REQUIRE( guest.activity );
    CHECK( peer_activity_visible( guest.activity.id().str() ) );
    CHECK_FALSE( sim.guest_activity_time( remote ) );
    const auto status = fp3d_hud::activity_status( guest, here );
    REQUIRE( status );
    CHECK( status->remaining.empty() );
    player_command input;
    const auto advance = [&]( int count ) {
        for( int i = 0; i < count; ++i ) {
            ++input.sequence;
            sim.step( 50ms, { { remote, input } } );
        }
    };
    advance( 2 );
    REQUIRE( load );
    SECTION( "replacement before collection" ) {
        load.remove_item();
        here.add_item_or_charges( source, item( rock ) );
        advance( 90 );
        CHECK( guest.pos_bub( here ) == start );
        CHECK( here.i_at( dest ).empty() );
        CHECK( guest.amount_of( rock ) == 0 );
    }
    SECTION( "transfer" ) {
        if( op == 2 ) {
            advance( 130 );
            REQUIRE( load );
            CHECK( load->empty() );
            CHECK( here.i_at( source ).size() == 2 );
            CHECK( guest.amount_of( rock ) == 0 );
        } else {
            for( int i = 0; i < 120 && load; ++i ) {
                advance( 1 );
            }
            REQUIRE_FALSE( load );
            REQUIRE( guest.amount_of( rock ) == 1 );
            SECTION( "destination removed" ) {
                zones.clear();
                advance( 160 );
                CHECK( guest.amount_of( rock ) == 1 );
                CHECK( here.i_at( dest ).empty() );
            }
            SECTION( "delivery" ) {
                advance( 160 );
                CHECK( guest.amount_of( rock ) == 0 );
                REQUIRE( here.i_at( dest ).size() == 1 );
                CHECK( here.i_at( dest ).begin()->typeId() == rock );
                CHECK_FALSE( here.i_at( dest ).begin()->has_var( "activity_var" ) );
                if( op == 3 ) {
                    REQUIRE( here.i_at( source ).size() == 1 );
                    CHECK( here.i_at( source ).begin()->get_var( "activity_var" ) == host.name );
                }
            }
        }
    }
    CHECK_FALSE( guest.activity );
    CHECK_FALSE( host.activity );
}

TEST_CASE( "guest_plot_orders_recheck_live_seeds_and_fertilizer", "[mp_zone][mp_farm][mp_job]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    restore_on_out_of_scope reset_weather( get_weather().forced_temperature );
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    get_weather().forced_temperature = units::from_celsius( 21 );
    get_weather().clear_temp_cache();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 60, 65, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81993 ) );
    guest.name = "Farmer";
    guest.recalc_sight_limits();
    const tripoint_bub_ms start( 65, 65, 0 );
    guest.setpos( here, start );
    REQUIRE( guest.wear_item( item( itype_id( "backpack" ) ), false ) );
    const int type = GENERATE( 0, 1, 2, 3, 4 );
    CAPTURE( type );
    const bool fertilize = type == 1;
    const bool till = type == 2;
    const bool fetch = type >= 3;
    const itype_id seed( "seed_carrot" );
    const itype_id fertilizer( "fertilizer_commercial" );
    const auto site = start + point( 4, 0 );
    here.ter_set( site, ter_str_id( till ? "t_dirt" : "t_dirtmound" ) );
    auto &zones = zone_manager::get_manager();
    on_out_of_scope clear_zone( [&]() { zones.clear(); } );
    const auto plot = [&]( const std::string &crop ) {
        auto options = make_shared_fast<plot_options>();
        options->deserialize( json_loader::from_string( "{\"seed\":\"" + crop + "\"}" ).get_object() );
        zones.add( "Farm", zone_type_id( "FARM_PLOT" ), faction_id( "your_followers" ),
                   false, true, here.get_abs( site ), here.get_abs( site ), options );
    };
    plot( seed.str() );
    item_location source;
    if( fertilize ) {
        item planted( seed, calendar::turn, 1 );
        planted.set_flag( flag_id( "HIDDEN_ITEM" ) );
        here.add_item( site, planted );
        here.furn_set( site, furn_str_id( "f_plant_seed" ) );
        source = guest.i_add( item( fertilizer, calendar::turn, 1 ) );
    } else if( till ) {
        guest.set_wielded_item( item( itype_id( "shovel" ) ) );
    } else if( fetch ) {
        const auto from = start + point( 0, type == 4 ? 4 : 1 );
        source = here.add_item_or_charges_ret_loc( from, item( seed, calendar::turn, 1 ) );
        zones.add( "Seeds", zone_type_id( "LOOT_UNSORTED" ), faction_id( "your_followers" ),
                   false, true, here.get_abs( from ), here.get_abs( from ) );
    } else {
        source = guest.i_add( item( seed, calendar::turn, 1 ) );
    }
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    if( fertilize ) {
        inventory_session server;
        inventory_snapshot panel;
        REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
        const auto found = std::find_if( panel.details.begin(), panel.details.end(),
        [&]( const auto &row ) { return row.sprite == fertilizer.str(); } );
        REQUIRE( found != panel.details.end() );
        CHECK( ( found->actions & inventory_snapshot::detail::fertilize_zone ) != 0 );
        panel.request( static_cast<int>( found - panel.details.begin() ), "fertilize_zone" );
        server.next_request = {};
        REQUIRE_FALSE( server.handle( guest, here, panel.pending ).empty() );
    } else {
        peer_map terrain;
        terrain.version = 2;
        const auto p = guest.pos_abs();
        auto &tile = terrain.cells[{ p.x(), p.y() }];
        tile.first = here.ter( start ).id().str();
        tile.changed_at = 2;
        std::ostringstream wire;
        wire << R"({"farm_zone":true,"token":0,"sequence":1,"version":2,"x":)" << p.x()
             << ",\"y\":" << p.y() << "}";
        REQUIRE( terrain.interact( guest, wire.str() ) );
    }
    REQUIRE( guest.activity );
    player_command input;
    const auto advance = [&]() {
        ++input.sequence;
        sim.step( 50ms, { { remote, input } } );
    };
    if( fetch ) {
        SECTION( "two workers share one supply and one plot" ) {
            avatar helper;
            helper.set_body();
            helper.normalize();
            helper.setID( character_id( 81992 ) );
            helper.name = "Second farmer";
            helper.recalc_sight_limits();
            helper.setpos( here, start + point( 1, 1 ) );
            REQUIRE( helper.wear_item( item( itype_id( "backpack" ) ), false ) );
            const player_id other{ 3 };
            REQUIRE( sim.attach_guest( other, helper, 0 ) );
            on_out_of_scope release( [&]() { sim.detach_guest( other ); } );
            helper.assign_activity( activity_id( "ACT_MULTIPLE_FARM" ) );
            for( int i = 0; i < 180; ++i ) {
                ++input.sequence;
                sim.step( 50ms, { { remote, input }, { other, input } } );
            }
            CHECK_FALSE( source );
            CHECK_FALSE( guest.has_amount( seed, 1 ) );
            CHECK_FALSE( helper.has_amount( seed, 1 ) );
            REQUIRE( here.i_at( site ).size() == 1 );
            CHECK( here.i_at( site ).begin()->typeId() == seed );
            CHECK_FALSE( guest.activity );
            CHECK_FALSE( helper.activity );
        }
    }
    SECTION( "one worker" ) {
        const auto working = [&]() {
            return fertilize ? guest.activity.get_str_value( 1 ) == "realtime_fertilize" :
                   guest.activity.id().str() == ( till ? "ACT_CHURN" : "ACT_PLANT_SEED" );
        };
        for( int i = 0; i < 140 && !working(); ++i ) {
            advance();
        }
        CAPTURE( guest.activity.id().str(), guest.pos_abs() );
        REQUIRE( working() );
        REQUIRE( guest.activity.placement == here.get_abs( site ) );
        if( fertilize ) {
            const auto status = fp3d_hud::activity_status( guest, here );
            REQUIRE( status );
            CHECK( status->progress );
        }
        REQUIRE( sim.guest_activity_time( remote ) );
        if( fetch ) {
            CHECK_FALSE( source );
        }
        SECTION( "interrupted" ) {
            zones.clear();
            if( !fertilize && !till ) {
                plot( "seed_wheat" );
            }
            guest.activity.moves_left = 1;
            advance();
            CHECK_FALSE( guest.activity );
            CHECK( here.i_at( site ).size() == ( fertilize ? 1 : 0 ) );
            if( !till ) {
                CHECK( guest.has_amount( fertilize ? fertilizer : seed, 1 ) );
            }
        }
        SECTION( "finish" ) {
            if( !fertilize ) {
                guest.activity.moves_left = 1;
            }
            for( int i = 0; i < 20; ++i ) {
                advance();
            }
            if( till ) {
                CHECK( here.ter( site ) == ter_str_id( "t_dirtmound" ).id() );
            } else {
                CHECK( here.i_at( site ).size() == ( fertilize ? 2 : 1 ) );
                CHECK_FALSE( guest.has_amount( fertilize ? fertilizer : seed, 1 ) );
            }
        }
        CHECK_FALSE( host.activity );
    }
}

TEST_CASE( "guest_zone_menu_can_fetch_a_missing_tool_without_a_host_order", "[mp_job][mp_zone][mp_fetch]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 60, 65, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81236 ) );
    guest.recalc_sight_limits();
    const tripoint_bub_ms start( 65, 65, 0 );
    guest.setpos( here, start );
    const int menu = GENERATE( 6, 7, 8, 9 );
    const bool mine = menu == 6;
    const bool planks = menu == 8;
    const bool fish = menu == 9;
    CAPTURE( menu );
    const auto site = start + point( 4, 0 );
    const auto from = start + point( 0, 3 );
    const auto tool = itype_id( fish ? "fishing_rod_basic" : mine ? "pickaxe" : "hatchet" );
    auto source = here.add_item_or_charges_ret_loc( from, item( tool ) );
    REQUIRE( source );
    source->realtime_item_id = 82311;
    if( planks ) {
        here.add_item_or_charges( site, item( itype_id( "log" ) ) );
    } else {
        here.ter_set( site, ter_str_id( fish ? "t_water_dp" : mine ? "t_rock" : "t_tree" ) );
    }
    if( fish ) {
        here.ter_set( site + point::east, ter_str_id( "t_water_dp" ) );
    }
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    auto &zones = zone_manager::get_manager();
    const on_out_of_scope cleanup( [&] { zones.clear(); } );
    const faction_id allies( "your_followers" );
    zones.add( "Tools", zone_type_id( "LOOT_UNSORTED" ), allies, false, true,
               here.get_abs( from ), here.get_abs( from ) );
    const auto zone = zone_type_id( fish ? "FISHING_SPOT" : mine ? "MINING" :
                                    planks ? "LOOT_WOOD" : "CHOP_TREES" );
    zones.add( "Site", zone, allies, false, true,
               here.get_abs( site ), here.get_abs( site ) );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const auto submit = [&]( avatar &worker ) {
        peer_map terrain;
        terrain.version = 2;
        const auto p = worker.pos_abs();
        auto &cell = terrain.cells[{ p.x(), p.y() }];
        cell.first = here.ter( worker.pos_bub( here ) ).id().str();
        cell.changed_at = 2;
        std::ostringstream wire;
        wire << R"({"work_zone":)" << menu << R"(,"token":0,"sequence":1,"version":2,"x":)"
             << p.x() << R"(,"y":)" << p.y() << "}";
        REQUIRE( terrain.interact( worker, wire.str() ) );
        REQUIRE( worker.activity.get_str_value( 0 ) == "realtime_auto_zone" );
    };
    submit( guest );
    player_command input;
    const auto advance = [&] {
        ++input.sequence;
        sim.step( 50ms, { { remote, input } } );
    };
    advance();
    SECTION( "another player removes the only available tool" ) {
        REQUIRE( source );
        source.remove_item();
        for( int i = 0; i < 120; ++i ) {
            advance();
        }
        CHECK_FALSE( guest.activity );
        CHECK( guest.amount_of( tool ) == 0 );
    }
    SECTION( "a replacement on the same tile does not inherit the trip" ) {
        REQUIRE( source );
        source.remove_item();
        auto replacement = here.add_item_or_charges_ret_loc( from, item( tool ) );
        REQUIRE( replacement );
        replacement->realtime_item_id = 82312;
        for( int i = 0; i < 120; ++i ) {
            advance();
        }
        CHECK( replacement );
        CHECK_FALSE( guest.activity );
        CHECK( guest.amount_of( tool ) == 0 );
        CHECK( guest.pos_bub( here ) == start );
    }
    SECTION( "a suspended connection cannot resume an old supply trip" ) {
        sim.set_guest_active( remote, false );
        for( int i = 0; i < 20; ++i ) {
            sim.step( 50ms, {} );
        }
        sim.set_guest_active( remote, true );
        for( int i = 0; i < 120; ++i ) {
            advance();
        }
        CHECK( source );
        CHECK_FALSE( guest.activity );
        CHECK( guest.amount_of( tool ) == 0 );
        CHECK( guest.pos_bub( here ) == start );
    }
    SECTION( "cancel before reaching the supply tile" ) {
        input.combat.cancel_pressed = true;
        advance();
        input.combat.cancel_pressed = false;
        for( int i = 0; i < 120; ++i ) {
            advance();
        }
        CHECK( source );
        CHECK_FALSE( guest.activity );
        CHECK( guest.pos_bub( here ) == start );
    }
    SECTION( "work site lost before pickup" ) {
        if( planks ) {
            here.i_clear( site );
        } else {
            here.ter_set( site, ter_str_id( "t_grass" ) );
        }
        for( int i = 0; i < 120; ++i ) {
            advance();
        }
        CHECK( source );
        CHECK_FALSE( guest.activity );
        CHECK( guest.pos_bub( here ) == start );
    }
    SECTION( "removing only the supply zone revokes the pickup" ) {
        zones.clear();
        zones.add( "Site", zone, allies, false, true, here.get_abs( site ), here.get_abs( site ) );
        for( int i = 0; i < 120; ++i ) {
            advance();
        }
        CHECK( source );
        CHECK_FALSE( guest.activity );
        CHECK( guest.amount_of( tool ) == 0 );
    }
    SECTION( "two guests request one physical tool" ) {
        avatar rival;
        rival.set_body();
        rival.normalize();
        rival.setID( character_id( 81237 ) );
        rival.name = "Second worker";
        rival.recalc_sight_limits();
        rival.setpos( here, from + point::east );
        const player_id other{ 3 };
        REQUIRE( sim.attach_guest( other, rival, 0 ) );
        const on_out_of_scope detach( [&] { sim.detach_guest( other ); } );
        submit( rival );
        for( int i = 0; i < 120; ++i ) {
            ++input.sequence;
            sim.step( 50ms, { { remote, input }, { other, input } } );
        }
        REQUIRE_FALSE( source );
        CHECK_FALSE( guest.activity );
        CHECK( guest.amount_of( tool ) == 0 );
        REQUIRE( rival.get_wielded_item() );
        CHECK( rival.get_wielded_item()->realtime_item_id == 82311 );
        REQUIRE( rival.activity );
        REQUIRE_FALSE( rival.activity.targets.empty() );
        CHECK( rival.activity.targets.front() == rival.get_wielded_item() );
    }
    SECTION( "a second tool cannot take over after pickup" ) {
        for( int i = 0; i < 120 && source; ++i ) {
            advance();
        }
        REQUIRE_FALSE( source );
        const auto carried = guest.get_wielded_item();
        REQUIRE( carried );
        REQUIRE( carried->realtime_item_id == 82311 );
        advance();
        guest.set_wielded_item( item( tool ) );
        guest.get_wielded_item()->realtime_item_id = 82312;
        for( int i = 0; i < 120; ++i ) {
            advance();
        }
        CHECK_FALSE( guest.activity );
        CHECK( guest.get_wielded_item()->realtime_item_id == 82312 );
    }
    SECTION( "fetch, walk and work" ) {
        const activity_id work( fish ? "ACT_FISH" : mine ? "ACT_PICKAXE" :
                                planks ? "ACT_CHOP_PLANKS" : "ACT_CHOP_TREE" );
        for( int i = 0; i < 200 && guest.activity.id() != work; ++i ) {
            advance();
        }
        CAPTURE( fish, guest.pos_bub( here ), guest.activity.id().str(), guest.amount_of( tool ),
                 static_cast<bool>( source ), guest.backlog.size() );
        REQUIRE( guest.activity.id() == work );
        REQUIRE_FALSE( guest.activity.targets.empty() );
        CHECK( guest.activity.targets.front().held_by( guest ) );
        CHECK( guest.activity.targets.front()->typeId() == tool );
        CHECK( guest.activity.targets.front()->realtime_item_id == 82311 );
        CHECK( guest.activity.placement == here.get_abs( site ) );
        CHECK_FALSE( source );
    }
    CHECK_FALSE( host.activity );
    CHECK( host.amount_of( tool ) == 0 );
}

TEST_CASE( "guest_zone_tools_commit_only_on_the_authorized_site", "[mp_job][mp_zone][mp_wood]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 60, 65, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81994 ) );
    guest.name = "Builder";
    guest.recalc_sight_limits();
    const tripoint_bub_ms start( 65, 65, 0 );
    guest.setpos( here, start );
    const int type = GENERATE( 0, 1, 2, 3 );
    const bool mine = type == 0;
    const bool planks = type == 1;
    const std::string tool = mine ? "pickaxe" : "hatchet";
    const std::string cmd = mine ? "mine_zone" : planks ? "planks_zone" : "trees_zone";
    const std::string expected = mine ? "ACT_PICKAXE" : planks ? "ACT_CHOP_PLANKS" :
                                 type == 2 ? "ACT_CHOP_LOGS" : "ACT_CHOP_TREE";
    CAPTURE( cmd, expected );
    guest.set_wielded_item( item( itype_id( tool ) ) );
    const auto site = start + point( 4, 0 );
    item_location log;
    if( planks ) {
        log = here.add_item_or_charges_ret_loc( site, item( itype_id( "log" ) ) );
        REQUIRE( log );
    } else {
        here.ter_set( site, ter_str_id( mine ? "t_rock" : type == 2 ? "t_trunk" : "t_tree" ) );
    }
    const auto initial = here.ter( site );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    auto &zones = zone_manager::get_manager();
    on_out_of_scope clear_zone( [&]() { zones.clear(); } );
    zones.add( "Work", zone_type_id( mine ? "MINING" : planks ? "LOOT_WOOD" : "CHOP_TREES" ),
               faction_id( "your_followers" ), false, true, here.get_abs( site ), here.get_abs( site ) );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    inventory_session server;
    inventory_snapshot panel;
    REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
    const auto found = std::find_if( panel.details.begin(), panel.details.end(),
    [&]( const auto &row ) { return row.sprite == tool; } );
    REQUIRE( found != panel.details.end() );
    using detail = inventory_snapshot::detail;
    const auto mask = mine ? detail::mine_zone : planks ? detail::planks_zone : detail::trees_zone;
    CHECK( ( found->actions & mask ) != 0 );
    panel.request( static_cast<int>( found - panel.details.begin() ), cmd );
    server.next_request = {};
    REQUIRE_FALSE( server.handle( guest, here, panel.pending ).empty() );
    REQUIRE( guest.activity );
    const auto order = guest.activity.id();
    player_command input;
    const auto advance = [&]() {
        ++input.sequence;
        sim.step( 50ms, { { remote, input } } );
    };
    for( int i = 0; i < 80 && guest.activity.id().str() != expected; ++i ) {
        advance();
    }
    REQUIRE( guest.activity.id().str() == expected );
    CHECK( guest.activity.get_str_value( 4 ) == order.str() );
    REQUIRE( guest.activity.targets.front() == guest.get_wielded_item() );
    CHECK( guest.activity.placement == here.get_abs( site ) );
    REQUIRE( sim.guest_activity_time( remote ) );
    advance();
    REQUIRE( guest.activity.id().str() == expected );
    REQUIRE( guest.activity.moves_left < guest.activity.moves_total );
    SECTION( "remove zone before commit" ) {
        zones.clear();
        guest.activity.moves_left = 1;
        advance();
        CHECK_FALSE( guest.activity );
        CHECK( here.ter( site ) == initial );
        if( planks ) {
            CHECK( log );
        }
    }
    SECTION( "finish and replan" ) {
        guest.activity.moves_left = 1;
        advance();
        REQUIRE( guest.activity.id() == order );
        REQUIRE( guest.activity.targets.size() == 1 );
        CHECK( guest.activity.targets.front() == guest.get_wielded_item() );
        if( planks ) {
            CHECK_FALSE( log );
        } else {
            CHECK( here.ter( site ) != initial );
        }
    }
    CHECK_FALSE( host.activity );
}

TEST_CASE( "guest_zone_orders_keep_the_selected_tool_while_walking", "[mp_job][mp_zone]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 60, 65, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81995 ) );
    guest.name = "Cleaner";
    guest.recalc_sight_limits();
    const tripoint_bub_ms start( 65, 65, 0 );
    guest.setpos( here, start );
    const bool fishing = GENERATE( false, true );
    const std::string type = fishing ? "fishing_rod_basic" : "mop";
    guest.set_wielded_item( item( itype_id( type ) ) );
    const auto site = start + point( 4, 0 );
    const auto next = start + point( 6, 0 );
    if( fishing ) {
        here.ter_set( site, ter_str_id( "t_water_dp" ) );
        here.ter_set( site + point::east, ter_str_id( "t_water_dp" ) );
    } else {
        const auto stain = field_type_str_id( "fd_blood" ).id();
        here.add_field( site, stain, 1 );
        here.add_field( next, stain, 1 );
    }
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    auto &zones = zone_manager::get_manager();
    on_out_of_scope clear_zone( [&]() { zones.clear(); } );
    zones.add( "Work", zone_type_id( fishing ? "FISHING_SPOT" : "MOPPING" ),
               faction_id( "your_followers" ), false, true,
               here.get_abs( site ), here.get_abs( fishing ? site : next ) );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    inventory_session server;
    inventory_snapshot panel;
    REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
    const auto found = std::find_if( panel.details.begin(), panel.details.end(),
    [&]( const auto &row ) { return row.sprite == type; } );
    REQUIRE( found != panel.details.end() );
    using detail = inventory_snapshot::detail;
    REQUIRE( ( found->actions & ( fishing ? detail::fish_zone : detail::mop_zone ) ) != 0 );
    panel.request( static_cast<int>( found - panel.details.begin() ), fishing ? "fish_zone" : "mop_zone" );
    server.next_request = {};
    REQUIRE_FALSE( server.handle( guest, here, panel.pending ).empty() );
    REQUIRE( guest.activity.id().str() == ( fishing ? "ACT_MULTIPLE_FISH" : "ACT_MULTIPLE_MOP" ) );
    player_command cmd;
    const auto advance = [&]( int count ) {
        for( int i = 0; i < count; ++i ) {
            ++cmd.sequence;
            sim.step( 50ms, { { remote, cmd } } );
        }
    };
    advance( 2 );
    CHECK_FALSE( guest.has_destination() );
    if( fishing ) {
        SECTION( "remove the zone before arrival" ) {
            zones.clear();
            advance( 80 );
            CHECK( guest.pos_bub( here ) == start );
        }
        SECTION( "fish once from shore" ) {
            for( int i = 0; i < 80 && guest.activity.id().str() != "ACT_FISH"; ++i ) {
                advance( 1 );
                REQUIRE( guest.pos_bub( here ) != site );
            }
            REQUIRE( guest.activity.id().str() == "ACT_FISH" );
            REQUIRE( guest.activity.targets.front() == guest.get_wielded_item() );
            CHECK( guest.activity.moves_total == to_moves<int>( 5_hours ) );
            REQUIRE( guest.activity.placement == here.get_abs( site ) );
            REQUIRE( sim.guest_activity_time( remote ) );
            const int before = guest.activity.moves_left;
            advance( 2 );
            REQUIRE( guest.activity.id().str() == "ACT_FISH" );
            CHECK( guest.activity.moves_left < before );
            SECTION( "removed while fishing" ) {
                zones.clear();
            }
            SECTION( "finish" ) {
                guest.activity.moves_left = 1;
            }
            SECTION( "rod replaced" ) {
                guest.get_wielded_item().remove_item();
                guest.set_wielded_item( item( itype_id( type ) ) );
            }
            advance( 4 );
            CHECK( guest.backlog.empty() );
        }
        CHECK_FALSE( guest.activity );
        CHECK_FALSE( host.activity );
        return;
    }
    REQUIRE( here.terrain_moppable( site ) );
    SECTION( "continue between sites" ) {
        advance( 200 );
        CHECK_FALSE( here.terrain_moppable( site ) );
        CHECK_FALSE( here.terrain_moppable( next ) );
        CHECK( guest.pos_bub( here ) != start );
        CHECK( guest.get_wielded_item() );
    }
    SECTION( "cancel approach" ) {
        const int reason = GENERATE( 0, 1, 2 );
        if( reason == 0 ) {
            zones.clear();
        } else if( reason == 1 ) {
            guest.get_wielded_item().remove_item();
            guest.set_wielded_item( item( itype_id( "mop" ) ) );
        } else {
            cmd.movement.y = 1;
        }
        advance( 1 );
        cmd.movement.y = 0;
        advance( 90 );
        CHECK( guest.pos_bub( here ) == start );
        CHECK( here.terrain_moppable( site ) );
        CHECK( here.terrain_moppable( next ) );
    }
    SECTION( "shared tile cleaned first" ) {
        REQUIRE( here.mop_spills( site ) );
        CHECK_FALSE( here.terrain_moppable( site ) );
        CHECK_FALSE( here.mop_spills( site ) );
        advance( 90 );
        CHECK( guest.pos_bub( here ) == start );
        CHECK( here.terrain_moppable( next ) );
    }
    CHECK_FALSE( guest.activity );
    CHECK_FALSE( host.activity );
    CHECK( host.pos_bub( here ) == tripoint_bub_ms( 60, 65, 0 ) );
}

TEST_CASE( "guest_infusions_use_the_selected_bag_and_native_ticks", "[mp_job][mp_infusion]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 67, 65, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81996 ) );
    guest.name = "Handler";
    guest.recalc_sight_limits();
    guest.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const int size = GENERATE( 250, 500, 1000, 2000 );
    CAPTURE( size );
    const itype_id type( "saline_bag_" + std::to_string( size ) );
    const itype_id empty( type.str() + "_empty" );
    const skill_id skill( "firstaid" );
    const vitamin_id blood( "blood" );
    guest.set_skill_level( skill, 5 );
    REQUIRE( guest.wear_item( item( itype_id( "backpack" ) ), false ) );
    auto first = guest.i_add( item( type ) );
    auto second = guest.i_add( item( type ) );
    REQUIRE( first );
    REQUIRE( second );
    host.set_wielded_item( item( type ) );
    guest.vitamin_set( blood, -6000 );
    const auto before = guest.vitamin_get( blood );
    const auto host_level = host.vitamin_get( blood );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    sim.set_room_work_clock( true );
    inventory_session server;
    inventory_snapshot panel;
    REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
    const auto pos = std::find( server.items.begin(), server.items.end(), second );
    REQUIRE( pos != server.items.end() );
    const size_t index = pos - server.items.begin();
    REQUIRE( panel.details.at( index ).infusion );
    panel.request( index, "infuse" );
    const auto command = panel.pending;
    const auto submit = [&]() {
        server.next_request = {};
        server.handle( guest, here, command );
    };
    SECTION( "skill changed since the menu opened" ) {
        guest.set_skill_level( skill, 0 );
        submit();
        CHECK_FALSE( guest.activity );
        CHECK( guest.amount_of( type ) == 2 );
        CHECK( guest.amount_of( empty ) == 0 );
    }
    SECTION( "removed selection does not fall back to the other bag" ) {
        second.remove_item();
        submit();
        CHECK_FALSE( guest.activity );
        CHECK( guest.amount_of( type ) == 1 );
        CHECK( guest.amount_of( empty ) == 0 );
    }
    SECTION( "one charge for one activity" ) {
        submit();
        REQUIRE( guest.activity.id() == activity_id( "ACT_SALINE_INFUSE" ) );
        REQUIRE( peer_activity_visible( guest.activity.id().str() ) );
        CHECK_FALSE( second );
        CHECK( guest.amount_of( empty ) == 1 );
        CHECK( guest.amount_of( type ) == 1 );
        const int turns = guest.activity.moves_total / 100;
        REQUIRE( turns > 2 );
        const auto bar = fp3d_hud::room_activity_status( sim, guest, here );
        REQUIRE( bar );
        CHECK( bar->icon == "saline_bag_250" );
        CHECK( working_name( "G", sim.work_for( guest ) ) == "G  [" + bar->title + "]" );
        CHECK( sim.guest_activity_time( remote ) == std::chrono::milliseconds( turns * 100 ) );
        CHECK( guest.vitamin_get( blood ) == before );
        sim.step( 50ms, {} );
        CHECK( guest.vitamin_get( blood ) == before );
        sim.step( 50ms, {} );
        CHECK( guest.activity.moves_left == ( turns - 1 ) * 100 );
        if( size == 2000 ) {
            CHECK( guest.vitamin_get( blood ) > before );
        }
        SECTION( "cancel preserves the already consumed item cost" ) {
            player_command cmd;
            cmd.sequence = 1;
            cmd.combat.cancel_pressed = true;
            sim.step( 50ms, { { remote, cmd } } );
        }
        SECTION( "finish after the full native duration" ) {
            for( int tick = 2; tick < turns * 2 - 1 && guest.activity; ++tick ) {
                sim.step( 50ms, {} );
            }
            REQUIRE( guest.activity );
            CHECK( sim.guest_activity_time( remote ) == 50ms );
            sim.step( 50ms, {} );
        }
        CHECK_FALSE( guest.activity );
        submit();
        CHECK_FALSE( guest.activity );
        CHECK( guest.amount_of( empty ) == 1 );
        CHECK( guest.amount_of( type ) == 1 );
    }
    REQUIRE( first );
    CHECK( first->typeId() == type );
    CHECK( host.amount_of( type ) == 1 );
    CHECK( host.amount_of( empty ) == 0 );
    CHECK( host.vitamin_get( blood ) == host_level );
    CHECK_FALSE( host.activity );
}

TEST_CASE( "guest_phone_recovery_binds_the_native_inventory_batch", "[mp_job][mp_phone]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 67, 65, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81996 ) );
    guest.name = "Handler";
    guest.recalc_sight_limits();
    guest.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const itype_id locked( "smart_phone_locked" );
    const itype_id restored( "smart_phone" );
    const bool advanced = GENERATE( false, true );
    CAPTURE( advanced );
    REQUIRE( guest.wear_item( item( itype_id( "backpack" ) ), false ) );
    host.set_wielded_item( item( locked ) );
    item_location laptop;
    if( advanced ) {
        item machine( itype_id( "laptop" ) );
        machine.ammo_set( itype_id( "battery" ), 43 );
        REQUIRE( machine.put_in( item( itype_id( "software_hacking" ) ),
                                 pocket_type::E_FILE_STORAGE ).success() );
        machine.set_browsed( true );
        machine.efiles().front()->set_browsed( true );
        guest.set_skill_level( skill_id( "computer" ), 5 );
        laptop = guest.i_add( machine );
        REQUIRE( laptop );
        REQUIRE( laptop->ammo_remaining( &guest ) == 43 );
    }
    auto first = guest.i_add( item( locked ) );
    REQUIRE( first );
    first->set_var( "test_owner", "guest" );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    sim.set_room_work_clock( true );
    inventory_session server;
    inventory_snapshot panel;
    const auto choose = [&]( int count ) {
        server.next_request = {};
        REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
        const auto row = std::find_if( panel.details.begin(), panel.details.end(),
        []( const auto &entry ) { return entry.phone_count > 0; } );
        REQUIRE( row != panel.details.end() );
        REQUIRE( row->phone_count == count );
        REQUIRE( row->advanced_recovery == advanced );
        panel.request( row - panel.details.begin(), "recover", advanced ? 1 : 0 );
        return panel.pending;
    };
    const auto submit = [&]( const std::string &request ) {
        server.next_request = {};
        server.handle( guest, here, request );
    };
    SECTION( "extra phone after opening the menu is never included silently" ) {
        const auto request = choose( 1 );
        REQUIRE( guest.i_add( item( locked ) ) );
        submit( request );
        CHECK_FALSE( guest.activity );
        CHECK( guest.amount_of( locked ) == 2 );
    }
    SECTION( "an identical replacement invalidates work in progress" ) {
        submit( choose( 1 ) );
        REQUIRE( guest.activity );
        first.remove_item();
        REQUIRE( guest.i_add( item( locked ) ) );
        sim.step( 50ms, {} );
        CHECK_FALSE( guest.activity );
        CHECK( guest.amount_of( restored ) == 0 );
    }
    if( advanced ) {
        SECTION( "an unavailable program stops work" ) {
            submit( choose( 1 ) );
            REQUIRE( guest.activity );
            laptop->set_browsed( false );
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
            CHECK( guest.amount_of( restored ) == 0 );
        }
        SECTION( "a drained power source stops the job" ) {
            submit( choose( 1 ) );
            REQUIRE( guest.activity );
            laptop->ammo_consume( 40, guest.pos_bub( here ), &guest );
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
            CHECK( guest.amount_of( restored ) == 0 );
        }
    }
    SECTION( "two phones receive exactly one completion effect each" ) {
        REQUIRE( guest.i_add( item( locked ) ) );
        const auto request = choose( 2 );
        submit( request );
        REQUIRE( guest.activity );
        CHECK( peer_activity_visible( guest.activity.id().str() ) );
        CHECK( sim.guest_activity_time( remote ) == ( advanced ? 630s : 120s ) );
        const auto bar = fp3d_hud::room_activity_status( sim, guest, here );
        REQUIRE( bar );
        CHECK( bar->icon == "smart_phone_locked" );
        CHECK( working_name( "G", sim.work_for( guest ) ) == "G  [" + bar->title + "]" );
        for( int i = 0; i < ( advanced ? 12600 : 2400 ) - 1 && guest.activity; ++i ) {
            sim.step( 50ms, {} );
        }
        REQUIRE( guest.activity );
        CHECK( sim.guest_activity_time( remote ) == 50ms );
        REQUIRE( guest.amount_of( locked ) == 2 );
        sim.step( 50ms, {} );
        CHECK_FALSE( guest.activity );
        CHECK( guest.amount_of( locked ) == 0 );
        CHECK( guest.amount_of( restored ) == 2 );
        if( advanced ) {
            REQUIRE( first );
            CHECK( first->get_var( "test_owner" ) == "guest" );
            CHECK( laptop->ammo_remaining( &guest ) == 23 );
        }
        submit( request );
        CHECK_FALSE( guest.activity );
        CHECK( guest.amount_of( restored ) == 2 );
    }
    CHECK( host.amount_of( locked ) == 1 );
    CHECK( host.amount_of( restored ) == 0 );
    CHECK_FALSE( host.activity );
}

TEST_CASE( "guest_controller_binds_one_device_and_one_robot", "[mp_job][mp_robot][mp_controller]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 67, 65, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81996 ) );
    guest.name = "Handler";
    guest.recalc_sight_limits();
    guest.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const itype_id laptop( "control_laptop" );
    const itype_id type = laptop.is_valid() ? laptop : itype_id( "test_peer_controller" );
    CAPTURE( type.str() );
    guest.set_skill_level( skill_id( "computer" ), 10 );
    item tool( type );
    if( type == laptop ) {
        item cell( itype_id( "medium_battery_cell" ) );
        cell.ammo_set( itype_id( "battery" ), 12 );
        REQUIRE( tool.put_in( cell, pocket_type::MAGAZINE_WELL ).success() );
    } else {
        tool.ammo_set( itype_id( "battery" ), 12 );
    }
    guest.set_wielded_item( tool );
    auto device = guest.get_wielded_item();
    REQUIRE( device );
    const int before = device->ammo_remaining( &guest );
    REQUIRE( before >= 2 );
    const tripoint_bub_ms site( 70, 65, 0 );
    auto &bot = spawn_test_monster( "mon_grocerybot", site );
    bot.friendly = 0;
    auto &tracker = get_creature_tracker();
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, tracker, get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    bot.realtime_next_decision = sim.time().action_time + 10s;
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    sim.set_room_work_clock( true );
    inventory_session server;
    inventory_snapshot panel;
    REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
    const auto entry = std::find_if( panel.details.begin(), panel.details.end(),
    []( const auto &row ) { return row.controller; } );
    REQUIRE( entry != panel.details.end() );
    REQUIRE( panel.robots.size() == 1 );
    panel.request( entry - panel.details.begin(), "robot", 0 );
    const auto command = panel.pending;
    const auto start = [&] {
        server.next_request = {};
        REQUIRE_FALSE( server.handle( guest, here, command ).empty() );
    };
    SECTION( "friendly group selection binds the roster and charges once per order" ) {
        const efftype_id passive( "docile" );
        bot.friendly = -1;
        auto &second = spawn_test_monster( "mon_grocerybot", site + tripoint::south );
        second.friendly = -1;
        second.realtime_next_decision = sim.time().action_time + 10s;
        sim.step( 50ms, {} );
        const auto select_mode = [&]( int mode ) {
            inventory_snapshot fresh;
            server.next_request = {};
            REQUIRE( fresh.read( server.handle( guest, here, "open" ) ) );
            const auto row = std::find_if( fresh.details.begin(), fresh.details.end(),
            []( const auto &detail ) { return detail.controller; } );
            REQUIRE( row != fresh.details.end() );
            REQUIRE( fresh.robot_groups[mode] == 2 );
            fresh.request( row - fresh.details.begin(), "robot_mode", mode );
            return fresh.pending;
        };
        const auto send = [&]( const std::string &message ) {
            server.next_request = {};
            REQUIRE_FALSE( server.handle( guest, here, message ).empty() );
        };
        const auto old = select_mode( 0 );
        second.friendly = 0;
        send( old );
        CHECK_FALSE( bot.has_effect( passive ) );
        CHECK( device->ammo_remaining( &guest ) == before );
        second.friendly = -1;
        const auto fresh = select_mode( 0 );
        send( fresh );
        CHECK( bot.has_effect( passive ) );
        CHECK( second.has_effect( passive ) );
        send( fresh );
        CHECK( device->ammo_remaining( &guest ) == before - 2 );
        send( select_mode( 1 ) );
        CHECK_FALSE( bot.has_effect( passive ) );
        CHECK_FALSE( second.has_effect( passive ) );
        CHECK( device->ammo_remaining( &guest ) == before - 4 );
        CHECK_FALSE( guest.activity );
    }
    SECTION( "target out of range before selection costs nothing" ) {
        bot.setpos( here, tripoint_bub_ms( 76, 65, 0 ) );
        start();
        CHECK_FALSE( guest.activity );
        CHECK( device->ammo_remaining( &guest ) == before );
    }
    SECTION( "replaced robot on the same tile does not inherit the choice" ) {
        bot.setpos( here, tripoint_bub_ms( 77, 65, 0 ) );
        auto &replacement = spawn_test_monster( "mon_grocerybot", site );
        replacement.friendly = 0;
        sim.step( 50ms, {} );
        start();
        CHECK_FALSE( guest.activity );
        CHECK( device->ammo_remaining( &guest ) == before );
    }
    SECTION( "empty battery prevents an outdated menu from starting the job" ) {
        device->ammo_consume( before, guest.pos_bub( here ), &guest );
        start();
        CHECK_FALSE( guest.activity );
        CHECK( bot.friendly == 0 );
    }
    SECTION( "stop when the selected device is lost" ) {
        start();
        REQUIRE( guest.activity );
        device.remove_item();
        sim.step( 50ms, {} );
        CHECK_FALSE( guest.activity );
        CHECK( bot.friendly == 0 );
    }
    SECTION( "one activation and no replay" ) {
        start();
        REQUIRE( guest.activity.id() == activity_id( "ACT_ROBOT_CONTROL" ) );
        REQUIRE( guest.activity.targets.size() == 1 );
        REQUIRE( guest.activity.targets.front() == device );
        CHECK( sim.guest_activity_time( remote ) >= 2s );
        CHECK( peer_activity_visible( guest.activity.id().str() ) );
        CHECK( device->ammo_remaining( &guest ) == before - 2 );
        for( int frame = 0; frame < 39; ++frame ) {
            sim.step( 50ms, {} );
        }
        REQUIRE( guest.activity );
        for( int frame = 0; frame < 12 && guest.activity; ++frame ) {
            sim.step( 50ms, {} );
        }
        CHECK_FALSE( guest.activity );
        CHECK( bot.friendly == -1 );
        bot.friendly = 0;
        start();
        CHECK_FALSE( guest.activity );
        CHECK( device->ammo_remaining( &guest ) == before - 2 );
    }
    CHECK_FALSE( host.activity );
}

TEST_CASE( "guest_robot_work_has_one_handler_and_one_result", "[mp_job][mp_robot]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 67, 65, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81996 ) );
    guest.name = "Handler";
    guest.recalc_sight_limits();
    guest.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const bool mode = GENERATE( false, true );
    const skill_id electronics( "electronics" );
    host.set_knowledge_level( electronics, 1 );
    guest.set_knowledge_level( electronics, 1 );
    const std::string op = mode ? "follow" : "disable";
    const tripoint_bub_ms site( 66, 65, 0 );
    monster &animal = spawn_test_monster( mode ? "mon_manhack" : "mon_grocerybot", site );
    animal.friendly = -1;
    const efftype_id docile( "docile" );
    auto &tracker = get_creature_tracker();
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, tracker, get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    sim.set_room_work_clock( true );
    const auto keep = tracker.shared_monster( animal );
    const entity_id id{ animal.realtime_entity_id() };
    REQUIRE( keep );
    inventory_session server;
    const auto menu = server.handle( guest, here, R"({"verb":"animal_jobs","request":2,"entity":)" +
                                     std::to_string( animal.realtime_entity_id() ) + "}" );
    CAPTURE( op, menu );
    REQUIRE( menu.substr( 0, 7 ) == "animal:" );
    const auto data = json_loader::from_string( menu.substr( 7 ) ).get_object();
    REQUIRE( data.get_int( "request" ) == 2 );
    const auto offer = data.get_int( "offer" );
    int index = -1;
    int i = 0;
    for( const JsonArray row : data.get_array( "rows" ) ) {
        if( row.get_string( 0 ) == op && row[2].get_bool() ) {
            index = i;
        }
        ++i;
    }
    REQUIRE( index >= 0 );
    const auto start = [&]() {
        server.next_request = {};
        const auto reply = server.handle( guest, here, R"({"verb":"animal_job","request":3,"offer":)" +
                                          std::to_string( offer ) + ",\"row\":" + std::to_string( index ) + "}" );
        REQUIRE( reply.substr( 0, 7 ) == "animal:" );
        const auto result = json_loader::from_string( reply.substr( 7 ) ).get_object();
        CHECK( result.get_int( "request" ) == 3 );
        return result.get_bool( "started" );
    };
    SECTION( "a changed target invalidates the original choice" ) {
        if( mode ) {
            animal.add_effect( docile, 1_turns, true );
        } else {
            animal.setpos( here, site + tripoint_rel_ms::north );
        }
        CHECK_FALSE( start() );
        CHECK_FALSE( guest.activity );
    }
    SECTION( "losing the required knowledge invalidates the choice" ) {
        guest.set_knowledge_level( electronics, 0 );
        CHECK_FALSE( start() );
        CHECK_FALSE( guest.activity );
    }
    SECTION( "a competing handler cannot commit twice" ) {
        REQUIRE( start() );
        CHECK_FALSE( start() );
        REQUIRE( guest.activity.id() == activity_id( "ACT_DISABLE" ) );
        CHECK( peer_activity_visible( guest.activity.id().str() ) );
        CHECK_FALSE( start_robot_work( host, animal, false, here, tracker ) );
        REQUIRE( sim.guest_activity_time( remote ) );
        for( int frame = 0; frame < 39; ++frame ) {
            sim.step( 50ms, {} );
        }
        REQUIRE( guest.activity );
        REQUIRE( here.i_at( site ).empty() );
        for( int frame = 0; frame < 10 && guest.activity; ++frame ) {
            sim.step( 50ms, {} );
        }
        REQUIRE_FALSE( guest.activity );
        CHECK_FALSE( host.activity );
        CHECK( tracker.is_projected_monster_at( here.get_abs( site ), keep.get() ) == mode );
        CHECK( animal.has_effect( docile ) == mode );
        if( !mode ) {
            CHECK_FALSE( sim.snapshot( remote, {} ).entities.count( id ) );
            REQUIRE( here.i_at( site ).size() == 1 );
            CHECK( here.i_at( site ).begin()->typeId() == itype_id( "bot_grocerybot" ) );
        }
    }
    SECTION( "disconnect releases the robot" ) {
        REQUIRE( start() );
        sim.step( 50ms, {} );
        sim.detach_guest( remote );
        CHECK_FALSE( guest.activity );
        CHECK( tracker.is_projected_monster_at( here.get_abs( site ), keep.get() ) );
        CHECK( here.i_at( site ).empty() );
        CHECK_FALSE( animal.has_effect( docile ) );
    }
}

TEST_CASE( "guest_animal_jobs_bind_one_pet_and_one_handler", "[mp_job][mp_pet]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 67, 65, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81996 ) );
    guest.name = "Handler";
    guest.recalc_sight_limits();
    guest.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const std::string op = GENERATE( "milk", "play", "shear", "stash" );
    const efftype_id pet( "pet" );
    const efftype_id tied( "tied" );
    const itype_id milk( "milk_raw" );
    monster &animal = spawn_test_monster( op == "milk" ? "mon_cow" :
                                        op == "shear" ? "mon_test_shearable" : "mon_dog",
                                        tripoint_bub_ms( 66, 65, 0 ) );
    animal.friendly = -1;
    animal.add_effect( pet, 1_turns, true );
    if( op == "milk" ) {
        animal.ammo[milk] = 4;
        guest.set_wielded_item( item( itype_id( "bottle_plastic" ) ) );
    } else if( op == "stash" ) {
        animal.storage_item = cata::make_value<item>( itype_id( "backpack" ) );
        guest.set_wielded_item( item( itype_id( "tshirt" ) ) );
    } else if( op == "shear" ) {
        guest.set_wielded_item( item( itype_id( "test_shears" ) ) );
    }
    // The unit fixture has no running lobby to assign the persistent item ID.
    if( guest.get_wielded_item() ) {
        guest.get_wielded_item()->realtime_item_id = 10103004;
    }
    const auto before = animal.inv.size();
    auto &tracker = get_creature_tracker();
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, tracker, get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    inventory_session server;
    const auto menu = server.handle( guest, here, R"({"verb":"animal_jobs","request":2,"entity":)" +
                                     std::to_string( animal.realtime_entity_id() ) + "}" );
    CAPTURE( op, menu );
    REQUIRE( menu.substr( 0, 7 ) == "animal:" );
    const auto data = json_loader::from_string( menu.substr( 7 ) ).get_object();
    REQUIRE( data.get_int( "request" ) == 2 );
    const auto offer = data.get_int( "offer" );
    int index = -1;
    int i = 0;
    for( const JsonArray row : data.get_array( "rows" ) ) {
        if( row.get_string( 0 ) == op && row[2].get_bool() ) {
            index = i;
        }
        ++i;
    }
    REQUIRE( index >= 0 );
    const auto start = [&]() {
        server.next_request = {};
        const auto reply = server.handle( guest, here, R"({"verb":"animal_job","request":3,"offer":)" +
                                          std::to_string( offer ) + ",\"row\":" + std::to_string( index ) + "}" );
        REQUIRE( reply.substr( 0, 7 ) == "animal:" );
        const auto result = json_loader::from_string( reply.substr( 7 ) ).get_object();
        CHECK( result.get_int( "request" ) == 3 );
        return result.get_bool( "started" );
    };
    if( op == "milk" || op == "stash" ) {
        SECTION( "changed held item" ) {
            ++guest.get_wielded_item()->realtime_item_id;
            CHECK_FALSE( start() );
            CHECK_FALSE( guest.activity );
        }
    }
    SECTION( "expired relationship before acceptance" ) {
        animal.remove_effect( pet );
        CHECK_FALSE( start() );
        CHECK_FALSE( guest.activity );
    }
    SECTION( "complete once" ) {
        REQUIRE( start() );
        REQUIRE( guest.activity );
        player_activity other( play_with_pet_activity_actor( animal.get_name() ) );
        CHECK_FALSE( bind_animal_work( other, host, animal, here, tracker ) );
        if( op != "stash" ) {
            CHECK( peer_activity_visible( guest.activity.id().str() ) );
            CHECK( sim.guest_activity_time( remote ) );
        }
        if( op == "milk" ) {
            for( int step = 0; step < 42; ++step ) {
                sim.step( 50ms, {} );
            }
            CHECK( animal.ammo[milk] == 2 );
            REQUIRE( guest.get_wielded_item() );
            CHECK( guest.get_wielded_item()->total_contained_volume() == 500_ml );
            animal.storage_item = cata::make_value<item>( itype_id( "backpack" ) );
            server.next_request = {};
            const auto filled = server.handle( guest, here, R"({"verb":"animal_jobs","request":4,"entity":)" +
                                               std::to_string( animal.realtime_entity_id() ) + "}" );
            REQUIRE( filled.find( "stash" ) != std::string::npos );
            CHECK( filled.find( "stash" ) == filled.rfind( "stash" ) );
        } else {
            guest.activity.moves_left = 1;
            sim.step( 50ms, {} );
            if( op == "stash" ) {
                CHECK( animal.inv.size() == before + 1 );
                CHECK_FALSE( guest.get_wielded_item() );
            } else if( op == "shear" ) {
                CHECK( animal.has_effect( efftype_id( "sheared" ) ) );
            }
        }
        CHECK_FALSE( guest.activity );
        CHECK_FALSE( start() );
        CHECK_FALSE( animal.has_effect( tied ) );
    }
    SECTION( "lost target" ) {
        REQUIRE( start() );
        animal.setpos( here, tripoint_bub_ms( 69, 65, 0 ) );
        sim.step( 50ms, {} );
        CHECK_FALSE( guest.activity );
        CHECK_FALSE( animal.has_effect( tied ) );
        CHECK( animal.inv.size() == before );
    }
    SECTION( "disconnect" ) {
        const bool already_tied = GENERATE( false, true );
        if( already_tied ) {
            animal.add_effect( tied, 1_turns, true );
        }
        REQUIRE( start() );
        sim.detach_guest( remote );
        CHECK_FALSE( guest.activity );
        CHECK( animal.has_effect( tied ) == already_tied );
        CHECK( animal.inv.size() == before );
    }
    CHECK_FALSE( host.activity );
}

TEST_CASE( "guest_arcade_rechecks_the_selected_powered_cabinet", "[mp_job][mp_leisure][mp_arcade]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    using namespace std::chrono_literals;
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 64, 65, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    guest.setID( character_id( 81993 ) );
    guest.recalc_sight_limits();
    const int program = GENERATE( 0, 5 );
    const auto tile = guest.pos_bub() + tripoint_rel_ms::east;
    const auto bank = tile + tripoint_rel_ms::east;
    const auto site = here.get_abs( tile );
    REQUIRE( place_appliance( here, bank, vpart_id( "ap_battery" ), guest ) );
    REQUIRE( place_appliance( here, tile, vpart_id( "ap_arcade_machine" ), guest, std::nullopt, 0 ) );
    auto &battery = here.veh_at( bank )->vehicle();
    for( int i = 0; i < battery.part_count(); ++i ) {
        auto &part = battery.part( i );
        if( part.is_battery() ) {
            part.ammo_set( itype_id( "battery" ), 500 );
        }
    }
    const auto cabinet = here.veh_at( tile ).avail_part_with_feature( "ARCADE" );
    REQUIRE( cabinet );
    auto &car = cabinet->vehicle();
    auto &machine = car.part( cabinet->part_index() );
    car.is_locked = false;
    machine.enabled = true;
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    sim.set_room_work_clock( true );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const on_out_of_scope leave( [&] { sim.detach_guest( remote ); } );
    inventory_session server;
    auto query = [&]( int choice ) {
        server.next_request = {};
        const auto result = server.handle( guest, here, R"({"verb":"vehicle_jobs","request":1,"x":)" +
                                          std::to_string( site.x() ) + R"(,"y":)" +
                                          std::to_string( site.y() ) + R"(,"z":0})" );
        INFO( result );
        REQUIRE( result.find( "garage:" ) == 0 );
        const auto obj = json_loader::from_string( result.substr( 7 ) ).get_object();
        CHECK( obj.get_int( "request" ) == 1 );
        const auto revision = obj.get_member( "offer" ).get_uint64();
        const auto rows = obj.get_array( "rows" );
        int i = 0;
        for( const JsonArray row : rows ) {
            if( row.get_string( 0 ) == "arcade" && row.get_int( 1 ) == choice ) {
                REQUIRE( row[2].get_bool() );
                return R"({"verb":"vehicle_job","request":2,"offer":)" + std::to_string( revision ) +
                       R"(,"row":)" + std::to_string( i ) + "}";
            }
            ++i;
        }
        FAIL( "Missing arcade game" );
        return std::string();
    };
    const auto start = [&]( const std::string &message, bool expected ) {
        server.next_request = {};
        const auto result = server.handle( guest, here, message );
        REQUIRE( result.find( "garage:" ) == 0 );
        const auto obj = json_loader::from_string( result.substr( 7 ) ).get_object();
        CHECK( obj.get_int( "request" ) == 2 );
        REQUIRE( obj.get_bool( "started" ) == expected );
        CHECK( obj.get_int( "program", 0 ) == ( expected ? program : 0 ) );
        CHECK_FALSE( host.activity );
    };
    const auto message = query( program );
    SECTION( "cabinet changed between menu and click" ) {
        ++machine.realtime_part_id;
        start( message, false );
        CHECK_FALSE( guest.activity );
    }
    SECTION( "power lost before confirmation" ) {
        machine.enabled = false;
        start( message, false );
        CHECK_FALSE( guest.activity );
    }
    SECTION( "credit only the player, stop on power loss" ) {
        start( message, true );
        start( message, false );
        REQUIRE( guest.activity.id() == activity_id( program ? "ACT_GAME" : "ACT_GENERIC_GAME" ) );
        REQUIRE( guest.activity.get_str_value( 1 ) == "realtime_arcade" );
        CHECK( sim.guest_activity_time( remote ) == ( program ? 90s : 360s ) );
        const morale_type morale( "morale_game" );
        const int baseline = host.has_morale( morale );
        for( int frame = 0; frame < 120; ++frame ) {
            sim.step( 50ms, {} );
        }
        REQUIRE( guest.activity );
        CHECK( guest.has_morale( morale ) > 0 );
        CHECK( host.has_morale( morale ) == baseline );
        machine.enabled = false;
        sim.step( 50ms, {} );
        CHECK_FALSE( guest.activity );
    }
}

TEST_CASE( "guest_invites_only_the_offered_game_companions", "[mp_job][mp_leisure]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    using namespace std::chrono_literals;
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    const on_out_of_scope cleanup( [] { clear_npcs(); } );
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 64, 65, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81976 ) );
    guest.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    guest.recalc_sight_limits();
    npc &person = spawn_npc( point_bub_ms( 66, 65 ), "test_talker" );
    person.set_fac( faction_id( "your_followers" ) );
    person.set_attitude( NPCATT_FOLLOW );
    const bool board = GENERATE( true, false );
    const itype_id type( board ? "deck_of_cards" : "portable_game" );
    item device( type );
    if( !board ) {
        device.ammo_set( itype_id( "battery" ), 15 );
        person.set_wielded_item( device );
    }
    guest.set_wielded_item( device );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    sim.set_room_work_clock( true );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const on_out_of_scope leave( [&] { sim.detach_guest( remote ); } );
    inventory_session server;
    inventory_snapshot panel;
    REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
    const auto found = std::find_if( panel.details.begin(), panel.details.end(),
    [&]( const auto &row ) { return row.sprite == type.str(); } );
    REQUIRE( found != panel.details.end() );
    REQUIRE_FALSE( found->play_with.empty() );
    panel.request( found - panel.details.begin(), "play_together" );
    const auto submit = [&] {
        server.next_request = {};
        server.handle( guest, here, panel.pending );
    };
    SECTION( "stale offer" ) {
        if( board ) {
            person.assign_activity( activity_id( "ACT_WAIT" ), 100 );
        } else {
            person.get_wielded_item().remove_item();
        }
        submit();
        CHECK_FALSE( guest.activity );
        CHECK_FALSE( host.activity );
    }
    SECTION( "valid board or device" ) {
        submit();
        REQUIRE( guest.activity.id().str() == "ACT_GENERIC_GAME" );
        REQUIRE( person.activity.id() == guest.activity.id() );
        REQUIRE( person.activity.values == guest.activity.values );
        REQUIRE( guest.activity.index == 1 );
        CHECK( sim.guest_activity_time( remote ) == 360s );
        REQUIRE_FALSE( host.activity );
        SECTION( "one minute, then cancel" ) {
            const morale_type morale( "morale_game" );
            const int mood = guest.has_morale( morale );
            const int other = person.has_morale( morale );
            for( int i = 0; i < 120; ++i ) {
                sim.step( 50ms, {} );
            }
            REQUIRE( guest.activity );
            REQUIRE( person.activity );
            CHECK( person.activity.moves_left == guest.activity.moves_left );
            CHECK( guest.has_morale( morale ) > mood );
            CHECK( person.has_morale( morale ) > other );
            if( !board ) {
                CHECK( guest.get_wielded_item()->ammo_remaining( &guest ) == 14 );
                CHECK( person.get_wielded_item()->ammo_remaining( &person ) == 14 );
            }
            guest.cancel_activity();
        }
        SECTION( "disconnect" ) {
            sim.detach_guest( remote );
        }
        SECTION( "lost device or moved companion" ) {
            if( board ) {
                person.setpos( here, tripoint_bub_ms( 67, 65, 0 ) );
            } else {
                person.get_wielded_item().remove_item();
            }
            for( int i = 0; i < 6; ++i ) {
                sim.step( 50ms, {} );
            }
        }
        SECTION( "save after connection loss releases both participants" ) {
            sim.step( 50ms, {} );
            REQUIRE( sim.guest_work( remote ).assignment != 0 );
            sim.set_guest_active( remote, false );
            sim.release_guest_reservations( remote );
            CHECK( sim.guest_work( remote ).assignment == 0 );
        }
        SECTION( "play until time or shared device power runs out" ) {
            // One activity minute costs six real seconds at the room's default pace.
            int ticks = 0;
            while( guest.activity && ticks < 7200 ) {
                sim.step( 50ms, {} );
                ++ticks;
                if( ticks % 120 == 0 ) {
                    CAPTURE( board, ticks );
                    REQUIRE( person.activity.id() == guest.activity.id() );
                    REQUIRE_FALSE( host.activity );
                    if( guest.activity ) {
                        REQUIRE( person.activity.moves_left == guest.activity.moves_left );
                    }
                    if( !board ) {
                        const int remaining = 15 - ticks / 120;
                        REQUIRE( guest.get_wielded_item()->ammo_remaining( &guest ) == remaining );
                        REQUIRE( person.get_wielded_item()->ammo_remaining( &person ) == remaining );
                    }
                }
            }
            if( board ) {
                CHECK( ticks == 7200 );
            } else {
                CHECK( ticks >= 1800 );
                CHECK( ticks <= 1920 );
            }
        }
        SECTION( "complete the game together" ) {
            guest.activity.moves_left = person.activity.moves_left = 100;
            // A short job still has a two-second minimum on the room clock.
            for( int i = 0; i < 40; ++i ) {
                REQUIRE( guest.activity );
                REQUIRE( person.activity );
                sim.step( 50ms, {} );
            }
        }
        CHECK_FALSE( guest.activity );
        CHECK_FALSE( person.activity );
        CHECK( person.get_attitude() == NPCATT_FOLLOW );
    }
}

TEST_CASE( "guest_leisure_minutes_are_paid_by_the_selected_device", "[mp_job][mp_leisure]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    using namespace std::chrono_literals;
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 64, 65, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const int mode = GENERATE( 0, 1, 2, 3, 4, 5, 6, 7 );
    const int program = mode > 2 ? mode - 2 : 0;
    const bool board = mode == 0;
    const bool relax = mode == 2;
    const itype_id type( board ? "deck_of_cards" : relax ? "vibrator" : "portable_game" );
    item object( type );
    if( !board ) {
        object.ammo_set( itype_id( "battery" ), 15 );
    }
    guest.set_wielded_item( object );
    item_location device = guest.get_wielded_item();
    const morale_type morale( relax ? "morale_feeling_good" : "morale_game" );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    sim.set_room_work_clock( true );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const on_out_of_scope leave( [&] { sim.detach_guest( remote ); } );
    inventory_session server;
    inventory_snapshot panel;
    REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
    const auto found = std::find_if( panel.details.begin(), panel.details.end(),
    [&]( const auto &row ) { return row.sprite == type.str(); } );
    REQUIRE( found != panel.details.end() );
    const auto mask = relax ? inventory_snapshot::detail::relax : inventory_snapshot::detail::play;
    REQUIRE( ( found->actions & mask ) != 0 );
    const bool spoof = GENERATE( false, true );
    CHECK( found->portable == ( !board && !relax ) );
    if( program ) {
        panel.request( found - panel.details.begin(), "program", spoof ? 6 : program );
    } else {
        panel.request( found - panel.details.begin(), relax != spoof ? "relax" : "play" );
    }
    server.next_request = {};
    REQUIRE_FALSE( server.handle( guest, here, panel.pending ).empty() );
    if( spoof ) {
        CHECK_FALSE( guest.activity );
        return;
    }
    REQUIRE( guest.activity.id() == activity_id( program ? "ACT_GAME" : relax ? "ACT_VIBE" : "ACT_GENERIC_GAME" ) );
    REQUIRE( peer_activity_visible( guest.activity.id().str() ) );
    REQUIRE( guest.activity.targets.size() == 1 );
    CHECK( guest.activity.targets.front() == device );
    if( program ) {
        CHECK( guest.activity.get_value( 0 ) == program );
        CHECK( sim.guest_activity_time( remote ) == 90s );
    }
    const auto before = device->ammo_remaining( &guest );
    const auto mood = guest.has_morale( morale );
    const auto host_mood = host.has_morale( morale );
    for( int i = 0; i < 119; ++i ) {
        sim.step( 50ms, {} );
    }
    REQUIRE( guest.activity );
    CHECK( guest.has_morale( morale ) == mood );
    CHECK( device->ammo_remaining( &guest ) == before );
    CHECK_FALSE( sim.work_for( guest ).work );
    SECTION( "device lost" ) {
        device.remove_item();
        sim.step( 50ms, {} );
        CHECK_FALSE( guest.activity );
        CHECK( guest.has_morale( morale ) == mood );
    }
    SECTION( "one paid minute" ) {
        sim.step( 50ms, {} );
        REQUIRE( guest.activity );
        CHECK( guest.has_morale( morale ) > mood );
        CHECK( device->ammo_remaining( &guest ) == before - ( board ? 0 : 1 ) );
        if( program ) {
            peer_map terrain;
            const auto id = guest.activity.realtime_work_id;
            REQUIRE( id );
            const auto cancel = [&]( std::uint64_t job ) {
                return terrain.interact( guest, R"({"sequence":9,"cancel":"ACT_GAME","assignment":)" +
                                         std::to_string( job ) + "}" );
            };
            CHECK_FALSE( cancel( id + 1 ) );
            CHECK( guest.activity );
            CHECK( cancel( id ) );
            CHECK_FALSE( guest.activity );
        }
    }
    CHECK( host.has_morale( morale ) == host_mood );
    CHECK_FALSE( host.activity );
}

TEST_CASE( "guest_pull_uses_own_mutation_and_one_live_target", "[direct_lobby][mp_pull]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    using namespace std::chrono_literals;
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    auto &area = get_map();
    auto &host = get_avatar();
    host.setpos( area, tripoint_bub_ms( 64, 65, 0 ) );
    const auto before = host.pos_abs();
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 76133 ) );
    const tripoint_bub_ms origin( 65, 65, 0 );
    guest.setpos( area, origin );
    const auto site = origin + point( 4, 0 );
    auto &animal = spawn_test_monster( "mon_cat", site );
    const auto start = animal.pos_abs();
    const trait_id trait( GENERATE( "LONG_TONGUE2", "GASTROPOD_EXTREMITY2", "GASTROPOD_EXTREMITY3" ) );
    guest.set_mutation( trait );
    guest.set_stored_kcal( guest.get_healthy_kcal() );
    guest.recalc_sight_limits();
    area.build_map_cache( 0, true );
    area.update_visibility_cache( 0 );
    native_player_simulation sim( *g, area, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    sim.set_room_work_clock( true );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const on_out_of_scope leave( [&] { sim.detach_guest( remote ); } );
    animal.realtime_next_status = sim.time().action_time + 1s;
    animal.realtime_next_decision = sim.time().action_time + 10s;
    const auto id = animal.realtime_entity_id();
    REQUIRE( id );
    inventory_session server;
    inventory_snapshot panel;
    REQUIRE( panel.read( server.handle( guest, area, "open" ) ) );
    REQUIRE( panel.ready.count( trait ) );
    panel.ability( "mutation", trait.str(), 0, 1 );
    server.next_request = {};
    inventory_snapshot next;
    REQUIRE( next.read( server.handle( guest, area, panel.pending ) ) );
    REQUIRE( next.activity_started );
    REQUIRE( guest.activity.id() == activity_id( "ACT_PULL_CREATURE" ) );
    CHECK( peer_activity_visible( guest.activity.id().str() ) );
    peer_map terrain;
    const auto request = [&]( std::uint64_t assignment, std::uint64_t entity ) {
        std::ostringstream buffer;
        JsonOut out( buffer );
        out.start_object();
        out.member( "sequence", terrain.last_action + 1 );
        out.member( "assignment", assignment );
        out.member( "pull", entity );
        out.end_object();
        return terrain.interact( guest, buffer.str(), nullptr, nullptr, &sim );
    };
    for( int i = 0; i < 39; ++i ) {
        sim.step( 50ms, {} );
    }
    const auto job = guest.activity.realtime_work_id;
    REQUIRE( job );
    REQUIRE( guest.activity.moves_left > 0 );
    CHECK_FALSE( request( job, id ) );
    CHECK( sim.pull_targets( guest, area ).empty() );
    sim.step( 50ms, {} );
    REQUIRE( guest.activity.moves_left == 0 );
    const auto options = sim.pull_targets( guest, area );
    REQUIRE( options.size() == 1 );
    CHECK( options.front().id.value == id );
    CHECK_FALSE( request( job + 1, id ) );
    REQUIRE( guest.activity );
    SECTION( "success settles once" ) {
        REQUIRE( request( job, id ) );
        CHECK( animal.pos_abs() != start );
        CHECK_FALSE( request( job, id ) );
    }
    SECTION( "an intervening wall cancels the selection" ) {
        area.ter_set( origin + point( 2, 0 ), ter_id( "t_wall" ) );
        CHECK_FALSE( request( job, id ) );
        CHECK( animal.pos_abs() == start );
    }
    SECTION( "cannot select another player" ) {
        CHECK_FALSE( request( job, host.realtime_entity_id() ) );
        CHECK( animal.pos_abs() == start );
    }
    SECTION( "cancelling the selector releases the job" ) {
        CHECK_FALSE( request( job, 0 ) );
        CHECK( animal.pos_abs() == start );
    }
    CHECK_FALSE( guest.activity );
    CHECK_FALSE( host.activity );
    CHECK( host.pos_abs() == before );
}

TEST_CASE( "guest_tree_communion_uses_private_overmap_and_checks_the_original_tree",
           "[mp_job][mp_forest]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    using namespace std::chrono_literals;
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 64, 65, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    const tripoint_bub_ms origin( 65, 65, 0 );
    guest.setpos( here, origin );
    guest.recalc_sight_limits();
    const auto tree = origin + tripoint_rel_ms::north;
    here.ter_set( tree, ter_str_id( "t_tree" ) );
    const auto center = guest.pos_abs_omt();
    const auto old = overmap_buffer.ter( center );
    const auto forest = oter_str_id( "forest" ).id();
    const auto known = overmap_buffer.seen( center );
    overmap_buffer.ter_set( center, forest );
    const auto cell = overmap_buffer.get_existing_om_global( center );
    REQUIRE( static_cast<bool>( cell ) );
    const on_out_of_scope cleanup( [&] {
        overmap_buffer.ter_set( center, old );
        cell.om->set_seen( cell.local, known, true );
    } );
    const trait_id trait( "TREE_COMMUNION" );
    guest.set_mutation( trait );
    guest.set_stored_kcal( guest.get_healthy_kcal() );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    peer_map terrain;
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    sim.set_room_work_clock( true );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0, false, { &terrain.surveyed, &terrain.memory_dirty } ) );
    const on_out_of_scope leave( [&] { sim.detach_guest( remote ); } );
    inventory_session server;
    inventory_snapshot panel;
    REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
    REQUIRE( panel.ready.count( trait ) );
    panel.ability( "mutation", trait.str(), 0, 1 );
    server.next_request = {};
    inventory_snapshot next;
    REQUIRE( next.read( server.handle( guest, here, panel.pending ) ) );
    REQUIRE( next.activity_started );
    REQUIRE( guest.activity.id() == activity_id( "ACT_TREE_COMMUNION" ) );
    REQUIRE( guest.activity.values.size() == 2 );
    REQUIRE( sim.guest_activity_time( remote ) );
    const auto duration = 100ms * guest.activity.values.front();
    CHECK( sim.guest_activity_time( remote ) == duration );
    // Shorten the fixture delay only. Reporting still needs a calendar minute.
    guest.activity.values = { 20, 20 };
    for( int i = 0; i < 40; ++i ) {
        sim.step( 50ms, {} );
    }
    REQUIRE( guest.activity );
    CHECK( guest.activity.values.front() == 0 );
    CHECK( terrain.surveyed.empty() );
    SECTION( "tree removed" ) {
        here.ter_set( tree, ter_str_id( "t_stump" ) );
        sim.step( 50ms, {} );
        CHECK_FALSE( guest.activity );
        CHECK( terrain.surveyed.empty() );
    }
    SECTION( "private report" ) {
        cell.om->set_seen( cell.local, om_vision_level::unseen, true );
        for( int i = 0; i < 61; ++i ) {
            sim.step( 50ms, {} );
        }
        CHECK( terrain.surveyed.count( center ) == 1 );
        CHECK( terrain.memory_dirty );
        CHECK( terrain.explored.empty() );
        CHECK( overmap_buffer.seen( center ) == om_vision_level::unseen );
    }
    CHECK_FALSE( host.activity );
}

TEST_CASE( "guest_atm_requires_current_funds_and_settles_only_for_the_requester", "[mp_job][mp_atm]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    map &here = get_map();
    auto &host = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    const auto tile = origin + tripoint_rel_ms::east;
    const auto pos = here.get_abs( tile );
    here.furn_set( tile, furn_str_id( "f_atm" ) );
    host.setpos( here, origin + point::west );
    const int original = host.cash;
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 82573 ) );
    guest.setpos( here, origin );
    guest.recalc_sight_limits();
    REQUIRE( guest.wear_item( item( itype_id( "backpack" ) ), false ) );
    guest.cash = 2500;
    const auto op = GENERATE( atm_action::purchase, atm_action::withdraw, atm_action::deposit,
                              atm_action::exchange, atm_action::consolidate );
    CAPTURE( static_cast<int>( op ) );
    const auto card = [&]( int value ) {
        item it( itype_id( "cash_card" ) );
        it.ammo_set( it.ammo_default(), value );
        REQUIRE( guest.try_add( it ) );
    };
    card( 505 );
    if( op == atm_action::consolidate ) {
        card( 25 );
    } else if( op == atm_action::exchange ) {
        REQUIRE( guest.try_add( item( itype_id( "money_one" ) ) ) );
    }
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    sim.set_room_work_clock( true );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const on_out_of_scope leave( [&] { sim.detach_guest( remote ); } );
    peer_map controls;
    controls.version = controls.atm_revision = 1;
    auto &cell = controls.cells[{ pos.x(), pos.y() }];
    cell.first = here.ter( tile ).id().str();
    cell.second = here.furn( tile ).id().str();
    const auto initial = atm_inventory( guest );
    controls.atm = initial;
    const auto request = [&]( int amount ) {
        controls.next_action = {};
        return controls.interact( guest, std::string( R"({"sequence":1,"version":1,"token":0,"x":)" ) +
                                  std::to_string( pos.x() ) + R"(,"y":)" + std::to_string( pos.y() ) +
                                  R"(,"atm":[)" + std::to_string( static_cast<int>( op ) ) + "," +
                                  std::to_string( amount ) + "]}" );
    };
    const int amount = op == atm_action::deposit || op == atm_action::withdraw ? 125 : 0;
    SECTION( "reject negative and extraneous amounts" ) {
        CHECK_FALSE( request( amount ? -1 : 1 ) );
        CHECK_FALSE( guest.activity );
        CHECK( atm_inventory( guest ) == initial );
    }
    SECTION( "balance changed before clicking" ) {
        --guest.cash;
        CHECK_FALSE( request( amount ) );
        CHECK_FALSE( guest.activity );
        CHECK( guest.cash == 2499 );
    }
    SECTION( "authorized" ) {
        REQUIRE( request( amount ) );
        REQUIRE( is_atm_job( guest.activity ) );
        CHECK( peer_activity_visible( guest.activity.id().str() ) );
        CHECK( sim.guest_activity_time( remote ) == 2s );
        sim.step( 50ms, {} );
        REQUIRE( guest.activity );
        CHECK( atm_inventory( guest ) == initial );
        SECTION( "machine removed" ) {
            here.furn_set( tile, furn_str_id( "f_null" ) );
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
            CHECK( atm_inventory( guest ) == initial );
        }
        SECTION( "settle once" ) {
            for( int i = 0; i < 50 && guest.activity; ++i ) {
                sim.step( 50ms, {} );
            }
            REQUIRE_FALSE( guest.activity );
            const auto done = atm_inventory( guest );
            CHECK_FALSE( request( amount ) );
            CHECK( done == atm_inventory( guest ) );
            CHECK( done.cards == initial.cards + ( op == atm_action::purchase ) );
            const int deposit = op == atm_action::deposit ? amount : -amount;
            CHECK( done.balance == 2500 + deposit - ( op == atm_action::purchase ? 1000 : 0 ) );
            CHECK( done.available == initial.available - deposit + ( op == atm_action::exchange ? 99 : 0 ) );
            CHECK_FALSE( done.currency );
            if( op == atm_action::consolidate ) {
                CHECK( guest.items_with( []( const item &it ) {
                    return it.is_cash_card() && it.ammo_remaining() > 0;
                } ).size() == 1 );
            }
        }
    }
    CHECK( host.cash == original );
    CHECK_FALSE( host.activity );
}

TEST_CASE( "guest_atm_summary_is_private_and_cleared_on_departure", "[mp_atm][mp_view]" )
{
    fp3d_multiplayer::peer_map view;
    REQUIRE( view.apply( R"({"base":0,"version":1,"z":0,"cells":[],"atm":[2,520,true,1300]})", true ) );
    REQUIRE( view.atm );
    CHECK( view.atm->balance == 1300 );
    CHECK( view.atm->cards == 2 );
    CHECK( view.atm->available == 520 );
    CHECK( view.atm->currency );
    CHECK_FALSE( view.apply( R"({"base":1,"version":2,"z":0,"cells":[],"atm":[2,-1,true,1300]})", false ) );
    CHECK( view.atm_revision == 1 );
    REQUIRE( view.apply( R"({"base":1,"version":2,"z":0,"cells":[],"atm":[]})", false ) );
    CHECK_FALSE( view.atm );
}

TEST_CASE( "guest_tent_checks_the_entire_site_and_returns_one_kit", "[mp_job][mp_tent]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    using namespace std::chrono_literals;
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    const auto door = origin + tripoint_rel_ms::east;
    const auto center = door + tripoint_rel_ms::east;
    const auto corner = center + tripoint_rel_ms( 1, 1, 0 );
    for( const auto &tile : here.points_in_radius( center, 1 ) ) {
        here.ter_set( tile, ter_str_id( "t_pavement" ) );
    }
    host.setpos( here, origin + point::west );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 82571 ) );
    guest.setpos( here, origin );
    guest.recalc_sight_limits();
    const itype_id type( "tent_kit" );
    guest.set_wielded_item( item( type ) );
    auto kit = guest.get_wielded_item();
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    sim.set_room_work_clock( true );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const on_out_of_scope leave( [&] { sim.detach_guest( remote ); } );
    inventory_session server;
    inventory_snapshot panel;
    REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
    REQUIRE( panel.details.front().tent_directions.size() == 8 );
    panel.request( 0, "pitch", 2 );
    server.next_request = {};
    const bool moved = GENERATE( false, true );
    CAPTURE( moved );
    if( moved ) {
        guest.setpos( here, origin + point::north );
        server.handle( guest, here, panel.pending );
        CHECK_FALSE( guest.activity );
        CHECK( kit );
        return;
    }
    server.handle( guest, here, panel.pending );
    REQUIRE( guest.activity.id() == activity_id( "ACT_TENT_PLACE" ) );
    CHECK( guest.activity.placement == here.get_abs( center ) );
    CHECK( peer_activity_visible( guest.activity.id().str() ) );
    CHECK( sim.guest_activity_time( remote ) == 120s );
    sim.step( 50ms, {} );
    REQUIRE( guest.activity );
    SECTION( "kit removed" ) {
        kit.remove_item();
        sim.step( 50ms, {} );
        CHECK_FALSE( guest.activity );
        CHECK_FALSE( here.has_furn( center ) );
        CHECK( here.i_at( door ).empty() );
    }
    SECTION( "another player enters the corner" ) {
        avatar other;
        other.set_body();
        other.normalize();
        other.setID( character_id( 82572 ) );
        other.setpos( here, corner );
        REQUIRE( sim.attach_guest( player_id{ 3 }, other, 0 ) );
        const on_out_of_scope remove( [&] { sim.detach_guest( player_id{ 3 } ); } );
        REQUIRE( guest_at( here.get_abs( corner ) ) == &other );
        sim.step( 50ms, {} );
        CHECK_FALSE( guest.activity );
        CHECK( kit );
        CHECK_FALSE( here.has_furn( center ) );
    }
    SECTION( "finish and pack from the doorway or inside" ) {
        for( int i = 0; i < 2500 && guest.activity; ++i ) {
            sim.step( 50ms, {} );
        }
        REQUIRE_FALSE( guest.activity );
        REQUIRE( here.furn( center ).id() == furn_str_id( "f_groundsheet" ) );
        REQUIRE_FALSE( kit );
        here.furn_set( door, furn_str_id( "f_canvas_door_o" ) );
        const bool stand_inside = GENERATE( false, true );
        CAPTURE( stand_inside );
        guest.setpos( here, stand_inside ? center : door );
        here.build_map_cache( 0, true );
        here.update_visibility_cache( 0 );
        const auto pos = here.get_abs( center );
        peer_map controls;
        controls.version = 1;
        auto &cell = controls.cells[{ pos.x(), pos.y() }];
        cell.first = here.ter( center ).id().str();
        cell.second = here.furn( center ).id().str();
        const auto request = std::string( R"({"sequence":1,"version":1,"site":true,"token":0,"x":)" ) +
                             std::to_string( pos.x() ) + R"(,"y":)" + std::to_string( pos.y() ) + "}";
        REQUIRE( controls.interact( guest, request ) );
        REQUIRE( guest.activity.id() == activity_id( "ACT_TENT_DECONSTRUCT" ) );
        CHECK( peer_activity_visible( guest.activity.id().str() ) );
        CHECK( sim.guest_activity_time( remote ) == 120s );
        SECTION( "site changed" ) {
            here.furn_set( corner, furn_str_id( "f_chair" ) );
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
            CHECK( here.furn( corner ).id() == furn_str_id( "f_chair" ) );
            CHECK( here.i_at( center ).empty() );
        }
        SECTION( "one kit only" ) {
            for( int i = 0; i < 2500 && guest.activity; ++i ) {
                sim.step( 50ms, {} );
            }
            REQUIRE_FALSE( guest.activity );
            controls.next_action = {};
            CHECK_FALSE( controls.interact( guest, request ) );
            CHECK_FALSE( here.has_furn( corner ) );
            REQUIRE( here.i_at( center ).size() == 1 );
            CHECK( here.i_at( center ).begin()->typeId() == type );
        }
    }
    CHECK_FALSE( host.activity );
}

TEST_CASE( "guest_layers_change_only_the_worn_stack_in_the_current_panel", "[mp_job][mp_layers]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    clear_avatar();
    clear_map();
    clear_npcs();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 64, 65, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const itype_id shirt( "tshirt" ), pack( "backpack" );
    REQUIRE( guest.wear_item( item( shirt ), false ) );
    REQUIRE( guest.wear_item( item( pack ), false ) );
    const auto original = guest.top_items_loc();
    REQUIRE( original.size() == 2 );
    REQUIRE( original[0]->typeId() == shirt );
    REQUIRE( original[1]->typeId() == pack );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    sim.set_room_work_clock( true );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const on_out_of_scope leave( [&] { sim.detach_guest( remote ); } );
    inventory_session server;
    const auto send = [&]( const std::string &request ) {
        server.next_request = {};
        inventory_snapshot result;
        REQUIRE( result.read( server.handle( guest, here, request ) ) );
        return result;
    };
    const auto select = [&]( inventory_snapshot &panel, const item_location &loc, const std::string &verb ) {
        const auto it = std::find( server.items.begin(), server.items.end(), loc );
        REQUIRE( it != server.items.end() );
        panel.request( it - server.items.begin(), verb );
    };
    using detail = inventory_snapshot::detail;
    auto initial = send( "open" );
    REQUIRE( ( initial.details.front().layer_options & detail::outer ) != 0 );
    CHECK( ( initial.details.front().layer_options & detail::inner ) == 0 );
    SECTION( "shift and sort preserve identity" ) {
        select( initial, original.front(), "layer_outer" );
        auto moved = send( initial.pending );
        CHECK( guest.top_items_loc().front() == original.back() );
        CHECK( guest.top_items_loc().back() == original.front() );
        CHECK_FALSE( send( initial.pending ).feedback.empty() );
        moved = send( "open" );
        select( moved, original.front(), "layer_sort" );
        auto sorted = send( moved.pending );
        CHECK( guest.top_items_loc() == original );
        select( sorted, original.back(), "layer_hide" );
        auto hidden = send( sorted.pending );
        CHECK( original.back()->has_flag( flag_id( "HIDDEN" ) ) );
        select( hidden, original.back(), "layer_show" );
        send( hidden.pending );
        CHECK_FALSE( original.back()->has_flag( flag_id( "HIDDEN" ) ) );
    }
    SECTION( "stale order" ) {
        select( initial, original.back(), "layer_inner" );
        REQUIRE( guest.wear_item( item( itype_id( "hat_ball" ) ), false ) );
        const auto before = guest.top_items_loc();
        CHECK_FALSE( send( initial.pending ).feedback.empty() );
        CHECK( guest.top_items_loc() == before );
    }
    SECTION( "integrated layer" ) {
        auto layer = original.front();
        layer->set_flag( flag_id( "INTEGRATED" ) );
        auto panel = send( "open" );
        CHECK( panel.details.front().layer_options == 0 );
        select( panel, original.back(), "layer_inner" );
        CHECK_FALSE( send( panel.pending ).feedback.empty() );
        CHECK( guest.top_items_loc() == original );
    }
    SECTION( "sided item" ) {
        const itype_id guard( "test_armguard" );
        REQUIRE( guest.wear_item( item( guard ), false ) );
        auto panel = send( "open" );
        auto piece = std::find_if( server.items.begin(), server.items.end(), [&]( const auto &loc ) {
            return loc && loc->typeId() == guard;
        } );
        REQUIRE( piece != server.items.end() );
        auto loc = *piece;
        REQUIRE( ( panel.details[piece - server.items.begin()].layer_options & detail::sided ) != 0 );
        const auto previous = loc->get_side();
        select( panel, loc, "layer_side" );
        send( panel.pending );
        CHECK( loc->get_side() != previous );
    }
    CHECK_FALSE( host.activity );
    CHECK_FALSE( guest.activity );
    CHECK( host.amount_worn( shirt ) == 0 );
    CHECK( host.amount_worn( pack ) == 0 );
}

TEST_CASE( "guest_outfit_swap_keeps_original_layers_until_commit", "[mp_job][mp_outfit]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    using namespace std::chrono_literals;
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 64, 65, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const itype_id old_layer( "tshirt" ), next( "hat_ball" ), storage( "outfit_storage" );
    REQUIRE( guest.wear_item( item( old_layer ), false ) );
    item bundle( storage );
    REQUIRE( bundle.put_in( item( next ), pocket_type::CONTAINER ).success() );
    bundle.realtime_item_id = 10103006;
    const bool stowed = GENERATE( false, true );
    if( stowed ) {
        REQUIRE( guest.wear_item( item( itype_id( "backpack" ) ), false ) );
        REQUIRE( guest.i_add( bundle ) );
    } else {
        guest.set_wielded_item( bundle );
    }
    here.build_map_cache( 0, true );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    sim.set_room_work_clock( true );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const on_out_of_scope leave( [&] { sim.detach_guest( remote ); } );
    inventory_session server;
    inventory_snapshot panel;
    REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
    REQUIRE( server.outfits.size() == 1 );
    const int index = server.outfits.begin()->first;
    auto pack = server.items[index];
    REQUIRE( ( panel.details[index].actions & inventory_snapshot::detail::outfit ) != 0 );
    panel.request( index, "outfit" );
    server.next_request = {};
    SECTION( "different item of the same type before selection" ) {
        auto piece = server.outfits.begin()->second.back();
        piece.remove_item();
        REQUIRE( pack->put_in( item( next ), pocket_type::CONTAINER ).success() );
        server.handle( guest, here, panel.pending );
        CHECK_FALSE( guest.activity );
        CHECK( guest.amount_worn( old_layer ) == 1 );
        CHECK( pack->only_item().typeId() == next );
    }
    SECTION( "active" ) {
        server.handle( guest, here, panel.pending );
        REQUIRE( guest.activity.id() == activity_id( "ACT_OUTFIT_SWAP" ) );
        REQUIRE( peer_activity_visible( guest.activity.id().str() ) );
        REQUIRE( sim.guest_activity_time( remote ) );
        CHECK( *sim.guest_activity_time( remote ) >= 2s );
        auto held = guest.get_wielded_item();
        REQUIRE( held );
        sim.step( 50ms, {} );
        REQUIRE( guest.activity );
        CHECK( guest.amount_worn( old_layer ) == 1 );
        CHECK( guest.amount_worn( next ) == 0 );
        CHECK( held->only_item().typeId() == next );
        SECTION( "cancel" ) {
            player_command cmd;
            cmd.sequence = 1;
            cmd.combat.cancel_pressed = true;
            sim.step( 50ms, { { remote, cmd } } );
            CHECK_FALSE( guest.activity );
            CHECK( guest.amount_worn( old_layer ) == 1 );
            CHECK( held->only_item().typeId() == next );
            CHECK( here.i_at( guest.pos_bub( here ) ).empty() );
        }
        SECTION( "commit" ) {
            for( int i = 0; i < 600 && guest.activity; ++i ) {
                sim.step( 50ms, {} );
            }
            CHECK_FALSE( guest.activity );
            CHECK( guest.amount_worn( old_layer ) == 0 );
            CHECK( guest.amount_worn( next ) == 1 );
            CHECK_FALSE( guest.get_wielded_item() );
            auto ground = here.i_at( guest.pos_bub( here ) );
            REQUIRE( ground.size() == 1 );
            CHECK( ground.begin()->typeId() == storage );
            const auto pieces = ground.begin()->all_items_top();
            CHECK( std::count_if( pieces.begin(), pieces.end(), [&]( const item *it ) {
                return it->typeId() == old_layer;
            } ) == 1 );
            server.next_request = {};
            server.handle( guest, here, panel.pending );
            CHECK_FALSE( guest.activity );
        }
    }
    CHECK_FALSE( host.activity );
    CHECK( host.amount_worn( next ) == 0 );
    CHECK( here.i_at( host.pos_bub( here ) ).empty() );
}

TEST_CASE( "guest_transcription_rechecks_the_reference_and_the_ink", "[mp_job][mp_documents]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    using namespace std::chrono_literals;
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 64, 65, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    guest.recalc_sight_limits();
    REQUIRE( guest.wear_item( item( itype_id( "backpack" ) ), false ) );
    const itype_id binder( "book_binder" );
    const recipe_id recipe( "water_clean" );
    item reference( binder );
    reference.set_saved_recipes( { recipe } );
    auto source = here.add_item_or_charges_ret_loc( guest.pos_bub( here ), reference );
    REQUIRE( source );
    item pen( itype_id( "pencil" ) );
    pen.ammo_set( itype_id( "graphite" ), 2 );
    auto writing = guest.i_add( pen );
    auto sheets = guest.i_add( item( itype_id( "paper" ), calendar::turn, 2 ) );
    REQUIRE( writing );
    REQUIRE( sheets );
    guest.set_wielded_item( item( binder ) );
    auto target = guest.get_wielded_item();
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    sim.set_room_work_clock( true );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const on_out_of_scope leave( [&] { sim.detach_guest( remote ); } );
    inventory_session server;
    inventory_snapshot panel;
    REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
    const auto pos = std::find( server.items.begin(), server.items.end(), target );
    REQUIRE( pos != server.items.end() );
    const int index = pos - server.items.begin();
    REQUIRE( panel.details[index].documents.size() == 1 );
    panel.request( index, "document", 0 );
    server.next_request = {};
    SECTION( "stale reference" ) {
        source.remove_item();
        server.handle( guest, here, panel.pending );
        CHECK_FALSE( guest.activity );
        CHECK( sheets->charges == 2 );
        CHECK( writing->ammo_remaining() == 2 );
    }
    SECTION( "commit" ) {
        server.handle( guest, here, panel.pending );
        REQUIRE( guest.activity.id() == activity_id( "ACT_BINDER_COPY_RECIPE" ) );
        CHECK( peer_activity_visible( guest.activity.id().str() ) );
        REQUIRE( sim.guest_activity_time( remote ) );
        const int change = GENERATE( 0, 1, 2, 3 );
        for( int i = 0; i < 40; ++i ) {
            sim.step( 50ms, {} );
        }
        REQUIRE( guest.activity );
        if( change == 1 ) {
            source.remove_item();
        } else if( change == 2 ) {
            writing.remove_item();
        } else if( change == 3 ) {
            sheets.remove_item();
        }
        guest.activity.moves_left = 1;
        sim.step( 50ms, {} );
        REQUIRE_FALSE( guest.activity );
        CHECK( target->get_saved_recipes().count( recipe ) == ( change ? 0 : 1 ) );
        if( change != 2 ) {
            CHECK( writing->ammo_remaining() == ( change ? 2 : 1 ) );
        }
        if( change != 3 ) {
            CHECK( sheets->charges == ( change ? 2 : 1 ) );
        }
        server.next_request = {};
        server.handle( guest, here, panel.pending );
        CHECK_FALSE( guest.activity );
    }
    CHECK_FALSE( host.activity );
}

TEST_CASE( "guest_reads_the_offered_ebook_on_their_own_device", "[mp_documents][mp_job]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    using namespace std::chrono_literals;
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 64, 65, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81274 ) );
    guest.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    guest.recalc_sight_limits();
    REQUIRE( guest.wear_item( item( itype_id( "backpack" ) ), false ) );
    item tablet( itype_id( "eink_tablet_pc" ) );
    tablet.ammo_set( itype_id( "battery" ), 50 );
    tablet.set_browsed( true );
    guest.set_wielded_item( tablet );
    auto reader = guest.get_wielded_item();
    reader->realtime_item_id = 10103001;
    const bool external = GENERATE( false, true );
    auto storage = external ? guest.i_add( item( itype_id( "memory_card" ) ) ) : reader;
    REQUIRE( storage );
    storage->realtime_item_id = 10103002;
    storage->set_browsed( true );
    const itype_id type( "test_textbook_fabrication" );
    REQUIRE( storage->put_in( item( type ), pocket_type::E_FILE_STORAGE ).success() );
    auto *entry = storage->efiles().front();
    entry->set_browsed( true );
    const bool known = host.has_identified( type );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    sim.set_room_work_clock( true );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const on_out_of_scope detach( [&] { sim.detach_guest( remote ); } );
    inventory_session server;
    inventory_snapshot panel;
    const auto select = [&]( bool study ) {
        panel = inventory_snapshot();
        server.next_request = {};
        REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
        const auto row = std::find( server.items.begin(), server.items.end(), reader );
        REQUIRE( row != server.items.end() );
        const int index = row - server.items.begin();
        REQUIRE( server.documents.count( index ) );
        const auto &options = server.documents.at( index );
        const auto offer = std::find_if( options.begin(), options.end(), [&]( const auto &o ) {
            return o.action == EF_READ && o.other == storage && o.until_level == study;
        } );
        REQUIRE( offer != options.end() );
        REQUIRE( offer->file.get_item() == entry );
        const auto &detail = panel.details[index];
        const int nth = static_cast<int>( offer - options.begin() ) - detail.ebook_slot( 0 );
        REQUIRE( nth >= 0 );
        REQUIRE( static_cast<size_t>( nth ) < detail.ebooks.size() );
        const auto title = remove_color_tags( entry->tname() );
        const auto &label = detail.ebooks[nth];
        REQUIRE( label.find( title ) != std::string::npos );
        CHECK( label.find( title ) == label.rfind( title ) );
        panel.request( index, "document", detail.ebook_slot( nth ) );
    };
    const auto submit = [&] {
        server.next_request = {};
        server.handle( guest, here, panel.pending );
    };
    select( false );
    SECTION( "two identical cards remain distinguishable even for the same title" ) {
        if( external ) {
            auto second = guest.i_add( item( itype_id( "memory_card" ) ) );
            REQUIRE( second );
            second->realtime_item_id = 10103003;
            second->set_browsed( true );
            REQUIRE( second->put_in( item( type ), pocket_type::E_FILE_STORAGE ).success() );
            second->efiles().front()->set_browsed( true );
            select( false );
            const auto it = std::find( server.items.begin(), server.items.end(), reader );
            REQUIRE( it != server.items.end() );
            const auto &row = panel.details[it - server.items.begin()];
            REQUIRE( row.ebooks.size() == 2 );
            CHECK( row.ebooks[0] != row.ebooks[1] );
            REQUIRE( row.erase_files.size() == 2 );
            CHECK( row.erase_files[0] != row.erase_files[1] );
            submit();
            REQUIRE( guest.activity.id() == activity_id( "ACT_READ" ) );
            REQUIRE_FALSE( guest.activity.targets.empty() );
            CHECK( guest.activity.targets.front().get_item() == entry );
        }
    }
    SECTION( "reload the character mid-chapter without restarting or charging twice" ) {
        guest.prof = profession::generic();
        guest.name = "Reader";
        guest.identify( *entry );
        const skill_id skill( "fabrication" );
        const int host_level = host.get_knowledge_level( skill );
        guest.get_skill_level_object( skill ).readBook( 99, 99, 20 );
        character_record record;
        record.world = fp3d_identity::uuid();
        record.native_id = guest.getID().get_value();
        record.owner = "test:reader";
        record.name = guest.name;
        record.profession = guest.prof->ident().str();
        const auto dir = PATH_INFO::user_dir_path() / ( "qa-read-" + record.world );
        const auto folder = dir.get_unrelative_path();
        REQUIRE( std::filesystem::create_directory( folder ) );
        const on_out_of_scope cleanup( [&] {
            std::error_code ec;
            std::filesystem::remove_all( folder, ec );
        } );
        room_item_index ledger( sim );
        REQUIRE( ledger.open( dir, record.world ) );
        REQUIRE( ledger.identify( guest ) );
        const auto device_id = reader->realtime_item_id;
        const auto storage_id = storage->realtime_item_id;
        const auto file_id = entry->realtime_item_id;
        REQUIRE( file_id != 0 );
        select( true );
        submit();
        for( int i = 0; i < 581; ++i ) {
            sim.step( 50ms, {} );
        }
        REQUIRE( guest.activity.id() == activity_id( "ACT_READ" ) );
        REQUIRE( guest.activity.values.size() == 2 );
        const int charge = reader->ammo_remaining();
        const int elapsed = guest.activity.values[1];
        REQUIRE( elapsed == 290500 );
        const auto work = sim.guest_work( remote );
        REQUIRE( work.moves_left > 0 );
        REQUIRE( work.moves_left < work.moves_total );
        REQUIRE( store_character( dir, record, &guest, scenario::generic()->ident().str(),
                                  nullptr, nullptr, &work ) );
        sim.detach_guest( remote );
        avatar restored;
        std::string sc;
        guest_work_checkpoint loaded;
        REQUIRE( restore_guest( dir, record, restored, sc, nullptr, &loaded ) );
        const player_id rejoined{ 3 };
        REQUIRE( sim.attach_guest( rejoined, restored, 0, false, {}, &loaded ) );
        const on_out_of_scope leave( [&] { sim.detach_guest( rejoined ); } );
        const auto held = restored.get_wielded_item();
        REQUIRE( held );
        REQUIRE( held->realtime_item_id == device_id );
        REQUIRE( held->ammo_remaining() == charge );
        REQUIRE( restored.activity.moves_left == work.moves_left );
        REQUIRE( restored.activity.values.size() == 2 );
        REQUIRE( restored.activity.values[1] == elapsed );
        REQUIRE_FALSE( restored.activity.targets.empty() );
        const auto file = restored.activity.targets.front();
        REQUIRE( file );
        REQUIRE( file->realtime_item_id == file_id );
        REQUIRE( file.parent_item() );
        CHECK( file.parent_item()->realtime_item_id == storage_id );
        CHECK( restored.get_knowledge_level( skill ) == 0 );
        // Speed affects moves per second. Power is billed every five minutes
        // of active work, even across a change in the reader's speed.
        int active_ms = elapsed;
        while( restored.activity && active_ms < 3000000 ) {
            sim.step( 50ms, {} );
            active_ms += 500;
            if( active_ms == 299500 || active_ms == 300000 ) {
                CHECK( held->ammo_remaining() == charge - active_ms / 300000 );
            }
        }
        CAPTURE( active_ms, work.moves_total, restored.get_speed() );
        REQUIRE_FALSE( restored.activity );
        CHECK( restored.get_knowledge_level( skill ) == 1 );
        CHECK( host.get_knowledge_level( skill ) == host_level );
        CHECK( held->ammo_remaining() == charge - active_ms / 300000 );
        CHECK( file );
    }
    SECTION( "a full reading menu preserves transfer and confirmed erase slots" ) {
        if( !external ) {
            auto card = guest.i_add( item( itype_id( "memory_card" ) ) );
            REQUIRE( card );
            card->realtime_item_id = 10103003;
            card->set_browsed( true );
        }
        for( int i = 1; i < 64; ++i ) {
            REQUIRE( storage->put_in( item( type ), pocket_type::E_FILE_STORAGE ).success() );
        }
        for( item *book : storage->efiles() ) {
            book->set_browsed( true );
        }
        panel = inventory_snapshot();
        server.next_request = {};
        REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
        const auto row = std::find( server.items.begin(), server.items.end(), reader );
        REQUIRE( row != server.items.end() );
        const int index = row - server.items.begin();
        const auto &detail = panel.details[index];
        const auto &options = server.documents.at( index );
        REQUIRE( detail.ebooks.size() == 64 );
        REQUIRE( detail.erase_files.size() == 64 );
        REQUIRE( options.size() == static_cast<size_t>( detail.ebook_slot( 64 ) ) );
        const auto end = options.begin() + detail.documents.size();
        CHECK( std::any_of( options.begin(), end, [&]( const auto &option ) {
            return option.action == ( external ? EF_COPY_ONTO_THIS : EF_COPY_FROM_THIS );
        } ) );
        CHECK( std::any_of( options.begin(), end, [&]( const auto &option ) {
            return option.action == ( external ? EF_MOVE_ONTO_THIS : EF_MOVE_FROM_THIS );
        } ) );
        CHECK( std::all_of( end, end + 64, []( const auto &option ) {
            return option.action == EF_WIPE;
        } ) );
        const int last = detail.ebook_slot( 63 );
        REQUIRE( options[last].action == EF_READ );
        panel.request( index, "document", last );
        submit();
        CHECK( guest.activity.id() == activity_id( "ACT_READ" ) );
        CHECK( storage->efiles().size() == 64 );
    }
    SECTION( "the file is replaced before clicking" ) {
        item_location file( storage, entry );
        file.remove_item();
        REQUIRE( storage->put_in( item( type ), pocket_type::E_FILE_STORAGE ).success() );
        submit();
        CHECK_FALSE( guest.activity );
    }
    SECTION( "power is lost before clicking" ) {
        reader->ammo_unset();
        submit();
        CHECK_FALSE( guest.activity );
    }
    SECTION( "skim and then study from the original storage" ) {
        submit();
        REQUIRE( guest.activity.id() == activity_id( "ACT_READ" ) );
        REQUIRE( sim.guest_activity_time( remote ) );
        for( int i = 0; i < 2000 && guest.activity; ++i ) {
            sim.step( 50ms, {} );
        }
        REQUIRE_FALSE( guest.activity );
        REQUIRE( guest.has_identified( type ) );
        const skill_id skill( "fabrication" );
        const int host_knowledge = host.get_knowledge_level( skill );
        const bool lose_power = GENERATE( true, false );
        if( !lose_power ) {
            guest.get_skill_level_object( skill ).readBook( 99, 99, 20 );
            REQUIRE( guest.get_knowledge_level( skill ) == 0 );
        }
        select( true );
        submit();
        REQUIRE( guest.activity.id() == activity_id( "ACT_READ" ) );
        if( lose_power ) {
            reader->ammo_unset();
        }
        const int limit = lose_power ? 100 : 6000;
        for( int i = 0; i < limit && guest.activity; ++i ) {
            sim.step( 50ms, {} );
        }
        CHECK_FALSE( guest.activity );
        CHECK( guest.get_knowledge_level( skill ) == ( lose_power ? 0 : 1 ) );
        CHECK( host.get_knowledge_level( skill ) == host_knowledge );
        CHECK( storage->efiles().size() == 1 );
    }
    CHECK_FALSE( host.activity );
    CHECK( host.has_identified( type ) == known );
}

TEST_CASE( "guest_document_work_binds_each_device_and_file", "[mp_job][mp_documents]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    using namespace std::chrono_literals;
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 64, 65, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    guest.recalc_sight_limits();
    REQUIRE( guest.wear_item( item( itype_id( "backpack" ) ), false ) );
    item tablet( itype_id( "eink_tablet_pc" ) );
    tablet.ammo_set( itype_id( "battery" ), 50 );
    tablet.set_browsed( true );
    host.set_wielded_item( tablet );
    guest.set_wielded_item( tablet );
    auto reader = guest.get_wielded_item();
    const itype_id type( "test_textbook_fabrication" );
    // A multi-book scan can run past dusk on the accelerated world clock.
    const on_out_of_scope daylight( [was_day = calendar::eternal_day()] {
        calendar::set_eternal_day( was_day );
    } );
    calendar::set_eternal_day( true );
    restore_on_out_of_scope reset_weather( get_weather().forced_temperature );
    get_weather().forced_temperature = units::from_celsius( 22 );
    // Scan, browse, export, import, mixed scan, batch import, confirmed erase.
    const int mode = GENERATE( 0, 1, 2, 3, 4, 5, 6 );
    const bool paper = mode == 0 || mode == 4;
    const itype_id extra( "manual_electronics" );
    auto other = guest.i_add( item( paper ? type : itype_id( "memory_card" ) ) );
    REQUIRE( other );
    REQUIRE( other.held_by( guest ) );
    // A standalone simulation has no admission server to allocate item IDs.
    other->realtime_item_id = 10103005;
    if( mode == 4 ) {
        here.add_item_or_charges( guest.pos_bub( here ), item( type ) );
        other = here.add_item_or_charges_ret_loc( guest.pos_bub( here ), item( extra ) );
        REQUIRE( other );
    }
    const bool host_knew_book = host.has_identified( type );
    if( !paper ) {
        other->set_browsed( mode != 1 );
        auto source = mode == 2 ? reader : other;
        REQUIRE( source->put_in( item( type ), pocket_type::E_FILE_STORAGE ).success() );
        source->efiles().front()->set_browsed( mode != 1 );
        if( mode == 5 || mode == 6 ) {
            REQUIRE( source->put_in( item( extra ), pocket_type::E_FILE_STORAGE ).success() );
            for( item *entry : source->efiles() ) {
                entry->set_browsed( true );
            }
        }
    }
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    sim.set_room_work_clock( true );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const on_out_of_scope leave( [&] { sim.detach_guest( remote ); } );
    inventory_session server;
    inventory_snapshot panel;
    REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
    const auto pos = std::find( server.items.begin(), server.items.end(), reader );
    REQUIRE( pos != server.items.end() );
    const int index = pos - server.items.begin();
    CAPTURE( mode, index );
    REQUIRE( !panel.details[index].documents.empty() );
    if( mode == 6 ) {
        REQUIRE( panel.details[index].erase_files.size() == 2 );
    }
    for( const auto &label : panel.details[index].documents ) {
        CHECK( label.find( "<color_" ) == std::string::npos );
        CHECK( label.find( "</color>" ) == std::string::npos );
    }
    const auto &offers = server.documents.at( index );
    const auto option = std::find_if( offers.begin(), offers.end(), [&]( const auto &o ) {
        if( mode == 4 ) {
            return !o.action && o.batch.size() == 2 && o.batch.back() == other;
        }
        if( mode == 5 ) {
            return o.other == other && o.action == EF_MOVE_ONTO_THIS && o.batch.size() == 2;
        }
        if( mode == 6 ) {
            return o.other == other && o.action == EF_WIPE && o.file && o.file->typeId() == type;
        }
        return o.other == other && ( paper ? !o.action : o.action == ( mode == 1 ? EF_BROWSE :
                                       mode == 2 ? EF_COPY_FROM_THIS : EF_MOVE_ONTO_THIS ) );
    } );
    REQUIRE( option != offers.end() );
    const int selected = option - offers.begin();
    if( mode == 6 ) {
        REQUIRE( static_cast<size_t>( option - offers.begin() ) >= panel.details[index].documents.size() );
        SECTION( "ordinary menu cannot delete" ) {
            panel.request( index, "document", option - offers.begin() );
            server.next_request = {};
            server.handle( guest, here, panel.pending );
            CHECK_FALSE( guest.activity );
            CHECK( other->efiles().size() == 2 );
            panel.pending.clear();
        }
    }
    panel.request( index, mode == 6 ? "erase_file" : "document", selected );
    server.next_request = {};
    SECTION( "target replaced before confirmation" ) {
        const auto id = other->typeId();
        other.remove_item();
        guest.i_add( item( id ) );
        REQUIRE_FALSE( server.handle( guest, here, panel.pending ).empty() );
        CHECK_FALSE( guest.activity );
    }
    SECTION( "authoritative work" ) {
        REQUIRE_FALSE( server.handle( guest, here, panel.pending ).empty() );
        REQUIRE( guest.activity.id() == activity_id( paper ? "ACT_EBOOKSAVE" : "ACT_E_FILE" ) );
        CHECK( peer_activity_visible( guest.activity.id().str() ) );
        const auto eta = sim.guest_activity_time( remote );
        REQUIRE( eta );
        CHECK( *eta >= 2s );
        sim.step( 50ms, {} );
        REQUIRE( guest.activity );
        const auto bar = fp3d_hud::room_activity_status( sim, guest, here );
        REQUIRE( bar );
        REQUIRE( bar->progress );
        if( mode == 4 ) {
            SECTION( "another player takes the second book after the first commit" ) {
                for( int i = 0; i < 18000 && guest.activity && reader->efiles().empty(); ++i ) {
                    sim.step( 50ms, {} );
                }
                REQUIRE( reader->efiles().size() == 1 );
                REQUIRE( guest.activity );
                host.i_add( *other );
                other.remove_item();
                sim.step( 50ms, {} );
                CHECK_FALSE( guest.activity );
                CHECK( reader->efiles().size() == 1 );
                CHECK( reader->efiles().front()->typeId() == type );
            }
        }
        SECTION( "target removed while working" ) {
            other.remove_item();
            sim.step( 100ms, {} );
            CHECK_FALSE( guest.activity );
            CHECK( reader->efiles().size() == ( mode == 2 ? 1 : 0 ) );
        }
        SECTION( "completion and replay" ) {
            for( int i = 0; i < 18000 && guest.activity; ++i ) {
                sim.step( 50ms, {} );
            }
            REQUIRE_FALSE( guest.activity );
            REQUIRE( other );
            if( mode == 4 ) {
                CHECK( other.where() == item_location::type::map );
                REQUIRE( reader->efiles().size() == 2 );
                CHECK( guest.has_identified( type ) );
                CHECK( guest.has_identified( extra ) );
            } else if( mode == 5 ) {
                CHECK( other->efiles().empty() );
                CHECK( reader->efiles().size() == 2 );
            } else if( mode == 6 ) {
                REQUIRE( other->efiles().size() == 1 );
                CHECK( other->efiles().front()->typeId() == extra );
                CHECK( reader->efiles().empty() );
            } else if( paper ) {
                CHECK( reader->ammo_remaining() == 42 );
                REQUIRE( reader->efiles().size() == 1 );
                CHECK( reader->efiles().front()->typeId() == type );
                CHECK( guest.has_identified( type ) );
                CHECK( host.has_identified( type ) == host_knew_book );
                CHECK( other->realtime_item_id == 10103005 );
                CHECK( reader->efiles().front()->realtime_item_id != other->realtime_item_id );
            } else if( mode == 1 ) {
                CHECK( other->is_browsed() );
                REQUIRE( other->efiles().size() == 1 );
                CHECK( other->efiles().front()->is_browsed() );
            } else {
                CHECK( reader->efiles().size() == 1 );
                CHECK( other->efiles().size() == ( mode == 2 ? 1 : 0 ) );
            }
            const auto charge = reader->ammo_remaining();
            server.next_request = {};
            server.handle( guest, here, panel.pending );
            CHECK_FALSE( guest.activity );
            CHECK( reader->ammo_remaining() == charge );
        }
    }
    CHECK_FALSE( host.activity );
    CHECK( host.get_wielded_item()->ammo_remaining() == 50 );
    CHECK( host.get_wielded_item()->efiles().empty() );
}

TEST_CASE( "guest_cable_extensions_move_once_and_only_when_they_fit", "[mp_job][mp_link]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    using namespace std::chrono_literals;
    clear_avatar();
    clear_map();
    clear_npcs();
    auto &here = get_map();
    auto &host = get_avatar();
    const tripoint_bub_ms site( 65, 65, 0 );
    host.setpos( here, site + tripoint::west );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 77415 ) );
    guest.setpos( here, site );
    REQUIRE( guest.wear_item( item( itype_id( "backpack" ) ), false ) );
    guest.set_wielded_item( item( itype_id( "long_extension_cable" ) ) );
    auto cord = guest.get_wielded_item();
    cord->realtime_item_id = 81950;
    auto extra = guest.i_add( item( itype_id( "extension_cable" ) ) );
    REQUIRE( extra );
    extra->realtime_item_id = 81951;
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const on_out_of_scope leave( [&] { sim.detach_guest( remote ); } );
    vehicle_session session;
    inventory_session server;
    using kind = vehicle_session::socket::kind;
    const auto open = [&]( kind action ) {
        server.next_request = {};
        inventory_snapshot panel;
        REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
        const auto found = std::find_if( panel.details.begin(), panel.details.end(),
        []( const auto &entry ) { return entry.id == 81950; } );
        REQUIRE( found != panel.details.end() );
        panel.request( found - panel.details.begin(), "link" );
        server.next_request = {};
        server.handle( guest, here, panel.pending );
        sim.step( 50ms, {} );
        REQUIRE( guest.activity.id().str() == "ACT_INVOKE_ITEM" );
        std::ostringstream wire;
        JsonOut out( wire );
        out.start_object();
        session.publish_links( guest, here, out );
        out.end_object();
        const auto row = std::find_if( session.sockets.begin(), session.sockets.end(),
        [&]( const auto &s ) { return s.terminal == action; } );
        REQUIRE( row != session.sockets.end() );
        return static_cast<std::uint64_t>( row - session.sockets.begin() + 1 );
    };
    const auto choice = open( kind::extend );
    SECTION( "same type replacement" ) {
        extra->realtime_item_id = 81952;
        CHECK_FALSE( session.connect( guest, here, choice ) );
        CHECK( cord->cables().empty() );
        CHECK( extra );
    }
    SECTION( "original cable" ) {
        REQUIRE( session.connect( guest, here, choice ) );
        REQUIRE_FALSE( extra );
        REQUIRE( cord->cables().size() == 1 );
        CHECK( cord->cables().front()->realtime_item_id == 81951 );
        CHECK_FALSE( session.connect( guest, here, choice ) );
        const auto detach = open( kind::detach );
        SECTION( "no storage" ) {
            guest.clear_worn();
            CHECK_FALSE( session.connect( guest, here, detach ) );
            CHECK( cord->cables().size() == 1 );
            CHECK( here.i_at( site ).empty() );
        }
        SECTION( "return to inventory" ) {
            CHECK( session.connect( guest, here, detach ) );
            CHECK( cord->cables().empty() );
            const auto held = guest.all_items_loc();
            CHECK( std::count_if( held.begin(), held.end(), []( const auto &it ) {
                return it && it->realtime_item_id == 81951;
            } ) == 1 );
        }
    }
}

TEST_CASE( "guest_cable_uses_only_the_selected_personal_supply", "[mp_job][mp_link]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    using namespace std::chrono_literals;
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    const tripoint_bub_ms site( 65, 65, 0 );
    host.setpos( here, site + tripoint::west );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 77414 ) );
    guest.setpos( here, site );
    guest.recalc_sight_limits();
    guest.add_bionic( bionic_id( "bio_cable" ) );
    const bool solar = GENERATE( false, true );
    const bool implant_first = GENERATE( true, false );
    item_location supply;
    item_location spare;
    if( solar ) {
        guest.worn.wear_item( guest, item( itype_id( "solarpack_on" ) ), false, false );
        REQUIRE_FALSE( guest.top_items_loc().empty() );
        supply = guest.top_items_loc().front();
    } else {
        REQUIRE( guest.wear_item( item( itype_id( "backpack" ) ), false ) );
        item ups( itype_id( "UPS_ON" ) );
        item mag( ups.magazine_default() );
        mag.ammo_set( mag.ammo_default(), 10 );
        ups.put_in( mag, pocket_type::MAGAZINE_WELL );
        spare = guest.i_add( ups );
        REQUIRE( spare );
        spare->realtime_item_id = 81948;
        supply = guest.i_add( ups );
    }
    REQUIRE( supply );
    supply->realtime_item_id = 81949;
    guest.set_wielded_item( item( itype_id( "jumper_cable" ) ) );
    auto cord = guest.get_wielded_item();
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const on_out_of_scope leave( [&] { sim.detach_guest( remote ); } );
    vehicle_session session;
    inventory_session server;
    const auto invoke = [&]( bool detach ) {
        server.next_request = {};
        inventory_snapshot panel;
        REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
        const auto found = std::find_if( panel.details.begin(), panel.details.end(),
        [&]( const auto &entry ) { return entry.sprite == cord->typeId().str(); } );
        REQUIRE( found != panel.details.end() );
        REQUIRE( ( detach ? found->disconnect : found->connect ) );
        panel.request( found - panel.details.begin(), detach ? "unlink" : "link" );
        server.next_request = {};
        server.handle( guest, here, panel.pending );
    };
    const auto choose = [&]( bool implant ) {
        invoke( false );
        sim.step( 50ms, {} );
        REQUIRE( guest.activity.id().str() == "ACT_INVOKE_ITEM" );
        std::ostringstream wire;
        JsonOut out( wire );
        out.start_object();
        session.publish_links( guest, here, out );
        out.end_object();
        INFO( wire.str() );
        using kind = vehicle_session::socket::kind;
        const auto row = std::find_if( session.sockets.begin(), session.sockets.end(),
        [&]( const auto &s ) {
            return implant ? s.terminal == kind::charger : s.part == 81949;
        } );
        REQUIRE( row != session.sockets.end() );
        return static_cast<std::uint64_t>( row - session.sockets.begin() + 1 );
    };
    const auto first = choose( implant_first );
    REQUIRE( session.connect( guest, here, first ) );
    REQUIRE( guest.get_cable_ups().empty() );
    REQUIRE( guest.get_cable_solar().empty() );
    const auto second = choose( !implant_first );
    SECTION( "device changed before confirmation" ) {
        supply->realtime_item_id = 81748;
        CHECK_FALSE( session.connect( guest, here, second ) );
        CHECK( guest.get_cable_ups().empty() );
        CHECK( guest.get_cable_solar().empty() );
    }
    SECTION( "another plugged-in device cannot replace the selected one" ) {
        REQUIRE( session.connect( guest, here, second ) );
        if( spare ) {
            spare->set_var( "cable", "plugged_in" );
        }
        const auto fuels = solar ? guest.get_cable_solar() : guest.get_cable_ups();
        REQUIRE( fuels.size() == 1 );
        CHECK( fuels.front() == supply.get_item() );
        CHECK( cord->link().realtime_supply == 81949 );
        invoke( true );
        CHECK( cord->has_no_links() );
        CHECK_FALSE( supply->has_var( "cable" ) );
        if( spare ) {
            CHECK( spare->has_var( "cable" ) );
        }
    }
    CHECK_FALSE( host.activity );
    CHECK( host.get_cable_ups().empty() );
    CHECK( host.get_cable_solar().empty() );
}

TEST_CASE( "guest_cable_second_end_keeps_both_vehicle_identities", "[mp_job][mp_link][mp_car]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    using namespace std::chrono_literals;
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    const tripoint_bub_ms site( 65, 65, 0 );
    host.setpos( here, site + tripoint::west );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 77413 ) );
    guest.setpos( here, site );
    guest.recalc_sight_limits();
    const int mode = GENERATE( 0, 1, 2 );
    const bool tow = mode != 0;
    auto *car = here.add_vehicle( vproto_id( "none" ), site + tripoint::east, 0_degrees, 0, 0, false );
    auto *other = here.add_vehicle( vproto_id( "none" ), site + tripoint::north, 0_degrees, 0, 0, false );
    REQUIRE( car );
    REQUIRE( other );
    const on_out_of_scope cleanup( [&] {
        car->tow_data.clear_towing();
        other->tow_data.clear_towing();
        here.destroy_vehicle( other );
        here.destroy_vehicle( car );
    } );
    for( auto *v : { car, other } ) {
        REQUIRE( v->install_part( here, point_rel_ms::zero, vpart_id( "frame" ) ) >= 0 );
        if( !tow ) {
            REQUIRE( v->install_part( here, point_rel_ms::zero, vpart_id( "dashboard" ) ) >= 0 );
        }
        v->is_locked = false;
    }
    const int before = car->part_count();
    guest.set_wielded_item( item( itype_id( tow ? "hd_tow_cable" : "long_extension_cable" ) ) );
    auto cord = guest.get_wielded_item();
    here.rebuild_vehicle_level_caches();
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    sim.set_room_work_clock( true );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const on_out_of_scope leave( [&] { sim.detach_guest( remote ); } );
    inventory_session server;
    vehicle_session session;
    const auto select = [&]( bool second ) {
        server.next_request = {};
        inventory_snapshot panel;
        REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
        const auto found = std::find_if( panel.details.begin(), panel.details.end(),
        [&]( const auto &entry ) { return entry.sprite == cord->typeId().str(); } );
        REQUIRE( found != panel.details.end() );
        REQUIRE( found->connect );
        REQUIRE( found->disconnect == second );
        panel.request( found - panel.details.begin(), "link" );
        server.next_request = {};
        server.handle( guest, here, panel.pending );
        sim.step( 50ms, {} );
        REQUIRE( guest.activity.id().str() == "ACT_INVOKE_ITEM" );
        std::ostringstream wire;
        JsonOut out( wire );
        out.start_object();
        session.publish_links( guest, here, out );
        out.end_object();
        INFO( wire.str() );
        using kind = vehicle_session::socket::kind;
        const auto role = !tow ? kind::port : ( mode == 1 ) != second ? kind::towing : kind::towed;
        const auto id = ( second ? other : car )->realtime_entity_id;
        const auto row = std::find_if( session.sockets.begin(), session.sockets.end(),
        [&]( const auto &s ) { return s.chassis == id && s.terminal == role; } );
        REQUIRE( row != session.sockets.end() );
        if( second ) {
            REQUIRE( session.sockets.size() == 1 );
        }
        return static_cast<std::uint64_t>( row - session.sockets.begin() + 1 );
    };
    const auto first = select( false );
    REQUIRE( session.connect( guest, here, first ) );
    REQUIRE( cord );
    REQUIRE( cord->link().realtime_chassis == car->realtime_entity_id );
    REQUIRE( cord->link().realtime_socket );
    const auto second = select( true );
    SECTION( "original endpoint replaced" ) {
        car->part( before - 1 ).realtime_part_id = 0;
        CHECK_FALSE( session.connect( guest, here, second ) );
        CHECK( cord );
        CHECK( other->part_count() == before );
    }
    SECTION( "second endpoint locked" ) {
        other->is_locked = true;
        CHECK_FALSE( session.connect( guest, here, second ) );
        CHECK( cord );
        CHECK( car->part_count() == before );
    }
    SECTION( "finish once" ) {
        REQUIRE( session.connect( guest, here, second ) );
        CHECK_FALSE( session.connect( guest, here, second ) );
        CHECK_FALSE( cord );
        CHECK( car->part_count() == before + 1 );
        CHECK( other->part_count() == before + 1 );
        CHECK( car->is_towing() == ( mode == 1 ) );
        CHECK( other->is_towing() == ( mode == 2 ) );
    }
    CHECK_FALSE( host.activity );
}

TEST_CASE( "guest_cable_returns_to_its_own_socket_picker", "[mp_job][mp_link]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    using namespace std::chrono_literals;
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    const tripoint_bub_ms site( 65, 65, 0 );
    host.setpos( here, site + tripoint::west );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 77412 ) );
    guest.setpos( here, site );
    guest.recalc_sight_limits();
    auto *car = here.add_vehicle( vproto_id( "none" ), site + tripoint::east, 0_degrees, 0, 0, false );
    REQUIRE( car );
    const on_out_of_scope cleanup( [&] { here.destroy_vehicle( car ); } );
    REQUIRE( car->install_part( here, point_rel_ms::zero, vpart_id( "frame" ) ) >= 0 );
    const int port = car->install_part( here, point_rel_ms::zero, vpart_id( "dashboard" ) );
    REQUIRE( port >= 0 );
    car->is_locked = false;
    guest.set_wielded_item( item( itype_id( "long_extension_cable" ) ) );
    auto cord = guest.get_wielded_item();
    const bool reel = GENERATE( false, true );
    if( reel ) {
        cord->link().length = item::LINK_RESPOOL_THRESHOLD + 2;
        cord->link().source = link_state::needs_reeling;
    }
    here.rebuild_vehicle_level_caches();
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    sim.set_room_work_clock( true );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const on_out_of_scope leave( [&] { sim.detach_guest( remote ); } );
    inventory_session server;
    const auto invoke = [&]( bool connect ) {
        server.next_request = {};
        inventory_snapshot panel;
        REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
        const auto found = std::find_if( panel.details.begin(), panel.details.end(),
        [&]( const auto &row ) { return row.sprite == cord->typeId().str(); } );
        REQUIRE( found != panel.details.end() );
        REQUIRE( found->connect );
        REQUIRE( found->disconnect != connect );
        panel.request( found - panel.details.begin(), connect ? "link" : "unlink" );
        server.next_request = {};
        inventory_snapshot next;
        REQUIRE( next.read( server.handle( guest, here, panel.pending ) ) );
        CHECK( next.activity_started == connect );
    };
    invoke( true );
    if( reel ) {
        REQUIRE( guest.activity.id() == activity_id( "ACT_REEL_CABLE" ) );
        REQUIRE( sim.guest_activity_time( remote ).value() >= 2s );
        const bool interrupt_reel = GENERATE( false, true );
        CAPTURE( interrupt_reel );
        if( interrupt_reel ) {
            guest.cancel_activity();
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
            // Reeling itself can be resumed manually, but its picker must not return.
            guest.resume_backlog_activity();
            CHECK_FALSE( guest.activity );
            for( const auto &queued : guest.backlog ) {
                CHECK_FALSE( queued.auto_resume );
                CHECK( queued.id() == activity_id( "ACT_REEL_CABLE" ) );
            }
            CHECK( cord->link_has_state( link_state::needs_reeling ) );
            return;
        }
        for( int n = 0; n < 200 && guest.activity.id() == activity_id( "ACT_REEL_CABLE" ); ++n ) {
            sim.step( 50ms, {} );
        }
    }
    sim.step( 50ms, {} );
    REQUIRE( guest.activity.id() == activity_id( "ACT_INVOKE_ITEM" ) );
    REQUIRE( cord->has_no_links() );
    const auto job = guest.activity.realtime_work_id;
    REQUIRE( job );
    REQUIRE( car->realtime_entity_id );
    peer_map terrain;
    std::ostringstream wire;
    JsonOut out( wire );
    out.start_object();
    terrain.cabin.publish_links( guest, here, out );
    out.end_object();
    INFO( wire.str() );
    REQUIRE( terrain.cabin.sockets.size() == 1 );
    const auto request = [&]( int seq, std::uint64_t assignment, int choice ) {
        return terrain.interact( guest, R"({"sequence":)" + std::to_string( seq ) +
                                 R"(,"assignment":)" + std::to_string( assignment ) +
                                 R"(,"link":)" + std::to_string( choice ) + "}", nullptr, nullptr, &sim );
    };
    CHECK_FALSE( request( 1, job + 1, 1 ) );
    REQUIRE( guest.activity );
    SECTION( "first connection and disconnect" ) {
        REQUIRE( request( 2, job, 1 ) );
        CHECK_FALSE( request( 2, job, 1 ) );
        CHECK_FALSE( request( 3, job, 1 ) );
        REQUIRE( cord->link_has_state( link_state::vehicle_port ) );
        REQUIRE( cord->link().t_veh.get() == car );
        invoke( false );
        CHECK( cord->has_no_links() );
    }
    SECTION( "cancel" ) {
        CHECK( request( 2, job, 0 ) );
        CHECK( cord->has_no_links() );
    }
    SECTION( "same mount replacement" ) {
        car->part( port ).realtime_part_id = 0;
        CHECK_FALSE( request( 2, job, 1 ) );
        CHECK( cord->has_no_links() );
    }
    SECTION( "vehicle moving" ) {
        car->velocity = 400;
        CHECK_FALSE( request( 2, job, 1 ) );
        CHECK( cord->has_no_links() );
    }
    SECTION( "source removed" ) {
        cord.remove_item();
        CHECK_FALSE( request( 2, job, 1 ) );
    }
    CHECK_FALSE( guest.activity );
    CHECK_FALSE( host.activity );
}

TEST_CASE( "guest_reels_and_salvage_keep_the_original_targets", "[mp_job][mp_reel]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    using namespace std::chrono_literals;
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 64, 65, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    const tripoint_bub_ms site( 65, 65, 0 );
    guest.setpos( here, site );
    const bool reel = GENERATE( false, true );
    const itype_id type( reel ? "long_extension_cable" : "scissors" );
    guest.set_wielded_item( item( type ) );
    auto tool = guest.get_wielded_item();
    const auto drop = [&]() {
        return here.add_item_or_charges_ret_loc( site, item( itype_id( "tshirt" ) ) );
    };
    item_location original;
    if( reel ) {
        tool->link().length = item::LINK_RESPOOL_THRESHOLD + 2;
        tool->link().source = link_state::needs_reeling;
    } else {
        original = drop();
    }
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    sim.set_room_work_clock( true );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const on_out_of_scope leave( [&] { sim.detach_guest( remote ); } );
    inventory_session server;
    inventory_snapshot panel;
    REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
    const auto found = std::find_if( panel.details.begin(), panel.details.end(),
    [&]( const auto &row ) { return row.sprite == type.str(); } );
    REQUIRE( found != panel.details.end() );
    const auto mask = reel ? inventory_snapshot::detail::reel : inventory_snapshot::detail::salvage;
    REQUIRE( ( found->actions & mask ) != 0 );
    panel.request( found - panel.details.begin(), reel ? "reel" : "salvage" );
    server.next_request = {};
    SECTION( "menu target changed" ) {
        item_location extra;
        if( reel ) {
            tool->reset_link( false, &guest, -2 );
        } else {
            extra = drop();
        }
        REQUIRE_FALSE( server.handle( guest, here, panel.pending ).empty() );
        CHECK_FALSE( guest.activity );
        if( !reel ) {
            CHECK( original );
            CHECK( extra );
        }
    }
    SECTION( "working" ) {
        REQUIRE_FALSE( server.handle( guest, here, panel.pending ).empty() );
        REQUIRE( guest.activity.id() == activity_id( reel ? "ACT_REEL_CABLE" : "ACT_LONGSALVAGE" ) );
        REQUIRE( peer_activity_visible( guest.activity.id().str() ) );
        const auto eta = sim.guest_activity_time( remote );
        REQUIRE( eta );
        REQUIRE( *eta >= 2s );
        const auto extra = drop();
        const bool interrupt = GENERATE( false, true );
        sim.step( 50ms, {} );
        REQUIRE( guest.activity );
        if( interrupt ) {
            tool.remove_item();
            sim.step( 50ms, {} );
        } else {
            for( int step = 1; guest.activity && step < 2000; ++step ) {
                sim.step( 50ms, {} );
            }
        }
        CHECK_FALSE( guest.activity );
        CHECK( extra );
        if( !reel ) {
            CHECK( static_cast<bool>( original ) == interrupt );
        } else if( !interrupt ) {
            CHECK_FALSE( tool->link_has_state( link_state::needs_reeling ) );
        }
    }
    CHECK_FALSE( host.activity );
}

TEST_CASE( "guest_mending_requires_the_offered_fault_and_materials_at_completion", "[mp_job][mp_mend]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    using namespace std::chrono_literals;
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 64, 65, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    const tripoint_bub_ms site( 65, 65, 0 );
    guest.setpos( here, site );
    guest.set_skill_level( skill_id( "electronics" ), 3 );
    guest.set_wielded_item( item( itype_id( "mp3" ) ) );
    auto device = guest.get_wielded_item();
    const fault_id fault( "fault_electronic_blown_fuse" );
    REQUIRE( device->set_fault( fault, true, false ) );
    auto driver = here.add_item_or_charges_ret_loc( site, item( itype_id( "screwdriver" ) ) );
    auto scrap = here.add_item_or_charges_ret_loc( site, item( itype_id( "e_scrap" ) ) );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    sim.set_room_work_clock( true );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const on_out_of_scope leave( [&] { sim.detach_guest( remote ); } );
    inventory_session server;
    inventory_snapshot panel;
    REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
    const auto found = std::find_if( panel.details.begin(), panel.details.end(),
    []( const auto &row ) { return row.sprite == "mp3"; } );
    REQUIRE( found != panel.details.end() );
    REQUIRE_FALSE( found->fixes.empty() );
    const auto request = [&]( int slot ) {
        panel.request( found - panel.details.begin(), "mend", slot );
        server.next_request = {};
        REQUIRE_FALSE( server.handle( guest, here, panel.pending ).empty() );
    };
    SECTION( "forged option" ) {
        request( 999 );
        CHECK_FALSE( guest.activity );
        CHECK( scrap );
    }
    SECTION( "fault gone after opening the menu" ) {
        device->remove_fault( fault );
        request( 0 );
        CHECK_FALSE( guest.activity );
        CHECK( scrap );
    }
    SECTION( "started" ) {
        request( 0 );
        REQUIRE( guest.activity.id() == activity_id( "ACT_MEND_ITEM" ) );
        REQUIRE( guest.activity.targets.front() == device );
        REQUIRE( peer_activity_visible( guest.activity.id().str() ) );
        sim.step( 50ms, {} );
        const assist_target job{ guest.realtime_entity_id(), sim.work_for( guest ).work };
        REQUIRE( sim.assist( host, job ) );
        const auto eta = sim.guest_activity_time( remote );
        REQUIRE( eta );
        REQUIRE( *eta > 2s );
        // Speed can change on a calendar tick. Stop at the last displayed step,
        // immediately before the server rechecks supplies and applies the fix.
        const int initial_speed = guest.get_speed();
        int steps = 0;
        for( ; steps < 1200; ++steps ) {
            const auto remaining = sim.guest_activity_time( remote );
            REQUIRE( remaining );
            if( *remaining == 50ms ) {
                break;
            }
            sim.step( 50ms, {} );
        }
        CAPTURE( initial_speed, guest.get_speed(), steps, eta->count(), guest.activity.moves_left );
        REQUIRE( steps < 1200 );
        REQUIRE( guest.activity );
        CHECK( sim.work_for( guest ).participants == 2 );
        REQUIRE( device->has_fault( fault ) );
        REQUIRE( scrap );
        const bool missing = GENERATE( false, true );
        if( missing ) {
            scrap.remove_item();
        }
        sim.step( 50ms, {} );
        CHECK_FALSE( guest.activity );
        CHECK_FALSE( sim.work_for( host ).helping );
        CHECK( device->has_fault( fault ) == missing );
        CHECK_FALSE( scrap );
        CHECK( driver );
    }
    CHECK_FALSE( host.activity );
}

TEST_CASE( "guest_cranking_binds_the_original_cell_and_charges_only_once", "[mp_job][mp_charger]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    using namespace std::chrono_literals;
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 64, 65, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const itype_id type( "hand_crank_charger" );
    guest.set_wielded_item( item( type ) );
    item_location device = guest.get_wielded_item();
    item cell( itype_id( "light_cell_rechargeable" ) );
    cell.ammo_set( itype_id( "battery" ), 9 );
    REQUIRE( device->put_in( cell, pocket_type::MAGAZINE_WELL ).success() );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    sim.set_room_work_clock( true );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const on_out_of_scope leave( [&] { sim.detach_guest( remote ); } );
    inventory_session server;
    inventory_snapshot panel;
    REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
    const auto found = std::find_if( panel.details.begin(), panel.details.end(),
    [&]( const auto &row ) { return row.sprite == type.str(); } );
    REQUIRE( found != panel.details.end() );
    REQUIRE( ( found->actions & inventory_snapshot::detail::hand_crank ) != 0 );
    panel.request( found - panel.details.begin(), "hand_crank" );
    server.next_request = {};
    REQUIRE_FALSE( server.handle( guest, here, panel.pending ).empty() );
    REQUIRE( guest.activity.id() == activity_id( "ACT_HAND_CRANK" ) );
    REQUIRE( guest.activity.targets.size() == 2 );
    CHECK( peer_activity_visible( guest.activity.id().str() ) );
    CHECK( sim.guest_activity_time( remote ) == 14400ms );
    sim.step( 100ms, {} );
    const assist_target target{ guest.realtime_entity_id(), sim.work_for( guest ).work };
    REQUIRE( sim.assist( host, target ) );
    REQUIRE( sim.guest_activity_time( remote ) == 7150ms );
    for( int i = 0; i < 142; ++i ) {
        sim.step( 50ms, {} );
    }
    REQUIRE( guest.activity );
    CHECK( device->ammo_remaining() == 9 );
    const auto bar = fp3d_hud::room_activity_status( sim, host, here );
    REQUIRE( bar );
    REQUIRE( bar->progress );
    CHECK( *bar->progress > .99f );
    bool complete = false;
    SECTION( "complete" ) {
        complete = true;
    }
    SECTION( "swap just before completion" ) {
        auto previous = guest.activity.targets.back();
        previous.remove_item();
        REQUIRE( device->put_in( cell, pocket_type::MAGAZINE_WELL ).success() );
    }
    SECTION( "cancel from the activity panel" ) {
        peer_map controls;
        REQUIRE( controls.interact( guest, R"({"sequence":1,"cancel":"ACT_HAND_CRANK"})" ) );
    }
    sim.step( 50ms, {} );
    CHECK_FALSE( guest.activity );
    CHECK_FALSE( sim.work_for( host ).helping );
    CHECK_FALSE( host.activity );
    CHECK( device->ammo_remaining() == ( complete ? 10 : 9 ) );
}

TEST_CASE( "guest_personal_activities_use_only_the_selected_kit_and_body", "[mp_job][mp_groom]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    on_out_of_scope cleanup( [] { clear_npcs(); } );
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 60, 65, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81997 ) );
    guest.name = "Stylist";
    guest.recalc_sight_limits();
    guest.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    REQUIRE( guest.wear_item( item( itype_id( "backpack" ) ), false ) );
    const int mode = GENERATE( 0, 1, 2 );
    const bool beard = mode == 1;
    const bool meditate = mode == 2;
    const trait_id style( beard ? "FACIAL_HAIR_ROYALE" : "hair_buzzcut" );
    const morale_type good( "morale_feeling_good" );
    const auto before = host.has_morale( good );
    if( meditate ) {
        guest.toggle_trait( trait_id( "SPIRITUAL" ) );
    }
    const itype_id type( meditate ? "bead_bracelet" :
                         beard ? "survivor_shavingkit" : "survivor_hairtrimmer" );
    item device( type );
    if( beard ) {
        device.ammo_set( itype_id( "soap" ), 2 );
    }
    auto kit = guest.i_add( device );
    REQUIRE( kit );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    inventory_session server;
    inventory_snapshot panel;
    REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
    const auto found = std::find_if( panel.details.begin(), panel.details.end(),
    [&]( const auto &row ) { return row.sprite == type.str(); } );
    REQUIRE( found != panel.details.end() );
    const int index = static_cast<int>( found - panel.details.begin() );
    int choice = -1;
    if( meditate ) {
        REQUIRE( ( found->actions & inventory_snapshot::detail::meditate ) != 0 );
    } else {
        REQUIRE( found->beard == beard );
        REQUIRE( server.styles.count( index ) );
        const auto &keys = server.styles.at( index ).keys;
        REQUIRE( keys.size() == found->styles.size() );
        for( size_t i = 0; i < keys.size(); ++i ) {
            if( keys[i].find( style.str() ) != std::string::npos ) {
                choice = static_cast<int>( i );
                break;
            }
        }
        REQUIRE( choice >= 0 );
    }
    const auto request = [&]( int slot ) {
        panel.request( index, meditate ? "meditate" : "groom", slot );
        server.next_request = {};
        REQUIRE_FALSE( server.handle( guest, here, panel.pending ).empty() );
    };
    SECTION( "invalid choice or lost qualification" ) {
        if( meditate ) {
            guest.toggle_trait( trait_id( "SPIRITUAL" ) );
        }
        request( 999 );
        CHECK_FALSE( guest.activity );
    }
    SECTION( "personal job" ) {
        request( choice );
        const activity_id expected( meditate ? "ACT_MEDITATE" : beard ? "ACT_SHAVE" : "ACT_HAIRCUT" );
        REQUIRE( guest.activity.id() == expected );
        CHECK( peer_activity_visible( expected.str() ) );
        REQUIRE( sim.guest_activity_time( remote ) );
        sim.step( 50ms, {} );
        REQUIRE( guest.activity.moves_left < guest.activity.moves_total );
        CHECK_FALSE( guest.has_trait( style ) );
        CHECK( guest.has_morale( good ) == 0 );
        SECTION( "replacement" ) {
            kit.remove_item();
            auto replacement = guest.i_add( device );
            REQUIRE( replacement );
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
            CHECK_FALSE( guest.has_trait( style ) );
            CHECK( guest.has_morale( good ) == 0 );
            if( beard ) {
                CHECK( replacement->ammo_remaining() == 2 );
            }
        }
        SECTION( "complete" ) {
            guest.activity.moves_left = 1;
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
            sim.step( 50ms, {} );
            if( meditate ) {
                CHECK( guest.has_morale( good ) == 5 );
            } else {
                CHECK( guest.has_trait( style ) );
            }
            if( beard ) {
                CHECK( kit->ammo_remaining() == 1 );
            }
        }
    }
    CHECK_FALSE( host.activity );
    CHECK_FALSE( host.has_trait( style ) );
    CHECK( host.has_morale( good ) == before );
}

TEST_CASE( "guest_corpse_consent_is_personal_and_specific_to_the_offer", "[mp_job][mp_corpse]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    on_out_of_scope cleanup( [] { clear_npcs(); } );
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 60, 65, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81995 ) );
    guest.name = "Worker";
    guest.recalc_sight_limits();
    guest.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto tile = guest.pos_bub( here );
    guest.set_wielded_item( item( itype_id( "knife_huge" ) ) );
    const mtype_id species( "mon_feral_human_pipe" );
    auto source = here.add_item_or_charges_ret_loc( tile, item::make_corpse( species, calendar::turn ) );
    REQUIRE( source );
    source->realtime_item_id = 51901;
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const on_out_of_scope leave( [&] { sim.detach_guest( remote ); } );
    inventory_session server;
    inventory_snapshot panel;
    REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
    const auto found = std::find_if( panel.details.begin(), panel.details.end(), []( const auto &row ) {
        return row.id == 51901;
    } );
    REQUIRE( found != panel.details.end() );
    const int slot = static_cast<int>( butcher_type::QUICK );
    REQUIRE( found->actions & ( inventory_snapshot::detail::butcher << slot ) );
    REQUIRE( ( ( found->butcher_warnings >> ( 2 * slot ) ) & 3 ) == 1 );
    CHECK( ( ( found->butcher_warnings >> ( 2 * static_cast<int>( butcher_type::DISMEMBER ) ) ) & 3 ) == 0 );
    const morale_type morale( "morale_butcher" );
    const int before = guest.has_morale( morale );
    const int host_before = host.has_morale( morale );
    const int accepted = GENERATE( 0, 1, 2, 3 );
    const bool changed = GENERATE( false, true );
    panel.request( found - panel.details.begin(), "butcher", slot, accepted );
    if( changed ) {
        source->realtime_item_id = 51902;
    }
    server.next_request = {};
    REQUIRE_FALSE( server.handle( guest, here, panel.pending ).empty() );
    if( accepted == 1 && !changed ) {
        REQUIRE( guest.activity.id().str() == "ACT_BUTCHER" );
        CHECK( guest.has_morale( morale ) < before );
        const int after = guest.has_morale( morale );
        guest.cancel_activity();
        server.next_request = {};
        server.handle( guest, here, panel.pending );
        CHECK( guest.has_morale( morale ) == after );
    } else {
        CHECK( guest.has_morale( morale ) == before );
    }
    CHECK_FALSE( guest.activity );
    CHECK_FALSE( host.activity );
    CHECK( host.has_morale( morale ) == host_before );
    CHECK( source );
}

TEST_CASE( "guest_corpse_methods_keep_one_identity_per_result", "[mp_job][mp_corpse][mp_harvest]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    on_out_of_scope cleanup( [] { clear_npcs(); } );
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 60, 65, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81995 ) );
    guest.name = "Worker";
    guest.recalc_sight_limits();
    guest.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto tile = guest.pos_bub( here );
    const butcher_type method = GENERATE( butcher_type::QUICK, butcher_type::FULL,
                                          butcher_type::BLEED, butcher_type::FIELD_DRESS, butcher_type::SKIN,
                                          butcher_type::QUARTER, butcher_type::DISMEMBER, butcher_type::DISSECT );
    const int slot = static_cast<int>( method );
    CAPTURE( slot );
    const bool dissect = method == butcher_type::DISSECT;
    guest.set_wielded_item( item( itype_id( dissect ? "scalpel" : "knife_huge" ) ) );
    guest.set_skill_level( skill_id( "survival" ), 10 );
    item carcass = item::make_corpse( mtype_id( "mon_beaver" ), calendar::turn );
    if( method == butcher_type::QUARTER ) {
        carcass.set_flag( flag_id( "FIELD_DRESS" ) );
    }
    carcass.realtime_item_id = 81995;
    auto source = here.add_item_or_charges_ret_loc( tile, carcass );
    REQUIRE( source );
    REQUIRE( source->realtime_item_id == carcass.realtime_item_id );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    inventory_session server;
    inventory_snapshot panel;
    REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
    const int flag = inventory_snapshot::detail::butcher << slot;
    const auto found = std::find_if( panel.details.begin(), panel.details.end(), [flag]( const auto &row ) {
        return row.actions & flag;
    } );
    REQUIRE( found != panel.details.end() );
    panel.request( found - panel.details.begin(), "butcher", slot );
    const auto packet = panel.pending;
    server.next_request = {};
    REQUIRE_FALSE( server.handle( guest, here, packet ).empty() );
    REQUIRE( guest.activity );
    REQUIRE( peer_activity_visible( guest.activity.id().str() ) );
    REQUIRE( sim.guest_activity_time( remote ) );
    sim.step( 50ms, {} );
    REQUIRE( guest.activity );
    SECTION( "tool unavailable at completion" ) {
        guest.set_wielded_item( item() );
        guest.activity.moves_left = 1;
        sim.step( 50ms, {} );
        CHECK_FALSE( guest.activity );
        REQUIRE( source );
        CHECK( source->realtime_item_id == carcass.realtime_item_id );
        CHECK( here.i_at( tile ).size() == 1 );
    }
    SECTION( "commit once" ) {
        guest.activity.moves_left = 1;
        sim.step( 50ms, {} );
        REQUIRE_FALSE( guest.activity );
        if( method == butcher_type::QUARTER ) {
            REQUIRE( source );
            const auto items = here.i_at( tile );
            CHECK( std::count_if( items.begin(), items.end(), []( const item &it ) {
                return it.has_flag( flag_id( "QUARTERED" ) );
            } ) == 4 );
            CHECK( std::count_if( items.begin(), items.end(), [&]( const item &it ) {
                return it.realtime_item_id == carcass.realtime_item_id;
            } ) == 1 );
        } else if( method == butcher_type::FIELD_DRESS ) {
            REQUIRE( source );
            CHECK( ( source->has_flag( flag_id( "FIELD_DRESS" ) ) ||
                     source->has_flag( flag_id( "FIELD_DRESS_FAILED" ) ) ) );
        } else if( method == butcher_type::BLEED || method == butcher_type::SKIN ) {
            REQUIRE( source );
            CHECK( source->has_flag( flag_id( method == butcher_type::BLEED ? "BLED" : "SKINNED" ) ) );
        } else {
            CHECK_FALSE( source );
        }
        const auto count = here.i_at( tile ).size();
        server.next_request = {};
        server.handle( guest, here, packet );
        sim.step( 50ms, {} );
        CHECK_FALSE( guest.activity );
        CHECK( here.i_at( tile ).size() == count );
    }
    CHECK_FALSE( host.activity );
}

TEST_CASE( "guest_corpse_work_commits_only_on_the_selected_corpse", "[mp_job][mp_corpse][mp_assist]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    on_out_of_scope cleanup( [] { clear_npcs(); } );
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 60, 65, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81995 ) );
    guest.name = "Worker";
    guest.recalc_sight_limits();
    guest.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto tile = guest.pos_bub( here );
    const bool pulp = GENERATE( false, true );
    guest.set_wielded_item( item( itype_id( "knife_huge" ) ) );
    const mtype_id species( pulp ? "mon_zombie" : "mon_rabbit" );
    const auto spawn = [&]() {
        return here.add_item_or_charges_ret_loc( tile, item::make_corpse( species, calendar::turn ) );
    };
    auto source = spawn();
    REQUIRE( source );
    const int damage = source->damage();
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    inventory_session server;
    inventory_snapshot panel;
    REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
    const int slot = static_cast<int>( butcher_type::FULL );
    const int flag = pulp ? static_cast<int>( inventory_snapshot::detail::pulp ) :
                     inventory_snapshot::detail::butcher << slot;
    const auto found = std::find_if( panel.details.begin(), panel.details.end(), [flag]( const auto &row ) {
        return row.actions & flag;
    } );
    REQUIRE( found != panel.details.end() );
    const auto request = [&]( int method ) {
        panel.request( found - panel.details.begin(), pulp ? "pulp" : "butcher", method );
        server.next_request = {};
        REQUIRE_FALSE( server.handle( guest, here, panel.pending ).empty() );
    };
    if( !pulp ) {
        SECTION( "invalid method" ) {
            request( 99 );
            CHECK_FALSE( guest.activity );
        }
    }
    SECTION( "work" ) {
        request( slot );
        const activity_id expected( pulp ? "ACT_PULP" : "ACT_BUTCHER_FULL" );
        REQUIRE( guest.activity.id() == expected );
        REQUIRE( peer_activity_visible( expected.str() ) );
        REQUIRE_FALSE( host.activity );
        if( !pulp ) {
            REQUIRE( sim.guest_activity_time( remote ) );
            REQUIRE( guest.activity.moves_total > 0 );
        }
        SECTION( "cooperation binds the job, scales only work and releases helpers" ) {
            sim.step( 10ms, {} );
            const assist_target offer{ guest.realtime_entity_id(), sim.work_for( guest ).work };
            REQUIRE( offer.work != 0 );
            CHECK_FALSE( sim.assist( host, offer ) ); // five tiles away
            CHECK_FALSE( sim.assist( guest, offer ) );
            avatar helper;
            helper.set_body();
            helper.normalize();
            helper.setID( character_id( 81996 ) );
            helper.setpos( here, tile + point::east );
            helper.recalc_sight_limits();
            const player_id third{ 3 };
            REQUIRE( sim.attach_guest( third, helper, 0 ) );
            const on_out_of_scope leave( [&] { sim.detach_guest( third ); } );
            CHECK_FALSE( sim.assist( helper, { offer.entity, offer.work + 1 } ) );
            const auto solo = sim.guest_activity_time( remote );
            REQUIRE( sim.assist( helper, offer ) );
            REQUIRE( sim.assist( helper, offer ) );
            CHECK( sim.work_for( guest ).participants == 2 );
            CHECK( sim.work_for( helper ).helping == offer.entity );
            if( solo ) {
                CHECK( sim.guest_activity_time( remote ) == *solo / 2 );
            }
            const int initial = guest.activity.moves_left;
            // 10 ms solo + 12 ms at 2x is 34 ms of base time (979 work ms).
            sim.step( 12ms, {} );
            REQUIRE( source );
            if( pulp ) {
                CHECK( source->damage() == damage );
            }
            sim.step( 1ms, {} );
            if( pulp ) {
                CHECK( source->damage() > damage );
            } else {
                CHECK( guest.activity.moves_left < initial );
            }
            REQUIRE( sim.assist( helper, offer, true ) );
            CHECK( sim.work_for( guest ).participants == 1 );
            REQUIRE( sim.assist( helper, offer ) );
            player_command move;
            move.sequence = 1;
            move.movement.x = 1;
            sim.step( 50ms, { { third, move } } );
            CHECK( sim.work_for( guest ).participants == 1 );
            CHECK_FALSE( helper.activity );
            REQUIRE( sim.assist( helper, offer ) );
            sim.detach_guest( remote );
            CHECK_FALSE( sim.work_for( helper ).helping );
            CHECK_FALSE( sim.assist( helper, offer ) );
        }
        SECTION( "a competing guest cannot start the same work" ) {
            avatar other;
            other.set_body();
            other.normalize();
            other.setID( character_id( 81996 ) );
            other.setpos( here, tile + tripoint::east );
            other.set_wielded_item( item( itype_id( "knife_huge" ) ) );
            other.recalc_sight_limits();
            REQUIRE( sim.attach_guest( player_id{ 3 }, other, 0 ) );
            const on_out_of_scope leave( [&] { sim.detach_guest( player_id{ 3 } ); } );
            inventory_session second;
            inventory_snapshot other_panel;
            REQUIRE( other_panel.read( second.handle( other, here, "open" ) ) );
            const auto it = std::find_if( other_panel.details.begin(), other_panel.details.end(),
            []( const auto &row ) { return row.sprite == "corpse"; } );
            REQUIRE( it != other_panel.details.end() );
            CHECK_FALSE( it->actions & flag );
            other_panel.request( it - other_panel.details.begin(), pulp ? "pulp" : "butcher", slot );
            second.next_request = {};
            REQUIRE_FALSE( second.handle( other, here, other_panel.pending ).empty() );
            CHECK_FALSE( other.activity );
            CHECK( guest.activity.id() == expected );
        }
        SECTION( "disconnect" ) {
            sim.step( 50ms, {} );
            sim.detach_guest( remote );
            REQUIRE( source );
            CHECK_FALSE( guest.activity );
            if( !pulp ) {
                CHECK( butcher_get_progress( *source, butcher_type::FULL ) > 0.0 );
            }
        }
        SECTION( "changed item identity" ) {
            sim.step( 50ms, {} );
            ++source->realtime_item_id;
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
            CHECK( butcher_get_progress( *source, butcher_type::FULL ) == 0.0 );
        }
        SECTION( "replaced" ) {
            source.remove_item();
            auto replacement = spawn();
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
            REQUIRE( replacement );
            CHECK( replacement->damage() == damage );
            CHECK( butcher_get_progress( *replacement, butcher_type::FULL ) == 0.0 );
        }
        SECTION( "complete" ) {
            sim.step( 50ms, {} );
            if( pulp ) {
                for( int i = 0; i < 50 && guest.activity && source && source->damage() == damage; ++i ) {
                    sim.step( 50ms, {} );
                }
                REQUIRE( source );
                CHECK( source->damage() > damage );
            } else {
                REQUIRE( sim.guest_activity_time( remote ) );
                REQUIRE( guest.activity.moves_total > guest.activity.moves_left );
                guest.activity.moves_left = 1;
                sim.step( 50ms, {} );
                CHECK_FALSE( guest.activity );
                CHECK_FALSE( source );
                const auto count = here.i_at( tile ).size();
                sim.step( 50ms, {} );
                CHECK( here.i_at( tile ).size() == count );
            }
        }
        if( !pulp ) {
            SECTION( "cancel keeps partial work" ) {
                sim.step( 50ms, {} );
                guest.cancel_activity();
                REQUIRE( source );
                CHECK( butcher_get_progress( *source, butcher_type::FULL ) > 0.0 );
            }
            SECTION( "tool loss" ) {
                sim.step( 50ms, {} );
                guest.set_wielded_item( item() );
                guest.activity.moves_left = 1;
                sim.step( 50ms, {} );
                CHECK_FALSE( guest.activity );
                CHECK( source );
            }
        }
        CHECK_FALSE( host.activity );
    }
}

TEST_CASE( "guest_folds_and_unfolds_one_authoritative_bicycle", "[mp_job][mp_garage][mp_fold]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    on_out_of_scope cleanup( [] { clear_npcs(); } );
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 60, 65, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81993 ) );
    guest.name = "Cyclist";
    guest.recalc_sight_limits();
    guest.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto tile = guest.pos_bub( here );
    const auto site = guest.pos_abs();
    const itype_id bicycle( "folded_bicycle" );
    auto source = here.add_item_or_charges_ret_loc( tile, item( bicycle ) );
    REQUIRE( source );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    inventory_session server;
    inventory_snapshot panel;
    REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
    const auto found = std::find_if( panel.details.begin(), panel.details.end(), []( const auto &row ) {
        return row.actions & inventory_snapshot::detail::unfold;
    } );
    REQUIRE( found != panel.details.end() );
    panel.request( found - panel.details.begin(), "unfold" );
    server.next_request = {};
    REQUIRE_FALSE( server.handle( guest, here, panel.pending ).empty() );
    REQUIRE( guest.activity.id() == activity_id( "ACT_VEHICLE_UNFOLD" ) );
    REQUIRE( peer_activity_visible( guest.activity.id().str() ) );
    REQUIRE( sim.guest_activity_time( remote ) );
    REQUIRE( source );
    REQUIRE_FALSE( here.veh_at( tile ) );
    SECTION( "cancel" ) {
        guest.cancel_activity();
        CHECK( source );
        CHECK( here.i_at( tile ).size() == 1 );
    }
    SECTION( "replacement" ) {
        source.remove_item();
        auto replacement = here.add_item_or_charges_ret_loc( tile, item( bicycle ) );
        guest.activity.moves_left = 1;
        sim.step( 50ms, {} );
        CHECK_FALSE( guest.activity );
        CHECK( replacement );
        CHECK_FALSE( here.veh_at( tile ) );
    }
    SECTION( "another player enters the footprint" ) {
        REQUIRE_FALSE( guest.activity.coords.empty() );
        const auto occupied = guest.activity.coords.back();
        REQUIRE( occupied != site );
        avatar other;
        other.set_body();
        other.normalize();
        other.setID( character_id( 81994 ) );
        other.setpos( here, here.get_bub( occupied ) );
        REQUIRE( sim.attach_guest( player_id{ 3 }, other, 0 ) );
        guest.activity.moves_left = 1;
        sim.step( 50ms, {} );
        sim.detach_guest( player_id{ 3 } );
        CHECK_FALSE( guest.activity );
        CHECK( source );
        CHECK_FALSE( here.veh_at( tile ) );
    }
    SECTION( "fold" ) {
        guest.activity.moves_left = 1;
        sim.step( 50ms, {} );
        REQUIRE_FALSE( guest.activity );
        REQUIRE_FALSE( source );
        REQUIRE( here.veh_at( tile ) );
        if( guest.in_vehicle ) {
            here.unboard_vehicle( tile );
        }
        REQUIRE_FALSE( guest.in_vehicle );
        auto &bike = here.veh_at( tile )->vehicle();
        REQUIRE( bike.realtime_entity_id );
        here.build_map_cache( 0, true );
        here.update_visibility_cache( 0 );
        auto query = [&]( const std::string &op, const std::string &part, bool enabled ) {
            server.next_request = {};
            const auto result = server.handle( guest, here, R"({"verb":"vehicle_jobs","request":1,"x":)" +
                                              std::to_string( site.x() ) + R"(,"y":)" +
                                              std::to_string( site.y() ) + R"(,"z":0})" );
            INFO( result );
            REQUIRE( result.find( "garage:" ) == 0 );
            const auto obj = json_loader::from_string( result.substr( 7 ) ).get_object();
            CHECK( obj.get_int( "request" ) == 1 );
            const auto revision = obj.get_member( "offer" ).get_uint64();
            const auto rows = obj.get_array( "rows" );
            int i = 0;
            for( const JsonArray row : rows ) {
                if( row.get_string( 0 ) == op && row.get_string( 1 ) == part ) {
                    REQUIRE( row[2].get_bool() == enabled );
                    return R"({"verb":"vehicle_job","request":2,"offer":)" + std::to_string( revision ) +
                           R"(,"row":)" + std::to_string( i ) + "}";
                }
                ++i;
            }
            FAIL( "Missing vehicle job" );
            return std::string();
        };
        const auto start = [&]( const std::string &message, bool expected ) {
            server.next_request = {};
            const auto result = server.handle( guest, here, message );
            REQUIRE( result.find( "garage:" ) == 0 );
            const auto obj = json_loader::from_string( result.substr( 7 ) ).get_object();
            CHECK( obj.get_int( "request" ) == 2 );
            REQUIRE( obj.get_bool( "started" ) == expected );
            CHECK_FALSE( host.activity );
        };
        const auto message = query( "f", "", true );
        SECTION( "locked before selection" ) {
            bike.is_locked = true;
            start( message, false );
            CHECK_FALSE( guest.activity );
        }
        SECTION( "confirmed" ) {
            start( message, true );
            REQUIRE( guest.activity.id() == activity_id( "ACT_VEHICLE_FOLD" ) );
            REQUIRE( peer_activity_visible( guest.activity.id().str() ) );
            REQUIRE( sim.guest_activity_time( remote ) );
            guest.activity.moves_left = 1;
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
            CHECK_FALSE( here.veh_at( tile ) );
            REQUIRE( here.i_at( tile ).size() == 1 );
            CHECK_FALSE( here.i_at( tile ).begin()->get_var( "folded_parts" ).empty() );
            start( message, false );
            CHECK_FALSE( guest.activity );
            CHECK( here.i_at( tile ).size() == 1 );
        }
    }
}

TEST_CASE( "guest_companion_skills_bind_teacher_student_and_one_clock", "[mp_job][mp_teaching]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    const bool teach = GENERATE( false, true );
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    on_out_of_scope cleanup( [] { clear_npcs(); } );
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 60, 65, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81990 ) );
    guest.name = "Learner";
    guest.recalc_sight_limits();
    guest.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    npc &person = spawn_npc( point_bub_ms( 66, 65 ), "test_talker" );
    person.set_fac( faction_id( "your_followers" ) );
    person.set_attitude( NPCATT_FOLLOW );
    person.op_of_u.owed = 9000;
    const int id = person.getID().get_value();
    const skill_id skill( "cooking" );
    Character &teacher = teach ? static_cast<Character &>( guest ) : person;
    Character &student = teach ? static_cast<Character &>( person ) : guest;
    const bool proficiency = GENERATE( false, true );
    const proficiency_id prof( "prof_knapping" );
    const proficiency_id advanced( "prof_knapping_speed" );
    teacher.add_proficiency( prof );
    teacher.add_proficiency( advanced );
    student.lose_proficiency( advanced );
    student.lose_proficiency( prof );
    const auto code = proficiency ? prof.str() : skill.str();
    teacher.set_skill_level( skill, 5 );
    teacher.set_knowledge_level( skill, 5 );
    // A generated NPC may have prior exercise and focus modifiers. Establish
    // the same trainable baseline for both directions of this clock test.
    student.get_skill_level_object( skill ) = SkillLevel();
    student.set_focus( 100 );
    CAPTURE( teach, proficiency );
    student.set_skill_level( skill, 0 );
    student.set_knowledge_level( skill, 0 );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    inventory_session server;
    inventory_snapshot panel;
    REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
    REQUIRE( panel.lessons.count( id ) );
    REQUIRE_FALSE( panel.lessons.at( id ).count( advanced.str() ) );
    REQUIRE( panel.lessons.at( id ).count( code ) );
    REQUIRE( panel.lessons.at( id ).at( code ) == teach );
    const auto request = [&]( bool direction ) {
        panel.lesson( id, code, direction );
        server.next_request = {};
        REQUIRE_FALSE( server.handle( guest, here, panel.pending ).empty() );
    };
    if( teach ) {
        SECTION( "a guest explicitly selects an additional NPC student" ) {
            npc &second = spawn_npc( point_bub_ms( 65, 66 ), "test_talker" );
            second.set_fac( faction_id( "your_followers" ) );
            second.set_attitude( NPCATT_FOLLOW );
            second.get_skill_level_object( skill ) = SkillLevel();
            second.set_focus( 100 );
            second.lose_proficiency( advanced );
            second.lose_proficiency( prof );
            const int other = second.getID().get_value();
            here.build_map_cache( 0, true );
            here.update_visibility_cache( 0 );
            panel = inventory_snapshot();
            server.next_request = {};
            REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
            REQUIRE( panel.lessons.count( other ) );
            REQUIRE( panel.lessons.at( other ).count( code ) );
            const auto enroll = [&]( int extra ) {
                panel.lesson( id, code, true, { extra } );
                server.next_request = {};
                server.handle( guest, here, panel.pending );
            };
            SECTION( "duplicate" ) {
                enroll( id );
                CHECK_FALSE( guest.activity );
            }
            SECTION( "cannot enroll the host" ) {
                enroll( host.getID().get_value() );
                CHECK_FALSE( guest.activity );
                CHECK_FALSE( host.activity );
            }
            SECTION( "one member left before the request arrived" ) {
                second.setpos( here, tripoint_bub_ms( 70, 65, 0 ) );
                enroll( other );
                CHECK_FALSE( guest.activity );
            }
            SECTION( "one common clock" ) {
                enroll( other );
                REQUIRE( guest.activity.get_str_value( 1 ) == "seminar" );
                REQUIRE( guest.activity.values.size() == 2 );
                sim.step( 50ms, {} );
                REQUIRE( guest.activity.realtime_lesson() );
                CHECK( person.activity.moves_left == guest.activity.moves_left );
                CHECK( second.activity.moves_left == guest.activity.moves_left );
                const auto progress = [&]( npc &pupil ) {
                    if( proficiency ) {
                        return std::make_pair( 0, to_turns<int>( pupil.get_proficiency_practiced_time( prof ) ) );
                    }
                    return std::make_pair( pupil.get_knowledge_level( skill ),
                                           pupil.get_skill_level_object( skill ).knowledgeExperience( true ) );
                };
                const auto before = std::make_pair( progress( person ), progress( second ) );
                SECTION( "leave before the departure checkpoint" ) {
                    sim.set_guest_active( remote, false );
                    sim.release_guest_reservations( remote );
                    CHECK_FALSE( guest.activity );
                    CHECK_FALSE( person.activity );
                    CHECK_FALSE( second.activity );
                    CHECK( person.get_attitude() == NPCATT_FOLLOW );
                    CHECK( second.get_attitude() == NPCATT_FOLLOW );
                    sim.detach_guest( remote );
                    sim.step( 50ms, {} );
                    CHECK( progress( person ) == before.first );
                    CHECK( progress( second ) == before.second );
                }
                SECTION( "both students receive credit exactly once" ) {
                    guest.activity.moves_left = person.activity.moves_left = second.activity.moves_left = 1;
                    sim.step( 50ms, {} );
                    REQUIRE_FALSE( guest.activity );
                    const auto awarded = std::make_pair( progress( person ), progress( second ) );
                    CHECK( awarded.first > before.first );
                    CHECK( awarded.second > before.second );
                    sim.step( 50ms, {} );
                    CHECK( progress( person ) == awarded.first );
                    CHECK( progress( second ) == awarded.second );
                }
            }
            CHECK_FALSE( person.activity.realtime_lesson() );
            CHECK_FALSE( second.activity.realtime_lesson() );
        }
    }
    SECTION( "direction must match" ) {
        request( !teach );
        CHECK_FALSE( guest.activity );
        CHECK_FALSE( person.activity );
    }
    SECTION( "teacher moved out of reach" ) {
        person.setpos( here, tripoint_bub_ms( 70, 65, 0 ) );
        request( teach );
        CHECK_FALSE( guest.activity );
        CHECK_FALSE( person.activity );
    }
    SECTION( "short lesson follows the two-second room clock for both participants" ) {
        sim.set_room_work_clock( true );
        request( teach );
        REQUIRE( guest.activity.realtime_lesson() );
        teacher.activity.moves_left = student.activity.moves_left = 100;
        REQUIRE( sim.guest_activity_time( remote ) == 2s );
        for( int i = 1; i < 40; ++i ) {
            sim.step( 50ms, {} );
            REQUIRE( guest.activity.realtime_lesson() );
            CHECK( teacher.activity.moves_left == student.activity.moves_left );
            CHECK( sim.guest_activity_time( remote ) == ( 40 - i ) * 50ms );
        }
        sim.step( 50ms, {} );
        CHECK_FALSE( guest.activity.realtime_lesson() );
        CHECK_FALSE( person.activity.realtime_lesson() );
    }
    SECTION( "synchronized lesson" ) {
        request( teach );
        REQUIRE( teacher.activity.id() == activity_id( "ACT_TRAIN_TEACHER" ) );
        REQUIRE( student.activity.id() == activity_id( "ACT_TRAIN" ) );
        const auto duration = sim.guest_activity_time( remote );
        REQUIRE( duration );
        sim.step( 50ms, {} );
        REQUIRE( teacher.activity.realtime_lesson() );
        REQUIRE( student.activity.realtime_lesson() );
        CHECK( teacher.activity.moves_left == student.activity.moves_left );
        CHECK( teacher.activity.position == student.activity.position );
        REQUIRE( sim.guest_activity_time( remote ) );
        CHECK( *sim.guest_activity_time( remote ) < *duration );
        const auto xp = [&] {
            if( proficiency ) {
                return std::make_pair( 0, to_turns<int>( student.get_proficiency_practiced_time( prof ) ) );
            }
            return std::make_pair( student.get_knowledge_level( skill ),
                                   student.get_skill_level_object( skill ).knowledgeExperience( true ) );
        };
        const auto before = xp();
        bool complete = false;
        SECTION( "cancelling one class leaves a parallel class on the same subject running" ) {
            npc &mentor = spawn_npc( point_bub_ms( 61, 63 ), "test_talker" );
            npc &pupil = spawn_npc( point_bub_ms( 62, 63 ), "test_talker" );
            for( npc *member : { &mentor, &pupil } ) {
                member->set_fac( faction_id( "your_followers" ) );
                member->set_attitude( NPCATT_FOLLOW );
            }
            talk_function::teach_domain subject;
            if( proficiency ) {
                mentor.add_proficiency( prof );
                pupil.lose_proficiency( prof );
                subject.prof = prof;
            } else {
                mentor.set_skill_level( skill, 5 );
                mentor.set_knowledge_level( skill, 5 );
                pupil.get_skill_level_object( skill ) = SkillLevel();
                subject.skill = skill;
            }
            std::vector<Character *> students{ &pupil };
            talk_function::start_training_gen( mentor, students, subject );
            REQUIRE( mentor.activity.realtime_lesson() );
            REQUIRE( pupil.activity.realtime_lesson() );
            const int remaining = mentor.activity.moves_left;
            guest.cancel_activity();
            CHECK_FALSE( person.activity );
            REQUIRE( mentor.activity.realtime_lesson() );
            REQUIRE( pupil.activity.realtime_lesson() );
            sim.step( 50ms, {} );
            REQUIRE( mentor.activity.realtime_lesson() );
            REQUIRE( pupil.activity.realtime_lesson() );
            CHECK( mentor.activity.moves_left < remaining );
            CHECK( pupil.activity.moves_left == mentor.activity.moves_left );
        }
        SECTION( "interruption" ) {
            guest.cancel_activity();
            CHECK_FALSE( person.activity.realtime_lesson() );
            CHECK( person.get_attitude() == NPCATT_FOLLOW );
        }
        SECTION( "disconnect" ) {
            sim.detach_guest( remote );
            CHECK_FALSE( person.activity.realtime_lesson() );
            CHECK( person.get_attitude() == NPCATT_FOLLOW );
            sim.step( 50ms, {} );
            CHECK_FALSE( person.activity.realtime_lesson() );
            CHECK( xp() == before );
        }
        SECTION( "complete" ) {
            teacher.activity.moves_left = student.activity.moves_left = 1;
            complete = true;
        }
        const size_t messages = Messages::size();
        sim.step( 50ms, {} );
        if( complete ) {
            CHECK( xp() > before );
            CHECK( Messages::size() == messages );
            const auto awarded = xp();
            sim.step( 50ms, {} );
            CHECK( xp() == awarded );
        } else {
            CHECK( xp() == before );
        }
        CHECK_FALSE( guest.activity.realtime_lesson() );
        CHECK_FALSE( person.activity.realtime_lesson() );
    }
    CHECK_FALSE( host.activity );
    CHECK( person.op_of_u.owed == 9000 );
}

TEST_CASE( "guest_furniture_moves_use_the_grabbing_player", "[mp_job][mp_furniture]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    const tripoint_bub_ms tile( 65, 65, 0 );
    const auto chair = tile + tripoint::east;
    const auto beyond = chair + tripoint::east;
    const auto host_tile = tile + tripoint_rel_ms( -5, 0, 0 );
    host.setpos( here, host_tile );
    const furn_str_id wooden( "f_chair" );
    here.furn_set( chair, wooden );
    here.furn_set( host_tile + tripoint::east, wooden );
    host.grab( object_type::FURNITURE, tripoint_rel_ms::east );
    on_out_of_scope cleanup( [&] { host.grab( object_type::NONE ); } );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81989 ) );
    guest.setpos( here, tile );
    guest.set_realtime_tile_position( .5, .5 );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    auto grab = [&] {
        peer_map controls;
        controls.version = 1;
        const auto pos = here.get_abs( chair );
        auto &cell = controls.cells[{ pos.x(), pos.y() }];
        cell.first = here.ter( chair ).id().str();
        cell.second = wooden.str();
        return controls.interact( guest, R"({"sequence":1,"version":1,"grab":true,"token":0,"x":)" +
                                  std::to_string( pos.x() ) + R"(,"y":)" + std::to_string( pos.y() ) + "}" );
    };
    REQUIRE( grab() );
    REQUIRE( guest.get_grab_type() == object_type::FURNITURE );
    player_command cmd;
    const auto send = [&]( int x, int y, bool cancel = false ) {
        ++cmd.sequence;
        cmd.movement.x = x;
        cmd.movement.y = y;
        cmd.combat.cancel_pressed = cancel;
        sim.step( 50ms, { { remote, cmd } } );
    };
    const auto begin = [&]( int x, int y ) {
        send( x, y );
        REQUIRE( guest.activity.id() == activity_id( "ACT_FURNITURE_MOVE" ) );
        REQUIRE( sim.guest_activity_time( remote ) );
    };
    const auto finish = [&] {
        for( int i = 0; i < 45 && guest.activity; ++i ) {
            const auto before = sim.snapshot( remote, {} ).entities.at( sim.player_input( remote )->entity ).position;
            send( 0, 0 );
            const auto after = sim.snapshot( remote, {} ).entities.at( sim.player_input( remote )->entity ).position;
            CHECK( std::hypot( after.x - before.x, after.y - before.y ) <= .500001 );
        }
        CHECK_FALSE( guest.activity );
    };
    SECTION( "release" ) {
        REQUIRE( grab() );
        CHECK( guest.get_grab_type() == object_type::NONE );
    }
    SECTION( "cancel" ) {
        begin( 1, 0 );
        send( 0, 0, true );
        CHECK_FALSE( guest.activity );
        CHECK( guest.get_grab_type() == object_type::NONE );
    }
    SECTION( "push" ) {
        begin( 1, 0 );
        finish();
        CHECK( here.furn( beyond ) == wooden.id() );
        CHECK( guest.pos_bub( here ) == chair );
    }
    SECTION( "pull" ) {
        begin( -1, 0 );
        finish();
        CHECK( here.furn( tile ) == wooden.id() );
        CHECK( guest.pos_bub( here ) == tile + tripoint::west );
    }
    SECTION( "shift" ) {
        begin( 0, -1 );
        finish();
        CHECK( here.furn( chair + tripoint::north ) == wooden.id() );
        CHECK( guest.pos_bub( here ) == tile );
    }
    SECTION( "disappears" ) {
        begin( 1, 0 );
        here.furn_set( chair, furn_str_id::NULL_ID() );
        finish();
        CHECK_FALSE( here.has_furn( beyond ) );
        CHECK( guest.get_grab_type() == object_type::NONE );
    }
    const bool blocked_by_host = GENERATE( false, true );
    CAPTURE( blocked_by_host );
    if( blocked_by_host ) {
        begin( 1, 0 );
        host.setpos( here, beyond );
        host.set_realtime_tile_position( .5, .5 );
        finish();
        CHECK_FALSE( here.has_furn( beyond ) );
        CHECK( here.furn( chair ) == wooden.id() );
        return;
    }
    SECTION( "disconnect" ) {
        begin( 1, 0 );
        sim.detach_guest( remote );
        CHECK_FALSE( guest.activity );
        CHECK( guest.get_grab_type() == object_type::NONE );
    }
    CHECK( host.get_grab_type() == object_type::FURNITURE );
    CHECK( here.furn( host_tile + tripoint::east ) == wooden.id() );
}

TEST_CASE( "guest_vehicle_supplies_bind_the_offered_tank_and_tool", "[mp_job][mp_liquid][mp_tank]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    restore_on_out_of_scope reset_weather( get_weather().forced_temperature );
    on_out_of_scope clear_temperature( [] { get_weather().clear_temp_cache(); } );
    get_weather().forced_temperature = 22_C;
    get_weather().clear_temp_cache();
    auto &here = get_map();
    auto &host = get_avatar();
    const tripoint_bub_ms site( 65, 65, 0 );
    host.setpos( here, site + tripoint::west );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81991 ) );
    guest.setpos( here, site );
    guest.recalc_sight_limits();
    guest.set_wielded_item( item( itype_id( "jug_plastic" ) ) );
    auto jug = guest.get_wielded_item();
    jug->realtime_item_id = 10103251;
    const bool faucet = GENERATE( true, false );
    CAPTURE( faucet );
    const auto tile = site + tripoint::east;
    auto *car = here.add_vehicle( vproto_id( "none" ), tile, 0_degrees, 0, 0, false );
    REQUIRE( car );
    const on_out_of_scope cleanup( [&] { here.destroy_vehicle( car ); } );
    REQUIRE( car->install_part( here, point_rel_ms::zero, vpart_id( "frame" ) ) >= 0 );
    int tap = -1;
    item_location hose;
    if( faucet ) {
        tap = car->install_part( here, point_rel_ms::zero, vpart_id( "water_faucet" ) );
        REQUIRE( tap >= 0 );
    } else {
        REQUIRE( guest.wear_item( item( itype_id( "backpack" ) ), false ) );
        hose = guest.i_add( item( itype_id( "hose" ) ) );
        REQUIRE( hose );
        REQUIRE( hose.has_parent() );
        hose->realtime_item_id = 10103253;
        hose.parent_item()->realtime_item_id = 10103254;
    }
    const itype_id water( "water_clean" );
    const auto install_tank = [&]( const point_rel_ms &mount, int count ) {
        REQUIRE( car->install_part( here, mount, vpart_id( "frame" ) ) >= 0 );
        const int part = car->install_part( here, mount, vpart_id( "tank_test" ) );
        REQUIRE( part >= 0 );
        REQUIRE( car->part( part ).ammo_set( water, count ) == count );
        return part;
    };
    const int reserve = install_tank( point_rel_ms( 1, 0 ), 1 );
    const int tank = install_tank( point_rel_ms( 2, 0 ), 8 );
    car->part_base( tank )->realtime_item_id = 10103258;
    car->part_base( tank )->only_item().realtime_item_id = 10103259;
    car->is_locked = false;
    car->refresh();
    here.rebuild_vehicle_level_caches();
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    sim.set_room_work_clock( true );
    player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const on_out_of_scope leave( [&] { sim.detach_guest( remote ); } );
    inventory_session server;
    inventory_snapshot panel;
    const auto src = here.get_abs( tile );
    const auto browse = string_format( R"({"verb":"browse","x":%d,"y":%d,"z":%d})",
                                       src.x(), src.y(), src.z() );
    REQUIRE( panel.read( server.handle( guest, here, faucet ? browse : "open" ) ) );
    const auto row = std::find_if( panel.details.begin(), panel.details.end(), [&]( const auto &entry ) {
        return entry.id == jug->realtime_item_id;
    } );
    REQUIRE( row != panel.details.end() );
    REQUIRE( row->tank_supply );
    REQUIRE( row->supplies.size() == 2 );
    CHECK( row->supplies[0].second.amount == 1 );
    CHECK( row->supplies[1].second.amount == 8 );
    const auto submit = [&]( int amount, int slot = 1 ) {
        panel.request( row - panel.details.begin(), "draw_tank", slot, amount );
        REQUIRE_FALSE( panel.pending.empty() );
        server.next_request = {};
        server.handle( guest, here, panel.pending );
    };
    const auto advance = [&]( int count ) {
        for( int i = 0; i < count; ++i ) {
            sim.step( 50ms, {} );
        }
    };
    SECTION( "reject a missing row" ) {
        submit( 3, 2 );
        CHECK_FALSE( guest.activity );
    }
    SECTION( "reject more than the selected tank holds" ) {
        submit( 2, 0 );
        CHECK_FALSE( guest.activity );
    }
    SECTION( "vehicle locked since opening" ) {
        car->is_locked = true;
        submit( 3 );
        CHECK_FALSE( guest.activity );
    }
    SECTION( "another user drained the chosen source before confirming" ) {
        REQUIRE( car->drain( here, tank, 7 ) == 7 );
        submit( 3 );
        CHECK_FALSE( guest.activity );
        CHECK( jug->empty() );
    }
    SECTION( "fractional work survives disconnect only for the original job" ) {
        submit( 3 );
        advance( 9 );
        auto work = sim.guest_work( remote );
        REQUIRE( work.assignment != 0 );
        CHECK( work.age_ms == 450 );
        CHECK( work.paid_ms == 450 );
        CHECK( work.credit == 45000 );
        sim.detach_guest( remote );
        advance( 60 );
        remote = player_id{ 3 };
        SECTION( "offline time earns nothing" ) {
            REQUIRE( sim.attach_guest( remote, guest, 0, false, {}, &work ) );
            REQUIRE( sim.guest_activity_time( remote ) == 1550ms );
            CHECK( guest.activity.realtime_work_id != work.assignment );
            REQUIRE( sim.liquid_progress( guest ) );
            CHECK( *sim.liquid_progress( guest ) == Approx( 0.225 ) );
            advance( 10 );
            CHECK( jug->empty() );
            advance( 1 );
            REQUIRE_FALSE( jug->empty() );
            CHECK( jug->only_item().charges == 2 );
            advance( 19 );
            REQUIRE( guest.activity );
            advance( 1 );
            CHECK_FALSE( guest.activity );
            CHECK( jug->only_item().charges == 3 );
        }
        SECTION( "stale or invalid checkpoint" ) {
            const int variant = GENERATE( 0, 1, 2, 3, 4, 5 );
            CAPTURE( variant );
            switch( variant ) {
                case 0: ++work.assignment; break;
                case 1: ++work.character; break;
                case 2: --work.moves_left; break;
                case 3: work.age_ms = 2001; break;
                case 4: work.credit = 100000; break;
                case 5: work.partial_ms = -1; break;
            }
            REQUIRE( sim.attach_guest( remote, guest, 0, false, {}, &work ) );
            advance( 1 );
            CHECK( sim.guest_activity_time( remote ) == 1950ms );
            advance( 10 );
            CHECK( jug->empty() );
        }
    }
    SECTION( "a partial pour" ) {
        submit( 3 );
        REQUIRE( guest.activity.id() == activity_id( "ACT_FILL_LIQUID" ) );
        REQUIRE( sim.guest_activity_time( remote ) == 2s );
        advance( 20 );
        REQUIRE( guest.activity );
        REQUIRE( car->part( tank ).ammo_remaining() == 6 );
        REQUIRE( jug->num_item_stacks() == 1 );
        REQUIRE( jug->only_item().charges == 2 );
        CHECK( jug->only_item().realtime_item_id != 10103259 );
        SECTION( "the same type of tool was substituted or the tap was disabled" ) {
            if( faucet ) {
                car->set_hp( car->part( tap ), 0, true );
            } else {
                hose.remove_item();
                REQUIRE( guest.i_add( item( itype_id( "hose" ) ) ) );
            }
            advance( 21 );
            CHECK_FALSE( guest.activity );
            CHECK( jug->only_item().charges == 2 );
            CHECK( car->part( tank ).ammo_remaining() == 6 );
        }
        SECTION( "identical refill is a different stack" ) {
            REQUIRE( car->drain( here, tank, 6 ) == 6 );
            REQUIRE( car->part( tank ).ammo_set( water, 6 ) == 6 );
            advance( 21 );
            CHECK_FALSE( guest.activity );
            CHECK( jug->only_item().charges == 2 );
            CHECK( car->part( tank ).ammo_remaining() == 6 );
        }
        SECTION( "another user emptied this tank" ) {
            REQUIRE( car->drain( here, tank, 6 ) == 6 );
            advance( 21 );
            CHECK_FALSE( guest.activity );
            CHECK( jug->only_item().charges == 2 );
        }
        SECTION( "resume the last unit after a connection change" ) {
            const auto work = sim.guest_work( remote );
            REQUIRE( sim.guest_activity_time( remote ) == 1s );
            std::ostringstream saved;
            JsonOut out( saved );
            guest.activity.serialize( out );
            sim.detach_guest( remote );
            guest.activity = player_activity();
            advance( 1 );
            guest.activity.deserialize( json_loader::from_string( saved.str() ).get_object() );
            remote = player_id{ 3 };
            REQUIRE( sim.attach_guest( remote, guest, 0, false, {}, &work ) );
            REQUIRE( sim.guest_activity_time( remote ) == 1s );
            advance( 19 );
            REQUIRE( guest.activity );
            CHECK( jug->only_item().charges == 2 );
            advance( 1 );
            CHECK_FALSE( guest.activity );
            CHECK( jug->only_item().charges == 3 );
            CHECK( car->part( tank ).ammo_remaining() == 5 );
            server.next_request = {};
            server.handle( guest, here, panel.pending );
            CHECK_FALSE( guest.activity );
            CHECK( car->part( tank ).ammo_remaining() == 5 );
        }
    }
    SECTION( "vehicle begins to move before accepting" ) {
        car->velocity = 100;
        submit( 3 );
        car->velocity = 0;
        CHECK_FALSE( guest.activity );
    }
    SECTION( "two guests cannot overdraw the same stock" ) {
        avatar other;
        other.set_body();
        other.normalize();
        other.setID( character_id( 81992 ) );
        other.setpos( here, site + tripoint::north );
        other.recalc_sight_limits();
        other.set_wielded_item( item( itype_id( "jug_plastic" ) ) );
        auto second = other.get_wielded_item();
        second->realtime_item_id = 10103252;
        if( !faucet ) {
            REQUIRE( other.wear_item( item( itype_id( "backpack" ) ), false ) );
            auto other_hose = other.i_add( item( itype_id( "hose" ) ) );
            REQUIRE( other_hose );
            other_hose->realtime_item_id = 10103255;
        }
        const player_id another{ 4 };
        REQUIRE( sim.attach_guest( another, other, 0 ) );
        const on_out_of_scope detach( [&] { sim.detach_guest( another ); } );
        inventory_session another_server;
        inventory_snapshot another_panel;
        REQUIRE( another_panel.read( another_server.handle( other, here, "open" ) ) );
        const auto found = std::find_if( another_panel.details.begin(), another_panel.details.end(),
        [&]( const auto &entry ) { return entry.id == second->realtime_item_id; } );
        REQUIRE( found != another_panel.details.end() );
        REQUIRE( found->supplies.size() == 2 );
        another_panel.request( found - another_panel.details.begin(), "draw_tank", 1, 0 );
        submit( 0 );
        another_server.next_request = {};
        another_server.handle( other, here, another_panel.pending );
        REQUIRE( guest.activity );
        REQUIRE( other.activity );
        advance( 100 );
        CHECK_FALSE( guest.activity );
        CHECK_FALSE( other.activity );
        REQUIRE( jug->num_item_stacks() == 1 );
        REQUIRE( second->num_item_stacks() == 1 );
        CHECK( jug->only_item().charges + second->only_item().charges == 8 );
        CHECK( car->part( tank ).ammo_remaining() == 0 );
    }
    SECTION( "zero selects the offered maximum" ) {
        submit( 0 );
        REQUIRE( guest.activity );
        advance( 100 );
        CHECK_FALSE( guest.activity );
        REQUIRE( jug->num_item_stacks() == 1 );
        CHECK( jug->only_item().charges == 8 );
        CHECK( car->part( tank ).ammo_remaining() == 0 );
    }
    CHECK( car->part( reserve ).ammo_remaining() == 1 );
    CHECK_FALSE( host.activity );
}

TEST_CASE( "guest_refills_the_selected_parked_vehicle_tank", "[mp_job][mp_liquid][mp_tank]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    restore_on_out_of_scope reset_weather( get_weather().forced_temperature );
    on_out_of_scope clear_temperature( [] { get_weather().clear_temp_cache(); } );
    get_weather().forced_temperature = 22_C;
    get_weather().clear_temp_cache();
    auto &here = get_map();
    auto &host = get_avatar();
    const tripoint_bub_ms site( 65, 65, 0 );
    host.setpos( here, site + tripoint::west );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81993 ) );
    guest.setpos( here, site );
    guest.recalc_sight_limits();
    const itype_id drink( GENERATE( "water_clean", "apple_cider" ) );
    CAPTURE( drink.str() );
    item jug( itype_id( "jug_plastic" ) );
    REQUIRE( jug.put_in( item( drink, calendar::turn, 8 ), pocket_type::CONTAINER ).success() );
    guest.set_wielded_item( jug );
    guest.get_wielded_item()->realtime_item_id = 10103256;
    auto source = pour_source( guest.get_wielded_item() );
    REQUIRE( source );
    source->realtime_item_id = 10103257;
    auto *car = here.add_vehicle( vproto_id( "none" ), site + tripoint::east, 0_degrees, 0, 0, false );
    REQUIRE( car );
    const on_out_of_scope cleanup( [&] { here.destroy_vehicle( car ); } );
    REQUIRE( car->install_part( here, point_rel_ms::zero, vpart_id( "frame" ) ) >= 0 );
    const int tank = car->install_part( here, point_rel_ms::zero, vpart_id( "tank_test" ) );
    REQUIRE( tank >= 0 );
    car->is_locked = false;
    here.rebuild_vehicle_level_caches();
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    sim.set_room_work_clock( true );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const on_out_of_scope leave( [&] { sim.detach_guest( remote ); } );
    inventory_session server;
    inventory_snapshot panel;
    REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
    const auto row = std::find_if( panel.details.begin(), panel.details.end(), [&]( const auto &entry ) {
        return entry.id == source->realtime_item_id;
    } );
    REQUIRE( row != panel.details.end() );
    REQUIRE( row->fill_targets.size() == 1 );
    const int index = static_cast<int>( row - panel.details.begin() );
    REQUIRE( server.pours.at( index ).front().fixed_tank );
    panel.request( index, "pour", 0, 3 );
    const auto submit = [&] {
        server.next_request = {};
        server.handle( guest, here, panel.pending );
    };
    SECTION( "contents changed before confirmation" ) {
        REQUIRE( car->part( tank ).ammo_set( itype_id( "water" ), 1 ) == 1 );
        submit();
        CHECK_FALSE( guest.activity );
        CHECK( source->charges == 8 );
        CHECK( car->part( tank ).ammo_remaining() == 1 );
    }
    SECTION( "quantity is debited only once" ) {
        submit();
        REQUIRE( is_container_pour( guest.activity ) );
        for( int i = 0; i < 41; ++i ) {
            sim.step( 50ms, {} );
        }
        CHECK_FALSE( guest.activity );
        REQUIRE( source );
        CHECK( source->charges == 5 );
        CHECK( car->part( tank ).ammo_remaining() == 3 );
        submit();
        CHECK_FALSE( guest.activity );
        CHECK( source->charges == 5 );
        CHECK( car->part( tank ).ammo_remaining() == 3 );
    }
    CHECK_FALSE( host.activity );
}

TEST_CASE( "guest_measured_pours_bind_both_original_stacks", "[mp_job][mp_liquid]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    // Exercise liquid transfers independently of the generated world's weather.
    restore_on_out_of_scope reset_weather( get_weather().forced_temperature );
    get_weather().forced_temperature = units::from_celsius( 22 );
    auto &here = get_map();
    auto &host = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    const auto tile = origin + point::east;
    host.setpos( here, origin + point::west );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81989 ) );
    guest.setpos( here, origin );
    guest.recalc_sight_limits();
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    sim.set_room_work_clock( true );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const on_out_of_scope leave( [&] { sim.detach_guest( remote ); } );
    const itype_id jug( "jug_plastic" );
    const itype_id water( "water_clean" );
    const auto filled = [&]( int count ) {
        item it( jug );
        item sample( water, calendar::turn, count );
        sample.set_item_temperature( units::from_celsius( 22 ) );
        REQUIRE( it.put_in( sample, pocket_type::CONTAINER ).success() );
        return it;
    };
    guest.set_wielded_item( filled( 8 ) );
    const auto bottle = guest.get_wielded_item();
    auto source = pour_source( bottle );
    REQUIRE( source );
    auto dest = here.add_item_or_charges_ret_loc( tile, filled( 1 ) );
    auto existing = pour_source( dest );
    REQUIRE( existing );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    inventory_session server;
    inventory_snapshot panel;
    REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
    const bool by_bottle = GENERATE( true, false );
    const auto selected = by_bottle ? bottle : source;
    const auto found = std::find_if( panel.details.begin(), panel.details.end(), [&]( const auto &row ) {
        return row.id == selected->realtime_item_id;
    } );
    REQUIRE( found != panel.details.end() );
    const int index = static_cast<int>( found - panel.details.begin() );
    REQUIRE( found->fill_targets.size() == 1 );
    CHECK( found->fill_targets.front().second.available == 8 );
    const auto submit = [&]( int count ) {
        panel.request( index, "pour", 0, count );
        server.next_request = {};
        server.handle( guest, here, panel.pending );
    };
    SECTION( "outside the offered range" ) {
        submit( GENERATE( -1, 9 ) );
        CHECK_FALSE( guest.activity );
        CHECK( source->charges == 8 );
        CHECK( existing->charges == 1 );
    }
    SECTION( "identical replacement before clicking" ) {
        dest.remove_item();
        auto replacement = here.add_item_or_charges_ret_loc( tile, filled( 1 ) );
        submit( 3 );
        CHECK_FALSE( guest.activity );
        CHECK( source->charges == 8 );
        CHECK( pour_source( replacement )->charges == 1 );
    }
    SECTION( "measured transfer" ) {
        submit( 3 );
        REQUIRE( is_container_pour( guest.activity ) );
        REQUIRE( sim.guest_activity_time( remote ) == 2s );
        for( int i = 0; i < 20; ++i ) {
            sim.step( 50ms, {} );
        }
        REQUIRE( guest.activity );
        REQUIRE( source );
        REQUIRE( existing );
        CHECK( source->charges == 6 );
        CHECK( existing->charges == 3 );
        SECTION( "another user removed the destination" ) {
            dest.remove_item();
            auto replacement = here.add_item_or_charges_ret_loc( tile, filled( 3 ) );
            for( int i = 0; i < 22; ++i ) {
                sim.step( 50ms, {} );
            }
            CHECK_FALSE( guest.activity );
            CHECK( source->charges == 6 );
            CHECK( pour_source( replacement )->charges == 3 );
        }
        SECTION( "finish only the requested amount and reject replay" ) {
            for( int i = 0; i < 20; ++i ) {
                sim.step( 50ms, {} );
            }
            REQUIRE_FALSE( guest.activity );
            server.next_request = {};
            server.handle( guest, here, panel.pending );
            CHECK_FALSE( guest.activity );
            CHECK( source->charges == 5 );
            CHECK( existing->charges == 4 );
        }
    }
    CHECK_FALSE( host.activity );
}

TEST_CASE( "guest_keg_binds_fixture_stack_and_destination", "[mp_job][mp_liquid][mp_keg]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    restore_on_out_of_scope reset_weather( get_weather().forced_temperature );
    on_out_of_scope clear_temperature( [] { get_weather().clear_temp_cache(); } );
    get_weather().forced_temperature = 22_C;
    get_weather().clear_temp_cache();
    auto &here = get_map();
    auto &host = get_avatar();
    const tripoint_bub_ms tile( 65, 65, 0 );
    const auto origin = tile + tripoint::west;
    host.setpos( here, tile + tripoint::north );
    here.furn_set( tile, furn_str_id( "f_wood_keg" ) );
    const itype_id water( "water_clean" );
    auto stock = [&]( int amount ) {
        here.i_clear( tile );
        item supply( water, calendar::turn, amount );
        supply.set_item_temperature( units::from_kelvin( 295 ) );
        here.add_item( tile, supply );
        REQUIRE( here.i_at( tile ).size() == 1 );
    };
    auto equip = [&]( avatar &body, int id, const tripoint_bub_ms &pos ) {
        body.set_body();
        body.normalize();
        body.setID( character_id( id ) );
        body.setpos( here, pos );
        body.recalc_sight_limits();
        body.set_wielded_item( item( itype_id( "jug_plastic" ) ) );
        body.get_wielded_item()->realtime_item_id = 10100000 + id;
    };
    avatar guest;
    equip( guest, 82165, origin );
    auto jug = guest.get_wielded_item();
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    sim.set_room_work_clock( true );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const on_out_of_scope leave( [&] { sim.detach_guest( remote ); } );
    inventory_session server;
    inventory_snapshot panel;
    const auto src = here.get_abs( tile );
    const auto browse = string_format( R"({"verb":"browse","x":%d,"y":%d,"z":%d})",
                                       src.x(), src.y(), src.z() );
    const auto row_for = []( const inventory_snapshot &snapshot, std::uint64_t id ) {
        auto row = std::find_if( snapshot.details.begin(), snapshot.details.end(), [&]( const auto &entry ) {
            return entry.id == id;
        } );
        REQUIRE( row != snapshot.details.end() );
        return static_cast<size_t>( row - snapshot.details.begin() );
    };
    const auto submit = [&]() {
        REQUIRE_FALSE( panel.pending.empty() );
        server.next_request = {};
        server.handle( guest, here, panel.pending );
    };
    const auto step = [&]( int count ) {
        for( int i = 0; i < count; ++i ) {
            sim.step( 50ms, {} );
        }
    };
    SECTION( "dispense or drink only from the selected stock" ) {
        stock( 8 );
        REQUIRE( panel.read( server.handle( guest, here, browse ) ) );
        CHECK_FALSE( panel.keg_contents.empty() );
        REQUIRE( panel.keg_drinkable );
        const auto row = row_for( panel, jug->realtime_item_id );
        REQUIRE( panel.details[row].supplies.size() == 1 );
        CHECK( panel.details[row].supplies.front().second.amount == 8 );
        SECTION( "refresh stock while inspecting the keg" ) {
            std::set<size_t> selected{ row };
            auto shown = std::move( panel.view );
            const auto update = [&] {
                server.next_items = {};
                const auto delta = server.handle( guest, here, "items:" + std::to_string( panel.item_revision ) );
                REQUIRE( panel.read_items( delta ) );
                REQUIRE( panel.apply_items( shown, selected ) );
                REQUIRE( selected.size() == 1 );
            };
            here.i_clear( tile );
            update();
            CHECK( panel.keg_empty );
            CHECK( panel.keg_contents.empty() );
            CHECK_FALSE( panel.keg_drinkable );
            CHECK( panel.details[*selected.begin()].supplies.empty() );
            panel.drink_from_keg();
            CHECK( panel.pending.empty() );
            stock( 3 );
            update();
            CHECK_FALSE( panel.keg_empty );
            CHECK( panel.keg_drinkable );
            REQUIRE( panel.details[*selected.begin()].supplies.size() == 1 );
            CHECK( panel.details[*selected.begin()].supplies.front().second.amount == 3 );
            here.i_clear( tile );
            here.furn_set( tile, furn_str_id( "f_null" ) );
            update();
            CHECK_FALSE( panel.keg_empty );
            CHECK( panel.keg_contents.empty() );
            CHECK_FALSE( panel.keg_drinkable );
        }
        SECTION( "same type and amount replaced while browsing" ) {
            stock( 8 );
            panel.request( row, "draw_supply", 0, 2 );
            submit();
            CHECK_FALSE( guest.activity );
            CHECK( jug->empty() );
        }
        SECTION( "no silent switch to a new fixture" ) {
            panel.request( row, "draw_supply", 0, 3 );
            submit();
            REQUIRE( guest.activity );
            step( 20 );
            REQUIRE_FALSE( jug->empty() );
            CHECK( jug->only_item().charges == 2 );
            here.furn_set( tile, furn_str_id( "f_null" ) );
            here.furn_set( tile, furn_str_id( "f_wood_keg" ) );
            step( 20 );
            CHECK_FALSE( guest.activity );
            CHECK( jug->only_item().charges == 2 );
            CHECK( here.i_at( tile ).only_item().charges == 6 );
        }
        SECTION( "competing guests cannot overdraw or duplicate stock" ) {
            avatar other;
            equip( other, 82166, tile + tripoint::south );
            REQUIRE( sim.attach_guest( player_id{ 3 }, other, 0 ) );
            const on_out_of_scope leave_other( [&] { sim.detach_guest( player_id{ 3 } ); } );
            inventory_session second;
            inventory_snapshot copy;
            REQUIRE( copy.read( second.handle( other, here, browse ) ) );
            auto other_jug = other.get_wielded_item();
            copy.request( row_for( copy, other_jug->realtime_item_id ), "draw_supply", 0, 0 );
            panel.request( row, "draw_supply", 0, 0 );
            submit();
            second.next_request = {};
            second.handle( other, here, copy.pending );
            REQUIRE( guest.activity );
            REQUIRE( other.activity );
            step( 50 );
            CHECK_FALSE( guest.activity );
            CHECK_FALSE( other.activity );
            REQUIRE( here.i_at( tile ).empty() );
            REQUIRE_FALSE( jug->empty() );
            REQUIRE_FALSE( other_jug->empty() );
            CHECK( jug->only_item().charges + other_jug->only_item().charges == 8 );
            submit();
            CHECK_FALSE( guest.activity );
        }
        SECTION( "one drink is charged only at completion" ) {
            panel.drink_from_keg();
            submit();
            REQUIRE( guest.activity.id() == activity_id( "ACT_CONSUME" ) );
            step( 20 );
            CHECK( here.i_at( tile ).only_item().charges == 8 );
            step( 60 );
            CHECK_FALSE( guest.activity );
            CHECK( here.i_at( tile ).only_item().charges == 7 );
            submit();
            CHECK_FALSE( guest.activity );
        }
        SECTION( "changing the drink cancels consumption" ) {
            panel.drink_from_keg();
            submit();
            REQUIRE( guest.activity );
            step( 10 );
            stock( 8 );
            step( 80 );
            CHECK_FALSE( guest.activity );
            CHECK( here.i_at( tile ).only_item().charges == 8 );
        }
    }
    SECTION( "pour from a carried jug" ) {
        REQUIRE( jug->put_in( item( water, calendar::turn, 8 ), pocket_type::CONTAINER ).success() );
        auto source = pour_source( jug );
        REQUIRE( source );
        source->realtime_item_id = 10109999;
        REQUIRE( panel.read( server.handle( guest, here, browse ) ) );
        CHECK( panel.keg_empty );
        CHECK_FALSE( panel.keg_drinkable );
        const auto row = row_for( panel, source->realtime_item_id );
        REQUIRE( panel.details[row].fill_targets.size() == 1 );
        REQUIRE_FALSE( panel.details[row].ground_targets.empty() );
        REQUIRE( server.pours.at( row ).front().map_target == src );
        SECTION( "fill an empty keg and replay" ) {
            panel.request( row, "pour", 0, 3 );
            submit();
            REQUIRE( guest.activity );
            step( 20 );
            REQUIRE( here.i_at( tile ).size() == 1 );
            CHECK( here.i_at( tile ).only_item().charges == 2 );
            step( 20 );
            CHECK_FALSE( guest.activity );
            CHECK( here.i_at( tile ).only_item().charges == 3 );
            CHECK( source->charges == 5 );
            submit();
            CHECK_FALSE( guest.activity );
        }
        SECTION( "a different player filled it while browsing" ) {
            stock( 5 );
            panel.request( row, "pour", 0, 0 );
            submit();
            CHECK_FALSE( guest.activity );
            CHECK( source->charges == 8 );
        }
        SECTION( "ground requires the matching intent" ) {
            panel.request( row, "pour", 1, 2 );
            submit();
            CHECK_FALSE( guest.activity );
            CHECK( source->charges == 8 );
        }
        SECTION( "ground targets have separate row numbers" ) {
            const auto dest = server.pours.at( row )[1].map_target;
            REQUIRE( dest );
            CHECK( *dest != src );
            panel.request( row, "pour_ground", 0, 2 );
            submit();
            REQUIRE( guest.activity );
            step( 1 );
            const assist_target offer{ guest.realtime_entity_id(), sim.work_for( guest ).work };
            REQUIRE( offer.work );
            REQUIRE( sim.assist( host, offer ) );
            for( int i = 1; i <= 3; ++i ) {
                step( i == 1 ? 9 : 10 );
                const auto lead = fp3d_hud::room_activity_status( sim, guest, here );
                const auto helper = fp3d_hud::room_activity_status( sim, host, here );
                REQUIRE( lead );
                REQUIRE( lead->progress );
                CHECK( *lead->progress == Approx( i * 0.25 ) );
                REQUIRE( helper );
                CHECK( helper->assisting.work == offer.work );
                CHECK( helper->progress == lead->progress );
                CHECK( helper->remaining == lead->remaining );
                CHECK( source->charges == 8 );
                CHECK( here.i_at( here.get_bub( *dest ) ).empty() );
            }
            step( 10 );
            CHECK_FALSE( guest.activity );
            CHECK( source->charges == 6 );
            CHECK( here.i_at( tile ).empty() );
            REQUIRE( here.i_at( here.get_bub( *dest ) ).size() == 1 );
            CHECK( here.i_at( here.get_bub( *dest ) ).only_item().charges == 2 );
        }
    }
    CHECK_FALSE( host.activity );
}

TEST_CASE( "guest_fills_a_carried_jug_at_the_selected_water_tile", "[mp_job][mp_liquid]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    // Exercise liquid transfers independently of the generated world's weather.
    restore_on_out_of_scope reset_weather( get_weather().forced_temperature );
    get_weather().forced_temperature = units::from_celsius( 22 );
    auto &here = get_map();
    auto &host = get_avatar();
    const tripoint_bub_ms tile( 65, 65, 0 );
    here.ter_set( tile, ter_str_id( "t_water_sh" ) );
    REQUIRE( here.liquid_from( tile ).made_of( phase_id::LIQUID ) );
    host.setpos( here, tile + tripoint::north );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 82163 ) );
    guest.setpos( here, tile + tripoint::west );
    guest.recalc_sight_limits();
    const itype_id jug( "jug_plastic" );
    guest.set_wielded_item( item( jug ) );
    guest.get_wielded_item()->realtime_item_id = 10103250;
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    sim.set_room_work_clock( true );
    inventory_session server;
    inventory_snapshot panel;
    const auto src = here.get_abs( tile );
    const auto browse = string_format( R"({"verb":"browse","x":%d,"y":%d,"z":%d})",
                                       src.x(), src.y(), src.z() );
    REQUIRE( panel.read( server.handle( guest, here, browse ) ) );
    const auto row = std::find_if( panel.details.begin(), panel.details.end(), []( const auto &entry ) {
        return entry.id == 10103250;
    } );
    REQUIRE( row != panel.details.end() );
    REQUIRE( row->supplies.size() == 1 );
    REQUIRE( row->source_liquid == "water" );
    const int capacity = row->supplies.front().second.amount;
    REQUIRE( capacity > 2 );
    const auto start = [&]( int quantity ) {
        panel.request( row - panel.details.begin(), "draw_supply", 0, quantity );
        REQUIRE_FALSE( panel.pending.empty() );
        server.next_request = {};
        server.handle( guest, here, panel.pending );
    };
    SECTION( "reject overfill" ) {
        start( capacity + 1 );
        CHECK_FALSE( guest.activity );
    }
    SECTION( "the original container was replaced" ) {
        guest.set_wielded_item( item( jug ) );
        start( 2 );
        CHECK_FALSE( guest.activity );
    }
    SECTION( "source vanishes during work" ) {
        start( 2 );
        REQUIRE( guest.activity.id() == activity_id( "ACT_FILL_LIQUID" ) );
        here.ter_set( tile, ter_str_id( "t_floor" ) );
    }
    SECTION( "exact amount of untreated water" ) {
        start( 2 );
        REQUIRE( guest.activity.id() == activity_id( "ACT_FILL_LIQUID" ) );
        for( int i = 0; i < 200 && guest.activity; ++i ) {
            sim.step( 50ms, {} );
        }
        REQUIRE_FALSE( guest.activity );
        const auto held = guest.get_wielded_item();
        REQUIRE( held->total_contained_volume() == 500_ml );
        CHECK( held->only_item().typeId() == itype_id( "water" ) );
        CHECK( here.liquid_from( tile ).has_infinite_charges() );
        return;
    }
    for( int i = 0; i < 200 && guest.activity; ++i ) {
        sim.step( 50ms, {} );
    }
    CHECK_FALSE( guest.activity );
    CHECK( guest.get_wielded_item()->total_contained_volume() == 0_ml );
}

TEST_CASE( "two_guests_draw_from_a_single_ground_stack", "[mp_job][mp_liquid]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    const tripoint_bub_ms tile( 65, 65, 0 );
    host.setpos( here, tile + tripoint::north );
    avatar first;
    avatar second;
    const itype_id jug( "jug_plastic" );
    const itype_id water( "water_clean" );
    for( auto *who : { &first, &second } ) {
        who->set_body();
        who->normalize();
        who->setID( character_id( who == &first ? 81987 : 81988 ) );
        who->setpos( here, tile + ( who == &first ? tripoint::west : tripoint::east ) );
        who->set_wielded_item( item( jug ) );
    }
    auto source = here.add_item_or_charges_ret_loc( tile, item( water, calendar::turn, 8 ) );
    REQUIRE( source );
    source->set_item_temperature( units::from_kelvin( 295 ) );
    source->realtime_item_id = 10103003;
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    REQUIRE( sim.attach_guest( player_id{ 2 }, first, 0 ) );
    REQUIRE( sim.attach_guest( player_id{ 3 }, second, 0 ) );
    const auto start = [&]( avatar &who, bool spoof = false ) {
        inventory_session server;
        inventory_snapshot panel;
        REQUIRE( panel.read( server.handle( who, here, "open" ) ) );
        const auto found = std::find_if( panel.details.begin(), panel.details.end(), []( const auto &row ) {
            return row.id == 10103003;
        } );
        REQUIRE( found != panel.details.end() );
        REQUIRE( found->fill_targets.size() == 1 );
        CHECK( ( found->actions & inventory_snapshot::detail::liquid ) != 0 );
        const int index = static_cast<int>( found - panel.details.begin() );
        CHECK( found->fill_targets.front().second.available == source->charges );
        panel.request( index, "pour", spoof ? 1 : 0, 0 );
        server.next_request = {};
        server.handle( who, here, panel.pending );
        if( spoof ) {
            REQUIRE_FALSE( who.activity );
        } else {
            REQUIRE( who.activity.id() == activity_id( "ACT_FILL_LIQUID" ) );
        }
    };
    start( first, true );
    start( first );
    // Four work seconds at 28.8x, rounded up to a 50 ms simulation tick.
    CHECK( first.activity.moves_left == 400 );
    CHECK( sim.guest_activity_time( player_id{ 2 } ) == 150ms );
    sim.step( 50ms, {} );
    const auto held = first.get_wielded_item();
    REQUIRE( source );
    CHECK( source->charges == 6 );
    REQUIRE( held->total_contained_volume() == 500_ml );
    CHECK( held->only_item().realtime_item_id != source->realtime_item_id );
    CHECK( sim.guest_activity_time( player_id{ 2 } ) == 100ms );
    SECTION( "second player takes from the same stack" ) {
        start( second );
        sim.step( 50ms, {} );
        CHECK( second.get_wielded_item()->total_contained_volume() == 500_ml );
        for( int i = 0; i < 6; ++i ) {
            sim.step( 50ms, {} );
        }
        CHECK_FALSE( source );
        CHECK_FALSE( first.activity );
        CHECK_FALSE( second.activity );
        CHECK( held->total_contained_volume() +
               second.get_wielded_item()->total_contained_volume() == 2000_ml );
    }
    SECTION( "new stack of identical water does not replace the source" ) {
        source.remove_item();
        auto &fresh = here.add_item_or_charges( tile, item( water, calendar::turn, 8 ) );
        sim.step( 50ms, {} );
        CHECK_FALSE( first.activity );
        CHECK( held->total_contained_volume() == 500_ml );
        CHECK( fresh.charges == 8 );
    }
    SECTION( "new jug does not replace the destination" ) {
        first.set_wielded_item( item( jug ) );
        sim.step( 50ms, {} );
        CHECK_FALSE( first.activity );
        CHECK( first.get_wielded_item()->total_contained_volume() == 0_ml );
        CHECK( source->charges == 6 );
    }
    CHECK_FALSE( host.activity );
}

TEST_CASE( "guest_inventory_laundry_and_heat_pack", "[mp_job][mp_wash]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    const tripoint_bub_ms tile( 65, 65, 0 );
    host.setpos( here, tile + tripoint::west );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81986 ) );
    guest.setpos( here, tile );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    REQUIRE( guest.wear_item( item( itype_id( "backpack" ) ), false ) );
    item jug( itype_id( "jug_plastic" ) );
    REQUIRE( jug.put_in( item( itype_id( "water_clean" ), calendar::turn, 12 ),
                         pocket_type::CONTAINER ).success() );
    guest.set_wielded_item( jug );
    item_location water( guest.get_wielded_item(), &guest.get_wielded_item()->only_item() );
    restore_on_out_of_scope reset_weather( get_weather().forced_temperature );
    get_weather().forced_temperature = units::from_celsius( 22 );
    water->set_item_temperature( units::from_celsius( 22 ) );
    REQUIRE( water->made_of( phase_id::LIQUID ) );
    auto soap = guest.i_add( item( itype_id( "soap" ), calendar::turn, 4 ) );
    auto other = guest.i_add( item( itype_id( "detergent" ), calendar::turn, 3 ) );
    auto kit = guest.i_add( item( itype_id( "wash_kit" ) ) );
    auto shirt = guest.i_add( item( itype_id( "tshirt" ) ) );
    auto pack = guest.i_add( item( itype_id( "heatpack" ) ) );
    auto apple = guest.i_add( item( itype_id( "apple" ) ) );
    REQUIRE( shirt );
    REQUIRE( apple );
    REQUIRE( kit );
    REQUIRE( pack );
    REQUIRE( soap );
    REQUIRE( other );
    shirt->set_flag( flag_id( "FILTHY" ) );
    apple->set_item_temperature( units::from_kelvin( 295 ) );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    // In a live room the admission server numbers every displayed item.
    // This isolated simulation has no lobby or world item index.
    std::uint64_t next_item = 10210000;
    const auto identify = [&] {
        auto visible = fp3d_inventory::capture( guest, here, std::nullopt, true );
        for( auto &entry : visible.entries ) {
            if( entry.location && !entry.location->realtime_item_id ) {
                entry.location->realtime_item_id = ++next_item;
            }
        }
    };
    inventory_session server;
    identify();
    inventory_snapshot panel;
    REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
    auto perform = [&]( const std::string &kind, const std::string &verb, int choice = -1 ) {
        const auto it = std::find_if( panel.details.begin(), panel.details.end(), [&]( const auto &row ) {
            return row.sprite == kind;
        } );
        REQUIRE( it != panel.details.end() );
        const int tool = verb == "wash" ? it->wash_tool : it->heat_pack;
        REQUIRE( tool >= 0 );
        if( verb == "wash" ) {
            CHECK( it->wash_options == 24 );
        }
        panel.request( it - panel.details.begin(), verb, tool, choice );
        server.next_request = {};
        server.handle( guest, here, panel.pending );
    };
    const auto complete = [&] {
        REQUIRE( sim.guest_activity_time( remote ) );
        for( int i = 0; i < 400 && guest.activity; ++i ) {
            sim.step( 50ms, {} );
        }
        CHECK_FALSE( guest.activity );
        CHECK_FALSE( host.activity );
    };
    SECTION( "wrong supply" ) {
        perform( "tshirt", "wash", 65 );
        CHECK_FALSE( guest.activity );
        CHECK( water->charges == 12 );
    }
    SECTION( "wash selected ground and carried items with the original nearby kit" ) {
        kit.remove_item();
        auto floor_kit = here.add_item_or_charges_ret_loc( tile, item( itype_id( "wash_kit" ) ) );
        auto floor_shirt = here.add_item_or_charges_ret_loc( tile, item( itype_id( "tshirt" ) ) );
        REQUIRE( floor_kit );
        REQUIRE( floor_shirt );
        floor_shirt->set_flag( flag_id( "FILTHY" ) );
        panel = inventory_snapshot();
        server.next_request = {};
        identify();
        REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
        std::vector<size_t> rows;
        for( size_t i = 0; i < panel.details.size(); ++i ) {
            if( panel.details[i].sprite == "tshirt" ) {
                rows.push_back( i );
            }
        }
        REQUIRE( rows.size() == 2 );
        const int tool = panel.details[rows.front()].wash_tool;
        REQUIRE( tool >= 0 );
        CHECK( panel.details[tool].id == floor_kit->realtime_item_id );
        const auto wash = [&] {
            panel.request( rows.front(), "wash", tool, 3, rows );
            server.next_request = {};
            server.handle( guest, here, panel.pending );
        };
        SECTION( "duplicate row" ) {
            rows.back() = rows.front();
            wash();
            CHECK_FALSE( guest.activity );
            CHECK( water->charges == 12 );
        }
        SECTION( "interrupted" ) {
            wash();
            REQUIRE( guest.activity );
            floor_kit.remove_item();
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
            CHECK( shirt->has_flag( flag_id( "FILTHY" ) ) );
            CHECK( floor_shirt->has_flag( flag_id( "FILTHY" ) ) );
            CHECK( soap->charges == 4 );
            CHECK( water->charges == 12 );
        }
        SECTION( "combined volume" ) {
            wash();
            REQUIRE( guest.activity );
            complete();
            CHECK_FALSE( shirt->has_flag( flag_id( "FILTHY" ) ) );
            CHECK_FALSE( floor_shirt->has_flag( flag_id( "FILTHY" ) ) );
            CHECK( water->charges == 4 );
            CHECK( soap->charges == 3 );
            CHECK( other->charges == 3 );
        }
    }
    SECTION( "wash only with the chosen soap" ) {
        perform( "tshirt", "wash", 3 );
        REQUIRE( guest.activity.id() == activity_id( "ACT_WASH" ) );
        SECTION( "kit disappears" ) {
            kit.remove_item();
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
            CHECK( shirt->has_flag( flag_id( "FILTHY" ) ) );
            CHECK( water->charges == 12 );
        }
        SECTION( "soap goes missing" ) {
            soap.remove_item();
            complete();
            CHECK( shirt->has_flag( flag_id( "FILTHY" ) ) );
            CHECK( water->charges == 12 );
        }
        SECTION( "finished" ) {
            complete();
            CHECK_FALSE( shirt->has_flag( flag_id( "FILTHY" ) ) );
            CHECK( water->charges < 12 );
            CHECK( soap->charges < 4 );
        }
        CHECK( other->charges == 3 );
    }
    SECTION( "heat two servings into a specific empty jug" ) {
        sim.set_room_work_clock( true );
        auto pot = here.add_item_or_charges_ret_loc( tile, item( itype_id( "pot" ) ) );
        auto cooker = here.add_item_or_charges_ret_loc( tile, item( itype_id( "charcoal_cooker" ) ) );
        auto dest = here.add_item_or_charges_ret_loc( tile, item( itype_id( "jug_plastic" ) ) );
        REQUIRE( pot );
        REQUIRE( cooker );
        REQUIRE( dest );
        cooker->ammo_set( itype_id( "charcoal" ), 200 );
        water->set_item_temperature( units::from_kelvin( 295 ) );
        inventory_snapshot batch;
        server.next_request = {};
        identify();
        REQUIRE( batch.read( server.handle( guest, here, "open" ) ) );
        const auto key = std::to_string( pot->realtime_item_id ) + ":" +
                         std::to_string( cooker->realtime_item_id );
        const auto source = std::find_if( batch.heaters.begin(), batch.heaters.end(),
        [&]( const auto &row ) { return row.key == key; } );
        REQUIRE( source != batch.heaters.end() );
        const auto food = std::find_if( batch.details.begin(), batch.details.end(),
        [&]( const auto &row ) { return row.id == water->realtime_item_id; } );
        REQUIRE( food != batch.details.end() );
        REQUIRE( food->heat_kind == 2 );
        const auto bottle = std::find_if( food->heat_outputs.begin(), food->heat_outputs.end(),
        [&]( const auto &row ) { return batch.details[row.first].id == dest->realtime_item_id; } );
        REQUIRE( bottle != food->heat_outputs.end() );
        const size_t row = food - batch.details.begin();
        const int slot = static_cast<int>( source - batch.heaters.begin() );
        const int energy = batch.heat_cost( slot, { row }, 2 );
        REQUIRE( energy > 0 );
        batch.request( row, "batch_heat", slot, 2, { row } );
        CHECK( batch.pending.empty() );
        batch.request( row, "batch_heat", slot, 2, { row }, bottle->first );
        REQUIRE_FALSE( batch.pending.empty() );
        const auto start = [&] {
            server.next_request = {};
            server.handle( guest, here, batch.pending );
        };
        SECTION( "replacing the destination invalidates the choice" ) {
            dest.remove_item();
            here.add_item_or_charges( tile, item( itype_id( "jug_plastic" ) ) );
            start();
            CHECK_FALSE( guest.activity );
            CHECK( water->charges == 12 );
            CHECK( cooker->ammo_remaining() == 200 );
        }
        SECTION( "another player used the jug during heating" ) {
            start();
            REQUIRE( guest.activity );
            REQUIRE( dest->put_in( item( itype_id( "water_clean" ), calendar::turn, 1 ),
                                   pocket_type::CONTAINER ).success() );
            complete();
            CHECK( dest->only_item().charges == 1 );
            CHECK( water->charges == 12 );
            CHECK( cooker->ammo_remaining() == 200 );
        }
        SECTION( "split without heating the remainder" ) {
            start();
            REQUIRE( guest.activity );
            complete();
            CHECK( dest->only_item().charges == 2 );
            CHECK( dest->only_item().has_flag( flag_id( "HOT" ) ) );
            CHECK_FALSE( water->has_flag( flag_id( "HOT" ) ) );
            CHECK( water->charges == 10 );
            CHECK( cooker->ammo_remaining() == 200 - energy );
        }
    }
    SECTION( "batch heat with a pot and fuel" ) {
        auto pot = here.add_item_or_charges_ret_loc( tile, item( itype_id( "pot" ) ) );
        auto cooker = here.add_item_or_charges_ret_loc( tile, item( itype_id( "charcoal_cooker" ) ) );
        auto second = here.add_item_or_charges_ret_loc( tile, item( itype_id( "apple" ) ) );
        REQUIRE( pot );
        REQUIRE( cooker );
        REQUIRE( second );
        second->set_item_temperature( units::from_kelvin( 295 ) );
        cooker->ammo_set( itype_id( "charcoal" ), 200 );
        REQUIRE( cooker->ammo_remaining() == 200 );
        inventory_snapshot batch;
        server.next_request = {};
        identify();
        REQUIRE( batch.read( server.handle( guest, here, "open" ) ) );
        const auto key = std::to_string( pot->realtime_item_id ) + ":" +
                         std::to_string( cooker->realtime_item_id );
        const auto source = std::find_if( batch.heaters.begin(), batch.heaters.end(),
        [&]( const auto &row ) {
            return row.key == key;
        } );
        REQUIRE( source != batch.heaters.end() );
        std::vector<size_t> rows;
        for( size_t i = 0; i < batch.details.size(); ++i ) {
            if( batch.details[i].sprite == "apple" ) {
                rows.push_back( i );
            }
        }
        REQUIRE( rows.size() == 2 );
        const int slot = static_cast<int>( source - batch.heaters.begin() );
        const int energy = batch.heat_cost( slot, rows );
        REQUIRE( energy > 0 );
        batch.request( rows.front(), "batch_heat", slot, -1, rows );
        REQUIRE_FALSE( batch.pending.empty() );
        server.next_request = {};
        server.handle( guest, here, batch.pending );
        REQUIRE( guest.activity.id() == activity_id( "ACT_HEATING" ) );
        REQUIRE( guest.activity.get_str_value( 0 ) == "realtime_batch_heat" );
        CHECK( cooker->ammo_remaining() == 200 );
        SECTION( "insufficient fuel" ) {
            cooker->ammo_set( itype_id( "charcoal" ), 1 );
            complete();
            CHECK_FALSE( apple->has_flag( flag_id( "HOT" ) ) );
            CHECK_FALSE( second->has_flag( flag_id( "HOT" ) ) );
            CHECK( cooker->ammo_remaining() == 1 );
        }
        SECTION( "one item taken" ) {
            second.remove_item();
            complete();
            CHECK_FALSE( apple->has_flag( flag_id( "HOT" ) ) );
            CHECK( cooker->ammo_remaining() == 200 );
        }
        SECTION( "debit once" ) {
            complete();
            CHECK( apple->has_flag( flag_id( "HOT" ) ) );
            CHECK( second->has_flag( flag_id( "HOT" ) ) );
            CHECK( cooker->ammo_remaining() == 200 - energy );
        }
    }
    SECTION( "one heat pack" ) {
        perform( "apple", "heat_pack" );
        REQUIRE( guest.activity.id() == activity_id( "ACT_HEATING" ) );
        CHECK( pack->typeId() == itype_id( "heatpack_used" ) );
        SECTION( "food vanishes" ) {
            apple.remove_item();
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
        }
        SECTION( "hot apple" ) {
            complete();
            CHECK( apple->has_flag( flag_id( "HOT" ) ) );
        }
    }
}

TEST_CASE( "guest_inventory_repairs_one_carried_target", "[mp_job][mp_repair]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    const tripoint_bub_ms tile( 65, 65, 0 );
    host.setpos( here, tile + tripoint::west );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81985 ) );
    guest.setpos( here, tile );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    guest.set_skill_level( skill_id( "tailor" ), 10 );
    REQUIRE( guest.wear_item( item( itype_id( "backpack" ) ), false ) );
    item thread( itype_id( "thread" ) );
    thread.charges = 400;
    auto &spool = here.add_item_or_charges( tile, thread );
    guest.set_wielded_item( item( itype_id( "tailors_kit" ) ) );
    auto kit = guest.get_wielded_item();
    REQUIRE( kit->reload( guest, { map_cursor( tile ), &spool }, 400 ) );
    const int charges = kit->ammo_remaining();
    const bool mend = GENERATE( true, false );
    if( mend ) {
        item copy( *kit );
        kit.remove_item();
        kit = here.add_item_or_charges_ret_loc( tile, copy );
        REQUIRE( kit );
        kit->realtime_item_id = 66702;
    }
    const std::string type = mend ? "gloves_leather" : "test_baseball";
    auto ball = guest.i_add( item( itype_id( type ) ) );
    REQUIRE( ball );
    ball->realtime_item_id = 66703;
    ball->set_damage( mend ? 3000 : 1000 );
    for( int i = 0; i < 10; ++i ) {
        here.add_item_or_charges( tile, item( itype_id( "leather" ) ) );
    }
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    inventory_session server;
    inventory_snapshot panel;
    REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
    const auto found = std::find_if( panel.details.begin(), panel.details.end(), [&]( const auto &row ) {
        return row.sprite == type;
    } );
    REQUIRE( found != panel.details.end() );
    REQUIRE( found->repair_tool >= 0 );
    CHECK( panel.details[found->repair_tool].sprite == "tailors_kit" );
    const int index = static_cast<int>( found - panel.details.begin() );
    CHECK( found->repeat_mending == mend );
    if( mend ) {
        REQUIRE( panel.view.entries[found->repair_tool].nearby );
        panel.request( index, "confirm_mending", found->repair_tool );
        server.next_request = {};
        server.handle( guest, here, panel.pending );
        REQUIRE( guest.activity.id() == activity_id( "ACT_REPAIR_ITEM" ) );
        REQUIRE( guest.activity.get_str_value( 2 ) == "repeat_mending" );
        SECTION( "another player takes the kit" ) {
            kit.remove_item();
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
            CHECK( ball->damage() == 3000 );
        }
        SECTION( "the nearby kit runs out before the attempt" ) {
            kit->ammo_unset();
            guest.invalidate_crafting_inventory();
            guest.activity.moves_left = 1;
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
            CHECK( ball->damage() == 3000 );
            CHECK( kit->ammo_remaining() == 0 );
        }
        SECTION( "a new attempt retains the original kit and can be cancelled" ) {
            guest.activity.moves_left = 1;
            sim.step( 50ms, {} );
            REQUIRE( kit );
            const int left = kit->ammo_remaining();
            CHECK( left < charges );
            if( guest.activity ) {
                REQUIRE( guest.activity.targets.front() == kit );
                CHECK( guest.activity.moves_left > 0 );
                guest.cancel_activity();
            }
            sim.step( 50ms, {} );
            CHECK( kit->ammo_remaining() == left );
            CHECK_FALSE( host.activity );
        }
        return;
    }
    SECTION( "wrong tool" ) {
        panel.request( index, "repair", index );
        server.next_request = {};
        server.handle( guest, here, panel.pending );
        CHECK_FALSE( guest.activity );
        CHECK( kit->ammo_remaining() == charges );
    }
    SECTION( "offered tool" ) {
        panel.request( index, "repair", found->repair_tool );
        server.next_request = {};
        server.handle( guest, here, panel.pending );
        REQUIRE( guest.activity.id() == activity_id( "ACT_REPAIR_ITEM" ) );
        REQUIRE( sim.guest_activity_time( remote ) );
        sim.step( 50ms, {} );
        CHECK( kit->ammo_remaining() == charges );
        SECTION( "the tool is replaced" ) {
            guest.set_wielded_item( item( itype_id( "tailors_kit" ) ) );
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
            CHECK( ball->damage() == 1000 );
        }
        SECTION( "the target vanishes" ) {
            ball.remove_item();
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
            CHECK( kit->ammo_remaining() == charges );
        }
        SECTION( "the shared components are gone" ) {
            here.i_clear( tile );
            guest.activity.moves_left = 1;
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
            CHECK( ball->damage() == 1000 );
            CHECK( kit->ammo_remaining() == charges );
        }
        SECTION( "one attempt, no replay" ) {
            guest.activity.moves_left = 1;
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
            const int remaining = kit->ammo_remaining();
            CHECK( remaining < charges );
            server.next_request = {};
            server.handle( guest, here, panel.pending );
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
            CHECK( kit->ammo_remaining() == remaining );
        }
        CHECK_FALSE( host.activity );
    }
}

TEST_CASE( "guest_processor_offers_bind_the_batch_tool_and_quantity",
           "[direct_lobby][mp_job][mp_heat]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    restore_on_out_of_scope reset_weather( get_weather().forced_temperature );
    on_out_of_scope clear_temperature( [] { get_weather().clear_temp_cache(); } );
    get_weather().forced_temperature = 25_C;
    get_weather().clear_temp_cache();
    const tripoint_bub_ms tile( 63, 60, 0 );
    host.setpos( here, tile + tripoint::west );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81984 ) );
    guest.setpos( here, tile + tripoint::east );
    const auto pos = here.get_abs( tile );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    sim.set_room_work_clock( true );
    guest.recalc_sight_limits();
    guest.set_wielded_item( item( itype_id( "flint_steel" ), calendar::turn, 10 ) );
    auto tool = guest.get_wielded_item();
    const int initial = tool->ammo_remaining();
    const auto origin = guest.pos_bub( here );
    inventory_session controls;
    const auto select = [&]( const std::string &op, int quantity = 1 ) {
        here.build_map_cache( 0, true );
        here.update_visibility_cache( 0 );
        controls.next_request = {};
        const auto reply = controls.handle( guest, here, R"({"verb":"processor_jobs","request":1,"x":)" +
                                           std::to_string( pos.x() ) + R"(,"y":)" +
                                           std::to_string( pos.y() ) + R"(,"z":0})" );
        INFO( reply );
        INFO( op );
        REQUIRE( reply.find( "heatui:" ) == 0 );
        const auto obj = json_loader::from_string( reply.substr( 7 ) ).get_object();
        CHECK( obj.get_int( "request" ) == 1 );
        const auto revision = obj.get_member( "offer" ).get_uint64();
        int i = 0;
        for( const JsonArray row : obj.get_array( "rows" ) ) {
            if( row.get_string( 0 ) == op ) {
                return R"({"verb":"processor_job","request":2,"offer":)" + std::to_string( revision ) +
                       R"(,"row":)" + std::to_string( i ) + R"(,"quantity":)" + std::to_string( quantity ) + "}";
            }
            ++i;
        }
        FAIL( "No matching action" );
        return std::string();
    };
    const auto apply = [&]( const std::string &command ) {
        controls.next_request = {};
        const auto reply = controls.handle( guest, here, command );
        INFO( command );
        INFO( reply );
        REQUIRE( reply.find( "heatui:" ) == 0 );
        const auto obj = json_loader::from_string( reply.substr( 7 ) ).get_object();
        CHECK( obj.get_int( "request" ) == 2 );
        return obj.get_bool( "started" );
    };
    const auto finish = [&] {
        REQUIRE( guest.activity );
        REQUIRE( sim.guest_activity_time( remote ) >= 2s );
        for( int i = 0; i < 39; ++i ) {
            sim.step( 50ms, {} );
        }
        REQUIRE( guest.activity );
        for( int i = 0; i < 600 && guest.activity; ++i ) {
            sim.step( 50ms, {} );
        }
        REQUIRE_FALSE( guest.activity );
        CHECK_FALSE( host.activity );
    };
    const auto count = [&]( const std::string &type ) {
        int total = 0;
        for( const item &it : here.i_at( tile ) ) {
            if( it.typeId().str() == type ) {
                total += it.count();
            }
        }
        return total;
    };
    SECTION( "kiln loading, external tinder and calendar completion" ) {
        here.furn_set( tile, furn_str_id( "f_kiln_empty" ) );
        REQUIRE( guest.wear_item( item( itype_id( "backpack" ) ), false ) );
        auto tinder = guest.i_add( item( itype_id( "file" ) ) );
        REQUIRE( tinder );
        here.add_item( origin, item( itype_id( "log" ) ) );
        const auto loading = select( "load" );
        REQUIRE( apply( loading ) );
        CHECK( count( "log" ) == 0 );
        finish();
        CHECK_FALSE( apply( loading ) );
        REQUIRE( count( "log" ) == 1 );
        const auto ignite = select( "light" );
        SECTION( "replacement before or during lighting" ) {
            const bool started = GENERATE( false, true );
            if( started ) {
                REQUIRE( apply( ignite ) );
                sim.step( 50ms, {} );
            }
            here.i_clear( tile );
            here.add_item( tile, item( itype_id( "log" ) ) );
            if( !started ) {
                CHECK_FALSE( apply( ignite ) );
            }
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
            CHECK( tinder );
            CHECK( tool->ammo_remaining() == initial );
            CHECK( count( "log" ) == 1 );
        }
        SECTION( "no early or duplicate output" ) {
            REQUIRE( apply( ignite ) );
            finish();
            CHECK_FALSE( tinder );
            CHECK( tool->ammo_remaining() == initial - 1 );
            REQUIRE( count( "unfinished_charcoal" ) > 0 );
            CHECK_FALSE( apply( select( "wait" ) ) );
            here.i_at( tile ).begin()->set_age( 25_hours );
            const auto open = select( "open" );
            REQUIRE( apply( open ) );
            CHECK_FALSE( apply( open ) );
            CHECK( count( "charcoal" ) > 0 );
            REQUIRE( apply( select( "unload" ) ) );
            finish();
            CHECK( here.i_at( tile ).empty() );
        }
    }
    SECTION( "rack uses only the requested fuel and stops without leaving a timer" ) {
        here.furn_set( tile, furn_str_id( "f_smoking_rack" ) );
        here.add_item( origin, item( itype_id( "meat" ) ) );
        auto &fuel = here.add_item( origin, item( itype_id( "charcoal" ), calendar::turn, 1600 ) );
        CHECK_FALSE( apply( select( "fuel", 1601 ) ) );
        const auto stale = select( "fuel", 1400 );
        --fuel.charges;
        CHECK_FALSE( apply( stale ) );
        REQUIRE( apply( select( "fuel", 1400 ) ) );
        finish();
        CHECK( fuel.charges == 199 );
        CHECK( count( "charcoal" ) == 1400 );
        REQUIRE( apply( select( "load" ) ) );
        finish();
        REQUIRE( count( "meat" ) == 1 );
        REQUIRE( apply( select( "light" ) ) );
        finish();
        CHECK( count( "fake_smoke_plume" ) == 1 );
        CHECK( count( "charcoal" ) == 200 );
        CHECK( tool->ammo_remaining() == initial - 1 );
        REQUIRE( apply( select( "stop" ) ) );
        CHECK( count( "fake_smoke_plume" ) == 0 );
        REQUIRE( apply( select( "rake" ) ) );
        finish();
        CHECK( count( "charcoal" ) == 0 );
        CHECK( count( "meat" ) == 1 );
    }
}

TEST_CASE( "guest_field_jobs_revalidate_the_tile_and_carried_tool",
           "[direct_lobby][mp_job][mp_field]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    restore_on_out_of_scope reset_weather( get_weather().forced_temperature );
    on_out_of_scope clear_temperature( [] { get_weather().clear_temp_cache(); } );
    get_weather().forced_temperature = 25_C;
    get_weather().clear_temp_cache();
    const tripoint_bub_ms tile( 63, 60, 0 );
    host.setpos( here, tile + tripoint::west );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81984 ) );
    guest.setpos( here, tile + tripoint::east );
    const auto pos = here.get_abs( tile );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    auto begin = [&]( avatar &who, const std::string &type, int fall = 0 ) {
        here.build_map_cache( 0, true );
        here.update_visibility_cache( 0 );
        peer_map controls;
        controls.version = 1;
        controls.field_tools = { type };
        auto &cell = controls.cells[{ pos.x(), pos.y() }];
        cell.first = here.ter( tile ).id().str();
        if( !here.i_at( tile ).empty() ) {
            cell.item = here.i_at( tile ).begin()->typeId().str();
            cell.stack_ids.push_back( here.i_at( tile ).begin()->realtime_item_id );
        }
        cell.second = here.has_furn( tile ) ? here.furn( tile ).id().str() : "";
        const std::string request = R"({"sequence":1,"version":1,"field_tool":")" + type +
                                    R"(","fall":)" + std::to_string( fall ) +
                                    R"(,"token":0,"x":)" + std::to_string( pos.x() ) + R"(,"y":)" +
                                    std::to_string( pos.y() ) + "}";
        return controls.interact( who, request );
    };
    const auto complete = [&] {
        REQUIRE( sim.guest_activity_time( remote ) );
        for( int i = 0; i < 160 && ( guest.activity || host.activity ); ++i ) {
            sim.step( 50ms, {} );
        }
        CHECK_FALSE( guest.activity );
        CHECK_FALSE( host.activity );
    };
    SECTION( "fuel quotes bind the guest to the same pump and current stock" ) {
        const auto tank = tile + tripoint( 0, -4, 0 );
        const auto pump = tile + tripoint( 0, 3, 0 );
        here.furn_set( tile, furn_str_id( "f_aut_gas_console" ) );
        here.furn_set( tank, furn_str_id( "f_gas_tank" ) );
        here.ter_set( pump, ter_str_id( "t_gas_pump" ) );
        here.add_item_or_charges( tank, item( itype_id( "gasoline" ), calendar::turn, 4000 ) );
        here.build_map_cache( 0, true );
        here.update_visibility_cache( 0 );
        item card( itype_id( "cash_card" ) );
        card.ammo_set( card.ammo_default(), 3500 );
        guest.set_wielded_item( card );
        inventory_session first;
        inventory_session second;
        const auto select = [&]( inventory_session &session, int liters ) {
            session.next_request = {};
            const auto reply = session.handle( guest, here, R"({"verb":"fuel_jobs","request":1,"x":)" +
                                               std::to_string( pos.x() ) + R"(,"y":)" +
                                               std::to_string( pos.y() ) + R"(,"z":0})" );
            INFO( reply );
            REQUIRE( reply.find( "fuelui:" ) == 0 );
            const auto obj = json_loader::from_string( reply.substr( 7 ) ).get_object();
            CHECK( obj.get_int( "request" ) == 1 );
            REQUIRE( obj.get_array( "rows" ).size() == 1 );
            return R"({"verb":"fuel_job","request":2,"row":0,"offer":)" +
                   std::to_string( obj.get_member( "offer" ).get_uint64() ) +
                   R"(,"liters":)" + std::to_string( liters ) + "}";
        };
        const auto apply = [&]( inventory_session &session, const std::string &command ) {
            session.next_request = {};
            const auto reply = session.handle( guest, here, command );
            REQUIRE( reply.find( "fuelui:" ) == 0 );
            const auto result = json_loader::from_string( reply.substr( 7 ) ).get_object();
            CHECK( result.get_int( "request" ) == 2 );
            return result.get_bool( "started" );
        };
        SECTION( "a replaced pump must not receive another pump's fuel" ) {
            const auto command = select( first, 1 );
            here.ter_set( pump, ter_str_id( "t_floor" ) );
            here.ter_set( pump + tripoint::north, ter_str_id( "t_gas_pump" ) );
            CHECK_FALSE( apply( first, command ) );
            CHECK( guest.get_wielded_item()->ammo_remaining() == 3500 );
        }
        SECTION( "purchase, stale offer, replay and refund" ) {
            const auto stale = select( second, 1 );
            CHECK_FALSE( apply( first, select( first, 3 ) ) );
            const auto command = select( first, 2 );
            REQUIRE( apply( first, command ) );
            CHECK_FALSE( apply( first, command ) );
            CHECK_FALSE( apply( second, stale ) );
            REQUIRE_FALSE( here.i_at( pump ).empty() );
            CHECK( here.i_at( pump ).begin()->charges == 2000 );
            CHECK( guest.get_wielded_item()->ammo_remaining() == 700 );
            REQUIRE( apply( first, select( first, 0 ) ) );
            CHECK( guest.get_wielded_item()->ammo_remaining() == 2700 );
            CHECK( here.i_at( pump ).empty() );
            REQUIRE_FALSE( here.i_at( tank ).empty() );
            CHECK( here.i_at( tank ).begin()->charges == 4000 );
        }
        SECTION( "tool use pins the selected pump through completion" ) {
            item tool( itype_id( "electrohack" ) );
            item cell( itype_id( "medium_battery_cell" ) );
            cell.ammo_set( cell.ammo_default(), 50 );
            REQUIRE( tool.put_in( cell, pocket_type::MAGAZINE_WELL ).success() );
            REQUIRE( tool.ammo_remaining() == 50 );
            guest.set_wielded_item( tool );
            REQUIRE( apply( first, select( first, -1 ) ) );
            REQUIRE( guest.activity.coords.size() == 2 );
            CHECK( guest.activity.coords.front() == here.get_abs( pump ) );
            here.ter_set( pump, ter_str_id( "t_floor" ) );
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
        }
    }
    SECTION( "only the initiating guest pays for a device job" ) {
        const bool safe = GENERATE( false, true );
        CAPTURE( safe );
        sim.set_room_work_clock( true );
        if( safe ) {
            here.furn_set( tile, furn_str_id( "f_gun_safe_el" ) );
        } else {
            here.ter_set( tile, ter_str_id( "t_card_science" ) );
        }
        const auto ground = here.ter( tile );
        item tool( itype_id( "electrohack" ) );
        item cell( itype_id( "medium_battery_cell" ) );
        cell.ammo_set( cell.ammo_default(), 50 );
        REQUIRE( tool.put_in( cell, pocket_type::MAGAZINE_WELL ).success() );
        REQUIRE( tool.ammo_remaining() == 50 );
        guest.set_wielded_item( tool );
        const auto held_panel = guest.get_wielded_item();
        REQUIRE( held_panel );
        CAPTURE( held_panel->ammo_remaining( &guest ), held_panel->ammo_sufficient( &guest ),
                 held_panel->get_quality( quality_id( "HACK" ) ), guest.is_avatar(),
                 realtime_transfer_reachable( held_panel, guest ), guest.is_blind(), guest.activity.id().str() );
        REQUIRE( begin( guest, "electrohack" ) );
        REQUIRE( guest.activity.id().str() == "ACT_HACKING" );
        const auto paid = guest.get_wielded_item()->ammo_remaining( &guest );
        REQUIRE( paid < 50 );
        CHECK( sim.guest_activity_time( remote ) == 30s );
        CHECK_FALSE( begin( guest, "electrohack" ) );
        sim.step( 50ms, {} );
        REQUIRE( guest.activity );
        CHECK_FALSE( host.activity );
        if( !safe ) {
            here.ter_set( tile, ter_str_id( "t_floor" ) );
            sim.step( 50ms, {} );
        } else {
            SECTION( "a replacement fixture on the same floor cancels the job" ) {
                here.furn_set( tile, furn_str_id( "f_chair" ) );
                sim.step( 50ms, {} );
                CHECK( here.furn( tile ) == furn_str_id( "f_chair" ).id() );
            }
            SECTION( "finishing the guest job changes only the original safe" ) {
                // Keep the native skill roll far inside its success range.
                guest.int_max = guest.int_cur = 200;
                const auto adjacent = tile + tripoint::north;
                here.furn_set( adjacent, furn_str_id( "f_gun_safe_el" ) );
                // The first 50 ms elapsed above. Run the full five-minute
                // activity at the room's tenfold rate, including its last step.
                for( int step = 1; step < 599; ++step ) {
                    sim.step( 50ms, {} );
                }
                REQUIRE( guest.activity );
                CHECK( sim.guest_activity_time( remote ) == 50ms );
                CHECK( here.furn( tile ) == furn_str_id( "f_gun_safe_el" ).id() );
                sim.step( 50ms, {} );
                CHECK_FALSE( sim.guest_activity_time( remote ) );
                CHECK( here.furn( tile ) == furn_str_id( "f_safe_o" ).id() );
                CHECK( here.furn( adjacent ) == furn_str_id( "f_gun_safe_el" ).id() );
                CHECK_FALSE( begin( guest, "electrohack" ) );
            }
            CHECK( here.ter( tile ) == ground );
        }
        CHECK_FALSE( guest.activity );
        CHECK_FALSE( host.activity );
        REQUIRE( guest.get_wielded_item() );
        CHECK( guest.get_wielded_item()->ammo_remaining( &guest ) == paid );
    }
    SECTION( "a display case keeps its own lock separate from the terrain" ) {
        const auto ground = here.ter( tile );
        here.furn_set( tile, furn_str_id( "f_displaycase" ) );
        item tool( itype_id( "picklocks" ) );
        tool.set_flag( flag_id( "PERFECT_LOCKPICK" ) );
        guest.set_wielded_item( tool );
        REQUIRE( begin( guest, "picklocks" ) );
        REQUIRE( guest.activity.id().str() == "ACT_LOCKPICK" );
        SECTION( "complete" ) {
            guest.activity.moves_left = 1;
            complete();
            CHECK( here.furn( tile ) == furn_str_id( "f_displaycase_o" ).id() );
        }
        SECTION( "replacement cancels the original attempt" ) {
            here.furn_set( tile, furn_str_id( "f_chair" ) );
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
            CHECK( here.furn( tile ) == furn_str_id( "f_chair" ).id() );
        }
        CHECK( here.ter( tile ) == ground );
    }
    SECTION( "a lock job keeps its original tool and door" ) {
        here.ter_set( tile, ter_str_id( "t_door_locked" ) );
        guest.set_wielded_item( item( itype_id( "picklocks" ) ) );
        REQUIRE( begin( guest, "picklocks" ) );
        REQUIRE( guest.activity.id().str() == "ACT_LOCKPICK" );
        REQUIRE( guest.activity.targets.size() == 1 );
        CHECK_FALSE( host.activity );
        SECTION( "replaced target" ) {
            here.ter_set( tile, ter_str_id( "t_door_c" ) );
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
            CHECK( here.ter( tile ).id().str() == "t_door_c" );
        }
        SECTION( "tool removed before completion" ) {
            guest.get_wielded_item().remove_item();
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
            CHECK( here.ter( tile ).id().str() == "t_door_locked" );
        }
        SECTION( "one native attempt" ) {
            guest.activity.moves_left = 1;
            complete();
            const auto result = here.ter( tile );
            sim.step( 50ms, {} );
            CHECK( here.ter( tile ) == result );
        }
    }
    SECTION( "even a fast ignition uses the two second realtime minimum" ) {
        const bool local = GENERATE( false, true );
        CAPTURE( local );
        avatar &worker = local ? host : guest;
        sim.set_room_work_clock( true );
        here.ter_set( tile, ter_str_id( "t_pavement" ) );
        here.add_item_or_charges( tile, item( itype_id( "log" ) ) );
        item lighter( itype_id( "lighter" ), calendar::turn );
        lighter.ammo_set( itype_id( "butane" ), 6 );
        worker.set_wielded_item( lighter );
        const auto tool = worker.get_wielded_item();
        const auto fire = field_type_str_id( "fd_fire" ).id();
        REQUIRE( begin( worker, "lighter" ) );
        REQUIRE( worker.activity.id() == activity_id( "ACT_START_FIRE" ) );
        CHECK( ( local ? sim.estimated_activity_time() : sim.guest_activity_time( remote ) ) == 2s );
        for( int i = 0; i < 39; ++i ) {
            sim.step( 50ms, {} );
        }
        REQUIRE( worker.activity );
        CHECK_FALSE( here.get_field( tile, fire ) );
        CHECK( tool->ammo_remaining() == 6 );
        sim.step( 50ms, {} );
        CHECK_FALSE( worker.activity );
        CHECK( here.get_field( tile, fire ) != nullptr );
        CHECK( tool->ammo_remaining() == 5 );
    }
    SECTION( "fire needs the marked fuel and tinder, no prompt on the host" ) {
        here.ter_set( tile, ter_str_id( "t_pavement" ) );
        guest.set_wielded_item( item( itype_id( "flint_steel" ), calendar::turn, 10 ) );
        const auto tool = guest.get_wielded_item();
        const int charges = tool->ammo_remaining();
        here.add_item_or_charges( tile, item( itype_id( "log" ) ) );
        REQUIRE_FALSE( here.tinder_at( tile ) );
        REQUIRE_FALSE( begin( guest, "flint_steel" ) );
        here.add_item_or_charges( tile, item( itype_id( "file" ) ) );
        REQUIRE( here.tinder_at( tile ) );
        REQUIRE( begin( guest, "flint_steel" ) );
        REQUIRE( guest.activity.id() == activity_id( "ACT_START_FIRE" ) );
        SECTION( "fuel taken" ) {
            here.i_clear( tile );
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
            CHECK( tool->ammo_remaining() == charges );
        }
        SECTION( "a replacement on the ground cannot inherit the work" ) {
            REQUIRE( guest.activity.targets.size() == 2 );
            guest.activity.targets.back().remove_item();
            here.add_item_or_charges( tile, item( itype_id( "file" ) ) );
            REQUIRE( here.tinder_at( tile ) );
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
            CHECK( tool->ammo_remaining() == charges );
        }
        SECTION( "one charge, one fire" ) {
            complete();
            CHECK( tool->ammo_remaining() == charges - 1 );
            CHECK_FALSE( begin( guest, "flint_steel" ) );
            CHECK( tool->ammo_remaining() == charges - 1 );
        }
    }
    SECTION( "torch checks protection before the first and subsequent work steps" ) {
        const furn_str_id original( "test_f_oxytorch2" );
        here.furn_set( tile, original );
        item torch( itype_id( "test_oxytorch" ) );
        torch.ammo_set( itype_id( "oxyacetylene" ) );
        guest.set_wielded_item( torch );
        CHECK_FALSE( begin( guest, "test_oxytorch" ) );
        REQUIRE( guest.wear_item( item( itype_id( "backpack" ) ), false ) );
        auto glasses = guest.i_add( item( itype_id( "eclipse_glasses" ) ) );
        REQUIRE( glasses );
        REQUIRE( begin( guest, "test_oxytorch" ) );
        REQUIRE( guest.activity.id() == activity_id( "ACT_OXYTORCH" ) );
        const int fuel = guest.get_wielded_item()->ammo_remaining();
        SECTION( "glasses removed" ) {
            glasses.remove_item();
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
            CHECK( guest.get_wielded_item()->ammo_remaining() == fuel );
            CHECK( here.furn( tile ) == original.id() );
        }
        SECTION( "finish on original target" ) {
            const int cost = guest.get_wielded_item()->ammo_required();
            REQUIRE( cost > 0 );
            complete();
            CHECK( here.furn( tile ) == furn_str_id( "test_f_oxytorch1" ).id() );
            CHECK( guest.get_wielded_item()->ammo_remaining() == fuel - 5 * cost );
        }
    }
    SECTION( "powered mining spends fuel on completion" ) {
        here.ter_set( tile, ter_str_id( "t_rock" ) );
        item drill( itype_id( "jackhammer" ) );
        guest.set_wielded_item( drill );
        CHECK_FALSE( begin( guest, "jackhammer" ) );
        drill.ammo_set( itype_id( "gasoline" ), 600 );
        guest.set_wielded_item( drill );
        REQUIRE( begin( guest, "jackhammer" ) );
        REQUIRE( guest.activity.id() == activity_id( "ACT_JACKHAMMER" ) );
        const int fuel = guest.get_wielded_item()->ammo_remaining();
        const int cost = guest.get_wielded_item()->ammo_required();
        REQUIRE( cost > 0 );
        guest.activity.moves_left = 1;
        complete();
        CHECK( guest.get_wielded_item()->ammo_remaining() == fuel - cost );
        CHECK( here.ter( tile ) != ter_str_id( "t_rock" ).id() );
    }
    SECTION( "bolt cutters change only the selected furniture" ) {
        here.furn_set( tile, furn_str_id( "test_f_boltcut2" ) );
        guest.set_wielded_item( item( itype_id( "boltcutters" ) ) );
        REQUIRE( begin( guest, "boltcutters" ) );
        REQUIRE( guest.activity.id() == activity_id( "ACT_BOLTCUTTING" ) );
        complete();
        CHECK( here.furn( tile ) == furn_str_id( "test_f_boltcut1" ).id() );
    }
    SECTION( "saw tracks the selected furniture" ) {
        here.furn_set( tile, furn_str_id( "test_f_hacksaw2" ) );
        guest.set_wielded_item( item( itype_id( "hacksaw" ) ) );
        REQUIRE( begin( guest, "hacksaw" ) );
        REQUIRE( guest.activity.id() == activity_id( "ACT_HACKSAW" ) );
        sim.step( 50ms, {} );
        REQUIRE( guest.activity );
        SECTION( "replaced furniture" ) {
            here.furn_set( tile, furn_str_id( "f_chair" ) );
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
            CHECK( here.furn( tile ) == furn_str_id( "f_chair" ).id() );
        }
        SECTION( "finish on original target" ) {
            guest.activity.moves_left = 1;
            complete();
            CHECK( here.furn( tile ) == furn_str_id( "test_f_hacksaw1" ).id() );
        }
    }
    SECTION( "mining tracks the selected rock" ) {
        here.ter_set( tile, ter_str_id( "t_rock" ) );
        guest.set_wielded_item( item( itype_id( "pickaxe" ) ) );
        REQUIRE( begin( guest, "pickaxe" ) );
        REQUIRE( guest.activity.id() == activity_id( "ACT_PICKAXE" ) );
        sim.step( 50ms, {} );
        REQUIRE( guest.activity );
        CHECK( guest.activity.get_value( 0 ) == 1 );
        SECTION( "replacement wall" ) {
            here.ter_set( tile, ter_str_id( "t_wall" ) );
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
            CHECK( here.ter( tile ) == ter_str_id( "t_wall" ).id() );
        }
        SECTION( "finish on original target" ) {
            guest.activity.moves_left = 1;
            complete();
            CHECK( here.ter( tile ) != ter_str_id( "t_rock" ).id() );
        }
    }
    SECTION( "chopped trunk produces logs exactly once" ) {
        here.ter_set( tile, ter_str_id( "t_trunk" ) );
        guest.set_wielded_item( item( itype_id( "hatchet" ) ) );
        REQUIRE( begin( guest, "hatchet" ) );
        REQUIRE( guest.activity.id() == activity_id( "ACT_CHOP_LOGS" ) );
        guest.activity.moves_left = 1;
        complete();
        CHECK( here.ter( tile ) != ter_str_id( "t_trunk" ).id() );
        CHECK_FALSE( begin( guest, "hatchet" ) );
        const auto logs = here.i_at( tile );
        const int count = std::count_if( logs.begin(), logs.end(), []( const item &obj ) {
            return obj.typeId() == itype_id( "log" );
        } );
        CHECK( count >= 2 );
        CHECK( count <= 3 );
    }
    SECTION( "choose a tree fall direction on the peer" ) {
        here.ter_set( tile, ter_str_id( "t_tree" ) );
        guest.set_wielded_item( item( itype_id( "hatchet" ) ) );
        CHECK_FALSE( begin( guest, "hatchet" ) );
        CHECK_FALSE( begin( guest, "hatchet", 9 ) );
        REQUIRE( begin( guest, "hatchet", 1 ) );
        REQUIRE( guest.activity.id() == activity_id( "ACT_CHOP_TREE" ) );
        CHECK( guest.activity.get_value( 1 ) == 0 );
        CHECK( guest.activity.get_value( 2 ) == -1 );
        guest.activity.moves_left = 1;
        complete();
        CHECK( here.ter( tile ) == ter_str_id( "t_stump" ).id() );
    }
    SECTION( "ordinary prying keeps the original tool and terrain" ) {
        const ter_str_id original( "test_t_prying2" );
        here.ter_set( tile, original );
        guest.set_wielded_item( item( itype_id( "crowbar" ) ) );
        REQUIRE( begin( guest, "crowbar" ) );
        REQUIRE( guest.activity.id() == activity_id( "ACT_PRYING" ) );
        sim.step( 50ms, {} );
        REQUIRE( guest.activity );
        SECTION( "same tool type with a different identity" ) {
            guest.get_wielded_item().remove_item();
            guest.set_wielded_item( item( itype_id( "crowbar" ) ) );
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
            CHECK( here.ter( tile ) == original.id() );
        }
        SECTION( "different terrain with the same action" ) {
            const ter_str_id replacement( "test_t_prying3" );
            here.ter_set( tile, replacement );
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
            CHECK( here.ter( tile ) == replacement.id() );
        }
        SECTION( "finish one native attempt" ) {
            complete();
            // The native difficulty check rolls dice, even on a difficult tile.
            const auto result = here.ter( tile );
            const bool valid = result == original.id() || result == ter_str_id( "t_dirt" ).id();
            CHECK( valid );
            sim.step( 50ms, {} );
            CHECK( here.ter( tile ) == result );
        }
        CHECK_FALSE( host.activity );
    }
    SECTION( "a guest pries the selected electronic door or sealed crate exactly once" ) {
        struct recorder : event_subscriber {
            std::vector<character_id> actors;
            using event_subscriber::notify;
            void notify( const cata::event &e ) override {
                if( e.type() == event_type::triggers_alarm ) {
                    actors.push_back( e.get<character_id>( "character" ) );
                }
            }
        } alarms;
        get_event_bus().subscribe( &alarms );
        restore_on_out_of_scope restore_rng( rng_get_engine() );
        rng_set_engine_seed( 424242 );
        sim.set_room_work_clock( true );
        const bool door = GENERATE( false, true );
        CAPTURE( door );
        const ter_str_id locked( "t_door_elocked_alarm" );
        const furn_str_id sealed( "f_metal_crate_c" );
        if( door ) {
            here.ter_set( tile, locked );
        } else {
            here.furn_set( tile, sealed );
        }
        const auto sheets = [&]() {
            int n = 0;
            for( const item &it : here.i_at( tile ) ) {
                if( it.typeId() == itype_id( "sheet_metal" ) ) {
                    n += it.count();
                }
            }
            return n;
        };
        guest.str_max = guest.str_cur = 20;
        guest.set_wielded_item( item( itype_id( "crowbar" ) ) );
        REQUIRE( begin( guest, "crowbar" ) );
        REQUIRE( guest.activity.id().str() == "ACT_PRYING" );
        REQUIRE( sim.guest_activity_time( remote ) >= 2s );
        sim.step( 50ms, {} );
        REQUIRE( guest.activity );
        REQUIRE( alarms.actors.empty() );
        REQUIRE( sheets() == 0 );
        SECTION( "interruption before completion has no side effects" ) {
            guest.cancel_activity();
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
            CHECK( alarms.actors.empty() );
            CHECK( sheets() == 0 );
            CHECK( ( door ? here.ter( tile ) == locked.id() : here.furn( tile ) == sealed.id() ) );
        }
        SECTION( "completion credits the guest and does not repeat" ) {
            complete();
            for( int i = 0; i < 2; ++i ) {
                if( door ) {
                    REQUIRE( here.ter( tile ) == ter_str_id( "t_door_o" ).id() );
                    REQUIRE( alarms.actors.size() == 1 );
                    CHECK( alarms.actors.front() == guest.getID() );
                    CHECK( sheets() == 0 );
                } else {
                    REQUIRE( here.furn( tile ) == furn_str_id( "f_metal_crate_o" ).id() );
                    CHECK( alarms.actors.empty() );
                    CHECK( sheets() == 1 );
                }
                sim.step( 50ms, {} );
            }
        }
        CHECK_FALSE( host.activity );
    }
    SECTION( "pry nails" ) {
        here.ter_set( tile, ter_str_id( "test_t_prying1" ) );
        guest.set_wielded_item( item( itype_id( "crowbar" ) ) );
        REQUIRE( begin( guest, "crowbar" ) );
        REQUIRE( guest.activity.id() == activity_id( "ACT_PRYING" ) );
        complete();
        CHECK( here.ter( tile ) == ter_str_id( "t_dirt" ).id() );
    }
    SECTION( "one selected log" ) {
        const itype_id log( "log" );
        auto original = here.add_item_or_charges_ret_loc( tile, item( log ) );
        REQUIRE( original );
        guest.set_wielded_item( item( itype_id( "hatchet" ) ) );
        // A standalone simulation has no admission server to stamp the observed stack.
        CHECK_FALSE( begin( guest, "hatchet" ) );
        original->realtime_item_id = 10103002;
        REQUIRE( begin( guest, "hatchet" ) );
        REQUIRE( guest.activity.id() == activity_id( "ACT_CHOP_PLANKS" ) );
        REQUIRE( guest.activity.targets.size() == 2 );
        CHECK( guest.activity.targets.back().get_item() == original.get_item() );
        SECTION( "replace the log during work" ) {
            original.remove_item();
            here.add_item_or_charges( tile, item( log ) );
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
            REQUIRE( here.i_at( tile ).size() == 1 );
            CHECK( here.i_at( tile ).begin()->typeId() == log );
        }
        SECTION( "only the selected log is consumed" ) {
            guest.activity.moves_left = 1;
            complete();
            CHECK_FALSE( original );
            CHECK_FALSE( here.i_at( tile ).empty() );
        }
    }
    SECTION( "till with the original hoe" ) {
        here.ter_set( tile, ter_str_id( "t_dirt" ) );
        CHECK_FALSE( begin( guest, "hoe" ) );
        guest.set_wielded_item( item( itype_id( "hoe" ) ) );
        REQUIRE( begin( guest, "hoe" ) );
        CHECK( guest.activity.id() == activity_id( "ACT_CHURN" ) );
        complete();
        CHECK( here.ter( tile ) == ter_str_id( "t_dirtmound" ).id() );
    }
    SECTION( "the last fish and its personal notice belong to the angler" ) {
        const auto site = guest.pos_bub( here );
        here.ter_set( tile, ter_str_id( "t_water_moving_sh" ) );
        monster &fish = spawn_test_monster( "mon_fish_brown_trout", tile );
        here.build_map_cache( 0, true );
        here.update_visibility_cache( 0 );
        REQUIRE( host.sees( here, site ) );
        REQUIRE( here.i_at( site ).empty() );
        add_msg( "host before guest catch" );
        const auto before = Messages::size();
        {
            const scoped_player_messages personal( &guest );
            g->catch_a_monster( &fish, site, &guest, 50_hours );
        }
        const auto result = here.i_at( site );
        REQUIRE( result.size() == 1 );
        CHECK( result.begin()->is_corpse() );
        CHECK( here.i_at( host.pos_bub( here ) ).empty() );
        INFO( Messages::recent_messages( 1 ).back().second );
        CHECK( Messages::size() == before );
    }
    SECTION( "an hour of room fishing trains only the angler" ) {
        sim.set_room_work_clock( true );
        const skill_id survival( "survival" );
        guest.get_skill_level_object( survival ) = SkillLevel();
        const int host_exp = host.get_skill_level_object( survival ).exercise( true );
        here.ter_set( tile, ter_str_id( "t_water_moving_sh" ) );
        const itype_id rod( "fishing_rod_basic" );
        guest.set_wielded_item( item( rod ) );
        REQUIRE( begin( guest, rod.str() ) );
        REQUIRE( guest.activity.id() == activity_id( "ACT_FISH" ) );
        REQUIRE( guest.activity.get_value( 0 ) == 0 );
        for( int i = 0; i < 7199 && guest.activity; ++i ) {
            sim.step( 50ms, {} );
        }
        REQUIRE( guest.activity.id() == activity_id( "ACT_FISH" ) );
        CHECK( guest.activity.get_value( 0 ) == 3599 );
        CHECK( guest.get_skill_level_object( survival ).exercise( true ) == 0 );
        sim.step( 50ms, {} );
        CHECK( guest.activity.get_value( 0 ) == 0 );
        CHECK( guest.get_skill_level_object( survival ).exercise( true ) > 0 );
        CHECK( host.get_skill_level_object( survival ).exercise( true ) == host_exp );
    }
    SECTION( "fish only in the selected connected water" ) {
        const auto connected = tile + tripoint::north;
        here.ter_set( tile, ter_str_id( "t_water_moving_sh" ) );
        here.ter_set( connected, ter_str_id( "t_water_dp" ) );
        const itype_id rod( "fishing_rod_basic" );
        guest.set_wielded_item( item( rod ) );
        REQUIRE( begin( guest, rod.str() ) );
        REQUIRE( guest.activity.id() == activity_id( "ACT_FISH" ) );
        CHECK( guest.activity.placement == pos );
        CHECK( guest.activity.coord_set.count( here.get_abs( connected ) ) );
        REQUIRE( sim.guest_activity_time( remote ) );
        sim.step( 50ms, {} );
        REQUIRE( guest.activity );
        CHECK( guest.activity.get_value( 0 ) == 1 );
        sim.step( 50ms, {} );
        sim.step( 50ms, {} );
        CHECK( guest.activity.get_value( 0 ) == 4 );
        SECTION( "replacing a rod with another of the same type" ) {
            guest.set_wielded_item( item() );
            guest.set_wielded_item( item( rod ) );
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
        }
        SECTION( "the water disappears" ) {
            here.ter_set( tile, ter_str_id( "t_pavement" ) );
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
        }
        SECTION( "the native job completes" ) {
            guest.activity.moves_left = 1;
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
        }
    }
    SECTION( "only the successful planter spends a seed" ) {
        here.ter_set( tile, ter_str_id( "t_dirtmound" ) );
        const itype_id seed( "seed_wheat" );
        for( avatar *who : { &guest, &host } ) {
            REQUIRE( who->wear_item( item( itype_id( "backpack" ) ), false ) );
            item seeds( seed );
            seeds.charges = 1;
            who->i_add( seeds );
        }
        REQUIRE( begin( guest, seed.str() ) );
        CHECK( guest.activity.id() == activity_id( "ACT_PLANT_SEED" ) );
        SECTION( "another planter" ) {
            REQUIRE( begin( host, seed.str() ) );
            complete();
            CHECK( here.furn( tile ) == furn_str_id( "f_plant_seed" ).id() );
            CHECK( here.i_at( tile ).size() == 1 );
            CHECK( guest.has_charges( seed, 1 ) != host.has_charges( seed, 1 ) );
        }
        SECTION( "bed changed" ) {
            here.ter_set( tile, ter_str_id( "t_pavement" ) );
            complete();
            CHECK( guest.has_charges( seed, 1 ) );
            CHECK( here.i_at( tile ).empty() );
        }
        SECTION( "single planter" ) {
            complete();
            CHECK_FALSE( guest.has_charges( seed, 1 ) );
            CHECK( host.has_charges( seed, 1 ) );
        }
    }
}

TEST_CASE( "guest_haul_follows_only_the_selected_stacks", "[mp_job][mp_haul]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    const tripoint_bub_ms tile( 63, 60, 0 );
    host.setpos( here, tile + tripoint::west );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81996 ) );
    guest.setpos( here, tile );
    const auto pos = here.get_abs( tile );
    const auto key = std::make_pair( pos.x(), pos.y() );
    peer_map controls;
    controls.version = 1;
    item_location load = here.add_item_or_charges_ret_loc( tile, item( itype_id( "rock" ) ) );
    REQUIRE( load );
    load->realtime_item_id = 81705;
    guest.recalc_sight_limits();
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    const auto request = [&]( int seq, bool start ) {
        const auto p = guest.pos_abs();
        controls.next_action = {};
        return controls.interact( guest, R"({"sequence":)" + std::to_string( seq ) +
                                  R"(,"version":1,"haul":)" + ( start ? "true" : "false" ) +
                                  R"(,"token":0,"x":)" + std::to_string( p.x() ) +
                                  R"(,"y":)" + std::to_string( p.y() ) + "}" );
    };
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const on_out_of_scope leave( [&] { sim.detach_guest( remote ); } );
    sim.set_room_work_clock( true );
    auto &cell = controls.cells[key];
    cell.first = here.ter( tile ).id().str();
    cell.stack_ids.push_back( 81705 );
    SECTION( "stale stack list" ) {
        here.add_item_or_charges( tile, item( itype_id( "stick" ) ) );
        CHECK_FALSE( request( 1, true ) );
        CHECK_FALSE( guest.is_hauling() );
    }
    SECTION( "unchanged stack list" ) {
        const bool subset = GENERATE( true, false );
        item_location spare;
        if( subset ) {
            spare = here.add_item_or_charges_ret_loc( tile, item( itype_id( "stick" ) ) );
            inventory_session server;
            inventory_snapshot panel;
            REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
            const auto found = std::find_if( panel.details.begin(), panel.details.end(),
            []( const auto &row ) { return row.id == 81705; } );
            REQUIRE( found != panel.details.end() );
            REQUIRE( found->haulable );
            const size_t row = found - panel.details.begin();
            panel.pickup_many( { row }, true );
            server.next_request = {};
            server.handle( guest, here, panel.pending );
            REQUIRE( guest.is_hauling() );
            REQUIRE( guest.haul_list.size() == 1 );
            REQUIRE( guest.haul_list.front() == load );
        } else {
            REQUIRE( request( 1, true ) );
            spare = here.add_item_or_charges_ret_loc( tile, item( itype_id( "stick" ) ) );
        }
        CHECK( ( peer_pose::posture( guest, here ) & peer_pose::hauling ) != 0 );
        REQUIRE_FALSE( host.is_hauling() );
        REQUIRE( spare );
        SECTION( "carry only the selection between paired stairs" ) {
            const auto lower = tile + tripoint::below;
            here.ter_set( tile, ter_id( "t_stairs_down" ) );
            CHECK_FALSE( sim.guest_stairs( remote, -1 ) );
            here.ter_set( lower, ter_id( "t_stairs_up" ) );
            REQUIRE( sim.guest_stairs( remote, -1 ) );
            REQUIRE( guest.pos_abs() == here.get_abs( lower ) );
            REQUIRE( guest.activity.id().str() == "ACT_MOVE_ITEMS" );
            REQUIRE( guest.activity.get_str_value( 1 ) == "stairs" );
            sim.step( 50ms, {} );
            REQUIRE( guest.activity );
            REQUIRE( load );
            SECTION( "departure changed during the move" ) {
                here.ter_set( tile, ter_id( "t_floor" ) );
                for( int i = 0; i < 60 && guest.activity; ++i ) {
                    sim.step( 50ms, {} );
                }
                CHECK_FALSE( guest.activity );
                CHECK_FALSE( guest.is_hauling() );
                CHECK( load );
                CHECK( here.i_at( lower ).empty() );
            }
            SECTION( "reload during transfer then haul back" ) {
                {
                    const swap_map context( sim.guest_map( remote ) );
                    std::ostringstream saved;
                    JsonOut out( saved );
                    guest.activity.serialize( out );
                    player_activity restored;
                    restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
                    guest.activity = restored;
                }
                const auto finish_move = [&]() {
                    for( int i = 0; i < 80 && guest.activity; ++i ) {
                        sim.step( 50ms, {} );
                    }
                    REQUIRE_FALSE( guest.activity );
                    REQUIRE( guest.haul_list.size() == 1 );
                    REQUIRE( guest.haul_list.front() );
                    CHECK( guest.haul_list.front()->realtime_item_id == 81705 );
                    CHECK( guest.haul_list.front().pos_abs() == guest.pos_abs() );
                };
                finish_move();
                REQUIRE_FALSE( load );
                REQUIRE( sim.guest_stairs( remote, 1 ) );
                REQUIRE( guest.pos_abs() == pos );
                finish_move();
                CHECK( here.i_at( lower ).empty() );
                CHECK( here.i_at( tile ).size() == 2 );
            }
            CHECK( spare );
            CHECK( spare.pos_abs() == pos );
        }
        SECTION( "walk onto adjacent stairs, finish the first haul, then descend" ) {
            const auto top = tile + tripoint::east;
            here.ter_set( top, ter_id( "t_stairs_down" ) );
            here.ter_set( top + tripoint::below, ter_id( "t_stairs_up" ) );
            here.build_map_cache( 0, true );
            REQUIRE( sim.guest_travel( remote, here.get_abs( top ), false, -1 ) );
            player_command idle;
            for( int i = 1; i <= 160; ++i ) {
                idle.sequence = i;
                sim.step( 50ms, { { remote, idle } } );
                if( guest.posz() < 0 && !guest.activity ) {
                    break;
                }
            }
            REQUIRE( guest.pos_abs() == here.get_abs( top + tripoint::below ) );
            REQUIRE( guest.haul_list.size() == 1 );
            CHECK( guest.haul_list.front().pos_abs() == guest.pos_abs() );
            CHECK( spare );
            CHECK( here.i_at( top ).empty() );
        }
        SECTION( "move on the same level" ) {
        int seq = 0;
            const auto walk = [&]() {
                player_command move;
                move.sequence = ++seq;
                move.movement.x = 1;
                const auto old = guest.pos_abs();
                for( int i = 0; i < 20 && guest.pos_abs() == old; ++i ) {
                    sim.step( 50ms, { { remote, move } } );
                    move.sequence = ++seq;
                }
                REQUIRE( guest.pos_abs() == old + tripoint::east );
                REQUIRE( guest.activity.id().str() == "ACT_MOVE_ITEMS" );
                REQUIRE( sim.guest_activity_time( remote ) == 2s );
                REQUIRE( peer_activity_visible( guest.activity.id().str() ) );
                move.movement.x = 0;
                sim.step( 50ms, { { remote, move } } );
                for( int i = 1; i < 39; ++i ) {
                    sim.step( 50ms, {} );
                }
                REQUIRE( guest.activity );
                CHECK( here.i_at( guest.pos_bub( here ) ).empty() );
                CHECK_FALSE( host.activity );
            };
            walk();
            REQUIRE( load );
            SECTION( "removed before commit" ) {
                load.remove_item();
                sim.step( 50ms, {} );
                CHECK_FALSE( guest.activity );
                CHECK_FALSE( guest.is_hauling() );
                CHECK( here.i_at( guest.pos_bub( here ) ).empty() );
            }
            SECTION( "disconnect" ) {
                sim.detach_guest( remote );
                CHECK_FALSE( guest.is_hauling() );
                CHECK_FALSE( guest.activity );
                CHECK( load );
            }
            SECTION( "cancel before payment" ) {
                guest.cancel_activity();
                CHECK_FALSE( guest.is_hauling() );
                CHECK( load );
            }
            SECTION( "two crossings then stop" ) {
                sim.step( 50ms, {} );
                REQUIRE_FALSE( guest.activity );
                REQUIRE( guest.haul_list.size() == 1 );
                CHECK( guest.haul_list.front().pos_abs() == guest.pos_abs() );
                CHECK_FALSE( load );
                walk();
                sim.step( 50ms, {} );
                REQUIRE( guest.haul_list.size() == 1 );
                CHECK( guest.haul_list.front().pos_abs() == guest.pos_abs() );
                CHECK( guest.haul_list.front()->realtime_item_id == 81705 );
                controls.cells[{ guest.pos_abs().x(), guest.pos_abs().y() }].first = cell.first;
                REQUIRE( request( 2, false ) );
                CHECK_FALSE( guest.is_hauling() );
                CHECK( here.i_at( guest.pos_bub( here ) ).size() == 1 );
            }
            CHECK( spare );
            CHECK( spare.pos_abs() == pos );
    }
    }
}

TEST_CASE( "guest_smash_binds_to_empty_adjacent_terrain", "[mp_job][mp_bash]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    const tripoint_bub_ms tile( 63, 60, 0 );
    host.setpos( here, tile + tripoint::west );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81993 ) );
    guest.setpos( here, tile + tripoint::east );
    const auto pos = here.get_abs( tile );
    const auto key = std::make_pair( pos.x(), pos.y() );
    peer_map controls;
    controls.version = 1;
    const int mode = GENERATE( 1, 2 );
    const auto request = std::string( R"({"sequence":1,"version":1,"smash":)" ) +
                         std::to_string( mode ) + R"(,"token":0,"x":)" +
                         std::to_string( pos.x() ) + R"(,"y":)" + std::to_string( pos.y() ) + "}";
    const ter_str_id door( "t_door_o" );
    here.ter_set( tile, door );
    guest.recalc_sight_limits();
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const on_out_of_scope leave( [&] { sim.detach_guest( remote ); } );
    sim.set_room_work_clock( true );
    auto &cell = controls.cells[key];
    cell.first = door.str();
    SECTION( "remembered" ) {
        cell.remembered = true;
        CHECK_FALSE( controls.interact( guest, request ) );
    }
    SECTION( "changed after capture" ) {
        here.ter_set( tile, ter_str_id( "t_door_locked" ) );
        CHECK_FALSE( controls.interact( guest, request ) );
    }
    SECTION( "visible unchanged tile" ) {
        REQUIRE( controls.interact( guest, request ) );
        REQUIRE( guest.activity.id().str() == "ACT_BASH" );
        CHECK( peer_activity_visible( guest.activity.id().str() ) );
        CHECK( guest.activity.get_value( 0 ) == ( mode == 1 ? 1 : 0 ) );
        REQUIRE( sim.guest_activity_time( remote ) == 2s );
        CHECK_FALSE( host.activity );
        for( int i = 0; i < 20; ++i ) {
            sim.step( 50ms, {} );
        }
        REQUIRE( guest.activity );
        CHECK( guest.activity.moves_left < guest.activity.moves_total );
        REQUIRE( here.ter( tile ) == door.id() );
        SECTION( "changed during work" ) {
            const ter_str_id replacement( "t_door_locked" );
            here.ter_set( tile, replacement );
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
            CHECK( here.ter( tile ) == replacement.id() );
        }
        SECTION( "another player entered the tile" ) {
            avatar third;
            third.set_body();
            third.normalize();
            third.setID( character_id( 81994 ) );
            third.setpos( here, tile );
            REQUIRE( sim.attach_guest( player_id{ 3 }, third, 0 ) );
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
            CHECK( here.ter( tile ) == door.id() );
            sim.detach_guest( player_id{ 3 } );
        }
        SECTION( "cancel" ) {
            peer_view ui;
            ui.work = fp3d_hud::room_activity_status( sim, guest, here );
            REQUIRE( ui.work );
            ui.work_id = guest.activity.id().str();
            controls.next_action = {};
            peer_map stop;
            CHECK( stop.interact( guest, ui.cancel_request(), nullptr, nullptr, &sim ) );
            CHECK_FALSE( guest.activity );
            CHECK( here.ter( tile ) == door.id() );
        }
        SECTION( "no early settlement or repeated request" ) {
            for( int i = 0; i < 19; ++i ) {
                sim.step( 50ms, {} );
            }
            REQUIRE( guest.activity );
            CHECK( here.ter( tile ) == door.id() );
            sim.step( 50ms, {} );
            if( mode == 1 ) {
                CHECK_FALSE( guest.activity );
            } else if( guest.activity ) {
                CHECK( guest.activity.moves_left == guest.activity.moves_total );
            }
            controls.next_action = {};
            CHECK_FALSE( controls.interact( guest, request ) );
            CHECK_FALSE( host.activity );
        }
    }
}

TEST_CASE( "guest_legacy_work_recovers_without_changing_the_host", "[mp_job][mp_legacy]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 63, 64, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 82745 ) );
    guest.setpos( here, tripoint_bub_ms( 64, 64, 0 ) );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    sim.set_room_work_clock( true );
    const player_id remote{ 2 };
    const activity_id delay( "ACT_DATA_HANDLING" );
    const activity_id wait( "ACT_WAIT" );
    const int moves = guest.get_moves();
    const auto attach = [&]() {
        REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    };
    const on_out_of_scope detach( [&] { sim.detach_guest( remote ); } );
    SECTION( "obsolete actor clears only the owner's pending tasks" ) {
        const bool menu = GENERATE( true, false );
        guest.activity.deserialize( json_loader::from_string( menu ?
                                    R"({"type":"ACT_VIEW_RECIPE"})" :
                                    R"({"type":"ACT_OPEN_GATE","actor":null})" ).get_object() );
        REQUIRE( guest.activity.id() == activity_id( "ACT_MIGRATION_CANCEL" ) );
        guest.backlog.emplace_back( wait, 500 );
        host.backlog.emplace_back( wait, 600 );
        attach();
        sim.step( 50ms, {} );
        CHECK_FALSE( guest.activity );
        CHECK( guest.backlog.empty() );
        CHECK( host.backlog.size() == 1 );
        host.backlog.clear();
    }
    SECTION( "only the remainder of the old delay is resumed" ) {
        player_activity job( delay, to_moves<int>( 2_minutes ) );
        job.moves_left = to_moves<int>( 30_seconds );
        std::ostringstream saved;
        JsonOut out( saved );
        job.serialize( out );
        guest.activity.deserialize( json_loader::from_string( saved.str() ).get_object() );
        REQUIRE( guest.activity.id() == delay );
        attach();
        REQUIRE( sim.guest_activity_time( remote ) == 3s );
        SECTION( "complete on room time" ) {
            for( int i = 0; i < 59; ++i ) {
                sim.step( 50ms, {} );
            }
            REQUIRE( guest.activity.id() == delay );
            CHECK( sim.guest_activity_time( remote ) == 50ms );
            sim.step( 50ms, {} );
        }
        SECTION( "cancel on the guest's own input" ) {
            player_command stop;
            stop.sequence = 1;
            stop.combat.cancel_pressed = true;
            sim.step( 50ms, { { remote, stop } } );
            sim.step( 50ms, {} );
        }
        CHECK_FALSE( guest.activity );
    }
    SECTION( "reject a negative or inflated work balance" ) {
        guest.activity = player_activity( delay, 1000 );
        guest.activity.moves_left = GENERATE( -1, 1001 );
        attach();
        sim.step( 50ms, {} );
        CHECK_FALSE( guest.activity );
    }
    CHECK_FALSE( host.activity );
    CHECK( guest.get_moves() == moves );
}

TEST_CASE( "guest_tinder_offers_follow_reliable_map_revisions", "[mp_view][mp_field]" )
{
    fp3d_multiplayer::peer_map view;
    REQUIRE( view.apply( R"({"base":0,"version":1,"z":0,"cells":[],"fire_tinder":[[901,"file"]]})", true ) );
    REQUIRE( view.fire_tinder.size() == 1 );
    CHECK( view.fire_tinder.front().first == 901 );
    CHECK_FALSE( view.apply( R"({"base":1,"version":2,"z":0,"cells":[],"fire_tinder":[[0,"file"]]})", false ) );
    CHECK_FALSE( view.apply( R"({"base":1,"version":2,"z":0,"cells":[],"fire_tinder":[[901,"file"],[901,"file"]]})", false ) );
    CHECK( view.version == 1 );
    REQUIRE( view.apply( R"({"base":1,"version":2,"z":0,"cells":[]})", false ) );
    REQUIRE( view.fire_tinder.size() == 1 );
    REQUIRE( view.apply( R"({"base":2,"version":3,"z":0,"cells":[],"fire_tinder":[]})", false ) );
    CHECK( view.fire_tinder.empty() );
}

TEST_CASE( "guest_walks_to_work_and_binds_the_original_site_and_tool",
           "[direct_lobby][mp_approach][mp_walk_work][mp_job]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    restore_on_out_of_scope restore( calendar::turn );
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &area = get_map();
    auto &host = get_avatar();
    host.setpos( area, tripoint_bub_ms( 60, 60, 0 ) );
    const auto home = host.pos_abs();
    const tripoint_bub_ms tile( 65, 65, 0 );
    const auto pos = area.get_abs( tile );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 82743 ) );
    guest.setpos( area, tile + tripoint_rel_ms( 5, 0, 0 ) );
    guest.recalc_sight_limits();
    native_player_simulation sim( *g, area, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    sim.set_room_work_clock( true );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const on_out_of_scope leave( [&] { sim.detach_guest( remote ); } );
    player_command input;
    const auto advance = [&]( int ticks ) {
        for( int i = 0; i < ticks; ++i ) {
            ++input.sequence;
            sim.step( 50ms, { { remote, input } } );
            input.movement = {};
            input.combat = {};
        }
    };
    const auto begin = [&]( const std::string &tool = "", bool with_tinder = false ) {
        area.build_map_cache( 0, true );
        area.update_visibility_cache( 0 );
        peer_map offer;
        offer.version = 2;
        auto &cell = offer.cells[{ pos.x(), pos.y() }];
        cell.first = area.ter( tile ).id().str();
        cell.second = area.has_furn( tile ) ? area.furn( tile ).id().str() : "";
        cell.changed_at = 2;
        const auto base = string_format( R"({"sequence":3,"version":2,"token":0,"x":%d,"y":%d,)",
                                         pos.x(), pos.y() );
        const std::string action = tool.empty() ? R"("site":true})" :
                                   R"("field_tool":")" + tool + ( with_tinder ? R"(","tinder":901})" : R"("})" );
        const auto request = base + R"("approach_work":true,)" + action;
        if( with_tinder ) {
            auto stack = area.i_at( tile );
            REQUIRE( cell.capture_items( stack ) );
            auto hidden = offer;
            hidden.field_tools = { tool };
            CHECK_FALSE( hidden.interact( guest, request, nullptr, nullptr, &sim ) );
            offer.fire_tinder.emplace_back( 901, "file" );
        }
        if( !tool.empty() ) {
            auto missing = offer;
            CHECK_FALSE( missing.interact( guest, request, nullptr, nullptr, &sim ) );
            offer.field_tools = { tool };
        }
        auto near_only = offer;
        CHECK_FALSE( near_only.interact( guest, base + action, nullptr, nullptr, &sim ) );
        auto stale = offer;
        stale.cells.begin()->second.remembered = true;
        CHECK_FALSE( stale.interact( guest, request, nullptr, nullptr, &sim ) );
        REQUIRE( offer.interact( guest, request, nullptr, nullptr, &sim ) );
        CHECK_FALSE( offer.interact( guest, request, nullptr, nullptr, &sim ) );
        advance( 4 );
        REQUIRE( square_dist( guest.pos_abs(), pos ) > 1 );
        REQUIRE_FALSE( guest.activity );
    };
    const auto arrive = [&]( const char *activity ) {
        for( int i = 0; i < 110 && !guest.activity; ++i ) {
            advance( 1 );
        }
        REQUIRE( guest.activity.id().str() == activity );
        CHECK( guest.activity.placement == pos );
        CHECK( square_dist( guest.pos_abs(), pos ) == 1 );
        REQUIRE( sim.guest_activity_time( remote ) );
        CHECK( *sim.guest_activity_time( remote ) >= 2s );
    };
    const auto finish = [&] {
        for( int tick = 0; tick < 340 && guest.activity; ++tick ) {
            advance( 1 );
        }
        REQUIRE_FALSE( guest.activity );
    };
    SECTION( "carry the selected tinder on approach and spend only after ignition" ) {
        const auto fire = field_type_str_id( "fd_fire" ).id();
        area.ter_set( tile, ter_str_id( "t_pavement" ) );
        area.add_item_or_charges( tile, item( itype_id( "log" ) ) );
        guest.set_wielded_item( item( itype_id( "flint_steel" ), calendar::turn, 10 ) );
        const auto tool = guest.get_wielded_item();
        const auto charges = tool->ammo_remaining();
        REQUIRE( guest.wear_item( item( itype_id( "backpack" ) ), false ) );
        auto tinder = guest.i_add( item( itype_id( "file" ) ) );
        REQUIRE( tinder );
        tinder->realtime_item_id = 901;
        begin( "flint_steel", true );
        SECTION( "same type exchanged during approach" ) {
            tinder.remove_item();
            auto other = guest.i_add( item( itype_id( "file" ) ) );
            REQUIRE( other );
            advance( 200 );
            CHECK_FALSE( guest.activity );
            CHECK( other );
            CHECK_FALSE( area.get_field( tile, fire ) );
            CHECK( tool->ammo_remaining() == charges );
        }
        SECTION( "cancel after arrival" ) {
            arrive( "ACT_START_FIRE" );
            advance( 10 );
            input.combat.cancel_pressed = true;
            advance( 3 );
            CHECK_FALSE( guest.activity );
            CHECK( tinder );
            CHECK_FALSE( area.tinder_at( tile ) );
            CHECK_FALSE( area.get_field( tile, fire ) );
            CHECK( tool->ammo_remaining() == charges );
        }
        SECTION( "lost after arrival" ) {
            arrive( "ACT_START_FIRE" );
            tinder.remove_item();
            advance( 1 );
            CHECK_FALSE( guest.activity );
            CHECK_FALSE( area.get_field( tile, fire ) );
            CHECK( tool->ammo_remaining() == charges );
        }
        SECTION( "finish once" ) {
            arrive( "ACT_START_FIRE" );
            advance( 10 );
            REQUIRE( tinder );
            REQUIRE_FALSE( area.tinder_at( tile ) );
            finish();
            advance( 2 );
            CHECK_FALSE( tinder );
            CHECK( area.get_field( tile, fire ) != nullptr );
            CHECK( tool->ammo_remaining() == charges - 1 );
        }
    }
    SECTION( "forage with no host prompt" ) {
        const ter_id shrub( "t_underbrush" );
        area.ter_set( tile, shrub );
        begin();
        SECTION( "complete once" ) {
            arrive( "ACT_FORAGE" );
            finish();
            CHECK( area.ter( tile ) != shrub );
        }
        SECTION( "manual movement" ) {
            input.movement.y = 1;
        }
        SECTION( "cancel" ) {
            input.combat.cancel_pressed = true;
        }
        SECTION( "loading or disconnect" ) {
            sim.set_guest_active( remote, false );
            sim.step( 50ms, {} );
            sim.set_guest_active( remote, true );
        }
        SECTION( "same terrain replaced" ) {
            area.ter_set( tile, ter_id( "t_floor" ) );
            area.ter_set( tile, shrub );
        }
        SECTION( "a stack appears" ) {
            area.add_item_or_charges( tile, item( itype_id( "rock" ) ) );
        }
        const auto expected = area.ter( tile );
        advance( 120 );
        CHECK_FALSE( guest.activity );
        CHECK( area.ter( tile ) == expected );
    }
    SECTION( "clear rubble" ) {
        guest.set_mutation( trait_id( "BURROW" ) );
        area.furn_set( tile, furn_id( "f_rubble" ) );
        begin();
        arrive( "ACT_CLEAR_RUBBLE" );
        SECTION( "finish" ) {
            finish();
            CHECK_FALSE( area.has_furn( tile ) );
        }
        SECTION( "cancel the active task through the menu" ) {
            peer_map controls;
            REQUIRE( controls.interact( guest, R"({"sequence":4,"cancel":"ACT_CLEAR_RUBBLE"})" ) );
            advance( 150 );
            CHECK_FALSE( guest.activity );
            CHECK( area.furn( tile ) == furn_id( "f_rubble" ) );
        }
    }
    SECTION( "a changed gate cannot be toggled back by a pending walk" ) {
        const auto post = tile + tripoint::north;
        const auto gate = post + tripoint::east;
        area.ter_set( tile, ter_id( "t_gates_mech_control" ) );
        area.ter_set( post, ter_id( "t_wall" ) );
        area.ter_set( gate, ter_id( "t_door_metal_locked" ) );
        area.ter_set( gate + tripoint::east, ter_id( "t_wall" ) );
        begin();
        area.ter_set( gate, ter_id( "t_floor" ) );
        advance( 120 );
        CHECK_FALSE( guest.activity );
        CHECK( area.ter( gate ) == ter_id( "t_floor" ) );
    }
    SECTION( "the planted seed must survive the walk" ) {
        item planted( itype_id( "seed_carrot" ) );
        planted.set_flag( flag_id( "HIDDEN_ITEM" ) );
        area.add_item( tile, planted );
        area.furn_set( tile, furn_id( "f_plant_harvest" ) );
        begin();
        SECTION( "harvest" ) {
            arrive( "ACT_HARVEST" );
            finish();
            CHECK_FALSE( area.has_furn( tile ) );
            CHECK_FALSE( area.i_at( guest.pos_bub( area ) ).empty() );
        }
        SECTION( "a second walker competes for the same crop" ) {
            avatar rival;
            rival.set_body();
            rival.normalize();
            rival.setID( character_id( 82744 ) );
            rival.setpos( area, tile + tripoint_rel_ms( -5, 0, 0 ) );
            rival.recalc_sight_limits();
            const player_id b{ 3 };
            REQUIRE( sim.attach_guest( b, rival, 0 ) );
            const on_out_of_scope detach( [&] { sim.detach_guest( b ); } );
            peer_map view;
            view.version = 1;
            view.cells[{ pos.x(), pos.y() }] = { area.ter( tile ).id().str(), "f_plant_harvest", "" };
            const auto request = string_format(
                                     R"({"sequence":1,"version":1,"token":0,"x":%d,"y":%d,"site":true,"approach_work":true})",
                                     pos.x(), pos.y() );
            REQUIRE( view.interact( rival, request, nullptr, nullptr, &sim ) );
            bool together = false;
            for( int i = 0; i < 190; ++i ) {
                ++input.sequence;
                sim.step( 50ms, { { remote, input }, { b, input } } );
                together |= guest.activity && rival.activity;
            }
            CHECK( together );
            CHECK_FALSE( guest.activity );
            CHECK_FALSE( rival.activity );
            CHECK_FALSE( area.has_furn( tile ) );
            CHECK( area.i_at( guest.pos_bub( area ) ).empty() != area.i_at( rival.pos_bub( area ) ).empty() );
            CHECK( area.i_at( host.pos_bub( area ) ).empty() );
        }
        SECTION( "identical crop replacement" ) {
            area.i_clear( tile );
            area.add_item( tile, planted );
            advance( 120 );
            CHECK_FALSE( guest.activity );
            CHECK( area.furn( tile ) == furn_id( "f_plant_harvest" ) );
        }
    }
    SECTION( "chop with the offered tool" ) {
        area.ter_set( tile, ter_id( "t_trunk" ) );
        guest.set_wielded_item( item( itype_id( "hatchet" ) ) );
        begin( "hatchet" );
        SECTION( "begin work" ) {
            arrive( "ACT_CHOP_LOGS" );
            input.combat.cancel_pressed = true;
            advance( 2 );
        }
        SECTION( "identical tool replacement" ) {
            guest.get_wielded_item().remove_item();
            guest.set_wielded_item( item( itype_id( "hatchet" ) ) );
            advance( 120 );
        }
        CHECK_FALSE( guest.activity );
        CHECK( area.ter( tile ) == ter_id( "t_trunk" ) );
    }
    CHECK_FALSE( host.activity );
    CHECK( host.pos_abs() == home );
}

TEST_CASE( "guest_terrain_work_requires_the_same_reachable_site",
           "[direct_lobby][mp_guest][mp_job]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    const tripoint_bub_ms tile( 63, 60, 0 );
    host.setpos( here, tile + tripoint::west );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81743 ) );
    guest.setpos( here, tile + tripoint::east );
    const auto pos = here.get_abs( tile );
    const auto key = std::make_pair( pos.x(), pos.y() );
    peer_map controls;
    controls.version = 1;
    const auto request = std::string( R"({"sequence":1,"version":1,"site":true,"token":0,"x":)" ) +
                         std::to_string( pos.x() ) + R"(,"y":)" + std::to_string( pos.y() ) + "}";
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const auto start = [&]() {
        here.build_map_cache( 0, true );
        here.update_visibility_cache( 0 );
        auto &cell = controls.cells[key];
        cell.first = here.ter( tile ).id().str();
        cell.second = here.has_furn( tile ) ? here.furn( tile ).id().str() : "";
        REQUIRE( controls.interact( guest, request ) );
        REQUIRE( guest.activity );
        CHECK_FALSE( host.activity );
        REQUIRE( sim.guest_activity_time( remote ) );
        const int left = guest.activity.moves_left;
        sim.step( 50ms, {} );
        REQUIRE( guest.activity );
        CHECK( guest.activity.moves_left < left );
    };
    SECTION( "a shared gate must not toggle back on a second completion" ) {
        sim.set_room_work_clock( true );
        const auto post = tile + tripoint::north;
        const auto first = post + tripoint::east;
        const auto second = first + tripoint::east;
        const ter_str_id door( "t_door_metal_locked" );
        const ter_str_id floor( "t_floor" );
        here.ter_set( tile, ter_str_id( "t_gates_mech_control" ) );
        here.ter_set( post, ter_str_id( "t_wall" ) );
        here.ter_set( first, door );
        here.ter_set( second, door );
        here.ter_set( second + tripoint::east, ter_str_id( "t_wall" ) );
        start();
        REQUIRE( guest.activity.id().str() == "ACT_OPEN_GATE" );
        SECTION( "the control is removed" ) {
            here.ter_set( tile, floor );
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
            CHECK( here.ter( first ) == door.id() );
        }
        SECTION( "someone else opens the gate before the pull finishes" ) {
            const player_activity retry( open_gate_activity_actor( 1800, tile ) );
            std::ostringstream saved;
            JsonOut out( saved );
            guest.activity.serialize( out );
            player_activity restored;
            restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
            CHECK( restored.can_resume_with( retry, guest ) );
            here.ter_set( first, floor );
            here.ter_set( second, floor );
            CHECK_FALSE( restored.can_resume_with( retry, guest ) );
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
        }
        SECTION( "two players start through the same control" ) {
            peer_map other;
            other.version = controls.version;
            other.cells = controls.cells;
            REQUIRE( other.interact( host, request ) );
        }
        SECTION( "one player opens the gate" ) {
            CHECK( sim.guest_activity_time( remote ) == 1950ms );
        }
        for( int i = 0; i < 100 && ( guest.activity || host.activity ); ++i ) {
            sim.step( 50ms, {} );
        }
        CHECK_FALSE( guest.activity );
        CHECK_FALSE( host.activity );
        if( here.ter( tile ) == ter_str_id( "t_gates_mech_control" ).id() ) {
            CHECK( here.ter( first ) == floor.id() );
            CHECK( here.ter( second ) == floor.id() );
        }
    }
    SECTION( "safe work is tied to this tool and the unchanged site" ) {
        const furn_str_id locked( "f_safe_l" );
        here.furn_set( tile, locked );
        const itype_id tool( "stethoscope" );
        guest.set_wielded_item( item( tool ) );
        sim.set_room_work_clock( true );
        start();
        REQUIRE( guest.activity.id() == activity_id( "ACT_CRACKING" ) );
        CHECK( peer_activity_visible( guest.activity.id().str() ) );
        REQUIRE( guest.activity.targets.size() == 1 );
        auto loc = guest.get_wielded_item();
        CHECK( guest.activity.targets.front() == loc );
        SECTION( "replace with the same type" ) {
            loc.remove_item();
            guest.set_wielded_item( item( tool ) );
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
            CHECK( here.furn( tile ).id() == locked );
        }
        SECTION( "another player removes the furniture" ) {
            here.furn_set( tile, furn_str_id( "f_chair" ) );
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
            CHECK( here.furn( tile ).id().str() == "f_chair" );
        }
        SECTION( "finish and replay" ) {
            guest.activity.moves_left = 1;
            for( int i = 1; i < 39; ++i ) {
                sim.step( 50ms, {} );
            }
            REQUIRE( guest.activity );
            CHECK( here.furn( tile ).id() == locked );
            sim.step( 50ms, {} );
            REQUIRE_FALSE( guest.activity );
            CHECK( here.furn( tile ).id().str() == "f_safe_c" );
            controls.next_action = {};
            CHECK_FALSE( controls.interact( guest, request ) );
            CHECK( loc );
        }
    }
    SECTION( "seasonal gathering follows the guest and the current harvest" ) {
        sim.set_room_work_clock( true );
        // Change the season without making the simulation update months of hunger and sleep.
        const auto initial = calendar::initial_season;
        const bool eternal = calendar::eternal_season();
        const on_out_of_scope restore( [&] {
            calendar::set_eternal_season( eternal );
            calendar::initial_season = initial;
            calendar::turn += 1_turns;
        } );
        calendar::set_eternal_season( true );
        calendar::initial_season = AUTUMN;
        calendar::turn += 1_turns;
        const ter_str_id tree( "t_tree" );
        here.ter_set( tile, tree );
        start();
        REQUIRE( guest.activity.get_str_value( 0 ) == "realtime_single_gather" );
        SECTION( "the season ends before completion" ) {
            calendar::initial_season = WINTER;
            calendar::turn += 1_turns;
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
            CHECK( here.ter( tile ).id() == tree );
            CHECK( here.i_at( guest.pos_bub() ).empty() );
            controls.next_action = {};
            peer_map winter;
            winter.version = controls.version;
            winter.cells = controls.cells;
            CHECK_FALSE( winter.interact( guest, request ) );
        }
        SECTION( "a short harvest takes at least two seconds and belongs to the worker" ) {
            const bool faster = GENERATE( false, true );
            CAPTURE( faster );
            for( int i = 1; i < 39; ++i ) {
                if( faster && i == 15 ) {
                    guest.set_speed_base( 180 );
                }
                sim.step( 50ms, {} );
            }
            REQUIRE( guest.activity );
            CHECK( here.ter( tile ).id() == tree );
            CAPTURE( guest.get_speed(), guest.activity.moves_total, guest.activity.moves_left );
            REQUIRE( sim.guest_activity_time( remote ) );
            CHECK( *sim.guest_activity_time( remote ) == 50ms );
            sim.step( 50ms, {} );
            CAPTURE( guest.activity.moves_left );
            CHECK_FALSE( guest.activity );
            CHECK( here.ter( tile ).id().str() == "t_tree_harvested" );
            CHECK( here.i_at( host.pos_bub() ).empty() );
            const auto drops = here.i_at( guest.pos_bub() );
            REQUIRE_FALSE( drops.empty() );
            CHECK( drops.begin()->typeId().str() == "acorns" );
        }
    }
    SECTION( "seasonal furniture still requires the worker's tool at completion" ) {
        const auto saved_time = calendar::turn;
        const on_out_of_scope restore( [&] { calendar::turn = saved_time; } );
        sim.set_room_work_clock( true );
        calendar::turn = calendar::turn_zero + 12_hours;
        const furn_str_id kelp( "f_kelp_sugar" );
        here.furn_set( tile, kelp );
        guest.set_wielded_item( item( itype_id( "scissors" ) ) );
        start();
        REQUIRE( guest.activity.get_str_value( 0 ) == "realtime_single_gather" );
        guest.set_wielded_item( item( itype_id( "rock" ) ) );
        sim.step( 50ms, {} );
        CHECK_FALSE( guest.activity );
        CHECK( here.furn( tile ).id() == kelp );
        CHECK( here.i_at( guest.pos_bub() ).empty() );
    }
    SECTION( "two workers cannot harvest one crop twice" ) {
        item planted( itype_id( "seed_carrot" ) );
        planted.set_flag( flag_id( "HIDDEN_ITEM" ) );
        here.add_item( tile, planted );
        here.furn_set( tile, furn_str_id( "f_plant_harvest" ) );
        start();
        CHECK( guest.activity.id() == activity_id( "ACT_HARVEST" ) );
        peer_map other;
        other.version = controls.version;
        other.cells = controls.cells;
        REQUIRE( other.interact( host, request ) );
        for( int i = 0; i < 160 && ( guest.activity || host.activity ); ++i ) {
            sim.step( 50ms, {} );
        }
        CHECK_FALSE( guest.activity );
        CHECK_FALSE( host.activity );
        CHECK( here.furn( tile ) != furn_str_id( "f_plant_harvest" ).id() );
        // Native crop output lands at the worker's feet. Only one worker
        // should receive the result, even if both requests were accepted.
        CHECK( here.i_at( tile ).empty() );
        CHECK( here.i_at( guest.pos_bub() ).empty() != here.i_at( host.pos_bub() ).empty() );
        CHECK_FALSE( controls.interact( guest, request ) );
    }
    SECTION( "shrub" ) {
        here.ter_set( tile, ter_str_id( "t_underbrush" ) );
        start();
        CHECK( guest.activity.id() == activity_id( "ACT_FORAGE" ) );
        for( int i = 0; i < 150 && guest.activity; ++i ) {
            sim.step( 50ms, {} );
        }
        CHECK_FALSE( guest.activity );
        CHECK( here.ter( tile ) != ter_str_id( "t_underbrush" ).id() );
    }
    SECTION( "replaced rubble" ) {
        guest.set_mutation( trait_id( "BURROW" ) );
        here.furn_set( tile, furn_str_id( "f_rubble" ) );
        start();
        here.furn_set( tile, furn_str_id( "f_chair" ) );
        sim.step( 50ms, {} );
        CHECK_FALSE( guest.activity );
        CHECK( here.furn( tile ) == furn_str_id( "f_chair" ).id() );
    }
    sim.detach_guest( remote );
}

TEST_CASE( "multiplayer_guest_door_operates_only_at_valid_reach", "[direct_lobby][mp_view]" )
{
    using namespace fp3d_multiplayer;
    clear_map();
    clear_avatar();
    auto &here = get_map();
    const tripoint_bub_ms tile( 62, 60, 0 );
    get_avatar().setpos( here, tripoint_bub_ms( 58, 60, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setpos( here, tile + tripoint::east );
    here.ter_set( tile, ter_id( "t_door_c" ) );
    here.build_map_cache( 0, true );
    auto &tracker = get_creature_tracker();
    const bool projection = tracker.continuous_projection();
    const on_out_of_scope restore( [&] { tracker.set_continuous_projection( projection ); } );
    tracker.set_continuous_projection( true );
    const auto pos = here.get_abs( tile );
    const auto key = std::make_pair( pos.x(), pos.y() );
    peer_map first;
    first.version = 1;
    first.cells[key] = { "t_door_c", "", "", 0, 1 };
    auto closing = first;
    auto outside = first;
    const auto request = std::string( R"({"sequence":1,"version":1,"token":0,"x":)" ) +
                         std::to_string( pos.x() ) + R"(,"y":)" + std::to_string( pos.y() ) + "}";
    CHECK_FALSE( outside.interact( get_avatar(), request ) );
    first.version = 8;
    first.cells[key].changed_at = 2;
    CHECK_FALSE( first.interact( guest, request ) );
    first.cells[key].changed_at = 1;
    REQUIRE( first.interact( guest, request ) );
    CHECK( here.ter( tile ) == ter_id( "t_door_o" ) );
    closing.cells[key] = { "t_door_o", "", "", 0, 2 };
    REQUIRE( closing.interact( guest, request ) );
    CHECK( here.ter( tile ) == ter_id( "t_door_c" ) );
    clear_map();
}

TEST_CASE( "shared_inventory_refresh_preserves_identity_and_rejects_old_row_clicks",
           "[direct_lobby][mp_item]" )
{
    using namespace fp3d_multiplayer;
    clear_map();
    clear_avatar();
    auto &here = get_map();
    const tripoint_bub_ms tile( 62, 60, 0 );
    avatar first;
    avatar second;
    for( auto *who : { &first, &second } ) {
        who->set_body();
        who->normalize();
        who->setpos( here, tile );
    }
    here.ter_set( tile, ter_id( "t_floor" ) );
    here.build_map_cache( 0, true );
    item bag( itype_id( "backpack" ) );
    bag.realtime_item_id = 5000000000ULL;
    item stone( itype_id( "rock" ) );
    stone.realtime_item_id = bag.realtime_item_id + 1;
    stone.set_var( "private_test_value", "never_send_this_value" );
    REQUIRE( bag.put_in( stone, pocket_type::CONTAINER ).success() );
    item fruit( itype_id( "apple" ) );
    fruit.realtime_item_id = bag.realtime_item_id + 2;
    REQUIRE( bag.put_in( fruit, pocket_type::CONTAINER ).success() );
    here.add_item_or_charges( tile, bag );
    inventory_session a;
    inventory_session b;
    inventory_snapshot left;
    inventory_snapshot right;
    const auto opened = a.handle( first, here, "open" );
    REQUIRE( opened.find( "never_send_this_value" ) == std::string::npos );
    REQUIRE( left.read( opened ) );
    REQUIRE( right.read( b.handle( second, here, "open" ) ) );
    REQUIRE( right.details.size() == 3 );
    REQUIRE( right.details[0].id == bag.realtime_item_id );
    REQUIRE( b.handle( second, here, "items:0" ).empty() );
    const size_t target = right.details[1].id == stone.realtime_item_id ? 1 : 2;
    REQUIRE( right.details[target].id == stone.realtime_item_id );
    left.request( target, "pickup" );
    right.request( target, "pickup" );
    const auto delayed = right.pending;
    right.pending.clear();
    a.next_request = {};
    inventory_snapshot picked;
    REQUIRE( picked.read( a.handle( first, here, left.pending ) ) );
    REQUIRE( picked.feedback.empty() );
    REQUIRE( first.has_amount( itype_id( "rock" ), 1 ) );
    b.next_items = {};
    const auto delta = b.handle( second, here, "items:0" );
    REQUIRE( delta.compare( 0, 6, "items:" ) == 0 );
    REQUIRE( right.read_items( delta ) );
    std::set<size_t> selected{ 1, 2 };
    auto shown = std::move( right.view );
    REQUIRE( right.apply_items( shown, selected ) );
    REQUIRE( shown.entries.size() == 2 );
    CHECK( selected == std::set<size_t>{ 1 } );
    CHECK( right.details[1].id == fruit.realtime_item_id );
    CHECK_FALSE( right.read_items( delta ) );
    b.next_items = {};
    CHECK( b.handle( second, here, "items:1" ).empty() );
    b.next_request = {};
    inventory_snapshot rejected;
    REQUIRE( rejected.read( b.handle( second, here, delayed ) ) );
    CHECK_FALSE( rejected.feedback.empty() );
    CHECK_FALSE( second.has_amount( itype_id( "rock" ), 1 ) );
    CHECK_FALSE( second.has_amount( itype_id( "apple" ), 1 ) );
    REQUIRE( rejected.details.size() == 2 );
    CHECK_FALSE( rejected.read_items( delta ) );
    REQUIRE( b.items[1] );
    b.items[1]->set_relative_rot( 0.5 );
    b.next_items = {};
    REQUIRE( rejected.read_items( b.handle( second, here, "items:0" ) ) );
    REQUIRE( rejected.apply_items( shown, selected ) );
    CHECK( rejected.details[1].rot > 0.49 );
    rejected.request( 1, "pickup" );
    b.next_request = {};
    inventory_snapshot finished;
    REQUIRE( finished.read( b.handle( second, here, rejected.pending ) ) );
    CHECK( finished.feedback.empty() );
    CHECK( second.has_amount( itype_id( "apple" ), 1 ) );
    clear_map();
}

TEST_CASE( "open_character_sheet_tracks_only_the_owning_guest_health", "[direct_lobby][mp_health]" )
{
    using namespace fp3d_multiplayer;
    clear_map();
    clear_avatar();
    auto &here = get_map();
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setpos( here, tripoint_bub_ms( 61, 61, 0 ) );
    const bodypart_id left( "arm_l" );
    const bodypart_id right( "arm_r" );
    const auto other_hp = get_avatar().get_part_hp_cur( left );
    inventory_session server;
    inventory_snapshot panel;
    REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
    const auto skills = panel.profile.skills.size();
    const auto original = panel.profile.body.at( right ).current;
    const auto base = panel.revision;
    REQUIRE( skills > 0 );
    guest.set_part_hp_cur( left, 7 );
    guest.add_effect( efftype_id( "bleed" ), 5_minutes, left );
    guest.set_stamina( 500 );
    guest.oxygen = 3;
    guest.set_pain( 25 );
    const auto health = server.handle( guest, here, "health:0" );
    REQUIRE( health.compare( 0, 7, "health:" ) == 0 );
    REQUIRE( panel.read_health( health ) );
    CHECK( panel.revision == base );
    CHECK( panel.item_revision == 0 );
    CHECK( panel.profile.skills.size() == skills );
    CHECK( panel.profile.oxygen == 3 );
    CHECK( panel.profile.oxygen_max == guest.get_oxygen_max() );
    CHECK( panel.profile.pain == guest.get_perceived_pain() );
    CHECK( panel.profile.stamina == guest.get_stamina() );
    CHECK( panel.profile.body.at( left ).current == 7 );
    CHECK( panel.profile.body.at( left ).bleeding > 0 );
    CHECK( panel.profile.body.at( right ).current == original );
    CHECK( panel.profile.body.at( right ).bleeding == 0 );
    CHECK( get_avatar().get_part_hp_cur( left ) == other_hp );
    CHECK_FALSE( panel.read_health( health ) );
    server.next_health = {};
    CHECK( server.handle( guest, here, "health:1" ).empty() );
    guest.remove_effect( efftype_id( "bleed" ) );
    guest.oxygen = guest.get_oxygen_max();
    guest.set_part_hp_cur( left, 11 );
    server.next_health = {};
    const auto recovery = server.handle( guest, here, "health:1" );
    REQUIRE( panel.read_health( recovery ) );
    CHECK( panel.profile.body.at( left ).bleeding == 0 );
    CHECK( panel.profile.body.at( left ).current == 11 );
    CHECK( panel.profile.oxygen == panel.profile.oxygen_max );
    CHECK_FALSE( panel.read_health( health ) );
    server.next_request = {};
    inventory_snapshot reopened;
    REQUIRE( reopened.read( server.handle( guest, here, "open" ) ) );
    CHECK_FALSE( reopened.read_health( recovery ) );
    clear_map();
}

TEST_CASE( "guest_inventory_actions_use_only_current_personal_items", "[direct_lobby][mp_view]" )
{
    using namespace fp3d_multiplayer;
    clear_map();
    clear_avatar();
    auto &here = get_map();
    const tripoint_bub_ms tile( 62, 60, 0 );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setpos( here, tile );
    here.ter_set( tile, ter_id( "t_floor" ) );
    here.build_map_cache( 0, true );
    here.add_item_or_charges( tile, item( itype_id( "rock" ) ) );
    fp3d_inventory::hotbar bar;
    const fp3d_inventory::scoped_hotbar use( bar );
    inventory_session server;
    inventory_snapshot ground;
    REQUIRE( ground.read( server.handle( guest, here, "open" ) ) );
    CHECK( ground.profile.name == guest.get_name() );
    CHECK( ground.profile.stamina == guest.get_stamina() );
    CHECK( ground.profile.parts == guest.get_all_body_parts() );
    CHECK( ground.profile.current[0] == guest.get_str() );
    CHECK_FALSE( ground.profile.skills.empty() );
    REQUIRE( ground.details.size() == 1 );
    REQUIRE( ground.view.entries.front().nearby );
    ground.request( 0, "pickup" );
    server.next_request = {};
    inventory_snapshot carried;
    REQUIRE( carried.read( server.handle( guest, here, ground.pending ) ) );
    CHECK( carried.feedback.empty() );
    CHECK( here.i_at( tile ).empty() );
    REQUIRE( carried.details.size() == 1 );
    CHECK_FALSE( carried.view.entries.front().nearby );
    carried.request( 0, "bind", 4 );
    server.next_request = {};
    inventory_snapshot bound;
    REQUIRE( bound.read( server.handle( guest, here, carried.pending ) ) );
    CHECK( bound.feedback.empty() );
    CHECK( fp3d_inventory::slot_icons( guest )[4].id == "rock" );
    server.next_request = {};
    inventory_snapshot stale;
    REQUIRE( stale.read( server.handle( guest, here, carried.pending ) ) );
    CHECK_FALSE( stale.feedback.empty() );
    CHECK_FALSE( get_avatar().has_amount( itype_id( "rock" ), 1 ) );
    clear_map();
}

TEST_CASE( "room_death_settles_once_and_preserves_the_character", "[direct_lobby][mp_respawn]" )
{
    using namespace fp3d_multiplayer;
    const bool keep = GENERATE( false, true );
    CAPTURE( keep );
    clear_map();
    clear_avatar();
    auto &area = get_map();
    const tripoint_bub_ms site( 65, 65, 0 );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setpos( area, site );
    guest.str_max = 11;
    guest.set_skill_level( skill_id( "survival" ), 3 );
    guest.set_value( "room_test", "yes" );
    item bag( itype_id( "backpack" ) );
    item rock( itype_id( "rock" ) );
    rock.realtime_item_id = 12345;
    bag.force_insert_item( rock, pocket_type::CONTAINER );
    REQUIRE( guest.wear_item( bag, false ) );
    guest.set_wielded_item( item( itype_id( "apple" ) ) );
    CHECK_FALSE( settle_death( guest, area, keep ) );
    CHECK_FALSE( recover_for_respawn( guest ) );
    guest.set_part_hp_cur( bodypart_id( "arm_l" ), 0 );
    guest.add_effect( efftype_id( "bleed" ), 1_hours, bodypart_id( "arm_l" ) );
    guest.set_stamina( 70 );
    guest.oxygen = 0;
    guest.stomach.empty();
    guest.guts.empty();
    guest.set_hunger( 300 );
    guest.activity_history.debug_set_tracker( 100000 );
    guest.set_thirst( 300 );
    guest.set_sleepiness( 400 );
    guest.set_pain( 60 );
    guest.set_part_hp_cur( bodypart_id( "torso" ), 0 );
    REQUIRE( guest.is_dead_state() );
    REQUIRE( settle_death( guest, area, keep ) );
    REQUIRE( awaiting_respawn( guest ) );
    REQUIRE( settle_death( guest, area, !keep ) );
    CHECK( guest.is_dead_state() );
    const auto count = []( const auto &holder ) {
        std::set<std::string> types;
        holder.visit_items( [&]( const item *it, const item * ) {
            if( it->typeId() == itype_id( "rock" ) ) {
                CHECK( it->realtime_item_id == 12345 );
            }
            types.insert( it->typeId().str() );
            return VisitResponse::NEXT;
        } );
        return types;
    };
    const auto carried = count( guest );
    CHECK( carried.count( "backpack" ) == static_cast<size_t>( keep ) );
    CHECK( carried.count( "rock" ) == static_cast<size_t>( keep ) );
    CHECK( carried.count( "apple" ) == static_cast<size_t>( keep ) );
    auto ground = area.i_at( site );
    if( keep ) {
        CHECK( ground.empty() );
    } else {
        REQUIRE( ground.size() == 1 );
        REQUIRE( ground.begin()->is_corpse() );
        const auto dropped = count( *ground.begin() );
        CHECK( dropped.count( "backpack" ) == 1 );
        CHECK( dropped.count( "rock" ) == 1 );
        CHECK( dropped.count( "apple" ) == 1 );
    }
    REQUIRE( recover_for_respawn( guest ) );
    CHECK_FALSE( awaiting_respawn( guest ) );
    CHECK_FALSE( recover_for_respawn( guest ) );
    CHECK_FALSE( guest.is_dead_state() );
    CHECK( guest.str_max == 11 );
    CHECK( guest.get_skill_level( skill_id( "survival" ) ) == 3 );
    CHECK( guest.maybe_get_value( "room_test" ) != nullptr );
    CHECK( count( guest ) == carried );
    CHECK_FALSE( guest.has_effect( efftype_id( "bleed" ) ) );
    CHECK( guest.get_pain() == 0 );
    CHECK( guest.get_thirst() == 0 );
    CHECK( guest.get_hunger() == 0 );
    CHECK( guest.activity_history.debug_get_tracker() == 0 );
    REQUIRE( guest.stomach.contains() > 0_ml );
    CHECK( guest.guts.get_calories() > 0 );
    CHECK( guest.get_sleepiness() == 0 );
    CHECK( guest.oxygen == guest.get_oxygen_max() );
    CHECK( guest.get_stamina() == guest.get_stamina_max() );
    for( const auto &bp : guest.get_all_body_parts() ) {
        CHECK( guest.get_part_hp_cur( bp ) == guest.get_part_hp_max( bp ) );
    }
    guest.update_stomach( calendar::turn, calendar::turn + 5_minutes );
    CHECK( guest.get_hunger() < 5 );
    clear_map();
}

TEST_CASE( "multiplayer_inventory_keeps_native_pockets", "[direct_lobby][mp_view]" )
{
    using namespace fp3d_multiplayer;
    clear_map();
    clear_avatar();
    auto &here = get_map();
    auto &guest = get_avatar();
    item bag( itype_id( "backpack" ) );
    bag.force_insert_item( item( itype_id( "rock" ) ), pocket_type::CONTAINER );
    REQUIRE( guest.wear_item( bag, false ) );
    inventory_session server;
    inventory_snapshot client;
    const auto payload = server.handle( guest, here, "open" );
    REQUIRE( client.read( payload ) );
    REQUIRE( client.details.size() == 2 );
    REQUIRE( client.view.groups.front().entries.size() == 1 );
    REQUIRE_FALSE( client.details[0].pockets.empty() );
    const auto &pocket = client.view.groups.at( client.details[0].pockets.front() );
    CHECK( pocket.capacity_l > 0 );
    CHECK( pocket.used_l > 0 );
    REQUIRE( pocket.entries.size() == 1 );
    CHECK( client.details.at( pocket.entries.front() ).sprite == "rock" );
    const auto pos = payload.rfind( ']' );
    REQUIRE( pos != std::string::npos );
    for( const int child : { 0, 1, 99 } ) {
        inventory_snapshot invalid;
        auto bad = payload;
        bad.insert( pos, R"(,[0,8,"invalid",false,1,0,false,[)" + std::to_string( child ) + R"(],"",false])" );
        CHECK_FALSE( invalid.read( bad ) );
    }
    clear_avatar();
    clear_map();
}

TEST_CASE( "multiplayer_pocket_insert_checks_target_and_revision", "[direct_lobby][mp_view]" )
{
    using namespace fp3d_multiplayer;
    clear_map();
    clear_avatar();
    auto &here = get_map();
    avatar guest;
    guest.set_body();
    guest.normalize();
    const tripoint_bub_ms tile( 62, 60, 0 );
    guest.setpos( here, tile );
    here.ter_set( tile, ter_id( "t_floor" ) );
    here.build_map_cache( 0, true );
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    tracker.set_continuous_projection( true );
    const on_out_of_scope reset( [&] { tracker.set_continuous_projection( previous ); } );
    REQUIRE( guest.wear_item( item( itype_id( "backpack" ) ), false ) );
    here.add_item_or_charges( tile, item( itype_id( "rock" ) ) );
    inventory_session server;
    inventory_snapshot client;
    REQUIRE( client.read( server.handle( guest, here, "open" ) ) );
    REQUIRE( client.details.size() == 2 );
    REQUIRE_FALSE( client.details.front().pockets.empty() );
    const auto pocket = client.view.groups.at( client.details.front().pockets.front() ).pocket_index;
    client.request( 1, "insert", 0, 9999 );
    inventory_snapshot rejected;
    server.next_request = {};
    REQUIRE( rejected.read( server.handle( guest, here, client.pending ) ) );
    CHECK_FALSE( rejected.feedback.empty() );
    REQUIRE( here.i_at( tile ).size() == 1 );
    rejected.request( 1, "insert", 0, pocket );
    server.next_request = {};
    inventory_snapshot moved;
    REQUIRE( moved.read( server.handle( guest, here, rejected.pending ) ) );
    CHECK( moved.feedback.empty() );
    CHECK( moved.weight > client.weight );
    CHECK_FALSE( guest.activity );
    CHECK( here.i_at( tile ).empty() );
    REQUIRE( moved.details.size() == 2 );
    CHECK_FALSE( moved.view.entries.back().nearby );
    CHECK( moved.view.groups.at( moved.details.front().pockets.front() ).entries.size() == 1 );
    server.next_request = {};
    inventory_snapshot replay;
    REQUIRE( replay.read( server.handle( guest, here, rejected.pending ) ) );
    CHECK_FALSE( replay.feedback.empty() );
    CHECK( replay.details.size() == 2 );
    here.add_item_or_charges( tile, item( itype_id( "rock" ) ) );
    server.next_request = {};
    inventory_snapshot before;
    REQUIRE( before.read( server.handle( guest, here, "open" ) ) );
    REQUIRE( before.details.size() == 3 );
    before.request( 2, "insert", 0, pocket );
    here.i_clear( tile );
    server.next_request = {};
    inventory_snapshot gone;
    REQUIRE( gone.read( server.handle( guest, here, before.pending ) ) );
    CHECK_FALSE( gone.feedback.empty() );
    CHECK( gone.details.size() == 2 );
    clear_map();
}

TEST_CASE( "multiplayer_guest_craft_checks_batch_and_consumes_once", "[direct_lobby][mp_view]" )
{
    using namespace fp3d_multiplayer;
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    avatar guest;
    guest.set_body();
    guest.normalize();
    const tripoint_bub_ms tile( 65, 65, 0 );
    guest.setpos( here, tile );
    const recipe_id id( "makeshift_crowbar_test_no_tools" );
    guest.learn_recipe( &*id );
    const recipe_id private_recipe( "cudgel_test_no_tools" );
    get_avatar().learn_recipe( &*private_recipe );
    CHECK_FALSE( get_avatar().is_obeying( guest ) );
    guest.set_moves( 100 );
    for( int i = 0; i < 5; ++i ) {
        here.add_item_or_charges( tile, item( itype_id( "2x4" ) ) );
    }
    here.build_map_cache( 0 );
    here.update_visibility_cache( 0 );
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    tracker.set_continuous_projection( true );
    const on_out_of_scope reset( [&] { tracker.set_continuous_projection( previous ); } );
    inventory_session server;
    inventory_snapshot client;
    REQUIRE( client.read( server.handle( guest, here, "open" ) ) );
    const auto send = [&]( const recipe_id &recipe, int batch, bool start ) {
        client.recipe_request( recipe, batch, start );
        server.next_request = {};
        std::string request;
        request.swap( client.pending );
        REQUIRE_FALSE( request.empty() );
        return server.handle( guest, here, request );
    };
    const auto catalogue = send( recipe_id( "" ), 1, false );
    REQUIRE( client.read_recipe( catalogue ) );
    REQUIRE( std::any_of( client.recipes.begin(), client.recipes.end(), [&]( const auto &row ) {
        return row.id == id;
    } ) );
    CHECK( std::none_of( client.recipes.begin(), client.recipes.end(), [&]( const auto &row ) {
        return row.id == private_recipe;
    } ) );
    REQUIRE( client.read_recipe( send( id, 3, false ) ) );
    CHECK( client.batch == 3 );
    CHECK_FALSE( client.requirements.empty() );
    CHECK( here.i_at( tile ).size() == 5 );
    const auto recent = uistate.recent_recipes;
    const auto read = uistate.read_recipes;
    inventory_snapshot result;
    REQUIRE( result.read( send( id, 3, true ) ) );
    INFO( result.feedback );
    REQUIRE( guest.activity.id() == activity_id( "ACT_CRAFT" ) );
    CHECK_FALSE( get_avatar().activity );
    CHECK( uistate.read_recipes == read );
    CHECK( uistate.recent_recipes == recent );
    inventory_snapshot stale;
    REQUIRE( stale.read( send( id, 3, true ) ) );
    int planks = 0;
    int crafts = 0;
    for( const auto &it : here.i_at( tile ) ) {
        planks += it.typeId() == itype_id( "2x4" );
        if( it.is_craft() ) {
            CHECK( it.get_making_batch_size() == 3 );
            ++crafts;
        }
    }
    CHECK( planks == 2 );
    CHECK( crafts == 1 );
    guest.set_skill_level( skill_id( "fabrication" ), 10 );
    for( int tick = 0; tick < 4000 && guest.activity.id() == activity_id( "ACT_CRAFT" ); ++tick ) {
        guest.set_moves( 100 );
        guest.activity.do_turn( guest );
    }
    CHECK_FALSE( guest.activity );
    int products = guest.amount_of( id->result() );
    for( const auto &it : here.i_at( tile ) ) {
        products += it.typeId() == id->result();
    }
    CHECK( products == 3 );
    CHECK_FALSE( get_avatar().activity );
}

TEST_CASE( "multiplayer_log_is_per_view_and_preserves_inventory_slots", "[direct_lobby][mp_view]" )
{
    using namespace fp3d_multiplayer;
    peer_view first;
    peer_view second;
    first.inventory = std::make_shared<inventory_snapshot>();
    first.inventory->sidebar.slots = { "QA" };
    first.hud.day_time = "12:00";
    first.hud.status = "Walking";
    for( int i = 0; i < 1001; ++i ) {
        first.log_event( first.hud, std::to_string( i ), c_white );
    }
    first.inventory->update_sidebar( first.hud );
    REQUIRE( first.history.size() == 1000 );
    CHECK( first.history.front().second == "1" );
    CHECK( first.inventory->history == first.history );
    CHECK( first.inventory->sidebar.messages.size() == 64 );
    CHECK( first.inventory->sidebar.slots.front() == "QA" );
    CHECK( first.inventory->sidebar.status == "Walking" );
    CHECK( second.history.empty() );
}

TEST_CASE( "multiplayer_companions_use_guest_line_of_sight", "[direct_lobby][mp_view]" )
{
    using namespace fp3d_multiplayer;
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    on_out_of_scope cleanup( []() { clear_npcs(); } );
    auto &here = get_map();
    get_avatar().setpos( here, tripoint_bub_ms( 67, 63, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    npc &visible = spawn_npc( point_bub_ms( 64, 65 ), "test_talker" );
    spawn_npc( point_bub_ms( 70, 65 ), "test_talker" );
    npc &above = spawn_npc( point_bub_ms( 66, 66 ), "test_talker" );
    here.ter_set( tripoint_bub_ms( 66, 66, 1 ), ter_str_id( "t_floor" ) );
    above.setpos( here, tripoint_bub_ms( 66, 66, 1 ) );
    here.ter_set( tripoint_bub_ms( 68, 65, 0 ), ter_str_id( "t_wall" ) );
    here.build_map_cache( 0 );
    here.update_visibility_cache( 0 );
    inventory_session server;
    inventory_snapshot client;
    REQUIRE( client.read( server.handle( guest, here, "open" ) ) );
    REQUIRE( client.journal.people.size() == 1 );
    CHECK( client.journal.people.front().position == visible.pos_abs() );
    CHECK( client.journal.people.front().distance == 1 );
    CHECK( client.journal.people.front().name == visible.get_name() );
}

TEST_CASE( "multiplayer_sounds_stay_at_the_emitter", "[direct_lobby][mp_sound][sound]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    map &primary = get_map();
    avatar &host = get_avatar();
    host.setpos( primary, tripoint_bub_ms( 65, 65, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 85772 ) );
    guest.setpos( primary, tripoint_bub_ms( 62, 65, 0 ) );
    guest.recalc_sight_limits();
    native_player_simulation sim( *g, primary, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id endpoint{ 2 };
    REQUIRE( sim.attach_guest( endpoint, guest, 0 ) );
    sounds::reset_sounds();
    const on_out_of_scope cleanup( [&] {
        sounds::reset_sounds();
        forget_guest_scent( guest );
        host.volume = 0;
    } );
    host.volume = guest.volume = 0;
    SECTION( "witnessed hits survive a lethal delta and do not follow a new creature" ) {
        using namespace fp3d_multiplayer;
        const auto tile = guest.pos_bub() + point::north;
        primary.build_map_cache( 0, true );
        monster &target = spawn_test_monster( "mon_zombie", tile );
        target.set_realtime_entity_id( 203 );
        const int health = target.get_hp();
        REQUIRE( health > 4 );
        const auto before = creature_frame::capture( guest, 1 );
        REQUIRE( before.rows.count( 203 ) );
        peer_view peer;
        REQUIRE( peer.apply_creatures( before.encode( {} ) ) );
        const bodypart_id torso( "torso" );
        target.apply_damage( nullptr, torso, 1 );
        target.apply_damage( nullptr, torso, 2 );
        const auto injured = creature_frame::capture( guest, 2 );
        const auto changes = injured.encode( before );
        REQUIRE( peer.apply_creatures( changes ) );
        REQUIRE( peer.hits.size() == 2 );
        CHECK( peer.hits.front().damage == 1 );
        CHECK( peer.hits.back().damage == 2 );
        CHECK( peer.hits.back().hp == health - 3 );
        CHECK_FALSE( peer.apply_creatures( changes ) );
        CHECK( peer.hits.size() == 2 );
        const auto idle = creature_frame::capture( guest, 3 );
        REQUIRE( peer.apply_creatures( idle.encode( injured ) ) );
        CHECK( peer.hits.size() == 2 );
        CHECK_FALSE( peer.apply_creatures( R"({"tick":4,"base":3,"z":0,"actors":[],"removed":[],
        "impacts":[[203,5,1,10,false],[991,0,0,10,true]]})" ) );
        CHECK( peer.hits.size() == 2 );
        CHECK( peer.creature_tick == 3 );
        target.apply_damage( nullptr, torso, health );
        target.die( &primary, nullptr );
        const auto dead = creature_frame::capture( guest, 4 );
        REQUIRE( peer.apply_creatures( dead.encode( idle ) ) );
        CHECK_FALSE( peer.creatures.count( 203 ) );
        REQUIRE( peer.hits.size() == 3 );
        CHECK( peer.hits.back().damage == health );
        CHECK( peer.hits.back().hp == 0 );
        CHECK( peer.hits.back().last_position.has_value() );
        g->cleanup_dead();
        restore_on_out_of_scope restore_new( g->new_game );
        g->new_game = false;
        item corpse = item::make_corpse( mtype_id( "mon_zombie" ), calendar::turn );
        REQUIRE( g->revive_corpse( tile, corpse, 0 ) );
        sim.step( 50ms, {} );
        const auto revived = creature_frame::capture( guest, 5 );
        REQUIRE( peer.apply_creatures( revived.encode( dead ) ) );
        REQUIRE( peer.creatures.size() == 1 );
        CHECK_FALSE( peer.creatures.count( 203 ) );
        CHECK( peer.creatures.begin()->second.health > 0 );
        CHECK( peer.hits.size() == 3 );
        peer_view reset;
        REQUIRE( reset.apply_creatures( revived.encode( {} ) ) );
        CHECK( reset.hits.empty() );
    }
    SECTION( "two listeners on opposite sides of a wall receive different markers" ) {
        restore_on_out_of_scope restore_calendar( calendar::turn );
        set_time_to_day();
        const tripoint_bub_ms wall( 63, 65, 0 );
        const tripoint_bub_ms source( 66, 65, 0 );
        for( int y = -4; y <= 4; ++y ) {
            primary.ter_set( wall + point( 0, y ), ter_str_id( "t_wall" ) );
        }
        primary.build_map_cache( 0, true );
        REQUIRE( host.sees( primary, source ) );
        REQUIRE_FALSE( guest.sees( primary, source ) );
        const auto step = [&] {
            sounds::sound( source, 24, sounds::sound_t::movement, "steps", true );
            sounds::process_realtime_listeners( *g, host );
        };
        step();
        CHECK( sounds::get_realtime_markers().empty() );
        const auto heard = sounds::get_realtime_markers( guest );
        REQUIRE( heard.size() == 1 );
        CHECK( heard.front().opacity > 0 );
        CHECK_FALSE( guest.sees( primary, primary.get_bub( heard.front().position ) ) );
        step();
        REQUIRE( sounds::get_realtime_markers( guest ).size() == 1 );
        CHECK( sounds::get_realtime_markers( guest ).front().position == heard.front().position );
        sounds::forget_listener( guest );
        CHECK( sounds::get_realtime_markers( guest ).empty() );
        step();
        REQUIRE( sounds::get_realtime_markers( guest ).size() == 1 );
        primary.ter_set( wall, ter_str_id( "t_pavement" ) );
        primary.build_map_cache( 0, true );
        REQUIRE( guest.sees( primary, source ) );
        CHECK( sounds::get_realtime_markers( guest ).empty() );
    }
    SECTION( "audio belongs to the hearing player and is consumed after successful send" ) {
        const auto voice = [&]( int volume ) {
            sounds::sound( guest.pos_bub(), volume, sounds::sound_t::speech, "voice", true,
                           "speech", "default" );
        };
        voice( 8 );
        sounds::process_realtime_listeners( *g, host );
        CHECK( sounds::pending_effects( host ).empty() );
        const auto heard = sounds::pending_effects( guest );
        REQUIRE( heard.size() == 1 );
        CHECK( heard.front().id == "speech" );
        CHECK( heard.front().volume == 99 );
        CHECK( heard.front().bearing == -1 );
        CHECK( sounds::pending_effects( guest ).size() == 1 );
        sounds::consume_effects( guest, heard.size() );
        CHECK( sounds::pending_effects( guest ).empty() );
        sounds::sound( host.pos_bub(), 1, sounds::sound_t::speech, "far voice", true, "speech" );
        sounds::process_realtime_listeners( *g, host );
        CHECK( sounds::pending_effects( guest ).empty() );
#if defined(SDL_SOUND)
        guest.make_footstep_noise();
        guest.make_footstep_noise();
        sounds::process_realtime_listeners( *g, host );
        const auto steps = sounds::pending_effects( guest );
        REQUIRE( steps.size() == 1 );
        CHECK( steps.front().id == "plmove" );
        CHECK( steps.front().bearing == 0 );
        CHECK_FALSE( steps.front().variant.empty() );
#endif
        for( int i = 0; i < 30; ++i ) {
            voice( 8 );
        }
        sounds::process_realtime_listeners( *g, host );
        CHECK( sounds::pending_effects( guest ).size() == 24 );
        sounds::forget_listener( guest );
        CHECK( sounds::pending_effects( guest ).empty() );
    }
    SECTION( "native movement generates a footstep after a stride" ) {
        const auto start = guest.pos_abs();
        REQUIRE( guest.footstep_sound() > 0 );
        player_command cmd;
        cmd.movement.x = 1;
        bool heard = false;
        for( int i = 0; i < 40 && !heard; i++ ) {
            ++cmd.sequence;
            sim.step( 50ms, { { endpoint, cmd } } );
            heard = guest.volume > 0;
        }
        CHECK( square_dist( start, guest.pos_abs() ) >= 1 );
        CHECK( heard );
    }
    SECTION( "overlapping regions share a close sound once" ) {
        guest.setpos( host.pos_abs() - point( 8, 0 ), false );
        map &view = sim.guest_map( endpoint );
        REQUIRE( &view != &primary );
        const auto source = host.pos_abs() - point( 1, 0 );
        {
            const swap_map context( view );
            sounds::sound( view.get_bub( source ), 24, sounds::sound_t::movement, "steps", true );
        }
        auto pending = sounds::get_monster_sounds().first;
        REQUIRE( pending.size() == 1 );
        CHECK( primary.get_abs( pending.front() ) == source );
        sounds::process_realtime_listeners( *g, host );
        CHECK( host.volume > 0 );
        CHECK( guest.volume == 0 );
        host.volume = 0;
        sounds::process_realtime_listeners( *g, host );
        CHECK( host.volume == 0 );
    }
    SECTION( "distant sounds cannot wake listeners in the wrong city" ) {
        const auto far = host.pos_abs() + point( 156, 0 );
        guest.setpos( far, false );
        map &view = sim.guest_map( endpoint );
        REQUIRE( &view != &primary );
        const auto tile = view.get_bub( far );
        for( const auto &p : view.points_in_radius( tile, 4 ) ) {
            view.ter_set( p, ter_id( "t_pavement" ) );
            view.furn_set( p, furn_id( "f_null" ) );
        }
        host.setpos( primary, tile, false );
        sim.step( 50ms, {} );
        sounds::reset_sounds();
        host.volume = guest.volume = 0;
        auto *near = g->place_critter_at( mtype_id( "mon_zombie" ), tile + point::north );
        REQUIRE( near );
        monster *distant = nullptr;
        {
            const swap_map context( view );
            distant = g->place_critter_at( mtype_id( "mon_zombie" ), tile + point::north );
            REQUIRE( distant );
            sounds::movement_sound( guest, 40, "steps", true );
        }
        const auto pending = sounds::get_monster_sounds().first;
        REQUIRE( pending.size() == 1 );
        CHECK( primary.get_abs( pending.front() ) == far );
        sounds::process_sounds();
        CHECK( near->wandf == 0 );
        CHECK( distant->wandf > 0 );
        CHECK( distant->wander_pos == far );
        sounds::process_realtime_listeners( *g, host );
        CHECK( host.volume == 0 );
        CHECK( guest.volume > 0 );
        guest.volume = 0;
        sounds::movement_sound( host, 32, "steps", true );
        sounds::process_realtime_listeners( *g, host );
        CHECK( guest.volume == 0 );
        CHECK( host.volume > 0 );
    }
}

TEST_CASE( "multiplayer_native_scent_tracks_the_right_player_and_region", "[direct_lobby][scent]" )
{
    using namespace realtime;
    clear_map();
    clear_avatar();
    auto &host = get_avatar();
    auto &primary = get_map();
    host.setpos( primary, tripoint_bub_ms( 65, 65, 0 ) );
    const scenttype_id human( "sc_human" );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 85771 ) );
    guest.set_type_of_scent( human );
    guest.scent = 500;
    auto &local = get_scent();
    local.reset();
    const on_out_of_scope cleanup( [&]() {
        forget_guest_scent( guest );
        local.reset();
    } );
    guest.setpos( primary, tripoint_bub_ms( 62, 65, 0 ) );
    native_player_simulation sim( *g, primary, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id endpoint{ 2 };
    REQUIRE( sim.attach_guest( endpoint, guest, 0 ) );
    const auto start = guest.pos_bub( primary );
    monster dog( mtype_id( "mon_dog" ), start );
    dog.set_realtime_tile_position( 0.5, 0.5 );
    SECTION( "step deposits, non-tracked types, personal reset and disconnection" ) {
        const auto step = start + point::south;
        guest.setpos( primary, step, false );
        dog.setpos( primary, step, false );
        CHECK( local.get( step ) == 0 );
        CHECK( local.sample_realtime( primary, step, { 0.5, 0.5 } ) == guest.scent );
        auto trace = strongest_scent( dog, primary );
        REQUIRE( trace.source == &guest );
        CHECK( trace.strength == guest.scent );
        local.set( step, 750, human );
        CHECK( strongest_scent( dog, primary ).source == &host );
        guest.set_type_of_scent( scenttype_id( "sc_flower" ) );
        guest.scent = 900;
        mark_guest_scent( guest, primary, false );
        monster hunter( mtype_id( "mon_zhark" ), step );
        CHECK( strongest_scent( hunter, primary ).source == &host );
        CHECK( strongest_scent( dog, primary ).source == &guest );
        guest.update_type_of_scent();
        CHECK( local.get( step ) == 750 );
        CHECK( strongest_scent( dog, primary ).source == &host );
        mark_guest_scent( guest, primary, false );
        CHECK( strongest_scent( dog, primary ).source == &guest );
        sim.detach_guest( endpoint );
        CHECK( strongest_scent( dog, primary ).source == &host );
    }
    SECTION( "native diffusion, gas and blockers affect the guest trail" ) {
        const auto wall = start + point::south;
        primary.ter_set( wall, ter_id( "t_wall" ) );
        local.update( host.pos_bub( primary ), primary );
        const auto trace = strongest_scent( dog, primary );
        REQUIRE( trace.source == &guest );
        CHECK( trace.strength < guest.scent );
        CHECK( trace.get( wall ) == 0 );
        CHECK( trace.get( start + point::east ) > 0 );
        CHECK( local.get( start + point::east ) == 0 );
        CHECK( dog.scent_move().z() == 0 );
        apply_scent_field( local, start, 0, false );
        CHECK( trace.get( start ) == 0 );
    }
    SECTION( "overlap and distant local coordinates never alias the host" ) {
        const auto near = host.pos_abs() - point( 9, 0 );
        guest.setpos( near, false );
        map &view = sim.guest_map( endpoint );
        REQUIRE( &view != &primary );
        local.update( host.pos_bub( primary ), primary );
        dog.setpos( near, false );
        const auto shared = strongest_scent( dog, primary );
        REQUIRE( shared.source == &guest );
        {
            const swap_map context( view );
            CHECK( strongest_scent( dog, view ).strength == shared.strength );
        }
        const auto far = host.pos_abs() + point( 155, 0 );
        guest.setpos( far, false );
        map &remote = sim.guest_map( endpoint );
        REQUIRE( &remote != &primary );
        const auto tile = remote.get_bub( far );
        remote.ter_set( tile, ter_id( "t_pavement" ) );
        remote.furn_set( tile, furn_id( "f_null" ) );
        dog.setpos( far, false );
        local.set( tile, 2000, human );
        {
            const swap_map context( remote );
            mark_guest_scent( guest, remote, false );
            const auto distant = strongest_scent( dog, remote );
            REQUIRE( distant.source == &guest );
            CHECK( distant.strength == guest.scent );
            apply_scent_field( local, tile, 0, false );
            CHECK_FALSE( strongest_scent( dog, remote ).source );
        }
        CHECK( local.get( tile ) == 2000 );
    }
}

TEST_CASE( "multiplayer_mission_owner_survives_other_player_changes", "[direct_lobby][mp_mission]" )
{
    using namespace realtime;
    clear_map();
    clear_avatar();
    auto &host = get_avatar();
    auto &here = get_map();
    host.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 85281 ) );
    guest.setpos( here, tripoint_bub_ms( 63, 65, 0 ) );
    host.reset_all_missions();
    mission::clear_all();
    const on_out_of_scope reset( [&] {
        guest.reset_all_missions();
        host.reset_all_missions();
        mission::clear_all();
    } );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id endpoint{ 2 };
    REQUIRE( sim.attach_guest( endpoint, guest, 0 ) );
    const auto assign = []( avatar &who ) {
        auto *m = mission::reserve_new( mission_type_id( "TEST_MISSION_GOAL_CONDITION1" ), character_id() );
        m->set_assigned_player_id( character_id( -2 ) );
        m->assign( who );
        return m;
    };
    auto *local = assign( host );
    auto *remote = assign( guest );
    REQUIRE( host.get_active_mission() == local );
    REQUIRE( guest.get_active_mission() == remote );
    const morale_type good( "morale_feeling_good" );
    const auto check_history = [&]( int state ) {
        const auto page = fp3d_journal::capture( guest, here );
        REQUIRE( page.missions.size() == 1 );
        CHECK( page.missions.front().state == state );
        CHECK( page.missions.front().deadline.find( to_string( remote->get_deadline() ) ) != std::string::npos );
    };
    SECTION( "death only releases the deceased character's missions" ) {
        mission::on_creature_death( guest );
        CHECK_FALSE( remote->is_assigned() );
        CHECK( local->get_assigned_player_id() == host.getID() );
        dialogue_chatbin bin;
        bin.missions_assigned = { remote, local };
        bin.check_missions();
        CHECK( bin.missions == std::vector<mission *>{ remote } );
        CHECK( bin.missions_assigned == std::vector<mission *>{ local } );
    }
    SECTION( "failure belongs to the guest" ) {
        remote->fail();
        CHECK( guest.get_failed_missions() == std::vector<mission *>{ remote } );
        CHECK_FALSE( guest.get_active_mission() );
        CHECK( host.get_failed_missions().empty() );
        check_history( 2 );
    }
    SECTION( "host inventory cannot complete an online or disconnected guest's mission" ) {
        item rock( itype_id( "test_rock" ) );
        REQUIRE( host.wield( rock ) );
        CHECK( local->is_complete( character_id() ) );
        CHECK_FALSE( remote->is_complete( character_id() ) );
        sim.detach_guest( endpoint );
        CHECK_FALSE( remote->is_complete( character_id() ) );
        CHECK( remote->in_progress() );
    }
    SECTION( "the guest alone receives the native end effect" ) {
        item rock( itype_id( "test_rock" ) );
        REQUIRE( guest.wield( rock ) );
        CHECK_FALSE( local->is_complete( character_id() ) );
        REQUIRE( remote->is_complete( character_id() ) );
        remote->process();
        CHECK( guest.get_completed_missions() == std::vector<mission *>{ remote } );
        CHECK_FALSE( guest.get_active_mission() );
        CHECK( guest.has_morale( good ) == 10 );
        check_history( 1 );
        CHECK( host.has_morale( good ) == 0 );
        CHECK( host.get_completed_missions().empty() );
    }
    CHECK( host.get_active_mission() == local );
}

TEST_CASE( "multiplayer_journal_tracks_only_own_active_missions", "[direct_lobby][mp_view]" )
{
    using namespace fp3d_multiplayer;
    clear_map();
    clear_avatar();
    auto &host = get_avatar();
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 287 ) );
    guest.setpos( get_map(), tripoint_bub_ms( 65, 65, 0 ) );
    host.reset_all_missions();
    mission::clear_all();
    const on_out_of_scope reset( [&] {
        guest.reset_all_missions();
        host.reset_all_missions();
        mission::clear_all();
    } );
    auto *first = mission::reserve_new( mission_type_id( "TEST_MISSION_GOAL_CONDITION1" ), character_id() );
    auto *second = mission::reserve_new( mission_type_id( "TEST_MISSION_GOAL_CONDITION2" ), character_id() );
    REQUIRE( first );
    REQUIRE( second );
    first->set_assigned_player_id( character_id( -2 ) );
    second->set_assigned_player_id( character_id( -2 ) );
    first->assign( guest );
    second->assign( guest );
    guest.set_active_mission( *first );
    inventory_session server;
    inventory_snapshot client;
    REQUIRE( client.read( server.handle( guest, get_map(), "open" ) ) );
    REQUIRE( client.journal.missions.size() == 2 );
    CHECK( client.journal.missions.front().tracked );
    client.track( second->get_id() );
    server.next_request = {};
    inventory_snapshot result;
    REQUIRE( result.read( server.handle( guest, get_map(), client.pending ) ) );
    CHECK( result.feedback.empty() );
    CHECK( guest.get_active_mission() == second );
    CHECK_FALSE( host.get_active_mission() );
    result.track( first->get_id() );
    guest.reset_all_missions();
    server.next_request = {};
    inventory_snapshot stale;
    REQUIRE( stale.read( server.handle( guest, get_map(), result.pending ) ) );
    CHECK_FALSE( stale.feedback.empty() );
    CHECK( stale.journal.missions.empty() );
}

TEST_CASE( "multiplayer_pickup_respects_quantity_and_selection", "[direct_lobby][mp_view]" )
{
    using namespace fp3d_multiplayer;
    clear_map();
    clear_avatar();
    auto &here = get_map();
    avatar guest;
    guest.set_body();
    guest.normalize();
    const tripoint_bub_ms tile( 62, 60, 0 );
    guest.setpos( here, tile );
    here.ter_set( tile, ter_id( "t_floor" ) );
    here.build_map_cache( 0, true );
    REQUIRE( guest.wear_item( item( itype_id( "backpack" ) ), false ) );
    item stack( itype_id( "rock" ) );
    stack.charges = 5;
    REQUIRE( stack.count() == 5 );
    here.add_item_or_charges( tile, stack );
    inventory_session server;
    const auto send = [&]( const std::string &payload ) {
        inventory_snapshot reply;
        server.next_request = {};
        REQUIRE( reply.read( server.handle( guest, here, payload ) ) );
        return reply;
    };
    auto ground = send( "open" );
    REQUIRE( ground.details.size() == 2 );
    ground.request( 1, "inspect" );
    auto inspected = send( ground.pending );
    CHECK_FALSE( inspected.description.empty() );
    CHECK( inspected.details[1].count == 5 );
    REQUIRE( here.i_at( tile ).size() == 1 );
    inspected.request( 1, "pickup", 2 );
    auto partial = send( inspected.pending );
    REQUIRE( partial.details.size() == 3 );
    CHECK( partial.details[1].count == 2 );
    CHECK( partial.details[2].count == 3 );
    partial.request( 1, "drop", 1 );
    auto dropped = send( partial.pending );
    REQUIRE( dropped.details.size() == 3 );
    CHECK( dropped.details[1].count == 1 );
    CHECK( dropped.details[2].count == 4 );
    dropped.pickup_many( { 2, 2 } );
    auto rejected = send( dropped.pending );
    CHECK_FALSE( rejected.feedback.empty() );
    REQUIRE( here.i_at( tile ).size() == 1 );
    here.add_item_or_charges( tile, item( itype_id( "apple" ) ) );
    auto group = send( "open" );
    REQUIRE( group.details.size() == 4 );
    group.pickup_many( { 2, 3 } );
    auto picked = send( group.pending );
    CHECK( picked.feedback.empty() );
    CHECK( here.i_at( tile ).empty() );
    REQUIRE( picked.details.size() == 3 );
    CHECK( picked.details[1].count == 5 );
    clear_map();
}

TEST_CASE( "multiplayer_context_pickup_targets_only_the_chosen_tile", "[direct_lobby][mp_view]" )
{
    using namespace fp3d_multiplayer;
    clear_map();
    clear_avatar();
    set_time_to_day();
    auto &here = get_map();
    auto &guest = get_avatar();
    guest.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    REQUIRE( guest.wear_item( item( itype_id( "backpack" ) ), false ) );
    const auto p = guest.pos_bub( here ) + tripoint_rel_ms::north;
    vehicle *cart = here.add_vehicle( vproto_id( "shopping_cart" ), p, 0_degrees, 100, 0 );
    REQUIRE( cart );
    const auto cargo = here.veh_at( p ).cargo();
    REQUIRE( cargo );
    cargo->items().clear();
    REQUIRE( cart->add_item( here, cargo->part(), item( itype_id( "rock" ) ) ) );
    here.add_item_or_charges( guest.pos_bub( here ), item( itype_id( "apple" ) ) );
    here.build_map_cache( 0 );
    here.update_visibility_cache( 0 );
    const auto tile = here.get_abs( p );
    inventory_session server;
    inventory_snapshot client;
    const auto browse = [&]( int x ) {
        return R"({"verb":"browse","x":)" + std::to_string( x ) + R"(,"y":)" +
               std::to_string( tile.y() ) + R"(,"z":0})";
    };
    CHECK( server.handle( guest, here, browse( tile.x() + 2 ) ).empty() );
    server.next_request = {};
    REQUIRE( client.read( server.handle( guest, here, browse( tile.x() ) ) ) );
    CHECK( client.focused );
    REQUIRE( client.details.size() == 2 );
    CHECK( client.view.groups.back().vehicle );
    CHECK_FALSE( client.view.groups.back().source_sprite.empty() );
    CHECK( client.details.back().sprite == "rock" );
    client.request( 1, "pickup" );
    server.next_request = {};
    inventory_snapshot next;
    REQUIRE( next.read( server.handle( guest, here, client.pending ) ) );
    CHECK( next.feedback.empty() );
    CHECK( cargo->items().empty() );
    CHECK( next.details.size() == 2 );
    server.next_request = {};
    inventory_snapshot all;
    REQUIRE( all.read( server.handle( guest, here, "open" ) ) );
    CHECK_FALSE( all.focused );
    CHECK( all.details.size() == 3 );
    clear_avatar();
    clear_map();
}

TEST_CASE( "multiplayer_map_uses_personal_exploration_and_markers", "[direct_lobby][mp_view]" )
{
    using namespace fp3d_multiplayer;
    clear_map();
    clear_avatar();
    auto &here = get_map();
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto p = guest.pos_abs_omt();
    const auto q = p + tripoint_rel_omt( 1, 0, 0 );
    const auto saved = overmap_buffer.ter( p );
    const bool had_note = overmap_buffer.has_note( p );
    const auto old_note = overmap_buffer.note( p );
    const on_out_of_scope reset( [&] {
        overmap_buffer.ter_set( p, saved );
        if( had_note ) {
            overmap_buffer.add_note( p, old_note );
        } else {
            overmap_buffer.delete_note( p );
        }
    } );
    overmap_buffer.ter_set( p, oter_str_id( "forest" ).id() );
    overmap_buffer.add_note( p, "host-private" );
    const std::set<tripoint_abs_omt> known{ p };
    inventory_session server;
    const auto send = [&]( const std::string &payload ) {
        server.next_request = {};
        inventory_snapshot client;
        const auto result = server.handle( guest, here, payload, known );
        CHECK( result.find( "host-private" ) == std::string::npos );
        REQUIRE( client.read( result ) );
        return client;
    };
    auto first = send( "open" );
    REQUIRE( first.atlas.size() == 1 );
    REQUIRE( first.terrain_ids.size() == 1 );
    CHECK( first.terrain_ids.at( p ) == oter_str_id( "forest" ).id() );
    CHECK( first.terrain_ids.count( q ) == 0 );
    CHECK( first.atlas.count( q ) == 0 );
    SECTION( "large maps page only the current window, including its far corner" ) {
        const auto base = project_to<coords::omt>( project_to<coords::om>( p.xy() ) );
        const tripoint_abs_omt center( base.x() + 64, base.y() + 64, p.z() );
        std::set<tripoint_abs_omt> explored;
        for( int y = -32; y <= 32; ++y ) {
            for( int x = -32; x <= 32; ++x ) {
                explored.insert( center + tripoint_rel_omt( x, y, 0 ) );
            }
        }
        // A hole inside the window must stay hidden even between pages.
        explored.erase( center );
        first.map_center = center;
        first.map_radius = 32;
        const auto request = [&]() {
            server.next_atlas = {};
            const auto packet = first.atlas_request();
            REQUIRE_FALSE( packet.empty() );
            return server.handle( guest, here, packet, explored );
        };
        const auto initial = request();
        REQUIRE( initial.find( "atlas:" ) == 0 );
        CHECK( initial.find( "host-private" ) == std::string::npos );
        first.map_center = p;
        CHECK_FALSE( first.read_atlas( initial ) );
        CHECK( first.atlas.count( p ) == 1 );
        first.map_center = center;
        REQUIRE( first.read_atlas( initial ) );
        CHECK_FALSE( first.read_atlas( initial ) );
        CHECK( first.atlas.size() <= 512 );
        for( int i = 0; i < 32 && !first.atlas_request().empty(); ++i ) {
            REQUIRE( first.read_atlas( request() ) );
        }
        CHECK( first.atlas_request().empty() );
        CHECK( first.atlas.size() == explored.size() );
        CHECK( first.terrain_ids.size() == explored.size() );
        CHECK( first.atlas.count( center + tripoint_rel_omt( 32, 32, 0 ) ) );
        CHECK_FALSE( first.atlas.count( center ) );
        first.map_center = center + tripoint_rel_omt( 0, 0, 1 );
        REQUIRE( first.read_atlas( request() ) );
        CHECK( first.atlas.empty() );
        CHECK( first.terrain_ids.empty() );
    }
    SECTION( "personal notes" ) {
        const auto window = first.map_window( p, 4 );
        REQUIRE( window.cells.size() == 81 );
        CHECK( window.cells[40].known );
        CHECK_FALSE( window.cells[41].known );
        first.note( p, fp3d_map::format_marker( "Guest", 2 ) );
        auto marked = send( first.pending );
        CHECK( marked.atlas.at( p ).note == "Guest" );
        CHECK( overmap_buffer.note( p ) == "host-private" );
        inventory_session rejoined;
        rejoined.restore_markers( guest, known );
        guest.setpos( here, guest.pos_bub( here ) + tripoint( 24, 0, 0 ) );
        fp3d_hud::data hud;
        rejoined.append_markers( guest, hud );
        REQUIRE( hud.map_markers.size() == 1 );
        CHECK( hud.map_markers.front().distance == 1 );
        CHECK( hud.map_markers.front().heading == Approx( -90.f ) );
        marked.note( p, "" );
        const auto cleared = send( marked.pending );
        CHECK( cleared.atlas.at( p ).note.empty() );
        CHECK( overmap_buffer.note( p ) == "host-private" );
    }
}

TEST_CASE( "multiplayer_style_and_hands_follow_the_guest", "[direct_lobby][mp_view]" )
{
    using namespace fp3d_multiplayer;
    clear_avatar();
    clear_map();
    auto &here = get_map();
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto &host = *get_avatar().martial_arts_data;
    const bool hands = host.keep_hands_free;
    const auto style = host.selected_style();
    inventory_session server;
    const auto send = [&]( const std::string &payload ) {
        inventory_snapshot result;
        server.next_request = {};
        REQUIRE( result.read( server.handle( guest, here, payload ) ) );
        return result;
    };
    auto initial = send( "open" );
    const matype_id karate( "style_karate" );
    initial.choose_style( karate );
    auto denied = send( initial.pending );
    CHECK_FALSE( denied.feedback.empty() );
    guest.martial_arts_data->add_martialart( karate );
    denied.choose_style( karate );
    auto current = send( denied.pending );
    CHECK( current.feedback.empty() );
    CHECK( current.style == karate );
    CHECK( guest.martial_arts_data->selected_style() == karate );
    current.set_hands_free( !hands );
    auto changed = send( current.pending );
    CHECK( changed.hands_free == !hands );
    CHECK( guest.martial_arts_data->keep_hands_free == !hands );
    CHECK( host.selected_style() == style );
    CHECK( host.keep_hands_free == hands );
}

TEST_CASE( "multiplayer_mutations_and_bionics_follow_the_guest", "[direct_lobby][mp_view]" )
{
    using namespace fp3d_multiplayer;
    clear_avatar();
    clear_map();
    auto &here = get_map();
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    inventory_session server;
    const auto send = [&]( const std::string &payload ) {
        inventory_snapshot result;
        server.next_request = {};
        REQUIRE( result.read( server.handle( guest, here, payload ) ) );
        return result;
    };
    const trait_id web( "WEB_WEAVER" );
    guest.set_mutation( web );
    guest.set_stored_kcal( guest.get_healthy_kcal() );
    guest.set_thirst( 450 );
    guest.male = false;
    auto dry = send( "open" );
    REQUIRE_FALSE( dry.portrait_layers.empty() );
    CHECK( dry.portrait_layers.front() == "player_female" );
    CHECK_FALSE( dry.ready.count( web ) );
    dry.ability( "mutation", web.str(), 0, 1 );
    CHECK_FALSE( send( dry.pending ).feedback.empty() );
    guest.set_thirst( 0 );
    auto hydrated = send( "open" );
    REQUIRE( hydrated.ready.count( web ) );
    hydrated.ability( "mutation", web.str(), 0, 1 );
    auto active = send( hydrated.pending );
    CHECK( active.profile.active.at( web ) );
    CHECK_FALSE( get_avatar().has_active_mutation( web ) );
    active.ability( "mutation", web.str(), 0, 0 );
    CHECK_FALSE( send( active.pending ).profile.active.at( web ) );

    const bionic_id light( "bio_flashlight" );
    guest.add_bionic( bionic_id( "bio_power_storage" ) );
    guest.add_bionic( light );
    guest.set_power_level( guest.get_max_power_level() );
    const auto installed = guest.find_bionic_by_type( light );
    REQUIRE( installed );
    const unsigned uid = ( *installed )->get_uid();
    auto charged = send( "open" );
    REQUIRE( charged.implants.size() >= 2 );
    charged.ability( "power", light.str(), uid, 1 );
    auto lit = send( charged.pending );
    CHECK( guest.has_active_bionic( light ) );
    CHECK_FALSE( get_avatar().has_active_bionic( light ) );
    lit.ability( "power", light.str(), uid, 0 );
    CHECK( send( lit.pending ).feedback.empty() );
    CHECK_FALSE( guest.has_active_bionic( light ) );
    const bionic_id battery( "bio_batteries" );
    guest.add_bionic( battery );
    const auto generator = guest.find_bionic_by_type( battery );
    REQUIRE( generator );
    auto fuel = send( "open" );
    fuel.ability( "fuel", battery.str(), ( *generator )->get_uid(), 0 );
    auto rejected = send( fuel.pending );
    CHECK_FALSE( rejected.feedback.empty() );
    rejected.ability( "fuel", battery.str(), ( *generator )->get_uid(), 50 );
    CHECK( send( rejected.pending ).feedback.empty() );
    CHECK( ( *generator )->get_safe_fuel_thresh() == 0.5f );
}

TEST_CASE( "multiplayer_ground_item_has_one_winner", "[direct_lobby][mp_view]" )
{
    using namespace fp3d_multiplayer;
    clear_map();
    clear_avatar();
    auto &here = get_map();
    const tripoint_bub_ms tile( 62, 60, 0 );
    get_avatar().setpos( here, tripoint_bub_ms( 61, 60, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setpos( here, tile );
    here.ter_set( tile, ter_id( "t_floor" ) );
    here.build_map_cache( 0, true );
    auto &ground = here.add_item_or_charges( tile, item( itype_id( "rock" ) ) );
    const auto pos = here.get_abs( tile );
    const auto key = std::make_pair( pos.x(), pos.y() );
    peer_map first;
    first.version = 1;
    first.cells[key] = { "t_floor", "", "rock", 1, 0 };
    ground.realtime_item_id = 5000000001ULL;
    first.cells[key].stack_ids = { ground.realtime_item_id };
    first.objects.emplace( 1, ground.get_safe_reference() );
    auto other = first;
    const auto request = std::string( R"({"sequence":1,"version":1,"token":1,"x":)" ) +
                         std::to_string( pos.x() ) + R"(,"y":)" + std::to_string( pos.y() ) + "}";
    auto stale = first;
    ++ground.realtime_item_id;
    CHECK_FALSE( stale.interact( guest, request ) );
    --ground.realtime_item_id;
    stale = first;
    ++ground.charges;
    CHECK_FALSE( stale.interact( guest, request ) );
    --ground.charges;
    REQUIRE( first.interact( guest, request ) );
    CHECK( here.i_at( tile ).empty() );
    CHECK_FALSE( other.interact( get_avatar(), request ) );
    CHECK_FALSE( first.interact( guest, request ) );
    CHECK( guest.has_amount( itype_id( "rock" ), 1 ) );
    CHECK_FALSE( get_avatar().has_amount( itype_id( "rock" ), 1 ) );
    clear_map();
}

#include "mapbuffer.h"
#include "map_scale_constants.h"

// Isolate this world: advancing all active overmaps intentionally moves native
// groups and travellers outside the loaded submaps.
TEST_CASE( "multiplayer_distant_horde_and_traveller_advance_once", "[.][mp_migration]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    auto &primary = get_map();
    auto &host = get_avatar();
    host.setpos( primary, tripoint_bub_ms( 64, 64, 0 ) );
    const auto origin = primary.get_abs_sub();
    const auto old_time = calendar::turn;
    const on_out_of_scope restore( [&] { calendar::turn = old_time; } );
    const auto remote = project_to<coords::om>( origin.xy() ) + point( 3, 0 );
    auto &om = overmap_buffer.get( remote );
    const tripoint_abs_sm center( project_to<coords::sm>( remote ) + point( 180, 180 ), 0 );
    REQUIRE( square_dist( center, host.pos_abs_sm() ) > 600 );
    const auto eye = project_to<coords::ms>( center ) + point( 5, 5 );
    auto area = region_for( primary, eye );
    REQUIRE( area );
    auto &tracker = get_creature_tracker();
    avatar first;
    avatar second;
    character_id near_id;
    character_id far_id;
    {
        const swap_map context( *area );
        const auto p = area->get_bub( eye );
        for( const auto &loc : area->points_in_radius( p, 18 ) ) {
            area->ter_set( loc, ter_id( "t_pavement" ) );
            area->furn_set( loc, furn_id( "f_null" ) );
        }
        const auto prepare = [&]( avatar &body, int id, const tripoint_bub_ms &pos ) {
            body.set_body();
            body.normalize();
            body.setID( character_id( id ) );
            body.setpos( *area, pos );
            body.recalc_sight_limits();
        };
        prepare( first, 81289, p );
        prepare( second, 81290, p + tripoint::west );
        near_id = area->place_npc( ( p + tripoint::south ).xy(), npc_template_id( "test_talker" ) );
        far_id = area->place_npc( ( p + tripoint::north ).xy(), npc_template_id( "test_talker" ) );
    }
    const auto resident = overmap_buffer.find_npc( near_id );
    const auto traveller = overmap_buffer.find_npc( far_id );
    REQUIRE( resident );
    REQUIRE( traveller );
    const auto start = first.pos_abs_omt() + point( 9, 0 );
    traveller->spawn_at_precise( project_to<coords::ms>( start ) );
    native_player_simulation sim( *g, primary, host, tracker, get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    REQUIRE( sim.attach_guest( player_id{ 2 }, first, 0 ) );
    REQUIRE( sim.attach_guest( player_id{ 3 }, second, 0 ) );
    sim.step( 50ms, {} );
    REQUIRE( resident->is_active() );
    REQUIRE_FALSE( traveller->is_active() );
    const auto before = resident->pos_abs();
    {
        const swap_map context( *area );
        calendar::turn = calendar::turn_zero + 12_hours;
        g->reset_light_level();
        refresh_region( *area );
        first.recalc_sight_limits();
        const auto visible = first.pos_abs_omt();
        const std::set<tripoint_abs_omt> known{ visible };
        const std::set<tripoint_abs_omt> unknown;
        mongroup marker( mongroup_id( "GROUP_ZOMBIE" ), center + point( 1, 1 ), 5 );
        marker.horde = true;
        om.debug_force_add_group( marker );
        CHECK( fp3d_map::observe( first, &unknown ).empty() );
        const auto reports = fp3d_map::observe( first, &known );
        REQUIRE( reports.count( visible ) == 1 );
        CHECK( reports.at( visible ) & fp3d_map::person );
        CHECK( reports.at( visible ) & fp3d_map::large_horde );
        for( auto *mg : overmap_buffer.groups_at( marker.abs_pos ) ) {
            if( mg->horde && mg->population == 5 ) {
                mg->clear();
            }
        }
        CHECK( fp3d_map::observe( first, &known ).at( visible ) == fp3d_map::person );
    }
    for( auto *person : { resident.get(), traveller.get() } ) {
        const auto from = person->pos_abs_omt();
        person->set_mission( NPC_MISSION_TRAVELLING );
        person->goal = from + point( 3, 0 );
        person->omt_path = { person->goal, from + point( 2, 0 ), from + point( 1, 0 ) };
    }

    const auto distant = center + point( 24, 0 );
    mongroup group( mongroup_id( "GROUP_ZOMBIE" ), distant, 100 );
    group.dying = true;
    group.horde = true;
    group.set_interest( 90 );
    group.set_target( distant.xy() + point( 10, 0 ) );
    om.debug_force_add_group( group );
    // A group just crossing the border can still be indexed by its old
    // overmap. It must transfer once and never spawn at the wrapped key.
    const auto neighbour = remote + point( 1, 0 );
    overmap_buffer.get( neighbour );
    const tripoint_abs_sm crossed( project_to<coords::sm>( neighbour ) + point( 0, 128 ), 0 );
    const tripoint_abs_sm wrapped( project_to<coords::sm>( remote ) + point( 0, 128 ), 0 );
    mongroup crossing( mongroup_id( "GROUP_ZOMBIE" ), crossed, 113 );
    om.debug_force_add_group( crossing );
    const auto matching = []( const tripoint_abs_sm &pos ) {
        const auto groups = overmap_buffer.groups_at( pos );
        return std::count_if( groups.begin(), groups.end(), []( const mongroup *mg ) {
            return mg->population == 113;
        } );
    };
    CHECK( matching( wrapped ) == 0 );
    overmap_buffer.process_mongroups();
    overmap_buffer.move_hordes();
    CHECK( matching( crossed ) == 1 );
    CHECK( matching( wrapped ) == 0 );
    int matches = 0;
    for( int dx = 0; dx <= 1; ++dx ) {
        for( const auto *mg : overmap_buffer.groups_at( distant + point( dx, 0 ) ) ) {
            if( mg->dying && mg->target == group.target ) {
                ++matches;
                CHECK( mg->population == 80 );
                CHECK( mg->interest == 89 );
            }
        }
    }
    REQUIRE( matches == 1 );

    // A horde arriving in an already loaded guest window must not appear
    // on the only visible free tile. Move that free tile behind a wall.
    const auto seen = eye + tripoint::east;
    const auto hidden = eye + point( 4, 0 );
    {
        const swap_map context( *area );
        const auto corner = project_to<coords::ms>( center );
        for( int x = 0; x < SEEX; ++x ) {
            for( int y = 0; y < SEEY; ++y ) {
                const auto pos = corner + point( x, y );
                if( pos != seen && !tracker.creature_at( pos ) ) {
                    area->ter_set( area->get_bub( pos ), ter_id( "t_wall" ) );
                }
            }
        }
        refresh_region( *area );
    }
    REQUIRE( guest_watches_spawn( seen ) );
    mongroup incoming( mongroup_id( "GROUP_ZOMBIE" ), center, 0 );
    incoming.horde = true;
    incoming.monsters.emplace_back( mtype_id( "mon_zombie" ) );
    om.debug_force_add_group( incoming );
    spawn_region_hordes();
    REQUIRE_FALSE( tracker.creature_at<monster>( seen ) );
    {
        const swap_map context( *area );
        area->ter_set( area->get_bub( hidden ), ter_id( "t_pavement" ) );
        refresh_region( *area );
    }
    REQUIRE_FALSE( guest_watches_spawn( hidden ) );
    spawn_region_hordes();
    REQUIRE( tracker.creature_at<monster>( hidden ) );
    CHECK_FALSE( tracker.creature_at<monster>( seen ) );
    calendar::turn = calendar::turn_zero + 12_hours + 5_minutes;
    g->advance_realtime_calendar( calendar::turn - 1_turns );
    CHECK( traveller->pos_abs_omt() == start + point( 1, 0 ) );
    CHECK( resident->pos_abs() == before );
    CHECK( primary.get_abs_sub() == origin );
    sim.detach_guest( player_id{ 3 } );
    sim.detach_guest( player_id{ 2 } );
    overmap_buffer.remove_npc( near_id );
    overmap_buffer.remove_npc( far_id );
}

// Run in its own disposable world. This exercises full city mapgen and disk
// eviction, so unrelated vehicle and map tests must not keep pointers into it.
TEST_CASE( "vehicle_spawn_checks_the_whole_footprint_before_merging", "[mp_region][mp_car][mp_edge]" )
{
    clear_map();
    clear_avatar();
    map &here = get_map();
    const vproto_id type( "4x4_car" );
    const tripoint_bub_ms edge( 9, here.getmapsize() * SEEY - 1, 0 );
    const ter_str_id wall( "t_wall" );
    here.ter_set( edge, wall );
    REQUIRE( here.ter( edge ) == wall.id() );
    const auto heading = GENERATE( 0_degrees, 90_degrees, 225_degrees );
    const int condition = GENERATE( 0, 1 );
    CHECK_FALSE( here.add_vehicle( type, edge, heading, 0, condition, true, true ) );
    CHECK( here.ter( edge ) == wall.id() );
    CHECK_FALSE( here.veh_at( edge ) );
    const auto inside = edge + point( 0, -6 );
    auto *car = here.add_vehicle( type, inside, heading, 0, condition, true, true );
    REQUIRE( car );
    CAPTURE( to_degrees( heading ), condition, inside, car->pos_bub( here ),
             car->bub_part_pos( here, 0 ), car->part_count() );
    int active = 0;
    int at_origin = 0;
    int cached = 0;
    for( const vpart_reference &vp : car->get_all_parts() ) {
        if( !vp.part().removed ) {
            ++active;
            const auto p = car->bub_part_pos( here, vp.part() );
            at_origin += p == inside;
            const auto occupied = here.veh_at( p );
            cached += occupied && &occupied->vehicle() == car;
        }
    }
    CAPTURE( active, at_origin, cached );
    CHECK( at_origin > 0 );
    CHECK( here.veh_at( inside ) );
    CHECK( active == cached );
    here.destroy_vehicle( car );
}

TEST_CASE( "multiplayer_two_cities_survive_separate_eviction", "[.][mp_city]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    map &primary = get_map();
    auto &host = get_avatar();
    host.setpos( primary, tripoint_bub_ms( 64, 64, 0 ) );
    const auto origin = primary.get_abs_sub();
    const auto initial = host.pos_abs();
    std::vector<tripoint_abs_ms> sites;
    for( int offset = 0; offset <= 3 && sites.size() < 2; ++offset ) {
        const auto om = project_to<coords::om>( origin.xy() ) + point( offset, 0 );
        overmap_buffer.get( om );
        const tripoint_abs_sm start( project_to<coords::sm>( om ), 0 );
        for( const auto &city : overmap_buffer.get_cities_near( start, 0 ) ) {
            const auto pos = project_to<coords::ms>( city.abs_sm_pos );
            if( square_dist( pos, initial ) > 200 &&
                ( sites.empty() || square_dist( pos, sites.front() ) > 200 ) ) {
                sites.push_back( pos );
                break;
            }
        }
    }
    REQUIRE( sites.size() == 2 );
    CAPTURE( sites[0], sites[1] );
    auto left = region_for( primary, sites[0] );
    auto right = region_for( primary, sites[1] );
    REQUIRE( left );
    REQUIRE( right );
    REQUIRE_FALSE( left->inbounds( sites[1] ) );
    REQUIRE_FALSE( right->inbounds( sites[0] ) );
    avatar a;
    avatar b;
    const auto prepare = []( map &area, avatar &player, const tripoint_abs_ms &pos, int id,
                             const ter_id &marker ) {
        const swap_map context( area );
        const auto tile = area.get_bub( pos );
        area.ter_set( tile, ter_id( "t_pavement" ) );
        area.furn_set( tile, furn_id( "f_null" ) );
        area.ter_set( tile + tripoint::east, marker );
        player.set_body();
        player.normalize();
        player.setID( character_id( id ) );
        player.setpos( area, tile );
    };
    prepare( *left, a, sites[0], 81279, ter_id( "t_door_o" ) );
    prepare( *right, b, sites[1], 81280, ter_id( "t_door_c" ) );
    native_player_simulation sim( *g, primary, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    REQUIRE( sim.attach_guest( player_id{ 2 }, a, 0 ) );
    REQUIRE( sim.attach_guest( player_id{ 3 }, b, 0 ) );
    sim.step( 50ms, {} );
    const auto west = project_to<coords::sm>( sites[0] );
    const auto east = project_to<coords::sm>( sites[1] );
    const auto *retained = MAPBUFFER.find_loaded( east );
    REQUIRE( retained );
    sim.detach_guest( player_id{ 2 } );
    left.reset();
    MAPBUFFER.save();
    CHECK_FALSE( MAPBUFFER.find_loaded( west ) );
    REQUIRE( MAPBUFFER.find_loaded( east ) == retained );
    sim.step( 50ms, {} );
    CHECK( b.pos_abs() == sites[1] );
    sim.detach_guest( player_id{ 3 } );
    right.reset();
    MAPBUFFER.save();
    CHECK_FALSE( MAPBUFFER.find_loaded( east ) );
    for( int i = 0; i < 2; ++i ) {
        auto area = region_for( primary, sites[i] );
        REQUIRE( area );
        const auto door = area->get_bub( sites[i] ) + tripoint::east;
        CHECK( area->ter( door ) == ter_id( i == 0 ? "t_door_o" : "t_door_c" ) );
    }
    CHECK( primary.get_abs_sub() == origin );
    CHECK( host.pos_abs() == initial );
}

TEST_CASE( "multiplayer_remote_maps_share_buffer_and_release", "[direct_lobby][mp_region]" )
{
    clear_map();
    map &primary = get_map();
    const auto home = primary.get_abs( tripoint_bub_ms( 60, 60, 0 ) );
    const auto edge = primary.get_abs( tripoint_bub_ms( MAPSIZE * SEEX - 2, 60, 0 ) );
    const auto beyond = edge + point( 6, 0 );
    const auto quad = project_to<coords::omt>( beyond );
    CHECK_FALSE( realtime::region_for( primary, home ) );
    CHECK_FALSE( primary.inbounds( beyond ) );
    {
        auto first = realtime::region_for( primary, beyond );
        REQUIRE( first );
        auto second = realtime::region_for( primary, beyond + point( 6, 0 ) );
        REQUIRE( second == first );
        const auto origin = primary.get_abs_sub();
        for( const point offset : { point( -1, -1 ), point( 0, 0 ), point( 11, 11 ),
                                    point( 12, 12 ), point( -133, -133 ) } ) {
            const auto center = primary.get_abs( tripoint_bub_ms( MAPSIZE * SEEX, 60, 0 ) ) + offset;
            auto window = realtime::region_for( primary, center );
            REQUIRE( window );
            for( int dx : { -MAX_VIEW_DISTANCE, MAX_VIEW_DISTANCE } ) {
                for( int dy : { -MAX_VIEW_DISTANCE, MAX_VIEW_DISTANCE } ) {
                    CHECK( window->inbounds( center + point( dx, dy ) ) );
                }
            }
            CHECK( primary.get_abs_sub() == origin );
            CHECK( realtime::owns_submap( *first, project_to<coords::sm>( beyond ) ) );
        }
        primary.ter_set( primary.get_bub( edge ), ter_id( "t_door_o" ) );
        CHECK( first->ter( first->get_bub( edge ) ) == ter_id( "t_door_o" ) );
        {
            const swap_map context( *first );
            CHECK( &get_map() == first.get() );
            first->ter_set( first->get_bub( edge ), ter_id( "t_door_c" ) );
            first->ter_set( first->get_bub( beyond ), ter_id( "t_pavement" ) );
        }
        CHECK( &get_map() == &primary );
        CHECK( primary.ter( primary.get_bub( edge ) ) == ter_id( "t_door_c" ) );
        CHECK( realtime::region_in_use( quad ) );
        CHECK_FALSE( realtime::owns_submap( *first, project_to<coords::sm>( edge ) ) );
        CHECK( realtime::owns_submap( *first, project_to<coords::sm>( beyond ) ) );
        {
            auto farther = realtime::region_for( primary, beyond + point( 22, 0 ) );
            REQUIRE( farther );
            REQUIRE( farther != first );
            REQUIRE( farther->inbounds( beyond ) );
            CHECK_FALSE( realtime::owns_submap( *farther, project_to<coords::sm>( beyond ) ) );
            const auto underground = beyond + tripoint( 0, 0, -1 );
            auto lower = realtime::region_for( primary, underground );
            REQUIRE( lower );
            CHECK( realtime::owns_submap( *lower, project_to<coords::sm>( underground ) ) );
        }
        first.reset();
        CHECK( realtime::region_in_use( quad ) );
        const auto sm = project_to<coords::sm>( beyond );
        const auto *before = MAPBUFFER.find_loaded( sm );
        REQUIRE( before );
        MAPBUFFER.save();
        REQUIRE( MAPBUFFER.find_loaded( sm ) == before );
        CHECK( second->ter( second->get_bub( beyond ) ) == ter_id( "t_pavement" ) );
        second = realtime::region_for( primary, home );
    }
    CHECK_FALSE( realtime::region_in_use( quad ) );
    clear_map();
}

#include "field.h"
#include "effect.h"

TEST_CASE( "multiplayer_sight_follows_the_guest_across_the_primary_border",
           "[direct_lobby][mp_npc][mp_sight]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    const on_out_of_scope cleanup( []() { clear_npcs(); } );
    map &primary = get_map();
    avatar &host = get_avatar();
    host.setpos( primary, tripoint_bub_ms( 65, 65, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 76271 ) );
    guest.setpos( primary, tripoint_bub_ms( 60, 65, 0 ) );
    guest.recalc_sight_limits();
    npc &person = spawn_npc( point_bub_ms( 63, 65 ), "test_talker" );
    primary.build_map_cache( 0 );
    primary.update_visibility_cache( 0 );
    native_player_simulation sim( *g, primary, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    const auto id = person.realtime_entity_id();
    REQUIRE( id );
    REQUIRE( &sim.guest_map( player_id{ 2 } ) == &primary );
    REQUIRE( creature_frame::capture( guest, 1 ).rows.count( id ) == 1 );
    guest.setpos( primary, tripoint_bub_ms( 59, 65, 0 ) );
    map &view = sim.guest_map( player_id{ 2 } );
    REQUIRE( &view != &primary );
    {
        const swap_map context( view );
        refresh_region( view );
        REQUIRE( guest_sees_tile( guest, person.pos_abs() ) );
        CHECK( guest.sees( view, person ) );
        CHECK( creature_frame::capture( guest, 2 ).rows.count( id ) == 1 );
        CHECK( fp3d_journal::capture( guest, view ).people.size() == 1 );
        const auto barrier = guest.pos_bub( view ) + point( 2, 0 );
        const auto original = view.ter( barrier );
        view.ter_set( barrier, ter_id( "t_rock" ) );
        refresh_region( view );
        CHECK_FALSE( guest.sees( view, person ) );
        CHECK( creature_frame::capture( guest, 3 ).rows.empty() );
        view.ter_set( barrier, original );
        refresh_region( view );
        CHECK( creature_frame::capture( guest, 4 ).rows.count( id ) == 1 );
        const auto cover = guest.pos_bub( view ) + point( 1, 0 );
        const auto ground = view.ter( cover );
        view.ter_set( cover, ter_id( "t_window_frame" ) );
        refresh_region( view );
        REQUIRE( view.coverage( cover ) >= 30 );
        CHECK( guest.sees( view, person ) );
        guest.set_movement_mode( move_mode_id( "crouch" ) );
        CHECK_FALSE( guest.sees( view, person ) );
        guest.set_movement_mode( move_mode_id( "walk" ) );
        view.ter_set( cover, ground );
        refresh_region( view );
        CHECK( guest.sees( view, person ) );
    }
    guest.setpos( primary, tripoint_bub_ms( 60, 65, 0 ) );
    REQUIRE( &sim.guest_map( player_id{ 2 } ) == &primary );
    CHECK( creature_frame::capture( guest, 5 ).rows.count( id ) == 1 );
}

TEST_CASE( "guest_single_floor_fields_spread_without_reading_missing_levels",
           "[direct_lobby][mp_region][mp_field]" )
{
    clear_map();
    auto &primary = get_map();
    const auto origin = primary.get_abs( tripoint_bub_ms( 60, 60, 0 ) ) + point( 0, 240 );
    auto view = realtime::region_for( primary, origin );
    REQUIRE( view );
    const swap_map context( *view );
    const auto tile = view->get_bub( origin ) + point( 6, 6 );
    REQUIRE_FALSE( view->inbounds( tile + tripoint::above ) );
    REQUIRE_FALSE( view->inbounds( tile + tripoint::below ) );
    const auto grid = project_to<coords::sm>( tile );
    auto *sm = MAPBUFFER.lookup_submap( project_to<coords::sm>( view->get_abs( tile ) ) );
    REQUIRE( sm );
    const auto smoke = field_type_str_id( "fd_smoke" ).id();
    const auto fire = field_type_str_id( "fd_fire" ).id();
    for( const auto &p : view->points_in_radius( tile, 4 ) ) {
        view->ter_set( p, ter_id( "t_pavement" ) );
        view->furn_set( p, furn_id( "f_null" ) );
        view->remove_field( p, smoke );
        view->remove_field( p, fire );
    }
    view->add_field( tile, fire, 3, -10_minutes, false );
    for( const auto &p : view->points_in_radius( tile, 3 ) ) {
        view->add_field( p, smoke, 3, 1_turns, false );
    }
    view->process_fields_in_submap( sm, grid );
    CHECK( view->get_field( tile, fire ) );
    CHECK( view->get_field( tile, smoke ) );
    for( const auto &p : view->points_in_radius( tile, 4 ) ) {
        view->remove_field( p, smoke );
        view->remove_field( p, fire );
    }
}

TEST_CASE( "multiplayer_region_emitters_follow_the_calendar_once", "[direct_lobby][mp_map]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    auto &primary = get_map();
    auto &host = get_avatar();
    host.setpos( primary, tripoint_bub_ms( 64, 64, 0 ) );
    const auto origin = primary.get_abs_sub();
    const auto initial = calendar::turn;
    const on_out_of_scope restore( [&] { calendar::turn = initial; } );
    const auto far = host.pos_abs() + point( 150, 0 );
    auto view = region_for( primary, far );
    REQUIRE( view );
    const auto source = view->get_bub( far ) + point( 6, 0 );
    const auto fog = field_type_str_id( "fd_fog" ).id();
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81282 ) );
    {
        const swap_map context( *view );
        for( const auto &p : view->points_in_radius( source, 15 ) ) {
            view->ter_set( p, ter_id( "t_floor" ) );
            view->furn_set( p, furn_id( "f_null" ) );
            view->remove_field( p, fog );
        }
        guest.setpos( *view, view->get_bub( far ) );
        view->furn_set( source, furn_id( "f_fog" ) );
    }
    native_player_simulation sim( *g, primary, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    sim.step( 50ms, {} );
    const auto pulse = [&] {
        const auto previous = calendar::turn;
        calendar::turn += 10_seconds;
        g->advance_realtime_calendar( previous );
    };
    const auto amount = [&] {
        int total = 0;
        for( const auto &p : view->points_in_radius( source, 15 ) ) {
            total += view->get_field_intensity( p, fog );
        }
        return total;
    };
    REQUIRE( amount() == 0 );
    pulse();
    const int single = amount();
    REQUIRE( single > 0 );
    CHECK( single <= 200 );
    {
        const swap_map context( *view );
        for( const auto &p : view->points_in_radius( source, 15 ) ) {
            view->remove_field( p, fog );
        }
        view->furn_set( source, furn_id( "f_null" ) );
        view->furn_set( source, furn_id( "f_fog" ) );
    }
    pulse();
    CHECK( amount() > 0 );
    CHECK( amount() <= 200 );
    sim.detach_guest( player_id{ 2 } );
    for( const auto &p : view->points_in_radius( source, 15 ) ) {
        view->remove_field( p, fog );
    }
    pulse();
    CHECK( amount() == 0 );
    view->furn_set( source, furn_id( "f_null" ) );
    CHECK( primary.get_abs_sub() == origin );
}

TEST_CASE( "multiplayer_temple_events_stay_on_the_triggering_floor", "[direct_lobby][mp_map]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    auto &primary = get_map();
    auto &host = get_avatar();
    host.setpos( primary, tripoint_bub_ms( 64, 64, 0 ) );
    const auto origin = primary.get_abs_sub();
    const auto home = host.pos_abs();
    const auto initial = calendar::turn;
    auto &events = get_timed_events();
    auto saved = std::move( events );
    events = {};
    const on_out_of_scope restore( [&] {
        events = std::move( saved );
        calendar::turn = initial;
    } );
    const auto far = home + tripoint( 150, 0, -1 );
    auto region = region_for( primary, far );
    REQUIRE( region );
    const auto tile = region->get_bub( far );
    const auto grate = tile + tripoint::east;
    const auto host_grate = host.pos_bub( primary ) + tripoint::east;
    primary.ter_set( host_grate, ter_id( "t_grate" ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81283 ) );
    {
        const swap_map context( *region );
        for( const auto &p : region->points_in_radius( tile, 5 ) ) {
            region->ter_set( p, ter_id( "t_floor" ) );
            region->furn_set( p, furn_id( "f_null" ) );
        }
        region->ter_set( grate, ter_id( "t_grate" ) );
        guest.setpos( *region, tile );
    }
    native_player_simulation sim( *g, primary, host, get_creature_tracker(), get_weather(),
                                  events, get_scent(), player_id{ 1 }, 30 );
    REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    events.add( timed_event_type::TEMPLE_OPEN, calendar::turn, -1, far );
    // The lease alone does not activate the area.
    events.process( calendar::turn );
    REQUIRE( events.queued( timed_event_type::TEMPLE_OPEN ) );
    sim.step( 50ms, {} );
    events.process( calendar::turn );
    CHECK_FALSE( events.queued( timed_event_type::TEMPLE_OPEN ) );
    CHECK( primary.ter( host_grate ) == ter_id( "t_grate" ) );
    CHECK( region->ter( grate ) == ter_id( "t_stairs_down" ) );
    {
        const swap_map context( *region );
        region->ter_set( grate, ter_id( "t_grate" ) );
        region->ter_set( tile, ter_id( "t_rock_floor" ) );
        region->ter_set( tile + tripoint::west, ter_id( "t_water_dp" ) );
        region->trap_set( tile, trap_str_id( "tr_temple_flood" ).id() );
        region->maybe_trigger_trap( tile, guest, false );
    }
    const auto flood = timed_event_type::TEMPLE_FLOOD;
    REQUIRE( events.get( flood ) );
    CHECK( events.get( flood )->map_square == far );
    calendar::turn += 3_turns;
    events.process( initial );
    CHECK( region->ter( tile ) == ter_id( "t_water_sh" ) );
    CHECK( region->ter( grate ) == ter_id( "t_grate" ) );
    REQUIRE( events.get( flood ) );
    CHECK( events.get( flood )->map_square == far );
    const auto previous = calendar::turn;
    calendar::turn = events.get( flood )->when;
    events.process( previous );
    CHECK( region->ter( tile ) == ter_id( "t_water_dp" ) );
    CHECK( &get_map() == &primary );
    CHECK( primary.get_abs_sub() == origin );
    CHECK( host.pos_abs() == home );
    CHECK( guest.pos_abs() == far );
    primary.ter_set( host_grate, ter_id( "t_floor" ) );
}

TEST_CASE( "multiplayer_personal_actions_do_not_enter_another_players_log", "[direct_lobby][mp_log]" )
{
    using namespace realtime;
    clear_map();
    clear_avatar();
    auto &primary = get_map();
    auto &host = get_avatar();
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81284 ) );
    guest.setpos( primary, host.pos_bub( primary ) + tripoint::east );
    native_player_simulation sim( *g, primary, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    const auto before = Messages::size();
    guest.set_movement_mode( move_mode_id( "run" ) );
    CHECK( guest.current_movement_mode() == move_mode_id( "run" ) );
    guest.set_movement_mode( move_mode_id( "walk" ) );
    guest.add_msg_if_player( m_warning, "remote warning" );
    guest.add_msg_player_or_npc( "remote action", "npc action" );
    CHECK( Messages::size() == before );
    {
        const scoped_player_messages personal( &guest );
        add_msg( "native guest action" );
        host.add_msg_if_player( "host notification" );
        add_msg( m_info, "another guest action" );
    }
    REQUIRE( Messages::size() == before + 1 );
    CHECK( Messages::recent_messages( 1 ).back().second == "host notification" );
    add_msg( "host activity" );
    CHECK( Messages::size() == before + 2 );
    host.set_movement_mode( move_mode_id( "run" ) );
    CHECK( Messages::size() == before + 3 );
    host.set_movement_mode( move_mode_id( "walk" ) );
    CHECK( Messages::size() == before + 4 );
}

TEST_CASE( "multiplayer_guest_sunlight_tracks_roof_changes_on_another_floor", "[direct_lobby][mp_map]" )
{
    clear_map();
    clear_avatar();
    auto &primary = get_map();
    auto &host = get_avatar();
    host.setpos( primary, tripoint_bub_ms( 64, 64, 0 ) );
    const auto origin = primary.get_abs_sub();
    const auto old_time = calendar::turn;
    const on_out_of_scope restore( [&] {
        calendar::turn = old_time;
        g->reset_light_level();
    } );
    calendar::turn = calendar::turn_zero + 12_hours;
    g->reset_light_level();
    const auto center = host.pos_abs() + point( 132, 0 );
    const auto above = center + tripoint::above;
    auto room = realtime::region_for( primary, center );
    auto roof = realtime::region_for( primary, above );
    REQUIRE( room );
    REQUIRE( roof );
    const auto inside = room->get_bub( center );
    const auto panel = roof->get_bub( above );
    {
        const swap_map context( *room );
        for( const auto &p : room->points_in_radius( inside, 8 ) ) {
            room->ter_set( p, ter_id( "t_floor" ) );
            room->furn_set( p, furn_id( "f_null" ) );
        }
    }
    {
        const swap_map context( *roof );
        for( const auto &p : roof->points_in_radius( panel, 8 ) ) {
            roof->ter_set( p, ter_id( "t_flat_roof" ) );
            roof->furn_set( p, furn_id( "f_null" ) );
        }
    }
    const auto brightness = [&] {
        realtime::refresh_region( *room );
        return room->ambient_light_at( inside );
    };
    const auto cover = [&]( const char *id ) {
        const swap_map context( *roof );
        roof->ter_set( panel, ter_id( id ) );
    };
    const float shaded = brightness();
    cover( "t_glass_roof" );
    const float glass = brightness();
    CAPTURE( shaded, glass );
    REQUIRE( glass > shaded );
    cover( "t_flat_roof" );
    CHECK( brightness() == Approx( shaded ) );
    cover( "t_open_air" );
    CHECK( brightness() >= glass );
    const auto roof_quad = project_to<coords::omt>( above );
    roof.reset();
    CHECK( realtime::region_in_use( roof_quad ) );
    CHECK_FALSE( realtime::monster_region_active( above ) );
    CHECK_FALSE( room->inbounds( above ) );
    CHECK( brightness() >= glass );
    CHECK( primary.get_abs_sub() == origin );
}

TEST_CASE( "multiplayer_remote_lamp_changes_actual_underground_sight", "[direct_lobby][mp_map]" )
{
    clear_map();
    clear_avatar();
    auto &primary = get_map();
    auto &host = get_avatar();
    host.setpos( primary, tripoint_bub_ms( 64, 64, 0 ) );
    const auto origin = primary.get_abs_sub();
    const auto center = host.pos_abs() + tripoint( 110, 0, -1 );
    auto area = realtime::region_for( primary, center );
    REQUIRE( area );
    const swap_map context( *area );
    const auto here = area->get_bub( center );
    for( const auto &p : area->points_in_radius( here, 18 ) ) {
        area->ter_set( p, ter_id( "t_floor" ) );
        area->furn_set( p, furn_id( "f_null" ) );
    }
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setpos( *area, here );
    CHECK( area->inbounds( here.xy() ) );
    CHECK_FALSE( area->inbounds( center + tripoint::above ) );
    CHECK_FALSE( area->inbounds( here + tripoint::below ) );
    const auto lamp = here + point( 12, 0 );
    const auto bank = lamp + tripoint::east;
    REQUIRE( place_appliance( *area, bank, vpart_id( "ap_battery" ), guest ) );
    REQUIRE( place_appliance( *area, lamp, vpart_id( "ap_standing_lamp" ), guest ) );
    auto &fixture = area->veh_at( lamp )->vehicle();
    auto &battery = area->veh_at( bank )->vehicle();
    for( int i = 0; i < fixture.part_count(); ++i ) {
        if( fixture.part( i ).is_light() ) {
            fixture.part( i ).enabled = true;
        }
    }
    realtime::refresh_region( *area );
    guest.recalc_sight_limits();
    REQUIRE( guest.unimpaired_range() >= 12 );
    const float dark = area->ambient_light_at( lamp );
    CHECK_FALSE( fp3d_multiplayer::guest_sees_tile( guest, area->get_abs( lamp ) ) );
    for( int i = 0; i < battery.part_count(); ++i ) {
        auto &part = battery.part( i );
        if( part.ammo_capacity( ammotype( "battery" ) ) > 0 ) {
            part.ammo_set( itype_id( "battery" ), 1000 );
        }
    }
    realtime::refresh_region( *area );
    REQUIRE( fixture.connected_battery_power_level( *area ).first > 0 );
    guest.recalc_sight_limits();
    CHECK( area->ambient_light_at( lamp ) > dark );
    CHECK( fp3d_multiplayer::guest_sees_tile( guest, area->get_abs( lamp ) ) );
    area->ter_set( here + point( 6, 0 ), ter_id( "t_wall" ) );
    realtime::refresh_region( *area );
    CHECK_FALSE( fp3d_multiplayer::guest_sees_tile( guest, area->get_abs( lamp ) ) );
    area->ter_set( here + point( 6, 0 ), ter_id( "t_floor" ) );
    realtime::refresh_region( *area );
    CHECK( fp3d_multiplayer::guest_sees_tile( guest, area->get_abs( lamp ) ) );
    CHECK( primary.get_abs_sub() == origin );
    if( &fixture != &battery ) {
        area->destroy_vehicle( &fixture );
    }
    area->destroy_vehicle( &battery );
}

TEST_CASE( "arcade_menu_survives_power_draw_only", "[mp_arcade][mp_map]" )
{
    using namespace fp3d_multiplayer;
    const auto key = std::make_pair( 3, 4 );
    peer_map sender;
    peer_map client;
    visible_map next;
    peer_tile &tile = next[key];
    tile.first = "t_floor";
    tile.vehicle = "vp_ap_arcade_machine";
    tile.grid = peer_grid{ 51, 500, 1000, { { "ap_arcade_machine", 3 } } };
    const auto publish = [&]( bool full ) {
        std::ostringstream payload;
        JsonOut out( payload );
        out.start_object();
        out.member( "version", sender.version + 1 );
        out.member( "base", full ? 0 : sender.version );
        out.member( "z", 0 );
        sender.write_cells( out, next, full );
        out.end_object();
        REQUIRE( client.apply( payload.str(), full ) );
        sender.cells = next;
        ++sender.version;
        sender.force_full = false;
        REQUIRE( client.cells.at( key ).grid );
        CHECK( client.cells.at( key ).grid->charge == tile.grid->charge );
        CHECK( client.current_target( key, 1 ) == sender.current_target( key, 1 ) );
    };
    publish( true );
    for( int draw = 0; draw < 4; ++draw ) {
        --tile.grid->charge;
        publish( false );
        CHECK( client.current_target( key, 1 ) );
    }
    --tile.grid->charge;
    const int change = GENERATE( 0, 1, 2, 3, 4 );
    if( change == 0 ) {
        tile.grid->charge = 0;
    } else if( change == 1 ) {
        ++tile.grid->id;
    } else if( change == 2 ) {
        tile.grid->parts.front().second = 2;
    } else if( change == 3 ) {
        tile.second = "f_chair";
    }
    publish( change == 4 );
    CHECK_FALSE( client.current_target( key, 1 ) );
}

TEST_CASE( "multiplayer_appliance_mounts_use_connected_battery_state", "[direct_lobby][mp_map]" )
{
    using namespace fp3d_multiplayer;
    clear_map();
    clear_avatar();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 64, 64, 0 ) );
    const auto status = fp3d_light_lab::provision( here, host );
    REQUIRE( status.ready );
    const auto inspect = [&]( const point &offset ) {
        const auto mount = here.veh_at( host.pos_bub( here ) + offset );
        REQUIRE( mount );
        peer_tile tile;
        tile.capture_appliance( *mount, mount->vehicle().connected_battery_power_level( here ) );
        REQUIRE( tile.grid );
        return *tile.grid;
    };
    const auto active = inspect( point( 3, -2 ) );
    const auto off = inspect( point( 4, -3 ) );
    const auto isolated = inspect( point( -4, -2 ) );
    CHECK( active.lit() );
    CHECK( active.charge == status.grid_kj );
    CHECK( off.charge == active.charge );
    CHECK_FALSE( off.lit() );
    CHECK_FALSE( isolated.lit() );
    peer_map client;
    REQUIRE( client.apply( R"({"base":0,"version":1,"z":0,"cells":[
        [3,4,"t_floor","","",0,0,"vp_ap_standing_lamp",0,false,"","",0,false,0,[],[],[51,2,9,[["ap_standing_lamp",7]]]] ]})", true ) );
    const auto pos = std::make_pair( 3, 4 );
    REQUIRE( client.cells.at( pos ).grid );
    CHECK( client.cells.at( pos ).grid->lit() );
    CHECK_FALSE( client.apply( R"({"base":1,"version":2,"z":0,"cells":[
        [3,4,"t_floor","","",0,0,"vp_ap_standing_lamp",0,false,"","",0,false,0,[],[],[51,10,9,[["ap_standing_lamp",7]]]] ]})", false ) );
    REQUIRE( client.apply( R"({"base":1,"version":2,"z":0,"cells":[[3,4,"t_floor",""]]})", false ) );
    CHECK_FALSE( client.cells.at( pos ).grid );
    clear_map();
}

TEST_CASE( "multiplayer_top_item_and_stacks_follow_native_order", "[direct_lobby][mp_map]" )
{
    using namespace fp3d_multiplayer;
    clear_map();
    auto &here = get_map();
    const tripoint_bub_ms p( 60, 60, 0 );
    item rocks( itype_id( "rock" ) );
    rocks.charges = 5;
    here.add_item_or_charges( p, rocks );
    here.add_item_or_charges( p, item::make_corpse( mtype_id( "mon_zombie" ), calendar::turn ) );
    auto stack = here.i_at( p );
    peer_tile tile;
    REQUIRE( tile.capture_items( stack ) == &here.maptile_at( p ).get_uppermost_item() );
    REQUIRE( tile.pile.size() == 2 );
    CHECK( tile.pile.front().second == 5 );
    CHECK( tile.item == "corpse_mon_zombie" );
    peer_map client;
    REQUIRE( client.apply( R"({"base":0,"version":1,"z":0,"cells":[
        [60,60,"t_floor","","corpse_mon_zombie",1,0,"",0,false,"","",0,false,0,[],[["rock",5],["corpse_mon_zombie",1]]]]})", true ) );
    const auto key = std::make_pair( 60, 60 );
    CHECK( client.cells.at( key ).pile == tile.pile );
    peer_map sender;
    visible_map next = client.cells;
    next.at( key ).stack_ids = { 5000000011ULL, 5000000012ULL };
    std::ostringstream payload;
    JsonOut out( payload );
    out.start_object();
    out.member( "version", 1 );
    out.member( "base", 0 );
    out.member( "z", 0 );
    sender.write_cells( out, next, true );
    out.end_object();
    REQUIRE( client.apply( payload.str(), true ) );
    CHECK( client.cells.at( key ).stack_ids == next.at( key ).stack_ids );
    auto duplicate = payload.str();
    duplicate.replace( duplicate.find( "5000000012" ), 10, "5000000011" );
    CHECK_FALSE( client.apply( duplicate, true ) );
    CHECK( client.cells.at( key ).stack_ids == next.at( key ).stack_ids );
    CHECK_FALSE( client.apply( R"({"base":1,"version":2,"z":0,"cells":[
        [60,60,"t_floor","","rock",2,0,"",0,false,"","",0,false,0,[],[["corpse_mon_zombie",1]]]]})", false ) );
    CHECK( client.version == 1 );
    REQUIRE( client.apply( R"({"base":1,"version":2,"z":0,"cells":[[60,60,"t_floor",""]]})", false ) );
    CHECK( client.cells.at( key ).pile.empty() );
    CHECK( client.cells.at( key ).stack_ids.empty() );
    here.i_clear( p );
}

TEST_CASE( "multiplayer_surface_markers_follow_visible_tile_changes", "[direct_lobby][mp_surface]" )
{
    using namespace fp3d_multiplayer;
    clear_map();
    map &here = get_map();
    const tripoint_bub_ms p( 60, 60, 0 );
    const auto key = std::make_pair( 60, 60 );
    here.ter_set( p, ter_str_id( "t_floor" ).id() );
    here.set_graffiti( p, "Go north!" );
    here.partial_con_set( p, partial_con{} );
    peer_map host;
    peer_map guest;
    visible_map next;
    auto &cell = next[key];
    cell.first = "t_floor";
    cell.trap_id = "tr_beartrap";
    cell.capture_surface( here, p );
    const auto sync = [&]( bool full ) {
        std::ostringstream payload;
        JsonOut out( payload );
        out.start_object();
        out.member( "version", host.version + 1 );
        out.member( "base", full ? 0 : host.version );
        out.member( "z", 0 );
        host.write_cells( out, next, full );
        out.end_object();
        REQUIRE( guest.apply( payload.str(), full ) );
        CHECK( guest.cells == next );
        host.cells = next;
        ++host.version;
        return payload.str();
    };
    sync( true );
    CHECK( guest.cells.at( key ).graffiti == "graffiti_GO_NORTH" );
    CHECK( guest.cells.at( key ).floor_mark );
    CHECK( guest.cells.at( key ).unfinished );
    CHECK( guest.cells.at( key ).trap_id == "tr_beartrap" );
    CHECK( sync( false ).find( "surfaces" ) == std::string::npos );
    CHECK( guest.current_target( key, 1 ) );
    here.partial_con_remove( p );
    cell.capture_surface( here, p );
    sync( false );
    CHECK_FALSE( guest.cells.at( key ).unfinished );
    CHECK_FALSE( guest.current_target( key, 1 ) );
    here.ter_set( p, ter_str_id( "t_wall" ).id() );
    cell.first = "t_wall";
    here.set_graffiti( p, std::string( 31, 'a' ) + "北" );
    cell.capture_surface( here, p );
    sync( false );
    CHECK_FALSE( guest.cells.at( key ).floor_mark );
    CHECK( guest.cells.at( key ).graffiti == "graffiti_" + std::string( 31, 'A' ) );
    here.delete_graffiti( p );
    cell.capture_surface( here, p );
    CHECK( sync( false ).find( "surfaces" ) == std::string::npos );
    CHECK( guest.cells.at( key ).graffiti.empty() );
    here.ter_set( p, ter_str_id( "t_floor" ).id() );
}

TEST_CASE( "multiplayer_surface_markers_require_live_replacements", "[direct_lobby][mp_surface]" )
{
    fp3d_multiplayer::peer_map view;
    REQUIRE( view.apply( R"({"base":0,"version":1,"z":0,"cells":[[1,2,"t_floor",""],[2,2,"t_floor",""]],
        "surfaces":[[1,2,"",false,true]]})", true ) );
    const auto original = view.cells;
    for( const std::string &changes : std::vector<std::string>{
             R"("cells":[],"surfaces":[[2,2,"",false,true]])",
             R"("cells":[[1,2]],"surfaces":[[1,2,"",false,true]])",
             R"("cells":[[1,2,"t_floor","","",0,0,"",0,true]],"surfaces":[[1,2,"",false,true]])",
             R"("cells":[[1,2,"t_floor",""]],"surfaces":[[1,2,"t_wall",false,false]])",
             R"("cells":[[1,2,"t_floor",""]],"surfaces":[[1,2,"",true,false]])",
             R"("cells":[[1,2,"t_floor",""]],"surfaces":[[1,2,"",false,true],[1,2,"",false,true]])"
         } ) {
        CHECK_FALSE( view.apply( R"({"base":1,"version":2,"z":0,)" + changes + "}", false ) );
        CHECK( view.version == 1 );
        CHECK( view.cells == original );
    }
    REQUIRE( view.apply( R"({"base":1,"version":2,"z":0,"cells":[[1,2,"t_floor","","",0,0,"",0,true]]})",
                         false ) );
    CHECK_FALSE( view.cells.at( { 1, 2 } ).unfinished );
}

TEST_CASE( "multiplayer_overlapping_fields_update_and_expire", "[direct_lobby][mp_map]" )
{
    using namespace fp3d_multiplayer;
    field effects;
    effects.add_field( field_type_str_id( "fd_smoke" ).id(), 2 );
    effects.add_field( field_type_str_id( "fd_fire" ).id(), 1 );
    peer_tile tile;
    tile.capture_fields( effects );
    REQUIRE( tile.other_fields.size() == 1 );
    CHECK( tile.other_fields.front().first != tile.field_id );
    peer_map client;
    const auto pos = std::make_pair( 2, 3 );
    REQUIRE( client.apply( R"({"base":0,"version":1,"z":0,"cells":[
        [2,3,"t_floor","","",0,0,"",0,false,"","fd_fire",1,false,0,[["fd_smoke",2]]]]})", true ) );
    REQUIRE( client.cells.at( pos ).other_fields.size() == 1 );
    CHECK( client.cells.at( pos ).other_fields.front().second == 2 );
    CHECK_FALSE( client.apply( R"({"base":1,"version":2,"z":0,"cells":[
        [2,3,"t_floor","","",0,0,"",0,false,"","fd_fire",1,false,0,[["fd_fire",2]]]]})", false ) );
    CHECK( client.version == 1 );
    REQUIRE( client.apply( R"({"base":1,"version":2,"z":0,"cells":[
        [2,3,"t_floor","","",0,0,"",0,false,"","fd_fire",1]]})", false ) );
    CHECK( client.cells.at( pos ).other_fields.empty() );
    CHECK( client.cells.at( pos ).field_id == "fd_fire" );
}

TEST_CASE( "multiplayer_shared_vehicle_cache_follows_removal", "[direct_lobby][mp_region]" )
{
    clear_map();
    map &primary = get_map();
    const tripoint_bub_ms tile( MAPSIZE * SEEX - 4, 60, 0 );
    const auto pos = primary.get_abs( tile );
    vehicle *cart = primary.add_vehicle( vproto_id( "shopping_cart" ), tile, 0_degrees, 100, 0 );
    REQUIRE( cart );
    auto guest = realtime::region_for( primary, pos + point( 12, 0 ) );
    REQUIRE( guest );
    const auto local = guest->get_bub( pos );
    REQUIRE( guest->veh_at( local ) );
    CHECK( &guest->veh_at( local )->vehicle() == cart );
    CHECK( guest->veh_at( local ).cargo() );
    CHECK( cart->pos_bub( primary ) == tile );
    primary.destroy_vehicle( cart );
    realtime::refresh_region( *guest );
    CHECK_FALSE( guest->veh_at( local ) );
    guest.reset();
    CHECK_FALSE( primary.veh_at( tile ) );
    clear_map();
}

TEST_CASE( "multiplayer_remote_cargo_and_ground_items_tick_once", "[direct_lobby][mp_region]" )
{
    clear_map();
    map &primary = get_map();
    const auto edge = primary.get_abs( tripoint_bub_ms( MAPSIZE * SEEX - 4, 60, 0 ) );
    const auto far = edge + point( 12, 0 );
    auto owner = realtime::region_for( primary, far );
    REQUIRE( owner );
    auto other = realtime::region_for( primary, far + point( 20, 0 ) );
    REQUIRE( other );
    REQUIRE( other != owner );
    const swap_map context( *owner );
    const auto tile = owner->get_bub( far );
    owner->ter_set( tile, ter_id( "t_pavement" ) );
    owner->furn_set( tile, furn_id( "f_null" ) );
    vehicle *cart = owner->add_vehicle( vproto_id( "shopping_cart" ), tile, 0_degrees, 100, 0 );
    REQUIRE( cart );
    const auto cargo = owner->veh_at( tile ).cargo();
    REQUIRE( cargo );
    cargo->items().clear();
    item battery( itype_id( "medium_battery_cell" ) );
    battery.ammo_set( battery.ammo_default(), 56 );
    item lamp( itype_id( "flashlight_on" ) );
    lamp.put_in( battery, pocket_type::MAGAZINE_WELL );
    lamp.active = true;
    REQUIRE( cart->add_item( *owner, cargo->part(), lamp ) );
    const auto shared = owner->get_bub( edge );
    owner->add_item( shared, lamp );
    const auto initial = lamp.energy_remaining();
    lamp.process( *owner, nullptr, tile );
    REQUIRE( lamp.energy_remaining() < initial );
    realtime::refresh_region( *other );
    cart->velocity = 0;
    cart->avg_velocity = 128;
    other->process_realtime_vehicles( 1_seconds );
    CHECK( cart->avg_velocity == 128 );
    owner->process_realtime_vehicles( 1_seconds );
    CHECK( cart->avg_velocity == 64 );
    owner->process_items( 1 );
    other->process_items( 1 );
    CHECK( cargo->items().begin()->energy_remaining() == lamp.energy_remaining() );
    CHECK( owner->i_at( shared ).only_item().energy_remaining() == initial );
    primary.process_items( 1 );
    CHECK( owner->i_at( shared ).only_item().energy_remaining() == lamp.energy_remaining() );
    owner->i_clear( shared );
    owner->destroy_vehicle( cart );
}

#include "realtime_vehicle.h"

TEST_CASE( "guest_towing_links_rejoin_by_chassis_across_the_host_map_edge",
           "[direct_lobby][mp_region][mp_car][mp_tow]" )
{
    using namespace realtime;
    clear_map();
    clear_avatar();
    auto &primary = get_map();
    auto &host = get_avatar();
    host.setpos( primary, tripoint_bub_ms( 64, 64, 0 ) );
    const auto origin = primary.get_abs_sub();
    const auto edge = primary.get_abs( tripoint_bub_ms( SEEX * primary.getmapsize() - 1, 64, 0 ) );
    const auto far = edge + point( 16, 0 );
    auto view = region_for( primary, far );
    REQUIRE( view );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81273 ) );
    // clear_map() only prepares the primary map. The remote spawn may
    // otherwise be impassable before either towing vehicle even exists.
    const auto spawn = view->get_bub( far );
    view->ter_set( spawn, ter_id( "t_pavement" ) );
    view->furn_set( spawn, furn_id( "f_null" ) );
    REQUIRE( view->passable( spawn ) );
    REQUIRE_FALSE( get_creature_tracker().creature_at( far ) );
    guest.setpos( *view, spawn );
    native_player_simulation sim( *g, primary, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const on_out_of_scope detach( [&] { sim.detach_guest( remote ); } );
    const auto add = [&]( map &area, int dx, std::uint64_t id ) {
        const auto tile = area.get_bub( edge + point( dx, 3 ) );
        REQUIRE( area.inbounds( tile ) );
        area.ter_set( tile, ter_id( "t_pavement" ) );
        area.furn_set( tile, furn_id( "f_null" ) );
        vehicle *car = area.add_vehicle( vproto_id( "none" ), tile, 0_degrees, 0, 0, false );
        REQUIRE( car );
        REQUIRE( car->install_part( area, point_rel_ms::zero, vpart_id( "frame" ) ) >= 0 );
        REQUIRE( car->install_part( area, point_rel_ms::zero, vpart_id( "hd_tow_cable" ) ) >= 0 );
        area.add_vehicle_to_cache( car );
        car->realtime_entity_id = id;
        return car;
    };
    const int layout = GENERATE( 0, 1, 2 );
    CAPTURE( layout );
    map &rear = layout == 1 ? primary : *view;
    map &front = layout == 2 ? primary : *view;
    vehicle *trailer = add( rear, layout == 1 ? -3 : 5, 10108001 );
    const on_out_of_scope remove_trailer( [&] {
        ( primary.inbounds( trailer->pos_abs() ) ? primary : *view ).destroy_vehicle( trailer );
    } );
    vehicle *replacement = add( primary, -13, 10108002 );
    const on_out_of_scope remove_replacement( [&] { primary.destroy_vehicle( replacement ); } );
    // The trailer can load before its tower. Its old local tile is occupied
    // by another valid hitch, which must never override a saved chassis ID.
    trailer->tow_data.pending_tower_id = 10108003;
    trailer->tow_data.other_towing_point = replacement->pos_bub( primary );
    sim.prepare_save();
    CHECK_FALSE( trailer->is_towed() );
    CHECK( trailer->tow_data.pending_tower_id == 10108003 );
    vehicle *tower = add( front, layout == 2 ? -3 : ( layout == 1 ? 5 : 13 ), 10108003 );
    const on_out_of_scope remove_tower( [&] {
        tower->tow_data.clear_towing();
        trailer->tow_data.clear_towing();
        front.destroy_vehicle( tower );
    } );
    sim.prepare_save();
    REQUIRE( tower->realtime_entity_id == 10108003 );
    CHECK( trailer->tow_data.get_towed_by() == tower );
    CHECK( tower->tow_data.get_towed() == trailer );
    CHECK( trailer->tow_data.pending_tower_id == 0 );
    CHECK_FALSE( replacement->is_towing() );
    CHECK( primary.get_abs_sub() == origin );
    if( layout == 1 ) {
        using namespace std::chrono_literals;
        for( int dx = -6; dx <= 22; ++dx ) {
            const auto pos = edge + point( dx, 3 );
            view->ter_set( view->get_bub( pos ), ter_id( "t_pavement" ) );
            view->furn_set( view->get_bub( pos ), furn_id( "f_null" ) );
        }
        sim.step( 50ms, {} );
        for( const auto &p : view->points_in_radius( view->get_bub( edge + point( 7, 3 ) ), 15, 0 ) ) {
            if( monster *animal = get_creature_tracker().creature_at<monster>( view->get_abs( p ) ) ) {
                g->remove_zombie( *animal );
            }
        }
        for( vehicle *car : { tower, trailer } ) {
            map &area = car == tower ? front : rear;
            REQUIRE( car->install_part( area, point_rel_ms::zero, vpart_id( "wheel_mount_light" ) ) >= 0 );
            REQUIRE( car->install_part( area, point_rel_ms::zero, vpart_id( "wheel_small" ) ) >= 0 );
            car->realtime_pose = ground_vehicle_pose( *car );
        }
        for( int tick = 0; tick < 40; ++tick ) {
            tower->velocity = 900;
            tower->realtime_pose->speed = 900;
            sim.step( 50ms, {} );
        }
        CAPTURE( trailer->pos_abs(), tower->pos_abs() );
        CHECK_FALSE( primary.inbounds( trailer->pos_abs() ) );
        CHECK( trailer->tow_data.get_towed_by() == tower );
        CHECK_FALSE( primary.veh_at( edge + point( 0, 3 ) ) );
        CHECK_FALSE( primary.realtime_vehicle_by_id( trailer->realtime_entity_id ) );
        CHECK( view->realtime_vehicle_by_id( trailer->realtime_entity_id ) == trailer );
        CHECK( primary.get_abs_sub() == origin );

        // Return the same chassis to the main bubble. It must be indexed
        // again without a duplicate step from the overlapping guest window.
        tower->tow_data.clear_towing();
        trailer->tow_data.clear_towing();
        const auto before = ground_vehicle_pose( *trailer ).x;
        for( int tick = 0; tick < 40; ++tick ) {
            trailer->velocity = -900;
            trailer->realtime_pose->speed = -900;
            sim.step( 50ms, {} );
        }
        const auto distance = before - ground_vehicle_pose( *trailer ).x;
        CAPTURE( distance );
        CHECK( distance > 6.0 );
        CHECK( distance < 9.0 );
        REQUIRE( primary.inbounds( trailer->pos_abs() ) );
        CHECK( primary.realtime_vehicle_by_id( trailer->realtime_entity_id ) == trailer );
        REQUIRE( primary.veh_at( trailer->pos_abs() ) );
        CHECK( &primary.veh_at( trailer->pos_abs() )->vehicle() == trailer );
        REQUIRE( view->veh_at( trailer->pos_abs() ) );
        CHECK( &view->veh_at( trailer->pos_abs() )->vehicle() == trailer );
        CHECK( primary.get_abs_sub() == origin );
    }
}

TEST_CASE( "multiplayer_remote_driver_tracks_one_chassis_without_shifting_host", "[direct_lobby][mp_region]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    auto &primary = get_map();
    auto &host = get_avatar();
    host.setpos( primary, tripoint_bub_ms( 64, 64, 0 ) );
    const auto origin = primary.get_abs_sub();
    const auto far = host.pos_abs() + point( 82, 0 );
    auto view = region_for( primary, far );
    REQUIRE( view );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81272 ) );
    guest.setpos( *view, view->get_bub( far ) );
    const auto prepare = []( map &area, const avatar &body ) {
        const auto tile = body.pos_bub( area );
        for( const auto &p : area.points_in_radius( tile, 4 ) ) {
            area.ter_set( p, ter_id( "t_pavement" ) );
            area.furn_set( p, furn_id( "f_null" ) );
        }
        vehicle *car = area.add_vehicle( vproto_id( "none" ), tile, 0_degrees, 0, 0, false );
        REQUIRE( car );
        REQUIRE( car->install_part( area, point_rel_ms::zero, vpart_id( "frame" ) ) >= 0 );
        REQUIRE( car->install_part( area, point_rel_ms::zero, vpart_id( "aisle" ) ) >= 0 );
        REQUIRE( car->install_part( area, point_rel_ms::zero, vpart_id( "wheel_mount_light" ) ) >= 0 );
        REQUIRE( car->install_part( area, point_rel_ms::zero, vpart_id( "wheel_small" ) ) >= 0 );
        area.add_vehicle_to_cache( car );
        car->realtime_pose = ground_vehicle_pose( *car );
        return car;
    };
    vehicle *first = prepare( primary, host );
    vehicle *second = prepare( *view, guest );
    const on_out_of_scope cleanup( [&] {
        primary.destroy_vehicle( first );
        view->destroy_vehicle( second );
    } );
    native_player_simulation sim( *g, primary, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    sim.set_2d_vehicle_controls( true );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    // The first guest tick populates the remote bubble. A wild animal on
    // the road would turn this drag test into an actual impact.
    sim.step( 50ms, {} );
    for( const auto &p : view->points_in_radius( view->get_bub( far ), 5, 0 ) ) {
        if( monster *animal = get_creature_tracker().creature_at<monster>( view->get_abs( p ) ) ) {
            g->remove_zombie( *animal );
        }
    }
    for( vehicle *car : { first, second } ) {
        car->realtime_pose->speed = 1200;
        car->velocity = 1200;
    }
    primary.board_vehicle( host.pos_bub( primary ), &host );
    view->board_vehicle( guest.pos_bub( *view ), &guest );
    REQUIRE( primary.get_abs_sub() == origin );
    REQUIRE( first->get_passenger( 0 ) == &host );
    REQUIRE( second->get_passenger( 0 ) == &guest );
    guest.controlling_vehicle = true;
    host.controlling_vehicle = true;
    const auto initial = ground_vehicle_pose( *first );
    // Passenger mass affects drag. Compare each chassis to its own one-step
    // deceleration so a missing or duplicate physics update fails immediately.
    const auto expected = []( map &area, vehicle &car ) {
        const double speed = ground_vehicle_pose( car ).speed;
        return speed - std::max( 100, car.slowdown( area, static_cast<int>( speed ) ) ) * 0.05;
    };
    for( int tick = 0; tick < 8; ++tick ) {
        const double local_speed = expected( primary, *first );
        const double remote_speed = expected( *view, *second );
        CAPTURE( tick );
        sim.step( 50ms, {} );
        CHECK( ground_vehicle_pose( *first ).speed == Approx( local_speed ) );
        CHECK( ground_vehicle_pose( *second ).speed == Approx( remote_speed ) );
    }
    const auto a = ground_vehicle_pose( *first );
    const auto b = ground_vehicle_pose( *second );
    CHECK( a.x > initial.x + 0.5 );
    CHECK( b.x > initial.x + 82.5 );
    CHECK( primary.get_abs_sub() == origin );
    CHECK( guest.pos_abs() == second->pos_abs() );
    CHECK( host.pos_abs() == first->pos_abs() );
    CHECK( first->realtime_entity_id != second->realtime_entity_id );
    const auto id = sim.player_input( remote )->entity;
    CHECK( sim.snapshot( remote, {} ).entities.at( id ).position.x == Approx( b.x ) );
    view->unboard_vehicle( guest.pos_bub( *view ) );
    primary.unboard_vehicle( host.pos_bub( primary ) );
    sim.detach_guest( remote );
    CHECK_FALSE( remote_passenger( guest.getID() ) );
}

TEST_CASE( "multiplayer_environment_deltas_are_atomic_and_independent_of_map_actions",
           "[direct_lobby][mp_world]" )
{
    using namespace fp3d_multiplayer;
    peer_view client;
    client.terrain.version = 67;
    const auto packet = []( const peer_environment &now, const std::optional<peer_environment> &prev,
                            int tick ) {
        std::ostringstream buffer;
        JsonOut out( buffer );
        out.start_object();
        out.member( "tick", tick );
        out.member( "version", tick );
        now.write_changes( out, prev );
        out.member( "players" );
        out.start_array();
        out.start_object();
        out.member( "id", 3 );
        out.member( "x", 12 );
        out.member( "y", 84 );
        out.member( "z", 0 );
        out.member( "name", "QA" );
        out.member( "left", false );
        out.member( "layers", std::vector<std::string>{ "player_male" } );
        out.end_object();
        out.end_array();
        out.end_object();
        return buffer.str();
    };
    const peer_environment initial{ 4294967295u, 50, 90300, SPRING, "rain", -124, 315, 12, true };
    REQUIRE( client.apply_poses( packet( initial, std::nullopt, 1 ) ) );
    REQUIRE( client.environment );
    CHECK( client.environment->seed == initial.seed );
    CHECK( client.environment->centigrade_hundredths == -124 );
    auto later = initial;
    later.turn += 50;
    later.lightning = false;
    later.weather = "cloudy";
    const auto delta = packet( later, initial, 2 );
    CHECK( delta.find( "wind_dir" ) == std::string::npos );
    CHECK( delta.find( "seed" ) == std::string::npos );
    REQUIRE( client.apply_poses( delta ) );
    CHECK( client.environment->weather == "cloudy" );
    CHECK_FALSE( client.environment->lightning );
    CHECK( client.environment->wind_direction == 315 );
    CHECK( client.environment->turn == later.turn );
    auto invalid = later;
    invalid.season = NUM_SEASONS;
    CHECK_FALSE( client.apply_poses( packet( invalid, later, 3 ) ) );
    CHECK( client.tick == 2 );
    CHECK( client.environment->season == SPRING );
    CHECK( client.terrain.version == 67 );
    const auto event = R"({"tick":3,"version":3,"notice":"Weather changed","players":[{"id":3,"x":12,"y":84,"z":0,"name":"QA","left":false,"layers":["player_male"]}]})";
    REQUIRE( client.apply_poses( event ) );
    REQUIRE( client.history.size() == 1 );
    CHECK( client.history.back().second == "Weather changed" );
    CHECK( client.environment->turn == later.turn );
}

TEST_CASE( "multiplayer_remote_weather_is_scoped_to_the_active_map", "[direct_lobby][mp_region]" )
{
    using namespace realtime;
    clear_avatar();
    clear_map();
    map &primary = get_map();
    avatar &host = get_avatar();
    host.setpos( primary, tripoint_bub_ms( 64, 64, 0 ) );
    weather_manager &climate = get_weather();
    climate.update_weather();
    const auto far = host.pos_abs() + point( 82, 0 );
    const auto view = region_for( primary, far );
    REQUIRE( view );
    const auto original = climate.temperature;
    const auto wind = weather_generator::current_winddir;
    const auto host_wet = host.get_part_wetness( host.get_root_body_part() );
    avatar guest;
    guest.set_body();
    guest.normalize();
    const auto p = view->get_bub( far );
    guest.setpos( *view, p );
    {
        const swap_map context( *view );
        weather_manager &local = get_weather();
        REQUIRE( &local != &climate );
        const auto engine = rng_get_engine();
        sample_weather( *view, local, climate );
        CHECK( rng_get_engine() == engine );
        CHECK( weather_generator::current_winddir == wind );
        CHECK( project_to<coords::sm>( local.weather_precise->location ) == guest.pos_abs_sm() );
        CHECK( local.nextweather == climate.nextweather );
        local.forced_temperature = units::from_celsius( 35 );
        CHECK( local.get_temperature( p ) == units::from_celsius( 35 ) );
        local.weather_id = weather_type_id( "rain" );
        view->ter_set( p, ter_id( "t_grass" ) );
        view->furn_set( p, furn_id( "f_null" ) );
        refresh_region( *view );
        REQUIRE( view->is_outside( p ) );
        const auto root = guest.get_root_body_part();
        REQUIRE( guest.get_part_wetness( root ) == 0 );
        player_exposure( guest, calendar::turn );
        CHECK( guest.get_part_wetness( root ) == 0 );
        player_exposure( guest, calendar::turn - 1_hours );
        CHECK( guest.get_part_wetness( root ) > 0 );
    }
    CHECK( &get_weather() == &climate );
    CHECK( climate.temperature == original );
    CHECK( host.get_part_wetness( host.get_root_body_part() ) == host_wet );
}

static void place_handover_guest( avatar &other, map &view, const tripoint_abs_ms &far )
{
    // clear_map() only resets the host's map. Paving a remote square does
    // not remove a parked vehicle or an occupant from the shared submap.
    const auto next = far + point( SEEX, 0 );
    const swap_map context( view );
    for( const auto &p : view.points_in_radius( view.get_bub( next ), 4, 0 ) ) {
        const auto pos = view.get_abs( p );
        if( project_to<coords::sm>( pos ) != project_to<coords::sm>( next ) ||
            view.veh_at( p ) || get_creature_tracker().creature_at( pos ) ) {
            continue;
        }
        view.ter_set( p, ter_id( "t_pavement" ) );
        view.furn_set( p, furn_id( "f_null" ) );
        REQUIRE( view.passable( p ) );
        other.setpos( view, p );
        return;
    }
    FAIL( "No free arrival square in the adjacent submap" );
}

TEST_CASE( "multiplayer_remote_npc_survives_handover", "[direct_lobby][mp_region]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    auto &primary = get_map();
    auto &host = get_avatar();
    host.setpos( primary, tripoint_bub_ms( 64, 64, 0 ) );
    const auto origin = primary.get_abs_sub();
    const auto far = host.pos_abs() + point( 82, 0 );
    character_id id;
    const auto spot = far + point( 1, 0 );
    auto view = region_for( primary, far );
    REQUIRE( view );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81277 ) );
    guest.setpos( *view, view->get_bub( far ) );
    auto &tracker = get_creature_tracker();
    native_player_simulation sim( *g, primary, host, tracker, get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    {
        const swap_map context( *view );
        for( const auto &p : view->points_in_radius( view->get_bub( far ), 6 ) ) {
            view->ter_set( p, ter_id( "t_pavement" ) );
            view->furn_set( p, furn_id( "f_null" ) );
        }
        id = view->place_npc( view->get_bub( spot ).xy(), npc_template_id( "test_talker" ) );
    }
    const auto person = overmap_buffer.find_npc( id );
    REQUIRE( person );
    const efftype_id sleep( "sleep" );
    // Measure a single effect tick across overlapping regions. Sunlight and
    // nearby sounds must not end the sleep effect during this measurement.
    person->add_effect( efftype_id( "narcosis" ), 2_hours );
    person->add_effect( sleep, 1_hours );
    REQUIRE_FALSE( tracker.creature_at<npc>( spot ) );
    REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    sim.step( 50ms, {} );
    REQUIRE( tracker.creature_at<npc>( spot ) == person.get() );
    const auto entity = person->realtime_entity_id();
    REQUIRE( entity );
    g->reload_npcs();
    REQUIRE( tracker.creature_at<npc>( spot ) == person.get() );
    avatar other;
    other.set_body();
    other.normalize();
    other.setID( character_id( 81278 ) );
    place_handover_guest( other, *view, far );
    REQUIRE( sim.attach_guest( player_id{ 3 }, other, 0 ) );
    const auto before = person->get_effect_dur( sleep );
    for( int i = 0; i < 20; ++i ) {
        sim.step( 50ms, {} );
    }
    CHECK( person->get_effect_dur( sleep ) == before - 1_turns );
    sim.detach_guest( player_id{ 2 } );
    REQUIRE( tracker.creature_at<npc>( spot ) == person.get() );
    CHECK( person->realtime_entity_id() == entity );
    sim.detach_guest( player_id{ 3 } );
    CHECK_FALSE( tracker.creature_at<npc>( spot ) );
    REQUIRE( sim.attach_guest( player_id{ 4 }, guest, 0 ) );
    sim.step( 50ms, {} );
    REQUIRE( tracker.creature_at<npc>( spot ) == person.get() );
    CHECK( person->realtime_entity_id() == entity );
    CHECK( primary.get_abs_sub() == origin );
    sim.detach_guest( player_id{ 4 } );
    overmap_buffer.remove_npc( id );
}

TEST_CASE( "multiplayer_remote_monster_survives_handover", "[direct_lobby][mp_region]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    auto &primary = get_map();
    auto &host = get_avatar();
    host.setpos( primary, tripoint_bub_ms( 64, 64, 0 ) );
    const auto origin = primary.get_abs_sub();
    const auto far = host.pos_abs() + point( 82, 0 );
    const auto animal = far + point( 1, 0 );
    auto view = region_for( primary, far );
    REQUIRE( view );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81275 ) );
    guest.setpos( *view, view->get_bub( far ) );
    auto &tracker = get_creature_tracker();
    native_player_simulation sim( *g, primary, host, tracker, get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    {
        const swap_map context( *view );
        for( const auto &p : view->points_in_radius( view->get_bub( far ), 6 ) ) {
            view->ter_set( p, ter_id( "t_pavement" ) );
            view->furn_set( p, furn_id( "f_null" ) );
        }
        monster &cat = spawn_test_monster( "mon_cat", view->get_bub( animal ) );
        cat.add_effect( efftype_id( "tied" ), 1_days );
        g->despawn_monster( cat );
    }
    REQUIRE_FALSE( tracker.creature_at<monster>( animal ) );
    REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    sim.step( 50ms, {} );
    auto *cat = tracker.creature_at<monster>( animal );
    REQUIRE( cat );
    REQUIRE( cat->realtime_entity_id() );
    const auto id = cat->realtime_entity_id();
    fp3d_multiplayer::peer_view client;
    {
        const swap_map context( *view );
        REQUIRE( client.apply_creatures( fp3d_multiplayer::capture_creatures( guest, 1 ) ) );
        REQUIRE( client.creatures.count( id ) == 1 );
        CHECK( client.creatures.at( id ).layers.front() == "mon_cat" );
    }
    REQUIRE( client.apply_creatures( fp3d_multiplayer::capture_creatures( host, 2 ) ) );
    CHECK_FALSE( client.creatures.count( id ) );
    avatar other;
    other.set_body();
    other.normalize();
    other.setID( character_id( 81276 ) );
    place_handover_guest( other, *view, far );
    REQUIRE( sim.attach_guest( player_id{ 3 }, other, 0 ) );
    sim.step( 50ms, {} );
    sim.detach_guest( player_id{ 2 } );
    sim.step( 50ms, {} );
    REQUIRE( tracker.creature_at<monster>( animal ) == cat );
    CHECK( cat->realtime_entity_id() == id );
    sim.detach_guest( player_id{ 3 } );
    CHECK_FALSE( tracker.creature_at<monster>( animal ) );
    REQUIRE( sim.attach_guest( player_id{ 4 }, guest, 0 ) );
    sim.step( 50ms, {} );
    REQUIRE( tracker.creature_at<monster>( animal ) );
    CHECK( tracker.creature_at<monster>( animal )->has_effect( efftype_id( "tied" ) ) );
    CHECK( tracker.creature_at<monster>( animal )->realtime_entity_id() == id );
    std::vector<Creature *> occupants;
    tracker.projected_occupants( animal, occupants );
    CHECK( occupants.size() == 1 );
    CHECK( primary.get_abs_sub() == origin );
    // Remove the fixture before the last guest returns it to the overmap.
    // clear_map() in the following cases only clears the primary bubble.
    g->remove_zombie( *tracker.creature_at<monster>( animal ) );
    sim.detach_guest( player_id{ 4 } );
}

TEST_CASE( "multiplayer_guest_is_visible_to_native_monsters", "[direct_lobby][mp_region]" )
{
    using namespace realtime;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &primary = get_map();
    auto &host = get_avatar();
    const tripoint_bub_ms center( 64, 64, 0 );
    host.setpos( primary, center + tripoint( -8, 0, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81274 ) );
    guest.setpos( primary, center + tripoint::east );
    auto &zed = spawn_test_monster( "mon_zombie", center );
    auto &tracker = get_creature_tracker();
    native_player_simulation sim( *g, primary, host, tracker, get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    primary.build_map_cache( 0, true );
    REQUIRE( zed.sees( primary, guest ) );
    REQUIRE( zed.sees( primary, host ) );
    zed.plan();
    CHECK( zed.attack_target() == &guest );
    sim.detach_guest( remote );
    CHECK_FALSE( tracker.creature_at( guest.pos_abs() ) );
    CHECK_FALSE( zed.attack_target() );
    zed.plan();
    CHECK( zed.attack_target() == &host );
}

TEST_CASE( "multiplayer_dashboard_follows_one_station_and_one_driver", "[direct_lobby][mp_car]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    clear_avatar();
    clear_map();
    auto &here = get_map();
    auto &host = get_avatar();
    const tripoint_bub_ms tile( 65, 65, 0 );
    host.setpos( here, tile );
    auto *car = here.add_vehicle( vproto_id( "none" ), tile, 0_degrees, 0, 0, false );
    REQUIRE( car );
    const on_out_of_scope cleanup( [&] {
        if( host.in_vehicle ) {
            here.unboard_passenger( host, host.pos_bub( here ) );
        }
        here.destroy_vehicle( car );
    } );
    for( const point_rel_ms mount : { point_rel_ms::zero, point_rel_ms( 1, 0 ) } ) {
        for( const char *part : { "frame", "seat", "controls" } ) {
            REQUIRE( car->install_part( here, mount, vpart_id( part ) ) >= 0 );
        }
    }
    const int lamp = car->install_part( here, point_rel_ms::zero, vpart_id( "atomic_lamp" ) );
    REQUIRE( lamp >= 0 );
    car->part( lamp ).enabled = false;
    car->is_locked = false;
    car->engine_on = true;
    here.rebuild_vehicle_level_caches();
    here.build_map_cache( 0, true );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81275 ) );
    guest.setpos( here, tile + tripoint::east );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    here.board_vehicle( tile, &host );
    const bool test_boarding = GENERATE( false, true );
    if( test_boarding ) {
        const auto at = guest.pos_abs();
        const auto seat = here.veh_at( at ).part_with_feature( VPFLAG_BOARDABLE, true );
        REQUIRE( seat );
        REQUIRE( ensure_part_identity( *car, seat->part_index() ) );
        peer_map access;
        access.version = 1;
        const auto request = [&]( const tripoint_abs_ms &p, int seq, bool exit ) {
            auto &cell = access.cells[{ p.x(), p.y() }];
            cell.chassis = car->realtime_entity_id;
            cell.seat = seat->part().realtime_part_id;
            cell.exit_seat = exit;
            access.next_action = {};
            std::ostringstream wire;
            JsonOut out( wire );
            out.start_object();
            out.member( "version", 1 );
            out.member( "sequence", seq );
            out.member( "x", p.x() );
            out.member( "y", p.y() );
            out.member( "token", 0 );
            out.member( "seat", cell.seat );
            out.member( "chassis", cell.chassis );
            out.end_object();
            return access.interact( guest, wire.str() );
        };
        REQUIRE( request( at, 1, false ) );
        REQUIRE( guest.in_vehicle );
        CHECK_FALSE( guest.controlling_vehicle );
        const auto prior = guest.realtime_tile_position()[0];
        player_command command;
        command.sequence = 1;
        command.movement.x = 1;
        sim.step( std::chrono::milliseconds( 50 ), { { player_id{ 2 }, command } } );
        CHECK( guest.realtime_tile_position()[0] > prior );
        const auto outside = at + point( 1, 0 );
        car->velocity = 200;
        CHECK_FALSE( request( outside, 2, true ) );
        CHECK( guest.in_vehicle );
        car->velocity = 0;
        REQUIRE( request( outside, 3, true ) );
        CHECK_FALSE( guest.in_vehicle );
        CHECK( guest.pos_abs() == outside );
        CHECK( car->boarded_parts().size() == 1 );
        sim.detach_guest( player_id{ 2 } );
        return;
    }
    here.board_vehicle( guest.pos_bub( here ), &guest );
    REQUIRE( host.in_vehicle );
    REQUIRE( guest.in_vehicle );
    host.controlling_vehicle = true;
    REQUIRE( car->get_driver( here ) == &host );
    REQUIRE( interact_with_vehicle_controls( guest, here, guest.pos_abs() ) );
    CHECK_FALSE( guest.controlling_vehicle );
    REQUIRE( car->get_driver( here ) == &host );
    peer_map server;
    vehicle_dashboard display;
    const auto refresh = [&] {
        fp3d_hud::data hud;
        hud.driving = fp3d_hud::vehicle_status( guest, here );
        REQUIRE( hud.driving );
        std::ostringstream wire;
        JsonOut out( wire );
        out.start_object();
        server.cabin.publish( guest, here, out, hud );
        out.end_object();
        fp3d_hud::data client;
        REQUIRE( display.read( json_loader::from_string( wire.str() ).get_object(), client ) );
        REQUIRE( client.driving );
        CHECK( client.driving->speed == hud.driving->speed );
        CHECK( client.driving->status == hud.driving->status );
        CHECK( client.driving->controlling == guest.controlling_vehicle );
        REQUIRE( display.vehicle_id == car->realtime_entity_id );
        REQUIRE( display.vehicle_id );
    };
    refresh();
    const auto id = display.vehicle_id;
    const auto rev = display.revision;
    // Keep the unlocked dashboard path in the generator matrix.
    if( GENERATE( false, true ) ) {
        host.controlling_vehicle = false;
        car->is_locked = true;
        car->engine_on = false;
        guest.set_wielded_item( item( itype_id( "screwdriver" ) ) );
        guest.invalidate_crafting_inventory();
        refresh();
        REQUIRE( display.devices.size() > 1 );
        const int row = static_cast<int>( display.devices.size() ) - 1;
        const auto current = display.revision;
        CHECK_FALSE( server.cabin.execute( guest, here, id, rev, row ) );
        REQUIRE( server.cabin.execute( guest, here, id, current, row ) );
        REQUIRE( guest.activity.id().str() == "ACT_HOTWIRE_CAR" );
        CHECK_FALSE( server.cabin.execute( guest, here, id, current, row ) );
        CHECK_FALSE( host.activity );
        const bool lost_tool = GENERATE( true, false );
        if( lost_tool ) {
            guest.get_wielded_item().remove_item();
        } else {
            guest.set_skill_level( skill_id( "mechanics" ), 10 );
        }
        guest.activity.moves_left = 1;
        sim.step( std::chrono::milliseconds( 50 ), {} );
        CHECK_FALSE( guest.activity );
        CHECK( car->is_locked == lost_tool );
        CHECK_FALSE( server.cabin.execute( guest, here, id, current, row ) );
        CHECK_FALSE( host.activity );
        return;
    }
    REQUIRE( display.devices.size() == 1 );
    CHECK_FALSE( server.cabin.execute( guest, here, id + 1, rev, 0 ) );
    CHECK_FALSE( server.cabin.execute( guest, here, id, rev + 1, 0 ) );
    CHECK_FALSE( server.cabin.execute( guest, here, id, rev, 1 ) );
    CHECK_FALSE( server.cabin.execute( host, here, id, rev, 0 ) );
    CHECK_FALSE( car->part( lamp ).enabled );
    REQUIRE( server.interact( guest, R"({"sequence":1,"row":0,"dashboard":)" +
                              std::to_string( id ) + R"(,"revision":)" + std::to_string( rev ) + "}" ) );
    CHECK( car->part( lamp ).enabled );
    refresh();
    CHECK_FALSE( server.cabin.execute( guest, here, id, rev, 0 ) );
    CHECK( car->part( lamp ).enabled );
    host.controlling_vehicle = false;
    REQUIRE( server.cabin.execute( guest, here, id, display.revision, -1 ) );
    REQUIRE( car->get_driver( here ) == &guest );
    refresh();
    REQUIRE( server.cabin.execute( guest, here, id, display.revision, -1 ) );
    CHECK_FALSE( guest.controlling_vehicle );
    REQUIRE( guest.in_vehicle );
    refresh();
    guest.set_realtime_tile_position( .75, .625 );
    const auto saved = remember_seat( here, guest );
    REQUIRE( saved );
    const int index = passenger_seat( *car, guest );
    REQUIRE( index >= 0 );
    const auto saved_flags = [&]( int part ) {
        std::ostringstream wire;
        JsonOut out( wire );
        car->part( part ).serialize( out );
        const auto obj = json_loader::from_string( wire.str() ).get_object();
        obj.allow_omitted_members();
        return obj.get_int( "flags" ) & static_cast<int>( vp_flag::passenger_flag );
    };
    CHECK_FALSE( saved_flags( index ) );
    CHECK( saved_flags( passenger_seat( *car, host ) ) );
    CHECK( car->get_passenger( index ) == &guest );
    sim.detach_guest( player_id{ 2 } );
    CHECK_FALSE( server.cabin.execute( guest, here, id, display.revision, 0 ) );
    CHECK( car->part( lamp ).enabled );
    CHECK( car->boarded_parts().size() == 1 );
    guest.in_vehicle = true; // as read from the disconnected character
    auto stale = *saved;
    ++stale.chassis;
    CHECK_FALSE( rejoin_seat( here, guest, stale ) );
    stale = *saved;
    stale.part = car->part( passenger_seat( *car, host ) ).realtime_part_id;
    CHECK_FALSE( rejoin_seat( here, guest, stale ) );
    stale.part = saved->part + 100;
    CHECK_FALSE( rejoin_seat( here, guest, stale ) );
    host.controlling_vehicle = true;
    car->realtime_pose = ground_vehicle_pose( *car );
    car->realtime_pose->heading += 90;
    car->realtime_pose->x += .125;
    REQUIRE( rejoin_seat( here, guest, *saved ) );
    REQUIRE( sim.attach_guest( player_id{ 3 }, guest, 0 ) );
    REQUIRE( car->get_driver( here ) == &host );
    CHECK( passenger_seat( *car, guest ) == index );
    CHECK( guest.pos_abs() != here.get_abs( tile + tripoint::east ) );
    const auto after = remember_seat( here, guest );
    REQUIRE( after );
    CHECK( after->forward == Approx( saved->forward ) );
    CHECK( after->right == Approx( saved->right ) );
    sim.detach_guest( player_id{ 3 } );
}

TEST_CASE( "guest_driver_keeps_host_passenger_on_the_same_mount_between_tile_crossings",
           "[mp_car][mp_region]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    map &here = get_map();
    auto &host = get_avatar();
    const tripoint_bub_ms tile( 64, 64, 0 );
    for( const auto &p : here.points_in_radius( tile, 9, 0 ) ) {
        here.ter_set( p, ter_id( "t_pavement" ) );
        here.furn_set( p, furn_id( "f_null" ) );
    }
    auto *car = here.add_vehicle( vproto_id( "car" ), tile, 0_degrees, 100, 0, false );
    REQUIRE( car );
    const on_out_of_scope remove( [&] { here.destroy_vehicle( car ); } );
    car->is_locked = false;
    car->realtime_pose = ground_vehicle_pose( *car );
    here.rebuild_vehicle_level_caches();
    host.setpos( here, tile + tripoint::south );
    here.board_vehicle( host.pos_bub( here ), &host );
    const int seat = passenger_seat( *car, host );
    REQUIRE( seat >= 0 );
    const on_out_of_scope leave( [&] { here.unboard_vehicle( host.pos_bub( here ) ); } );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81272 ) );
    guest.setpos( here, tile );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    sim.set_2d_vehicle_controls( true );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const on_out_of_scope detach( [&] { sim.detach_guest( remote ); } );
    here.board_vehicle( tile, &guest );
    guest.controlling_vehicle = true;
    REQUIRE( driven_vehicle( here, guest ) == car );
    car->engine_on = true;
    car->velocity = 500;
    car->realtime_pose->speed = 500;
    const auto start = mount_position( *car, seat );
    for( int tick = 1; tick <= 12; ++tick ) {
        player_command command;
        command.sequence = tick;
        command.movement.x = 1;
        sim.step( 50ms, { { remote, command } } );
        const auto expected = mount_position( *car, seat );
        const auto actual = sim.player_position();
        CAPTURE( tick, actual.x, actual.y, expected.x, expected.y );
        REQUIRE( passenger_seat( *car, host ) == seat );
        REQUIRE( std::hypot( expected.x - actual.x, expected.y - actual.y ) < .001 );
    }
    const auto end = mount_position( *car, seat );
    CHECK( std::hypot( end.x - start.x, end.y - start.y ) > .5 );
}

TEST_CASE( "multiplayer_remote_driver_starts_the_selected_vehicle", "[direct_lobby][mp_region]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    auto &primary = get_map();
    auto &host = get_avatar();
    host.setpos( primary, tripoint_bub_ms( 64, 64, 0 ) );
    const auto origin = primary.get_abs_sub();
    auto far = host.pos_abs() + point( 82, 0 );
    bool electric = false;
    bool dual = false;
    bool disconnect = false;
    SECTION( "a disconnected remote driver cannot finish starting the scooter" ) {
        electric = disconnect = true;
    }
    SECTION( "both players drive electric scooters in distinct regions" ) {
        dual = electric = true;
    }
    SECTION( "electric scooter parked inside a shared submap" ) {
        electric = true;
        far = host.pos_abs() + point( 6, -16 );
    }
    SECTION( "shared vehicle after an idle interval" ) {
        far = host.pos_abs() + point( 6, -16 );
    }
    SECTION( "independent region after an idle interval" ) {
        REQUIRE_FALSE( primary.inbounds( far ) );
    }
    auto view = region_for( primary, far );
    REQUIRE( view );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81273 ) );
    guest.setpos( *view, view->get_bub( far ) );
    const auto tile = view->get_bub( far );
    // The scooter travels beyond the first five tiles before the brake input.
    const auto road = view->points_in_radius( tile + point( 8, 0 ), 13, 0 );
    for( const auto &p : road ) {
        view->ter_set( p, ter_id( "t_pavement" ) );
        view->furn_set( p, furn_id( "f_null" ) );
    }
    map &owner = primary.inbounds( far ) ? primary : *view;
    vehicle *bike = owner.add_vehicle( vproto_id( electric ? "scooter_electric" : "bicycle" ),
                                      owner.get_bub( far ), 0_degrees, electric ? 100 : 0, 0, false );
    REQUIRE( bike );
    const on_out_of_scope clear( [&] { owner.destroy_vehicle( bike ); } );
    vehicle *local = nullptr;
    if( dual ) {
        local = primary.add_vehicle( vproto_id( "scooter_electric" ), host.pos_bub( primary ),
                                     0_degrees, 100, 0, false );
        REQUIRE( local );
        primary.board_vehicle( host.pos_bub( primary ), &host );
        host.controlling_vehicle = true;
        local->engine_on = true;
        REQUIRE( driven_vehicle( primary, host ) == local );
    }
    const on_out_of_scope release( [&] {
        if( local ) {
            primary.unboard_vehicle( host.pos_bub( primary ) );
            primary.destroy_vehicle( local );
        }
    } );
    native_player_simulation sim( *g, primary, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    sim.set_2d_vehicle_controls( true );
    sim.set_room_work_clock( true );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    auto &tracker = get_creature_tracker();
    CHECK( tracker.creature_at( far ) == &guest );
    CHECK( tracker.creature_at<Character>( far ) == &guest );
    std::vector<Creature *> occupants;
    tracker.projected_occupants( far, occupants );
    REQUIRE( occupants.size() == 1 );
    CHECK( occupants.front() == &guest );
    sim.step( 50ms, {} );
    // As in the two-driver drag test, let the remote region spawn first.
    // This test needs a clear road to measure acceleration and braking.
    for( const auto &p : road ) {
        if( monster *animal = tracker.creature_at<monster>( view->get_abs( p ) ) ) {
            g->remove_zombie( *animal );
        }
    }
    REQUIRE( bike->realtime_entity_id );
    {
        const swap_map context( *view );
        fp3d_multiplayer::peer_map controls;
        controls.version = 1;
        controls.cells[{ far.x(), far.y() }].controls = bike->realtime_entity_id;
        const auto request = std::string( R"({"sequence":1,"version":1,"token":0,"controls":)" ) +
                             std::to_string( bike->realtime_entity_id ) + R"(,"x":)" +
                             std::to_string( far.x() ) + R"(,"y":)" + std::to_string( far.y() ) + "}";
        REQUIRE( controls.interact( guest, request ) );
        REQUIRE( guest.controlling_vehicle );
        REQUIRE( driven_vehicle( *view, guest ) == bike );
    }
    REQUIRE( guest.activity.id().str() == "ACT_START_ENGINES" );
    REQUIRE_FALSE( bike->engine_on );
    REQUIRE( sim.guest_activity_time( remote ) );
    CHECK( *sim.guest_activity_time( remote ) == 2s );
    for( int tick = 0; tick < 39; ++tick ) {
        sim.step( 50ms, {} );
    }
    REQUIRE_FALSE( bike->engine_on );
    REQUIRE( sim.guest_activity_time( remote ) );
    CHECK( *sim.guest_activity_time( remote ) == 50ms );
    if( disconnect ) {
        sim.set_guest_active( remote, false );
        CHECK_FALSE( guest.controlling_vehicle );
        CHECK_FALSE( guest.activity );
        sim.step( 50ms, {} );
        CHECK_FALSE( bike->engine_on );
        sim.set_guest_active( remote, true );
        sim.step( 50ms, {} );
        CHECK_FALSE( bike->engine_on );
        sim.detach_guest( remote );
        return;
    }
    sim.step( 50ms, {} );
    REQUIRE( bike->engine_on );
    CHECK_FALSE( sim.guest_activity_time( remote ) );
    const auto before = ground_vehicle_pose( *bike );
    const auto start = host.pos_abs();
    for( int tick = 1; tick <= 25; ++tick ) {
        player_command command;
        command.sequence = tick;
        command.movement.y = -1;
        if( dual ) {
            sim.step( 50ms, { { player_id{ 1 }, command }, { remote, command } } );
        } else {
            sim.step( 50ms, { { remote, command } } );
        }
    }
    CHECK( bike->engine_on );
    CHECK( ground_vehicle_pose( *bike ).x > before.x );
    CHECK( primary.get_abs_sub() == origin );
    if( dual ) {
        CHECK( host.in_vehicle );
        CHECK( local->engine_on );
        CHECK( ground_vehicle_pose( *local ).x > start.x() + 0.5 );
        CHECK( local->realtime_entity_id != bike->realtime_entity_id );
        CHECK( local->get_driver( primary ) == &host );
        CHECK( bike->get_driver( *view ) == &guest );
        CHECK( guest.pos_abs() == bike->pos_abs() );
        CHECK( host.pos_abs() == local->pos_abs() );
    } else {
        CHECK_FALSE( host.in_vehicle );
    }
    const double speed = ground_vehicle_pose( *bike ).speed;
    REQUIRE( speed > 0.0 );
    player_command brake;
    brake.sequence = 26;
    brake.movement.brake = true;
    sim.step( 50ms, { { remote, brake } } );
    CHECK( ground_vehicle_pose( *bike ).speed == Approx( std::max( 0.0, speed - 250.0 ) ) );
    sim.detach_guest( remote );
    if( dual ) {
        CHECK( local->get_driver( primary ) == &host );
        CHECK( local->engine_on );
    }
    CHECK_FALSE( guest.in_vehicle );
    CHECK_FALSE( guest.controlling_vehicle );
    CHECK( bike->boarded_parts().empty() );
    CHECK_FALSE( remote_passenger( guest.getID() ) );
    CHECK_FALSE( tracker.creature_at( guest.pos_abs() ) );
}

TEST_CASE( "guest_autodoc_checks_the_offer_and_keeps_the_patient_clock", "[mp_job][mp_operation]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    const auto start = calendar::turn;
    const on_out_of_scope restore( [&] { calendar::turn = start; } );
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    map &here = get_map();
    avatar &host = get_avatar();
    const tripoint_bub_ms couch( 64, 65, 0 );
    const auto machine = couch + point::east;
    host.setpos( here, couch + point::west );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 82998 ) );
    guest.setpos( here, couch );
    guest.recalc_sight_limits();
    here.furn_set( couch, furn_str_id( "f_autodoc_couch" ) );
    here.furn_set( machine, furn_str_id( "f_autodoc" ) );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const on_out_of_scope leave( [&] { sim.detach_guest( remote ); } );
    sim.set_room_work_clock( true );
    const efftype_id sleep( "sleep" );
    const efftype_id narcosis( "narcosis" );
    SECTION( "dialogue surgery stays paired with its original effects across absence" ) {
        guest.add_effect( narcosis, 30_turns );
        guest.add_effect( sleep, 30_turns );
        guest.assign_activity( activity_id( "ACT_CBM_SURGERY" ), to_moves<int>( 30_turns ) );
        sim.set_guest_active( remote, false );
        sim.step( 50ms, {} );
        CHECK( guest.get_effect_dur( narcosis ) == 30_turns );
        CHECK( guest.activity.moves_left == to_moves<int>( 30_turns ) );
        sim.set_guest_active( remote, true );
        for( int i = 0; i < 15; ++i ) {
            sim.step( 50ms, {} );
        }
        CHECK_FALSE( guest.activity );
        CHECK_FALSE( guest.has_effect( sleep ) );
        CHECK_FALSE( guest.has_effect( narcosis ) );
    }
    SECTION( "surgery ETA follows sleep votes and stays paused until admission" ) {
        guest.add_effect( narcosis, 30_minutes );
        guest.add_effect( sleep, 30_minutes );
        guest.assign_activity( activity_id( "ACT_CBM_SURGERY" ), to_moves<int>( 30_minutes ) );
        sim.set_guest_active( remote, false );
        host.set_sleepiness( 400 );
        host.fall_asleep( 1_hours );
        sim.step( 50ms, {} );
        REQUIRE( sim.sleep_rate() == local_simulation::sleep_calendar_multiplier );
        REQUIRE( guest.activity.moves_left == to_moves<int>( 30_minutes ) );
        sim.set_guest_active( remote, true );
        const auto fast = sim.guest_activity_time( remote );
        REQUIRE( fast );
        CHECK( *fast == 4700ms );
        for( int i = 0; i < 10; ++i ) {
            sim.step( 50ms, {} );
        }
        CHECK( sim.guest_activity_time( remote ) == *fast - 500ms );
        host.wake_up();
        sim.step( 50ms, {} );
        CHECK( sim.sleep_rate() == 1 );
        const auto normal = sim.guest_activity_time( remote );
        REQUIRE( normal );
        REQUIRE( *normal > *fast );
        CHECK( guest.get_effect_dur( narcosis ) == guest.get_effect_dur( sleep ) );
        CHECK( guest.activity.moves_left == to_moves<int>( guest.get_effect_dur( sleep ) ) );
        host.set_sleepiness( 400 );
        host.fall_asleep( 1_hours );
        sim.step( 50ms, {} );
        REQUIRE( sim.sleep_rate() == local_simulation::sleep_calendar_multiplier );
        const auto eta = sim.guest_activity_time( remote );
        REQUIRE( eta );
        REQUIRE( *eta < *fast );
        for( auto t = 50ms; t < *eta; t += 50ms ) {
            sim.step( 50ms, {} );
        }
        REQUIRE( guest.activity );
        sim.step( 50ms, {} );
        CHECK_FALSE( guest.activity );
        CHECK_FALSE( guest.has_effect( sleep ) );
        CHECK_FALSE( guest.has_effect( narcosis ) );
        CHECK( host.in_sleep_state() );
        CHECK( sim.sleep_rate() == 1 );
        host.remove_effect( sleep );
    }
    SECTION( "installation requires an up-to-date personal confirmation" ) {
        guest.set_wielded_item( item( itype_id( "bio_power_storage" ) ) );
        const bionic_id implant( "bio_power_storage" );
        auto module = guest.get_wielded_item();
        REQUIRE( module );
        module->realtime_item_id = 51899;
        item supply( itype_id( "anesthetic_kit" ) );
        supply.ammo_set( supply.ammo_default(), 1000 );
        auto kit = here.add_item_or_charges_ret_loc( couch, supply );
        REQUIRE( kit );
        kit->realtime_item_id = 51900;
        const int units = kit->ammo_remaining( &guest );
        inventory_session server;
        inventory_snapshot panel;
        REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
        const auto offered = std::find_if( panel.details.begin(), panel.details.end(),
        []( const auto &entry ) { return entry.implant_risk >= 0; } );
        REQUIRE( offered != panel.details.end() );
        CHECK( offered->id == 51899 );
        REQUIRE( offered->implant_cost > 1 );
        CHECK_FALSE( guest.activity );
        SECTION( "two partial kits are one payment" ) {
            const int cost = offered->implant_cost;
            kit->ammo_set( kit->ammo_default(), cost / 2 );
            supply.ammo_set( supply.ammo_default(), cost - cost / 2 );
            auto other = here.add_item_or_charges_ret_loc( couch, supply );
            REQUIRE( other );
            other->realtime_item_id = 51901;
            server.next_request = {};
            inventory_snapshot split;
            REQUIRE( split.read( server.handle( guest, here, "open" ) ) );
            const auto offer = std::find_if( split.details.begin(), split.details.end(),
            []( const auto &entry ) { return entry.implant_risk >= 0; } );
            REQUIRE( offer != split.details.end() );
            REQUIRE( offer->implant_cost == cost );
            const bool missing = GENERATE( false, true );
            if( missing ) {
                other.remove_item();
            }
            split.request( offer - split.details.begin(), "confirm_implant" );
            server.next_request = {};
            server.handle( guest, here, split.pending );
            if( missing ) {
                CHECK_FALSE( guest.activity );
                CHECK( module );
                CHECK( kit->ammo_remaining() == cost / 2 );
            } else {
                CHECK( guest.activity.id().str() == "ACT_OPERATION" );
                CHECK( kit->ammo_remaining() == 0 );
                CHECK( other->ammo_remaining() == 0 );
            }
        }
        SECTION( "single kit and stale offers" ) {
            const int change = GENERATE( 0, 1, 2, 3 );
            if( change == 1 ) {
                here.furn_set( machine, furn_str_id( "f_null" ) );
            } else if( change == 2 ) {
                kit.remove_item();
            } else if( change == 3 ) {
                offered->implant_risk = -1;
            }
            panel.request( offered - panel.details.begin(), "confirm_implant" );
            server.next_request = {};
            REQUIRE_FALSE( server.handle( guest, here, panel.pending ).empty() );
            CHECK_FALSE( host.activity );
            CHECK_FALSE( host.has_effect( narcosis ) );
            if( change ) {
                CHECK_FALSE( guest.activity );
                CHECK( module );
                CHECK_FALSE( guest.has_effect( narcosis ) );
                if( change != 2 ) {
                    CHECK( kit->ammo_remaining( &guest ) == units );
                }
                return;
            }
            REQUIRE( guest.activity.id().str() == "ACT_OPERATION" );
            REQUIRE( guest.activity.coords.size() == 2 );
            CHECK( guest.activity.coords.back() == here.get_abs( machine ) );
            REQUIRE( guest.has_effect( narcosis ) );
            CHECK_FALSE( module );
            const int paid = units - offered->implant_cost;
            CHECK( kit->ammo_remaining( &guest ) == paid );
            server.next_request = {};
            server.handle( guest, here, panel.pending );
            CHECK( kit->ammo_remaining( &guest ) == paid );
            // Use a successful native roll and cross the midpoint in one tick.
            REQUIRE( guest.activity.values.size() == 4 );
            guest.activity.values[1] = 50;
            guest.activity.moves_left = to_moves<int>( 601_seconds );
            sim.set_guest_active( remote, false );
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.has_bionic( implant ) );
            sim.set_guest_active( remote, true );
            sim.step( 50ms, {} );
            REQUIRE( guest.has_bionic( implant ) );
            const auto installed = guest.num_bionics();
            sim.step( 50ms, {} );
            CHECK( guest.num_bionics() == installed );
            CHECK_FALSE( host.has_bionic( implant ) );
        }
    }
}

TEST_CASE( "multiplayer_remote_sleep_uses_world_clock", "[direct_lobby][mp_region]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    const auto start = calendar::turn;
    const on_out_of_scope restore( [&] { calendar::turn = start; } );
    clear_avatar();
    clear_map();
    map &primary = get_map();
    auto &host = get_avatar();
    host.setpos( primary, tripoint_bub_ms( 60, 60, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setpos( primary, tripoint_bub_ms( 78, 60, 0 ) );
    native_player_simulation sim( *g, primary, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    REQUIRE( &sim.guest_map( player_id{ 2 } ) != &primary );
    const efftype_id sleep( "sleep" );
    // Discard sounds left by the previous scenario before advancing sleeping actors.
    sounds::reset_sounds();
    SECTION( "only the current tile and matching sleep state accept commands" ) {
        auto &area = sim.guest_map( player_id{ 2 } );
        const swap_map context( area );
        const auto pos = guest.pos_abs();
        fp3d_multiplayer::peer_map controls;
        controls.version = 1;
        controls.cells[{ pos.x(), pos.y() }] = { area.ter( area.get_bub( pos ) ).id().str(), "", "" };
        const auto request = std::string( R"({"sequence":1,"version":1,"token":0,"sleep":true,"x":)" ) +
                             std::to_string( pos.x() ) + R"(,"y":)" + std::to_string( pos.y() ) + "}";
        auto outside = controls;
        CHECK_FALSE( outside.interact( host, request ) );
        REQUIRE( controls.interact( guest, request ) );
        CHECK( guest.activity.id().str() == "ACT_TRY_SLEEP" );
        controls.next_action = {};
        CHECK_FALSE( controls.interact( guest, R"({"sequence":2,"cancel":"sleep"})" ) );
        REQUIRE( controls.interact( guest, R"({"sequence":3,"cancel":"ACT_TRY_SLEEP"})" ) );
        CHECK_FALSE( guest.activity );
        CHECK_FALSE( controls.interact( guest, request ) );
        guest.fall_asleep( 30_turns );
        REQUIRE( controls.interact( guest, R"({"sequence":4,"cancel":"sleep"})" ) );
        CHECK( guest.get_effect_dur( sleep ) == 0_turns );
        CHECK_FALSE( host.in_sleep_state() );
        sim.detach_guest( player_id{ 2 } );
    }
    SECTION( "loading and disconnected players do not block sleep or use personal time" ) {
        host.set_sleepiness( 400 );
        host.fall_asleep( 1_hours );
        const player_id endpoint{ 2 };
        sim.set_guest_active( endpoint, false );
        sim.step( 50ms, {} );
        CHECK( sim.sleep_rate() == local_simulation::sleep_calendar_multiplier );
        sim.set_guest_active( endpoint, true );
        sim.step( 50ms, {} );
        CHECK( sim.sleep_rate() == 1 );
        guest.set_sleepiness( 400 );
        guest.fall_asleep( 30_turns );
        sim.set_guest_active( endpoint, false );
        sim.step( 50ms, {} );
        CHECK( guest.get_effect_dur( sleep ) == 30_turns );
        sim.set_guest_active( endpoint, true );
        sim.step( 50ms, {} );
        CHECK( guest.get_effect_dur( sleep ) < 30_turns );
        sim.detach_guest( endpoint );
        host.remove_effect( sleep );
    }
    SECTION( "a remote sleeper wakes without waking the host" ) {
        guest.set_sleepiness( 400 );
        guest.fall_asleep( 30_turns );
        sim.step( 50ms, {} );
        CHECK( sim.sleep_rate() == 1 );
        CHECK( guest.get_effect_dur( sleep ) == 28_turns );
        host.set_sleepiness( 400 );
        host.fall_asleep( 1_hours );
        sim.step( 50ms, {} );
        CHECK( sim.sleep_rate() == local_simulation::sleep_calendar_multiplier );
        CHECK( guest.get_effect_dur( sleep ) == 9_turns );
        sim.step( 50ms, {} );
        CHECK_FALSE( guest.has_effect( sleep ) );
        CHECK( host.has_effect( sleep ) );
        CHECK( sim.sleep_rate() == 1 );
        CHECK( &get_map() == &primary );
        sim.detach_guest( player_id{ 2 } );
        host.remove_effect( sleep );
    }
}

TEST_CASE( "multiplayer_crops_follow_submap_ownership", "[direct_lobby][mp_region]" )
{
    clear_map();
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    tracker.set_continuous_projection( true );
    const on_out_of_scope reset( [&] { tracker.set_continuous_projection( previous ); } );
    map &primary = get_map();
    const auto edge = primary.get_abs( tripoint_bub_ms( MAPSIZE * SEEX - 2, 60, 0 ) );
    const auto far = edge + point( 6, 0 );
    auto owner = realtime::region_for( primary, far );
    auto next = realtime::region_for( primary, far + point( 22, 0 ) );
    REQUIRE( owner );
    REQUIRE( next );
    REQUIRE( owner != next );
    const auto start = calendar::turn - calendar::season_length();
    const ter_id harvested( "t_tree_apple_harvested" );
    const ter_id restored( "t_tree_apple" );
    owner->ter_set( owner->get_bub( edge ), harvested );
    owner->ter_set( owner->get_bub( far ), harvested );
    next->process_realtime_crops( start );
    CHECK( next->ter( next->get_bub( edge ) ) == harvested );
    CHECK( next->ter( next->get_bub( far ) ) == harvested );
    primary.process_realtime_crops( start );
    CHECK( next->ter( next->get_bub( edge ) ) == restored );
    CHECK( next->ter( next->get_bub( far ) ) == harvested );
    owner.reset();
    next->process_realtime_crops( start );
    CHECK( next->ter( next->get_bub( far ) ) == restored );
    next->ter_set( next->get_bub( far ), ter_id( "t_pavement" ) );
    next.reset();
    clear_map();
}

TEST_CASE( "multiplayer_shared_fields_and_remote_body_tick_once", "[direct_lobby][mp_region]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    map &primary = get_map();
    auto &host = get_avatar();
    host.setpos( primary, tripoint_bub_ms( 60, 60, 0 ) );
    const auto edge = primary.get_abs( tripoint_bub_ms( MAPSIZE * SEEX - 2, 60, 0 ) );
    const auto far = edge + point( 6, 0 );
    auto view = region_for( primary, far );
    REQUIRE( view );
    const field_type_str_id stain( "fd_blood" );
    const efftype_id effect( "stunned" );
    avatar guest;
    guest.set_body();
    guest.normalize();
    {
        const swap_map context( *view );
        const auto p = view->get_bub( far );
        view->ter_set( p, ter_id( "t_pavement" ) );
        view->furn_set( p, furn_id( "f_null" ) );
        guest.setpos( *view, p );
        guest.add_effect( effect, 10_turns );
        REQUIRE( view->add_field( p, stain, 1, -10_turns ) );
    }
    REQUIRE( view->add_field( view->get_bub( edge ), stain, 1, -10_turns ) );
    auto overlap = region_for( primary, far + point( 22, 0 ) );
    REQUIRE( overlap );
    REQUIRE( overlap != view );
    REQUIRE( overlap->inbounds( far ) );
    native_player_simulation sim( *g, primary, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    for( int i = 0; i < 20; ++i ) {
        sim.step( 50ms, {} );
    }
    CHECK( &get_map() == &primary );
    CHECK( primary.get_field_age( primary.get_bub( edge ), stain ) == -9_turns );
    CHECK( view->get_field_age( view->get_bub( far ), stain ) == -9_turns );
    CHECK( guest.get_effect_dur( effect ) == 9_turns );
    CHECK_FALSE( host.has_effect( effect ) );
    sim.detach_guest( player_id{ 2 } );
    view->remove_field( view->get_bub( far ), stain );
    clear_map();
}

TEST_CASE( "guest_glides_from_a_verified_ledge_without_moving_the_host",
           "[mp_glide][mp_region][glide]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map( -2, 0 );
    clear_avatar();
    clear_npcs();
    map &here = get_map();
    avatar &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 60, 60, 0 ) );
    const auto original = host.pos_abs();
    const tripoint_bub_ms start( 65, 65, 0 );
    for( int x = 0; x <= 17; ++x ) {
        const auto p = start + point( x, 0 );
        here.ter_set( p, ter_id( x ? "t_open_air" : "t_floor" ) );
        here.ter_set( p + tripoint_rel_ms::below, ter_id( "t_floor" ) );
    }
    here.build_map_cache( 0, true );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 83601 ) );
    guest.setpos( here, start );
    guest.recalc_sight_limits();
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const on_out_of_scope leave( [&] { sim.detach_guest( remote ); } );
    const auto entrance = here.get_abs( start + point::east );
    REQUIRE_FALSE( sim.guest_glide( guest, here, entrance ) );
    guest.set_mutation( trait_id( "WINGS_BIRD" ) );
    REQUIRE( guest.can_fly() );
    REQUIRE_FALSE( sim.guest_glide( guest, here, entrance + point::east ) );
    REQUIRE_FALSE( sim.guest_glide( guest, here, entrance + tripoint_rel_ms::below ) );
    fp3d_multiplayer::peer_map view;
    view.version = 1;
    auto &cell = view.cells[{ entrance.x(), entrance.y() }];
    cell.first = "t_open_air";
    cell.changed_at = 1;
    std::ostringstream request;
    JsonOut out( request );
    out.start_object();
    out.member( "x", entrance.x() );
    out.member( "y", entrance.y() );
    out.member( "token", 0 );
    out.member( "sequence", 1 );
    out.member( "version", 1 );
    out.member( "glide", true );
    out.end_object();
    SECTION( "replaced takeoff tile" ) {
        here.ter_set( start + point::east, ter_id( "t_floor" ) );
        CHECK_FALSE( view.interact( guest, request.str(), nullptr, nullptr, &sim ) );
        CHECK_FALSE( guest.activity );
    }
    SECTION( "launch and descend" ) {
        REQUIRE( view.interact( guest, request.str(), nullptr, nullptr, &sim ) );
        REQUIRE_FALSE( view.interact( guest, request.str(), nullptr, nullptr, &sim ) );
        REQUIRE( guest.activity.id() == activity_id( "ACT_GLIDE" ) );
        for( int step = 0; step < 10; ++step ) {
            sim.step( 50ms, {} );
        }
        REQUIRE( guest.pos_abs() == entrance );
        REQUIRE( guest.has_effect( efftype_id( "gliding" ) ) );
        int landing_z = -1;
        SECTION( "reconnect in flight and glide down a second level" ) {
            landing_z = -2;
            for( int x = 1; x <= 17; ++x ) {
                const auto middle = start + point( x, 0 ) + tripoint_rel_ms::below;
                here.ter_set( middle, ter_id( "t_open_air" ) );
                here.ter_set( middle + tripoint_rel_ms::below, ter_id( "t_floor" ) );
            }
            for( int i = 0; i < 80 && guest.posz() == 0; ++i ) {
                sim.step( 50ms, {} );
            }
            REQUIRE( guest.posz() == -1 );
            REQUIRE( guest.activity );
            sim.step( 150ms, {} );
            const auto before = guest.pos_abs();
            const auto progress = guest.activity.values;
            std::ostringstream data;
            JsonOut out( data );
            guest.activity.serialize( out );
            sim.detach_guest( remote );
            guest.activity = player_activity();
            sim.step( 50ms, {} );
            guest.activity.deserialize( json_loader::from_string( data.str() ).get_object() );
            remote = player_id{ 3 };
            REQUIRE( sim.attach_guest( remote, guest, 0 ) );
            CHECK( guest.pos_abs() == before );
            REQUIRE( guest.activity.values == progress );
            for( int i = 0; i < 80 && guest.activity; ++i ) {
                sim.step( 50ms, {} );
            }
            CHECK( guest.pos_abs().x() >= before.x() + 3 );
        }
        SECTION( "stunned while airborne" ) {
            guest.add_effect( efftype_id( "stunned" ), 10_turns );
            sim.step( 50ms, {} );
            CHECK( guest.pos_abs() == entrance + tripoint_rel_ms::below );
        }
        SECTION( "descends onto the floor below" ) {
            for( int step = 0; step < 70 && guest.activity; ++step ) {
                sim.step( 50ms, {} );
            }
            CHECK( guest.pos_abs().x() >= entrance.x() + 4 );
            CHECK( guest.pos_abs().x() <= entrance.x() + 6 );
        }
        CHECK_FALSE( guest.activity );
        CHECK_FALSE( guest.has_effect( efftype_id( "gliding" ) ) );
        CHECK( guest.posz() == landing_z );
        CHECK( host.pos_abs() == original );
        CHECK( here.get_abs_sub().z() == 0 );
    }
}

TEST_CASE( "guest_walks_to_the_selected_parked_cargo_before_browsing",
           "[direct_lobby][mp_view][mp_approach][mp_walk_pickup][mp_cargo_walk]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    using namespace std::chrono_literals;
    restore_on_out_of_scope restore( calendar::turn );
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    map &area = get_map();
    avatar &host = get_avatar();
    host.setpos( area, tripoint_bub_ms( 60, 60, 0 ) );
    const tripoint_bub_ms bay( 65, 65, 0 );
    const auto pos = area.get_abs( bay );
    const auto key = std::make_pair( pos.x(), pos.y() );
    vehicle *cart = area.add_vehicle( vproto_id( "shopping_cart" ), bay, 0_degrees, 100, 0 );
    REQUIRE( cart );
    cart->realtime_entity_id = 8654;
    const auto vp = area.veh_at( bay );
    const auto shelf = vp.cargo();
    REQUIRE( shelf );
    shelf->items().clear();
    area.build_map_cache( 0, true );
    area.update_visibility_cache( 0 );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setpos( area, bay + tripoint_rel_ms( 4, 0, 0 ) );
    guest.recalc_sight_limits();
    REQUIRE( guest.wear_item( item( itype_id( "backpack" ) ), false ) );
    const player_id remote{ 2 };
    native_player_simulation sim( *g, area, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const on_out_of_scope leave( [&] { sim.detach_guest( remote ); } );
    peer_map source;
    auto &cell = source.cells[key];
    cell.first = area.ter( bay ).id().str();
    cell.capture_parked_access( area, guest, *vp );
    CHECK_FALSE( cell.cargo );
    REQUIRE( cart->add_item( area, shelf->part(), item( itype_id( "rock" ) ) ) );
    cell.capture_parked_access( area, guest, *vp );
    REQUIRE( cell.cargo );
    REQUIRE( cell.cargo_part );
    REQUIRE( cell.chassis == cart->realtime_entity_id );
    std::ostringstream wire;
    JsonOut out( wire );
    out.start_object();
    out.member( "version", 1 );
    out.member( "base", 0 );
    out.member( "z", 0 );
    source.write_cells( out, source.cells, true );
    out.end_object();
    peer_map client;
    REQUIRE( client.apply( wire.str(), true ) );
    REQUIRE( client.cells.at( key ).cargo );
    CHECK_FALSE( client.cells.at( key ).cargo_part );
    source.version = 1;
    const auto request = string_format(
                             R"({"sequence":7,"version":1,"token":0,"x":%d,"y":%d,"approach_pickup":true})",
                             pos.x(), pos.y() );
    inventory_session bag;
    CHECK( bag.handle( guest, area, browse_request( pos ) ).empty() );
    bag.next_request = {};
    auto stale = source;
    ++stale.cells.at( key ).cargo_part;
    CHECK_FALSE( stale.interact( guest, request, nullptr, nullptr, &sim ) );
    REQUIRE( source.interact( guest, request, nullptr, nullptr, &sim ) );
    source.next_action = {};
    CHECK_FALSE( source.interact( guest, request, nullptr, nullptr, &sim ) );
    player_command cmd;
    const auto advance = [&]( int count ) {
        for( int i = 0; i < count; ++i ) {
            ++cmd.sequence;
            sim.step( 50ms, { { remote, cmd } } );
            cmd.combat = {};
        }
    };
    advance( 3 );
    CHECK_FALSE( sim.take_guest_pickup( remote ) );
    REQUIRE( square_dist( guest.pos_abs(), pos ) > 1 );
    bool arrive = false;
    SECTION( "the selected hold is replaced" ) {
        ++shelf->part().realtime_part_id;
    }
    SECTION( "the cart moves then stops" ) {
        cart->velocity = 500;
        advance( 1 );
        cart->velocity = 0;
    }
    SECTION( "cancel" ) {
        cmd.combat.cancel_pressed = true;
    }
    SECTION( "the cargo is emptied before publication" ) {
        advance( 100 );
        REQUIRE( square_dist( guest.pos_abs(), pos ) == 1 );
        shelf->items().clear();
    }
    SECTION( "browse and take from the original hold" ) {
        arrive = true;
    }
    advance( 100 );
    const auto selected = sim.take_guest_pickup( remote );
    CHECK_FALSE( sim.take_guest_pickup( remote ) );
    CHECK_FALSE( guest.in_vehicle );
    if( arrive ) {
        REQUIRE( selected );
        CHECK( selected->target == pos );
        CHECK( selected->sequence == 7 );
        inventory_snapshot panel;
        REQUIRE( panel.read( bag.handle( guest, area, browse_request( selected->target ) ) ) );
        REQUIRE( panel.focused );
        REQUIRE( panel.details.size() == 2 );
        REQUIRE( panel.details.back().sprite == "rock" );
        panel.request( 1, "pickup" );
        bag.next_request = {};
        inventory_snapshot result;
        REQUIRE( result.read( bag.handle( guest, area, panel.pending ) ) );
        CHECK( result.feedback.empty() );
        CHECK( shelf->items().empty() );
        CHECK( guest.amount_of( itype_id( "rock" ) ) == 1 );
        CHECK( host.amount_of( itype_id( "rock" ) ) == 0 );
    } else {
        CHECK_FALSE( selected );
    }
}

TEST_CASE( "guest_inspection_uses_only_visible_published_tiles",
           "[direct_lobby][mp_view][mp_eye]" )
{
    fp3d_multiplayer::peer_view view;
    auto &self = view.players.emplace_back();
    self.x = -1.25;
    self.y = 3.5;
    self.z = 1;
    auto &map = view.terrain;
    map.version = 3;
    map.z = self.z;
    const tripoint_abs_ms position( -1, 3, 1 );
    auto &tile = map.cells[{ position.x(), position.y() }];
    tile.first = "t_stairs_down";
    tile.changed_at = 2;
    view.inspect_tile( position, true );
    REQUIRE( view.inspection );
    CHECK( view.inspection->icon == tile.first );
    CHECK( view.inspection->distance == 1 );
    CHECK_FALSE( view.inspection->prompt.empty() );
    REQUIRE( view.inspection->lines.size() >= 4 );
    view.inspect_tile( position, false );
    REQUIRE( view.inspection );
    CHECK( view.inspection->prompt.empty() );
    const auto light = view.inspection->lines.back().text;
    tile.light = lit_level::DARK;
    view.inspect_tile( position, false );
    REQUIRE( view.inspection );
    CHECK( light != view.inspection->lines.back().text );
    tile.changed_at = ++map.version;
    tile.first = "t_floor";
    tile.second = "f_table";
    tile.item = "rock";
    tile.token = 9;
    view.inspect_tile( position, true );
    REQUIRE( view.inspection );
    CHECK( view.inspection->icon == tile.item );
    CHECK_FALSE( view.inspection->prompt.empty() );
    const auto count = view.inspection->lines.size();
    tile.changed_at = ++map.version;
    tile.item.clear();
    tile.token = 0;
    view.inspect_tile( position, true );
    REQUIRE( view.inspection );
    CHECK( view.inspection->icon == tile.second );
    CHECK( view.inspection->lines.size() + 1 == count );
    CHECK( view.inspection->prompt.empty() );
    SECTION( "losing line of sight clears even the cached details" ) {
        tile.remembered = true;
        view.inspect_tile( position, true );
    }
    SECTION( "unpublished" ) {
        view.inspect_tile( position + tripoint_rel_ms::south, true );
    }
    SECTION( "switching floors" ) {
        ++self.z;
        view.inspect_tile( position, true );
    }
    SECTION( "resync" ) {
        map.force_full = true;
        view.inspect_tile( position, true );
    }
    SECTION( "pointer leaves the world" ) {
        view.inspect_tile( std::nullopt, true );
    }
    CHECK_FALSE( view.inspection );
}

TEST_CASE( "guest_perspective_interaction_binds_one_press_to_one_visible_tile",
           "[direct_lobby][mp_view][mp_approach][mp_eye]" )
{
    using fp3d_multiplayer::peer_view;
    using gesture = peer_view::tile_gesture;
    using namespace std::chrono_literals;
    peer_view view;
    const tripoint_abs_ms pos( 12, -56, -1 );
    auto &map = view.terrain;
    map.z = pos.z();
    map.version = 4;
    auto &tile = map.cells[{ pos.x(), pos.y() }];
    tile.first = "t_stairs_up";
    tile.changed_at = 2;
    const auto start = std::chrono::steady_clock::now();
    const auto delay = std::chrono::milliseconds( fp3d_input::world_gestures().hold_delay() );
    CHECK( view.poll_tile_press( pos, false, true, start ) == gesture::none );
    CHECK( view.poll_tile_press( pos, true, true, start ) == gesture::tap );
    CHECK( view.poll_tile_press( pos, true, false, start ) == gesture::none );
    REQUIRE( view.held_tile );
    ++map.version;
    CHECK( view.poll_tile_press( pos, false, false, start + delay - 1ms ) == gesture::none );
    SECTION( "reticle holds belong to the original creature, never to the floor" ) {
        CHECK( view.poll_tile_press( pos, false, false, start + delay, 44 ) == gesture::none );
        CHECK_FALSE( view.held_tile );
        CHECK( view.poll_tile_press( pos, true, false, start, 44 ) == gesture::none );
        CHECK( view.poll_tile_press( pos, false, false, start + delay, 45 ) == gesture::none );
        CHECK_FALSE( view.held_tile );
        CHECK( view.poll_tile_press( pos, true, false, start, 44 ) == gesture::none );
        CHECK( view.poll_tile_press( pos, false, true, start + delay, 44 ) == gesture::none );
        CHECK( view.poll_tile_press( pos, true, false, start, 44 ) == gesture::none );
        CHECK( view.poll_tile_press( pos, false, true, start + delay ) == gesture::none );
        CHECK( view.poll_tile_press( pos, true, false, start, 44 ) == gesture::none );
        CHECK( view.poll_tile_press( pos, false, false, start + delay, 44 ) == gesture::wheel );
        CHECK_FALSE( view.held_tile );
    }
    SECTION( "release before threshold" ) {
        CHECK( view.poll_tile_press( pos, false, true, start + delay - 1ms ) == gesture::tap );
    }
    SECTION( "an unrelated map change does not interrupt a hold" ) {
        CHECK( view.poll_tile_press( pos, false, false, start + delay ) == gesture::wheel );
    }
    SECTION( "a delayed release cannot turn a tap into a hold" ) {
        CHECK( view.poll_tile_press( pos, false, true, start + delay ) == gesture::tap );
    }
    SECTION( "aim moves to a different visible tile" ) {
        const auto other = pos + tripoint_rel_ms::east;
        map.cells[{ other.x(), other.y() }] = tile;
        CHECK( view.poll_tile_press( other, false, false, start + delay ) == gesture::none );
    }
    SECTION( "changed or hidden target" ) {
        switch( GENERATE( 0, 1, 2, 3, 4 ) ) {
            case 0: tile.changed_at = map.version; break;
            case 1: tile.remembered = true; break;
            case 2: map.force_full = true; break;
            case 3: map.cells.clear(); break;
            case 4: ++map.z; break;
        }
        CHECK( view.poll_tile_press( pos, false, true, start + delay ) == gesture::none );
    }
    CHECK_FALSE( view.held_tile );
    CHECK( view.poll_tile_press( pos, false, true, start + delay + 1ms ) == gesture::none );
}

TEST_CASE( "guest_walks_to_visible_ground_items_before_opening_the_existing_picker",
           "[direct_lobby][mp_view][mp_approach][mp_walk_pickup]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    using namespace std::chrono_literals;
    restore_on_out_of_scope restore( calendar::turn );
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    map &area = get_map();
    avatar &host = get_avatar();
    host.setpos( area, tripoint_bub_ms( 60, 60, 0 ) );
    const auto home = host.pos_abs();
    const tripoint_bub_ms ground( 65, 65, 0 );
    const auto pos = area.get_abs( ground );
    const auto rock = [&] { area.add_item_or_charges( ground, item( itype_id( "rock" ) ) ); };
    rock();
    const auto other = ground + tripoint_rel_ms::north;
    area.add_item_or_charges( other, item( itype_id( "apple" ) ) );
    area.build_map_cache( 0, true );
    area.update_visibility_cache( 0 );
    avatar first, second;
    const player_id a{ 2 }, b{ 3 };
    native_player_simulation sim( *g, area, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const auto join = [&]( avatar &body, player_id id, int dx ) {
        body.set_body();
        body.normalize();
        body.setpos( area, ground + tripoint_rel_ms( dx, 0, 0 ) );
        body.recalc_sight_limits();
        REQUIRE( body.wear_item( item( itype_id( "backpack" ) ), false ) );
        REQUIRE( sim.attach_guest( id, body, 0 ) );
    };
    join( first, a, 4 );
    join( second, b, -4 );
    const on_out_of_scope leave( [&] {
        sim.detach_guest( a );
        sim.detach_guest( b );
    } );
    peer_map offer;
    offer.version = 1;
    auto &cell = offer.cells[{ pos.x(), pos.y() }];
    cell.first = area.ter( ground ).id().str();
    auto stack = area.i_at( ground );
    REQUIRE( cell.capture_items( stack ) );
    REQUIRE( cell.token == 0 );
    const auto request = string_format(
                             R"({"sequence":7,"version":1,"token":0,"x":%d,"y":%d,"approach_pickup":true})",
                             pos.x(), pos.y() );
    peer_map stale = offer;
    stale.cells.begin()->second.remembered = true;
    CHECK_FALSE( stale.interact( first, request, nullptr, nullptr, &sim ) );
    inventory_session bag;
    CHECK( bag.handle( first, area, browse_request( pos ) ).empty() );
    bag.next_request = {};
    peer_map another = offer;
    REQUIRE( offer.interact( first, request, nullptr, nullptr, &sim ) );
    CHECK_FALSE( offer.interact( first, request, nullptr, nullptr, &sim ) );
    CHECK_FALSE( sim.take_guest_pickup( a ) );
    player_command cmd, rival;
    const auto advance = [&]( int count ) {
        for( int i = 0; i < count; ++i ) {
            ++cmd.sequence;
            ++rival.sequence;
            sim.step( 50ms, { { a, cmd }, { b, rival } } );
            cmd.movement = {};
            cmd.combat = {};
        }
    };
    advance( 3 );
    REQUIRE( square_dist( first.pos_abs(), pos ) > 1 );
    bool arrive = false;
    SECTION( "the same kind of item replaces the original" ) {
        area.i_clear( ground );
        rock();
        CHECK_FALSE( another.interact( second, request, nullptr, nullptr, &sim ) );
    }
    SECTION( "the original is gone" ) {
        area.i_clear( ground );
    }
    SECTION( "manual movement interrupts" ) {
        cmd.movement.y = 1;
    }
    SECTION( "cancel" ) {
        cmd.combat.cancel_pressed = true;
    }
    SECTION( "disconnect and resume" ) {
        sim.set_guest_active( a, false );
        sim.step( 50ms, {} );
        sim.set_guest_active( a, true );
    }
    SECTION( "another player takes the item after arrival but before publication" ) {
        advance( 95 );
        REQUIRE( square_dist( first.pos_abs(), pos ) == 1 );
        area.i_clear( ground );
    }
    SECTION( "both see a focused panel and only one can take the item" ) {
        REQUIRE( another.interact( second, request, nullptr, nullptr, &sim ) );
        arrive = true;
    }
    advance( 100 );
    CHECK( host.pos_abs() == home );
    CHECK_FALSE( host.activity );
    const auto selected = sim.take_guest_pickup( a );
    CHECK_FALSE( sim.take_guest_pickup( a ) );
    if( !arrive ) {
        CHECK_FALSE( selected );
        return;
    }
    REQUIRE( selected );
    CHECK( selected->target == pos );
    CHECK( selected->sequence == 7 );
    REQUIRE( sim.take_guest_pickup( b ) );
    REQUIRE( area.i_at( ground ).size() == 1 );
    const auto panel = bag.handle( first, area, browse_request( selected->target ) );
    const auto message = "pickup:7:" + panel;
    peer_view ui;
    ui.pending_pickup = ui.action_sequence = 7;
    ui.receive_inventory( "pickup:6:" + panel );
    CHECK_FALSE( ui.inventory );
    ui.receive_inventory( message );
    REQUIRE( ui.inventory );
    REQUIRE( ui.inventory->focused );
    REQUIRE( ui.inventory->details.size() == 2 );
    REQUIRE( ui.inventory->details.back().sprite == "rock" );
    inventory_session rival_bag;
    inventory_snapshot rival_panel;
    REQUIRE( rival_panel.read( rival_bag.handle( second, area, browse_request( pos ) ) ) );
    rival_panel.request( 1, "pickup" );
    ui.inventory->request( 1, "pickup" );
    bag.next_request = {};
    inventory_snapshot result;
    REQUIRE( result.read( bag.handle( first, area, ui.inventory->pending ) ) );
    CHECK( result.feedback.empty() );
    CHECK( area.i_at( ground ).empty() );
    rival_bag.next_request = {};
    rival_bag.handle( second, area, rival_panel.pending );
    CHECK( first.amount_of( itype_id( "rock" ) ) == 1 );
    CHECK( second.amount_of( itype_id( "rock" ) ) == 0 );
    CHECK( area.i_at( other ).size() == 1 );
    ui.menu.reset();
    ui.inventory.reset();
    ui.receive_inventory( message );
    CHECK_FALSE( ui.inventory );
    ui.pending_pickup = 7;
    ++ui.action_sequence;
    ui.receive_inventory( message );
    CHECK_FALSE( ui.inventory );
}

TEST_CASE( "guest_walks_to_an_offered_door_without_reversing_another_players_action",
           "[direct_lobby][mp_view][mp_approach]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    using namespace std::chrono_literals;
    restore_on_out_of_scope restore( calendar::turn );
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    map &area = get_map();
    avatar &host = get_avatar();
    host.setpos( area, tripoint_bub_ms( 60, 60, 0 ) );
    const auto host_pos = host.pos_abs();
    const tripoint_bub_ms door( 65, 65, 0 );
    const bool opening = GENERATE( true, false );
    CAPTURE( opening );
    const ter_id before( opening ? "t_door_c" : "t_door_o" );
    const ter_id after( opening ? "t_door_o" : "t_door_c" );
    area.ter_set( door, before );
    area.build_map_cache( 0, true );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setpos( area, tripoint_bub_ms( 69, 65, 0 ) );
    guest.recalc_sight_limits();
    native_player_simulation sim( *g, area, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    sim.set_room_work_clock( true );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const on_out_of_scope leave( [&] { sim.detach_guest( remote ); } );
    const auto pos = area.get_abs( door );
    peer_map view;
    view.version = 1;
    const auto key = std::make_pair( pos.x(), pos.y() );
    view.cells[key] = { before.id().str(), "", "", 0, opening ? 1 : 2 };
    const auto payload = std::string( R"({"sequence":1,"version":1,"token":0,"x":)" ) +
                         std::to_string( pos.x() ) + R"(,"y":)" + std::to_string( pos.y() );
    const auto request = payload + ( opening ? R"(,"approach_door":1})" : R"(,"approach_door":2})" );
    const auto rejected = [&]( peer_map stale, const std::string &command ) {
        return !stale.interact( guest, command, nullptr, nullptr, &sim );
    };
    CHECK( rejected( view, payload + "}" ) );
    CHECK( rejected( view, payload + ( opening ? R"(,"approach_door":2})" : R"(,"approach_door":1})" ) ) );
    view.cells[key].remembered = true;
    CHECK( rejected( view, request ) );
    view.cells[key].remembered = false;
    REQUIRE( view.interact( guest, request, nullptr, nullptr, &sim ) );
    CHECK_FALSE( view.interact( guest, request, nullptr, nullptr, &sim ) );
    REQUIRE( area.ter( door ) == before );
    player_command input;
    const auto advance = [&]( int ticks ) {
        for( int i = 0; i < ticks; ++i ) {
            ++input.sequence;
            sim.step( 50ms, { { remote, input } } );
            input.movement = {};
            input.combat = {};
        }
    };
    advance( 4 );
    REQUIRE( square_dist( guest.pos_abs(), pos ) > 1 );
    REQUIRE( area.ter( door ) == before );
    ter_id expected = before;
    SECTION( "reach the door, operate once, remain outside" ) {
        expected = after;
    }
    SECTION( "another player acts first" ) {
        area.ter_set( door, after );
        expected = after;
    }
    SECTION( "same door type is removed and put back" ) {
        area.ter_set( door, ter_id( "t_floor" ) );
        area.ter_set( door, before );
    }
    SECTION( "manual movement" ) {
        input.movement.y = 1;
    }
    SECTION( "cancel" ) {
        input.combat.cancel_pressed = true;
    }
    SECTION( "disconnected" ) {
        sim.set_guest_active( remote, false );
        sim.step( 50ms, {} );
        sim.set_guest_active( remote, true );
    }
    SECTION( "inputs time out" ) {
        for( int i = 0; i < 12; ++i ) {
            sim.step( 50ms, {} );
        }
    }
    const bool completing = expected == after && area.ter( door ) == before;
    advance( 100 );
    CHECK( area.ter( door ) == expected );
    if( completing ) {
        CHECK( square_dist( guest.pos_abs(), pos ) == 1 );
    } else {
        CHECK( square_dist( guest.pos_abs(), pos ) > 1 );
    }
    CHECK( host.pos_abs() == host_pos );
    CHECK_FALSE( host.activity );
    CHECK_FALSE( guest.activity );
}

TEST_CASE( "multiplayer_stair_approach_binds_the_entrance_and_rechecks_the_exit",
           "[direct_lobby][mp_region][basement]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    restore_on_out_of_scope restore( calendar::turn );
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    map &here = get_map();
    avatar &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 60, 60, 0 ) );
    const auto original = host.pos_abs();
    const tripoint_bub_ms start( 65, 65, 0 );
    const int distance = GENERATE( 1, 4 );
    CAPTURE( distance );
    const auto top = start + tripoint_rel_ms( 0, -distance, 0 );
    const auto bottom = top + tripoint_rel_ms::below;
    here.ter_set( top, ter_id( "t_stairs_down" ) );
    here.ter_set( bottom, ter_id( "t_stairs_up" ) );
    here.build_map_cache( 0, true );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setpos( here, start );
    guest.recalc_sight_limits();
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const auto entrance = here.get_abs( top );
    fp3d_multiplayer::peer_map view;
    view.version = 1;
    auto &cell = view.cells[{ entrance.x(), entrance.y() }];
    cell.first = "t_stairs_down";
    cell.changed_at = 1;
    std::ostringstream request;
    JsonOut out( request );
    out.start_object();
    out.member( "x", entrance.x() );
    out.member( "y", entrance.y() );
    out.member( "token", 0 );
    out.member( "sequence", 1 );
    out.member( "version", 1 );
    out.member( "stairs", -1 );
    out.end_object();
    int stairs = 0;
    std::optional<tripoint_abs_ms> walk;
    REQUIRE( view.interact( guest, request.str(), &stairs, &walk, &sim ) );
    REQUIRE( stairs == -1 );
    REQUIRE( walk == entrance );
    CHECK_FALSE( sim.guest_travel( remote, *walk, false, 1 ) );
    REQUIRE( sim.guest_travel( remote, *walk, false, stairs ) );
    CHECK_FALSE( view.interact( guest, request.str(), &stairs, &walk, &sim ) );
    player_command cmd;
    bool succeeds = false;
    SECTION( "walk and descend once" ) {
        succeeds = true;
    }
    SECTION( "replaced entrance" ) {
        here.ter_set( top, ter_id( "t_floor" ) );
    }
    SECTION( "missing exit" ) {
        here.ter_set( bottom, ter_id( "t_floor" ) );
    }
    SECTION( "movement interrupts" ) {
        cmd.movement.x = 1;
    }
    SECTION( "cancel interrupts" ) {
        cmd.combat.cancel_pressed = true;
    }
    for( int tick = 0; tick < 120; ++tick ) {
        ++cmd.sequence;
        sim.step( 50ms, { { remote, cmd } } );
        cmd.movement = {};
        cmd.combat = {};
    }
    CHECK( guest.posz() == ( succeeds ? -1 : 0 ) );
    if( succeeds ) {
        CHECK( guest.pos_abs() == here.get_abs( bottom ) );
    }
    CHECK( host.pos_abs() == original );
    sim.detach_guest( remote );
}

TEST_CASE( "multiplayer_downspout_uses_the_guest_and_requires_a_free_ledge",
           "[mp_region][mp_pipe][direct_lobby]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    map &here = get_map();
    avatar &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 60, 60, 0 ) );
    const auto host_pos = host.pos_abs();
    const auto stamina = host.get_stamina();
    restore_on_out_of_scope restore( calendar::turn );
    set_time_to_day();
    const tripoint_bub_ms pipe( 65, 65, 0 );
    const auto air = pipe + tripoint_rel_ms::above;
    const auto roof = air + tripoint_rel_ms::north;
    for( const auto &p : here.points_in_radius( air, 2, 0 ) ) {
        here.ter_set( p, ter_id( "t_open_air" ) );
        here.furn_set( p, furn_id( "f_null" ) );
    }
    here.ter_set( pipe, ter_id( "t_gutter_downspout" ) );
    here.ter_set( roof, ter_id( "t_gutter_drop" ) );
    here.build_map_cache( 0, true );
    here.build_map_cache( 1, true );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setpos( here, pipe );
    guest.recalc_sight_limits();
    guest.set_stamina( guest.get_stamina_max() );
    REQUIRE( guest.get_working_arm_count() > 0 );
    // Remove randomness from the slip check for this route test.
    guest.dex_cur = guest.str_cur = 100;
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    std::optional<tripoint_abs_ms> walk;
    auto request = [&]( bool explicit_pipe, bool remembered, int direction ) {
        const auto pos = here.get_abs( pipe );
        fp3d_multiplayer::peer_map view;
        view.version = 1;
        view.z = pos.z();
        auto &cell = view.cells[{ pos.x(), pos.y() }];
        cell.first = "t_gutter_downspout";
        cell.changed_at = 1;
        cell.remembered = remembered;
        std::ostringstream buffer;
        JsonOut out( buffer );
        out.start_object();
        out.member( "x", pos.x() );
        out.member( "y", pos.y() );
        out.member( "token", 0 );
        out.member( "sequence", 1 );
        out.member( "version", 1 );
        out.member( "stairs", direction );
        out.member( "pipe", explicit_pipe );
        out.end_object();
        int stairs = 0;
        const bool ok = view.interact( guest, buffer.str(), &stairs, &walk, &sim );
        if( ok ) {
            CHECK( stairs == direction );
        }
        return ok;
    };
    CHECK_FALSE( request( false, false, 1 ) );
    CHECK_FALSE( request( true, true, 1 ) );
    CHECK_FALSE( request( true, false, -1 ) );
    REQUIRE( request( true, false, 1 ) );
    SECTION( "no stamina" ) {
        guest.set_stamina( 0 );
        CHECK_FALSE( sim.guest_stairs( remote, 1 ) );
    }
    SECTION( "solid ceiling" ) {
        here.ter_set( air, ter_id( "t_floor" ) );
        CHECK_FALSE( sim.guest_stairs( remote, 1 ) );
    }
    SECTION( "no ledge" ) {
        here.ter_set( roof, ter_id( "t_open_air" ) );
        CHECK_FALSE( sim.guest_stairs( remote, 1 ) );
    }
    SECTION( "up and back down" ) {
        const bool approach = GENERATE( true, false );
        if( approach ) {
            sim.detach_guest( remote );
            guest.setpos( here, pipe + tripoint_rel_ms( 4, 0, 0 ) );
            REQUIRE( sim.attach_guest( remote, guest, 0 ) );
            REQUIRE( request( true, false, 1 ) );
            REQUIRE( walk == here.get_abs( pipe ) );
            REQUIRE( sim.guest_travel( remote, *walk, false, 1 ) );
            player_command cmd;
            for( int tick = 0; tick < 120 && guest.posz() == 0; ++tick ) {
                ++cmd.sequence;
                sim.step( 50ms, { { remote, cmd } } );
            }
        } else {
            REQUIRE( sim.guest_stairs( remote, 1 ) );
        }
        REQUIRE( guest.pos_abs() == here.get_abs( roof ) );
        CHECK_FALSE( sim.guest_stairs( remote, -1 ) );
        for( int i = 0; i < 300; ++i ) {
            sim.step( 50ms, {} );
        }
        guest.dex_cur = guest.str_cur = 100;
        REQUIRE( sim.guest_stairs( remote, -1 ) );
    }
    CHECK( guest.pos_abs() == here.get_abs( pipe ) );
    CHECK( host.pos_abs() == host_pos );
    CHECK( host.get_stamina() == stamina );
    sim.detach_guest( remote );
}

TEST_CASE( "multiplayer_stairs_do_not_shift_the_host", "[direct_lobby][mp_region]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    auto &primary = get_map();
    auto &host = get_avatar();
    host.setpos( primary, tripoint_bub_ms( 60, 60, 0 ) );
    const auto origin = primary.get_abs_sub();
    const auto host_pos = host.pos_abs();
    const tripoint_bub_ms top( 61, 60, 0 );
    const auto bottom = top + tripoint::below;
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setpos( primary, top );
    native_player_simulation sim( *g, primary, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    CHECK_FALSE( sim.guest_stairs( remote, -1 ) );
    primary.ter_set( top, ter_id( "t_stairs_down" ) );
    CHECK_FALSE( sim.guest_stairs( remote, -1 ) );
    primary.ter_set( bottom, ter_id( "t_stairs_up" ) );
    CHECK_FALSE( sim.guest_stairs( remote, -2 ) );
    avatar blocker;
    blocker.set_body();
    blocker.normalize();
    blocker.setpos( primary, bottom );
    REQUIRE( sim.attach_guest( player_id{ 3 }, blocker, 0 ) );
    CHECK_FALSE( sim.guest_stairs( remote, -1 ) );
    sim.detach_guest( player_id{ 3 } );
    REQUIRE( sim.guest_stairs( remote, -1 ) );
    CHECK( guest.pos_abs() == primary.get_abs( bottom ) );
    CHECK( is_guest_region( sim.guest_map( remote ) ) );
    CHECK_FALSE( fp3d_multiplayer::guest_sees( guest, host ) );
    CHECK_FALSE( sim.guest_stairs( remote, 1 ) );
    for( int i = 0; i < 30; ++i ) {
        sim.step( 50ms, {} );
    }
    CHECK( sim.guest_stairs( remote, 1 ) );
    CHECK( guest.pos_abs() == primary.get_abs( top ) );
    CHECK( host.pos_abs() == host_pos );
    CHECK( primary.get_abs_sub() == origin );
    sim.detach_guest( remote );
    clear_map();
}

TEST_CASE( "guest_meals_and_reading_use_the_guest_clock_and_inventory",
           "[direct_lobby][mp_guest][mp_job]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    using namespace fp3d_multiplayer;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 60, 60, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 87124 ) );
    guest.setpos( here, tripoint_bub_ms( 63, 60, 0 ) );
    REQUIRE( guest.wear_item( item( itype_id( "backpack" ) ), false ) );
    const itype_id title( "novel_western" );
    guest.clear_identified();
    host.clear_identified();
    item_location book = guest.i_add( item( title ) );
    item_location apple = guest.i_add( item( itype_id( "apple" ), calendar::turn ) );
    const bodypart_str_id arm( "arm_l" );
    guest.set_part_hp_cur( arm.id(), guest.get_part_hp_max( arm.id() ) / 2 );
    const int host_arm = host.get_part_hp_cur( arm.id() );
    item_location bandage = guest.i_add( item( itype_id( "bandages" ) ) );
    REQUIRE( bandage );
    REQUIRE( book );
    REQUIRE( apple );
    apple->set_item_temperature( units::from_kelvin( 295 ) );
    apple->realtime_item_id = 10103001;
    book->realtime_item_id = 10103002;
    bandage->realtime_item_id = 10103003;
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    const int day = GENERATE( 30, 90 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, day );
    player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    inventory_session server;
    inventory_snapshot client;
    REQUIRE( client.read( server.handle( guest, here, "open" ) ) );
    CHECK_FALSE( client.activity_started );
    auto request = [&]( const std::string &type, int action, const std::string &verb ) {
        auto found = std::find_if( client.details.begin(), client.details.end(),
        [&]( const auto &row ) { return row.sprite == type; } );
        REQUIRE( found != client.details.end() );
        CHECK( ( found->actions & action ) != 0 );
        client.request( found - client.details.begin(), verb );
        server.next_request = {};
        inventory_snapshot reply;
        const auto accepted = server.handle( guest, here, client.pending );
        REQUIRE( reply.read( accepted ) );
        CHECK( reply.activity_started );
        peer_view ui;
        ui.inventory = std::make_shared<inventory_snapshot>();
        ui.menu = fp3d_modern_ui::open_peer_inventory( ui.inventory );
        ui.inventory_deadline = std::chrono::steady_clock::now() + 2s;
        ui.receive_inventory( accepted );
        CHECK_FALSE( ui.menu );
        CHECK_FALSE( ui.inventory );
        CHECK_FALSE( host.activity );
    };
    const auto reconnect = [&]() {
        std::ostringstream data;
        JsonOut out( data );
        const auto before = guest.activity.moves_left;
        const auto work = sim.guest_work( remote );
        guest.activity.serialize( out );
        sim.detach_guest( remote );
        guest.activity = player_activity();
        sim.step( 50ms, {} );
        guest.activity.deserialize( json_loader::from_string( data.str() ).get_object() );
        remote = player_id{ 3 };
        REQUIRE( sim.attach_guest( remote, guest, 0, false, {}, &work ) );
        CHECK( guest.activity.moves_left == before );
    };
    SECTION( "self care binds both the supply and patient" ) {
        const std::string type = GENERATE( "bandages", "alcohol_wipes", "bfipowder" );
        CAPTURE( type );
        const efftype_id effect( type == "bandages" ? "bandaged" : "disinfected" );
        item_location supply = bandage;
        if( type != "bandages" ) {
            supply = guest.i_add( item( itype_id( type ), calendar::turn, 1 ) );
            REQUIRE( supply );
            supply->realtime_item_id = 10103004;
            client = inventory_snapshot{};
            server.next_request = {};
            REQUIRE( client.read( server.handle( guest, here, "open" ) ) );
        }
        auto found = std::find_if( client.details.begin(), client.details.end(),
        [&]( const auto &row ) { return row.sprite == type; } );
        REQUIRE( found != client.details.end() );
        const auto &eligible = found->treatment;
        REQUIRE( std::find( eligible.begin(), eligible.end(), arm.id() ) != eligible.end() );
        const auto &parts = client.profile.parts;
        const auto part = std::find( parts.begin(), parts.end(), arm.id() );
        REQUIRE( part != parts.end() );
        client.request( found - client.details.begin(), "treat", static_cast<int>( part - parts.begin() ) );
        server.next_request = {};
        inventory_snapshot reply;
        const auto accepted = server.handle( guest, here, client.pending );
        REQUIRE( reply.read( accepted ) );
        CHECK( reply.activity_started );
        peer_view ui;
        ui.inventory = std::make_shared<inventory_snapshot>();
        ui.menu = fp3d_modern_ui::open_peer_inventory( ui.inventory );
        ui.inventory_deadline = std::chrono::steady_clock::now() + 2s;
        ui.receive_inventory( accepted );
        CHECK_FALSE( ui.menu );
        CHECK_FALSE( ui.inventory );
        REQUIRE( guest.activity.id() == activity_id( "ACT_FIRSTAID" ) );
        REQUIRE( sim.guest_activity_time( remote ) );
        SECTION( "lost supply" ) {
            supply.remove_item();
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
            CHECK_FALSE( guest.has_effect( effect, arm.id() ) );
        }
        SECTION( "resume first aid without restarting the minimum" ) {
            sim.set_room_work_clock( true );
            const auto duration = sim.guest_activity_time( remote );
            REQUIRE( duration );
            for( int i = 0; i < 9; ++i ) {
                sim.step( 50ms, {} );
            }
            REQUIRE( guest.activity );
            const auto left = sim.guest_activity_time( remote );
            REQUIRE( left );
            const auto checkpoint = sim.guest_work( remote );
            REQUIRE( checkpoint.age_ms == 450 );
            CAPTURE( duration->count(), left->count(), checkpoint.moves_left, checkpoint.credit,
                     checkpoint.paid_ms, guest.get_speed() );
            reconnect();
            REQUIRE( sim.guest_activity_time( remote ) == left );
            if( *duration == 2s ) {
                CHECK( *left == 1550ms );
            }
            // The first body update can change speed. Check the live countdown
            // against the next fixed step, not the initial speed for the whole job.
            int steps = 9;
            while( guest.activity && steps < 300 ) {
                const auto eta = sim.guest_activity_time( remote );
                REQUIRE( eta );
                const int speed = guest.get_speed();
                REQUIRE( supply );
                sim.step( 50ms, {} );
                ++steps;
                if( guest.get_speed() == speed ) {
                    CHECK( static_cast<bool>( guest.activity ) == ( *eta > 50ms ) );
                }
            }
            CHECK( steps >= 40 );
            CHECK_FALSE( guest.activity );
            CHECK_FALSE( supply );
            CHECK( guest.has_effect( effect, arm.id() ) );
            CHECK_FALSE( host.has_effect( effect, arm.id() ) );
        }
        SECTION( "apply to selected arm" ) {
            reconnect();
            for( int i = 0; i < 300 && guest.activity; ++i ) {
                sim.step( 50ms, {} );
            }
            CHECK_FALSE( guest.activity );
            CHECK( guest.has_effect( effect, arm.id() ) );
            CHECK_FALSE( host.has_effect( effect, arm.id() ) );
            CHECK_FALSE( supply );
            if( type != "bandages" ) {
                CHECK( bandage );
            }
        }
        CHECK( host.get_part_hp_cur( arm.id() ) == host_arm );
    }
    SECTION( "read one book" ) {
        request( title.str(), inventory_snapshot::detail::skim, "read" );
        REQUIRE( guest.activity.id() == activity_id( "ACT_READ" ) );
        REQUIRE( sim.guest_activity_time( remote ) );
        REQUIRE_FALSE( sim.estimated_activity_time() );
        const int left = guest.activity.moves_left;
        sim.step( 50ms, {} );
        REQUIRE( guest.activity );
        CHECK( guest.activity.moves_left < left );
        CHECK_FALSE( guest.has_identified( title ) );
        SECTION( "source disappears" ) {
            book.remove_item();
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
            CHECK_FALSE( guest.has_identified( title ) );
        }
        SECTION( "only reader identifies the book" ) {
            reconnect();
            for( int i = 0; i < 600 && guest.activity; ++i ) {
                sim.step( 50ms, {} );
            }
            CHECK_FALSE( guest.activity );
            CHECK( guest.has_identified( title ) );
            CHECK_FALSE( host.has_identified( title ) );
        }
    }
    SECTION( "a dose binds the visitor's own reusable tool" ) {
        using detail = inventory_snapshot::detail;
        const itype_id type( "prophylactic_antivenom" );
        const efftype_id effect( "prophylactic_antivenom" );
        const itype_id required( "syringe" );
        sim.set_room_work_clock( true );
        host.set_wielded_item( item( required ) );
        auto med = guest.i_add( item( type ) );
        REQUIRE( med );
        med->realtime_item_id = 10103100;
        const auto refresh = [&]() {
            client = inventory_snapshot{};
            server.next_request = {};
            REQUIRE( client.read( server.handle( guest, here, "open" ) ) );
        };
        const auto row = [&]() {
            auto found = std::find_if( client.details.begin(), client.details.end(),
            [&]( const auto &entry ) { return entry.sprite == type.str(); } );
            REQUIRE( found != client.details.end() );
            return found - client.details.begin();
        };
        refresh();
        CHECK_FALSE( client.details[row()].actions & detail::dose );
        auto tool = guest.i_add( item( required ) );
        REQUIRE( tool );
        tool->realtime_item_id = 10103101;
        refresh();
        const auto index = row();
        REQUIRE( client.details[index].actions & detail::dose );
        const auto replace = [&]() {
            tool.remove_item();
            tool = guest.i_add( item( required ) );
            REQUIRE( tool );
            tool->realtime_item_id = 10103102;
        };
        SECTION( "old menu cannot select a new tool" ) {
            client.request( index, "consume" );
            replace();
            server.next_request = {};
            inventory_snapshot reply;
            REQUIRE( reply.read( server.handle( guest, here, client.pending ) ) );
            CHECK_FALSE( reply.activity_started );
            CHECK_FALSE( guest.activity );
            CHECK( med );
        }
        SECTION( "interrupt after starting" ) {
            request( type.str(), detail::dose, "consume" );
            REQUIRE( guest.activity.id().str() == "ACT_CONSUME" );
            REQUIRE( guest.activity.targets.size() == 1 );
            CHECK( guest.activity.targets.front() == tool );
            sim.step( 50ms, {} );
            REQUIRE( guest.activity );
            SECTION( "replacement during work" ) {
                replace();
            }
            SECTION( "cancel" ) {
                peer_map controls;
                REQUIRE( controls.interact( guest, R"({"sequence":1,"cancel":"ACT_CONSUME"})" ) );
            }
            SECTION( "the dose itself is replaced" ) {
                med.remove_item();
                med = guest.i_add( item( type ) );
                REQUIRE( med );
                med->realtime_item_id = 10103103;
            }
            for( int i = 0; i < 400 && guest.activity; ++i ) {
                sim.step( 50ms, {} );
            }
            CHECK_FALSE( guest.activity );
            CHECK( med );
            CHECK_FALSE( guest.has_effect( effect ) );
        }
        SECTION( "one dose with a reusable tool survives reconnection" ) {
            request( type.str(), detail::dose, "consume" );
            const auto old = client.pending;
            REQUIRE( sim.guest_activity_time( remote ) == 30s );
            sim.step( 50ms, {} );
            REQUIRE( guest.activity );
            reconnect();
            REQUIRE( guest.activity.targets.size() == 1 );
            REQUIRE( guest.activity.targets.front() == tool );
            for( int i = 0; i < 650 && guest.activity; ++i ) {
                sim.step( 50ms, {} );
            }
            CHECK_FALSE( guest.activity );
            CHECK_FALSE( med );
            CHECK( guest.has_effect( effect ) );
            REQUIRE( tool );
            CHECK( tool->realtime_item_id == 10103101 );
            auto next = guest.i_add( item( type ) );
            REQUIRE( next );
            server.next_request = {};
            server.handle( guest, here, old );
            CHECK_FALSE( guest.activity );
            CHECK( next );
        }
        CHECK( tool );
        CHECK_FALSE( host.has_effect( effect ) );
        REQUIRE( host.get_wielded_item() );
        CHECK( host.get_wielded_item()->typeId() == required );
    }
    SECTION( "a charged inventory use rechecks the device and its battery" ) {
        sim.set_room_work_clock( true );
        const itype_id type( "hi_q_distillate" );
        item bottle( itype_id( "bottle_plastic" ) );
        REQUIRE( bottle.put_in( item( type, calendar::turn, 2 ), pocket_type::CONTAINER ).success() );
        guest.set_wielded_item( bottle );
        auto serving = pour_source( guest.get_wielded_item() );
        REQUIRE( serving );
        serving->realtime_item_id = 10103200;
        serving->set_item_temperature( units::from_kelvin( 295 ) );
        item device( itype_id( "advanced_ecig" ) );
        item cell( itype_id( "light_battery_cell" ) );
        cell.ammo_set( itype_id( "battery" ), 12 );
        REQUIRE( device.put_in( cell, pocket_type::MAGAZINE_WELL ).success() );
        host.set_wielded_item( device );
        auto carried = guest.i_add( device );
        REQUIRE( carried );
        carried->realtime_item_id = 10103201;
        REQUIRE( carried->magazine_current() );
        carried->magazine_current()->realtime_item_id = 10103202;
        const int before = carried->ammo_remaining( &guest );
        REQUIRE( before == 12 );
        server.next_request = {};
        client = inventory_snapshot{};
        REQUIRE( client.read( server.handle( guest, here, "open" ) ) );
        request( type.str(), inventory_snapshot::detail::dose, "consume" );
        REQUIRE( guest.activity.id().str() == "ACT_CONSUME" );
        REQUIRE( guest.activity.targets.size() == 2 );
        CHECK( guest.activity.targets[0] == carried );
        const auto old = client.pending;
        sim.step( 50ms, {} );
        REQUIRE( guest.activity );
        const auto advance = [&] {
            for( int i = 0; i < 100 && guest.activity; ++i ) {
                sim.step( 50ms, {} );
            }
            REQUIRE_FALSE( guest.activity );
            REQUIRE( serving );
            REQUIRE( carried );
            CHECK( host.get_wielded_item()->ammo_remaining( &host ) == before );
        };
        SECTION( "remove all power during work" ) {
            carried->magazine_current()->ammo_unset();
            advance();
            CHECK( serving->charges == 2 );
        }
        SECTION( "replace only the battery" ) {
            item_location battery( carried, carried->magazine_current() );
            battery.remove_item();
            REQUIRE( carried->put_in( cell, pocket_type::MAGAZINE_WELL ).success() );
            advance();
            CHECK( serving->charges == 2 );
            CHECK( carried->ammo_remaining( &guest ) == before );
        }
        SECTION( "replay after completion never pays twice" ) {
            advance();
            CHECK( guest.has_effect( efftype_id( "smoke_lungs" ) ) );
            CHECK( serving->charges == 1 );
            CHECK( carried->ammo_remaining( &guest ) == before - 1 );
            server.next_request = {};
            server.handle( guest, here, old );
            CHECK_FALSE( guest.activity );
            CHECK( serving->charges == 1 );
            CHECK( carried->ammo_remaining( &guest ) == before - 1 );
        }
    }
    SECTION( "pseudo-tool and resource are both required" ) {
        sim.set_room_work_clock( true );
        auto supply = guest.i_add( item( itype_id( "tobacco" ), calendar::turn ) );
        REQUIRE( supply );
        guest.set_wielded_item( item( itype_id( "pipe_glass" ) ) );
        REQUIRE( guest.has_amount( itype_id( "apparatus" ), 1 ) );
        item source( itype_id( "lighter" ), calendar::turn );
        source.ammo_set( itype_id( "butane" ), 6 );
        auto lighter = guest.i_add( source );
        REQUIRE( lighter );
        const int before = lighter->ammo_remaining( &guest );
        REQUIRE( before > 1 );
        if( GENERATE( false, true ) ) {
            guest.get_wielded_item().remove_item();
            auto stored = guest.i_add( item( itype_id( "pipe_glass" ) ) );
            REQUIRE( stored );
            REQUIRE( stored.has_parent() );
            CHECK( realtime::dose_tools( guest, *supply ).has_value() ==
                   guest.has_amount( itype_id( "apparatus" ), 1 ) );
            return;
        }
        REQUIRE( realtime::dose_tools( guest, *supply ) );
        server.next_request = {};
        client = inventory_snapshot{};
        REQUIRE( client.read( server.handle( guest, here, "open" ) ) );
        request( "tobacco", inventory_snapshot::detail::dose, "consume" );
        REQUIRE( guest.activity.id().str() == "ACT_CONSUME" );
        REQUIRE( guest.activity.targets.size() == 2 );
        sim.step( 50ms, {} );
        const bool remove = GENERATE( false, true );
        if( remove ) {
            guest.get_wielded_item().remove_item();
        }
        for( int i = 0; i < 100 && guest.activity; ++i ) {
            sim.step( 50ms, {} );
        }
        CHECK_FALSE( guest.activity );
        REQUIRE( lighter );
        CHECK( lighter->ammo_remaining( &guest ) == before - ( remove ? 0 : 1 ) );
        CHECK( static_cast<bool>( supply ) == remove );
    }
    SECTION( "category choices target the guest and the displayed stack" ) {
        const bool drink = GENERATE( true, false );
        const itype_id type( drink ? "water_clean" : "aspirin" );
        item_location serving;
        if( drink ) {
            item bottle( itype_id( "bottle_plastic" ) );
            REQUIRE( bottle.put_in( item( type, calendar::turn, 2 ), pocket_type::CONTAINER ).success() );
            guest.set_wielded_item( bottle );
            serving = pour_source( guest.get_wielded_item() );
            REQUIRE( serving );
            serving->set_item_temperature( units::from_kelvin( 295 ) );
        } else {
            guest.set_wielded_item( item( type, calendar::turn ) );
            serving = guest.get_wielded_item();
            REQUIRE( guest.try_add( item( type, calendar::turn ) ) );
        }
        REQUIRE( serving );
        sim.set_room_work_clock( true );
        server.next_request = {};
        client = inventory_snapshot{};
        REQUIRE( client.read( server.handle( guest, here, "open" ) ) );
        SECTION( "one serving only" ) {
            guest.set_thirst( 80 );
            const int host_thirst = host.get_thirst();
            const int host_painkiller = host.get_painkiller();
            request( type.str(), drink ? inventory_snapshot::detail::drink : inventory_snapshot::detail::dose,
                     "consume" );
            REQUIRE( guest.activity.id() == activity_id( "ACT_CONSUME" ) );
            REQUIRE( sim.guest_activity_time( remote ) >= 2s );
            for( int i = 0; i < 400 && guest.activity; ++i ) {
                sim.step( 50ms, {} );
            }
            CHECK_FALSE( guest.activity );
            if( drink ) {
                REQUIRE( serving );
                CHECK( serving->charges == 1 );
            } else {
                CHECK_FALSE( serving );
                CHECK( guest.amount_of( type ) == 1 );
            }
            CHECK( host.get_thirst() == host_thirst );
            CHECK( host.get_painkiller() == host_painkiller );
            CHECK_FALSE( host.activity );
        }
        SECTION( "frozen while the menu is open" ) {
            if( drink ) {
                const auto found = std::find_if( client.details.begin(), client.details.end(),
                [&]( const auto &row ) { return row.sprite == type.str(); } );
                REQUIRE( found != client.details.end() );
                const size_t index = found - client.details.begin();
                client.request( index, "consume" );
                serving->set_item_temperature( units::from_kelvin( 245 ) );
                server.next_request = {};
                inventory_snapshot fresh;
                REQUIRE( fresh.read( server.handle( guest, here, client.pending ) ) );
                CHECK_FALSE( guest.activity );
                REQUIRE( index < fresh.details.size() );
                CHECK( fresh.details[index].needs_thaw );
                CHECK_FALSE( fresh.details[index].actions & inventory_snapshot::detail::drink );
                CHECK( serving->charges == 2 );
            }
        }
    }
    SECTION( "consume once" ) {
        const int cost = to_moves<int>( guest.get_consume_time( *apple ) );
        request( "apple", inventory_snapshot::detail::food, "consume" );
        REQUIRE( guest.activity.id() == activity_id( "ACT_CONSUME" ) );
        REQUIRE( guest.activity.moves_left == cost );
        const auto time = sim.guest_activity_time( remote );
        REQUIRE( time );
        CHECK_FALSE( sim.guest_activity_time( player_id{ 999 } ) );
        sim.step( 50ms, {} );
        REQUIRE( guest.activity.moves_left == cost - to_moves<int>( 1_seconds ) );
        REQUIRE( apple );
        REQUIRE( sim.guest_activity_time( remote ) );
        CHECK( *sim.guest_activity_time( remote ) < *time );
        SECTION( "manual cancellation" ) {
            peer_map controls;
            CHECK_FALSE( controls.interact( guest, R"({"sequence":1,"cancel":"ACT_READ"})" ) );
            REQUIRE( controls.interact( guest, R"({"sequence":2,"cancel":"ACT_CONSUME"})" ) );
            CHECK_FALSE( guest.activity );
            CHECK( apple );
        }
        SECTION( "lost serving" ) {
            apple.remove_item();
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
        }
        SECTION( "a frozen serving is not consumed" ) {
            apple->set_item_temperature( units::from_kelvin( 240 ) );
            for( int i = 0; i < 150 && guest.activity; ++i ) {
                sim.step( 50ms, {} );
            }
            CHECK_FALSE( guest.activity );
            CHECK( apple );
        }
        SECTION( "finish and replay" ) {
            reconnect();
            const int host_food = host.get_daily_calories( 0, "ingested" );
            const int guest_food = guest.get_daily_calories( 0, "ingested" );
            for( int i = 0; i < 150 && guest.activity; ++i ) {
                sim.step( 50ms, {} );
            }
            CHECK_FALSE( guest.activity );
            CHECK_FALSE( apple );
            CHECK( guest.get_daily_calories( 0, "ingested" ) > guest_food );
            CHECK( host.get_daily_calories( 0, "ingested" ) == host_food );
            server.next_request = {};
            inventory_snapshot replay;
            CHECK( replay.read( server.handle( guest, here, client.pending ) ) );
            CHECK_FALSE( replay.activity_started );
            CHECK_FALSE( guest.activity );
            CHECK( book );
        }
    }
    CHECK_FALSE( host.activity );
    sim.detach_guest( remote );
}

TEST_CASE( "guest_bicycle_rack_roundtrip_uses_one_offer", "[mp_car][mp_job][mp_rack]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    using namespace fp3d_multiplayer;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 61, 62, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81992 ) );
    guest.name = "Cyclist";
    const tripoint_bub_ms origin( 65, 65, 0 );
    const auto bike_pos = origin + tripoint_rel_ms( -4, 0, 0 );
    const auto rack_pos = origin + tripoint_rel_ms( -3, -1, 0 );
    guest.setpos( here, origin + tripoint_rel_ms( -3, -2, 0 ) );
    // Status 0 may still generate a locked vehicle. Start with an accessible
    // pair and change access explicitly in the interruption section below.
    vehicle *car = here.add_vehicle( vproto_id( "car" ), origin, 0_degrees, 0, 2 );
    vehicle *bike = here.add_vehicle( vproto_id( "bicycle" ), bike_pos, 90_degrees, 0, 2 );
    REQUIRE( car );
    REQUIRE( bike );
    car->refresh();
    bike->refresh();
    for( int y = -1; y <= 2; ++y ) {
        car->install_part( here, point_rel_ms( -3, y ), vpart_id( "bike_rack" ) );
    }
    here.rebuild_vehicle_level_caches();
    guest.recalc_sight_limits();
    const auto site = here.get_abs( rack_pos );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const on_out_of_scope leave( [&] { sim.detach_guest( remote ); } );
    sim.set_room_work_clock( true );
    REQUIRE( peer_activity_visible( "ACT_BIKERACK_RACKING" ) );
    REQUIRE( peer_activity_visible( "ACT_BIKERACK_UNRACKING" ) );
    const auto id = bike->realtime_entity_id;
    const auto name = bike->name;
    REQUIRE( id );
    inventory_session server;
    auto query = [&]( const std::string &op, const std::string &part, bool enabled ) {
        server.next_request = {};
        const auto result = server.handle( guest, here, R"({"verb":"vehicle_jobs","request":1,"x":)" +
                                          std::to_string( site.x() ) + R"(,"y":)" +
                                          std::to_string( site.y() ) + R"(,"z":0})" );
        INFO( result );
        REQUIRE( result.find( "garage:" ) == 0 );
        const auto obj = json_loader::from_string( result.substr( 7 ) ).get_object();
        CHECK( obj.get_int( "request" ) == 1 );
        const auto revision = obj.get_member( "offer" ).get_uint64();
        const auto rows = obj.get_array( "rows" );
        int i = 0;
        for( const JsonArray row : rows ) {
            if( row.get_string( 0 ) == op && row.get_string( 1 ) == part ) {
                REQUIRE( row[2].get_bool() == enabled );
                return R"({"verb":"vehicle_job","request":2,"offer":)" + std::to_string( revision ) +
                       R"(,"row":)" + std::to_string( i ) + "}";
            }
            ++i;
        }
        FAIL( "Missing vehicle job" );
        return std::string();
    };
    const auto start = [&]( const std::string &message, bool expected ) {
        server.next_request = {};
        const auto result = server.handle( guest, here, message );
        REQUIRE( result.find( "garage:" ) == 0 );
        const auto obj = json_loader::from_string( result.substr( 7 ) ).get_object();
        CHECK( obj.get_int( "request" ) == 2 );
        REQUIRE( obj.get_bool( "started" ) == expected );
        CHECK_FALSE( host.activity );
    };
    const auto load = query( "rack", name, true );
    SECTION( "a replaced rack invalidates the offer" ) {
        for( const auto &part : car->get_any_parts( "BIKE_RACK_VEH" ) ) {
            car->part( part.part_index() ).realtime_part_id = ++car->realtime_last_part;
        }
        start( load, false );
        CHECK_FALSE( guest.activity );
    }
    SECTION( "original rack" ) {
        start( load, true );
        REQUIRE( guest.activity.id().str() == "ACT_BIKERACK_RACKING" );
        REQUIRE( sim.guest_activity_time( remote ) == 30s );
        sim.step( 50ms, {} );
        SECTION( "loss of access cancels without moving the bicycle" ) {
            bike->is_locked = true;
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
            REQUIRE( here.veh_at( bike_pos ) );
            CHECK( here.veh_at( bike_pos )->vehicle().realtime_entity_id == id );
        }
        SECTION( "load together and unload alone" ) {
            REQUIRE( sim.assist( host, { guest.realtime_entity_id(), sim.work_for( guest ).work } ) );
            CHECK( sim.guest_activity_time( remote ) <= 15s );
            for( int i = 0; i < 300 && guest.activity; ++i ) {
                sim.step( 50ms, {} );
            }
            REQUIRE_FALSE( guest.activity );
            REQUIRE( here.veh_at( bike_pos ) );
            REQUIRE( &here.veh_at( bike_pos )->vehicle() == car );
            start( load, false );
            const auto unload = query( "unrack", name, true );
            start( unload, true );
            REQUIRE( guest.activity.id().str() == "ACT_BIKERACK_UNRACKING" );
            REQUIRE( sim.guest_activity_time( remote ) == 30s );
            for( int i = 0; i < 600 && guest.activity; ++i ) {
                sim.step( 50ms, {} );
            }
            REQUIRE_FALSE( guest.activity );
            REQUIRE( here.veh_at( bike_pos ) );
            CHECK( here.veh_at( bike_pos )->vehicle().realtime_entity_id == id );
            start( unload, false );
            CHECK_FALSE( guest.activity );
        }
    }
}

TEST_CASE( "guest_workbench_binds_once_to_the_visible_mount",
           "[direct_lobby][mp_car][mp_guest][mp_job][mp_garage]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    using namespace fp3d_multiplayer;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 60, 60, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.set_skill_level( skill_id( "mechanics" ), 4 );
    const tripoint_bub_ms from( 63, 60, 0 );
    guest.setpos( here, from );
    const auto tile = from + tripoint_rel_ms::north;
    const auto site = here.get_abs( tile );
    auto *car = here.add_vehicle( vproto_id( "none" ), tile, 270_degrees, 0, 0, false );
    REQUIRE( car );
    REQUIRE( car->install_part( here, point_rel_ms::zero, vpart_id( "frame_wood_light" ) ) == 0 );
    here.add_vehicle_to_cache( car );
    const on_out_of_scope cleanup( [&] { here.destroy_vehicle( car ); } );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    REQUIRE( peer_activity_visible( "ACT_VEHICLE" ) );
    REQUIRE( car->realtime_entity_id );
    inventory_session server;
    std::string command;
    auto query = [&]( const std::string &op, const std::string &part, bool enabled ) {
        server.next_request = {};
        const auto result = server.handle( guest, here, R"({"verb":"vehicle_jobs","request":1,"x":)" +
                                          std::to_string( site.x() ) + R"(,"y":)" +
                                          std::to_string( site.y() ) + R"(,"z":0})" );
        INFO( result );
        REQUIRE( result.find( "garage:" ) == 0 );
        const auto obj = json_loader::from_string( result.substr( 7 ) ).get_object();
        CHECK( obj.get_int( "request" ) == 1 );
        const auto revision = obj.get_member( "offer" ).get_uint64();
        const auto rows = obj.get_array( "rows" );
        int i = 0;
        for( const JsonArray row : rows ) {
            if( row.get_string( 0 ) == op && row.get_string( 1 ) == part ) {
                REQUIRE( row[2].get_bool() == enabled );
                return R"({"verb":"vehicle_job","request":2,"offer":)" + std::to_string( revision ) +
                       R"(,"row":)" + std::to_string( i ) + "}";
            }
            ++i;
        }
        FAIL( "Missing vehicle job" );
        return std::string();
    };
    const auto start = [&]( const std::string &message, bool expected ) {
        server.next_request = {};
        const auto result = server.handle( guest, here, message );
        REQUIRE( result.find( "garage:" ) == 0 );
        const auto obj = json_loader::from_string( result.substr( 7 ) ).get_object();
        CHECK( obj.get_int( "request" ) == 2 );
        REQUIRE( obj.get_bool( "started" ) == expected );
        CHECK_FALSE( host.activity );
    };
    SECTION( "extend a neighboring frame and preserve the guest's variant" ) {
        here.add_item_or_charges( from, item( itype_id( "frame_wood_light" ) ) );
        here.add_item_or_charges( from, item( itype_id( "rope_6" ) ) );
        const auto extend = [&]( const std::string &variant ) {
            auto message = query( "i", "frame_wood_light", true );
            message.pop_back();
            return message + R"(,"variant":")" + variant + R"("})";
        };
        start( extend( "not_a_variant" ), false );
        command = extend( "horizontal_front" );
        start( command, true );
        REQUIRE( guest.activity.coords.size() == 1 );
        CHECK( guest.activity.placement == site );
        CHECK( guest.activity.coords.front() != site );
        const point_rel_ms mount( guest.activity.values[4], guest.activity.values[5] );
        CHECK( std::abs( mount.x() ) + std::abs( mount.y() ) == 1 );
        SECTION( "another person fills that mount first" ) {
            REQUIRE( car->install_part( here, mount, vpart_id( "frame_wood_light" ) ) > 0 );
            guest.activity.moves_left = 1;
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
            CHECK( here.i_at( from ).size() == 2 );
        }
        SECTION( "finish once" ) {
            guest.activity.moves_left = 1;
            sim.step( 50ms, {} );
            REQUIRE_FALSE( guest.activity );
            const auto parts = car->parts_at_relative( mount, true );
            REQUIRE( parts.size() == 1 );
            CHECK( car->part( parts.front() ).variant == "horizontal_front" );
            CHECK( here.i_at( from ).empty() );
            start( command, false );
        }
    }
    SECTION( "light heading is clockwise from east and belongs to this offer" ) {
        here.add_item_or_charges( from, item( itype_id( "car_headlight" ) ) );
        here.add_item_or_charges( from, item( itype_id( "screwdriver" ) ) );
        const auto face = [&]( int angle ) {
            auto message = query( "i", "headlight", true );
            message.pop_back();
            return message + R"(,"heading":)" + std::to_string( angle ) + "}";
        };
        start( query( "i", "headlight", true ), false );
        start( face( -1 ), false );
        start( face( 360 ), false );
        command = face( 317 );
        start( command, true );
        REQUIRE( guest.activity.values.size() == 8 );
        CHECK( guest.activity.values[7] == 317 );
        guest.activity.moves_left = 1;
        sim.step( 50ms, {} );
        REQUIRE_FALSE( guest.activity );
        REQUIRE( car->part_count() == 2 );
        CHECK( to_degrees( car->part( 1 ).direction ) == Approx( 47.0 ) );
        start( command, false );
    }
    SECTION( "the host's debug exemption cannot pay for the visitor's job" ) {
        car->set_hp( car->part( 0 ), car->part( 0 ).info().durability / 2, false );
        host.toggle_trait( trait_id( "DEBUG_HS" ) );
        const on_out_of_scope reset( [&] { host.toggle_trait( trait_id( "DEBUG_HS" ) ); } );
        start( query( "r", "frame_wood_light", false ), false );
        CHECK_FALSE( guest.activity );
    }
    SECTION( "the visitor's debug exemption applies only to their own job" ) {
        car->set_hp( car->part( 0 ), car->part( 0 ).info().durability / 2, false );
        const auto damage = car->part( 0 ).damage();
        guest.toggle_trait( trait_id( "DEBUG_HS" ) );
        start( query( "r", "frame_wood_light", true ), true );
        sim.step( 50ms, {} );
        CHECK_FALSE( guest.activity );
        CHECK( car->part( 0 ).damage() < damage );
        CHECK_FALSE( host.has_trait( trait_id( "DEBUG_HS" ) ) );
    }
    SECTION( "repair damage cannot be redirected or duplicated" ) {
        const auto hp = car->part( 0 ).info().durability;
        car->set_hp( car->part( 0 ), hp / 2, false );
        start( query( "r", "frame_wood_light", false ), false );
        item tape( itype_id( "duct_tape" ) );
        tape.charges = 100;
        here.add_item_or_charges( from, tape );
        const auto stale = query( "r", "frame_wood_light", true );
        command = query( "r", "frame_wood_light", true );
        start( stale, false );
        car->set_hp( car->part( 0 ), hp / 3, false );
        start( command, false );
        const auto damage = car->part( 0 ).damage();
        command = query( "r", "frame_wood_light", true );
        start( command, true );
        guest.activity.moves_left = 1;
        sim.step( 50ms, {} );
        CHECK_FALSE( guest.activity );
        CHECK( car->part( 0 ).damage() < damage );
        start( command, false );
        REQUIRE_FALSE( here.i_at( from ).empty() );
        CHECK( here.i_at( from ).begin()->charges < 100 );
    }
    SECTION( "work with ordinary tools" ) {
        here.add_item_or_charges( from, item( itype_id( "seat" ) ) );
        start( query( "i", "seat", false ), false );
        here.add_item_or_charges( from, item( itype_id( "wrench" ) ) );
        command = query( "i", "seat", true );
        start( command, true );
        REQUIRE( guest.activity.id() == activity_id( "ACT_VEHICLE" ) );
        CHECK( guest.activity.placement == site );
        const auto remaining = guest.activity.moves_left;
        sim.step( 50ms, {} );
        REQUIRE( guest.activity );
        CHECK( guest.activity.moves_left < remaining );
        CHECK( sim.guest_activity_time( remote ) > 0ms );
        SECTION( "material disappears before the final simulation step" ) {
            here.i_clear( from );
            guest.activity.moves_left = 1;
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
            CHECK( car->part_count() == 1 );
            start( command, false );
        }
        SECTION( "mount locks during work" ) {
            car->is_locked = true;
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
            CHECK( car->part_count() == 1 );
            CHECK( here.i_at( from ).size() == 2 );
        }
        SECTION( "installation spends the base once and removal protects passengers" ) {
            guest.activity.moves_left = 1;
            sim.step( 50ms, {} );
            REQUIRE_FALSE( guest.activity );
            REQUIRE( car->part_count() == 2 );
            CHECK( here.i_at( from ).size() == 1 );
            start( command, false );
            start( query( "o", "seat", true ), true );
            here.board_vehicle( tile, &host );
            REQUIRE( host.in_vehicle );
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
            REQUIRE( host.in_vehicle );
            here.unboard_passenger( host, tile );
            host.setpos( here, tripoint_bub_ms( 60, 60, 0 ) );
            command = query( "o", "seat", true );
            start( command, true );
            guest.activity.moves_left = 1;
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
            CHECK_FALSE( here.veh_at( tile ).part_with_feature( VPFLAG_BOARDABLE, true ) );
            start( command, false );
        }
    }
}

TEST_CASE( "guest_self_spell_checks_its_owner_and_claims_once", "[mp_job][mp_spell]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    const tripoint_bub_ms tile( 64, 65, 0 );
    host.setpos( here, tile + point::west );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81996 ) );
    guest.setpos( here, tile );
    guest.recalc_sight_limits();
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const on_out_of_scope leave( [&] { sim.detach_guest( remote ); } );
    sim.set_room_work_clock( true );
    peer_map server;
    server.version = 1;
    const auto pos = guest.pos_abs();
    server.cells[{ pos.x(), pos.y() }] = { here.ter( tile ).id().str(), "", "" };
    const spell_id id( "test_spell_kiss" );
    server.self_spells = { id.str() };
    const auto request = std::string( R"({"sequence":1,"version":1,"token":0,"self_spell":"test_spell_kiss","x":)" ) +
                         std::to_string( pos.x() ) + R"(,"y":)" + std::to_string( pos.y() ) + "}";
    auto old = server;
    CHECK_FALSE( old.interact( guest, request ) );
    guest.magic->learn_spell( id, guest, true );
    guest.magic->set_mana( 500 );
    guest.magic->get_spell( id ).set_level( guest, 10 );
    const int mana = guest.magic->available_mana();
    REQUIRE( server.interact( guest, request ) );
    REQUIRE( guest.activity.id().str() == "ACT_SPELLCASTING" );
    for( int tick = 0; tick < 39; ++tick ) {
        sim.step( 50ms, {} );
    }
    REQUIRE( guest.activity );
    CHECK( guest.magic->available_mana() >= mana );
    const bool interrupt = GENERATE( false, true );
    if( interrupt ) {
        guest.magic->set_mana( 0 );
    }
    sim.step( 50ms, {} );
    CHECK_FALSE( guest.activity );
    CHECK_FALSE( host.activity );
    CHECK_FALSE( host.magic->knows_spell( id ) );
    if( interrupt ) {
        CHECK( guest.magic->available_mana() < 50 );
    } else {
        CHECK( guest.magic->available_mana() < mana );
    }
    server.next_action = {};
    CHECK_FALSE( server.interact( guest, request ) );
}

TEST_CASE( "guest_spell_payment_is_a_single_owner_decision", "[mp_job][mp_spell][mp_payment]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    const tripoint_bub_ms tile( 64, 65, 0 );
    host.setpos( here, tile + point::north );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 82999 ) );
    guest.setpos( here, tile );
    guest.recalc_sight_limits();
    REQUIRE( guest.wear_item( item( itype_id( "backpack" ) ), false ) );
    const itype_id fruit( "apple" );
    const itype_id tool( "scissors" );
    const itype_id extra( "screwdriver" );
    const itype_id stone( "rock" );
    auto apple = guest.i_add( item( fruit ) );
    auto scissors = guest.i_add( item( tool ) );
    auto driver = guest.i_add( item( extra ) );
    auto ground = here.add_item_or_charges_ret_loc( tile, item( stone ) );
    auto nearby = here.add_item_or_charges_ret_loc( tile + point::east, item( stone ) );
    REQUIRE( apple );
    REQUIRE( scissors );
    REQUIRE( driver );
    REQUIRE( ground );
    REQUIRE( nearby );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const on_out_of_scope leave( [&] { sim.detach_guest( remote ); } );
    sim.set_room_work_clock( true );
    const spell_id id( "test_peer_cost" );
    guest.magic->learn_spell( id, guest, true );
    auto &sp = guest.magic->get_spell( id );
    sp.set_level( guest, 10 );
    REQUIRE( peer_self_spell( sp ) );
    REQUIRE( sp.has_components() );
    REQUIRE( sp.can_cast( guest ) );
    REQUIRE( sp.energy_source() == magic_energy_type::hp );
    peer_map server;
    server.version = 1;
    const auto pos = guest.pos_abs();
    server.cells[{ pos.x(), pos.y() }] = { here.ter( tile ).id().str(), "", "" };
    server.self_spells = { id.str() };
    const auto start = std::string( R"({"sequence":1,"version":1,"token":0,"self_spell":"test_peer_cost","x":)" ) +
                       std::to_string( pos.x() ) + R"(,"y":)" + std::to_string( pos.y() ) + "}";
    REQUIRE( server.interact( guest, start ) );
    const auto publish = [&] {
        std::ostringstream data;
        JsonOut out( data );
        out.start_object();
        server.publish_payment( guest, out );
        out.end_object();
        return data.str();
    };
    for( int tick = 0; tick < 39; ++tick ) {
        sim.step( 50ms, {} );
    }
    CHECK_FALSE( spell_cast_ready( guest.activity ) );
    publish();
    REQUIRE_FALSE( server.payment );
    for( int tick = 0; tick < 12; ++tick ) {
        sim.step( 50ms, {} );
    }
    REQUIRE( spell_cast_ready( guest.activity ) );
    const auto packet = publish();
    REQUIRE( server.payment );
    const auto &groups = server.payment->groups;
    CAPTURE( packet );
    REQUIRE( groups.size() == 3 );
    REQUIRE( groups[0].kind == "hp" );
    REQUIRE( groups[1].kind == "item" );
    REQUIRE( groups[2].kind == "tool" );
    REQUIRE( groups[1].options.size() == 2 );
    REQUIRE( groups[2].options.size() == 2 );
    const auto pick = [&]( size_t step, const std::string &key ) {
        const auto &rows = groups[step].options;
        const auto it = std::find_if( rows.begin(), rows.end(), [&]( const spell_option &row ) {
            return row.id == key;
        } );
        REQUIRE( it != rows.end() );
        return 1 + static_cast<int>( it - rows.begin() );
    };
    const auto arm = bodypart_str_id( "arm_l" ).id();
    const int before = guest.get_part_hp_cur( arm );
    const int host_before = host.get_part_hp_cur( arm );
    const int cost = sp.energy_cost( guest );
    REQUIRE( cost > 0 );
    const auto job = guest.activity.realtime_work_id;
    const auto reply = [&]( int sequence, std::uint64_t assignment, const std::vector<int> &picks ) {
        std::ostringstream data;
        JsonOut out( data );
        out.start_object();
        out.member( "sequence", sequence );
        out.member( "assignment", assignment );
        out.member( "spell_payment", picks );
        out.end_object();
        return data.str();
    };
    const std::vector<int> choices{ pick( 0, "arm_l" ), pick( 1, fruit.str() ), pick( 2, extra.str() ) };
    peer_view::selection_list list;
    list.assignment = job;
    list.steps.resize( groups.size() );
    list.answers = choices;
    const auto use = list.reply( 2, 0 );
    const auto send = [&]( const std::string &request ) {
        return server.interact( guest, request, nullptr, nullptr, &sim );
    };
    SECTION( "single payment after many idle steps" ) {
        REQUIRE( publish() == packet );
        CHECK_FALSE( answer_spell_payment( host, *server.payment, choices ) );
        REQUIRE( send( use ) );
        CHECK_FALSE( guest.activity );
        CHECK_FALSE( apple );
        CHECK( ground );
        CHECK( guest.get_part_hp_cur( arm ) == before - cost );
        CHECK_FALSE( send( use ) );
        CHECK_FALSE( send( reply( 3, job, choices ) ) );
        CHECK( guest.get_part_hp_cur( arm ) == before - cost );
    }
    SECTION( "choose the tile alternative" ) {
        REQUIRE( send( reply( 2, job, { choices[0], pick( 1, stone.str() ), pick( 2, tool.str() ) } ) ) );
        CHECK_FALSE( guest.activity );
        CHECK_FALSE( ground );
        CHECK( apple );
        CHECK( guest.get_part_hp_cur( arm ) == before - cost );
    }
    SECTION( "lobby Escape destroyed the dropdown after two decisions" ) {
        list.answers.pop_back();
        REQUIRE( send( list.reply( 2, 0 ) ) );
        CHECK_FALSE( guest.activity );
        CHECK( guest.get_part_hp_cur( arm ) == before );
        CHECK( apple );
        CHECK( ground );
        CHECK_FALSE( send( reply( 3, job, choices ) ) );
    }
    SECTION( "old id, bad alternative and cancellation" ) {
        CHECK_FALSE( send( reply( 2, job + 1, choices ) ) );
        CHECK_FALSE( send( reply( 3, job, { 1, 500, 1 } ) ) );
        CHECK_FALSE( send( reply( 4, job, { 1, 1 } ) ) );
        CHECK( spell_cast_ready( guest.activity ) );
        REQUIRE( send( reply( 5, job, {} ) ) );
        CHECK_FALSE( guest.activity );
        CHECK( apple );
        CHECK( guest.get_part_hp_cur( arm ) == before );
    }
    SECTION( "changed sources invalidate the menu" ) {
        SECTION( "replace selected material" ) {
            apple.remove_item();
            apple = guest.i_add( item( fruit ) );
        }
        SECTION( "replace selected tool" ) {
            driver.remove_item();
            driver = guest.i_add( item( extra ) );
        }
        SECTION( "remove selected material while the other alternative remains" ) {
            ground.remove_item();
            CHECK_FALSE( send( reply( 2, job, { choices[0], pick( 1, stone.str() ), choices[2] } ) ) );
        }
        if( guest.activity ) {
            CHECK_FALSE( send( use ) );
        }
        CHECK_FALSE( guest.activity );
        CHECK( apple );
        CHECK( guest.get_part_hp_cur( arm ) == before );
    }
    SECTION( "selected part no longer has enough HP" ) {
        guest.set_part_hp_cur( arm, cost );
        CHECK_FALSE( send( use ) );
        CHECK_FALSE( guest.activity );
        CHECK( guest.get_part_hp_cur( arm ) == cost );
        CHECK( apple );
    }
    SECTION( "disconnect before confirmation" ) {
        sim.detach_guest( remote );
        CHECK_FALSE( send( use ) );
        CHECK( guest.get_part_hp_cur( arm ) == before );
        CHECK( apple );
    }
    CHECK( nearby );
    CHECK( scissors );
    CHECK( driver );
    CHECK( host.get_part_hp_cur( arm ) == host_before );
}

TEST_CASE( "guest_tile_spells_bind_ground_and_revalidate_area_before_payment",
           "[mp_job][mp_spell][mp_spell_area]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    const tripoint_bub_ms origin( 64, 65, 0 );
    const tripoint_bub_ms site( 68, 65, 0 );
    const auto pos = here.get_abs( site );
    host.setpos( here, origin + point::north );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 82996 ) );
    guest.setpos( here, origin );
    guest.recalc_sight_limits();
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    bool joined = true;
    const on_out_of_scope leave( [&] {
        if( joined ) {
            sim.detach_guest( remote );
        }
    } );
    sim.set_room_work_clock( true );
    guest.magic->set_mana( 500 );
    const int mana = guest.magic->available_mana();
    peer_map server;
    server.version = 1;
    server.cells[{ pos.x(), pos.y() }] = { here.ter( site ).id().str(), "", "" };
    const auto learn = [&]( const std::string &name ) {
        const spell_id id( name );
        guest.magic->learn_spell( id, guest, true );
        guest.magic->get_spell( id ).set_level( guest, 10 );
        server.aimed_spells = peer_map::aimed_options( guest );
        REQUIRE( server.aimed_spells.count( name ) );
        return R"({"sequence":1,"version":1,"token":0,"ground_spell":")" + name +
               R"(","x":)" + std::to_string( pos.x() ) + R"(,"y":)" + std::to_string( pos.y() ) + "}";
    };
    const auto advance = [&]( int steps ) {
        for( int i = 0; i < steps; ++i ) {
            sim.step( 50ms, {} );
        }
    };
    SECTION( "native area shapes can target a visible empty tile" ) {
        const std::string name = GENERATE( "test_peer_area", "test_peer_line", "test_peer_cone" );
        CAPTURE( name );
        const auto request = learn( name );
        // A wide line also covers the two squares flanking the caster.
        host.setpos( here, origin + point::west );
        auto &victim = spawn_test_monster( "mon_zombie", site + point::west );
        victim.realtime_next_status = sim.time().action_time + 1s;
        victim.realtime_next_decision = sim.time().action_time + 30s;
        const auto area = calculate_spell_effect_area( guest.magic->get_spell( spell_id( name ) ),
                          site, guest );
        REQUIRE( area.count( site ) );
        REQUIRE( area.count( victim.pos_bub( here ) ) );
        REQUIRE_FALSE( area.count( host.pos_bub( here ) ) );
        const int hp = victim.get_hp();
        REQUIRE( server.interact( guest, request ) );
        REQUIRE( guest.activity.coords.size() == 1 );
        CHECK( guest.activity.coords.front() == pos );
        advance( 39 );
        REQUIRE( guest.activity );
        REQUIRE( victim.pos_bub( here ) == site + point::west );
        CHECK( victim.get_hp() == hp );
        advance( 2 );
        REQUIRE_FALSE( guest.activity );
        CHECK( victim.get_hp() < hp );
        CHECK( guest.magic->available_mana() < mana );
        const int paid = guest.magic->available_mana();
        const int after = victim.get_hp();
        server.next_action = {};
        CHECK_FALSE( server.interact( guest, request ) );
        CHECK( guest.magic->available_mana() == paid );
        CHECK( victim.get_hp() == after );
    }
    SECTION( "a wide line also protects the host beside the caster" ) {
        const auto request = learn( "test_peer_line" );
        const auto area = calculate_spell_effect_area( guest.magic->get_spell( spell_id( "test_peer_line" ) ),
                          site, guest );
        REQUIRE( area.count( host.pos_bub( here ) ) );
        CHECK_FALSE( server.interact( guest, request ) );
        CHECK_FALSE( guest.activity );
        CHECK( guest.magic->available_mana() == mana );
    }
    SECTION( "a player cannot submit a creature-only spell against the ground" ) {
        CHECK_FALSE( server.interact( guest, learn( "test_spell_pew" ) ) );
        CHECK_FALSE( guest.activity );
    }
    SECTION( "lost centre or stale ground stops the spell" ) {
        const auto request = learn( "test_peer_area" );
        SECTION( "old menu" ) {
            here.ter_set( site, ter_id( "t_pavement" ) );
            CHECK_FALSE( server.interact( guest, request ) );
        }
        SECTION( "terrain replaced during the timer" ) {
            REQUIRE( server.interact( guest, request ) );
            advance( 3 );
            here.ter_set( site, ter_id( "t_pavement" ) );
            advance( 1 );
        }
        SECTION( "occupant entered the empty centre" ) {
            REQUIRE( server.interact( guest, request ) );
            advance( 3 );
            auto &other = spawn_test_monster( "mon_zombie", site );
            const int hp = other.get_hp();
            advance( 1 );
            CHECK( other.get_hp() == hp );
        }
        SECTION( "host enters the affected area during casting" ) {
            REQUIRE( server.interact( guest, request ) );
            advance( 3 );
            host.setpos( here, site + point::south );
            const int before = host.get_hp();
            advance( 40 );
            CHECK( host.get_hp() == before );
        }
        CHECK_FALSE( guest.activity );
        CHECK( guest.magic->available_mana() >= mana );
    }
    SECTION( "a player entering during payment cancels without taking materials" ) {
        REQUIRE( guest.wear_item( item( itype_id( "backpack" ) ), false ) );
        const auto stone = guest.i_add( item( itype_id( "rock" ) ) );
        const auto tool = guest.i_add( item( itype_id( "scissors" ) ) );
        REQUIRE( stone );
        REQUIRE( tool );
        REQUIRE( server.interact( guest, learn( "test_peer_area_cost" ) ) );
        advance( 44 );
        const auto offer = offer_spell_payment( guest );
        REQUIRE( offer );
        REQUIRE( offer->groups.size() == 2 );
        host.setpos( here, site + point::south );
        CHECK_FALSE( answer_spell_payment( guest, *offer, { 1, 1 } ) );
        CHECK_FALSE( guest.activity );
        CHECK( guest.magic->available_mana() >= mana );
        CHECK( stone );
        CHECK( tool );
    }
    SECTION( "summoning binds the guest and leaves no borrowed host identity after disconnect" ) {
        const auto request = learn( "test_spell_tp_mummy" );
        REQUIRE( server.interact( guest, request ) );
        advance( 40 );
        REQUIRE_FALSE( guest.activity );
        auto *created = get_creature_tracker().creature_at<monster>( site );
        REQUIRE( created );
        CHECK( created->get_summoner() == &guest );
        CHECK( guest.magic->available_mana() < mana );
        sim.detach_guest( remote );
        joined = false;
        CHECK_FALSE( created->get_summoner() );
    }
    CHECK_FALSE( host.activity );
}

TEST_CASE( "guest_ground_spell_menu_does_not_reuse_a_previous_target", "[mp_spell][mp_spell_area]" )
{
    using namespace fp3d_multiplayer;
    peer_view client;
    REQUIRE( client.terrain.apply( R"({"base":0,"version":1,"z":0,"cells":[[4,0,"t_floor",""]],"aimed_spells":[["test_spell_pew",5],["test_peer_area",6],["test_spell_tp_mummy",7]]})", true ) );
    client.players.resize( 1 );
    client.players.front().id = 12;
    const peer_view::action_target at{ 4, 0, 0, 0, 0, 0, 1, false, 0, true };
    CHECK( client.collect_aimed_spells( at ) == 0 );
    REQUIRE( client.spell_ground );
    REQUIRE( client.spell_rows.size() == 2 );
    CHECK( client.spell_rows.front().first == "test_peer_area" );
    auto &actor = client.creatures[4097];
    actor.id = 4097;
    actor.x = 4.5;
    actor.y = 0.5;
    actor.attitude = "hostile";
    CHECK( client.collect_aimed_spells( at ) == actor.id );
    CHECK_FALSE( client.spell_ground );
    REQUIRE( client.spell_rows.size() == 2 );
    CHECK( client.spell_rows.back().first == "test_spell_pew" );
    auto held = at;
    held.wheel = true;
    held.entity = actor.id;
    CHECK( client.collect_aimed_spells( held ) == held.entity );
    held.entity++;
    CHECK( client.collect_aimed_spells( held ) == 0 );
    CHECK_FALSE( client.spell_ground );
    CHECK( client.spell_rows.empty() );
    client.creatures.clear();
    CHECK( client.collect_aimed_spells( held ) == 0 );
    CHECK_FALSE( client.spell_ground );
    CHECK( client.spell_rows.empty() );
    client.terrain.cells.begin()->second.remembered = true;
    CHECK( client.collect_aimed_spells( at ) == 0 );
    CHECK_FALSE( client.spell_ground );
    CHECK( client.spell_rows.empty() );
}

TEST_CASE( "guest_aimed_spell_binds_the_visible_entity_until_payment", "[mp_job][mp_spell]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    const tripoint_bub_ms origin( 64, 65, 0 );
    const tripoint_bub_ms site( 68, 65, 0 );
    const auto pos = here.get_abs( site );
    host.setpos( here, origin + point::north );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 82996 ) );
    guest.setpos( here, origin );
    guest.recalc_sight_limits();
    auto &monster = spawn_test_monster( "mon_zombie", site );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const on_out_of_scope leave( [&] { sim.detach_guest( remote ); } );
    sim.set_room_work_clock( true );
    monster.realtime_next_decision = sim.time().action_time + 30s;
    const auto entity = monster.realtime_entity_id();
    REQUIRE( entity );
    const int initial_hp = monster.get_hp();
    const spell_id id( "test_spell_pew" );
    guest.magic->learn_spell( id, guest, true );
    guest.magic->set_mana( 500 );
    guest.magic->get_spell( id ).set_level( guest, 10 );
    const int mana = guest.magic->available_mana();
    peer_map server;
    server.version = 1;
    server.cells[{ pos.x(), pos.y() }] = { here.ter( site ).id().str(), "", "" };
    server.aimed_spells = peer_map::aimed_options( guest );
    REQUIRE( server.aimed_spells.count( id.str() ) );
    CHECK( server.aimed_spells.at( id.str() ) == 30 );
    CHECK( peer_map::aimed_options( host ).empty() );
    const auto request = [&]( std::uint64_t seen ) {
        std::ostringstream data;
        JsonOut out( data );
        out.start_object();
        out.member( "sequence", 1 );
        out.member( "version", 1 );
        out.member( "token", 0 );
        out.member( "aimed_spell", id.str() );
        out.member( "spell_entity", seen );
        out.member( "x", pos.x() );
        out.member( "y", pos.y() );
        out.end_object();
        return data.str();
    };
    SECTION( "stale menu or another player's spell cannot begin" ) {
        CHECK_FALSE( server.interact( guest, request( entity + 1 ) ) );
        server.last_action = 0;
        server.next_action = {};
        guest.magic->forget_spell( id );
        CHECK_FALSE( server.interact( guest, request( entity ) ) );
        CHECK_FALSE( guest.activity );
    }
    SECTION( "a hidden tile cannot be targeted from memory" ) {
        server.cells.begin()->second.remembered = true;
        CHECK_FALSE( server.interact( guest, request( entity ) ) );
        CHECK_FALSE( guest.activity );
    }
    SECTION( "the same entity remains visible" ) {
        REQUIRE( server.interact( guest, request( entity ) ) );
        REQUIRE( guest.activity.id().str() == "ACT_SPELLCASTING" );
        REQUIRE( guest.activity.str_values.size() == 3 );
        CHECK( guest.activity.str_values.back() == std::to_string( entity ) );
        for( int tick = 0; tick < 39; ++tick ) {
            sim.step( 50ms, {} );
        }
        REQUIRE( guest.activity );
        CHECK( monster.get_hp() == initial_hp );
        CHECK( guest.magic->available_mana() >= mana );
        sim.step( 50ms, {} );
        CHECK_FALSE( guest.activity );
        CHECK( monster.get_hp() < initial_hp );
        CHECK( guest.magic->available_mana() < mana );
        const int paid = guest.magic->available_mana();
        const int after = monster.get_hp();
        server.next_action = {};
        CHECK_FALSE( server.interact( guest, request( entity ) ) );
        CHECK( guest.magic->available_mana() == paid );
        CHECK( monster.get_hp() == after );
        CHECK_FALSE( host.magic->knows_spell( id ) );
    }
    SECTION( "the original occupant is lost or can no longer be perceived" ) {
        REQUIRE( server.interact( guest, request( entity ) ) );
        sim.step( 50ms, {} );
        REQUIRE( guest.activity );
        SECTION( "same species on same tile" ) {
            monster.setpos( here, site + point::east );
            auto &replacement = spawn_test_monster( "mon_zombie", site );
            replacement.realtime_next_decision = sim.time().action_time + 30s;
            const int before = replacement.get_hp();
            sim.step( 50ms, {} );
            CHECK( replacement.get_hp() == before );
        }
        SECTION( "lost line of sight" ) {
            here.ter_set( origin + point::east, ter_id( "t_wall" ) );
            here.build_map_cache( 0, true );
            here.update_visibility_cache( 0 );
            sim.step( 50ms, {} );
        }
        SECTION( "cancel" ) {
            server.next_action = {};
            REQUIRE( server.interact( guest, R"({"sequence":2,"cancel":"ACT_SPELLCASTING"})" ) );
        }
        CHECK_FALSE( guest.activity );
        CHECK( guest.magic->available_mana() >= mana );
        CHECK( monster.get_hp() == initial_hp );
    }
}

TEST_CASE( "guest_support_spell_only_affects_the_chosen_teammate", "[mp_job][mp_spell]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    const tripoint_bub_ms origin( 64, 65, 0 );
    const tripoint_bub_ms site( 67, 65, 0 );
    const auto pos = here.get_abs( site );
    enum class scenario { guest_to_host, guest_to_peer, host_to_guest, guest_leaves };
    const auto mode = GENERATE( scenario::guest_to_host, scenario::guest_to_peer,
                                scenario::host_to_guest, scenario::guest_leaves );
    const bool on_host = mode == scenario::guest_to_host;
    host.setpos( here, on_host ? site : origin + point::north );
    avatar guest;
    avatar peer;
    guest.setID( character_id( 82991 ) );
    peer.setID( character_id( 82992 ) );
    for( auto *who : { &guest, &peer } ) {
        who->set_body();
        who->normalize();
        who->setpos( here, who == &guest ? origin : on_host ? origin + point::north : site );
        who->recalc_sight_limits();
    }
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    const player_id friend_id{ 3 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    REQUIRE( sim.attach_guest( friend_id, peer, 0 ) );
    const on_out_of_scope leave( [&] {
        sim.detach_guest( remote );
        sim.detach_guest( friend_id );
    } );
    sim.set_room_work_clock( true );
    if( mode == scenario::host_to_guest || mode == scenario::guest_leaves ) {
        const bool connected = mode == scenario::host_to_guest;
        // The host has already selected a target. Exercise the normal finish
        // path without invoking the single-player targeting screen in tests.
        const spell_id aid( "test_peer_restore" );
        host.magic->learn_spell( aid, host, true );
        host.magic->set_mana( 500 );
        spell &sp = host.magic->get_spell( aid );
        sp.set_level( host, 10 );
        guest.set_pain( 30 );
        REQUIRE( host.cast_spell( sp, false, origin ) );
        REQUIRE( host.activity.str_values.size() == 3 );
        host.activity.moves_left = 0;
        if( !connected ) {
            sim.detach_guest( remote );
        }
        realtime::finish_spell_cast( host );
        CHECK_FALSE( host.activity );
        CHECK( ( host.magic->available_mana() < 500 ) == connected );
        CHECK( ( guest.get_pain() < 30 ) == connected );
        return;
    }
    auto &chosen = on_host ? host : peer;
    auto &bystander = on_host ? peer : host;
    chosen.set_pain( 30 );
    const auto entity = chosen.realtime_entity_id();
    REQUIRE( entity );
    const spell_id id( "test_peer_restore" );
    guest.magic->learn_spell( id, guest, true );
    guest.magic->set_mana( 500 );
    guest.magic->get_spell( id ).set_level( guest, 10 );
    const int mana = guest.magic->available_mana();
    peer_map server;
    server.version = 1;
    server.cells[{ pos.x(), pos.y() }] = { here.ter( site ).id().str(), "", "" };
    server.aimed_spells = peer_map::aimed_options( guest );
    REQUIRE( server.aimed_spells.count( id.str() ) );
    const auto request = std::string( R"({"sequence":1,"version":1,"token":0,"aimed_spell":"test_peer_restore","spell_entity":)" ) +
                         std::to_string( entity ) + R"(,"x":)" + std::to_string( pos.x() ) +
                         R"(,"y":)" + std::to_string( pos.y() ) + "}";
    REQUIRE( server.interact( guest, request ) );
    for( int i = 0; i < 39; ++i ) {
        sim.step( 50ms, {} );
    }
    REQUIRE( guest.activity );
    const int before = chosen.get_pain();
    const int other = bystander.get_pain();
    const bool depleted = GENERATE( true, false );
    if( depleted ) {
        guest.magic->set_mana( 0 );
    }
    sim.step( 50ms, {} );
    CHECK_FALSE( guest.activity );
    CHECK( bystander.get_pain() == other );
    if( depleted ) {
        CHECK( chosen.get_pain() == before );
    } else {
        CHECK( chosen.get_pain() < before );
        CHECK( guest.magic->available_mana() < mana );
    }
}

TEST_CASE( "guest_spell_menu_keeps_the_first_target_and_filters_by_level", "[mp_spell]" )
{
    using namespace fp3d_multiplayer;
    peer_view client;
    auto &terrain = client.terrain;
    REQUIRE( terrain.apply( R"({"base":0,"version":1,"z":0,"cells":[[4,0,"t_floor",""]],"aimed_spells":[["test_spell_pew",5],["test_peer_restore",6]]})", true ) );
    client.players.resize( 1 );
    client.players.front().id = 12;
    const peer_view::action_target at{ 4, 0, 0, 0, 0, 0, 1, false, 0, true };
    auto &actor = client.creatures[4097];
    actor.id = 4097;
    actor.x = 4.5;
    actor.y = 0.5;
    actor.attitude = "hostile";
    CHECK( client.collect_aimed_spells( at ) == 4097 );
    REQUIRE( client.spell_rows.size() == 1 );
    CHECK( client.spell_rows.front().first == "test_spell_pew" );
    client.players.front().x = -2.5;
    CHECK( client.collect_aimed_spells( at ) == 0 );
    client.players.front().x = 0.5;
    client.creatures.clear();
    peer_pose teammate;
    teammate.id = 32;
    teammate.x = 4.5;
    teammate.y = 0.5;
    client.players.push_back( teammate );
    CHECK( client.collect_aimed_spells( at ) == teammate.id );
    REQUIRE( client.spell_rows.size() == 1 );
    CHECK( client.spell_rows.front().first == "test_peer_restore" );
    CHECK_FALSE( terrain.apply( R"({"base":1,"version":2,"z":0,"cells":[],"aimed_spells":[["test_spell_pew",1],["test_spell_pew",2]]})", false ) );
    CHECK( terrain.aimed_spells.size() == 2 );
    REQUIRE( terrain.apply( R"({"base":1,"version":2,"z":0,"cells":[],"aimed_spells":[]})", false ) );
    CHECK( terrain.aimed_spells.empty() );
    CHECK( client.collect_aimed_spells( at ) == 0 );
}

TEST_CASE( "guest_spell_study_uses_own_source_and_consent", "[mp_job][mp_spell]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    const tripoint_bub_ms tile( 64, 65, 0 );
    host.setpos( here, tile + point::west );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81995 ) );
    guest.name = "Reader";
    guest.setpos( here, tile );
    guest.recalc_sight_limits();
    REQUIRE( guest.wear_item( item( itype_id( "backpack" ) ), false ) );
    const bool electronic = GENERATE( false, true );
    const itype_id book( "test_spell_study_book" );
    auto loc = guest.i_add( item( electronic ? itype_id( "test_ebook_reader" ) : book ) );
    REQUIRE( loc );
    loc->realtime_item_id = 81704;
    if( electronic ) {
        item battery( itype_id( "test_battery_disposable" ) );
        battery.ammo_set( battery.ammo_default(), 100 );
        REQUIRE( loc->put_in( battery, pocket_type::MAGAZINE_WELL ).success() );
        REQUIRE( loc->put_in( item( book ), pocket_type::E_FILE_STORAGE ).success() );
        loc->set_browsed( true );
    }
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const on_out_of_scope leave( [&] { sim.detach_guest( remote ); } );
    inventory_session server;
    inventory_snapshot panel;
    sim.set_room_work_clock( true );
    REQUIRE( peer_activity_visible( "ACT_STUDY_SPELL" ) );
    const bool study = GENERATE( false, true );
    const spell_id known( "test_spell_pew" );
    if( study ) {
        guest.magic->learn_spell( known, guest, true );
    }
    REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
    const auto found = std::find_if( panel.details.begin(), panel.details.end(),
    []( const auto &row ) { return row.id == 81704; } );
    REQUIRE( found != panel.details.end() );
    REQUIRE( found->spells.size() == 2 );
    CHECK( found->spells[0].known == study );
    CHECK( found->spells[0].consent.empty() );
    CHECK_FALSE( found->spells[1].consent.empty() );
    const auto send = [&]( int row, bool consent, int minutes ) {
        panel.request( found - panel.details.begin(), consent ? "accept_spell_class" : "spell", row, minutes );
        server.next_request = {};
        server.handle( guest, here, panel.pending );
    };
    SECTION( "cannot omit class consent or choose an arbitrary duration" ) {
        send( 1, false, 0 );
        CHECK_FALSE( guest.activity );
        CHECK_FALSE( guest.has_trait( trait_id( "test_trait" ) ) );
    }
    SECTION( "invalid duration" ) {
        send( 0, false, 3 );
        CHECK_FALSE( guest.activity );
    }
    SECTION( "only the guest gains the confirmed class and spell" ) {
        send( 1, true, 0 );
        REQUIRE( guest.activity.id().str() == "ACT_STUDY_SPELL" );
        REQUIRE( guest.activity.name == "test_eoc_spell" );
        REQUIRE_FALSE( host.activity );
        guest.activity.moves_left = to_moves<int>( 4_seconds );
        REQUIRE( sim.guest_activity_time( remote ) == 2s );
        for( int i = 0; i < 40; ++i ) {
            sim.step( 50ms, {} );
        }
        REQUIRE_FALSE( guest.activity );
        CHECK( guest.magic->knows_spell( "test_eoc_spell" ) );
        CHECK( guest.has_trait( trait_id( "test_trait" ) ) );
        CHECK_FALSE( host.magic->knows_spell( "test_eoc_spell" ) );
        CHECK_FALSE( host.has_trait( trait_id( "test_trait" ) ) );
        server.next_request = {};
        server.handle( guest, here, panel.pending );
        CHECK_FALSE( guest.activity );
    }
    SECTION( "reader power and lost source" ) {
        send( 0, false, study ? 30 : 0 );
        REQUIRE( guest.activity.id().str() == "ACT_STUDY_SPELL" );
        REQUIRE( guest.activity.name == known.str() );
        if( study ) {
            CHECK( sim.guest_activity_time( remote ) == 180s );
        }
        if( electronic ) {
            REQUIRE( loc->ammo_remaining() == 99 );
            guest.activity.values[3] = 299;
            sim.step( 50ms, {} );
            sim.step( 50ms, {} );
            CHECK( loc->ammo_remaining() == 98 );
            loc->ammo_unset();
        } else {
            loc.remove_item();
            REQUIRE( guest.i_add( item( book ) ) );
        }
        sim.step( 50ms, {} );
        CHECK_FALSE( guest.activity );
        CHECK( guest.magic->knows_spell( known ) == study );
    }
}

TEST_CASE( "guest_inserts_one_cell_into_the_offered_flashlight", "[mp_job][mp_cell]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    const tripoint_bub_ms tile( 64, 65, 0 );
    host.setpos( here, tile + point::west );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81991 ) );
    guest.name = "Tech";
    guest.setpos( here, tile );
    guest.recalc_sight_limits();
    REQUIRE( guest.wear_item( item( itype_id( "backpack" ) ), false ) );
    item_location lamp = guest.i_add( item( itype_id( "flashlight" ) ) );
    item charged( itype_id( "medium_battery_cell" ) );
    charged.ammo_set( charged.ammo_default(), 56 );
    item_location cell = guest.i_add( charged );
    REQUIRE( lamp );
    REQUIRE( cell );
    lamp->realtime_item_id = 81702;
    cell->realtime_item_id = 81703;
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const on_out_of_scope leave( [&] { sim.detach_guest( remote ); } );
    inventory_session server;
    inventory_snapshot panel;
    sim.set_room_work_clock( true );
    REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
    const auto found = std::find_if( panel.details.begin(), panel.details.end(),
    []( const auto &row ) { return row.id == 81703; } );
    REQUIRE( found != panel.details.end() );
    REQUIRE( found->cell_targets.size() == 1 );
    const int slot = found->cell_targets.front();
    REQUIRE( panel.details[slot].id == 81702 );
    CHECK_FALSE( panel.details[slot].switch_light );
    panel.request( found - panel.details.begin(), "insert_cell", slot );
    const auto apply = [&] {
        server.next_request = {};
        server.handle( guest, here, panel.pending );
    };
    SECTION( "a new flashlight cannot inherit an old request" ) {
        lamp.remove_item();
        auto replacement = guest.i_add( item( itype_id( "flashlight" ) ) );
        apply();
        CHECK_FALSE( guest.activity );
        CHECK( cell );
        REQUIRE( replacement );
        CHECK_FALSE( replacement->magazine_current() );
    }
    SECTION( "original flashlight" ) {
        apply();
        REQUIRE( guest.activity.id() == activity_id( "ACT_RELOAD" ) );
        REQUIRE( sim.guest_activity_time( remote ) >= 2s );
        sim.step( 50ms, {} );
        SECTION( "cancel before insertion" ) {
            guest.cancel_activity();
            sim.step( 50ms, {} );
            CHECK( cell );
            CHECK_FALSE( lamp->magazine_current() );
        }
        SECTION( "one charge source even after replay" ) {
            for( int tick = 0; tick < 200 && guest.activity; ++tick ) {
                sim.step( 50ms, {} );
            }
            REQUIRE_FALSE( guest.activity );
            apply();
            CHECK_FALSE( guest.activity );
            REQUIRE( lamp->magazine_current() );
            CHECK( lamp->ammo_remaining() == 56 );
            CHECK_FALSE( host.activity );
            const auto offer = [&]( bool active ) {
                inventory_snapshot view;
                server.next_request = {};
                REQUIRE( view.read( server.handle( guest, here, "open" ) ) );
                const auto light = std::find_if( view.details.begin(), view.details.end(),
                []( const auto &row ) { return row.id == 81702; } );
                REQUIRE( light != view.details.end() );
                REQUIRE( light->switch_light );
                CHECK( light->active == active );
                view.request( light - view.details.begin(), "switch_light" );
                REQUIRE_FALSE( view.pending.empty() );
                return view.pending;
            };
            const auto submit = [&]( const std::string &request ) {
                server.next_request = {};
                inventory_snapshot response;
                REQUIRE( response.read( server.handle( guest, here, request ) ) );
                return response.feedback;
            };
            const auto turn_on = offer( false );
            SECTION( "turn on and off without toggling again on replay" ) {
                const float before = guest.active_light();
                CHECK( submit( turn_on ).empty() );
                REQUIRE( lamp );
                CHECK( guest.active_light() > before );
                REQUIRE( lamp->active );
                CHECK( lamp->typeId() == itype_id( "flashlight_on" ) );
                const int left = lamp->ammo_remaining();
                CHECK_FALSE( submit( turn_on ).empty() );
                CHECK( lamp->active );
                CHECK( lamp->ammo_remaining() == left );
                CHECK( submit( offer( true ) ).empty() );
                CHECK_FALSE( lamp->active );
                CHECK( lamp->typeId() == itype_id( "flashlight" ) );
                CHECK( guest.active_light() == before );
                REQUIRE( lamp->magazine_current() );
                CHECK( lamp->magazine_current()->realtime_item_id == 81703 );
                CHECK_FALSE( host.activity );
            }
            SECTION( "the offered light loses power before the click" ) {
                REQUIRE( lamp->magazine_current() );
                lamp->magazine_current()->ammo_unset();
                CHECK_FALSE( submit( turn_on ).empty() );
                CHECK_FALSE( lamp->active );
            }
            SECTION( "an item identity mismatch cannot switch a light" ) {
                lamp->realtime_item_id = 81704;
                CHECK_FALSE( submit( turn_on ).empty() );
                CHECK_FALSE( lamp->active );
            }
        }
    }
}

TEST_CASE( "room_toolmod_uses_the_offered_pair_and_work_clock", "[mp_job][mp_toolmod]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    const tripoint_bub_ms tile( 64, 65, 0 );
    host.setpos( here, tile + point::west );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81991 ) );
    guest.name = "Tech";
    guest.setpos( here, tile );
    guest.recalc_sight_limits();
    const bool local = GENERATE( true, false );
    avatar &owner = local ? host : guest;
    REQUIRE( owner.wear_item( item( itype_id( "backpack" ) ), false ) );
    item_location tool = owner.i_add( item( itype_id( "flashlight" ) ) );
    item_location mod = owner.i_add( item( itype_id( "battery_ups" ) ) );
    REQUIRE( tool );
    REQUIRE( mod );
    tool->realtime_item_id = 81702;
    mod->realtime_item_id = 81703;
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const on_out_of_scope leave( [&] { sim.detach_guest( remote ); } );
    inventory_session server;
    inventory_snapshot panel;
    sim.set_room_work_clock( true );
    if( local ) {
        host.toolmod_add( tool, mod );
    } else {
        const bool permanent = GENERATE( true, false );
        if( permanent ) {
            mod->set_flag( flag_id( "IRREMOVABLE" ) );
        }
        REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
        const auto found = std::find_if( panel.details.begin(), panel.details.end(),
        []( const auto &row ) { return row.id == 81703; } );
        REQUIRE( found != panel.details.end() );
        REQUIRE( found->compatible_tools.size() == 1 );
        const auto [target, confirmed] = found->compatible_tools.front();
        REQUIRE( confirmed == permanent );
        REQUIRE( panel.details[target].id == 81702 );
        const auto send = [&]( int slot, bool confirm ) {
            panel.request( found - panel.details.begin(), confirm ? "permanent_toolmod" : "toolmod", slot );
            server.next_request = {};
            server.handle( guest, here, panel.pending );
        };
        const bool wrong_confirmation = GENERATE( false, true );
        CAPTURE( wrong_confirmation );
        if( wrong_confirmation ) {
            send( target, !permanent );
            CHECK_FALSE( guest.activity );
            return;
        }
        const bool invalid_destination = GENERATE( false, true );
        CAPTURE( invalid_destination );
        if( invalid_destination ) {
            send( found - panel.details.begin(), permanent );
            CHECK_FALSE( guest.activity );
            return;
        }
        send( target, permanent );
    }
    REQUIRE( owner.activity.id().str() == "ACT_TOOLMOD_ADD" );
    CHECK( ( local ? sim.estimated_activity_time() : sim.guest_activity_time( remote ) ) == 2s );
    for( int i = 0; i < 20; ++i ) {
        sim.step( 50ms, {} );
    }
    REQUIRE( owner.activity );
    REQUIRE( mod );
    const auto bar = fp3d_hud::room_activity_status( sim, owner, here );
    REQUIRE( bar );
    REQUIRE( bar->progress );
    CHECK( *bar->progress == Approx( 0.5f ) );
    CHECK( ( local ? sim.estimated_activity_time() : sim.guest_activity_time( remote ) ) == 1s );
    SECTION( "replace the tool" ) {
        tool.remove_item();
        auto replacement = owner.i_add( item( itype_id( "flashlight" ) ) );
        sim.step( 50ms, {} );
        REQUIRE( replacement );
        CHECK_FALSE( owner.activity );
        CHECK( mod );
        CHECK( replacement->toolmods().empty() );
    }
    SECTION( "cancel" ) {
        owner.cancel_activity();
        for( int i = 0; i < 25; ++i ) {
            sim.step( 50ms, {} );
        }
        CHECK( mod );
        CHECK( tool->toolmods().empty() );
    }
    SECTION( "assist and finish once" ) {
        avatar &helper = local ? guest : host;
        REQUIRE( sim.assist( helper, { owner.realtime_entity_id(), sim.work_for( owner ).work } ) );
        const auto other = fp3d_hud::room_activity_status( sim, helper, here );
        REQUIRE( other );
        CHECK( bar->progress == other->progress );
        for( int i = 0; i < 19; ++i ) {
            sim.step( 50ms, {} );
        }
        REQUIRE( owner.activity );
        REQUIRE( mod );
        CHECK( tool->toolmods().empty() );
        sim.step( 50ms, {} );
        CHECK_FALSE( owner.activity );
        CHECK_FALSE( mod );
        CHECK( tool->toolmods().size() == 1 );
        if( !local ) {
            server.next_request = {};
            server.handle( guest, here, panel.pending );
            CHECK_FALSE( guest.activity );
            CHECK( tool->toolmods().size() == 1 );
        }
    }
}

TEST_CASE( "guest_disassembly_preserves_the_unselected_count", "[mp_job][mp_split]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    const tripoint_bub_ms tile( 64, 65, 0 );
    host.setpos( here, tile + point::west );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81990 ) );
    guest.name = "Tailor";
    guest.setpos( here, tile );
    guest.recalc_sight_limits();
    const itype_id kind( "test_counted_rag_bundle" );
    const bool carried = GENERATE( false, true );
    const bool recorded = GENERATE( false, true );
    const int initial = recorded ? 6 : 5;
    item stack( kind, calendar::turn, initial );
    const itype_id cloth( "cotton_patchwork" );
    const itype_id thread( "thread" );
    if( recorded ) {
        // Three equal batches, each containing one marked patch and four charges.
        for( int i = 0; i < 3; ++i ) {
            item patch( cloth );
            patch.realtime_item_id = 82010 + i;
            stack.components.add( patch );
        }
        item spool( thread, calendar::turn, 12 );
        REQUIRE( spool.count_by_charges() );
        spool.realtime_item_id = 82020;
        stack.components.add( spool );
    }
    REQUIRE( stack.count_by_charges() );
    item_location source;
    if( carried ) {
        guest.set_wielded_item( stack );
        source = guest.get_wielded_item();
    } else {
        source = here.add_item_or_charges_ret_loc( tile, stack );
    }
    REQUIRE( source );
    source->realtime_item_id = 81701;
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const on_out_of_scope leave( [&] { sim.detach_guest( remote ); } );
    inventory_session server;
    inventory_snapshot panel;
    REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
    auto found = std::find_if( panel.details.begin(), panel.details.end(), [&]( const auto &row ) {
        return row.id == source->realtime_item_id;
    } );
    REQUIRE( found != panel.details.end() );
    REQUIRE( ( found->actions & inventory_snapshot::detail::disassemble ) != 0 );
    CHECK( found->disassembly_step == ( recorded ? 2 : 1 ) );
    const int choice = GENERATE( 2, 7, -3, 3 );
    const int requested = choice == 7 ? initial + 1 : choice;
    CAPTURE( carried, recorded, requested );
    panel.request( found - panel.details.begin(), "disassemble", requested );
    if( recorded && requested == 2 && GENERATE( false, true ) ) {
        // A nested history added after selection makes the split invalid.
        for( auto &group : source->components ) {
            if( group.first == thread ) {
                item nested( cloth );
                group.second.front().components.add( nested );
            }
        }
        server.next_request = {};
        server.handle( guest, here, panel.pending );
        CHECK_FALSE( guest.activity );
        REQUIRE( source );
        CHECK( source->charges == initial );
        CHECK( source->components[cloth].size() == 3 );
        REQUIRE( source->components[thread].size() == 1 );
        CHECK( source->components[thread][0].charges == 12 );
        CHECK( source->components[thread][0].components.size() == 1 );
        return;
    }
    server.next_request = {};
    server.handle( guest, here, panel.pending );
    REQUIRE( source );
    CHECK( source->realtime_item_id == 81701 );
    if( requested == 2 || ( !recorded && requested == 3 ) ) {
        REQUIRE( guest.activity.id().str() == "ACT_DISASSEMBLE" );
        REQUIRE( source->charges == initial - requested );
        const auto *job = dynamic_cast<const disassemble_activity_actor *>( guest.activity.get_actor() );
        REQUIRE( job );
        item_location partial = job->target;
        REQUIRE( partial );
        CHECK( partial->get_making_batch_size() == requested );
        item selected = partial->components.only_item();
        CHECK( selected.charges == requested );
        CHECK( selected.realtime_item_id != source->realtime_item_id );
        if( recorded ) {
            REQUIRE( selected.components[cloth].size() == 1 );
            CHECK( selected.components[cloth][0].realtime_item_id == 82010 );
            REQUIRE( selected.components[thread].size() == 1 );
            CHECK( selected.components[thread][0].charges == 4 );
            CHECK( selected.components[thread][0].realtime_item_id != 82020 );
            REQUIRE( source->components[cloth].size() == 2 );
            CHECK( source->components[cloth][0].realtime_item_id == 82011 );
            CHECK( source->components[cloth][1].realtime_item_id == 82012 );
            REQUIRE( source->components[thread].size() == 1 );
            CHECK( source->components[thread][0].realtime_item_id == 82020 );
            CHECK( source->components[thread][0].charges == 8 );
        }
        for( int i = 0; i < 500 && guest.activity; ++i ) {
            sim.step( 50ms, {} );
        }
        CHECK_FALSE( partial );
        CHECK_FALSE( guest.activity );
        server.next_request = {};
        server.handle( guest, here, panel.pending );
        CHECK_FALSE( guest.activity );
        CHECK( source->charges == initial - requested );
        int recovered = 0;
        int threads = 0;
        for( const auto &piece : here.i_at( tile ) ) {
            if( piece.typeId() == cloth ) {
                recovered += piece.count();
            } else if( piece.typeId() == thread ) {
                threads += piece.count();
            }
        }
        CHECK( recovered == ( recorded ? 1 : requested ) );
        CHECK( threads == ( recorded ? 4 : 0 ) );
    } else {
        CHECK_FALSE( guest.activity );
        CHECK( source->charges == initial );
        if( recorded ) {
            CHECK( source->components[cloth].size() == 3 );
            REQUIRE( source->components[thread].size() == 1 );
            CHECK( source->components[thread][0].charges == 12 );
        }
    }
    CHECK_FALSE( host.activity );
}

TEST_CASE( "guest_disassembly_rechecks_and_resumes_the_same_partial",
           "[direct_lobby][mp_guest][mp_job]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    using namespace fp3d_multiplayer;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 60, 60, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.name = "Worker";
    const tripoint_bub_ms tile( 63, 60, 0 );
    guest.setpos( here, tile );
    REQUIRE( guest.wear_item( item( itype_id( "debug_backpack" ) ), false ) );
    REQUIRE( guest.i_add( item( itype_id( "test_multitool" ) ) ) );
    const bool cargo = GENERATE( false, true );
    const auto bay = tile + tripoint_rel_ms::north;
    vehicle *cart = nullptr;
    item_location bundle;
    if( cargo ) {
        cart = here.add_vehicle( vproto_id( "shopping_cart" ), bay, 0_degrees, 100, 0 );
        REQUIRE( cart );
        cart->realtime_entity_id = 8654;
        const auto shelf = here.veh_at( bay ).cargo();
        REQUIRE( shelf );
        shelf->items().clear();
        const auto placed = cart->add_item( here, shelf->part(), item( itype_id( "test_rag_bundle" ) ) );
        REQUIRE( placed );
        bundle = item_location( vehicle_cursor( *cart, shelf->part_index() ), & **placed );
    } else {
        bundle = guest.i_add( item( itype_id( "test_rag_bundle" ) ) );
    }
    REQUIRE( bundle );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    inventory_session server;
    auto start = [&]( const std::string &type ) {
        inventory_snapshot panel;
        server.next_request = {};
        REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
        const auto found = std::find_if( panel.details.begin(), panel.details.end(),
        [&]( const auto &row ) { return row.sprite == type; } );
        REQUIRE( found != panel.details.end() );
        REQUIRE( ( found->actions & inventory_snapshot::detail::disassemble ) != 0 );
        panel.request( found - panel.details.begin(), "disassemble" );
        server.next_request = {};
        inventory_snapshot result;
        REQUIRE( result.read( server.handle( guest, here, panel.pending ) ) );
        INFO( result.feedback );
        REQUIRE( guest.activity.id() == activity_id( "ACT_DISASSEMBLE" ) );
    };
    start( "test_rag_bundle" );
    REQUIRE_FALSE( bundle );
    const auto *job = dynamic_cast<const disassemble_activity_actor *>( guest.activity.get_actor() );
    REQUIRE( job );
    item_location partial = job->target;
    REQUIRE( partial );
    REQUIRE( partial.pos_abs() == ( cargo ? here.get_abs( bay ) : guest.pos_abs() ) );
    REQUIRE( partial.where() == ( cargo ? item_location::type::vehicle : item_location::type::map ) );
    REQUIRE( sim.guest_activity_time( remote ) );
    sim.step( 50ms, {} );
    REQUIRE( partial );
    const int counter = partial->item_counter;
    REQUIRE( counter > 0 );
    if( cargo ) {
        SECTION( "moving cargo interrupts" ) {
            cart->velocity = 1500;
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
            REQUIRE( partial );
            CHECK_FALSE( partial->has_var( "activity_var" ) );
        }
        SECTION( "different cargo mount" ) {
            const bool reassigned = GENERATE( false, true );
            const auto original = partial->get_safe_reference();
            if( reassigned ) {
                partial->set_var( "activity_var", "Other worker" );
            }
            ++here.veh_at( bay ).cargo()->part().realtime_part_id;
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
            CHECK_FALSE( partial );
            REQUIRE( original.get() );
            const auto shelf = here.veh_at( bay ).cargo();
            REQUIRE( shelf );
            REQUIRE( shelf->items().size() == 1 );
            CHECK( &*shelf->items().begin() == original.get() );
            CHECK( original->item_counter == counter );
            if( reassigned ) {
                CHECK( original->get_var( "activity_var" ) == "Other worker" );
            } else {
                CHECK_FALSE( original->has_var( "activity_var" ) );
            }
        }
    }
    SECTION( "missing partial cancels without a product" ) {
        partial.remove_item();
        sim.step( 50ms, {} );
        CHECK_FALSE( guest.activity );
        CHECK( here.i_at( tile ).empty() );
    }
    SECTION( "cancel and resume" ) {
        peer_map controls;
        REQUIRE( controls.interact( guest, R"({"sequence":1,"cancel":"ACT_DISASSEMBLE"})" ) );
        REQUIRE_FALSE( guest.activity );
        CHECK_FALSE( partial->has_var( "activity_var" ) );
        start( "disassembly" );
        REQUIRE( partial );
        CHECK( partial->item_counter == counter );
        for( int i = 0; i < 200 && guest.activity; ++i ) {
            sim.step( 50ms, {} );
        }
        CHECK_FALSE( guest.activity );
        CHECK_FALSE( partial );
        if( cargo ) {
            REQUIRE( here.veh_at( bay ).cargo() );
            CHECK_FALSE( here.veh_at( bay ).cargo()->items().empty() );
        } else {
            CHECK_FALSE( here.i_at( tile ).empty() );
        }
    }
    CHECK_FALSE( host.activity );
    sim.detach_guest( remote );
}

TEST_CASE( "room_work_is_tenfold_with_a_two_second_minimum_per_assignment", "[mp_assist]" )
{
    using namespace std::chrono_literals;
    for( int workers = 1; workers <= 4; ++workers ) {
        CAPTURE( workers );
        for( auto duration : { 1ms, 150ms, 1000ms, 20000ms, 60000ms, 120000ms } ) {
            CAPTURE( duration.count() );
            realtime::work_pace pace;
            const auto expected = std::max( 2000ms, duration / ( workers * 10 ) );
            CHECK( pace.remaining( 1, duration, workers ) == expected );
            auto paid = 0ms;
            for( auto elapsed = 0ms; elapsed < expected; elapsed += 50ms ) {
                REQUIRE( paid < duration );
                paid += pace.advance( 1, 50ms, workers, duration );
            }
            CHECK( paid >= duration );
            CHECK( pace.advance( 2, 50ms, workers, 1000ms ) == 25ms );
            CHECK( pace.remaining( 2, 975ms, workers ) == 1950ms );
        }
    }
}

TEST_CASE( "multiplayer_guest_craft_finishes_on_authority_clock", "[direct_lobby][mp_guest]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 62, 60, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    const tripoint_bub_ms tile( 63, 60, 0 );
    guest.setpos( here, tile );
    const recipe_id id( "coin_wrapper" );
    guest.learn_recipe( &*id );
    guest.set_skill_level( skill_id( "fabrication" ), 10 );
    here.add_item_or_charges( tile, item( itype_id( "paper" ) ) );
    here.build_map_cache( 0 );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    fp3d_multiplayer::inventory_session server;
    fp3d_multiplayer::inventory_snapshot client;
    REQUIRE( client.read( server.handle( guest, here, "open" ) ) );
    server.next_request = {};
    client.recipe_request( id, 1, true );
    fp3d_multiplayer::inventory_snapshot result;
    REQUIRE( result.read( server.handle( guest, here, client.pending ) ) );
    INFO( result.feedback );
    REQUIRE( guest.activity.id() == activity_id( "ACT_CRAFT" ) );
    fp3d_multiplayer::peer_map controls;
    CHECK_FALSE( controls.interact( guest, R"({"sequence":1,"cancel":"ACT_BUILD"})" ) );
    SECTION( "cancel preserves unfinished work" ) {
        fp3d_multiplayer::peer_view ui;
        ui.action_sequence = 1;
        CHECK( ui.cancel_request().empty() );
        ui.work_id = "ACT_CRAFT";
        ui.work.emplace();
        CHECK( ui.cancel_request().empty() );
        CHECK( ui.action_sequence == 1 );
        ui.work->can_cancel = true;
        REQUIRE( controls.interact( guest, ui.cancel_request() ) );
        CHECK_FALSE( guest.activity );
        CHECK_FALSE( host.activity );
        REQUIRE_FALSE( here.i_at( tile ).empty() );
        CHECK( here.i_at( tile ).begin()->is_craft() );
        auto &craft = *here.i_at( tile ).begin();
        craft.item_counter = 4200000;
        const auto found = std::find_if( result.details.begin(), result.details.end(),
        []( const auto &row ) { return row.craft; } );
        REQUIRE( found != result.details.end() );
        result.request( found - result.details.begin(), "resume" );
        server.next_request = {};
        fp3d_multiplayer::inventory_snapshot resumed;
        REQUIRE( resumed.read( server.handle( guest, here, result.pending ) ) );
        REQUIRE( guest.activity.id() == activity_id( "ACT_CRAFT" ) );
        CHECK( craft.item_counter == 4200000 );
        CHECK_FALSE( host.activity );
        sim.detach_guest( remote );
    }
    SECTION( "finish" ) {
        sim.set_room_work_clock( true );
        const bool together = GENERATE( false, true );
        avatar helper;
        helper.set_body();
        helper.normalize();
        helper.setID( character_id( 81485 ) );
        helper.setpos( here, tile + point::east );
        helper.recalc_sight_limits();
        const player_id third{ 3 };
        REQUIRE( sim.attach_guest( third, helper, 0 ) );
        const on_out_of_scope leave( [&] { sim.detach_guest( third ); } );
        sim.step( 50ms, {} );
        const assist_target offer{ guest.realtime_entity_id(), sim.work_for( guest ).work };
        if( together ) {
            REQUIRE( offer.work );
            REQUIRE( sim.assist( host, offer ) );
            REQUIRE( sim.assist( helper, offer ) );
            CHECK( sim.work_for( guest ).participants == 3 );
            const auto check_bars = [&] {
                const auto lead = fp3d_hud::room_activity_status( sim, guest, here );
                REQUIRE( lead );
                REQUIRE( lead->progress );
                REQUIRE_FALSE( lead->remaining.empty() );
                CHECK_FALSE( lead->assisting.entity );
                for( const avatar *viewer : { &host, &helper } ) {
                    const auto bar = fp3d_hud::room_activity_status( sim, *viewer, here );
                    REQUIRE( bar );
                    CHECK( bar->assisting.entity == offer.entity );
                    CHECK( bar->assisting.work == offer.work );
                    CHECK( bar->progress == lead->progress );
                    CHECK( bar->remaining == lead->remaining );
                    CHECK( bar->icon == lead->icon );
                    CHECK( bar->can_cancel );
                    CHECK_FALSE( viewer->activity );
                }
            };
            check_bars();
            sim.step( 50ms, {} );
            check_bars();
            fp3d_multiplayer::peer_view helper_ui;
            helper_ui.work = fp3d_hud::room_activity_status( sim, helper, here );
            fp3d_multiplayer::peer_map helper_controls;
            REQUIRE( helper_controls.interact( helper, helper_ui.cancel_request(), nullptr, nullptr, &sim ) );
            CHECK_FALSE( fp3d_hud::room_activity_status( sim, helper, here ) );
            REQUIRE( guest.activity );
            REQUIRE( sim.assist( helper, offer ) );
            check_bars();
            CHECK_FALSE( sim.assist( helper, { host.realtime_entity_id(), offer.work } ) );
        }
        const auto eta = sim.guest_activity_time( remote );
        REQUIRE( eta );
        const auto minimum_left = together ? 1900ms : 1950ms;
        CHECK( *eta >= minimum_left );
        int ticks = 0;
        for( ; ticks < 2000 && guest.activity; ++ticks ) {
            sim.step( 50ms, {} );
        }
        REQUIRE_FALSE( guest.activity );
        CAPTURE( together, ticks, eta->count() );
        CHECK( ticks * 50ms >= minimum_left );
        CHECK_FALSE( fp3d_hud::room_activity_status( sim, host, here ) );
        CHECK_FALSE( fp3d_hud::room_activity_status( sim, helper, here ) );
        CHECK( ticks * 50ms == *eta );
        CHECK_FALSE( sim.work_for( host ).helping );
        CHECK_FALSE( sim.work_for( helper ).helping );
        CHECK_FALSE( sim.assist( host, offer ) );
        CHECK( helper.amount_of( id->result() ) == 0 );
        CHECK( host.amount_of( id->result() ) == 0 );
        int products = guest.amount_of( id->result() );
        for( const auto &it : here.i_at( tile ) ) {
            products += it.typeId() == id->result();
        }
        CHECK( products == 1 );
        CHECK_FALSE( host.activity );
        sim.detach_guest( remote );
    }
}

TEST_CASE( "multiplayer_companions_accept_one_leader_and_recheck_the_displayed_squad",
           "[direct_lobby][mp_orders][mp_npc]" )
{
    using namespace realtime;
    using npc_orders::kind;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    map &area = get_map();
    avatar &host = get_avatar();
    host.setpos( area, tripoint_bub_ms( 59, 65, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 76231 ) );
    guest.name = "Partner";
    guest.recalc_sight_limits();
    guest.setpos( area, tripoint_bub_ms( 71, 65, 0 ) );
    npc &person = spawn_npc( point_bub_ms( 65, 65 ), "test_talker" );
    on_out_of_scope cleanup( []() { clear_npcs(); } );
    person.set_fac( faction_id( "your_followers" ) );
    person.set_attitude( NPCATT_FOLLOW );
    area.build_map_cache( 0, true );
    area.update_visibility_cache( 0 );
    const int id = person.getID().get_value();
    REQUIRE( npc_orders::issue( host, person, kind::guard ) );
    native_player_simulation sim( *g, area, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    REQUIRE_FALSE( person.is_dead_state() );
    REQUIRE( g->find_npc( person.getID() ) == &person );
    REQUIRE( fp3d_multiplayer::guest_sees_tile( guest, person.pos_abs() ) );
    REQUIRE( guest.sees( area, person ) );
    REQUIRE_FALSE( fp3d_journal::capture( guest, area ).people.empty() );
    fp3d_multiplayer::inventory_session server;
    fp3d_multiplayer::inventory_snapshot client;
    REQUIRE( client.read( server.handle( guest, area, "open" ) ) );
    REQUIRE( client.journal.people.size() == 1 );
    REQUIRE( client.journal.people.front().can_follow );
    CHECK_FALSE( client.journal.people.front().can_guard );
    const int moves = guest.get_moves();
    const int cost = guest.get_speed();
    std::chrono::milliseconds elapsed{};
    const auto send = [&]( const std::string &payload ) {
        server.next_request = {};
        fp3d_multiplayer::inventory_snapshot result;
        REQUIRE( result.read( server.handle( guest, area, payload, {}, elapsed ) ) );
        return result;
    };
    SECTION( "a heard NPC line travels only with that listener's visible NPC" ) {
        // Host is six tiles away: volumes 5 and 7 bracket the hearing
        // threshold only when rain and other weather do not attenuate sound.
        restore_on_out_of_scope restore_weather( get_weather().weather_id );
        get_weather().weather_id = WEATHER_CLEAR;
        REQUIRE( get_weather().weather_id->sound_attn == 0 );
        using namespace fp3d_multiplayer;
        sounds::reset_sounds();
        const on_out_of_scope silence( [] { sounds::reset_sounds(); } );
        guest.setpos( area, tripoint_bub_ms( 66, 65, 0 ) );
        const auto speaker = person.realtime_entity_id();
        REQUIRE( speaker );
        guest.recalc_sight_limits();
        REQUIRE( guest.sees( area, person ) );
        const std::string text = "Over here!  这边！";
        npc_speech::emit( person, 5, sounds::sound_t::speech, text, "speaking" );
        sounds::process_realtime_listeners( *g, host );
        CHECK( npc_speech::active().empty() );
        REQUIRE( npc_speech::heard_by( guest, person ) == text );
        CHECK( capture_creatures( host, 1 ).find( text ) == std::string::npos );
        peer_view view;
        const auto frame = creature_frame::capture( guest, 1 );
        REQUIRE( view.apply_creatures( frame.encode( {} ) ) );
        REQUIRE( view.creatures.count( speaker ) == 1 );
        CHECK( view.creatures.at( speaker ).speech == text );
        sounds::forget_listener( guest );
        const auto quiet = creature_frame::capture( guest, 2 );
        REQUIRE( view.apply_creatures( quiet.encode( frame ) ) );
        CHECK( view.creatures.at( speaker ).speech.empty() );
        guest.setpos( area, tripoint_bub_ms( 74, 65, 0 ) );
        npc_speech::emit( person, 7, sounds::sound_t::speech, text, "speaking" );
        sounds::process_realtime_listeners( *g, host );
        CHECK( npc_speech::active().size() == 1 );
        CHECK( npc_speech::heard_by( guest, person ).empty() );
    }
    SECTION( "social chat binds the guest to the NPC and releases both on interruption" ) {
        using namespace std::chrono_literals;
        using fp3d_multiplayer::dialogue_request;
        guest.setpos( area, tripoint_bub_ms( 66, 65, 0 ) );
        guest.recalc_sight_limits();
        sim.set_room_work_clock( true );
        person.chatbin.first_topic = "TALK_FRIEND_CHAT";
        person.chatbin.talk_friend_guard = "TALK_FRIEND_CHAT";
        person.chatbin.talk_friend = "TALK_FRIEND_CHAT";
        const morale_type chat( "morale_chat" );
        const auto mood = host.has_morale( chat );
        const auto before = guest.has_morale( chat );
        const auto rev = send( "open" ).revision;
        const auto rpc = [&]( int step, const std::string &action, int option ) {
            server.next_request = {};
            return server.handle( guest, area, dialogue_request( rev, step, action, option, id ), {}, elapsed );
        };
        const auto start = rpc( 0, "start", -1 );
        INFO( start );
        REQUIRE( start.find( "talk:{" ) == 0 );
        const auto root = json_loader::from_string( start.substr( 5 ) ).get_object();
        root.allow_omitted_members();
        REQUIRE( root.get_array( "lines" ).size() >= 1 );
        CHECK( root.get_array( "lines" ).get_string( 0 ).find( "60" ) != std::string::npos );
        REQUIRE( rpc( 1, "CONFIRM", 0 ) == "talk:end:" + std::to_string( rev ) + ":work" );
        REQUIRE( guest.activity.id() == activity_id( "ACT_SOCIALIZE" ) );
        CHECK( guest.activity.index == id );
        CHECK( npc_orders::speaking( person ) );
        CHECK_FALSE( npc_orders::conversation( &person, host ).accepted() );
        CHECK( guest.has_morale( chat ) > before );
        CHECK( person.has_effect( efftype_id( "asked_to_socialize" ) ) );
        CHECK( host.has_morale( chat ) == mood );
        CHECK_FALSE( host.activity );
        CHECK( sim.guest_activity_time( remote ) == 60s );
        sim.step( 50ms, {} );
        REQUIRE( guest.activity );
        CHECK_FALSE( sim.work_for( guest ).work );
        CHECK( sim.guest_activity_time( remote ) == 59950ms );
        // TIME jobs consume whole work seconds (100 real ms in a room).
        sim.step( 50ms, {} );
        CHECK( sim.guest_activity_time( remote ) == 59900ms );
        const auto bar = fp3d_hud::room_activity_status( sim, guest, area );
        REQUIRE( bar );
        REQUIRE( bar->progress );
        CHECK( *bar->progress > 0.f );
        CHECK( *bar->progress < 0.01f );
        CHECK_FALSE( bar->remaining.empty() );
        CHECK_FALSE( bar->title.empty() );
        CHECK_FALSE( fp3d_hud::room_activity_status( sim, host, area ) );
        person.setpos( area, tripoint_bub_ms( 78, 65, 0 ) );
        sim.step( 50ms, {} );
        CHECK_FALSE( guest.activity );
        CHECK_FALSE( npc_orders::speaking( person ) );
    }
    const auto check_surgical_recovery = [&]( time_duration duration, const std::string &receipt,
    const std::string &settled ) {
        using namespace std::chrono_literals;
        using namespace fp3d_multiplayer;
        const efftype_id sleep( "sleep" );
        const efftype_id anaesthesia( "narcosis" );
        const auto count = guest.num_bionics();
        const auto capacity = guest.get_max_power_level();
        const auto started = calendar::turn;
        const auto check_patient = [&]( const avatar &patient, time_duration left ) {
            REQUIRE( patient.activity.id() == activity_id( "ACT_CBM_SURGERY" ) );
            CHECK( patient.activity.moves_total == to_moves<int>( duration ) );
            REQUIRE( patient.activity.moves_left == to_moves<int>( left ) );
            REQUIRE( patient.get_effect_dur( sleep ) == left );
            REQUIRE( patient.get_effect_dur( anaesthesia ) == left );
            CHECK( patient.num_bionics() == count );
            CHECK( patient.get_max_power_level() == capacity );
            CHECK( patient.get_value( receipt ).str() == settled );
            const auto hud = fp3d_hud::room_activity_status( sim, patient, area );
            REQUIRE( hud );
            CHECK( hud->sleeping );
            CHECK_FALSE( hud->can_cancel );
            REQUIRE( hud->progress );
            const double done = 1.0 - to_turns<double>( left ) / to_turns<double>( duration );
            CHECK( *hud->progress == Approx( done ).margin( 0.001 ) );
            CHECK_FALSE( hud->remaining.empty() );
        };
        check_patient( guest, duration );
        peer_map controls;
        CHECK_FALSE( controls.interact( guest, R"({"sequence":1,"cancel":"sleep"})" ) );
        CHECK_FALSE( controls.interact( guest, R"({"sequence":2,"cancel":"ACT_CBM_SURGERY"})" ) );
        const auto here_before = host.realtime_tile_position();
        const auto there_before = guest.realtime_tile_position();
        player_command move;
        move.sequence = 1;
        move.movement.y = 1;
        sim.step( 50ms, { { player_id{ 1 }, move }, { remote, move } } );
        CHECK( host.realtime_tile_position()[1] > here_before[1] );
        CHECK( guest.realtime_tile_position() == there_before );
        player_command stop;
        stop.sequence = 2;
        sim.step( 50ms, { { player_id{ 1 }, stop }, { remote, stop } } );
        for( int i = 2; i < 25; ++i ) {
            sim.step( 50ms, {} );
        }
        REQUIRE( sim.sleep_rate() == 1 );
        const auto left = duration - ( calendar::turn - started );
        REQUIRE( left < duration );
        check_patient( guest, left );
        const auto remaining = sim.guest_activity_time( remote );
        REQUIRE( remaining );
        CHECK_FALSE( host.activity );
        CHECK_FALSE( host.in_sleep_state() );
        server = {};
        sim.set_guest_active( remote, false );
        const auto saved = sim.guest_work( remote );
        const auto original = get_scenario();
        const on_out_of_scope reset( [original] { set_scenario( original ); } );
        set_scenario( scenario::generic() );
        guest.prof = profession::generic();
        character_record record;
        record.world = fp3d_identity::uuid();
        record.native_id = guest.getID().get_value();
        record.owner = "test:patient";
        record.name = guest.name;
        record.profession = guest.prof->ident().str();
        record.x = guest.pos_abs().x() + 0.5;
        record.y = guest.pos_abs().y() + 0.5;
        record.z = guest.posz();
        const auto dir = PATH_INFO::user_dir_path() / ( "qa-recovery-" + record.world );
        const auto folder = dir.get_unrelative_path();
        REQUIRE( std::filesystem::create_directory( folder ) );
        const on_out_of_scope remove( [&] {
            std::error_code ec;
            std::filesystem::remove_all( folder, ec );
        } );
        std::string scenario_id = get_scenario()->ident().str();
        REQUIRE( store_character( dir, record, &guest, scenario_id, nullptr, nullptr, &saved ) );
        sim.detach_guest( remote );
        for( int i = 0; i < 20; ++i ) {
            sim.step( 50ms, {} );
        }
        avatar rejoined;
        guest_work_checkpoint loaded;
        REQUIRE( restore_guest( dir, record, rejoined, scenario_id, nullptr, &loaded ) );
        const player_id next{ 3 };
        REQUIRE( sim.attach_guest( next, rejoined, 0, false, {}, &loaded ) );
        const on_out_of_scope leave( [&] { sim.detach_guest( next ); } );
        check_patient( rejoined, left );
        CHECK( sim.guest_activity_time( next ) == remaining );
        const auto resumed = calendar::turn;
        auto elapsed = 0ms;
        while( rejoined.activity && elapsed <= *remaining + 100ms ) {
            sim.step( 50ms, {} );
            elapsed += 50ms;
        }
        CHECK( elapsed == *remaining );
        CHECK( calendar::turn - resumed >= left );
        CHECK_FALSE( rejoined.activity );
        CHECK_FALSE( rejoined.in_sleep_state() );
        CHECK_FALSE( rejoined.has_effect( anaesthesia ) );
        CHECK_FALSE( fp3d_hud::room_activity_status( sim, rejoined, area ) );
        CHECK_FALSE( sim.guest_activity_time( next ) );
        const auto awake = rejoined.realtime_tile_position();
        sim.step( 50ms, { { next, move } } );
        CHECK( rejoined.realtime_tile_position()[1] > awake[1] );
        CHECK( rejoined.num_bionics() == count );
        CHECK( rejoined.get_max_power_level() == capacity );
        CHECK( rejoined.get_value( receipt ).str() == settled );
        CHECK_FALSE( host.activity );
        CHECK_FALSE( host.in_sleep_state() );
    };
    SECTION( "warehouse reward follows the guest through a new dialogue session" ) {
        using namespace std::chrono_literals;
        using fp3d_multiplayer::dialogue_request;
        restore_on_out_of_scope restore_calendar( calendar::turn );
        restore_on_out_of_scope restore_vars( get_globals().get_global_values() );
        REQUIRE( person.get_faction() );
        restore_on_out_of_scope restore_trust( person.get_faction()->trusts_u );
        const int trust = person.get_faction()->trusts_u;
        sim.set_room_work_clock( true );
        guest.setpos( area, tripoint_bub_ms( 66, 65, 0 ) );
        guest.recalc_sight_limits();
        person.chatbin.first_topic = person.chatbin.talk_friend_guard =
                                         person.chatbin.talk_friend = "TALK_EXODII_MERCHANT_TalkJob";
        const on_out_of_scope clear( [&] {
            server = {};
            person.chatbin.clear_all();
            guest.reset_all_missions();
            mission::clear_all();
        } );
        const mission_type_id type( "EXODII_MISSION_WAREHOUSE" );
        auto *job = mission::reserve_new( type, character_id() );
        job->assign( guest );
        job->wrap_up();
        REQUIRE( guest.get_value( "mission_completed_u_found_warehouse" ).str() == "yes" );
        const auto receipt = "mp_exodii_warehouse_" + std::to_string( id );
        auto rev = send( "open" ).revision;
        const auto rpc = [&]( int step, int option ) {
            server.next_request = {};
            return server.handle( guest, area, dialogue_request( rev, step, step ? "CONFIRM" : "start",
                                  option, id ), {}, elapsed );
        };
        const auto choose = [&]( const std::string &reply, const std::string &text ) {
            INFO( reply );
            REQUIRE( reply.find( "talk:{" ) == 0 );
            const auto page = json_loader::from_string( reply.substr( 5 ) ).get_object();
            page.allow_omitted_members();
            const auto lines = page.get_array( "lines" );
            for( size_t i = 0; i < lines.size(); ++i ) {
                if( lines.get_string( i ).find( text ) != std::string::npos ) {
                    return static_cast<int>( i );
                }
            }
            FAIL( text );
            return -1;
        };
        const auto reopen = [&] {
            server = {};
            rev = send( "open" ).revision;
            return rpc( 0, -1 );
        };
        enum class reward_type { filter, analysis, scrubber, credit, goodwill };
        const auto choice = GENERATE( reward_type::filter, reward_type::analysis, reward_type::scrubber,
                                      reward_type::credit, reward_type::goodwill );
        CAPTURE( static_cast<int>( choice ) );
        const bool reboot = choice == reward_type::credit || choice == reward_type::analysis;
        guest.set_value( "rebooted_locator", reboot ? 1.0 : 0.0 );
        const auto response = rpc( 1, choose( rpc( 0, -1 ), "found the warehouse" ) );
        REQUIRE( guest.get_value( receipt ).str() == "reported" );
        if( reboot ) {
            rpc( 2, choose( response, "talk payment" ) );
            CHECK( person.get_faction()->trusts_u == trust + 5 );
        } else {
            rpc( 2, choose( response, "Detail the road" ) );
            REQUIRE( guest.activity.id() == activity_id( "ACT_GENERIC_EOC" ) );
            CHECK( sim.guest_activity_time( remote ) == 60s );
            CHECK( person.get_faction()->trusts_u == trust );
            sim.step( 50ms, {} );
            guest.cancel_activity();
            REQUIRE( guest.get_value( receipt ).str() == "reported" );
            const auto retry = reopen();
            rpc( 1, choose( retry, "Detail the road" ) );
            REQUIRE( guest.activity );
            for( int i = 0; i < 1210 && guest.activity; ++i ) {
                sim.step( 50ms, {} );
            }
            CHECK_FALSE( guest.activity );
            CHECK( person.get_faction()->trusts_u == trust + 4 );
        }
        REQUIRE( guest.get_value( receipt ).str() == "pay" );
        const auto reward = reopen();
        if( choice == reward_type::goodwill ) {
            const int before = person.get_faction()->trusts_u;
            const int owed = npc_orders::opinion_for( person, guest ).owed;
            const int offer = choose( reward, "mutually beneficial" );
            rpc( 1, offer );
            REQUIRE( guest.get_value( receipt ).str() == "paid" );
            CHECK( person.get_faction()->trusts_u == before + 4 );
            rpc( 1, offer );
            CHECK( person.get_faction()->trusts_u == before + 4 );
            CHECK( npc_orders::opinion_for( person, guest ).owed == owed );
            CHECK_FALSE( guest.activity );
            CHECK_FALSE( host.maybe_get_value( receipt ) );
            CHECK( reopen().find( "Install Air Filtration" ) == std::string::npos );
            return;
        }
        if( choice == reward_type::credit ) {
            const int before = npc_orders::opinion_for( person, guest ).owed;
            const int local = person.op_of_u.owed;
            const int shop = choose( reward, "store credit" );
            const auto pane = rpc( 1, shop );
            REQUIRE( pane.find( "talk:{" ) == 0 );
            CHECK( guest.get_value( receipt ).str() == "paid" );
            CHECK( npc_orders::opinion_for( person, guest ).owed == before + 150000 );
            server.next_request = {};
            server.handle( guest, area, fp3d_multiplayer::trade_request( rev, 2,
                           static_cast<int>( fp3d_trade::action::cancel ), 0, 0 ), {}, elapsed );
            rpc( 1, shop );
            CHECK( npc_orders::opinion_for( person, guest ).owed == before + 150000 );
            CHECK( person.op_of_u.owed == local );
            CHECK_FALSE( guest.activity );
            return;
        }
        const auto label = choice == reward_type::filter ? "Install Air Filtration" :
                           choice == reward_type::analysis ? "Install Blood Analysis" :
                           "Install Radiation Scrubber";
        const int option = choose( reward, label );
        CHECK_FALSE( guest.activity );
        REQUIRE( rpc( 1, option ) == "talk:end:" + std::to_string( rev ) + ":work" );
        CHECK( guest.get_value( receipt ).str() == "paid" );
        CHECK( guest.activity.id() == activity_id( "ACT_CBM_SURGERY" ) );
        CHECK( guest.has_bionic( bionic_id( "bio_purifier" ) ) == ( choice == reward_type::filter ) );
        CHECK( guest.has_bionic( bionic_id( "bio_blood_anal" ) ) == ( choice == reward_type::analysis ) );
        CHECK( guest.has_bionic( bionic_id( "bio_radscrubber" ) ) == ( choice == reward_type::scrubber ) );
        CHECK_FALSE( host.has_bionic( bionic_id( "bio_purifier" ) ) );
        CHECK_FALSE( host.has_bionic( bionic_id( "bio_blood_anal" ) ) );
        CHECK_FALSE( host.has_bionic( bionic_id( "bio_radscrubber" ) ) );
        CHECK_FALSE( host.maybe_get_value( receipt ) );
        CHECK_FALSE( host.activity );
        rpc( 1, option );
        CHECK( guest.get_value( receipt ).str() == "paid" );
        check_surgical_recovery( 30_minutes, receipt, "paid" );
    }
    SECTION( "a guest chooses whether to proceed after delivering the anesthetic" ) {
        using namespace std::chrono_literals;
        using fp3d_multiplayer::dialogue_request;
        restore_on_out_of_scope restore_calendar( calendar::turn );
        sim.set_room_work_clock( true );
        guest.setpos( area, tripoint_bub_ms( 66, 65, 0 ) );
        guest.recalc_sight_limits();
        const auto topic = [&]( const std::string &name ) {
            person.chatbin.first_topic = name;
            person.chatbin.talk_friend_guard = name;
            person.chatbin.talk_friend = name;
        };
        topic( "TALK_EXODII_MERCHANT_TalkJob" );
        const on_out_of_scope clear( [&] {
            server = {};
            person.chatbin.clear_all();
            guest.reset_all_missions();
            mission::clear_all();
        } );
        const mission_type_id type( "RUBIK_ANUS_FETICK" );
        auto *job = mission::reserve_new( type, character_id() );
        job->assign( guest );
        REQUIRE_FALSE( host.has_mission_id( type ) );
        const itype_id supply( "anesthetic" );
        guest.set_wielded_item( item( supply, calendar::turn, 1000 ) );
        REQUIRE( guest.has_charges( supply, 1000 ) );
        auto rev = send( "open" ).revision;
        const auto rpc = [&]( int step, int option ) {
            server.next_request = {};
            return server.handle( guest, area, dialogue_request( rev, step, step ? "CONFIRM" : "start",
                                  option, id ), {}, elapsed );
        };
        const auto find = [&]( const std::string &reply, const std::string &text ) {
            INFO( reply );
            REQUIRE( reply.find( "talk:{" ) == 0 );
            const auto page = json_loader::from_string( reply.substr( 5 ) ).get_object();
            page.allow_omitted_members();
            const auto lines = page.get_array( "lines" );
            for( size_t i = 0; i < lines.size(); ++i ) {
                if( lines.get_string( i ).find( text ) != std::string::npos ) {
                    return static_cast<int>( i );
                }
            }
            FAIL( text );
            return -1;
        };
        const int deliver = find( rpc( 0, -1 ), "brought the anesthetic" );
        SECTION( "material lost before payment" ) {
            guest.get_wielded_item().remove_item();
            rpc( 1, deliver );
            CHECK( job->in_progress() );
            CHECK_FALSE( guest.activity );
        }
        SECTION( "materials delivered" ) {
            const std::string offer = rpc( 1, deliver );
            const int consent = find( offer, "Install CBM Interface" );
            REQUIRE_FALSE( job->in_progress() );
            CHECK_FALSE( guest.has_charges( supply, 1 ) );
            REQUIRE( guest.get_value( "mission_completed_anusfetick" ).str() == "yes" );
            CHECK_FALSE( guest.activity );
            const trait_id interface_trait( "CBM_Interface" );
            const bionic_id cable( "bio_cable" );
            SECTION( "the patient can still decline" ) {
                rpc( 2, find( offer, "Hold on" ) );
                CHECK_FALSE( guest.activity );
                CHECK_FALSE( guest.has_trait( interface_trait ) );
            }
            SECTION( "the agreement is rechecked" ) {
                guest.remove_value( "mission_completed_anusfetick" );
                rpc( 2, consent );
                CHECK_FALSE( guest.activity );
                CHECK_FALSE( guest.has_bionic( cable ) );
            }
            SECTION( "one surgery for the guest alone" ) {
                REQUIRE( rpc( 2, consent ) == "talk:end:" + std::to_string( rev ) + ":work" );
                REQUIRE( guest.activity.id() == activity_id( "ACT_CBM_SURGERY" ) );
                REQUIRE( guest.has_bionic( cable ) );
                REQUIRE( guest.has_trait( interface_trait ) );
                CHECK( guest.has_effect( efftype_id( "narcosis" ) ) );
                const auto power = guest.get_max_power_level();
                rpc( 2, consent );
                CHECK( guest.get_max_power_level() == power );
                CHECK_FALSE( host.has_bionic( cable ) );
                CHECK_FALSE( host.has_trait( interface_trait ) );
                CHECK_FALSE( host.activity );
                check_surgical_recovery( 2_hours, "mission_completed_anusfetick", "yes" );
            }
        }
    }
    SECTION( "a paid performance is timed only for its listener" ) {
        using namespace std::chrono_literals;
        using fp3d_multiplayer::dialogue_request;
        restore_on_out_of_scope restore_calendar( calendar::turn );
        sim.set_room_work_clock( true );
        guest.setpos( area, tripoint_bub_ms( 66, 65, 0 ) );
        guest.recalc_sight_limits();
        const auto topic = [&]( const std::string &name ) {
            person.chatbin.first_topic = name;
            person.chatbin.talk_friend_guard = name;
            person.chatbin.talk_friend = name;
        };
        topic( "TALK_GODCO_Sonia" );
        person.set_value( "mission_completed_sonia_guitar_fixed", "yes" );
        const itype_id instrument( "acoustic_guitar" );
        person.set_wielded_item( item( instrument ) );
        REQUIRE( person.has_amount( instrument, 1 ) );
        const itype_id currency( "icon" );
        const auto revenue = person.amount_of( currency );
        const morale_type mood( "morale_feeling_good" );
        const int previous = host.has_morale( mood );
        guest.set_wielded_item( item( currency ) );
        auto rev = send( "open" ).revision;
        const auto rpc = [&]( int step, int option ) {
            server.next_request = {};
            return server.handle( guest, area, dialogue_request( rev, step, step ? "CONFIRM" : "start",
                                  option, id ), {}, elapsed );
        };
        const auto find = [&]( const std::string &reply, const std::string &text ) {
            INFO( reply );
            REQUIRE( reply.find( "talk:{" ) == 0 );
            const auto page = json_loader::from_string( reply.substr( 5 ) ).get_object();
            page.allow_omitted_members();
            const auto lines = page.get_array( "lines" );
            for( size_t i = 0; i < lines.size(); ++i ) {
                if( lines.get_string( i ).find( text ) != std::string::npos ) {
                    return static_cast<int>( i );
                }
            }
            FAIL( text );
            return -1;
        };
        const int meet = find( rpc( 0, -1 ), "Nice to meet you" );
        const int song = find( rpc( 1, meet ), "play something" );
        const int pay = find( rpc( 2, song ), "24 real seconds" );
        SECTION( "instrument no longer available" ) {
            person.get_wielded_item().remove_item();
            rpc( 3, pay );
            CHECK_FALSE( guest.activity );
            CHECK( guest.amount_of( currency ) == 1 );
            CHECK( person.amount_of( currency ) == revenue );
        }
        SECTION( "currency removed during conversation" ) {
            guest.get_wielded_item().remove_item();
            rpc( 3, pay );
            CHECK_FALSE( guest.activity );
            CHECK( person.amount_of( currency ) == revenue );
        }
        SECTION( "one paid performance, no repeated reward or keyboard skip" ) {
            REQUIRE( rpc( 3, pay ) == "talk:end:" + std::to_string( rev ) + ":work" );
            REQUIRE( guest.activity.id() == activity_id( "ACT_GENERIC_EOC" ) );
            const auto job = sim.work_for( guest );
            REQUIRE( job.listening );
            const auto hud = fp3d_hud::room_activity_status( sim, guest, area );
            REQUIRE( hud );
            CHECK( hud->icon == "acoustic_guitar" );
            CHECK( fp3d_multiplayer::working_name( "G", job ) == "G  [" + hud->title + "]" );
            CHECK_FALSE( sim.work_for( host ).listening );
            CHECK( sim.guest_activity_time( remote ) == 24s );
            CHECK_FALSE( can_cancel_activity_by_input( guest.activity ) );
            CHECK( npc_orders::speaking( person ) );
            rpc( 3, pay );
            CHECK( guest.amount_of( currency ) == 0 );
            CHECK( person.amount_of( currency ) == revenue + 1 );
            CHECK( guest.has_morale( mood ) > 0 );
            CHECK( host.has_morale( mood ) == previous );
            for( int i = 0; i < 479; ++i ) {
                sim.step( 50ms, {} );
            }
            REQUIRE( guest.activity );
            CHECK( sim.guest_activity_time( remote ) == 50ms );
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
            CHECK_FALSE( npc_orders::speaking( person ) );
            CHECK( person.amount_of( currency ) == revenue + 1 );
        }
    }
    SECTION( "the artisan measures the paying guest and keeps a personal order" ) {
        using namespace std::chrono_literals;
        using fp3d_multiplayer::dialogue_request;
        restore_on_out_of_scope restore_calendar( calendar::turn );
        sim.set_room_work_clock( true );
        guest.setpos( area, tripoint_bub_ms( 66, 65, 0 ) );
        guest.recalc_sight_limits();
        const auto topic = [&]( const std::string &name ) {
            person.chatbin.first_topic = name;
            person.chatbin.talk_friend_guard = name;
            person.chatbin.talk_friend = name;
        };
        topic( "TALK_BLACKSMITH_SERVICES" );
        guest.set_value( "dialogue_artisans_gunsmith_mentioned_quest", "yes" );
        const itype_id currency( "FMCNote" );
        const auto balance = host.amount_of( currency );
        const auto revenue = person.amount_of( currency );
        REQUIRE( guest.wear_item( item( itype_id( "backpack" ) ), false ) );
        for( int i = 0; i < 350; ++i ) {
            guest.i_add( item( currency ) );
        }
        REQUIRE( guest.amount_of( currency ) == 350 );
        auto rev = send( "open" ).revision;
        const auto rpc = [&]( int step, int option ) {
            server.next_request = {};
            return server.handle( guest, area, dialogue_request( rev, step, step ? "CONFIRM" : "start",
                                  option, id ), {}, elapsed );
        };
        const auto find = [&]( const std::string &reply, const std::string &text ) {
            INFO( reply );
            REQUIRE( reply.find( "talk:{" ) == 0 );
            const auto page = json_loader::from_string( reply.substr( 5 ) ).get_object();
            page.allow_omitted_members();
            const auto lines = page.get_array( "lines" );
            for( size_t i = 0; i < lines.size(); ++i ) {
                if( lines.get_string( i ).find( text ) != std::string::npos ) {
                    return static_cast<int>( i );
                }
            }
            FAIL( text );
            return -1;
        };
        const int service = find( rpc( 0, -1 ), "suit of armor" );
        CHECK( guest.get_value( "u_met_isolated_road_cody" ).str() == "yes" );
        const int size = find( rpc( 1, service ), "350" );
        const int grade = find( rpc( 2, size ), "3 weeks" );
        const int pay = find( rpc( 3, grade ), "60 real seconds" );
        SECTION( "withdrawn notes" ) {
            guest.use_amount( currency, 1 );
            rpc( 4, pay );
            CHECK_FALSE( guest.activity );
            CHECK( guest.amount_of( currency ) == 349 );
            CHECK( person.amount_of( currency ) == revenue );
            CHECK_FALSE( guest.maybe_get_value( "dialogue_artisans_blacksmith_crafting" ) );
        }
        SECTION( "payment, interruption and collection" ) {
            REQUIRE( rpc( 4, pay ) == "talk:end:" + std::to_string( rev ) + ":work" );
            REQUIRE( guest.activity.id() == activity_id( "ACT_MEASURE" ) );
            CHECK( guest.activity.index == id );
            CHECK( npc_orders::speaking( person ) );
            CHECK( guest.amount_of( currency ) == 0 );
            CHECK( guest.get_value( "dialogue_artisans_u_current_project" ).str() == "armor" );
            CHECK( sim.guest_activity_time( remote ) == 60s );
            rpc( 4, pay );
            CHECK( person.amount_of( currency ) == revenue + 350 );
            sim.step( 50ms, {} );
            REQUIRE( guest.activity );
            CHECK( sim.guest_activity_time( remote ) == 59950ms );
            CHECK( fp3d_hud::room_activity_status( sim, guest, area ) );
            const auto original = person.pos_bub( area );
            person.setpos( area, tripoint_bub_ms( 78, 65, 0 ) );
            sim.step( 50ms, {} );
            REQUIRE_FALSE( guest.activity );
            CHECK_FALSE( npc_orders::speaking( person ) );
            person.setpos( area, original );
            elapsed += 2s;
            calendar::turn += 22_days;
            rev = send( "open" ).revision;
            const int collect = find( rpc( 0, -1 ), "my armor" );
            const int accept = find( rpc( 1, collect ), "Thanks" );
            rpc( 2, accept );
            rpc( 2, accept );
            CHECK( guest.get_value( "dialogue_artisans_blacksmith_crafting" ).str() == "no" );
            const itype_id suit( "hc_chainmail_suit" );
            const auto pile = area.i_at( guest.pos_bub( area ) );
            const int floor = std::count_if( pile.begin(), pile.end(), [&]( const item &it ) {
                return it.typeId() == suit;
            } );
            CHECK( guest.amount_of( suit ) + floor == 1 );
            CHECK( host.amount_of( suit ) == 0 );
        }
        CHECK_FALSE( host.activity );
        CHECK_FALSE( host.maybe_get_value( "dialogue_artisans_blacksmith_crafting" ) );
        CHECK( host.amount_of( currency ) == balance );
    }
    SECTION( "barbers take payment only after the guest selects a style" ) {
        using namespace std::chrono_literals;
        using fp3d_multiplayer::dialogue_request;
        sim.set_room_work_clock( true );
        guest.setpos( area, tripoint_bub_ms( 66, 65, 0 ) );
        guest.recalc_sight_limits();
        const bool ranch = GENERATE( true, false );
        const bool beard = GENERATE( true, false );
        const int price = beard ? 3 : 6;
        CAPTURE( ranch, beard );
        if( !ranch ) {
            guest.set_mutation( trait_id( beard ? "natural_beard_growth" : "natural_hair_growth" ) );
            guest.set_mutation( trait_id( beard ? "FACIAL_HAIR_HORSESHOE" : "hair_long" ) );
        }
        person.chatbin.first_topic = ranch ? "TALK_RANCH_BARBER" : "TALK_REFUGEE_Vanessa_Haircut";
        person.chatbin.talk_friend_guard = person.chatbin.first_topic;
        person.chatbin.talk_friend = person.chatbin.first_topic;
        const itype_id currency( "FMCNote" );
        const auto balance = host.amount_of( currency );
        const auto host_traits = host.get_mutations_variants();
        const auto before = guest.get_mutations_variants();
        REQUIRE( guest.wear_item( item( itype_id( "backpack" ) ), false ) );
        for( int i = 0; i < price; ++i ) {
            guest.i_add( item( currency ) );
        }
        const auto rev = send( "open" ).revision;
        const auto rpc = [&]( int step, const std::string &action, int option ) {
            server.next_request = {};
            return server.handle( guest, area, dialogue_request( rev, step, action, option, id ), {}, elapsed );
        };
        const auto start = rpc( 0, "start", -1 );
        INFO( start );
        REQUIRE( start.find( "talk:{" ) == 0 );
        const auto root = json_loader::from_string( start.substr( 5 ) ).get_object();
        root.allow_omitted_members();
        const auto rows = root.get_array( "lines" );
        int cut = -1;
        for( size_t i = 0; i < rows.size(); ++i ) {
            if( rows.get_string( i ).find( beard ? "30" : "120" ) != std::string::npos ) {
                cut = static_cast<int>( i );
            }
        }
        REQUIRE( cut >= 0 );
        const auto page = rpc( 1, "CONFIRM", cut );
        INFO( page );
        REQUIRE( page.find( "talk:{" ) == 0 );
        const auto styles = json_loader::from_string( page.substr( 5 ) ).get_object();
        styles.allow_omitted_members();
        REQUIRE( styles.get_array( "lines" ).size() > 1 );
        CHECK( guest.amount_of( currency ) == price );
        CHECK_FALSE( guest.activity );
        SECTION( "cancel" ) {
            rpc( 2, "CONFIRM", 0 );
            CHECK( guest.amount_of( currency ) == price );
            CHECK_FALSE( guest.activity );
            CHECK( guest.get_mutations_variants() == before );
        }
        SECTION( "now short by one note" ) {
            guest.use_amount( currency, 1 );
            rpc( 2, "CONFIRM", 1 );
            CHECK( guest.amount_of( currency ) == price - 1 );
            CHECK_FALSE( guest.activity );
            CHECK( guest.get_mutations_variants() == before );
        }
        SECTION( "barber becomes unavailable during selection" ) {
            person.add_effect( efftype_id( "currently_busy" ), 1_minutes );
            rpc( 2, "CONFIRM", 1 );
            CHECK( guest.amount_of( currency ) == price );
            CHECK_FALSE( guest.activity );
            CHECK( guest.get_mutations_variants() == before );
        }
        SECTION( "confirm exactly once" ) {
            REQUIRE( rpc( 2, "CONFIRM", 1 ) == "talk:end:" + std::to_string( rev ) + ":work" );
            REQUIRE( guest.activity.id() == activity_id( "ACT_WAIT_NPC" ) );
            CHECK( sim.guest_activity_time( remote ) == ( beard ? 30s : 120s ) );
            CHECK( guest.amount_of( currency ) == 0 );
            if( ranch ) {
                const auto choices = mutations_var_in_type( beard ? "facial_hair" : "hair_style" );
                REQUIRE_FALSE( choices.empty() );
                CHECK( guest.has_trait_variant( choices.front() ) );
            } else {
                CHECK( guest.get_mutations_variants() != before );
            }
            rpc( 2, "CONFIRM", 1 );
            CHECK( guest.amount_of( currency ) == 0 );
        }
        CHECK_FALSE( host.activity );
        CHECK( host.get_mutations_variants() == host_traits );
        CHECK( host.amount_of( currency ) == balance );
    }
    SECTION( "Vanessa redeems a guest's own completed mission only on style confirmation" ) {
        using namespace std::chrono_literals;
        using fp3d_multiplayer::dialogue_request;
        sim.set_room_work_clock( true );
        guest.setpos( area, tripoint_bub_ms( 66, 65, 0 ) );
        guest.recalc_sight_limits();
        guest.set_mutation( trait_id( "natural_hair_growth" ) );
        guest.set_mutation( trait_id( "hair_long" ) );
        const auto before = guest.get_mutations_variants();
        const auto host_before = host.get_mutations_variants();
        const itype_id currency( "FMCNote" );
        const auto balance = host.amount_of( currency );
        REQUIRE( guest.amount_of( currency ) == 0 );
        person.chatbin.first_topic = person.chatbin.talk_friend_guard =
                                         person.chatbin.talk_friend = "TALK_REFUGEE_Vanessa_1";
        const std::string met = "general_meeting_u_met_Vanessa_Toby";
        const auto host_met = host.get_value( met ).str();
        const on_out_of_scope clear( [&] {
            server = {};
            person.chatbin.clear_all();
            guest.reset_all_missions();
            mission::clear_all();
        } );
        auto *job = mission::reserve_new( mission_type_id( "MISSION_REFUGEE_Vanessa_1" ), person.getID() );
        job->assign( guest );
        item kit( itype_id( "survivor_hairtrimmer" ) );
        REQUIRE( guest.wield( kit ) );
        REQUIRE( job->is_complete( person.getID() ) );
        job->wrap_up();
        REQUIRE_FALSE( guest.has_amount( kit.typeId(), 1 ) );
        const std::string debt = "mission_services_owed_haircut_1";
        REQUIRE( person.get_value( debt ).str() == "yes" );
        REQUIRE( guest.get_value( "mission_flag_Vanessa_Mission1" ).str() == "yes" );
        auto rev = send( "open" ).revision;
        const auto rpc = [&]( int step, int option ) {
            server.next_request = {};
            return server.handle( guest, area, dialogue_request( rev, step, step ? "CONFIRM" : "start",
                                  option, id ), {}, elapsed );
        };
        const auto find_option = []( const std::string &reply, const std::string &text ) {
            INFO( reply );
            REQUIRE( reply.find( "talk:{" ) == 0 );
            const auto page = json_loader::from_string( reply.substr( 5 ) ).get_object();
            page.allow_omitted_members();
            const auto lines = page.get_array( "lines" );
            for( size_t i = 0; i < lines.size(); ++i ) {
                if( lines.get_string( i ).find( text ) != std::string::npos ) {
                    return static_cast<int>( i );
                }
            }
            return -1;
        };
        const int greet = find_option( rpc( 0, -1 ), "nice to meet" );
        REQUIRE( greet >= 0 );
        CHECK( guest.get_value( met ).str() == "yes" );
        CHECK( host.get_value( met ).str() == host_met );
        CHECK( person.chatbin.first_topic == "TALK_REFUGEE_Vanessa_1" );
        const int scissors = find_option( rpc( 1, greet ), "scissors" );
        REQUIRE( scissors >= 0 );
        SECTION( "NPC flag alone cannot authorize a different player" ) {
            job->set_assigned_player_id( host.getID() );
            CHECK( find_option( rpc( 2, scissors ), "free haircut" ) == -1 );
            CHECK( person.get_value( debt ).str() == "yes" );
            CHECK_FALSE( guest.activity );
        }
        SECTION( "the guest owns the reward" ) {
            const auto offers = rpc( 2, scissors );
            const int free_cut = find_option( offers, "free haircut" );
            REQUIRE( free_cut >= 0 );
            CHECK( find_option( offers, "120" ) == free_cut );
            const auto styles = rpc( 3, free_cut );
            INFO( styles );
            REQUIRE( styles.find( "talk:{" ) == 0 );
            CHECK( styles.find( "use your free haircut" ) != std::string::npos );
            CHECK( find_option( styles, "keep your free haircut" ) == 0 );
            CHECK( person.get_value( debt ).str() == "yes" );
            CHECK_FALSE( guest.activity );
            SECTION( "cancel preserves the reward" ) {
                rpc( 4, 0 );
                CHECK( person.get_value( debt ).str() == "yes" );
                server = {};
                rev = send( "open" ).revision;
                const int back = find_option( rpc( 0, -1 ), "What's up" );
                REQUIRE( back >= 0 );
                const int again = find_option( rpc( 1, back ), "scissors" );
                REQUIRE( again >= 0 );
                CHECK( find_option( rpc( 2, again ), "free haircut" ) >= 0 );
                CHECK_FALSE( guest.activity );
                CHECK( guest.get_mutations_variants() == before );
            }
            SECTION( "assignment changed with the style picker open" ) {
                job->set_assigned_player_id( host.getID() );
                rpc( 4, 1 );
                CHECK( person.get_value( debt ).str() == "yes" );
                CHECK_FALSE( guest.activity );
                CHECK( guest.get_mutations_variants() == before );
            }
            SECTION( "reward already consumed" ) {
                person.set_value( debt, "no" );
                rpc( 4, 1 );
                CHECK_FALSE( guest.activity );
                CHECK( guest.get_mutations_variants() == before );
            }
            SECTION( "confirm without notes and replay the request" ) {
                REQUIRE( rpc( 4, 1 ) == "talk:end:" + std::to_string( rev ) + ":work" );
                REQUIRE( guest.activity.id() == activity_id( "ACT_WAIT_NPC" ) );
                CHECK( sim.guest_activity_time( remote ) == 120s );
                CHECK( person.get_value( debt ).str() == "no" );
                const auto after = guest.get_mutations_variants();
                CHECK( after != before );
                rpc( 4, 1 );
                CHECK( guest.get_mutations_variants() == after );
                CHECK( person.get_value( debt ).str() == "no" );
            }
        }
        CHECK( guest.amount_of( currency ) == 0 );
        CHECK_FALSE( host.activity );
        CHECK( host.amount_of( currency ) == balance );
        CHECK( host.get_mutations_variants() == host_before );
    }
    SECTION( "group care confirms the payer's followers before spending any notes" ) {
        using namespace std::chrono_literals;
        using fp3d_multiplayer::dialogue_request;
        sim.set_room_work_clock( true );
        guest.setpos( area, tripoint_bub_ms( 66, 65, 0 ) );
        guest.recalc_sight_limits();
        person.chatbin.first_topic = "TALK_RANCH_NURSE_AID";
        person.chatbin.talk_friend_guard = person.chatbin.first_topic;
        person.chatbin.talk_friend = person.chatbin.first_topic;
        auto &mine = spawn_npc( point_bub_ms( 67, 65 ), "test_talker" );
        auto &theirs = spawn_npc( point_bub_ms( 66, 66 ), "test_talker" );
        const bodypart_id arm( "arm_l" );
        guest.set_part_hp_cur( arm, 7 );
        const auto host_hp = host.get_part_hp_cur( arm );
        for( npc *ally : { &mine, &theirs } ) {
            ally->set_fac( faction_id( "your_followers" ) );
            ally->set_attitude( NPCATT_FOLLOW );
            ally->set_part_hp_cur( arm, 7 );
        }
        mine.set_value( "mp_follow_player", static_cast<double>( guest.getID().get_value() ) );
        REQUIRE( npc_orders::leader( mine ) == &guest );
        REQUIRE( npc_orders::leader( theirs ) == &host );
        const itype_id currency( "FMCNote" );
        REQUIRE( guest.wear_item( item( itype_id( "backpack" ) ), false ) );
        for( int i = 0; i < 100; ++i ) {
            guest.i_add( item( currency ) );
        }
        REQUIRE( guest.amount_of( currency ) == 100 );
        const auto rev = send( "open" ).revision;
        const auto rpc = [&]( int step, const std::string &action, int option ) {
            server.next_request = {};
            return server.handle( guest, area, dialogue_request( rev, step, action, option, id ), {}, elapsed );
        };
        const auto start = rpc( 0, "start", -1 );
        INFO( start );
        REQUIRE( start.find( "talk:{" ) == 0 );
        const auto root = json_loader::from_string( start.substr( 5 ) ).get_object();
        root.allow_omitted_members();
        REQUIRE( root.get_array( "lines" ).size() >= 3 );
        const auto group = root.get_array( "lines" ).get_string( 1 );
        CHECK( group.find( "180" ) != std::string::npos );
        CHECK( group.find( mine.get_name() ) != std::string::npos );
        SECTION( "companion leaves" ) {
            mine.remove_value( "mp_follow_player" );
            rpc( 1, "CONFIRM", 1 );
            CHECK_FALSE( guest.activity );
            CHECK( guest.amount_of( currency ) == 100 );
            CHECK( guest.get_part_hp_cur( arm ) == 7 );
            CHECK( mine.get_part_hp_cur( arm ) == 7 );
        }
        SECTION( "the group shares one wait" ) {
            REQUIRE( rpc( 1, "CONFIRM", 1 ) == "talk:end:" + std::to_string( rev ) + ":work" );
            REQUIRE( guest.activity.id() == activity_id( "ACT_WAIT_NPC" ) );
            CHECK( guest.activity.index == id );
            CHECK( guest.amount_of( currency ) == 0 );
            CHECK( sim.guest_activity_time( remote ) == 180s );
            CHECK( guest.get_part_hp_cur( arm ) > 7 );
            CHECK( mine.get_part_hp_cur( arm ) > 7 );
        }
        CHECK( theirs.get_part_hp_cur( arm ) == 7 );
        CHECK( host.get_part_hp_cur( arm ) == host_hp );
        CHECK_FALSE( host.activity );
    }
    SECTION( "the nurse charges and treats the guest once and only while the offer is current" ) {
        using namespace std::chrono_literals;
        using fp3d_multiplayer::dialogue_request;
        sim.set_room_work_clock( true );
        guest.setpos( area, tripoint_bub_ms( 66, 65, 0 ) );
        guest.recalc_sight_limits();
        person.chatbin.first_topic = "TALK_RANCH_NURSE_AID";
        person.chatbin.talk_friend_guard = person.chatbin.first_topic;
        person.chatbin.talk_friend = person.chatbin.first_topic;
        const bodypart_id arm( "arm_l" );
        guest.set_part_hp_cur( arm, 7 );
        const auto host_hp = host.get_part_hp_cur( arm );
        const itype_id currency( "FMCNote" );
        const auto balance = host.amount_of( currency );
        REQUIRE( guest.wear_item( item( itype_id( "backpack" ) ), false ) );
        for( int i = 0; i < 40; ++i ) {
            guest.i_add( item( currency ) );
        }
        REQUIRE( guest.amount_of( currency ) == 40 );
        const auto rev = send( "open" ).revision;
        const auto rpc = [&]( int step, const std::string &action, int option ) {
            server.next_request = {};
            return server.handle( guest, area, dialogue_request( rev, step, action, option, id ), {}, elapsed );
        };
        const auto start = rpc( 0, "start", -1 );
        INFO( start );
        REQUIRE( start.find( "talk:{" ) == 0 );
        const auto root = json_loader::from_string( start.substr( 5 ) ).get_object();
        root.allow_omitted_members();
        REQUIRE( root.get_array( "lines" ).size() >= 2 );
        CHECK( root.get_array( "lines" ).get_string( 0 ).find( "90" ) != std::string::npos );
        SECTION( "spent one note since opening" ) {
            guest.use_amount( currency, 1 );
            rpc( 1, "CONFIRM", 0 );
            CHECK_FALSE( guest.activity );
            CHECK( guest.get_part_hp_cur( arm ) == 7 );
            CHECK( guest.amount_of( currency ) == 39 );
        }
        SECTION( "confirmed once" ) {
            REQUIRE( rpc( 1, "CONFIRM", 0 ) == "talk:end:" + std::to_string( rev ) + ":work" );
            REQUIRE( guest.activity.id() == activity_id( "ACT_WAIT_NPC" ) );
            CHECK( guest.activity.index == id );
            CHECK( guest.amount_of( currency ) == 0 );
            const int hp = guest.get_part_hp_cur( arm );
            CHECK( hp > 7 );
            rpc( 1, "CONFIRM", 0 );
            CHECK( guest.get_part_hp_cur( arm ) == hp );
            CHECK( sim.guest_activity_time( remote ) == 90s );
            rpc( 2, "QUIT", -1 );
            CHECK( npc_orders::speaking( person ) );
            sim.step( 50ms, {} );
            CHECK( sim.guest_activity_time( remote ) == 89950ms );
            // TIME jobs consume whole work seconds (100 real ms in a room).
            sim.step( 50ms, {} );
            CHECK( sim.guest_activity_time( remote ) == 89900ms );
            const auto bar = fp3d_hud::room_activity_status( sim, guest, area );
            REQUIRE( bar );
            REQUIRE( bar->progress );
            CHECK( *bar->progress > 0.f );
            CHECK( *bar->progress < 0.01f );
            CHECK_FALSE( bar->remaining.empty() );
            CHECK_FALSE( bar->title.empty() );
            CHECK_FALSE( fp3d_hud::room_activity_status( sim, host, area ) );
            guest.cancel_activity();
            CHECK_FALSE( npc_orders::speaking( person ) );
        }
        CHECK_FALSE( host.activity );
        CHECK( host.get_part_hp_cur( arm ) == host_hp );
        CHECK( host.amount_of( currency ) == balance );
    }
    SECTION( "a guest talks through native topics without taking over the host" ) {
        using fp3d_multiplayer::dialogue_request;
        // The test_talker template overrides the guard topic with a response-only
        // fixture that has no dynamic line. Exercise the game's actual guard dialogue.
        person.chatbin.first_topic = "TALK_FRIEND_GUARD";
        person.chatbin.talk_friend_guard = "TALK_FRIEND_GUARD";
        person.chatbin.talk_friend = "TALK_FRIEND";
        person.op_of_u.trust = 60;
        const auto rpc = [&]( std::uint64_t rev, std::uint64_t step, const std::string &action,
                              int option = -1 ) {
            server.next_request = {};
            return server.handle( guest, area, dialogue_request( rev, step, action, option, id ), {}, elapsed );
        };
        CHECK_FALSE( client.journal.people.front().can_talk );
        CHECK( rpc( client.revision, 0, "start" ).find( "talk:end:" ) == 0 );
        CHECK_FALSE( npc_orders::speaking( person ) );
        guest.setpos( area, tripoint_bub_ms( 66, 65, 0 ) );
        auto page = send( "open" );
        REQUIRE( page.journal.people.front().can_talk );
        const auto rev = page.revision;
        const auto first = rpc( rev, 0, "start" );
        INFO( first );
        REQUIRE( first.find( "talk:{" ) == 0 );
        const auto root = json_loader::from_string( first.substr( 5 ) ).get_object();
        root.allow_omitted_members();
        REQUIRE( root.get_int( "step" ) == 1 );
        CHECK( root.get_array( "lines" ).size() == 2 );
        REQUIRE( npc_orders::speaking( person ) );
        CHECK_FALSE( npc_orders::conversation( &person, host ).accepted() );
        CHECK_FALSE( npc_orders::issue( host, person, kind::follow ) );
        CHECK( person.op_of_u.trust == 60 );
        CHECK( rpc( rev, 1, "keep" ).empty() );
        CHECK( server.check_talk( guest, area ).empty() );
        SECTION( "view attitude and reject replay" ) {
            const auto inspected = rpc( rev, 1, "CHECK_OPINION" );
            REQUIRE( inspected.find( "talk:{" ) == 0 );
            const auto obj = json_loader::from_string( inspected.substr( 5 ) ).get_object();
            obj.allow_omitted_members();
            CHECK( obj.get_int( "step" ) == 2 );
            CHECK( obj.get_string( "history" ).find( npc_orders::opinion_text(
                       npc_orders::opinion_for( person, guest ) ) ) != std::string::npos );
            CHECK( rpc( rev, 1, "CONFIRM", 1 ) == inspected );
            CHECK( person.op_of_u.trust == 60 );
            CHECK( rpc( rev, 2, "QUIT" ).find( "talk:end:" ) == 0 );
            CHECK( rpc( rev, 0, "start" ).empty() );
        }
        SECTION( "native reply ends conversation" ) {
            CHECK( rpc( rev, 1, "CONFIRM", 1 ).find( "talk:end:" ) == 0 );
        }
        SECTION( "native topic changes" ) {
            const auto answer = rpc( rev, 1, "CONFIRM", 0 );
            INFO( answer );
            REQUIRE( answer.find( "talk:{" ) == 0 );
            const auto obj = json_loader::from_string( answer.substr( 5 ) ).get_object();
            obj.allow_omitted_members();
            CHECK( obj.get_int( "step" ) == 2 );
            CHECK( rpc( rev, 2, "QUIT" ).find( "talk:end:" ) == 0 );
        }
        SECTION( "moving away interrupts" ) {
            guest.setpos( area, tripoint_bub_ms( 71, 65, 0 ) );
            CHECK_FALSE( server.check_talk( guest, area ).empty() );
        }
        SECTION( "taking damage interrupts" ) {
            guest.set_part_hp_cur( bodypart_id( "arm_l" ), 1 );
            CHECK_FALSE( server.check_talk( guest, area ).empty() );
        }
        SECTION( "disconnect releases NPC" ) {
            server = {};
        }
        CHECK_FALSE( npc_orders::speaking( person ) );
        CHECK( person.op_of_u.trust == 60 );
    }
    SECTION( "camp assignments update without permitting a stale follow command" ) {
        client.order( id, kind::follow );
        const auto stale = client.pending;
        person.assigned_camp = person.pos_abs_omt();
        mission_id job;
        job.id = Camp_Collect_Firewood;
        person.set_companion_mission( *person.assigned_camp, "FACTION_CAMP", job );
        person.companion_mission_time_ret = calendar::turn + 2_hours;
        const auto due = to_string( person.companion_mission_time_ret );
        CHECK_FALSE( npc_orders::can_issue( host, person, kind::follow ) );
        CHECK_FALSE( npc_orders::can_issue( guest, person, kind::follow ) );
        auto page = send( stale );
        REQUIRE( page.journal.people.size() == 1 );
        const auto &worker = page.journal.people.front();
        CHECK( worker.at_camp );
        CHECK( worker.on_assignment );
        CHECK_FALSE( worker.can_follow );
        CHECK_FALSE( person.is_following() );
        CHECK( guest.get_moves() == moves );
        CHECK( worker.work.find( due ) != std::string::npos );
        CHECK( worker.work.find( trim( action_of( job.id ) ) ) != std::string::npos );
        person.companion_mission_time_ret = calendar::turn - 1_seconds;
        server.next_people = {};
        REQUIRE( page.read_people( server.handle( guest, area, "people" ) ) );
        REQUIRE( page.journal.people.size() == 1 );
        CHECK( page.journal.people.front().work.find( due ) == std::string::npos );
        CHECK_FALSE( page.journal.people.front().can_follow );
        person.assigned_camp.reset();
        person.reset_companion_mission();
        server.next_people = {};
        REQUIRE( page.read_people( server.handle( guest, area, "people" ) ) );
        REQUIRE( page.journal.people.size() == 1 );
        CHECK_FALSE( page.journal.people.front().on_assignment );
        CHECK( page.journal.people.front().can_follow );
    }
    const auto lesson_option = []( const std::string &reply, const std::string &label ) {
        INFO( reply );
        REQUIRE( reply.find( "talk:{" ) == 0 );
        const auto page = json_loader::from_string( reply.substr( 5 ) ).get_object();
        page.allow_omitted_members();
        const auto options = page.get_array( "lines" );
        for( size_t i = 0; i < options.size(); ++i ) {
            if( options.get_string( i ).find( label ) != std::string::npos ) {
                return static_cast<int>( i );
            }
        }
        return -1;
    };
    SECTION( "non-allied teacher only spends confirmed guest credit" ) {
        using namespace fp3d_multiplayer;
        guest.setpos( area, tripoint_bub_ms( 66, 65, 0 ) );
        guest.recalc_sight_limits();
        person.set_fac( faction_id( "no_faction" ) );
        person.set_attitude( NPCATT_NULL );
        person.chatbin.first_topic = "TALK_TRAIN";
        person.chatbin.talk_friend = "TALK_TRAIN";
        person.chatbin.talk_friend_guard = "TALK_TRAIN";
        person.chatbin.missions.clear();
        person.chatbin.missions_assigned.clear();
        const skill_id skill( "cooking" );
        person.set_skill_level( skill, 5 );
        person.set_knowledge_level( skill, 5 );
        guest.get_skill_level_object( skill ) = SkillLevel();
        const std::string course = GENERATE( "skill", "spell", "style" );
        CAPTURE( course );
        const bool magic = course == "spell";
        const bool style = course == "style";
        const spell_id spell( "test_eoc_spell" );
        const matype_id art( "style_karate" );
        std::string subject = skill->name();
        if( magic ) {
            person.magic->learn_spell( spell, person, true );
            REQUIRE( person.magic->knows_spell( spell ) );
            subject = spell->name.translated();
        } else if( style ) {
            person.martial_arts_data->add_martialart( art );
            REQUIRE_FALSE( guest.martial_arts_data->has_martialart( art ) );
            subject = art->name.translated();
        }
        npc_opinion credit;
        credit.owed = 6000;
        npc_orders::remember_opinion( person, guest, credit );
        person.op_of_u.owed = 42000;
        const auto rev = send( "open" ).revision;
        const auto rpc = [&]( int step, int option ) {
            server.next_request = {};
            return server.handle( guest, area, dialogue_request( rev, step, step ? "CONFIRM" : "start",
                                  option, id ), {}, elapsed );
        };
        const int choice = lesson_option( rpc( 0, -1 ), subject );
        REQUIRE( choice >= 0 );
        auto confirmation = rpc( 1, choice );
        int step = 2;
        if( lesson_option( confirmation, "Sounds good" ) < 0 ) {
            const auto force = lesson_option( confirmation, "we'll be okay here" );
            REQUIRE( force >= 0 );
            confirmation = rpc( step++, force );
        }
        const auto pay = lesson_option( confirmation, "Sounds good" );
        REQUIRE( pay >= 0 );
        if( magic ) {
            CHECK( confirmation.find( "Test Trait" ) != std::string::npos );
            CHECK( confirmation.find( "A trait made for testing." ) != std::string::npos );
            CHECK( confirmation.find( "lock you out of" ) == std::string::npos );
        }
        CHECK_FALSE( guest.activity );
        CHECK( npc_orders::opinion_for( person, guest ).owed == 6000 );
        SECTION( "close before paying" ) {
            server = {};
            CHECK( npc_orders::opinion_for( person, guest ).owed == 6000 );
            CHECK_FALSE( guest.activity );
        }
        SECTION( "price or eligibility changes" ) {
            if( magic ) {
                guest.magic->learn_spell( spell, guest, true );
            } else if( style ) {
                guest.martial_arts_data->add_martialart( art );
            } else {
                guest.set_knowledge_level( skill, 1 );
            }
            rpc( step, pay );
            CHECK_FALSE( guest.activity );
            CHECK( npc_orders::opinion_for( person, guest ).owed == 6000 );
        }
        SECTION( "balance falls" ) {
            credit.owed = 5;
            npc_orders::remember_opinion( person, guest, credit );
            rpc( step, pay );
            CHECK_FALSE( guest.activity );
            CHECK( npc_orders::opinion_for( person, guest ).owed == 5 );
        }
        SECTION( "charged once" ) {
            REQUIRE( rpc( step, pay ) == "talk:end:" + std::to_string( rev ) + ":work" );
            CHECK( guest.activity.realtime_lesson() );
            CHECK( person.activity.realtime_lesson() );
            rpc( step, pay );
            CHECK( npc_orders::opinion_for( person, guest ).owed == ( style ? 5200 : 5000 ) );
            if( style ) {
                CHECK( guest.activity.name == art.str() );
                CHECK_FALSE( guest.martial_arts_data->has_martialart( art ) );
                person.activity.moves_left = guest.activity.moves_left = 1;
                sim.step( std::chrono::milliseconds( 50 ), {} );
                CHECK( guest.martial_arts_data->has_martialart( art ) );
                CHECK_FALSE( host.martial_arts_data->has_martialart( art ) );
            } else if( magic ) {
                REQUIRE( guest.activity.get_str_value( 2 ) == "test_trait" );
                CHECK_FALSE( guest.has_trait( trait_id( "test_trait" ) ) );
                person.activity.moves_left = guest.activity.moves_left = 1;
                sim.step( std::chrono::milliseconds( 50 ), {} );
                CHECK( guest.magic->knows_spell( spell ) );
                CHECK( guest.has_trait( trait_id( "test_trait" ) ) );
                CHECK_FALSE( host.magic->knows_spell( spell ) );
                CHECK_FALSE( host.has_trait( trait_id( "test_trait" ) ) );
            }
        }
        CHECK_FALSE( host.activity );
        CHECK( person.op_of_u.owed == 42000 );
    }
    SECTION( "a recruit follows the guest who won the native persuasion trial" ) {
        using namespace fp3d_multiplayer;
        guest.setpos( area, tripoint_bub_ms( 66, 65, 0 ) );
        person.set_fac( faction_id( "no_faction" ) );
        person.set_attitude( NPCATT_NULL );
        person.chatbin.first_topic = "TALK_SUGGEST_FOLLOW";
        person.chatbin.talk_friend = "TALK_SUGGEST_FOLLOW";
        person.chatbin.missions.clear();
        person.chatbin.missions_assigned.clear();
        person.cash = 975;
        const auto host_cash = host.cash;
        const auto initial = guest.cash;
        const on_out_of_scope clear( [&] {
            server = {};
            g->remove_npc_follower( person.getID() );
            host.cash = host_cash;
        } );
        const trait_id stay( "RETURN_TO_START_POS" );
        person.set_mutation( stay );
        npc_opinion willing;
        willing.trust = willing.value = 100;
        npc_orders::remember_opinion( person, guest, willing );
        const auto rev = send( "open" ).revision;
        const auto rpc = [&]( int step, const std::string &action, int option = -1 ) {
            server.next_request = {};
            return server.handle( guest, area, dialogue_request( rev, step, action, option, id ), {}, elapsed );
        };
        const auto start = rpc( 0, "start" );
        INFO( start );
        REQUIRE( start.find( "talk:{" ) == 0 );
        const auto root = json_loader::from_string( start.substr( 5 ) ).get_object();
        root.allow_omitted_members();
        REQUIRE( root.get_array( "lines" ).size() >= 2 );
        REQUIRE_FALSE( person.is_following() );
        REQUIRE_FALSE( person.is_player_ally() );
        SECTION( "another leader cannot be displaced with an old offer" ) {
            person.set_attitude( NPCATT_FOLLOW );
            CHECK( rpc( 1, "CONFIRM", 0 ).find( "talk:end:" ) == 0 );
            CHECK( npc_orders::leader( person ) == &host );
            CHECK( person.cash == 975 );
            CHECK( guest.cash == initial );
            CHECK( person.has_trait( stay ) );
        }
        SECTION( "success applies the original effects once" ) {
            const auto result = rpc( 1, "CONFIRM", 0 );
            INFO( result );
            REQUIRE( result.find( "talk:{" ) == 0 );
            REQUIRE( person.is_following() );
            CHECK( person.is_player_ally() );
            CHECK( npc_orders::leader( person ) == &guest );
            CHECK_FALSE( person.has_trait( stay ) );
            CHECK( person.cash == 0 );
            CHECK( guest.cash == initial + 975 );
            CHECK( host.cash == host_cash );
            CHECK( rpc( 1, "CONFIRM", 0 ) == result );
            CHECK( guest.cash == initial + 975 );
            CHECK( rpc( 2, "QUIT" ).find( "talk:end:" ) == 0 );
            CHECK_FALSE( npc_orders::can_issue( host, person, kind::guard ) );
            CHECK( npc_orders::can_issue( guest, person, kind::guard ) );
        }
    }
    SECTION( "native mission offer and delivery belong only to the speaking guest" ) {
        using namespace fp3d_multiplayer;
        guest.setpos( area, tripoint_bub_ms( 66, 65, 0 ) );
        person.set_fac( faction_id( "no_faction" ) );
        person.set_attitude( NPCATT_NULL );
        person.chatbin.first_topic = "TALK_MISSION_LIST";
        person.chatbin.talk_friend = "TALK_MISSION_LIST";
        person.chatbin.missions.clear();
        person.chatbin.missions_assigned.clear();
        host.reset_all_missions();
        const on_out_of_scope clear( [&] {
            server = {};
            person.chatbin.clear_all();
            host.reset_all_missions();
            guest.reset_all_missions();
            mission::clear_all();
        } );
        const mission_type_id type( "MISSION_GET_DEPUTY_BADGE" );
        auto *job = mission::reserve_new( type, person.getID() );
        auto *other = mission::reserve_new( type, person.getID() );
        other->assign( host );
        person.chatbin.missions_assigned.push_back( other );
        person.chatbin.mission_selected = other;
        person.add_new_mission( job );
        auto rev = send( "open" ).revision;
        const auto rpc = [&]( int step, const std::string &action, int option = -1 ) {
            server.next_request = {};
            return server.handle( guest, area, dialogue_request( rev, step, action, option, id ), {}, elapsed );
        };
        const auto check_page = [&]( const std::string &answer, int step ) {
            INFO( answer );
            REQUIRE( answer.find( "talk:{" ) == 0 );
            const auto body = json_loader::from_string( answer.substr( 5 ) ).get_object();
            body.allow_omitted_members();
            CHECK( body.get_int( "step" ) == step );
            REQUIRE( body.get_array( "lines" ).size() > 0 );
            CHECK( person.chatbin.mission_selected == other );
        };
        check_page( rpc( 0, "start" ), 1 );
        check_page( rpc( 1, "CONFIRM", 0 ), 2 );
        REQUIRE_FALSE( job->is_assigned() );
        check_page( rpc( 2, "CONFIRM", 0 ), 3 );
        REQUIRE( job->get_assigned_player_id() == guest.getID() );
        REQUIRE( guest.get_active_mission() == job );
        CHECK( host.get_active_mission() == other );
        CHECK( person.chatbin.missions.empty() );
        REQUIRE( person.chatbin.missions_assigned.size() == 2 );
        CHECK( rpc( 3, "QUIT" ).find( "talk:end:" ) == 0 );
        item badge( itype_id( "badge_deputy" ) );
        REQUIRE( host.wield( badge ) );
        CHECK_FALSE( job->is_complete( person.getID() ) );
        item second( badge );
        REQUIRE( guest.wield( second ) );
        REQUIRE( job->is_complete( person.getID() ) );
        elapsed += std::chrono::seconds( 2 );
        rev = send( "open" ).revision;
        check_page( rpc( 0, "start" ), 1 );
        SECTION( "item no longer available on confirmation" ) {
            guest.remove_weapon();
            rpc( 1, "CONFIRM", 0 );
            CHECK( job->in_progress() );
            CHECK( guest.get_completed_missions().empty() );
        }
        SECTION( "deliver and clear without losing another player's assignment" ) {
            const auto done = rpc( 1, "CONFIRM", 0 );
            check_page( done, 2 );
            REQUIRE_FALSE( job->in_progress() );
            CHECK( guest.get_completed_missions() == std::vector<mission *>{ job } );
            CHECK_FALSE( guest.has_amount( badge.typeId(), 1 ) );
            CHECK( rpc( 1, "CONFIRM", 0 ) == done );
            rpc( 2, "CONFIRM", 0 );
            CHECK( person.chatbin.missions_assigned == std::vector<mission *>{ other } );
        }
        SECTION( "the guest can exchange only their own mission reward for a lesson" ) {
            const skill_id subject( "cooking" );
            person.set_skill_level( subject, 5 );
            person.set_knowledge_level( subject, 5 );
            guest.get_skill_level_object( subject ) = SkillLevel();
            const auto done = rpc( 1, "CONFIRM", 0 );
            check_page( done, 2 );
            REQUIRE_FALSE( job->in_progress() );
            const int train = lesson_option( done, "teach me something as payment" );
            REQUIRE( train >= 0 );
            const int local = person.op_of_u.owed;
            npc_opinion credit = npc_orders::opinion_for( person, guest );
            credit.owed = 0;
            npc_orders::remember_opinion( person, guest, credit );
            const auto lessons = rpc( 2, "CONFIRM", train );
            const int choice = lesson_option( lessons, subject->name() );
            REQUIRE( choice >= 0 );
            auto confirmation = rpc( 3, "CONFIRM", choice );
            int step = 4;
            if( lesson_option( confirmation, "Sounds good" ) < 0 ) {
                const int force = lesson_option( confirmation, "we'll be okay here" );
                REQUIRE( force >= 0 );
                confirmation = rpc( step++, "CONFIRM", force );
            }
            const int pay = lesson_option( confirmation, "Sounds good" );
            REQUIRE( pay >= 0 );
            REQUIRE_FALSE( guest.activity );
            REQUIRE( person.chatbin.missions_assigned.size() == 2 );
            SECTION( "disconnect before confirmation keeps the reward" ) {
                server = {};
                CHECK_FALSE( guest.activity );
                CHECK_FALSE( person.activity );
                CHECK( person.chatbin.missions_assigned.size() == 2 );
            }
            SECTION( "confirmation consumes just this reward, even on replay" ) {
                REQUIRE( rpc( step, "CONFIRM", pay ) == "talk:end:" + std::to_string( rev ) + ":work" );
                REQUIRE( guest.activity.realtime_lesson() );
                REQUIRE( person.activity.realtime_lesson() );
                CHECK( guest.activity.name == subject.str() );
                rpc( step, "CONFIRM", pay );
                CHECK( person.chatbin.missions_assigned == std::vector<mission *>{ other } );
                guest.activity.moves_left = person.activity.moves_left = 1;
                sim.step( std::chrono::milliseconds( 50 ), {} );
                CHECK_FALSE( guest.activity );
                CHECK_FALSE( person.activity );
                CHECK( ( guest.get_knowledge_level( subject ) > 0 ||
                         guest.get_skill_level_object( subject ).knowledgeExperience( true ) > 0 ) );
            }
            CHECK( npc_orders::opinion_for( person, guest ).owed == 0 );
            CHECK( person.op_of_u.owed == local );
            CHECK_FALSE( host.activity );
        }
        SECTION( "disconnecting during a reward does not mint a second payment" ) {
            const int owed = npc_orders::opinion_for( person, guest ).owed;
            const int local = person.op_of_u.owed;
            check_page( rpc( 1, "CONFIRM", 0 ), 2 );
            const auto reward = rpc( 2, "CONFIRM", 1 );
            INFO( reward );
            REQUIRE( reward.find( "\"trade\"" ) != std::string::npos );
            REQUIRE( npc_orders::opinion_for( person, guest ).owed == owed + job->get_value() );
            CHECK( person.op_of_u.owed == local );
            CHECK( rpc( 2, "CONFIRM", 1 ) == reward );
            server = {};
            elapsed += std::chrono::seconds( 2 );
            rev = send( "open" ).revision;
            check_page( rpc( 0, "start" ), 1 );
            const auto close = rpc( 1, "CONFIRM", 1 );
            CHECK( close.find( "talk:end:" ) == 0 );
            CHECK( npc_orders::opinion_for( person, guest ).owed == owed + job->get_value() );
            CHECK( person.op_of_u.owed == local );
            CHECK( person.chatbin.missions_assigned == std::vector<mission *>{ other } );
        }
        CHECK( host.has_amount( badge.typeId(), 1 ) );
        CHECK( host.get_active_mission() == other );
        CHECK( person.chatbin.mission_selected == other );
        CHECK( other->in_progress() );
    }
    SECTION( "trading through a native response only settles the guest's confirmed selection" ) {
        using namespace fp3d_multiplayer;
        using fp3d_trade::action;
        guest.setpos( area, tripoint_bub_ms( 66, 65, 0 ) );
        person.chatbin.first_topic = "TALK_CHURL_FRIENDLY";
        person.op_of_u.owed = 9642;
        REQUIRE( guest.wear_item( item( itype_id( "backpack" ) ), false ) );
        const itype_id thread( "thread" );
        // The template may already wear an empty backpack of the same type.
        item pack( itype_id( "backpack" ) );
        pack.set_var( "name", "MPV2 pack" );
        REQUIRE( pack.put_in( item( thread, calendar::turn, 12 ), pocket_type::CONTAINER ).success() );
        pack.set_owner( person );
        REQUIRE( person.wear_item( pack, false ) );
        item_location loc;
        for( const auto &candidate : person.all_items_loc() ) {
            if( candidate && candidate->typeId() == thread ) {
                loc = candidate;
                break;
            }
        }
        REQUIRE( loc );
        REQUIRE( loc.has_parent() );
        REQUIRE( loc.parent_item()->typeId() == pack.typeId() );
        const int host_count = host.charges_of( thread );
        const auto page = send( "open" );
        const auto rev = page.revision;
        const auto execute = [&]( const std::string &payload ) {
            server.next_request = {};
            return server.handle( guest, area, payload, {}, elapsed );
        };
        const auto request = [&]( int step, action command, int token = 0, int count = 0 ) {
            return execute( trade_request( rev, step, static_cast<int>( command ), token, count ) );
        };
        const auto offer = []( const std::string &payload ) {
            INFO( payload );
            REQUIRE( payload.find( "talk:{" ) == 0 );
            const auto obj = json_loader::from_string( payload.substr( 5 ) ).get_object();
            obj.allow_omitted_members();
            REQUIRE( obj.has_object( "trade" ) );
            fp3d_trade::offer data;
            REQUIRE( data.read( obj.get_object( "trade" ) ) );
            return data;
        };
        REQUIRE( execute( dialogue_request( rev, 0, "start", -1, id ) ).find( "talk:{" ) == 0 );
        const auto view = offer( execute( dialogue_request( rev, 1, "CONFIRM", 0 ) ) );
        REQUIRE( npc_orders::speaking( person ) );
        const auto find = [&]( const auto &data, const std::string &type ) {
            const auto &rows = data.sides[0];
            const auto it = std::find_if( rows.begin(), rows.end(), [&]( const auto &entry ) {
                return entry.type == type && ( type != "backpack" ||
                                               entry.name.find( "MPV2 pack" ) != std::string::npos );
            } );
            REQUIRE( it != rows.end() );
            return *it;
        };
        const auto row = find( view, "thread" );
        REQUIRE( row.denial.empty() );
        CHECK( row.available == 12 );
        CHECK_FALSE( row.location );
        const auto selected = offer( request( 2, action::quantity, row.token, 4 ) );
        CHECK( find( selected, "thread" ).chosen == 4 );
        CHECK( guest.charges_of( thread ) == 0 );
        SECTION( "parent replaces nested selection" ) {
            const auto &rows = view.sides[0];
            const auto packs = std::count_if( rows.begin(), rows.end(), []( const auto &row ) {
                return row.type == "backpack";
            } );
            INFO( "Number of backpacks in trade: " << packs );
            const auto bag = find( view, "backpack" );
            REQUIRE( bag.denial.empty() );
            const auto next = offer( request( 3, action::quantity, bag.token, 1 ) );
            CHECK( find( next, "thread" ).chosen == 0 );
            CHECK( find( next, "backpack" ).chosen == 1 );
        }
        SECTION( "cancel preserves both inventories" ) {
            CHECK( request( 3, action::cancel ).find( "talk:end:" ) == 0 );
            CHECK( person.charges_of( thread ) == 12 );
            CHECK( guest.charges_of( thread ) == 0 );
        }
        SECTION( "overdraw and false tokens are ignored" ) {
            CHECK( find( offer( request( 3, action::quantity, row.token, 13 ) ), "thread" ).chosen == 4 );
            CHECK( find( offer( request( 4, action::quantity, 92222, 3 ) ), "thread" ).chosen == 4 );
        }
        SECTION( "confirm and revalidate" ) {
            const auto quote = offer( request( 3, action::confirm ) );
            INFO( quote.confirmation );
            REQUIRE( quote.valid );
            REQUIRE( loc );
            CHECK( loc->charges == 12 );
            SECTION( "stock changed during confirmation" ) {
                loc->charges = 3;
                const auto refused = offer( request( 4, action::accept ) );
                CHECK_FALSE( refused.valid );
                CHECK_FALSE( refused.confirmation.empty() );
                CHECK( guest.charges_of( thread ) == 0 );
                CHECK( person.charges_of( thread ) == 3 );
            }
            SECTION( "commit once" ) {
                CHECK( offer( request( 3, action::accept ) ).valid );
                CHECK( guest.charges_of( thread ) == 0 );
                CHECK( request( 4, action::accept ).find( "talk:end:" ) == 0 );
                inventory_snapshot updated;
                REQUIRE( updated.read( server.handle( guest, area, "open" ) ) );
                CHECK( updated.revision > rev );
                REQUIRE_FALSE( updated.details.empty() );
                CHECK( request( 4, action::accept ).empty() );
                CHECK_FALSE( npc_orders::speaking( person ) );
                CHECK( guest.charges_of( thread ) == 4 );
                CHECK( person.charges_of( thread ) == 8 );
            }
        }
        CHECK( host.charges_of( thread ) == host_count );
        CHECK( person.op_of_u.owed == 9642 );
    }
    SECTION( "opinions follow persistent characters, never the host, slot or display name" ) {
        REQUIRE( client.journal.people.front().opinion );
        const auto initial = *client.journal.people.front().opinion;
        person.op_of_u.trust = 71;
        person.op_of_u.fear = 47;
        person.op_of_u.owed = 458721;
        CHECK( npc_orders::opinion_for( person, host ).trust == 71 );
        CHECK( npc_orders::opinion_for( person, guest ).trust == initial.trust );
        CHECK( npc_orders::opinion_for( person, guest ).fear == initial.fear );
        const bodypart_id arm( "arm_l" );
        guest.set_part_hp_cur( arm, 1 );
        CHECK( npc_orders::opinion_for( person, guest ).fear == initial.fear - 1 );
        REQUIRE( npc_orders::issue( guest, person, kind::follow ) );
        guest.set_part_hp_cur( arm, guest.get_part_hp_max( arm ) );
        CHECK( npc_orders::opinion_for( person, guest ).fear == initial.fear - 1 );
        npc_opinion changed;
        changed.trust = 8;
        changed.fear = -2;
        changed.value = 4;
        changed.anger = 3;
        changed.owed = -438257;
        changed.sold = 836319;
        npc_orders::remember_opinion( person, guest, changed );
        const std::string update = server.handle( guest, area, "people" );
        CHECK( update.find( "438257" ) == std::string::npos );
        CHECK( update.find( "836319" ) == std::string::npos );
        REQUIRE( client.read_people( update ) );
        REQUIRE( client.journal.people.front().opinion );
        const auto &shown = *client.journal.people.front().opinion;
        CHECK( shown.trust == changed.trust );
        CHECK( shown.fear == changed.fear );
        CHECK( shown.value == changed.value );
        CHECK( shown.anger == changed.anger );
        CHECK( person.op_of_u.owed == 458721 );
        CHECK( person.op_of_u.trust == 71 );
        avatar other;
        other.set_body();
        other.normalize();
        other.name = guest.name;
        other.setID( character_id( 76232 ) );
        CHECK( npc_orders::opinion_for( person, other ).owed == 0 );
        std::ostringstream buffer;
        JsonOut out( buffer );
        person.serialize( out );
        npc restored;
        restored.deserialize( json_loader::from_string( buffer.str() ).get_object() );
        guest.name = "Renamed";
        const auto saved = npc_orders::opinion_for( restored, guest );
        CHECK( saved.trust == changed.trust );
        CHECK( saved.owed == changed.owed );
        CHECK( saved.sold == changed.sold );
        CHECK( npc_orders::opinion_for( restored, host ).owed == 458721 );
    }
    SECTION( "companion updates preserve the open inventory and reject a superseded squad" ) {
        client.selected_person = id;
        const auto base = client.revision;
        const auto first = server.handle( guest, area, "people" );
        REQUIRE( first.find( "people:" ) == 0 );
        REQUIRE( first.find( "portrait" ) == std::string::npos );
        REQUIRE( client.read_people( first ) );
        server.next_people = {};
        CHECK( server.handle( guest, area, "people" ).empty() );
        client.order( 0, kind::follow );
        const auto stale = std::exchange( client.pending, {} );
        {
            const npc_orders::conversation claim( &person, host );
            server.next_people = {};
            REQUIRE( client.read_people( server.handle( guest, area, "people" ) ) );
            CHECK( client.journal.people.front().speaking );
            CHECK_FALSE( client.journal.people.front().can_follow );
            const auto revision = client.order_revision;
            const auto lessons = client.lessons;
            CHECK_FALSE( client.read_people( first ) );
            CHECK( client.order_revision == revision );
            CHECK( client.lessons == lessons );
            CHECK( client.journal.people.front().speaking );
        }
        server.next_people = {};
        REQUIRE( client.read_people( server.handle( guest, area, "people" ) ) );
        CHECK_FALSE( client.journal.people.front().speaking );
        CHECK( client.journal.people.front().can_follow );
        CHECK( client.revision == base );
        CHECK( server.revision == base );
        CHECK( client.selected_person == id );
        CHECK_FALSE( send( stale ).feedback.empty() );
        CHECK_FALSE( person.is_following() );
        CHECK( guest.get_moves() == moves );
    }
    SECTION( "a selected NPC is revalidated and conversation ownership blocks stale orders" ) {
        REQUIRE( person.realtime_entity_id() );
        const auto inspect = R"({"verb":"companion","entity":)" +
                             std::to_string( person.realtime_entity_id() ) + "}";
        auto page = send( inspect );
        REQUIRE( page.selected_person == id );
        page.order( id, kind::follow );
        {
            const npc_orders::conversation host_talk( &person, host );
            CHECK( host_talk.accepted() );
            const npc_orders::conversation other_talk( &person, guest );
            CHECK_FALSE( other_talk.accepted() );
            const auto busy = send( page.pending );
            REQUIRE( busy.journal.people.size() == 1 );
            CHECK( busy.journal.people.front().speaking );
            CHECK_FALSE( busy.journal.people.front().can_follow );
            CHECK_FALSE( busy.feedback.empty() );
            CHECK( guest.get_moves() == moves );
            CHECK_FALSE( person.is_following() );
            fp3d_multiplayer::peer_view remote_view;
            REQUIRE( remote_view.apply_creatures( fp3d_multiplayer::capture_creatures( guest, 18 ) ) );
            CHECK( remote_view.creatures.at( person.realtime_entity_id() ).speaking );
        }
        const auto free = send( inspect );
        REQUIRE( free.journal.people.size() == 1 );
        CHECK_FALSE( free.journal.people.front().speaking );
        CHECK( free.journal.people.front().can_follow );
        const auto previous = server.revision;
        server.next_request = {};
        CHECK( server.handle( guest, area, R"({"verb":"companion","entity":0})" ).empty() );
        CHECK( server.revision == previous );
    }
    SECTION( "a late second player cannot redirect an already assigned follower" ) {
        client.order( id, kind::follow );
        REQUIRE( npc_orders::issue( host, person, kind::follow ) );
        const auto result = send( client.pending );
        CHECK_FALSE( result.feedback.empty() );
        CHECK_FALSE( result.journal.people.front().can_guard );
        CHECK( guest.get_moves() == moves );
        CHECK( npc_orders::leader( person ) == &host );
    }
    SECTION( "a new squad member is not targeted by an old list" ) {
        npc &late = spawn_npc( point_bub_ms( 67, 64 ), "test_talker" );
        late.set_fac( faction_id( "your_followers" ) );
        late.set_attitude( NPCATT_FOLLOW );
        REQUIRE( npc_orders::issue( host, late, kind::guard ) );
        client.order( 0, kind::follow );
        auto result = send( client.pending );
        CHECK( result.feedback.empty() );
        REQUIRE( person.is_following() );
        CHECK_FALSE( late.is_following() );
        CHECK( guest.get_moves() == moves - cost );
        result.order( 0, kind::guard );
        auto too_soon = send( result.pending );
        CHECK_FALSE( too_soon.feedback.empty() );
        REQUIRE( person.is_following() );
        CHECK( guest.get_moves() == moves - cost );
        elapsed += std::chrono::seconds( 1 );
        too_soon.order( 0, kind::guard );
        send( too_soon.pending );
        CHECK( guest.get_moves() == moves - 2 * cost );
        CHECK_FALSE( person.is_following() );
    }
    SECTION( "losing sight invalidates a previously displayed order" ) {
        client.order( id, kind::follow );
        area.ter_set( tripoint_bub_ms( 69, 65, 0 ), ter_id( "t_rock" ) );
        area.build_map_cache( 0, true );
        const auto result = send( client.pending );
        CHECK_FALSE( result.feedback.empty() );
        CHECK( result.journal.people.empty() );
        CHECK_FALSE( person.is_following() );
        CHECK( guest.get_moves() == moves );
    }
    SECTION( "the native walk decision follows the guest even after changing endpoint" ) {
        client.order( id, kind::follow );
        auto result = send( client.pending );
        REQUIRE( result.feedback.empty() );
        REQUIRE( person.is_following() );
        REQUIRE( result.journal.people.size() == 1 );
        CHECK( result.journal.people.front().following_name == guest.get_name() );
        CHECK( result.journal.people.front().can_guard );
        CHECK_FALSE( npc_orders::can_issue( host, person, kind::guard ) );
        CHECK( npc_orders::leader( person ) == &guest );
        CHECK( guest.get_moves() == moves - cost );
        CHECK_FALSE( send( client.pending ).feedback.empty() );
        CHECK( guest.get_moves() == moves - cost );
        sim.detach_guest( remote );
        CHECK( npc_orders::leader( person ) == nullptr );
        CHECK( npc_orders::can_issue( host, person, kind::guard ) );
        REQUIRE( sim.attach_guest( player_id{ 3 }, guest, 0 ) );
        CHECK( npc_orders::leader( person ) == &guest );
        // Native needs and randomly generated starting gear can take priority
        // over following. Keep the actual leader, position and pathfinding.
        person.clear_worn();
        person.remove_weapon();
        person.environmental_revert_effect();
        person.set_stored_kcal( person.get_healthy_kcal() );
        person.rules.set_flag( ally_rule::follow_close );
        person.set_mutation( trait_id( "RETURN_TO_START_POS" ) );
        person.set_guard_pos( person.pos_abs() );
        person.set_moves( person.get_speed() );
        REQUIRE( npc_orders::leader( person ) == &guest );
        const auto decision = person.choose_realtime_action();
        CAPTURE( person.pos_abs(), guest.pos_abs(), person.get_moves(), person.is_following() );
        REQUIRE( decision.walk );
        CHECK( decision.walk->position.x() > person.pos_abs().x() );
        sim.detach_guest( player_id{ 3 } );
        REQUIRE( npc_orders::issue( host, person, kind::guard ) );
        REQUIRE( npc_orders::issue( host, person, kind::follow ) );
        CHECK( npc_orders::leader( person ) == &host );
    }
}

TEST_CASE( "guest_map_drive_requires_personal_survey_and_the_current_driver", "[mp_trip][mp_car]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    set_time_to_day();
    map &area = get_map();
    avatar &host = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    host.setpos( area, origin + point( 0, -7 ) );
    const auto home = host.pos_abs();
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81396 ) );
    guest.setpos( area, origin );
    guest.recalc_sight_limits();
    for( int x = -5; x <= 32; ++x ) {
        for( int y = -5; y <= 5; ++y ) {
            area.ter_set( origin + point( x, y ), ter_id( "t_pavement" ) );
        }
    }
    vehicle *car = area.add_vehicle( vproto_id( "car" ), origin, 0_degrees, 100, 0, false );
    REQUIRE( car );
    const auto source = car->pos_abs_omt();
    const auto target = source + tripoint_rel_omt( 1, 0, 0 );
    const auto old = overmap_buffer.ter( target );
    const on_out_of_scope cleanup( [&] {
        overmap_buffer.ter_set( target, old );
        area.destroy_vehicle( car );
    } );
    overmap_buffer.ter_set( target, oter_str_id( "road_nesw" ).id() );
    area.build_map_cache( 0, true );
    area.update_visibility_cache( 0 );
    fp3d_multiplayer::peer_map terrain;
    terrain.surveyed.insert( source );
    native_player_simulation sim( *g, area, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0, false, { &terrain.surveyed, &terrain.memory_dirty } ) );
    const on_out_of_scope leave( [&] { sim.detach_guest( remote ); } );
    const auto controls = car->get_avail_parts( "CONTROLS" );
    REQUIRE( controls.begin() != controls.end() );
    area.board_vehicle( ( *controls.begin() ).pos_bub( area ), &guest );
    REQUIRE( guest.in_vehicle );
    REQUIRE( car->realtime_entity_id );
    car->is_locked = false;
    car->engine_on = true;
    guest.controlling_vehicle = true;
    const auto request = [&]( int seq, std::uint64_t vehicle_id ) {
        std::ostringstream buffer;
        JsonOut out( buffer );
        out.start_object();
        out.member( "sequence", seq );
        out.member( "from", guest.pos_abs_omt() );
        out.member( "destination", target );
        out.member( "drive", vehicle_id );
        out.end_object();
        terrain.next_action = {};
        return terrain.interact( guest, buffer.str(), nullptr, nullptr, &sim );
    };
    const auto id = car->realtime_entity_id;
    CHECK_FALSE( request( 1, id ) );
    terrain.surveyed.insert( target );
    CHECK_FALSE( request( 2, id + 1 ) );
    guest.controlling_vehicle = false;
    CHECK_FALSE( request( 3, id ) );
    guest.controlling_vehicle = true;
    car->engine_on = false;
    CHECK_FALSE( request( 4, id ) );
    car->engine_on = true;
    REQUIRE( request( 5, id ) );
    REQUIRE( guest.activity.id().str() == "ACT_AUTODRIVE" );
    CHECK_FALSE( request( 5, id ) );
    SECTION( "cancel even during the input cooldown" ) {
        REQUIRE( terrain.interact( guest, R"({"sequence":6,"stop_travel":true})", nullptr, nullptr, &sim ) );
    }
    SECTION( "manual brake takes over" ) {
        player_command cmd;
        cmd.sequence = 1;
        cmd.movement.brake = true;
        sim.step( 50ms, { { remote, cmd } } );
    }
    CHECK_FALSE( guest.activity );
    CHECK( guest.omt_path.empty() );
    CHECK( host.pos_abs() == home );
    CHECK_FALSE( host.activity );
}

TEST_CASE( "three_drivers_control_their_own_car_motorcycle_and_armored_truck",
           "[mp_car][mp_convoy]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    map &here = get_map();
    avatar &host = get_avatar();
    avatar rider;
    avatar trucker;
    avatar observer;
    observer.set_body();
    observer.normalize();
    observer.setID( character_id( 83413 ) );
    const std::array<avatar *, 3> drivers{ &host, &rider, &trucker };
    const std::array<player_id, 3> ids{ player_id{ 1 }, player_id{ 2 }, player_id{ 3 } };
    const std::array<const char *, 3> models{ "car", "motorcycle", "truck_swat" };
    std::array<vehicle *, 3> cars{};
    std::array<int, 3> seats{};
    std::array<std::uint64_t, 3> chassis{};
    const on_out_of_scope clear( [&] {
        for( auto *car : cars ) {
            if( car ) {
                here.destroy_vehicle( car );
            }
        }
    } );
    for( int i = 0; i < 3; ++i ) {
        const tripoint_bub_ms start( 52, 54 + 10 * i, 0 );
        for( int dx = -6; dx <= 65; ++dx ) {
            for( int dy = -4; dy <= 5; ++dy ) {
                const auto p = start + point( dx, dy );
                here.ter_set( p, ter_id( "t_pavement" ) );
                here.furn_set( p, furn_id( "f_null" ) );
            }
        }
        auto &driver = *drivers[i];
        if( i ) {
            driver.set_body();
            driver.normalize();
            driver.setID( character_id( 83410 + i ) );
        }
        driver.setpos( here, start );
        driver.set_skill_level( skill_id( "driving" ), 8 );
        driver.recalc_sight_limits();
        cars[i] = here.add_vehicle( vproto_id( models[i] ), start, 0_degrees, 100, 0, false );
        REQUIRE( cars[i] );
    }
    here.build_map_cache( 0, true );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), ids[0], 30 );
    sim.set_2d_vehicle_controls( true );
    REQUIRE( sim.attach_guest( ids[1], rider, 0 ) );
    REQUIRE( sim.attach_guest( ids[2], trucker, 0 ) );
    const tripoint_bub_ms lookout( 48, 64, 0 );
    observer.setpos( here, lookout );
    const auto fixed = observer.pos_abs();
    REQUIRE( sim.attach_guest( player_id{ 4 }, observer, 0 ) );
    const on_out_of_scope leave( [&] {
        for( auto *driver : drivers ) {
            if( driver->in_vehicle ) {
                here.unboard_vehicle( driver->pos_bub( here ) );
            }
        }
        sim.detach_guest( player_id{ 4 } );
        sim.detach_guest( ids[2] );
        sim.detach_guest( ids[1] );
    } );
    sim.step( 50ms, {} );
    for( int i = 0; i < 3; ++i ) {
        CAPTURE( models[i] );
        auto &car = *cars[i];
        const auto controls = car.get_avail_parts( "CONTROLS" );
        REQUIRE( controls.begin() != controls.end() );
        here.board_vehicle( ( *controls.begin() ).pos_bub( here ), drivers[i] );
        car.is_locked = false;
        car.engine_on = true;
        drivers[i]->controlling_vehicle = true;
        seats[i] = passenger_seat( car, *drivers[i] );
        chassis[i] = car.realtime_entity_id;
        REQUIRE( seats[i] >= 0 );
        REQUIRE( chassis[i] );
        REQUIRE( car.get_driver( here ) == drivers[i] );
    }
    REQUIRE( std::set<std::uint64_t>( chassis.begin(), chassis.end() ).size() == 3 );
    const int first_brake = GENERATE( 0, 1, 2, 3 );
    CAPTURE( first_brake );
    std::array<double, 3> moving{};
    int tick = 0;
    const auto run = [&]( int steps, bool braking, bool stop_all ) {
        for( int k = 0; k < steps; ++k ) {
            ++tick;
            std::vector<command_envelope> inputs;
            for( int i = 0; i < 3; ++i ) {
                player_command command;
                command.sequence = tick;
                if( first_brake == 3 && tick <= 22 ) {
                    command.movement.x = i - 1;
                }
                command.movement.brake = stop_all || ( braking && first_brake == i );
                command.movement.y = command.movement.brake ? 0 : -1;
                inputs.push_back( { ids[i], command } );
            }
            sim.step( 50ms, inputs );
            REQUIRE( observer.pos_abs() == fixed );
            REQUIRE_FALSE( observer.in_vehicle );
            for( int i = 0; i < 3; ++i ) {
                CAPTURE( tick, models[i] );
                map &area = i == 0 ? here : sim.guest_map( ids[i] );
                REQUIRE( cars[i]->realtime_entity_id == chassis[i] );
                REQUIRE( passenger_seat( *cars[i], *drivers[i] ) == seats[i] );
                REQUIRE( driven_vehicle( area, *drivers[i] ) == cars[i] );
                REQUIRE( cars[i]->get_driver( area ) == drivers[i] );
            }
        }
    };
    run( 22, false, false );
    for( int i = 0; i < 3; ++i ) {
        CAPTURE( models[i], cars[i]->velocity );
        moving[i] = ground_vehicle_pose( *cars[i] ).x;
        CHECK( cars[i]->velocity > 0 );
    }
    if( first_brake == 3 ) {
        CHECK( ground_vehicle_pose( *cars[0] ).heading < -1.0 );
        CHECK( ground_vehicle_pose( *cars[1] ).heading == Approx( 0.0 ) );
        CHECK( ground_vehicle_pose( *cars[2] ).heading > 1.0 );
        run( 48, true, true );
        for( const auto *car : cars ) {
            CHECK( car->velocity == 0 );
        }
        return;
    }
    run( 24, true, false );
    for( int i = 0; i < 3; ++i ) {
        CAPTURE( models[i], cars[i]->velocity );
        if( i == first_brake ) {
            CHECK( cars[i]->velocity == 0 );
        } else {
            CHECK( cars[i]->velocity > 0 );
            CHECK( ground_vehicle_pose( *cars[i] ).x > moving[i] );
        }
    }
    run( 48, true, true );
    for( const auto *car : cars ) {
        CHECK( car->velocity == 0 );
    }
}

TEST_CASE( "guest_drives_across_the_primary_edge_on_their_own_map",
           "[mp_trip][mp_region][mp_car][mp_cross_drive][mp_tow]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    map &primary = get_map();
    avatar &host = get_avatar();
    host.setpos( primary, tripoint_bub_ms( 65, 65, 0 ) );
    const auto home = host.pos_abs();
    const auto map_origin = primary.get_abs_sub();
    const auto edge = primary.get_abs( tripoint_bub_ms( SEEX * primary.getmapsize() - 1, 64, 0 ) );
    const auto middle = project_to<coords::omt>( edge );
    const auto source = middle - tripoint_rel_omt::east;
    const auto target = middle + tripoint_rel_omt::east;
    const auto start = midpoint( project_bounds<coords::ms>( source ) );
    const auto finish = midpoint( project_bounds<coords::ms>( target ) );
    auto view = region_for( primary, start );
    REQUIRE( view );
    REQUIRE( primary.inbounds( start ) );
    REQUIRE_FALSE( primary.inbounds( finish ) );
    REQUIRE( view->inbounds( finish ) );
    const auto old_mid = overmap_buffer.ter( middle );
    const auto old_end = overmap_buffer.ter( target );
    const on_out_of_scope restore( [&] {
        overmap_buffer.ter_set( middle, old_mid );
        overmap_buffer.ter_set( target, old_end );
    } );
    for( const auto pos : { middle, target } ) {
        overmap_buffer.ter_set( pos, oter_str_id( "road_nesw" ).id() );
    }
    for( int x = start.x() - 7; x <= finish.x() + 7; ++x ) {
        for( int y = start.y() - 5; y <= start.y() + 5; ++y ) {
            const auto p = view->get_bub( tripoint_abs_ms( x, y, 0 ) );
            view->ter_set( p, ter_id( "t_pavement" ) );
            view->furn_set( p, furn_id( "f_null" ) );
        }
    }
    enum class route_case { manual, navigate, obstructed, tow, traffic };
    const auto scenario = GENERATE( route_case::manual, route_case::navigate, route_case::obstructed,
                                    route_case::tow, route_case::traffic );
    const bool towing = scenario == route_case::tow;
    CAPTURE( towing );
    vehicle *trailer = nullptr;
    vehicle *car = primary.add_vehicle( vproto_id( "car" ), primary.get_bub( start ), 0_degrees,
                                        100, 0, false );
    REQUIRE( car );
    const on_out_of_scope remove( [&] {
        if( trailer ) {
            car->tow_data.clear_towing();
            trailer->tow_data.clear_towing();
            ( primary.inbounds( trailer->pos_abs() ) ? primary : *view ).destroy_vehicle( trailer );
        }
        ( primary.inbounds( car->pos_abs() ) ? primary : *view ).destroy_vehicle( car );
    } );
    if( towing ) {
        trailer = primary.add_vehicle( vproto_id( "none" ), primary.get_bub( start + point( -5, 0 ) ),
                                       0_degrees, 0, 0, false );
        REQUIRE( trailer );
        for( const char *part : { "frame", "wheel_mount_light", "wheel_small" } ) {
            REQUIRE( trailer->install_part( primary, point_rel_ms::zero, vpart_id( part ) ) >= 0 );
        }
        trailer->is_locked = false;
        car->is_locked = false;
        primary.add_vehicle_to_cache( trailer );
    }
    primary.build_map_cache( 0, true );
    refresh_region( *view );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81397 ) );
    guest.setpos( primary, primary.get_bub( towing ? start + point( -4, 0 ) : start ) );
    guest.recalc_sight_limits();
    fp3d_multiplayer::peer_map terrain;
    terrain.surveyed = { source, middle, target };
    native_player_simulation sim( *g, primary, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    sim.set_2d_vehicle_controls( true );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0, false, { &terrain.surveyed, &terrain.memory_dirty } ) );
    avatar passenger;
    avatar observer;
    const player_id companion{ 3 };
    const player_id lookout{ 4 };
    const bool traffic = scenario == route_case::traffic;
    if( traffic ) {
        for( auto *person : { &passenger, &observer } ) {
            person->set_body();
            person->normalize();
            person->setID( character_id( person == &passenger ? 81398 : 81399 ) );
            person->setpos( primary, primary.get_bub( start + point( 0, person == &passenger ? 3 : 4 ) ) );
            person->recalc_sight_limits();
        }
        REQUIRE( sim.attach_guest( companion, passenger, 0 ) );
        REQUIRE( sim.attach_guest( lookout, observer, 0 ) );
    }
    const on_out_of_scope leave( [&] {
        if( traffic ) {
            sim.detach_guest( lookout );
            sim.detach_guest( companion );
        }
        sim.detach_guest( remote );
    } );
    sim.step( 50ms, {} );
    for( int x = start.x() - 5; x <= finish.x() + 6; ++x ) {
        for( int y = start.y() - 4; y <= start.y() + 4; ++y ) {
            if( monster *wild = get_creature_tracker().creature_at<monster>( tripoint_abs_ms( x, y, 0 ) ) ) {
                g->remove_zombie( *wild );
            }
        }
    }
    std::uint64_t trailer_id = 0;
    if( towing ) {
        using namespace fp3d_multiplayer;
        trailer_id = trailer->realtime_entity_id;
        REQUIRE( trailer_id );
        REQUIRE( guest.wear_item( item( itype_id( "backpack" ) ), false ) );
        auto cord = guest.i_add( item( itype_id( "hd_tow_cable" ) ) );
        REQUIRE( cord );
        REQUIRE( cord.has_parent() );
        inventory_session server;
        for( bool second : { false, true } ) {
            {
                map &area = sim.guest_map( remote );
                const swap_map context( area );
                area.build_map_cache( 0, true );
                area.update_visibility_cache( 0 );
                inventory_snapshot panel;
                server.next_request = {};
                REQUIRE( panel.read( server.handle( guest, area, "open" ) ) );
                const auto row = std::find_if( panel.details.begin(), panel.details.end(),
                []( const auto &entry ) { return entry.sprite == "hd_tow_cable"; } );
                REQUIRE( row != panel.details.end() );
                REQUIRE( row->connect );
                REQUIRE( row->disconnect == second );
                panel.request( row - panel.details.begin(), "link" );
                server.next_request = {};
                server.handle( guest, area, panel.pending );
            }
            sim.step( 50ms, {} );
            REQUIRE( guest.activity.id().str() == "ACT_INVOKE_ITEM" );
            map &area = sim.guest_map( remote );
            const swap_map context( area );
            std::ostringstream options;
            JsonOut out( options );
            out.start_object();
            terrain.cabin.publish_links( guest, area, out );
            out.end_object();
            INFO( options.str() );
            const auto &sockets = terrain.cabin.sockets;
            using kind = vehicle_session::socket::kind;
            const auto at = guest.pos_abs() + point( second ? -1 : 1, 0 );
            const auto socket = std::find_if( sockets.begin(), sockets.end(), [&]( const auto &entry ) {
                return entry.position == at && entry.terminal == ( second ? kind::towed : kind::towing );
            } );
            REQUIRE( socket != sockets.end() );
            REQUIRE( socket->chassis == ( second ? trailer_id : car->realtime_entity_id ) );
            const auto command = R"({"sequence":)" + std::to_string( second ? 2 : 1 ) +
                                 R"(,"assignment":)" + std::to_string( guest.activity.realtime_work_id ) +
                                 R"(,"link":)" + std::to_string( socket - sockets.begin() + 1 ) + "}";
            REQUIRE( terrain.interact( guest, command, nullptr, nullptr, &sim ) );
            CHECK_FALSE( terrain.interact( guest, command, nullptr, nullptr, &sim ) );
            CHECK_FALSE( guest.activity );
            REQUIRE( static_cast<bool>( cord ) == !second );
        }
        REQUIRE( car->tow_data.get_towed() == trailer );
        REQUIRE( trailer->tow_data.get_towed_by() == car );
    }
    const auto controls = car->get_avail_parts( "CONTROLS" );
    REQUIRE( controls.begin() != controls.end() );
    primary.board_vehicle( ( *controls.begin() ).pos_bub( primary ), &guest );
    REQUIRE( guest.in_vehicle );
    guest.controlling_vehicle = true;
    car->is_locked = false;
    car->engine_on = true;
    const auto id = car->realtime_entity_id;
    const auto seat = passenger_seat( *car, guest );
    REQUIRE( id );
    REQUIRE( seat >= 0 );
    if( traffic ) {
        // Driver and passenger leave the primary map together. A parked vehicle
        // beyond its boundary must still stop them in their shared region.
        const auto fixed = observer.pos_abs();
        for( const auto &part : car->get_avail_parts( "SEAT" ) ) {
            const auto tile = part.pos_bub( primary );
            if( tile != guest.pos_bub( primary ) ) {
                primary.board_vehicle( tile, &passenger );
                break;
            }
        }
        const int other_seat = passenger_seat( *car, passenger );
        REQUIRE( other_seat >= 0 );
        REQUIRE( other_seat != seat );
        const tripoint_abs_ms at( edge.x() + 13, start.y(), start.z() );
        REQUIRE_FALSE( primary.inbounds( at ) );
        REQUIRE( view->inbounds( at ) );
        vehicle *parked = view->add_vehicle( vproto_id( "car" ), view->get_bub( at ),
                                            0_degrees, 100, 0, false );
        REQUIRE( parked );
        const on_out_of_scope clear_parked( [&] { view->destroy_vehicle( parked ); } );
        refresh_region( *view );
        const auto total_hp = []( const vehicle &v ) {
            int total = 0;
            for( int i = 0; i < v.part_count(); ++i ) {
                if( !v.part( i ).is_fake && !v.part( i ).removed ) {
                    total += v.part( i ).hp();
                }
            }
            return total;
        };
        const int hp = total_hp( *car ) + total_hp( *parked );
        bool crossed = false;
        bool hit = false;
        for( int t = 1; t <= 500 && !hit; ++t ) {
            player_command cmd;
            cmd.sequence = t;
            cmd.movement.y = car->velocity < 750 ? -1 : 0;
            const int before = car->velocity;
            sim.step( 50ms, { { remote, cmd } } );
            crossed |= !primary.inbounds( guest.pos_abs() ) && !primary.inbounds( passenger.pos_abs() );
            REQUIRE( host.pos_abs() == home );
            REQUIRE( observer.pos_abs() == fixed );
            REQUIRE( passenger_seat( *car, passenger ) == other_seat );
            REQUIRE( passenger_seat( *car, guest ) == seat );
            REQUIRE( car->get_driver( sim.guest_map( remote ) ) == &guest );
            REQUIRE( !passenger.controlling_vehicle );
            CAPTURE( at, car->pos_abs(), parked->pos_abs(), car->velocity, parked->velocity );
            REQUIRE( car->pos_abs().x() < at.x() );
            hit = before > 0 && car->velocity == 0;
        }
        CAPTURE( at, car->pos_abs(), parked->pos_abs(), car->velocity, parked->velocity );
        REQUIRE( crossed );
        REQUIRE( hit );
        CHECK( total_hp( *car ) + total_hp( *parked ) < hp );
        CHECK( car->realtime_entity_id == id );
        CHECK( sim.guest_map( remote ).realtime_vehicle_by_id( id ) == car );
        CHECK( sim.guest_map( companion ).realtime_vehicle_by_id( id ) == car );
        CHECK_FALSE( primary.realtime_vehicle_by_id( id ) );
        CHECK( primary.get_abs_sub() == map_origin );
        return;
    }
    const bool automatic = scenario == route_case::navigate || scenario == route_case::obstructed;
    const bool blocked = scenario == route_case::obstructed;
    CAPTURE( automatic, blocked );
    // The far side is loaded only by the driver. Keep real obstacles authoritative there.
    const tripoint_abs_ms obstacle( edge.x() + 10, start.y(), start.z() );
    const auto wall = view->get_bub( obstacle );
    const on_out_of_scope clear_wall( [&] {
        if( blocked ) {
            view->ter_set( wall, ter_id( "t_pavement" ) );
        }
    } );
    if( automatic ) {
        const swap_map context( sim.guest_map( remote ) );
        std::ostringstream message;
        JsonOut out( message );
        out.start_object();
        out.member( "sequence", 1 );
        out.member( "from", guest.pos_abs_omt() );
        out.member( "destination", target );
        out.member( "drive", id );
        out.end_object();
        REQUIRE( terrain.interact( guest, message.str(), nullptr, nullptr, &sim ) );
        REQUIRE( guest.activity.id().str() == "ACT_AUTODRIVE" );
        if( blocked ) {
            REQUIRE_FALSE( primary.inbounds( obstacle ) );
            view->ter_set( wall, ter_id( "t_wall" ) );
        }
    }
    // Stop beyond the loaded edge, leaving space for the trailer and braking.
    const int stop_at = towing ? std::max( edge.x() + 14, finish.x() - 13 ) : finish.x() - 5;
    bool straddled = false;
    int ticks = 0;
    for( ; ticks < 700 && ( automatic ? !!guest.activity : car->pos_abs().x() < stop_at );
         ++ticks ) {
        player_command command;
        command.sequence = ticks + 1;
        command.movement.y = automatic ? 0 : -1;
        sim.step( 50ms, { { remote, command } } );
        REQUIRE( passenger_seat( *car, guest ) == seat );
        REQUIRE( driven_vehicle( sim.guest_map( remote ), guest ) == car );
        if( towing ) {
            straddled |= !primary.inbounds( car->pos_abs() ) && primary.inbounds( trailer->pos_abs() );
            REQUIRE( car->tow_data.get_towed() == trailer );
            REQUIRE( trailer->tow_data.get_towed_by() == car );
        }
    }
    if( towing ) {
        REQUIRE( straddled );
        for( int i = 0; i < 60; ++i ) {
            player_command brake;
            brake.sequence = ++ticks;
            brake.movement.brake = true;
            sim.step( 50ms, { { remote, brake } } );
        }
        CHECK( car->velocity == 0 );
        CHECK( trailer->velocity == 0 );
        CHECK( trailer->realtime_entity_id == trailer_id );
        CHECK_FALSE( primary.inbounds( trailer->pos_abs() ) );
        CHECK_FALSE( primary.realtime_vehicle_by_id( trailer_id ) );
        CHECK( sim.guest_map( remote ).realtime_vehicle_by_id( trailer_id ) == trailer );
        CHECK( sim.guest_map( remote ).realtime_vehicle_by_id( id ) == car );
        CHECK( car->tow_data.get_towed() == trailer );
        CHECK( trailer->tow_data.get_towed_by() == car );
        CHECK( passenger_seat( *car, guest ) == seat );
    }
    CAPTURE( ticks, car->pos_abs(), guest.pos_abs(), car->velocity, finish );
    // A shifted primary map may end exactly at an OMT boundary. The wall and
    // the braking zone are always on the first OMT beyond the loaded edge.
    const auto braking_omt = project_to<coords::omt>( edge + tripoint_rel_ms::east );
    CHECK( car->pos_abs_omt() == ( blocked ? braking_omt : target ) );
    CHECK_FALSE( primary.inbounds( car->pos_abs() ) );
    CHECK_FALSE( primary.realtime_vehicle_by_id( id ) );
    CHECK( car->realtime_entity_id == id );
    CHECK( host.pos_abs() == home );
    CHECK( primary.get_abs_sub() == map_origin );
    CHECK_FALSE( host.activity );
    CHECK_FALSE( guest.activity );
    CHECK( guest.omt_path.empty() );
    if( automatic ) {
        CHECK( car->velocity == 0 );
        if( blocked ) {
            CHECK( car->pos_abs().x() < obstacle.x() );
            CHECK( view->ter( wall ) == ter_id( "t_wall" ) );
        } else {
            CHECK( rl_dist( car->pos_abs(), finish ) <= 4 );
        }
    }
}

TEST_CASE( "guest_overmap_walk_is_bound_to_personal_exploration", "[direct_lobby][mp_trip]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    map &area = get_map();
    avatar &host = get_avatar();
    host.setpos( area, tripoint_bub_ms( 60, 60, 0 ) );
    const auto origin = host.pos_abs();
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 76132 ) );
    guest.setpos( area, tripoint_bub_ms( 63, 63, 0 ) );
    const auto start = guest.pos_abs();
    const auto from = guest.pos_abs_omt();
    const auto middle = from + tripoint_rel_omt::east;
    const auto target = middle + tripoint_rel_omt::east;
    const auto end = midpoint( project_bounds<coords::ms>( target ) );
    const auto old_mid = overmap_buffer.ter( middle );
    const auto old_end = overmap_buffer.ter( target );
    const auto vision = overmap_buffer.seen( target );
    const on_out_of_scope cleanup( [&] {
        overmap_buffer.ter_set( middle, old_mid );
        overmap_buffer.ter_set( target, old_end );
    } );
    overmap_buffer.ter_set( middle, oter_str_id( "field" ).id() );
    overmap_buffer.ter_set( target, oter_str_id( "field" ).id() );
    for( int x = start.x(); x <= end.x() + 2; ++x ) {
        for( int y = std::min( end.y(), start.y() ) - 3; y <= std::max( end.y(), start.y() ) + 3; ++y ) {
            area.ter_set( area.get_bub( tripoint_abs_ms( x, y, 0 ) ), ter_id( "t_floor" ) );
        }
    }
    area.build_map_cache( 0, true );
    fp3d_multiplayer::peer_map terrain;
    terrain.surveyed.insert( from );
    avatar rejoined;
    native_player_simulation sim( *g, area, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    sim.set_room_work_clock( true );
    player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0, false, { &terrain.surveyed, &terrain.memory_dirty } ) );
    CHECK_FALSE( sim.guest_overmap_walk( host, target ) );
    CHECK_FALSE( sim.guest_overmap_walk( guest, target ) );
    terrain.surveyed.insert( target );
    CHECK_FALSE( sim.guest_overmap_walk( guest, target ) );
    terrain.surveyed.insert( middle );
    CHECK_FALSE( sim.guest_overmap_walk( guest, from ) );
    CHECK_FALSE( sim.guest_overmap_walk( guest, target + tripoint_rel_omt::above ) );
    const auto request = [&]( int seq, const tripoint_abs_omt &source ) {
        std::ostringstream buffer;
        JsonOut out( buffer );
        out.start_object();
        out.member( "sequence", seq );
        out.member( "from", source );
        out.member( "destination", target );
        out.end_object();
        terrain.next_action = {};
        return terrain.interact( guest, buffer.str(), nullptr, nullptr, &sim );
    };
    CHECK_FALSE( request( 1, middle ) );
    REQUIRE( request( 2, from ) );
    CHECK_FALSE( request( 2, from ) );
    player_command cmd;
    const auto advance = [&]( int count ) {
        for( int i = 0; i < count; ++i ) {
            ++cmd.sequence;
            sim.step( 50ms, { { remote, cmd } } );
        }
    };
    SECTION( "save after link timeout and reload the same character on a new connection" ) {
        using namespace fp3d_multiplayer;
        const bool last_segment = GENERATE( false, true );
        advance( 15 );
        if( last_segment ) {
            for( int i = 0; i < 850 && guest.pos_abs_omt() != target; ++i ) {
                advance( 1 );
            }
            REQUIRE( guest.pos_abs_omt() == target );
        }
        REQUIRE( sim.guest_work( remote ).walking_to == target );
        for( int i = 0; i < 12; ++i ) {
            sim.step( 50ms, {} );
        }
        const auto paused = guest.pos_abs();
        const auto fraction = guest.realtime_tile_position();
        REQUIRE( paused != start );
        REQUIRE( square_dist( paused, end ) > 2 );
        sim.step( 250ms, {} );
        CHECK( guest.pos_abs() == paused );
        CHECK( guest.realtime_tile_position() == fraction );
        sim.set_guest_active( remote, false );
        sim.release_guest_reservations( remote );
        const auto saved = sim.guest_work( remote );
        REQUIRE( saved.walking_to == target );
        const auto original = get_scenario();
        const on_out_of_scope reset( [original] { set_scenario( original ); } );
        set_scenario( scenario::generic() );
        guest.prof = profession::generic();
        guest.name = "Walking guest";
        character_record record;
        record.world = fp3d_identity::uuid();
        record.native_id = guest.getID().get_value();
        record.owner = "test:walker";
        record.name = guest.name;
        record.profession = guest.prof->ident().str();
        record.x = paused.x() + fraction[0];
        record.y = paused.y() + fraction[1];
        record.z = paused.z();
        const auto dir = PATH_INFO::user_dir_path() / ( "qa-walk-" + record.world );
        const auto folder = dir.get_unrelative_path();
        REQUIRE( std::filesystem::create_directory( folder ) );
        const on_out_of_scope remove( [&] {
            std::error_code ec;
            std::filesystem::remove_all( folder, ec );
        } );
        std::string scenario_id = get_scenario()->ident().str();
        REQUIRE( store_character( dir, record, &guest, scenario_id, nullptr, nullptr, &saved ) );
        terrain.memory_dirty = true;
        REQUIRE( terrain.save_memory( dir, record.id ) );
        sim.detach_guest( remote );
        terrain.surveyed.clear();
        REQUIRE( terrain.load_memory( dir, record.id ) );
        guest_work_checkpoint loaded;
        REQUIRE( restore_guest( dir, record, rejoined, scenario_id, nullptr, &loaded ) );
        REQUIRE( loaded.walking_to == target );
        REQUIRE( rejoined.pos_abs() == paused );
        rejoined.set_realtime_tile_position( fraction[0], fraction[1] );
        remote = player_id{ 3 };
        REQUIRE( sim.attach_guest( remote, rejoined, 0, false,
                                  { &terrain.surveyed, &terrain.memory_dirty }, &loaded ) );
        sim.set_guest_active( remote, false );
        CHECK( sim.guest_work( remote ).walking_to == target );
        sim.step( 200ms, {} );
        sim.set_guest_active( remote, true );
        sim.step( 100ms, {} );
        CHECK( rejoined.pos_abs() == paused );
        CHECK( rejoined.realtime_tile_position() == fraction );
        cmd.sequence = 0;
        advance( 850 );
        CHECK( square_dist( rejoined.pos_abs(), end ) <= 2 );
        CHECK_FALSE( sim.guest_work( remote ).walking_to );
        const auto done = sim.guest_work( remote );
        REQUIRE( store_character( dir, record, &rejoined, scenario_id, nullptr, nullptr, &done ) );
        avatar finished;
        REQUIRE( restore_guest( dir, record, finished, scenario_id, nullptr, &loaded ) );
        CHECK_FALSE( loaded.walking_to );
    }
    SECTION( "a short interruption requires a new command, not a duplicate" ) {
        advance( 12 );
        for( int i = 0; i < 12; ++i ) {
            sim.step( 50ms, {} );
        }
        const auto paused = guest.pos_abs();
        const auto fraction = guest.realtime_tile_position();
        REQUIRE( sim.guest_work( remote ).walking_to == target );
        for( int i = 0; i < 12; ++i ) {
            sim.step( 50ms, { { remote, cmd } } );
        }
        CHECK( guest.pos_abs() == paused );
        CHECK( guest.realtime_tile_position() == fraction );
        const auto before = Messages::size();
        advance( 850 );
        CHECK( square_dist( guest.pos_abs(), end ) <= 2 );
        const auto lines = Messages::recent_messages( Messages::size() - before );
        CHECK( std::none_of( lines.begin(), lines.end(), []( const auto &line ) {
            return line.second == _( "You have reached your destination." );
        } ) );
    }
    SECTION( "a suspended walk must still pass current checks" ) {
        advance( 10 );
        sim.set_guest_active( remote, false );
        auto saved = sim.guest_work( remote );
        REQUIRE( saved.walking_to == target );
        const auto before = guest.pos_abs();
        sim.detach_guest( remote );
        remote = player_id{ 3 };
        SECTION( "another character" ) {
            ++saved.character;
        }
        SECTION( "destination forgotten" ) {
            terrain.surveyed.erase( target );
        }
        SECTION( "intermediate tile forgotten" ) {
            terrain.surveyed.erase( middle );
        }
        SECTION( "cancel on the first frame" ) {
            cmd.combat.cancel_pressed = true;
        }
        SECTION( "the departure tile is now surrounded" ) {
            for( const auto &p : area.points_in_radius( area.get_bub( before ), 1 ) ) {
                if( p != area.get_bub( before ) ) {
                    area.ter_set( p, ter_id( "t_wall" ) );
                }
            }
        }
        REQUIRE( sim.attach_guest( remote, guest, 0, false,
                                  { &terrain.surveyed, &terrain.memory_dirty }, &saved ) );
        advance( 1 );
        cmd.combat.cancel_pressed = false;
        advance( 100 );
        CHECK( guest.pos_abs() == before );
        CHECK_FALSE( sim.guest_work( remote ).walking_to );
    }
    SECTION( "a local click replaces the map route and must not resume" ) {
        REQUIRE( sim.guest_travel( remote, start + point( 4, 0 ), false ) );
        sim.set_guest_active( remote, false );
        CHECK_FALSE( sim.guest_work( remote ).walking_to );
        sim.set_guest_active( remote, true );
        advance( 100 );
        CHECK( guest.pos_abs() == start );
    }
    SECTION( "absolute waypoints survive guest region changes" ) {
        advance( 850 );
        CHECK( guest.pos_abs_omt() == target );
        CHECK( square_dist( guest.pos_abs(), end ) <= 2 );
    }
    SECTION( "a manual step drops all remaining segments" ) {
        cmd.movement.y = 1;
        advance( 1 );
        cmd.movement.y = 0;
        advance( 40 );
        CHECK( guest.pos_abs() == start );
    }
    SECTION( "immediate cancellation bypasses the action cooldown" ) {
        terrain.next_action = std::chrono::steady_clock::now() + 250ms;
        REQUIRE( terrain.interact( guest, R"({"sequence":3,"stop_travel":true})", nullptr, nullptr, &sim ) );
        advance( 40 );
        CHECK( guest.pos_abs() == start );
    }
    SECTION( "a new wall cancels later segments too" ) {
        for( int y = -1; y <= 1; ++y ) {
            area.ter_set( area.get_bub( start ) + point( 1, y ), ter_id( "t_wall" ) );
        }
        advance( 50 );
        CHECK( guest.pos_abs() == start );
    }
    SECTION( "X stops the entire trip" ) {
        advance( 20 );
        const auto before = guest.pos_abs();
        REQUIRE( before != start );
        REQUIRE( terrain.interact( guest, R"({"sequence":3,"stop_travel":true})", nullptr, nullptr, &sim ) );
        advance( 40 );
        CHECK( guest.pos_abs() == before );
    }
    CHECK( host.pos_abs() == origin );
    CHECK_FALSE( sim.local_travel_active() );
    CHECK( overmap_buffer.seen( target ) == vision );
    CHECK_FALSE( sim.guest_work( remote ).walking_to );
    sim.detach_guest( remote );
}

TEST_CASE( "multiplayer_guest_context_walk_uses_independent_absolute_route", "[direct_lobby][mp_walk]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    map &area = get_map();
    avatar &host = get_avatar();
    host.setpos( area, tripoint_bub_ms( 60, 60, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 76131 ) );
    const tripoint_bub_ms start( 63, 60, 0 );
    guest.setpos( area, start );
    for( int i = 0; i <= 6; ++i ) {
        area.ter_set( start + point( i, 0 ), ter_id( "t_floor" ) );
    }
    area.build_map_cache( 0, true );
    native_player_simulation sim( *g, area, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const auto origin = host.pos_abs();
    const auto goal = area.get_abs( start + point( 3, 0 ) );
    const auto adjacent = area.get_abs( start + point( 1, 0 ) );
    fp3d_multiplayer::peer_map terrain;
    terrain.version = 2;
    auto &tile = terrain.cells[{ adjacent.x(), adjacent.y() }];
    tile.first = "t_floor";
    tile.changed_at = 2;
    const auto request = [&]( int seq, int version ) {
        std::ostringstream buffer;
        JsonOut out( buffer );
        out.start_object();
        out.member( "x", adjacent.x() );
        out.member( "y", adjacent.y() );
        out.member( "token", 0 );
        out.member( "sequence", seq );
        out.member( "version", version );
        out.member( "walk", true );
        out.end_object();
        return buffer.str();
    };
    std::optional<tripoint_abs_ms> destination;
    CHECK_FALSE( terrain.interact( guest, request( 1, 1 ), nullptr, &destination ) );
    tile.remembered = true;
    CHECK_FALSE( terrain.interact( guest, request( 2, 2 ), nullptr, &destination ) );
    tile.remembered = false;
    CHECK_FALSE( destination );
    REQUIRE( terrain.interact( guest, request( 3, 2 ), nullptr, &destination ) );
    CHECK( destination == adjacent );
    CHECK_FALSE( sim.guest_travel( remote, goal + tripoint::above ) );
    REQUIRE( sim.guest_travel( remote, goal ) );
    player_command cmd;
    cmd.movement.heading_degrees = 90;
    const auto advance = [&]( int count ) {
        for( int i = 0; i < count; ++i ) {
            ++cmd.sequence;
            sim.step( 50ms, { { remote, cmd } } );
        }
    };
    SECTION( "arrive without rotating the route with the camera" ) {
        advance( 80 );
        CHECK( guest.pos_abs() == goal );
        CHECK_FALSE( sim.guest_travel( remote, goal ) );
    }
    SECTION( "manual input cancels travel" ) {
        cmd.movement.y = 1;
        advance( 1 );
        cmd.movement.y = 0;
        advance( 80 );
        CHECK( guest.pos_abs() == area.get_abs( start ) );
    }
    SECTION( "new obstacles stop travel" ) {
        area.ter_set( start + point( 1, 0 ), ter_id( "t_wall" ) );
        advance( 3 );
        area.ter_set( start + point( 1, 0 ), ter_id( "t_floor" ) );
        advance( 80 );
        CHECK( guest.pos_abs() == area.get_abs( start ) );
    }
    CHECK( host.pos_abs() == origin );
    CHECK_FALSE( sim.local_travel_active() );
    sim.detach_guest( remote );
}

TEST_CASE( "multiplayer_native_combat_text_is_shared_once_per_witness", "[mp_view][mp_combat][mp_sct]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    const tripoint_bub_ms site( 65, 65, 0 );
    const bool from_host = GENERATE( true, false );
    CAPTURE( from_host );
    host.setpos( here, from_host ? site : site + point( 0, -3 ) );
    avatar guest;
    avatar observer;
    for( avatar *p : { &guest, &observer } ) {
        p->set_body();
        p->normalize();
        p->recalc_sight_limits();
    }
    guest.setID( character_id( 81117 ) );
    observer.setID( character_id( 81118 ) );
    guest.setpos( here, from_host ? site + point( 0, -3 ) : site );
    observer.setpos( here, site + point( 0, 3 ) );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    REQUIRE( sim.attach_guest( player_id{ 3 }, observer, 0 ) );
    const auto base = creature_frame::capture( observer, 1 );
    const auto other = creature_frame::capture( guest, 1 );
    const on_out_of_scope leave( [&] {
        sim.detach_guest( player_id{ 3 } );
        sim.detach_guest( player_id{ 2 } );
        SCT.vSCT.clear();
    } );
    avatar &actor = from_host ? host : guest;
    auto &enemy = spawn_test_monster( "mon_zombie", site + point::east );
    const override_option enable( "ANIMATION_SCT", "true" );
    SCT.vSCT.clear();
    peer_view client;
    peer_view second;
    REQUIRE( client.apply_creatures( base.encode( {} ) ) );
    REQUIRE( second.apply_creatures( other.encode( {} ) ) );
    const auto hurt = [&]() {
        actor.deal_damage( &enemy, bodypart_id( "torso" ), damage_instance( damage_type_id( "pure" ), 4 ) );
    };
    SECTION( "incoming damage details survive consecutive hits and do not replay" ) {
        {
            restore_on_out_of_scope restore_test( test_mode );
            test_mode = false;
            hurt();
            hurt();
        }
        const auto first = creature_frame::capture( observer, 2, &base );
        const auto own = creature_frame::capture( guest, 2, &other );
        REQUIRE( first.captions.size() == 2 );
        REQUIRE( own.captions.size() == 2 );
        CHECK( first.captions.front().part == "torso" );
        CHECK( first.captions.front().position == actor.pos_abs().xy().raw() );
        CHECK( first.captions.front().damage == 4 );
        CHECK( first.captions.front().quality == m_bad );
        const auto wire = first.encode( base );
        {
            restore_on_out_of_scope restore_test( test_mode );
            test_mode = false;
            REQUIRE( client.apply_creatures( wire ) );
            REQUIRE( second.apply_creatures( own.encode( other ) ) );
        }
        REQUIRE( SCT.vSCT.size() == 2 );
        REQUIRE( client.captions.vSCT.size() == 2 );
        REQUIRE( second.captions.vSCT.size() == 2 );
        CHECK( client.captions.vSCT.front().getText() == SCT.vSCT.front().getText() );
        CHECK( second.captions.vSCT.front().getText() == SCT.vSCT.front().getText() );
        CHECK_FALSE( client.apply_creatures( wire ) );
        CHECK( client.captions.vSCT.size() == 2 );
        CHECK( first.encode( {} ).find( "sct" ) == std::string::npos );
        CHECK( creature_frame::capture( observer, 3 ).encode( first ).find( "sct" ) == std::string::npos );
        client.caption_clock.advance( client.captions, 3s );
        CHECK( client.captions.vSCT.empty() );
    }
    SECTION( "outgoing critical and remaining health are localized by each witness" ) {
        restore_on_out_of_scope restore_test( test_mode );
        test_mode = false;
        share_combat_text( actor, enemy, 8, m_critical, {}, false );
        const auto frame = creature_frame::capture( observer, 2, &base );
        REQUIRE( frame.captions.size() == 1 );
        CHECK( frame.captions.front().position == enemy.pos_abs().xy().raw() );
        REQUIRE( client.apply_creatures( frame.encode( base ) ) );
        REQUIRE( second.apply_creatures( creature_frame::capture( guest, 2, &other ).encode( other ) ) );
        for( const auto *lines : { &SCT, &client.captions, &second.captions } ) {
            REQUIRE( lines->vSCT.size() == 2 );
            CHECK( std::count_if( lines->vSCT.begin(), lines->vSCT.end(), []( const auto &s ) {
                return s.getType() == "hp";
            } ) == 1 );
            CHECK( std::count_if( lines->vSCT.begin(), lines->vSCT.end(), []( const auto &s ) {
                return s.getMsgType() == m_critical || s.getMsgType( "second" ) == m_critical;
            } ) == 1 );
        }
    }
    SECTION( "unseen damage is never revealed after the observer returns" ) {
        observer.setpos( here, site + point( 0, MAX_VIEW_DISTANCE + 1 ) );
        hurt();
        observer.setpos( here, site + point( 0, 3 ) );
        CHECK( creature_frame::capture( observer, 2, &base ).captions.empty() );
        CHECK( creature_frame::capture( guest, 2, &other ).captions.size() == 1 );
    }
    SECTION( "native ranged hit independent of message suppression and host animations" ) {
        const bool messages = GENERATE( true, false );
        const auto before = enemy.get_hp();
        dealt_projectile_attack hit{};
        hit.proj.speed = 100;
        hit.proj.impact = damage_instance( damage_type_id( "pure" ), 8 );
        {
            const override_option silent( "ANIMATION_SCT", "false" );
            enemy.deal_projectile_attack( &here, &actor, hit, .55, messages );
        }
        REQUIRE( enemy.get_hp() < before );
        const auto event = creature_frame::capture( observer, 2, &base );
        REQUIRE( event.captions.size() == 1 );
        CHECK( event.captions.front().hp == enemy.get_hp() );
        CHECK( event.captions.front().damage == before - enemy.get_hp() );
        CHECK( creature_frame::capture( guest, 2, &other ).captions.size() == 1 );
        restore_on_out_of_scope restore_test( test_mode );
        test_mode = false;
        REQUIRE( client.apply_creatures( event.encode( base ) ) );
        REQUIRE( client.captions.vSCT.size() == 2 );
        REQUIRE( client.apply_creatures( R"({"tick":3,"z":1,"actors":[]})" ) );
        CHECK( client.captions.vSCT.empty() );
    }
    SECTION( "native continuous melee feedback is shared even outside host sight" ) {
        if( !from_host ) {
            host.setpos( here, site + point( 0, -60 ) );
        }
        actor.set_skill_level( skill_id( "melee" ), 10 );
        actor.set_skill_level( skill_id( "unarmed" ), 10 );
        const int before = enemy.get_hp();
        for( int i = 0; i < 12 && enemy.get_hp() == before; ++i ) {
            actor.melee_attack_continuous( enemy, false );
        }
        REQUIRE( enemy.get_hp() < before );
        const auto event = creature_frame::capture( observer, 2, &base );
        REQUIRE_FALSE( event.captions.empty() );
        CHECK( event.captions.front().position == enemy.pos_abs().xy().raw() );
        CHECK( event.captions.front().damage > 0 );
        CHECK( creature_frame::capture( guest, 2, &other ).captions.size() == event.captions.size() );
    }
    SECTION( "invalid body part rejects the whole delta" ) {
        CHECK_FALSE( client.apply_creatures( R"({"tick":2,"base":1,"z":0,"actors":[],"removed":[],
            "sct":[[1,2,3,4,0,70,1,"torso"],[1,2,3,4,0,70,1,"invalid_limb"]]})" ) );
        CHECK( client.creature_tick == 1 );
        CHECK( client.captions.vSCT.empty() );
    }
}

TEST_CASE( "multiplayer_projectiles_reach_visible_peers_once", "[mp_view][mp_combat][mp_traces]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    const tripoint_bub_ms site( 65, 65, 0 );
    const bool from_host = GENERATE( true, false );
    CAPTURE( from_host );
    host.setpos( here, from_host ? site : site + point( 0, -3 ) );
    avatar guest;
    avatar observer;
    for( avatar *p : { &guest, &observer } ) {
        p->set_body();
        p->normalize();
        p->recalc_sight_limits();
    }
    guest.setID( character_id( 81117 ) );
    observer.setID( character_id( 81118 ) );
    guest.setpos( here, from_host ? site + point( 0, -3 ) : site );
    observer.setpos( here, site + point( 0, 3 ) );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    REQUIRE( sim.attach_guest( player_id{ 3 }, observer, 0 ) );
    const auto base = creature_frame::capture( observer, 1 );
    const auto other = creature_frame::capture( guest, 1 );
    const auto first = here.get_abs( site );
    SECTION( "native shot with no target creature" ) {
        const player_id sender{ from_host ? 1u : 2u };
        avatar &shooter = from_host ? host : guest;
        shooter.recoil = 0;
        player_command command;
        command.sequence = 1;
        item held( itype_id( "glock_19" ) );
        held.ammo_set( itype_id( "9mm" ), 10 );
        shooter.set_wielded_item( held );
        REQUIRE( shooter.get_wielded_item()->ammo_remaining() == 10 );
        const auto origin = shooter.pos_abs();
        command.combat.primary_pressed = false;
        command.combat.aim_held = true;
        command.combat.aim_point = world_position{ origin.x() + 5.5, origin.y() + .5, origin.z() };
        for( int i = 0; i < 20; ++i ) {
            ++command.sequence;
            sim.step( 50ms, { { sender, command } } );
        }
        ++command.sequence;
        command.combat.primary_pressed = true;
        player_command release;
        release.sequence = command.sequence + 1;
        sim.step( 50ms, { { sender, command }, { sender, release } } );
        CHECK( shooter.get_wielded_item()->ammo_remaining() == 9 );
        const auto frame = creature_frame::capture( observer, 2, &base );
        const auto wire = frame.encode( base );
        peer_view client;
        REQUIRE( client.apply_creatures( base.encode( {} ) ) );
        REQUIRE( client.apply_creatures( wire ) );
        REQUIRE_FALSE( client.projectiles.empty() );
        const auto &fx = client.projectiles.front();
        CHECK( fx.type == fp3d_projectile_fx::kind::bullet );
        REQUIRE( fx.path.size() >= 2 );
        CHECK( fx.path.front() == first );
        CHECK( fx.path == frame.projectiles.front().path );
        CHECK_FALSE( client.apply_creatures( wire ) );
        CHECK( client.projectiles.size() == 1 );
        const auto next = creature_frame::capture( observer, 3, &frame );
        CHECK( next.encode( frame ).find( "traces" ) == std::string::npos );
        CHECK( frame.encode( {} ).find( "traces" ) == std::string::npos );
        const auto own = creature_frame::capture( guest, 2, &other );
        CHECK( own.encode( other ).find( "traces" ) != std::string::npos );
        CHECK( client.hits.empty() );
    }
    SECTION( "visibility is evaluated per witness when the effect occurs" ) {
        observer.add_effect( efftype_id( "blind" ), 1_minutes );
        observer.recalc_sight_limits();
        REQUIRE( observer.is_blind() );
        const auto east = first + point::east;
        record_projectile( { first, east, east + tripoint_rel_ms::above, east + point::east,
                             east + point( 2, 0 ) }, fp3d_projectile_fx::kind::bullet );
        observer.remove_effect( efftype_id( "blind" ) );
        observer.recalc_sight_limits();
        CHECK( creature_frame::capture( observer, 2, &base ).projectiles.empty() );
        const auto frame = creature_frame::capture( guest, 2, &other );
        REQUIRE( frame.projectiles.size() == 2 );
        CHECK( frame.projectiles.front().path.size() == 2 );
        CHECK( frame.projectiles.back().path.size() == 2 );
    }
    SECTION( "malformed paths reject the entire update" ) {
        peer_view client;
        REQUIRE( client.apply_creatures( base.encode( {} ) ) );
        CHECK_FALSE( client.apply_creatures(
                         R"({"tick":2,"base":1,"z":0,"actors":[],"traces":[[0,2,2,"5"],[0,1,1,"4"]]})" ) );
        CHECK( client.creature_tick == 1 );
        CHECK( client.projectiles.empty() );
    }
}

TEST_CASE( "remote_primary_input_uses_native_melee_with_an_independent_deadline",
           "[direct_lobby][mp_guest][mp_combat]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    auto &here = get_map();
    auto &host = get_avatar();
    const tripoint_bub_ms site( 65, 65, 0 );
    host.setpos( here, site + point( -5, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setpos( here, site );
    monster &target = spawn_test_monster( "mon_zombie", site + point::north );
    target.set_moves( -10000 );
    target.add_effect( efftype_id( "tied" ), 5_minutes );
    here.build_map_cache( 0, true );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    player_command command;
    command.sequence = 1;
    command.combat.primary_pressed = true;
    command.combat.heading_degrees = 0;
    guest.recoil = 0;
    const auto stamina = guest.get_stamina();
    SECTION( "a release arriving in the same tick keeps the original guest aim" ) {
        item held( itype_id( "glock_19" ) );
        held.ammo_set( itype_id( "9mm" ), 10 );
        guest.set_wielded_item( held );
        REQUIRE( guest.get_wielded_item()->ammo_remaining() == 10 );
        const auto origin = guest.pos_abs();
        command.combat.primary_pressed = false;
        command.combat.aim_held = true;
        command.combat.aim_point = world_position{ origin.x() + 5.5, origin.y() + .5, origin.z() };
        for( int i = 0; i < 20; ++i ) {
            ++command.sequence;
            sim.step( 50ms, { { remote, command } } );
        }
        REQUIRE( sim.guest_steadiness( remote ) );
        CHECK_FALSE( sim.aim_steadiness() );
        CHECK_FALSE( sim.local_attack_progress() );
        ++command.sequence;
        command.combat.primary_pressed = true;
        player_command release;
        release.sequence = command.sequence + 1;
        sim.step( 50ms, { { remote, command }, { remote, release } } );
        CHECK( guest.get_wielded_item()->ammo_remaining() == 9 );
        CHECK( sim.guest_attack_progress( remote ) );
        CHECK_FALSE( sim.local_attack_progress() );
        sim.step( 50ms, {} );
        CHECK_FALSE( sim.guest_steadiness( remote ) );
        CHECK( guest.get_wielded_item()->ammo_remaining() == 9 );
    }
    SECTION( "a stalled connection lowers the guest reticle" ) {
        guest.set_wielded_item( item( itype_id( "glock_19" ) ) );
        command.combat.primary_pressed = false;
        command.combat.aim_held = true;
        sim.step( 50ms, { { remote, command } } );
        REQUIRE( sim.guest_steadiness( remote ) );
        for( int i = 0; i < 10; ++i ) {
            sim.step( 50ms, {} );
        }
        CHECK_FALSE( sim.guest_steadiness( remote ) );
    }
    SECTION( "tap consumes only the guest action" ) {
        sim.step( 50ms, { { remote, command } } );
        CHECK( guest.recoil > 0 );
        CHECK( guest.get_stamina() < stamina );
        CHECK_FALSE( sim.local_attack_progress() );
        REQUIRE( sim.guest_attack_progress( remote ) );
        CHECK( *sim.guest_attack_progress( remote ) == 0.f );
        CHECK_FALSE( sim.player_input( remote )->combat.primary_pressed );
        guest.recoil = 0;
        ++command.sequence;
        sim.step( 50ms, { { remote, command } } );
        CHECK( guest.recoil == 0 );
        for( int i = 0; i < 35; ++i ) {
            sim.step( 50ms, {} );
        }
        sim.step( 50ms, { { remote, command } } );
        CHECK( guest.recoil == 0 );
    }
    SECTION( "facing away cannot hit the monster" ) {
        command.combat.heading_degrees = 180;
        sim.step( 50ms, { { remote, command } } );
        CHECK( guest.recoil == 0 );
        CHECK( guest.get_stamina() == stamina );
    }
    SECTION( "a stalled link releases a held action" ) {
        command.combat.primary_held = true;
        sim.step( 50ms, { { remote, command } } );
        REQUIRE( guest.recoil > 0 );
        guest.recoil = 0;
        for( int i = 0; i < 35; ++i ) {
            sim.step( 50ms, {} );
        }
        CHECK( guest.recoil == 0 );
        ++command.sequence;
        command.combat.primary_pressed = false;
        sim.step( 50ms, { { remote, command } } );
        CHECK( guest.recoil > 0 );
    }
    sim.detach_guest( remote );
}

TEST_CASE( "multiplayer_native_avatars_move_independently", "[direct_lobby][mp_guest]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 60, 60, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setpos( here, tripoint_bub_ms( 63, 60, 0 ) );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE_FALSE( sim.attach_guest( remote, host, 0 ) );
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    REQUIRE_FALSE( sim.attach_guest( remote, guest, 0 ) );
    const auto id = sim.player_input( remote )->entity;
    const auto start = sim.snapshot( remote, {} ).entities.at( id ).position;
    const auto local = sim.player_position();
    player_command cmd;
    cmd.sequence = 1;
    cmd.movement.x = 1;
    sim.step( 50ms, { { remote, cmd } } );
    const auto moved = sim.snapshot( remote, {} ).entities.at( id ).position;
    CHECK( moved.x > start.x );
    CHECK( moved.x < start.x + 1 );
    CHECK( sim.player_position() == local );
    cmd.movement.x = -1;
    sim.step( 50ms, { { remote, cmd } } );
    CHECK( sim.snapshot( remote, {} ).entities.at( id ).position.x > moved.x );
    for( int i = 0; i < 12; ++i ) {
        sim.step( 50ms, {} );
    }
    const auto stopped = sim.snapshot( remote, {} ).entities.at( id ).position;
    sim.step( 50ms, {} );
    CHECK( sim.snapshot( remote, {} ).entities.at( id ).position == stopped );
    guest.set_stamina( guest.get_stamina_max() );
    const int full = guest.get_stamina();
    cmd.movement.stance = movement_stance::run;
    for( int i = 0; i < 8; ++i ) {
        ++cmd.sequence;
        sim.step( 50ms, { { remote, cmd } } );
    }
    CHECK( guest.get_stamina() < full );
    cmd.movement.stance = movement_stance::walk;
    for( int i = 0; i < 80; ++i ) {
        ++cmd.sequence;
        sim.step( 50ms, { { remote, cmd } } );
    }
    CHECK( guest.pos_abs().x() > host.pos_abs().x() );
    CHECK( guest.pos_abs().x() < static_cast<int>( start.x ) );
    sim.detach_guest( remote );
    CHECK_FALSE( sim.player_input( remote ) );
    CHECK_FALSE( sim.snapshot( player_id{ 1 }, {} ).entities.count( id ) );
}

TEST_CASE( "multiplayer_spawn_rejects_unsafe_native_tiles", "[direct_lobby][mp_spawn]" )
{
    using namespace fp3d_multiplayer;
    clear_map();
    auto &here = get_map();
    const tripoint_bub_ms center( 60, 60, 0 );
    get_avatar().setpos( here, center );
    CHECK_FALSE( safe_spawn( here.get_abs( center ), {} ) );
    const auto tile = center + tripoint::east;
    const auto pos = here.get_abs( tile );
    here.ter_set( tile, ter_id( "t_floor" ) );
    REQUIRE( safe_spawn( pos, {} ) );
    CHECK_FALSE( safe_spawn( pos, { pos } ) );
    here.set_radiation( tile, 1 );
    CHECK_FALSE( safe_spawn( pos, {} ) );
    here.set_radiation( tile, 0 );
    here.furn_set( tile, furn_id( "f_chair" ) );
    CHECK_FALSE( safe_spawn( pos, {} ) );
    here.furn_set( tile, furn_id( "f_null" ) );
    here.ter_set( tile, ter_id( "t_wall" ) );
    CHECK_FALSE( safe_spawn( pos, {} ) );
    here.ter_set( tile, ter_id( "t_open_air" ) );
    CHECK_FALSE( safe_spawn( pos, {} ) );
    clear_map();
}

TEST_CASE( "multiplayer_item_claims_survive_a_guest_save_before_the_world_checkpoint",
           "[direct_lobby][mp_item]" )
{
    using namespace realtime;
    clear_map();
    clear_avatar();
    map &area = get_map();
    avatar &host = get_avatar();
    host.setpos( area, tripoint_bub_ms( 65, 65, 0 ) );
    const auto world = fp3d_identity::uuid();
    const auto dir = PATH_INFO::user_dir_path() / ( "qa-items-" + world );
    const auto folder = dir.get_unrelative_path();
    REQUIRE( std::filesystem::create_directory( folder ) );
    const on_out_of_scope cleanup( [&] {
        std::error_code ec;
        std::filesystem::remove_all( folder, ec );
    } );
    std::string saved;
    std::uint64_t root = 0;
    std::uint64_t contents = 0;
    std::uint64_t ceiling = 0;
    {
        native_player_simulation sim( *g, area, host, get_creature_tracker(), get_weather(),
                                      get_timed_events(), get_scent(), player_id{ 1 }, 30 );
        room_item_index ledger( sim );
        REQUIRE_FALSE( ledger.open( dir, "invalid" ) );
        REQUIRE( ledger.open( dir, world ) );
        item bottle( itype_id( "bottle_plastic" ) );
        REQUIRE( bottle.put_in( item( itype_id( "water_clean" ), calendar::turn, 2 ),
                                pocket_type::CONTAINER ).success() );
        avatar guest;
        guest.set_body();
        guest.normalize();
        guest.setID( character_id( 70708 ) );
        guest.setpos( area, host.pos_bub() + point::north );
        guest.set_wielded_item( bottle );
        REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
        REQUIRE( ledger.identify( guest ) );
        auto held = guest.get_wielded_item();
        REQUIRE( held );
        root = held->realtime_item_id;
        contents = held->only_item().realtime_item_id;
        REQUIRE( root != 0 );
        REQUIRE( contents > root );
        REQUIRE( ledger.find( root ) == &*held );
        CHECK( ledger.find( contents ) == &held->only_item() );
        const auto site = host.pos_bub( area ) + tripoint_rel_ms::south;
        vehicle *cart = area.add_vehicle( vproto_id( "shopping_cart" ), site, 0_degrees, 100, 0 );
        REQUIRE( cart );
        const auto cargo = area.veh_at( site ).cargo();
        REQUIRE( cargo );
        cargo->items().clear();
        REQUIRE( cart->add_item( area, cargo->part(), *held ) );
        item &ground = area.add_item_or_charges( site, item( itype_id( "rock" ) ) );
        auto *chunk = MAPBUFFER.lookup_submap( project_to<coords::sm>( area.get_abs( site ) ) );
        REQUIRE( chunk );
        REQUIRE( ledger.identify( *chunk ) );
        item &stored = *cargo->items().begin();
        REQUIRE( stored.realtime_item_id != 0 );
        CHECK( stored.realtime_item_id != root );
        CHECK( stored.only_item().realtime_item_id != contents );
        CHECK( ledger.find( ground.realtime_item_id ) == &ground );
        auto base = cart->part_base( cargo->part_index() );
        REQUIRE( base );
        CHECK( ledger.find( base->realtime_item_id ) == &*base );
        const auto cargo_id = stored.realtime_item_id;
        REQUIRE( ledger.identify( *chunk ) );
        CHECK( stored.realtime_item_id == cargo_id );
        item duplicate = *held;
        REQUIRE( ledger.identify( duplicate ) );
        CHECK( duplicate.realtime_item_id != root );
        CHECK( duplicate.only_item().realtime_item_id != contents );
        CHECK( ledger.find( root ) == &*held );
        auto split = duplicate.only_item().split( 1 );
        REQUIRE( ledger.identify( split ) );
        CHECK( split.realtime_item_id != duplicate.only_item().realtime_item_id );
        CHECK( split.realtime_item_id != contents );
        const auto previous = split.realtime_item_id;
        item transfer = split;
        split = item();
        CHECK_FALSE( ledger.find( previous ) );
        REQUIRE( ledger.identify( transfer ) );
        CHECK( transfer.realtime_item_id == previous );
        item collision( itype_id( "rock" ) );
        collision.realtime_item_id = host.realtime_entity_id();
        REQUIRE( ledger.identify( collision ) );
        CHECK( collision.realtime_item_id != host.realtime_entity_id() );
        REQUIRE( ledger.identify( guest ) );
        CHECK( held->realtime_item_id == root );
        std::ostringstream buffer;
        JsonOut out( buffer );
        held->serialize( out );
        saved = buffer.str();
        REQUIRE( saved.find( "realtime_item_id" ) != std::string::npos );
        ceiling = sim.checkpoint().simulation.last_entity;
        CHECK( ceiling >= collision.realtime_item_id );
        sim.detach_guest( player_id{ 2 } );
    }
    // Deliberately omit the previous checkpoint, as after a host crash.
    {
        native_player_simulation sim( *g, area, host, get_creature_tracker(), get_weather(),
                                      get_timed_events(), get_scent(), player_id{ 1 }, 30 );
        std::uint64_t floor = 0;
        REQUIRE( room_item_index::read_floor( dir, world, floor ) );
        CHECK( floor == ceiling );
        room_item_index wrong_world( sim );
        CHECK_FALSE( wrong_world.open( dir, fp3d_identity::uuid() ) );
        room_item_index ledger( sim );
        REQUIRE( ledger.open( dir, world ) );
        CHECK( sim.checkpoint().simulation.last_entity >= ceiling );
        item fresh( itype_id( "rock" ) );
        REQUIRE( ledger.identify( fresh ) );
        CHECK( fresh.realtime_item_id > ceiling );
        item restored;
        restored.deserialize( json_loader::from_string( saved ).get_object() );
        REQUIRE( ledger.identify( restored ) );
        CHECK( restored.realtime_item_id == root );
        CHECK( restored.only_item().realtime_item_id == contents );
        CHECK( ledger.find( contents ) == &restored.only_item() );
    }
}

TEST_CASE( "multiplayer_host_creates_and_restores_guest", "[direct_lobby][mp_guest]" )
{
    using namespace fp3d_multiplayer;
    const auto original = get_scenario();
    const on_out_of_scope reset( [original] { set_scenario( original ); } );
    set_scenario( scenario::generic() );
    avatar draft;
    draft.prof = profession::generic();
    draft.name = "Guest";
    draft.set_body();
    draft.str_max = draft.dex_max = draft.int_max = draft.per_max = 8;
    draft.set_base_age( 25 );
    draft.set_base_height( 172 );
    const auto pos = get_avatar().pos_abs() + point( 1, 0 );
    const auto choices = guest_choices( draft );
    draft.str_max = 800;
    CHECK_FALSE( create_guest_avatar( json_loader::from_string( guest_choices( draft ) ).get_object(), pos ) );
    auto player = create_guest_avatar( json_loader::from_string( choices ).get_object(), pos );
    REQUIRE( player );
    CHECK( player->pos_abs() == pos );
    CHECK( player->str_max == 8 );
    CHECK( player->name == "Guest" );
    CHECK_FALSE( player->is_dead_state() );
    CHECK( player->getID() != get_avatar().getID() );
    character_record record;
    record.world = fp3d_identity::uuid();
    record.native_id = player->getID().get_value();
    record.owner = "test:guest";
    record.name = player->name;
    record.profession = player->prof->ident().str();
    const auto dir = PATH_INFO::user_dir_path() / ( "qa-guest-" + record.world );
    const auto folder = dir.get_unrelative_path();
    REQUIRE( std::filesystem::create_directory( folder ) );
    const on_out_of_scope cleanup( [&] {
        std::error_code ec;
        std::filesystem::remove_all( folder, ec );
    } );
    fp3d_inventory::hotbar bar;
    const int local_slot = fp3d_inventory::active_slot();
    const int assigned = ( local_slot + 1 ) % 8;
    {
        const fp3d_inventory::scoped_hotbar use( bar );
        const auto items = player->top_items_loc();
        REQUIRE_FALSE( items.empty() );
        fp3d_inventory::assign_slot( assigned, items.front() );
        REQUIRE( fp3d_inventory::select_slot( assigned, *player ) );
    }
    CHECK( fp3d_inventory::active_slot() == local_slot );
    REQUIRE( store_character( dir, record, player.get(), get_scenario()->ident().str(), &bar ) );
    std::string sc;
    avatar copy;
    auto other = record;
    other.owner = "test:wrong";
    CHECK_FALSE( restore_guest( dir, other, copy, sc ) );
    fp3d_inventory::hotbar restored;
    SECTION( "newer guest records are not loaded or overwritten" ) {
        const auto path = folder / "multiplayer" / ( record.id + ".guest.json" );
        std::ifstream in( path, std::ios::binary );
        std::string data( ( std::istreambuf_iterator<char>( in ) ), std::istreambuf_iterator<char>() );
        in.close();
        const auto key = data.find( "\"savegame_loading_version\"" );
        REQUIRE( key != std::string::npos );
        const auto n = data.find_first_of( "0123456789", key );
        REQUIRE( n != std::string::npos );
        data.replace( n, std::to_string( savegame_version ).size(), std::to_string( savegame_version + 1 ) );
        std::ofstream( path, std::ios::binary ) << data;
        CHECK_FALSE( restore_guest( dir, record, copy, sc, &restored ) );
        CHECK_FALSE( store_character( dir, record, player.get(), get_scenario()->ident().str(), &bar ) );
    }
    SECTION( "guest work timing is optional and stored with the avatar" ) {
        realtime::guest_work_checkpoint clock;
        clock.assignment = 7;
        REQUIRE( restore_guest( dir, record, copy, sc, &restored, &clock ) );
        CHECK( clock.assignment == 0 );
        player->activity = player_activity( activity_id( "ACT_WAIT" ), 2000 );
        player->activity.realtime_work_id = 42;
        player->activity.moves_left = 1550;
        clock = { record.native_id, 42, "ACT_WAIT", 1550, 2000, 450, 4500, 23, 17 };
        REQUIRE( store_character( dir, record, player.get(), sc, &bar, nullptr, &clock ) );
        avatar rejoined;
        realtime::guest_work_checkpoint loaded;
        REQUIRE( restore_guest( dir, record, rejoined, sc, &restored, &loaded ) );
        CHECK( loaded.character == record.native_id );
        CHECK( loaded.assignment == 42 );
        CHECK( loaded.assignment == rejoined.activity.realtime_work_id );
        CHECK( loaded.activity == rejoined.activity.id().str() );
        CHECK( loaded.moves_left == rejoined.activity.moves_left );
        CHECK( loaded.moves_total == rejoined.activity.moves_total );
        CHECK( loaded.age_ms == 450 );
        CHECK( loaded.paid_ms == 4500 );
        CHECK( loaded.partial_ms == 23 );
        CHECK( loaded.credit == 17 );
    }
    SECTION( "a guest loads independently of the active host format" ) {
        const int previous_version = savegame_loading_version;
        const on_out_of_scope reset_version( [previous_version] {
            savegame_loading_version = previous_version;
        } );
        savegame_loading_version = 33;
        REQUIRE( restore_guest( dir, record, copy, sc, &restored ) );
        CHECK( savegame_loading_version == 33 );
        savegame_loading_version = previous_version;
        CHECK( restored.active == assigned );
        REQUIRE( restored.items[assigned] );
        CHECK( copy.has_item( *restored.items[assigned] ) );
        CHECK( fp3d_inventory::active_slot() == local_slot );
        CHECK( sc == get_scenario()->ident().str() );
        CHECK( copy.getID() == player->getID() );
        CHECK( copy.pos_abs() == pos );
        CHECK( copy.name == player->name );
        CHECK( copy.cash == player->cash );
        CHECK( player->get_stamina() == player->get_stamina_max() );
        CHECK( copy.get_stamina() == player->get_stamina() );
        CHECK( copy.worn.size() == player->worn.size() );

        player->set_part_hp_cur( bodypart_id( "torso" ), 0 );
        REQUIRE( settle_death( *player, get_map(), true ) );
        record.awaiting_respawn = true;
        REQUIRE( store_character( dir, record, player.get(), sc, &bar ) );
        avatar awaiting;
        auto stale = record;
        stale.awaiting_respawn = false;
        CHECK_FALSE( restore_guest( dir, stale, awaiting, sc ) );
        REQUIRE( restore_guest( dir, record, awaiting, sc, &restored ) );
        CHECK( awaiting.getID() == player->getID() );
        CHECK( awaiting.is_dead_state() );
        CHECK( awaiting_respawn( awaiting ) );
        CHECK( awaiting.worn.size() == copy.worn.size() );
        REQUIRE( recover_for_respawn( awaiting ) );
        record.awaiting_respawn = false;
        REQUIRE( store_character( dir, record, &awaiting, sc, &restored ) );
        avatar back;
        REQUIRE( restore_guest( dir, record, back, sc ) );
        CHECK_FALSE( awaiting_respawn( back ) );
        CHECK_FALSE( back.is_dead_state() );
        CHECK( back.getID() == player->getID() );
    }
}

TEST_CASE( "solo_realtime_death_survives_reload_and_respawns_once", "[solo_respawn]" )
{
    using namespace fp3d_multiplayer;
    const bool keep = GENERATE( false, true );
    CAPTURE( keep );
    clear_map();
    clear_avatar();
    auto &area = get_map();
    auto &who = get_avatar();
    const tripoint_bub_ms site( 65, 65, 0 );
    who.setpos( area, site );
    const auto origin = who.pos_abs() + point::east;
    const auto id = who.getID();
    who.set_wielded_item( item( itype_id( "apple" ) ) );
    who.set_part_hp_cur( bodypart_id( "torso" ), 0 );
    REQUIRE( settle_death( who, area, keep ) );
    std::ostringstream saved;
    {
        JsonOut out( saved );
        who.serialize( out );
    }
    who = avatar();
    who.deserialize( json_loader::from_string( saved.str() ).get_object() );
    REQUIRE( awaiting_respawn( who ) );
    REQUIRE( who.is_dead_state() );
    REQUIRE( settle_death( who, area, keep ) );
    CHECK( area.i_at( site ).size() == ( keep ? 0 : 1 ) );
    const realtime::player_id local{ 1 };
    realtime::native_player_simulation sim( *g, area, who, get_creature_tracker(), get_weather(),
                                            get_timed_events(), get_scent(), local, 50 );
    const auto landing = find_respawn( area, origin, {} );
    REQUIRE( landing );
    REQUIRE( sim.respawn_player( local, *landing ) );
    CHECK_FALSE( sim.respawn_player( local, *landing ) );
    CHECK_FALSE( awaiting_respawn( who ) );
    CHECK_FALSE( who.is_dead_state() );
    CHECK( who.getID() == id );
    CHECK( who.pos_abs() == *landing );
    CHECK( who.has_amount( itype_id( "apple" ), 1 ) == keep );
}

TEST_CASE( "room_respawn_rechecks_occupancy_and_resets_old_commands", "[direct_lobby][mp_respawn]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    map &area = get_map();
    auto &host = get_avatar();
    const tripoint_bub_ms center( 65, 65, 0 );
    host.setpos( area, center );
    const auto origin = host.pos_abs();
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setpos( area, center + point( 4, 0 ) );
    guest.set_part_hp_cur( bodypart_id( "torso" ), 0 );
    REQUIRE( settle_death( guest, area, true ) );
    const player_id local{ 1 };
    const player_id remote{ 2 };
    native_player_simulation sim( *g, area, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), local, 30 );
    REQUIRE_FALSE( sim.attach_guest( remote, guest, 0 ) );
    REQUIRE( sim.attach_guest( remote, guest, 0, true ) );
    player_command old;
    old.sequence = 77;
    old.movement.x = 1;
    old.combat.primary_held = true;
    sim.step( 50ms, { { remote, old } } );
    CHECK_FALSE( sim.respawn_player( remote, origin ) );
    CHECK( awaiting_respawn( guest ) );
    const auto at = origin + point::east;
    REQUIRE( sim.respawn_player( remote, at ) );
    CHECK( guest.pos_abs() == at );
    CHECK_FALSE( guest.is_dead_state() );
    CHECK_FALSE( sim.respawn_player( remote, origin + point::west ) );
    REQUIRE( sim.player_input( remote ) );
    CHECK( sim.player_input( remote )->acknowledged_sequence == 77 );
    CHECK( sim.player_input( remote )->movement.x == 0 );
    CHECK_FALSE( sim.player_input( remote )->combat.primary_held );
    sim.step( 50ms, { { remote, old } } );
    CHECK( sim.player_input( remote )->movement.x == 0 );
    CHECK_FALSE( sim.guest_attack_progress( remote ) );
    host.set_part_hp_cur( bodypart_id( "torso" ), 0 );
    REQUIRE( settle_death( host, area, true ) );
    CHECK_FALSE( sim.respawn_player( local, at ) );
    REQUIRE( sim.respawn_player( local, origin + point::south ) );
    CHECK_FALSE( host.is_dead_state() );
    CHECK( host.pos_abs() == origin + point::south );
    CHECK( guest.pos_abs() == at );
    sim.detach_guest( remote );
}

TEST_CASE( "multiplayer_origin_and_strict_spawn_radius", "[direct_lobby][mp_spawn]" )
{
    using namespace fp3d_multiplayer;
    const auto dir = PATH_INFO::user_dir_path() / ( "qa-origin-" + fp3d_identity::uuid() );
    const auto folder = dir.get_unrelative_path();
    REQUIRE( std::filesystem::create_directory( folder ) );
    const on_out_of_scope cleanup( [&] {
        std::error_code ec;
        std::filesystem::remove( folder / "multiplayer.origin.json", ec );
        std::filesystem::remove( folder, ec );
    } );
    const tripoint_abs_ms origin( -18, 482, -2 );
    const tripoint_abs_ms boundary( -15, 482, -2 );
    CHECK_FALSE( world_origin( dir ) );
    REQUIRE( remember_origin( dir, origin ) );
    REQUIRE( remember_origin( dir, boundary ) );
    CHECK( world_origin( dir ) == origin );
    int visited = 0;
    const auto none = nearest_spawn( origin, [&]( const tripoint_abs_ms &p ) {
        ++visited;
        const int dx = p.x() - origin.x();
        const int dy = p.y() - origin.y();
        return p.z() != origin.z() || dx * dx + dy * dy > 9;
    } );
    CHECK_FALSE( none );
    CHECK( visited == 29 );
    CHECK( nearest_spawn( origin, [&]( const auto &p ) { return p == boundary; } ) == boundary );
    CHECK( nearest_spawn( origin, []( const auto & ) { return true; } ) == origin );
}

TEST_CASE( "multiplayer_loading_refreshes_changed_data_without_a_modal", "[mp_data_cache]" )
{
    namespace fs = std::filesystem;
    const auto dir = fs::u8path( PATH_INFO::user_dir() ) / ( "mp-data-" + fp3d_identity::uuid() );
    REQUIRE( fs::create_directory( dir ) );
    const auto path = dir / "json" / "med.json";
    const auto cache = dir / "cache";
    const auto entries = cache / "json";
    const on_out_of_scope cleanup( [&] {
        std::error_code ec;
        fs::remove( path, ec );
        fs::remove( path.parent_path(), ec );
        for( const auto &file : fs::directory_iterator( entries, ec ) ) {
            if( file.path().extension() == ".fb" ) {
                fs::remove( file.path(), ec );
            }
        }
        fs::remove( entries, ec );
        fs::remove( cache, ec );
        fs::remove( dir, ec );
    } );
    REQUIRE( fs::create_directory( path.parent_path() ) );
    REQUIRE( fs::create_directories( entries ) );
    const auto stamp = fs::file_time_type::clock::now();
    const auto write = [&]( const char *data, int revision ) {
        std::ofstream out( path );
        out << data;
        out.close();
        REQUIRE( out.good() );
        fs::last_write_time( path, stamp + std::chrono::seconds( revision ) );
    };
    const auto read = [&]() {
        flexbuffer_cache reader( cache, dir );
        const auto parsed = reader.parse_and_cache( path );
        const auto &storage = parsed->get_storage();
        return flexbuffers::GetRoot( storage->data(), storage->size() ).AsMap()["revision"].AsInt32();
    };
    write( R"({"revision":1})", 1 );
    REQUIRE( read() == 1 );
    REQUIRE_FALSE( fs::is_empty( entries ) );
    const auto old = fs::directory_iterator( entries )->path();
    write( R"({"revision":2})", 2 );
    CHECK( read() == 2 );
    CHECK_FALSE( fs::exists( old ) );
    REQUIRE_FALSE( fs::is_empty( entries ) );
    CHECK( read() == 2 );
    write( R"({"revision":})", 3 );
    CHECK_THROWS_AS( read(), JsonError );
    CHECK( fs::is_empty( entries ) );
}

TEST_CASE( "multiplayer_identity_is_persistent_and_verifies_each_challenge", "[direct_lobby][mp_identity]" )
{
    using namespace fp3d_identity;
    const auto token = uuid();
    REQUIRE( valid_uuid( token ) );
    const auto dir = std::filesystem::u8path( PATH_INFO::user_dir() ) / ( "cdda-mp-" + token );
    REQUIRE( std::filesystem::create_directory( dir ) );
    const on_out_of_scope cleanup( [&] {
        std::error_code ec;
        std::filesystem::remove( dir / "multiplayer.key", ec );
        std::filesystem::remove( dir / "multiplayer.uuid", ec );
        std::filesystem::remove( dir, ec );
    } );
    const auto world = world_uuid( dir );
    REQUIRE( valid_uuid( world ) );
    CHECK( world == world_uuid( dir ) );
    CHECK( world != token );
    CHECK_FALSE( valid_uuid( world + "x" ) );
    CHECK_FALSE( valid_uuid( "00000000-0000-0000-0000-000000000000" ) );
    credential original;
    REQUIRE( original.open( dir ) );
    const auto pub = original.id();
    const auto challenge = world + "\n" + token;
    const auto proof = original.sign( challenge );
    REQUIRE_FALSE( proof.empty() );
    original.clear();
    CHECK( original.id().empty() );
    CHECK( original.sign( challenge ).empty() );
    credential restored;
    REQUIRE( restored.open( dir ) );
    CHECK( restored.id() == pub );
    CHECK( verify( restored.id(), challenge, proof ) );
    CHECK_FALSE( verify( restored.id(), world + "\n" + uuid(), proof ) );
    CHECK_FALSE( verify( restored.id(), challenge, proof.substr( 1 ) ) );
    CHECK_FALSE( verify( std::string( 128, '0' ), challenge, proof ) );
    CHECK_FALSE( verify( pub, challenge, std::string( 128, 'z' ) ) );

    SECTION( "corrupt credentials and world IDs are not silently replaced" ) {
        std::ofstream( dir / "multiplayer.key", std::ios::binary ) << "bad";
        std::ofstream( dir / "multiplayer.uuid", std::ios::binary ) << "bad";
        CHECK_FALSE( restored.open( dir ) );
        CHECK( restored.id().empty() );
        CHECK( world_uuid( dir ).empty() );
        CHECK( std::filesystem::file_size( dir / "multiplayer.key" ) == 3 );
        CHECK( std::filesystem::file_size( dir / "multiplayer.uuid" ) == 3 );
    }
}

TEST_CASE( "multiplayer_character_ownership_survives_rename_and_reopen", "[direct_lobby][mp_identity]" )
{
    using namespace fp3d_multiplayer;
    const auto world = fp3d_identity::uuid();
    REQUIRE( fp3d_identity::valid_uuid( world ) );
    std::string name = "qa-mp-" + world;
#if defined(_WIN32)
    if( GENERATE( false, true ) ) {
        // The record fits in MAX_PATH but even a one-digit PID suffix does not.
        const auto probe = PATH_INFO::user_dir_path() / name / "multiplayer" / ( world + ".guest.json" );
        const auto length = std::filesystem::absolute( probe.get_unrelative_path() ).native().size();
        if( length < 254 ) {
            name.append( 254 - length, 'x' );
        }
    }
#endif
    const auto dir = PATH_INFO::user_dir_path() / name;
    const auto folder = dir.get_unrelative_path();
    REQUIRE( std::filesystem::create_directory( folder ) );
    const on_out_of_scope cleanup( [&] {
        std::error_code ec;
        std::filesystem::remove_all( folder, ec );
    } );

    character_record a;
    a.world = world;
    a.owner = "test:a";
    a.nickname = "same";
    a.name = "测试员";
    a.profession = "unemployed";
    a.native_id = 10;
    a.x = -27.75;
    a.y = 128.125;
    a.z = -3;
    a.heading = 176.25;
    a.last_played = 20000000000LL;
    a.seat = realtime::saved_seat{ 30000000000ULL, 147, .25, -.375 };
    REQUIRE( store_character( dir, a ) );
    REQUIRE( fp3d_identity::valid_uuid( a.id ) );
    const auto seated = guest_character( dir, world, a.owner, a.id );
    REQUIRE( seated );
    REQUIRE( seated->seat );
    CHECK( seated->seat->chassis == a.seat->chassis );
    CHECK( seated->seat->part == a.seat->part );
    CHECK( seated->seat->forward == Approx( .25 ) );
    CHECK( seated->seat->right == Approx( -.375 ) );
    a.seat->right = 30;
    CHECK_FALSE( store_character( dir, a ) );
    a.seat.reset();
    auto b = a;
    b.owner = "test:b";
    CHECK_FALSE( store_character( dir, b ) );
    b.id.clear();
    b.native_id = 11;
    REQUIRE( store_character( dir, b ) );
    CHECK( a.id != b.id );
    CHECK_FALSE( guest_character( dir, world, b.owner, a.id ) );
    CHECK_FALSE( guest_character( dir, fp3d_identity::uuid(), a.owner, a.id ) );
    CHECK_FALSE( guest_character( dir, world, a.owner, "../" + a.id ) );
    auto host = a;
    host.host = true;
    host.id.clear();
    host.native_id = 1;
    REQUIRE( store_character( dir, host ) );
    CHECK_FALSE( guest_character( dir, world, a.owner, host.id ) );
    const auto host_id = host.id;
    host.id.clear();
    REQUIRE( store_character( dir, host ) );
    CHECK( host.id == host_id );
    auto second = a;
    second.id.clear();
    second.native_id = 12;
    second.last_played--;
    REQUIRE( store_character( dir, second ) );
    a.nickname = "renamed";
    a.awaiting_respawn = true;
    REQUIRE( store_character( dir, a ) );
    const auto rows = guest_characters( dir, world, a.owner );
    REQUIRE( rows.size() == 2 );
    CHECK( rows[0].id == a.id );
    CHECK( rows[1].id == second.id );
    CHECK( rows[0].nickname == "renamed" );
    CHECK( rows[0].awaiting_respawn );
    CHECK( rows[0].last_played == a.last_played );
    CHECK( rows[0].x == a.x );
    CHECK( rows[0].y == a.y );
    CHECK( rows[0].z == a.z );
    CHECK( rows[0].heading == a.heading );
    CHECK( guest_characters( dir, world, b.owner ).size() == 1 );
    const auto saved = folder / "multiplayer";
    CHECK( std::distance( std::filesystem::directory_iterator( saved ),
                          std::filesystem::directory_iterator() ) == 4 );
}

TEST_CASE( "multiplayer_datagram_loss_excludes_duplicates_and_counts_missing_bursts",
           "[direct_lobby][mp_channel]" )
{
    using namespace fp3d_net;
    channel peer;
    const auto &stats = peer.statistics();
    peer.record_probe( "" );
    peer.record_probe( "MP4junk" );
    peer.record_probe( channel::probe( 0, false ) );
    CHECK( stats.datagrams == 0 );
    peer.record_probe( channel::probe( 3, false ) );
    peer.record_probe( channel::probe( 1, false ) );
    peer.record_probe( channel::probe( 3, false ) );
    CHECK( stats.datagrams == 0 );
    peer.record_probe( channel::probe( 8, true ) );
    CHECK( stats.datagrams == 4 );
    CHECK( stats.missing == 2 );
    peer.record_probe( channel::probe( 2, false ) );
    CHECK( stats.missing == 1 );
    peer.record_probe( channel::probe( 8, false ) );
    peer.record_probe( channel::probe( 8, true ) );
    CHECK( stats.missing == 1 );
    peer.record_probe( channel::probe( 80, true ) );
    CHECK( stats.datagrams == 64 );
    CHECK( stats.missing == 64 );
    peer.record_probe( channel::probe( 3, false ) );
    CHECK( stats.missing == 64 );
    for( int i = 13; i <= 76; ++i ) {
        peer.record_probe( channel::probe( i, false ) );
    }
    CHECK( stats.missing == 0 );
    CHECK_FALSE( peer.receive() );
    CHECK( peer.next_packet().empty() );
    CHECK( stats.late == 0 );
    CHECK( stats.received == 0 );
}

TEST_CASE( "hybrid_binary_batches_are_bounded_and_complete", "[mp_channel][mp_hybrid]" )
{
    using namespace fp3d_net;
    const auto server = fp3d_lan::parse_server( "games.example.test:39876", 27580 );
    REQUIRE( server );
    CHECK( server->port == 39876 );
    CHECK( server->ip == "games.example.test" );
    CHECK( fp3d_lan::parse_server( "localhost", 41900 )->port == 41900 );
    for( const auto &bad : { "", "host:0", "127.0.0.256", "a..b", "-hyphen", "host:65536",
                             "127.0.0.1:2:3", "0.0.0.0", "224.0.0.1", "a.b/c", "host:" } ) {
        CHECK_FALSE( fp3d_lan::parse_server( bad, 27580 ) );
    }
    held_motion held{ 953, 92, -1, 1, 1, true, -138.26 };
    auto data = encode_input( held );
    REQUIRE( data.size() == 22 );
    const auto intent = decode_input( data );
    REQUIRE( intent );
    CHECK( intent->sequence == 953 );
    CHECK( intent->version == 92 );
    CHECK( intent->camera == Approx( -138.26 ) );
    CHECK( intent->brake );
    CHECK( intent->x == -1 );
    CHECK_FALSE( decode_input( data + "x" ) );
    data[16] = 3;
    CHECK_FALSE( decode_input( data ) );
    for( auto type : { fast_kind::players, fast_kind::actors, fast_kind::vehicles } ) {
        motion_batch batch;
        motion m;
        m.id = 13;
        m.x = -9137281.573;
        m.y = 5732183.123;
        m.z = -4;
        m.left = true;
        m.heading = 350;
        m.vx = -10.25;
        m.pivot_y = -5;
        batch.rows.push_back( m );
        const auto bytes = encode_motion( type, batch );
        const auto read = decode_motion( type, bytes );
        REQUIRE( read );
        REQUIRE( read->rows.size() == 1 );
        const auto &p = read->rows.front();
        CHECK( std::abs( p.x - m.x ) < .001 );
        CHECK( std::abs( p.y - m.y ) < .001 );
        CHECK( p.z == -4 );
        CHECK( p.left );
        if( type != fast_kind::actors ) {
            CHECK( p.heading == Approx( -10 ) );
            CHECK( p.vx == Approx( -10.25 ) );
        } else {
            CHECK( p.vx == -1 );
            CHECK( p.vy == 0 );
            auto bad = bytes;
            bad.back() = 6;
            CHECK_FALSE( decode_motion( type, bad ) );
            batch.rows.resize( 48, m );
            const auto full = encode_motion( type, batch );
            CHECK( full.size() == 1056 );
            REQUIRE( decode_motion( type, full ) );
            CHECK( decode_motion( type, full )->rows.size() == 48 );
        }
        if( type == fast_kind::vehicles ) {
            CHECK( p.pivot_y == -5 );
        }
        for( size_t i = 0; i < bytes.size(); ++i ) {
            CHECK_FALSE( decode_motion( type, bytes.substr( 0, i ) ) );
        }
        batch.rows.resize( 49, m );
        CHECK( encode_motion( type, batch ).empty() );
    }
}

TEST_CASE( "hybrid_motion_never_supersedes_reliable_lifecycle", "[mp_channel][mp_hybrid]" )
{
    using namespace fp3d_multiplayer;
    using namespace fp3d_net;
    peer_view view;
    const auto reliable = [&]( int tick, const std::string &layer ) {
        return view.apply_poses( "{\"tick\":" + std::to_string( tick ) +
                                 R"(,"version":49,"players":[{"id":3,"x":2,"y":4,"z":0,"name":"QA","left":false,"layers":[")" +
                                 layer + R"("],"posture":0}]})" );
    };
    REQUIRE( reliable( 2, "player_male" ) );
    motion_batch batch;
    batch.ack = 21;
    batch.rows.push_back( motion{ 3, 3.25, 4, 0, true, peer_pose::running | peer_pose::dead } );
    batch.rows.push_back( motion{ 4, 5, 5 } );
    view.apply_fast( { fast_kind::players, 6, encode_motion( fast_kind::players, batch ) }, 20 );
    REQUIRE( view.players.size() == 1 );
    CHECK( view.players.front().flags == peer_pose::running );
    CHECK( view.input_ack == 21 );
    REQUIRE( reliable( 4, "player_female" ) );
    CHECK( view.players.front().layers.front() == "player_female" );
    CHECK( view.players.front().x == Approx( 3.25 ) );
    batch.rows.front().x = 8;
    for( auto stamp : { 5u, 6u } ) {
        view.apply_fast( { fast_kind::players, stamp, encode_motion( fast_kind::players, batch ) }, 0 );
        CHECK( view.players.front().x == Approx( 3.25 ) );
    }
    REQUIRE( reliable( 7, "player_female" ) );
    CHECK( view.players.front().x == Approx( 2 ) );
    REQUIRE( view.apply_creatures( R"({"tick":2,"z":0,"actors":[]})" ) );
    view.apply_fast( { fast_kind::actors, 8, encode_motion( fast_kind::actors, batch ) }, 0 );
    CHECK( view.creatures.empty() );
    CHECK( view.creature_tick == 2 );
    REQUIRE( view.apply_creatures(
                 R"({"tick":3,"z":0,"actors":[[4,2,4,false,["mon_zombie"],100,100,100,"",[]]]})" ) );
    view.apply_fast( { fast_kind::actors, 10, encode_motion( fast_kind::actors, batch ) }, 0 );
    REQUIRE( view.creatures.at( 4 ).x == Approx( 5 ) );
    REQUIRE( view.apply_creatures( R"({"tick":9,"base":3,"z":0,"actors":[]})" ) );
    CHECK( view.creatures.at( 4 ).x == Approx( 5 ) );
    REQUIRE( view.apply_creatures( R"({"tick":11,"base":9,"z":0,"actors":[]})" ) );
    CHECK( view.creatures.at( 4 ).x == Approx( 2 ) );
    REQUIRE( view.apply_creatures( R"({"tick":12,"base":11,"z":0,"actors":[],"removed":[4]})" ) );
    view.apply_fast( { fast_kind::actors, 13, encode_motion( fast_kind::actors, batch ) }, 0 );
    CHECK( view.creatures.empty() );
}

TEST_CASE( "multiplayer_movement_bursts_preserve_action_order", "[direct_lobby][mp_channel]" )
{
    using namespace fp3d_net;
    channel sender;
    channel receiver;
    for( int i = 0; i < 40; ++i ) {
        if( i == 20 ) {
            REQUIRE( sender.enqueue( kind::interact, "use" ) );
        }
        REQUIRE( sender.enqueue( kind::movement_sample, std::to_string( i ) ) );
    }
    // Collapse at the sender now, without crossing the interaction.
    for( int i = 0; i < 3; ++i ) {
        REQUIRE( receiver.accept( sender.next_packet() ) );
    }
    CHECK( sender.next_packet().empty() );
    for( const auto *expected : { "19", "use", "39" } ) {
        const auto entry = receiver.receive();
        REQUIRE( entry );
        CHECK( entry->payload == expected );
    }
    CHECK_FALSE( receiver.receive() );
}

TEST_CASE( "peer_walk_preview_respects_stops_and_vehicle_transitions", "[mp_channel]" )
{
    using namespace fp3d_multiplayer;
    using namespace std::chrono_literals;
    peer_view::walk_preview preview;
    peer_pose host;
    host.id = 3;
    host.x = -1.03;
    host.y = 5.5;
    const auto start = std::chrono::steady_clock::now();
    preview.project( host, start, 0., 100 );
    preview.input( 0, -1, 90., 4 );
    auto drawn = host;
    preview.project( drawn, start + 40ms, .04, 100 );
    CHECK( drawn.x > host.x );
    CHECK( drawn.x < -1. );
    CHECK( drawn.y == Approx( host.y ) );
    preview.correct( host, host, 3 );
    CHECK_FALSE( preview.blocked );
    preview.correct( host, host, 4 );
    CHECK( preview.blocked );
    drawn = host;
    preview.project( drawn, start + 190ms, .01, 100 );
    CHECK( drawn.x == host.x );
    preview.input( 0, 1, 0., 5 );
    drawn.chassis = 42;
    preview.project( drawn, start + 200ms, .02, 100 );
    CHECK( drawn.y == host.y );
    preview.correct( drawn, host, 5 );
    CHECK( preview.dy == 0. );
}

TEST_CASE( "held_inputs_do_not_erase_discrete_presses", "[direct_lobby][mp_channel]" )
{
    using namespace fp3d_net;
    channel sender;
    channel receiver;
    REQUIRE( sender.enqueue( kind::movement_sample, "held" ) );
    REQUIRE( sender.enqueue( kind::command, "press" ) );
    REQUIRE( sender.enqueue( kind::movement_sample, "released" ) );
    size_t bytes = 0;
    for( int i = 0; i < 3; ++i ) {
        const auto packet = sender.next_packet();
        bytes += packet.size();
        REQUIRE( receiver.accept( packet ) );
    }
    CHECK( sender.statistics().sent == bytes );
    CHECK( receiver.statistics().received == bytes );
    for( const auto *value : { "held", "press", "released" } ) {
        const auto msg = receiver.receive();
        REQUIRE( msg );
        CHECK( msg->type == kind::command );
        CHECK( msg->payload == value );
    }
}

TEST_CASE( "multiplayer_channel_interleaves_and_bounds_fragments", "[direct_lobby][mp_channel]" )
{
    using namespace fp3d_net;
    channel sender;
    channel receiver;
    std::string bulk;
    unsigned state = 31;
    for( size_t i = 0; i < 6000; ++i ) {
        state = state * 1664525u + 1013904223u;
        bulk.push_back( static_cast<char>( state >> 24 ) );
    }
    REQUIRE( sender.enqueue( kind::snapshot, bulk ) );
    const auto first = sender.next_packet();
    REQUIRE( receiver.accept( first ) );
    CHECK_FALSE( receiver.accept( first ) );
    CHECK_FALSE( receiver.receive() );
    REQUIRE( sender.enqueue( kind::chat, "中文" ) );
    REQUIRE( receiver.accept( sender.next_packet() ) );
    const auto chat = receiver.receive();
    REQUIRE( chat );
    CHECK( chat->payload == "中文" );
    while( true ) {
        auto packet = sender.next_packet();
        if( packet.empty() ) {
            break;
        }
        REQUIRE( receiver.accept( packet ) );
    }
    const auto snapshot = receiver.receive();
    REQUIRE( snapshot );
    CHECK( snapshot->payload == bulk );
    CHECK_FALSE( sender.enqueue( kind::snapshot, std::string( channel::max_bytes + 1, 'x' ) ) );
    CHECK_FALSE( sender.enqueue( kind::command, std::string( 20000, 'x' ) ) );
    CHECK_FALSE( sender.enqueue( kind::chat, "" ) );
    const std::string compressed( 60000, 'x' );
    REQUIRE( sender.enqueue( kind::characters, compressed ) );
    auto packet = sender.next_packet();
    REQUIRE( packet.size() < channel::fragment_bytes );
    auto bad = packet;
    bad[8] = 0x7f;
    CHECK_FALSE( receiver.accept( bad ) );
    CHECK_FALSE( receiver.accept( packet.substr( 0, 20 ) ) );
    REQUIRE( receiver.accept( packet ) );
    const auto records = receiver.receive();
    REQUIRE( records );
    CHECK( records->payload == compressed );
}
#endif
