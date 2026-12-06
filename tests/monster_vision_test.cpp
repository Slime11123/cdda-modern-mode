#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

#include "avatar.h"
#include "calendar.h"
#include "cata_catch.h"
#include "coordinates.h"
#include "creature_tracker.h"
#include "map.h"
#include "map_helpers.h"
#include "monster.h"
#include "monster_ai_profile.h"
#include "player_helpers.h"
#include "rng.h"
#include "point.h"
#include "type_id.h"

static const ter_str_id ter_t_floor( "t_floor" );

static monster &spawn_and_clear( const tripoint_bub_ms &pos, bool set_floor )
{
    if( set_floor ) {
        get_map().set( pos, ter_t_floor, furn_str_id::NULL_ID() );
    }
    return spawn_test_monster( "mon_zombie", pos );
}

static const time_point midday = calendar::turn_zero + 12_hours;

TEST_CASE( "monsters_should_not_see_through_floors", "[vision]" )
{
    const map &here = get_map();

    calendar::turn = midday;
    clear_map( -2, 1 );
    monster &upper = spawn_and_clear( { 5, 5, 0 }, true );
    monster &adjacent = spawn_and_clear( { 5, 6, 0 }, true );
    monster &distant = spawn_and_clear( { 5, 3, 0 }, true );
    monster &lower = spawn_and_clear( { 5, 5, -1 }, true );
    monster &deep = spawn_and_clear( { 5, 5, -2 }, true );
    monster &sky = spawn_and_clear( { 5, 5, 1 }, false );

    // First check monsters whose vision should be blocked by floors.
    // One intervening floor between monsters.
    CHECK( !upper.sees( here, lower ) );
    CHECK( !lower.sees( here, upper ) );
    // Two intervening floors between monsters.
    CHECK( !upper.sees( here, deep ) );
    CHECK( !deep.sees( here,  upper ) );
    // One intervening floor and an open space between monsters.
    CHECK( !sky.sees( here, lower ) );
    CHECK( !lower.sees( here, sky ) );
    // One intervening floor between monsters, and offset one tile horizontally.
    CHECK( !adjacent.sees( here, lower ) );
    CHECK( !lower.sees( here,  adjacent ) );
    // One intervening floor between monsters, and offset two tiles horizontally.
    CHECK( !distant.sees( here, lower ) );
    CHECK( !lower.sees( here, distant ) );
    // Two intervening floors between monsters, and offset one tile horizontally.
    CHECK( !adjacent.sees( here,  deep ) );
    CHECK( !deep.sees( here, adjacent ) );
    // Two intervening floor between monsters, and offset two tiles horizontally.
    CHECK( !distant.sees( here, deep ) );
    CHECK( !deep.sees( here,  distant ) );

    // Then cases where they should be able to see each other.
    // No floor between monsters
    CHECK( upper.sees( here, sky ) );
    CHECK( sky.sees( here, upper ) );
    // Adjacent monsters.
    CHECK( upper.sees( here, adjacent ) );
    CHECK( adjacent.sees( here, upper ) );
    // distant monsters.
    CHECK( upper.sees( here, distant ) );
    CHECK( distant.sees( here, upper ) );
    // One intervening vertical tile and one intervening horizontal tile.
    CHECK( sky.sees( here, adjacent ) );
    CHECK( adjacent.sees( here, sky ) );
    // One intervening vertical tile and two intervening horizontal tiles.
    CHECK( sky.sees( here, distant ) );
    CHECK( distant.sees( here, sky ) );
}

TEST_CASE( "monster_horde_profile", "[.monster_horde_profile]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    const bool dense = std::getenv( "CDDA_HORDE_DENSE" ) != nullptr;
    const bool obstacle = std::getenv( "CDDA_HORDE_OPEN" ) == nullptr;
    const tripoint_bub_ms center( 65, 65, 0 );
    you.setpos( here, center );
    if( obstacle ) {
        for( int y = -10; y <= 10; ++y ) {
            here.ter_set( center + tripoint_rel_ms( 4, y, 0 ), ter_str_id( "t_wall_glass" ) );
        }
    }
    std::vector<monster *> mobs;
    const int span = dense ? 7 : 3;
    for( int x = 8; x < 16; ++x ) {
        for( int y = -span; y <= span; ++y ) {
            mobs.push_back( &spawn_test_monster( "mon_zombie", center + tripoint_rel_ms( x, y, 0 ) ) );
        }
    }
    rng_set_engine_seed( 17059 );
    const char *report = std::getenv( "CDDA_HORDE_REPORT" );
    REQUIRE( report );
    std::ofstream output( report );
    REQUIRE( output.good() );
    output << "step;targets_n;targets_ms;route_n;route_ms;straight_n;straight_ms;zone_n;zone_ms;dest_and_pos\n";
    for( int i = 0; i < 14; ++i ) {
        calendar::turn += 1_turns;
        you.setpos( here, center + tripoint_rel_ms( 0, i % 3 - 1, 0 ) );
        here.build_map_cache( 0 );
        if( std::getenv( "CDDA_HORDE_COLD" ) ) {
            get_creature_tracker().invalidate_reachability_cache();
        }
        monster_ai_profile::statistics sample;
        monster_ai_profile::capture = &sample;
        for( monster *m : mobs ) {
            if( !m->is_dead() ) {
                m->set_moves( 100 );
                m->plan();
                m->move();
            }
        }
        monster_ai_profile::capture = nullptr;
        output << i << ';' << sample.targets.calls << ';' << sample.targets.milliseconds << ';'
               << sample.route.calls << ';' << sample.route.milliseconds << ';'
               << sample.straight_fallback.calls << ';' << sample.straight_fallback.milliseconds << ';'
               << sample.zone_rebuild.calls << ';' << sample.zone_rebuild.milliseconds << ';';
        for( const monster *m : mobs ) {
            output << m->pos_abs().to_string() << m->get_dest().to_string() << ':' << m->get_moves();
        }
        output << '\n';
        CHECK( sample.targets.calls > 0 );
    }
}
