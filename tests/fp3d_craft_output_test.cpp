#if defined(_WIN32) && defined(TILES) && defined(ENABLE_FP3D)

#include <algorithm>
#include <chrono>
#include <sstream>

#include "activity_actor_definitions.h"
#include "avatar.h"
#include "cata_catch.h"
#include "cata_scope_helpers.h"
#include "creature_tracker.h"
#include "effect_on_condition.h"
#include "fp3d_crafting.h"
#include "fp3d_inventory.h"
#include "game.h"
#include "item.h"
#include "item_components.h"
#include "item_location.h"
#include "json.h"
#include "json_loader.h"
#include "map.h"
#include "map_helpers.h"
#include "map_selector.h"
#include "math_parser_diag_value.h"
#include "options_helpers.h"
#include "player_helpers.h"
#include "pocket_type.h"
#include "realtime_craft_output.h"
#include "realtime_player_simulation.h"
#include "recipe.h"
#include "scent_map.h"
#include "skill.h"
#include "timed_event.h"
#include "veh_type.h"
#include "vehicle.h"
#include "weather.h"
#include "weather_type.h"

namespace
{
int stored_water( const item &container )
{
    int charges = 0;
    for( const item *liquid : container.all_items_top( pocket_type::CONTAINER ) ) {
        if( liquid->typeId() == itype_id( "water_clean" ) ) {
            charges += liquid->charges;
        }
    }
    return charges;
}
} // namespace

TEST_CASE( "live_liquid_craft_waits_for_capacity_and_resumes_after_reload",
           "[craft_output][realtime_native][crafting]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms start( 65, 65, 0 );
    const auto bench = start + point::east;
    here.furn_set( bench, furn_str_id( "f_workbench" ) );
    you.setpos( here, start );
    you.set_skill_level( skill_id( "cooking" ), 10 );
    const recipe_id water( "water_clean" );
    REQUIRE( water->supports_realtime_crafting() );
    you.learn_recipe( &*water );
    item batch( &*water, 3, item_components(), {} );
    batch.set_owner( you );
    batch.set_tools_to_continue( true );
    batch.set_next_failure_point( you );
    batch.item_counter = 9999999;
    item_location project( map_cursor( bench ), &here.add_item( bench, batch ) );
    REQUIRE( project );
    const itype_id bottle( "bottle_plastic" );
    item &first = here.add_item( start, item( bottle ) );
    REQUIRE( first.get_remaining_capacity_for_liquid( item( itype_id( "water_clean" ),
             calendar::turn, 3 ) ) == 2 );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    REQUIRE( fp3d_crafting::resume( you, project ) );
    authority.step( 50ms, {} );
    REQUIRE_FALSE( you.activity );
    REQUIRE( project );
    CHECK( project->item_counter == 10000000 );
    CHECK( stored_water( first ) == 0 );
    REQUIRE( here.i_at( bench ).size() == 1 );
    std::ostringstream saved;
    {
        JsonOut out( saved );
        project->serialize( out );
    }
    project.remove_item();
    item restored;
    restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
    REQUIRE( restored.item_counter == 10000000 );
    item_location resumed( map_cursor( bench ), &here.add_item( bench, restored ) );
    REQUIRE( resumed );
    REQUIRE( fp3d_crafting::resume( you, resumed ) );
    authority.step( 50ms, {} );
    REQUIRE_FALSE( you.activity );
    REQUIRE( resumed );
    REQUIRE( stored_water( first ) == 0 );
    item &second = here.add_item( start, item( bottle ) );
    REQUIRE( fp3d_crafting::resume( you, resumed ) );
    authority.step( 50ms, {} );
    CHECK_FALSE( you.activity );
    CHECK_FALSE( resumed );
    CHECK( here.i_at( bench ).empty() );
    CHECK( stored_water( first ) + stored_water( second ) == 3 );
    authority.step( 50ms, {} );
    CHECK( stored_water( first ) + stored_water( second ) == 3 );
}

TEST_CASE( "finished_craft_uses_only_the_chosen_live_vehicle_tank",
           "[craft_output][craft_tank][realtime_native][crafting]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms start( 65, 65, 0 );
    const auto bench = start + point::east;
    here.furn_set( bench, furn_str_id( "f_workbench" ) );
    you.setpos( here, start );
    you.set_skill_level( skill_id( "cooking" ), 10 );
    const recipe_id water( "water_clean" );
    const itype_id clean( "water_clean" );
    you.learn_recipe( &*water );
    item batch( &*water, 3, item_components(), {} );
    batch.set_owner( you );
    batch.set_tools_to_continue( true );
    batch.set_next_failure_point( you );
    batch.item_counter = 9999999;
    item_location project( map_cursor( bench ), &here.add_item( bench, batch ) );
    vehicle *car = here.add_vehicle( vproto_id( "none" ), start + point::north, 270_degrees, 0, 0, false );
    REQUIRE( car );
    REQUIRE( car->install_part( here, point_rel_ms::zero, vpart_id( "frame" ) ) == 0 );
    const int index = car->install_part( here, point_rel_ms::zero, vpart_id( "tank_test" ) );
    REQUIRE( index > 0 );
    here.add_vehicle_to_cache( car );
    auto &tank = car->part( index );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    REQUIRE( project );
    REQUIRE( craft_tank_choices( you, *project ).empty() );
    REQUIRE( fp3d_crafting::resume( you, project ) );
    authority.step( 50ms, {} );
    REQUIRE_FALSE( you.activity );
    REQUIRE( project );
    REQUIRE( project->item_counter == 10000000 );
    REQUIRE( tank.ammo_remaining() == 0 );
    const auto choices = craft_tank_choices( you, *project );
    REQUIRE( choices.size() == 1 );
    const auto key = choices.front().key;
    SECTION( "split across two tanks by identity and charge count" ) {
        const auto second = start + point::west;
        vehicle *other = here.add_vehicle( vproto_id( "none" ), second, 270_degrees, 0, 0, false );
        REQUIRE( other );
        REQUIRE( other->install_part( here, point_rel_ms::zero, vpart_id( "frame" ) ) == 0 );
        const int other_index = other->install_part( here, point_rel_ms::zero, vpart_id( "tank_test" ) );
        REQUIRE( other_index > 0 );
        here.add_vehicle_to_cache( other );
        authority.step( 50ms, {} );
        here.build_map_cache( 0, true );
        here.update_visibility_cache( 0 );
        auto &second_tank = other->part( other_index );
        auto split = craft_tank_choices( you, *project );
        REQUIRE( split.size() == 2 );
        if( split.front().key != key ) {
            std::reverse( split.begin(), split.end() );
        }
        REQUIRE( split[0].key == key );
        REQUIRE( split[0].limit( split ) == 3 );
        CHECK( craft_tank_request( split ).empty() );
        split[0].quantity = 1;
        REQUIRE( split[1].limit( split ) == 2 );
        split[1].quantity = 2;
        std::reverse( split.begin(), split.end() );
        const std::string request = craft_tank_request( split );
        REQUIRE_FALSE( request.empty() );
        REQUIRE( valid_craft_tank_request( you, *project, request ) );
        SECTION( "reject duplicates, impossible totals and malformed save data" ) {
            split[1].quantity = 2;
            CHECK( craft_tank_request( split ).empty() );
            const std::string prefix = std::string( craft_tank_prefix ) + "v2/";
            const std::string first = "[\"" + key + "\",";
            const std::string more = "[\"" + split[0].key + "\",";
            for( const std::string &rows : std::vector<std::string>{
                     "[]", "null", "[false]", "[" + first + "0]]", "[" + first + "-1]]",
                     "[" + first + "1.5]]", "[" + first + "4294967297]]",
                     "[" + first + "1]," + first + "2]]", "[" + first + "2]," + more + "2]]"
                 } ) {
                CAPTURE( rows );
                REQUIRE_FALSE( fp3d_crafting::resume( you, project, prefix + rows ) );
                REQUIRE_FALSE( you.activity );
            }
            CHECK( tank.ammo_remaining() == 0 );
            CHECK( second_tank.ammo_remaining() == 0 );
        }
        SECTION( "late replacement cannot divert any portion to a jug" ) {
            REQUIRE( fp3d_crafting::resume( you, project, request ) );
            item &jug = here.add_item( start, item( itype_id( "jug_plastic" ) ) );
            second_tank.realtime_part_id = ++other->realtime_last_part;
            authority.step( 50ms, {} );
            CHECK_FALSE( you.activity );
            REQUIRE( project );
            CHECK( project->item_counter == 10000000 );
            CHECK( tank.ammo_remaining() == 0 );
            CHECK( second_tank.ammo_remaining() == 0 );
            CHECK( jug.empty() );
        }
        SECTION( "unassigned remainder needs its own storage" ) {
            split[0].quantity = 1;
            const auto partial = craft_tank_request( split );
            REQUIRE( fp3d_crafting::resume( you, project, partial ) );
            authority.step( 50ms, {} );
            REQUIRE( project );
            CHECK( tank.ammo_remaining() == 0 );
            CHECK( second_tank.ammo_remaining() == 0 );
            item &bottle = here.add_item( start, item( itype_id( "bottle_plastic" ) ) );
            REQUIRE( fp3d_crafting::resume( you, project, partial ) );
            authority.step( 50ms, {} );
            CHECK_FALSE( project );
            CHECK( stored_water( bottle ) == 1 );
            CHECK( tank.ammo_remaining() == 1 );
            CHECK( second_tank.ammo_remaining() == 1 );
        }
        SECTION( "identical portions share quantities and different liquids cannot share a tank" ) {
            const item pure( clean, calendar::turn, 1 );
            const item raw( itype_id( "water" ), calendar::turn, 1 );
            remember_craft_output( *project, { pure, raw, pure }, {} );
            auto mixed = craft_tank_choices( you, *project );
            REQUIRE( mixed.size() == 4 );
            for( auto &option : mixed ) {
                if( option.key == key ) {
                    REQUIRE( option.limit( mixed ) == 2 );
                    option.quantity = 2;
                }
            }
            for( auto &option : mixed ) {
                if( option.liquid != "water" ) {
                    continue;
                }
                if( option.tank == choices.front().tank ) {
                    CHECK( option.limit( mixed ) == 0 );
                } else {
                    REQUIRE( option.limit( mixed ) == 1 );
                    option.quantity = 1;
                }
            }
            const auto measured = craft_tank_request( mixed );
            REQUIRE_FALSE( measured.empty() );
            REQUIRE( store_craft_liquids( you, { &pure, &raw, &pure }, measured ) );
            CHECK( tank.ammo_current() == clean );
            CHECK( tank.ammo_remaining() == 2 );
            CHECK( second_tank.ammo_current() == raw.typeId() );
            CHECK( second_tank.ammo_remaining() == 1 );
        }
        SECTION( "the original quantities survive a save and a different display order" ) {
            REQUIRE( fp3d_crafting::resume( you, project, request ) );
            std::ostringstream saved;
            JsonOut json( saved );
            you.activity.serialize( json );
            player_activity restored;
            restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
            REQUIRE( restored.name == request );
            you.activity = std::move( restored );
            authority.step( 50ms, {} );
            REQUIRE_FALSE( you.activity );
            CHECK_FALSE( project );
            CHECK( tank.ammo_remaining() == 1 );
            CHECK( second_tank.ammo_remaining() == 2 );
        }
    }
    SECTION( "a nearly full tank and a bottle split the result without replacing the old stack" ) {
        const int full = tank.item_capacity( clean );
        REQUIRE( full > 3 );
        REQUIRE( tank.ammo_set( clean, full - 1 ) == full - 1 );
        item_location base = car->part_base( index );
        item_location stack( base, &base->only_item() );
        stack->realtime_item_id = 9002;
        const auto options = craft_tank_choices( you, *project );
        REQUIRE( options.size() == 1 );
        REQUIRE( fp3d_crafting::resume( you, project, options.front().key ) );
        authority.step( 50ms, {} );
        REQUIRE( project );
        REQUIRE( stack );
        CHECK( stack->charges == full - 1 );
        item &bottle = here.add_item( start, item( itype_id( "bottle_plastic" ) ) );
        REQUIRE( fp3d_crafting::resume( you, project, options.front().key ) );
        authority.step( 50ms, {} );
        CHECK_FALSE( project );
        REQUIRE( stack );
        CHECK( stack->charges == full );
        CHECK( stack->realtime_item_id == 9002 );
        CHECK( stored_water( bottle ) == 2 );
    }
    SECTION( "moving out of reach, incompatible contents and leaking tanks" ) {
        you.setpos( here, start + point::south );
        CHECK( craft_tank_choices( you, *project ).empty() );
        you.setpos( here, start );
        REQUIRE( tank.ammo_set( itype_id( "water" ), 1 ) == 1 );
        CHECK( craft_tank_choices( you, *project ).empty() );
        tank.ammo_unset();
        car->set_hp( tank, tank.info().durability / 3, false );
        REQUIRE( tank.is_leaking() );
        CHECK( craft_tank_choices( you, *project ).empty() );
    }
    SECTION( "switching tanks or changing contents invalidates the menu" ) {
        REQUIRE( tank.ammo_set( clean, 1 ) == 1 );
        CHECK_FALSE( fp3d_crafting::resume( you, project, key ) );
        const auto updated = craft_tank_choices( you, *project );
        REQUIRE( updated.size() == 1 );
        tank.realtime_part_id = ++car->realtime_last_part;
        CHECK_FALSE( fp3d_crafting::resume( you, project, updated.front().key ) );
        CHECK_FALSE( you.activity );
        CHECK( tank.ammo_remaining() == 1 );
    }
    SECTION( "a passing vehicle and a locked vehicle are not storage" ) {
        car->velocity = 400;
        CHECK( craft_tank_choices( you, *project ).empty() );
        car->velocity = 0;
        car->is_locked = true;
        CHECK( craft_tank_choices( you, *project ).empty() );
    }
    SECTION( "only a passenger can collect into a moving vehicle" ) {
        const auto site = start + point::north;
        REQUIRE( car->install_part( here, point_rel_ms::zero, vpart_id( "seat" ) ) >= 0 );
        here.rebuild_vehicle_level_caches();
        here.board_vehicle( site, &you );
        REQUIRE( you.in_vehicle );
        on_out_of_scope leave( [&] {
            you.controlling_vehicle = false;
            car->velocity = 0;
            here.unboard_passenger( you, site );
        } );
        car->velocity = 400;
        const auto aboard = craft_tank_choices( you, *project );
        REQUIRE( aboard.size() == 1 );
        const item pure( clean, calendar::turn, 3 );
        you.controlling_vehicle = true;
        CHECK_FALSE( store_craft_liquids( you, { &pure }, aboard.front().key ) );
        you.controlling_vehicle = false;
        CHECK( store_craft_liquids( you, { &pure }, aboard.front().key ) );
        CHECK( car->part( index ).ammo_remaining() == 3 );
    }
    SECTION( "the tank becomes unavailable after selecting it" ) {
        REQUIRE( fp3d_crafting::resume( you, project, key ) );
        car->is_locked = true;
        item &bottle = here.add_item( start, item( itype_id( "jug_plastic" ) ) );
        authority.step( 50ms, {} );
        REQUIRE_FALSE( you.activity );
        REQUIRE( project );
        CHECK( tank.ammo_remaining() == 0 );
        CHECK( bottle.empty() );
        car->is_locked = false;
        REQUIRE( fp3d_crafting::resume( you, project ) );
        authority.step( 50ms, {} );
        CHECK_FALSE( project );
        CHECK( stored_water( bottle ) == 3 );
        CHECK( tank.ammo_remaining() == 0 );
    }
    SECTION( "a missing byproduct container rolls back the tank too" ) {
        const item pure( clean, calendar::turn, 3 );
        const item raw( itype_id( "water" ), calendar::turn, 1 );
        REQUIRE_FALSE( store_craft_liquids( you, { &pure, &raw }, key ) );
        CHECK( tank.ammo_remaining() == 0 );
        item &bottle = here.add_item( start, item( itype_id( "bottle_plastic" ) ) );
        REQUIRE( store_craft_liquids( you, { &pure, &raw }, key ) );
        CHECK( tank.ammo_remaining() == 3 );
        REQUIRE_FALSE( bottle.empty() );
        CHECK( bottle.only_item().typeId() == raw.typeId() );
    }
    SECTION( "an explicit choice survives activity serialization and delivers once" ) {
        REQUIRE( fp3d_crafting::resume( you, project, key ) );
        std::ostringstream saved;
        JsonOut json( saved );
        you.activity.serialize( json );
        player_activity restored;
        restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
        REQUIRE( restored.name == key );
        you.activity = std::move( restored );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK_FALSE( project );
        CHECK( tank.ammo_current() == clean );
        CHECK( tank.ammo_remaining() == 3 );
        authority.step( 50ms, {} );
        CHECK( tank.ammo_remaining() == 3 );
    }
}

TEST_CASE( "live_liquid_output_reserves_primary_and_byproduct_together",
           "[craft_output][realtime_native][crafting]" )
{
    using namespace realtime;
    clear_avatar();
    clear_map();
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    map &here = get_map();
    avatar &you = get_avatar();
    const auto pos = you.pos_bub( here );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    item clean( itype_id( "water_clean" ), calendar::turn, 1 );
    item raw( itype_id( "water" ), calendar::turn, 1 );
    const itype_id bottle( "bottle_plastic" );
    REQUIRE( you.wear_item( item( itype_id( "backpack" ) ), false ) );
    item_location carried = you.i_add( item( bottle ) );
    REQUIRE( carried );
    REQUIRE( carried.has_parent() );
    REQUIRE( carried->put_in( clean, pocket_type::CONTAINER ).success() );
    item_location old_stack( carried, carried->all_items_top( pocket_type::CONTAINER ).front() );
    old_stack->realtime_item_id = 9001;
    REQUIRE_FALSE( store_craft_liquids( you, { &clean, &raw } ) );
    REQUIRE( old_stack );
    CHECK( old_stack->charges == 1 );
    CHECK( stored_water( *carried ) == 1 );
    item &distant = here.add_item( pos + point( 3, 0 ), item( bottle ) );
    REQUIRE_FALSE( store_craft_liquids( you, { &clean, &raw } ) );
    CHECK( distant.empty() );
    item &nearby = here.add_item( pos, item( bottle ) );
    REQUIRE( store_craft_liquids( you, { &clean, &raw } ) );
    CHECK( stored_water( *carried ) == 2 );
    REQUIRE( old_stack );
    CHECK( old_stack->charges == 2 );
    CHECK( old_stack->realtime_item_id == 9001 );
    const auto contents = nearby.all_items_top( pocket_type::CONTAINER );
    REQUIRE( contents.size() == 1 );
    CHECK( contents.front()->typeId() == raw.typeId() );
    CHECK( contents.front()->charges == 1 );
}

TEST_CASE( "live_mixed_craft_leaves_the_large_bottle_for_the_larger_portion",
           "[craft_output][realtime_native][crafting]" )
{
    using namespace realtime;
    clear_avatar();
    clear_map();
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    map &here = get_map();
    avatar &you = get_avatar();
    const auto pos = you.pos_bub( here );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    item &large = here.add_item( pos, item( itype_id( "bottle_plastic" ) ) );
    item &small = here.add_item( pos + point::east, item( itype_id( "bottle_plastic_small" ) ) );
    item clean( itype_id( "water_clean" ), calendar::turn, 1 );
    item raw( itype_id( "water" ), calendar::turn, 2 );
    REQUIRE( store_craft_liquids( you, { &clean, &raw } ) );
    CHECK( stored_water( small ) == 1 );
    const auto contents = large.all_items_top( pocket_type::CONTAINER );
    REQUIRE( contents.size() == 1 );
    CHECK( contents.front()->typeId() == raw.typeId() );
    CHECK( contents.front()->charges == 2 );
}

TEST_CASE( "live_water_recipe_reuses_emptied_bottle_and_pays_once",
           "[craft_output][realtime_native][crafting]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms start( 65, 65, 0 );
    const auto site = start + point::east;
    you.setpos( here, start );
    here.furn_set( site, furn_str_id( "f_workbench" ) );
    you.set_skill_level( skill_id( "cooking" ), 10 );
    const recipe_id water( "water_clean" );
    you.learn_recipe( &*water );
    item bottle( itype_id( "bottle_plastic" ) );
    REQUIRE( bottle.put_in( item( itype_id( "water" ), calendar::turn, 2 ),
                            pocket_type::CONTAINER ).success() );
    item &source = here.add_item( start, bottle );
    item &stove = here.add_item( start, tool_with_ammo( itype_id( "popcan_stove" ), 500 ) );
    item &pot = here.add_item( start, item( itype_id( "pot" ) ) );
    const int initial = stove.ammo_remaining();
    REQUIRE( initial > 0 );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    std::string error;
    const bool started = fp3d_crafting::start( you, water, 2, error, site );
    CAPTURE( error );
    REQUIRE( started );
    REQUIRE( source.empty_container() );
    REQUIRE( you.activity.targets.size() == 1 );
    auto project = you.activity.targets.front();
    REQUIRE( project );
    for( int i = 0; i < 600 && you.activity; ++i ) {
        authority.step( 50ms, {} );
    }
    REQUIRE_FALSE( you.activity );
    REQUIRE_FALSE( project );
    CHECK( stored_water( source ) == 2 );
    CHECK( stored_water( pot ) == 0 );
    const int paid = stove.ammo_remaining();
    CHECK( initial - paid == 40 ); // Two units of water_boiling_heat at 20 each.
    authority.step( 50ms, {} );
    CHECK( stove.ammo_remaining() == paid );
    CHECK( stored_water( source ) == 2 );
}

TEST_CASE( "live_group_roll_survives_storage_retries_and_reload",
           "[craft_roll][realtime_native][crafting]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms start( 65, 65, 0 );
    const auto bench = start + point::east;
    here.furn_set( bench, furn_str_id( "f_workbench" ) );
    you.setpos( here, start );
    you.set_skill_level( skill_id( "cooking" ), 10 );
    const recipe_id test( "water_clean_realtime_group_test" );
    REQUIRE( test.is_valid() );
    REQUIRE( test->supports_realtime_crafting() );
    you.learn_recipe( &*test );
    item batch( &*test, 2, item_components(), {} );
    batch.set_owner( you );
    batch.set_tools_to_continue( true );
    batch.set_next_failure_point( you );
    batch.item_counter = 9999999;
    item_location project( map_cursor( bench ), &here.add_item( bench, batch ) );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    const auto attempt = [&]( item_location loc ) {
        REQUIRE( fp3d_crafting::resume( you, loc ) );
        authority.step( 50ms, {} );
        REQUIRE_FALSE( you.activity );
    };
    attempt( project );
    REQUIRE( project );
    REQUIRE( here.i_at( bench ).size() == 1 );
    std::vector<item> results;
    std::vector<item> extras;
    REQUIRE( load_craft_output( *project, results, extras ) == craft_roll::restored );
    REQUIRE( results.size() == 1 );
    CHECK( results.front().charges == 2 );
    REQUIRE( extras.size() == 1 );
    const int expected = extras.front().charges;
    CHECK( expected >= 4 );
    CHECK( expected <= 10 );
    CHECK( expected % 2 == 0 );
    // Equal counts can occur by chance. Mark this particular roll.
    extras.front().set_var( "roll_marker", "first" );
    remember_craft_output( *project, results, extras );
    std::ostringstream saved;
    {
        JsonOut out( saved );
        project->serialize( out );
    }
    project.remove_item();
    item restored;
    restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
    item_location resumed( map_cursor( bench ), &here.add_item( bench, restored ) );
    REQUIRE( resumed );
    const std::string record = resumed->get_var( "realtime_craft_output" );
    REQUIRE_FALSE( record.empty() );
    for( int i = 0; i < 2; ++i ) {
        attempt( resumed );
        REQUIRE( resumed );
        REQUIRE( here.i_at( bench ).size() == 1 );
        CHECK( resumed->get_var( "realtime_craft_output" ) == record );
    }
    item &bottle = here.add_item( start, item( itype_id( "bottle_plastic" ) ) );
    SECTION( "a damaged record does not regenerate output" ) {
        resumed->set_var( "realtime_craft_output", "[1]" );
        attempt( resumed );
        REQUIRE( resumed );
        CHECK( resumed->get_var( "realtime_craft_output" ) == "[1]" );
        CHECK( stored_water( bottle ) == 0 );
        CHECK( here.i_at( bench ).size() == 1 );
    }
    SECTION( "a mismatched record cannot replace the paid project with a fresh roll" ) {
        item wrong_batch( &*test, 3, item_components(), {} );
        remember_craft_output( wrong_batch, results, extras );
        resumed->set_var( "realtime_craft_output", wrong_batch.get_var( "realtime_craft_output" ) );
        attempt( resumed );
        REQUIRE( resumed );
        CHECK( resumed->item_counter == 10000000 );
        CHECK( stored_water( bottle ) == 0 );
        CHECK( here.i_at( bench ).size() == 1 );
    }
    SECTION( "the empty group is a valid saved roll" ) {
        remember_craft_output( *resumed, results, {} );
        attempt( resumed );
        CHECK_FALSE( resumed );
        CHECK( stored_water( bottle ) == 2 );
        CHECK( here.i_at( bench ).empty() );
    }
    SECTION( "only the saved items are delivered and only once" ) {
        attempt( resumed );
        CHECK_FALSE( resumed );
        authority.step( 50ms, {} );
        CHECK( stored_water( bottle ) == 2 );
        auto stack = here.i_at( bench );
        REQUIRE( stack.size() == 1 );
        const item &delivered = *stack.begin();
        CHECK( delivered.typeId() == itype_id( "test_cracklins" ) );
        CHECK( delivered.charges == expected );
        CHECK( delivered.get_var( "roll_marker" ) == "first" );
    }
}

TEST_CASE( "live_practice_accepts_native_completion_branches_and_rejects_prompts",
           "[craft_event][realtime_native][crafting]" )
{
    for( const char *name : { "prac_knitting", "prac_unmute_bird", "prac_unmute_ceph",
                              "prac_unmute_gastropod", "prac_unmute_insect", "prac_unmute_slime" } ) {
        CAPTURE( name );
        const recipe_id rec( name );
        REQUIRE( rec.is_valid() );
        REQUIRE( rec->is_practice() );
        REQUIRE_FALSE( rec->result_eocs.empty() );
        CHECK( rec->supports_realtime_crafting() );
    }
    const auto compatible = []( const std::string &json ) {
        effect_on_condition eoc;
        eoc.load( json_loader::from_string( json ).get_object(), "TEST_DATA" );
        return eoc.realtime_craft_compatible;
    };
    CHECK( compatible( R"({"id":"TEST_NOTICE","effect":[{"u_message":"Done."}]})" ) );
    CHECK_FALSE( compatible( R"({"id":"EOC_KNITTING_MORALE",
        "effect":[{"u_message":"Done.","popup":true}]})" ) );
    CHECK_FALSE( compatible( R"({"id":"TEST_FALSE_PROMPT","effect":[{"u_message":"Done."}],
        "false_effect":[{"u_message":"Wait.","popup_w_interrupt_query":true}]})" ) );
    CHECK_FALSE( compatible( R"({"id":"TEST_NESTED","effect":[{"run_eocs":["EOC_KNITTING_MORALE"]}]})" ) );
    CHECK_FALSE( compatible( R"({"id":"TEST_GLOBAL","global":true,"effect":[{"u_message":"Done."}]})" ) );
}

TEST_CASE( "live_practice_completes_native_events_only_after_finishing_work",
           "[craft_event][realtime_native][crafting]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms start( 65, 65, 0 );
    const auto bench = start + point::east;
    here.furn_set( bench, furn_str_id( "f_workbench" ) );
    you.setpos( here, start );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    const auto begin = [&]( const recipe_id &id, int count ) {
        you.learn_recipe( &*id );
        std::string error;
        const bool started = fp3d_crafting::start( you, id, count, error, bench );
        CAPTURE( error );
        REQUIRE( started );
        REQUIRE( you.activity.targets.size() == 1 );
        item_location target = you.activity.targets.front();
        REQUIRE( target );
        REQUIRE( target->is_craft() );
        REQUIRE( target->get_making_batch_size() == count );
        return target;
    };
    const auto finish = [&]( item_location target ) {
        target->item_counter = 9999999;
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK_FALSE( target );
        CHECK( here.i_at( bench ).empty() );
    };
    const recipe_id bird( "prac_unmute_bird" );
    const std::string key = "progress_unmute_bird";
    SECTION( "the counter survives interruption and is paid once per completed repetition" ) {
        you.set_value( key, 1 );
        item_location project = begin( bird, 2 );
        authority.step( 50ms, {} );
        REQUIRE( project );
        CHECK( project->item_counter > 0 );
        you.cancel_activity();
        REQUIRE( project );
        CHECK( you.get_value( key ) == 1 );
        std::ostringstream saved;
        {
            JsonOut out( saved );
            project->serialize( out );
        }
        project.remove_item();
        item restored;
        restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
        item_location resumed( map_cursor( bench ), &here.add_item( bench, restored ) );
        REQUIRE( fp3d_crafting::resume( you, resumed ) );
        CHECK( you.get_value( key ) == 1 );
        finish( resumed );
        CHECK( you.get_value( key ) == 3 );
        authority.step( 50ms, {} );
        CHECK( you.get_value( key ) == 3 );
    }
    SECTION( "repeat from the workbench stops when speech practice forgets the recipe" ) {
        struct practice_case {
            const char *name;
            const char *trait;
            int threshold;
        };
        const practice_case cases[] = {
            { "bird", "MUTE_BIRD", 7 }, { "ceph", "MUTE_CEPH", 7 },
            { "gastropod", "MUTE_GASTROPOD", 10 }, { "insect", "MUTE_INSECT", 7 },
            { "slime", "MUTE_SLIME", 15 }
        };
        const auto &example = cases[GENERATE( 0, 1, 2, 3, 4 )];
        CAPTURE( example.name );
        const trait_id mute( example.trait );
        const recipe_id practice( std::string( "prac_unmute_" ) + example.name );
        const std::string progress = std::string( "progress_unmute_" ) + example.name;
        you.set_mutation( mute );
        you.set_value( progress, example.threshold - 1 );
        you.learn_recipe( &*practice );
        fp3d_inventory::operation request;
        request.kind = fp3d_inventory::operation_kind::craft;
        request.crafting_recipe = practice;
        request.crafting_position = here.get_abs( bench );
        request.repeat_crafting = true;
        REQUIRE( fp3d_inventory::execute( request, you, here ) );
        REQUIRE( you.activity.targets.size() == 1 );
        item_location first = you.activity.targets.front();
        REQUIRE( first );
        first->item_counter = 9999999;
        authority.step( 50ms, {} );
        REQUIRE_FALSE( first );
        CHECK( you.get_value( progress ) == example.threshold );
        REQUIRE( you.has_trait( mute ) );
        REQUIRE( you.knows_recipe( &*practice ) );
        REQUIRE( you.activity.id() == activity_id( "ACT_CRAFT" ) );
        REQUIRE( you.activity.targets.size() == 1 );
        item_location next = you.activity.targets.front();
        REQUIRE( next );
        CHECK( next.pos_bub( here ) == bench );
        CHECK( next->get_making().ident() == practice );
        finish( next );
        CHECK_FALSE( you.has_trait( mute ) );
        CHECK( you.has_trait( trait_id( mute.str() + "_OK" ) ) );
        CHECK_FALSE( you.knows_recipe( &*practice ) );
        CHECK( authority.checkpoint().craft_elapsed_ms == 0 );
    }
    SECTION( "the regular craft command runs a single batch even if it could repeat" ) {
        you.learn_recipe( &*bird );
        you.set_value( key, 0 );
        fp3d_inventory::operation request;
        request.kind = fp3d_inventory::operation_kind::craft;
        request.crafting_recipe = bird;
        request.crafting_batch = 2;
        REQUIRE( fp3d_inventory::execute( request, you, here ) );
        REQUIRE( you.activity.targets.size() == 1 );
        item_location project = you.activity.targets.front();
        REQUIRE( project );
        CHECK( project->get_making_batch_size() == 2 );
        finish( project );
        CHECK( you.get_value( key ) == 2 );
        CHECK( you.knows_recipe( &*bird ) );
    }
    SECTION( "knitting uses the native morale condition" ) {
        const int level = GENERATE( 0, 4 );
        you.set_skill_level( skill_id( "tailor" ), level );
        here.add_item( start, item( itype_id( "knitting_needles" ) ) );
        here.add_item( start, item( itype_id( "yarn" ), calendar::turn, 40 ) );
        const morale_type good( "morale_feeling_good" );
        const int before = you.has_morale( good );
        item_location project = begin( recipe_id( "prac_knitting" ), 1 );
        CHECK( you.has_morale( good ) == before );
        finish( project );
        CHECK( you.has_morale( good ) == before + ( level >= 3 ? 10 : 0 ) );
    }
}

#endif
