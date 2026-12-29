#include "fp3d_construction.h"
#include "fp3d_targeting.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include <chrono>
#include <sstream>
#include "avatar.h"
#include "fp3d_peer_inventory.h"
#include "fp3d_peer_view.h"
#include "recipe.h"
#include <utility>
#include "calendar.h"
#include "cata_catch.h"
#include "cata_scope_helpers.h"
#include "clzones.h"
#include "construction.h"
#include "creature_tracker.h"
#include "game.h"
#include "item.h"
#include "item_location.h"
#include "json.h"
#include "json_loader.h"
#include "map.h"
#include "map_helpers.h"
#include "map_scale_constants.h"
#include "options_helpers.h"
#include "player_activity.h"
#include "player_helpers.h"
#include "realtime_player_simulation.h"
#include "realtime_scheduler.h"
#include "realtime_vehicle.h"
#include "rng.h"
#include "scent_map.h"
#include "skill.h"
#include "submap.h"
#include "timed_event.h"
#include "units_utility.h"
#include "veh_type.h"
#include "vehicle.h"
#include "vpart_position.h"
#include "weather.h"
#include "weather_type.h"

namespace
{
void prepare_table_site()
{
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    you.set_skill_level( skill_id( "fabrication" ), 3 );
    const auto origin = you.pos_bub( here );
    here.ter_set( origin + tripoint_rel_ms::north, ter_str_id( "t_floor" ) );
    for( int n = 0; n < 4; ++n ) {
        here.add_item_or_charges( origin, item( itype_id( "2x4" ) ) );
    }
    here.add_item_or_charges( origin, item( itype_id( "wood_panel" ) ) );
    item nails( itype_id( "nail" ) );
    nails.charges = 8;
    here.add_item_or_charges( origin, nails );
    here.add_item_or_charges( origin, item( itype_id( "hammer" ) ) );
    here.add_item_or_charges( origin, item( itype_id( "saw" ) ) );
    you.invalidate_crafting_inventory();
    fp3d_snapshot::prepare_view( you, here );
}

template<typename Items>
int amount( const Items &items, const std::string &id )
{
    int result = 0;
    for( const item &entry : items ) {
        if( entry.typeId().str() == id ) {
            result += entry.count();
        }
    }
    return result;
}

partial_con round_trip_site( const partial_con &site )
{
    const tripoint_sm_ms local( 1, 2, 0 );
    submap source;
    source.set_furn( local.xy(), furn_str_id::NULL_ID() );
    source.partial_constructions.emplace( local, site );
    std::ostringstream saved;
    JsonOut out( saved );
    out.start_object();
    source.store( out );
    out.end_object();
    const JsonObject object = json_loader::from_string( saved.str() ).get_object();
    object.allow_omitted_members();
    submap restored;
    restored.load( object.get_member( "partial_constructions" ), "partial_constructions", 0 );
    return restored.partial_constructions.at( local );
}
} // namespace

TEST_CASE( "guest_burrowing_uses_the_wearers_digging_quality_for_both_pits",
           "[mp_guest_build][mp_burrow]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    map &here = get_map();
    avatar &host = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    host.setpos( here, origin + tripoint_rel_ms( 4, 0, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setpos( here, origin );
    const trait_id mutation( GENERATE( "BURROW", "BURROWLARGE" ) );
    guest.set_mutation( mutation );
    const bool deep = GENERATE( false, true );
    const auto north = origin + tripoint_rel_ms::north;
    here.ter_set( north, ter_str_id( deep ? "t_pit_shallow" : "t_dirt" ) );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation authority( *g, here, host, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    REQUIRE( authority.attach_guest( player_id{ 2 }, guest, 0 ) );
    inventory_session server;
    inventory_snapshot client;
    REQUIRE( client.read( server.handle( guest, here, "open" ) ) );
    REQUIRE( client.ready.count( mutation ) == 1 );
    const auto send = [&]() {
        server.next_request = {};
        return server.handle( guest, here, std::exchange( client.pending, {} ) );
    };
    client.build_request( -1 );
    REQUIRE( client.read_build( send() ) );
    const auto group = construction_str_id( deep ? "constr_pit" : "constr_pit_shallow" )->group;
    auto found = std::find_if( client.build_catalogue.begin(), client.build_catalogue.end(),
    [&]( const auto &entry ) { return entry.id == group; } );
    REQUIRE( found != client.build_catalogue.end() );
    const int project = static_cast<int>( found - client.build_catalogue.begin() );
    client.next_preview = {};
    client.build_request( project );
    REQUIRE( client.read_build( send() ) );
    auto site = std::find_if( server.build_sites.begin(), server.build_sites.end(),
    [&]( const auto &row ) { return row.position == here.get_abs( north ); } );
    REQUIRE( site != server.build_sites.end() );
    fp3d_construction::peer_decision choice;
    choice.confirmed = true;
    choice.choices.resize( site->keys.size(), 0 );
    client.build_request( project, static_cast<int>( site - server.build_sites.begin() ), choice );
    const bool lost = GENERATE( false, true );
    if( lost ) {
        guest.unset_mutation( mutation );
        host.set_mutation( mutation );
    }
    inventory_snapshot result;
    REQUIRE( result.read( send() ) );
    CHECK( ( guest.activity.id() == activity_id( "ACT_BUILD" ) ) == !lost );
    CHECK( static_cast<bool>( here.partial_con_at( north ) ) == !lost );
    CHECK_FALSE( host.activity );
    if( guest.activity ) {
        guest.cancel_activity();
    }
    if( lost ) {
        host.unset_mutation( mutation );
    }
}

TEST_CASE( "guest_construction_offers_revalidate_site_and_resume_without_repaying",
           "[fp3d][construction][direct_lobby][mp_guest_build]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    prepare_table_site();
    map &here = get_map();
    avatar &host = get_avatar();
    const auto origin = host.pos_bub( here );
    host.setpos( here, origin + tripoint_rel_ms( 3, 0, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setpos( here, origin );
    guest.set_skill_level( skill_id( "fabrication" ), 3 );
    const auto north = origin + tripoint_rel_ms::north;
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation authority( *g, here, host, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    REQUIRE( authority.attach_guest( player_id{ 2 }, guest, 0 ) );
    on_out_of_scope detach( [&] { authority.detach_guest( player_id{ 2 } ); } );
    inventory_session server;
    inventory_snapshot client;
    REQUIRE( client.read( server.handle( guest, here, "open" ) ) );
    const auto send = [&]() {
        server.next_request = {};
        return server.handle( guest, here, std::exchange( client.pending, {} ) );
    };
    client.build_request( -1 );
    REQUIRE( client.read_build( send() ) );
    const auto group = construction_str_id( "constr_table" )->group;
    const auto found = std::find_if( client.build_catalogue.begin(), client.build_catalogue.end(),
    [&]( const auto &p ) { return p.id == group; } );
    REQUIRE( found != client.build_catalogue.end() );
    const int project = static_cast<int>( found - client.build_catalogue.begin() );
    const auto offer = [&]() {
        client.next_preview = {};
        client.build_request( project );
        REQUIRE( client.read_build( send() ) );
        auto row = std::find_if( server.build_sites.begin(), server.build_sites.end(),
        [&]( const auto &site ) { return site.position == here.get_abs( north ); } );
        REQUIRE( row != server.build_sites.end() );
        return static_cast<int>( row - server.build_sites.begin() );
    };
    const auto receive_inventory = [&]( const std::string &response ) {
        // Each full inventory packet replaces the previous panel in the real client.
        client = inventory_snapshot{};
        return client.read( response );
    };
    const int site = offer();
    fp3d_construction::peer_decision choice;
    choice.choices.resize( client.build_sites[site].labels.size(), 0 );
    CHECK( amount( here.i_at( origin ), "nail" ) == 8 );
    client.build_request( project, site, choice );
    const std::string request = client.pending;
    SECTION( "a changed tile cannot be acted on with the old offer" ) {
        here.furn_set( north, furn_str_id( "f_table" ) );
        REQUIRE( receive_inventory( send() ) );
        CHECK_FALSE( guest.activity );
        CHECK_FALSE( here.partial_con_at( north ) );
        CHECK( amount( here.i_at( origin ), "nail" ) == 8 );
    }
    SECTION( "lost supplies cannot start work" ) {
        here.i_clear( origin );
        REQUIRE( receive_inventory( send() ) );
        CHECK_FALSE( guest.activity );
        CHECK_FALSE( here.partial_con_at( north ) );
    }
    SECTION( "a paid site resumes without new supplies" ) {
        REQUIRE( receive_inventory( send() ) );
        REQUIRE( guest.activity.id() == activity_id( "ACT_BUILD" ) );
        REQUIRE( here.partial_con_at( north ) );
        REQUIRE( amount( here.i_at( origin ), "nail" ) == 0 );
        guest.cancel_activity();
        server.next_request = {};
        REQUIRE( receive_inventory( server.handle( guest, here, request ) ) );
        CHECK_FALSE( guest.activity );
        client.next_preview = {};
        client.build_request( -1 );
        REQUIRE( client.read_build( send() ) );
        const int resume = offer();
        REQUIRE( client.build_sites[resume].progress >= 0 );
        client.build_request( project, resume );
        REQUIRE( receive_inventory( send() ) );
        CHECK( guest.activity.id() == activity_id( "ACT_BUILD" ) );
        CHECK( amount( here.partial_con_at( north )->components, "nail" ) == 8 );
    }
    CHECK_FALSE( host.activity );
}

TEST_CASE( "guest_construction_aggregates_alternative_materials_before_consuming",
           "[fp3d][construction][direct_lobby][mp_guest_build]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    map &here = get_map();
    avatar &host = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    const auto door = origin + tripoint_rel_ms::north;
    const auto supplies = origin + tripoint_rel_ms::east;
    host.setpos( here, origin + tripoint_rel_ms( 3, 0, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setpos( here, origin );
    guest.set_skill_level( skill_id( "fabrication" ), 3 );
    here.ter_set( door, ter_str_id( "t_door_o" ) );
    here.ter_set( supplies, ter_str_id( "t_floor" ) );
    for( int i = 0; i < 6; ++i ) {
        here.add_item_or_charges( supplies, item( itype_id( "2x4" ) ) );
    }
    for( const char *id : { "wood_panel", "hinge", "hammer", "saw" } ) {
        here.add_item_or_charges( supplies, item( itype_id( id ) ) );
    }
    item nails( itype_id( "nail" ) );
    nails.charges = 48;
    here.add_item_or_charges( supplies, nails );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation authority( *g, here, host, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    REQUIRE( authority.attach_guest( player_id{ 2 }, guest, 0 ) );
    on_out_of_scope detach( [&] { authority.detach_guest( player_id{ 2 } ); } );
    inventory_session server;
    inventory_snapshot client;
    REQUIRE( client.read( server.handle( guest, here, "open" ) ) );
    const auto send = [&]() {
        server.next_request = {};
        return server.handle( guest, here, std::exchange( client.pending, {} ) );
    };
    client.build_request( -1 );
    REQUIRE( client.read_build( send() ) );
    const auto group = construction_str_id( "constr_rdoor" )->group;
    const auto found = std::find_if( client.build_catalogue.begin(), client.build_catalogue.end(),
    [&]( const auto &row ) { return row.id == group; } );
    REQUIRE( found != client.build_catalogue.end() );
    const int project = static_cast<int>( found - client.build_catalogue.begin() );
    client.build_request( project );
    REQUIRE( client.read_build( send() ) );
    REQUIRE( server.build_sites.size() == 1 );
    const auto &offered = server.build_sites.front();
    CHECK( offered.position == here.get_abs( door ) );
    fp3d_construction::peer_decision choice;
    choice.choices.resize( offered.keys.size(), 0 );
    SECTION( "choosing boards twice is rejected without moving cargo or consuming anything" ) {
        int board_rows = 0;
        for( size_t i = 0; i < offered.keys.size(); ++i ) {
            const auto &keys = offered.keys[i];
            const auto plank = std::find( keys.begin(), keys.end(), "2x4:6" );
            if( plank != keys.end() ) {
                ++board_rows;
                choice.choices[i] = static_cast<int>( plank - keys.begin() );
            }
        }
        REQUIRE( board_rows == 2 );
        client.build_request( project, 0, choice );
        inventory_snapshot response;
        REQUIRE( response.read( send() ) );
        CHECK_FALSE( response.feedback.empty() );
        CHECK_FALSE( guest.activity );
        CHECK_FALSE( here.partial_con_at( door ) );
        CHECK( amount( here.i_at( supplies ), "2x4" ) == 6 );
        CHECK( amount( here.i_at( supplies ), "wood_panel" ) == 1 );
        CHECK( amount( here.i_at( supplies ), "nail" ) == 48 );
        CHECK( here.i_at( origin ).empty() );
        CHECK( guest.amount_of( itype_id( "2x4" ) ) == 0 );
    }
    SECTION( "the panel alternative starts without requiring a second stack of boards" ) {
        bool panel = false;
        for( size_t i = 0; i < offered.keys.size(); ++i ) {
            const auto &keys = offered.keys[i];
            const auto alternative = std::find( keys.begin(), keys.end(), "wood_panel:1" );
            if( alternative != keys.end() ) {
                panel = true;
                choice.choices[i] = static_cast<int>( alternative - keys.begin() );
            }
        }
        REQUIRE( panel );
        client.build_request( project, 0, choice );
        inventory_snapshot response;
        REQUIRE( response.read( send() ) );
        REQUIRE( guest.activity.id() == activity_id( "ACT_BUILD" ) );
        REQUIRE( here.partial_con_at( door ) );
        CHECK( amount( here.partial_con_at( door )->components, "2x4" ) == 6 );
        CHECK( amount( here.partial_con_at( door )->components, "wood_panel" ) == 1 );
    }
}

TEST_CASE( "guest_repeat_crafting_stops_on_cancel_or_exhausted_supplies",
           "[fp3d][crafting][direct_lobby][mp_guest_build]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    map &here = get_map();
    avatar &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 62, 60, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    const tripoint_bub_ms site( 63, 60, 0 );
    guest.setpos( here, site );
    const recipe_id id( "coin_wrapper" );
    guest.learn_recipe( &*id );
    guest.set_skill_level( skill_id( "fabrication" ), 10 );
    for( int i = 0; i < 2; ++i ) {
        here.add_item_or_charges( site, item( itype_id( "paper" ) ) );
    }
    here.build_map_cache( 0 );
    here.update_visibility_cache( 0 );
    native_player_simulation authority( *g, here, host, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( authority.attach_guest( remote, guest, 0 ) );
    on_out_of_scope detach( [&] { authority.detach_guest( remote ); } );
    authority.set_room_work_clock( true );
    inventory_session server;
    inventory_snapshot client;
    REQUIRE( client.read( server.handle( guest, here, "open" ) ) );
    server.next_request = {};
    client.recipe_request( id, 1, true, true );
    inventory_snapshot response;
    REQUIRE( response.read( server.handle( guest, here, client.pending ) ) );
    REQUIRE( guest.activity.id() == activity_id( "ACT_CRAFT" ) );
    REQUIRE( guest.activity.targets.size() == 1 );
    item_location first = guest.activity.targets.front();
    REQUIRE( first );
    for( int i = 0; i < 160 && first; ++i ) {
        authority.step( 50ms, {} );
    }
    REQUIRE_FALSE( first );
    REQUIRE( guest.activity.id() == activity_id( "ACT_CRAFT" ) );
    SECTION( "cancel the second batch" ) {
        peer_map controls;
        REQUIRE( controls.interact( guest, R"({"sequence":1,"cancel":"ACT_CRAFT"})" ) );
        authority.step( 50ms, {} );
        CHECK_FALSE( guest.activity );
        CHECK( guest.amount_of( id->result() ) + amount( here.i_at( site ), id->result().str() ) == 1 );
    }
    SECTION( "the second batch exhausts the paper" ) {
        for( int i = 0; i < 160 && guest.activity; ++i ) {
            authority.step( 50ms, {} );
        }
        CHECK_FALSE( guest.activity );
        CHECK( guest.amount_of( id->result() ) + amount( here.i_at( site ), id->result().str() ) == 2 );
    }
    CHECK_FALSE( host.activity );
}

TEST_CASE( "live_blueprint_walk_and_paid_work_follow_the_selected_project",
           "[fp3d][construction][realtime_native][zones]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    prepare_table_site();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto origin = you.pos_bub( here );
    const auto site = origin + tripoint_rel_ms( 3, 0, 0 );
    here.ter_set( site, ter_str_id( "t_floor" ) );
    here.add_item_or_charges( origin, item( itype_id( "wood_sheet" ) ) );
    here.build_map_cache( 0, true );
    you.invalidate_crafting_inventory();
    zone_manager &zones = zone_manager::get_manager();
    on_out_of_scope clear_zones( [&]() { zones.clear(); } );
    const auto select = [&]( const construction_str_id &id ) {
        zones.clear();
        zones.add( "Plan", zone_type_id( "CONSTRUCTION_BLUEPRINT" ), faction_id( "your_followers" ),
                   false, true, here.get_abs( site ), here.get_abs( site ),
                   make_shared_fast<blueprint_options>( id->post_terrain, id->group, id->id ) );
    };
    const construction_str_id table( "constr_table" );
    const construction_str_id frame( "constr_veh" );
    CHECK( realtime_blueprint_supported( table.obj(), nullptr ) );
    CHECK_FALSE( realtime_blueprint_supported( frame.obj(), nullptr ) );
    select( table );
    const activity_id parent( "ACT_MULTIPLE_CONSTRUCTION" );
    const activity_id build( "ACT_BUILD" );
    constexpr player_id player{ 1 };
    std::ostringstream saved;
    {
        native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                            get_timed_events(), get_scent(), player, 30 );
        you.assign_activity( parent );
        authority.step( 50ms, {} );
        REQUIRE( authority.local_travel_active() );
        CHECK_FALSE( here.partial_con_at( site ) );
        CHECK( amount( here.i_at( origin ), "nail" ) == 8 );
        JsonOut out( saved );
        authority.checkpoint().serialize( out );
    }
    const auto loaded = save_checkpoint::load( json_loader::from_string( saved.str() ).get_object(), 30 );
    REQUIRE( loaded );
    REQUIRE( loaded->zone_walk );
    REQUIRE( loaded->zone_walk->blueprint == table.str() );
    SECTION( "changing the goal during travel invalidates the saved walk" ) {
        select( frame );
        native_player_simulation restored( *g, here, you, get_creature_tracker(), get_weather(),
                                           get_timed_events(), get_scent(), player, 30, &*loaded );
        CHECK_FALSE( restored.local_travel_active() );
        CHECK_FALSE( you.activity );
        CHECK_FALSE( here.partial_con_at( site ) );
        CHECK( amount( here.i_at( origin ), "nail" ) == 8 );
    }
    SECTION( "a replacement blueprint stops work without spending materials twice" ) {
        native_player_simulation restored( *g, here, you, get_creature_tracker(), get_weather(),
                                           get_timed_events(), get_scent(), player, 30, &*loaded );
        for( int i = 0; i < 120 && you.activity.id() != build; ++i ) {
            restored.step( 50ms, {} );
        }
        REQUIRE( you.activity.id() == build );
        restored.step( 50ms, {} );
        REQUIRE( here.partial_con_at( site ) );
        const int progress = here.partial_con_at( site )->counter;
        REQUIRE( progress > 0 );
        CHECK( amount( here.i_at( origin ), "wood_sheet" ) +
               amount( here.i_at( origin ), "wood_panel" ) == 1 );
        CHECK( amount( here.i_at( origin ), "nail" ) == 0 );
        select( frame );
        restored.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        REQUIRE( here.partial_con_at( site ) );
        CHECK( here.partial_con_at( site )->counter == progress );
        select( table );
        you.assign_activity( parent );
        restored.step( 50ms, {} );
        REQUIRE( you.activity.id() == build );
        REQUIRE( here.partial_con_at( site ) );
        CHECK( here.partial_con_at( site )->counter == progress );
        CHECK( amount( here.partial_con_at( site )->components, "nail" ) == 8 );
        here.partial_con_at( site )->counter = 9999999;
        restored.step( 50ms, {} );
        CHECK_FALSE( here.partial_con_at( site ) );
        CHECK( here.furn( site ) == furn_str_id( "f_table" ) );
        CHECK( you.activity.id() == parent );
        restored.step( 50ms, {} );
        CHECK_FALSE( you.activity );
    }
}

TEST_CASE( "live_blueprint_fetches_only_the_missing_charges",
           "[fp3d][construction][realtime_native][zones]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    prepare_table_site();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto origin = you.pos_bub( here );
    const auto site = origin + tripoint_rel_ms::north;
    const auto supply = origin + tripoint_rel_ms( 10, 0, 0 );
    const auto destination = here.get_abs( site );
    const auto stock = here.get_abs( supply );
    const auto local_materials = here.get_abs( origin );
    for( item &it : here.i_at( origin ) ) {
        if( it.typeId() == itype_id( "nail" ) ) {
            it.charges = 3;
        }
    }
    REQUIRE( you.wear_item( item( itype_id( "backpack" ) ), false ) );
    here.add_item_or_charges( supply, item( itype_id( "nail" ), calendar::turn, 20 ) );
    here.build_map_cache( 0, true );
    you.invalidate_crafting_inventory();
    zone_manager &zones = zone_manager::get_manager();
    on_out_of_scope clear_zones( [&]() { zones.clear(); } );
    const construction_str_id table( "constr_table" );
    const faction_id allies( "your_followers" );
    zones.add( "Table", zone_type_id( "CONSTRUCTION_BLUEPRINT" ), allies, false, true,
               here.get_abs( site ), here.get_abs( site ),
               make_shared_fast<blueprint_options>( table->post_terrain, table->group, table->id ) );
    zones.add( "Stock", zone_type_id( "LOOT_UNSORTED" ), allies, false, true,
               here.get_abs( supply ), here.get_abs( supply ) );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    you.assign_activity( activity_id( "ACT_MULTIPLE_CONSTRUCTION" ) );
    authority.step( 50ms, {} );
    REQUIRE( authority.local_travel_active() );
    CHECK( amount( here.i_at( supply ), "nail" ) == 20 );
    for( int i = 0; i < 500 && !here.partial_con_at( here.get_bub( destination ) ); ++i ) {
        authority.step( 50ms, {} );
    }
    const auto *work = here.partial_con_at( here.get_bub( destination ) );
    REQUIRE( work );
    CHECK( amount( work->components, "nail" ) == 8 );
    CHECK( amount( here.i_at( here.get_bub( local_materials ) ), "nail" ) == 0 );
    CHECK( amount( here.i_at( here.get_bub( stock ) ), "nail" ) == 15 );
}

TEST_CASE( "live_construction_retains_paid_work_at_the_site",
           "[fp3d][construction][realtime_native]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    override_option scaling( "CONSTRUCTION_SCALING", "100" );
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    prepare_table_site();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto origin = you.pos_bub( here );
    const auto p = origin + tripoint_rel_ms::north;
    const construction_str_id project( "constr_table" );
    const fp3d_targeting::target target{ you.pos_abs(), here.get_abs( p ),
                                         fp3d_targeting::kind::terrain, here.ter( p ).id().str() };
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    REQUIRE( fp3d_construction::start( project, target, 1 ) );
    CHECK_FALSE( you.activity.can_resume() );
    SECTION( "the live work clock builds a table independently of the 30-minute world day" ) {
        authority.set_room_work_clock( true );
        // 30 native minutes at the legacy 10x rate take 6.25 real seconds.
        REQUIRE( authority.estimated_activity_time() == 6250ms );
        for( int step = 0; step < 124; ++step ) {
            authority.step( 50ms, {} );
        }
        REQUIRE( here.partial_con_at( p ) );
        CHECK( authority.estimated_activity_time() == 50ms );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK_FALSE( here.partial_con_at( p ) );
        CHECK( here.furn( p ) == furn_str_id( "f_table" ) );
        return;
    }
    authority.step( 50ms, {} );
    REQUIRE( here.partial_con_at( p ) );
    const int progress = here.partial_con_at( p )->counter;
    REQUIRE( progress > 0 );
    CHECK( authority.estimated_activity_time() );
    // One complete work second has been applied, independently of day length.
    CHECK( authority.checkpoint().craft_elapsed_ms == ( work_clock::at( 50ms ) - 1s ).count() );
    SECTION( "a changed site interrupts before further work" ) {
        here.ter_set( p, ter_str_id( "t_dirt" ) );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        REQUIRE( here.partial_con_at( p ) );
        CHECK( here.partial_con_at( p )->counter == progress );
        CHECK( amount( here.partial_con_at( p )->components, "nail" ) == 8 );
        CHECK_FALSE( fp3d_construction::start( project, target, 0 ) );
        const fp3d_targeting::target changed{ you.pos_abs(), here.get_abs( p ),
                                              fp3d_targeting::kind::terrain, here.ter( p ).id().str() };
        CHECK_FALSE( fp3d_construction::start( project, changed, 0 ) );
    }
    SECTION( "saving an unrotated site still preserves its underlying tile" ) {
        partial_con unrotated = *here.partial_con_at( p );
        unrotated.furniture_turns = 0;
        const partial_con pc = round_trip_site( unrotated );
        CHECK( pc.site_terrain == here.ter( p ).id().str() );
        CHECK( pc.site_furniture == here.furn( p ).id().str() );
        CHECK( pc.counter == progress );
        CHECK( amount( pc.components, "nail" ) == 8 );
    }
    SECTION( "resuming without fresh materials preserves orientation" ) {
        you.cancel_activity();
        authority.step( 50ms, {} );
        CHECK( authority.checkpoint().craft_elapsed_ms == 0 );
        CHECK( amount( here.i_at( origin ), "nail" ) == 0 );
        REQUIRE( fp3d_construction::start( project, target, 0 ) );
        REQUIRE( here.partial_con_at( p ) );
        CHECK( here.partial_con_at( p )->counter == progress );
        CHECK( here.partial_con_at( p )->furniture_turns == 1 );
        here.partial_con_at( p )->counter = 9999999;
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK_FALSE( here.partial_con_at( p ) );
        CHECK( here.furn( p ) == furn_str_id( "f_table" ) );
    }
}

TEST_CASE( "live_build_loses_its_site_before_the_first_work_interval",
           "[fp3d][construction][realtime_native]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    prepare_table_site();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto p = you.pos_bub( here ) + tripoint_rel_ms::north;
    const fp3d_targeting::target target{ you.pos_abs(), here.get_abs( p ),
                                         fp3d_targeting::kind::terrain, here.ter( p ).id().str() };
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 1440 );
    REQUIRE( fp3d_construction::start( construction_str_id( "constr_table" ), target, 0 ) );
    // Interrupt before the fixed work clock crosses the first full second.
    authority.step( 25ms, {} );
    REQUIRE( authority.checkpoint().craft_elapsed_ms == work_clock::at( 25ms ).count() );
    REQUIRE( here.partial_con_at( p ) );
    CHECK( here.partial_con_at( p )->counter == 0 );
    here.partial_con_remove( p );
    authority.step( 50ms, {} );
    CHECK_FALSE( you.activity );
    CHECK( authority.checkpoint().craft_elapsed_ms == 0 );
    CHECK( authority.checkpoint().activity_move_credit == 0 );
}

TEST_CASE( "live_vehicle_construction_preserves_the_named_frame_until_commit",
           "[fp3d][construction][realtime_native][vehicle]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    prepare_table_site();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto origin = you.pos_bub( here );
    const auto p = origin + tripoint_rel_ms::north;
    const construction_str_id project( "constr_veh" );
    REQUIRE( project.is_valid() );
    REQUIRE( realtime_construction_supported( project.obj() ) );
    here.i_clear( origin );
    item frame( itype_id( "frame" ) );
    frame.set_var( "test_serial", std::string( "frame-42" ) );
    here.add_item_or_charges( origin, frame );
    you.invalidate_crafting_inventory();
    const fp3d_targeting::target target{ you.pos_abs(), here.get_abs( p ),
                                         fp3d_targeting::kind::terrain, here.ter( p ).id().str() };
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const std::string name = "旅行车 42";
    REQUIRE( fp3d_construction::start( project, target, 0, std::nullopt, name ) );
    REQUIRE( here.partial_con_at( p ) );
    CHECK( amount( here.i_at( origin ), "frame" ) == 0 );
    authority.step( 50ms, {} );
    REQUIRE( here.partial_con_at( p ) );
    const auto saved = round_trip_site( *here.partial_con_at( p ) );
    REQUIRE( saved.counter > 0 );
    CHECK( saved.vehicle_name == name );
    REQUIRE( saved.components.size() == 1 );
    CHECK( saved.components.front().get_var( "test_serial" ) == "frame-42" );
    you.cancel_activity();
    authority.step( 50ms, {} );
    here.partial_con_remove( p );
    here.partial_con_set( p, saved );
    REQUIRE( fp3d_construction::start( project, target, 0, std::nullopt, "Replacement" ) );
    REQUIRE( here.partial_con_at( p ) );
    CHECK( here.partial_con_at( p )->counter == saved.counter );
    here.partial_con_at( p )->counter = 9999999;
    SECTION( "a changed worksite cannot consume the frame" ) {
        here.add_item_or_charges( p, item( itype_id( "hammer" ) ) );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK_FALSE( here.veh_at( p ) );
        REQUIRE( here.partial_con_at( p ) );
        CHECK( amount( here.partial_con_at( p )->components, "frame" ) == 1 );
    }
    SECTION( "an unrelated saved component cannot create a fallback frame" ) {
        auto &components = here.partial_con_at( p )->components;
        components.clear();
        components.emplace_back( itype_id( "rock" ) );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK_FALSE( here.veh_at( p ) );
        REQUIRE( here.partial_con_at( p ) );
        CHECK( amount( here.partial_con_at( p )->components, "rock" ) == 1 );
    }
    SECTION( "the original frame becomes the only part of a stationary vehicle" ) {
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK_FALSE( here.partial_con_at( p ) );
        const auto vp = here.veh_at( p );
        REQUIRE( vp );
        const vehicle &veh = vp->vehicle();
        CHECK( veh.name == name );
        REQUIRE( veh.part_count() == 1 );
        CHECK( veh.part( 0 ).get_base().get_var( "test_serial" ) == "frame-42" );
        CHECK( veh.part( 0 ).has_flag( vp_flag::unsalvageable_flag ) );
        const auto pose = ground_vehicle_pose( veh );
        CHECK( pose.x == Approx( target.position.x() + 0.5 ) );
        CHECK( pose.y == Approx( target.position.y() + 0.5 ) );
        CHECK( pose.heading == Approx( 270.0 ) );
        CHECK( pose.speed == 0 );
        const entity_id id{ veh.realtime_entity_id };
        REQUIRE( id.value != 0 );
        const std::vector<region_bounds> regions{
            { { pose.x - 1, pose.y - 1, 0 }, { pose.x + 1, pose.y + 1, 0 } }
        };
        const auto before = authority.snapshot( player_id{ 1 }, regions );
        REQUIRE( before.entities.count( id ) == 1 );
        const auto &state = before.entities.at( id );
        CHECK( state.kind == entity_kind::vehicle );
        CHECK( state.position.x == pose.x );
        CHECK( state.position.y == pose.y );
        REQUIRE( state.motion );
        CHECK( state.motion->heading_degrees == Approx( 270.0 ) );
        here.destroy_vehicle( &vp->vehicle() );
        authority.step( 50ms, {} );
        const auto delta = difference( before, authority.snapshot( player_id{ 1 }, regions ) );
        REQUIRE( delta );
        CHECK( std::count( delta->removals.begin(), delta->removals.end(), id ) == 1 );
    }
}

TEST_CASE( "live_vehicle_zones_bind_walk_and_single_part_work",
           "[fp3d][realtime_native][vehicle][zones]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    prepare_table_site();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto origin = you.pos_bub( here );
    here.i_clear( origin );
    zone_manager &zones = zone_manager::get_manager();
    on_out_of_scope clear_zones( [&]() { zones.clear(); } );
    const activity_id repair( "ACT_VEHICLE_REPAIR" );
    const activity_id remove( "ACT_VEHICLE_DECONSTRUCTION" );
    const activity_id work( "ACT_VEHICLE" );
    const auto setup = [&]( const tripoint_bub_ms &site, const activity_id &job ) {
        here.ter_set( site, ter_str_id( "t_floor" ) );
        vehicle *car = here.add_vehicle( vproto_id( "none" ), site, 270_degrees, 0, 0, false );
        REQUIRE( car );
        REQUIRE( car->install_part( here, point_rel_ms::zero, vpart_id( "frame_wood_light" ) ) == 0 );
        car->is_locked = false;
        // The wooden frame inherits the frame's removal skill, even
        // though dismantling it does not require cutting tools.
        if( job == remove ) {
            you.set_skill_level( skill_id( "mechanics" ), 1 );
            REQUIRE( you.meets_skill_requirements( car->part( 0 ).info().removal_skills ) );
        }
        car->set_owner( faction_id( "your_followers" ) );
        here.add_vehicle_to_cache( car );
        zones.add( "Work", zone_type_id( job == repair ? "VEHICLE_REPAIR" : "VEHICLE_DECONSTRUCT" ),
                   faction_id( "your_followers" ), false, true, here.get_abs( site ), here.get_abs( site ) );
        here.build_map_cache( 0, true );
        you.invalidate_crafting_inventory();
        return car;
    };
    constexpr player_id player{ 1 };
    SECTION( "walking checkpoint cannot attach to a replacement at the same location" ) {
        const auto site = origin + tripoint_rel_ms( 3, 0, 0 );
        vehicle *car = setup( site, remove );
        std::ostringstream saved;
        {
            native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                                get_timed_events(), get_scent(), player, 50 );
            you.assign_activity( remove );
            authority.step( 50ms, {} );
            REQUIRE( authority.local_travel_active() );
            JsonOut out( saved );
            authority.checkpoint().serialize( out );
        }
        const auto loaded = save_checkpoint::load( json_loader::from_string( saved.str() ).get_object(), 50 );
        REQUIRE( loaded );
        REQUIRE( loaded->zone_walk );
        CHECK( loaded->zone_walk->vehicle_id == car->realtime_entity_id );
        REQUIRE( loaded->zone_walk->part_id != 0 );
        REQUIRE( loaded->zone_walk->part_id == car->part( 0 ).realtime_part_id );
        ++car->part( 0 ).realtime_part_id;
        native_player_simulation restored( *g, here, you, get_creature_tracker(), get_weather(),
                                           get_timed_events(), get_scent(), player, 50, &*loaded );
        CHECK_FALSE( restored.local_travel_active() );
        CHECK_FALSE( you.activity );
        CHECK( car->part_count() == 1 );
    }
    SECTION( "repair uses all damage levels and does not loop when payment fails" ) {
        const auto site = origin + tripoint_rel_ms::north;
        vehicle *car = setup( site, repair );
        auto &part = car->part( 0 );
        car->set_hp( part, part.info().durability / 2, false );
        const int levels = part.get_base().repairable_levels();
        REQUIRE( levels > 0 );
        item tape( itype_id( "duct_tape" ) );
        tape.charges = 25 * levels;
        here.add_item_or_charges( origin, tape );
        you.invalidate_crafting_inventory();
        native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                            get_timed_events(), get_scent(), player, 50 );
        you.assign_activity( repair );
        authority.step( 50ms, {} );
        REQUIRE( you.activity.id() == work );
        CHECK( you.activity.name == repair.str() );
        CHECK( you.activity.moves_total == to_moves<int>( part.info().repair_time( you ) * levels ) );
        CHECK( amount( here.i_at( origin ), "duct_tape" ) == 25 * levels );
        const int damage = part.damage();
        SECTION( "zone deleted during work" ) {
            zones.clear();
            authority.step( 50ms, {} );
            CHECK_FALSE( you.activity );
            CHECK( part.damage() == damage );
            CHECK( amount( here.i_at( origin ), "duct_tape" ) == 25 * levels );
        }
        SECTION( "materials lost before completion" ) {
            here.i_clear( origin );
            you.activity.moves_left = 1;
            authority.step( 50ms, {} );
            CHECK_FALSE( you.activity );
            CHECK( part.damage() == damage );
        }
        SECTION( "success pays once then replans" ) {
            you.activity.moves_left = 1;
            authority.step( 50ms, {} );
            CHECK( part.damage() < damage );
            CHECK( amount( here.i_at( origin ), "duct_tape" ) == 0 );
            CHECK( you.activity.id() == repair );
            authority.step( 50ms, {} );
            CHECK_FALSE( you.activity );
        }
    }
    SECTION( "removing the last part never reuses the destroyed chassis" ) {
        const auto site = origin + tripoint_rel_ms::north;
        vehicle *car = setup( site, remove );
        native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                            get_timed_events(), get_scent(), player, 50 );
        you.assign_activity( remove );
        authority.step( 50ms, {} );
        REQUIRE( you.activity.id() == work );
        REQUIRE( you.activity.index == 'o' );
        REQUIRE( validate_vehicle_work( you, here, you.activity ) );
        CHECK( car->part_count() == 1 );
        you.activity.moves_left = 1;
        authority.step( 50ms, {} );
        CHECK_FALSE( here.veh_at( site ) );
        CHECK( you.activity.id() == remove );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
    }
}

TEST_CASE( "live_vehicle_work_tracks_the_specific_chassis_and_part",
           "[fp3d][realtime_native][vehicle]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    prepare_table_site();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto origin = you.pos_bub( here );
    here.i_clear( origin );
    const auto site = origin + tripoint_rel_ms::north;
    const auto make_vehicle = [&]() {
        vehicle *car = here.add_vehicle( vproto_id( "none" ), site, 270_degrees, 0, 0, false );
        REQUIRE( car );
        REQUIRE( car->install_part( here, point_rel_ms::zero, vpart_id( "frame" ) ) == 0 );
        here.add_vehicle_to_cache( car );
        car->set_hp( car->part( 0 ), car->part( 0 ).info().durability / 2, false );
        return car;
    };
    vehicle *car = make_vehicle();
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    player_activity work( activity_id( "ACT_VEHICLE" ), 60000, 'r' );
    work.values = { 0, 0, 0, 0, 0, 0, 0 };
    work.str_values = { "frame", "" };
    REQUIRE( bind_vehicle_work( you, here, *car, work ) );
    REQUIRE( car->part( 0 ).realtime_part_id != 0 );
    REQUIRE( work.placement == here.get_abs( site ) );
    const auto damage = car->part( 0 ).damage();
    SECTION( "a refill cannot use different contents in the same jug" ) {
        const int tank = car->install_part( here, point_rel_ms::zero, vpart_id( "tank_test" ) );
        REQUIRE( tank >= 0 );
        you.set_wielded_item( item( itype_id( "jug_plastic" ) ) );
        item_location jug = you.get_wielded_item();
        const item water( itype_id( "water_clean" ), calendar::turn, 4 );
        REQUIRE( jug->fill_with( water, 4 ) == 4 );
        player_activity refill( activity_id( "ACT_VEHICLE" ), 60000, 'f' );
        refill.values = { 0, 0, 0, 0, 0, 0, tank };
        refill.str_values = { "tank_test", "" };
        refill.targets.push_back( jug );
        REQUIRE( bind_vehicle_work( you, here, *car, refill ) );
        REQUIRE( refill.targets.size() == 2 );
        REQUIRE( refill.targets.back().get_item() == &jug->only_item() );
        REQUIRE( validate_vehicle_work( you, here, refill ) );
        CHECK( refill.position == 4 );
        int expected_water = 0;
        SECTION( "a partial refill keeps the chosen quantity across save and load" ) {
            refill.position = 1;
            refill.moves_left = 1;
            std::ostringstream json;
            JsonOut out( json );
            refill.serialize( out );
            player_activity restored;
            restored.deserialize( json_loader::from_string( json.str() ).get_object() );
            REQUIRE( restored.position == 1 );
            REQUIRE( validate_vehicle_work( you, here, restored ) );
            you.assign_activity( restored );
            authority.step( 50ms, {} );
            REQUIRE_FALSE( you.activity );
            REQUIRE_FALSE( jug->empty() );
            CHECK( jug->only_item().charges == 3 );
            CHECK( car->part( tank ).ammo_remaining() == 1 );
            expected_water = 1;
        }
        SECTION( "the requested quantity cannot exceed the original supply" ) {
            refill.position = 5;
            CHECK_FALSE( validate_vehicle_work( you, here, refill ) );
            refill.position = -1;
            CHECK_FALSE( validate_vehicle_work( you, here, refill ) );
            CHECK( jug->only_item().charges == 4 );
        }
        SECTION( "a different amount or type invalidates the transfer" ) {
            jug->only_item().charges = 3;
            CHECK_FALSE( validate_vehicle_work( you, here, refill ) );
            jug->only_item() = item( itype_id( "water" ), calendar::turn, 4 );
            CHECK_FALSE( validate_vehicle_work( you, here, refill ) );
        }
        SECTION( "the same quantity of fresh water is still a different stack" ) {
            refill.moves_left = 1;
            you.assign_activity( refill );
            jug->only_item() = item( itype_id( "water_clean" ), calendar::turn, 4 );
            CHECK_FALSE( validate_vehicle_work( you, here, refill ) );
            authority.step( 50ms, {} );
            CHECK_FALSE( you.activity );
            CHECK( jug->only_item().charges == 4 );
        }
        SECTION( "a second user partly fills the destination" ) {
            REQUIRE( car->part( tank ).ammo_set( itype_id( "water_clean" ), 1 ) == 1 );
            REQUIRE( car->part( tank ).can_reload( jug->only_item() ) );
            CHECK_FALSE( validate_vehicle_work( you, here, refill ) );
            CHECK( jug->only_item().charges == 4 );
            CHECK( car->part( tank ).ammo_remaining() == 1 );
            expected_water = 1;
        }
        SECTION( "old jobs acquire both bindings only once" ) {
            refill.position = player_activity( activity_id( "ACT_VEHICLE" ), 1, 'f' ).position;
            refill.str_values.resize( 8 );
            refill.targets.resize( 1 );
            REQUIRE( validate_vehicle_work( you, here, refill ) );
            REQUIRE( validate_vehicle_work( you, here, refill ) );
            REQUIRE( refill.targets.size() == 2 );
            refill.targets.pop_back();
            CHECK_FALSE( validate_vehicle_work( you, here, refill ) );
        }
        SECTION( "the liquid identity is restored with a saved activity" ) {
            you.assign_activity( refill );
            authority.step( 50ms, {} );
            REQUIRE( you.activity );
            REQUIRE( jug->only_item().realtime_item_id != 0 );
            std::ostringstream json;
            JsonOut out( json );
            you.activity.serialize( out );
            player_activity restored;
            restored.deserialize( json_loader::from_string( json.str() ).get_object() );
            REQUIRE( validate_vehicle_work( you, here, restored ) );
            REQUIRE( restored.targets.size() == 2 );
            REQUIRE( restored.targets.back().get_item() == &jug->only_item() );
            player_activity stale;
            stale.deserialize( json_loader::from_string( json.str() ).get_object() );
            jug->only_item() = item( itype_id( "water_clean" ), calendar::turn, 4 );
            CHECK_FALSE( validate_vehicle_work( you, here, stale ) );
        }
        SECTION( "completion transfers the bound water exactly once" ) {
            refill.moves_left = 1;
            you.assign_activity( refill );
            authority.step( 50ms, {} );
            REQUIRE_FALSE( you.activity );
            CHECK( jug->empty() );
            CHECK( car->part( tank ).ammo_remaining() == 4 );
            authority.step( 50ms, {} );
            CHECK( car->part( tank ).ammo_remaining() == 4 );
            expected_water = 4;
        }
        CHECK( car->part( tank ).ammo_remaining() == expected_water );
    }
    SECTION( "a saved vehicle location follows the part ID instead of the old slot" ) {
        const item_location target = car->part_base( 0 );
        std::ostringstream buffer;
        JsonOut json( buffer );
        target.serialize( json );
        std::string saved = buffer.str();
        REQUIRE( saved.find( "\"realtime_vehicle_id\"" ) != std::string::npos );
        REQUIRE( saved.find( "\"realtime_part_id\"" ) != std::string::npos );
        const auto key = saved.find( "\"part\"" );
        REQUIRE( key != std::string::npos );
        const auto slot = saved.find_first_of( "0123456789", key );
        REQUIRE( slot != std::string::npos );
        saved[slot] = '9';
        item_location restored;
        restored.deserialize( json_loader::from_string( saved ).get_object() );
        REQUIRE( restored );
        CHECK( restored == target );
        ++car->part( 0 ).realtime_part_id;
        CHECK_FALSE( target );
        CHECK_FALSE( restored );
        item_location replaced;
        replaced.deserialize( json_loader::from_string( saved ).get_object() );
        CHECK_FALSE( replaced );
    }
    SECTION( "repair completes once with the native debug crafting bypass" ) {
        you.toggle_trait( trait_id( "DEBUG_HS" ) );
        on_out_of_scope reset_debug( [&] { you.toggle_trait( trait_id( "DEBUG_HS" ) ); } );
        work.moves_left = 1;
        you.assign_activity( work );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( car->part( 0 ).damage() < damage );
        CHECK_FALSE( validate_vehicle_work( you, here, work ) );
    }
    SECTION( "new mounts are bound to their projected work site" ) {
        player_activity install( activity_id( "ACT_VEHICLE" ), 60000, 'i' );
        install.values = { 0, 0, 0, -1, 0, 1, 0, -1 };
        install.str_values = { "frame", vpart_id( "frame" ).obj().variant_default };
        REQUIRE( bind_vehicle_work( you, here, *car, install ) );
        REQUIRE( install.coords.size() == 1 );
        CHECK( install.coords.front() != work.placement );
        const auto original = install.coords.front();
        install.coords.front() = work.placement;
        CHECK_FALSE( validate_vehicle_work( you, here, install ) );
        install.coords.front() = original;
        here.ter_set( here.get_bub( original ), ter_str_id( "t_rock" ) );
        CHECK_FALSE( validate_vehicle_work( you, here, install ) );
    }
    SECTION( "installing a seat follows the supporting frame rather than part zero" ) {
        const point_rel_ms mount( 0, 1 );
        const int base = car->install_part( here, mount, vpart_id( "frame" ) );
        REQUIRE( base > 0 );
        here.rebuild_vehicle_level_caches();
        player_activity install( activity_id( "ACT_VEHICLE" ), 60000, 'i' );
        install.values = { 0, 0, 0, -1, 0, 1, 0, -1 };
        install.str_values = { "seat", vpart_id( "seat" ).obj().variant_default };
        REQUIRE( bind_vehicle_work( you, here, *car, install ) );
        CHECK( install.values[6] == base );
        CHECK( install.placement == car->abs_part_pos( base ) );
        car->part( 0 ).realtime_part_id = ++car->realtime_last_part;
        CHECK( validate_vehicle_work( you, here, install ) );
        car->part( base ).realtime_part_id = ++car->realtime_last_part;
        CHECK_FALSE( validate_vehicle_work( you, here, install ) );
    }
    SECTION( "new frames use their rotated footprint before consuming components" ) {
        car->realtime_pose = ground_vehicle_pose( *car );
        car->realtime_pose->heading = 285.0;
        const point_rel_ms mount( 0, 1 );
        const auto cell = vehicle_work_site( here, *car, mount );
        REQUIRE( cell == site + tripoint_rel_ms::east );
        const auto corner = cell + tripoint_rel_ms::south;
        here.ter_set( corner, ter_str_id( "t_floor" ) );
        player_activity install( activity_id( "ACT_VEHICLE" ), 60000, 'i' );
        install.values = { 0, 0, 0, -1, 0, 1, 0, -1 };
        install.str_values = { "frame", vpart_id( "frame" ).obj().variant_default };
        REQUIRE( bind_vehicle_work( you, here, *car, install ) );
        SECTION( "the corner reaches an adjacent wall" ) {
            here.ter_set( corner, ter_str_id( "t_rock" ) );
            REQUIRE_FALSE( here.impassable_ter_furn( cell ) );
            CHECK( inspect_installation_space( here, *car, mount, cell ).blocked );
            CHECK_FALSE( validate_vehicle_work( you, here, install ) );
            // With a cardinal heading the faces touch but do not overlap.
            car->realtime_pose->heading = 270.0;
            CHECK_FALSE( inspect_installation_space( here, *car, mount, cell ).blocked );
        }
        SECTION( "a body in the neighboring tile can obstruct a solid panel" ) {
            you.set_realtime_tile_position( 0.98, 0.05 );
            REQUIRE( you.pos_bub( here ) != cell );
            const auto overhang = inspect_installation_space( here, *car, mount, cell );
            CHECK( overhang.occupied );
            CHECK_FALSE( overhang.blocked );
            // A bare frame still follows the native non-obstacle rule.
            CHECK( validate_vehicle_work( you, here, install ) );
            you.set_realtime_tile_position( 0.5, 0.5 );
            CHECK_FALSE( inspect_installation_space( here, *car, mount, cell ).occupied );
        }
        SECTION( "another parked chassis intrudes from a different cell" ) {
            const auto adjacent = cell + tripoint_rel_ms::east;
            vehicle *other = here.add_vehicle( vproto_id( "none" ), adjacent, 0_degrees, 0, 0, false );
            REQUIRE( other );
            REQUIRE( other->install_part( here, point_rel_ms::zero, vpart_id( "frame" ) ) >= 0 );
            here.rebuild_vehicle_level_caches();
            other->realtime_pose = ground_vehicle_pose( *other );
            other->realtime_pose->x -= 0.30;
            REQUIRE_FALSE( here.veh_at( cell ) );
            CHECK( inspect_installation_space( here, *car, mount, cell ).blocked );
            CHECK_FALSE( validate_vehicle_work( you, here, install ) );
            other->realtime_pose->x += 0.60;
            CHECK( validate_vehicle_work( you, here, install ) );
        }
    }
    SECTION( "save preserves both identities and the serial counter" ) {
        std::ostringstream buffer;
        JsonOut out( buffer );
        car->serialize( out );
        vehicle restored( vproto_id( "none" ) );
        restored.deserialize( json_loader::from_string( buffer.str() ).get_object() );
        REQUIRE( restored.part_count() == 1 );
        CHECK( restored.realtime_entity_id == car->realtime_entity_id );
        CHECK( restored.realtime_last_part == car->realtime_last_part );
        CHECK( restored.part( 0 ).realtime_part_id == car->part( 0 ).realtime_part_id );
    }
    SECTION( "a stale index is repaired before the simulation advances work" ) {
        work.values[6] = 999;
        you.assign_activity( work );
        const int moves = you.get_moves();
        authority.step( 50ms, {} );
        REQUIRE( you.activity );
        CHECK( you.activity.values[6] == 0 );
        CHECK( you.activity.moves_left < work.moves_left );
        CHECK( you.get_moves() == moves );
        CHECK( car->part( 0 ).damage() == damage );
    }
    SECTION( "no parts or tools at completion" ) {
        work.moves_left = 1;
        you.assign_activity( work );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( car->part( 0 ).damage() == damage );
    }
    SECTION( "a different chassis on the same tile cannot inherit work" ) {
        here.destroy_vehicle( car );
        car = make_vehicle();
        authority.step( 50ms, {} );
        CHECK_FALSE( validate_vehicle_work( you, here, work ) );
    }
    SECTION( "a different part in the same slot cancels the job" ) {
        you.assign_activity( work );
        ++car->part( 0 ).realtime_part_id;
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( car->part( 0 ).damage() == damage );
    }
    SECTION( "a change in ownership invalidates the previous permission" ) {
        car->set_owner( faction_id( "test_new_owner" ) );
        CHECK_FALSE( validate_vehicle_work( you, here, work ) );
    }
    SECTION( "a partly translated or rotated chassis cannot inherit the repair" ) {
        car->realtime_pose = ground_vehicle_pose( *car );
        SECTION( "the car stopped on the same tile" ) {
            car->realtime_pose->x += 0.125;
        }
        SECTION( "the car turned about the anchor" ) {
            car->realtime_pose->heading += 0.25;
        }
        SECTION( "legacy activity captures the current pose once" ) {
            work.str_values.resize( 6 );
            car->realtime_pose->y += 0.1;
            REQUIRE( validate_vehicle_work( you, here, work ) );
            car->realtime_pose->heading += 360.0;
            REQUIRE( validate_vehicle_work( you, here, work ) );
            car->realtime_pose->y += 0.1;
        }
        REQUIRE( car->abs_part_pos( 0 ) == work.placement );
        CHECK_FALSE( validate_vehicle_work( you, here, work ) );
    }
    SECTION( "a last-tick movement cancels rather than completing work" ) {
        you.toggle_trait( trait_id( "DEBUG_HS" ) );
        on_out_of_scope reset_debug( [&] { you.toggle_trait( trait_id( "DEBUG_HS" ) ); } );
        work.moves_left = 1;
        you.assign_activity( work );
        SECTION( "fractional coasting" ) {
            car->realtime_pose = ground_vehicle_pose( *car );
            car->realtime_pose->speed = -0.25;
        }
        SECTION( "vertical motion" ) {
            car->vertical_velocity = 1;
        }
        SECTION( "falling before the first speed update" ) {
            car->is_falling = true;
        }
        REQUIRE_FALSE( vehicle_stationary_for_work( *car ) );
        CHECK_FALSE( bind_vehicle_work( you, here, *car, work ) );
        CHECK_FALSE( validate_vehicle_work( you, here, you.activity ) );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( car->part( 0 ).damage() == damage );
    }
    SECTION( "a passenger entering a seat prevents removal" ) {
        const int seat = car->install_part( here, point_rel_ms::zero, vpart_id( "seat" ) );
        REQUIRE( seat >= 0 );
        here.rebuild_vehicle_level_caches();
        player_activity removal( activity_id( "ACT_VEHICLE" ), 60000, 'o' );
        removal.values = { 0, 0, 0, 0, 0, 0, seat };
        removal.str_values = { "seat", "" };
        REQUIRE( bind_vehicle_work( you, here, *car, removal ) );
        here.board_vehicle( site, &you );
        REQUIRE( passenger_seat( *car, you ) == seat );
        CHECK_FALSE( validate_vehicle_work( you, here, removal ) );
        here.unboard_passenger( you, site );
        CHECK( validate_vehicle_work( you, here, removal ) );
    }
    SECTION( "motion, new damage and leaving reach invalidate work" ) {
        car->velocity = 100;
        CHECK_FALSE( validate_vehicle_work( you, here, work ) );
        car->velocity = 0;
        you.setpos( here, origin + tripoint_rel_ms::south );
        CHECK_FALSE( validate_vehicle_work( you, here, work ) );
        you.setpos( here, origin );
        REQUIRE( validate_vehicle_work( you, here, work ) );
        car->set_hp( car->part( 0 ), 0, false );
        CHECK_FALSE( validate_vehicle_work( you, here, work ) );
    }
}

TEST_CASE( "live_appliance_installation_commits_once_on_a_clear_site",
           "[fp3d][construction][realtime_native][appliance]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    prepare_table_site();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto origin = you.pos_bub( here );
    const auto p = origin + tripoint_rel_ms::north;
    const construction_str_id project( "ap_box_battery_charger" );
    REQUIRE( project.is_valid() );
    REQUIRE( realtime_construction_supported( project.obj() ) );
    here.add_item_or_charges( origin, item( itype_id( "box_battery_charger" ) ) );
    you.invalidate_crafting_inventory();
    const fp3d_targeting::target target{ you.pos_abs(), here.get_abs( p ),
                                         fp3d_targeting::kind::terrain, here.ter( p ).id().str() };
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    REQUIRE( fp3d_construction::start( project, target, 0 ) );
    REQUIRE( here.partial_con_at( p ) );
    CHECK( amount( here.i_at( origin ), "box_battery_charger" ) == 0 );
    here.partial_con_at( p )->counter = 9999999;
    SECTION( "an obstruction leaves the appliance at the unfinished site" ) {
        here.add_item_or_charges( p, item( itype_id( "hammer" ) ) );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK_FALSE( here.veh_at( p ) );
        REQUIRE( here.partial_con_at( p ) );
        CHECK( amount( here.partial_con_at( p )->components, "box_battery_charger" ) == 1 );
    }
    SECTION( "native installation replaces the partial site" ) {
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK_FALSE( here.partial_con_at( p ) );
        REQUIRE( here.veh_at( p ) );
        CHECK( here.veh_at( p )->vehicle().is_appliance() );
        CHECK_FALSE( fp3d_construction::start( project, target, 0 ) );
    }
}

TEST_CASE( "guest_builds_a_directed_floodlight_with_an_explicit_world_heading",
           "[mp_guest_build][mp_directed_lamp]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    prepare_table_site();
    auto &here = get_map();
    auto &host = get_avatar();
    const auto origin = host.pos_bub( here );
    const auto tile = origin + tripoint_rel_ms::north;
    host.setpos( here, origin + tripoint_rel_ms( 3, 0, 0 ) );
    avatar guest;
    clear_character( guest );
    guest.setID( character_id( 76021 ) );
    guest.setpos( here, origin );
    guest.recalc_sight_limits();
    const itype_id lamp( "standing_directed_floodlight" );
    const construction_str_id stage( "app_standing_directed_floodlight" );
    here.i_clear( origin );
    here.add_item_or_charges( origin, item( lamp ) );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation authority( *g, here, host, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    REQUIRE( authority.attach_guest( player_id{ 2 }, guest, 0 ) );
    on_out_of_scope detach( [&] { authority.detach_guest( player_id{ 2 } ); } );
    inventory_session server;
    const int angle = GENERATE( -1, 0, 317, 359, 360 );
    CAPTURE( angle );
    const auto submit = [&]( bool resume ) {
        inventory_snapshot panel;
        server.next_request = {};
        REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
        const auto send = [&]() {
            server.next_request = {};
            return server.handle( guest, here, std::exchange( panel.pending, {} ) );
        };
        panel.build_request( -1 );
        REQUIRE( panel.read_build( send() ) );
        const auto found = std::find_if( panel.build_catalogue.begin(), panel.build_catalogue.end(),
        [&]( const auto &p ) { return p.id == stage->group; } );
        REQUIRE( found != panel.build_catalogue.end() );
        const int project = static_cast<int>( found - panel.build_catalogue.begin() );
        panel.build_request( project );
        REQUIRE( panel.read_build( send() ) );
        const auto site = std::find_if( server.build_sites.begin(), server.build_sites.end(),
        [&]( const auto &entry ) { return entry.position == here.get_abs( tile ); } );
        REQUIRE( site != server.build_sites.end() );
        const int index = static_cast<int>( site - server.build_sites.begin() );
        const auto &choice = panel.build_sites.at( index );
        CHECK( choice.facing == !resume );
        CHECK( ( choice.progress >= 0 ) == resume );
        fp3d_construction::peer_decision decision;
        decision.choices.resize( choice.labels.size(), 0 );
        decision.degrees = resume ? 90 : angle;
        decision.confirmed = true;
        panel.build_request( project, index, decision );
        inventory_snapshot result;
        REQUIRE( result.read( send() ) );
        CHECK_FALSE( host.activity );
    };
    submit( false );
    if( angle < 0 || angle >= 360 ) {
        CHECK_FALSE( guest.activity );
        CHECK_FALSE( here.partial_con_at( tile ) );
        CHECK( amount( here.i_at( origin ), lamp.str() ) == 1 );
        return;
    }
    REQUIRE( guest.activity.id() == activity_id( "ACT_BUILD" ) );
    REQUIRE( here.partial_con_at( tile ) );
    REQUIRE( here.partial_con_at( tile )->appliance_degrees == angle );
    CHECK( amount( here.i_at( origin ), lamp.str() ) == 0 );
    guest.cancel_activity();
    authority.step( 50ms, {} );
    REQUIRE( here.partial_con_at( tile ) );
    const auto restored = round_trip_site( *here.partial_con_at( tile ) );
    here.partial_con_remove( tile );
    here.partial_con_set( tile, restored );
    submit( true );
    REQUIRE( guest.activity.id() == activity_id( "ACT_BUILD" ) );
    REQUIRE( here.partial_con_at( tile ) );
    CHECK( amount( here.partial_con_at( tile )->components, lamp.str() ) == 1 );
    CHECK( here.partial_con_at( tile )->appliance_degrees == angle );
    here.partial_con_at( tile )->counter = 9999999;
    authority.step( 50ms, {} );
    CHECK_FALSE( here.partial_con_at( tile ) );
    const auto mounted = here.veh_at( tile );
    REQUIRE( mounted );
    const vehicle &grid = mounted->vehicle();
    CHECK( grid.part( mounted->part_index() ).info().id == vpart_id( "ap_standing_directed_floodlight" ) );
    const auto heading = normalize( grid.face.dir() + grid.part( mounted->part_index() ).direction );
    CHECK( units::to_degrees( heading ) == Approx( angle ) );
}

TEST_CASE( "live_floodlight_keeps_world_heading_through_save_and_resume",
           "[fp3d][construction][realtime_native][appliance]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    prepare_table_site();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto origin = you.pos_bub( here );
    const auto p = origin + tripoint_rel_ms::north;
    const construction_str_id project( "app_standing_directed_floodlight" );
    const itype_id lamp( "standing_directed_floodlight" );
    REQUIRE( project.is_valid() );
    REQUIRE( realtime_construction_supported( project.obj() ) );
    here.add_item_or_charges( origin, item( lamp ) );
    you.invalidate_crafting_inventory();
    const fp3d_targeting::target target{ you.pos_abs(), here.get_abs( p ),
                                         fp3d_targeting::kind::terrain, here.ter( p ).id().str() };
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    int angle = 0;
    bool legacy = false;
    SECTION( "east is a valid explicit facing" ) {}
    SECTION( "old sites may choose a heading without a second fixture" ) {
        angle = 90;
        legacy = true;
    }
    SECTION( "arbitrary clockwise angle" ) {
        angle = 317;
    }
    SECTION( "invalid headings do not consume the fixture" ) {
        CHECK_FALSE( fp3d_construction::start( project, target, 0, -1 ) );
        CHECK_FALSE( fp3d_construction::start( project, target, 0, 360 ) );
        CHECK_FALSE( here.partial_con_at( p ) );
        CHECK_FALSE( you.activity );
        CHECK( amount( here.i_at( origin ), lamp.str() ) == 1 );
        return;
    }
    REQUIRE( fp3d_construction::start( project, target, 0, angle ) );
    REQUIRE( here.partial_con_at( p ) );
    you.cancel_activity();
    authority.step( 50ms, {} );
    if( legacy ) {
        auto *pc = here.partial_con_at( p );
        pc->site_terrain.clear();
        pc->site_furniture.clear();
        pc->appliance_degrees.reset();
    }
    const partial_con restored = round_trip_site( *here.partial_con_at( p ) );
    here.partial_con_remove( p );
    here.partial_con_set( p, restored );
    REQUIRE( here.partial_con_at( p ) );
    if( legacy ) {
        CHECK_FALSE( here.partial_con_at( p )->appliance_degrees );
        CHECK_FALSE( fp3d_construction::start( project, target, 0, 400 ) );
        CHECK_FALSE( you.activity );
    } else {
        REQUIRE( here.partial_con_at( p )->appliance_degrees == angle );
    }
    REQUIRE( fp3d_construction::start( project, target, 0, 90 ) );
    CHECK( here.partial_con_at( p )->site_terrain == here.ter( p ).id().str() );
    CHECK( amount( here.partial_con_at( p )->components, lamp.str() ) == 1 );
    CHECK( here.partial_con_at( p )->appliance_degrees == angle );
    here.partial_con_at( p )->counter = 9999999;
    authority.step( 50ms, {} );
    CHECK_FALSE( here.partial_con_at( p ) );
    const auto vp = here.veh_at( p );
    REQUIRE( vp );
    const vehicle &grid = vp->vehicle();
    const auto heading = normalize( grid.face.dir() + grid.part( vp->part_index() ).direction );
    CHECK( units::to_degrees( heading ) == Approx( angle ) );
    CHECK( amount( here.i_at( origin ), lamp.str() ) == 0 );
}

TEST_CASE( "live_wiring_respects_saved_scope_and_overmap_tile_boundaries",
           "[fp3d][construction][realtime_native][appliance]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    prepare_table_site();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto origin = you.pos_bub( here );
    const auto p = origin + tripoint_rel_ms::north;
    const construction_str_id project( "app_wall_wiring" );
    const construction_str_id handmade( "app_wall_wiring_homemade" );
    REQUIRE( project.is_valid() );
    REQUIRE( handmade.is_valid() );
    CHECK( realtime_construction_supported( handmade.obj() ) );
    here.ter_set( p, ter_str_id( "t_wall" ) );
    here.add_item_or_charges( origin, item( itype_id( "multitool" ) ) );
    you.invalidate_crafting_inventory();
    fp3d_snapshot::prepare_view( you, here );
    const fp3d_targeting::target target{ you.pos_abs(), here.get_abs( p ),
                                         fp3d_targeting::kind::terrain, here.ter( p ).id().str() };
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 1440 );
    REQUIRE( fp3d_construction::start( project, target ) );
    REQUIRE( here.partial_con_at( p ) );
    REQUIRE( authority.estimated_activity_time() == 0ms );
    const auto omt = project_to<coords::omt>( here.get_abs( p ) );
    const auto inside = here.get_bub( project_to<coords::ms>( omt ) );
    const auto outside = inside + tripoint_rel_ms::west;
    const auto reserved = inside + tripoint_rel_ms::east;
    for( const auto &tile : { inside, outside, reserved } ) {
        REQUIRE( tile != p );
        here.ter_set( tile, ter_str_id( "t_wall" ) );
    }
    here.partial_con_set( reserved, *here.partial_con_at( p ) );
    bool nearby = false;
    SECTION( "only the chosen site" ) {
        CHECK_FALSE( here.partial_con_at( p )->reveal_nearby_wiring );
    }
    SECTION( "saved whole-tile selection skips occupied worksites" ) {
        nearby = true;
        here.partial_con_at( p )->reveal_nearby_wiring = true;
    }
    const partial_con restored = round_trip_site( *here.partial_con_at( p ) );
    CHECK( restored.reveal_nearby_wiring == nearby );
    here.partial_con_remove( p );
    here.partial_con_set( p, restored );
    authority.step( 50ms, {} );
    CHECK_FALSE( you.activity );
    CHECK_FALSE( here.partial_con_at( p ) );
    CHECK( here.veh_at( p ) );
    CHECK( here.veh_at( inside ).has_value() == nearby );
    CHECK_FALSE( here.veh_at( outside ) );
    CHECK_FALSE( here.veh_at( reserved ) );
    CHECK( here.partial_con_at( reserved ) );
}

// Exercises the production handoff after site selection, without input hooks,
// debug material grants or manually manufacturing a partial construction.
TEST_CASE( "fp3d_confirmed_table_site_consumes_native_materials_and_finishes_activity",
           "[fp3d][construction][start]" )
{
    override_option scaling( "CONSTRUCTION_SCALING", "100" );
    prepare_table_site();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto origin = you.pos_bub( here );
    const auto p = origin + tripoint_rel_ms::north;
    const construction_str_id project( "constr_table" );
    REQUIRE( project.is_valid() );
    const fp3d_targeting::target target{ you.pos_abs(), here.get_abs( p ),
                                         fp3d_targeting::kind::terrain, here.ter( p ).id().str() };
    REQUIRE( fp3d_construction::preview_allowed( you, here, project.obj(), target ) );
    const auto ghost = fp3d_construction::terrain_preview( project.obj(), target.position );
    REQUIRE( ghost );
    REQUIRE( ghost->furniture );
    const auto clock = calendar::turn;
    REQUIRE( fp3d_construction::start( project, target, 1 ) );
    REQUIRE( here.partial_con_at( p ) );
    CHECK( here.partial_con_at( p )->furniture_turns == 1 );
    const tripoint_sm_ms local( 3, 4, p.z() );
    submap construction_submap;
    construction_submap.set_furn( local.xy(), furn_str_id::NULL_ID() );
    construction_submap.partial_constructions.emplace( local, *here.partial_con_at( p ) );
    std::ostringstream saved;
    JsonOut saved_json( saved );
    saved_json.start_object();
    construction_submap.store( saved_json );
    saved_json.end_object();
    const JsonObject saved_submap = json_loader::from_string( saved.str() ).get_object();
    saved_submap.allow_omitted_members();
    submap restored;
    restored.load( saved_submap.get_member( "partial_constructions" ), "partial_constructions", 0 );
    CHECK( restored.partial_constructions.at( local ).furniture_turns == 1 );
    const auto &components = here.partial_con_at( p )->components;
    CHECK( here.partial_con_at( p )->id == project.obj().id );
    CHECK( amount( components, "2x4" ) == 4 );
    CHECK( amount( components, "wood_panel" ) == 1 );
    CHECK( amount( components, "nail" ) == 8 );
    CHECK( amount( here.i_at( origin ), "2x4" ) == 0 );
    CHECK( amount( here.i_at( origin ), "wood_panel" ) == 0 );
    CHECK( amount( here.i_at( origin ), "nail" ) == 0 );
    CHECK( amount( here.i_at( origin ), "hammer" ) == 1 );
    CHECK( amount( here.i_at( origin ), "saw" ) == 1 );
    CHECK( you.activity.id() == activity_id( "ACT_BUILD" ) );
    CHECK( you.activity.placement == target.position );
    CHECK( calendar::turn == clock );
    CHECK( here.furn( p ) == furn_str_id::NULL_ID() );
    // Repeated confirmation cannot submit the same materials or another job.
    CHECK_FALSE( fp3d_construction::start( project, target ) );
    REQUIRE( here.partial_con_at( p ) );
    CHECK( amount( here.partial_con_at( p )->components, "nail" ) == 8 );
    int spent = 0;
    int ticks = 0;
    while( you.activity && ticks < 10000 ) {
        you.set_moves( 100 );
        you.activity.do_turn( you );
        spent += 100 - you.get_moves();
        calendar::turn += 1_seconds;
        ++ticks;
    }
    CHECK( spent > 0 );
    CHECK( ticks > 1 );
    CHECK( ticks < 10000 );
    CHECK( you.activity.is_null() );
    CHECK_FALSE( here.partial_con_at( p ) );
    CHECK( here.furn( p ) == furn_str_id( "f_table" ) );
    CHECK( you.pos_bub( here ) == origin );
    CHECK( amount( here.i_at( origin ), "hammer" ) == 1 );
    CHECK( amount( here.i_at( origin ), "saw" ) == 1 );
    fp3d_snapshot::prepare_view( you, here );
    const auto scene = fp3d_snapshot::capture( you, here );
    const auto built = std::find_if( scene.cells.begin(), scene.cells.end(), [&]( const auto &entry ) {
        return entry.position == target.position;
    } );
    REQUIRE( built != scene.cells.end() );
    REQUIRE( built->furniture );
    CHECK( built->furniture->id == ghost->furniture->id );
    CHECK( built->furniture->shape == ghost->furniture->shape );
    CHECK( built->furniture_turns == 1 );
    CHECK( here.furniture_turns( p ) == 1 );
    REQUIRE( here.furn_set( p, furn_str_id::NULL_ID() ) );
    CHECK( here.furniture_turns( p ) == 0 );
}

TEST_CASE( "fp3d_start_accepts_a_native_furniture_stage_and_consumes_its_mattress",
           "[fp3d][construction][start]" )
{
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto origin = you.pos_bub( here );
    const auto p = origin + tripoint_rel_ms::north;
    here.furn_set( p, furn_str_id( "f_bed_frame" ) );
    here.add_item_or_charges( origin, item( itype_id( "mattress" ) ) );
    fp3d_snapshot::prepare_view( you, here );
    const fp3d_targeting::target target{ you.pos_abs(), here.get_abs( p ),
                                         fp3d_targeting::kind::furniture, "f_bed_frame" };
    REQUIRE( fp3d_construction::start( construction_str_id( "constr_finish_bed" ), target ) );
    REQUIRE( here.partial_con_at( p ) );
    CHECK( amount( here.partial_con_at( p )->components, "mattress" ) == 1 );
    CHECK( amount( here.i_at( origin ), "mattress" ) == 0 );
    int ticks = 0;
    while( you.activity && ticks < 10000 ) {
        you.set_moves( 100 );
        you.activity.do_turn( you );
        calendar::turn += 1_seconds;
        ++ticks;
    }
    CHECK( ticks > 1 );
    CHECK( ticks < 10000 );
    CHECK( you.activity.is_null() );
    CHECK_FALSE( here.partial_con_at( p ) );
    CHECK( here.furn( p ) == furn_str_id( "f_bed" ) );
}

TEST_CASE( "fp3d_start_rejects_changed_sites_and_stale_material_caches_before_consumption",
           "[fp3d][construction][start]" )
{
    prepare_table_site();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto origin = you.pos_bub( here );
    const auto p = origin + tripoint_rel_ms::north;
    construction_str_id project( "constr_table" );
    fp3d_targeting::target target{ you.pos_abs(), here.get_abs( p ),
                                   fp3d_targeting::kind::terrain, here.ter( p ).id().str() };
    REQUIRE( fp3d_construction::preview_allowed( you, here, project.obj(), target ) );
    SECTION( "required knowledge was lost" ) {
        you.set_knowledge_level( skill_id( "fabrication" ), 0 );
    }
    SECTION( "the hammer was removed after the preview cached inventory" ) {
        for( auto it = here.i_at( origin ).begin(); it != here.i_at( origin ).end(); ++it ) {
            if( it->typeId() == itype_id( "hammer" ) ) {
                here.i_rem( origin, it );
                break;
            }
        }
    }
    SECTION( "materials were removed without invalidating the preview cache" ) {
        here.i_clear( origin );
    }
    SECTION( "terrain identity changed" ) {
        here.ter_set( p, ter_str_id( "t_wall" ) );
    }
    SECTION( "the target is too far" ) {
        target.position += tripoint_rel_ms( 0, -3, 0 );
    }
    SECTION( "the target is on another level" ) {
        target.position += tripoint_rel_ms::above;
    }
    SECTION( "the player's captured origin changed" ) {
        target.origin += tripoint_rel_ms::east;
    }
    SECTION( "the player cannot build on their own tile" ) {
        target.position = you.pos_abs();
        target.id = here.ter( origin ).id().str();
    }
    SECTION( "the scene is now dark even if 3D still displays it" ) {
        set_time( calendar::turn_zero + 1_hours );
        fp3d_snapshot::prepare_view( you, here );
        REQUIRE( you.fine_detail_vision_mod() >= 4 );
    }
    SECTION( "the project no longer exists" ) {
        project = construction_str_id( "fp3d_missing_project" );
    }
    const auto engine = rng_get_engine();
    const auto clock = calendar::turn;
    const auto moves = you.get_moves();
    const auto items = here.i_at( origin ).size();
    const auto terrain = here.ter( p );
    CAPTURE( project.str(), target.position, target.origin, target.id,
             you.get_knowledge_level( skill_id( "fabrication" ) ), you.fine_detail_vision_mod(), items );
    CHECK_FALSE( fp3d_construction::start( project, target ) );
    CHECK( rng_get_engine() == engine );
    CHECK( calendar::turn == clock );
    CHECK( you.get_moves() == moves );
    CHECK( here.i_at( origin ).size() == items );
    CHECK( here.ter( p ) == terrain );
    CHECK_FALSE( here.partial_con_at( p ) );
    CHECK( you.activity.is_null() );
}
#endif
