#if defined(_WIN32) && defined(TILES) && defined(ENABLE_FP3D)

#include <algorithm>
#include <chrono>
#include <utility>

#include "avatar.h"
#include "cata_catch.h"
#include "cata_scope_helpers.h"
#include "craft_command.h"
#include "creature_tracker.h"
#include "fp3d_crafting.h"
#include "fp3d_peer_inventory.h"
#include "game.h"
#include "inventory.h"
#include "item.h"
#include "map.h"
#include "map_helpers.h"
#include "map_selector.h"
#include "options_helpers.h"
#include "player_helpers.h"
#include "realtime_craft_choices.h"
#include "realtime_player_simulation.h"
#include "recipe.h"
#include "scent_map.h"
#include "skill.h"
#include "timed_event.h"
#include "uilist.h"
#include "weather.h"
#include "weather_type.h"

TEST_CASE( "live_craft_choice_rechecks_materials_before_starting", "[craft_choices][fp3d][crafting]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    scoped_weather_override clear( WEATHER_CLEAR );
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms start( 65, 65, 0 );
    const auto adjacent = start + point::east;
    const bool bench = GENERATE( false, true );
    const auto workstation = start + point::west;
    if( bench ) {
        here.furn_set( workstation, furn_str_id( "f_workbench" ) );
    }
    you.setpos( here, start );
    you.set_skill_level( skill_id( "tailor" ), 10 );
    const recipe_id recipe( "string_36" );
    you.learn_recipe( &*recipe );
    const itype_id cord( "string_6" );
    const itype_id thread( "thread" );
    for( int i = 0; i < 6; ++i ) {
        REQUIRE_FALSE( here.add_item( start, item( cord ) ).is_null() );
    }
    REQUIRE_FALSE( here.add_item( adjacent, item( thread, calendar::turn, 300 ) ).is_null() );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    const auto count = [&]( const tripoint_bub_ms &tile, const itype_id &id ) {
        int total = 0;
        for( const item &entry : here.i_at( tile ) ) {
            if( entry.typeId() == id ) {
                total += entry.count();
            }
        }
        return total;
    };
    const int action = GENERATE( -1, 0, 1, 2 );
    CAPTURE( action, bench );
    int prompts = 0;
    std::string error;
    const auto attempt = [&] {
        return fp3d_crafting::start( you, recipe, 1, error,
                                      bench ? std::make_optional( workstation ) : std::nullopt );
    };
    CHECK_FALSE( attempt() ); // No interactive menu during an automated operation.
    REQUIRE( count( start, cord ) == 6 );
    REQUIRE( count( adjacent, thread ) == 300 );
    const bool started = craft_choices::run( you, attempt, [&]( uilist &menu ) {
        ++prompts;
        CHECK_FALSE( craft_choices::current( you ) );
        REQUIRE( menu.entries.size() == 2 );
        CHECK( count( start, cord ) == 6 );
        CHECK( count( adjacent, thread ) == 300 );
        if( action == 2 ) {
            here.i_clear( adjacent );
            return 1;
        }
        return action;
    } );
    CAPTURE( error );
    CHECK( prompts == 1 );
    CHECK_FALSE( craft_choices::current( you ) );
    CHECK( started == ( action == 0 || action == 1 ) );
    CHECK( ( you.activity.id() == activity_id( "ACT_CRAFT" ) ) == started );
    if( bench && started ) {
        const auto stock = here.i_at( workstation );
        REQUIRE( stock.size() == 1 );
        CHECK( stock.begin()->is_craft() );
    }
    CHECK( count( start, cord ) == ( action == 0 ? 0 : 6 ) );
    CHECK( count( adjacent, thread ) == ( action == 1 || action == 2 ? 0 : 300 ) );
}

TEST_CASE( "live_tool_choice_does_not_consume_charges_while_selecting", "[craft_choices]" )
{
    using namespace realtime;
    clear_avatar();
    clear_map();
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    map &here = get_map();
    avatar &you = get_avatar();
    const auto tile = you.pos_bub( here );
    const std::vector<tool_comp> tools{
        { itype_id( "thread" ), 2 }, { itype_id( "duct_tape" ), 3 }
    };
    for( const auto &tool : tools ) {
        REQUIRE_FALSE( here.add_item( tile, item( tool.type, calendar::turn, 10 ) ).is_null() );
    }
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    const int answer = GENERATE( -1, 0, 1 );
    int prompts = 0;
    comp_selection<tool_comp> chosen;
    const auto attempt = [&] {
        inventory nearby;
        nearby.form_from_map( tile, 1, &you );
        chosen = you.select_tool_component( tools, 1, nearby, true );
        return chosen.use_from != usage_from::cancel;
    };
    CHECK_FALSE( attempt() );
    const bool selected = craft_choices::run( you, attempt, [&]( uilist &menu ) {
        ++prompts;
        REQUIRE( menu.entries.size() == 2 );
        return answer;
    } );
    CHECK( prompts == 1 );
    CHECK( selected == ( answer >= 0 ) );
    if( answer >= 0 ) {
        CHECK( chosen.use_from == usage_from::map );
        CHECK( chosen.comp.type == tools[answer].type );
        CHECK( chosen.comp.count == tools[answer].count );
    }
    REQUIRE( here.i_at( tile ).size() == 2 );
    for( const auto &entry : here.i_at( tile ) ) {
        CHECK( entry.charges == 10 );
    }
}

TEST_CASE( "live_craft_choice_preserves_sources_and_rejects_reordered_options", "[craft_choices]" )
{
    using namespace realtime;
    clear_avatar();
    avatar &you = get_avatar();
    avatar other;
    const bool reorder = GENERATE( false, true );
    int prompts = 0;
    int commits = 0;
    const auto attempt = [&] {
        auto *plan = craft_choices::current( you );
        REQUIRE( plan );
        CHECK_FALSE( craft_choices::current( other ) );
        for( const std::string type : { "string_6", "thread" } ) {
            uilist menu;
            menu.addentry( "nearby" );
            menu.addentry( "carried" );
            craft_choices::options rows{
                { nullptr, usage_from::map, type, 1 },
                { nullptr, usage_from::player, type, 1 }
            };
            if( reorder && prompts == 2 ) {
                std::swap( rows[0], rows[1] );
            }
            const int answer = plan->choose( menu, rows );
            if( answer < 0 ) {
                return false;
            }
            CHECK( answer == ( type == "thread" ? 1 : 0 ) );
            if( !plan->confirm( rows[answer] ) ) {
                return false;
            }
        }
        ++commits;
        return true;
    };
    CHECK( craft_choices::run( you, attempt, [&]( uilist & ) { return prompts++; } ) == !reorder );
    CHECK( prompts == 2 );
    CHECK( commits == ( reorder ? 0 : 1 ) );
}

TEST_CASE( "guest_native_craft_choices_commit_only_the_current_offer",
           "[craft_choices][mp_craft_choices][direct_lobby]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    scoped_weather_override clear( WEATHER_CLEAR );
    map &here = get_map();
    auto &host = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    const auto supplies = origin + point::east;
    host.setpos( here, origin + tripoint_rel_ms( 3, 0, 0 ) );
    avatar guest, other;
    const player_id guest_id{ 2 };
    const player_id other_id{ 3 };
    const recipe_id recipe( "string_36" );
    const itype_id cord( "string_6" );
    const itype_id thread( "thread" );
    for( auto *actor : { &guest, &other } ) {
        actor->set_body();
        actor->normalize();
        actor->learn_recipe( &*recipe );
        actor->set_skill_level( skill_id( "tailor" ), 10 );
    }
    guest.setID( character_id( 75361 ) );
    other.setID( character_id( 75362 ) );
    guest.setpos( here, origin );
    other.setpos( here, supplies + point::east );
    here.ter_set( origin, ter_str_id( "t_floor" ) );
    here.ter_set( supplies, ter_str_id( "t_floor" ) );
    const int cords = GENERATE( 6, 12 );
    for( int i = 0; i < cords; ++i ) {
        REQUIRE_FALSE( here.add_item( origin, item( cord ) ).is_null() );
    }
    REQUIRE_FALSE( here.add_item( supplies, item( thread, calendar::turn, 300 ) ).is_null() );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation authority( *g, here, host, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    REQUIRE( authority.attach_guest( guest_id, guest, 0 ) );
    on_out_of_scope drop_guest( [&] { authority.detach_guest( guest_id ); } );
    REQUIRE( authority.attach_guest( other_id, other, 0 ) );
    on_out_of_scope drop_other( [&] { authority.detach_guest( other_id ); } );
    authority.set_room_work_clock( true );
    inventory_session server;
    inventory_snapshot client;
    REQUIRE( client.read( server.handle( guest, here, "open" ) ) );
    const auto request = []( inventory_session &session, avatar &who, map &where, const std::string &payload ) {
        session.next_request = {};
        return session.handle( who, where, payload );
    };
    const auto send = [&]() {
        return request( server, guest, here, std::exchange( client.pending, {} ) );
    };
    const auto ground = [&]( const tripoint_bub_ms &tile, const itype_id &type ) {
        int result = 0;
        for( const auto &it : here.i_at( tile ) ) {
            if( it.typeId() == type ) {
                result += it.count();
            }
        }
        return result;
    };
    client.recipe_request( recipe, 1, true, true );
    REQUIRE( client.read_craft_offer( send() ) );
    REQUIRE( client.craft_prompt_rows.size() == 2 );
    const auto index = [&]( const itype_id &id ) {
        const auto which = std::find_if( client.craft_prompt_rows.begin(), client.craft_prompt_rows.end(),
        [&]( const auto &row ) { return row.first.find( item::nname( id ) ) != std::string::npos; } );
        REQUIRE( which != client.craft_prompt_rows.end() );
        return static_cast<int>( which - client.craft_prompt_rows.begin() );
    };
    CHECK_FALSE( guest.activity );
    CHECK( ground( origin, cord ) == cords );
    CHECK( ground( supplies, thread ) == 300 );
    SECTION( "the workbench remembers only this actor's recipe and binds projects to the fixture" ) {
        const auto tile = origin + point::south;
        const auto pos = here.get_abs( tile );
        const furn_str_id table( "f_tourist_table" );
        here.ter_set( tile, ter_str_id( "t_floor" ) );
        here.furn_set( tile, table );
        here.build_map_cache( 0, true );
        here.update_visibility_cache( 0 );
        const auto browse = R"({"verb":"browse","workbench":true,"x":)" + std::to_string( pos.x() ) +
                            R"(,"y":)" + std::to_string( pos.y() ) + R"(,"z":0})";
        const auto read = [&]( const std::string &payload ) {
            inventory_snapshot menu;
            REQUIRE( menu.read( request( server, guest, here, payload ) ) );
            return menu;
        };
        const auto host_recipe = host.lastrecipe;
        auto bench = read( browse );
        REQUIRE( bench.bench );
        REQUIRE( bench.bench->portable );
        REQUIRE_FALSE( bench.bench->batch );
        if( cords == 6 ) {
            bench.bench_request( true );
            REQUIRE_FALSE( bench.pending.empty() );
            here.furn_set( tile, furn_str_id::NULL_ID() );
            here.furn_set( tile, table );
            CHECK_FALSE( read( bench.pending ).feedback.empty() );
            CHECK( here.furn( tile ).id() == table );
            bench = read( browse );
            bench.bench_request( true );
            REQUIRE_FALSE( read( bench.pending ).bench );
            CHECK_FALSE( here.has_furn( tile ) );
            CHECK( ground( tile, itype_id( "tourist_table" ) ) == 1 );
            CHECK_FALSE( read( bench.pending ).feedback.empty() );
            CHECK( ground( tile, itype_id( "tourist_table" ) ) == 1 );
        } else {
            bench.recipe_request( recipe, 1, true );
            REQUIRE( bench.read_craft_offer( request( server, guest, here, std::exchange( bench.pending, {} ) ) ) );
            bench.answer_craft( index( cord ) );
            const auto started = read( bench.pending );
            REQUIRE( guest.activity.id() == activity_id( "ACT_CRAFT" ) );
            REQUIRE( started.bench );
            CHECK( started.bench->last == recipe );
            CHECK( started.bench->batch == 1 );
            CHECK( ground( origin, cord ) == 6 );
            guest.cancel_activity();
            bench = read( browse );
            REQUIRE( bench.bench );
            REQUIRE( bench.bench->projects.size() == 1 );
            const auto project = bench.bench->projects.front();
            REQUIRE( server.items[project].pos_abs() == pos );
            other.setpos( here, tile + point::east );
            other.recalc_sight_limits();
            here.build_map_cache( 0, true );
            here.update_visibility_cache( 0 );
            inventory_session rival;
            inventory_snapshot rival_bench;
            REQUIRE( rival_bench.read( request( rival, other, here, browse ) ) );
            REQUIRE( rival_bench.bench );
            REQUIRE( rival_bench.bench->projects.size() == 1 );
            rival_bench.request( rival_bench.bench->projects.front(), "bench_resume" );
            bench.request( project, "bench_resume" );
            REQUIRE( read( bench.pending ).feedback.empty() );
            REQUIRE( guest.activity.id() == activity_id( "ACT_CRAFT" ) );
            inventory_snapshot blocked;
            REQUIRE( blocked.read( request( rival, other, here, rival_bench.pending ) ) );
            REQUIRE_FALSE( blocked.feedback.empty() );
            CHECK_FALSE( other.activity );
            CHECK( guest.activity.id() == activity_id( "ACT_CRAFT" ) );
            other.setpos( here, supplies + point::east );
            guest.cancel_activity();
            bench = read( browse );
            bench.bench_request( false );
            REQUIRE_FALSE( bench.pending.empty() );
            const auto restarted = read( bench.pending );
            INFO( restarted.feedback );
            REQUIRE( restarted.activity_started );
            REQUIRE( guest.activity.id() == activity_id( "ACT_CRAFT" ) );
            CHECK( ground( origin, cord ) == 0 );
            CHECK( ground( supplies, thread ) == 300 );
            CHECK( guest.activity.targets.front().pos_abs() == pos );
            guest.cancel_activity();
            CHECK_FALSE( read( bench.pending ).feedback.empty() );
            CHECK_FALSE( guest.activity );
        }
        CHECK( host.lastrecipe == host_recipe );
        CHECK_FALSE( host.activity );
        CHECK_FALSE( other.activity );
    }
    SECTION( "cancel does not use stock" ) {
        client.answer_craft( -1 );
        inventory_snapshot response;
        REQUIRE( response.read( send() ) );
        CHECK_FALSE( response.activity_started );
        CHECK_FALSE( guest.activity );
        CHECK( ground( origin, cord ) == cords );
        CHECK( ground( supplies, thread ) == 300 );
    }
    SECTION( "other session cannot commit and an accepted offer cannot replay" ) {
        inventory_session second;
        inventory_snapshot remote;
        REQUIRE( remote.read( second.handle( other, here, "open" ) ) );
        remote.recipe_request( recipe, 1, true );
        REQUIRE( remote.read_craft_offer( request( second, other, here, std::exchange( remote.pending, {} ) ) ) );
        CHECK( remote.craft_prompt_id != client.craft_prompt_id );
        client.answer_craft( index( thread ) );
        inventory_snapshot denied;
        REQUIRE( denied.read( request( second, other, here, client.pending ) ) );
        CHECK_FALSE( denied.activity_started );
        CHECK_FALSE( other.activity );
        CHECK( ground( supplies, thread ) == 300 );
        const std::string packet = client.pending;
        inventory_snapshot accepted;
        REQUIRE( accepted.read( send() ) );
        REQUIRE( accepted.activity_started );
        CHECK( ground( supplies, thread ) == 0 );
        CHECK( ground( origin, cord ) == cords );
        inventory_snapshot replay;
        REQUIRE( replay.read( request( server, guest, here, packet ) ) );
        CHECK_FALSE( replay.activity_started );
        CHECK( ground( origin, cord ) == cords );
    }
    SECTION( "a second player takes the selected supply before commit" ) {
        client.answer_craft( index( thread ) );
        item_location stock( map_cursor( supplies ), &*here.i_at( supplies ).begin() );
        REQUIRE( stock );
        other.i_add( *stock );
        stock.remove_item();
        inventory_snapshot response;
        REQUIRE( response.read( send() ) );
        CHECK_FALSE( response.activity_started );
        CHECK_FALSE( guest.activity );
        CHECK( ground( origin, cord ) == cords );
        CHECK( other.charges_of( thread ) == 300 );
    }
    SECTION( "repeat reuses the confirmed component and stops without substituting" ) {
        client.answer_craft( index( cord ) );
        inventory_snapshot response;
        REQUIRE( response.read( send() ) );
        REQUIRE( response.activity_started );
        for( int i = 0; i < cords / 6; ++i ) {
            REQUIRE( guest.activity.id() == activity_id( "ACT_CRAFT" ) );
            REQUIRE( guest.activity.targets.size() == 1 );
            item_location project = guest.activity.targets.front();
            REQUIRE( project );
            project->item_counter = 9999999;
            for( int tick = 0; project && guest.activity && tick < 40; ++tick ) {
                authority.step( 50ms, {} );
            }
            REQUIRE_FALSE( project );
        }
        CHECK_FALSE( guest.activity );
        CHECK( ground( origin, cord ) == 0 );
        CHECK( ground( supplies, thread ) == 300 );
    }
    CHECK_FALSE( host.activity );
}

#endif
