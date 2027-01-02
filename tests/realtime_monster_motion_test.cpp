#include <chrono>
#include <utility>

#include "cata_catch.h"
#include "cata_scope_helpers.h"
#include "creature_tracker.h"
#include "map.h"
#include "map_helpers.h"
#include "monster.h"
#include "player_helpers.h"
#include "type_id.h"
#include "avatar.h"
#include "veh_appliance.h"
#include "vehicle.h"
#include "vpart_position.h"
#include "fp3d_fling.h"
#include "realtime_collision.h"
#include "realtime_creature_progress.h"
#include "realtime_fling.h"
#include "realtime_monster_motion.h"
#include "realtime_session.h"

using namespace std::chrono_literals;

namespace
{
class motion_test_terrain : public realtime::collision_map
{
    public:
        bool blocks_actor( int x, int y, int z ) const override {
            return z == 0 && blocked == std::pair<int, int>( x, y );
        }
        std::pair<int, int> blocked{ -100, -100 };
};
} // namespace

TEST_CASE( "monster_ground_motion_stops_before_wall_corner_or_bystander",
           "[realtime][monster_motion][nogame]" )
{
    using realtime::ground_travel_fraction;
    motion_test_terrain terrain;
    const realtime::world_position start{ 0.5, 0.5, 0 };
    const realtime::world_position end{ 4.5, 0.5, 0 };

    CHECK( ground_travel_fraction( start, end, terrain, {} ) == 1.0 );
    CHECK( ground_travel_fraction( end, { 4.5, 0.5, 1 }, terrain, {} ) == 0.0 );
    SECTION( "solid cells stop even a complete long-frame step" ) {
        terrain.blocked = { 2, 0 };
        CHECK( ground_travel_fraction( start, end, terrain, {} ) == Approx( 0.3 ) );
    }
    SECTION( "diagonal contact uses the hull, not just the center" ) {
        terrain.blocked = { 1, 0 };
        CHECK( ground_travel_fraction( start, { 2.5, 2.5, 0 }, terrain, {} ) ==
               Approx( 0.1 ) );
    }
    SECTION( "a bystander is unaffected and prevents pushing through" ) {
        CHECK( ground_travel_fraction( start, end, terrain, { { 2.5, 0.5, 0 } } ) ==
               Approx( 0.35 ) );
        CHECK( ground_travel_fraction( start, end, terrain, { { 2.5, 0.5, 1 } } ) == 1.0 );
    }
    SECTION( "two nonoverlapping occupants can share one projected tile" ) {
        const realtime::world_position first{ 2.13, .13, 0 };
        const realtime::world_position second{ 2.87, .87, 0 };
        const realtime::world_position from{ .5, .94, 0 };
        const realtime::world_position to{ 4.5, .94, 0 };
        CHECK_FALSE( realtime::actors_overlap( first, second ) );
        CHECK( ground_travel_fraction( from, to, terrain, { first } ) == 1.0 );
        CHECK( ground_travel_fraction( from, to, terrain, { first, second } ) < 1.0 );
    }
}

TEST_CASE( "angled_dragging_preserves_body_separation_at_each_point",
           "[realtime][monster_motion][nogame]" )
{
    using realtime::paired_ground_fraction;
    const realtime::world_position attacker{ 1.5, 1.5, 0 };
    const realtime::world_position victim{ 1.5, 2.5, 0 };
    CHECK( paired_ground_fraction( attacker, { 2.5, .5, 0 }, victim, attacker ) == 1.0 );
    CHECK( paired_ground_fraction( attacker, { 2.5, 1.5, 0 }, victim, attacker ) < 1.0 );
    CHECK( paired_ground_fraction( attacker, victim, victim, attacker ) == Approx( .2 ) );
    CHECK( paired_ground_fraction( attacker, { 1.5, .5, 0 }, victim, attacker ) == 1.0 );
}

TEST_CASE( "native_distant_lunge_uses_movement_without_entering_the_hit_tile",
           "[realtime][monster_motion][nogame]" )
{
    CHECK( realtime::lunge_approach_steps( 0 ) == 0 );
    CHECK( realtime::lunge_approach_steps( 1 ) == 0 );
    CHECK( realtime::lunge_approach_steps( 2 ) == 1 );
    CHECK( realtime::lunge_approach_steps( 3 ) == 2 );
    CHECK( realtime::lunge_approach_steps( 4 ) == 2 );
}

TEST_CASE( "monster_ground_motion_takes_up_without_flipping_bodies_into_the_air",
           "[realtime][monster_motion][nogame]" )
{
    realtime::fling_path ground{ 3.0, 0.0, true };
    CHECK( ground.advance( 100ms ) == 0.0 );
    const double first = ground.advance( 100ms );
    const double second = ground.advance( 100ms );
    CHECK( first > 0.0 );
    CHECK( second - first > first );
    CHECK( ground.lift() == 0.0f );
    CHECK( ground.advance( 2s ) == 1.0 );
    realtime::fling_path airborne{ 3.0 };
    CHECK( airborne.advance( 100ms ) > 0.0 );
    CHECK( airborne.lift() > 0.0f );
}

TEST_CASE( "monster_drag_reserves_only_its_source_and_target_pose_slots",
           "[realtime][monster_motion][nogame]" )
{
    realtime::fling_queue room;
    const auto hold = []( Creature &, double ) { return false; };
    const tripoint_abs_ms source( 0, 0, 0 );
    const tripoint_abs_ms shifted( 1, 0, 0 );
    CHECK( room.launch_ground( 1, source, 2, hold, true ) );
    CHECK( room.launch_ground( 2, tripoint_abs_ms( -1, 0, 0 ), 2, hold ) );
    CHECK_FALSE( room.launch_ground( 2, tripoint_abs_ms( -1, 0, 0 ), 2, hold ) );
    CHECK_FALSE( room.contains( 3 ) );
    CHECK_FALSE( room.move_ground_anchor( 2, tripoint_abs_ms( -1, 0, 0 ), shifted ) );
    CHECK_FALSE( room.move_ground_anchor( 1, shifted, source ) );
    CHECK( room.move_ground_anchor( 1, source, shifted ) );
    CHECK_FALSE( room.move_ground_anchor( 1, source, shifted ) );
    room.launch( 1, shifted, 2, hold );
    CHECK_FALSE( room.move_ground_anchor( 1, shifted, source ) );
}


TEST_CASE( "guest_pose_disables_prediction_for_ground_motion_with_zero_lift",
           "[realtime][monster_motion][nogame]" )
{
    CHECK( fp3d_fling::encode( 0.f ) == 0 );
    CHECK( fp3d_fling::encode( 0.f, true ) == fp3d_fling::ground_motion );
    CHECK( fp3d_fling::lift( fp3d_fling::ground_motion | 512 ) == 0.f );
    CHECK( fp3d_fling::encode( 1.12f ) != fp3d_fling::ground_motion );
    CHECK( fp3d_fling::lift( fp3d_fling::encode( 1.12f ) ) == Approx( 1.12f ) );
}

TEST_CASE( "obstacle_strikes_keep_native_strength_and_do_not_retarget", "[monster_bash]" )
{
    clear_map();
    clear_avatar();
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    tracker.set_continuous_projection( true );
    const on_out_of_scope reset( [&] { tracker.set_continuous_projection( previous ); } );
    auto &area = get_map();
    const tripoint_bub_ms tile( 58, 55, 0 );
    area.ter_set( tile, ter_str_id( "t_floor" ) );
    area.furn_set( tile, furn_str_id( "f_bookcase" ) );
    auto &bear = spawn_test_monster( "mon_bear", tile + tripoint::west );
    auto &hulk = spawn_test_monster( "mon_zombie_hulk", tile + tripoint::east );
    const auto prepare = [&]( monster &who ) {
        who.set_moves( who.get_speed() );
        const realtime::creature_progress::decision action( who );
        REQUIRE( who.bash_at( tile ) );
        REQUIRE( action.bash() );
        CHECK( who.get_moves() == 0 );
        CHECK( area.furn( tile ) == furn_str_id( "f_bookcase" ).id() );
        return *action.bash();
    };
    SECTION( "a second attacker cannot hit a new object on the same square" ) {
        const auto claw = prepare( bear );
        const auto smash = prepare( hulk );
        smash.resolve( hulk );
        REQUIRE_FALSE( area.has_furn( tile ) );
        area.ter_set( tile, ter_str_id( "t_wall_glass" ) );
        claw.resolve( bear );
        CHECK( area.ter( tile ) == ter_str_id( "t_wall_glass" ).id() );
    }
    SECTION( "repeated hits use accumulated map damage, one hit per action" ) {
        const auto first = prepare( bear );
        first.resolve( bear );
        CHECK( area.get_map_damage( tile ) > 0 );
        CHECK( area.has_furn( tile ) );
        area.set_map_damage( tile, 30 );
        const auto second = prepare( bear );
        second.resolve( bear );
        CHECK_FALSE( area.has_furn( tile ) );
    }
    SECTION( "an installed device uses its own identity even when replaced in place" ) {
        area.furn_set( tile, furn_str_id::NULL_ID() );
        const auto install = [&] {
            REQUIRE( place_appliance( area, tile, vpart_id( "ap_arcade_machine" ), get_avatar(),
                                      std::nullopt, 0 ) );
            const auto vp = area.veh_at( tile );
            REQUIRE( vp );
            auto &machine = vp->vehicle();
            machine.set_hp( machine.part( vp->part_index() ), 1, false );
        };
        install();
        const bool replace = GENERATE( false, true );
        hulk.set_moves( hulk.get_speed() );
        const realtime::creature_progress::decision action( hulk );
        REQUIRE( hulk.bash_at( tile ) );
        REQUIRE( action.bash() );
        REQUIRE( action.bash()->part >= 0 );
        if( replace ) {
            area.destroy_vehicle( &area.veh_at( tile )->vehicle() );
            install();
        }
        action.bash()->resolve( hulk );
        const auto current = area.veh_at( tile );
        const bool survives = current && !current->vehicle().part( current->part_index() ).is_broken();
        CHECK( survives == replace );
        CHECK( area.ter( tile ) == ter_str_id( "t_floor" ).id() );
    }
    SECTION( "a classic bash is still immediate" ) {
        tracker.set_continuous_projection( false );
        hulk.set_moves( hulk.get_speed() );
        REQUIRE( hulk.bash_at( tile ) );
        CHECK_FALSE( area.has_furn( tile ) );
    }
}

TEST_CASE( "heavy_bash_commits_once_after_spending_the_attackers_moves", "[monster_motion]" )
{
    clear_map();
    clear_avatar();
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    tracker.set_continuous_projection( true );
    const on_out_of_scope reset( [&] { tracker.set_continuous_projection( previous ); } );
    auto &area = get_map();
    const tripoint_bub_ms site( 55, 55, 0 );
    const auto door = site + tripoint::east;
    const ter_str_id closed( "t_door_c" );
    area.ter_set( site, ter_str_id( "t_floor" ) );
    area.ter_set( door, closed );
    monster &hulk = spawn_test_monster( "mon_zombie_hulk", site );
    hulk.set_realtime_entity_id( 5201 );
    hulk.set_moves( 1 );
    realtime::fling_queue queue;
    REQUIRE( hulk.bash_at( door ) );
    REQUIRE( queue.contains( 5201 ) );
    CHECK( area.ter( door ) == closed.id() );
    CHECK_FALSE( hulk.can_act() );
    SECTION( "a paid bash can still break the door" ) {
        REQUIRE( queue.advance( 5201, hulk, hulk.pos_abs(), 1s ) );
        CHECK( area.ter( door ) != closed.id() );
    }
    SECTION( "a replacement obstacle is never bashed" ) {
        const ter_str_id window( "t_window" );
        area.ter_set( door, window );
        REQUIRE( queue.advance( 5201, hulk, hulk.pos_abs(), 1s ) );
        CHECK( area.ter( door ) == window.id() );
    }
    CHECK_FALSE( queue.contains( 5201 ) );
}
