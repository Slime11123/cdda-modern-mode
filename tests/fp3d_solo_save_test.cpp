#if defined(_WIN32) && defined(TILES) && defined(ENABLE_FP3D)

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>

#include "avatar.h"
#include "bodypart.h"
#include "calendar.h"
#include "cata_catch.h"
#include "cata_path.h"
#include "cata_scope_helpers.h"
#include "creature_tracker.h"
#include "current_map.h"
#include "effect_on_condition.h"
#include "fp3d_crafting.h"
#include "fp3d_respawn.h"
#include "fp3d_spawn.h"
#include "game.h"
#include "global_vars.h"
#include "item.h"
#include "item_components.h"
#include "item_location.h"
#include "json.h"
#include "json_loader.h"
#include "lightmap.h"
#include "map.h"
#include "map_helpers.h"
#include "map_selector.h"
#include "mapbuffer.h"
#include "mapdata.h"
#include "mod_manager.h"
#include "monster.h"
#include "npc.h"
#include "omdata.h"
#include "options_helpers.h"
#include "overmapbuffer.h"
#include "path_info.h"
#include "player_helpers.h"
#include "realtime_craft_output.h"
#include "realtime_game_save.h"
#include "realtime_player_simulation.h"
#include "realtime_regions.h"
#include "realtime_saved_seat.h"
#include "realtime_vehicle.h"
#include "realtime_world_session.h"
#include "recipe.h"
#include "scent_map.h"
#include "skill.h"
#include "sounds.h"
#include "timed_event.h"
#include "units.h"
#include "veh_type.h"
#include "vehicle.h"
#include "vpart_position.h"
#include "weather.h"
#include "weather_gen.h"
#include "weather_type.h"
#include "worldfactory.h"
#include "zzip.h"

TEST_CASE( "realtime_daylight_reaches_the_work_site_without_rendering",
           "[simulation_mode][solo_light]" )
{
    using namespace std::chrono_literals;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    restore_on_out_of_scope restore_weather( get_weather() );
    clear_avatar();
    clear_map();
    on_out_of_scope reset( [] {
        clear_avatar();
        g->set_safe_mode( SAFE_MODE_ON );
        g->reset_light_level();
    } );
    map &area = get_map();
    avatar &who = get_avatar();
    const tripoint_bub_ms tile( 65, 65, 0 );
    who.setpos( area, tile );
    auto &weather = get_weather();
    weather.weather_id = WEATHER_CLEAR;
    weather.weather_override = WEATHER_CLEAR;
    weather.nextweather = calendar::turn_zero + 2_days;
    const bool dawn = GENERATE( true, false );
    const int day = GENERATE( 10, 50, 120 );
    const bool sleep = GENERATE( false, true );
    CAPTURE( dawn, day, sleep );
    // Find the first second on the other side of the native detail-vision
    // threshold. Use the solar model so the test does not assume a latitude.
    time_point start = dawn ? calendar::turn_zero : calendar::turn_zero + 12_hours;
    time_point end = start + 12_hours;
    const auto bright = []( const time_point &at ) {
        return sun_moon_light_at( at ) >= LIGHT_AMBIENT_LIT - 3.0f;
    };
    REQUIRE( bright( start ) != dawn );
    REQUIRE( bright( end ) == dawn );
    while( end - start > 1_seconds ) {
        const auto middle = start + ( end - start ) / 2;
        if( bright( middle ) == dawn ) {
            end = middle;
        } else {
            start = middle;
        }
    }
    set_time( end - 4_seconds );
    game::realtime_world_session session( *g, realtime::player_id{ 1 }, day );
    auto &sim = session.authority;
    REQUIRE( ( who.fine_detail_vision_mod() <= 4 ) != dawn );
    if( sleep ) {
        who.set_sleepiness( 400 );
        who.fall_asleep( 12_seconds );
    }
    for( int tick = 0; tick < 20; ++tick ) {
        sim.step( 50ms, {} );
        if( sleep && !who.in_sleep_state() ) {
            break;
        }
    }
    REQUIRE_FALSE( who.in_sleep_state() );
    if( sleep ) {
        REQUIRE( sim.time().action_time < 1s );
    }
    REQUIRE( calendar::turn >= end );
    CAPTURE( area.ambient_light_at( tile ), g->natural_light_level( 0 ),
             who.fine_detail_vision_mod() );
    CHECK( area.ambient_light_at( tile ) == Approx( g->natural_light_level( 0 ) ) );
    CHECK( ( who.fine_detail_vision_mod() <= 4 ) == dawn );
}

TEST_CASE( "realtime_local_temperature_follows_world_and_map_changes",
           "[simulation_mode][solo_thermal]" )
{
    using namespace std::chrono_literals;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    restore_on_out_of_scope restore_weather( get_weather() );
    restore_on_out_of_scope restore_new( g->new_game );
    clear_avatar();
    clear_map();
    set_time_to_day();
    g->new_game = false;
    avatar &who = get_avatar();
    map &area = get_map();
    const tripoint_bub_ms tile( 65, 65, 0 );
    who.setpos( area, tile );
    const auto site = who.pos_abs();
    const auto home = area.get_abs_sub();
    const auto east = site + point( SEEX, 0 );
    const auto home_delta = area.get_temperature_mod( tile );
    const auto east_delta = area.get_temperature_mod( area.get_bub( east ) );
    on_out_of_scope reset( [&] {
        who.setpos( site, false );
        if( area.get_abs_sub() != home ) {
            clear_creatures();
            g->load_map( home );
            g->reload_npcs();
        }
        area.set_temperature_mod( tile, home_delta );
        area.set_temperature_mod( area.get_bub( east ), east_delta );
        clear_map();
        clear_avatar();
        g->set_safe_mode( SAFE_MODE_ON );
    } );
    auto &weather = get_weather();
    weather.forced_temperature.reset();
    weather.weather_override = WEATHER_CLEAR;
    weather.set_nextweather( calendar::turn );
    game::realtime_world_session session( *g, realtime::player_id{ 1 }, 50 );
    auto &sim = session.authority;
    area.set_temperature_mod( tile, 0_C_delta );
    // Submaps store whole degrees Fahrenheit. These offsets are exactly
    // representable as both Celsius and Fahrenheit differences.
    area.set_temperature_mod( area.get_bub( east ), 10_C_delta );
    REQUIRE( units::to_celsius_delta( area.get_temperature_mod( area.get_bub( east ) ) ) == 10 );
    weather.temperature = units::from_celsius( -65 );
    weather.clear_temp_cache();
    const auto initial = weather.get_temperature( tile );
    REQUIRE( initial == weather.temperature );
    SECTION( "a submap temperature change also invalidates adjacent tiles" ) {
        const auto adjacent = tile + point::east;
        REQUIRE( weather.get_temperature( adjacent ) == initial );
        area.set_temperature_mod( tile, 5_C_delta );
        REQUIRE( units::to_celsius_delta( area.get_temperature_mod( adjacent ) ) == 5 );
        CHECK( weather.get_temperature( tile ) == initial + 5_C_delta );
        CHECK( weather.get_temperature( adjacent ) == initial + 5_C_delta );
        CHECK( weather.get_temperature( area.get_bub( east ) ) == initial + 10_C_delta );
    }
    SECTION( "new weather arrives between two one-second body passes" ) {
        weather.nextweather = calendar::turn + 1_seconds;
        sim.step( 50ms, {} );
        REQUIRE( weather.temperature != initial );
        CHECK( weather.get_temperature( tile ) == weather.temperature );
    }
    SECTION( "a submap shift reuses the same local coordinates for a different climate" ) {
        who.setpos( east, false );
        g->update_map( who );
        REQUIRE( who.pos_bub( area ) == tile );
        REQUIRE( area.get_abs( tile ) == east );
        CHECK( weather.get_temperature( tile ) == initial + 10_C_delta );
    }
    SECTION( "a full map load invalidates old local temperatures" ) {
        who.setpos( east, false );
        g->load_map( home + point::east );
        REQUIRE( area.get_abs( tile ) == east );
        CHECK( weather.get_temperature( tile ) == initial + 10_C_delta );
    }
}

TEST_CASE( "realtime_body_heat_and_evaporation_follow_one_native_second",
           "[simulation_mode][solo_thermal]" )
{
    using namespace std::chrono_literals;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    restore_on_out_of_scope restore_weather( get_weather() );
    clear_avatar();
    clear_map();
    on_out_of_scope reset( [] {
        clear_avatar();
        g->set_safe_mode( SAFE_MODE_ON );
    } );
    auto &who = get_avatar();
    who.setpos( get_map(), tripoint_bub_ms( 65, 65, 0 ) );
    auto &weather = get_weather();
    weather.weather_id = WEATHER_CLEAR;
    weather.nextweather = calendar::turn + 1_days;
    weather.windspeed = 0;
    weather.weather_precise->humidity = 50;
    const int day = GENERATE( 10, 50, 120 );
    const int air = GENERATE( -15, 40 );
    CAPTURE( day, air );
    weather.temperature = units::from_celsius( air );
    weather.weather_precise->temperature = weather.temperature;
    weather.forced_temperature = weather.temperature;
    const bodypart_id torso( "torso" );
    const auto initialize = [&] {
        who.set_all_parts_temp_cur( BODYTEMP_NORM );
        who.set_all_parts_temp_conv( BODYTEMP_NORM );
        who.set_all_parts_wetness( 0 );
        who.set_part_wetness( torso, 10 );
    };
    initialize();
    who.update_bodytemp();
    who.update_body_wetness( *weather.weather_precise );
    const auto expected = who.get_part_temp_cur( torso );
    REQUIRE( expected != BODYTEMP_NORM );
    initialize();
    game::realtime_world_session session( *g, realtime::player_id{ 1 }, day );
    auto &sim = session.authority;
    for( int i = 0; i < 19; ++i ) {
        sim.step( 50ms, {} );
    }
    CHECK( who.get_part_temp_cur( torso ) == BODYTEMP_NORM );
    CHECK( who.get_part_wetness( torso ) == 10 );
    sim.step( 50ms, {} );
    CHECK( units::to_celsius( who.get_part_temp_cur( torso ) ) ==
           Approx( units::to_celsius( expected ) ).margin( 0.0001 ) );
}

TEST_CASE( "realtime_frostbite_does_not_skip_ahead_during_a_short_sleep",
           "[simulation_mode][solo_thermal][sleep]" )
{
    using namespace std::chrono_literals;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    restore_on_out_of_scope restore_weather( get_weather() );
    clear_avatar();
    clear_map();
    on_out_of_scope reset( [] {
        clear_avatar();
        g->set_safe_mode( SAFE_MODE_ON );
    } );
    set_time( calendar::turn - time_past_midnight( calendar::turn ) + 1_days );
    auto &who = get_avatar();
    who.setpos( get_map(), tripoint_bub_ms( 65, 65, 0 ) );
    auto &weather = get_weather();
    weather.weather_id = WEATHER_CLEAR;
    weather.nextweather = calendar::turn + 1_days;
    weather.temperature = units::from_celsius( -30 );
    weather.forced_temperature = weather.temperature;
    weather.weather_precise->temperature = weather.temperature;
    weather.windspeed = 0;
    const bodypart_id hand( "hand_l" );
    const efftype_id frostbite( "frostbite" );
    const int day = GENERATE( 10, 50, 120 );
    CAPTURE( day );
    game::realtime_world_session session( *g, realtime::player_id{ 1 }, day );
    auto &sim = session.authority;
    who.set_part_temp_cur( hand, BODYTEMP_VERY_COLD );
    who.set_part_frostbite_timer( hand, 1799 );
    who.set_sleepiness( 400 );
    who.fall_asleep( 70_seconds );
    sim.step( 50ms, {} );
    REQUIRE( sim.sleep_rate() > 1 );
    for( int i = 1; i < 19; ++i ) {
        sim.step( 50ms, {} );
    }
    REQUIRE_FALSE( who.in_sleep_state() );
    REQUIRE( sim.sleep_rate() == 1 );
    REQUIRE( sim.time().calendar_elapsed >= 70s );
    REQUIRE( sim.time().action_time == 950ms );
    CHECK( who.get_part_frostbite_timer( hand ) == 1799 );
    CHECK_FALSE( who.has_effect( frostbite, hand ) );
    sim.step( 50ms, {} );
    // One native cold exposure pass at -30 C with no wind: -5 recovery,
    // +8 risk. This crosses the first threshold (1800) exactly once.
    CHECK( who.get_part_frostbite_timer( hand ) == 1802 );
    CHECK( who.get_effect_int( frostbite, hand ) == 1 );
}

TEST_CASE( "solo_work_keeps_its_deadline_between_simulations", "[solo_pace][realtime_single_work]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const activity_id delay( "ACT_DATA_HANDLING" );
    const int day = GENERATE( 30, 50, 90 );
    const bool longer = GENERATE( false, true );
    const int ticks = longer ? 120 : 40;
    CAPTURE( day, longer );
    std::optional<save_checkpoint> saved;
    std::string job;
    int elapsed = 0;
    // Reload in the middle, then once more with a single tick remaining.
    for( const int stop : { ticks / 2, ticks - 1, ticks } ) {
        if( saved ) {
            you.activity = player_activity();
            you.activity.deserialize( json_loader::from_string( job ).get_object() );
        }
        native_player_simulation sim( *g, here, you, get_creature_tracker(), get_weather(),
                                      get_timed_events(), get_scent(), player_id{ 1 }, day,
                                      saved ? &*saved : nullptr );
        sim.set_room_work_clock( true );
        if( !saved ) {
            you.assign_activity( delay, to_moves<int>( longer ? 1_minutes : 10_seconds ) );
        }
        const auto remaining = sim.estimated_activity_time();
        REQUIRE( remaining );
        CAPTURE( elapsed, remaining->count() );
        CHECK( *remaining == 50ms * ( ticks - elapsed ) );
        while( elapsed < stop ) {
            REQUIRE( you.activity.id() == delay );
            sim.step( 50ms, {} );
            ++elapsed;
        }
        if( stop < ticks ) {
            REQUIRE( you.activity );
            std::ostringstream clock_stream;
            JsonOut clock_json( clock_stream );
            sim.prepare_save().serialize( clock_json );
            saved = save_checkpoint::load( json_loader::from_string( clock_stream.str() ).get_object(), day );
            REQUIRE( saved );
            std::ostringstream activity_stream;
            JsonOut activity_json( activity_stream );
            you.activity.serialize( activity_json );
            job = activity_stream.str();
        }
    }
    CHECK_FALSE( you.activity );
}

TEST_CASE( "solo_saved_work_only_belongs_to_the_recorded_assignment",
           "[solo_pace][realtime_single_work]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const activity_id delay( "ACT_DATA_HANDLING" );
    save_checkpoint saved;
    {
        game::realtime_world_session session( *g, player_id{ 1 }, 50 );
        auto &sim = session.authority;
        // Use the second assignment. The new simulation will bind its first.
        you.assign_activity( delay, to_moves<int>( 10_seconds ) );
        sim.step( 50ms, {} );
        you.cancel_activity();
        you.backlog.clear();
        you.assign_activity( delay, to_moves<int>( 10_seconds ) );
        for( int tick = 0; tick < 27; ++tick ) {
            sim.step( 50ms, {} );
        }
        saved = sim.prepare_save();
        REQUIRE( saved.activity_pace );
        REQUIRE( saved.activity_pace->assignment == you.activity.realtime_work_id );
        REQUIRE( saved.activity_pace->assignment > 1 );
        REQUIRE( saved.activity_pace->age_ms == 1350 );
        REQUIRE( saved.activity_pace->paid_ms > 0 );
        REQUIRE( saved.activity_move_credit > 0 );
    }
    bool resume = false;
    bool credit = false;
    SECTION( "rebind to the new local id" ) {
        resume = true;
        credit = true;
    }
    SECTION( "old saves have fractional work but no minimum timer" ) {
        saved.activity_pace.reset();
        credit = true;
    }
    SECTION( "same type and identical move counts but a different assignment" ) {
        you.activity.realtime_work_id = 1;
    }
    SECTION( "replaced task with a different total" ) {
        ++you.activity.moves_total;
    }
    SECTION( "the timer is outside the minimum interval" ) {
        saved.activity_pace->age_ms = 2001;
    }
    SECTION( "a negative payment cannot create time" ) {
        saved.activity_pace->paid_ms = -1;
    }
    SECTION( "a damaged duration cannot overflow the per-step calculation" ) {
        saved.activity_pace->nominal_ms = std::numeric_limits<std::int64_t>::max();
    }
    SECTION( "an incomplete record cannot impersonate an old save" ) {
        std::ostringstream stream;
        JsonOut json( stream );
        saved.serialize( json );
        std::string text = stream.str();
        const auto key = text.find( "paid_ms" );
        REQUIRE( key != std::string::npos );
        text.replace( key, 7, "missing" );
        const auto broken = save_checkpoint::load( json_loader::from_string( text ).get_object(), 50 );
        REQUIRE( broken );
        saved = *broken;
    }
    native_player_simulation restored( *g, here, you, get_creature_tracker(), get_weather(),
                                       get_timed_events(), get_scent(), player_id{ 1 }, 50, &saved );
    restored.set_room_work_clock( true );
    CHECK( restored.estimated_activity_time() == ( resume ? 650ms : 2s ) );
    CHECK( restored.checkpoint().activity_move_credit == ( credit ? saved.activity_move_credit : 0 ) );
    if( resume ) {
        const auto again = restored.prepare_save();
        REQUIRE( again.activity_pace );
        CHECK( again.activity_pace->assignment == you.activity.realtime_work_id );
        CHECK( again.activity_pace->assignment != saved.activity_pace->assignment );
        CHECK( again.activity_pace->paid_ms == saved.activity_pace->paid_ms );
    }
}

TEST_CASE( "solo_respawn_checks_live_bodies_before_committing", "[solo_respawn][simulation_mode]" )
{
    using namespace fp3d_multiplayer;
    clear_avatar();
    clear_map();
    map &area = get_map();
    avatar &who = get_avatar();
    const tripoint_bub_ms tile( 65, 65, 0 );
    who.setpos( area, tile );
    const auto origin = who.pos_abs();
    const auto id = who.getID();
    const realtime::player_id local{ 1 };
    on_out_of_scope cleanup( [&] {
        if( awaiting_respawn( who ) ) {
            recover_for_respawn( who );
        }
        clear_map();
        clear_avatar();
        g->set_safe_mode( SAFE_MODE_ON );
    } );
    realtime::native_player_simulation sim( *g, area, who, get_creature_tracker(), get_weather(),
                                            get_timed_events(), get_scent(), local, 50 );
    const itype_id apple( "apple" );
    SECTION( "only the death tile is safe on two consecutive deaths" ) {
        const bool keep = GENERATE( false, true );
        for( const auto &p : area.points_in_radius( tile, 3, 0 ) ) {
            if( p != tile ) {
                area.ter_set( p, ter_id( "t_wall" ) );
            }
        }
        CHECK_FALSE( safe_spawn( origin, {} ) );
        for( int death = 1; death <= 2; ++death ) {
            if( !keep || death == 1 ) {
                who.set_wielded_item( item( apple ) );
            }
            who.set_part_hp_cur( bodypart_id( "torso" ), 0 );
            REQUIRE( settle_death( who, area, keep ) );
            REQUIRE( settle_death( who, area, keep ) );
            CHECK( area.i_at( tile ).size() == static_cast<size_t>( keep ? 0 : death ) );
            CHECK_FALSE( find_respawn( area, origin, { origin } ) );
            REQUIRE( find_respawn( area, origin, {} ) == origin );
            REQUIRE( sim.respawn_player( local, origin ) );
            CHECK_FALSE( sim.respawn_player( local, origin ) );
            CHECK( who.getID() == id );
            CHECK( who.has_amount( apple, 1 ) == keep );
            CHECK_FALSE( awaiting_respawn( who ) );
            CHECK_FALSE( safe_spawn( origin, {} ) );
        }
    }
    SECTION( "a body enters from an adjacent cell after the offer" ) {
        const bool use_npc = GENERATE( false, true );
        const bool diagonal = GENERATE( false, true );
        const auto target = tile + point( 3, 0 );
        const auto next = target + point( 1, diagonal ? 1 : 0 );
        const auto goal = area.get_abs( target );
        Creature &other = use_npc ?
                          static_cast<Creature &>( spawn_npc( next.xy(), "test_talker" ) ) :
                          static_cast<Creature &>( spawn_test_monster( "mon_zombie", next ) );
        who.set_wielded_item( item( apple ) );
        who.set_part_hp_cur( bodypart_id( "torso" ), 0 );
        REQUIRE( settle_death( who, area, true ) );
        REQUIRE( find_respawn( area, goal, {} ) == goal );
        other.set_realtime_tile_position( 0.05, diagonal ? 0.05 : 0.5 );
        CHECK_FALSE( safe_spawn( goal, {} ) );
        const auto alternate = find_respawn( area, goal, {} );
        REQUIRE( alternate );
        CHECK( *alternate != goal );
        const auto position = sim.player_position();
        REQUIRE_FALSE( sim.respawn_player( local, goal ) );
        CHECK( sim.player_position() == position );
        CHECK( who.pos_abs() == origin );
        CHECK( awaiting_respawn( who ) );
        CHECK( who.is_dead_state() );
        CHECK( who.has_amount( apple, 1 ) );
        other.set_realtime_tile_position( 0.125, diagonal ? 0.05 : 0.5 );
        REQUIRE( sim.respawn_player( local, goal ) );
        CHECK( who.pos_abs() == goal );
        CHECK_FALSE( awaiting_respawn( who ) );
        CHECK( who.has_amount( apple, 1 ) );
    }
}

TEST_CASE( "solo_death_keeps_world_time_but_releases_old_player_actions",
           "[solo_respawn][simulation_mode]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    using namespace std::chrono_literals;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_avatar();
    clear_map();
    set_time_to_day();
    map &area = get_map();
    avatar &who = get_avatar();
    const tripoint_bub_ms bank( 65, 65, 0 );
    who.setpos( area, bank );
    const auto origin = who.pos_abs();
    on_out_of_scope cleanup( [&] {
        if( awaiting_respawn( who ) ) {
            recover_for_respawn( who );
        }
        clear_map();
        clear_avatar();
        g->set_safe_mode( SAFE_MODE_ON );
    } );
    const player_id local{ 1 };
    save_checkpoint saved;
    saved.day_minutes = 50;
    SECTION( "only the dead player's morale waits and only exposure is cleared on revival" ) {
        const bool keep = GENERATE( false, true );
        CAPTURE( keep );
        game::realtime_world_session session( *g, local, 50 );
        auto &sim = session.authority;
        npc &witness = spawn_npc( ( bank + point::east ).xy(), "test_talker" );
        const morale_type good( "morale_feeling_good" );
        const morale_type cold( "morale_cold" );
        const morale_type hot( "morale_hot" );
        const morale_type wet( "morale_wet" );
        who.add_morale( good, 7, 7, 59_seconds, 59_seconds, true );
        witness.add_morale( good, 7, 7, 59_seconds, 59_seconds, true );
        REQUIRE( who.has_morale( good ) == 7 );
        REQUIRE( witness.has_morale( good ) == 7 );
        for( const auto &type : { cold, hot, wet } ) {
            who.add_morale( type, -10, -10, 5_minutes, 4_minutes, true );
        }
        who.set_part_hp_cur( bodypart_id( "torso" ), 0 );
        REQUIRE( settle_death( who, area, keep ) );
        const auto before = calendar::turn;
        calendar::turn += 1_minutes;
        g->advance_realtime_calendar( before );
        CHECK( witness.has_morale( good ) == 0 );
        CHECK( who.has_morale( good ) == 7 );
        REQUIRE( sim.respawn_player( local, origin ) );
        for( const auto &type : { cold, hot, wet } ) {
            CAPTURE( type.str() );
            CHECK( who.has_morale( type ) == 0 );
        }
        CHECK( who.has_morale( good ) == 7 );
        calendar::turn += 1_minutes;
        g->advance_realtime_calendar( before + 1_minutes );
        CHECK( who.has_morale( good ) == 0 );
    }
    SECTION( "old movement cooldown and stride cannot block the first step after reload" ) {
        saved.next_escape_ms = 5000;
        saved.distance_since_footstep = 0.95;
        saved.stamina_effort = 90;
        who.set_part_hp_cur( bodypart_id( "torso" ), 0 );
        REQUIRE( settle_death( who, area, true ) );
        native_player_simulation sim( *g, area, who, get_creature_tracker(), get_weather(),
                                      get_timed_events(), get_scent(), local, 50, &saved );
        REQUIRE( sim.respawn_player( local, origin ) );
        const auto fresh = sim.checkpoint();
        CHECK( fresh.next_escape_ms == 0 );
        CHECK( fresh.distance_since_footstep == 0.0 );
        CHECK( fresh.stamina_effort == 0.0 );
        const auto start = sim.player_position();
        local_transport transport;
        game_session session( sim, transport );
        player_command move;
        move.sequence = 1;
        move.movement.x = 1.0;
        REQUIRE( session.submit( local, move ) );
        session.step( 50ms );
        CHECK( sim.player_position().x > start.x );
    }
    SECTION( "a previous decision to swim does not carry over" ) {
        const auto water = bank + tripoint_rel_ms::east;
        area.ter_set( water, ter_str_id( "t_water_dp" ) );
        native_player_simulation sim( *g, area, who, get_creature_tracker(), get_weather(),
                                      get_timed_events(), get_scent(), local, 50 );
        local_transport transport;
        game_session session( sim, transport );
        player_command move;
        move.movement.x = 1.0;
        const auto approach_water = [&]() -> std::optional<tripoint_abs_ms> {
            ++move.sequence;
            REQUIRE( session.submit( local, move ) );
            for( int i = 0; i < 18; ++i ) {
                session.step( 50ms );
                if( const auto request = sim.take_water_request() ) {
                    return request;
                }
            }
            return std::nullopt;
        };
        const auto request = approach_water();
        REQUIRE( request == area.get_abs( water ) );
        sim.answer_water_request( *request, GENERATE( true, false ) );
        who.set_part_hp_cur( bodypart_id( "torso" ), 0 );
        REQUIRE( settle_death( who, area, true ) );
        REQUIRE( sim.respawn_player( local, origin ) );
        CHECK( approach_water() == request );
        CHECK( who.pos_abs() == origin );
    }
    SECTION( "bulk damage and recovery invalidate cached vitality within the same tick" ) {
        native_player_simulation sim( *g, area, who, get_creature_tracker(), get_weather(),
                                      get_timed_events(), get_scent(), local, 50 );
        REQUIRE_FALSE( who.is_dead_state() );
        who.set_all_parts_hp_cur( 0 );
        CHECK( who.is_dead_state() );
        who.set_all_parts_hp_to_max();
        CHECK_FALSE( who.is_dead_state() );
    }
    SECTION( "waiting does not silence other listeners or stop rain on the map" ) {
        scoped_weather_override rain( weather_type_id( "rain" ) );
        native_player_simulation sim( *g, area, who, get_creature_tracker(), get_weather(),
                                      get_timed_events(), get_scent(), local, 50 );
        npc &listener = spawn_npc( ( bank + point::east ).xy(), "test_talker" );
        on_out_of_scope reset( [&] {
            sounds::reset_sounds();
            get_scent().set( bank, 0 );
            who.volume = 0;
        } );
        who.set_underwater( true );
        who.set_part_hp_cur( bodypart_id( "torso" ), 0 );
        REQUIRE( settle_death( who, area, true ) );
        get_scent().set( bank, 10 );
        handle_realtime_weather( get_weather(), area, who, calendar::turn - 30_seconds );
        CHECK( get_scent().get( bank ) == 9 );
        sounds::reset_sounds();
        who.volume = listener.volume = 0;
        sounds::sound( bank, 36, sounds::sound_t::movement, "footsteps", true );
        sounds::process_realtime_listeners( *g, who );
        CHECK( listener.volume > 0 );
        CHECK( who.volume == 0 );
        REQUIRE( sim.respawn_player( local, origin ) );
        sounds::process_realtime_listeners( *g, who );
        CHECK( who.volume == 0 );
        sounds::sound( bank, 36, sounds::sound_t::movement, "footsteps", true );
        sounds::process_realtime_listeners( *g, who );
        CHECK( who.volume > 0 );
    }
    SECTION( "the world still clears dead monsters while the player waits" ) {
        auto &creatures = get_creature_tracker();
        monster &other = spawn_test_monster( "mon_zombie", bank + point( 4, 0 ) );
        native_player_simulation sim( *g, area, who, creatures, get_weather(),
                                      get_timed_events(), get_scent(), local, 50 );
        who.set_part_hp_cur( bodypart_id( "torso" ), 0 );
        who.die( &area, &other );
        REQUIRE( who.is_dead_state() );
        other.set_hp( 0 );
        sim.step( 50ms, {} );
        REQUIRE( who.get_killer() == &other );
        REQUIRE( creatures.get_monsters_list().size() == 1 );
        REQUIRE( settle_death( who, area, true ) );
        who.oxygen = 1;
        who.set_stamina( 20 );
        const auto before = calendar::turn;
        local_transport transport;
        game_session session( sim, transport );
        bool executed = false;
        sim.stage_local_interaction( 1, [&]( avatar &, map & ) { executed = true; } );
        player_command action;
        action.sequence = 1;
        action.local_interaction = true;
        REQUIRE( session.submit( local, action ) );
        session.step( 50ms );
        CHECK_FALSE( executed );
        for( int i = 0; i < 19; ++i ) {
            sim.step( 50ms, {} );
        }
        CHECK( calendar::turn > before );
        CHECK( who.is_dead_state() );
        CHECK( awaiting_respawn( who ) );
        CHECK( who.get_killer() == nullptr );
        CHECK( creatures.get_monsters_list().empty() );
        CHECK( who.oxygen == 1 );
        CHECK( who.get_stamina() == 20 );
        REQUIRE( sim.respawn_player( local, origin ) );
        CHECK( who.oxygen == who.get_oxygen_max() );
        CHECK( who.get_stamina() == who.get_stamina_max() );
    }
}

TEST_CASE( "solo_respawn_rechecks_residents_after_loading_the_destination",
           "[solo_respawn][simulation_mode]" )
{
    using namespace fp3d_multiplayer;
    clear_avatar();
    clear_map();
    map &area = get_map();
    avatar &who = get_avatar();
    who.setpos( area, tripoint_bub_ms( 65, 65, 0 ) );
    const auto home = area.get_abs_sub();
    const auto site = who.pos_abs();
    const auto origin = site + point( 2 * MAPSIZE_X, 0 );
    const auto alternate = origin + point( 3, 0 );
    character_id resident;
    on_out_of_scope cleanup( [&] {
        if( resident.is_valid() ) {
            g->remove_npc( resident );
            overmap_buffer.remove_npc( resident );
        }
        if( awaiting_respawn( who ) ) {
            recover_for_respawn( who );
        }
        who.setpos( site, false );
        if( area.get_abs_sub() != home ) {
            clear_creatures();
            g->load_map( home );
            g->reload_npcs();
        }
        clear_map();
        clear_avatar();
        g->set_safe_mode( SAFE_MODE_ON );
    } );
    const realtime::player_id local{ 1 };
    game::realtime_world_session session( *g, local, 50 );
    auto &sim = session.authority;
    who.set_wielded_item( item( itype_id( "apple" ) ) );
    who.set_part_hp_cur( bodypart_id( "torso" ), 0 );
    REQUIRE( settle_death( who, area, true ) );
    {
        auto view = realtime::region_for( area, origin );
        REQUIRE( view );
        const swap_map context( *view );
        const auto center = view->get_bub( origin );
        for( const auto &p : view->points_in_radius( center, 3, 0 ) ) {
            view->furn_set( p, furn_id( "f_null" ) );
            view->ter_set( p, p == center || view->get_abs( p ) == alternate ?
                           ter_id( "t_pavement" ) : ter_id( "t_wall" ) );
        }
        REQUIRE( safe_spawn( origin, {} ) );
        REQUIRE( safe_spawn( alternate, {} ) );
        resident = view->place_npc( center.xy(), npc_template_id( "test_talker" ) );
    }
    const auto person = overmap_buffer.find_npc( resident );
    REQUIRE( person );
    REQUIRE_FALSE( person->is_active() );
    const auto proposal = find_respawn( area, origin, {} );
    REQUIRE( proposal == origin );
    const auto nearby = realtime::respawn_search::near_solo_origin;
    const auto position = sim.player_position();
    SECTION( "an exact reservation cannot move to another tile" ) {
        REQUIRE_FALSE( sim.respawn_player( local, *proposal ) );
    }
    SECTION( "a full destination can be retried without losing the character" ) {
        {
            auto view = realtime::region_for( area, origin );
            REQUIRE( view );
            const swap_map context( *view );
            view->ter_set( view->get_bub( alternate ), ter_id( "t_wall" ) );
        }
        REQUIRE_FALSE( sim.respawn_player( local, origin, nearby ) );
        auto view = realtime::region_for( area, origin );
        REQUIRE( view );
        const swap_map context( *view );
        view->ter_set( view->get_bub( alternate ), ter_id( "t_pavement" ) );
    }
    SECTION( "a free alternative is selected on the first attempt" ) {
        REQUIRE( person->pos_abs() == origin );
    }
    CHECK( sim.player_position() == position );
    CHECK( who.pos_abs() == site );
    CHECK( area.inbounds( site ) );
    CHECK( awaiting_respawn( who ) );
    CHECK( who.is_dead_state() );
    CHECK( who.has_amount( itype_id( "apple" ), 1 ) );
    CHECK_FALSE( person->is_active() );
    REQUIRE( sim.respawn_player( local, origin, nearby ) );
    CHECK( person->is_active() );
    CHECK( person->pos_abs() == origin );
    CHECK( who.pos_abs() == alternate );
    CHECK( area.inbounds( who.pos_abs() ) );
    CHECK_FALSE( awaiting_respawn( who ) );
    CHECK( who.has_amount( itype_id( "apple" ), 1 ) );
}

TEST_CASE( "solo_death_and_same_name_successor_survive_world_reopen",
           "[world][realtime][savegame][solo_respawn]" )
{
    const bool compressed = GENERATE( false, true );
    const bool keep = GENERATE( false, true );
    CAPTURE( compressed, keep );
    override_option compression( "WORLD_COMPRESSION2", compressed ? "true" : "false" );
    WORLD *world = world_generator->make_new_world( std::vector<mod_id>{} );
    REQUIRE( world );
    on_out_of_scope cleanup( [world]() {
        world_generator->delete_world( world->world_name, true );
    } );
    world->load_options( json_loader::from_string( R"([
        {"name":"WORLD_SIMULATION_MODE","value":"modern_realtime"},
        {"name":"WORLD_END","value":"delete"},
        {"name":"MULTIPLAYER_KEEP_INVENTORY","value":")" + std::string( keep ? "true" : "false" ) +
        R"("}])" ).get_array() );
    REQUIRE( world->save() );
    const auto directory = world->folder_path().get_unrelative_path();
    const auto path_for = [&]( const std::string &id ) {
        return directory / ( save_t::from_save_id( id ).base_path() + ".sav" );
    };
    const auto save_character = [&]( const avatar &who ) {
        realtime::pending_game_save save( path_for( who.get_save_id() ), compressed );
        REQUIRE( save.prepare( [&]( std::ostream &out ) {
            JsonOut json( out );
            json.start_object();
            json.member( "savegame_loading_version", 36 );
            json.member( "turn", 1 );
            for( const auto key : { "levx", "levy", "levz", "om_x", "om_y" } ) {
                json.member( key, 0 );
            }
            json.member( "player", who );
            json.end_object();
        }, []( std::ostream &out ) {
            out << R"({"next_mission_id":1,"next_npc_id":3,"factions":[]})";
        } ) );
        REQUIRE( save.commit() );
    };
    const auto load_character = [&]( avatar &who, const std::string &id ) {
        const auto path = path_for( id );
        REQUIRE( realtime::can_quickload( path, compressed ) );
        std::string data;
        if( compressed ) {
            auto archive = path;
            archive += zzip_suffix;
            const auto bytes = zzip::read_file( archive, path.filename(), {}, 16 * 1024 * 1024 );
            REQUIRE_FALSE( bytes.empty() );
            data.assign( reinterpret_cast<const char *>( bytes.data() ), bytes.size() );
        } else {
            std::ifstream file( path, std::ios::binary );
            std::ostringstream out;
            out << file.rdbuf();
            data = out.str();
        }
        const JsonObject record = json_loader::from_string( data ).get_object();
        record.allow_omitted_members();
        who.set_save_id( id );
        who.deserialize( record.get_object( "player" ) );
    };

    clear_map();
    map &area = get_map();
    const tripoint_bub_ms site( 65, 65, 0 );
    const std::string name = "幸存者";
    const itype_id apple( "apple" );
    avatar original;
    original.set_body();
    original.normalize();
    original.name = name;
    const auto first = area.get_abs( site ) + tripoint_rel_ms( -120, 55, -1 );
    original.setpos( first, false );
    fp3d_multiplayer::record_birth( original );
    REQUIRE( fp3d_multiplayer::remember_origin( world->folder_path(), first ) );
    original.setpos( area, site );
    original.set_wielded_item( item( apple ) );
    original.set_part_hp_cur( bodypart_id( "torso" ), 0 );
    REQUIRE( fp3d_multiplayer::settle_death( original, area,
             world->simulation_settings().keep_inventory_on_death ) );
    save_character( original );

    const auto next = realtime::new_character_save_id( *world, name );
    REQUIRE( next );
    REQUIRE( *next != name );
    avatar successor;
    successor.set_body();
    successor.normalize();
    successor.name = name;
    successor.set_save_id( *next );
    const auto second = area.get_abs( site ) + tripoint_rel_ms( 81, -24, 1 );
    successor.setpos( second, false );
    fp3d_multiplayer::record_birth( successor );
    successor.setpos( area, site );
    save_character( successor );

    WORLD reopened( world->world_name );
    REQUIRE( reopened.load_options() );
    reopened.refresh_character_saves();
    REQUIRE( reopened.world_saves.size() == 2 );
    REQUIRE( reopened.save_exists( save_t::from_save_id( name ) ) );
    REQUIRE( reopened.save_exists( save_t::from_save_id( *next ) ) );
    REQUIRE( reopened.simulation_settings().keep_inventory_on_death == keep );
    avatar waiting;
    load_character( waiting, name );
    CHECK( fp3d_multiplayer::restore_origin( waiting, world->folder_path() ) == first );
    REQUIRE( fp3d_multiplayer::awaiting_respawn( waiting ) );
    REQUIRE( fp3d_multiplayer::settle_death( waiting, area, keep ) );
    CHECK( area.i_at( site ).size() == ( keep ? 0 : 1 ) );
    REQUIRE( fp3d_multiplayer::recover_for_respawn( waiting ) );
    CHECK( waiting.has_amount( apple, 1 ) == keep );
    save_character( waiting );

    avatar revived;
    load_character( revived, name );
    CHECK( fp3d_multiplayer::character_origin( revived ) == first );
    CHECK_FALSE( revived.is_dead_state() );
    CHECK_FALSE( fp3d_multiplayer::awaiting_respawn( revived ) );
    CHECK( revived.has_amount( apple, 1 ) == keep );
    avatar other;
    load_character( other, *next );
    CHECK( fp3d_multiplayer::restore_origin( other, world->folder_path() ) == second );
    CHECK_FALSE( other.is_dead_state() );
    CHECK_FALSE( fp3d_multiplayer::awaiting_respawn( other ) );
    CHECK_FALSE( other.has_amount( apple, 1 ) );
    CHECK( other.name == name );
    CHECK( other.get_save_id() == *next );
}

TEST_CASE( "startup_save_respects_explicit_ids_and_modern_world_history",
           "[realtime_quicksave][solo_respawn]" )
{
    const bool live = GENERATE( true, false );
    auto &registry = *world_generator;
    restore_on_out_of_scope restore_world( registry.last_world_name );
    restore_on_out_of_scope restore_character( registry.last_character_name );
    WORLD *world = registry.make_new_world( std::vector<mod_id>{} );
    REQUIRE( world );
    const auto name = world->world_name;
    on_out_of_scope cleanup( [&] { registry.delete_world( name, true ); } );
    if( live ) {
        world->load_options( json_loader::from_string(
                                 R"([{"name":"WORLD_SIMULATION_MODE","value":"modern_realtime"}])" ).get_array() );
    }
    using realtime::startup_character_id;
    CHECK_FALSE( startup_character_id( registry, name ) );
    CHECK_FALSE( startup_character_id( registry, "" ) );
    const std::string original = "幸存者";
    const std::string next = "幸存者 (2)";
    world->add_save( save_t::from_save_id( original ) );
    world->add_save( save_t::from_save_id( next ) );
    registry.last_world_name = name;
    registry.last_character_name = next;
    CHECK( startup_character_id( registry, name ) == ( live ? next : original ) );
    CHECK( startup_character_id( registry, name, original ) == original );
    CHECK( startup_character_id( registry, name, next ) == next );
    if( live ) {
        CHECK_FALSE( startup_character_id( registry, name, "missing" ) );
    }
    registry.last_world_name.clear();
    CHECK( startup_character_id( registry, name ) == original );
    registry.last_world_name = name;
    registry.last_character_name = "missing";
    CHECK( startup_character_id( registry, name ) == original );
}

TEST_CASE( "realtime_master_rejects_a_damaged_shared_clock_but_accepts_legacy_worlds",
           "[realtime_quicksave][solo_clock]" )
{
    const std::string base = R"({"next_mission_id":1,"next_npc_id":3,"factions":[])";
    const auto valid = []( const std::string &json ) {
        const auto record = json_loader::from_string( json ).get_object();
        record.allow_omitted_members();
        return realtime::valid_master_record( record );
    };
    CHECK( valid( base + "}" ) );
    const auto start = base + R"(,"realtime_world_clock":)";
    CHECK_FALSE( valid( start + "null}" ) );
    CHECK_FALSE( valid( start + "{}}" ) );
    const auto clock = start + R"({"version":1,"turn":640802,"calendar_start":0,"initial_season":0,
        "day_minutes":50,"tick":2,"action_ms":100,"calendar_ms":2880,"calendar_remainder":0,
        "last_entity":9101,"snapshot_version":)";
    CHECK( valid( clock + "4}}" ) );
    CHECK_FALSE( valid( clock + "1}}" ) );
}

TEST_CASE( "realtime_master_checks_script_records_even_when_the_queues_are_empty",
           "[realtime_quicksave][solo_scripts]" )
{
    const std::string base = R"({"next_mission_id":1,"next_npc_id":3,"factions":[],
        "realtime_world_scripts":)";
    const auto valid = [&]( const std::string &scripts ) {
        const auto record = json_loader::from_string( base + scripts + "}" ).get_object();
        record.allow_omitted_members();
        return realtime::valid_master_record( record );
    };
    CHECK_FALSE( valid( "null" ) );
    CHECK_FALSE( valid( R"({"version":1})" ) );
    const std::string header = R"({"version":1,"global_vals":{},"unique_npcs":{},
        "inactive_global_effect_on_condition_vector":[],"queued_global_effect_on_conditions":[)";
    CHECK( valid( header + "]}" ) );
    CHECK( valid( header + R"({"time":200,"eoc":"ambient_subway","context":{}}]})" ) );
    CHECK_FALSE( valid( header + R"({"time":200,"eoc":"ambient_subway"}]})" ) );
    CHECK_FALSE( valid( header + R"({"time":200,"context":{}}]})" ) );
}

TEST_CASE( "realtime_npc_reload_observes_action_seconds_without_banking_calendar_moves",
           "[solo_npc_clock][simulation_mode]" )
{
    using namespace std::chrono_literals;
    using namespace realtime;
    const int minutes = GENERATE( 30, 50, 90 );
    CAPTURE( minutes );
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_avatar();
    clear_map();
    set_time_to_day();
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    on_out_of_scope restore( [&] {
        tracker.set_continuous_projection( previous );
        g->set_safe_mode( SAFE_MODE_ON );
    } );
    tracker.set_continuous_projection( true );
    avatar &player = get_avatar();
    map &area = get_map();
    player.setpos( area, tripoint_bub_ms( 65, 65, 0 ) );
    npc &person = spawn_npc( point_bub_ms( 68, 65 ), "test_talker" );
    const efftype_id deaf( "deaf" );
    person.add_effect( deaf, 120_turns );
    REQUIRE( person.get_effect_dur( deaf ) == 120_turns );
    person.set_moves( 17 );
    save_checkpoint saved;
    {
        native_player_simulation sim( *g, area, player, tracker, get_weather(),
                                      get_timed_events(), get_scent(), player_id{ 1 }, minutes );
        for( int i = 0; i < 13; ++i ) {
            sim.step( 50ms, {} );
        }
        saved = sim.prepare_save();
    }
    REQUIRE( saved.simulation.clock.action_time == 650ms );
    REQUIRE( person.get_effect_dur( deaf ) == 120_turns );
    person.assign_activity( activity_id( "ACT_DATA_HANDLING" ), 6000 );
    const int moves = person.get_moves();
    g->reload_npcs();
    REQUIRE( person.is_active() );
    CHECK( person.get_moves() == moves );
    CHECK( person.activity.moves_left == 6000 );
    CHECK( person.get_effect_dur( deaf ) == 120_turns );
    person.cancel_activity();
    native_player_simulation sim( *g, area, player, tracker, get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, minutes, &saved );
    for( int i = 0; i < 6; ++i ) {
        sim.step( 50ms, {} );
    }
    CHECK( person.get_effect_dur( deaf ) == 120_turns );
    sim.step( 50ms, {} );
    CHECK( person.get_effect_dur( deaf ) == 119_turns );
    g->reload_npcs();
    CHECK( person.get_effect_dur( deaf ) == 119_turns );
}

TEST_CASE( "realtime_npc_absence_preserves_the_fractional_status_boundary",
           "[solo_npc_clock][simulation_mode]" )
{
    using namespace std::chrono_literals;
    clear_avatar();
    clear_map();
    standard_npc person( "test", tripoint_bub_ms( 68, 65, 0 ) );
    const efftype_id deaf( "deaf" );
    const efftype_id suspended( "npc_suspend" );
    person.add_effect( deaf, 120_turns );
    person.set_moves( 17 );
    person.resume_realtime_actions( 100ms );
    CHECK( person.realtime_next_status == 1100ms );
    person.realtime_next_decision = 3500ms;
    person.resume_realtime_actions( 2450ms );
    CHECK( person.realtime_next_status == 3100ms );
    CHECK( person.realtime_next_decision == 3500ms );
    CHECK( person.get_effect_dur( deaf ) == 118_turns );
    CHECK( person.get_moves() == 17 );
    person.resume_realtime_actions( 2450ms );
    CHECK( person.get_effect_dur( deaf ) == 118_turns );
    person.add_effect( suspended, 24_hours, true );
    person.resume_realtime_actions( 5100ms );
    CHECK( person.realtime_next_status == 6100ms );
    CHECK( person.realtime_next_decision == 5100ms );
    CHECK( person.get_effect_dur( deaf ) == 118_turns );
    person.remove_effect( suspended );
    person.resume_realtime_actions( 100ms );
    CHECK( person.realtime_next_status == 1100ms );
    CHECK( person.realtime_next_decision == 100ms );
    person.resume_realtime_actions( 120100ms );
    CHECK_FALSE( person.has_effect( deaf ) );
    CHECK( person.get_moves() == 17 );
}

TEST_CASE( "npc_action_deadlines_are_private_to_realtime_saves", "[solo_npc_clock][simulation_mode]" )
{
    using namespace std::chrono_literals;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_avatar();
    clear_map();
    set_time_to_day();
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    on_out_of_scope restore( [&] { tracker.set_continuous_projection( previous ); } );
    const bool live = GENERATE( false, true );
    CAPTURE( live );
    tracker.set_continuous_projection( live );
    npc &person = spawn_npc( point_bub_ms( 68, 65 ), "test_talker" );
    const efftype_id deaf( "deaf" );
    person.add_effect( deaf, 120_turns );
    person.assign_activity( activity_id( "ACT_DATA_HANDLING" ), 6000 );
    person.set_mission( NPC_MISSION_ACTIVITY );
    person.set_attitude( NPCATT_ACTIVITY );
    person.set_moves( 17 );
    person.realtime_next_status = 1100ms;
    person.realtime_next_decision = 3500ms;
    person.realtime_scheduled_work = person.activity.id();
    std::ostringstream out;
    JsonOut json( out );
    person.serialize( json );
    const auto record = json_loader::from_string( out.str() ).get_object();
    CHECK( record.has_member( "realtime_next_status_ms" ) == live );
    CHECK( record.has_member( "realtime_next_decision_ms" ) == live );
    CHECK( record.has_member( "realtime_scheduled_work" ) == live );
    npc restored;
    restored.deserialize( record );
    CHECK( restored.realtime_next_status == ( live ? 1100ms : 0ms ) );
    CHECK( restored.realtime_next_decision == ( live ? 3500ms : 0ms ) );
    if( live ) {
        restored.resume_realtime_actions( 500ms );
        CHECK( restored.realtime_scheduled_work == activity_id( "ACT_DATA_HANDLING" ) );
        restored.cancel_activity();
        restored.resume_realtime_actions( 600ms );
    }
    CHECK( restored.realtime_scheduled_work.is_null() );
    calendar::turn += 7_turns;
    g->reload_npcs();
    CHECK( person.get_moves() == ( live ? 17 : 717 ) );
    CHECK( person.get_effect_dur( deaf ) == ( live ? 120_turns : 113_turns ) );
}

TEST_CASE( "npc_batch_pickup_only_costs_per_item_moves_in_classic_worlds",
           "[solo_npc_route][simulation_mode]" )
{
    clear_avatar();
    clear_map();
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    on_out_of_scope restore( [&] { tracker.set_continuous_projection( previous ); } );
    const bool live = GENERATE( false, true );
    CAPTURE( live );
    tracker.set_continuous_projection( live );
    map &area = get_map();
    get_avatar().setpos( area, tripoint_bub_ms( 65, 65, 0 ) );
    npc &walker = spawn_npc( point_bub_ms( 76, 65 ), "test_talker" );
    const auto site = walker.pos_bub( area ) + tripoint_rel_ms::east;
    area.i_clear( site );
    walker.personality.collector = 100;
    const itype_id card( "cash_card" );
    REQUIRE( walker.can_take_that( item( card ) ) );
    REQUIRE( walker.wants_take_that( item( card ) ) );
    const int initial = walker.amount_of( card );
    for( int i = 0; i < 12; ++i ) {
        area.add_item( site, item( card ) );
    }
    REQUIRE( area.i_at( site ).size() == 12 );
    walker.fetching_item = true;
    walker.wanted_item_pos = site;
    walker.set_moves( 100 );
    const int speed = walker.get_speed();
    walker.pick_up_item();
    CHECK( area.i_at( site ).empty() );
    CHECK( walker.amount_of( card ) == initial + 12 );
    CHECK( walker.get_moves() == ( live ? 100 : 100 - 12 * speed ) );
    CHECK_FALSE( walker.fetching_item );
    if( live ) {
        CHECK( walker.path.empty() );
    }
}

TEST_CASE( "realtime_npc_keeps_its_destination_when_waypoints_are_missing",
           "[solo_npc_route][simulation_mode]" )
{
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_avatar();
    clear_map();
    calendar::turn = calendar::turn_zero + 12_hours + 1_minutes;
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    on_out_of_scope restore( [&] { tracker.set_continuous_projection( previous ); } );
    tracker.set_continuous_projection( true );
    map &area = get_map();
    get_avatar().setpos( area, tripoint_bub_ms( 65, 65, 0 ) );
    npc &walker = spawn_npc( point_bub_ms( 76, 65 ), "test_talker" );
    REQUIRE( walker.is_active() );
    const auto from = walker.pos_abs_omt();
    const auto next = from + point( 1, 0 );
    const auto goal = from + point( 2, 0 );
    const auto old_next = overmap_buffer.ter( next );
    const auto old_goal = overmap_buffer.ter( goal );
    on_out_of_scope reset( [&] {
        overmap_buffer.ter_set( next, old_next );
        overmap_buffer.ter_set( goal, old_goal );
    } );
    overmap_buffer.ter_set( next, oter_str_id( "road_nesw" ).id() );
    overmap_buffer.ter_set( goal, oter_str_id( "road_nesw" ).id() );
    walker.set_mission( NPC_MISSION_TRAVELLING );
    walker.goal = goal;
    walker.omt_path.clear();
    walker.path.clear();
    SECTION( "a saved assignment has a goal but no cached route" ) {
        std::ostringstream out;
        JsonOut json( out );
        walker.serialize( json );
        npc restored;
        restored.deserialize( json_loader::from_string( out.str() ).get_object() );
        REQUIRE( restored.is_travelling() );
        REQUIRE( restored.goal == goal );
        REQUIRE( restored.omt_path.empty() );
        restored.go_to_omt_destination();
        CHECK( restored.is_travelling() );
        CHECK( restored.goal == goal );
        REQUIRE_FALSE( restored.omt_path.empty() );
        CHECK( restored.omt_path.front() == goal );
        CHECK( restored.omt_path.back() == next );
    }
    SECTION( "a truncated or displaced route is rebuilt for the same goal" ) {
        const int fault = GENERATE( 0, 1, 2, 3 );
        CAPTURE( fault );
        if( fault == 0 ) {
            walker.omt_path = { from };
        } else if( fault == 1 ) {
            walker.omt_path = { goal, from, from };
        } else if( fault == 2 ) {
            walker.omt_path = { goal, from + point( -6, 0 ) };
        } else {
            walker.omt_path = { from + point( -1, 0 ) };
        }
        walker.path.push_back( tripoint_bub_ms( 75, 65, 0 ) );
        REQUIRE( walker.prepare_realtime_travel() );
        CHECK( walker.path.empty() );
        CHECK( walker.is_travelling() );
        CHECK( walker.goal == goal );
        CHECK( walker.omt_path.front() == goal );
        CHECK( walker.omt_path.back() == next );
    }
    SECTION( "a valid detour survives handover while local coordinates expire" ) {
        const auto detour = from + point( 1, -1 );
        walker.omt_path = { goal, detour, from };
        walker.path.push_back( tripoint_bub_ms( 77, 65, 0 ) );
        g->reload_npcs();
        REQUIRE( walker.is_active() );
        CHECK( walker.path.empty() );
        REQUIRE( walker.prepare_realtime_travel() );
        CHECK( walker.omt_path.back() == detour );
        CHECK( walker.omt_path.front() == goal );
    }
    SECTION( "a blocked assignment is retried without discarding the order" ) {
        overmap_buffer.ter_set( goal, oter_str_id( "river_center" ).id() );
        walker.go_to_omt_destination();
        CHECK( walker.is_travelling() );
        CHECK( walker.goal == goal );
        CHECK( walker.omt_path.empty() );
        overmap_buffer.ter_set( goal, oter_str_id( "road_nesw" ).id() );
        calendar::turn += 5_minutes - 1_turns;
        CHECK_FALSE( walker.prepare_realtime_travel() );
        calendar::turn += 1_turns;
        REQUIRE( walker.prepare_realtime_travel() );
        CHECK( walker.omt_path.back() == next );
    }
    SECTION( "a new assignment bypasses the failed route delay" ) {
        overmap_buffer.ter_set( goal, oter_str_id( "river_center" ).id() );
        REQUIRE_FALSE( walker.prepare_realtime_travel() );
        walker.goal = next;
        REQUIRE( walker.prepare_realtime_travel() );
        CHECK( walker.omt_path.back() == next );
    }
    SECTION( "arrival requires the actual goal" ) {
        walker.goal = from;
        REQUIRE_FALSE( walker.prepare_realtime_travel() );
        CHECK_FALSE( walker.is_travelling() );
        CHECK_FALSE( walker.has_omt_destination() );
        CHECK( walker.omt_path.empty() );
    }
    SECTION( "a remote NPC resumes after a blocked route opens" ) {
        const auto id = walker.getID();
        on_out_of_scope remove( [&] {
            g->remove_npc( id );
            overmap_buffer.remove_npc( id );
        } );
        const auto remote = from + point( 7, 0 );
        const auto waypoint = remote + point( 1, 0 );
        const auto destination = remote + point( 2, 0 );
        const auto old_waypoint = overmap_buffer.ter( waypoint );
        const auto old_destination = overmap_buffer.ter( destination );
        on_out_of_scope reset_route( [&] {
            overmap_buffer.ter_set( waypoint, old_waypoint );
            overmap_buffer.ter_set( destination, old_destination );
        } );
        overmap_buffer.ter_set( waypoint, oter_str_id( "road_nesw" ).id() );
        overmap_buffer.ter_set( destination, oter_str_id( "river_center" ).id() );
        walker.on_unload();
        g->remove_npc( id );
        walker.setpos( project_to<coords::ms>( remote ), false );
        walker.goal = destination;
        walker.omt_path = { remote };
        REQUIRE_FALSE( walker.is_active() );
        calendar::turn = calendar::turn_zero + 12_hours + 5_minutes;
        g->advance_realtime_calendar( calendar::turn - 1_turns );
        CHECK( walker.pos_abs_omt() == remote );
        CHECK( walker.goal == destination );
        CHECK( walker.is_travelling() );
        overmap_buffer.ter_set( destination, oter_str_id( "road_nesw" ).id() );
        calendar::turn += 5_minutes;
        g->advance_realtime_calendar( calendar::turn - 1_turns );
        CHECK( walker.pos_abs_omt() == waypoint );
        CHECK( walker.goal == destination );
        calendar::turn += 5_minutes;
        g->advance_realtime_calendar( calendar::turn - 1_turns );
        CHECK( walker.pos_abs_omt() == destination );
        CHECK_FALSE( walker.is_travelling() );
    }
    SECTION( "the restored route moves in substeps across a calendar travel boundary" ) {
        using namespace std::chrono_literals;
        using namespace realtime;
        calendar::turn = calendar::turn_zero + 12_hours + 5_minutes - 45_turns;
        // Keep the doctor's random equipment out of the measurement. Exercise
        // both a large homogeneous pile and a meal followed by a full pack.
        const bool mixed = GENERATE( false, true );
        CAPTURE( mixed );
        const auto start = walker.pos_abs();
        clear_character( walker );
        walker.setpos( start, false );
        REQUIRE( walker.wear_item( item( itype_id( mixed ? "test_mini_backpack" : "backpack" ) ) ) );
        clear_items( 0 );
        const auto pile = area.get_bub( start ) + tripoint_rel_ms::west;
        const itype_id card( "cash_card" );
        const itype_id snack( "chocolate" );
        const itype_id bottle( "bottle_plastic" );
        if( mixed ) {
            area.add_item( pile, item( snack ) );
            for( int i = 0; i < 12; ++i ) {
                area.add_item( pile, item( bottle ) );
            }
        }
        const int cards = mixed ? 1 : 124;
        for( int i = 0; i < cards; ++i ) {
            area.add_item( pile, item( card ) );
        }
        REQUIRE( area.i_at( pile ).size() == ( mixed ? 14 : 124 ) );
        walker.personality.collector = 100;
        walker.fetching_item = true;
        walker.wanted_item_pos = pile;
        walker.set_mission( NPC_MISSION_TRAVELLING );
        walker.goal = goal;
        walker.omt_path = { from };
        walker.set_attitude( NPCATT_NULL );
        area.build_map_cache( 0, true );
        on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
        native_player_simulation sim( *g, area, get_avatar(), tracker, get_weather(),
                                      get_timed_events(), get_scent(), player_id{ 1 }, 50 );
        const double origin = start.x() + walker.realtime_tile_position()[0];
        double last = origin;
        const auto first_boundary = calendar::turn + 45_turns;
        // A traveller may stop to collect nearby items before resuming its route.
        for( int i = 0; i < 80; ++i ) {
            sim.step( 50ms, {} );
            if( mixed && i == 0 ) {
                REQUIRE( walker.amount_of( snack ) == 1 );
                CHECK( walker.realtime_next_decision == 250ms );
                walker.set_hunger( 150 );
                walker.set_stored_kcal( walker.get_healthy_kcal() / 2 );
            }
            if( mixed && i == 4 ) {
                CHECK( walker.amount_of( snack ) == 0 );
                CHECK( walker.realtime_next_decision == 2250ms );
            }
            const double current = walker.pos_abs().x() + walker.realtime_tile_position()[0];
            if( std::abs( current - last ) > 0.5 ) {
                CAPTURE( i, current, last );
                FAIL( "Travel exceeded the maximum continuous stride" );
            }
            last = current;
        }
        CAPTURE( walker.get_speed(), walker.realtime_next_decision.count(), walker.omt_path.size() );
        CHECK( area.i_at( pile ).size() == ( mixed ? 7 : 0 ) );
        CHECK( walker.amount_of( bottle ) == ( mixed ? 5 : 0 ) );
        CHECK( walker.amount_of( card ) == cards );
        CHECK( calendar::turn > first_boundary );
        CHECK( last > origin );
        CHECK( walker.is_travelling() );
        CHECK( walker.goal == goal );
        REQUIRE_FALSE( walker.omt_path.empty() );
        CHECK( walker.omt_path.back() == next );
    }
}

TEST_CASE( "realtime_npc_travel_has_one_owner_at_the_bubble_boundary",
           "[solo_npc_travel][simulation_mode]" )
{
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_avatar();
    clear_map();
    calendar::turn = calendar::turn_zero + 12_hours + 5_minutes - 1_turns;
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    on_out_of_scope restore( [&] { tracker.set_continuous_projection( previous ); } );
    tracker.set_continuous_projection( true );
    map &area = get_map();
    avatar &player = get_avatar();
    player.setpos( area, tripoint_bub_ms( 65, 65, 0 ) );
    const auto travel = []( npc &person ) {
        const auto start = person.pos_abs_omt();
        person.set_mission( NPC_MISSION_TRAVELLING );
        person.goal = start + point( -3, 0 );
        person.omt_path = { person.goal, start + point( -2, 0 ), start + point( -1, 0 ) };
    };
    SECTION( "active traveller beyond the old 24 tile cutoff" ) {
        npc &walker = spawn_npc( point_bub_ms( 98, 65 ), "test_talker" );
        REQUIRE( walker.is_active() );
        walker.set_realtime_entity_id( 9301 );
        walker.set_realtime_tile_position( 0.375, 0.625 );
        travel( walker );
        const auto start = walker.pos_abs();
        const auto path = walker.omt_path;
        calendar::turn += 1_turns;
        g->advance_realtime_calendar( calendar::turn - 1_turns );
        CHECK( walker.is_active() );
        CHECK( walker.pos_abs() == start );
        CHECK( walker.omt_path == path );
        CHECK( walker.realtime_tile_position()[0] == 0.375 );
        CHECK( walker.realtime_tile_position()[1] == 0.625 );
    }
    SECTION( "the outer row is still in the simulation after reloading" ) {
        npc &walker = spawn_npc( point_bub_ms( 65, 4 ), "test_talker" );
        CHECK( walker.is_active() );
        const auto start = walker.pos_abs();
        REQUIRE( area.inbounds( start ) );
        g->reload_npcs();
        CHECK( walker.is_active() );
        CHECK( walker.pos_abs() == start );
    }
    SECTION( "respawn loads the destination while the avatar is still at the death site" ) {
        npc &resident = spawn_npc( point_bub_ms( 68, 65 ), "test_talker" );
        REQUIRE( resident.is_active() );
        const auto original = player.pos_abs();
        on_out_of_scope back( [&] { player.setpos( original, false ); } );
        player.setpos( original + point( MAPSIZE_X * 2, 0 ), false );
        REQUIRE_FALSE( area.inbounds( player.pos_abs() ) );
        g->reload_npcs();
        CHECK( resident.is_active() );
    }
    SECTION( "a remote traveller enters without reloading residents" ) {
        npc &resident = spawn_npc( point_bub_ms( 65, 69 ), "test_talker" );
        const auto id = area.place_npc( point_bub_ms( 67, 69 ), npc_template_id( "test_talker" ) );
        const auto walker = overmap_buffer.find_npc( id );
        REQUIRE( walker );
        on_out_of_scope remove( [&] {
            g->remove_npc( id );
            overmap_buffer.remove_npc( id );
        } );
        const auto target = project_to<coords::omt>( area.get_abs( tripoint_bub_ms( MAPSIZE_X - 24, 65, 0 ) ) );
        const auto start = project_to<coords::ms>( target + point( 1, 0 ) ) + point( 23, 0 );
        REQUIRE_FALSE( area.inbounds( start ) );
        walker->setpos( start, false );
        REQUIRE_FALSE( walker->is_active() );
        travel( *walker );
        resident.has_new_items = false;
        calendar::turn += 1_turns;
        g->advance_realtime_calendar( calendar::turn - 1_turns );
        // The loaded map may cut through an OMT. Keep the requested waypoint
        // until local movement has actually reached it.
        REQUIRE_FALSE( walker->omt_path.empty() );
        CHECK( walker->omt_path.back() == target );
        REQUIRE( area.inbounds( walker->pos_abs() ) );
        CHECK( walker->pos_bub( area ).x() == MAPSIZE_X - 1 );
        CHECK( walker->is_active() );
        CHECK( resident.is_active() );
        CHECK_FALSE( resident.has_new_items );
    }
    SECTION( "leaving and re-entering keeps a single body and the same deadlines" ) {
        using namespace std::chrono_literals;
        npc &walker = spawn_npc( point_bub_ms( 0, 65 ), "test_talker" );
        REQUIRE( walker.is_active() );
        const auto id = walker.getID();
        on_out_of_scope remove( [&] {
            g->remove_npc( id );
            overmap_buffer.remove_npc( id );
        } );
        const auto edge = walker.pos_abs();
        walker.set_realtime_entity_id( 9302 );
        walker.realtime_next_status = 1150ms;
        walker.realtime_next_decision = 3600ms;
        travel( walker );
        const auto advance = [&]() {
            calendar::turn += 1_turns;
            g->advance_realtime_calendar( calendar::turn - 1_turns );
            calendar::turn += 5_minutes - 1_turns;
        };
        const efftype_id suspended( "npc_suspend" );
        walker.add_effect( suspended, 24_hours, true );
        advance();
        REQUIRE( walker.is_active() );
        CHECK( walker.pos_abs() == edge );
        walker.remove_effect( suspended );
        advance();
        REQUIRE_FALSE( walker.is_active() );
        CHECK( walker.pos_abs().x() == edge.x() - 1 );
        REQUIRE_FALSE( area.inbounds( walker.pos_abs() ) );
        REQUIRE( overmap_buffer.find_npc( id ).get() == &walker );
        const auto from = walker.pos_abs_omt();
        walker.goal = from + point( 3, 0 );
        walker.omt_path = { walker.goal, from + point( 2, 0 ), from + point( 1, 0 ) };
        advance();
        CHECK( walker.is_active() );
        CHECK( walker.pos_abs().x() == edge.x() );
        CHECK( walker.realtime_entity_id() == 9302 );
        CHECK( walker.realtime_next_status == 1150ms );
        CHECK( walker.realtime_next_decision == 3600ms );
        int copies = 0;
        for( const npc &person : g->all_npcs() ) {
            copies += person.getID() == id;
        }
        CHECK( copies == 1 );
    }
}

TEST_CASE( "realtime_npc_leaves_overflow_in_the_source_stack", "[solo_npc_route][simulation_mode]" )
{
    clear_avatar();
    clear_map();
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    on_out_of_scope restore( [&] { tracker.set_continuous_projection( previous ); } );
    tracker.set_continuous_projection( true );
    map &area = get_map();
    get_avatar().setpos( area, tripoint_bub_ms( 65, 65, 0 ) );
    npc &walker = spawn_npc( point_bub_ms( 76, 65 ), "test_talker" );
    const auto start = walker.pos_abs();
    clear_character( walker );
    walker.setpos( start, false );
    clear_items( 0 );
    walker.personality.collector = 100;
    REQUIRE( walker.wear_item( item( itype_id( "test_mini_backpack" ) ) ) );
    const auto site = walker.pos_bub( area ) + tripoint_rel_ms::east;
    const bool cargo = GENERATE( false, true );
    CAPTURE( cargo );
    vehicle *car = nullptr;
    int part = -1;
    if( cargo ) {
        car = area.add_vehicle( vproto_id( "none" ), site, units::from_degrees( 0 ), 0, 0, false );
        REQUIRE( car );
        REQUIRE( car->install_part( area, point_rel_ms::zero, vpart_id( "frame" ) ) >= 0 );
        part = car->install_part( area, point_rel_ms::zero, vpart_id( "trunk" ) );
        REQUIRE( part >= 0 );
        area.rebuild_vehicle_level_caches();
        REQUIRE( area.veh_at( site ).cargo() );
    }
    const itype_id bottle( "bottle_plastic" );
    const itype_id card( "cash_card" );
    REQUIRE( walker.can_take_that( item( bottle ) ) );
    REQUIRE( walker.wants_take_that( item( bottle ) ) );
    // Only five bottles fit the 3 L pack. A smaller item still fits after them.
    for( int i = 1; i <= 13; ++i ) {
        item it( i == 13 ? card : bottle );
        it.realtime_item_id = i;
        if( car ) {
            REQUIRE( car->add_item( area, car->part( part ), it ) );
        } else {
            area.add_item( site, it );
        }
    }
    walker.set_moves( 100 );
    walker.fetching_item = true;
    walker.wanted_item_pos = site;
    walker.pick_up_item();
    CHECK( walker.get_moves() == 100 );
    CHECK_FALSE( walker.get_wielded_item() );
    CHECK( walker.amount_of( bottle ) == 5 );
    CHECK( walker.amount_of( card ) == 1 );
    CHECK( area.i_at( walker.pos_bub( area ) ).empty() );
    std::vector<std::uint64_t> ids;
    for( const auto &loc : walker.all_items_loc() ) {
        if( loc->typeId() == bottle || loc->typeId() == card ) {
            ids.push_back( loc->realtime_item_id );
        }
    }
    const auto check_source = [&]( const auto &stack ) {
        CHECK( stack.size() == 7 );
        for( const auto &it : stack ) {
            CHECK( it.typeId() == bottle );
            ids.push_back( it.realtime_item_id );
        }
    };
    if( car ) {
        check_source( car->get_items( car->part( part ) ) );
        CHECK( area.i_at( site ).empty() );
    } else {
        check_source( area.i_at( site ) );
    }
    std::sort( ids.begin(), ids.end() );
    REQUIRE( ids.size() == 13 );
    for( size_t i = 0; i < ids.size(); ++i ) {
        CHECK( ids[i] == i + 1 );
    }
}

TEST_CASE( "realtime_npc_checks_total_weight_during_pickup", "[solo_npc_route][simulation_mode]" )
{
    clear_avatar();
    clear_map();
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    on_out_of_scope restore( [&] { tracker.set_continuous_projection( previous ); } );
    tracker.set_continuous_projection( true );
    map &area = get_map();
    get_avatar().setpos( area, tripoint_bub_ms( 65, 65, 0 ) );
    npc &walker = spawn_npc( point_bub_ms( 76, 65 ), "test_talker" );
    const auto start = walker.pos_abs();
    clear_character( walker );
    walker.setpos( start, false );
    clear_items( 0 );
    REQUIRE( walker.wear_item( item( itype_id( "test_heavy_debug_backpack" ) ) ) );
    const auto site = walker.pos_bub( area ) + tripoint_rel_ms::east;
    walker.personality.collector = 100;
    const item stone( itype_id( "test_rock" ) );
    REQUIRE( walker.can_take_that( stone ) );
    REQUIRE( walker.wants_take_that( stone ) );
    const int capacity = static_cast<int>( ( walker.weight_capacity() - walker.weight_carried() ) /
                                           stone.weight() );
    REQUIRE( capacity > 0 );
    REQUIRE( capacity < 150 );
    for( int i = 0; i < capacity + 3; ++i ) {
        area.add_item( site, stone );
    }
    REQUIRE( area.i_at( site ).size() == static_cast<size_t>( capacity + 3 ) );
    walker.fetching_item = true;
    walker.wanted_item_pos = site;
    walker.pick_up_item();
    CHECK( area.i_at( site ).size() == 3 );
    walker.invalidate_weight_carried_cache();
    CHECK( walker.weight_carried() <= walker.weight_capacity() );
    CHECK( walker.weight_carried() + stone.weight() > walker.weight_capacity() );
    CHECK( area.i_at( walker.pos_bub( area ) ).empty() );
}

TEST_CASE( "npc_meals_use_fixed_work_time_only_in_realtime", "[solo_npc_route][simulation_mode]" )
{
    using namespace std::chrono_literals;
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_avatar();
    clear_map();
    set_time_to_day();
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    on_out_of_scope restore( [&] {
        tracker.set_continuous_projection( previous );
        g->set_safe_mode( SAFE_MODE_ON );
    } );
    const int minutes = GENERATE( 0, 30, 50, 90 );
    const bool snack = GENERATE( false, true );
    CAPTURE( minutes, snack );
    tracker.set_continuous_projection( minutes != 0 );
    map &area = get_map();
    get_avatar().setpos( area, tripoint_bub_ms( 65, 65, 0 ) );
    npc &walker = spawn_npc( point_bub_ms( 76, 65 ), "test_talker" );
    const auto start = walker.pos_abs();
    clear_character( walker );
    walker.setpos( start, false );
    clear_items( 0 );
    REQUIRE( walker.wear_item( item( itype_id( "test_backpack" ) ) ) );
    walker.set_attitude( NPCATT_NULL );
    walker.set_mission( NPC_MISSION_TRAVELLING );
    const auto goal = walker.pos_abs_omt() + point( 2, 0 );
    walker.goal = goal;
    walker.omt_path = { goal, walker.pos_abs_omt() + point( 1, 0 ) };
    walker.set_speed_base( minutes == 30 ? 80 : 100 );
    walker.set_thirst( 125 );
    walker.set_hunger( 150 );
    walker.set_stored_kcal( walker.get_healthy_kcal() / 2 );
    const itype_id type( snack ? "chocolate" : "test_apple" );
    const auto serving = walker.try_add( item( type ) );
    REQUIRE( serving );
    const auto duration = walker.get_consume_time( *serving );
    REQUIRE( duration == ( snack ? 16_seconds : 50_seconds ) );
    walker.set_moves( 17 );
    if( !minutes ) {
        REQUIRE( walker.consume_food() );
        CHECK( walker.get_moves() == 17 - to_moves<int>( duration ) );
    } else {
        native_player_simulation sim( *g, area, get_avatar(), tracker, get_weather(),
                                      get_timed_events(), get_scent(), player_id{ 1 }, minutes );
        sim.step( 50ms, {} );
        const auto deadline = snack ? 2s : 5s;
        REQUIRE( walker.realtime_next_decision == deadline );
        CHECK( walker.get_moves() == 17 );
        CHECK( walker.is_travelling() );
        CHECK( walker.goal == goal );
        CHECK_FALSE( walker.activity );
        for( auto t = 100ms; t < deadline; t += 50ms ) {
            sim.step( 50ms, {} );
        }
        CHECK( walker.pos_abs() == start );
        CHECK( walker.realtime_next_decision == deadline );
        const auto at_rest = walker.realtime_tile_position();
        sim.step( 50ms, {} );
        CHECK( walker.realtime_tile_position() != at_rest );
    }
    CHECK( walker.amount_of( type ) == 0 );
}

TEST_CASE( "realtime_npc_uses_a_carried_dose_once_and_keeps_the_deadline",
           "[solo_npc_care][simulation_mode]" )
{
    using namespace std::chrono_literals;
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_avatar();
    clear_map();
    set_time_to_day();
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    on_out_of_scope restore( [&] {
        tracker.set_continuous_projection( previous );
        g->set_safe_mode( SAFE_MODE_ON );
    } );
    tracker.set_continuous_projection( true );
    map &area = get_map();
    get_avatar().setpos( area, tripoint_bub_ms( 65, 65, 0 ) );
    npc &person = spawn_npc( point_bub_ms( 68, 65 ), "test_talker" );
    const auto start = person.pos_abs();
    clear_character( person );
    person.setpos( start, false );
    clear_items( 0 );
    person.set_fac( faction_id( "no_faction" ) );
    person.set_attitude( NPCATT_NULL );
    person.set_mission( NPC_MISSION_GUARD );
    person.goal = person.pos_abs_omt();
    person.set_pain( 25 );
    REQUIRE( person.wear_item( item( itype_id( "test_backpack" ) ) ) );
    const itype_id med( "aspirin" );
    const efftype_id effect( "pkill1_nsaid" );
    REQUIRE_FALSE( person.has_painkiller() );
    item bottle( itype_id( "bottle_plastic_pill_painkiller" ) );
    REQUIRE( bottle.put_in( item( med ), pocket_type::CONTAINER ).success() );
    bottle.realtime_item_id = 32001;
    bottle.only_item().realtime_item_id = 32002;
    SECTION( "a dose in a carried bottle can be used while a spare stays in place" ) {
        const int day = GENERATE( 30, 50, 90 );
        CAPTURE( day );
        auto box = person.try_add( bottle );
        REQUIRE( box );
        REQUIRE( box.has_parent() );
        REQUIRE( person.has_painkiller() );
        item extra( bottle );
        extra.realtime_item_id = 32004;
        extra.only_item().realtime_item_id = 32003;
        auto reserve = person.try_add( extra );
        REQUIRE( reserve );
        REQUIRE( box->num_item_stacks() == 1 );
        const item_location spare( reserve, &reserve->only_item() );
        REQUIRE( spare );
        REQUIRE( person.amount_of( med ) == 2 );
        person.set_moves( 17 );
        native_player_simulation sim( *g, area, get_avatar(), tracker, get_weather(),
                                      get_timed_events(), get_scent(), player_id{ 1 }, day );
        auto elapsed = 0ms;
        auto started = 0ms;
        // The native needs check runs on a random subset of AI decisions.
        while( !person.took_painkiller() && elapsed < 45s ) {
            started = std::max( elapsed, person.realtime_next_decision );
            sim.step( 50ms, {} );
            elapsed += 50ms;
        }
        REQUIRE( person.has_effect( effect ) );
        CHECK( person.get_moves() == 17 );
        CHECK( person.realtime_next_decision == started + 2s );
        CHECK( person.amount_of( med ) == 1 );
        REQUIRE( box );
        CHECK( box->realtime_item_id == 32001 );
        CHECK( box->empty_container() );
        REQUIRE( spare );
        CHECK( spare->realtime_item_id == 32003 );
        person.use_painkiller();
        REQUIRE( spare );
        CHECK( person.amount_of( med ) == 1 );
        const auto deadline = person.realtime_next_decision;
        for( int i = 0; i < 10; ++i ) {
            sim.step( 50ms, {} );
            elapsed += 50ms;
        }
        std::ostringstream out;
        JsonOut json( out );
        person.serialize( json );
        npc restored;
        restored.deserialize( json_loader::from_string( out.str() ).get_object() );
        restored.resume_realtime_actions( elapsed );
        CHECK( restored.realtime_next_decision == deadline );
        CHECK( restored.has_effect( effect ) );
        CHECK( restored.amount_of( med ) == 1 );
        const auto inventory = restored.all_items_loc();
        const auto remaining = std::find_if( inventory.begin(), inventory.end(),
        [&]( const item_location &loc ) {
            return loc && loc->typeId() == med;
        } );
        REQUIRE( remaining != inventory.end() );
        CHECK( ( *remaining )->realtime_item_id == 32003 );
        REQUIRE( remaining->has_parent() );
        CHECK( remaining->parent_item()->realtime_item_id == 32004 );
        for( int i = 0; i < 100; ++i ) {
            sim.step( 50ms, {} );
        }
        CHECK( person.realtime_next_decision > deadline );
        CHECK( person.has_effect( effect ) );
        CHECK( person.amount_of( med ) == 1 );
        REQUIRE( spare );
        CHECK( spare->realtime_item_id == 32003 );
    }
    SECTION( "an unavailable or removed dose is never used" ) {
        auto box = person.try_add( bottle );
        REQUIRE( box );
        item_location dose( box, &box->only_item() );
        dose->set_owner( faction_id( "your_followers" ) );
        CHECK_FALSE( person.has_painkiller() );
        dose->set_owner( person );
        CHECK( person.has_painkiller() );
        dose.remove_item();
        CHECK_FALSE( person.has_painkiller() );
        person.set_moves( 17 );
        person.use_painkiller();
        CHECK( person.get_moves() == 17 );
        CHECK_FALSE( person.took_painkiller() );
    }
    SECTION( "outer seals and spillable containers prevent automatic opening" ) {
        const bool nested = GENERATE( false, true );
        item can( itype_id( "test_watertight_open_sealed_container_1L" ) );
        REQUIRE( can.put_in( nested ? bottle : item( med ), pocket_type::CONTAINER ).success() );
        REQUIRE( can.seal() );
        auto outer = person.try_add( can );
        REQUIRE( outer );
        CHECK_FALSE( person.has_painkiller() );
        person.use_painkiller();
        CHECK_FALSE( person.took_painkiller() );
        CHECK( outer->any_pockets_sealed() );
        CHECK( person.amount_of( med ) == 1 );
    }
    SECTION( "a sealed outer package cannot be bypassed to drink from an inner bag" ) {
        item drink( itype_id( "bag_plastic_small" ) );
        REQUIRE( drink.put_in( item( itype_id( "water_clean" ), calendar::turn, 2 ),
                               pocket_type::CONTAINER ).success() );
        item can( itype_id( "test_watertight_open_sealed_container_1L" ) );
        REQUIRE( can.put_in( drink, pocket_type::CONTAINER ).success() );
        REQUIRE( can.seal() );
        auto stored = person.try_add( can );
        REQUIRE( stored );
        REQUIRE( stored->any_pockets_sealed() );
        REQUIRE( stored->num_item_stacks() == 1 );
        REQUIRE( stored->only_item().typeId() == drink.typeId() );
        person.set_thirst( 125 );
        CHECK_FALSE( person.consume_food() );
        CHECK( stored->any_pockets_sealed() );
        REQUIRE( stored->only_item().num_item_stacks() == 1 );
        CHECK( stored->only_item().only_item().charges == 2 );
    }
    SECTION( "the selected drink opens its own wrapper only on success" ) {
        const itype_id water( "water_clean" );
        item drink( itype_id( "bottle_plastic" ) );
        REQUIRE( drink.put_in( item( water, calendar::turn, 2 ), pocket_type::CONTAINER ).success() );
        REQUIRE( drink.seal() );
        auto stored = person.try_add( drink );
        REQUIRE( stored );
        REQUIRE( stored->any_pockets_sealed() );
        person.set_thirst( 125 );
        person.set_hunger( 0 );
        stored->only_item().set_owner( faction_id( "your_followers" ) );
        CHECK_FALSE( person.consume_food() );
        REQUIRE( stored->num_item_stacks() == 1 );
        CHECK( stored->only_item().charges == 2 );
        CHECK( stored->any_pockets_sealed() );
        stored->only_item().set_owner( person );
        REQUIRE( person.consume_food() );
        REQUIRE( stored->num_item_stacks() == 1 );
        CHECK( stored->only_item().charges == 1 );
        CHECK_FALSE( stored->any_pockets_sealed() );
    }
    SECTION( "classic worlds keep the original inventory lookup" ) {
        tracker.set_continuous_projection( false );
        REQUIRE( person.try_add( bottle ) );
        CHECK_FALSE( person.has_painkiller() );
        CHECK( person.amount_of( med ) == 1 );
    }
}

TEST_CASE( "npc_reload_checks_the_body_across_cell_boundaries", "[solo_npc][simulation_mode]" )
{
    clear_avatar();
    clear_map();
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    on_out_of_scope restore( [&] { tracker.set_continuous_projection( previous ); } );
    tracker.set_continuous_projection( true );
    map &area = get_map();
    const tripoint_bub_ms tile( 65, 65, 0 );
    const auto east = tile + tripoint_rel_ms::east;
    avatar &player = get_avatar();
    player.setpos( area, tile );
    player.set_realtime_tile_position( 0.125, 0.5 );
    standard_npc person( "test", tile );
    person.set_realtime_entity_id( 9123 );
    person.set_realtime_tile_position( 0.875, 0.5 );
    SECTION( "a shared cell is legal if the bodies are separate" ) {
        person.place_on_map( &area );
        CHECK( person.pos_bub( area ) == tile );
        CHECK( person.realtime_tile_position()[0] == 0.875 );
    }
    SECTION( "the classic map still requires a free tile" ) {
        tracker.set_continuous_projection( false );
        person.place_on_map( &area );
        CHECK( person.pos_bub( area ) != tile );
    }
    SECTION( "a body across the edge blocks the old offset but not the center" ) {
        player.setpos( area, east );
        player.set_realtime_tile_position( 0.25, 0.5 );
        person.place_on_map( &area );
        CHECK( person.pos_bub( area ) == tile );
        CHECK( person.realtime_tile_position()[0] == 0.5 );
        CHECK( player.realtime_tile_position()[0] == 0.25 );
    }
    SECTION( "a newly built wall clips the saved body" ) {
        player.setpos( area, tile + tripoint_rel_ms::west );
        const auto previous_terrain = area.ter( east );
        on_out_of_scope repair( [&] { area.ter_set( east, previous_terrain ); } );
        area.ter_set( east, ter_str_id( "t_wall" ).id() );
        person.place_on_map( &area );
        CHECK( person.pos_bub( area ) == tile );
        CHECK( person.realtime_tile_position()[0] == 0.5 );
    }
    SECTION( "a lost seat clears stale controls and never displaces the player" ) {
        person.in_vehicle = true;
        person.controlling_vehicle = true;
        person.set_realtime_tile_position( 0.25, 0.5 );
        person.place_on_map( &area );
        CHECK_FALSE( person.in_vehicle );
        CHECK_FALSE( person.controlling_vehicle );
        CHECK( player.pos_bub( area ) == tile );
        CHECK( person.pos_bub( area ) != tile );
    }
}

TEST_CASE( "realtime_personal_seat_is_optional_but_must_identify_one_part",
           "[realtime_quicksave][solo_seat]" )
{
    const std::string base = R"({"turn":1,"levx":0,"levy":0,"levz":0,"om_x":0,"om_y":0,
        "player":{"name":"driver"})";
    const auto valid = [&]( const std::string &suffix ) {
        const auto record = json_loader::from_string( base + suffix + "}" ).get_object();
        record.allow_omitted_members();
        return realtime::valid_character_record( record );
    };
    CHECK( valid( "" ) );
    CHECK_FALSE( valid( R"(,"realtime_seat":null)" ) );
    const std::string seat = R"(,"realtime_seat":{"version":1,"vehicle":7000000000,"part":)";
    CHECK( valid( seat + R"(41,"forward":-0.125,"right":0.875})" ) );
    CHECK_FALSE( valid( seat + R"(0,"forward":0,"right":0})" ) );
    CHECK_FALSE( valid( seat + R"(41,"forward":1.5,"right":0})" ) );
    CHECK_FALSE( valid( seat + R"(41,"forward":0})" ) );
}

TEST_CASE( "realtime_master_accepts_empty_population_but_rejects_incomplete_records",
           "[realtime_quicksave][solo_population]" )
{
    const std::string base = R"({"next_mission_id":1,"next_npc_id":3,"factions":[],
        "realtime_population":)";
    const auto valid = [&]( const std::string &population ) {
        const auto record = json_loader::from_string( base + population + "}" ).get_object();
        record.allow_omitted_members();
        return realtime::valid_master_record( record );
    };
    CHECK_FALSE( valid( "null" ) );
    CHECK_FALSE( valid( R"({"version":1,"monsters":[]})" ) );
    CHECK_FALSE( valid( R"({"version":2,"owner":"old","monsters":[]})" ) );
    const std::string header = R"({"version":1,"owner":"old","monsters":[)";
    CHECK( valid( header + "]}" ) );
    CHECK( valid( header + R"({"typeid":"mon_dog","location":[1,2,0]}]})" ) );
    CHECK_FALSE( valid( header + "null]}" ) );
    CHECK_FALSE( valid( header + R"({"location":[1,2,0]}]})" ) );
    CHECK_FALSE( valid( header + R"({"typeid":"mon_dog","location":[1,2]}]})" ) );
}

// tools/test_solo_restart.py --craft-tanks saves the real activity before
// delivery, reopens it in another process and checks the next save for replay.
TEST_CASE( "craft_tank_allocations_survive_a_process_restart", "[.][craft_restart]" )
{
    using namespace std::chrono_literals;
    const char *root = std::getenv( "CDDA_TEST_SOLO_RESTART_DIR" );
    const char *phase = std::getenv( "CDDA_TEST_SOLO_RESTART_PHASE" );
    REQUIRE( root );
    REQUIRE( phase );
    REQUIRE( std::filesystem::equivalent( std::filesystem::u8path( root ),
                                        PATH_INFO::user_dir_path().get_unrelative_path() ) );
    const std::string step( phase );
    const bool compressed = std::getenv( "CDDA_TEST_SOLO_COMPRESSED" ) != nullptr;
    const std::string world_name = "P38 储罐分装";
    const std::string test_world = world_generator->active_world->world_name;
    on_out_of_scope restore( [&] {
        world_generator->set_active_world( world_generator->get_world( test_world ) );
    } );
    CAPTURE( step, compressed );
    if( step == "write" ) {
        REQUIRE( world_generator->get_all_worlds().count( world_name ) == 0 );
        override_option compression( "WORLD_COMPRESSION2", compressed ? "true" : "false" );
        WORLD *world = world_generator->make_new_world( world_name,
                       world_generator->active_world->active_mod_order );
        REQUIRE( world );
        world->load_options( json_loader::from_string( R"([
            {"name":"WORLD_SIMULATION_MODE","value":"modern_realtime"},
            {"name":"REALTIME_DAY_MINUTES","value":"50"}
        ])" ).get_array() );
        REQUIRE( world->save() );
        world_generator->set_active_world( world );
        get_creature_tracker().set_continuous_projection( true );
        clear_avatar();
        clear_map();
        // Moving the calendar alone leaves the test world's midnight light
        // cache in place. Rebuild sight and lighting at the crafting site.
        set_time( calendar::turn_zero + 7_days + 10_hours );
        scoped_weather_override clear( WEATHER_CLEAR );
        auto &who = get_avatar();
        who.name = "分装测试";
        who.set_save_id( who.name );
        auto &area = get_map();
        const tripoint_bub_ms start( 65, 65, 0 );
        who.setpos( area, start );
        who.set_skill_level( skill_id( "cooking" ), 10 );
        const recipe_id water( "water_clean" );
        who.learn_recipe( &*water );
        const auto bench = start + point::east;
        area.furn_set( bench, furn_str_id( "f_workbench" ) );
        item batch( &*water, 3, item_components(), {} );
        batch.set_owner( who );
        batch.set_tools_to_continue( true );
        batch.set_next_failure_point( who );
        batch.item_counter = 9999999;
        item_location project( map_cursor( bench ), &area.add_item( bench, batch ) );
        for( const auto &dir : { point::north, point::west } ) {
            vehicle *car = area.add_vehicle( vproto_id( "none" ), start + dir, 270_degrees, 0, 0, false );
            REQUIRE( car );
            REQUIRE( car->install_part( area, point_rel_ms::zero, vpart_id( "frame" ) ) == 0 );
            REQUIRE( car->install_part( area, point_rel_ms::zero, vpart_id( "tank_test" ) ) > 0 );
            area.add_vehicle_to_cache( car );
        }
        game::realtime_world_session session( *g, realtime::player_id{ 1 }, 50 );
        area.build_map_cache( 0, true );
        area.update_visibility_cache( 0 );
        REQUIRE( fp3d_crafting::resume( who, project ) );
        // The real session applies the two-second work floor. Advance the
        // fixed clock, not just one step of the isolated actor.
        for( int i = 0; i < 40 && who.activity; ++i ) {
            session.authority.step( 50ms, {} );
        }
        REQUIRE_FALSE( who.activity );
        REQUIRE( project );
        REQUIRE( project->item_counter == 10000000 );
        auto choices = realtime::craft_tank_choices( who, *project );
        REQUIRE( choices.size() == 2 );
        const auto north = area.veh_at( start + point::north );
        REQUIRE( north );
        const auto id = std::to_string( north->vehicle().realtime_entity_id ) + "/";
        for( auto &choice : choices ) {
            choice.quantity = choice.tank.rfind( id, 0 ) == 0 ? 1 : 2;
        }
        const auto request = realtime::craft_tank_request( choices );
        REQUIRE_FALSE( request.empty() );
        REQUIRE( fp3d_crafting::resume( who, project, request ) );
        REQUIRE( g->save() );
        return;
    }
    REQUIRE( ( step == "resume" || step == "verify" ) );
    // A menu or previous world may have sampled night before loading the
    // morning save. The first simulation step must not require a rendered frame.
    set_time( calendar::turn_zero );
    const float previous_light = g->natural_light_level( 0 );
    get_map() = map();
    MAPBUFFER.clear();
    overmap_buffer.clear();
    REQUIRE( g->load( world_name ) );
    REQUIRE( world_generator->active_world->has_compression_enabled() == compressed );
    REQUIRE( get_creature_tracker().continuous_projection() );
    auto &area = get_map();
    auto &who = get_avatar();
    CAPTURE( previous_light, g->natural_light_level( 0 ), area.ambient_light_at( who.pos_bub( area ) ),
             who.fine_detail_vision_mod() );
    CHECK( g->natural_light_level( 0 ) > previous_light );
    CHECK( who.fine_detail_vision_mod() <= 4 );
    game::realtime_world_session session( *g, realtime::player_id{ 1 }, 50 );
    const auto check_tanks = [&]( bool delivered ) {
        for( const auto &dir : { point::north, point::west } ) {
            const auto at = area.veh_at( who.pos_bub( area ) + dir );
            REQUIRE( at );
            vehicle &veh = at->vehicle();
            int tanks = 0;
            for( int i = 0; i < veh.part_count(); ++i ) {
                const auto &part = veh.part( i );
                if( part.is_tank() && !part.removed && !part.is_fake ) {
                    ++tanks;
                    CHECK( part.ammo_remaining() == ( delivered ? ( dir == point::north ? 1 : 2 ) : 0 ) );
                    if( delivered ) {
                        CHECK( part.ammo_current() == itype_id( "water_clean" ) );
                    }
                }
            }
            CHECK( tanks == 1 );
        }
    };
    if( step == "resume" ) {
        REQUIRE( who.activity.id() == activity_id( "ACT_CRAFT" ) );
        REQUIRE( who.activity.name.rfind( realtime::craft_tank_prefix, 0 ) == 0 );
        REQUIRE( who.activity.targets.size() == 1 );
        REQUIRE( who.activity.targets.front() );
        check_tanks( false );
    } else {
        CHECK_FALSE( who.activity );
        check_tanks( true );
    }
    for( int i = 0; i < 40; ++i ) {
        session.authority.step( 50ms, {} );
    }
    REQUIRE_FALSE( who.activity );
    CHECK( area.i_at( who.pos_bub( area ) + point::east ).empty() );
    check_tanks( true );
    if( step == "resume" ) {
        REQUIRE( g->quicksave() );
    }
}

// Run only via tools/test_solo_restart.py. Each phase owns a fresh process,
// so no avatar, map buffer or world listing survives from the previous phase.
TEST_CASE( "solo_death_survives_a_process_restart", "[.][solo_restart]" )
{
    using namespace fp3d_multiplayer;
    using namespace std::chrono_literals;
    const realtime::player_id local{ 1 };
    const activity_id delay( "ACT_DATA_HANDLING" );
    const char *root = std::getenv( "CDDA_TEST_SOLO_RESTART_DIR" );
    const char *phase = std::getenv( "CDDA_TEST_SOLO_RESTART_PHASE" );
    REQUIRE( root );
    REQUIRE( phase );
    REQUIRE( std::filesystem::equivalent( std::filesystem::u8path( root ),
                                        PATH_INFO::user_dir_path().get_unrelative_path() ) );
    const std::string step( phase );
    const bool keep = std::getenv( "CDDA_TEST_SOLO_KEEP" ) != nullptr;
    const bool compressed = std::getenv( "CDDA_TEST_SOLO_COMPRESSED" ) != nullptr;
    CAPTURE( step, keep, compressed );
    const std::string world_name = "P38 重启测试";
    const time_point epoch = calendar::turn_zero + 7_days + 10_hours;
    const effect_on_condition_id recurring( "ambient_subway" );
    const effect_on_condition_id inactive( "ambient_lab_subway" );
    const effect_on_condition_id once( "EOC_remove_amigara_effect" );
    const auto count_queued = [&]( const effect_on_condition_id &id ) {
        const auto &entries = g->queued_global_effect_on_conditions.list;
        return std::count_if( entries.begin(), entries.end(), [&]( const queued_eoc &entry ) {
            return entry.eoc == id;
        } );
    };
    const std::string marker = "solo_restart_marker";
    const auto by_id = []( std::uint64_t id ) {
        shared_ptr_fast<monster> result;
        for( const auto &mon : get_creature_tracker().get_monsters_list() ) {
            if( mon->realtime_entity_id() == id ) {
                CHECK_FALSE( result );
                result = mon;
            }
        }
        return result;
    };
    const std::string name = "幸存者";
    const itype_id apple( "apple" );
    const bodypart_id hand( "hand_l" );
    const morale_type chilled( "morale_cold" );
    const std::string test_world = world_generator->active_world->world_name;
    // game::load rebuilds the world registry, invalidating previous pointers.
    // Let the test harness delete only its normal scratch world on exit.
    on_out_of_scope restore( [&] {
        world_generator->set_active_world( world_generator->get_world( test_world ) );
    } );
    if( step == "write" ) {
        REQUIRE( world_generator->get_all_worlds().count( world_name ) == 0 );
        override_option compression( "WORLD_COMPRESSION2", compressed ? "true" : "false" );
        WORLD *world = world_generator->make_new_world( world_name,
                       world_generator->active_world->active_mod_order );
        REQUIRE( world );
        world->load_options( json_loader::from_string( R"([
            {"name":"WORLD_SIMULATION_MODE","value":"modern_realtime"},
            {"name":"REALTIME_DAY_MINUTES","value":"50"},
            {"name":"WORLD_END","value":"delete"},
            {"name":"MULTIPLAYER_KEEP_INVENTORY","value":")" + std::string( keep ? "true" : "false" ) +
            R"("}])" ).get_array() );
        REQUIRE( world->save() );
        REQUIRE( world->has_compression_enabled() == compressed );
        world_generator->set_active_world( world );
        get_creature_tracker().set_continuous_projection( true );
        clear_avatar();
        clear_map();
        calendar::turn = epoch;
        avatar &who = get_avatar();
        who.name = name;
        who.set_save_id( name );
        who.setpos( get_map(), tripoint_bub_ms( 65, 65, 0 ) );
        who.set_realtime_tile_position( 0.375, 0.625 );
        REQUIRE( remember_origin( world->folder_path(), who.pos_abs() + point::east ) );
        who.set_wielded_item( item( apple ) );
        const auto spawn_dog = [&]( std::uint64_t id, int dx, double offset ) {
            auto dog = make_shared_fast<monster>( mtype_id( "mon_dog" ) );
            dog->spawn( who.pos_abs() + tripoint_rel_ms( dx, 0, 0 ) );
            dog->set_realtime_tile_position( offset, 0.625 );
            dog->set_realtime_entity_id( id );
            dog->set_moves( -100000 );
            REQUIRE( get_creature_tracker().add( dog ) );
        };
        spawn_dog( 7001, 16, 0.125 );
        spawn_dog( 7002, 16, 0.875 );
        spawn_dog( 7003, -59, 0.25 );
        who.last_target = by_id( 7001 );
        game::realtime_world_session session( *g, local, world->simulation_settings().day_minutes );
        who.set_part_temp_cur( hand, BODYTEMP_COLD );
        who.set_part_wetness( hand, 2 );
        who.set_part_frostbite_timer( hand, 1780 );
        who.add_morale( chilled, -8, -8, 5_minutes, 4_minutes, true );
        who.set_part_hp_cur( bodypart_id( "torso" ), 0 );
        REQUIRE( settle_death( who, get_map(), world->simulation_settings().keep_inventory_on_death ) );
        REQUIRE( awaiting_respawn( who ) );
        REQUIRE( recurring.is_valid() );
        REQUIRE( inactive.is_valid() );
        REQUIRE( once.is_valid() );
        effect_on_conditions::clear( who );
        queued_eoc pending{ recurring, epoch + 2_hours, {} };
        pending.context.emplace( marker, diag_value{ 17.0 } );
        g->queued_global_effect_on_conditions.push( pending );
        g->queued_global_effect_on_conditions.push( { once, epoch + 1_seconds, {} } );
        g->inactive_global_effect_on_condition_vector.push_back( inactive );
        get_globals().set_global_value( marker, 1.0 );
        g->update_unique_npc_location( marker, point_abs_om( 3, 4 ) );
        REQUIRE( g->save() );
        return;
    }
    const bool successor = step == "successor" || step == "resume";
    REQUIRE( ( step == "create" || step == "revive" || step == "verify" || successor ) );
    REQUIRE( world_generator->get_all_worlds().count( world_name ) == 1 );
    WORLD *discovered = world_generator->get_world( world_name );
    REQUIRE( discovered->world_saves.size() == ( step == "create" ? 1u : 2u ) );
    REQUIRE( discovered->save_exists( save_t::from_save_id( name ) ) );
    if( step != "create" ) {
        REQUIRE( discovered->save_exists( save_t::from_save_id( name + " (2)" ) ) );
    }
    REQUIRE( discovered->simulation_settings().keep_inventory_on_death == keep );
    REQUIRE( discovered->has_compression_enabled() == compressed );
    get_map() = map();
    MAPBUFFER.clear();
    overmap_buffer.clear();
    if( step == "create" ) {
        // Like start_game(), load only the master before placing the new
        // avatar. Reading the dead character here could mask a clock reset.
        world_generator->set_active_world( discovered );
        g->setup();
        calendar::turn = calendar::turn_zero;
        const auto master = discovered->folder_path() / SAVE_MASTER;
        std::ifstream in( master.get_unrelative_path(), std::ios::binary );
        REQUIRE( in.good() );
        g->unserialize_master( master, in );
        REQUIRE( calendar::turn == epoch );
        const auto spawn = world_origin( discovered->folder_path() );
        REQUIRE( spawn );
        // Shift one submap east. The western dog must leave the active
        // tracker and return through its overmap bucket for the old survivor.
        g->load_map( project_to<coords::sm>( *spawn - tripoint_rel_ms( 54, 65, 0 ) ) );
    } else {
        REQUIRE( g->load( discovered->world_name ) );
    }
    REQUIRE( get_creature_tracker().continuous_projection() );
    const auto &world = *world_generator->active_world;
    REQUIRE( world.simulation_settings().day_minutes == 50 );
    const auto origin = world_origin( world.folder_path() );
    REQUIRE( origin );
    avatar &who = get_avatar();
    map &area = get_map();
    if( step != "create" ) {
        REQUIRE( who.name == name );
        REQUIRE( who.get_save_id() == ( successor ? name + " (2)" : name ) );
    }
    const auto grave = *origin + point::west;
    REQUIRE( area.inbounds( grave ) );
    const auto contents = area.i_at( area.get_bub( grave ) );
    REQUIRE( contents.size() == ( keep ? 0u : 1u ) );
    if( !keep ) {
        REQUIRE( contents.begin()->is_corpse() );
        CHECK( contents.begin()->has_item_with( [&]( const item &it ) {
            return it.typeId() == apple;
        } ) );
    }
    const auto parking = *origin + tripoint_rel_ms( 4, 0, 0 );
    const auto cabin = *origin + point::east;
    const auto shared = *origin + tripoint_rel_ms( 0, 8, 0 );
    const bool first = step == "create";
    const bool finished = step == "resume";
    const auto survivor = by_id( 7002 );
    REQUIRE( survivor );
    if( first ) {
        const auto removed = by_id( 7001 );
        REQUIRE( removed );
        CHECK( removed->pos_abs() == survivor->pos_abs() );
        CHECK( removed->realtime_tile_position()[0] == 0.125 );
        CHECK( survivor->realtime_tile_position()[0] == 0.875 );
        CHECK_FALSE( by_id( 7003 ) );
        g->remove_zombie( *removed );
    } else {
        CHECK_FALSE( by_id( 7001 ) );
        if( step == "revive" ) {
            CHECK_FALSE( who.last_target.lock() );
            const auto returned = by_id( 7003 );
            REQUIRE( returned );
            CHECK( returned->pos_abs() == *origin + tripoint_rel_ms( -60, 0, 0 ) );
            CHECK( returned->realtime_tile_position()[0] == 0.25 );
            CHECK( survivor->pos_abs() == *origin + tripoint_rel_ms( 17, 0, 0 ) );
            CHECK( survivor->realtime_tile_position()[0] == 0.375 );
        }
    }
    CHECK( get_globals().get_global_value( marker ) == ( first ? 1 : finished ? 3 : 2 ) );
    CHECK( g->unique_npc_exists( marker ) == !finished );
    if( g->unique_npc_exists( marker ) ) {
        CHECK( g->get_unique_npc_location( marker ) == ( first ? point_abs_om( 3, 4 ) :
                point_abs_om( -5, 6 ) ) );
    }
    CHECK( count_queued( once ) == ( first ? 1 : 0 ) );
    CHECK( count_queued( recurring ) == 1 );
    for( const auto &entry : g->queued_global_effect_on_conditions.list ) {
        if( entry.eoc == recurring ) {
            CHECK( entry.time == epoch + 2_hours );
            CHECK( global_variables::_common_get_value( marker, entry.context ) == 17 );
        }
    }
    if( step == "create" ) {
        // Choose a different survivor while the original still awaits respawn.
        const auto next = realtime::new_character_save_id( world, name );
        REQUIRE( next );
        REQUIRE( *next == name + " (2)" );
        who = avatar();
        who.set_body();
        who.normalize();
        who.setID( g->assign_npc_id(), false );
        who.name = name;
        who.set_save_id( *next );
        who.setpos( area, area.get_bub( *origin + point::east ) );
        who.set_realtime_tile_position( 0.25, 0.75 );
        effect_on_conditions::load_new_character( who );
        CHECK( count_queued( recurring ) == 1 );
        CHECK( count_queued( inactive ) == 0 );
        const auto &dormant = g->inactive_global_effect_on_condition_vector;
        CHECK( std::count( dormant.begin(), dormant.end(), inactive ) == 1 );
        get_globals().set_global_value( marker, 2.0 );
        g->update_unique_npc_location( marker, point_abs_om( -5, 6 ) );
        game::realtime_world_session session( *g, local, world.simulation_settings().day_minutes );
        REQUIRE_FALSE( session.authority.estimated_activity_time() );
        // 100 ms at a 50 minute day advances the shared calendar by 2.88 s.
        who.assign_activity( delay, to_moves<int>( 10_seconds ) );
        session.authority.step( 50ms, {} );
        session.authority.step( 50ms, {} );
        REQUIRE( calendar::turn == epoch + 2_seconds );
        effect_on_conditions::process_effect_on_conditions( who, true );
        CHECK( count_queued( once ) == 0 );
        REQUIRE( session.authority.estimated_activity_time() == 1900ms );
        survivor->setpos( *origin + tripoint_rel_ms( 17, 0, 0 ), false );
        survivor->set_realtime_tile_position( 0.375, 0.625 );
        who.last_target = survivor;
        // Distinct IDs detect regeneration in the same order on load.
        auto *car = area.add_vehicle( vproto_id( "none" ), area.get_bub( parking ),
                                      units::from_degrees( 17.25 ), 0, 0, false );
        REQUIRE( car );
        REQUIRE( car->install_part( area, point_rel_ms::zero, vpart_id( "frame" ) ) >= 0 );
        const int part = car->install_part( area, point_rel_ms::zero, vpart_id( "trunk" ) );
        REQUIRE( part >= 0 );
        car->realtime_entity_id = 9101;
        car->realtime_last_part = 40;
        REQUIRE( realtime::ensure_part_identity( *car, part ) );
        REQUIRE( car->part( part ).realtime_part_id == 41 );
        car->velocity = 100;
        car->realtime_pose = realtime::vehicle_pose{ parking.x() + 0.375, parking.y() + 0.625,
                                                    17.25, 100.25 };
        item bag( itype_id( "backpack" ) );
        REQUIRE( bag.put_in( item( itype_id( "rock" ) ), pocket_type::CONTAINER ).success() );
        const auto stored = car->add_item( area, car->part( part ), bag );
        REQUIRE( stored );
        item &packed = **stored;
        packed.realtime_item_id = 9102;
        packed.only_item().realtime_item_id = 9103;
        auto *ride = area.add_vehicle( vproto_id( "none" ), area.get_bub( cabin ),
                                       units::from_degrees( 0 ), 0, 0, false );
        REQUIRE( ride );
        REQUIRE( ride->install_part( area, point_rel_ms::zero, vpart_id( "frame" ) ) >= 0 );
        const int occupied = ride->install_part( area, point_rel_ms::zero, vpart_id( "seat" ) );
        REQUIRE( occupied >= 0 );
        REQUIRE( ride->install_part( area, point_rel_ms::zero, vpart_id( "controls" ) ) >= 0 );
        ride->realtime_entity_id = 9104;
        ride->realtime_last_part = 60;
        REQUIRE( realtime::ensure_part_identity( *ride, occupied ) );
        ride->part( occupied ).set_flag( vp_flag::passenger_flag );
        ride->part( occupied ).passenger_id = who.getID();
        who.in_vehicle = true;
        who.controlling_vehicle = true;
        area.rebuild_vehicle_level_caches();
        REQUIRE( realtime::remember_seat( area, who ) );
        // Distinct bodies can share a projection cell, including riders on
        // different mounts. Keep decisions suspended while checking reload.
        const auto left = area.place_npc( area.get_bub( shared ).xy(), npc_template_id( "test_talker" ) );
        const auto right = area.place_npc( area.get_bub( shared + point::east ).xy(),
                                          npc_template_id( "test_talker" ) );
        REQUIRE( left != right );
        g->load_npcs();
        vehicle *shuttle = nullptr;
        if( !keep || compressed ) {
            shuttle = area.add_vehicle( vproto_id( "none" ), area.get_bub( shared ),
                                        units::from_degrees( 0 ), 0, 0, false );
            REQUIRE( shuttle );
            shuttle->realtime_entity_id = 9200;
        }
        for( int i = 0; i < 2; ++i ) {
            npc *person = g->find_npc( i == 0 ? left : right );
            REQUIRE( person );
            person->add_effect( efftype_id( "npc_suspend" ), 24_hours, true );
            person->add_effect( efftype_id( "deaf" ), 120_turns );
            person->resume_realtime_actions( session.authority.time().action_time );
            person->realtime_next_decision = 3500ms;
            person->set_realtime_entity_id( 9201 + i );
            if( shuttle ) {
                const point_rel_ms mount( i, 0 );
                REQUIRE( shuttle->install_part( area, mount, vpart_id( "frame" ) ) >= 0 );
                const int seat = shuttle->install_part( area, mount, vpart_id( "seat" ) );
                REQUIRE( seat >= 0 );
                REQUIRE( realtime::ensure_part_identity( *shuttle, seat ) );
                if( !keep ) {
                    shuttle->part( seat ).set_flag( vp_flag::passenger_flag );
                    shuttle->part( seat ).passenger_id = person->getID();
                    person->in_vehicle = true;
                }
            }
            person->setpos( shared, false );
            person->set_realtime_tile_position( i == 0 ? 0.125 : 0.875, 0.5 );
        }
        area.rebuild_vehicle_level_caches();
        REQUIRE( g->save() );
        CHECK( ride->get_passenger( occupied ) == &who );
        REQUIRE( world.world_saves.size() == 2 );
        return;
    }
    int found_npcs = 0;
    for( npc &person : g->all_npcs() ) {
        const auto id = person.realtime_entity_id();
        if( id != 9201 && id != 9202 ) {
            continue;
        }
        CAPTURE( id );
        CHECK_FALSE( found_npcs & ( 1 << ( id - 9201 ) ) );
        found_npcs |= 1 << ( id - 9201 );
        CHECK( person.is_active() );
        CHECK( person.realtime_next_status == ( finished ? 3100ms : step == "verify" ? 2100ms : 1100ms ) );
        CHECK( person.realtime_next_decision == 3500ms );
        CHECK( person.get_effect_dur( efftype_id( "deaf" ) ) == 120_turns );
        CHECK( person.pos_abs() == shared );
        CHECK( person.realtime_tile_position()[0] == ( id == 9201 ? 0.125 : 0.875 ) );
        CHECK( person.in_vehicle == !keep );
        if( !keep ) {
            const vehicle *shuttle = realtime::passenger_vehicle( area, person );
            REQUIRE( shuttle );
            CHECK( shuttle->realtime_entity_id == 9200 );
            const int part = realtime::passenger_seat( *shuttle, person );
            REQUIRE( part >= 0 );
            CHECK( shuttle->part( part ).mount == point_rel_ms( id == 9201 ? 0 : 1, 0 ) );
        }
    }
    CHECK( found_npcs == 3 );
    const auto ride_at = area.veh_at( area.get_bub( cabin ) );
    REQUIRE( ride_at );
    vehicle &ride = ride_at->vehicle();
    const int seat = ride.avail_part_with_feature( point_rel_ms::zero, "BOARDABLE" );
    REQUIRE( seat >= 0 );
    if( step == "successor" ) {
        CHECK( who.in_vehicle );
        CHECK( who.controlling_vehicle );
        CHECK( ride.get_passenger( seat ) == &who );
    } else if( step == "resume" ) {
        CHECK_FALSE( who.controlling_vehicle );
        if( keep ) {
            // A different seat on the same mount or another occupant at
            // the projected position must prevent reclaiming the cabin.
            CHECK_FALSE( who.in_vehicle );
            CHECK( ride.boarded_parts().empty() );
            CHECK_FALSE( area.veh_at( who.pos_bub( area ) ) );
            if( compressed ) {
                CHECK( survivor->pos_abs() == cabin );
                CHECK( survivor->pos_abs() != who.pos_abs() );
            }
        } else {
            REQUIRE( who.in_vehicle );
            CHECK( ride.get_passenger( seat ) == &who );
            CHECK( who.pos_abs() == cabin );
            CHECK( who.realtime_tile_position()[0] == Approx( compressed ? 0.375 : 0.25 ) );
            CHECK( who.realtime_tile_position()[1] == Approx( 0.75 ) );
        }
    } else {
        CHECK( ride.boarded_parts().empty() );
        CHECK_FALSE( who.in_vehicle );
    }
    if( step == "resume" ) {
        // The original survivor completed a different assignment of the same
        // type. Its 40 steps advance world time but never pay this one's cost.
        REQUIRE( who.activity.id() == delay );
        game::realtime_world_session session( *g, local, world.simulation_settings().day_minutes );
        auto &sim = session.authority;
        CHECK( sim.time().tick.value == 42 );
        CHECK( sim.time().calendar_elapsed == 60480ms );
        CHECK( calendar::turn == epoch + 60_seconds );
        REQUIRE( sim.estimated_activity_time() == 1900ms );
        sim.step( 50ms, {} );
        CHECK( sim.estimated_activity_time() == 1850ms );
        CHECK( calendar::turn == epoch + 61_seconds );
        return;
    }
    if( successor || step == "revive" ) {
        CHECK( calendar::turn == epoch + 2_seconds );
        // Both saves share the chassis and its contents even though the older
        // character was last saved before the vehicle entered the map.
        const auto vp = area.veh_at( area.get_bub( parking ) );
        REQUIRE( vp );
        auto &car = vp->vehicle();
        REQUIRE( car.realtime_entity_id == 9101 );
        REQUIRE( car.realtime_pose );
        const auto pose = realtime::ground_vehicle_pose( car );
        CHECK( pose.x == parking.x() + 0.375 );
        CHECK( pose.y == parking.y() + 0.625 );
        CHECK( pose.heading == 17.25 );
        CHECK( pose.speed == 100.25 );
        const int part = car.avail_part_with_feature( point_rel_ms::zero, "CARGO" );
        REQUIRE( part >= 0 );
        REQUIRE( car.part( part ).realtime_part_id == 41 );
        auto cargo = car.get_items( car.part( part ) );
        REQUIRE( cargo.size() == 1 );
        REQUIRE( cargo.begin()->realtime_item_id == 9102 );
        REQUIRE( cargo.begin()->num_item_stacks() == 1 );
        CHECK( cargo.begin()->only_item().typeId() == itype_id( "rock" ) );
        CHECK( cargo.begin()->only_item().realtime_item_id == 9103 );
    }
    if( successor ) {
        CHECK( who.last_target.lock().get() == survivor.get() );
        CHECK_FALSE( who.is_dead_state() );
        CHECK_FALSE( awaiting_respawn( who ) );
        CHECK_FALSE( who.has_amount( apple, 1 ) );
        CHECK( who.pos_abs() == *origin + point::east );
        game::realtime_world_session session( *g, local, world.simulation_settings().day_minutes );
        CHECK( session.authority.player_position().x == origin->x() + 1.25 );
        CHECK( session.authority.player_position().y == origin->y() + 0.75 );
        CHECK( session.authority.estimated_activity_time() == 1900ms );
        // Select the original save for the next independent launch.
        const auto original = realtime::startup_character_id( *world_generator, world_name, name );
        REQUIRE( original == name );
        world_generator->last_world_name = world_name;
        world_generator->last_character_name = *original;
        world_generator->save_last_world_info();
        return;
    }
    CHECK( who.has_amount( apple, 1 ) == keep );
    if( step == "revive" ) {
        REQUIRE( awaiting_respawn( who ) );
        REQUIRE( who.is_dead_state() );
        REQUIRE( who.pos_abs() == grave );
        CHECK( who.get_part_wetness( hand ) == 2 );
        CHECK( who.get_part_frostbite_timer( hand ) == 1780 );
        CHECK( who.has_morale( chilled ) == -8 );
        CHECK( who.realtime_tile_position()[0] == 0.375 );
        CHECK( who.realtime_tile_position()[1] == 0.625 );
        game::realtime_world_session session( *g, local, world.simulation_settings().day_minutes );
        auto &sim = session.authority;
        CHECK( sim.time().tick.value == 2 );
        CHECK( sim.time().calendar_elapsed == 2880ms );
        CHECK( sim.time().action_time == 100ms );
        CHECK_FALSE( sim.estimated_activity_time() );
        const auto landing = find_respawn( area, *origin, {} );
        REQUIRE( landing );
        REQUIRE( *landing == *origin );
        REQUIRE( sim.respawn_player( local, *origin, realtime::respawn_search::near_solo_origin ) );
        CHECK( who.pos_abs() == *landing );
        CHECK( who.get_part_temp_cur( hand ) == BODYTEMP_NORM );
        CHECK( who.get_part_temp_conv( hand ) == BODYTEMP_NORM );
        CHECK( who.get_part_wetness( hand ) == 0 );
        CHECK( who.get_part_frostbite_timer( hand ) == 0 );
        CHECK( who.has_morale( chilled ) == 0 );
        CHECK_FALSE( awaiting_respawn( who ) );
        CHECK_FALSE( sim.respawn_player( local, *origin, realtime::respawn_search::near_solo_origin ) );
        CHECK( sim.can_start_interaction() );
        who.assign_activity( delay, to_moves<int>( 10_seconds ) );
        for( int i = 0; i < 27; ++i ) {
            sim.step( 50ms, {} );
        }
        REQUIRE( sim.estimated_activity_time() == 650ms );
        CHECK( calendar::turn == epoch + 41_seconds );
        who.set_part_wetness( hand, 1 );
        who.set_part_frostbite_timer( hand, 75 );
        REQUIRE( g->quicksave() );
    } else {
        CHECK( who.get_part_wetness( hand ) == 1 );
        CHECK( who.get_part_frostbite_timer( hand ) == 75 );
        CHECK( who.has_morale( chilled ) == 0 );
        REQUIRE( who.activity.id() == delay );
        game::realtime_world_session session( *g, local, world.simulation_settings().day_minutes );
        auto &sim = session.authority;
        CHECK( sim.time().tick.value == 29 );
        CHECK( sim.time().calendar_elapsed == 41760ms );
        CHECK( calendar::turn == epoch + 41_seconds );
        REQUIRE( sim.estimated_activity_time() == 650ms );
        for( int i = 0; i < 12; ++i ) {
            sim.step( 50ms, {} );
        }
        REQUIRE( who.activity.id() == delay );
        REQUIRE( sim.estimated_activity_time() == 50ms );
        sim.step( 50ms, {} );
        REQUIRE_FALSE( who.activity );
        get_globals().set_global_value( marker, 3.0 );
        g->unique_npc_despawn( marker );
        if( keep && compressed ) {
            survivor->setpos( cabin, false );
        } else if( keep ) {
            ride.part( seat ).realtime_part_id = ++ride.realtime_last_part;
        } else if( compressed ) {
            ride.realtime_pose = realtime::ground_vehicle_pose( ride );
            ride.realtime_pose->x += 0.125;
        }
        REQUIRE( g->save() );
        world_generator->last_world_name = world_name;
        world_generator->last_character_name = name + " (2)";
        world_generator->save_last_world_info();
    }
    CHECK_FALSE( who.is_dead_state() );
    CHECK_FALSE( awaiting_respawn( who ) );
    CHECK( who.pos_abs() == *origin );
    CHECK( who.has_amount( apple, 1 ) == keep );
}

#endif
