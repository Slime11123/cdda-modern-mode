#if defined(_WIN32) && defined(TILES) && defined(ENABLE_FP3D)

#include <SDL3/SDL.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <string>
#include <thread>

#include "avatar.h"
#include "cached_options.h"
#include "cata_catch.h"
#include "cata_scope_helpers.h"
#include "chargen_background.h"
#include "cata_tiles.h"
#include "cata_imgui.h"
#include "color.h"
#include "imgui/imgui_internal.h"
#include "imgui/imgui_impl_sdlrenderer3.h"
#include "sdl_geometry.h"
#include "sdltiles.h"
#include "creature_tracker.h"
#include "current_map.h"
#include "fp3d_admission.h"
#include "fp3d_modern_ui.h"
#include "fp3d_identity.h"
#include "fp3d_guest.h"
#include "options.h"
#include "options_helpers.h"
#include "mutation.h"
#include "skill.h"
#include "fp3d_respawn.h"
#include "fp3d_spawn.h"
#include "fp3d_window_status.h"
#include "fp3d_peer_inventory.h"
#include "fp3d_abilities.h"
#include "flag.h"
#include "imgui/imgui.h"
#include "item.h"
#include "json_loader.h"
#include "mapdata.h"
#include "mod_manager.h"
#include "overmap.h"
#include "overmapbuffer.h"
#include "profession.h"
#include "scenario.h"
#include "scoped_rng.h"
#include "worldfactory.h"
#include "fp3d_fast.h"
#include "fp3d_fling.h"
#include "fp3d_peer_view.h"
#include "fp3d_peer_pixels.h"
#include "fp3d_peer_vehicles.h"
#include "fp3d_quick_menu.h"
#include "fp3d_save_preview.h"
#include "fp3d_spell_mode.h"
#include "fp3d_spell_fx.h"
#include "fp3d_peer_scene.h"
#include "fp3d_hud_layout.h"
#include "catacharset.h"
#include "fp3d_snapshot.h"
#include "units.h"
#include "fp3d_room_chat.h"
#include "game.h"
#include "magic.h"
#include "map.h"
#include "map_helpers.h"
#include "monster.h"
#include "mtype.h"
#include "mattack_common.h"
#include "path_info.h"
#include "player_helpers.h"
#include "realtime_player_simulation.h"
#include "realtime_regions.h"
#include "realtime_sight.h"
#include "realtime_scheduler.h"
#include "realtime_session.h"
#include "realtime_vehicle.h"
#include "vehicle.h"
#include "vpart_position.h"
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

TEST_CASE( "room_help_is_local_and_history_controls_are_scoped", "[mp_chat][mp_help]" )
{
    namespace chat = fp3d_multiplayer::chat;
    const on_out_of_scope clear( [] { chat::clear(); } );
    const bool guest = GENERATE( false, true );
    chat::begin( guest ? "test-host" : "" );
    enter_room_chat( "/help" );
    CHECK_FALSE( chat::take_command() );
    const auto all = chat::lines( 100, 20 );
    REQUIRE( all.size() == 6 );
    CHECK( all[1].text.find( "/tp " ) != std::string::npos );
    CHECK( all[2].text.find( "/tp A B" ) != std::string::npos );
    CHECK( all[3].text.find( "/kick " ) != std::string::npos );
    CHECK( all[4].text.find( "/setspawn" ) != std::string::npos );
    CHECK( all[5].text.find( "/kill " ) != std::string::npos );
    REQUIRE( chat::lines( 100, 2 ).size() == 2 );
    SDL_Event wheel{};
    wheel.type = SDL_EVENT_MOUSE_WHEEL;
    wheel.wheel.y = 1;
    CHECK_FALSE( chat::input( wheel ) );
    CHECK_FALSE( chat::reading_history() );
    REQUIRE( chat::input( wheel, chat::pointer_target::history ) );
    CHECK( chat::reading_history() );
    CHECK( chat::lines( 100, 2 ).back().text == all[4].text );
    wheel.wheel.y = -1;
    REQUIRE( chat::input( wheel, chat::pointer_target::history ) );
    CHECK_FALSE( chat::reading_history() );
    wheel.wheel.direction = SDL_MOUSEWHEEL_FLIPPED;
    REQUIRE( chat::input( wheel, chat::pointer_target::history ) );
    CHECK( chat::reading_history() );
    chat::notice( "new arrival" );
    CHECK( chat::lines( 100, 2 ).back().text == all[4].text );
    SDL_Event click{};
    click.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    click.button.button = SDL_BUTTON_LEFT;
    REQUIRE( chat::input( click, chat::pointer_target::latest ) );
    click.type = SDL_EVENT_MOUSE_BUTTON_UP;
    CHECK( chat::input( click ) );
    CHECK_FALSE( chat::reading_history() );
    CHECK( chat::lines( 100, 2 ).back().text.find( "new arrival" ) != std::string::npos );
}

TEST_CASE( "new_world_rate_and_legacy_settings_are_independent", "[mp_help][simulation_mode]" )
{
    WORLD world( "test-new-room" );
    CHECK( world.simulation_settings().interaction_rate == 5 );
    world.load_options( json_loader::from_string( R"([
        {"name":"WORLD_SIMULATION_MODE","value":"modern_realtime"},
        {"name":"REALTIME_INTERACTION_RATE","value":"13"}
    ])" ).get_array() );
    CHECK( world.simulation_settings().interaction_rate == 13 );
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
    using action = chat::host_command::action;
    CHECK( cmd->kind == action::teleport );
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
    CHECK( cmd->kind == action::kick );
    CHECK( cmd->destination == "two" );
    const auto denied = [&]( const std::string &input ) {
        CAPTURE( input );
        auto invalid = chat::parse_command( input, room );
        REQUIRE( invalid );
        CHECK_FALSE( invalid->error.empty() );
        CHECK( invalid->destination.empty() );
    };
    cmd = chat::parse_command( "  /setspawn  ", room );
    REQUIRE( cmd );
    CHECK( cmd->kind == action::set_spawn );
    CHECK( cmd->source == "host" );
    CHECK( cmd->error.empty() );
    denied( "/setspawn 小明" );
    CHECK_FALSE( chat::parse_command( "/setspawnx", room ) );
    CHECK_FALSE( chat::parse_command( "/killx 小明", room ) );
    cmd = chat::parse_command( "  /kill 小明  ", room );
    REQUIRE( cmd );
    CHECK( cmd->kind == action::kill );
    CHECK( cmd->source == "host" );
    CHECK( cmd->destination == "one" );
    cmd = chat::parse_command( R"(/kill "Blue Fox")", room );
    REQUIRE( cmd );
    CHECK( cmd->destination == "two" );
    cmd = chat::parse_command( "/kill 房主", room );
    REQUIRE( cmd );
    CHECK( cmd->destination == "host" );
    denied( "/kill " );
    denied( "/kill nobody" );
    denied( "/kill 房主 小明" );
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
    denied( "/kill 小明" );
    denied( "/kick 小明" );
    denied( "/tp 小明" );
    room.host = false;
    denied( "/kill 房主" );
    denied( "/setspawn" );
    denied( "/kick Blue Fox" );
    denied( "/tp Blue Fox" );
    const on_out_of_scope clear( [] { chat::clear(); } );
    chat::begin( "host" );
    enter_room_chat( "/kick Blue Fox" );
    CHECK_FALSE( chat::take_command() );
    CHECK_FALSE( chat::lines( 100 ).empty() );
    chat::begin( {} );
    chat::add( "one", 12 );
    chat::accept( "one", "/kill 房主" );
    chat::accept( "one", "/tp 房主 小明" );
    CHECK_FALSE( chat::take_command() );
    CHECK( chat::lines( 100 ).empty() );
}

TEST_CASE( "guest_outfit_preserves_a_disguise_but_never_sends_hidden_gear", "[mp_outfit]" )
{
    using namespace fp3d_multiplayer;
    avatar guest;
    clear_character( guest );
    item coat( itype_id( "jacket_jean" ) );
    coat.set_var( "sprite_override", "jacket_leather" );
    coat.set_var( "sprite_override_variant", "jacket_leather_red" );
    REQUIRE( guest.wear_item( coat, false ) );
    item helmet( itype_id( "helmet_army" ) );
    helmet.set_flag( flag_id( "HIDDEN" ) );
    REQUIRE( guest.wear_item( helmet, false ) );
    const auto look = player_outfit::capture( guest );
    CHECK( std::any_of( look.overlays.begin(), look.overlays.end(), []( const auto &layer ) {
        return layer.first == "worn_jacket_leather" && layer.second == "jacket_leather_red";
    } ) );
    CHECK_FALSE( std::any_of( look.overlays.begin(), look.overlays.end(), []( const auto &layer ) {
        return layer.first == "worn_helmet_army" || layer.first == "worn_jacket_jean";
    } ) );
}

TEST_CASE( "guest_scene_uses_viewers_wielded_tool_without_granting_reach", "[mp_commands][view_hands]" )
{
    using namespace fp3d_multiplayer;
    peer_view guest;
    peer_view other;
    peer_pose self;
    self.id = 1;
    self.z = guest.terrain.z = other.terrain.z = 0;
    other.hud.held_item_icon.id = "wrench";
    for( const auto *id : { "cordless_drill", "hammer", "welder", "crowbar", "wrench_large" } ) {
        guest.hud.held_item_icon = { id, "painted" };
        for( const bool overhead : { false, true } ) {
            const auto scene = capture_peer_scene( guest, { self }, overhead );
            CHECK( scene.held_item_type == id );
            REQUIRE( scene.held_item );
            CHECK( scene.held_item->id == id );
            CHECK( scene.held_item->variant == "painted" );
            CHECK( guest.reach_weapon.empty() );
            CHECK( capture_peer_scene( other, { self }, overhead ).held_item_type == "wrench" );
        }
    }
    auto cached = capture_peer_scene( guest, { self }, false );
    guest.hud.held_item_icon = { "wrench", "old" };
    bool changed = false;
    REQUIRE( update_peer_offsets( cached, guest, { self }, &changed ) );
    CHECK( changed );
    self.x += .125;
    REQUIRE( update_peer_offsets( cached, guest, { self }, &changed ) );
    CHECK_FALSE( changed );
    REQUIRE( cached.held_item );
    CHECK( cached.held_item->id == "wrench" );
    guest.hud.held_item_icon = { "fire_ax", "" };
    guest.hud.held_two_handed = true;
    REQUIRE( update_peer_offsets( cached, guest, { self } ) );
    CHECK( cached.hud.held_two_handed.value_or( false ) );
    guest.hud.held_two_handed = false;
    REQUIRE( update_peer_offsets( cached, guest, { self } ) );
    CHECK_FALSE( cached.hud.held_two_handed.value_or( true ) );
    CHECK_FALSE( other.hud.held_two_handed.has_value() );
    guest.hud.held_item_icon = { "corpse", "" };
    guest.held_sprite = "corpse_mon_zombie";
    REQUIRE( update_peer_offsets( cached, guest, { self } ) );
    CHECK( cached.held_item_type == "corpse" );
    REQUIRE( cached.held_item );
    CHECK( cached.held_item->id == "corpse_mon_zombie" );
    guest.held_sprite = "corpse_mon_dog";
    REQUIRE( update_peer_offsets( cached, guest, { self } ) );
    CHECK( cached.held_item->id == "corpse_mon_dog" );
    guest.hud.held_item_icon = {};
    REQUIRE( update_peer_offsets( cached, guest, { self } ) );
    CHECK_FALSE( cached.hud.held_two_handed.has_value() );
    CHECK_FALSE( cached.held_item );
    CHECK( cached.held_item_type.empty() );
    CHECK_FALSE( capture_peer_scene( guest, { self }, false ).held_item );
    self.flags = peer_pose::dead;
    CHECK_FALSE( capture_peer_scene( other, { self }, false ).held_item );
}

TEST_CASE( "local_camera_captures_wielded_tools_and_releases_them", "[view_hands]" )
{
    clear_map();
    clear_avatar();
    set_time_to_day();
    auto &host = get_avatar();
    auto &here = get_map();
    host.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    here.build_map_cache( 0, true );
    for( const auto *id : { "cordless_drill", "wrench", "hammer", "welder", "crowbar",
                            "knife_combat", "zweihander", "halberd", "fire_ax" } ) {
        CAPTURE( id );
        host.set_wielded_item( item( itype_id( id ) ) );
        const auto scene = fp3d_snapshot::capture_camera( host, here, 0, 0 );
        CHECK( scene.held_item_type == id );
        REQUIRE( scene.held_item );
        CHECK( scene.held_item->kind == fp3d_snapshot::sprite_kind::held_item );
        CHECK( scene.hud.held_item_icon.id == id );
        CHECK( scene.hud.held_two_handed == host.get_wielded_item()->is_two_handed( host ) );
    }
    host.set_str_bonus( -4 );
    CHECK( fp3d_snapshot::capture_camera( host, here, 0, 0 ).hud.held_two_handed.value_or( false ) );
    host.set_str_bonus( 12 );
    CHECK_FALSE( fp3d_snapshot::capture_camera( host, here, 0, 0 ).hud.held_two_handed.value_or( true ) );
    host.set_str_bonus( 0 );
    host.get_wielded_item().remove_item();
    CHECK_FALSE( fp3d_snapshot::capture_camera( host, here, 0, 0 ).held_item );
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

TEST_CASE( "respawn_beside_a_rider_keeps_a_walkable_exit", "[mp_respawn][vehicle_respawn]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    restore_on_out_of_scope restore( calendar::turn );
    clear_map();
    clear_avatar();
    map &area = get_map();
    auto &host = get_avatar();
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 85289 ) );
    const bool host_rides = GENERATE( true, false );
    CAPTURE( host_rides );
    avatar &rider = host_rides ? host : guest;
    avatar &survivor = host_rides ? guest : host;
    const player_id local{ 1 }, remote{ 2 };
    const auto endpoint = host_rides ? remote : local;
    const tripoint_bub_ms tile( 65, 65, 0 );
    rider.setpos( area, tile );
    survivor.setpos( area, tile + point( 5, 0 ) );
    const auto center = rider.pos_abs();
    const auto north = center + point::north;
    auto *car = area.add_vehicle( vproto_id( "none" ), tile, 0_degrees, 0, 0, false );
    REQUIRE( car );
    const on_out_of_scope cleanup( [&] {
        if( rider.in_vehicle ) {
            area.unboard_passenger( rider, rider.pos_bub( area ) );
        }
        area.destroy_vehicle( car );
        if( awaiting_respawn( survivor ) ) {
            recover_for_respawn( survivor );
        }
    } );
    REQUIRE( car->install_part( area, point_rel_ms::zero, vpart_id( "frame" ) ) >= 0 );
    REQUIRE( car->install_part( area, point_rel_ms::zero, vpart_id( "seat" ) ) >= 0 );
    area.rebuild_vehicle_level_caches();
    area.build_map_cache( 0, true );
    native_player_simulation sim( *g, area, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), local, 50 );
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    area.board_vehicle( tile, &rider );
    REQUIRE( rider.in_vehicle );
    survivor.set_part_hp_cur( bodypart_id( "torso" ), 0 );
    REQUIRE( settle_death( survivor, area, true ) );
    car->realtime_pose = ground_vehicle_pose( *car );
    REQUIRE_FALSE( area.veh_at( north ) );
    REQUIRE( find_respawn( area, center, { center } ) == north );

    // The map index hasn't moved, but the rotated seat now crosses the
    // previously valid landing. Both the picker and commit must reject it.
    car->realtime_pose->heading = 45.0;
    car->realtime_pose->y -= 0.42;
    const auto landing = find_respawn( area, center, { center } );
    REQUIRE( landing );
    CHECK( *landing != north );
    REQUIRE_FALSE( sim.respawn_player( endpoint, north ) );
    REQUIRE( awaiting_respawn( survivor ) );
    REQUIRE( sim.respawn_player( endpoint, *landing ) );
    CHECK_FALSE( survivor.in_vehicle );
    CHECK_FALSE( area.veh_at( survivor.pos_abs() ) );
    player_command walk;
    walk.movement.y = 1;
    for( int i = 1; i <= 16; ++i ) {
        walk.sequence = i;
        sim.step( 50ms, { { endpoint, walk } } );
    }
    CHECK( survivor.pos_abs().y() > landing->y() );
    CHECK_FALSE( survivor.in_vehicle );
    CHECK( rider.in_vehicle );
    CHECK( rider.pos_abs() == center );
    sim.detach_guest( remote );
}

TEST_CASE( "solo_respawn_avoids_a_car_parked_across_the_origin", "[solo_respawn][vehicle_respawn]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    clear_map();
    clear_avatar();
    map &area = get_map();
    auto &who = get_avatar();
    const tripoint_bub_ms tile( 65, 65, 0 );
    who.setpos( area, tile + point( 6, 0 ) );
    auto *car = area.add_vehicle( vproto_id( "car_coupe_luxury_v6" ), tile, 0_degrees, 100, 0, false );
    REQUIRE( car );
    const on_out_of_scope cleanup( [&] {
        area.destroy_vehicle( car );
        if( awaiting_respawn( who ) ) {
            recover_for_respawn( who );
        }
    } );
    car->realtime_pose = ground_vehicle_pose( *car );
    car->realtime_pose->y += 0.4;
    const auto origin = area.get_abs( tile + point( 0, 3 ) );
    REQUIRE_FALSE( area.veh_at( origin ) );
    const player_id local{ 1 };
    native_player_simulation sim( *g, area, who, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), local, 50 );
    who.set_part_hp_cur( bodypart_id( "torso" ), 0 );
    REQUIRE( settle_death( who, area, true ) );
    CHECK_FALSE( safe_spawn( origin, {} ) );
    REQUIRE( sim.respawn_player( local, origin, respawn_search::near_solo_origin ) );
    CHECK( who.pos_abs() != origin );
    CHECK( square_dist( who.pos_abs(), origin ) <= 3 );
    CHECK_FALSE( area.veh_at( who.pos_abs() ) );
    CHECK_FALSE( who.in_vehicle );
}

TEST_CASE( "respawn_skips_a_gap_between_a_vehicle_and_walls", "[mp_respawn][vehicle_respawn]" )
{
    using namespace fp3d_multiplayer;
    clear_map();
    clear_avatar();
    map &area = get_map();
    const tripoint_bub_ms tile( 65, 65, 0 );
    get_avatar().setpos( area, tile + point( 6, 0 ) );
    const auto center = area.get_abs( tile );
    const auto gap = tile + point::north;
    auto *car = area.add_vehicle( vproto_id( "shopping_cart" ), tile, 0_degrees, 0, 0, false );
    REQUIRE( car );
    const on_out_of_scope cleanup( [&] { area.destroy_vehicle( car ); } );
    car->realtime_pose = realtime::ground_vehicle_pose( *car );
    car->realtime_pose->speed = 1000;
    CHECK_FALSE( safe_spawn( center + point::east, {} ) );
    CHECK( safe_spawn( center + point::west, {} ) );
    car->realtime_pose->speed = -1000;
    CHECK_FALSE( safe_spawn( center + point::west, {} ) );
    CHECK( safe_spawn( center + point::east, {} ) );
    car->realtime_pose->speed = 0;
    for( const point d : { point::north, point::east, point::west } ) {
        area.ter_set( gap + d, ter_id( "t_wall" ) );
    }
    CHECK_FALSE( safe_spawn( area.get_abs( gap ), {} ) );
    CHECK( find_respawn( area, center, {} ) != area.get_abs( gap ) );
    area.ter_set( gap + point::north, ter_id( "t_floor" ) );
    CHECK( find_respawn( area, center, {} ) == area.get_abs( gap ) );
    CHECK_FALSE( safe_spawn( area.get_abs( gap ), { area.get_abs( gap + point::north ) } ) );
    for( const auto &p : area.points_in_radius( tile, 3, 0 ) ) {
        if( p != tile && p != gap ) {
            area.ter_set( p, ter_id( "t_wall" ) );
        }
    }
    CHECK_FALSE( find_respawn( area, center, {} ) );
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

static void prepare_mutant( avatar &draft, const profession &job, const std::string &extra,
                            unsigned int seed = 42 )
{
    draft.prof = &job;
    draft.name = "Mutant";
    draft.set_body();
    draft.set_base_age( 25 );
    draft.set_base_height( 172 );
    draft.add_default_background();
    draft.add_traits();
    if( !extra.empty() ) {
        const trait_id selected( extra );
        REQUIRE( get_scenario()->traitquery( selected ) );
        scoped_rng_restore restore_rng;
        rng_set_engine_seed( seed );
        draft.toggle_trait_deps( selected );
    }
}

TEST_CASE( "guest_point_budget_follows_the_world_setting", "[mp_point_pool]" )
{
    using namespace fp3d_multiplayer;
    const auto original = get_scenario();
    const on_out_of_scope reset( [original] { set_scenario( original ); } );
    set_scenario( scenario::generic() );
    avatar draft;
    prepare_mutant( draft, *profession::generic(), "" );
    const auto pos = get_avatar().pos_abs() + point::east;
    const std::string rule = GENERATE( "any", "story_teller", "multi_pool" );
    CAPTURE( rule );
    const override_option points( "CHARACTER_POINT_POOLS", rule );
    const auto normal = guest_choices( draft );
    REQUIRE( create_guest_avatar( json_loader::from_string( normal ).get_object(), pos ) );
    draft.str_max = draft.dex_max = draft.int_max = draft.per_max = 12;
    const auto over_budget = guest_choices( draft );
    const auto player = create_guest_avatar( json_loader::from_string( over_budget ).get_object(), pos );
    CHECK( static_cast<bool>( player ) == ( rule != "multi_pool" ) );
}

TEST_CASE( "host_rebuilds_only_remaining_guest_backgrounds", "[chargen_background][mp_background]" )
{
    using namespace fp3d_multiplayer;
    const auto original = get_scenario();
    const on_out_of_scope reset( [original] { set_scenario( original ); } );
    set_scenario( scenario::generic() );
    const override_option points( "CHARACTER_POINT_POOLS", "any" );
    avatar draft;
    prepare_mutant( draft, *profession::generic(), "" );
    const auto host_hobbies = get_avatar().hobbies;
    const auto host_traits = get_avatar().get_mutations( true, true );
    const auto &swim = profession_id( "swimming_expert" ).obj();
    const auto &camp = profession_id( "camping" ).obj();
    chargen_backgrounds picker;
    REQUIRE( picker.toggle( draft, camp ).success() );
    REQUIRE( picker.toggle( draft, swim ).success() );
    REQUIRE( picker.toggle( draft, swim ).success() );
    for( bool camping : { true, false } ) {
        CAPTURE( camping );
        if( !camping ) {
            REQUIRE( picker.toggle( draft, camp ).success() );
        }
        std::string reason;
        const auto choices = guest_choices( draft );
        auto player = create_guest_avatar( json_loader::from_string( choices ).get_object(),
                                           get_avatar().pos_abs() + point::east, &reason );
        CAPTURE( reason );
        REQUIRE( player );
        CHECK( player->hobbies == draft.hobbies );
        CHECK( player->hobbies.count( &swim ) == 0 );
        CHECK_FALSE( player->has_trait( trait_id( "GOODCARDIO" ) ) );
        CHECK( player->has_trait( trait_id( "OUTDOORSMAN" ) ) == camping );
        CHECK( get_avatar().hobbies == host_hobbies );
        CHECK( get_avatar().get_mutations( true, true ) == host_traits );
    }
}

// Run with --mods=extra_mut_scens to exercise the actual scenario inheritance,
// including mutations gained as prerequisites rather than picked individually.
TEST_CASE( "guest_can_start_beyond_the_mutation_threshold", "[.mp_threshold]" )
{
    using namespace fp3d_multiplayer;
    const auto original = get_scenario();
    const on_out_of_scope reset( [original] { set_scenario( original ); } );
    const string_id<scenario> alpha( "extscenario_alpha" );
    REQUIRE( alpha.is_valid() );
    const override_option points( "CHARACTER_POINT_POOLS", "story_teller" );
    int checked_mutations = 0;
    int checked_scenarios = 0;
    const auto check = [&]( const scenario &start, const profession &job, const std::string &extra,
                            unsigned int seed = 42 ) {
        CAPTURE( start.ident().str(), job.ident().str(), extra, seed );
        set_scenario( &start );
        avatar draft;
        prepare_mutant( draft, job, extra, seed );
        if( !extra.empty() && !draft.has_permanent_trait( trait_id( extra ) ) ) {
            // Some branches cannot actually be reached with this threshold.
            REQUIRE( extra != "ALPHA_COMPLEX" );
            return;
        }
        const auto choices = guest_choices( draft );
        CAPTURE( choices );
        set_scenario( scenario::generic() );
        std::string reason;
        auto player = create_guest_avatar( json_loader::from_string( choices ).get_object(),
                                          get_avatar().pos_abs() + point::east, &reason );
        CAPTURE( reason );
        CHECK( get_scenario() == scenario::generic() );
        if( !job.can_pick().success() ) {
            CHECK_FALSE( player );
            CHECK( reason == "profession_unavailable" );
            return;
        }
        CHECK( player );
        if( player ) {
            CHECK_FALSE( player->is_dead_state() );
            if( !extra.empty() ) {
                ++checked_mutations;
            }
            for( const auto &id : draft.get_mutations( true, true ) ) {
                CAPTURE( id.str() );
                CHECK( player->has_permanent_trait( id ) );
            }
        }
    };
    for( const auto &id : alpha->permitted_professions() ) {
        check( *alpha, *id, "" );
    }
    for( const auto &mutation : mutation_branch::get_all() ) {
        if( alpha->traitquery( mutation.id ) && !mutation.startingtrait && !mutation.threshold &&
            !mutation_branch::trait_is_blacklisted( mutation.id ) ) {
            check( *alpha, *profession::generic(), mutation.id.str() );
        }
    }
    for( const scenario &start : scenario::get_all() ) {
        if( start.ident().str().find( "extscenario_" ) == 0 ) {
            check( start, *profession::generic(), "" );
            ++checked_scenarios;
        }
    }
    CHECK( checked_mutations > 100 );
    CHECK( checked_scenarios > 20 );
    std::cout << "Extra Mutated Scenarios: " << checked_scenarios << " starts, "
              << checked_mutations << " selectable mutations" << std::endl;
    // The same selection can produce different chains of prerequisite traits.
    for( unsigned int seed = 1; seed <= 12; ++seed ) {
        for( const auto *id : { "ALPHA_COMPLEX", "THORNS", "RUMINANT", "CHITIN3" } ) {
            check( *alpha, *profession::generic(), id, seed );
        }
    }

    // A preference can never grant a second threshold or an unrelated trait.
    set_scenario( &alpha.obj() );
    avatar draft;
    prepare_mutant( draft, *profession::generic(), "STR_ALPHA" );
    auto choices = guest_choices( draft );
    set_scenario( scenario::generic() );
    const auto pos = get_avatar().pos_abs() + point::east;
    choices.insert( 1, R"("prerequisites":["THRESH_PLANT","DEBUG_NODMG"],)" );
    const auto player = create_guest_avatar( json_loader::from_string( choices ).get_object(), pos );
    REQUIRE( player );
    CHECK( player->has_trait( trait_id( "STR_ALPHA" ) ) );
    CHECK_FALSE( player->has_trait( trait_id( "THRESH_PLANT" ) ) );
    CHECK_FALSE( player->has_trait( trait_id( "DEBUG_NODMG" ) ) );
    const override_option limited( "CHARACTER_POINT_POOLS", "multi_pool" );
    CHECK( create_guest_avatar( json_loader::from_string( choices ).get_object(), pos ) );
    set_scenario( &alpha.obj() );
    draft.toggle_trait_deps( trait_id( "DEX_ALPHA" ) );
    draft.toggle_trait_deps( trait_id( "PER_ALPHA" ) );
    choices = guest_choices( draft );
    set_scenario( scenario::generic() );
    std::string reason;
    CHECK_FALSE( create_guest_avatar( json_loader::from_string( choices ).get_object(), pos, &reason ) );
    CHECK( reason == "trait_limit" );
}

TEST_CASE( "motion_of_one_player_does_not_freeze_a_returning_teammate",
           "[mp_remote_view][mp_hybrid]" )
{
    using namespace fp3d_multiplayer;
    using namespace fp3d_net;
    peer_view view;
    const auto reliable = [&]( int tick, int x ) {
        const std::string other = x == 0 ? "" : R"(,{"id":1,"x":)" + std::to_string( x ) +
                                  R"(,"y":4,"z":0,"name":"Host","left":false,"layers":["player_female"],"posture":0})";
        return view.apply_poses( "{\"tick\":" + std::to_string( tick ) +
                                 R"(,"version":49,"players":[{"id":2,"x":2,"y":4,"z":0,"name":"Guest","left":false,"layers":["player_male"],"posture":0})" +
                                 other + "]}" );
    };
    REQUIRE( reliable( 10, 5 ) );
    motion_batch batch;
    batch.rows.push_back( motion{ 2, 3.25, 4, 0, true, peer_pose::running } );
    view.apply_fast( { fast_kind::players, 12, encode_motion( fast_kind::players, batch ) }, 0 );
    REQUIRE( reliable( 11, 6 ) );
    REQUIRE( view.players.size() == 2 );
    CHECK( view.players.front().x == Approx( 3.25 ) );
    CHECK( view.players.front().position_tick == 12 );
    CHECK( view.players.back().x == Approx( 6 ) );
    CHECK( view.players.back().position_tick == 11 );
    REQUIRE( reliable( 13, 0 ) );
    REQUIRE( view.players.size() == 1 );
    REQUIRE( reliable( 14, 8 ) );
    REQUIRE( view.players.size() == 2 );
    CHECK( view.players.back().x == Approx( 8 ) );
    CHECK( view.players.back().layers.front() == "player_female" );
}

TEST_CASE( "guest_stow_checks_the_requesting_players_hand_and_pockets", "[mp_objects][auto_stow]" )
{
    using namespace fp3d_multiplayer;
    clear_avatar();
    clear_map();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    REQUIRE( host.wear_item( item( itype_id( "backpack" ) ), false ) );
    host.set_wielded_item( item( itype_id( "hammer" ) ) );
    avatar guest;
    clear_character( guest );
    guest.setID( character_id( 82439 ) );
    guest.setpos( here, host.pos_bub( here ) + point::east );
    guest.set_wielded_item( item( itype_id( "rock" ) ) );
    // A standalone inventory_session has no admission server to allocate row IDs.
    guest.get_wielded_item()->realtime_item_id = 82440;
    realtime::native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                            get_timed_events(), get_scent(), realtime::player_id{ 1 }, 30 );
    REQUIRE( sim.attach_guest( realtime::player_id{ 2 }, guest, 0 ) );
    inventory_session server;
    inventory_snapshot panel;
    REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
    REQUIRE( panel.details.size() == 1 );
    REQUIRE( panel.details.front().sprite == "rock" );
    REQUIRE( panel.details.front().id == 82440 );
    panel.request( 0, "stow" );
    REQUIRE_FALSE( panel.pending.empty() );
    SECTION( "the host backpack never counts as spare capacity for a guest" ) {
        inventory_snapshot result;
        server.next_request = {};
        REQUIRE( result.read( server.handle( guest, here, panel.pending ) ) );
        CHECK( result.feedback == fp3d_ui::text( "No suitable pocket in your inventory.", "背包无合适位置" ) );
        REQUIRE( guest.get_wielded_item() );
        CHECK( guest.get_wielded_item()->typeId() == itype_id( "rock" ) );
    }
    SECTION( "a delayed request cannot stow the replacement" ) {
        REQUIRE( guest.wear_item( item( itype_id( "backpack" ) ), false ) );
        guest.set_wielded_item( item( itype_id( "wrench" ) ) );
        server.next_request = {};
        inventory_snapshot result;
        REQUIRE( result.read( server.handle( guest, here, panel.pending ) ) );
        REQUIRE( guest.get_wielded_item() );
        CHECK( guest.get_wielded_item()->typeId() == itype_id( "wrench" ) );
    }
    REQUIRE( host.get_wielded_item() );
    CHECK( host.get_wielded_item()->typeId() == itype_id( "hammer" ) );
    fp3d_inventory::operation stow;
    stow.kind = fp3d_inventory::operation_kind::stow;
    stow.items.emplace_back( host.get_wielded_item(), 1 );
    REQUIRE( fp3d_inventory::execute( stow, host, here ) );
    CHECK_FALSE( host.get_wielded_item() );
    CHECK( host.has_amount( itype_id( "hammer" ), 1 ) );
    CHECK_FALSE( host.has_amount( itype_id( "rock" ), 1 ) );
    CHECK( here.i_at( guest.pos_bub( here ) ).empty() );
}

TEST_CASE( "remote_browse_binds_the_fixture_or_ground_below_the_parked_car",
           "[mp_objects][mp_walk_pickup]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &primary = get_map();
    auto &host = get_avatar();
    host.setpos( primary, tripoint_bub_ms( 65, 65, 0 ) );
    const auto home = host.pos_abs();
    const auto far = home + point( 168, 0 );
    auto region = region_for( primary, far );
    REQUIRE( region );
    REQUIRE_FALSE( primary.inbounds( far ) );
    avatar guest;
    clear_character( guest );
    guest.setID( character_id( 82716 ) );
    const auto dest = far + point( 4, 0 );
    const auto p = region->get_bub( dest );
    const std::string fixture = GENERATE( "f_locker", "f_bookcase", "f_null" );
    const bool replace = GENERATE( false, true );
    CAPTURE( fixture, replace );
    vehicle *cart = nullptr;
    const on_out_of_scope cleanup( [&] {
        const swap_map local( *region );
        if( cart ) {
            region->destroy_vehicle( cart );
        }
        region->i_clear( p );
        region->furn_set( p, furn_id( "f_null" ) );
    } );
    {
        const swap_map local( *region );
        const auto center = region->get_bub( far );
        for( const auto &tile : region->points_in_radius( center, 5 ) ) {
            region->ter_set( tile, ter_id( "t_pavement" ) );
            region->furn_set( tile, furn_id( "f_null" ) );
            region->i_clear( tile );
        }
        guest.setpos( *region, center );
        guest.recalc_sight_limits();
        if( fixture == "f_null" ) {
            cart = region->add_vehicle( vproto_id( "shopping_cart" ), p, 0_degrees, 100, 0, false );
            REQUIRE( cart );
            cart->realtime_entity_id = 8674;
            const auto hold = region->veh_at( p ).cargo();
            REQUIRE( hold );
            hold->items().clear();
        } else {
            region->furn_set( p, furn_id( fixture ) );
        }
        if( fixture != "f_bookcase" ) {
            region->add_item( p, item( itype_id( "hammer" ) ) );
        }
        refresh_region( *region );
    }
    const player_id remote{ 2 };
    native_player_simulation sim( *g, primary, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const on_out_of_scope leave( [&] { sim.detach_guest( remote ); } );
    peer_map source;
    source.version = 1;
    auto &cell = source.cells[{ dest.x(), dest.y() }];
    cell.first = "t_pavement";
    if( cart ) {
        cell.sprite_vehicle = cart->realtime_entity_id;
        cell.vehicle = "vp_frame";
        auto stack = region->i_at( p );
        REQUIRE( cell.capture_items( stack ) );
    } else {
        cell.second = fixture;
        CHECK_FALSE( region->sees_some_items( p, guest ) );
    }
    {
        const swap_map local( *region );
        REQUIRE( source.interact( guest, string_format(
                                      R"({"sequence":7,"version":1,"token":0,"x":%d,"y":%d,"approach_pickup":true})",
                                      dest.x(), dest.y() ), nullptr, nullptr, &sim ) );
    }
    player_command cmd;
    for( int i = 0; i < 100; ++i ) {
        if( replace && i == 2 ) {
            const swap_map local( *region );
            if( cart ) {
                region->i_clear( p );
                region->add_item( p, item( itype_id( "hammer" ) ) );
            } else {
                region->furn_set( p, furn_id( "f_null" ) );
            }
        }
        ++cmd.sequence;
        sim.step( 50ms, { { remote, cmd } } );
    }
    const auto result = sim.take_guest_pickup( remote );
    CHECK( host.pos_abs() == home );
    CHECK_FALSE( sim.take_guest_pickup( remote ) );
    if( replace ) {
        CHECK_FALSE( result );
    } else {
        REQUIRE( result );
        CHECK( result->target == dest );
        CHECK( result->sequence == 7 );
        CHECK( square_dist( guest.pos_abs(), dest ) == 1 );
        CHECK( &get_map() == &primary );
        CHECK( region->sees_some_items( p, guest ) == ( fixture != "f_bookcase" ) );
        if( fixture == "f_locker" ) {
            CHECK_FALSE( region->could_see_items( p, host ) );
        }
        const swap_map local( *region );
        inventory_session bag;
        const auto contents = bag.handle( guest, *region, browse_request( dest ) );
        CHECK_FALSE( contents.empty() );
        CHECK( ( contents.find( "hammer" ) != std::string::npos ) == ( fixture != "f_bookcase" ) );
    }
}

TEST_CASE( "combat_feedback_uses_each_witness_region", "[mp_remote_view][mp_sct]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    set_time_to_day();
    auto &primary = get_map();
    auto &host = get_avatar();
    host.setpos( primary, tripoint_bub_ms( 65, 65, 0 ) );
    const auto home = host.pos_abs();
    const auto far = home + point( 168, 0 );
    auto region = region_for( primary, far );
    REQUIRE( region );
    REQUIRE_FALSE( primary.inbounds( far ) );
    REQUIRE_FALSE( region->inbounds( home ) );
    avatar distant;
    avatar nearby;
    clear_character( distant );
    clear_character( nearby );
    distant.setID( character_id( 82711 ) );
    nearby.setID( character_id( 82712 ) );
    nearby.setpos( primary, primary.get_bub( home + point::south ) );
    {
        const swap_map context( *region );
        const auto center = region->get_bub( far );
        for( const auto &tile : region->points_in_radius( center, 5 ) ) {
            region->ter_set( tile, ter_id( "t_pavement" ) );
            region->furn_set( tile, furn_id( "f_null" ) );
        }
        distant.setpos( *region, center );
    }
    native_player_simulation sim( *g, primary, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    REQUIRE( sim.attach_guest( player_id{ 2 }, distant, 0 ) );
    REQUIRE( sim.attach_guest( player_id{ 3 }, nearby, 0 ) );
    sim.step( 50ms, {} );
    const on_out_of_scope cleanup( [&] {
        sim.detach_guest( player_id{ 3 } );
        sim.detach_guest( player_id{ 2 } );
        SCT.vSCT.clear();
    } );
    const bool away = GENERATE( false, true );
    CAPTURE( away );
    auto &witness = away ? distant : nearby;
    auto &other = away ? nearby : distant;
    auto &area = away ? *region : primary;
    auto &elsewhere = away ? primary : *region;
    REQUIRE( active_view_map( witness.pos_abs() ) == &area );
    const auto spot = witness.pos_abs() + point::east;
    const swap_map local( area );
    // A viewer's forward arc must not follow a different player's camera.
    const auto east = witness.pos_abs() + point( 3, 0 );
    const auto west = witness.pos_abs() + point( -3, 0 );
    area.build_map_cache( 0 );
    witness.recalc_sight_limits();
    witness.set_realtime_view_heading( 90 );
    host.set_realtime_view_heading( -90 );
    CHECK( guest_sees_tile( witness, east ) );
    CHECK_FALSE( guest_sees_tile( witness, west ) );
    CHECK( witness.Creature::sees( area, area.get_bub( east ) ) );
    CHECK_FALSE( witness.Creature::sees( area, area.get_bub( west ) ) );
    CHECK( host.outside_realtime_view( 3, 0 ) );
    CHECK_FALSE( host.outside_realtime_view( -3, 0 ) );
    host.set_realtime_view_heading( std::nullopt );
    witness.set_realtime_view_heading( std::nullopt );
    CHECK( guest_sees_tile( witness, west ) );
    auto &enemy = spawn_test_monster( "mon_zombie", area.get_bub( spot ) );
    enemy.set_realtime_entity_id( 48115 );
    area.build_map_cache( 0 );
    witness.recalc_sight_limits();
    REQUIRE( witness.sees( area, enemy ) );
    const auto base = creature_frame::capture( witness, 1 );
    REQUIRE( base.rows.count( 48115 ) );
    peer_view client;
    REQUIRE( client.apply_creatures( base.encode( {} ) ) );
    const override_option animate( "ANIMATION_SCT", "true" );
    SCT.vSCT.clear();
    restore_on_out_of_scope restore_test( test_mode );
    test_mode = false;
    {
        // The attack/cleanup pass may be running on another map when it reports the hit.
        const swap_map other_turn( elsewhere );
        share_combat_text( witness, enemy, 7, m_critical, {}, false );
        record_creature_impact( enemy, 7 );
        CHECK( &get_map() == &elsewhere );
        CHECK( SCT.vSCT.empty() == away );
        const auto hidden = creature_frame::capture( other, 2, &base );
        CHECK( hidden.captions.empty() );
        // The event ring also holds hits from before this observer's baseline.
        CHECK( std::none_of( hidden.impacts.begin(), hidden.impacts.end(), [&]( const auto &hit ) {
            return hit.serial > base.last_impact;
        } ) );
    }
    const auto hit = creature_frame::capture( witness, 2, &base );
    CHECK( hit.captions.size() == 1 );
    CHECK( hit.impacts.size() == 1 );
    REQUIRE( client.apply_creatures( hit.encode( base ) ) );
    CHECK_FALSE( client.captions.vSCT.empty() );
    REQUIRE( client.hits.size() == 1 );
    CHECK( client.hits.front().entity == 48115 );
    CHECK( client.hits.front().damage == 7 );
    CHECK( host.pos_abs() == home );
}

// Opt-in. Run two isolated user directories on the same loopback port.
// Only the host creates a fixture. All guest observations cross the real wire.
TEST_CASE( "multiplayer_mod_requests_are_bound_to_the_host_world", "[mp_mod_sync]" )
{
    using namespace fp3d_multiplayer::room_mods;
    WORLD world( "mod-transfer" );
    world.active_mod_order = { mod_id( "dda" ) };
    const auto token = fp3d_identity::uuid();
    REQUIRE_FALSE( token.empty() );
    const std::string query = token + R"({"id":"test_data","world":"room","offset":-1})";
    catalog host;
    REQUIRE( mod_id( "test_data" ).is_valid() );
    CHECK( host.reply( world, "room", query ) == token );
    world.active_mod_order.emplace_back( "test_data" );
    CHECK( host.reply( world, "other-room", query ) == token );
    CHECK( host.reply( world, "room", token + R"({"id":"dda","world":"room","offset":-1})" ) == token );
    CHECK( host.reply( world, "room", token + R"({"id":"../test_data","world":"room","offset":-1})" ) == token );
    CHECK( host.reply( world, "room", token + R"({"id":"test_data","world":"room","offset":0})" ) == token );
    CHECK( host.reply( world, "room", "not a transfer" ).empty() );
    download client;
    client.inspect( json_loader::from_string( R"({"mods":["dda","test_data"],"mod_sync":1})" ).get_object() );
    CHECK( client.state() == stage::none );
    client.inspect( json_loader::from_string( R"({"mods":["dda","missing_room_test"]})" ).get_object() );
    CHECK( client.state() == stage::failed );
    CHECK_FALSE( client.error().empty() );
    client.start();
    CHECK( client.state() == stage::failed );
    client.inspect( json_loader::from_string( R"({"mods":["dda","missing_room_test"],"mod_sync":1})" ).get_object() );
    CHECK( client.state() == stage::checking );
    REQUIRE( client.list().size() == 1 );
    CHECK( client.list().front().id == "missing_room_test" );
    client.receive( token + "unsolicited" );
    CHECK( client.state() == stage::checking );
    CHECK( client.progress() == 0 );
}

TEST_CASE( "guest_room_admission_and_personal_menus", "[.mp_admission_loopback]" )
{
    using namespace fp3d_multiplayer;
    using namespace std::chrono_literals;
    using test_clock = std::chrono::steady_clock;
    REQUIRE( std::getenv( "CDDA_ROOM_TEST_ROLE" ) );
    REQUIRE( std::getenv( "CDDA_ROOM_TEST_PORT" ) );
    const std::string role = std::getenv( "CDDA_ROOM_TEST_ROLE" );
    const std::string port = std::getenv( "CDDA_ROOM_TEST_PORT" );
    const std::string warning = "北面危险！100%\nKeep out.";
    REQUIRE( SDL_InitSubSystem( SDL_INIT_VIDEO ) );
    const on_out_of_scope quit_video( [] { SDL_QuitSubSystem( SDL_INIT_VIDEO ); } );
    SDL_Window_Ptr window( SDL_CreateWindow( "Guest room QA", 1280, 720, SDL_WINDOW_HIDDEN ) );
    REQUIRE( window );
    SDL_Renderer_Ptr renderer( SDL_CreateRenderer( window.get(), "software" ) );
    REQUIRE( renderer );
    GeometryRenderer_Ptr geometry = std::make_unique<DefaultGeometryRenderer>();
    tileset_cache cache;
    restore_on_out_of_scope restore_tiles( tilecontext );
    tilecontext = std::make_shared<cata_tiles>( renderer, geometry, cache );
    tilecontext->load_tileset( "retrodays", false, true, false, false );
    // With --mods magiclysm the same two-process room also exercises a
    // private preview over the actual admission and inventory channels.
    const spell_id spring( "druid_create_temporary_spring" );
    const spell_id rot( "cause_rot" );
    const spell_id storm( "storm_shipwrecker" );
    const spell_id vortex( "voidmage_horizon_vortex" );
    const spell_id seeker( "manatouched_seeker_bolts" );
    const bool magic_room = spring.is_valid();
    const trait_id raven( "DRUID_SHIFTER_RAVEN_FORM" );
    const trait_id deer( "DRUID_SHIFTER_DEER_FORM" );
    const trait_id feathers( "DRUID_SHIFTER_RAVEN_FORM_TRAITS" );
    const trait_id antlers( "DRUID_SHIFTER_DEER_FORM_TRAITS" );
    std::vector<mod_id> mods{ mod_id( "dda" ) };
    const string_id<scenario> alpha( "extscenario_alpha" );
    if( alpha.is_valid() ) {
        mods.emplace_back( "extra_mut_scens" );
    }
    if( magic_room ) {
        mods.emplace_back( "magiclysm" );
    }
    mods.emplace_back( "test_data" );
    // This opt-in fixture runs with a fresh, separate --user-dir for each process.
    const bool transfer = std::getenv( "CDDA_ROOM_TEST_MOD_SYNC" ) != nullptr;
    const mod_id extra( "mp_transfer_fixture" );
    const mod_id second( "mp_transfer_other" );
    if( transfer ) {
        REQUIRE_FALSE( extra.is_valid() );
        REQUIRE_FALSE( second.is_valid() );
        mods.push_back( extra );
        mods.push_back( second );
        if( role == "host" ) {
            for( const auto &id : { extra, second } ) {
                const auto folder = PATH_INFO::user_moddir_path().get_unrelative_path() / id.str();
                REQUIRE( std::filesystem::create_directories( folder / "nested" ) );
                std::ofstream( folder / "modinfo.json" ) <<
                        R"([{"type":"MOD_INFO","name":"联机测试","id":")" << id.str() <<
                        R"(","dependencies":["dda"]}])";
                std::ofstream( folder / "nested" / "data.json", std::ios::binary ) <<
                        "[" << std::string( id == extra ? 560000 : 200, ' ' ) << "]";
                std::ofstream( folder / "skip.cmd" ) << "not mod data";
                std::ofstream( folder / "private.txt" ) << "not mod data";
            }
            world_generator->get_mod_manager().refresh_mod_list();
            REQUIRE( extra.is_valid() );
            REQUIRE( second.is_valid() );
        }
    }
    const tripoint_rel_omt away( 31, 0, 0 );
    select_method( method::ip );
    fp3d_lan::configure( { false, 0, {} } );
    fp3d_lan::set_identity_directory( PATH_INFO::user_dir_path().get_unrelative_path() );
    const on_out_of_scope cleanup( [] { fp3d_multiplayer::stop(); } );
    const auto wait_for = [&]( const auto &ready, auto timeout ) {
        const auto until = test_clock::now() + timeout;
        while( test_clock::now() < until ) {
            fp3d_multiplayer::tick();
            if( ready() ) {
                return true;
            }
            std::this_thread::sleep_for( 10ms );
        }
        return false;
    };
    if( role == "host" ) {
        REQUIRE( world_generator->active_world );
        WORLD &world = *world_generator->active_world;
        restore_on_out_of_scope restore_options( world.WORLD_OPTIONS );
        restore_on_out_of_scope restore_mods( world.active_mod_order );
        world.active_mod_order = mods;
        world.load_options( json_loader::from_string( R"([
            {"name":"WORLD_SIMULATION_MODE","value":"modern_realtime"},
            {"name":"REALTIME_DAY_MINUTES","value":"50"}
        ])" ).get_array() );
        REQUIRE_FALSE( room_rules( world ).empty() );
        fp3d_lan::create( "Host", static_cast<std::uint16_t>( std::stoi( port ) ), false, true );
        fp3d_multiplayer::choose_save( "双端存档" );
        REQUIRE( view().host );
        REQUIRE( begin_loading( world.folder_path().get_unrelative_path() ) );
        finish_loading( true );
        clear_map();
        clear_avatar();
        clear_npcs();
        set_time_to_day();
        auto &area = get_map();
        auto &host = get_avatar();
        host.setpos( area, tripoint_bub_ms( 65, 65, 0 ) );
        const auto host_target = area.get_abs( host.pos_bub() + point::west );
        restore_on_out_of_scope restore_overlay( fp3d_spell_mode::overlay );
        if( magic_room ) {
            host.set_mutation( deer );
            host.magic->set_mana( 400 );
            host.magic->learn_spell( spring, host, true );
            area.ter_set( area.get_bub( host_target ), ter_str_id( "t_dirt" ) );
            area.ter_set( tripoint_bub_ms( 66, 64, 0 ), ter_str_id( "t_dirt" ) );
        }
        const tripoint_bub_ms sign( 67, 65, 0 );
        const override_option no_sway( "FP3D_2D_VEGETATION", "false" );
        const override_option manual_melee( "FP3D_REALTIME_AUTO_ATTACK", "false" );
        restore_on_out_of_scope speed( get_weather().windspeed );
        restore_on_out_of_scope wind_override( get_weather().windspeed_override );
        restore_on_out_of_scope heading( get_weather().winddirection );
        restore_on_out_of_scope heading_override( get_weather().wind_direction_override );
        get_weather().wind_direction_override = 45;
        get_weather().winddirection = 45;
        get_weather().windspeed_override = 29;
        get_weather().windspeed = 29;
        area.ter_set( tripoint_bub_ms( 68, 64, 0 ), ter_str_id( "t_grass_tall" ) );
        area.furn_set( sign, furn_str_id( "f_sign_warning" ).id() );
        area.set_signage( sign, warning );
        const tripoint_bub_ms animal( 69, 63, 0 );
        auto &cat = spawn_test_monster( "mon_cat", animal );
        cat.nickname = "小灯 QA";
        cat.friendly = -1;
        cat.add_effect( efftype_id( "tied" ), 1_days );
        cat.set_hp( std::max( 1, cat.get_hp_max() / 2 ) );
        area.add_item( animal, item( itype_id( "rock" ) ) );
        area.add_item( animal, item( itype_id( "hammer" ) ) );
        area.add_item( tripoint_bub_ms( 69, 64, 0 ), item( itype_id( "saw" ) ) );
        auto *car = area.add_vehicle( vproto_id( "none" ), host.pos_bub( area ), 0_degrees, 0, 0, false );
        REQUIRE( car );
        const on_out_of_scope remove_car( [&] {
            if( host.in_vehicle ) {
                area.unboard_passenger( host, host.pos_bub( area ) );
            }
            area.destroy_vehicle( car );
        } );
        int passenger = -1;
        for( const point_rel_ms mount : { point_rel_ms::zero, point_rel_ms( 1, 0 ) } ) {
            REQUIRE( car->install_part( area, mount, vpart_id( "frame" ) ) >= 0 );
            passenger = car->install_part( area, mount, vpart_id( "seat" ) );
            REQUIRE( passenger >= 0 );
            REQUIRE( car->install_part( area, mount, vpart_id( "controls" ) ) >= 0 );
        }
        const point_rel_ms bench( 1, 1 );
        REQUIRE( car->install_part( area, bench, vpart_id( "frame" ) ) >= 0 );
        REQUIRE( car->install_part( area, bench, vpart_id( "veh_table" ) ) >= 0 );
        car->is_locked = false;
        car->engine_on = true;
        area.rebuild_vehicle_level_caches();
        area.build_map_cache( 0, true );
        realtime::native_player_simulation sim( *g, area, host, get_creature_tracker(), get_weather(),
                get_timed_events(), get_scent(), realtime::player_id{ 1 }, 50 );
        realtime::local_transport transport;
        realtime::game_session session( sim, transport );
        admission_server server( sim, session );
        sim.step( 50ms, {} );
        server.initialize( sim.snapshot( realtime::player_id{ 1 }, {} ) );
        REQUIRE( server.initialized() );
        area.board_vehicle( host.pos_bub( area ), &host );
        REQUIRE( host.in_vehicle );
        host.controlling_vehicle = true;
        REQUIRE( car->get_driver( area ) == &host );
        REQUIRE( car->realtime_entity_id );
        REQUIRE( realtime::set_autodrive_kmh( area, host, car->realtime_entity_id, 30 ) );
        REQUIRE( realtime::ensure_part_identity( *car, passenger ) );
        std::cout << "loopback host ready" << std::endl;
        REQUIRE( wait_for( [] { return view().members.size() == 2; }, 75s ) );
        REQUIRE_FALSE( view().members.back().host );
        if( alpha.is_valid() ) {
            const auto original = get_scenario();
            REQUIRE( wait_for( [&] {
                server.service();
                for( const auto &line : chat::lines( 120 ) ) {
                    if( line.text.find( "verified-threshold" ) != std::string::npos ) {
                        return true;
                    }
                }
                return false;
            }, 40s ) );
            REQUIRE( realtime::online_guests().size() == 1 );
            auto &remote = *realtime::online_guests().begin()->second;
            CHECK( remote.name == "Mutant" );
            CHECK( remote.has_permanent_trait( trait_id( "THRESH_ALPHA" ) ) );
            CHECK( remote.has_permanent_trait( trait_id( "ALPHA_COMPLEX" ) ) );
            CHECK_FALSE( host.has_trait( trait_id( "THRESH_ALPHA" ) ) );
            CHECK( get_scenario() == original );
            CHECK( server.living_players().size() == 2 );
            REQUIRE( wait_for( [] { return view().members.size() == 1; }, 10s ) );
            return;
        }
        avatar guest;
        clear_character( guest );
        guest.setID( character_id( 75382 ) );
        guest.name = "Reader";
        guest.setpos( area, tripoint_bub_ms( 66, 65, 0 ) );
        if( magic_room ) {
            guest.set_mutation( raven );
            guest.magic->set_mana( 300 );
            guest.magic->learn_spell( spring, guest, true );
            guest.magic->learn_spell( rot, guest, true );
            guest.magic->get_spell( rot ).set_level( guest, 25 );
            for( const auto &id : { storm, vortex, seeker } ) {
                guest.magic->learn_spell( id, guest, true );
                guest.magic->get_spell( id ).set_level( guest, 25 );
            }
            area.update_visibility_cache( 0 );
            fp3d_spell_mode::overlay = fp3d_spell_mode::footprint( host, host.magic->get_spell( spring ),
                                       host_target );
            REQUIRE( fp3d_spell_mode::overlay->valid );
        }
        guest.set_skill_level( skill_id( "survival" ), 5 );
        guest.set_knowledge_level( skill_id( "survival" ), 5 );
        item apple( itype_id( "apple" ) );
        apple.set_flag( flag_id( "HIDDEN_POISON" ) );
        if( magic_room ) {
            item bottle( itype_id( "bottle_plastic" ) );
            REQUIRE( bottle.put_in( item( itype_id( "flask_shadow_field" ), calendar::turn, 2 ),
                                    pocket_type::CONTAINER ).success() );
            guest.set_wielded_item( bottle );
        } else {
            const trait_id crewcut( "hair_crewcut" );
            const trait_id medium( "hair_medium" );
            host.set_mutation( crewcut, crewcut->variant( "red" ) );
            guest.set_mutation( medium, medium->variant( "black" ) );
            host.set_mutation( trait_id( "ALBINO" ) );
            guest.set_mutation( trait_id( "FACIAL_HAIR_BEARD" ) );
            guest.set_mutation( trait_id( "ELFAEYES" ) );
            host.set_wielded_item( item( itype_id( "wrench" ) ) );
            guest.set_wielded_item( item( itype_id( "cordless_drill" ) ) );
        }
        const auto explored = guest.pos_abs_omt() + away;
        overmap_buffer.ter( explored );
        overmap_buffer.set_seen( explored, om_vision_level::full );
        character_record record;
        record.world = world_id();
        record.owner = view().members.back().player_id;
        record.native_id = guest.getID().get_value();
        record.name = guest.name;
        record.profession = guest.prof->ident().str();
        record.x = guest.pos_abs().x() + 0.5;
        record.y = guest.pos_abs().y() + 0.5;
        record.z = guest.posz();
        guest.in_vehicle = true;
        record.seat = realtime::saved_seat{ car->realtime_entity_id,
                       car->part( passenger ).realtime_part_id, 0, 0 };
        REQUIRE( store_character( world.folder_path(), record, &guest, scenario::generic()->ident().str() ) );
        realtime::fixed_step_scheduler scheduler;
        auto previous_frame = test_clock::now();
        bool complete = false;
        bool released = false;
        bool guest_drove = false;
        bool switched = false;
        bool held_polearm = false;
        int before_barbs = 0;
        bool barbs_fired = false;
        bool book_offered = false;
        bool book_finished = false;
        const skill_id fabrication( "fabrication" );
        const int host_skill = host.get_knowledge_level( fabrication );
        bool timed_work = false;
        bool saw_acceleration = false;
        bool shifted = false;
        bool reverted = false;
        REQUIRE( wait_for( [&] {
            const auto now = test_clock::now();
            const auto elapsed = now - previous_frame;
            previous_frame = now;
            if( elapsed >= scheduler.time_until_input_window() ) {
                server.collect_motion();
            }
            scheduler.advance( session, elapsed, false,
                               transport.has_input_edge( sim, sim.time().tick, sim.state_version() ) );
            session.receive_events();
            server.service();
            if( before_barbs && !barbs_fired ) {
                auto *remote = realtime::guest_at( guest.pos_abs() );
                if( remote && remote->get_stored_kcal() == before_barbs - trait_id( "BARBS" )->cost ) {
                    CHECK_FALSE( remote->activity );
                    CHECK_FALSE( host.has_trait( trait_id( "BARBS" ) ) );
                    barbs_fired = true;
                }
            }
            if( magic_room && switched && !reverted ) {
                auto *remote = realtime::guest_at( guest.pos_abs() );
                if( remote && remote->has_active_mutation( raven ) && !shifted ) {
                    REQUIRE( remote->has_trait( feathers ) );
                    REQUIRE_FALSE( host.has_trait( feathers ) );
                    bool close = false;
                    REQUIRE( fp3d_abilities::direct_mutation( host, deer ) );
                    REQUIRE( fp3d_abilities::execute( host, deer, close ) );
                    REQUIRE( host.has_trait( antlers ) );
                    REQUIRE_FALSE( remote->has_trait( antlers ) );
                    shifted = true;
                }
                if( shifted && remote && remote->is_dead_state() ) {
                    FAIL( "raven died" );
                }
                if( shifted && remote && !remote->has_active_mutation( raven ) && !host.activity ) {
                    REQUIRE_FALSE( remote->has_trait( feathers ) );
                    REQUIRE( host.has_active_mutation( deer ) );
                    bool close = false;
                    REQUIRE( fp3d_abilities::execute( host, deer, close ) );
                    REQUIRE_FALSE( host.has_trait( antlers ) );
                    reverted = true;
                }
            }
            if( const auto *driver = car->get_driver( area ); driver && driver != &host ) {
                guest_drove = released && driver->getID() == guest.getID();
            }
            for( const auto &line : chat::lines( 120 ) ) {
                if( !magic_room && !held_polearm && line.text.find( "verified-hand-tools" ) != std::string::npos ) {
                    auto *remote = realtime::guest_at( guest.pos_abs() );
                    REQUIRE( remote );
                    REQUIRE( remote->get_wielded_item() );
                    CHECK( remote->get_wielded_item()->typeId().str() == "cordless_drill" );
                    CHECK( fp3d_snapshot::capture_camera( host, area, 0, 0 ).held_item_type == "wrench" );
                    const trait_id crewcut( "hair_crewcut" );
                    host.set_mut_variant( crewcut, crewcut->variant( "blond" ) );
                    host.unset_mutation( trait_id( "ALBINO" ) );
                    host.set_mutation( trait_id( "SKIN_TAN" ) );
                    REQUIRE( host.wear_item( item( itype_id( "helmet_army" ) ), false ) );
                    item jacket( itype_id( "jacket_leather" ) );
                    jacket.set_itype_variant( "jacket_leather_brown" );
                    REQUIRE( remote->wear_item( jacket, false ) );
                    host.set_wielded_item( item( itype_id( "knife_combat" ) ) );
                    remote->set_wielded_item( item( itype_id( "halberd" ) ) );
                    host.add_effect( efftype_id( "stunned" ), 5_minutes );
                    remote->add_effect( efftype_id( "bleed" ), 5_minutes, bodypart_id( "arm_l" ) );
                    REQUIRE( host.has_effect( efftype_id( "stunned" ) ) );
                    REQUIRE( remote->has_effect( efftype_id( "bleed" ) ) );
                    CHECK_FALSE( fp3d_hud::capture( host ).held_two_handed.value_or( true ) );
                    CHECK( fp3d_hud::capture_peer( *remote ).held_two_handed.value_or( false ) );
                    held_polearm = true;
                }
                if( !magic_room && held_polearm && !switched &&
                    line.text.find( "verified-polearm-grip" ) != std::string::npos ) {
                    auto *remote = realtime::guest_at( guest.pos_abs() );
                    REQUIRE( remote );
                    host.get_wielded_item().remove_item();
                    host.remove_effect( efftype_id( "stunned" ) );
                    remote->remove_effect( efftype_id( "bleed" ) );
                    const auto gear = []( item &it ) {
                        return it.typeId() == itype_id( "jacket_leather" ) ||
                               it.typeId() == itype_id( "helmet_army" );
                    };
                    CHECK( host.remove_worn_items_with( gear ).size() == 1 );
                    CHECK( remote->remove_worn_items_with( gear ).size() == 1 );
                    remote->set_wielded_item( apple );
                    remote->set_mutation( trait_id( "BARBS" ) );
                    remote->set_stored_kcal( remote->get_healthy_kcal() );
                    before_barbs = remote->get_stored_kcal();
                    switched = true;
                }
                if( !switched && line.text.find( "verified-flask-preview" ) != std::string::npos ) {
                    auto *remote = realtime::guest_at( guest.pos_abs() );
                    REQUIRE( remote );
                    REQUIRE( remote->get_wielded_item() );
                    REQUIRE( remote->get_wielded_item()->only_item().charges == 2 );
                    // Both directions share a creature delta, independently of
                    // the held-item update and each player's private preview.
                    const spell missile( spell_id( "magic_missile" ) );
                    fp3d_spell_fx::reset();
                    fp3d_spell_fx::cast( missile, host, remote->pos_bub() );
                    fp3d_spell_fx::cast( missile, *remote, host.pos_bub() );
                    REQUIRE( fp3d_spell_fx::local.size() == 2 );
                    CHECK( fp3d_spell_fx::local.back().to == host.pos_abs() );
                    remote->set_wielded_item( apple );
                    switched = true;
                }
                if( !released && line.text.find( "release-station" ) != std::string::npos ) {
                    if( car->get_driver( area ) == &host ) {
                        host.controlling_vehicle = false;
                        released = true;
                    }
                }
                if( !magic_room && !book_offered && line.text.find( "offer-manual" ) != std::string::npos ) {
                    auto *remote = realtime::guest_at( guest.pos_abs() );
                    REQUIRE( remote );
                    remote->set_wielded_item( item( itype_id( "manual_fabrication" ) ) );
                    remote->set_knowledge_level( fabrication, 0 );
                    remote->identify( *remote->get_wielded_item() );
                    book_offered = true;
                }
                if( book_offered && !book_finished && line.text.find( "advance-manual" ) != std::string::npos ) {
                    auto *remote = realtime::guest_at( guest.pos_abs() );
                    REQUIRE( remote );
                    if( remote->activity.id() == activity_id( "ACT_READ" ) ) {
                        // Accelerate the fixture, leaving chapter XP and stopping to the simulation.
                        remote->activity.moves_left = 1;
                    } else {
                        REQUIRE( remote->get_knowledge_level( fabrication ) == 3 );
                        CHECK( host.get_knowledge_level( fabrication ) == host_skill );
                        book_finished = true;
                    }
                }
                if( !timed_work && line.text.find( "begin-work-speed" ) != std::string::npos ) {
                    auto *remote = realtime::guest_at( guest.pos_abs() );
                    REQUIRE( remote );
                    sim.set_room_work_clock( true );
                    host.assign_activity( activity_id( "ACT_WAIT" ), to_moves<int>( 2_minutes ), 0 );
                    // Run a calendar wait beside a ten-second job on the legacy 10x room.
                    remote->assign_activity( activity_id( "ACT_DATA_HANDLING" ), to_moves<int>( 48_minutes ) );
                    CHECK( sim.remaining_for( *remote ) == 10s );
                    timed_work = true;
                }
                if( line.text.find( "verified-room-menu" ) != std::string::npos ) {
                    complete = true;
                }
            }
            saw_acceleration |= sim.work_accelerated();
            return complete || view().members.size() != 2;
        }, 65s ) );
        REQUIRE( complete );
        CHECK( saw_acceleration );
        CHECK_FALSE( sim.work_accelerated() );
        CHECK_FALSE( host.activity );
        std::cout << "loopback host stopped acceleration after the shorter job" << std::endl;
        REQUIRE( switched );
        if( !magic_room ) {
            CHECK( barbs_fired );
            CHECK( book_finished );
        }
        if( magic_room ) {
            REQUIRE( shifted );
            REQUIRE( reverted );
            REQUIRE( fp3d_spell_mode::overlay );
            CHECK( fp3d_spell_mode::overlay->target == host_target );
            REQUIRE( fp3d_spell_mode::overlay->area.size() == 1 );
            CHECK( fp3d_spell_mode::overlay->area.front() == host_target );
            std::cout << "loopback host retained its own spring preview" << std::endl;
        }
        CHECK( released );
        CHECK( guest_drove );
        CHECK( realtime::autodrive_kmh( host ) == 30 );
        const auto *passenger_after_drive = realtime::guest_at( guest.pos_abs() );
        REQUIRE( passenger_after_drive );
        CHECK( realtime::autodrive_kmh( *passenger_after_drive ) == 65 );
        CHECK_FALSE( car->get_driver( area ) );
        CHECK( car->boarded_parts().size() == 2 );
        CHECK_FALSE( host.get_wielded_item() );
        CHECK_FALSE( host.maybe_get_value( "fp3d_auto_stairs" ) );

        // The room nickname is Guest, the character name is Reader. Exercise
        // the real command queue, passenger cleanup and guest respawn request.
        auto *remote = realtime::guest_at( guest.pos_abs() );
        REQUIRE( remote );
        REQUIRE_FALSE( host.is_dead_state() );
        REQUIRE_FALSE( chat::take_command() );
        enter_room_chat( "/kill Guest" );
        server.checkpoint_changes( false );
        REQUIRE( remote->is_dead_state() );
        CHECK( awaiting_respawn( *remote ) );
        CHECK_FALSE( remote->in_vehicle );
        CHECK_FALSE( remote->activity );
        CHECK_FALSE( host.is_dead_state() );
        CHECK( host.in_vehicle );
        CHECK( server.living_players().size() == 1 );
        REQUIRE( wait_for( [&] {
            server.service();
            server.checkpoint_changes( false );
            for( const auto &line : chat::lines( 120 ) ) {
                if( line.text.find( "verified-room-kill" ) != std::string::npos ) {
                    return true;
                }
            }
            return false;
        }, 10s ) );
        REQUIRE( view().members.size() == 2 );
        CHECK( server.living_players().size() == 2 );
        CHECK_FALSE( host.is_dead_state() );
        CHECK( host.in_vehicle );
        CHECK_FALSE( remote->in_vehicle );
        CHECK_FALSE( area.veh_at( remote->pos_abs() ) );
        CHECK( square_dist( remote->pos_abs(), host.pos_abs() ) <= 3 );
        std::cout << "loopback host killed Guest and kept both players connected" << std::endl;
        if( !magic_room ) {
            const auto origin = host.pos_abs();
            const auto far = origin + point( 168, 0 );
            auto region = realtime::region_for( area, far );
            REQUIRE( region );
            REQUIRE_FALSE( area.inbounds( far ) );
            // An extra destination exists only for the relocation. Neither
            // client knows the destination's coordinates or its contents.
            avatar destination;
            clear_character( destination );
            destination.setID( character_id( 82713 ) );
            {
                const swap_map context( *region );
                const auto center = region->get_bub( far );
                for( const auto &p : region->points_in_radius( center, 5 ) ) {
                    region->ter_set( p, ter_id( "t_pavement" ) );
                    region->furn_set( p, furn_id( "f_null" ) );
                }
                destination.setpos( *region, center );
            }
            const realtime::player_id beacon{ 21 };
            REQUIRE( sim.attach_guest( beacon, destination, 0 ) );
            const bool moved = sim.teleport_player( realtime::player_id{ 2 }, beacon );
            sim.detach_guest( beacon );
            REQUIRE( moved );
            REQUIRE( square_dist( remote->pos_abs(), far ) == 1 );
            const auto pet_tile = remote->pos_abs() + point( 3, 0 );
            const auto hostile_tile = remote->pos_abs() + point( -2, 0 );
            REQUIRE( remote->wear_item( item( itype_id( "backpack" ) ), false ) );
            remote->set_wielded_item( item( itype_id( "rock" ) ) );
            const auto cabinet = region->get_bub( remote->pos_abs() + point::north );
            const auto hatch = region->get_bub( remote->pos_abs() + point::south );
            shared_ptr_fast<monster> hostile;
            vehicle *remote_car = nullptr;
            int hatch_index = -1;
            const on_out_of_scope remove_remote( [&] {
                const swap_map local( *region );
                if( remote_car ) {
                    region->destroy_vehicle( remote_car );
                }
                region->i_clear( cabinet );
                region->furn_set( cabinet, furn_id( "f_null" ) );
            } );
            {
                const swap_map context( *region );
                region->i_clear( cabinet );
                region->furn_set( cabinet, furn_id( "f_locker" ) );
                region->set_furniture_turns( cabinet, 1 );
                region->add_item( cabinet, item( itype_id( "hammer" ) ) );
                remote_car = region->add_vehicle( vproto_id( "none" ), hatch, 0_degrees, 0, 0, false );
                REQUIRE( remote_car );
                REQUIRE( remote_car->install_part( *region, point_rel_ms::zero, vpart_id( "frame" ) ) >= 0 );
                hatch_index = remote_car->install_part( *region, point_rel_ms::zero, vpart_id( "door" ) );
                REQUIRE( hatch_index >= 0 );
                remote_car->is_locked = false;
                region->rebuild_vehicle_level_caches();
                auto &pet = spawn_test_monster( "mon_cat", region->get_bub( pet_tile ) );
                pet.nickname = "Remote QA";
                pet.friendly = -1;
                pet.add_effect( efftype_id( "tied" ), 1_days );
                auto &danger = spawn_test_monster( "mon_zombie", region->get_bub( hostile_tile ) );
                hostile = get_creature_tracker().shared_monster( danger );
                REQUIRE( hostile );
                danger.set_moves( -1000000 );
                danger.add_effect( efftype_id( "tied" ), 1_days );
                region->build_map_cache( 0, true );
            }
            previous_frame = test_clock::now();
            const auto acknowledged = [&]( const std::string &message ) {
                return wait_for( [&] {
                    const auto now = test_clock::now();
                    scheduler.advance( session, now - previous_frame, false, false );
                    previous_frame = now;
                    session.receive_events();
                    server.service();
                    for( const auto &line : chat::lines( 120 ) ) {
                        if( line.text.find( message ) != std::string::npos ) {
                            return true;
                        }
                    }
                    return false;
                }, 12s );
            };
            REQUIRE( acknowledged( "verified-remote-map" ) );
            REQUIRE( remote_car->part( hatch_index ).open );
            CHECK( &get_map() == &area );
            const auto local = fp3d_hud::capture( host );
            CHECK( std::none_of( local.effect_icons.begin(), local.effect_icons.end(),
            []( const auto &entry ) { return entry.is_hostile_alert(); } ) );
            {
                const swap_map context( *region );
                hostile->friendly = -1;
                region->i_clear( cabinet );
                region->furn_set( cabinet, furn_id( "f_chair" ) );
                region->set_furniture_turns( cabinet, 2 );
                remote_car->close( *region, hatch_index );
            }
            REQUIRE( acknowledged( "verified-object-delta" ) );
            CHECK_FALSE( remote->get_wielded_item() );
            CHECK( remote->has_amount( itype_id( "rock" ), 1 ) );
            CHECK_FALSE( host.has_amount( itype_id( "rock" ), 1 ) );
            const auto *pet = get_creature_tracker().creature_at<monster>( pet_tile );
            REQUIRE( pet );
            REQUIRE( &get_map() == &area );
            share_combat_text( *remote, *pet, 7, m_critical, {}, false );
            record_creature_impact( *pet, 7 );
            REQUIRE( acknowledged( "verified-remote-impact" ) );
            // Verify the remote actor's own attack preference on a map that the host cannot see.
        {
            const swap_map context( *region );
            auto &enemy = spawn_test_monster( "mon_zombie", region->get_bub( remote->pos_abs() + point::east ) );
            enemy.set_moves( -1000000 );
            enemy.add_effect( efftype_id( "tied" ), 1_days );
            remote->recoil = 0;
        }
        REQUIRE( acknowledged( "verified-auto-melee" ) );
        CHECK_FALSE( get_option<bool>( "FP3D_REALTIME_AUTO_ATTACK" ) );
        CHECK( remote->recoil > 0 );
        CHECK_FALSE( sim.local_attack_progress() );
        CHECK( &get_map() == &area );
        enter_room_chat( "/tp Guest Host" );
            server.checkpoint_changes( false );
            REQUIRE( square_dist( remote->pos_abs(), origin ) <= 3 );
            REQUIRE( acknowledged( "verified-back-home" ) );
            CHECK( host.pos_abs() == origin );
            CHECK( square_dist( remote->pos_abs(), origin ) <= 3 );
            CHECK( host.in_vehicle );
            std::cout << "loopback host maintained a separate guest region and reunited" << std::endl;
        }
        return;
    }

    REQUIRE( role == "guest" );
    ImGuiContext *previous = ImGui::GetCurrentContext();
    ImGuiContext *context = ImGui::CreateContext();
    ImGui::SetCurrentContext( context );
    const on_out_of_scope restore_context( [&] {
        ImGui::DestroyContext( context );
        ImGui::SetCurrentContext( previous );
    } );
    ImGui::GetIO().IniFilename = nullptr;
    ImGui::GetIO().DisplaySize = { 1280.f, 720.f };
    restore_on_out_of_scope palette( windowsPalette );
    restore_on_out_of_scope colors( get_all_colors() );
    color_loader<SDL_Color>().load( windowsPalette );
    init_colors();
    REQUIRE( ImGui_ImplSDLRenderer3_Init( renderer.get() ) );
    const on_out_of_scope shutdown( [] { ImGui_ImplSDLRenderer3_Shutdown(); } );
    REQUIRE( ImGui::GetIO().Fonts->AddFontFromFileTTF( "data/font/unifont.ttf", 18, nullptr,
             ImGui::GetIO().Fonts->GetGlyphRangesChineseFull() ) );
    admission_client client;
    auto &screen = client.world_view;
    const auto draw = [&]() {
        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui::NewFrame();
        ImGui::LogToBuffer();
        screen.menu->draw();
        const std::string captured = GImGui->LogBuffer.c_str();
        ImGui::LogFinish();
        ImGui::Render();
        SDL_RenderClear( renderer.get() );
        ImGui_ImplSDLRenderer3_RenderDrawData( ImGui::GetDrawData(), renderer.get() );
        SDL_RenderPresent( renderer.get() );
        return captured;
    };
    fp3d_multiplayer::join( "127.0.0.1:" + port, "Guest" );
    REQUIRE( wait_for( guest_update_ready, 15s ) );
    // Peeking in the SDL wait must not consume the admission message.
    REQUIRE( guest_update_ready() );
    const auto receive = [&]( const auto &ready ) {
        const bool arrived = wait_for( [&] {
            client.service();
            return ready() || client.failed || !client.error.empty();
        }, 15s );
        CAPTURE( client.error, client.failed, client.waiting, static_cast<int>( view().error ),
                 screen.players.size(), screen.terrain.cells.size(), screen.inventory != nullptr );
        REQUIRE( arrived );
        REQUIRE( ready() );
    };
    CHECK_FALSE( client.can_join() );
    receive( [&] { return client.ready(); } );
    CHECK( client.selected_save() == "双端存档" );
    REQUIRE( client.can_join() );
    REQUIRE( view().members.front().name == "Host" );
    REQUIRE( view().members.back().name == "Guest" );
    REQUIRE( view().members.size() == 2 );
    CHECK( std::string( client.lobby_status( view().members.front() ) ) ==
           fp3d_ui::text( "In game", "游戏中" ) );
    for( const auto &stage : std::vector<std::pair<std::string, std::string>>{
             { "creating", fp3d_ui::text( "Creating character", "创建角色中" ) },
             { "loading", fp3d_ui::text( "Loading game", "载入游戏中" ) },
             { "waiting", fp3d_ui::text( "In room", "房间中" ) }
         } ) {
        client.report_preparation( stage.first );
        receive( [&] { return client.lobby_status( view().members.back() ) == stage.second; } );
    }
    REQUIRE( client.request() );
    receive( [&] { return client.choosing; } );
    if( transfer ) {
        using room_mods::stage;
        auto &download = client.mod_download;
        receive( [&] { return download.state() != stage::checking; } );
        CAPTURE( download.error() );
        REQUIRE( download.state() == stage::offered );
        REQUIRE( download.list().size() == 2 );
        CHECK( download.list()[0].id == extra.str() );
        CHECK( download.list()[0].size > 560000 );
        CHECK( download.list()[1].size > 200 );
        CHECK( download.total() == download.list()[0].size + download.list()[1].size );
        CHECK( download.progress() == 0 );
        REQUIRE_FALSE( extra.is_valid() );
        WORLD before( "guest-before" );
        std::string missing;
        CHECK( client.configure( before, {}, missing ) == join_check::missing_mod );
        CHECK( missing == extra.str() );
        download.start();
        receive( [&] { return download.progress() > 0 || download.state() == stage::failed; } );
        REQUIRE( download.state() == stage::downloading );
        download.cancel();
        REQUIRE( download.state() == stage::offered );
        REQUIRE( download.progress() == 0 );
        REQUIRE_FALSE( extra.is_valid() );
        download.start();
        receive( [&] { return download.state() != stage::downloading; } );
        CAPTURE( download.error() );
        REQUIRE( download.state() == stage::none );
        REQUIRE( extra.is_valid() );
        REQUIRE( second.is_valid() );
        const auto root = PATH_INFO::user_moddir_path().get_unrelative_path();
        for( const auto &id : { extra, second } ) {
            const auto dir = id->path.get_unrelative_path();
            CHECK( dir.parent_path().parent_path().lexically_normal() == root.lexically_normal() );
            CHECK( std::filesystem::file_size( dir / "nested" / "data.json" ) ==
                   ( id == extra ? 560002 : 202 ) );
            CHECK_FALSE( std::filesystem::exists( dir / "skip.cmd" ) );
            CHECK_FALSE( std::filesystem::exists( dir / "private.txt" ) );
        }
        std::cout << "Two missing mods installed, cancelled partial transfer discarded" << std::endl;
    }
    if( alpha.is_valid() ) {
        REQUIRE( client.characters.empty() );
    } else {
        REQUIRE( client.characters.size() == 1 );
        REQUIRE( client.characters.front().name == "Reader" );
    }
    {
        WORLD temporary( "guest-test" );
        std::string missing;
        int prompts = 0;
        const bool mismatch = std::getenv( "CDDA_ROOM_TEST_MISMATCH" ) != nullptr;
        if( mismatch ) {
            WORLD declined( "guest-test" );
            REQUIRE( client.configure( declined, [&] { ++prompts; return false; }, missing ) == join_check::declined );
            REQUIRE_FALSE( client.enter( alpha.is_valid() ? "host" : client.characters.front().id ) );
        }
        REQUIRE( client.configure( temporary, [&] { ++prompts; return true; }, missing ) == join_check::ready );
        REQUIRE( prompts == ( mismatch ? 2 : 0 ) );
        REQUIRE( temporary.active_mod_order == mods );
    }
    if( alpha.is_valid() ) {
        const auto original = get_scenario();
        const on_out_of_scope reset( [original] { set_scenario( original ); } );
        set_scenario( &alpha.obj() );
        avatar draft;
        prepare_mutant( draft, *profession::generic(), "ALPHA_COMPLEX" );
        REQUIRE( draft.has_permanent_trait( trait_id( "ALPHA_COMPLEX" ) ) );
        client.draft = guest_choices( draft );
    }
    restore_on_out_of_scope restore_world( world_generator->active_world );
    world_generator->active_world = nullptr;
    std::this_thread::sleep_for( 300ms );
    if( alpha.is_valid() ) {
        // The same mutations are illegal before the threshold. A rejection
        // must leave the room usable for a subsequent valid draft.
        const auto valid = client.draft;
        const auto at = client.draft.find( alpha.str() );
        REQUIRE( at != std::string::npos );
        client.draft.replace( at, alpha.str().size(), "extscenario_prethresh" );
        REQUIRE( client.enter( "host" ) );
        receive( [&] { return !client.waiting; } );
        REQUIRE( client.error == "trait_unavailable" );
        REQUIRE( client.admitted.id.empty() );
        client.draft = valid;
        std::this_thread::sleep_for( 550ms ); // Server creation cooldown.
    }
    REQUIRE( client.enter( alpha.is_valid() ? "host" : client.characters.front().id ) );
    receive( [&] { return !client.admitted.id.empty(); } );
    receive( [&] { return !screen.players.empty() && !screen.terrain.cells.empty(); } );
    receive( [&] { return !screen.hud.body_regions.empty(); } );
    {
        // Even with the host's animation off, a guest can animate the received map.
        REQUIRE( screen.environment );
        REQUIRE( screen.environment->wind_speed == 29 );
        REQUIRE( screen.environment->wind_direction == 45 );
        const auto grass = std::find_if( screen.terrain.cells.begin(), screen.terrain.cells.end(),
        []( const auto &entry ) { return entry.second.first == "t_grass_tall" && !entry.second.remembered; } );
        REQUIRE( grass != screen.terrain.cells.end() );
        const point_abs_ms pos( grass->first.first, grass->first.second );
        const override_option animate( "ANIMATIONS", "true" );
        const override_option sway( "FP3D_2D_VEGETATION", "true" );
        fp3d_vegetation::wind wind;
        bool left = false;
        bool right = false;
        for( int t = 0; t <= 1000; t += 50 ) {
            wind.update( t, screen.environment->wind_speed, true );
            const auto pose = peer_foliage( wind, grass->second, pos, false );
            REQUIRE( pose.ground_cover );
            left |= pose.bend < 0.f;
            right |= pose.bend > 0.f;
        }
        CHECK( left );
        CHECK( right );
    }
    if( alpha.is_valid() ) {
        CHECK( client.admitted.name == "Mutant" );
        const auto key = view().members.front().connection_id;
        screen.request_inventory( key, 9 );
        receive( [&] { return screen.inventory && screen.menu; } );
        const auto &traits = screen.inventory->profile.traits;
        for( const auto &id : { "THRESH_ALPHA", "ALPHA_COMPLEX" } ) {
            CAPTURE( id );
            CHECK( std::find( traits.begin(), traits.end(), trait_id( id ) ) != traits.end() );
        }
        REQUIRE( send_message( key, fp3d_net::kind::chat, "verified-threshold" ) );
        receive( [] {
            for( const auto &line : chat::lines( 120 ) ) {
                if( line.text.find( "verified-threshold" ) != std::string::npos ) {
                    return true;
                }
            }
            return false;
        } );
        return;
    }
    REQUIRE( screen.hud.body_regions.size() == 6 );
    for( const auto &part : screen.hud.body_regions ) {
        CHECK_FALSE( part.label.empty() );
    }
    CHECK( screen.hud.expanded.size() >= 9 );
    const auto writing = std::find_if( screen.terrain.cells.begin(), screen.terrain.cells.end(),
    [&]( const auto &cell ) { return cell.second.writing.find( warning ) != std::string::npos; } );
    REQUIRE( writing != screen.terrain.cells.end() );
    screen.inspect_tile( tripoint_abs_ms( writing->first.first, writing->first.second, 0 ), true );
    REQUIRE( screen.inspection );
    REQUIRE_FALSE( screen.inspection->lines.empty() );
    CHECK( screen.inspection->lines.front().text.find( warning ) != std::string::npos );
    const auto key = view().members.front().connection_id;
    if( !magic_room ) {
        receive( [&] { return screen.hud.held_item_icon.id == "cordless_drill"; } );
        CHECK( screen.reach_weapon.empty() );
        const auto scene = capture_peer_scene( screen, screen.players, false );
        REQUIRE( scene.held_item_type == "cordless_drill" );
        const auto shows_layer = []( const auto &frame, bool self, const std::string &style,
                                     const std::string &color = "" ) {
            return std::any_of( frame.sprites.begin(), frame.sprites.end(), [&]( const auto &image ) {
                return image.is_avatar == self && std::any_of( image.overlays.begin(), image.overlays.end(),
                [&]( const auto &layer ) { return layer.first == style && layer.second == color; } );
            } );
        };
        CHECK( shows_layer( scene, true, "mutation_hair_medium", "black" ) );
        CHECK( shows_layer( scene, false, "mutation_hair_crewcut", "red" ) );
        CHECK( shows_layer( scene, false, "mutation_ALBINO" ) );
        CHECK( shows_layer( scene, true, "mutation_FACIAL_HAIR_BEARD" ) );
        CHECK( shows_layer( scene, true, "mutation_ELFAEYES" ) );
        CHECK_FALSE( shows_layer( scene, true, "mutation_ALBINO" ) );
        CHECK( std::any_of( scene.sprites.begin(), scene.sprites.end(), []( const auto &image ) {
            return !image.is_avatar && std::any_of( image.overlays.begin(), image.overlays.end(),
            []( const auto &layer ) { return layer.first == "wielded_wrench"; } );
        } ) );
        REQUIRE( send_message( key, fp3d_net::kind::chat, "verified-hand-tools" ) );
        receive( [&] { return screen.hud.held_item_icon.id == "halberd"; } );
        const auto polearm = capture_peer_scene( screen, screen.players, false );
        const auto has_stun = []( const auto &image ) {
            return std::find( image.status_icons.begin(), image.status_icons.end(),
                              "overlay_effect_stunned" ) != image.status_icons.end();
        };
        CHECK( std::any_of( polearm.sprites.begin(), polearm.sprites.end(), [&]( const auto &image ) {
            return !image.is_avatar && has_stun( image ) && !image.bleeding;
        } ) );
        CHECK( std::any_of( polearm.sprites.begin(), polearm.sprites.end(), [&]( const auto &image ) {
            return image.is_avatar && !has_stun( image ) && image.bleeding;
        } ) );
        CHECK( polearm.held_item_type == "halberd" );
        CHECK( shows_layer( polearm, false, "mutation_hair_crewcut", "blond" ) );
        CHECK_FALSE( shows_layer( polearm, false, "mutation_hair_crewcut", "red" ) );
        CHECK( shows_layer( polearm, true, "mutation_hair_medium", "black" ) );
        CHECK_FALSE( shows_layer( polearm, false, "mutation_ALBINO" ) );
        CHECK( shows_layer( polearm, false, "mutation_SKIN_TAN" ) );
        CHECK( shows_layer( polearm, true, "mutation_ELFAEYES" ) );
        CHECK( shows_layer( polearm, false, "worn_helmet_army" ) );
        CHECK( shows_layer( polearm, true, "worn_jacket_leather", "jacket_leather_brown" ) );
        CHECK_FALSE( shows_layer( polearm, true, "worn_helmet_army" ) );
        CHECK_FALSE( shows_layer( polearm, false, "worn_jacket_leather", "jacket_leather_brown" ) );
        CHECK( shows_layer( polearm, true, "wielded_halberd" ) );
        CHECK_FALSE( shows_layer( polearm, true, "wielded_cordless_drill" ) );
        CHECK( polearm.hud.held_two_handed.value_or( false ) );
        CHECK( std::any_of( polearm.sprites.begin(), polearm.sprites.end(), []( const auto &image ) {
            return !image.is_avatar && std::any_of( image.overlays.begin(), image.overlays.end(),
            []( const auto &layer ) { return layer.first == "wielded_knife_combat"; } );
        } ) );
        // The server rate limits chat acknowledgments to one every 500 ms.
        std::this_thread::sleep_for( 510ms );
        REQUIRE( send_message( key, fp3d_net::kind::chat, "verified-polearm-grip" ) );
        receive( [&] { return screen.hud.held_item_icon.id == "apple"; } );
        CHECK_FALSE( screen.hud.held_two_handed.value_or( true ) );
        const auto unequipped = capture_peer_scene( screen, screen.players, true );
        CHECK( std::none_of( unequipped.sprites.begin(), unequipped.sprites.end(), [&]( const auto &image ) {
            return image.kind == fp3d_snapshot::sprite_kind::character && ( has_stun( image ) || image.bleeding );
        } ) );
        CHECK( unequipped.held_item_type == "apple" );
        CHECK_FALSE( shows_layer( unequipped, true, "worn_jacket_leather", "jacket_leather_brown" ) );
        CHECK_FALSE( shows_layer( unequipped, false, "worn_helmet_army" ) );
        CHECK_FALSE( shows_layer( unequipped, false, "wielded_knife_combat" ) );
        std::cout << "loopback guest verified drill -> two-handed halberd -> apple" << std::endl;
        screen.request_inventory( key, 9 );
        receive( [&] { return screen.inventory && screen.menu; } );
        REQUIRE( screen.inventory->ready.count( trait_id( "BARBS" ) ) );
        draw();
        const char *label = "Activate · Aim";
        REQUIRE( draw().find( label ) != std::string::npos );
        ImGuiWindow *actions = nullptr;
        for( auto *window : GImGui->Windows ) {
            if( window->Active && std::string( window->Name ).find( "Ability Actions" ) != std::string::npos ) {
                actions = window;
                break;
            }
        }
        REQUIRE( actions );
        // Locate the button even when cosmetic traits precede the active mutation.
        const auto button = ImHashStr( label, 0, ImHashStr( "BARBS", 0, actions->ID ) );
        const auto first = actions->DC.CursorStartPos;
        for( float y = first.y + 10; y < actions->ClipRect.Max.y && GImGui->HoveredId != button; y += 12 ) {
            ImGui::GetIO().AddMousePosEvent( first.x + 20, y );
            draw();
        }
        REQUIRE( GImGui->HoveredId == button );
        ImGui::GetIO().AddMouseButtonEvent( 0, true );
        draw();
        ImGui::GetIO().AddMouseButtonEvent( 0, false );
        draw();
        client.service();
        REQUIRE_FALSE( screen.menu );
        REQUIRE( fp3d_abilities::aimed_mutation );
        const auto selected = fp3d_abilities::aimed_mutation->id.str();
        REQUIRE( selected == "BARBS" );
        // Fire at open ground through the reliable command channel.
        const auto origin = screen.players.front();
        const auto seq = ++screen.sequence;
        const auto command = R"({"sequence":)" + std::to_string( seq ) +
                             R"(,"tick":)" + std::to_string( screen.tick ) +
                             R"(,"version":)" + std::to_string( screen.version ) +
                             R"(,"x":0,"y":0,"heading":0,"stance":0,"primary":[0,true,false],)" +
                             R"("ranged_mutation":")" + selected + R"(","aim":[)" +
                             std::to_string( static_cast<int>( std::floor( origin.x ) ) ) + "," +
                             std::to_string( static_cast<int>( std::floor( origin.y ) ) - 3 ) + "," +
                             std::to_string( origin.z ) + "]}";
        REQUIRE( send_message( key, fp3d_net::kind::command, command ) );
        fp3d_abilities::aimed_mutation.reset();
        receive( [&] { return screen.input_ack == seq && !screen.projectiles.empty(); } );
        CHECK( screen.hud.held_item_icon.id == "apple" );
        std::cout << "loopback guest fired and received the mutation projectile" << std::endl;
    }
    if( magic_room ) {
        const auto &owner = screen.players.front();
        const tripoint_abs_ms north( static_cast<int>( std::floor( owner.x ) ),
                                    static_cast<int>( std::floor( owner.y ) ) - 1, owner.z );
        REQUIRE( std::binary_search( screen.terrain.self_spells.begin(),
                                     screen.terrain.self_spells.end(), spring.str() ) );
        screen.preview_visible = true;
        const auto request = screen.preview_request( spring.str(), north );
        REQUIRE_FALSE( request.empty() );
        REQUIRE( send_message( key, fp3d_net::kind::inventory, request ) );
        // A newer visibility revision can invalidate the first request while
        // the guest is joining. Repeat at the same cadence as pointer aim.
        const bool received = wait_for( [&] {
            client.service();
            if( screen.visible_spell_overlay() ) {
                return true;
            }
            const auto refresh = screen.preview_request( spring.str(), north );
            if( !refresh.empty() ) {
                REQUIRE( send_message( key, fp3d_net::kind::inventory, refresh ) );
            }
            return false;
        }, 6s );
        CAPTURE( request, screen.preview_visible, screen.preview_owner, screen.players.front().id,
                 screen.preview_serial, screen.accepted_preview, screen.terrain.version, screen.menu != nullptr );
        REQUIRE( received );
        const auto &area = *screen.visible_spell_overlay();
        REQUIRE( area.valid );
        CHECK( area.target == north );
        REQUIRE( area.area.size() == 1 );
        CHECK( area.area.front() == north );
        CHECK_FALSE( fp3d_spell_mode::overlay );
        std::cout << "loopback guest received its own spring preview" << std::endl;
        // The host is still aiming the spring. The guest's full-size blast
        // must use its own origin and must not restore the old one-tile view.
        const auto center = north + point::south;
        REQUIRE( std::binary_search( screen.terrain.self_spells.begin(),
                                     screen.terrain.self_spells.end(), rot.str() ) );
        REQUIRE( wait_for( [&] {
            client.service();
            const auto query = screen.preview_request( rot.str(), center );
            if( !query.empty() ) {
                REQUIRE( send_message( key, fp3d_net::kind::inventory, query ) );
            }
            const auto *shown = screen.visible_spell_overlay();
            return shown && shown->target == center && shown->area.size() > 1;
        }, 6s ) );
        const auto &blast = screen.visible_spell_overlay()->area;
        CHECK( std::all_of( blast.begin(), blast.end(), [&]( const tripoint_abs_ms &p ) {
            return screen.terrain.current_target( { p.x(), p.y() }, screen.terrain.version );
        } ) );
        CHECK_FALSE( fp3d_spell_mode::overlay );
        std::cout << "loopback guest received " << blast.size() << " visible blast tiles" << std::endl;
        // The same cursor tile must get a fresh overlay on a change of spell.
        // In particular the pressure wave must disappear on switching to the vortex.
        const auto east = north + point( 6, 1 );
        for( const auto &id : { storm, vortex } ) {
            CAPTURE( id.str() );
            REQUIRE( screen.terrain.aimed_spells.count( id.str() ) );
            REQUIRE( wait_for( [&] {
                client.service();
                const auto query = screen.preview_request( id.str(), east );
                if( !query.empty() ) {
                    REQUIRE( send_message( key, fp3d_net::kind::inventory, query ) );
                }
                const auto *shown = screen.visible_spell_overlay();
                return shown && shown->target == east && !shown->area.empty();
            }, 6s ) );
            const auto &shown = *screen.visible_spell_overlay();
            CHECK( shown.valid );
            CHECK( shown.variable == ( id == vortex ) );
            CHECK( shown.wave.empty() == ( id == vortex ) );
            CHECK( ( std::find( shown.area.begin(), shown.area.end(), east ) != shown.area.end() ) ==
                   ( id == storm ) );
            CHECK( std::all_of( shown.wave.begin(), shown.wave.end(), [&]( const tripoint_abs_ms &p ) {
                return screen.terrain.current_target( { p.x(), p.y() }, screen.terrain.version );
            } ) );
            CHECK_FALSE( fp3d_spell_mode::overlay );
            std::cout << "loopback guest " << id.str() << " area " << shown.area.size()
                      << " wave " << shown.wave.size() << std::endl;
        }
        // Random target selection stays automatic. A guest with no cursor
        // hit still gets the search area, never a preselected victim.
        fp3d_spell_mode::entry search;
        search.id = seeker.str();
        const auto aim = resolve_spell_aim( screen, search, std::nullopt, 0 );
        REQUIRE( aim.self );
        REQUIRE( aim.valid );
        REQUIRE( wait_for( [&] {
            client.service();
            const auto query = screen.preview_request( search.id, center );
            if( !query.empty() ) {
                REQUIRE( send_message( key, fp3d_net::kind::inventory, query ) );
            }
            const auto *shown = screen.visible_spell_overlay();
            return shown && shown->target == center && shown->variable && !shown->area.empty();
        }, 6s ) );
        const auto &search_area = screen.visible_spell_overlay()->area;
        CHECK( std::find( search_area.begin(), search_area.end(), center ) == search_area.end() );
        CHECK_FALSE( fp3d_spell_mode::overlay );
        std::cout << "loopback guest seeker search " << search_area.size() << std::endl;
        receive( [&] { return screen.hud.held_item_icon.id == "bottle_plastic"; } );
        CHECK( capture_peer_scene( screen, screen.players, false ).held_item_type == "bottle_plastic" );
        restore_on_out_of_scope restore_selection( fp3d_spell_mode::selected );
        auto &selected = fp3d_spell_mode::selected;
        selected.emplace();
        selected->id = "flask_shadow_field";
        selected->wand = "flask_shadow_field";
        const bool flask_received = wait_for( [&] {
            client.service();
            if( !selected ) {
                return false;
            }
            const auto query = screen.preview_request( selected->id, east );
            if( !query.empty() ) {
                REQUIRE( send_message( key, fp3d_net::kind::inventory, query ) );
            }
            return screen.visible_spell_overlay() != nullptr;
        }, 6s );
        REQUIRE( flask_received );
        REQUIRE( screen.visible_spell_overlay()->target == east );
        CHECK( screen.visible_spell_overlay()->valid );
        CHECK( screen.visible_spell_overlay()->area.size() > 1 );
        REQUIRE( send_message( key, fp3d_net::kind::chat, "verified-flask-preview" ) );
        receive( [&] { return screen.hud.held_item_icon.id == "apple"; } );
        CHECK( capture_peer_scene( screen, screen.players, true ).held_item_type == "apple" );
        CHECK_FALSE( selected );
        CHECK_FALSE( screen.visible_spell_overlay() );
        receive( [&] { return screen.spell_effects.size() >= 2; } );
        REQUIRE( screen.spell_effects.size() == 2 );
        const auto &first = screen.spell_effects.front();
        const auto &second = screen.spell_effects.back();
        CHECK( first.color == fp3d_spell_fx::element::arcane );
        CHECK( first.from == second.to );
        CHECK( first.to == second.from );
        CHECK( first.from != first.to );
        std::cout << "loopback guest received both visible spell effects once" << std::endl;
        std::cout << "loopback guest cleared the flask after a held-item update" << std::endl;
    }
    // Exercise the real admission queue and the resulting host acknowledgement
    // without walking the passenger out of the shared test vehicle.
    for( const int stance : { 2, 0 } ) {
        const auto seq = ++screen.sequence;
        const auto cmd = R"({"sequence":)" + std::to_string( seq ) +
                         R"(,"tick":)" + std::to_string( screen.tick ) +
                         R"(,"version":)" + std::to_string( screen.version ) +
                         R"(,"x":0,"y":0,"heading":0,"stance":)" + std::to_string( stance ) + "}";
        REQUIRE( send_message( key, fp3d_net::kind::movement_sample, cmd ) );
        receive( [&] { return screen.input_ack == seq; } );
    }
    const auto pet = [&] {
        return std::find_if( screen.creatures.begin(), screen.creatures.end(),
        []( const auto &row ) { return row.second.display_name == "小灯 QA"; } );
    };
    receive( [&] { return pet() != screen.creatures.end(); } );
    const auto cat = *pet();
    REQUIRE( cat.second.health > 0 );
    CHECK( cat.second.health < cat.second.max_health );
    const tripoint_abs_ms paws( static_cast<int>( std::floor( cat.second.x ) ),
                                static_cast<int>( std::floor( cat.second.y ) ), 0 );
    screen.inspect_tile( paws, false, cat.first );
    REQUIRE( screen.inspection );
    REQUIRE( screen.inspection->lines.size() >= 5 );
    CHECK( screen.inspection->lines.front().text.find( "小灯 QA" ) != std::string::npos );
    CHECK( screen.inspection->icon == "mon_cat" );
    CHECK( std::any_of( screen.inspection->lines.begin(), screen.inspection->lines.end(),
    []( const auto &row ) { return row.text.find( "hammer" ) != std::string::npos &&
                                  row.text.find( "+1" ) != std::string::npos; } ) );
    const auto saw = paws + tripoint_rel_ms( 0, 1, 0 );
    screen.inspect_tile( saw, false );
    REQUIRE( screen.inspection );
    REQUIRE( screen.inspection->icon == "saw" );
    const auto look = screen.look_request();
    REQUIRE_FALSE( look.empty() );
    REQUIRE( send_message( key, fp3d_net::kind::inventory, look ) );
    // Exercise the same hover refresh and request throttle used by the live client.
    const auto got_look = wait_for( [&] {
        client.service();
        screen.inspect_tile( saw, false );
        if( screen.inspection && screen.look_version == screen.inspection->revision &&
            !screen.look_lines.empty() && screen.accepted_look == screen.look_serial ) {
            return true;
        }
        if( const auto refresh = screen.look_request(); !refresh.empty() ) {
            REQUIRE( send_message( key, fp3d_net::kind::inventory, refresh ) );
        }
        return false;
    }, 5s );
    CAPTURE( client.error, client.failed, screen.look_serial, screen.accepted_look );
    REQUIRE( got_look );
    REQUIRE( screen.inspection );
    REQUIRE( screen.look_lines.size() >= 4 );
    CHECK_FALSE( screen.look_lines.front().text.empty() );
    const auto rows = fp3d_hud_layout::inspection_rows( screen.inspection->lines, 12, 3 );
    REQUIRE( rows.size() == 3 );
    CHECK( rows.front().text.find( "saw" ) != std::string::npos );
    CHECK( rows[1].text.find( "Move cost" ) != std::string::npos );
    CHECK( rows.back().text.find( "Lighting" ) != std::string::npos );
    for( const auto &row : rows ) {
        CHECK( utf8_width( row.text ) <= 12 );
    }
    auto &panel = screen.inventory;
    if( magic_room ) {
        screen.request_inventory( key, 9 );
        receive( [&] { return panel && screen.menu; } );
        REQUIRE( panel->page == 9 );
        draw();
        REQUIRE( draw().find( "Activate" ) != std::string::npos );
        REQUIRE( panel->ready.count( raven ) );
        REQUIRE_FALSE( panel->profile.active.count( deer ) );
        const auto toggle = [&]( bool enable ) {
            const auto before = panel->revision;
            panel->ability( "mutation", raven.str(), 0, enable );
            // Starting a timed activity dismisses the inventory. Query the
            // authoritative state again through the same entry as the hotkey.
            CAPTURE( enable );
            receive( [&] { return !panel; } );
            // The short job may complete between HUD packets. Allow the
            // full native duration and wait out any remaining work.
            const auto deadline = test_clock::now() + 2500ms;
            receive( [&] { return test_clock::now() >= deadline && screen.work_id.empty(); } );
            screen.request_inventory( key, 9 );
            receive( [&] { return panel && screen.menu; } );
            REQUIRE( panel->revision > before );
            INFO( panel->feedback );
            REQUIRE( panel->profile.active.at( raven ) == enable );
            REQUIRE_FALSE( panel->profile.active.count( deer ) );
            REQUIRE( panel->ready.count( raven ) );
            draw();
        };
        toggle( true );
        REQUIRE( draw().find( "Deactivate" ) != std::string::npos );
        toggle( false );
        REQUIRE( draw().find( "Activate" ) != std::string::npos );
        screen.menu.reset();
        screen.inventory.reset();
        std::cout << "loopback guest completed both form transitions" << std::endl;
    }
    client.open_guest_page( ACTION_AUTOPICKUP );
    receive( [&] { return screen.inventory && screen.menu; } );
    REQUIRE( panel->room_mods == mods );
    REQUIRE( panel->page == 7 );
    REQUIRE( panel->focus_setting == ACTION_AUTOPICKUP );
    draw();
    REQUIRE( draw().find( "Enable for this character" ) != std::string::npos );
    // The open window owns the display rows. The request uses the retained item metadata.
    REQUIRE( panel->details.size() == 1 );
    REQUIRE( panel->details.front().sprite == "apple" );
    auto revision = panel->revision;
    panel->set_note_rule( "@stairs", 1 );
    receive( [&] { return panel && panel->revision > revision; } );
    REQUIRE( panel->stair_notes );
    revision = panel->revision;
    panel->page = 0;
    panel->request( 0, "inspect" );
    receive( [&] { return panel && panel->revision > revision; } );
    REQUIRE( panel->feedback.empty() );
    draw();
    {
        const auto contents = draw();
        CAPTURE( contents );
        REQUIRE( contents.find( "poisonous" ) != std::string::npos );
        CHECK( contents.find( "Calories" ) != std::string::npos );
    }
    CHECK( panel->room_mods == mods );
    panel->page = 4;
    const auto explored = panel->player + away;
    panel->map_center = explored;
    panel->map_radius = 4;
    receive( [&] { return panel && panel->atlas_vision.count( explored ); } );
    CHECK( panel->atlas_vision.at( explored ) == static_cast<int>( om_vision_level::full ) );
    const auto chassis = screen.dashboard.vehicle_id;
    REQUIRE( chassis );
    REQUIRE( panel->aboard );
    REQUIRE_FALSE( panel->driver_vehicle );
    const auto table = [&] {
        return std::find_if( screen.terrain.cells.begin(), screen.terrain.cells.end(),
        []( const auto &cell ) { return cell.second.vehicle_bench; } );
    };
    REQUIRE( table() != screen.terrain.cells.end() );
    const auto site = table()->first;
    const auto click_first = [&]( const std::string &caption ) {
        REQUIRE( screen.menu );
        draw();
        REQUIRE( draw().find( caption ) != std::string::npos );
        ImGuiWindow *window = nullptr;
        for( auto *candidate : GImGui->Windows ) {
            if( candidate->Active && std::string( candidate->Name ).find( "Tile Actions##" ) == 0 ) {
                window = candidate;
                break;
            }
        }
        REQUIRE( window );
        const auto first = window->DC.CursorStartPos;
        ImGui::GetIO().AddMousePosEvent( first.x + 15, first.y + 12 );
        draw();
        ImGui::GetIO().AddMouseButtonEvent( 0, true );
        draw();
        ImGui::GetIO().AddMouseButtonEvent( 0, false );
        draw();
        client.service();
    };
    const auto click_status = [&]( const std::string &caption ) {
        REQUIRE( screen.menu );
        draw();
        const auto contents = draw();
        CAPTURE( contents );
        REQUIRE( contents.find( caption ) != std::string::npos );
        REQUIRE( contents.find( "Devices" ) != std::string::npos );
        ImGuiWindow *status = nullptr;
        for( auto *candidate : GImGui->Windows ) {
            if( candidate->Active && std::string( candidate->Name ).find( "Vehicle Status##" ) == 0 ) {
                status = candidate;
                break;
            }
        }
        REQUIRE( status );
        // Drive and Devices share the row immediately above Close.
        ImGui::GetIO().AddMousePosEvent( status->DC.CursorStartPos.x + 16,
                                         status->DC.CursorPosPrevLine.y - status->CalcFontSize() * .5f -
                                         ImGui::GetStyle().ItemSpacing.y );
        draw();
        ImGui::GetIO().AddMouseButtonEvent( 0, true );
        draw();
        ImGui::GetIO().AddMouseButtonEvent( 0, false );
        draw();
        client.service();
        REQUIRE_FALSE( screen.device_menu );
        REQUIRE_FALSE( screen.menu );
    };
    const auto operate = [&]( const std::string &caption ) {
        panel->page = 7;
        panel->more_section = 2;
        panel->activity_choice = panel_action::controls;
        client.service();
        REQUIRE( screen.device_menu );
        click_status( caption );
        REQUIRE_FALSE( screen.inventory );
    };
    auto dash = screen.dashboard.revision;
    operate( "Drive" );
    receive( [&] { return screen.dashboard.revision > dash; } );
    CHECK_FALSE( screen.dashboard.controls );
    REQUIRE( send_message( key, fp3d_net::kind::chat, "release-station" ) );
    std::this_thread::sleep_for( 320ms );
    client.open_guest_page( ACTION_AUTOPICKUP );
    receive( [&] { return screen.inventory && screen.menu; } );
    operate( "Drive" );
    receive( [&] { return screen.dashboard.controls && table() == screen.terrain.cells.end(); } );
    CHECK( screen.dashboard.vehicle_id == chassis );
    std::this_thread::sleep_for( 320ms );
    client.open_guest_page( ACTION_AUTOPICKUP );
    receive( [&] { return screen.inventory && screen.menu; } );
    CHECK( panel->driver_vehicle == chassis );
    CHECK( panel->autodrive_kmh == realtime::autodrive_default_kmh );
    panel->autodrive_kmh = 60;
    panel->pending_speed_vehicle = chassis;
    client.service();
    REQUIRE_FALSE( panel->pending_speed_vehicle );
    receive( [&] { return screen.dashboard.autodrive_kmh == 60; } );
    screen.menu.reset();
    screen.inventory.reset();
    const override_option manual_melee( "FP3D_REALTIME_AUTO_ATTACK", "false" );
    const auto click_sector = [&]( size_t slot, size_t count ) {
        REQUIRE( screen.menu );
        REQUIRE( slot < count );
        const double angle = slot * 6.28318530718 / count;
        ImGui::GetIO().AddMousePosEvent( 640 + 140 * std::sin( angle ), 360 - 140 * std::cos( angle ) );
        draw();
        ImGui::GetIO().AddMouseButtonEvent( 0, true );
        draw();
        ImGui::GetIO().AddMouseButtonEvent( 0, false );
        draw();
        client.service();
    };
    const auto wheel_click = [&]( int slot ) {
        screen.device_menu = screen.dashboard;
        const auto entries = screen.device_menu->device_choices( true );
        screen.menu = fp3d_quick_menu::create_context( entries, "Vehicle devices", 100 );
        click_sector( slot, std::min<size_t>( 8, entries.size() ) );
    };
    for( bool enabled : { true, false } ) {
        const auto sequence = screen.action_sequence;
        wheel_click( 2 );
        REQUIRE_FALSE( screen.menu );
        CHECK_FALSE( screen.device_menu );
        CHECK( get_option<bool>( "FP3D_REALTIME_AUTO_ATTACK" ) == enabled );
        CHECK( screen.action_sequence == sequence );
        CHECK( screen.dashboard.controls );
    }
    wheel_click( 1 );
    REQUIRE( screen.menu );
    draw();
    REQUIRE( draw().find( "60 km/h" ) != std::string::npos );
    ImGuiWindow *speed = nullptr;
    for( auto *candidate : GImGui->Windows ) {
        if( candidate->Active && std::string( candidate->Name ).find( "Autodrive speed limit" ) == 0 ) {
            speed = candidate;
            break;
        }
    }
    REQUIRE( speed );
    ImGui::ActivateItemByID( speed->GetID( "+5" ) );
    draw();
    REQUIRE( draw().find( "65 km/h" ) != std::string::npos );
    ImGui::ActivateItemByID( speed->GetID( "Apply" ) );
    draw();
    client.service();
    REQUIRE_FALSE( screen.menu );
    receive( [&] { return screen.dashboard.autodrive_kmh == 65; } );
    wheel_click( 0 );
    receive( [&] { return screen.inventory && screen.menu; } );
    CHECK( panel->page == 4 );
    CHECK( panel->driver_vehicle == chassis );
    CHECK( panel->autodrive_kmh == 65 );
    operate( "Stop driving" );
    receive( [&] { return !screen.dashboard.controls && table() != screen.terrain.cells.end(); } );
    CHECK( screen.dashboard.vehicle_id == chassis );
    CHECK( screen.players.front().flags & peer_pose::passenger );
    CHECK( table()->first == site );
    // A seated right-click must use the same station as the action list, even when parked.
    const auto seat_control = [&]( const std::string &caption, bool wheel ) {
        std::this_thread::sleep_for( 320ms );
        const auto seat = std::find_if( screen.terrain.cells.begin(), screen.terrain.cells.end(),
        [&]( const auto &cell ) { return cell.second.controls == chassis; } );
        REQUIRE( seat != screen.terrain.cells.end() );
        screen.target = peer_view::action_target{ seat->first.first, seat->first.second, 450, 340,
                        0, 0, screen.terrain.version, false, chassis, false, wheel };
        client.service();
        if( wheel ) {
            REQUIRE( screen.menu );
            // First sector is straight up from the 1280x720 test viewport centre.
            ImGui::GetIO().AddMousePosEvent( 640, 220 );
            draw();
            ImGui::GetIO().AddMouseButtonEvent( 0, true );
            draw();
            ImGui::GetIO().AddMouseButtonEvent( 0, false );
            draw();
            client.service();
        } else {
            click_first( "Vehicle controls" );
        }
        REQUIRE_FALSE( screen.target );
        REQUIRE( screen.device_menu );
        click_status( caption );
    };
    for( bool wheel : { false, true } ) {
        CAPTURE( wheel );
        seat_control( "Drive", wheel );
        receive( [&] { return screen.dashboard.controls && table() == screen.terrain.cells.end(); } );
        seat_control( "Stop driving", wheel );
        receive( [&] { return !screen.dashboard.controls && table() != screen.terrain.cells.end(); } );
    }
    REQUIRE( screen.dashboard.vehicle_id == chassis );
    CHECK( screen.players.front().flags & peer_pose::passenger );
    std::this_thread::sleep_for( 160ms );
    screen.target = peer_view::action_target{ site.first, site.second, 450, 340, 0, 0,
                    screen.terrain.version, false, 0, false };
    client.service();
    click_first( "Craft at vehicle workbench" );
    REQUIRE_FALSE( screen.target );
    receive( [&] { return panel && panel->bench; } );
    CHECK( panel->page == 2 );
    CHECK_FALSE( panel->bench->portable );
    CHECK( panel->autodrive_kmh == 65 );
    screen.menu.reset();
    screen.inventory.reset();
    if( !magic_room ) {
        std::this_thread::sleep_for( 510ms );
        REQUIRE( send_message( key, fp3d_net::kind::chat, "offer-manual" ) );
        receive( [&] { return screen.hud.held_item_icon.id == "manual_fabrication"; } );
        screen.request_inventory( key, 0 );
        receive( [&] { return panel && screen.menu; } );
        REQUIRE( panel->details.size() == 1 );
        REQUIRE( panel->details[0].actions & inventory_snapshot::detail::study );
        panel->request( 0, "study_limit" );
        receive( [&] { return !panel && screen.work && screen.work_id == "ACT_READ"; } );
        CHECK( screen.work->title.find( "Goal Lv. 3" ) != std::string::npos );
        std::this_thread::sleep_for( 510ms );
        REQUIRE( send_message( key, fp3d_net::kind::chat, "advance-manual" ) );
        receive( [&] { return !screen.work; } );
        std::cout << "loopback guest studied to the book limit" << std::endl;
        std::this_thread::sleep_for( 510ms );
    }
    REQUIRE( send_message( key, fp3d_net::kind::chat, "begin-work-speed" ) );
    receive( [&] { return screen.work && screen.work->speed_offer; } );
    CHECK_FALSE( screen.work->accelerated );
    REQUIRE( send_message( key, fp3d_net::kind::interact,
                           R"({"sequence":)" + std::to_string( ++screen.action_sequence ) +
                           R"(,"work_speed":)" + std::to_string( screen.work->speed_offer ) + "}" ) );
    receive( [&] { return screen.work && screen.work->accelerated; } );
    receive( [&] { return screen.work && !screen.work->speed_offer; } );
    CHECK_FALSE( screen.work->accelerated );
    CHECK( screen.work_id == "ACT_DATA_HANDLING" );
    std::cout << "loopback guest started acceleration and returned to normal mid-job" << std::endl;
    enter_room_chat( "/kill Host" );
    CHECK_FALSE( chat::take_command() );
    REQUIRE( send_message( key, fp3d_net::kind::chat, "/kill Host" ) );
    REQUIRE( send_message( key, fp3d_net::kind::chat, "verified-room-menu" ) );
    const auto guest_status = []( chat::presence status ) {
        const auto &rows = chat::players();
        return rows.size() == 2 && rows.front().host && !rows.front().self &&
               rows.front().status == chat::presence::online && rows.back().self &&
               rows.back().status == status;
    };
    receive( [&] { return screen.death_tick && guest_status( chat::presence::respawn ); } );
    REQUIRE( screen.respawning );
    REQUIRE( screen.living.size() == 1 );
    CHECK( screen.living.front().first == 1 );
    CHECK_FALSE( screen.work );
    REQUIRE( send_message( key, fp3d_net::kind::interact,
                           R"(respawn:{"death":)" + std::to_string( screen.death_tick ) +
                           R"(,"near":1})" ) );
    receive( [&] { return !screen.death_tick && guest_status( chat::presence::online ); } );
    CHECK_FALSE( screen.respawning );
    CHECK_FALSE( screen.respawn_failed );
    CHECK_FALSE( screen.dashboard.vehicle_id );
    CHECK( view().members.size() == 2 );
    std::this_thread::sleep_for( 510ms );
    REQUIRE( send_message( key, fp3d_net::kind::chat, "verified-room-kill" ) );
    std::cout << "loopback guest saw death and respawned near Host" << std::endl;
    if( !magic_room ) {
        const auto confirm = [&]( const std::string &stage ) {
            // The real room rate-limits a participant to one message per 500 ms.
            std::this_thread::sleep_for( 550ms );
            REQUIRE( send_message( key, fp3d_net::kind::chat, stage ) );
            std::cout << stage << std::endl;
        };
        const auto start = screen.players.front().x;
        const auto far_pet = [&] {
            return std::find_if( screen.creatures.begin(), screen.creatures.end(), []( const auto &row ) {
                return row.second.display_name == "Remote QA";
            } );
        };
        receive( [&] {
            const auto found = far_pet();
            return screen.players.size() == 1 && screen.players.front().x > start + 150 &&
                   found != screen.creatures.end() && screen.creature_sprite_visible( found->second );
        } );
        const auto id = far_pet()->first;
        const auto in_scene = [&]( bool overhead ) {
            const auto scene = capture_peer_scene( screen, screen.players, overhead );
            return std::any_of( scene.sprites.begin(), scene.sprites.end(), [&]( const auto &s ) {
                return s.creature_entity_id == id && s.id == "mon_cat";
            } );
        };
        CHECK( in_scene( true ) );
        CHECK( in_scene( false ) );
        CHECK( pet() == screen.creatures.end() );
        const int x = static_cast<int>( std::floor( screen.players.front().x ) );
        const int y = static_cast<int>( std::floor( screen.players.front().y ) );
        const auto cabinet = std::make_pair( x, y - 1 );
        const auto hatch = std::make_pair( x, y + 1 );
        const auto alert = [&] {
            return !screen.hud.effect_icons.empty() && screen.hud.effect_icons.front().is_hostile_alert();
        };
        receive( [&] {
            const auto &cells = screen.terrain.cells;
            return alert() && cells.count( cabinet ) && cells.at( cabinet ).token &&
                   cells.count( hatch ) && cells.at( hatch ).door == 3 &&
                   screen.terrain.vehicles.count( cells.at( hatch ).sprite_vehicle );
        } );
        const auto chassis = screen.terrain.cells.at( hatch ).sprite_vehicle;
        const auto check_objects = [&]( bool emptied, bool opened ) {
            const auto &fixture = screen.terrain.cells.at( cabinet );
            CHECK( fixture.second == ( emptied ? "f_chair" : "f_locker" ) );
            CHECK( fixture.furniture_turns == ( emptied ? 2u : 1u ) );
            CHECK( fixture.item == ( emptied ? "" : "hammer" ) );
            CHECK( ( fixture.token != 0 ) == !emptied );
            CHECK( fixture.stack_ids.empty() == emptied );
            REQUIRE( screen.terrain.vehicles.size() == 1 );
            const auto parts = overhead_parts( *screen.terrain.vehicles.at( chassis ), false );
            REQUIRE( parts.size() == 1 );
            CHECK( parts.front()->id == "door" );
            CHECK( parts.front()->open == opened );
            for( const bool overhead : { false, true } ) {
                const auto scene = capture_peer_scene( screen, screen.players, overhead );
                const tripoint_abs_ms at( x, y - 1, 0 );
                const auto tile = std::find_if( scene.cells.begin(), scene.cells.end(),
                [&]( const auto &c ) { return c.position == at; } );
                REQUIRE( tile != scene.cells.end() );
                CHECK( bool( tile->furniture ) );
                CHECK( tile->furniture_turns == fixture.furniture_turns );
                CHECK( std::any_of( scene.sprites.begin(), scene.sprites.end(), [&]( const auto &s ) {
                    return s.position == at && s.id == "hammer";
                } ) == !emptied );
                REQUIRE( scene.vehicles.size() == 1 );
                const auto &car = scene.vehicles.front();
                CHECK( car.render_identity == chassis );
                CHECK( std::any_of( car.parts.begin(), car.parts.end(), [&]( const auto &part ) {
                    return part.id == "door" && part.open == opened;
                } ) );
            }
        };
        check_objects( false, false );
        REQUIRE( send_message( key, fp3d_net::kind::interact,
                               R"({"sequence":)" + std::to_string( ++screen.action_sequence ) +
                               R"(,"version":)" + std::to_string( screen.terrain.version ) +
                               R"(,"token":0,"hatch":3,"x":)" + std::to_string( x ) +
                               R"(,"y":)" + std::to_string( y + 1 ) + "}" ) );
        receive( [&] { return screen.terrain.cells.at( hatch ).door == 4; } );
        check_objects( false, true );
        confirm( "verified-remote-map" );
        receive( [&] {
            return !alert() && screen.terrain.cells.at( hatch ).door == 3 &&
                   screen.terrain.cells.at( cabinet ).second == "f_chair";
        } );
        check_objects( true, false );
        receive( [&] { return screen.hud.held_item_icon.id == "rock"; } );
        screen.request_inventory( key, 0 );
        receive( [&] { return panel && screen.menu; } );
        const auto held = std::find_if( panel->details.begin(), panel->details.end(),
        []( const auto &entry ) { return entry.sprite == "rock"; } );
        REQUIRE( held != panel->details.end() );
        REQUIRE( held->id );
        const size_t held_index = held - panel->details.begin();
        panel->reopen_actions = held->id;
        draw();
        REQUIRE( draw().find( "Stow in a suitable pocket" ) != std::string::npos );
        const auto before_stow = panel->revision;
        panel->request( held_index, "stow" );
        receive( [&] { return panel && panel->revision > before_stow && screen.hud.held_item_icon.id.empty(); } );
        CHECK( capture_peer_scene( screen, screen.players, false ).held_item_type.empty() );
        CHECK( capture_peer_scene( screen, screen.players, true ).held_item_type.empty() );
        screen.menu.reset();
        screen.inventory.reset();
        std::cout << "loopback guest stowed the held item away from host" << std::endl;
        confirm( "verified-object-delta" );
        receive( [&] {
            return std::any_of( screen.hits.begin(), screen.hits.end(), [&]( const auto &hit ) {
                return hit.entity == id && hit.damage == 7;
            } );
        } );
        // Aim the camera away from the target, then turn back. Both the
        // terrain and the actor stream must follow this guest's own cone.
        const auto observed = [&]( int offset ) {
            const auto &self = screen.players.front();
            const auto tile = screen.terrain.cells.find( { int( std::floor( self.x ) ) + offset,
                                                         int( std::floor( self.y ) ) } );
            return tile != screen.terrain.cells.end() && !tile->second.remembered;
        };
        const auto look = [&]( peer_sight mode, int yaw, bool east, bool west ) {
            CAPTURE( static_cast<int>( mode ), yaw, east, west );
            const auto seq = ++screen.sequence;
            const auto cmd = R"({"sequence":)" + std::to_string( seq ) +
                             R"(,"tick":)" + std::to_string( screen.tick ) +
                             R"(,"version":)" + std::to_string( screen.version ) +
                             R"(,"x":0,"y":0,"heading":0,"stance":0,"camera":)" + std::to_string( yaw ) +
                             R"(,"sight":)" + std::to_string( static_cast<int>( mode ) ) + "}";
            REQUIRE( send_message( key, fp3d_net::kind::command, cmd ) );
            receive( [&] {
                return screen.input_ack == seq && observed( 3 ) == east && observed( -3 ) == west &&
                       ( far_pet() != screen.creatures.end() ) == east;
            } );
            CHECK( observed( 1 ) );
            CHECK( observed( -1 ) );
            CHECK( in_scene( true ) == east );
            CHECK( in_scene( false ) == east );
        };
        look( peer_sight::camera, -90, false, true );
        look( peer_sight::camera, 90, true, false );
        look( peer_sight::planar, 0, true, false );
        look( peer_sight::overhead, 0, true, false );
        look( peer_sight::all, 0, true, true );
        std::cout << "loopback guest verified independent camera, planar and overhead sight" << std::endl;
        confirm( "verified-remote-impact" );
        receive( alert );
        CHECK_FALSE( screen.attack_progress );
        const auto set_auto_melee = [&]( bool expected ) {
            const bool magic = std::find( mods.begin(), mods.end(), mod_id( "magiclysm" ) ) != mods.end();
            const auto entries = fp3d_quick_menu::realtime_entries( magic );
            const auto toggle = std::find_if( entries.begin(), entries.end(), []( const auto &row ) {
                return row.command && std::string( row.command ) == fp3d_quick_menu::auto_attack_command;
            } );
            REQUIRE( toggle != entries.end() );
            screen.open_quick_actions();
            click_sector( toggle - entries.begin(), entries.size() );
            REQUIRE_FALSE( screen.menu );
            const bool enabled = get_option<bool>( "FP3D_REALTIME_AUTO_ATTACK" );
            REQUIRE( enabled == expected );
            const auto seq = ++screen.sequence;
            const auto cmd = R"({"sequence":)" + std::to_string( seq ) +
                             R"(,"tick":)" + std::to_string( screen.tick ) +
                             R"(,"version":)" + std::to_string( screen.version ) +
                             R"(,"x":0,"y":0,"heading":0,"stance":0)" +
                             ( enabled ? R"(,"auto_melee":true})" : "}" );
            REQUIRE( send_message( key, fp3d_net::kind::command, cmd ) );
            receive( [&] { return screen.input_ack == seq && ( !enabled || screen.attack_progress ); } );
        };
        set_auto_melee( true );
        set_auto_melee( false );
        receive( [&] { return !screen.attack_progress; } );
        confirm( "verified-auto-melee" );
        receive( [&] {
            return screen.players.size() == 2 && std::abs( screen.players.front().x - start ) < 8 &&
                   !screen.terrain.vehicles.empty() && pet() != screen.creatures.end();
        } );
        CHECK( far_pet() == screen.creatures.end() );
        CHECK_FALSE( screen.terrain.vehicles.count( chassis ) );
        CHECK_FALSE( screen.terrain.cells.count( cabinet ) );
        CHECK_FALSE( screen.terrain.cells.count( hatch ) );
        CHECK_FALSE( in_scene( true ) );
        CHECK_FALSE( in_scene( false ) );
        CHECK( std::none_of( screen.hits.begin(), screen.hits.end(), [&]( const auto &hit ) {
            return hit.entity == id;
        } ) );
        confirm( "verified-back-home" );
        std::cout << "loopback guest verified remote map, 3D views, impacts and return" << std::endl;
    }
    REQUIRE( wait_for( [] { return view().error == issue::closed; }, 10s ) );
}

static void room_checkpoint_session( bool rejoin )
{
    using namespace fp3d_multiplayer;
    using namespace std::chrono_literals;
    using test_clock = std::chrono::steady_clock;
    REQUIRE( std::getenv( "CDDA_ROOM_TEST_ROLE" ) );
    REQUIRE( std::getenv( "CDDA_ROOM_TEST_PORT" ) );
    const std::string role = std::getenv( "CDDA_ROOM_TEST_ROLE" );
    const std::string port = std::getenv( "CDDA_ROOM_TEST_PORT" );
    REQUIRE( SDL_InitSubSystem( SDL_INIT_VIDEO ) );
    const on_out_of_scope quit_video( [] { SDL_QuitSubSystem( SDL_INIT_VIDEO ); } );
    SDL_Window_Ptr window( SDL_CreateWindow( "Guest room QA", 1280, 720, SDL_WINDOW_HIDDEN ) );
    REQUIRE( window );
    SDL_Renderer_Ptr renderer( SDL_CreateRenderer( window.get(), "software" ) );
    REQUIRE( renderer );
    GeometryRenderer_Ptr geometry = std::make_unique<DefaultGeometryRenderer>();
    tileset_cache cache;
    restore_on_out_of_scope restore_tiles( tilecontext );
    tilecontext = std::make_shared<cata_tiles>( renderer, geometry, cache );
    tilecontext->load_tileset( "retrodays", false, true, false, false );

    const std::vector<mod_id> mods{ mod_id( "dda" ), mod_id( "test_data" ) };
    select_method( method::ip );
    const auto udp_port = static_cast<std::uint16_t>( std::stoi( port ) );
    fp3d_lan::configure( { rejoin, udp_port, {} } );
    fp3d_lan::set_identity_directory( PATH_INFO::user_dir_path().get_unrelative_path() );
    const on_out_of_scope cleanup( [] { fp3d_multiplayer::stop(); } );
    const auto wait_for = [&]( const auto &ready, auto timeout ) {
        const auto until = test_clock::now() + timeout;
        while( test_clock::now() < until ) {
            fp3d_multiplayer::tick();
            if( ready() ) {
                return true;
            }
            std::this_thread::sleep_for( 10ms );
        }
        return false;
    };
    const size_t members = rejoin ? 3 : 5;
    if( role == "host" ) {
        REQUIRE( world_generator->active_world );
        WORLD &world = *world_generator->active_world;
        restore_on_out_of_scope restore_options( world.WORLD_OPTIONS );
        restore_on_out_of_scope restore_mods( world.active_mod_order );
        world.active_mod_order = mods;
        world.load_options( json_loader::from_string( R"([
            {"name":"WORLD_SIMULATION_MODE","value":"modern_realtime"},
            {"name":"REALTIME_DAY_MINUTES","value":"50"}
        ])" ).get_array() );
        REQUIRE_FALSE( room_rules( world ).empty() );
        fp3d_lan::create( "Host", static_cast<std::uint16_t>( std::stoi( port ) ), false, true );
        fp3d_multiplayer::choose_save( "Five players" );
        REQUIRE( view().host );
        REQUIRE( begin_loading( world.folder_path().get_unrelative_path() ) );
        finish_loading( true );
        clear_map();
        clear_avatar();
        clear_npcs();
        set_time_to_day();
        auto &area = get_map();
        auto &host = get_avatar();
        host.setpos( area, tripoint_bub_ms( 65, 65, 0 ) );
        item pistol( itype_id( "m1911" ) );
        pistol.set_itype_variant( "m1911_MEU" );
        area.add_item_or_charges( tripoint_bub_ms( 67, 66, 0 ), pistol );
        area.build_map_cache( 0, true );
        realtime::native_player_simulation sim( *g, area, host, get_creature_tracker(), get_weather(),
                get_timed_events(), get_scent(), realtime::player_id{ 1 }, 50 );
        realtime::local_transport transport;
        realtime::game_session session( sim, transport );
        admission_server server( sim, session );
        sim.step( 50ms, {} );
        server.initialize( sim.snapshot( realtime::player_id{ 1 }, {} ) );
        REQUIRE( server.initialized() );
        REQUIRE( wait_for( [&] { return view().members.size() == members; }, 90s ) );
        character_record visitor;
        int id = 0;
        for( const auto &member : view().members ) {
            if( member.host ) {
                continue;
            }
            avatar guest;
            clear_character( guest );
            guest.setID( character_id( 75380 + ++id ) );
            guest.name = member.name;
            guest.setpos( area, tripoint_bub_ms( 65 + id, 65, 0 ) );
            guest.set_wielded_item( item( itype_id( "hammer" ) ) );
            character_record record;
            record.world = world_id();
            record.owner = member.player_id;
            record.native_id = guest.getID().get_value();
            record.name = guest.name;
            record.profession = guest.prof->ident().str();
            record.x = guest.pos_abs().x() + 0.5;
            record.y = guest.pos_abs().y() + 0.5;
            record.z = guest.posz();
            REQUIRE( store_character( world.folder_path(), record, &guest, scenario::generic()->ident().str() ) );
            if( member.name == "visitor" ) {
                visitor = record;
            }
        }
        realtime::fixed_step_scheduler scheduler;
        auto previous_frame = test_clock::now();
        const auto advance = [&] {
            const auto now = test_clock::now();
            const auto elapsed = now - previous_frame;
            previous_frame = now;
            if( elapsed >= scheduler.time_until_input_window() ) {
                server.collect_motion();
            }
            scheduler.advance( session, elapsed, false,
                               transport.has_input_edge( sim, sim.time().tick, sim.state_version() ) );
            session.receive_events();
            server.service();
        };
        if( rejoin ) {
            REQUIRE_FALSE( visitor.id.empty() );
            const auto read_visitor = [&]( bool committed ) {
                const auto saved = guest_character( world.folder_path(), visitor.world, visitor.owner, visitor.id );
                REQUIRE( saved );
                avatar body;
                std::string sc;
                REQUIRE( restore_guest( world.folder_path(), *saved, body, sc ) );
                CHECK( ( body.maybe_get_value( "departure_test" ) != nullptr ) == committed );
            };
            int stage = 0;
            REQUIRE( wait_for( [&] {
                advance();
                const auto checkpoint = server.checkpoint_changes( false );
                REQUIRE_FALSE( checkpoint.has_value() );
                const auto &guests = realtime::online_guests();
                if( guests.size() == 2 && ( stage == 0 || stage == 2 ) ) {
                    for( const auto &entry : guests ) {
                        auto &body = *entry.second;
                        if( body.getID().get_value() == visitor.native_id ) {
                            if( stage == 0 ) {
                                body.set_value( "departure_test", "yes" );
                            } else {
                                REQUIRE( body.maybe_get_value( "departure_test" ) );
                            }
                            ++stage;
                        }
                    }
                } else if( stage == 1 && guests.size() == 1 ) {
                    read_visitor( false );
                    ++stage;
                }
                return stage == 3 && guests.empty();
            }, 45s ) );
            read_visitor( false );
            REQUIRE( g->save() );
            read_visitor( true );
            return;
        }
        REQUIRE( wait_for( [&] {
            advance();
            return realtime::online_guests().size() == 4;
        }, 60s ) );
        REQUIRE( server.living_players().size() == 5 );
        std::cout << "All five players active" << std::endl;
        ImGuiContext *previous = ImGui::GetCurrentContext();
        ImGuiContext *context = ImGui::CreateContext();
        ImGui::SetCurrentContext( context );
        const on_out_of_scope restore_context( [&] {
            ImGui::DestroyContext( context );
            ImGui::SetCurrentContext( previous );
        } );
        ImGui::GetIO().IniFilename = nullptr;
        ImGui::GetIO().DisplaySize = { 1280.f, 720.f };
        restore_on_out_of_scope palette( windowsPalette );
        restore_on_out_of_scope colors( get_all_colors() );
        color_loader<SDL_Color>().load( windowsPalette );
        init_colors();
        REQUIRE( ImGui_ImplSDLRenderer3_Init( renderer.get() ) );
        const on_out_of_scope shutdown( [] { ImGui_ImplSDLRenderer3_Shutdown(); } );
        REQUIRE( ImGui::GetIO().Fonts->AddFontFromFileTTF( "data/font/unifont.ttf", 18, nullptr,
                 ImGui::GetIO().Fonts->GetGlyphRangesChineseFull() ) );
        auto profile = fp3d_modern_ui::open_realtime( host, area, 1, std::nullopt );
        int draws = 0;
        const auto render_profile = [&] {
            ImGui_ImplSDLRenderer3_NewFrame();
            ImGui::NewFrame();
            fp3d_modern_ui::update_realtime( *profile, false, draws % 4 == 0, std::nullopt );
            ImGui::LogToBuffer();
            profile->draw();
            const std::string text = GImGui->LogBuffer.c_str();
            ImGui::LogFinish();
            ImGui::Render();
            SDL_RenderClear( renderer.get() );
            ImGui_ImplSDLRenderer3_RenderDrawData( ImGui::GetDrawData(), renderer.get() );
            SDL_RenderPresent( renderer.get() );
            if( ++draws > 1 ) {
                REQUIRE( text.find( fp3d_ui::text( "Skills", "技能" ) ) != std::string::npos );
                REQUIRE( text.find( "  0 / 0" ) != std::string::npos );
            }
        };
        for( int n = 0; n < 3; ++n ) {
            const auto start = sim.time().tick.value;
            REQUIRE( wait_for( [&] {
                advance();
                render_profile();
                return sim.time().tick.value >= start + 450;
            }, 60s ) );
            REQUIRE( realtime::online_guests().size() == 4 );
            REQUIRE( g->save() );
            std::cout << "Saved tick " << sim.time().tick.value << ", profile frames " << draws << std::endl;
        }
        REQUIRE( wait_for( [&] {
            advance();
            return view().members.size() == 1;
        }, 60s ) );
        return;
    }
    std::string previous_id;
    for( int pass = 0; pass < ( rejoin && role == "visitor" ? 2 : 1 ); ++pass ) {
        admission_client client;
        fp3d_multiplayer::join( "127.0.0.1:" + port, role );
        const auto receive = [&]( const auto &ready ) {
            const bool arrived = wait_for( [&] {
                client.service();
                return ready() || client.failed || !client.error.empty();
            }, 90s );
            CAPTURE( client.error, client.failed, static_cast<int>( view().error ) );
            REQUIRE( arrived );
            REQUIRE( ready() );
        };
        receive( [&] { return client.can_join(); } );
        REQUIRE( client.request() );
        receive( [&] { return client.choosing; } );
        REQUIRE( client.characters.size() == 1 );
        REQUIRE( client.characters.front().name == role );
        {
            WORLD temporary( "guest-test" );
            std::string missing;
            REQUIRE( client.configure( temporary, [] { return true; }, missing ) == join_check::ready );
        }
        restore_on_out_of_scope restore_world( world_generator->active_world );
        world_generator->active_world = nullptr;
        REQUIRE( client.enter( client.characters.front().id ) );
        auto &screen = client.world_view;
        if( rejoin ) {
            receive( [&] { return !client.admitted.id.empty() && !screen.players.empty() &&
                           !screen.terrain.cells.empty(); } );
            if( pass ) {
                CHECK( previous_id == client.admitted.id );
            }
            previous_id = client.admitted.id;
            // Both guests see the other before the visitor leaves. The observer
            // stays until the visitor has left, rejoined, and left again.
            receive( [&] { return screen.players.size() == members; } );
            if( role == "observer" ) {
                receive( [&] { return screen.players.size() == members - 1; } );
                receive( [&] { return screen.players.size() == members; } );
                receive( [&] { return screen.players.size() == members - 1; } );
            } else {
                const auto until = test_clock::now() + 500ms;
                receive( [&] { return test_clock::now() >= until; } );
            }
            fp3d_multiplayer::leave();
            if( !pass && role == "visitor" ) {
                std::this_thread::sleep_for( 1s );
            }
        } else {
            receive( [&] { return !client.admitted.id.empty() && screen.players.size() == 5 &&
                                  !screen.terrain.cells.empty(); } );
            const auto first = screen.tick;
            receive( [&] { return screen.tick >= first + 1410; } );
            CHECK( screen.players.size() == 5 );
            std::cout << role << " received ticks " << first << " to " << screen.tick << std::endl;
        }
        CHECK( std::any_of( screen.terrain.cells.begin(), screen.terrain.cells.end(), []( const auto &entry ) {
            return entry.second.item == "m1911" && entry.second.item_variant == "m1911_MEU";
        } ) );
    }
}

// Run with one host and four separate guest profiles over loopback.
TEST_CASE( "five_player_room_checkpoints", "[.mp_five]" )
{
    room_checkpoint_session( false );
}

// CDDA_ROOM_TEST_ROLE=host, visitor and observer, separate --user-dir roots.
TEST_CASE( "guest_rejoins_before_world_checkpoint", "[.mp_rejoin]" )
{
    room_checkpoint_session( true );
}

TEST_CASE( "window_title_distinguishes_menu_and_single_player", "[window_status]" )
{
    std::string title = "CDDA";
    fp3d_ui::append_play_status( title, false, false );
    CHECK( title == "CDDA" );
    fp3d_ui::append_play_status( title, true, false );
    CHECK( title == std::string( "CDDA" ) + fp3d_ui::text( " | Single player", " | 单人游戏中" ) );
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
    const auto check_title = [&]( int count ) {
        std::string title = "CDDA";
        fp3d_ui::append_play_status( title, role == "host", role != "host" );
        CHECK( title == std::string( "CDDA" ) + fp3d_ui::text( " | Multiplayer ", " | 正在多人游戏中 " ) +
               std::to_string( count ) + "/" + std::to_string( fp3d_net::max_members ) );
    };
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
        fp3d_save_preview::room_preview preview;
        preview.world = "First world";
        preview.character = "Host A";
        preview.days = 11;
        preview.last_played = "2026-12-29 22:19";
        preview.difficulty = { "100%", "100%", "0.00", "1.00" };
        preview.mods = { "dda", "magiclysm" };
        preview.width = 480;
        preview.height = 270;
        preview.pixels.resize( preview.width * preview.height * 3 );
        for( size_t i = 0; i < preview.pixels.size(); ++i ) {
            preview.pixels[i] = static_cast<char>( i % 251 );
        }
        // Both clients arrive after selection. The preview must outlive the room UI.
        fp3d_multiplayer::choose_save( preview.world, preview.encode() );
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
        check_title( 3 );
        REQUIRE_FALSE( fp3d_lan::kick( view().members.front().connection_id ) );
        std::set<std::string> seen;
        REQUIRE( wait_for( [&]() {
            for( const auto &peer : view().members ) {
                if( !peer.host ) {
                    const auto packet = receive_message( peer.connection_id );
                    if( packet && packet->type == fp3d_net::kind::chat && packet->payload == "preview" ) {
                        seen.insert( peer.connection_id );
                    }
                }
            }
            return seen.size() == 2;
        } ) );
        // Pick another character in the same world, now without a screenshot.
        preview.character = "Host B";
        preview.days = 20;
        preview.width = preview.height = 0;
        preview.pixels.clear();
        fp3d_multiplayer::choose_save( preview.world, preview.encode() );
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
        REQUIRE( world_generator->active_world );
        enter_room_chat( "/setspawn" );
        server.checkpoint_changes( false );
        CHECK( world_origin( world_generator->active_world->folder_path(), true ) == host.pos_abs() );
        const auto notices = chat::lines( 100 );
        REQUIRE_FALSE( notices.empty() );
        CHECK( ( notices.back().text.find( "已更改世界重生点" ) != std::string::npos ||
                 notices.back().text.find( "World spawn updated" ) != std::string::npos ) );
        // Chat throttles consecutive submissions, including host commands.
        const auto issue_command = [&]( const char *command ) {
            std::this_thread::sleep_for( 510ms );
            enter_room_chat( command );
            server.checkpoint_changes( host.is_dead_state() );
        };
        issue_command( "/kill removed" ); // In the lobby, no character admitted.
        REQUIRE_FALSE( host.is_dead_state() );
        REQUIRE( view().members.size() == 3 );
        issue_command( "/kill Host" );
        REQUIRE( host.is_dead_state() );
        server.checkpoint_changes( true );
        REQUIRE( awaiting_respawn( host ) );
        issue_command( "/kill Host" );
        REQUIRE( awaiting_respawn( host ) );
        const auto repeated = chat::lines( 100 );
        REQUIRE_FALSE( repeated.empty() );
        CHECK( repeated.back().text.find( fp3d_ui::text( " is already dead.", " 已经死亡。" ) ) !=
               std::string::npos );
        REQUIRE( server.try_respawn( 1, 0 ) );
        CHECK_FALSE( host.is_dead_state() );
        CHECK_FALSE( awaiting_respawn( host ) );
        REQUIRE( view().members.size() == 3 );
        std::cout << "loopback host killed self and respawned without closing room" << std::endl;
        std::this_thread::sleep_for( 510ms );
        enter_room_chat( "/kick removed" );
        server.checkpoint_changes( false );
        REQUIRE( view().members.size() == 2 );
        check_title( 2 );
        CHECK( view().members.back().connection_id == key );
        REQUIRE( wait_for( [&]() {
            const auto packet = receive_message( key );
            return packet && packet->type == fp3d_net::kind::chat && packet->payload == "still here";
        } ) );
    } else {
        REQUIRE( ( role == "removed" || role == "observer" ) );
        fp3d_multiplayer::join( ( role == "observer" ? "localhost:" : "127.0.0.1:" ) + port, role );
        REQUIRE( wait_for( [] { return view().members.size() == 3; } ) );
        const auto key = view().members.front().connection_id;
        check_title( 3 );
        CHECK_FALSE( fp3d_lan::kick( key ) );
        admission_client client;
        REQUIRE( wait_for( [&]() {
            client.service();
            return client.save_preview && view().save_label == "First world";
        } ) );
        const auto first = client.save_preview;
        const auto preview = fp3d_save_preview::room_preview::decode( *first );
        REQUIRE( preview );
        CHECK( preview->world == view().save_label );
        CHECK( preview->character == "Host A" );
        CHECK( preview->days == 11 );
        CHECK( preview->last_played == "2026-12-29 22:19" );
        CHECK( preview->difficulty[2] == "0.00" );
        CHECK( preview->mods.size() == 2 );
        REQUIRE( preview->pixels.size() == 480 * 270 * 3 );
        CHECK( static_cast<unsigned char>( preview->pixels.back() ) == ( preview->pixels.size() - 1 ) % 251 );
        REQUIRE( send_message( key, fp3d_net::kind::chat, "preview" ) );
        REQUIRE( wait_for( [&]() {
            client.service();
            return client.save_preview && client.save_preview != first;
        } ) );
        const auto changed = fp3d_save_preview::room_preview::decode( *client.save_preview );
        REQUIRE( changed );
        CHECK( changed->character == "Host B" );
        CHECK( changed->days == 20 );
        CHECK( changed->pixels.empty() );
        REQUIRE( send_message( key, fp3d_net::kind::chat, "ready" ) );
        if( role == "removed" ) {
            REQUIRE( wait_for( [] { return view().error == issue::kicked; } ) );
            CHECK( view().members.empty() );
        } else {
            REQUIRE( wait_for( [] { return view().members.size() == 2; } ) );
            check_title( 2 );
            CHECK( view().members.back().self );
            REQUIRE( send_message( key, fp3d_net::kind::chat, "still here" ) );
            REQUIRE( wait_for( [] { return view().error == issue::closed; } ) );
        }
    }
}

#endif
