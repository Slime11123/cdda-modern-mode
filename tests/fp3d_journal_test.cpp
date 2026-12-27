#include "fp3d_journal.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include "avatar.h"
#include "calendar.h"
#include "cata_catch.h"
#include "cata_scope_helpers.h"
#include "character_id.h"
#include "bodypart.h"
#include "creature_tracker.h"
#include "fp3d_inventory.h"
#include "fp3d_hud.h"
#include "map.h"
#include "map_helpers.h"
#include "mission.h"
#include "mission_companion.h"
#include "npc.h"
#include "player_helpers.h"
#include "rng.h"
#include "realtime_interaction_watch.h"
#include "realtime_collision.h"
#include "type_id.h"

TEST_CASE( "fp3d_journal_tracks_only_current_native_missions_without_a_turn", "[fp3d][mission]" )
{
    clear_avatar();
    clear_map();
    clear_npcs();
    avatar &you = get_avatar();
    you.reset_all_missions();
    mission::clear_all();
    on_out_of_scope cleanup( [&]() {
        you.reset_all_missions();
        mission::clear_all();
    } );
    mission *first = mission::reserve_new( mission_type_id( "TEST_MISSION_GOAL_CONDITION1" ),
                                           character_id() );
    mission *second = mission::reserve_new( mission_type_id( "TEST_MISSION_GOAL_CONDITION2" ),
                                            character_id() );
    REQUIRE( first );
    REQUIRE( second );
    first->set_assigned_player_id( character_id( -2 ) );
    second->set_assigned_player_id( character_id( -2 ) );
    first->assign( you );
    second->assign( you );
    first->set_target( you.pos_abs_omt() + tripoint( 5, 2, 0 ) );
    you.set_active_mission( *first );
    const auto before_time = calendar::turn;
    const auto before_rng = rng_get_engine();
    const int before_moves = you.get_moves();
    const auto model = fp3d_journal::capture( you, get_map() );
    REQUIRE( model.missions.size() == 2 );
    CHECK( model.missions.front().tracked );
    CHECK_FALSE( model.missions.front().destination.empty() );
    REQUIRE( fp3d_journal::track( you, second->get_id() ) );
    CHECK( you.get_active_mission() == second );
    CHECK_FALSE( fp3d_journal::track( you, -999 ) );
    you.reset_all_missions();
    CHECK_FALSE( fp3d_journal::track( you, second->get_id() ) );
    CHECK( calendar::turn == before_time );
    CHECK( rng_get_engine() == before_rng );
    CHECK( you.get_moves() == before_moves );
}

TEST_CASE( "fp3d_people_page_does_not_reveal_hidden_or_other_floor_npcs", "[fp3d][npc]" )
{
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    npc &visible = spawn_npc( point_bub_ms( 64, 65 ), "test_talker" );
    npc &hidden = spawn_npc( point_bub_ms( 70, 65 ), "test_talker" );
    npc &above = spawn_npc( point_bub_ms( 66, 66 ), "test_talker" );
    here.ter_set( tripoint_bub_ms( 66, 66, 1 ), ter_str_id( "t_floor" ) );
    above.setpos( here, tripoint_bub_ms( 66, 66, 1 ) );
    REQUIRE( above.posz() == 1 );
    here.ter_set( tripoint_bub_ms( 68, 65, 0 ), ter_str_id( "t_wall" ) );
    here.build_map_cache( 0 );
    here.update_visibility_cache( 0 );
    on_out_of_scope cleanup( []() {
        clear_npcs();
    } );
    const auto before_rng = rng_get_engine();
    const auto before_time = calendar::turn;
    const int before_moves = you.get_moves();
    const auto model = fp3d_journal::capture( you, here );
    REQUIRE( model.people.size() == 1 );
    CHECK( model.people.front().position == visible.pos_abs() );
    CHECK( model.people.front().id == visible.getID().get_value() );
    CHECK( model.people.front().position != hidden.pos_abs() );
    CHECK( model.people.front().position != above.pos_abs() );
    CHECK( rng_get_engine() == before_rng );
    CHECK( calendar::turn == before_time );
    CHECK( you.get_moves() == before_moves );
}

TEST_CASE( "fp3d_local_people_page_shows_realtime_camp_eta", "[fp3d][npc][camp][realtime_native]" )
{
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    on_out_of_scope cleanup( [&]() {
        clear_npcs();
        tracker.set_continuous_projection( previous );
    } );
    tracker.set_continuous_projection( true );
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    npc &person = spawn_npc( point_bub_ms( 64, 65 ), "test_talker" );
    person.set_fac( faction_id( "your_followers" ) );
    person.set_attitude( NPCATT_FOLLOW );
    mission_id job;
    job.id = Camp_Collect_Firewood;
    person.set_companion_mission( person.pos_abs_omt(), "FACTION_CAMP", job );
    person.companion_mission_time_ret = calendar::turn + 3_hours;
    here.build_map_cache( 0 );
    here.update_visibility_cache( 0 );
    const auto due = to_string( person.companion_mission_time_ret );
    auto people = fp3d_journal::capture_people( you, here );
    REQUIRE( people.size() == 1 );
    CHECK( people.front().on_assignment );
    CHECK( people.front().work.find( due ) != std::string::npos );
    person.companion_mission_time_ret = calendar::turn;
    people = fp3d_journal::capture_people( you, here );
    REQUIRE( people.size() == 1 );
    CHECK( people.front().work.find( due ) == std::string::npos );
    CHECK_FALSE( people.front().work.empty() );
    person.reset_companion_mission();
    people = fp3d_journal::capture_people( you, here );
    REQUIRE( people.size() == 1 );
    CHECK_FALSE( people.front().on_assignment );
}

TEST_CASE( "fp3d_people_dialogue_revalidates_identity_position_visibility_and_range", "[fp3d][npc]" )
{
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    npc &person = spawn_npc( point_bub_ms( 64, 65 ), "test_talker" );
    npc &replacement = spawn_npc( point_bub_ms( 65, 66 ), "test_talker" );
    const int id = person.getID().get_value();
    REQUIRE( id > 0 );
    const auto original_position = person.pos_abs();
    auto expected_position = original_position;
    bool allowed = false;
    here.build_map_cache( 0 );
    here.update_visibility_cache( 0 );
    on_out_of_scope cleanup( []() { clear_npcs(); } );
    SECTION( "visible adjacent native NPC" ) { allowed = true; }
    SECTION( "another NPC moved into the saved position" ) {
        person.setpos( here, tripoint_bub_ms( 70, 65, 0 ) );
        replacement.setpos( here, here.get_bub( original_position ) );
        CHECK( fp3d_journal::dialogue_target( you, here, replacement.getID().get_value(), original_position ) );
    }
    SECTION( "a visible trader behind counter glass" ) {
        person.setpos( here, tripoint_bub_ms( 62, 65, 0 ) );
        expected_position = person.pos_abs();
        here.ter_set( tripoint_bub_ms( 64, 65, 0 ), ter_str_id( "t_wall_glass" ) );
        here.build_map_cache( 0, true );
        here.update_visibility_cache( 0 );
        REQUIRE( you.sees( here, person ) );
        allowed = true;
    }
    SECTION( "same NPC moved away" ) {
        person.setpos( here, tripoint_bub_ms( 70, 65, 0 ) );
        expected_position = person.pos_abs();
    }
    SECTION( "same NPC changed floor" ) {
        const auto above = person.pos_bub( here ) + tripoint_rel_ms::above;
        here.ter_set( above, ter_str_id( "t_floor" ) );
        person.setpos( here, above );
        expected_position = person.pos_abs();
    }
    SECTION( "player cannot see" ) {
        you.add_effect( efftype_id( "blind" ), 1_minutes );
    }
    SECTION( "NPC no longer alive" ) {
        person.set_part_hp_cur( bodypart_str_id( "torso" ).id(), 0 );
        REQUIRE( person.is_dead_state() );
    }
    const auto engine = rng_get_engine();
    const auto clock = calendar::turn;
    const int moves = you.get_moves();
    const auto result = fp3d_journal::dialogue_target( you, here, id, expected_position );
    CHECK( static_cast<bool>( result ) == allowed );
    if( result ) { CHECK( *result == here.get_bub( expected_position ) ); }
    CHECK_FALSE( fp3d_journal::dialogue_target( you, here, -1, expected_position ) );
    CHECK( rng_get_engine() == engine );
    CHECK( calendar::turn == clock );
    CHECK( you.get_moves() == moves );
}

TEST_CASE( "realtime_interaction_damage_is_scoped_to_both_participants", "[fp3d][npc][trade]" )
{
    event_bus events;
    const character_id player( 1 );
    const character_id trader( 2 );
    const auto damage = [&]( character_id target, int amount ) {
        events.send<event_type::character_takes_damage>( target, amount, bodypart_str_id( "torso" ), 0 );
    };
    realtime::interaction_watch dialogue( events, player, trader );
    damage( character_id( 3 ), 2 );
    damage( trader, 0 );
    CHECK_FALSE( dialogue.interrupted() );
    {
        realtime::interaction_watch trade( events, player, trader );
        damage( GENERATE( 1, 2 ) == 1 ? player : trader, 1 );
        damage( trader, 0 );
        CHECK( trade.interrupted() );
        CHECK( dialogue.interrupted() );
    }
    realtime::interaction_watch reopened( events, player, trader );
    CHECK_FALSE( reopened.interrupted() );
    damage( trader, 1 );
    CHECK( reopened.interrupted() );
}

TEST_CASE( "realtime_dialogue_checks_subtile_range_and_solid_obstacles", "[fp3d][npc]" )
{
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms origin( 65, 65, 0 );
    you.setpos( here, origin );
    you.set_realtime_tile_position( 0.9, 0.5 );
    npc &person = spawn_npc( point_bub_ms( 67, 65 ), "test_talker" );
    person.set_realtime_tile_position( 0.1, 0.5 );
    creature_tracker &tracker = get_creature_tracker();
    const bool previous_projection = tracker.continuous_projection();
    on_out_of_scope restore_projection( [&] { tracker.set_continuous_projection( previous_projection ); } );
    tracker.set_continuous_projection( true );
    here.build_map_cache( 0, true );
    const int id = person.getID().get_value();
    REQUIRE( fp3d_journal::realtime_dialogue_target( you, here, id ) == &person );

    SECTION( "temporary retreat interrupts a friendly conversation until it ends" ) {
        const efftype_id retreat( GENERATE( "npc_run_away", "npc_fire_bad" ) );
        person.add_effect( retreat, 10_turns );
        REQUIRE_FALSE( person.is_enemy() );
        CHECK_FALSE( realtime::npc_available_for_dialogue( person ) );
        CHECK_FALSE( fp3d_journal::realtime_dialogue_target( you, here, id ) );
        person.remove_effect( retreat );
        CHECK( fp3d_journal::realtime_dialogue_target( you, here, id ) == &person );
    }
    SECTION( "a dead speaker cannot continue the conversation" ) {
        person.set_part_hp_cur( bodypart_str_id( "torso" ).id(), 0 );
        CHECK_FALSE( fp3d_journal::realtime_dialogue_target( you, here, id ) );
    }
    SECTION( "a fleeing NPC ends interaction even before taking a step" ) {
        person.set_attitude( NPCATT_FLEE_TEMP );
        CHECK( fp3d_journal::realtime_dialogue_target( you, here, id ) == nullptr );
    }
    SECTION( "speech tolerates sub-tile movement but stops beyond four cells" ) {
        person.set_realtime_tile_position( 0.8, 0.5 );
        CHECK( fp3d_journal::realtime_dialogue_target( you, here, id ) == &person );
        person.setpos( here, origin + point( 5, 0 ) );
        CHECK_FALSE( fp3d_journal::realtime_dialogue_target( you, here, id ) );
    }
    SECTION( "talk across glass without extending physical reach" ) {
        const auto barrier = GENERATE( "t_window", "t_wall_glass" );
        here.ter_set( origin + tripoint_rel_ms::east, ter_str_id( barrier ) );
        here.build_map_cache( 0, true );
        REQUIRE( you.sees( here, person ) );
        CHECK( fp3d_journal::realtime_dialogue_target( you, here, id ) == &person );
        CHECK_FALSE( realtime::within_interaction_reach( you, person, here ) );
        here.ter_set( origin + tripoint_rel_ms::east, ter_str_id( "t_wall" ) );
        here.build_map_cache( 0, true );
        CHECK_FALSE( fp3d_journal::realtime_dialogue_target( you, here, id ) );
    }
}

TEST_CASE( "fp3d_selected_dialogue_identity_is_consumed_once_without_stealing_other_requests", "[fp3d][npc]" )
{
    fp3d_inventory::operation request;
    request.kind = fp3d_inventory::operation_kind::native;
    request.native_action = ACTION_CHAT;
    request.talking_npc_id = 42;
    fp3d_inventory::stage( request );
    REQUIRE( fp3d_inventory::take_talking_npc_id() == std::optional<int>( 42 ) );
    CHECK_FALSE( fp3d_inventory::pending() );
    CHECK_FALSE( fp3d_inventory::take_talking_npc_id() );
    request.native_action = ACTION_CRAFT;
    fp3d_inventory::stage( request );
    CHECK_FALSE( fp3d_inventory::take_talking_npc_id() );
    CHECK( fp3d_inventory::pending() );
    fp3d_inventory::clear_pending();
    CHECK_FALSE( fp3d_inventory::pending() );
}
TEST_CASE( "fp3d_compass_shows_only_located_active_tasks", "[fp3d][compass_missions]" )
{
    clear_avatar();
    clear_map();
    avatar &you = get_avatar();
    you.reset_all_missions();
    mission::clear_all();
    const bool old_navigation = fp3d_hud::navigation_enabled();
    on_out_of_scope cleanup( [&]() {
        fp3d_hud::set_navigation_enabled( old_navigation );
        you.reset_all_missions();
        mission::clear_all();
    } );
    const auto add_task = [&]( const char *id ) {
        mission *task = mission::reserve_new( mission_type_id( id ), character_id() );
        REQUIRE( task );
        task->set_assigned_player_id( character_id( -2 ) );
        task->assign( you );
        return task;
    };
    mission *east = add_task( "TEST_MISSION_GOAL_CONDITION1" );
    mission *north = add_task( "TEST_MISSION_GOAL_CONDITION2" );
    mission *unknown = add_task( "TEST_MISSION_GOAL_CONDITION1" );
    east->set_target( you.pos_abs_omt() + tripoint( 4, 0, 0 ) );
    north->set_target( you.pos_abs_omt() + tripoint( 0, -2, 0 ) );
    REQUIRE_FALSE( unknown->has_target() );
    you.set_active_mission( *east );
    fp3d_hud::set_navigation_enabled( true );
    const auto hud = fp3d_hud::capture( you );
    std::vector<fp3d_hud::data::map_marker> tasks;
    for( const auto &marker : hud.map_markers ) {
        if( marker.mission_icon ) {
            tasks.push_back( marker );
        }
    }
    REQUIRE( tasks.size() == 2 );
    CHECK( tasks[0].tracked );
    CHECK( tasks[0].heading == Approx( 90.f ) );
    CHECK( tasks[1].heading == Approx( 0.f ) );
    fp3d_hud::set_navigation_enabled( false );
    CHECK( fp3d_hud::capture( you ).map_markers.empty() );
}

#endif
