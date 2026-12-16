#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <string>

#include "basecamp.h"
#include "calendar.h"
#include "cata_catch.h"
#include "cata_scope_helpers.h"
#include "character.h"
#include "clzones.h"
#include "coordinates.h"
#include "creature_tracker.h"
#include "faction.h"
#include "item.h"
#include "item_components.h"
#include "itype.h"
#include "json.h"
#include "json_loader.h"
#include "map.h"
#include "map_helpers.h"
#include "mission_companion.h"
#include "npc.h"
#include "options_helpers.h"
#include "overmapbuffer.h"
#include "player_helpers.h"
#include "point.h"
#include "stomach.h"
#include "type_id.h"
#include "value_ptr.h"

static const itype_id itype_test_100_kcal( "test_100_kcal" );
static const itype_id itype_test_200_kcal( "test_200_kcal" );
static const itype_id itype_test_500_kcal( "test_500_kcal" );

static const vitamin_id vitamin_mutagen( "mutagen" );
static const vitamin_id vitamin_mutant_toxin( "mutant_toxin" );

static const zone_type_id zone_type_CAMP_FOOD( "CAMP_FOOD" );
static const zone_type_id zone_type_CAMP_STORAGE( "CAMP_STORAGE" );

TEST_CASE( "realtime_camp_return_depends_on_the_whole_roster", "[camp][realtime_native]" )
{
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    on_out_of_scope restore( [&]() { tracker.set_continuous_projection( previous ); } );
    tracker.set_continuous_projection( true );
    auto ready = make_shared_fast<npc>();
    auto later = make_shared_fast<npc>();
    ready->companion_mission_time_ret = calendar::turn;
    later->companion_mission_time_ret = calendar::turn + 1_minutes;
    CHECK_FALSE( base_camps::workers_ready_to_return( {}, true ) );
    CHECK( base_camps::workers_ready_to_return( { ready, later }, false ) );
    CHECK( base_camps::workers_ready_to_return( { later, ready }, false ) );
    CHECK_FALSE( base_camps::workers_ready_to_return( { ready, later }, true ) );
    later->companion_mission_time_ret = calendar::turn - 1_seconds;
    CHECK( base_camps::workers_ready_to_return( { ready, later }, true ) );
    tracker.set_continuous_projection( false );
    CHECK_FALSE( ready->companion_return_due() );
    CHECK( later->companion_return_due() );
}

TEST_CASE( "realtime_camp_credits_departure_rations_once", "[camp][realtime_native]" )
{
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    on_out_of_scope restore( [&]() { tracker.set_continuous_projection( previous ); } );
    tracker.set_continuous_projection( true );

    basecamp camp;
    npc worker;
    worker.set_body();
    worker.normalize();
    const tripoint_abs_omt origin( 5, 3, 0 );
    const tripoint_abs_omt destination( 7, 4, 0 );
    mission_id job;
    job.id = Camp_Collect_Firewood;
    job.dir = point_rel_omt::zero;
    worker.set_companion_mission( origin, base_camps::id, job, destination );
    worker.companion_mission_time = calendar::turn;
    worker.companion_mission_time_ret = calendar::turn + 3_hours;
    worker.companion_mission_points.push_back( destination );
    worker.companion_mission_exertion = 2.0f;
    worker.companion_mission_travel_time = 1_hours;
    const int prepaid = camp.time_to_food( 3_hours, 2.0f, 1_hours );
    const int extra = camp.time_to_food( 5_hours, 2.0f, 1_hours ) - prepaid;
    REQUIRE( prepaid > 0 );
    REQUIRE( extra > 0 );
    // No explicit receipt on an assignment started with an older build.
    CHECK( camp.realtime_camp_food_due( worker, 3_hours ) == 0 );
    CHECK( camp.realtime_camp_food_due( worker, 5_hours ) == extra );
    worker.realtime_camp_prepaid_kcal = prepaid;
    worker.companion_mission_time_ret += 2_hours;
    CHECK( camp.realtime_camp_food_due( worker, 30_minutes ) == 0 );
    CHECK( camp.realtime_camp_food_due( worker, 5_hours ) == extra );

    SECTION( "reloading preserves the original payment, updated ETA, destination and route" ) {
        std::ostringstream buffer;
        JsonOut out( buffer );
        worker.serialize( out );
        npc restored;
        restored.companion_mission_points.push_back( origin );
        restored.deserialize( json_loader::from_string( buffer.str() ).get_object() );
        REQUIRE( restored.get_mission_destination() == destination );
        REQUIRE( restored.companion_mission_points.size() == 1 );
        CHECK( restored.companion_mission_points.front() == destination );
        CHECK( restored.companion_mission_time_ret == calendar::turn + 5_hours );
        CHECK( restored.companion_mission_travel_time == 1_hours );
        CHECK( restored.realtime_camp_prepaid_kcal == prepaid );
        CHECK( camp.realtime_camp_food_due( restored, 5_hours ) == extra );
        restored.reset_companion_mission();
        CHECK_FALSE( restored.get_mission_destination() );
        CHECK_FALSE( restored.realtime_camp_prepaid_kcal );
        CHECK( restored.companion_mission_travel_time == 0_turns );
    }
    SECTION( "the older name for the travel time is still accepted" ) {
        std::ostringstream buffer;
        JsonOut out( buffer );
        worker.serialize( out );
        std::string legacy = buffer.str();
        const std::string key = "companion_mission_travel_time";
        const auto offset = legacy.find( key );
        REQUIRE( offset != std::string::npos );
        legacy.replace( offset, key.size(), "comp_mission_travel_time" );
        npc restored;
        restored.deserialize( json_loader::from_string( legacy ).get_object() );
        CHECK( restored.companion_mission_travel_time == 1_hours );
    }
    SECTION( "food-exempt upgrades and a different assignment" ) {
        worker.realtime_camp_prepaid_kcal = -1;
        CHECK( camp.realtime_camp_food_due( worker, 3_days ) == 0 );
        worker.set_companion_mission( origin, base_camps::id, job );
        CHECK_FALSE( worker.get_mission_destination() );
        CHECK_FALSE( worker.realtime_camp_prepaid_kcal );
        CHECK( worker.companion_mission_travel_time == 0_turns );
    }
    SECTION( "classic NPC saves do not acquire the new live assignment fields" ) {
        tracker.set_continuous_projection( false );
        std::ostringstream buffer;
        JsonOut out( buffer );
        worker.serialize( out );
        CHECK( buffer.str().find( "realtime_camp_prepaid_kcal" ) == std::string::npos );
        CHECK( buffer.str().find( "comp_mission_destination" ) == std::string::npos );
    }
}

TEST_CASE( "realtime_camp_withdraws_only_the_unpaid_portion", "[camp][realtime_native]" )
{
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    on_out_of_scope restore( [&]() { tracker.set_continuous_projection( previous ); } );
    tracker.set_continuous_projection( true );
    override_option no_hunger( "NO_NPC_FOOD", "true" );
    basecamp camp;
    camp.set_owner( your_fac );
    npc worker;
    worker.set_fake( true );
    worker.set_fac( your_fac );
    faction &pantry = *worker.get_faction();
    restore_on_out_of_scope restore_stock( pantry.debug_food_supply() );
    restore_on_out_of_scope restore_consumption( pantry.consumes_food );
    pantry.consumes_food = true;
    pantry.empty_food_supply();
    pantry.add_kcal( 5000, calendar::turn_zero );
    const int three_hours = camp.time_to_food( 3_hours, worker.companion_mission_exertion );
    const int four_hours = camp.time_to_food( 4_hours, worker.companion_mission_exertion );
    worker.realtime_camp_prepaid_kcal = camp.serve_realtime_meal( worker, three_hours );
    REQUIRE( worker.realtime_camp_prepaid_kcal == three_hours );
    CHECK( pantry.food_supply().kcal() == 5000 - three_hours );
    CHECK( camp.serve_realtime_meal( worker, camp.realtime_camp_food_due( worker, 3_hours ) ) == 0 );
    CHECK( pantry.food_supply().kcal() == 5000 - three_hours );
    CHECK( camp.serve_realtime_meal( worker, camp.realtime_camp_food_due( worker, 4_hours ) ) ==
           four_hours - three_hours );
    CHECK( pantry.food_supply().kcal() == 5000 - four_hours );
    pantry.empty_food_supply();
    CHECK( camp.serve_realtime_meal( worker, 15 ) == 0 );
    CHECK( pantry.food_supply().kcal() == 0 );
}

TEST_CASE( "realtime_camp_keeps_expiry_batches_in_order", "[camp][realtime_native]" )
{
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    on_out_of_scope restore( [&]() { tracker.set_continuous_projection( previous ); } );
    tracker.set_continuous_projection( true );
    restore_on_out_of_scope restore_turn( calendar::turn );
    calendar::turn = calendar::turn_zero + 7_days;
    faction pantry;
    SECTION( "legacy kilocalories are converted once even when loading twice" ) {
        const auto data = json_loader::from_string( R"({"food_supply": 125, "relations": {}})" );
        pantry.deserialize( data.get_object() );
        CHECK( pantry.food_supply().kcal() == 125 );
        pantry.deserialize( data.get_object() );
        CHECK( pantry.food_supply().kcal() == 125 );
        return;
    }
    SECTION( "multiple dated deliveries and withdrawals" ) {
        std::map<time_point, nutrients> batches;
        batches[calendar::turn_zero].calories = 100000;
        batches[calendar::turn_zero].set_vitamin( vitamin_mutagen, 30 );
        batches[calendar::turn - 1_turns].calories = 999000;
        batches[calendar::turn + 1_hours].calories = 25000;
        batches[calendar::turn + 3_hours].calories = 50000;
        CHECK( pantry.add_to_food_supply( batches ).kcal() == 175 );
        pantry.add_kcal( 15, calendar::turn + 2_hours );
        pantry.add_kcal( 5, calendar::turn + 3_hours );
        pantry.add_kcal( 10, calendar::turn + 4_hours );
        REQUIRE( pantry.food_supply().kcal() == 205 );
        nutrients meal;
        meal.calories = 20000;
        meal.set_vitamin( vitamin_mutagen, 6 );
        CHECK( pantry.consume_food_supply( meal ).kcal() == 0 );
        CHECK( pantry.food_supply().get_vitamin( vitamin_mutagen ) == 24 );
        calendar::turn += 1_hours + 1_turns;
        CHECK( pantry.food_supply().kcal() == 180 );
        calendar::turn += 2_hours;
        CHECK( pantry.food_supply().kcal() == 110 );
        calendar::turn += 1_hours;
        pantry.prune_food_supply();
        CHECK( pantry.food_supply().kcal() == 100 );
        CHECK( pantry.debug_food_supply().size() == 1 );
    }
}

TEST_CASE( "camp_calorie_counting", "[camp]" )
{
    clear_avatar();
    clear_map();
    map &m = get_map();
    const tripoint_abs_ms zone_loc = m.get_abs( tripoint_bub_ms{ 5, 5, 0 } );
    mapgen_place_zone( zone_loc, zone_loc, zone_type_CAMP_FOOD, your_fac, {},
                       "food" );
    mapgen_place_zone( zone_loc, zone_loc, zone_type_CAMP_STORAGE, your_fac, {},
                       "storage" );
    faction *camp_faction = get_player_character().get_faction();
    const tripoint_abs_omt this_omt = project_to<coords::omt>( zone_loc );
    m.add_camp( this_omt, "faction_camp" );
    std::optional<basecamp *> bcp = overmap_buffer.find_camp( this_omt.xy() );
    basecamp *test_camp = *bcp;
    test_camp->set_owner( your_fac );
    WHEN( "a base item is added to larder" ) {
        camp_faction->empty_food_supply();
        item test_100_kcal( itype_test_100_kcal );
        tripoint_bub_ms zone_local = m.get_bub( zone_loc );
        m.i_clear( zone_local );
        m.add_item_or_charges( zone_local, test_100_kcal );
        REQUIRE( m.has_items( zone_local ) );
        test_camp->distribute_food();
        CHECK( camp_faction->food_supply().kcal() == 100 );
    }

    WHEN( "an item with inherited components is added to larder" ) {
        camp_faction->empty_food_supply();
        item test_100_kcal( itype_test_100_kcal );
        item test_200_kcal( itype_test_200_kcal );
        item_components made_of;
        made_of.add( test_100_kcal );
        made_of.add( test_100_kcal );
        // Setting the actual components. This will return 185 unless it's actually made up of two 100kcal components!
        test_200_kcal.components = made_of;
        tripoint_bub_ms zone_local = m.get_bub( zone_loc );
        m.i_clear( zone_local );
        m.add_item_or_charges( zone_local, test_200_kcal );
        test_camp->distribute_food();
        CHECK( camp_faction->food_supply().kcal() == 200 );
    }

    WHEN( "an item with vitamins is added to larder" ) {
        camp_faction->empty_food_supply();
        item test_500_kcal( itype_test_500_kcal );
        tripoint_bub_ms zone_local = m.get_bub( zone_loc );
        m.i_clear( zone_local );
        m.add_item_or_charges( zone_local, test_500_kcal );
        test_camp->distribute_food();
        REQUIRE( camp_faction->food_supply().kcal() == 500 );
        REQUIRE( camp_faction->food_supply().get_vitamin( vitamin_mutant_toxin ) == 100 );
        REQUIRE( camp_faction->food_supply().get_vitamin( vitamin_mutagen ) == 200 );
    }

    WHEN( "a larder with stored calories and vitamins has food withdrawn" ) {
        camp_faction->empty_food_supply();
        std::map<time_point, nutrients> added_food;
        added_food[calendar::turn_zero].calories = 100000;
        added_food[calendar::turn_zero].set_vitamin( vitamin_mutant_toxin, 100 );
        added_food[calendar::turn_zero].set_vitamin( vitamin_mutagen, 200 );
        camp_faction->add_to_food_supply( added_food );
        REQUIRE( camp_faction->food_supply().kcal() == 100 );
        REQUIRE( camp_faction->food_supply().get_vitamin( vitamin_mutant_toxin ) == 100 );
        REQUIRE( camp_faction->food_supply().get_vitamin( vitamin_mutagen ) == 200 );
        // Now withdraw 15% of the total calories, this should also draw out 15% of the stored vitamins.
        test_camp->camp_food_supply( -15 );
        CHECK( camp_faction->food_supply().kcal() == 85 );
        CHECK( camp_faction->food_supply().get_vitamin( vitamin_mutant_toxin ) == 85 );
        CHECK( camp_faction->food_supply().get_vitamin( vitamin_mutagen ) == 170 );
    }

    WHEN( "a larder with perishable food passes the expiry date" ) {
        restore_on_out_of_scope restore_calendar_turn( calendar::turn );
        camp_faction->empty_food_supply();
        // non-perishable food
        std::map<time_point, nutrients> added_food;
        added_food[calendar::turn_zero].calories = 100000;
        added_food[calendar::turn_zero].set_vitamin( vitamin_mutant_toxin, 100 );
        added_food[calendar::turn_zero].set_vitamin( vitamin_mutagen, 200 );

        camp_faction->add_to_food_supply( added_food );
        REQUIRE( camp_faction->food_supply().kcal() == 100 );
        REQUIRE( camp_faction->food_supply().get_vitamin( vitamin_mutant_toxin ) == 100 );
        REQUIRE( camp_faction->food_supply().get_vitamin( vitamin_mutagen ) == 200 );

        // remove non-perishable from added
        added_food.erase( added_food.begin() );
        // perishable food
        added_food[calendar::turn + 7_days].calories = 150000;
        added_food[calendar::turn + 7_days].set_vitamin( vitamin_mutant_toxin, 200 );
        added_food[calendar::turn + 7_days].set_vitamin( vitamin_mutagen, 100 );

        camp_faction->add_to_food_supply( added_food );
        REQUIRE( camp_faction->food_supply().kcal() == 250 );
        REQUIRE( camp_faction->food_supply().get_vitamin( vitamin_mutant_toxin ) == 300 );
        REQUIRE( camp_faction->food_supply().get_vitamin( vitamin_mutagen ) == 300 );

        // advance time
        calendar::turn += 14_days;

        CHECK( camp_faction->food_supply().kcal() == 100 );
        CHECK( camp_faction->food_supply().get_vitamin( vitamin_mutant_toxin ) == 100 );
        CHECK( camp_faction->food_supply().get_vitamin( vitamin_mutagen ) == 200 );
    }

    WHEN( "an item that expires is added to larder" ) {
        restore_on_out_of_scope restore_calendar_turn( calendar::turn );
        camp_faction->empty_food_supply();
        item test_100_kcal( itype_test_100_kcal );
        tripoint_bub_ms zone_local = m.get_bub( zone_loc );
        m.i_clear( zone_local );
        m.add_item_or_charges( zone_local, test_100_kcal );
        test_camp->distribute_food();
        REQUIRE( camp_faction->food_supply().kcal() == 100 );
        REQUIRE( test_100_kcal.type->comestible != nullptr );
        REQUIRE( test_100_kcal.type->comestible->spoils == 360_days );

        calendar::turn += 365_days;

        CHECK( camp_faction->food_supply().kcal() == 0 );
    }
}
// TODO: Tests for: Check calorie display at various activity levels, camp crafting works as expected (consumes inputs, returns outputs+byproducts, costs calories)
