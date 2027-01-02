#include <chrono>
#if defined(_WIN32)
#include <future>
#include <thread>
#endif
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <vector>

#include "activity_actor_definitions.h"
#include "addiction.h"
#include "auto_pickup.h"
#include "avatar.h"
#include "avatar_action.h"
#include "ballistics.h"
#include "bionics.h"
#include "calendar.h"
#include "cata_catch.h"
#include "cata_scope_helpers.h"
#include "cata_path.h"
#include "cata_utility.h"
#include "filesystem.h"
#include "zzip.h"
#include "clzones.h"
#include "craft_command.h"
#include "realtime_work_display.h"
#include "realtime_reading.h"
#include "creature_tracker.h"
#include "debug.h"
#include "dispersion.h"
#include "do_turn.h"
#include "field_type.h"
#include "flag.h"
#include "game.h"
#include "game_inventory.h"
#include "handle_liquid.h"
#include "item.h"
#include "iexamine.h"
#include "item_components.h"
#include "json.h"
#include "json_loader.h"
#include "realtime_fuse.h"
#include "item_location.h"
#include "item_contents.h"
#include "item_pocket.h"
#include "iuse.h"
#include "iuse_actor.h"
#include "level_cache.h"
#include "lightmap.h"
#include "map.h"
#include "map_helpers.h"
#include "monster.h"
#include "monattack.h"
#include "monster_ai_profile.h"
#include "npc.h"
#include "npctalk.h"
#include "options_helpers.h"
#include "overmap.h"
#include "overmapbuffer.h"
#include "path_info.h"
#include "player_helpers.h"
#include "projectile.h"
#include "magic.h"
#include "realtime_atm.h"
#include "realtime_creature_progress.h"
#include "realtime_device_work.h"
#include "realtime_fling.h"
#include "realtime_furniture.h"
#include "realtime_grab.h"
#include "dialogue.h"
#include "realtime_game_save.h"
#include "realtime_grooming.h"
#include "realtime_item_work.h"
#include "realtime_vat.h"
#include "realtime_vending.h"
#include "realtime_maple.h"
#include "realtime_processor.h"
#include "realtime_mount.h"
#include "realtime_npc_work.h"
#include "realtime_toolmod.h"
#include "talker_topic.h"
#include "realtime_spell_study.h"
#include "realtime_spell_cast.h"
#include "fp3d_spell_preview.h"
#include "realtime_robot.h"
#include "realtime_bash.h"
#include "realtime_camera_aim.h"
#include "realtime_door_activity.h"
#include "realtime_elevator.h"
#include "realtime_melee_reach.h"
#include "realtime_modal_input.h"
#include "realtime_wait.h"
#include "action.h"
#include "input_context.h"
#include "realtime_player_simulation.h"
#include "realtime_achievements.h"
#include "realtime_messages.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include "fp3d_peer_inventory.h"
#endif
#include "realtime_regions.h"
#include "current_map.h"
#include "event_bus.h"
#include "stats_tracker.h"
#include "achievement.h"
#include "scoped_rng.h"
#include "realtime_vehicle.h"
#include "realtime_workbench.h"
#include "vehicle_selector.h"
#include "recipe.h"
#include "scent_map.h"
#include "skill.h"
#include "sounds.h"
#include "timed_event.h"
#include "trap.h"
#include "uistate.h"
#include "veh_appliance.h"
#include "veh_utils.h"
#include "vehicle.h"
#include "vpart_position.h"
#include "weather.h"
#include "weather_type.h"
#include "worldfactory.h"

using namespace std::chrono_literals;

TEST_CASE( "realtime_glide_uses_the_action_clock_and_continuous_position",
           "[simulation_mode][realtime_native][glide]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_avatar();
    clear_map( 0, 1 );
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    REQUIRE( here.supports_zlevels() );
    const tripoint_bub_ms origin( 62, 62, 1 );
    const auto ground = origin + tripoint_rel_ms::below;
    const trait_id wings( "WINGS_BIRD" );
    const efftype_id gliding( "gliding" );
    const auto start = here.get_abs( origin );
    on_out_of_scope restore( [&] {
        you.activity = player_activity();
        you.remove_effect( gliding );
        you.remove_effect( efftype_id( "stunned" ) );
        you.unset_mutation( wings );
        if( here.get_abs_sub().z() != 0 ) {
            g->vertical_shift( 0 );
            g->update_map( you, true );
        }
        g->set_safe_mode( SAFE_MODE_ON );
    } );
    for( int x = -1; x <= 8; ++x ) {
        for( int y = -1; y <= 8; ++y ) {
            const tripoint_rel_ms delta( x, y, 0 );
            here.ter_set( ground + delta, ter_id( "t_floor" ) );
            here.ter_set( origin + delta, ter_id( "t_open_air" ) );
        }
    }
    here.ter_set( origin, ter_id( "t_floor" ) );
    you.setpos( here, ground );
    g->vertical_shift( 1 );
    g->update_map( you, true );
    REQUIRE( you.pos_abs() == start );
    you.set_mutation( wings );
    REQUIRE( you.can_fly() );
    you.set_realtime_tile_position( 0.25, 0.5 );
    constexpr player_id player{ 1 };
    const int minutes = GENERATE( 30, 50, 90 );
    native_player_simulation authority( *g, here, you, get_creature_tracker(),
                                        get_weather(), get_timed_events(), get_scent(), player, minutes );
    const bool diagonal = GENERATE( false, true );
    const int distance = diagonal ? 4 : 5;
    const auto heading = diagonal ? tripoint_rel_ms::south_east : tripoint_rel_ms::east;
    you.assign_activity( glide_activity_actor( &you, diagonal ? 7 : 6, distance ) );
    REQUIRE( you.has_effect( gliding ) );
    REQUIRE_FALSE( can_cancel_activity_by_input( you.activity ) );
    REQUIRE( you.pos_abs() == start );
    const auto round_trip = [&] {
        std::ostringstream data;
        JsonOut js( data );
        you.activity.serialize( js );
        player_activity restored;
        restored.deserialize( json_loader::from_string( data.str() ).get_object() );
        REQUIRE( restored.id() == activity_id( "ACT_GLIDE" ) );
        REQUIRE( restored.values == you.activity.values );
        REQUIRE( restored.placement == you.pos_abs() );
        REQUIRE( restored.coords == you.activity.coords );
        you.activity = restored;
    };
    player_command manual;
    manual.sequence = 1;
    manual.movement.x = -1;
    manual.combat.cancel_pressed = true;
    authority.step( 50ms, { { player, manual } } );
    REQUIRE( you.pos_abs() == start );
    CHECK( authority.player_position().x == Approx( start.x() + 0.375 ) );
    round_trip();
    for( int i = 1; i < 10; ++i ) {
        authority.step( 50ms, {} );
    }
    REQUIRE( you.pos_abs() == start + heading );
    REQUIRE( you.activity );
    CHECK( authority.player_position().x == Approx( start.x() + 1.5 ) );
    SECTION( "flight crosses the correct layer once after loading mid-step" ) {
        for( int i = 0; i < distance * 10; ++i ) {
            if( i == 7 ) {
                round_trip();
            }
            const auto before = authority.player_position();
            REQUIRE( before.z == 1 );
            authority.step( 50ms, {} );
            const auto after = authority.player_position();
            CHECK( after.x - before.x == Approx( 0.1 ).margin( 1e-7 ) );
            CHECK( after.y - before.y == Approx( diagonal ? 0.1 : 0.0 ).margin( 1e-7 ) );
        }
        CHECK( you.pos_abs() == start + heading * ( distance + 1 ) + tripoint_rel_ms::below );
        CHECK( here.get_abs_sub().z() == 0 );
        CHECK( authority.player_position().z == 0 );
    }
    SECTION( "touching a platform lands before the descent clock expires" ) {
        here.ter_set( origin + heading * 2, ter_id( "t_floor" ) );
        for( int i = 0; i < 10 && you.activity; ++i ) {
            authority.step( 50ms, {} );
        }
        CHECK( you.pos_abs() == start + heading * 2 );
    }
    SECTION( "a new wall stops the full hull without sliding through a corner" ) {
        here.ter_set( origin + heading + tripoint_rel_ms::east, ter_id( "t_wall" ) );
        for( int i = 0; i < 10 && you.activity; ++i ) {
            authority.step( 50ms, {} );
        }
        CHECK( you.pos_abs() == start + heading + tripoint_rel_ms::below );
        CHECK( authority.player_position().z == 0 );
    }
    SECTION( "a solid support below cannot absorb the falling avatar" ) {
        here.ter_set( ground + heading, ter_id( "t_wall" ) );
        you.add_effect( efftype_id( "stunned" ), 1_minutes );
        authority.step( 50ms, {} );
        CHECK( you.pos_abs() == start + heading );
        CHECK( here.passable( you.pos_bub( here ) ) );
    }
    SECTION( "losing flight capability removes the persistent effect and restores gravity" ) {
        you.unset_mutation( wings );
        authority.step( 50ms, {} );
        CHECK( you.pos_abs() == start + heading + tripoint_rel_ms::below );
    }
    CHECK_FALSE( you.activity );
    CHECK_FALSE( you.has_effect( gliding ) );
    CHECK( authority.player_position().z == you.posz() );
}

TEST_CASE( "realtime_crops_grow_without_reloading_the_map", "[realtime_native][calendar][farm]" )
{
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_avatar();
    clear_map();
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    tracker.set_continuous_projection( true );
    map &here = get_map();
    const tripoint_bub_ms plot( 64, 65, 0 );
    on_out_of_scope restore( [&]() {
        here.furn_set( plot, furn_str_id::NULL_ID() );
        here.ter_set( plot, ter_id( "t_grass" ) );
        here.i_clear( plot );
        tracker.set_continuous_projection( previous );
    } );
    calendar::turn = calendar::turn_zero + 100_days;
    SECTION( "a planted seed advances only on a crossed check and stops at harvest" ) {
        item seed( itype_id( "seed_carrot" ), calendar::turn );
        const auto epoch = seed.get_plant_epoch( 3 );
        REQUIRE( epoch > 0_turns );
        seed.set_age( epoch );
        seed.set_flag( flag_id( "HIDDEN_ITEM" ) );
        here.add_item( plot, seed );
        here.furn_set( plot, furn_str_id( "f_plant_seed" ) );
        here.process_realtime_crops( calendar::turn );
        CHECK( here.furn( plot ) == furn_str_id( "f_plant_seed" ).id() );
        here.process_realtime_crops( calendar::turn - 48_seconds );
        CHECK( here.furn( plot ) == furn_str_id( "f_plant_seedling" ).id() );
        const time_point start = calendar::turn;
        calendar::turn += epoch * 4;
        here.process_realtime_crops( start );
        CHECK( here.furn( plot ) == furn_str_id( "f_plant_harvest" ).id() );
    }
    SECTION( "harvested fruit trees recover after a season" ) {
        here.ter_set( plot, ter_id( "t_tree_apple_harvested" ) );
        here.process_realtime_crops( calendar::turn - 1_seconds );
        CHECK( here.ter( plot ) == ter_id( "t_tree_apple_harvested" ) );
        const time_point start = calendar::turn;
        calendar::turn += calendar::season_length();
        here.process_realtime_crops( start );
        CHECK( here.ter( plot ) == ter_id( "t_tree_apple" ) );
    }
}

TEST_CASE( "realtime_health_timers_follow_interaction_rate", "[realtime_native][realtime_status]" )
{
    using namespace realtime;
    const int rate = GENERATE( 1, 10, 100 );
    const int day = GENERATE( 30, 1440 );
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_map();
    clear_avatar();
    map &here = get_map();
    avatar &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 60, 60, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setpos( here, tripoint_bub_ms( 63, 63, 0 ) );
    WORLD custom( "health timers" );
    custom.load_options( json_loader::from_string( R"([
        {"name":"WORLD_SIMULATION_MODE","value":"modern_realtime"},
        {"name":"REALTIME_INTERACTION_RATE","value":")" + std::to_string( rate ) + R"("}
    ])" ).get_array() );
    restore_on_out_of_scope restore_world( world_generator->active_world );
    world_generator->active_world = &custom;
    REQUIRE( interaction_rate() == rate );
    const efftype_id poison( "foodpoison" ), stun( "stunned" );
    const efftype_id medicine( rate == 100 ? "strong_antibiotic" : "antibiotic" );
    const efftype_id wound( "bite" ), recovery( "recover" );
    const bodypart_id chest( "torso" );
    const auto elapsed = time_duration::from_turns( rate );
    {
        native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                      get_timed_events(), get_scent(), player_id{ 1 }, day );
        REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
        for( avatar *who : { &host, &guest } ) {
            who->add_effect( poison, 1_hours );
            who->add_effect( medicine, 1_hours );
            who->add_effect( stun, 10_turns );
            who->add_effect( recovery, elapsed );
            who->add_effect( wound, 5_turns, chest, true );
        }
        for( int i = 0; i < 19; ++i ) {
            sim.step( 50ms, {} );
        }
        CHECK( host.get_effect_dur( poison ) == 1_hours );
        CHECK( guest.has_effect( recovery ) );
        sim.step( 50ms, {} );
        for( avatar *who : { &host, &guest } ) {
            CHECK( who->get_effect_dur( poison ) == 1_hours - elapsed );
            CHECK( who->get_effect_dur( medicine ) == 1_hours - elapsed );
            CHECK_FALSE( who->has_effect( recovery ) );
            CHECK( who->get_effect_dur( stun ) == 9_turns );
            if( rate == 100 ) {
                CHECK_FALSE( who->has_effect( wound, chest ) );
            } else {
                CHECK( who->get_effect_dur( wound, chest ) == 5_turns + time_duration::from_turns( rate / 8 ) );
            }
        }
        sim.detach_guest( player_id{ 2 } );
    }
    host.process_turn();
    CHECK( host.get_effect_dur( poison ) == 1_hours - elapsed - 1_turns );
}

TEST_CASE( "realtime_prolonged_effects_and_recovery_follow_active_rate",
           "[realtime_native][realtime_status]" )
{
    using namespace realtime;
    const bool multiplayer = GENERATE( false, true );
    const int day = GENERATE( 1, 1440 );
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_map();
    clear_avatar();
    map &here = get_map();
    avatar &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 60, 60, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setpos( here, tripoint_bub_ms( 63, 63, 0 ) );
    WORLD custom( "medical clock" );
    const auto rate = [&]( int speed ) {
        custom.load_options( json_loader::from_string( R"([
            {"name":"WORLD_SIMULATION_MODE","value":"modern_realtime"},
            {"name":"REALTIME_INTERACTION_RATE","value":")" + std::to_string( speed ) + R"("}
        ])" ).get_array() );
        REQUIRE( interaction_rate() == speed );
    };
    restore_on_out_of_scope restore_world( world_generator->active_world );
    world_generator->active_world = &custom;
    rate( 100 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, day );
    std::vector<avatar *> players{ &host };
    if( multiplayer ) {
        REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
        players.push_back( &guest );
    }
    const auto advance = [&]( int seconds ) {
        for( int i = 0; i < seconds * 20; ++i ) {
            sim.step( 50ms, {} );
        }
    };
    const efftype_id blind( "blind" ), deaf( "deaf" ), serum( "regen_serum_main" );
    const efftype_id crash( "regen_serum_crash_fatigue" );
    const vitamin_id blood( "blood" ), redcells( "redcells" );
    SECTION( "long sensory loss keeps its rate until expiry, a new flash does not" ) {
        for( avatar *who : players ) {
            who->add_effect( blind, 150_seconds );
            who->add_effect( deaf, 20_seconds );
            who->add_effect( efftype_id( "hallu" ), 17293_seconds );
            who->add_effect( efftype_id( "nightmares" ), 18_hours );
            who->add_effect( efftype_id( "shakes" ), 1_hours );
        }
        advance( 1 );
        for( avatar *who : players ) {
            CHECK( who->get_effect_dur( blind ) == 50_seconds );
            CHECK( who->get_effect_dur( deaf ) == 19_seconds );
            CHECK( who->has_effect( efftype_id( "visuals" ) ) );
            CHECK( who->get_effect_dur( efftype_id( "nightmares" ) ) == 18_hours - 100_seconds );
            CHECK( who->get_effect_dur( efftype_id( "shakes" ) ) == 1_hours - 100_seconds );
        }
        advance( 1 );
        for( avatar *who : players ) {
            CHECK_FALSE( who->has_effect( blind ) );
            who->add_effect( blind, 10_seconds );
        }
        advance( 1 );
        for( avatar *who : players ) {
            CHECK( who->get_effect_dur( blind ) == 9_seconds );
        }
    }
    SECTION( "serum callback and effect end together even across calendar jumps" ) {
        for( avatar *who : players ) {
            who->add_effect( serum, 150_seconds );
            who->queued_effect_on_conditions.push( { effect_on_condition_id( "EOC_APPLY_REGEN_SERUM_CRASH" ),
                                                    calendar::turn + 150_seconds, {} } );
        }
        advance( 1 );
        for( avatar *who : players ) {
            CHECK( who->get_effect_dur( serum ) == 50_seconds );
            CHECK_FALSE( who->has_effect( crash ) );
        }
        advance( 1 );
        for( avatar *who : players ) {
            CHECK_FALSE( who->has_effect( serum ) );
            CHECK( who->has_effect( crash ) );
        }
    }
    SECTION( "medical recovery is independent of calendar days and preserved across rate changes" ) {
        restore_on_out_of_scope restore_addictions( host.addictions );
        const vitamin_id drug( "vit_bloodthinner" );
        const bodypart_id chest( "torso" );
        const efftype_id dressing( "bandaged" );
        for( avatar *who : players ) {
            who->vitamin_set( drug, 8 );
            who->add_effect( dressing, 1_hours, chest );
            who->set_pain( 100 );
            who->set_painkiller( 10 );
            who->set_stim( 10 );
            who->vitamin_set( blood, -1000 );
            who->vitamin_set( redcells, -1000 );
            who->addictions.emplace_back( addiction_id( "nicotine" ), 1 );
            who->add_effect( efftype_id( "hay_fever" ), 300_seconds );
        }
        advance( 2 );
        rate( 25 );
        advance( 3 );
        for( avatar *who : players ) {
            CHECK( who->get_painkiller() == 10 );
            CHECK( who->get_stim() == 10 );
            CHECK( who->has_effect( dressing, chest ) );
            CHECK( who->vitamin_get( drug ) == 6 );
            CHECK( who->get_effect_dur( efftype_id( "hay_fever" ) ) == 25_seconds );
        }
        advance( 1 );
        for( avatar *who : players ) {
            CHECK_FALSE( who->has_effect( efftype_id( "hay_fever" ) ) );
            CHECK( who->get_pain() < 100 );
            CHECK( who->get_painkiller() == 9 );
            CHECK( who->get_stim() == 9 );
            // On a full-health limb the native healing pass removes the dressing.
            CHECK_FALSE( who->has_effect( dressing, chest ) );
            CHECK( who->vitamin_get( drug ) == 5 );
            CHECK( who->vitamin_get( blood ) == -950 );
            CHECK( who->vitamin_get( redcells ) == -975 );
            REQUIRE_FALSE( who->addictions.empty() );
            CHECK( who->addictions.back().sated == 55_minutes );
        }
    }
    if( multiplayer ) {
        sim.detach_guest( player_id{ 2 } );
    }
}

TEST_CASE( "realtime_grab_slowdown_allows_host_and_guest_to_walk", "[realtime_status][grab_slow]" )
{
    using namespace realtime;
    const bool multiplayer = GENERATE( false, true );
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_map();
    clear_avatar();
    clear_npcs();
    map &here = get_map();
    avatar &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 60, 60, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setpos( here, tripoint_bub_ms( 64, 64, 0 ) );
    const bodypart_str_id limb( "arm_l" );
    const efftype_id grabbed( "grabbed" );
    std::vector<avatar *> players{ &host };
    if( multiplayer ) {
        players.push_back( &guest );
    }
    for( avatar *body : players ) {
        monster &zed = spawn_test_monster( "mon_zombie", body->pos_bub( here ) + point::north );
        zed.add_grab( limb );
        zed.realtime_next_status = 1000ms;
        zed.realtime_next_decision = 10s;
        body->add_effect( grabbed, 1_days, limb.id(), true, 100 );
    }
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    if( multiplayer ) {
        REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    }
    const auto x = []( avatar &body ) {
        return body.pos_abs().x() + body.realtime_tile_position()[0];
    };
    std::vector<double> start;
    for( avatar *body : players ) {
        start.push_back( x( *body ) );
    }
    const auto step = [&]( int sequence ) {
        player_command cmd;
        cmd.sequence = sequence;
        cmd.movement.x = 1;
        std::vector<command_envelope> commands{ { player_id{ 1 }, cmd } };
        if( multiplayer ) {
            commands.push_back( { player_id{ 2 }, cmd } );
        }
        sim.step( 50ms, commands );
    };
    step( 1 );
    std::vector<double> held;
    for( avatar *body : players ) {
        REQUIRE( body->has_effect( grabbed ) );
        held.push_back( x( *body ) );
        body->remove_effect( grabbed );
    }
    step( 2 );
    for( size_t i = 0; i < players.size(); ++i ) {
        CAPTURE( i, multiplayer );
        const double slow = held[i] - start[i];
        const double free = x( *players[i] ) - held[i];
        CHECK( slow > 0 );
        CHECK( free > 0 );
        CHECK( slow == Approx( free * .25 ).margin( .001 ) );
    }
    if( multiplayer ) {
        sim.detach_guest( player_id{ 2 } );
    }
}

TEST_CASE( "realtime_grip_speed_counts_distinct_attackers_per_player", "[realtime_status][grab_slow]" )
{
    using namespace realtime;
    const bool multiplayer = GENERATE( false, true );
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_map();
    clear_avatar();
    clear_npcs();
    map &here = get_map();
    avatar &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 60, 60, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setpos( here, tripoint_bub_ms( 60, 62, 0 ) );
    const auto spawn = [&]( int x, int y ) -> monster & {
        monster &zed = spawn_test_monster( "mon_zombie", tripoint_bub_ms( x, y, 0 ) );
        zed.realtime_next_status = 1000ms;
        zed.realtime_next_decision = 10s;
        return zed;
    };
    // Both middle zombies are adjacent to both players and hold the same
    // limb on different victims. In solo play the second is just a bystander.
    monster &first = spawn( 60, 61 );
    monster &other = spawn( 59, 61 );
    monster &second = spawn( 60, 59 );
    monster &third = spawn( 59, 59 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    if( multiplayer ) {
        REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    }
    const efftype_id grabbed( "grabbed" );
    const auto hold = [&]( monster &zed, avatar &body, const char *part ) {
        const bodypart_str_id limb( part );
        add_grip( zed, body, limb );
        body.add_effect( grabbed, 1_days, limb.id(), true, 30 );
    };
    const auto x = []( const avatar &body ) {
        return body.pos_abs().x() + body.realtime_tile_position()[0];
    };
    int seq = 0;
    const auto walk = [&]() {
        const double a = x( host );
        const double b = x( guest );
        player_command cmd;
        cmd.sequence = ++seq;
        cmd.movement.x = 1;
        std::vector<command_envelope> commands{ { player_id{ 1 }, cmd } };
        if( multiplayer ) {
            commands.push_back( { player_id{ 2 }, cmd } );
        }
        sim.step( 50ms, commands );
        return std::make_pair( x( host ) - a, x( guest ) - b );
    };
    const auto free = walk();
    REQUIRE( free.first > 0 );
    REQUIRE_FALSE( host.has_effect( grabbed ) );
    if( multiplayer ) {
        REQUIRE( free.second > 0 );
        REQUIRE_FALSE( guest.has_effect( grabbed ) );
        hold( other, guest, "arm_l" );
        REQUIRE( holds_limb( other, guest, bodypart_str_id( "arm_l" ) ) );
        REQUIRE_FALSE( holds_limb( other, host, bodypart_str_id( "arm_l" ) ) );
    }
    hold( first, host, "arm_l" );
    const auto check_speed = [&]( int count ) {
        CAPTURE( multiplayer, count );
        const auto delta = walk();
        CHECK( delta.first > 0 );
        CHECK( delta.first == Approx( free.first * ( count ? .25 / count : 1.0 ) ).margin( .001 ) );
        if( multiplayer ) {
            CHECK( delta.second == Approx( free.second * .25 ).margin( .001 ) );
        }
    };
    check_speed( 1 );
    hold( first, host, "arm_r" );
    check_speed( 1 );
    hold( second, host, "torso" );
    check_speed( 2 );
    hold( third, host, "head" );
    check_speed( 3 );
    third.remove_grab( bodypart_str_id( "head" ) );
    check_speed( 2 );
    host.remove_effect( grabbed );
    check_speed( 0 );
    if( multiplayer ) {
        sim.detach_guest( player_id{ 2 } );
    }
}

TEST_CASE( "realtime_orphan_grabs_clear_on_idle_or_movement", "[realtime_native][realtime_status]" )
{
    using namespace realtime;
    const bool multiplayer = GENERATE( false, true );
    const bool moving = GENERATE( false, true );
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_map();
    clear_avatar();
    map &here = get_map();
    avatar &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 60, 60, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setpos( here, tripoint_bub_ms( 63, 63, 0 ) );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    std::vector<avatar *> players{ &host };
    if( multiplayer ) {
        REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
        players.push_back( &guest );
    }
    const efftype_id grabbed( "grabbed" );
    for( avatar *who : players ) {
        who->add_effect( grabbed, 1_days, bodypart_id( "arm_l" ), true, 30 );
        who->add_effect( grabbed, 1_days, bodypart_id( "torso" ), true, 20 );
        REQUIRE( who->has_effect( grabbed ) );
    }
    if( moving ) {
        player_command cmd;
        cmd.sequence = 1;
        cmd.movement.x = 1;
        sim.step( 50ms, { { player_id{ 1 }, cmd }, { player_id{ 2 }, cmd } } );
    } else {
        for( int i = 0; i < 20; ++i ) {
            sim.step( 50ms, {} );
        }
    }
    for( avatar *who : players ) {
        CHECK_FALSE( who->has_effect( grabbed ) );
    }
    if( multiplayer ) {
        sim.detach_guest( player_id{ 2 } );
    }
}

TEST_CASE( "realtime_character_status_checks_crossed_minutes_once", "[realtime_native][calendar]" )
{
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_avatar();
    clear_map();
    avatar &you = get_avatar();
    you.setpos( get_map(), tripoint_bub_ms( 65, 65, 0 ) );
    you.set_stim( -70 );
    const time_point boundary = calendar::turn_zero + 12_hours + 10_minutes;
    const int before = you.get_sleepiness();
    SECTION( "normal 48x clock crosses ten minutes without landing on it" ) {
        calendar::turn = boundary + 17_seconds;
        you.process_realtime_second( boundary - 31_seconds );
        const int after = you.get_sleepiness();
        CHECK( after >= before + 1 );
        CHECK( after <= before + 2 );
        calendar::turn += 48_seconds;
        you.process_realtime_second( boundary + 17_seconds );
        CHECK( you.get_sleepiness() == after );
    }
    SECTION( "a longer interval accounts for every crossed boundary" ) {
        calendar::turn = boundary + 20_minutes;
        you.process_realtime_second( boundary - 1_seconds );
        CHECK( you.get_sleepiness() >= before + 3 );
        CHECK( you.get_sleepiness() <= before + 6 );
    }
    SECTION( "classic turns still trigger only on the exact boundary" ) {
        calendar::turn = boundary - 1_seconds;
        you.suffer();
        CHECK( you.get_sleepiness() == before );
        calendar::turn = boundary;
        you.suffer();
        CHECK( you.get_sleepiness() >= before + 1 );
        CHECK( you.get_sleepiness() <= before + 2 );
    }
}

TEST_CASE( "realtime_zone_butchery_uses_work_budget_and_rechecks_the_corpse",
           "[realtime_native][zones][butchery]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms start( 65, 65, 0 );
    const auto site = start + tripoint_rel_ms( 3, 0, 0 );
    you.setpos( here, start );
    you.set_wielded_item( item( itype_id( "knife_huge" ) ) );
    auto corpse = here.add_item_or_charges_ret_loc( site,
                  item::make_corpse( mtype_id( "mon_rabbit" ), calendar::turn ) );
    REQUIRE( corpse );
    here.build_map_cache( 0, true );
    zone_manager &zones = zone_manager::get_manager();
    zones.add( "Work", zone_type_id( "LOOT_CORPSE" ), faction_id( "your_followers" ), false, true,
               here.get_abs( site ), here.get_abs( site ) );
    on_out_of_scope clear_zone( [&]() { zones.clear(); } );
    const activity_id parent( "ACT_MULTIPLE_BUTCHER" );
    const activity_id full( "ACT_BUTCHER_FULL" );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    you.assign_activity( parent );
    authority.step( 50ms, {} );
    REQUIRE( authority.local_travel_active() );
    for( int i = 0; i < 120 && you.activity.id() != full; ++i ) {
        authority.step( 50ms, {} );
    }
    REQUIRE( you.activity.id() == full );
    authority.step( 50ms, {} );
    REQUIRE( you.activity.moves_total > 0 );
    const int remaining = you.activity.moves_left;
    REQUIRE( remaining > 0 );
    CHECK( remaining < you.activity.moves_total );
    REQUIRE( authority.estimated_activity_time() );
    authority.step( 50ms, {} );
    CHECK( you.activity.moves_left < remaining );
    SECTION( "removed zone preserves progress on the original corpse" ) {
        zones.clear();
        authority.step( 50ms, {} );
        REQUIRE_FALSE( you.activity );
        REQUIRE( corpse );
        const double progress = butcher_get_progress( *corpse, butcher_type::FULL );
        CHECK( progress > 0.0 );
        CHECK( progress < 1.0 );
    }
    SECTION( "a replacement on the same tile is not the assigned target" ) {
        corpse.remove_item();
        auto replacement = here.add_item_or_charges_ret_loc( site,
                           item::make_corpse( mtype_id( "mon_rabbit" ), calendar::turn ) );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        REQUIRE( replacement );
        CHECK( butcher_get_progress( *replacement, butcher_type::FULL ) == 0.0 );
    }
    SECTION( "losing tools before completion prevents output" ) {
        you.get_wielded_item().remove_item();
        you.activity.moves_left = 1;
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( corpse );
    }
    SECTION( "reloaded work retains its budget and hands control back to the zone planner" ) {
        std::ostringstream saved;
        JsonOut out( saved );
        you.activity.serialize( out );
        player_activity restored;
        restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
        REQUIRE( restored.id() == full );
        REQUIRE( restored.moves_total == you.activity.moves_total );
        REQUIRE( restored.moves_left == you.activity.moves_left );
        you.activity = restored;
        you.activity.moves_left = 1;
        authority.step( 50ms, {} );
        CHECK_FALSE( corpse );
        CHECK( you.activity.id() == parent );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
    }
}

TEST_CASE( "realtime_fertilizer_choice_survives_zone_walk_reload",
           "[realtime_native][zones][savegame]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms start( 65, 65, 0 );
    const auto site = start + tripoint_rel_ms( 4, 0, 0 );
    you.setpos( here, start );
    REQUIRE( you.wear_item( item( itype_id( "backpack" ) ), false ) );
    const itype_id fertilizer( "fertilizer_commercial" );
    auto supply = you.i_add( item( fertilizer, calendar::turn ) );
    REQUIRE( supply );
    item seed( itype_id( "seed_carrot" ) );
    seed.set_flag( flag_id( "HIDDEN_ITEM" ) );
    here.add_item( site, seed );
    here.furn_set( site, furn_str_id( "f_plant_seed" ) );
    here.build_map_cache( 0, true );
    zone_manager &zones = zone_manager::get_manager();
    zones.add( "Farm", zone_type_id( "FARM_PLOT" ), faction_id( "your_followers" ), false, true,
               here.get_abs( site ), here.get_abs( site ), make_shared_fast<plot_options>() );
    on_out_of_scope clear_zone( [&]() { zones.clear(); } );
    constexpr player_id player{ 1 };
    std::ostringstream saved;
    {
        native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                            get_timed_events(), get_scent(), player, 30 );
        player_activity job( activity_id( "ACT_FERTILIZE_PLOT" ) );
        job.str_values = { fertilizer.str() };
        you.assign_activity( job );
        authority.step( 50ms, {} );
        REQUIRE( authority.local_travel_active() );
        REQUIRE( supply );
        JsonOut out( saved );
        authority.checkpoint().serialize( out );
    }
    const auto loaded = save_checkpoint::load( json_loader::from_string( saved.str() ).get_object(), 30 );
    REQUIRE( loaded );
    REQUIRE( loaded->zone_walk );
    REQUIRE( loaded->zone_walk->fertilizer == fertilizer.str() );
    const bool lost = GENERATE( false, true );
    if( lost ) {
        supply.remove_item();
    }
    native_player_simulation restored( *g, here, you, get_creature_tracker(), get_weather(),
                                       get_timed_events(), get_scent(), player, 30, &*loaded );
    if( lost ) {
        CHECK_FALSE( you.activity );
        CHECK_FALSE( restored.local_travel_active() );
    }
    for( int i = 0; i < 160 && ( restored.local_travel_active() || you.activity ); ++i ) {
        restored.step( 50ms, {} );
    }
    CHECK_FALSE( restored.local_travel_active() );
    CHECK_FALSE( you.activity );
    CHECK( here.i_at( site ).size() == ( lost ? 1u : 2u ) );
}

TEST_CASE( "realtime_farm_work_revalidates_before_changing_the_plot",
           "[realtime_native][realtime_single_work][zones]" )
{
    using namespace realtime;
    const int minutes = GENERATE( 30, 50, 90 );
    restore_on_out_of_scope restore_calendar( calendar::turn );
    restore_on_out_of_scope restore_temp( get_weather().forced_temperature );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    get_weather().forced_temperature = units::from_celsius( 21 );
    get_weather().clear_temp_cache();
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms start( 65, 65, 0 );
    const auto bed = start + tripoint_rel_ms::east;
    you.setpos( here, start );
    REQUIRE( you.wear_item( item( itype_id( "backpack" ) ), false ) );
    const itype_id seed( "seed_carrot" );
    const activity_id farm( "ACT_MULTIPLE_FARM" );
    const activity_id fertilize( "ACT_FERTILIZE_PLOT" );
    const itype_id fertilizer( "fertilizer_commercial" );
    zone_manager &zones = zone_manager::get_manager();
    on_out_of_scope clear_zone( [&]() { zones.clear(); } );
    const auto plot = [&]( const tripoint_bub_ms &tile, const itype_id &crop ) {
        auto options = make_shared_fast<plot_options>();
        options->deserialize( json_loader::from_string( "{\"seed\":\"" + crop.str() + "\"}" ).get_object() );
        zones.add( "Farm", zone_type_id( "FARM_PLOT" ), faction_id( "your_followers" ), false, true,
                   here.get_abs( tile ), here.get_abs( tile ), options );
    };
    const auto plant = [&]( const tripoint_bub_ms &tile, const char *stage ) {
        item planted( seed );
        planted.set_flag( flag_id( "HIDDEN_ITEM" ) );
        here.add_item( tile, planted );
        here.furn_set( tile, furn_str_id( stage ) );
    };
    plot( bed, seed );
    here.ter_set( bed, ter_str_id( "t_dirtmound" ) );
    here.build_map_cache( 0, true );
    constexpr player_id player{ 1 };
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player, minutes );
    SECTION( "take seeds from a loot zone and plant once" ) {
        const auto supply = start + tripoint_rel_ms::south;
        auto source = here.add_item_or_charges_ret_loc( supply, item( seed, calendar::turn, 1 ) );
        REQUIRE( source );
        zones.add( "Seeds", zone_type_id( "LOOT_UNSORTED" ), faction_id( "your_followers" ),
                   false, true, here.get_abs( supply ), here.get_abs( supply ) );
        you.assign_activity( farm );
        for( int i = 0; i < 60 && you.activity; ++i ) {
            authority.step( 50ms, {} );
        }
        CHECK_FALSE( source );
        CHECK_FALSE( you.activity );
        CHECK( here.furn( bed ) == furn_str_id( "f_plant_seed" ).id() );
        CHECK( here.i_at( bed ).size() == 1 );
    }
    SECTION( "a changed crop selection must not spend the original seed" ) {
        auto source = you.i_add( item( seed, calendar::turn, 1 ) );
        REQUIRE( source );
        you.assign_activity( farm );
        authority.step( 50ms, {} );
        REQUIRE( you.activity.id() == activity_id( "ACT_PLANT_SEED" ) );
        player_activity changed = you.activity;
        changed.placement += tripoint_rel_ms( 1, 0, 0 );
        CHECK_FALSE( you.activity.can_resume_with( changed, you ) );
        changed = you.activity;
        REQUIRE_FALSE( changed.str_values.empty() );
        changed.str_values.front() = "seed_wheat";
        CHECK_FALSE( you.activity.can_resume_with( changed, you ) );
        zones.clear();
        plot( bed, itype_id( "seed_wheat" ) );
        you.activity.moves_left = 1;
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( source );
        CHECK( here.i_at( bed ).empty() );
    }
    SECTION( "tilling needs the selected tool until completion" ) {
        here.ter_set( bed, ter_str_id( "t_dirt" ) );
        you.set_wielded_item( item( itype_id( "shovel" ) ) );
        you.assign_activity( farm );
        authority.step( 50ms, {} );
        REQUIRE( you.activity.id() == activity_id( "ACT_CHURN" ) );
        you.get_wielded_item().remove_item();
        you.activity.moves_left = 1;
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( here.ter( bed ) == ter_str_id( "t_dirt" ).id() );
    }
    SECTION( "harvest and clearing commit only after the activity survives reload" ) {
        const bool overgrown = GENERATE( false, true );
        plant( bed, overgrown ? "f_plant_unharvested_overgrown" : "f_plant_harvest" );
        you.assign_activity( farm );
        authority.step( 50ms, {} );
        REQUIRE( you.activity.id() == activity_id( "ACT_HARVEST" ) );
        REQUIRE( here.i_at( bed ).size() == 1 );
        std::ostringstream saved;
        JsonOut out( saved );
        you.activity.serialize( out );
        player_activity restored;
        restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
        REQUIRE( restored.id() == you.activity.id() );
        you.activity = restored;
        you.activity.moves_left = 1;
        authority.step( 50ms, {} );
        CHECK( you.activity.id() == farm );
        CHECK( here.i_at( bed ).empty() );
        CHECK_FALSE( here.has_furn( bed ) );
    }
    SECTION( "one application costs ten work seconds and cannot be repeated" ) {
        plant( bed, "f_plant_seed" );
        REQUIRE( you.i_add( item( fertilizer, calendar::turn ) ) );
        REQUIRE( you.i_add( item( fertilizer, calendar::turn ) ) );
        player_activity job( fertilize );
        job.str_values = { fertilizer.str() };
        you.assign_activity( job );
        authority.step( 50ms, {} );
        REQUIRE( authority.estimated_activity_time() == 350ms );
        const int moves = you.get_moves();
        for( int i = 0; i < 6; ++i ) {
            authority.step( 50ms, {} );
        }
        CHECK( here.i_at( bed ).size() == 1 );
        authority.step( 50ms, {} );
        CHECK( here.i_at( bed ).size() == 2 );
        CHECK( you.get_moves() == moves );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( here.i_at( bed ).size() == 2 );
    }
    SECTION( "losing the zone during fertilization preserves the plant and fertilizer" ) {
        plant( bed, "f_plant_seed" );
        auto source = you.i_add( item( fertilizer, calendar::turn ) );
        REQUIRE( source );
        player_activity job( fertilize );
        job.str_values = { fertilizer.str() };
        you.assign_activity( job );
        authority.step( 50ms, {} );
        REQUIRE( you.activity );
        zones.clear();
        you.activity.moves_left = 1;
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( source );
        CHECK( here.i_at( bed ).size() == 1 );
    }
}

TEST_CASE( "realtime_zone_fetch_transfers_only_reachable_tools",
           "[realtime_native][realtime_single_work][zones]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms start( 65, 65, 0 );
    const auto site = start + tripoint_rel_ms::east;
    const auto supply = start + tripoint_rel_ms( 0, 4, 0 );
    you.setpos( here, start );
    REQUIRE( you.wear_item( item( itype_id( "backpack" ) ), false ) );
    here.ter_set( site, ter_str_id( "t_trunk" ) );
    const itype_id tool( "hatchet" );
    auto source = here.add_item_or_charges_ret_loc( supply, item( tool ) );
    REQUIRE( source );
    here.build_map_cache( 0, true );
    zone_manager &zones = zone_manager::get_manager();
    const faction_id allies( "your_followers" );
    zones.add( "Work", zone_type_id( "CHOP_TREES" ), allies, false, true,
               here.get_abs( site ), here.get_abs( site ) );
    zones.add( "Tools", zone_type_id( "LOOT_TOOLS" ), allies, false, true,
               here.get_abs( supply ), here.get_abs( supply ) );
    on_out_of_scope clear_zone( [&]() { zones.clear(); } );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    you.assign_activity( activity_id( "ACT_MULTIPLE_CHOP_TREES" ) );
    authority.step( 50ms, {} );
    REQUIRE( authority.local_travel_active() );
    REQUIRE( source );
    CHECK( you.amount_of( tool ) == 0 );
    SECTION( "the tool disappears while walking" ) {
        source.remove_item();
        for( int i = 0; i < 160 && ( authority.local_travel_active() || you.activity ); ++i ) {
            authority.step( 50ms, {} );
        }
        CHECK_FALSE( you.activity );
        CHECK_FALSE( authority.local_travel_active() );
        CHECK( you.amount_of( tool ) == 0 );
        CHECK( here.ter( site ) == ter_str_id( "t_trunk" ).id() );
    }
    SECTION( "fetch once and return to the work site" ) {
        for( int i = 0; i < 240 && you.activity.id() != activity_id( "ACT_CHOP_LOGS" ); ++i ) {
            authority.step( 50ms, {} );
        }
        REQUIRE( you.activity.id() == activity_id( "ACT_CHOP_LOGS" ) );
        CHECK_FALSE( source );
        CHECK( you.amount_of( tool ) == 1 );
        CHECK( you.activity.placement == here.get_abs( site ) );
        CHECK( you.backlog.size() == 1 );
    }
}

TEST_CASE( "realtime_zone_tools_replan_and_bind_work_after_travel",
           "[realtime_native][realtime_single_work][zones][savegame]" )
{
    using namespace realtime;
    const int minutes = GENERATE( 30, 50, 90 );
    const int type = GENERATE( 0, 1, 2, 3 );
    const bool mining = type == 0;
    const bool planks = type == 1;
    const activity_id parent( mining ? "ACT_MULTIPLE_MINE" : planks ? "ACT_MULTIPLE_CHOP_PLANKS" :
                              "ACT_MULTIPLE_CHOP_TREES" );
    const activity_id child( mining ? "ACT_PICKAXE" : planks ? "ACT_CHOP_PLANKS" :
                             type == 2 ? "ACT_CHOP_LOGS" : "ACT_CHOP_TREE" );
    const zone_type_id zone( mining ? "MINING" : planks ? "LOOT_WOOD" : "CHOP_TREES" );
    CAPTURE( minutes, type );
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms start( 65, 65, 0 );
    const auto site = start + tripoint_rel_ms( 4, 0, 0 );
    you.setpos( here, start );
    you.set_wielded_item( item( itype_id( mining ? "pickaxe" : "hatchet" ) ) );
    item_location log;
    if( planks ) {
        log = here.add_item_or_charges_ret_loc( site, item( itype_id( "log" ) ) );
        REQUIRE( log );
    } else {
        here.ter_set( site, ter_str_id( mining ? "t_rock" : type == 2 ? "t_trunk" : "t_tree" ) );
    }
    const auto initial = here.ter( site );
    here.build_map_cache( 0, true );
    zone_manager &zones = zone_manager::get_manager();
    zones.add( "Work", zone, faction_id( "your_followers" ), false, true,
               here.get_abs( site ), here.get_abs( site ) );
    on_out_of_scope clear_zone( [&]() { zones.clear(); } );
    constexpr player_id player{ 1 };
    std::ostringstream saved;
    {
        native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                            get_timed_events(), get_scent(), player, minutes );
        you.assign_activity( parent );
        authority.step( 50ms, {} );
        REQUIRE( authority.local_travel_active() );
        REQUIRE_FALSE( you.has_destination() );
        JsonOut out( saved );
        authority.checkpoint().serialize( out );
    }
    const auto loaded = save_checkpoint::load( json_loader::from_string( saved.str() ).get_object(),
                        minutes );
    REQUIRE( loaded );
    REQUIRE( loaded->zone_walk );
    REQUIRE( loaded->zone_walk->job == parent.str() );
    SECTION( "a deleted zone must not restart on load" ) {
        zones.clear();
        native_player_simulation restored( *g, here, you, get_creature_tracker(), get_weather(),
                                           get_timed_events(), get_scent(), player, minutes, &*loaded );
        restored.step( 50ms, {} );
        CHECK_FALSE( restored.local_travel_active() );
        CHECK_FALSE( you.activity );
        return;
    }
    native_player_simulation restored( *g, here, you, get_creature_tracker(), get_weather(),
                                       get_timed_events(), get_scent(), player, minutes, &*loaded );
    REQUIRE( you.activity.id() == parent );
    for( int i = 0; i < 160 && you.activity.id() != child; ++i ) {
        restored.step( 50ms, {} );
    }
    REQUIRE( you.activity.id() == child );
    REQUIRE( you.activity.get_str_value( 4 ) == parent.str() );
    REQUIRE( you.activity.placement == here.get_abs( site ) );
    REQUIRE( restored.estimated_activity_time() );
    const int moves = you.activity.moves_left;
    restored.step( 50ms, {} );
    REQUIRE( you.activity.id() == child );
    CHECK( you.activity.moves_left < moves );
    if( planks ) {
        REQUIRE( log );
    }
    SECTION( "cancel before consuming materials" ) {
        you.cancel_activity();
        restored.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( here.ter( site ) == initial );
        if( planks ) {
            CHECK( log );
        }
    }
    SECTION( "zone removed before commit" ) {
        zones.clear();
        you.activity.moves_left = 1;
        restored.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( here.ter( site ) == initial );
        if( planks ) {
            CHECK( log );
        }
    }
    SECTION( "success returns to the same planner" ) {
        you.activity.moves_left = 1;
        restored.step( 50ms, {} );
        CHECK( you.activity.id() == parent );
        if( planks ) {
            CHECK_FALSE( log );
        } else {
            CHECK( here.ter( site ) != initial );
        }
    }
}

TEST_CASE( "realtime_loot_walk_preserves_the_load_across_cancel_and_save",
           "[realtime_native][realtime_single_work][zones][savegame]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_avatar();
    clear_map();
    set_time_to_day();
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    avatar &you = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms start( 65, 65, 0 );
    const auto source = start + tripoint_rel_ms( 4, 0, 0 );
    const auto dest = start + tripoint_rel_ms( -4, 0, 0 );
    you.setpos( here, start );
    REQUIRE( you.wear_item( item( itype_id( "backpack" ) ), false ) );
    const itype_id rock( "rock" );
    auto load = here.add_item_or_charges_ret_loc( source, item( rock ) );
    REQUIRE( load );
    here.build_map_cache( 0, true );
    zone_manager &zones = zone_manager::get_manager();
    const faction_id allies( "your_followers" );
    zones.add( "From", zone_type_id( "LOOT_UNSORTED" ), allies, false, true,
               here.get_abs( source ), here.get_abs( source ) );
    zones.add( "To", zone_type_id( "LOOT_DEFAULT" ), allies, false, true,
               here.get_abs( dest ), here.get_abs( dest ) );
    on_out_of_scope cleanup( [&]() {
        you.clear_destination();
        zones.clear();
        g->set_safe_mode( SAFE_MODE_ON );
    } );
    const activity_id sort( "ACT_MOVE_LOOT" );
    save_checkpoint saved;
    {
        native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                            get_timed_events(), get_scent(), player_id{ 1 }, 50 );
        const auto before = authority.player_position();
        you.assign_activity( sort );
        authority.step( 50ms, {} );
        REQUIRE( authority.local_travel_active() );
        CHECK_FALSE( you.has_destination() );
        CHECK( you.pos_bub( here ) == start );
        CHECK( authority.player_position().x > before.x );
        REQUIRE( load );
        CHECK( here.i_at( dest ).empty() );
        SECTION( "a different item at the same location cannot inherit a transfer" ) {
            load.remove_item();
            here.add_item_or_charges( source, item( rock ) );
            authority.step( 50ms, {} );
            CHECK_FALSE( authority.local_travel_active() );
            CHECK_FALSE( you.activity );
            CHECK( here.i_at( source ).size() == 1 );
            CHECK( here.i_at( dest ).empty() );
            return;
        }
        for( int i = 0; i < 160 && ( load || !authority.local_travel_active() ); ++i ) {
            authority.step( 50ms, {} );
        }
        REQUIRE_FALSE( load );
        REQUIRE( authority.local_travel_active() );
        REQUIRE( you.amount_of( rock ) == 1 );
        REQUIRE( here.i_at( dest ).empty() );
        SECTION( "removing the destination leaves the load with its carrier" ) {
            zones.clear();
            authority.step( 50ms, {} );
            CHECK_FALSE( authority.local_travel_active() );
            CHECK( you.amount_of( rock ) == 1 );
            CHECK( here.i_at( dest ).empty() );
            return;
        }
        SECTION( "manual cancellation discards the continuation" ) {
            authority.cancel_local_travel();
            CHECK_FALSE( you.get_destination_activity() );
            CHECK( you.amount_of( rock ) == 1 );
            CHECK( here.i_at( dest ).empty() );
            return;
        }
        SECTION( "save during the delivery walk" ) {
            saved = authority.prepare_save();
            const auto pending = you.get_destination_activity();
            REQUIRE( pending.id() == sort );
            REQUIRE( pending.targets.size() == 1 );
            REQUIRE( pending.targets.front() );
            CHECK( pending.targets.front()->realtime_item_id != 0 );
            std::ostringstream data;
            JsonOut out( data );
            pending.serialize( out );
            player_activity restored;
            restored.deserialize( json_loader::from_string( data.str() ).get_object() );
            you.set_destination_activity( restored );
        }
    }
    native_player_simulation resumed( *g, here, you, get_creature_tracker(), get_weather(),
                                      get_timed_events(), get_scent(), player_id{ 1 }, 50, &saved );
    REQUIRE( you.activity.id() == sort );
    for( int i = 0; i < 220 && ( you.activity || resumed.local_travel_active() ); ++i ) {
        resumed.step( 50ms, {} );
    }
    CHECK_FALSE( you.activity );
    CHECK_FALSE( resumed.local_travel_active() );
    CHECK( here.i_at( source ).empty() );
    CHECK( you.amount_of( rock ) == 0 );
    REQUIRE( here.i_at( dest ).size() == 1 );
    CHECK( here.i_at( dest ).begin()->typeId() == rock );
    CHECK( square_dist( you.pos_bub( here ), dest ) <= 1 );
}

TEST_CASE( "realtime_zone_unpack_and_tidy_respect_ownership_and_storage",
           "[realtime_native][realtime_single_work][zones]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms start( 65, 65, 0 );
    const auto site = start + tripoint_rel_ms::east;
    const auto dest = start + tripoint_rel_ms::west;
    you.setpos( here, start );
    const itype_id rock( "rock" );
    const faction_id allies( "your_followers" );
    zone_manager &zones = zone_manager::get_manager();
    on_out_of_scope cleanup( [&]() {
        you.clear_destination();
        zones.clear();
        g->set_safe_mode( SAFE_MODE_ON );
    } );
    here.build_map_cache( 0, true );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    SECTION( "unload into the original tile and leave protected containers alone" ) {
        const zone_type_id unload( "UNLOAD_ALL" );
        zones.add( "Unpack", unload, allies, false, true, here.get_abs( site ),
                   here.get_abs( site ), zone_options::create( unload ) );
        zones.add( "Keep", zone_type_id( "LOOT_IGNORE_FAVORITES" ), allies, false, true,
                   here.get_abs( site ), here.get_abs( site ) );
        item pack( itype_id( "backpack" ) );
        pack.force_insert_item( item( rock ), pocket_type::CONTAINER );
        auto first = here.add_item_or_charges_ret_loc( site, pack );
        pack.is_favorite = true;
        auto second = here.add_item_or_charges_ret_loc( site, pack );
        REQUIRE( first );
        REQUIRE( second );
        you.assign_activity( unload_loot_activity_actor() );
        for( int i = 0; i < 40 && you.activity; ++i ) {
            authority.step( 50ms, {} );
        }
        CHECK_FALSE( you.activity );
        REQUIRE( first );
        REQUIRE( second );
        CHECK( first->empty() );
        CHECK_FALSE( second->empty() );
        CHECK( here.i_at( site ).size() == 3 );
        CHECK( you.amount_of( rock ) == 0 );
    }
    SECTION( "only the active player's spare work items go back to unsorted" ) {
        REQUIRE( you.wear_item( item( itype_id( "backpack" ) ), false ) );
        zones.add( "Return", zone_type_id( "LOOT_UNSORTED" ), allies, false, true,
                   here.get_abs( dest ), here.get_abs( dest ) );
        item spare( rock );
        spare.set_var( "activity_var", you.name );
        here.add_item_or_charges( site, spare );
        spare.set_var( "activity_var", you.name + "_other" );
        here.add_item_or_charges( site, spare );
        you.assign_activity( activity_id( "ACT_TIDY_UP" ) );
        for( int i = 0; i < 40 && you.activity; ++i ) {
            authority.step( 50ms, {} );
        }
        CHECK_FALSE( you.activity );
        REQUIRE( here.i_at( site ).size() == 1 );
        CHECK( here.i_at( site ).begin()->get_var( "activity_var" ) == you.name + "_other" );
        REQUIRE( here.i_at( dest ).size() == 1 );
        CHECK_FALSE( here.i_at( dest ).begin()->has_var( "activity_var" ) );
    }
    SECTION( "only the picked up quantity leaves a merged stack" ) {
        const itype_id marble( "marble" );
        REQUIRE( you.wear_item( item( itype_id( "backpack" ) ), false ) );
        REQUIRE( you.try_add( item( marble, calendar::turn, 7 ) ) );
        zones.add( "Collect", zone_type_id( "LOOT_UNSORTED" ), allies, false, true,
                   here.get_abs( site ), here.get_abs( site ) );
        zones.add( "Deposit", zone_type_id( "LOOT_DEFAULT" ), allies, false, true,
                   here.get_abs( dest ), here.get_abs( dest ) );
        here.add_item_or_charges( site, item( marble, calendar::turn, 3 ) );
        you.assign_activity( activity_id( "ACT_MOVE_LOOT" ) );
        for( int i = 0; i < 40 && you.activity; ++i ) {
            authority.step( 50ms, {} );
        }
        CHECK_FALSE( you.activity );
        CHECK( here.i_at( site ).empty() );
        REQUIRE( here.i_at( dest ).size() == 1 );
        CHECK( here.i_at( dest ).begin()->charges == 3 );
        CHECK( you.charges_of( marble ) == 7 );
    }
    SECTION( "the personal filter does not disable static zones" ) {
        const zone_type_id unsorted( "LOOT_UNSORTED" );
        zones.add( "From", unsorted, allies, false, true, here.get_abs( site ), here.get_abs( site ) );
        zones.add( "To", zone_type_id( "LOOT_DEFAULT" ), allies, false, true,
                   here.get_abs( dest ), here.get_abs( dest ) );
        REQUIRE( you.wear_item( item( itype_id( "backpack" ) ), false ) );
        here.add_item_or_charges( site, item( rock ) );
        player_activity sort( activity_id( "ACT_MOVE_LOOT" ) );
        sort.str_values = { "personal" };
        you.assign_activity( sort );
        for( int i = 0; i < 40 && you.activity; ++i ) {
            authority.step( 50ms, {} );
        }
        CHECK_FALSE( you.activity );
        CHECK( zones.has( unsorted, here.get_abs( site ), allies ) );
        CHECK( here.i_at( site ).size() == 1 );
        CHECK( here.i_at( dest ).empty() );
    }
}

TEST_CASE( "realtime_zone_mopping_uses_continuous_travel_and_rechecks_the_site",
           "[realtime_native][realtime_single_work][zones]" )
{
    using namespace realtime;
    const int minutes = GENERATE( 30, 50, 90 );
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms start( 65, 65, 0 );
    const auto site = start + tripoint_rel_ms( 4, 0, 0 );
    you.setpos( here, start );
    you.set_wielded_item( item( itype_id( "mop" ) ) );
    here.add_field( site, fd_blood, 1 );
    here.build_map_cache( 0, true );
    REQUIRE( here.terrain_moppable( site ) );
    zone_manager &zones = zone_manager::get_manager();
    zones.add( "Clean", zone_type_id( "MOPPING" ), faction_id( "your_followers" ), false, true,
               here.get_abs( site ), here.get_abs( site ) );
    on_out_of_scope clear_zone( [&]() { zones.clear(); } );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, minutes );
    const auto before = authority.player_position();
    you.assign_activity( activity_id( "ACT_MULTIPLE_MOP" ) );
    authority.step( 50ms, {} );
    REQUIRE( authority.local_travel_active() );
    CHECK_FALSE( you.has_destination() );
    CHECK( you.pos_bub( here ) == start );
    CHECK( authority.player_position().x > before.x );
    SECTION( "zone removed while approaching" ) {
        zones.clear();
        authority.step( 50ms, {} );
        CHECK_FALSE( authority.local_travel_active() );
        CHECK_FALSE( you.activity );
        CHECK( here.terrain_moppable( site ) );
    }
    SECTION( "manual movement discards the pending work" ) {
        player_command walk;
        walk.sequence = 1;
        walk.movement.y = 1;
        local_transport transport;
        game_session session( authority, transport );
        REQUIRE( session.submit( player_id{ 1 }, walk ) );
        session.step( 50ms );
        CHECK_FALSE( authority.local_travel_active() );
        CHECK_FALSE( you.activity );
        CHECK( here.terrain_moppable( site ) );
    }
    SECTION( "finish a tile and drain the parent task" ) {
        // The original actor rolls one_in(1) while blind.
        you.add_effect( efftype_id( "blind" ), 1_hours );
        for( int i = 0; i < 160 && ( authority.local_travel_active() || you.activity ); ++i ) {
            authority.step( 50ms, {} );
        }
        CHECK_FALSE( authority.local_travel_active() );
        CHECK_FALSE( you.activity );
        CHECK( you.backlog.empty() );
        CHECK_FALSE( here.terrain_moppable( site ) );
    }
}

TEST_CASE( "realtime_ignition_rechecks_the_selected_engine_before_powering_the_car",
           "[realtime_native][realtime_vehicle][realtime_single_work]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms at( 65, 65, 0 );
    you.setpos( here, at + tripoint_rel_ms::south );
    on_out_of_scope cleanup( [] { clear_vehicles(); } );
    vehicle *car = here.add_vehicle( vproto_id( "scooter_electric_test" ), at, 0_degrees, 100, 0 );
    REQUIRE( car );
    car->engine_on = false;
    car->is_locked = false;
    const int controls = car->avail_part_with_feature( point_rel_ms::zero, "CONTROLS" );
    REQUIRE( controls >= 0 );
    REQUIRE( car->engines.size() == 1 );
    const int engine = car->engines.front();
    car->part( engine ).enabled = false;
    REQUIRE( ensure_part_identity( *car, engine ) );
    REQUIRE( car->fuel_left( here, itype_id( "battery" ) ) > 0 );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    const engine_setting selected{ car->part( engine ).realtime_part_id, itype_id( "battery" ), true };
    REQUIRE( apply_engine_settings( you, here, *car, controls, { selected } ) );
    REQUIRE_FALSE( car->engine_on );
    REQUIRE( you.activity.id() == activity_id( "ACT_START_ENGINES" ) );
    SECTION( "a driver can retry cancelled ignition from the controls" ) {
        you.cancel_activity();
        here.board_vehicle( at, &you );
        REQUIRE( you.in_vehicle );
        you.controlling_vehicle = true;
        modal_input_state state;
        state.idle = [] { return true; };
        auto previous = exchange_modal_input( std::move( state ) );
        on_out_of_scope restore_input( [&] { exchange_modal_input( std::move( previous ) ); } );
        on_out_of_scope unboard( [&] {
            you.controlling_vehicle = false;
            here.unboard_passenger( you, you.pos_bub( here ) );
        } );
        veh_menu menu( *car, "ignition" );
        car->build_interact_menu( menu, &here, at, false );
        const auto entries = menu.get_items();
        const auto toggle = std::find_if( entries.begin(), entries.end(), []( const auto &entry ) {
            return entry._hotkey_action == "TOGGLE_ENGINE";
        } );
        REQUIRE( toggle != entries.end() );
        REQUIRE( toggle->_enabled );
        toggle->_on_submit();
        CHECK( you.controlling_vehicle );
        CHECK_FALSE( car->engine_on );
        CHECK( pending_engine_start( you, here, you.activity ) == car );
        you.cancel_activity();
    }
    SECTION( "instant startup still uses the native start handler" ) {
        you.activity.moves_left = 0;
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( car->engine_on );
        CHECK_FALSE( you.controlling_vehicle );
    }
    SECTION( "loss of the selected engine cancels even a long start immediately" ) {
        you.activity.moves_left = to_moves<int>( 1_minutes );
        car->part( engine ).realtime_part_id = ++car->realtime_last_part;
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK_FALSE( car->engine_on );
    }
    SECTION( "a drained battery prevents a pending instant start" ) {
        you.activity.moves_left = 0;
        car->discharge_battery( here, car->fuel_left( here, itype_id( "battery" ) ) );
        REQUIRE( car->fuel_left( here, itype_id( "battery" ) ) == 0 );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK_FALSE( car->engine_on );
    }
}

TEST_CASE( "realtime_hotwire_binds_controls_and_counts_completed_work",
           "[realtime_native][realtime_vehicle][realtime_single_work]" )
{
    using namespace realtime;
    const int minutes = GENERATE( 30, 50, 90 );
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms pos( 65, 65, 0 );
    vehicle *car = here.add_vehicle( vproto_id( "none" ), pos, 0_degrees, 0, 0, false );
    REQUIRE( car );
    REQUIRE( car->install_part( here, point_rel_ms::zero, vpart_id( "frame" ) ) >= 0 );
    REQUIRE( car->install_part( here, point_rel_ms::zero, vpart_id( "seat" ) ) >= 0 );
    const int index = car->install_part( here, point_rel_ms::zero, vpart_id( "controls" ) );
    REQUIRE( index >= 0 );
    car->is_locked = true;
    here.rebuild_vehicle_level_caches();
    here.build_map_cache( 0, true );
    you.setpos( here, pos );
    auto tool = you.i_add( item( itype_id( "test_multitool" ) ) );
    REQUIRE( tool );
    you.set_skill_level( skill_id( "mechanics" ), 10 );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, minutes );
    const hotwire_car_activity_actor selected( to_moves<int>( 10_minutes ), *car, index );
    SECTION( "a different chassis cannot inherit the menu action" ) {
        ++car->realtime_entity_id;
        you.assign_activity( selected );
        CHECK_FALSE( you.activity );
        CHECK( car->is_locked );
        return;
    }
    you.assign_activity( selected );
    REQUIRE( you.activity );
    REQUIRE( authority.estimated_activity_time().has_value() );
    SECTION( "replacing the controls invalidates the last step" ) {
        car->part( index ).realtime_part_id = ++car->realtime_last_part;
        you.activity.moves_left = 1;
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( car->is_locked );
    }
    SECTION( "missing tool prevents completion" ) {
        tool.remove_item();
        you.activity.moves_left = 1;
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( car->is_locked );
    }
    SECTION( "saved practice is not awarded twice" ) {
        const auto practice_count = [&]() {
            std::ostringstream saved;
            JsonOut out( saved );
            you.activity.get_actor()->serialize( out );
            return json_loader::from_string( saved.str() ).get_object().get_int( "practiced" );
        };
        you.activity.moves_left = to_moves<int>( 5_minutes ) + 1;
        authority.step( 50ms, {} );
        REQUIRE( you.activity );
        CHECK( practice_count() == 1 );
        std::ostringstream saved;
        JsonOut out( saved );
        you.activity.serialize( out );
        player_activity restored;
        restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
        you.activity = restored;
        authority.step( 50ms, {} );
        REQUIRE( you.activity );
        CHECK( practice_count() == 1 );
        REQUIRE( car->is_locked );
        you.activity.moves_left = 1;
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK_FALSE( car->is_locked );
    }
}

TEST_CASE( "realtime_carrier_preserves_identity_across_removal_and_release",
           "[realtime_native][realtime_vehicle]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    creature_tracker &tracker = get_creature_tracker();
    const tripoint_bub_ms origin( 65, 65, 0 );
    const auto dest = origin + tripoint_rel_ms::east;
    you.setpos( here, origin );
    on_out_of_scope cleanup( [] {
        g->set_safe_mode( SAFE_MODE_ON );
        clear_map();
    } );
    monster &dog = spawn_test_monster( "mon_dog", origin + tripoint_rel_ms::north );
    dog.friendly = -1;
    constexpr player_id player{ 1 };
    native_player_simulation authority( *g, here, you, tracker, get_weather(), get_timed_events(),
                                        get_scent(), player, 50 );
    const entity_id saved{ dog.realtime_entity_id() };
    REQUIRE( saved.value != 0 );
    SECTION( "a copy of a still active dog gets its own identity" ) {
        monster &other = spawn_test_monster( "mon_dog", dest );
        other.set_realtime_entity_id( saved.value );
        authority.step( 50ms, {} );
        CHECK( dog.realtime_entity_id() == saved.value );
        CHECK( other.realtime_entity_id() != saved.value );
        CHECK( authority.active_monster_count() == 2 );
    }
    SECTION( "the original can be released before or after the next tick" ) {
        const bool advance = GENERATE( true, false );
        item carrier( itype_id( "animal_locker" ) );
        REQUIRE( iuse::capture_selected_monster( you, carrier, dog ).has_value() );
        REQUIRE( carrier.has_var( "contained_json" ) );
        if( advance ) {
            authority.step( 50ms, {} );
            CHECK( authority.active_monster_count() == 0 );
        }
        REQUIRE( carrier.release_monster( dest ) );
        auto released = tracker.find( here.get_abs( dest ) );
        REQUIRE( released );
        REQUIRE( released->realtime_entity_id() == saved.value );
        authority.step( 50ms, {} );
        CHECK( released->realtime_entity_id() == saved.value );
        CHECK( authority.active_monster_count() == 1 );
        const auto pos = authority.player_position();
        const auto state = authority.snapshot( player, { { { pos.x - 3, pos.y - 3, pos.z },
                { pos.x + 3, pos.y + 3, pos.z } } } );
        REQUIRE( state.entities.count( saved ) == 1 );
        CHECK( state.entities.at( saved ).position.x ==
               Approx( released->pos_abs().x() + released->realtime_tile_position()[0] ) );
    }
}

TEST_CASE( "realtime_harness_position_follows_a_coasting_vehicle_in_snapshots",
           "[realtime_native][realtime_vehicle]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_avatar();
    clear_map();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms site( 65, 65, 0 );
    you.setpos( here, site + tripoint_rel_ms::west * 3 );
    on_out_of_scope cleanup( [] {
        g->set_safe_mode( SAFE_MODE_ON );
        clear_map();
    } );
    vehicle *car = here.add_vehicle( vproto_id( "none" ), site, 0_degrees, 0, 0, false );
    REQUIRE( car );
    const int yoke = car->install_part( here, point_rel_ms::zero, vpart_id( "yoke_harness" ) );
    REQUIRE( yoke >= 0 );
    here.rebuild_vehicle_level_caches();
    here.build_map_cache( 0, true );
    monster &horse = spawn_test_monster( "mon_horse", site + tripoint_rel_ms::north );
    horse.setpos( here, site );
    horse.friendly = -1;
    horse.add_effect( efftype_id( "pet" ), 1_turns, true );
    horse.add_effect( efftype_id( "harnessed" ), 1_turns, true );
    constexpr player_id player{ 1 };
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player, 50 );
    const entity_id animal{ horse.realtime_entity_id() };
    REQUIRE( animal.value != 0 );
    car->velocity = 1000;
    car->realtime_pose = ground_vehicle_pose( *car );
    car->realtime_pose->speed = car->velocity;
    const auto start = mount_position( *car, yoke );
    for( int i = 0; i < 4; ++i ) {
        authority.step( 50ms, {} );
        const auto center = mount_position( *car, yoke );
        if( i == 0 ) {
            CHECK( horse.pos_bub( here ) == site );
            CHECK( center.x > start.x );
        }
        REQUIRE( car->get_monster( here, yoke ) == &horse );
        CHECK( horse.pos_abs().x() + horse.realtime_tile_position()[0] == Approx( center.x ) );
        const auto state = authority.snapshot( player, { { { center.x - 1, center.y - 1, center.z },
                { center.x + 1, center.y + 1, center.z } } } );
        REQUIRE( state.entities.count( animal ) == 1 );
        CHECK( state.entities.at( animal ).position == center );
    }
    CHECK( horse.pos_bub( here ).x() > site.x() );
}

TEST_CASE( "realtime_bike_rack_tracks_chassis_and_parts",
           "[realtime_native][realtime_vehicle][realtime_single_work]" )
{
    using namespace realtime;
    const int minutes = GENERATE( 30, 50, 90 );
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    const auto bike_pos = origin + tripoint_rel_ms( -4, 0, 0 );
    const auto rack_pos = origin + tripoint_rel_ms( -3, -1, 0 );
    you.setpos( here, origin + tripoint_rel_ms( -3, -2, 0 ) );
    vehicle *host = here.add_vehicle( vproto_id( "car" ), origin, 0_degrees, 0, 0 );
    vehicle *bike = here.add_vehicle( vproto_id( "bicycle" ), bike_pos, 90_degrees, 0, 0 );
    REQUIRE( host );
    REQUIRE( bike );
    host->refresh();
    bike->refresh();
    for( int y = -1; y <= 2; ++y ) {
        host->install_part( here, point_rel_ms( -3, y ), vpart_id( "bike_rack" ) );
    }
    here.rebuild_vehicle_level_caches();
    here.build_map_cache( 0, true );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, minutes );
    const auto rack = [&]() {
        const auto found = host->get_parts_at( &here, rack_pos, "BIKE_RACK_VEH",
                                               part_status_flag::available );
        return found.empty() ? -1 : host->index_of_part( found.front() );
    };
    REQUIRE( rack() >= 0 );
    const auto loads = host->find_vehicles_to_rack( &here, rack() );
    REQUIRE( loads.size() == 1 );
    REQUIRE( loads.front().veh == bike );
    const auto bike_id = bike->realtime_entity_id;
    REQUIRE( bike_id != 0 );
    const bikerack_racking_activity_actor selected( *host, *bike, loads.front().racks );
    SECTION( "a body in the next cell can obstruct a frame" ) {
        monster &near = spawn_test_monster( "mon_zombie", bike_pos + tripoint_rel_ms::west );
        near.set_realtime_tile_position( 0.92, 0.5 );
        you.assign_activity( selected );
        CHECK_FALSE( you.activity );
        near.set_realtime_tile_position( 0.35, 0.5 );
        you.assign_activity( selected );
        CHECK( you.activity );
        you.cancel_activity();
        return;
    }
    SECTION( "the aligned destination must fit before either chassis changes" ) {
        host->realtime_pose = ground_vehicle_pose( *host );
        host->realtime_pose->x -= 0.25;
        monster &near = spawn_test_monster( "mon_zombie", bike_pos + tripoint_rel_ms::west );
        near.set_realtime_tile_position( 0.57, 0.5 );
        rack_work job;
        job.bind( *host, bike, loads.front().racks, {} );
        REQUIRE( job.process( you, here, true, false ) );
        const int host_count = host->part_count();
        CHECK_FALSE( job.process( you, here, true, true ) );
        REQUIRE( here.veh_at( bike_pos ) );
        CHECK( &here.veh_at( bike_pos )->vehicle() == bike );
        CHECK( host->part_count() == host_count );
        return;
    }
    SECTION( "a replacement rack invalidates an open menu" ) {
        host->part( loads.front().racks.front() ).realtime_part_id = ++host->realtime_last_part;
        you.assign_activity( selected );
        CHECK_FALSE( you.activity );
        return;
    }
    you.assign_activity( selected );
    REQUIRE( authority.estimated_activity_time() == 10450ms );
    SECTION( "subtile movement cancels loading" ) {
        bike->realtime_pose = ground_vehicle_pose( *bike );
        bike->realtime_pose->x += 0.1;
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        REQUIRE( here.veh_at( bike_pos ) );
        CHECK( &here.veh_at( bike_pos )->vehicle() == bike );
        return;
    }
    SECTION( "resume each job and preserve chassis and part identity" ) {
        const auto resume_and_finish = [&]() {
            std::ostringstream saved;
            JsonOut out( saved );
            you.activity.serialize( out );
            player_activity restored;
            restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
            you.activity = restored;
            you.activity.moves_left = 1;
            authority.step( 50ms, {} );
            REQUIRE_FALSE( you.activity );
        };
        const auto last_part = bike->realtime_last_part;
        REQUIRE( last_part > 0 );
        resume_and_finish();
        REQUIRE( here.veh_at( bike_pos ) );
        REQUIRE( &here.veh_at( bike_pos )->vehicle() == host );
        REQUIRE( rack() >= 0 );
        const auto unloads = host->find_vehicles_to_unrack( rack(), false );
        REQUIRE( unloads.size() == 1 );
        const auto &job = unloads.front();
        monster &near = spawn_test_monster( "mon_zombie", bike_pos + tripoint_rel_ms::west );
        near.set_realtime_tile_position( 0.93, 0.5 );
        CHECK_FALSE( host->remove_carried_vehicle( here, job.parts, job.racks, true ) );
        REQUIRE( here.veh_at( bike_pos ) );
        REQUIRE( &here.veh_at( bike_pos )->vehicle() == host );
        get_creature_tracker().remove( near );
        you.assign_activity( bikerack_unracking_activity_actor( *host, job.parts, job.racks ) );
        REQUIRE( you.activity );
        resume_and_finish();
        REQUIRE( here.veh_at( bike_pos ) );
        vehicle &released = here.veh_at( bike_pos )->vehicle();
        CHECK( released.realtime_entity_id == bike_id );
        CHECK( released.realtime_last_part == last_part );
        std::set<std::uint64_t> ids;
        for( const auto &vp : released.get_all_parts() ) {
            CHECK( vp.part().realtime_part_id != 0 );
            CHECK( ids.insert( vp.part().realtime_part_id ).second );
        }
    }
}

TEST_CASE( "realtime_folded_bicycle_keeps_one_source_until_commit",
           "[realtime_native][realtime_vehicle][realtime_single_work]" )
{
    using namespace realtime;
    const int minutes = GENERATE( 30, 50, 90 );
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    you.setpos( here, origin );
    here.build_map_cache( 0, true );
    const itype_id bicycle( "folded_bicycle" );
    auto source = here.add_item_or_charges_ret_loc( origin, item( bicycle ) );
    REQUIRE( source );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, minutes );
    REQUIRE( iuse::unfold_generic( &you, source.get_item(), origin ).has_value() );
    REQUIRE( you.activity.id() == activity_id( "ACT_VEHICLE_UNFOLD" ) );
    REQUIRE( authority.estimated_activity_time().has_value() );
    REQUIRE( source );
    REQUIRE_FALSE( here.veh_at( origin ).has_value() );
    REQUIRE_FALSE( you.activity.coords.empty() );
    SECTION( "cancel without spawning a second copy" ) {
        you.cancel_activity();
        CHECK( source );
        CHECK( here.i_at( origin ).size() == 1 );
        CHECK_FALSE( here.veh_at( origin ).has_value() );
    }
    SECTION( "a creature enters the footprint before completion" ) {
        auto occupied = here.get_bub( you.activity.coords.back() );
        REQUIRE( occupied != origin );
        spawn_test_monster( "mon_zombie", occupied );
        you.activity.moves_left = 1;
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( source );
        CHECK( here.i_at( origin ).size() == 1 );
        CHECK_FALSE( here.veh_at( origin ).has_value() );
    }
    SECTION( "a replacement item cannot stand in for the selected bicycle" ) {
        source.remove_item();
        auto replacement = here.add_item_or_charges_ret_loc( origin, item( bicycle ) );
        you.activity.moves_left = 1;
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( replacement );
        CHECK_FALSE( here.veh_at( origin ).has_value() );
    }
    SECTION( "an invalid part cannot be silently dropped during unfolding" ) {
        std::string parts = source->get_var( "folded_parts" );
        REQUIRE( parts.back() == ']' );
        parts.pop_back();
        parts += R"(,{"id":"missing_realtime_bicycle_part"}])";
        source->set_var( "folded_parts", parts );
        you.activity.moves_left = 1;
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        REQUIRE( source );
        CHECK( source->get_var( "folded_parts" ) == parts );
        CHECK_FALSE( here.veh_at( origin ).has_value() );
    }
    SECTION( "resume, unfold, and fold the same chassis" ) {
        std::ostringstream saved;
        JsonOut out( saved );
        you.activity.serialize( out );
        player_activity restored;
        restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
        REQUIRE( restored.coords == you.activity.coords );
        you.activity = restored;
        you.activity.moves_left = 1;
        authority.step( 50ms, {} );
        REQUIRE_FALSE( you.activity );
        REQUIRE_FALSE( source );
        REQUIRE( here.i_at( origin ).empty() );
        const auto vp = here.veh_at( origin );
        REQUIRE( vp.has_value() );
        vehicle &bike = vp->vehicle();
        REQUIRE( bike.realtime_entity_id != 0 );
        you.assign_activity( vehicle_folding_activity_actor( bike ) );
        REQUIRE( you.activity.id() == activity_id( "ACT_VEHICLE_FOLD" ) );
        you.activity.moves_left = 1;
        SECTION( "subtile drift invalidates a stationary job" ) {
            bike.realtime_pose = ground_vehicle_pose( bike );
            bike.realtime_pose->x += 0.1;
            authority.step( 50ms, {} );
            CHECK_FALSE( you.activity );
            CHECK( here.veh_at( origin ).has_value() );
            CHECK( here.i_at( origin ).empty() );
        }
        SECTION( "successful fold leaves one folded item" ) {
            authority.step( 50ms, {} );
            CHECK_FALSE( you.activity );
            CHECK_FALSE( here.veh_at( origin ).has_value() );
            CHECK_FALSE( you.in_vehicle );
            REQUIRE( here.i_at( origin ).size() == 1 );
            CHECK_FALSE( here.i_at( origin ).begin()->get_var( "folded_parts" ).empty() );
        }
    }
}

TEST_CASE( "realtime_solo_work_uses_real_seconds_without_a_room",
           "[simulation_mode][realtime_native][realtime_single_work][interaction_scale]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const int minutes = GENERATE( 30, 50, 90 );
    const activity_id job( "ACT_DATA_HANDLING" );
    // Without real-time projection, the turn-based menu still shows game time.
    REQUIRE_FALSE( get_creature_tracker().continuous_projection() );
    CHECK( game_menus::inv::work_duration( you, job, to_moves<int>( 1_minutes ) ) == 1_minutes );
    CHECK_FALSE( realtime::show_work_time() );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, minutes );
    authority.set_room_work_clock( true );
    REQUIRE( realtime::show_work_time() );
    CHECK( realtime::work_time_text( 199 ) == realtime::real_seconds( 0ms ) );
    CHECK( realtime::work_time_text( 200 ) == realtime::real_seconds( 2s ) );
    CHECK( realtime::work_time_text( 90000 ) == realtime::real_seconds( 3125ms ) );
    const auto check_work = [&]( time_duration original, std::chrono::seconds expected ) {
        CAPTURE( minutes, expected.count() );
        const int cost = to_moves<int>( original );
        you.assign_activity( job, cost );
        REQUIRE( authority.estimated_activity_time() == expected );
        CHECK( game_menus::inv::work_duration( you, job, cost ) ==
               time_duration::from_seconds( expected.count() ) );
        for( auto t = 50ms; t < expected; t += 50ms ) {
            authority.step( 50ms, {} );
        }
        REQUIRE( you.activity.id() == job );
        CHECK( authority.estimated_activity_time() == 50ms );
        authority.step( 50ms, {} );
        REQUIRE_FALSE( you.activity );
        CHECK_FALSE( authority.estimated_activity_time() );
    };
    for( const int moves : { 1, 100, 101, 199 } ) {
        CAPTURE( moves );
        you.assign_activity( job, moves );
        CHECK( authority.estimated_activity_time() == 0ms );
        CHECK( game_menus::inv::work_duration( you, job, moves ) == 0_seconds );
        authority.step( 50ms, {} );
        REQUIRE_FALSE( you.activity );
    }
    check_work( 2_seconds, 2s );
    check_work( 10_seconds, 2s );
    check_work( 1_minutes, 2s );
    check_work( 2_hours, 25s );
    WORLD custom( "work speed" );
    custom.load_options( json_loader::from_string( R"([
        {"name":"WORLD_SIMULATION_MODE","value":"modern_realtime"},
        {"name":"REALTIME_INTERACTION_RATE","value":"25"}
    ])" ).get_array() );
    restore_on_out_of_scope restore_world( world_generator->active_world );
    world_generator->active_world = &custom;
    check_work( 1_hours, 5s );
    CHECK( realtime::work_time_text( 172800 ).find( "2.4" ) != std::string::npos );
    const auto before = you.get_moves();
    you.mod_moves( -you.get_speed() );
    authority.settle_interaction_moves( before );
    REQUIRE( authority.can_start_interaction() );
    you.mod_moves( -3 * you.get_speed() );
    authority.settle_interaction_moves( before, false );
    authority.step( 50ms, {} );
    authority.step( 50ms, {} );
    REQUIRE_FALSE( authority.can_start_interaction() );
    authority.step( 50ms, {} );
    REQUIRE( authority.can_start_interaction() );
    you.mod_moves( -1728 * you.get_speed() );
    authority.settle_interaction_moves( before );
    for( int i = 0; i < 48; ++i ) {
        REQUIRE_FALSE( authority.can_start_interaction() );
        authority.step( 50ms, {} );
    }
    REQUIRE( authority.can_start_interaction() );
    you.assign_activity( activity_id( "ACT_ADD_VARIABLE_COMPLETE" ), 199 );
    authority.step( 50ms, {} );
    REQUIRE_FALSE( you.activity );
    CHECK( you.get_value( "activitiy_incrementer" ) == 1 );
    you.assign_activity( activity_id( "ACT_ADD_VARIABLE_DURING" ), 6000 );
    for( int i = 0; i < 40; ++i ) {
        REQUIRE( you.activity );
        authority.step( 50ms, {} );
    }
    REQUIRE_FALSE( you.activity );
    CHECK( you.get_value( "activitiy_incrementer" ) == 61 );
}

TEST_CASE( "realtime_legacy_data_delay_resumes_without_starting_a_device_operation",
           "[realtime_native][activity][save]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    constexpr player_id player{ 1 };
    const int minutes = GENERATE( 30, 50, 90 );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player, minutes );
    const int before = you.get_moves();
    const activity_id download( "ACT_DATA_HANDLING" );
    you.assign_activity( download, to_moves<int>( 10_seconds ) );
    REQUIRE( authority.estimated_activity_time() == 350ms );
    authority.step( 50ms, {} );
    REQUIRE( you.activity.moves_left == to_moves<int>( 9_seconds ) );
    std::ostringstream saved;
    JsonOut out( saved );
    you.activity.serialize( out );
    player_activity job;
    job.deserialize( json_loader::from_string( saved.str() ).get_object() );
    REQUIRE( job.id() == download );
    you.activity = std::move( job );
    SECTION( "complete the remaining work" ) {
        for( int step = 0; step < 5; ++step ) {
            authority.step( 50ms, {} );
        }
        REQUIRE( you.activity.id() == download );
        CHECK( authority.estimated_activity_time() == 50ms );
        authority.step( 50ms, {} );
    }
    SECTION( "cancel without resuming the old download" ) {
        player_command stop;
        stop.sequence = 1;
        stop.combat.cancel_pressed = true;
        authority.step( 50ms, { { player, stop } } );
        authority.step( 50ms, {} );
    }
    SECTION( "invalid saved time" ) {
        you.activity.moves_left = you.activity.moves_total + 1;
        authority.step( 50ms, {} );
    }
    CHECK_FALSE( you.activity );
    CHECK( authority.can_start_interaction() );
    CHECK( you.get_moves() == before );
}

TEST_CASE( "realtime_partial_work_belongs_to_one_assignment", "[realtime_native][activity][save]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const int minutes = GENERATE( 30, 50, 90 );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, minutes );
    const activity_id delay( "ACT_DATA_HANDLING" );
    you.assign_activity( delay, to_moves<int>( 10_seconds ) );
    authority.step( 50ms, {} );
    REQUIRE( you.activity.moves_left == to_moves<int>( 9_seconds ) );
    REQUIRE( authority.checkpoint().activity_move_credit == 44000 );
    REQUIRE( authority.estimated_activity_time() == 300ms );

    SECTION( "round-trip of the same active assignment keeps the fractional work" ) {
        std::ostringstream saved;
        JsonOut out( saved );
        you.activity.serialize( out );
        player_activity restored;
        restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
        you.activity = restored;
        CHECK( authority.checkpoint().activity_move_credit == 44000 );
        CHECK( authority.estimated_activity_time() == 300ms );
        authority.step( 50ms, {} );
        CHECK( authority.checkpoint().activity_move_credit == 88000 );
        // Starting a new assignment from the same template still resets credit.
        you.cancel_activity();
        you.backlog.clear();
        you.assign_activity( restored );
        CHECK( authority.checkpoint().activity_move_credit == 0 );
    }
    SECTION( "new job with the same type and remaining time before the next tick" ) {
        you.activity = player_activity( delay, to_moves<int>( 9_seconds ) );
        CHECK( authority.estimated_activity_time() == 350ms );
        const auto snapshot = authority.prepare_save();
        CHECK( snapshot.activity == delay.str() );
        CHECK( snapshot.activity_moves_left == to_moves<int>( 9_seconds ) );
        CHECK( snapshot.activity_move_credit == 0 );
        authority.step( 50ms, {} );
        CHECK( you.activity.moves_left == to_moves<int>( 8_seconds ) );
        CHECK( authority.checkpoint().activity_move_credit == 44000 );
    }
    SECTION( "an interaction cannot spend a canceled job's credit" ) {
        you.cancel_activity();
        CHECK( authority.checkpoint().activity_move_credit == 0 );
        const int before = you.get_moves();
        you.mod_moves( -25 );
        authority.settle_interaction_moves( before );
        CHECK( you.get_moves() == before );
        CHECK_FALSE( authority.can_start_interaction() );
        you.activity = player_activity( delay, to_moves<int>( 9_seconds ) );
        REQUIRE( authority.checkpoint().activity_move_credit == -25000 );
        authority.step( 50ms, {} );
        CHECK( you.activity.moves_left == to_moves<int>( 9_seconds ) );
        CHECK( authority.checkpoint().activity_move_credit == 0 );
    }
    you.cancel_activity();
}

TEST_CASE( "realtime_dialogue_delays_do_not_replay_their_effects", "[realtime_native][dialogue]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    you.setpos( here, origin );
    constexpr player_id player{ 1 };
    SECTION( "dialogue work survives input and activity serialization" ) {
        const int minutes = GENERATE( 30, 50, 90 );
        native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                            get_timed_events(), get_scent(), player, minutes );
        const int before = you.get_moves();
        you.assign_activity( activity_id( "ACT_GENERIC_EOC" ), to_moves<int>( 10_seconds ) );
        REQUIRE_FALSE( can_cancel_activity_by_input( you.activity ) );
        REQUIRE( authority.estimated_activity_time() == 350ms );
        player_command walk;
        walk.sequence = 1;
        walk.movement.x = 1;
        authority.step( 50ms, { { player, walk } } );
        REQUIRE( you.activity.moves_left == to_moves<int>( 9_seconds ) );
        CHECK( you.pos_bub( here ) == origin );
        std::ostringstream saved;
        JsonOut out( saved );
        you.activity.serialize( out );
        player_activity restored;
        restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
        you.activity = std::move( restored );
        player_command cancel;
        cancel.sequence = 2;
        cancel.combat.cancel_pressed = true;
        authority.step( 50ms, { { player, cancel } } );
        REQUIRE( you.activity.moves_left == to_moves<int>( 8_seconds ) );
        CHECK( authority.estimated_activity_time() == 250ms );
        for( int i = 0; i < 4; ++i ) {
            authority.step( 50ms, {} );
        }
        REQUIRE( you.activity );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( you.get_moves() == before );
        CHECK( authority.can_start_interaction() );
    }
    SECTION( "surgery and its paired effects expire on the same calendar tick" ) {
        const int duration = GENERATE( 30, 1728, 1800 );
        const auto length = time_duration::from_turns( duration );
        const efftype_id sleep( "sleep" );
        const efftype_id anaesthesia( "narcosis" );
        native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                            get_timed_events(), get_scent(), player, 30 );
        you.add_effect( anaesthesia, length );
        you.add_effect( sleep, length );
        you.assign_activity( activity_id( "ACT_CBM_SURGERY" ), to_moves<int>( length ) );
        REQUIRE_FALSE( can_cancel_activity_by_input( you.activity ) );
        player_command cancel;
        cancel.sequence = 1;
        cancel.combat.cancel_pressed = true;
        authority.step( 50ms, { { player, cancel } } );
        constexpr int step_ms = 50 * 48 * local_simulation::sleep_calendar_multiplier;
        for( int step = 1; step * step_ms < duration * 1000; ++step ) {
            const auto remaining = time_duration::from_turns( duration - step * step_ms / 1000 );
            REQUIRE( you.activity.moves_left == to_moves<int>( remaining ) );
            REQUIRE( you.get_effect_dur( anaesthesia ) == remaining );
            REQUIRE( you.get_effect_dur( sleep ) == remaining );
            authority.step( 50ms, {} );
        }
        CHECK_FALSE( you.activity );
        CHECK_FALSE( you.has_effect( anaesthesia ) );
        CHECK_FALSE( you.in_sleep_state() );
        CHECK( authority.sleep_rate() == 1 );
        CHECK( authority.can_start_interaction() );
    }
}

TEST_CASE( "realtime_station_revalidates_payment_and_liquid_before_commit",
           "[realtime_native][activity][station]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms origin( 65, 65, 0 );
    const auto site = origin + tripoint_rel_ms::east;
    const auto tank = origin + tripoint_rel_ms( 4, 0, 0 );
    const auto pump = origin + tripoint_rel_ms( 3, 0, 0 );
    you.setpos( here, origin );
    here.furn_set( site, furn_str_id( "f_aut_gas_console" ) );
    here.furn_set( tank, furn_str_id( "f_gas_tank" ) );
    here.ter_set( pump, ter_str_id( "t_gas_pump" ) );
    const auto fill = [&] {
        here.add_item_or_charges( tank, item( itype_id( "gasoline" ), calendar::turn, 2000 ) );
    };
    fill();
    item card( itype_id( "cash_card" ) );
    card.ammo_set( card.ammo_default(), 3500 );
    you.set_wielded_item( card );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    const auto terminal = here.get_abs( site );
    const auto quote = quote_fuel( you, here, terminal, 0 );
    REQUIRE( quote );
    REQUIRE( quote->maximum == 2 );
    const int moves = you.get_moves();
    SECTION( "mixed stations quote the selected pump and its matching reservoir" ) {
        const auto other_pump = pump + tripoint_rel_ms::south;
        const auto other_tank = tank + tripoint_rel_ms::south;
        here.ter_set( other_pump, ter_str_id( "t_diesel_pump" ) );
        here.furn_set( other_tank, furn_str_id( "f_diesel_tank" ) );
        here.add_item_or_charges( other_tank, item( itype_id( "diesel" ), calendar::turn, 3000 ) );
        const int number = iexamine::getGasPumpByNumber( site, 0 ) == other_pump ? 0 : 1;
        const auto diesel = quote_fuel( you, here, terminal, number );
        REQUIRE( diesel );
        REQUIRE( diesel->diesel );
        CHECK( diesel->pump == here.get_abs( other_pump ) );
        CHECK( diesel->tank == here.get_abs( other_tank ) );
        REQUIRE( pay_for_fuel( you, here, *diesel, 1 ) );
        CHECK( here.i_at( pump ).empty() );
        CHECK( here.i_at( tank ).begin()->charges == 2000 );
        REQUIRE_FALSE( here.i_at( other_pump ).empty() );
        CHECK( here.i_at( other_pump ).begin()->typeId() == itype_id( "diesel" ) );
        CHECK( here.i_at( other_pump ).begin()->charges == 1000 );
        return;
    }
    SECTION( "fuel left in the pump follows a measured transfer and a partial refund" ) {
        REQUIRE( pay_for_fuel( you, here, *quote, 2 ) );
        REQUIRE( you.wear_item( item( itype_id( "backpack" ) ), false ) );
        const item_location jug = you.try_add( item( itype_id( "jug_plastic" ) ) );
        REQUIRE( jug );
        const auto full = quote_fuel( you, here, terminal, 0 );
        REQUIRE( full );
        you.setpos( here, pump + tripoint_rel_ms::west );
        liquid_dest_opt dest;
        dest.dest_opt = LD_ITEM;
        dest.item_loc = jug;
        player_activity draft;
        REQUIRE_FALSE( here.i_at( pump ).empty() );
        REQUIRE( prepare_map_transfer( draft, you, here, pump, *here.i_at( pump ).begin(), dest ) >= 1500 );
        REQUIRE( start_map_transfer( you, here, draft, 1500 ) );
        authority.step( 50ms, {} );
        REQUIRE( you.activity );
        REQUIRE_FALSE( here.i_at( pump ).empty() );
        const int left = here.i_at( pump ).begin()->charges;
        REQUIRE( left < 2000 );
        REQUIRE( left > 500 );
        authority.prepare_save();
        std::ostringstream saved;
        JsonOut out( saved );
        you.activity.serialize( out );
        player_activity restored;
        restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
        you.activity = std::move( restored );
        SECTION( "cancel after restoring a partial transfer" ) {
            you.cancel_activity();
            authority.step( 50ms, {} );
            REQUIRE_FALSE( you.activity );
            REQUIRE_FALSE( here.i_at( pump ).empty() );
            CHECK( here.i_at( pump ).begin()->charges == left );
            CHECK( jug->total_contained_volume() == units::from_milliliter( 2000 - left ) );
            CHECK( you.get_wielded_item()->ammo_remaining() == 700 );
        }
        SECTION( "complete the requested amount" ) {
            for( int i = 0; i < 100 && you.activity; ++i ) {
                authority.step( 50ms, {} );
            }
            REQUIRE_FALSE( you.activity );
            REQUIRE_FALSE( here.i_at( pump ).empty() );
            CHECK( here.i_at( pump ).begin()->charges == 500 );
            CHECK( dest.item_loc->total_contained_volume() == 1500_ml );
            you.setpos( here, origin );
            CHECK_FALSE( pay_for_fuel( you, here, *full, 0 ) );
            const auto partial = quote_fuel( you, here, terminal, 0 );
            REQUIRE( partial );
            REQUIRE( partial->refund == 500 );
            REQUIRE( pay_for_fuel( you, here, *partial, 0 ) );
            CHECK( you.get_wielded_item()->ammo_remaining() == 1200 );
        }
        SECTION( "pump rebuilt before the next step" ) {
            here.ter_set( pump, ter_str_id( "t_floor" ) );
            here.ter_set( pump, ter_str_id( "t_gas_pump" ) );
            for( int i = 0; i < 100 && you.activity; ++i ) {
                authority.step( 50ms, {} );
            }
            CHECK_FALSE( you.activity );
            REQUIRE_FALSE( here.i_at( pump ).empty() );
            CHECK( here.i_at( pump ).begin()->charges == left );
        }
        return;
    }
    SECTION( "no refund capacity leaves fuel in the pump" ) {
        REQUIRE( pay_for_fuel( you, here, *quote, 2 ) );
        you.get_wielded_item()->ammo_set( card.ammo_default() );
        REQUIRE( you.get_wielded_item()->remaining_ammo_capacity() == 0 );
        const auto refund = quote_fuel( you, here, terminal, 0 );
        REQUIRE( refund );
        CHECK( refund->refund == 0 );
        CHECK_FALSE( pay_for_fuel( you, here, *refund, 0 ) );
        REQUIRE_FALSE( here.i_at( pump ).empty() );
        CHECK( here.i_at( pump ).begin()->charges == 2000 );
        CHECK( here.i_at( tank ).empty() );
        return;
    }
    SECTION( "empty tank accepts the original pump refund exactly once" ) {
        REQUIRE( pay_for_fuel( you, here, *quote, 2 ) );
        CHECK_FALSE( pay_for_fuel( you, here, *quote, 2 ) );
        CHECK( here.i_at( tank ).empty() );
        CHECK( you.get_wielded_item()->ammo_remaining() == 700 );
        CHECK( you.get_moves() == moves - to_moves<int>( 5_seconds ) );
        const auto refund = quote_fuel( you, here, terminal, 0 );
        REQUIRE( refund );
        CHECK( refund->maximum == 0 );
        REQUIRE( refund->refund == 2000 );
        REQUIRE( pay_for_fuel( you, here, *refund, 0 ) );
        CHECK_FALSE( pay_for_fuel( you, here, *refund, 0 ) );
        CHECK( you.get_wielded_item()->ammo_remaining() == 2700 );
        CHECK( here.i_at( pump ).empty() );
        REQUIRE_FALSE( here.i_at( tank ).empty() );
        CHECK( here.i_at( tank ).begin()->charges == 2000 );
        return;
    }
    SECTION( "same number now points at another pump" ) {
        here.ter_set( pump, ter_str_id( "t_floor" ) );
        here.ter_set( pump + tripoint_rel_ms::north, ter_str_id( "t_gas_pump" ) );
    }
    SECTION( "equal quantity of the same liquid replaced" ) {
        here.i_clear( tank );
        fill();
    }
    SECTION( "different card with equal balance" ) {
        you.set_wielded_item( card );
    }
    SECTION( "balance changed without changing the maximum liters" ) {
        you.get_wielded_item()->ammo_set( card.ammo_default(), 3400 );
    }
    SECTION( "another type of pump at the same site" ) {
        here.ter_set( pump, ter_str_id( "t_diesel_pump" ) );
    }
    SECTION( "terminal removed" ) {
        here.furn_set( site, furn_str_id::NULL_ID() );
    }
    SECTION( "same terminal rebuilt during input" ) {
        here.furn_set( site, furn_str_id::NULL_ID() );
        here.furn_set( site, furn_str_id( "f_aut_gas_console" ) );
    }
    SECTION( "same pump rebuilt during input" ) {
        here.ter_set( pump, ter_str_id( "t_floor" ) );
        here.ter_set( pump, ter_str_id( "t_gas_pump" ) );
    }
    SECTION( "player moved away" ) {
        you.setpos( here, origin + tripoint_rel_ms::west );
    }
    SECTION( "quantity above the original limit" ) {
        CHECK_FALSE( pay_for_fuel( you, here, *quote, 3 ) );
        CHECK_FALSE( pay_for_fuel( you, here, *quote, -1 ) );
        CHECK( you.get_moves() == moves );
        CHECK( you.get_wielded_item()->ammo_remaining() == 3500 );
        CHECK( here.i_at( pump ).empty() );
        return;
    }
    const int balance = you.get_wielded_item()->ammo_remaining();
    CHECK_FALSE( pay_for_fuel( you, here, *quote, 1 ) );
    CHECK( you.get_moves() == moves );
    CHECK( you.get_wielded_item()->ammo_remaining() == balance );
    CHECK( here.i_at( pump ).empty() );
    REQUIRE_FALSE( here.i_at( tank ).empty() );
    CHECK( here.i_at( tank ).begin()->charges == 2000 );
}

TEST_CASE( "realtime_device_work_keeps_the_paid_tool_and_selected_site",
           "[realtime_native][activity][device]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    restore_on_out_of_scope restore_pump( uistate.ags_pay_gas_selected_pump );
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms origin( 65, 65, 0 );
    const auto site = origin + tripoint_rel_ms::east;
    you.setpos( here, origin );
    here.ter_set( site, ter_str_id( "t_card_science" ) );
    item device( itype_id( "electrohack" ) );
    item cell( itype_id( "medium_battery_cell" ) );
    cell.ammo_set( cell.ammo_default(), 50 );
    REQUIRE( device.put_in( cell, pocket_type::MAGAZINE_WELL ).success() );
    you.set_wielded_item( device );
    auto tool = you.get_wielded_item();
    REQUIRE( tool );
    const int initial = tool->ammo_remaining( &you );
    REQUIRE( initial > 3 );
    const int minutes = GENERATE( 30, 50, 90 );
    constexpr player_id player{ 1 };
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player, minutes );
    on_out_of_scope cleanup( [&] {
        you.activity = player_activity();
        g->set_safe_mode( SAFE_MODE_ON );
    } );
    const auto reload = [&] {
        authority.prepare_save();
        REQUIRE( tool->realtime_item_id != 0 );
        std::ostringstream saved;
        JsonOut out( saved );
        you.activity.serialize( out );
        player_activity restored;
        restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
        REQUIRE( restored.moves_left == you.activity.moves_left );
        you.activity = std::move( restored );
        REQUIRE( valid_device_work( you, here, you.activity ) );
        CHECK( you.activity.targets.front().get_item() == tool.get_item() );
    };

    SECTION( "one initial payment and one completion across a reload" ) {
        REQUIRE( iexamine::try_start_hacking( you, site ) );
        REQUIRE( you.activity.id() == activity_id( "ACT_HACKING" ) );
        CHECK( you.activity.moves_total == to_moves<int>( 5_minutes ) );
        CHECK( authority.estimated_activity_time() == 10450ms );
        const int paid = tool->ammo_remaining( &you );
        CHECK( paid == initial - tool->ammo_required() );
        CHECK_FALSE( iexamine::try_start_hacking( you, site ) );
        authority.step( 50ms, {} );
        REQUIRE( you.activity.moves_left < you.activity.moves_total );
        reload();
        for( int i = 1; i < 208; ++i ) {
            authority.step( 50ms, {} );
        }
        REQUIRE( you.activity );
        CHECK( tool->ammo_remaining( &you ) == paid );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        // Native outcomes can consume additional power on completion.
        const int remaining = tool->ammo_remaining( &you );
        authority.step( 50ms, {} );
        CHECK( tool->ammo_remaining( &you ) == remaining );
    }
    SECTION( "a paid last charge does not invalidate ongoing work" ) {
        REQUIRE( tool->magazine_current() );
        tool->magazine_current()->ammo_set( cell.ammo_default(), 1 );
        REQUIRE( iexamine::try_start_hacking( you, site ) );
        REQUIRE( tool->ammo_remaining( &you ) == 0 );
        authority.step( 50ms, {} );
        CHECK( you.activity );
    }
    SECTION( "invalid site has no cost" ) {
        here.ter_set( site, ter_str_id( "t_floor" ) );
        CHECK_FALSE( iexamine::try_start_hacking( you, site ) );
        CHECK( tool->ammo_remaining( &you ) == initial );
    }
    SECTION( "interrupted work cannot transfer to another device" ) {
        here.ter_set( site, ter_str_id( "t_floor" ) );
        here.furn_set( site, furn_str_id( "f_gun_safe_el" ) );
        REQUIRE( iexamine::try_start_hacking( you, site ) );
        SECTION( "furniture removed" ) {
            here.furn_set( site, furn_str_id( "f_null" ) );
        }
        SECTION( "tool replaced by a matching item" ) {
            tool.remove_item();
            you.set_wielded_item( device );
        }
        SECTION( "missing saved target data" ) {
            you.activity.str_values.clear();
        }
        SECTION( "player moved away" ) {
            you.setpos( here, origin + tripoint_rel_ms::west );
        }
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
    }
    SECTION( "a station remains bound to the original pump and liquid" ) {
        const auto tank = origin + tripoint_rel_ms( 3, 0, 0 );
        const auto pump = origin + tripoint_rel_ms( 4, 0, 0 );
        const auto other = origin + tripoint_rel_ms( 2, 0, 0 );
        here.ter_set( site, ter_str_id( "t_floor" ) );
        here.furn_set( site, furn_str_id( "f_aut_gas_console" ) );
        here.furn_set( tank, furn_str_id( "f_gas_tank" ) );
        here.add_item( tank, item( itype_id( "gasoline" ), calendar::turn, 500 ) );
        here.ter_set( pump, ter_str_id( "t_gas_pump" ) );
        uistate.ags_pay_gas_selected_pump = 0;
        REQUIRE( iexamine::try_start_hacking( you, site ) );
        reload();
        here.ter_set( other, ter_str_id( "t_gas_pump" ) );
        uistate.ags_pay_gas_selected_pump = 42;
        authority.step( 50ms, {} );
        REQUIRE( valid_device_work( you, here, you.activity ) );
        CHECK( you.activity.coords.front() == here.get_abs( pump ) );
        SECTION( "selected pump removed" ) {
            here.ter_set( pump, ter_str_id( "t_floor" ) );
        }
        SECTION( "selected pump rebuilt in place" ) {
            here.ter_set( pump, ter_str_id( "t_floor" ) );
            here.ter_set( pump, ter_str_id( "t_gas_pump" ) );
        }
        SECTION( "terminal rebuilt in place" ) {
            here.furn_set( site, furn_str_id::NULL_ID() );
            here.furn_set( site, furn_str_id( "f_aut_gas_console" ) );
        }
        SECTION( "same type of liquid substituted" ) {
            here.i_clear( tank );
            here.add_item( tank, item( itype_id( "gasoline" ), calendar::turn, 500 ) );
        }
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( here.i_at( other ).empty() );
    }
}

TEST_CASE( "realtime_operation_crosses_its_midpoint_once_on_the_patient_clock",
           "[realtime_native][activity][bionics]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms couch( 65, 65, 0 );
    const auto device = couch + tripoint_rel_ms::east;
    const activity_id operation( "ACT_OPERATION" );
    const efftype_id sleep( "sleep" );
    const efftype_id anaesthesia( "narcosis" );
    const efftype_id marker( "under_operation" );
    const bionic_id implant( "bio_power_storage" );
    const int minutes = GENERATE( 30, 50, 90 );
    constexpr player_id player{ 1 };
    you.setpos( here, couch );
    here.furn_set( couch, furn_str_id( "f_autodoc_couch" ) );
    here.furn_set( device, furn_str_id( "f_autodoc" ) );
    on_out_of_scope cleanup( [&] {
        you.activity = player_activity();
        you.remove_effect( anaesthesia );
        you.remove_effect( sleep );
        you.remove_effect( marker );
        g->set_safe_mode( SAFE_MODE_ON );
    } );
    const auto start = [&]( Character &patient, time_duration remaining ) {
        patient.add_effect( anaesthesia, remaining );
        patient.add_effect( sleep, remaining );
        patient.add_effect( marker, remaining, bodypart_id( "torso" ), true );
        patient.assign_activity( operation, to_moves<int>( 20_minutes ) );
        patient.activity.moves_left = to_moves<int>( remaining );
        patient.activity.values = { 1, 50, 0, 20 };
        patient.activity.str_values = { "install", implant.str(), "NOT_MED", "true" };
        patient.activity.coords = { here.get_abs( couch ), here.get_abs( device ) };
    };
    const auto reload = []( Character &patient ) {
        std::ostringstream saved;
        JsonOut out( saved );
        patient.activity.serialize( out );
        player_activity restored;
        restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
        REQUIRE( restored.coords == patient.activity.coords );
        REQUIRE( restored.moves_left == patient.activity.moves_left );
        patient.activity = std::move( restored );
    };
    SECTION( "an NPC on the couch does not vote for player sleep or run a second AI action" ) {
        you.setpos( here, couch + tripoint_rel_ms::west );
        npc &patient = spawn_npc( couch.xy(), "test_talker" );
        native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                            get_timed_events(), get_scent(), player, minutes );
        start( patient, 601_seconds );
        const auto before = calendar::turn;
        for( int i = 0; i < 3; ++i ) {
            authority.step( 50ms, {} );
        }
        REQUIRE( patient.has_bionic( implant ) );
        CHECK( patient.pos_bub() == couch );
        CHECK( patient.activity.moves_left == to_moves<int>( 601_seconds - ( calendar::turn - before ) ) );
        CHECK( authority.sleep_rate() == 1 );
        return;
    }
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player, minutes );
    start( you, 601_seconds );
    REQUIRE_FALSE( can_cancel_activity_by_input( you.activity ) );
    SECTION( "an invalid payload never reaches the native handler" ) {
        you.activity.values.clear();
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK_FALSE( you.has_effect( marker ) );
        CHECK_FALSE( you.has_bionic( implant ) );
        return;
    }
    SECTION( "another adjacent machine cannot take over a failed operation" ) {
        here.furn_set( device, furn_str_id( "f_null" ) );
        here.furn_set( couch + tripoint_rel_ms::north, furn_str_id( "f_autodoc" ) );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK_FALSE( you.has_effect( marker ) );
        CHECK_FALSE( you.has_bionic( implant ) );
        CHECK( you.get_effect_dur( sleep ) == you.get_effect_dur( anaesthesia ) );
        return;
    }
    SECTION( "a stale UID cannot target another module of the same type" ) {
        const auto retained = you.add_bionic( implant );
        you.activity.str_values[0] = "uninstall";
        you.activity.values[2] = static_cast<int>( retained + 1 );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( you.find_bionic_by_uid( retained ) );
        CHECK_FALSE( you.has_effect( marker ) );
    }
    SECTION( "a dialogue can assign work without the initial effects" ) {
        you.activity.coords.clear();
        you.activity.str_values[3] = "false";
        you.remove_effect( anaesthesia );
        you.remove_effect( sleep );
        authority.step( 50ms, {} );
        REQUIRE( you.activity );
        const auto remaining = time_duration::from_moves( you.activity.moves_left );
        CHECK( you.get_effect_dur( anaesthesia ) == remaining );
        CHECK( you.get_effect_dur( sleep ) == remaining );
        return;
    }
    SECTION( "uninstall only the selected UID among identical modules" ) {
        const auto first = you.add_bionic( implant );
        const auto second = you.add_bionic( implant );
        REQUIRE( first != second );
        you.activity.str_values[0] = "uninstall";
        you.activity.values[2] = static_cast<int>( second );
        reload( you );
        authority.step( 50ms, {} );
        REQUIRE( you.find_bionic_by_uid( first ) );
        CHECK_FALSE( you.find_bionic_by_uid( second ) );
        reload( you );
        authority.step( 50ms, {} );
        CHECK( you.activity.id() == operation );
        CHECK( you.find_bionic_by_uid( first ) );
        return;
    }
    SECTION( "accelerated tick crosses the result and recovery survives a reload" ) {
        reload( you );
        const auto before = calendar::turn;
        player_command command;
        command.sequence = 1;
        command.combat.cancel_pressed = true;
        authority.step( 50ms, { { player, command } } );
        const auto remaining = 601_seconds - ( calendar::turn - before );
        REQUIRE( remaining < 10_minutes );
        REQUIRE( you.has_bionic( implant ) );
        CHECK( you.activity.moves_left == to_moves<int>( remaining ) );
        CHECK( you.get_effect_dur( anaesthesia ) == remaining );
        CHECK( you.get_effect_dur( sleep ) == remaining );
        const auto installed = you.get_bionics();
        reload( you );
        const auto eta = authority.estimated_activity_time();
        REQUIRE( eta );
        int steps = 0;
        while( steps < 110 && you.activity ) {
            authority.step( 50ms, {} );
            ++steps;
        }
        CHECK_FALSE( you.activity );
        CHECK( *eta == steps * 50ms );
        CHECK( you.get_bionics() == installed );
        CHECK_FALSE( you.has_effect( marker ) );
        CHECK_FALSE( you.has_effect( anaesthesia ) );
        CHECK_FALSE( you.in_sleep_state() );
        CHECK( authority.sleep_rate() == 1 );
        CHECK( authority.can_start_interaction() );
    }
}

TEST_CASE( "realtime_repeated_object_bash_checks_each_swing", "[realtime_native][object_bash]" )
{
    using namespace realtime;
    const int minutes = GENERATE( 30, 50, 90 );
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    map &here = get_map();
    avatar &you = get_avatar();
    auto &tracker = get_creature_tracker();
    const tripoint_bub_ms origin( 65, 65, 0 );
    const auto tile = origin + tripoint_rel_ms::east;
    you.setpos( here, origin );
    const ter_str_id door( "t_door_o" );
    here.ter_set( tile, door );
    here.build_map_cache( 0, true );
    native_player_simulation authority( *g, here, you, tracker, get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, minutes );
    REQUIRE_FALSE( start_object_bash( you, here, tracker, origin ) );
    REQUIRE( start_object_bash( you, here, tracker, tile ) );
    REQUIRE( you.activity.id() == activity_id( "ACT_BASH" ) );
    const int total = you.activity.moves_total;
    REQUIRE( total > 0 );
    REQUIRE( authority.estimated_activity_time() );
    CHECK( *authority.estimated_activity_time() > 50ms );
    const int speed = you.get_speed();
    authority.step( 50ms, {} );
    REQUIRE( you.activity );
    CHECK( you.activity.moves_left == total - speed * 50 / 1000 );
    CHECK( here.ter( tile ) == door.id() );
    SECTION( "restoring a swing preserves its absolute site and progress" ) {
        std::ostringstream saved;
        JsonOut out( saved );
        you.activity.serialize( out );
        player_activity restored;
        restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
        REQUIRE( restored.placement == here.get_abs( tile ) );
        const int left = you.activity.moves_left;
        you.activity = restored;
        REQUIRE( you.activity.moves_left == left );
        const int before = you.get_moves();
        advance_object_bash( you, here, tracker, left - 1 );
        REQUIRE( you.activity.moves_left == 1 );
        CHECK( here.ter( tile ) == door.id() );
        advance_object_bash( you, here, tracker, 1 );
        CHECK( you.get_moves() == before );
        if( you.activity ) {
            CHECK( you.activity.moves_left == you.activity.moves_total );
            CHECK( here.ter( tile ) == door.id() );
        }
    }
    SECTION( "a different obstacle cannot inherit the swing" ) {
        const ter_str_id replacement( "t_door_locked" );
        here.ter_set( tile, replacement );
        advance_object_bash( you, here, tracker, total );
        CHECK_FALSE( you.activity );
        CHECK( here.ter( tile ) == replacement.id() );
    }
    SECTION( "a new occupant stops work" ) {
        spawn_test_monster( "mon_test_zombie", tile );
        advance_object_bash( you, here, tracker, total );
        CHECK_FALSE( you.activity );
        CHECK( here.ter( tile ) == door.id() );
    }
    SECTION( "movement cancels the swing before impact" ) {
        player_command walk;
        walk.sequence = 1;
        walk.movement.y = 1;
        local_transport transport;
        game_session session( authority, transport );
        REQUIRE( session.submit( player_id{ 1 }, walk ) );
        session.step( 50ms );
        CHECK_FALSE( you.activity );
        CHECK( here.ter( tile ) == door.id() );
    }
}

TEST_CASE( "realtime_vending_binds_stock_and_tenders_until_delivery", "[realtime_native][vending]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms origin( 65, 65, 0 );
    const auto machine = origin + tripoint_rel_ms::east;
    const auto site = here.get_abs( machine );
    you.setpos( here, origin );
    const bool networked = GENERATE( false, true );
    CAPTURE( networked );
    const furn_str_id fixture( networked ? "f_vending_c_networked" : "f_vending_c" );
    here.furn_set( machine, fixture );
    const itype_id food( "apple" );
    const item apple( food, calendar::turn );
    const int price = apple.price( false );
    REQUIRE( price > 2 );
    here.add_item_or_charges( machine, apple );
    REQUIRE( here.i_at( machine ).size() == 1 );
    REQUIRE( you.wear_item( item( itype_id( "backpack" ) ), false ) );
    const auto card = [&]( int cents ) {
        item it( itype_id( "cash_card" ) );
        it.ammo_set( it.ammo_default(), cents );
        auto loc = you.try_add( it );
        REQUIRE( loc );
        return loc;
    };
    auto first = card( price - 1 );
    you.cash = 2 * price;
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    const int moves = you.get_moves();
    SECTION( "when the bag is unavailable the purchase needs a valid drop location" ) {
        you.clear_worn();
        item cash( itype_id( "cash_card" ) );
        cash.ammo_set( cash.ammo_default(), price );
        you.set_wielded_item( cash );
        const bool blocked = GENERATE( false, true );
        if( blocked ) {
            here.ter_set( origin, ter_str_id( "t_lava" ) );
        }
        auto session = vending_session::open( you, here, site );
        REQUIRE( session );
        REQUIRE( session->money() == ( networked ? 3 * price : price ) );
        CHECK( session->buy( 0 ) == !blocked );
        CHECK( here.i_at( machine ).size() == ( blocked ? 1 : 0 ) );
        CHECK( here.i_at( origin ).size() == ( blocked ? 0 : 1 ) );
        CHECK( you.get_wielded_item()->ammo_remaining() == ( blocked ? price : 0 ) );
        CHECK( you.cash == 2 * price );
        CHECK( you.get_moves() == moves - ( blocked ? 0 : to_moves<int>( 5_seconds ) ) );
        return;
    }
    SECTION( "only a networked machine may debit the remainder from the bank" ) {
        auto session = vending_session::open( you, here, site );
        REQUIRE( session );
        CHECK( session->money() == ( networked ? 3 * price - 1 : price - 1 ) );
        CHECK( session->buy( 0 ) == networked );
        CHECK( first->ammo_remaining() == ( networked ? 0 : price - 1 ) );
        CHECK( you.cash == 2 * price - static_cast<int>( networked ) );
        CHECK( here.i_at( machine ).empty() == networked );
        CHECK( you.has_amount( food, 1 ) == networked );
        return;
    }
    auto second = card( 1 );
    SECTION( "repeated purchases pay once per product and charge the interaction time once" ) {
        here.add_item_or_charges( machine, apple );
        auto third = card( price );
        auto session = vending_session::open( you, here, site );
        REQUIRE( session );
        REQUIRE( session->size() == 2 );
        CHECK_FALSE( session->buy( session->size() ) );
        REQUIRE( session->buy( 1 ) );
        CHECK_FALSE( session->buy( 1 ) );
        CHECK( here.i_at( machine ).size() == 1 );
        REQUIRE( session->buy( 0 ) );
        CHECK( here.i_at( machine ).empty() );
        CHECK( you.has_amount( food, 2 ) );
        CHECK( first->ammo_remaining() + second->ammo_remaining() + third->ammo_remaining() == 0 );
        CHECK( you.cash == 2 * price );
        CHECK( you.get_moves() == moves - to_moves<int>( 5_seconds ) );
        CHECK( session->money() == ( networked ? 2 * price : 0 ) );
        return;
    }
    auto session = vending_session::open( you, here, site );
    REQUIRE( session );
    REQUIRE( session->size() == 1 );
    SECTION( "exact card balance pays even with an overdrawn account" ) {
        you.cash = -price;
        auto exact = vending_session::open( you, here, site );
        REQUIRE( exact );
        REQUIRE( exact->buy( 0 ) );
        CHECK( you.cash == -price );
        CHECK( first->ammo_remaining() == 0 );
        CHECK( second->ammo_remaining() == 0 );
        CHECK( you.has_amount( food, 1 ) );
        return;
    }
    SECTION( "replacing a product with an identical one leaves the preview safe to read" ) {
        here.i_clear( machine );
        here.add_item_or_charges( machine, apple );
        CHECK( session->preview( 0 ).typeId() == food );
    }
    SECTION( "rebuilding the machine invalidates the original order" ) {
        here.furn_set( machine, furn_str_id( "f_null" ) );
        here.furn_set( machine, fixture );
        CHECK_FALSE( session->available() );
    }
    SECTION( "swapping the card with another with the same balance" ) {
        second.remove_item();
        second = card( 1 );
    }
    SECTION( "a card breaks before confirmation" ) {
        second->set_flag( flag_id( "ITEM_BROKEN" ) );
    }
    SECTION( "a changed account is never overwritten" ) {
        you.cash += 10;
        CHECK( session->buy( 0 ) == !networked );
        CHECK( you.cash == 2 * price + 10 );
        CHECK( here.i_at( machine ).empty() == !networked );
        return;
    }
    SECTION( "leaving the machine" ) {
        you.setpos( here, origin + tripoint_rel_ms::west );
        CHECK_FALSE( session->available() );
    }
    SECTION( "dying while browsing" ) {
        you.set_part_hp_cur( bodypart_id( "torso" ), 0 );
        CHECK_FALSE( session->available() );
    }
    CHECK_FALSE( session->buy( 0 ) );
    CHECK_FALSE( you.has_amount( food, 1 ) );
    CHECK( here.i_at( machine ).size() == 1 );
    CHECK( first->ammo_remaining() + second->ammo_remaining() == price );
    CHECK( you.cash == 2 * price );
    CHECK( you.get_moves() == moves );
}

TEST_CASE( "realtime_atm_keeps_bank_and_cards_consistent", "[realtime_native][atm]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    const auto machine = origin + tripoint_rel_ms::east;
    const auto site = here.get_abs( machine );
    you.setpos( here, origin );
    here.furn_set( machine, furn_str_id( "f_atm" ) );
    REQUIRE( you.wear_item( item( itype_id( "backpack" ) ), false ) );
    you.cash = 2500;
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    const auto card = [&]( int cents ) {
        item it( itype_id( "cash_card" ) );
        it.ammo_set( it.ammo_default(), cents );
        auto result = you.try_add( it );
        REQUIRE( result );
        REQUIRE( result->ammo_remaining() == cents );
        return result;
    };
    const auto finish = [&] {
        for( int i = 0; i < 80 && you.activity; ++i ) {
            authority.step( 50ms, {} );
        }
        REQUIRE_FALSE( you.activity );
    };
    SECTION( "purchase and withdrawal are only charged on completion" ) {
        REQUIRE( start_atm( you, here, site, atm_action::purchase ) );
        REQUIRE( authority.estimated_activity_time() );
        authority.step( 50ms, {} );
        REQUIRE( is_atm_job( you.activity ) );
        CHECK( you.cash == 2500 );
        CHECK( atm_inventory( you ).cards == 0 );
        finish();
        CHECK( you.cash == 1500 );
        CHECK( atm_inventory( you ).cards == 1 );
        REQUIRE( start_atm( you, here, site, atm_action::withdraw, 730 ) );
        finish();
        CHECK( you.cash == 770 );
        CHECK( atm_inventory( you ).available == 730 );
        CHECK_FALSE( start_atm( you, here, site, atm_action::withdraw, 771 ) );
        CHECK_FALSE( start_atm( you, here, site, atm_action::deposit, 731 ) );
    }
    SECTION( "a deposit spans cards and cannot be applied twice" ) {
        card( 100 );
        card( 220 );
        REQUIRE( start_atm( you, here, site, atm_action::deposit, 300 ) );
        finish();
        authority.step( 50ms, {} );
        CHECK( you.cash == 2800 );
        CHECK( atm_inventory( you ).available == 20 );
    }
    SECTION( "replacing a selected card with an identical card invalidates the whole deposit" ) {
        card( 100 );
        auto second = card( 220 );
        REQUIRE( start_atm( you, here, site, atm_action::deposit, 300 ) );
        authority.step( 50ms, {} );
        second.remove_item();
        card( 220 );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( you.cash == 2500 );
        CHECK( atm_inventory( you ).available == 320 );
    }
    SECTION( "a changed account balance cannot be overwritten by a pending withdrawal" ) {
        auto dst = card( 10 );
        REQUIRE( start_atm( you, here, site, atm_action::withdraw, 200 ) );
        you.cash -= 50;
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( you.cash == 2450 );
        CHECK( dst->ammo_remaining() == 10 );
    }
    SECTION( "a broken card cannot authorize or complete a deposit" ) {
        auto src = card( 300 );
        REQUIRE( start_atm( you, here, site, atm_action::deposit, 200 ) );
        src->set_flag( flag_id( "ITEM_BROKEN" ) );
        finish();
        CHECK( src->ammo_remaining() == 300 );
        CHECK( you.cash == 2500 );
        CHECK( atm_inventory( you ).cards == 0 );
        CHECK_FALSE( start_atm( you, here, site, atm_action::deposit, 200 ) );
    }
    SECTION( "removing the machine or leaving it cancels without debiting" ) {
        REQUIRE( start_atm( you, here, site, atm_action::purchase ) );
        SECTION( "same model rebuilt after saving the activity" ) {
            authority.step( 50ms, {} );
            REQUIRE( is_atm_job( you.activity ) );
            std::ostringstream saved;
            JsonOut out( saved );
            you.activity.serialize( out );
            here.furn_set( machine, furn_str_id( "f_null" ) );
            here.furn_set( machine, furn_str_id( "f_atm" ) );
            player_activity restored;
            restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
            you.activity = std::move( restored );
        }
        SECTION( "destroyed" ) {
            here.furn_set( machine, furn_str_id( "f_null" ) );
        }
        SECTION( "out of range" ) {
            you.setpos( here, origin + tripoint_rel_ms::west );
        }
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( you.cash == 2500 );
        CHECK( atm_inventory( you ).cards == 0 );
    }
    SECTION( "cash conversion survives reload and only charges one percent per bill" ) {
        auto dst = card( 5 );
        REQUIRE( you.try_add( item( itype_id( "money_one" ) ) ) );
        REQUIRE( you.try_add( item( itype_id( "money_one" ) ) ) );
        REQUIRE( start_atm( you, here, site, atm_action::exchange ) );
        advance_atm( you, here, 99 );
        CHECK( dst->ammo_remaining() == 5 );
        advance_atm( you, here, 1 );
        REQUIRE( dst->ammo_remaining() == 104 );
        REQUIRE( is_atm_job( you.activity ) );
        std::ostringstream saved;
        JsonOut out( saved );
        you.activity.serialize( out );
        player_activity restored;
        restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
        REQUIRE( is_atm_job( restored ) );
        you.activity = restored;
        finish();
        CHECK( dst->ammo_remaining() == 203 );
        CHECK_FALSE( atm_inventory( you ).currency );
        CHECK( you.cash == 2500 );
    }
    SECTION( "a changed destination aborts before taking the next bill" ) {
        auto dst = card( 20 );
        REQUIRE( you.try_add( item( itype_id( "money_one" ) ) ) );
        REQUIRE( start_atm( you, here, site, atm_action::exchange ) );
        dst->ammo_set( dst->ammo_default(), 40 );
        advance_atm( you, here, 1 );
        CHECK_FALSE( you.activity );
        CHECK( dst->ammo_remaining() == 40 );
        CHECK( atm_inventory( you ).currency );
    }
    SECTION( "a full card cannot consume currency or lose a partial withdrawal" ) {
        auto dst = card( 0 );
        const int capacity = dst->ammo_capacity( ammotype( "money" ) );
        dst->ammo_set( dst->ammo_default(), capacity - 20 );
        REQUIRE( start_atm( you, here, site, atm_action::withdraw, 100 ) );
        finish();
        CHECK( you.cash == 2480 );
        CHECK( dst->ammo_remaining() == capacity );
        REQUIRE( you.try_add( item( itype_id( "money_one" ) ) ) );
        REQUIRE( start_atm( you, here, site, atm_action::exchange ) );
        finish();
        CHECK( atm_inventory( you ).currency );
        CHECK( dst->ammo_remaining() == capacity );
    }
    SECTION( "canceling a partial consolidation leaves the remaining cards intact" ) {
        card( 30 );
        card( 50 );
        card( 70 );
        REQUIRE( start_atm( you, here, site, atm_action::consolidate ) );
        REQUIRE( you.activity.targets.size() == 3 );
        const auto dst = you.activity.targets.front();
        const auto last = you.activity.targets[1];
        const int unmoved = last->ammo_remaining();
        advance_atm( you, here, 10 );
        REQUIRE( is_atm_job( you.activity ) );
        you.cancel_activity();
        authority.step( 50ms, {} );
        CHECK( last->ammo_remaining() == unmoved );
        CHECK( dst->ammo_remaining() == 150 - unmoved );
        CHECK( atm_inventory( you ).available == 150 );
        CHECK( you.cash == 2500 );
    }
}

TEST_CASE( "realtime_training_shares_one_clock_and_revalidates_the_roster",
           "[realtime_native][npc][training]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    on_out_of_scope cleanup( [] {
        clear_npcs();
        g->set_safe_mode( SAFE_MODE_ON );
    } );
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    you.setpos( here, origin );
    npc &person = spawn_npc( ( origin + tripoint_rel_ms::east ).xy(), "test_talker" );
    person.set_attitude( NPCATT_FOLLOW );
    person.op_of_u.owed = 100000;
    here.build_map_cache( 0, true );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    talk_function::teach_domain topic;
    topic.skill = skill_id( "cooking" );
    const auto start = [&]( Character &teacher, std::vector<Character *> students ) {
        teacher.set_skill_level( topic.skill, 5 );
        teacher.set_knowledge_level( topic.skill, 5 );
        for( Character *student : students ) {
            student->set_skill_level( topic.skill, 0 );
            student->set_knowledge_level( topic.skill, 0 );
        }
        talk_function::start_training_gen( teacher, students, topic, students.size() > 1 );
        REQUIRE( teacher.activity.realtime_lesson() );
        REQUIRE( teacher.activity.values.size() == students.size() );
        for( Character *student : students ) {
            REQUIRE( student->activity.realtime_lesson() );
            CHECK_FALSE( student->activity.can_resume() );
        }
    };
    SECTION( "NPC teacher and player student save one shared budget and finish once" ) {
        start( person, { &you } );
        const auto original = you.activity.moves_left;
        const auto paid = person.op_of_u.owed;
        const auto before = authority.estimated_activity_time();
        REQUIRE( before );
        authority.step( 50ms, {} );
        REQUIRE( you.activity.realtime_lesson() );
        CHECK( you.activity.moves_left == person.activity.moves_left );
        CHECK( you.activity.position == person.activity.position );
        const auto rate = []( const Character &who ) {
            return std::max( 1, static_cast<int>( who.get_speed() *
                             who.exertion_adjusted_move_multiplier( who.activity.exertion_level() ) ) );
        };
        CHECK( 1000LL * ( original - you.activity.moves_left ) + you.activity.position ==
               1440LL * std::min( rate( you ), rate( person ) ) );
        REQUIRE( authority.estimated_activity_time() );
        CHECK( *authority.estimated_activity_time() < *before );
        const auto reload = []( Character &who ) {
            std::ostringstream saved;
            JsonOut out( saved );
            who.activity.serialize( out );
            player_activity restored;
            restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
            CHECK( restored.placement == who.activity.placement );
            CHECK( restored.position == who.activity.position );
            REQUIRE( restored.realtime_lesson() );
            who.activity = restored;
            who.activity.moves_left = 1;
        };
        reload( you );
        reload( person );
        const auto xp = [&] {
            return std::make_pair( you.get_knowledge_level( topic.skill ),
                                   you.get_skill_level_object( topic.skill ).knowledgeExperience( true ) );
        };
        const auto initial = xp();
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK_FALSE( person.has_player_activity() );
        CHECK( person.get_attitude() == NPCATT_FOLLOW );
        CHECK( xp() > initial );
        const auto finished = xp();
        authority.step( 50ms, {} );
        CHECK( xp() == finished );
        CHECK( person.op_of_u.owed == paid );
    }
    SECTION( "player cancels teaching" ) {
        start( you, { &person } );
        you.cancel_activity();
        authority.step( 50ms, {} );
        CHECK_FALSE( person.activity.realtime_lesson() );
        CHECK_FALSE( person.has_player_activity() );
    }
    SECTION( "a seminar ends when a student is injured" ) {
        npc &other = spawn_npc( ( origin + tripoint_rel_ms::west ).xy(), "test_talker" );
        start( you, { &person, &other } );
        authority.step( 50ms, {} );
        REQUIRE( other.activity.realtime_lesson() );
        CHECK( other.activity.moves_left == you.activity.moves_left );
        other.apply_damage( nullptr, bodypart_id( "torso" ), 1 );
        authority.step( 50ms, {} );
        CHECK_FALSE( person.activity.realtime_lesson() );
        CHECK_FALSE( other.activity.realtime_lesson() );
        CHECK_FALSE( you.activity );
    }
    SECTION( "teacher moves away before completion" ) {
        start( person, { &you } );
        person.setpos( here, origin + tripoint_rel_ms( 4, 0, 0 ) );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK_FALSE( person.activity.realtime_lesson() );
    }
    SECTION( "mismatched saved rosters cannot grant progress" ) {
        start( person, { &you } );
        person.activity.values.front() = person.getID().get_value();
        CHECK_FALSE( authority.estimated_activity_time() );
        authority.step( 50ms, {} );
        CHECK_FALSE( person.has_player_activity() );
        CHECK_FALSE( you.activity );
    }
    SECTION( "duplicate student is rejected before payment" ) {
        std::vector<Character *> students{ &you, &you };
        const auto credit = person.op_of_u.owed;
        talk_function::start_training_gen( person, students, topic, true );
        CHECK_FALSE( you.activity );
        CHECK_FALSE( person.activity );
        CHECK( person.op_of_u.owed == credit );
    }
}

TEST_CASE( "realtime_npc_study_and_crafting_follow_work_time",
           "[realtime_native][npc][reading][crafting]" )
{
    using namespace realtime;
    const int minutes = GENERATE( 30, 50, 90 );
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    you.setpos( here, origin + tripoint_rel_ms::west );
    npc &person = spawn_npc( origin.xy(), "test_talker" );
    person.set_fac( faction_id( "your_followers" ) );
    person.set_attitude( NPCATT_FOLLOW );
    here.build_map_cache( 0, true );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, minutes );
    const auto restore_activity = [&]() {
        std::ostringstream data;
        JsonOut out( data );
        person.activity.serialize( out );
        player_activity restored;
        restored.deserialize( json_loader::from_string( data.str() ).get_object() );
        person.activity = restored;
    };
    const auto begin = [&]( const activity_id &parent, const activity_id &child ) {
        person.assign_activity( parent );
        for( int i = 0; i < 60 && person.activity.id() == parent; ++i ) {
            authority.step( 50ms, {} );
        }
        REQUIRE( person.activity.id() == child );
        REQUIRE_FALSE( person.backlog.empty() );
        CHECK( person.backlog.front().id() == parent );
    };
    const skill_id fabrication( "fabrication" );
    SECTION( "study carries partial moves and keeps the selected book" ) {
        const itype_id title( "manual_fabrication" );
        // The test NPC can roll uncorrected farsightedness or illiteracy.
        // Use a reader with no random traits for the chapter timing assertions.
        person.clear_mutations();
        person.set_skill_level( fabrication, 0 );
        person.set_knowledge_level( fabrication, 0 );
        person.set_wielded_item( item( title ) );
        REQUIRE( person.check_read_condition( *person.get_wielded_item() ) == read_condition_result::SUCCESS );
        const activity_id repeat( "ACT_MULTIPLE_READ" );
        const activity_id reading( "ACT_READ" );
        begin( repeat, reading );
        REQUIRE( read_activity_actor::is_realtime( person.activity ) );
        REQUIRE( person.activity.targets.front() == person.get_wielded_item() );
        const int before = person.activity.moves_left;
        const int remainder = person.activity.position;
        const int speed = person.get_speed();
        restore_activity();
        const int moves = person.get_moves();
        authority.step( 50ms, {} );
        REQUIRE( person.activity.id() == reading );
        CHECK( person.activity.position == ( remainder + 1440 * speed ) % 1000 );
        CHECK( person.activity.moves_left < before );
        CHECK( person.get_moves() == moves );
        SECTION( "the next AI decision adopts an old unmarked chapter without restarting" ) {
            const int remaining = person.activity.moves_left;
            person.activity.str_values.clear();
            person.activity.values.clear();
            for( int i = 0; i < 25 && !read_activity_actor::is_realtime( person.activity ); ++i ) {
                authority.step( 50ms, {} );
            }
            REQUIRE( read_activity_actor::is_realtime( person.activity ) );
            CHECK( person.activity.moves_left < remaining );
        }
        SECTION( "a different copy cannot finish this chapter" ) {
            person.activity.moves_left = 1;
            person.set_wielded_item( item( title ) );
            authority.step( 50ms, {} );
            CHECK( person.activity.id() == repeat );
        }
        SECTION( "mastery stops further study" ) {
            person.set_knowledge_level( fabrication, 10 );
            authority.step( 50ms, {} );
            CHECK( person.activity.id() == repeat );
            authority.step( 50ms, {} );
            CHECK_FALSE( person.has_player_activity() );
        }
        SECTION( "loss of the NPC order stops the work clock" ) {
            const int remaining = person.activity.moves_left;
            person.set_attitude( NPCATT_FOLLOW );
            authority.step( 50ms, {} );
            CHECK( person.activity.moves_left == remaining );
        }
    }
    SECTION( "one craft receives exactly the elapsed work seconds" ) {
        person.set_skill_level( fabrication, 10 );
        person.set_knowledge_level( fabrication, 10 );
        const recipe_id funnel( "makeshift_funnel" );
        item project( &*funnel, 1, item_components(), {} );
        project.set_owner( person );
        project.set_tools_to_continue( true );
        project.set_next_failure_point( person );
        assign_npc_craft( project, person );
        person.set_wielded_item( project );
        auto craft = person.get_wielded_item();
        here.add_item( origin, item( itype_id( "scissors" ) ) );
        REQUIRE( person.get_item_to_craft() == craft );
        const activity_id repeat( "ACT_MULTIPLE_CRAFT" );
        const activity_id crafting( "ACT_CRAFT" );
        begin( repeat, crafting );
        for( int i = 0; i < 30 && craft->item_counter == 0; ++i ) {
            authority.step( 50ms, {} );
        }
        REQUIRE( person.activity.id() == crafting );
        REQUIRE( craft->item_counter > 0 );
        REQUIRE( person.activity.values.size() == 2 );
        CHECK( person.activity.values[0] == 440 );
        const int before = craft->item_counter;
        restore_activity();
        authority.step( 50ms, {} );
        REQUIRE( person.activity.id() == crafting );
        CHECK( person.activity.values.at( 0 ) == 880 );
        CHECK( craft->item_counter > before );
        SECTION( "a legacy project preserves its existing item progress" ) {
            const int progress = craft->item_counter;
            person.activity.values.clear();
            person.activity.str_values.clear();
            craft->erase_var( "realtime_crafter_id" );
            authority.step( 50ms, {} );
            CHECK( craft->item_counter > progress );
            REQUIRE( person.activity.id() == crafting );
            CHECK( person.activity.values.at( 0 ) == 440 );
        }
        SECTION( "a namesake cannot claim the project" ) {
            npc &other = spawn_npc( ( origin + tripoint_rel_ms::north ).xy(), "test_talker" );
            other.name = person.name;
            CHECK_FALSE( npc_craft_assigned( *craft, other ) );
            assign_npc_craft( *craft, other );
            const int progress = craft->item_counter;
            authority.step( 50ms, {} );
            CHECK( craft->item_counter == progress );
            CHECK_FALSE( person.has_player_activity() );
        }
        SECTION( "a missing tool cannot advance past the payment" ) {
            craft->set_cached_tool_selections( { { usage_from::player,
                                                  tool_comp( itype_id( "thread" ), 40 ) } } );
            craft->item_counter = 499999;
            authority.step( 50ms, {} );
            CHECK( craft->item_counter == 499999 );
            CHECK_FALSE( craft->has_var( "crafter" ) );
            CHECK( person.activity.id() != crafting );
        }
        SECTION( "completion gives control back to the queue" ) {
            craft->item_counter = 9999999;
            authority.step( 50ms, {} );
            CHECK( person.activity.id() == repeat );
            CHECK_FALSE( person.get_item_to_craft() );
        }
    }
}

TEST_CASE( "realtime_npc_fishing_defers_work_to_the_authority",
           "[realtime_native][npc][zones]" )
{
    using namespace realtime;
    const int minutes = GENERATE( 30, 50, 90 );
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    you.setpos( here, origin + tripoint_rel_ms::west );
    const auto site = origin + tripoint_rel_ms::east;
    here.ter_set( site, ter_str_id( "t_water_dp" ) );
    const faction_id allies( "your_followers" );
    npc &person = spawn_npc( origin.xy(), "test_talker" );
    person.set_fac( allies );
    person.set_attitude( NPCATT_FOLLOW );
    person.set_wielded_item( item( itype_id( "fishing_rod_basic" ) ) );
    here.build_map_cache( 0, true );
    zone_manager &zones = zone_manager::get_manager();
    zones.add( "Fish", zone_type_id( "FISHING_SPOT" ), allies, false, true,
               here.get_abs( site ), here.get_abs( site ) );
    on_out_of_scope clear_zone( [&]() { zones.clear(); } );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, minutes );
    person.assign_activity( activity_id( "ACT_MULTIPLE_FISH" ) );
    const activity_id fishing( "ACT_FISH" );
    for( int i = 0; i < 60 && ( person.activity.id() != fishing ||
                              person.activity.get_value( 0 ) == 0 ); ++i ) {
        authority.step( 50ms, {} );
    }
    REQUIRE( person.activity.id() == fishing );
    REQUIRE( person.activity.placement == here.get_abs( site ) );
    REQUIRE( person.activity.values.size() == 2 );
    REQUIRE( person.activity.values[0] == 1 );
    REQUIRE( person.activity.values[1] == 440 );
    authority.step( 50ms, {} );
    authority.step( 50ms, {} );
    REQUIRE( person.activity.id() == fishing );
    CHECK( person.activity.values.at( 0 ) == 4 );
    CHECK( person.activity.values.at( 1 ) == 320 );
    SECTION( "removed zone stops work" ) {
        zones.clear();
        authority.step( 50ms, {} );
        CHECK( person.activity.id() != fishing );
    }
    SECTION( "completion returns to the native cleanup activity" ) {
        person.activity.moves_left = 1;
        authority.step( 50ms, {} );
        CHECK( person.activity.id() == activity_id( "ACT_TIDY_UP" ) );
    }
}

TEST_CASE( "realtime_player_fishing_zone_uses_one_session_and_keeps_the_original_rod",
           "[realtime_native][zones][fishing]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    const auto site = origin + tripoint_rel_ms( 4, 0, 0 );
    const auto water = site + tripoint_rel_ms::east;
    you.setpos( here, origin );
    here.ter_set( site, ter_str_id( "t_water_dp" ) );
    here.ter_set( water, ter_str_id( "t_water_dp" ) );
    here.build_map_cache( 0, true );
    const itype_id rod_type( "fishing_rod_basic" );
    you.set_wielded_item( item( rod_type ) );
    const activity_id order( "ACT_MULTIPLE_FISH" );
    const activity_id fishing( "ACT_FISH" );
    zone_manager &zones = zone_manager::get_manager();
    zones.add( "Fish", zone_type_id( "FISHING_SPOT" ), faction_id( "your_followers" ), false, true,
               here.get_abs( site ), here.get_abs( site ) );
    on_out_of_scope clear_zone( [&]() { zones.clear(); } );
    const int minutes = GENERATE( 30, 50, 90 );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, minutes );
    const auto start = authority.player_position();
    you.assign_activity( order );
    authority.step( 50ms, {} );
    REQUIRE( authority.local_travel_active() );
    CHECK_FALSE( you.has_destination() );
    CHECK( you.pos_bub( here ) == origin );
    CHECK( authority.player_position().x > start.x );
    SECTION( "remove the fishing spot during the walk" ) {
        zones.clear();
        authority.step( 50ms, {} );
        CHECK_FALSE( authority.local_travel_active() );
        CHECK_FALSE( you.activity );
    }
    SECTION( "reach the bank, never enter the water" ) {
        for( int i = 0; i < 80 && you.activity.id() != fishing; ++i ) {
            authority.step( 50ms, {} );
            REQUIRE( you.pos_bub( here ) != site );
        }
        REQUIRE( you.activity.id() == fishing );
        REQUIRE( you.activity.get_str_value( 4 ) == order.str() );
        REQUIRE( you.activity.placement == here.get_abs( site ) );
        REQUIRE( you.activity.coord_set.count( here.get_abs( water ) ) == 1 );
        REQUIRE( you.activity.moves_total == to_moves<int>( 5_hours ) );
        REQUIRE_FALSE( you.backlog.empty() );
        REQUIRE( you.backlog.front().id() == order );
        SECTION( "reloading retains the work clock and exact source" ) {
            std::ostringstream saved;
            JsonOut out( saved );
            you.activity.serialize( out );
            player_activity restored;
            restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
            you.activity = std::move( restored );
            const int before = you.activity.moves_left;
            authority.step( 50ms, {} );
            REQUIRE( you.activity.id() == fishing );
            CHECK( you.activity.moves_left < before );
            you.activity.moves_left = 1;
            authority.step( 50ms, {} );
            CHECK_FALSE( you.activity );
            CHECK( you.backlog.empty() );
            authority.step( 50ms, {} );
            CHECK_FALSE( you.activity );
        }
        SECTION( "a different rod cannot take over" ) {
            you.get_wielded_item().remove_item();
            you.set_wielded_item( item( rod_type ) );
            authority.step( 50ms, {} );
            CHECK_FALSE( you.activity );
        }
        SECTION( "draining the water stops work even if the zone still exists" ) {
            here.ter_set( site, ter_str_id( "t_dirt" ) );
            authority.step( 50ms, {} );
            CHECK_FALSE( you.activity );
        }
        SECTION( "removing the zone stops work" ) {
            zones.clear();
            authority.step( 50ms, {} );
            CHECK_FALSE( you.activity );
        }
        SECTION( "losing the order cannot convert to manual fishing" ) {
            you.backlog.clear();
            authority.step( 50ms, {} );
            CHECK_FALSE( you.activity );
        }
    }
}

TEST_CASE( "realtime_fishing_tracks_connected_water_and_work_seconds",
           "[realtime_native][realtime_single_work]" )
{
    using namespace realtime;
    const int minutes = GENERATE( 30, 50, 90 );
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    you.setpos( here, origin );
    const auto site = origin + tripoint_rel_ms::east;
    const auto connected = site + tripoint_rel_ms::east;
    const auto isolated = connected + tripoint_rel_ms( 2, 0, 0 );
    here.ter_set( site, ter_str_id( "t_water_moving_sh" ) );
    here.ter_set( connected, ter_str_id( "t_water_dp" ) );
    here.ter_set( isolated, ter_str_id( "t_water_dp" ) );
    here.build_map_cache( 0, true );
    you.set_wielded_item( item( itype_id( "fishing_rod_basic" ) ) );
    auto rod = you.get_wielded_item();
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, minutes );
    REQUIRE( iuse::fishing_rod( &you, rod.get_item(), origin ).has_value() );
    REQUIRE( you.activity.id() == activity_id( "ACT_FISH" ) );
    REQUIRE( you.activity.placement == here.get_abs( site ) );
    REQUIRE( you.activity.moves_left == to_moves<int>( 5_hours ) );
    REQUIRE( you.activity.coord_set.count( here.get_abs( connected ) ) == 1 );
    REQUIRE( you.activity.coord_set.count( here.get_abs( isolated ) ) == 0 );
    REQUIRE( you.activity.values.size() == 1 );
    SECTION( "recheck fish positions without changing the water body" ) {
        monster &fish = spawn_test_monster( "mon_fish_brown_trout", connected );
        auto available = g->get_fishable_monsters( you.activity.coord_set );
        REQUIRE( available.size() == 1 );
        CHECK( available.front() == &fish );
        fish.setpos( here, isolated );
        CHECK( g->get_fishable_monsters( you.activity.coord_set ).empty() );
    }
    SECTION( "a saved partial practice hour crosses once in a multi-second tick" ) {
        you.activity.values[0] = to_seconds<int>( 1_hours ) - 3;
        authority.step( 50ms, {} );
        REQUIRE( you.activity );
        REQUIRE( you.activity.values[0] == to_seconds<int>( 1_hours ) - 2 );
        std::ostringstream saved;
        JsonOut out( saved );
        you.activity.serialize( out );
        player_activity restored;
        restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
        REQUIRE( restored.coord_set == you.activity.coord_set );
        you.activity = restored;
        authority.step( 50ms, {} );
        authority.step( 50ms, {} );
        REQUIRE( you.activity );
        CHECK( you.activity.values.at( 0 ) == 1 );
        you.activity.moves_left = 1;
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
    }
    SECTION( "lost rod" ) {
        rod.remove_item();
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
    }
    SECTION( "water replaced" ) {
        here.ter_set( site, ter_str_id( "t_grass" ) );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
    }
}

TEST_CASE( "realtime_fire_uses_native_tool_and_fixed_work_seconds",
           "[realtime_native][realtime_single_work]" )
{
    using namespace realtime;
    const int minutes = GENERATE( 30, 50, 90 );
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    you.setpos( here, origin );
    const auto site = origin + tripoint_rel_ms::east;
    here.add_item_or_charges( site, item( itype_id( "log" ) ) );
    auto tinder = here.add_item_or_charges_ret_loc( site, item( itype_id( "file" ) ) );
    REQUIRE( here.tinder_at( site ) );
    REQUIRE( here.is_flammable( site ) );
    here.build_map_cache( 0, true );
    you.set_wielded_item( item( itype_id( "flint_steel" ), calendar::turn, 10 ) );
    auto held = you.get_wielded_item();
    const bool on_ground = GENERATE( false, true );
    auto tool = on_ground ? here.add_item_or_charges_ret_loc( origin,
                item( itype_id( "flint_steel" ), calendar::turn, 6 ) ) : held;
    REQUIRE( tool );
    const int held_charges = held->ammo_remaining();
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, minutes );
    const int charges = tool->ammo_remaining();
    REQUIRE( charges > 0 );
    firestarter_actor starter;
    starter.moves_cost_fast = 400;
    starter.moves_cost_slow = 400;
    REQUIRE( starter.use( &you, *tool, site ).value_or( -1 ) == 0 );
    REQUIRE( you.activity.id() == activity_id( "ACT_START_FIRE" ) );
    REQUIRE( authority.estimated_activity_time() == 150ms );
    authority.step( 50ms, {} );
    REQUIRE( you.activity );
    CHECK( tool->ammo_remaining() == charges );
    SECTION( "normal completion spends exactly one charge" ) {
        std::ostringstream saved;
        JsonOut out( saved );
        you.activity.serialize( out );
        player_activity restored;
        restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
        REQUIRE( restored.id() == activity_id( "ACT_START_FIRE" ) );
        you.activity = restored;
        authority.step( 50ms, {} );
        CHECK_FALSE( here.get_field( site, fd_fire ) );
        authority.step( 50ms, {} );
        CHECK( here.get_field( site, fd_fire ) != nullptr );
        CHECK( tool->ammo_remaining() == charges - 1 );
        if( on_ground ) {
            CHECK( held->ammo_remaining() == held_charges );
        }
    }
    SECTION( "a replacement cannot inherit a pending action" ) {
        tool.remove_item();
        auto replacement = here.add_item_or_charges_ret_loc( origin,
                           item( itype_id( "flint_steel" ), calendar::turn, 8 ) );
        authority.step( 50ms, {} );
        REQUIRE( replacement );
        CHECK( replacement->ammo_remaining() == 8 );
        CHECK_FALSE( here.get_field( site, fd_fire ) );
    }
    SECTION( "lost tinder cancels without reopening a picker" ) {
        tinder.remove_item();
        authority.step( 50ms, {} );
        CHECK_FALSE( here.get_field( site, fd_fire ) );
        CHECK( tool->ammo_remaining() == charges );
    }
    SECTION( "a changed tile cannot receive the original work" ) {
        here.ter_set( site, ter_str_id( "t_water_sh" ) );
        authority.step( 50ms, {} );
        CHECK_FALSE( here.get_field( site, fd_fire ) );
        CHECK( tool->ammo_remaining() == charges );
    }
    CHECK_FALSE( you.activity );
}

TEST_CASE( "realtime_batch_heat_preserves_portions", "[realtime_native][realtime_single_work]" )
{
    using namespace realtime;
    const int minutes = GENERATE( 30, 50, 90 );
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    you.setpos( here, origin );
    const auto fire = origin + tripoint_rel_ms::west;
    here.ter_set( fire, ter_str_id( "t_lava" ) );
    item jug( itype_id( "jug_plastic" ) );
    REQUIRE( jug.put_in( item( itype_id( "water_clean" ), calendar::turn, 4 ),
                         pocket_type::CONTAINER ).success() );
    you.set_wielded_item( jug );
    auto held = you.get_wielded_item();
    item_location water( held, &held->only_item() );
    auto pot = here.add_item_or_charges_ret_loc( origin, item( itype_id( "pot" ) ) );
    auto bottle = here.add_item_or_charges_ret_loc( origin + tripoint_rel_ms::east,
                  item( itype_id( "bottle_plastic" ) ) );
    here.build_map_cache( 0, true );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, minutes );
    const heater source{ pot, false, 1, 0, {}, false };
    const auto cost = heating_requirements_for_weight( 0_gram, water->weight( false, false ) / 4,
                      water->volume( false, true, 1 ) );
    REQUIRE( heat_activity_actor::start_realtime_batch( you, { { water, 1 } }, cost, source,
             pot, { bottle } ) );
    authority.step( 50ms, {} );
    REQUIRE( you.activity );
    SECTION( "resume without prompting for a destination" ) {
        std::ostringstream saved;
        JsonOut out( saved );
        you.activity.serialize( out );
        player_activity restored;
        restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
        you.activity = restored;
        for( int i = 0; i < 100 && you.activity; ++i ) {
            authority.step( 50ms, {} );
        }
        REQUIRE_FALSE( you.activity );
        REQUIRE( water );
        CHECK( water->charges == 3 );
        CHECK_FALSE( water->has_flag( flag_HOT ) );
        REQUIRE_FALSE( bottle->container_type_pockets_empty() );
        CHECK( bottle->only_item().charges == 1 );
        CHECK( bottle->only_item().has_flag( flag_HOT ) );
    }
    SECTION( "destination removed before settlement" ) {
        bottle.remove_item();
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        REQUIRE( water );
        CHECK( water->charges == 4 );
    }
    SECTION( "heat source extinguished" ) {
        here.ter_set( fire, ter_str_id( "t_grass" ) );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( water->charges == 4 );
        CHECK( bottle->container_type_pockets_empty() );
    }
}

TEST_CASE( "realtime_heating_keeps_the_original_food_location", "[realtime_native][realtime_single_work]" )
{
    using namespace realtime;
    const int minutes = GENERATE( 30, 50, 90 );
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    you.setpos( here, origin );
    const auto site = origin + tripoint_rel_ms::east;
    const auto fire = origin + tripoint_rel_ms::west;
    here.ter_set( fire, ter_str_id( "t_lava" ) );
    auto food = here.add_item_or_charges_ret_loc( site, item( itype_id( "apple" ) ) );
    here.build_map_cache( 0, true );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, minutes );
    REQUIRE( heat_activity_actor::start_realtime_single( you, food, to_moves<int>( 4_seconds ), true ) );
    REQUIRE( authority.estimated_activity_time() == 150ms );
    authority.step( 50ms, {} );
    REQUIRE( you.activity );
    CHECK_FALSE( food->has_flag( flag_HOT ) );
    SECTION( "the actor survives serialization and heats the ground item" ) {
        std::ostringstream saved;
        JsonOut out( saved );
        you.activity.serialize( out );
        player_activity restored;
        restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
        REQUIRE( restored.id() == activity_id( "ACT_HEATING" ) );
        you.activity = restored;
        authority.step( 50ms, {} );
        REQUIRE( you.activity );
        authority.step( 50ms, {} );
        REQUIRE( food );
        CHECK( food->has_flag( flag_HOT ) );
        CHECK( food.pos_abs() == here.get_abs( site ) );
    }
    SECTION( "extinguished source" ) {
        here.ter_set( fire, ter_str_id( "t_grass" ) );
        authority.step( 50ms, {} );
        CHECK_FALSE( food->has_flag( flag_HOT ) );
    }
    SECTION( "replacement food at the same position" ) {
        food.remove_item();
        auto replacement = here.add_item_or_charges_ret_loc( site, item( itype_id( "apple" ) ) );
        authority.step( 50ms, {} );
        REQUIRE( replacement );
        CHECK_FALSE( replacement->has_flag( flag_HOT ) );
    }
    CHECK_FALSE( you.activity );
}

TEST_CASE( "realtime_washing_rechecks_the_whole_batch", "[realtime_native][realtime_single_work]" )
{
    using namespace realtime;
    const int minutes = GENERATE( 30, 50, 90 );
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    REQUIRE( you.wear_item( item( itype_id( "backpack" ) ), false ) );
    item jug( itype_id( "jug_plastic" ) );
    REQUIRE( jug.put_in( item( itype_id( "water_clean" ), calendar::turn, 12 ),
                         pocket_type::CONTAINER ).success() );
    you.set_wielded_item( jug );
    item_location held = you.get_wielded_item();
    item_location water( held, &held->only_item() );
    item_location soap = you.i_add( item( itype_id( "soap" ), calendar::turn, 2 ) );
    item_location other = you.i_add( item( itype_id( "detergent" ), calendar::turn, 3 ) );
    item shirt( itype_id( "tshirt" ) );
    shirt.set_flag( flag_FILTHY );
    item_location first = you.i_add( shirt );
    item_location second = you.i_add( shirt );
    REQUIRE( first );
    REQUIRE( second );
    REQUIRE( soap );
    REQUIRE( other );
    here.build_map_cache( 0, true );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, minutes );
    authority.set_room_work_clock( true );
    auto req = washing_requirements_for_volume( first->volume() + second->volume() );
    player_activity job( wash_activity_actor( { { first, 1 }, { second, 1 } }, req ) );
    job.str_values = { "water_clean", "soap" };
    you.assign_activity( job );
    REQUIRE( you.activity.targets.size() == 2 );
    const auto eta = authority.estimated_activity_time();
    REQUIRE( eta );
    CHECK( game_menus::inv::work_duration( you, job.id(), req.time ) ==
           time_duration::from_seconds( std::chrono::ceil<std::chrono::seconds>( *eta ).count() ) );
    authority.step( 50ms, {} );
    REQUIRE( you.activity );
    CHECK( first->is_filthy() );
    CHECK( water->charges == 12 );
    SECTION( "one missing target leaves the remaining shirt dirty" ) {
        second.remove_item();
        authority.step( 50ms, {} );
        CHECK( first->is_filthy() );
        CHECK( water->charges == 12 );
        CHECK( soap->charges == 2 );
    }
    SECTION( "a missing selected supply does not substitute detergent" ) {
        // Remove the selected soap on the last tick, after the normal work delay.
        for( auto t = 100ms; t < *eta; t += 50ms ) {
            authority.step( 50ms, {} );
        }
        REQUIRE( you.activity );
        REQUIRE( authority.estimated_activity_time() == 50ms );
        REQUIRE( soap );
        soap.remove_item();
        authority.step( 50ms, {} );
        CHECK( first->is_filthy() );
        CHECK( second->is_filthy() );
        CHECK( water->charges == 12 );
    }
    SECTION( "completion consumes only the chosen supplies" ) {
        for( auto t = 50ms; t < *eta && you.activity; t += 50ms ) {
            authority.step( 50ms, {} );
        }
        CHECK_FALSE( first->is_filthy() );
        CHECK_FALSE( second->is_filthy() );
        CHECK( water->charges == 12 - req.water );
        CHECK( soap->charges == 2 - req.cleanser );
    }
    CHECK_FALSE( you.activity );
    CHECK( other->charges == 3 );
}

TEST_CASE( "realtime_scanning_commits_only_completed_books", "[realtime_native][realtime_single_work]" )
{
    using namespace realtime;
    const int minutes = GENERATE( 30, 50, 90 );
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    REQUIRE( you.wear_item( item( itype_id( "backpack" ) ), false ) );
    item reader( itype_id( "eink_tablet_pc" ) );
    reader.ammo_set( itype_id( "battery" ), 50 );
    reader.set_browsed( true );
    you.set_wielded_item( reader );
    item_location device = you.get_wielded_item();
    item_location next = you.i_add( item( itype_id( "manual_electronics" ) ) );
    item_location first = you.i_add( item( itype_id( "test_textbook_fabrication" ) ) );
    REQUIRE( first );
    REQUIRE( next );
    REQUIRE( first->is_ecopiable() );
    REQUIRE( next->is_ecopiable() );
    here.build_map_cache( 0, true );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, minutes );
    authority.set_room_work_clock( true );
    you.assign_activity( ebooksave_activity_actor( { next, first }, device ) );
    REQUIRE( you.activity );
    const int total = you.activity.moves_total;
    const auto eta = authority.estimated_activity_time();
    REQUIRE( eta );
    CHECK( game_menus::inv::work_duration( you, you.activity.id(), total ) ==
           time_duration::from_seconds( std::chrono::ceil<std::chrono::seconds>( *eta ).count() ) );
    const int charge = to_moves<int>( 600_seconds );
    you.activity.moves_left = total - charge + 2000;
    authority.step( 50ms, {} );
    REQUIRE( you.activity );
    CHECK( device->ammo_remaining() == 50 );
    you.activity.moves_left = total - charge + 1;
    authority.step( 50ms, {} );
    REQUIRE( you.activity );
    REQUIRE( device->ammo_remaining() == 49 );
    CHECK( device->efiles().empty() );
    SECTION( "save during a book and interrupt after it" ) {
        std::ostringstream saved;
        JsonOut out( saved );
        you.activity.serialize( out );
        player_activity restored;
        restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
        you.activity = restored;
        authority.step( 50ms, {} );
        REQUIRE( device->ammo_remaining() == 49 );
        you.activity.moves_left = total - to_moves<int>( ebooksave_activity_actor::required_time( { first } ) ) + 1;
        authority.step( 50ms, {} );
        REQUIRE( you.activity );
        REQUIRE( device->efiles().size() == 1 );
        CHECK( device->efiles().front()->typeId() == first->typeId() );
        CHECK( device->efiles().front()->realtime_item_id != first->realtime_item_id );
        CHECK( device->ammo_remaining() == 42 );
        next.remove_item();
        authority.step( 50ms, {} );
        CHECK( device->efiles().size() == 1 );
        CHECK( first );
    }
    SECTION( "current book disappears" ) {
        first.remove_item();
        authority.step( 50ms, {} );
        CHECK( device->efiles().empty() );
        CHECK( device->ammo_remaining() == 49 );
    }
    SECTION( "device removed" ) {
        device.remove_item();
        authority.step( 50ms, {} );
        CHECK( first );
        CHECK( next );
    }
    CHECK_FALSE( you.activity );
}

TEST_CASE( "realtime_site_work_uses_world_coordinates", "[realtime_native][realtime_single_work]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    const auto east = origin + tripoint_rel_ms::east;
    const auto west = origin + tripoint_rel_ms::west;
    you.setpos( here, origin );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    player_activity gate( open_gate_activity_actor( 500, east ) );
    gate.start_or_resume( you, false );
    here.ter_set( west, here.ter( east ) );
    gate.placement = here.get_abs( west );
    CHECK_FALSE( gate.can_resume_with( player_activity( open_gate_activity_actor( 500, east ) ), you ) );
    CHECK( gate.can_resume_with( player_activity( open_gate_activity_actor( 500, west ) ), you ) );
    const furn_str_id locked( "f_safe_l" );
    here.furn_set( east, locked );
    here.furn_set( west, locked );
    you.set_wielded_item( item( itype_id( "stethoscope" ) ) );
    you.assign_activity( safecracking_activity_actor( east ) );
    REQUIRE( you.activity.moves_total ==
             to_moves<int>( safecracking_activity_actor::safecracking_time( you ) ) );
    authority.step( 50ms, {} );
    REQUIRE( you.activity );
    REQUIRE( you.activity.moves_left < you.activity.moves_total );
    SECTION( "saved world target differs from the original local tile" ) {
        you.activity.placement = here.get_abs( west );
        CHECK_FALSE( you.activity.can_resume_with( player_activity( safecracking_activity_actor( east ) ),
                     you ) );
        CHECK( you.activity.can_resume_with( player_activity( safecracking_activity_actor( west ) ), you ) );
        you.activity.moves_left = 1;
        authority.step( 50ms, {} );
        CHECK( here.furn( west ) == furn_str_id( "f_safe_c" ).id() );
        CHECK( here.furn( east ) == locked.id() );
    }
    SECTION( "unrelated furniture survives" ) {
        here.furn_set( east, furn_str_id( "f_chair" ) );
        CHECK_FALSE( you.activity.can_resume_with( player_activity( safecracking_activity_actor( east ) ),
                     you ) );
        authority.step( 50ms, {} );
        CHECK( here.furn( east ) == furn_str_id( "f_chair" ).id() );
    }
    SECTION( "hearing becomes unavailable" ) {
        you.add_effect( efftype_id( "earphones" ), 10_minutes );
        authority.step( 50ms, {} );
        CHECK( here.furn( east ) == locked.id() );
    }
    CHECK_FALSE( you.activity );
}

TEST_CASE( "realtime_binder_rechecks_supplies_before_writing", "[realtime_native][realtime_single_work]" )
{
    using namespace realtime;
    const int minutes = GENERATE( 30, 50, 90 );
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    you.setpos( here, origin );
    REQUIRE( you.wear_item( item( itype_id( "backpack" ) ), false ) );
    const itype_id binder( "book_binder" );
    const itype_id paper( "paper" );
    const itype_id pencil( "pencil" );
    const recipe_id recipe( "water_clean" );
    item reference( binder );
    reference.set_saved_recipes( { recipe } );
    auto source = here.add_item_or_charges_ret_loc( origin, reference );
    REQUIRE( source );
    item pen( pencil );
    pen.ammo_set( itype_id( "graphite" ), 2 );
    item_location writing = you.i_add( pen );
    item_location blank = you.i_add( item( paper, calendar::turn, 2 ) );
    REQUIRE( blank );
    REQUIRE( writing );
    you.set_wielded_item( item( binder ) );
    item_location target = you.get_wielded_item();
    here.build_map_cache( 0, true );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, minutes );
    you.assign_activity( bookbinder_copy_activity_actor( target, recipe, { { pencil, 1 } } ) );
    REQUIRE( you.activity.moves_left == to_moves<int>( 10_minutes ) );
    REQUIRE( authority.estimated_activity_time() );
    authority.step( 50ms, {} );
    REQUIRE( you.activity );
    REQUIRE( writing->ammo_remaining() == 2 );
    REQUIRE( blank->charges == 2 );
    SECTION( "save with the selected tool and complete exactly once" ) {
        std::ostringstream saved;
        JsonOut out( saved );
        you.activity.serialize( out );
        player_activity restored;
        restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
        you.activity = restored;
        you.activity.moves_left = 1;
        authority.step( 50ms, {} );
        authority.step( 50ms, {} );
        CHECK( target->get_saved_recipes().count( recipe ) == 1 );
        CHECK( target->ammo_remaining() == 1 );
        CHECK( writing->ammo_remaining() == 1 );
        CHECK( blank->charges == 1 );
    }
    SECTION( "lost source" ) {
        source.remove_item();
        you.activity.moves_left = 1;
        authority.step( 50ms, {} );
        CHECK( target->get_saved_recipes().empty() );
        CHECK( writing->ammo_remaining() == 2 );
        CHECK( blank->charges == 2 );
    }
    SECTION( "empty pencil" ) {
        writing->ammo_unset();
        you.activity.moves_left = 1;
        authority.step( 50ms, {} );
        CHECK( target->get_saved_recipes().empty() );
        CHECK( blank->charges == 2 );
    }
    SECTION( "lost paper" ) {
        blank.remove_item();
        you.activity.moves_left = 1;
        authority.step( 50ms, {} );
        CHECK( target->get_saved_recipes().empty() );
        CHECK( writing->ammo_remaining() == 2 );
    }
    SECTION( "lost binder" ) {
        target.remove_item();
        authority.step( 50ms, {} );
        CHECK( writing->ammo_remaining() == 2 );
        CHECK( blank->charges == 2 );
    }
    CHECK_FALSE( you.activity );
}

TEST_CASE( "realtime_charger_requires_a_full_work_interval", "[realtime_native][realtime_single_work]" )
{
    using namespace realtime;
    const int minutes = GENERATE( 30, 50, 90 );
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    you.set_wielded_item( item( itype_id( "hand_crank_charger" ) ) );
    item_location charger = you.get_wielded_item();
    item cell( itype_id( "light_cell_rechargeable" ) );
    cell.ammo_set( itype_id( "battery" ), 9 );
    REQUIRE( charger->put_in( cell, pocket_type::MAGAZINE_WELL ).success() );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, minutes );
    REQUIRE( iuse::hand_crank( &you, charger.get_item(), you.pos_bub( here ) ).has_value() );
    REQUIRE( you.activity.targets.size() == 2 );
    CHECK( authority.estimated_activity_time() == 5s );
    for( int i = 0; i < 99; ++i ) {
        authority.step( 50ms, {} );
    }
    REQUIRE( you.activity );
    REQUIRE( charger->ammo_remaining() == 9 );
    SECTION( "completed interval survives serialization" ) {
        std::ostringstream saved;
        JsonOut out( saved );
        you.activity.serialize( out );
        player_activity restored;
        restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
        you.activity = restored;
        authority.step( 50ms, {} );
        CHECK( charger->ammo_remaining() == 10 );
    }
    SECTION( "replacement cell cannot inherit progress" ) {
        item_location previous = you.activity.targets.back();
        previous.remove_item();
        REQUIRE( charger->put_in( cell, pocket_type::MAGAZINE_WELL ).success() );
        authority.step( 50ms, {} );
        CHECK( charger->ammo_remaining() == 9 );
    }
    CHECK_FALSE( you.activity );
}

TEST_CASE( "realtime_foraging_and_mining_recheck_the_site", "[realtime_native][realtime_single_work]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    const auto site = origin + tripoint_rel_ms::east;
    you.setpos( here, origin );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    SECTION( "only the original shrub can produce a harvest" ) {
        const ter_str_id bush( "t_underbrush" );
        here.ter_set( site, bush );
        iexamine::shrub_wildveggies( you, site );
        REQUIRE( you.activity.id() == activity_id( "ACT_FORAGE" ) );
        REQUIRE( authority.estimated_activity_time() );
        SECTION( "finish" ) {
            for( int i = 0; i < 150 && you.activity; ++i ) {
                authority.step( 50ms, {} );
            }
            CHECK( here.ter( site ) != bush.id() );
        }
        SECTION( "replacement" ) {
            here.ter_set( site, ter_str_id( "t_grass" ) );
            authority.step( 50ms, {} );
            CHECK( here.ter( site ) == ter_str_id( "t_grass" ).id() );
        }
    }
    SECTION( "mining spends work seconds and rejects a replacement wall" ) {
        here.ter_set( site, ter_str_id( "t_rock" ) );
        you.set_wielded_item( item( itype_id( "pickaxe" ) ) );
        REQUIRE( iuse::pickaxe( &you, you.get_wielded_item().get_item(), site ).has_value() );
        const int initial = you.activity.moves_left;
        authority.step( 50ms, {} );
        REQUIRE( you.activity );
        CHECK( you.activity.moves_left < initial );
        CHECK( you.activity.get_value( 0 ) == 1 );
        here.ter_set( site, ter_str_id( "t_wall" ) );
        authority.step( 50ms, {} );
        CHECK( here.ter( site ) == ter_str_id( "t_wall" ).id() );
    }
    CHECK_FALSE( you.activity );
}

TEST_CASE( "realtime_faucet_draws_from_the_original_tank_only_on_completion",
           "[realtime_native][realtime_vehicle][food]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    you.setpos( here, origin );
    vehicle *car = here.add_vehicle( vproto_id( "none" ), origin + tripoint_rel_ms::east,
                                     0_degrees, 0, 0, false );
    REQUIRE( car );
    on_out_of_scope cleanup( [] { clear_vehicles(); } );
    const point_rel_ms mount( 0, 0 );
    REQUIRE( car->install_part( here, mount, vpart_id( "frame" ) ) >= 0 );
    const int faucet = car->install_part( here, mount, vpart_id( "water_faucet" ) );
    REQUIRE( faucet >= 0 );
    for( int i = 1; i <= 2; ++i ) {
        REQUIRE( car->install_part( here, point_rel_ms( i, 0 ), vpart_id( "frame" ) ) >= 0 );
    }
    const int tank = car->install_part( here, point_rel_ms( 2, 0 ), vpart_id( "tank_test" ) );
    REQUIRE( tank >= 0 );
    const itype_id water( "water_clean" );
    REQUIRE( car->part( tank ).ammo_set( water, 8 ) == 8 );
    car->is_locked = false;
    car->refresh();
    here.rebuild_vehicle_level_caches();
    here.build_map_cache( 0, true );
    you.set_thirst( 100 );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    REQUIRE( square_dist( you.pos_abs(), car->abs_part_pos( faucet ) ) == 1 );
    REQUIRE( square_dist( you.pos_abs(), car->abs_part_pos( tank ) ) > 1 );
    const auto finish = [&] {
        for( int i = 0; you.activity && i < 200; ++i ) {
            authority.step( 50ms, {} );
        }
        CHECK_FALSE( you.activity );
    };
    const auto restore = [&] {
        authority.prepare_save();
        REQUIRE( car->part( tank ).get_base().only_item().realtime_item_id != 0 );
        std::ostringstream saved;
        JsonOut out( saved );
        you.activity.serialize( out );
        player_activity loaded;
        loaded.deserialize( json_loader::from_string( saved.str() ).get_object() );
        you.activity = std::move( loaded );
    };
    SECTION( "direct drink from the live vehicle menu" ) {
        modal_input_state state;
        state.idle = [] { return true; };
        auto previous = exchange_modal_input( std::move( state ) );
        on_out_of_scope restore_input( [&] { exchange_modal_input( std::move( previous ) ); } );
        veh_menu menu( *car, "test" );
        car->build_interact_menu( menu, &here, car->bub_part_pos( here, faucet ), false );
        const auto entries = menu.get_items();
        const auto drink = std::find_if( entries.begin(), entries.end(), []( const auto &entry ) {
            return entry._hotkey_action == "FAUCET_DRINK";
        } );
        REQUIRE( drink != entries.end() );
        REQUIRE( drink->_enabled );
        drink->_on_submit();
        REQUIRE( consume_activity_actor::is_realtime_consumption( you.activity, you ) );
        CHECK_FALSE( you.activity.can_resume() );
        CHECK( authority.estimated_activity_time() );
        CHECK( car->part( tank ).ammo_remaining() == 8 );
        finish();
        CHECK( car->part( tank ).ammo_remaining() == 7 );
    }
    SECTION( "the siphon menu sample is never debited" ) {
        item sample( car->part( tank ).get_base().only_item() );
        liquid_dest_opt dest;
        dest.dest_opt = LD_CONSUME;
        REQUIRE( liquid_handler::perform_liquid_transfer( sample, nullptr, car, tank, nullptr, dest, true ) );
        CHECK( sample.charges == 8 );
        CHECK( car->part( tank ).ammo_remaining() == 8 );
        REQUIRE( you.activity );
        finish();
        CHECK( car->part( tank ).ammo_remaining() == 7 );
    }
    SECTION( "save the last serving before swallowing" ) {
        REQUIRE( car->part( tank ).ammo_set( water, 1 ) == 1 );
        REQUIRE( liquid_handler::start_tank_drink( you, here, *car, tank, faucet ) );
        restore();
        REQUIRE( car->part( tank ).ammo_remaining() == 1 );
        finish();
        CHECK( car->part( tank ).get_base().empty() );
    }
    SECTION( "abandoned drinks do not cost a serving" ) {
        REQUIRE( liquid_handler::start_tank_drink( you, here, *car, tank, faucet ) );
        SECTION( "cancel" ) {
            you.cancel_activity();
        }
        SECTION( "lost access to the faucet while adjacent to the tank" ) {
            you.setpos( here, car->bub_part_pos( here, tank ) + tripoint_rel_ms::north );
        }
        SECTION( "same amount of replacement water after saving" ) {
            restore();
            REQUIRE( car->part( tank ).ammo_set( water, 8 ) == 8 );
        }
        SECTION( "the faucet was replaced" ) {
            car->part( faucet ).realtime_part_id = ++car->realtime_last_part;
        }
        SECTION( "vehicle slipped within its tile" ) {
            car->realtime_pose = ground_vehicle_pose( *car );
            car->realtime_pose->x += 0.125;
        }
        finish();
        CHECK( car->part( tank ).ammo_remaining() == 8 );
    }
    SECTION( "a measured pour stops at the last completed batch" ) {
        you.set_wielded_item( item( itype_id( "jug_plastic" ) ) );
        liquid_dest_opt dest;
        dest.dest_opt = LD_ITEM;
        dest.item_loc = you.get_wielded_item();
        player_activity draft;
        REQUIRE( prepare_tank_transfer( draft, you, here, *car, tank, dest, -1, faucet ) == 8 );
        REQUIRE( start_tank_transfer( you, here, draft, 6 ) );
        for( int i = 0; i < 5 && car->part( tank ).ammo_remaining() == 8; ++i ) {
            authority.step( 50ms, {} );
        }
        REQUIRE( car->part( tank ).ammo_remaining() == 6 );
        REQUIRE( you.activity );
        restore();
        SECTION( "lost access" ) {
            you.setpos( here, car->bub_part_pos( here, tank ) + tripoint_rel_ms::north );
        }
        SECTION( "same contents were replaced" ) {
            REQUIRE( car->part( tank ).ammo_set( water, 6 ) == 6 );
        }
        SECTION( "finish after loading" ) {
            finish();
            CHECK( car->part( tank ).ammo_remaining() == 2 );
            CHECK( dest.item_loc->total_contained_volume() == 1500_ml );
            return;
        }
        finish();
        CHECK( car->part( tank ).ammo_remaining() == 6 );
        CHECK( dest.item_loc->total_contained_volume() == 500_ml );
    }
}

TEST_CASE( "realtime_liquid_rechecks_vehicle_tank_identity", "[realtime_native][realtime_single_work]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    you.setpos( here, origin );
    vehicle *car = here.add_vehicle( vproto_id( "none" ), origin + tripoint_rel_ms::east,
                                     0_degrees, 0, 0, false );
    REQUIRE( car );
    on_out_of_scope cleanup( [] { clear_vehicles(); } );
    const point_rel_ms mount( 0, 0 );
    REQUIRE( car->install_part( here, mount, vpart_id( "frame" ) ) >= 0 );
    const int tank = car->install_part( here, mount, vpart_id( "tank_test" ) );
    REQUIRE( tank >= 0 );
    const itype_id water( "water_clean" );
    REQUIRE( car->part( tank ).ammo_set( water, 8 ) == 8 );
    here.rebuild_vehicle_level_caches();
    here.build_map_cache( 0, true );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    you.set_wielded_item( item( itype_id( "jug_plastic" ) ) );
    liquid_dest_opt dest;
    dest.dest_opt = LD_ITEM;
    dest.item_loc = you.get_wielded_item();
    item sample( water, calendar::turn, 8 );
    SECTION( "a measured transfer begins only after confirming an amount" ) {
        player_activity draft;
        const int limit = prepare_tank_transfer( draft, you, here, *car, tank, dest );
        REQUIRE( limit == 8 );
        CHECK_FALSE( you.activity );
        CHECK_FALSE( start_tank_transfer( you, here, draft, 0 ) );
        CHECK_FALSE( start_tank_transfer( you, here, draft, limit + 1 ) );
        CHECK( car->part( tank ).ammo_remaining() == 8 );
        CHECK( dest.item_loc->total_contained_volume() == 0_ml );
        SECTION( "fractional speed while the amount box is open" ) {
            car->realtime_pose = ground_vehicle_pose( *car );
            car->realtime_pose->speed = 0.125;
            CHECK_FALSE( start_tank_transfer( you, here, draft, 3 ) );
            CHECK_FALSE( you.activity );
            return;
        }
        SECTION( "the selected tank lost liquid before confirmation" ) {
            REQUIRE( car->drain( here, tank, 6 ) == 6 );
            CHECK_FALSE( start_tank_transfer( you, here, draft, 3 ) );
            CHECK_FALSE( you.activity );
            return;
        }
        REQUIRE( start_tank_transfer( you, here, draft, 3 ) );
        CHECK( you.activity.moves_total == 200 );
        authority.step( 50ms, {} );
        REQUIRE( you.activity );
        CHECK( you.activity.index == 1 );
        CHECK( car->part( tank ).ammo_remaining() == 6 );
        CHECK( dest.item_loc->total_contained_volume() == 500_ml );
        SECTION( "save and restore only the last charge" ) {
            std::ostringstream saved;
            JsonOut out( saved );
            you.activity.serialize( out );
            player_activity restored;
            restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
            you.activity = std::move( restored );
            authority.step( 50ms, {} );
            CHECK_FALSE( you.activity );
            CHECK( car->part( tank ).ammo_remaining() == 5 );
            CHECK( dest.item_loc->total_contained_volume() == 750_ml );
            return;
        }
        SECTION( "vehicle moved within the same tile" ) {
            car->realtime_pose = ground_vehicle_pose( *car );
            car->realtime_pose->x += 0.125;
        }
        SECTION( "replacement tank in the same slot" ) {
            car->part( tank ).realtime_part_id = ++car->realtime_last_part;
        }
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( car->part( tank ).ammo_remaining() == 6 );
        CHECK( dest.item_loc->total_contained_volume() == 500_ml );
        return;
    }
    SECTION( "one tank cannot be both endpoints" ) {
        player_activity draft;
        dest.dest_opt = LD_VEH;
        dest.veh = car;
        CHECK( prepare_tank_transfer( draft, you, here, *car, tank, dest, tank ) == 0 );
        CHECK_FALSE( draft );
        CHECK_FALSE( you.activity );
        return;
    }
    REQUIRE( liquid_handler::perform_liquid_transfer( sample, nullptr, car, tank, nullptr, dest, true ) );
    authority.step( 50ms, {} );
    REQUIRE( you.activity );
    REQUIRE( car->part( tank ).ammo_remaining() == 6 );
    REQUIRE( car->part( tank ).realtime_part_id != 0 );
    SECTION( "same slot with another tank" ) {
        car->part( tank ).realtime_part_id = ++car->realtime_last_part;
        authority.step( 50ms, {} );
        CHECK( car->part( tank ).ammo_remaining() == 6 );
        CHECK( dest.item_loc->total_contained_volume() == 500_ml );
    }
    SECTION( "a second consumer leaves only a single charge" ) {
        REQUIRE( car->drain( here, tank, 5 ) == 5 );
        authority.step( 50ms, {} );
        CHECK( car->part( tank ).ammo_remaining() == 0 );
        CHECK( dest.item_loc->total_contained_volume() == 750_ml );
    }
    CHECK_FALSE( you.activity );
}

TEST_CASE( "realtime_open_seal_targets_only_the_selected_pocket",
           "[realtime_native][realtime_single_work]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    you.setpos( here, origin );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    here.build_map_cache( 0, true );
    item can( itype_id( "test_watertight_open_sealed_multipocket_container_2x250ml" ) );
    const item water( itype_id( "water_clean" ), calendar::turn, 1 );
    const auto initial = can.get_all_contained_pockets();
    REQUIRE( initial.size() == 2 );
    for( auto *pocket : initial ) {
        REQUIRE( pocket->insert_item( water ).success() );
        REQUIRE( pocket->seal() );
    }
    SECTION( "a spillable pocket must be in hand or on the ground" ) {
        REQUIRE( you.wear_item( item( itype_id( "backpack" ) ), false ) );
        auto carried = you.i_add( can );
        REQUIRE( carried );
        REQUIRE( carried.has_parent() );
        const auto unavailable = plan_open_seals( you, carried );
        CHECK( unavailable.options.empty() );
        CHECK( unavailable.needs_upright );
        CHECK( carried->any_pockets_sealed() );
        you.set_wielded_item( can );
        const auto held = you.get_wielded_item();
        const auto choices = plan_open_seals( you, held );
        REQUIRE( choices.options.size() == 2 );
        CHECK_FALSE( choices.needs_upright );
        REQUIRE( open_container_seal( you, choices.options[0] ) );
        CHECK( held->get_all_contained_pockets()[1]->sealed() );
        CHECK( held->total_contained_volume() == 500_ml );
        CHECK( carried->any_pockets_sealed() );
        return;
    }

    auto ground = here.add_item_or_charges_ret_loc( origin + tripoint_rel_ms::east, can );
    REQUIRE( ground );
    const auto pockets = ground->get_all_contained_pockets();
    const auto choices = plan_open_seals( you, ground );
    REQUIRE( choices.options.size() == 2 );
    REQUIRE( choices.pocket_count == 2 );
    const auto &second = choices.options[1];
    CHECK( second.number == 2 );
    CHECK_FALSE( pour_source( ground ) );
    SECTION( "a replacement of the same type and quantity invalidates the old choice" ) {
        pockets[1]->unseal();
        pockets[1]->clear_items();
        REQUIRE( pockets[1]->insert_item( water ).success() );
        REQUIRE( pockets[1]->seal() );
        CHECK_FALSE( open_container_seal( you, second ) );
        CHECK( pockets[1]->sealed() );
        CHECK( open_container_seal( you, choices.options[0] ) );
        CHECK( pockets[1]->sealed() );
    }
    SECTION( "protecting one seal leaves the other available" ) {
        pockets[1]->settings.set_unloadable( false );
        CHECK_FALSE( open_container_seal( you, second ) );
        const auto remaining = plan_open_seals( you, ground );
        REQUIRE( remaining.options.size() == 1 );
        CHECK( remaining.options.front().number == 1 );
        CHECK( open_container_seal( you, remaining.options.front() ) );
        CHECK( pockets[1]->sealed() );
    }
    SECTION( "opening both requires an explicit source row" ) {
        REQUIRE( open_container_seal( you, second ) );
        REQUIRE( open_container_seal( you, choices.options[0] ) );
        CHECK_FALSE( pour_source( ground ) );
        CHECK( ground->total_contained_volume() == 500_ml );
    }
    SECTION( "a closed sibling is left untouched while pouring" ) {
        REQUIRE( open_container_seal( you, second ) );
        CHECK_FALSE( open_container_seal( you, second ) );
        REQUIRE( pockets[0]->sealed() );
        REQUIRE_FALSE( pockets[1]->sealed() );
        auto source = pour_source( ground );
        REQUIRE( source );
        CHECK( source.get_item() == &pockets[1]->front() );
        you.set_wielded_item( item( itype_id( "jug_plastic" ) ) );
        auto dest = you.get_wielded_item();
        const auto pour = plan_liquid_pour( you, source, dest );
        REQUIRE( pour );
        REQUIRE( start_liquid_pour( you, *pour ) );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( pockets[0]->sealed() );
        CHECK( pockets[1]->empty() );
        CHECK( ground->total_contained_volume() == 250_ml );
        CHECK( dest->total_contained_volume() == 250_ml );
    }
}

TEST_CASE( "realtime_inventory_can_pour_into_the_selected_vehicle_tank",
           "[realtime_native][realtime_single_work][vehicle]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    you.setpos( here, origin );
    vehicle *car = here.add_vehicle( vproto_id( "none" ), origin + tripoint_rel_ms::east,
                                     0_degrees, 0, 0, false );
    REQUIRE( car );
    on_out_of_scope cleanup( [] { clear_vehicles(); } );
    const auto install = [&]( const point_rel_ms &mount ) {
        REQUIRE( car->install_part( here, mount, vpart_id( "frame" ) ) >= 0 );
        const int index = car->install_part( here, mount, vpart_id( "tank_test" ) );
        REQUIRE( index >= 0 );
        return index;
    };
    const int tank = install( point_rel_ms::zero );
    const int far_tank = install( point_rel_ms( 1, 0 ) );
    here.rebuild_vehicle_level_caches();
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    here.build_map_cache( 0, true );
    // Cider has no ammo type. Both drinks must support partial refills.
    const itype_id drink( GENERATE( "water_clean", "apple_cider" ) );
    CAPTURE( drink.str() );
    item jug( itype_id( "jug_plastic" ) );
    REQUIRE( jug.put_in( item( drink, calendar::turn, 8 ), pocket_type::CONTAINER ).success() );
    you.set_wielded_item( jug );
    auto source = pour_source( you.get_wielded_item() );
    REQUIRE( source );
    source->realtime_item_id = 9101;
    auto options = nearby_tank_pours( you, here, source );
    REQUIRE( options.size() == 1 );
    auto &request = options.front();
    CHECK( request.fixed_tank );
    CHECK( request.destination == car->part_base( tank ) );
    CHECK( request.amount == 8 );
    CHECK_FALSE( plan_liquid_pour( you, source, car->part_base( far_tank ) ) );
    request.requested = 3;
    SECTION( "locked since opening the popup" ) {
        car->is_locked = true;
        CHECK( nearby_tank_pours( you, here, source ).empty() );
        CHECK_FALSE( start_liquid_pour( you, request ) );
        CHECK( source->charges == 8 );
        return;
    }
    SECTION( "incompatible contents appeared before submitting" ) {
        REQUIRE( car->part( tank ).ammo_set( itype_id( "water" ), 1 ) == 1 );
        CHECK( nearby_tank_pours( you, here, source ).empty() );
        CHECK_FALSE( start_liquid_pour( you, request ) );
        CHECK( source->charges == 8 );
        return;
    }
    SECTION( "the zero default stops when full and leaves the rest in the jug" ) {
        const int capacity = car->part( tank ).item_capacity( drink );
        REQUIRE( capacity > 3 );
        REQUIRE( car->part( tank ).ammo_set( drink, capacity - 3 ) == capacity - 3 );
        const auto limited = nearby_tank_pours( you, here, source );
        REQUIRE( limited.size() == 1 );
        CHECK( limited.front().amount == 3 );
        REQUIRE( start_liquid_pour( you, limited.front() ) );
        authority.step( 50ms, {} );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( source->charges == 5 );
        CHECK( car->part( tank ).ammo_remaining() == capacity );
        CHECK( nearby_tank_pours( you, here, source ).empty() );
        return;
    }
    REQUIRE( start_liquid_pour( you, request ) );
    CHECK( you.activity.moves_total == 200 );
    authority.step( 50ms, {} );
    REQUIRE( you.activity );
    REQUIRE( car->part( tank ).ammo_remaining() == 2 );
    CHECK( source->charges == 6 );
    CHECK( car->part( tank ).get_base().only_item().realtime_item_id != source->realtime_item_id );
    SECTION( "resume only the final unit in the same tank" ) {
        std::ostringstream saved;
        JsonOut out( saved );
        you.activity.serialize( out );
        player_activity restored;
        restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
        you.activity = std::move( restored );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( source->charges == 5 );
        CHECK( car->part( tank ).ammo_remaining() == 3 );
        CHECK( car->part( far_tank ).ammo_remaining() == 0 );
        return;
    }
    SECTION( "vehicle shifted without changing tiles" ) {
        car->realtime_pose = ground_vehicle_pose( *car );
        car->realtime_pose->y += 0.125;
    }
    SECTION( "part slot was reused" ) {
        car->part( tank ).realtime_part_id = ++car->realtime_last_part;
    }
    SECTION( "player walked out of reach" ) {
        you.setpos( here, origin + tripoint_rel_ms::west );
    }
    authority.step( 50ms, {} );
    CHECK_FALSE( you.activity );
    CHECK( source->charges == 6 );
    CHECK( car->part( tank ).ammo_remaining() == 2 );
    CHECK( car->part( far_tank ).ammo_remaining() == 0 );
}

TEST_CASE( "realtime_pour_to_ground_or_keg_commits_only_the_selected_amount",
           "[realtime_native][realtime_single_work]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    const auto tile = origin + tripoint_rel_ms::east;
    const auto target = here.get_abs( tile );
    const bool keg = GENERATE( false, true );
    if( keg ) {
        here.furn_set( tile, furn_str_id( "f_wood_keg" ) );
    }
    you.setpos( here, origin );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    here.build_map_cache( 0, true );
    const itype_id water( "water_clean" );
    item jug( itype_id( "jug_plastic" ) );
    REQUIRE( jug.put_in( item( water, calendar::turn, 8 ), pocket_type::CONTAINER ).success() );
    you.set_wielded_item( jug );
    auto source = pour_source( you.get_wielded_item() );
    REQUIRE( source );
    source->realtime_item_id = 8123;
    auto request = plan_map_pour( you, here, source, target );
    REQUIRE( request );
    CHECK( request->amount == 8 );
    CHECK( request->destination_type == ( keg ? "keg" : "ground" ) );
    CHECK_FALSE( plan_map_pour( you, here, source, target + tripoint_rel_ms::east ) );
    SECTION( "invalid amount and changing the furniture before submission" ) {
        request->requested = 9;
        CHECK_FALSE( start_liquid_pour( you, *request ) );
        request->requested = 3;
        here.furn_set( tile, furn_str_id( keg ? "f_null" : "f_wood_keg" ) );
        CHECK_FALSE( start_liquid_pour( you, *request ) );
        CHECK( source->charges == 8 );
        CHECK( here.i_at( tile ).empty() );
        return;
    }
    SECTION( "replacing a site invalidates both a pending request and active work" ) {
        const auto replace_site = [&]() {
            here.furn_set( tile, furn_str_id( keg ? "f_null" : "f_wood_keg" ) );
            here.furn_set( tile, furn_str_id( keg ? "f_wood_keg" : "f_null" ) );
            here.build_map_cache( 0, true );
        };
        replace_site();
        CHECK_FALSE( start_liquid_pour( you, *request ) );
        const auto fresh = plan_map_pour( you, here, source, target );
        REQUIRE( fresh );
        CHECK( fresh->destination_site != request->destination_site );
        REQUIRE( start_liquid_pour( you, *fresh ) );
        replace_site();
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( source->charges == 8 );
        CHECK( here.i_at( tile ).empty() );
        return;
    }
    SECTION( "source sealed after selection" ) {
        REQUIRE( source.parent_pocket()->seal() );
        CHECK_FALSE( start_liquid_pour( you, *request ) );
        CHECK( source->charges == 8 );
        return;
    }
    if( keg ) {
        SECTION( "refuse another liquid and a full keg" ) {
            here.add_item( tile, item( itype_id( "apple_cider" ), calendar::turn, 1 ) );
            CHECK_FALSE( plan_map_pour( you, here, source, target ) );
            here.i_clear( tile );
            here.add_item( tile, item( water, calendar::turn, 500 ) );
            CHECK_FALSE( plan_map_pour( you, here, source, target ) );
            CHECK( source->charges == 8 );
            return;
        }
        SECTION( "default amount fills the last free portion" ) {
            here.add_item( tile, item( water, calendar::turn, 499 ) );
            auto last = plan_map_pour( you, here, source, target );
            REQUIRE( last );
            CHECK( last->amount == 1 );
            REQUIRE( start_liquid_pour( you, *last ) );
            authority.step( 50ms, {} );
            CHECK_FALSE( you.activity );
            CHECK( source->charges == 7 );
            CHECK( here.i_at( tile ).only_item().charges == 500 );
            return;
        }
    }
    request->requested = 3;
    REQUIRE( start_liquid_pour( you, *request ) );
    CHECK( you.activity.moves_total == 200 );
    authority.step( 50ms, {} );
    REQUIRE( you.activity );
    REQUIRE( source );
    CHECK( source->charges == 6 );
    CHECK_FALSE( source->has_own_flag( flag_DIRTY ) );
    REQUIRE( here.i_at( tile ).size() == 1 );
    const auto &placed = here.i_at( tile ).only_item();
    CHECK( placed.charges == 2 );
    CHECK( placed.has_own_flag( flag_DIRTY ) == !keg );
    CHECK( placed.realtime_item_id != source->realtime_item_id );
    SECTION( "resume just the last portion" ) {
        std::ostringstream saved;
        JsonOut out( saved );
        you.activity.serialize( out );
        player_activity restored;
        restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
        you.activity = std::move( restored );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( source->charges == 5 );
        int total = 0;
        for( const item &part : here.i_at( tile ) ) {
            total += part.charges;
        }
        CHECK( total == 3 );
        return;
    }
    SECTION( "out of reach" ) {
        you.setpos( here, origin + tripoint_rel_ms::west );
    }
    SECTION( "cancel while pouring" ) {
        you.cancel_activity();
    }
    SECTION( "a different fixture now occupies the tile" ) {
        here.furn_set( tile, furn_str_id( keg ? "f_null" : "f_wood_keg" ) );
    }
    if( keg ) {
        SECTION( "the same volume of water was replaced" ) {
            here.i_clear( tile );
            here.add_item( tile, item( water, calendar::turn, 2 ) );
        }
    }
    authority.step( 50ms, {} );
    CHECK_FALSE( you.activity );
    CHECK( source->charges == 6 );
    CHECK( here.i_at( tile ).only_item().charges == 2 );
}

TEST_CASE( "realtime_pour_from_storage_uses_the_selected_bottles",
           "[realtime_native][realtime_single_work]" )
{
    using namespace realtime;
    const int minutes = GENERATE( 30, 50, 90 );
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    const auto site = origin + tripoint_rel_ms::east;
    you.setpos( here, origin );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, minutes );
    here.build_map_cache( 0, true );
    const itype_id water( "water_clean" );
    const itype_id jug( "jug_plastic" );
    item full( jug );
    REQUIRE( full.put_in( item( water, calendar::turn, 8 ), pocket_type::CONTAINER ).success() );
    // Eight units only partly fill this jug. Model a factory-sealed pocket.
    REQUIRE( full.get_contents().seal_all_pockets() );
    auto container = here.add_item_or_charges_ret_loc( site, full );
    REQUIRE( container );
    you.set_wielded_item( item( jug ) );
    auto dest = you.get_wielded_item();
    REQUIRE( dest );
    CHECK_FALSE( pour_source( container ) );
    const auto seals = plan_open_seals( you, container );
    REQUIRE( seals.options.size() == 1 );
    const auto &seal = seals.options.front();
    SECTION( "changing the fixture invalidates the seal choice even when the jug remains" ) {
        here.furn_set( site, furn_str_id( "f_locker" ) );
        CHECK_FALSE( open_container_seal( you, seal ) );
        CHECK( container->any_pockets_sealed() );
        return;
    }
    SECTION( "replacing the sealed jug does not open its replacement" ) {
        container.remove_item();
        auto next = here.add_item_or_charges_ret_loc( site, full );
        CHECK_FALSE( open_container_seal( you, seal ) );
        REQUIRE( next );
        CHECK( next->any_pockets_sealed() );
        return;
    }
    REQUIRE( open_container_seal( you, seal ) );
    CHECK_FALSE( open_container_seal( you, seal ) );
    auto source = pour_source( container );
    REQUIRE( source );
    CHECK( pour_source( source ) == source );
    CHECK_FALSE( plan_liquid_pour( you, source, container ) );
    SECTION( "legacy nested transfers still finish in the carried bottle" ) {
        const auto plan = plan_liquid_pour( you, source, dest );
        REQUIRE( plan );
        REQUIRE( start_liquid_pour( you, *plan ) );
        you.activity.values.resize( 3 );
        you.activity.str_values.resize( 4 );
        for( int tick = 0; tick < 5; ++tick ) {
            authority.step( 50ms, {} );
        }
        CHECK_FALSE( you.activity );
        CHECK( container->empty() );
        CHECK( dest->total_contained_volume() == 2000_ml );
        return;
    }
    SECTION( "a partly filled bottle only takes the remaining capacity" ) {
        item small( itype_id( "bottle_plastic" ) );
        REQUIRE( small.put_in( item( water, calendar::turn, 1 ), pocket_type::CONTAINER ).success() );
        you.set_wielded_item( small );
        dest = you.get_wielded_item();
        const auto fill = plan_liquid_pour( you, source, dest );
        REQUIRE( fill );
        CHECK( fill->amount == 1 );
        REQUIRE( start_liquid_pour( you, *fill ) );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( source->charges == 7 );
        CHECK( dest->total_contained_volume() == 500_ml );
        return;
    }
    const auto request = plan_liquid_pour( you, source, dest );
    REQUIRE( request );
    CHECK( request->amount == 8 );
    SECTION( "a different quantity needs a new selection" ) {
        source->charges = 4;
        CHECK_FALSE( start_liquid_pour( you, *request ) );
        CHECK( dest->empty() );
        return;
    }
    SECTION( "carried bottle cannot pour into itself" ) {
        REQUIRE( you.wear_item( item( itype_id( "backpack" ) ), false ) );
        item held( jug );
        REQUIRE( held.put_in( item( water, calendar::turn, 4 ), pocket_type::CONTAINER ).success() );
        auto carried = you.i_add( held );
        REQUIRE( carried );
        auto contents = pour_source( carried );
        REQUIRE( contents );
        CHECK_FALSE( plan_liquid_pour( you, contents, carried ) );
        const auto pour = plan_liquid_pour( you, contents, dest );
        REQUIRE( pour );
        REQUIRE( start_liquid_pour( you, *pour ) );
        authority.step( 50ms, {} );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( carried->empty() );
        CHECK( dest->total_contained_volume() == 1000_ml );
        CHECK( source->charges == 8 );
        return;
    }
    SECTION( "protected after menu opened" ) {
        source.parent_pocket()->settings.set_unloadable( false );
        CHECK_FALSE( start_liquid_pour( you, *request ) );
        CHECK( source->charges == 8 );
        return;
    }
    REQUIRE( start_liquid_pour( you, *request ) );
    authority.step( 50ms, {} );
    REQUIRE( you.activity );
    REQUIRE( source );
    CHECK( source->charges == 6 );
    CHECK( dest->total_contained_volume() == 500_ml );
    CHECK( authority.estimated_activity_time() == 100ms );
    SECTION( "save and resume" ) {
        std::ostringstream saved;
        JsonOut out( saved );
        you.activity.serialize( out );
        player_activity restored;
        restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
        you.activity = restored;
        authority.step( 50ms, {} );
        REQUIRE( source );
        CHECK( source->charges == 4 );
        authority.step( 50ms, {} );
        CHECK_FALSE( source );
        CHECK( container->empty() );
        CHECK( dest->total_contained_volume() == 2000_ml );
        CHECK_FALSE( you.activity );
        return;
    }
    SECTION( "cancel after a partial transfer" ) {
        you.cancel_activity();
    }
    SECTION( "lose access to the source" ) {
        you.setpos( here, origin + tripoint_rel_ms::west );
    }
    SECTION( "replace the destination stack with the same amount" ) {
        auto existing = pour_source( dest );
        REQUIRE( existing );
        existing.remove_item();
        REQUIRE( dest->put_in( item( water, calendar::turn, 2 ), pocket_type::CONTAINER ).success() );
    }
    authority.step( 50ms, {} );
    CHECK_FALSE( you.activity );
    REQUIRE( source );
    CHECK( source->charges == 6 );
    CHECK( dest->total_contained_volume() == 500_ml );
}

TEST_CASE( "realtime_measured_pour_binds_a_nearby_destination_and_partial_progress",
           "[realtime_native][realtime_single_work]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    const auto tile = origin + tripoint_rel_ms::east;
    you.setpos( here, origin );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    here.furn_set( tile, furn_str_id( "f_locker" ) );
    here.build_map_cache( 0, true );
    const itype_id water( "water_clean" );
    const itype_id jug( "jug_plastic" );
    const bool loose = GENERATE( true, false );
    item_location source;
    if( loose ) {
        source = here.add_item_or_charges_ret_loc( origin, item( water, calendar::turn, 8 ) );
    } else {
        item full( jug );
        REQUIRE( full.put_in( item( water, calendar::turn, 8 ), pocket_type::CONTAINER ).success() );
        you.set_wielded_item( full );
        source = pour_source( you.get_wielded_item() );
    }
    REQUIRE( source );
    source->realtime_item_id = 8101;
    auto dest = here.add_item_or_charges_ret_loc( tile, item( jug ) );
    REQUIRE( dest );
    REQUIRE( dest->put_in( item( water, calendar::turn, 1 ), pocket_type::CONTAINER ).success() );
    auto existing = pour_source( dest );
    REQUIRE( existing );
    existing->realtime_item_id = 8102;
    CAPTURE( loose );
    if( loose ) {
        // A spill on grass acquires DIRTY. Verify the rejection before testing
        // a partial transfer between two compatible stacks of spilled water.
        REQUIRE( source->has_own_flag( flag_DIRTY ) );
        CHECK_FALSE( plan_liquid_pour( you, source, dest ) );
        existing->set_flag( flag_DIRTY );
    }
    auto plan = plan_liquid_pour( you, source, dest );
    REQUIRE( plan );
    REQUIRE( plan->amount >= 3 );
    SECTION( "wrong amount or replaced fixture before start" ) {
        plan->requested = -1;
        CHECK_FALSE( start_liquid_pour( you, *plan ) );
        plan->requested = plan->amount + 1;
        CHECK_FALSE( start_liquid_pour( you, *plan ) );
        plan->requested = 3;
        here.furn_set( tile, furn_str_id( "f_null" ) );
        CHECK_FALSE( start_liquid_pour( you, *plan ) );
        CHECK( source->charges == 8 );
        CHECK( existing->charges == 1 );
    }
    SECTION( "fill to capacity drains the source once" ) {
        REQUIRE( start_liquid_pour( you, *plan ) );
        for( int tick = 0; tick < 5; ++tick ) {
            authority.step( 50ms, {} );
        }
        CHECK_FALSE( you.activity );
        CHECK_FALSE( source );
        REQUIRE( existing );
        CHECK( existing->charges == 9 );
        CHECK( existing->realtime_item_id == 8102 );
    }
    SECTION( "partial transfer" ) {
        plan->requested = 3;
        REQUIRE( start_liquid_pour( you, *plan ) );
        CHECK( you.activity.moves_total == 200 );
        authority.step( 50ms, {} );
        REQUIRE( you.activity );
        REQUIRE( source );
        REQUIRE( existing );
        CHECK( source->charges == 6 );
        CHECK( existing->charges == 3 );
        SECTION( "resume only the final unit" ) {
            std::ostringstream saved;
            JsonOut out( saved );
            you.activity.serialize( out );
            player_activity restored;
            restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
            you.activity = std::move( restored );
            authority.step( 50ms, {} );
            CHECK_FALSE( you.activity );
            CHECK( existing->charges == 4 );
            CHECK( existing->realtime_item_id == 8102 );
            CHECK( source->charges == 5 );
            CHECK( source->realtime_item_id == 8101 );
        }
        const auto check_interruption = [&] {
            authority.step( 50ms, {} );
            CHECK_FALSE( you.activity );
            CHECK( source->charges == 6 );
            CHECK( existing->charges == 3 );
        };
        SECTION( "site changes after one working second" ) {
            here.furn_set( tile, furn_str_id( "f_null" ) );
            check_interruption();
        }
        SECTION( "destination is sealed during the pour" ) {
            REQUIRE( dest->get_contents().seal_all_pockets() );
            check_interruption();
        }
        SECTION( "move away from the destination" ) {
            you.setpos( here, origin + tripoint_rel_ms::west );
            check_interruption();
        }
    }
}

TEST_CASE( "realtime_pour_uses_only_the_chosen_pocket", "[realtime_native][realtime_single_work]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    you.setpos( here, origin );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    here.build_map_cache( 0, true );
    const itype_id water( "water_clean" );
    item full( itype_id( "jug_plastic" ) );
    REQUIRE( full.put_in( item( water, calendar::turn, 4 ), pocket_type::CONTAINER ).success() );
    you.set_wielded_item( full );
    auto source = pour_source( you.get_wielded_item() );
    REQUIRE( source );
    const itype_id can( "test_watertight_open_sealed_multipocket_container_2x250ml" );
    auto dest = here.add_item_or_charges_ret_loc( origin + tripoint_rel_ms::east, item( can ) );
    REQUIRE( dest );
    const auto pockets = dest->get_all_contained_pockets();
    REQUIRE( pockets.size() == 2 );
    CHECK_FALSE( plan_liquid_pour( you, source, dest ) );
    CHECK_FALSE( plan_liquid_pour( you, source, dest, 2 ) );
    const auto plan = plan_liquid_pour( you, source, dest, 1 );
    REQUIRE( plan );
    CHECK( plan->amount == 1 );
    SECTION( "a sealed neighbor is not opened" ) {
        REQUIRE( pockets[0]->insert_item( item( water, calendar::turn, 1 ) ).success() );
        REQUIRE( pockets[0]->seal() );
        CHECK_FALSE( plan_liquid_pour( you, source, dest, 0 ) );
        REQUIRE( start_liquid_pour( you, *plan ) );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( source->charges == 3 );
        CHECK( pockets[0]->sealed() );
        CHECK( pockets[0]->front().charges == 1 );
        REQUIRE_FALSE( pockets[1]->empty() );
        CHECK( pockets[1]->front().charges == 1 );
    }
    SECTION( "do not switch to the first pocket when the second fills" ) {
        REQUIRE( start_liquid_pour( you, *plan ) );
        REQUIRE( pockets[1]->insert_item( item( water, calendar::turn, 1 ) ).success() );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( source->charges == 4 );
        CHECK( pockets[0]->empty() );
    }
    SECTION( "an open bucket must not spill into a backpack" ) {
        REQUIRE( you.wear_item( item( itype_id( "backpack" ) ), false ) );
        auto nested = you.i_add( item( can ) );
        REQUIRE( nested );
        REQUIRE( nested.has_parent() );
        CHECK_FALSE( plan_liquid_pour( you, source, nested, 1 ) );
    }
}

TEST_CASE( "realtime_kilns_track_input_and_finish_once_by_calendar",
           "[realtime_native][realtime_single_work][calendar][kiln]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms origin( 65, 65, 0 );
    const auto tile = origin + tripoint_rel_ms::east;
    const furn_str_id empty( GENERATE( "f_kiln_empty", "f_kiln_portable_empty",
                                      "f_kiln_metal_empty" ) );
    const itype_id log( "log" );
    const itype_id coal( "charcoal" );
    const itype_id unfinished( "unfinished_charcoal" );
    you.setpos( here, origin );
    here.furn_set( tile, empty );
    here.build_map_cache( 0, true );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    const auto finish = [&] {
        for( int i = 0; i < 100 && you.activity; ++i ) {
            authority.step( 50ms, {} );
        }
        REQUIRE_FALSE( you.activity );
    };
    const auto count = [&]( const itype_id & type ) {
        int total = 0;
        for( const item &it : here.i_at( tile ) ) {
            if( it.typeId() == type ) {
                total += it.count();
            }
        }
        return total;
    };
    item &wood = here.add_item( tile, item( log ) );
    SECTION( "loading uses furniture capacity and rejects incompatible items" ) {
        const auto stone = here.add_item_or_charges_ret_loc( origin, item( itype_id( "rock" ) ) );
        REQUIRE( stone );
        REQUIRE_FALSE( transfer_processor( you, here, tile, processor_action::load, { { stone, 1 } } ) );
        drop_locations inputs;
        for( int i = 0; i < 5; ++i ) {
            item &extra = here.add_item( origin, item( log ) );
            inputs.emplace_back( item_location( map_cursor( origin ), &extra ), 1 );
        }
        REQUIRE_FALSE( transfer_processor( you, here, tile, processor_action::load, inputs ) );
        inputs.resize( 1 );
        REQUIRE( transfer_processor( you, here, tile, processor_action::load, inputs ) );
        finish();
        CHECK( count( log ) == 2 );
    }
    SECTION( "the actual batch is preserved during ignition and across save" ) {
        item lighter( itype_id( "lighter" ), calendar::turn );
        lighter.ammo_set( itype_id( "butane" ), 6 );
        auto tool = here.add_item_or_charges_ret_loc( origin, lighter );
        REQUIRE( tool );
        const int charges = tool->ammo_remaining();
        REQUIRE( charges > 0 );
        firestarter_actor starter;
        starter.moves_cost_fast = 400;
        starter.moves_cost_slow = 400;
        REQUIRE( starter.use( &you, *tool, tile ).value_or( -1 ) == 0 );
        REQUIRE( you.activity.id() == activity_id( "ACT_START_FIRE" ) );
        REQUIRE( processor_unchanged( you.activity, you, here ) );
        SECTION( "a different log cancels before ignition" ) {
            here.i_rem( tile, &wood );
            here.add_item( tile, item( log ) );
            finish();
            CHECK( tool->ammo_remaining() == charges );
            CHECK( count( log ) == 1 );
            CHECK( here.furn( tile ) == empty.id() );
        }
        SECTION( "restore and debit once" ) {
            authority.prepare_save();
            std::ostringstream saved;
            JsonOut out( saved );
            you.activity.serialize( out );
            player_activity restored;
            restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
            you.activity = std::move( restored );
            REQUIRE( processor_unchanged( you.activity, you, here ) );
            finish();
            CHECK( tool->ammo_remaining() == charges - 1 );
            CHECK( firing( here.furn( tile ) ) );
            CHECK( count( unfinished ) > 0 );
        }
    }
    SECTION( "external tinder is not kiln input" ) {
        auto tool = here.add_item_or_charges_ret_loc( origin,
                    item( itype_id( "flint_steel" ), calendar::turn, 6 ) );
        auto tinder = here.add_item_or_charges_ret_loc( origin, item( itype_id( "paper" ) ) );
        REQUIRE( tool );
        REQUIRE( tinder );
        tinder->set_flag( flag_TINDER );
        player_activity fire( activity_id( "ACT_START_FIRE" ), 400 );
        fire.targets.push_back( tool );
        fire.str_values = { "realtime_tool", here.ter( tile ).id().str(), empty.str(),
                            tool->typeId().str() };
        bind_processor( fire, here, tile );
        fire.targets.push_back( tinder );
        fire.str_values.emplace_back( "kiln_tinder" );
        REQUIRE( processor_unchanged( fire, you, here ) );
        tinder.remove_item();
        CHECK_FALSE( processor_unchanged( fire, you, here ) );
        CHECK( count( log ) == 1 );
    }
    SECTION( "loaded time and catch-up have the same result" ) {
        REQUIRE( iexamine::kiln_fire( you, tile ) );
        REQUIRE( firing( here.furn( tile ) ) );
        REQUIRE( firing_remaining( here, tile ) == 24_hours );
        REQUIRE( count( unfinished ) > 0 );
        const auto start = calendar::turn;
        const bool loaded = GENERATE( true, false );
        calendar::turn += 24_hours - 1_turns;
        if( loaded ) {
            here.process_realtime_crops( start );
        }
        REQUIRE_FALSE( finish_firing( here, tile ) );
        CHECK( count( coal ) == 0 );
        here.add_item( tile, item( itype_id( "rock" ) ) );
        calendar::turn += 1_turns;
        if( loaded ) {
            here.process_realtime_crops( start );
        } else {
            REQUIRE( finish_firing( here, tile ) );
        }
        CHECK( here.furn( tile ) == empty.id() );
        const int output = count( coal );
        REQUIRE( output > 0 );
        here.process_realtime_crops( start );
        CHECK_FALSE( finish_firing( here, tile ) );
        CHECK( count( coal ) == output );
        CHECK( count( unfinished ) == 0 );
        CHECK( count( itype_id( "rock" ) ) == 1 );
        REQUIRE( transfer_processor( you, here, tile, processor_action::unload ) );
        finish();
        CHECK( here.i_at( tile ).empty() );
    }
}

TEST_CASE( "realtime_stook_drying_starts_when_stood_up",
           "[realtime_native][calendar][farm][food]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    calendar::turn = calendar::turn_zero + 20_days;
    avatar &you = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms origin( 65, 65, 0 );
    const auto tile = origin + tripoint_rel_ms::north;
    const itype_id grain( "wheat_stalks" );
    you.setpos( here, origin );
    here.ter_set( tile, ter_str_id( "t_grass" ) );
    here.furn_set( tile, furn_str_id( "f_stook_empty" ) );
    here.build_map_cache( 0, true );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    here.add_item( tile, item( grain, calendar::turn - 3_days ) );
    here.add_item( tile, item( grain, calendar::turn - 1_days ) );
    REQUIRE( prepare_stook( you, here, tile ) );
    CHECK( stook_remaining( here, tile ) == 14_days );
    calendar::turn += 14_days - 1_turns;
    iexamine::stook_full( you, tile );
    REQUIRE( here.furn( tile ) == furn_str_id( "f_stook_full" ).id() );
    REQUIRE( stook_remaining( here, tile ) == 1_turns );
    calendar::turn += 1_turns;
    iexamine::stook_full( you, tile );
    CHECK_FALSE( here.has_furn( tile ) );
    REQUIRE( here.i_at( tile ).size() == 2 );
    for( const item &it : here.i_at( tile ) ) {
        CHECK( it.typeId() == itype_id( "dry_wheat_stalks" ) );
    }
}

TEST_CASE( "realtime_mill_and_smoking_rack_keep_one_batch",
           "[realtime_native][realtime_single_work][calendar][food]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms origin( 65, 65, 0 );
    const auto tile = origin + tripoint_rel_ms::north;
    const furn_str_id rack( "f_smoking_rack" );
    const itype_id meat( "meat" );
    const itype_id coal( "charcoal" );
    const itype_id timer( "fake_smoke_plume" );
    you.setpos( here, origin );
    here.furn_set( tile, rack );
    here.build_map_cache( 0, true );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    const auto finish = [&] {
        for( int i = 0; i < 100 && you.activity; ++i ) {
            authority.step( 50ms, {} );
        }
        REQUIRE_FALSE( you.activity );
    };
    const auto amount = [&]( const itype_id & type ) {
        int count = 0;
        for( const item &it : here.i_at( tile ) ) {
            if( it.typeId() == type ) {
                count += it.count();
            }
        }
        return count;
    };

    SECTION( "source and fixture must survive until the transfer completes" ) {
        drop_locations batch;
        for( int i = 0; i < 6; ++i ) {
            item &it = here.add_item( origin, item( meat ) );
            batch.emplace_back( item_location( map_cursor( origin ), &it ), 1 );
        }
        REQUIRE( transfer_processor( you, here, tile, processor_action::load, batch ) );
        REQUIRE( you.activity.id() == activity_id( "ACT_REALTIME_PROCESSOR" ) );
        CHECK( here.i_at( tile ).empty() );
        SECTION( "round trip and unload" ) {
            authority.prepare_save();
            std::ostringstream saved;
            JsonOut out( saved );
            you.activity.serialize( out );
            player_activity restored;
            restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
            you.activity = std::move( restored );
            finish();
            CHECK( amount( meat ) == 6 );
            CHECK( here.i_at( origin ).empty() );
            REQUIRE( transfer_processor( you, here, tile, processor_action::unload ) );
            finish();
            CHECK( here.i_at( tile ).empty() );
            CHECK( here.i_at( origin ).size() == 6 );
        }
        SECTION( "same type replacement or interruption never consumes a partial batch" ) {
            const int change = GENERATE( 0, 1, 2, 3 );
            if( change == 0 ) {
                batch.front().first.remove_item();
                here.add_item( origin, item( meat ) );
            } else if( change == 1 ) {
                here.furn_set( tile, furn_str_id::NULL_ID() );
                here.furn_set( tile, rack );
            } else if( change == 2 ) {
                you.setpos( here, origin + tripoint_rel_ms::south );
            } else {
                you.cancel_activity();
            }
            finish();
            CHECK( here.i_at( tile ).empty() );
            CHECK( here.i_at( origin ).size() == 6 );
        }
    }
    SECTION( "only selected fuel charges move" ) {
        item &supply = here.add_item( origin, item( coal, calendar::turn, 1800 ) );
        const item_location loc( map_cursor( origin ), &supply );
        REQUIRE_FALSE( transfer_processor( you, here, tile, processor_action::fuel,
                                           { { loc, 500 }, { loc, 500 } } ) );
        REQUIRE( transfer_processor( you, here, tile, processor_action::fuel, { { loc, 1200 } } ) );
        finish();
        REQUIRE( loc );
        CHECK( loc->charges == 600 );
        CHECK( amount( coal ) == 1200 );
    }
    SECTION( "ignition binds the actual contents, not just the rack type" ) {
        item &it = here.add_item( tile, item( meat ) );
        item &fuel = here.add_item( tile, item( coal, calendar::turn, 1500 ) );
        player_activity snapshot;
        bind_processor( snapshot, here, tile );
        REQUIRE( processor_unchanged( snapshot, you, here ) );
        --fuel.charges;
        CHECK_FALSE( processor_unchanged( snapshot, you, here ) );
        ++fuel.charges;
        here.i_rem( tile, &it );
        here.add_item( tile, item( meat ) );
        CHECK_FALSE( processor_unchanged( snapshot, you, here ) );
    }
    SECTION( "changing the rack during ignition does not spend tool charges or fuel" ) {
        item &food = here.add_item( tile, item( meat ) );
        here.add_item( tile, item( coal, calendar::turn, 1400 ) );
        auto tool = here.add_item_or_charges_ret_loc( origin,
                    item( itype_id( "flint_steel" ), calendar::turn, 6 ) );
        REQUIRE( tool );
        const int charges = tool->ammo_remaining();
        firestarter_actor starter;
        starter.moves_cost_fast = 400;
        starter.moves_cost_slow = 400;
        REQUIRE( starter.use( &you, *tool, tile ).value_or( -1 ) == 0 );
        REQUIRE( you.activity.id() == activity_id( "ACT_START_FIRE" ) );
        REQUIRE( processor_unchanged( you.activity, you, here ) );
        here.i_rem( tile, &food );
        here.add_item( tile, item( meat ) );
        finish();
        CHECK( tool->ammo_remaining() == charges );
        CHECK( amount( coal ) == 1400 );
        CHECK( amount( timer ) == 0 );
        CHECK( here.furn( tile ) == rack.id() );
    }
    SECTION( "smoking consumes across stacks and follows the game clock" ) {
        item &food = here.add_item( tile, item( meat ) );
        here.add_item( tile, item( coal, calendar::turn, 700 ) );
        here.add_item( tile, item( coal, calendar::turn, 700 ) );
        REQUIRE( iexamine::smoker_fire( you, tile ) );
        CHECK( amount( coal ) == 200 );
        REQUIRE( food.has_own_flag( flag_PROCESSING ) );
        REQUIRE( amount( timer ) == 1 );
        SECTION( "quenching releases food immediately and removes the old timer" ) {
            REQUIRE( stop_processor( here, tile ) );
            CHECK_FALSE( food.has_own_flag( flag_PROCESSING ) );
            CHECK( amount( timer ) == 0 );
            CHECK( amount( coal ) == 200 );
            CHECK( here.furn( tile ) == rack.id() );
        }
        SECTION( "a depleted counter alone cannot finish before six hours" ) {
            for( item &it : here.i_at( tile ) ) {
                if( it.typeId() == timer ) {
                    it.item_counter = 0;
                    CHECK_FALSE( process_timer( here, tile, it ) );
                    CHECK( it.item_counter == to_turns<int>( 6_hours ) );
                }
            }
            calendar::turn += 6_hours;
            here.process_items();
            here.process_items();
            CHECK( here.furn( tile ) == rack.id() );
            CHECK( amount( timer ) == 0 );
            CHECK( amount( itype_id( "meat_smoked" ) ) == 1 );
        }
    }
    SECTION( "milling only consumes the original processing ingredients" ) {
        const itype_id wheat( "wheat" );
        here.furn_set( tile, furn_str_id( "f_wind_mill_active" ) );
        REQUIRE( mill_lot( item( wheat ) ) == 1 );
        here.add_item( tile, item( wheat ) ).set_flag( flag_PROCESSING );
        here.add_item( tile, item( wheat ) );
        item clock( itype_id( "fake_milling_item" ), calendar::turn );
        clock.activate();
        here.add_item( tile, clock );
        calendar::turn += 6_hours;
        here.process_items();
        CHECK( here.furn( tile ) == furn_str_id( "f_wind_mill" ).id() );
        CHECK( amount( wheat ) == 1 );
        CHECK( amount( itype_id( "flour" ) ) > 0 );
    }
}

TEST_CASE( "realtime_maple_sap_uses_one_clock_for_loaded_and_unloaded_time",
           "[realtime_native][calendar][farm][liquid]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    const auto season = calendar::season_length();
    const auto interval = ( 0.75 * season ) / 224;
    const auto year = calendar::year_length();
    const auto spring = calendar::turn_zero + year;
    calendar::turn = spring;
    item spile( itype_id( "tree_spile" ) );
    SECTION( "save a fractional serving and replay overlapping time" ) {
        REQUIRE( maple_servings( spile, 0_turns ) == 0 );
        calendar::turn += interval - 1_turns;
        REQUIRE( maple_servings( spile, interval ) == 0 );
        std::ostringstream saved;
        JsonOut out( saved );
        spile.serialize( out );
        item restored;
        restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
        calendar::turn += 1_turns;
        CHECK( maple_servings( restored, 1_turns ) == 1 );
        CHECK( maple_servings( restored, interval ) == 0 );
        calendar::turn += 2 * interval;
        CHECK( maple_servings( restored, 3 * interval ) == 2 );
    }
    SECTION( "the production window crosses new year" ) {
        calendar::turn = spring + interval;
        CHECK( maple_servings( spile, 2 * interval ) == 2 );
    }
    SECTION( "two off-season dates can span the entire producing season" ) {
        calendar::turn = spring + season;
        CHECK( maple_servings( spile, 2 * season ) == 224 );
        calendar::turn += season;
        CHECK( maple_servings( spile, season ) == 0 );
    }
    SECTION( "no accumulation in summer" ) {
        calendar::turn = spring + 2 * season;
        CHECK( maple_servings( spile, season ) == 0 );
    }
}

TEST_CASE( "realtime_maple_tap_is_bound_to_the_tree_and_selected_gear",
           "[realtime_native][realtime_single_work][farm][liquid]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    restore_on_out_of_scope restore_temperature( get_weather().forced_temperature );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    calendar::turn = calendar::turn_zero + calendar::year_length() + 12_hours;
    get_weather().forced_temperature = units::from_celsius( 21 );
    avatar &you = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms origin( 65, 65, 0 );
    const auto tree = origin + tripoint_rel_ms::north;
    const ter_str_id bare( "t_tree_maple" );
    const ter_str_id tapped( "t_tree_maple_tapped" );
    you.setpos( here, origin );
    here.ter_set( tree, bare );
    here.build_map_cache( 0, true );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    auto tap = here.add_item_or_charges_ret_loc( origin, item( itype_id( "tree_spile" ) ) );
    auto vessel = here.add_item_or_charges_ret_loc( origin, item( itype_id( "jug_plastic" ) ) );
    REQUIRE( tap );
    REQUIRE( vessel );
    CHECK_FALSE( start_maple_work( you, here, tree, maple_action::tap, tap, vessel ) );
    auto drill = here.add_item_or_charges_ret_loc( origin, item( itype_id( "hand_drill" ) ) );
    auto hammer = here.add_item_or_charges_ret_loc( origin, item( itype_id( "hammer" ) ) );
    REQUIRE( drill );
    REQUIRE( hammer );
    const auto finish = [&] {
        for( int i = 0; i < 100 && you.activity; ++i ) {
            authority.step( 50ms, {} );
        }
        REQUIRE_FALSE( you.activity );
    };
    REQUIRE( start_maple_work( you, here, tree, maple_action::tap, tap, vessel ) );
    authority.step( 50ms, {} );
    REQUIRE( you.activity );
    CHECK( here.ter( tree ) == bare );
    SECTION( "the original tree, tap and hammer are required on completion" ) {
        const int change = GENERATE( 0, 1, 2, 3 );
        if( change == 0 ) {
            here.ter_set( tree, ter_str_id( "t_grass" ) );
            here.ter_set( tree, bare );
        } else if( change == 1 ) {
            tap.remove_item();
            here.add_item( origin, item( itype_id( "tree_spile" ) ) );
        } else if( change == 2 ) {
            hammer.remove_item();
        } else {
            you.setpos( here, origin + tripoint_rel_ms::south );
        }
        finish();
        CHECK( here.ter( tree ) == bare );
        CHECK( here.i_at( tree ).empty() );
        CHECK( vessel );
    }
    SECTION( "restore in progress and detach only attached objects" ) {
        authority.prepare_save();
        std::ostringstream saved;
        JsonOut out( saved );
        you.activity.serialize( out );
        player_activity restored;
        restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
        you.activity = std::move( restored );
        finish();
        REQUIRE( here.ter( tree ) == tapped );
        REQUIRE( here.i_at( tree ).size() == 2 );
        REQUIRE( maple_tap_at( here, tree ) );
        item_location fixed( map_cursor( tree ), maple_tap_at( here, tree ) );
        item_location receiver;
        for( item &it : here.i_at( tree ) ) {
            if( it.typeId() == itype_id( "jug_plastic" ) ) {
                receiver = item_location( map_cursor( tree ), &it );
            }
        }
        REQUIRE( receiver );
        CHECK_FALSE( realtime_transfer_reachable( fixed, you ) );
        if( GENERATE( false, true ) ) {
            const auto start = calendar::turn;
            const auto interval = ( 0.75 * calendar::season_length() ) / 224;
            calendar::turn += interval * 3;
            here.process_realtime_crops( start );
            auto liquid = pour_source( receiver );
            REQUIRE( liquid );
            REQUIRE( liquid->typeId() == itype_id( "maple_sap" ) );
            REQUIRE( liquid->charges == 3 );
            here.process_realtime_crops( start );
            update_maple_sap( here, tree, calendar::turn - start );
            CHECK( liquid->charges == 3 );
            return;
        }
        item juice( itype_id( "maple_sap" ), calendar::turn, 3 );
        juice.set_item_temperature( units::from_celsius( 21 ) );
        REQUIRE( receiver->put_in( juice, pocket_type::CONTAINER ).success() );
        if( GENERATE( false, true ) ) {
            you.set_wielded_item( item( itype_id( "jug_plastic" ) ) );
            const auto dest = you.get_wielded_item();
            auto plan = plan_liquid_pour( you, pour_source( receiver ), dest );
            REQUIRE( plan );
            plan->requested = 2;
            REQUIRE( start_liquid_pour( you, *plan ) );
            finish();
            REQUIRE( pour_source( receiver ) );
            REQUIRE( pour_source( dest ) );
            CHECK( pour_source( receiver )->charges == 1 );
            CHECK( pour_source( dest )->charges == 2 );
            CHECK( here.ter( tree ) == tapped );
            return;
        }
        here.add_item( tree, item( itype_id( "rock" ) ) );
        if( GENERATE( false, true ) ) {
            REQUIRE( start_maple_work( you, here, tree, maple_action::take, fixed, receiver ) );
            finish();
            REQUIRE( fixed );
            REQUIRE_FALSE( receiver );
            CHECK( here.ter( tree ) == tapped );
            receiver = item_location();
            for( item &it : here.i_at( origin ) ) {
                if( it.typeId() == itype_id( "jug_plastic" ) ) {
                    receiver = item_location( map_cursor( origin ), &it );
                }
            }
            REQUIRE( receiver );
            REQUIRE( start_maple_work( you, here, tree, maple_action::hang, fixed, receiver ) );
            finish();
            for( item &it : here.i_at( tree ) ) {
                if( it.typeId() == itype_id( "jug_plastic" ) ) {
                    receiver = item_location( map_cursor( tree ), &it );
                }
            }
            REQUIRE( pour_source( receiver ) );
            CHECK( pour_source( receiver )->charges == 3 );
        }
        REQUIRE( start_maple_work( you, here, tree, maple_action::remove, fixed, receiver ) );
        finish();
        CHECK( here.ter( tree ) == bare );
        REQUIRE( here.i_at( tree ).size() == 1 );
        CHECK( here.i_at( tree ).only_item().typeId() == itype_id( "rock" ) );
        CHECK( hammer );
        CHECK( drill );
    }
}

TEST_CASE( "realtime_vat_tracks_the_batch_and_its_original_container",
           "[realtime_native][realtime_single_work][liquid]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    restore_on_out_of_scope restore_temperature( get_weather().forced_temperature );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    calendar::turn += 90_days;
    get_weather().forced_temperature = units::from_celsius( 21 );
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    const auto tile = origin + tripoint_rel_ms::east;
    you.setpos( here, origin );
    const int variant = GENERATE( 0, 1, 2 );
    const bool compost = variant == 2;
    const furn_str_id empty( compost ? "f_compost_empty" : variant ? "f_fvat_wood_empty" : "f_fvat_empty" );
    const furn_str_id full( compost ? "f_compost_full" : variant ? "f_fvat_wood_full" : "f_fvat_full" );
    const itype_id input( compost ? "fermentable_liquid_mixture" : "brew_mead" );
    const itype_id output( compost ? "fermented_fertilizer_liquid" : "plain_mead" );
    here.furn_set( tile, empty );
    here.build_map_cache( 0, true );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    const auto finish = [&] {
        for( int i = 0; i < 100 && you.activity; ++i ) {
            authority.step( 50ms, {} );
        }
        REQUIRE_FALSE( you.activity );
    };
    const auto reload = [&] {
        authority.prepare_save();
        std::ostringstream saved;
        JsonOut out( saved );
        you.activity.serialize( out );
        player_activity restored;
        restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
        you.activity = std::move( restored );
    };
    const itype_id jug( "jug_plastic" );
    item bottle( jug );
    REQUIRE( bottle.put_in( item( input, calendar::turn, 6 ), pocket_type::CONTAINER ).success() );
    you.set_wielded_item( bottle );
    auto source = pour_source( you.get_wielded_item() );
    REQUIRE( source );
    CHECK_FALSE( start_vat_load( you, here, tile, source, 0, false ) );
    CHECK_FALSE( start_vat_load( you, here, tile, source, 7, false ) );
    REQUIRE( start_vat_load( you, here, tile, source, 3, false ) );
    authority.step( 50ms, {} );
    REQUIRE( you.activity );
    CHECK( here.i_at( tile ).empty() );
    CHECK( source->charges == 6 );
    SECTION( "replacing the fixture invalidates the job without spending ingredients" ) {
        here.furn_set( tile, furn_str_id( "f_null" ) );
        here.furn_set( tile, empty );
        finish();
        CHECK( here.i_at( tile ).empty() );
        CHECK( source->charges == 6 );
        return;
    }
    SECTION( "losing the source or leaving stops loading" ) {
        if( GENERATE( false, true ) ) {
            source.remove_item();
        } else {
            you.setpos( here, origin + tripoint_rel_ms::west );
        }
        finish();
        CHECK( here.i_at( tile ).empty() );
        return;
    }
    SECTION( "only the selected amount is spent and only mature batches can be harvested" ) {
        reload();
        finish();
        REQUIRE( here.i_at( tile ).size() == 1 );
        CHECK( source->charges == 3 );
        item &batch = here.i_at( tile ).only_item();
        CHECK( batch.charges == 3 );
        CHECK( vat_allows_draw( here, tile, batch ) );
        if( GENERATE( false, true ) ) {
            REQUIRE( start_vat_load( you, here, tile, source, 3, true ) );
            finish();
            CHECK_FALSE( source );
            CHECK( batch.charges == 6 );
        } else {
            REQUIRE( seal_vat( you, here, tile ) );
        }
        REQUIRE( here.furn( tile ) == full );
        CHECK_FALSE( vat_allows_draw( here, tile, batch ) );
        CHECK_FALSE( start_vat_finish( you, here, tile ) );
        if( compost ) {
            batch.set_age( 30_days );
            CHECK_FALSE( collect_digester_gas( you, here, tile ) );
            batch.set_age( 38_days );
            const time_point start = batch.birthday();
            CHECK( digester_days_ready( batch ) == 5 );
            REQUIRE( collect_digester_gas( you, here, tile ) );
            CHECK( batch.birthday() == start );
            CHECK_FALSE( collect_digester_gas( you, here, tile ) );
            batch.set_age( 39_days );
            CHECK( digester_days_ready( batch ) == 1 );
        }
        batch.set_age( compost ? batch.composting_time() : batch.brewing_time() );
        const int count = batch.charges;
        REQUIRE( start_vat_finish( you, here, tile ) );
        authority.step( 50ms, {} );
        REQUIRE( you.activity );
        reload();
        finish();
        REQUIRE( here.i_at( tile ).size() == 1 );
        item &product = here.i_at( tile ).only_item();
        REQUIRE( product.typeId() == output );
        REQUIRE( product.charges == count );
        CHECK_FALSE( start_vat_finish( you, here, tile ) );
        you.set_wielded_item( item( jug ) );
        liquid_dest_opt dest;
        dest.dest_opt = LD_ITEM;
        dest.item_loc = you.get_wielded_item();
        player_activity draft;
        REQUIRE( prepare_map_transfer( draft, you, here, tile, product, dest ) == count );
        REQUIRE( start_map_transfer( you, here, draft, count - 1 ) );
        finish();
        REQUIRE( here.furn( tile ) == full );
        REQUIRE( product.charges == 1 );
        REQUIRE( prepare_map_transfer( draft, you, here, tile, product, dest ) == 1 );
        REQUIRE( start_map_transfer( you, here, draft, 1 ) );
        finish();
        CHECK( here.i_at( tile ).empty() );
        CHECK( here.furn( tile ) == empty );
    }
}

TEST_CASE( "realtime_draws_a_measured_amount_from_a_fixed_source",
           "[realtime_native][realtime_single_work][liquid]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    // Both the dispenser's initial stack and freshly drawn pump samples
    // must be liquid regardless of the weather left by previous scenarios.
    restore_on_out_of_scope restore_temperature( get_weather().forced_temperature );
    get_weather().forced_temperature = units::from_celsius( 21 );
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    const auto tile = origin + tripoint_rel_ms::east;
    const auto other = origin + tripoint_rel_ms::west;
    you.setpos( here, origin );
    you.set_thirst( 100 );
    const bool infinite = GENERATE( false, true );
    const ter_str_id terrain( infinite ? "t_water_pump" : "t_water_dispenser" );
    here.ter_set( tile, terrain );
    here.furn_set( other, furn_str_id( "f_wood_keg" ) );
    here.build_map_cache( 0, true );
    auto stack = here.i_at( tile );
    item sample;
    item_location source;
    if( infinite ) {
        sample = here.liquid_from( tile );
        REQUIRE( sample.has_infinite_charges() );
    } else {
        REQUIRE( stack.size() == 1 );
        source = item_location( map_cursor( tile ), &*stack.begin() );
        source->charges = 8;
        source->set_item_temperature( units::from_celsius( 21 ) );
    }
    const item &supply = infinite ? sample : *source;
    REQUIRE( supply.made_of( phase_id::LIQUID ) );
    const int minutes = GENERATE( 30, 50, 90 );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, minutes );
    const auto finish = [&] {
        for( int i = 0; i < 200 && you.activity; ++i ) {
            authority.step( 50ms, {} );
        }
        REQUIRE_FALSE( you.activity );
    };
    const auto reload = [&] {
        authority.prepare_save();
        std::ostringstream saved;
        JsonOut out( saved );
        you.activity.serialize( out );
        player_activity restored;
        restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
        you.activity = std::move( restored );
    };
    liquid_dest_opt dest;
    dest.dest_opt = LD_ITEM;
    you.set_wielded_item( item( itype_id( "jug_plastic" ) ) );
    dest.item_loc = you.get_wielded_item();
    player_activity draft;
    SECTION( "draw three servings and restore the final serving" ) {
        const int limit = prepare_map_transfer( draft, you, here, tile, supply, dest );
        REQUIRE( limit >= 3 );
        if( !infinite ) {
            CHECK( limit == 8 );
        }
        CHECK_FALSE( you.activity );
        CHECK_FALSE( start_map_transfer( you, here, draft, 0 ) );
        CHECK_FALSE( start_map_transfer( you, here, draft, limit + 1 ) );
        CHECK_FALSE( start_tank_transfer( you, here, draft, 3 ) );
        REQUIRE( start_map_transfer( you, here, draft, 3 ) );
        CHECK( you.activity.moves_total == 200 );
        authority.step( 50ms, {} );
        REQUIRE( you.activity );
        CHECK( you.activity.index == 1 );
        CHECK( dest.item_loc->total_contained_volume() == 500_ml );
        reload();
        SECTION( "finish" ) {
            finish();
            CHECK( dest.item_loc->total_contained_volume() == 750_ml );
            if( infinite ) {
                CHECK( here.liquid_from( tile ).has_infinite_charges() );
            } else {
                CHECK( source->charges == 5 );
            }
            return;
        }
        SECTION( "cancel" ) {
            you.cancel_activity();
        }
        SECTION( "out of reach" ) {
            you.setpos( here, origin + tripoint_rel_ms::south_west );
        }
        SECTION( "the site changed while the liquid stayed" ) {
            here.furn_set( tile, furn_str_id( "f_chair" ) );
            here.furn_set( tile, furn_str_id( "f_null" ) );
        }
        finish();
        CHECK( dest.item_loc->total_contained_volume() == 500_ml );
        if( !infinite ) {
            REQUIRE( source );
            CHECK( source->charges == 6 );
        }
    }
    SECTION( "never substitute an infinite source for a lost stack" ) {
        item copied( supply );
        if( !infinite ) {
            CHECK( prepare_map_transfer( draft, you, here, tile, copied, dest ) == 0 );
        }
        REQUIRE( prepare_map_transfer( draft, you, here, tile, supply, dest ) > 0 );
        here.ter_set( tile, ter_str_id( "t_floor" ) );
        here.ter_set( tile, terrain );
        CHECK_FALSE( start_map_transfer( you, here, draft, 1 ) );
        CHECK( dest.item_loc->empty() );
    }
    SECTION( "a measured keg destination" ) {
        dest.dest_opt = LD_KEG;
        dest.pos = other;
        REQUIRE( prepare_map_transfer( draft, you, here, tile, supply, dest ) >= 3 );
        SECTION( "replacement while the amount menu is open" ) {
            here.furn_set( other, furn_str_id( "f_null" ) );
            here.furn_set( other, furn_str_id( "f_wood_keg" ) );
            CHECK_FALSE( start_map_transfer( you, here, draft, 3 ) );
            CHECK( here.i_at( other ).empty() );
        }
        SECTION( "finish" ) {
            REQUIRE( start_map_transfer( you, here, draft, 3 ) );
            finish();
            REQUIRE( here.i_at( other ).size() == 1 );
            CHECK( here.i_at( other ).only_item().charges == 3 );
        }
    }
    SECTION( "the selected vehicle tank must still be available" ) {
        vehicle *car = here.add_vehicle( vproto_id( "none" ), origin + tripoint_rel_ms::north,
                                         0_degrees, 0, 0, false );
        REQUIRE( car );
        on_out_of_scope cleanup( [] { clear_vehicles(); } );
        REQUIRE( car->install_part( here, point_rel_ms::zero, vpart_id( "frame" ) ) >= 0 );
        const int tank = car->install_part( here, point_rel_ms::zero, vpart_id( "tank_test" ) );
        REQUIRE( tank >= 0 );
        car->refresh();
        here.rebuild_vehicle_level_caches();
        here.build_map_cache( 0, true );
        authority.prepare_save();
        REQUIRE( car->realtime_entity_id != 0 );
        REQUIRE( ensure_part_identity( *car, tank ) );
        dest.dest_opt = LD_VEH;
        dest.veh = car;
        REQUIRE( prepare_map_transfer( draft, you, here, tile, supply, dest, tank ) >= 3 );
        SECTION( "a new tank in the same slot" ) {
            car->part( tank ).realtime_part_id = ++car->realtime_last_part;
            CHECK_FALSE( start_map_transfer( you, here, draft, 3 ) );
            CHECK( car->part( tank ).ammo_remaining() == 0 );
        }
        SECTION( "complete the last partial batch" ) {
            REQUIRE( start_map_transfer( you, here, draft, 3 ) );
            finish();
            CHECK( car->part( tank ).ammo_remaining() == 3 );
            if( !infinite ) {
                CHECK( source->charges == 5 );
            }
        }
    }
    SECTION( "an infinite source cannot fill bare ground" ) {
        dest.dest_opt = LD_GROUND;
        dest.pos = origin;
        CHECK( ( prepare_map_transfer( draft, you, here, tile, supply, dest ) > 0 ) == !infinite );
    }
    if( infinite ) {
        SECTION( "the drink sample remains tied to the original pump" ) {
            item serving( sample );
            serving.charges = 1;
            player_activity drink{ consume_activity_actor( serving ) };
            drink.placement = here.get_abs( tile );
            drink.str_values = { "realtime_map_drink", "infinite", terrain.str(),
                                 storage_fixture_key( here, tile ), serving.typeId().str() };
            REQUIRE( valid_map_drink( drink, you, here, {}, serving ) );
            here.ter_set( tile, ter_str_id( "t_floor" ) );
            here.ter_set( tile, terrain );
            CHECK_FALSE( valid_map_drink( drink, you, here, {}, serving ) );
        }
    } else {
        SECTION( "consume one serving from the selected stack only on completion" ) {
            REQUIRE( start_map_drink( you, here, tile, source ) );
            CHECK_FALSE( you.activity.can_resume() );
            CHECK( source->charges == 8 );
            reload();
            SECTION( "cancel" ) {
                you.cancel_activity();
                finish();
                CHECK( source->charges == 8 );
            }
            SECTION( "complete" ) {
                finish();
                CHECK( source->charges == 7 );
            }
            SECTION( "replace the stack" ) {
                source.remove_item();
                here.add_item( tile, item( itype_id( "water_clean" ), calendar::turn, 8 ) );
                finish();
                CHECK( here.i_at( tile ).only_item().charges == 8 );
            }
        }
    }
}

TEST_CASE( "realtime_liquid_tracks_both_endpoints", "[realtime_native][realtime_single_work]" )
{
    using namespace realtime;
    const int minutes = GENERATE( 30, 50, 90 );
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    restore_on_out_of_scope restore_temperature( get_weather().forced_temperature );
    get_weather().forced_temperature = units::from_celsius( 21 );
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    const auto site = origin + tripoint_rel_ms::east;
    you.setpos( here, origin );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, minutes );
    const itype_id water( "water_clean" );
    const itype_id jug( "jug_plastic" );
    auto other = here.add_item_or_charges_ret_loc( site, item( itype_id( "rock" ) ) );
    auto source = here.add_item_or_charges_ret_loc( site, item( water, calendar::turn, 8 ) );
    REQUIRE( other );
    REQUIRE( source );
    source->set_item_temperature( units::from_celsius( 21 ) );
    REQUIRE( source->made_of( phase_id::LIQUID ) );
    you.set_wielded_item( item( jug ) );
    liquid_dest_opt dest;
    dest.dest_opt = LD_ITEM;
    dest.item_loc = you.get_wielded_item();
    REQUIRE( liquid_handler::perform_liquid_transfer( source, dest ) );
    other.remove_item();
    authority.step( 50ms, {} );
    REQUIRE( you.activity );
    CHECK( source->charges == 6 );
    CHECK( dest.item_loc->total_contained_volume() == 500_ml );
    CHECK( authority.estimated_activity_time() == 100ms );
    SECTION( "resume after the source changes stack index" ) {
        std::ostringstream saved;
        JsonOut out( saved );
        you.activity.serialize( out );
        player_activity restored;
        restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
        you.activity = restored;
        authority.step( 50ms, {} );
        REQUIRE( source );
        CHECK( source->charges == 4 );
        authority.step( 50ms, {} );
        CHECK_FALSE( source );
        CHECK( dest.item_loc->total_contained_volume() == 2000_ml );
    }
    SECTION( "replacement of the same type is not the original source" ) {
        source.remove_item();
        auto replacement = here.add_item_or_charges_ret_loc( site, item( water, calendar::turn, 8 ) );
        authority.step( 50ms, {} );
        REQUIRE( replacement );
        CHECK( replacement->charges == 8 );
        CHECK( dest.item_loc->total_contained_volume() == 500_ml );
    }
    SECTION( "replacing the jug cancels before another debit" ) {
        dest.item_loc.remove_item();
        you.set_wielded_item( item( jug ) );
        authority.step( 50ms, {} );
        CHECK( source->charges == 6 );
        CHECK( you.get_wielded_item()->total_contained_volume() == 0_ml );
    }
    CHECK_FALSE( you.activity );
}

TEST_CASE( "realtime_milk_refill_tracks_daily_boundaries", "[realtime_native][calendar][milk]" )
{
    restore_on_out_of_scope restore_calendar( calendar::turn );
    calendar::turn = calendar::turn_zero + 1_days;
    monster cow( mtype_id( "mon_cow" ) );
    const itype_id milk( "milk_raw" );
    const itype_id legacy( "milk" );
    const itype_id unrelated( "apple" );
    cow.ammo.clear();
    cow.ammo[legacy] = 1;
    cow.ammo[unrelated] = 2;
    const time_point due = calendar::turn + 1_days;
    cow.refill_udders( due - 1_seconds );
    CHECK( cow.ammo.count( legacy ) == 0 );
    REQUIRE( cow.ammo.at( milk ) == 1 );
    SECTION( "late frame records the boundary rather than dispatch time" ) {
        calendar::turn = due + 37_seconds;
        cow.refill_udders( due );
        const int full = cow.ammo.at( milk );
        REQUIRE( full > 1 );
        cow.ammo[milk] = 0;
        cow.refill_udders( due );
        CHECK( cow.ammo.at( milk ) == 0 );
        cow.refill_udders( due + 1_days );
        CHECK( cow.ammo.at( milk ) == full );
    }
    SECTION( "classic retains the strict day comparison" ) {
        calendar::turn = due;
        cow.refill_udders();
        CHECK( cow.ammo.at( milk ) == 1 );
        calendar::turn += 1_seconds;
        cow.refill_udders();
        CHECK( cow.ammo.at( milk ) > 1 );
    }
    CHECK( cow.ammo.at( unrelated ) == 2 );
}

TEST_CASE( "realtime_milking_delivers_only_completed_units",
           "[realtime_native][realtime_single_work]" )
{
    using namespace realtime;
    const int minutes = GENERATE( 30, 50, 90 );
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    you.setpos( here, origin );
    monster &cow = spawn_test_monster( "mon_cow", origin + tripoint_rel_ms::east );
    cow.friendly = -1;
    const itype_id milk( "milk_raw" );
    const efftype_id tied( "tied" );
    cow.ammo[milk] = 4;
    auto &tracker = get_creature_tracker();
    native_player_simulation authority( *g, here, you, tracker, get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, minutes );
    liquid_dest_opt dest;
    SECTION( "half liter bottle and mid-job save" ) {
        you.set_wielded_item( item( itype_id( "bottle_plastic" ) ) );
        dest.dest_opt = LD_ITEM;
        dest.item_loc = you.get_wielded_item();
        REQUIRE( milk_activity_actor::start_realtime( you, cow, dest, here, tracker ) );
        REQUIRE( cow.has_effect( tied ) );
        CHECK( you.activity.moves_total == to_moves<int>( 60_seconds ) );
        CHECK( authority.estimated_activity_time() == 2100ms );
        for( int i = 0; i < 20; ++i ) {
            authority.step( 50ms, {} );
        }
        REQUIRE( cow.ammo[milk] == 4 );
        authority.step( 50ms, {} );
        REQUIRE( cow.ammo[milk] == 3 );
        CHECK( dest.item_loc->total_contained_volume() == 250_ml );
        REQUIRE( you.activity );
        std::ostringstream saved;
        JsonOut out( saved );
        you.activity.serialize( out );
        player_activity restored;
        restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
        you.activity = restored;
        for( int i = 0; i < 21; ++i ) {
            authority.step( 50ms, {} );
        }
        CHECK_FALSE( you.activity );
        CHECK_FALSE( cow.has_effect( tied ) );
        CHECK( cow.ammo[milk] == 2 );
        CHECK( dest.item_loc->total_contained_volume() == 500_ml );
    }
    SECTION( "existing tie and replaced keg" ) {
        cow.add_effect( tied, 1_turns, true );
        dest.dest_opt = LD_KEG;
        dest.pos = origin + tripoint_rel_ms::north;
        here.furn_set( dest.pos, furn_str_id( "f_wood_keg" ) );
        REQUIRE( milk_activity_actor::start_realtime( you, cow, dest, here, tracker ) );
        for( int i = 0; i < 21; ++i ) {
            authority.step( 50ms, {} );
        }
        REQUIRE( cow.ammo[milk] == 3 );
        REQUIRE( here.i_at( dest.pos ).size() == 1 );
        CHECK( here.i_at( dest.pos ).begin()->charges == 1 );
        here.furn_set( dest.pos, furn_str_id( "f_chair" ) );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( cow.has_effect( tied ) );
        CHECK( cow.ammo[milk] == 3 );
    }
    SECTION( "lost container before first transfer" ) {
        you.set_wielded_item( item( itype_id( "bottle_plastic" ) ) );
        dest.dest_opt = LD_ITEM;
        dest.item_loc = you.get_wielded_item();
        REQUIRE( milk_activity_actor::start_realtime( you, cow, dest, here, tracker ) );
        dest.item_loc.remove_item();
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK_FALSE( cow.has_effect( tied ) );
        CHECK( cow.ammo[milk] == 4 );
    }
}

TEST_CASE( "realtime_shearing_restores_the_selected_animal_on_a_shared_tile",
           "[realtime_native][realtime_single_work]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time( calendar::turn_zero + 12_hours );
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    const auto site = origin + tripoint_rel_ms::east;
    you.setpos( here, origin );
    you.i_add( item( itype_id( "test_shears" ) ) );
    monster &other = spawn_test_monster( "mon_test_shearable", site );
    monster &chosen = spawn_test_monster( "mon_test_shearable", origin + tripoint_rel_ms::north );
    auto &tracker = get_creature_tracker();
    native_player_simulation authority( *g, here, you, tracker, get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    chosen.setpos( here, site );
    const efftype_id tied( "tied" );
    const efftype_id sheared( "sheared" );
    for( monster *animal : { &other, &chosen } ) {
        animal->friendly = -1;
        animal->add_effect( tied, 1_turns, true );
        REQUIRE( tracker.shared_monster( *animal ) );
    }
    REQUIRE( chosen.pos_abs() == other.pos_abs() );
    player_activity job( shearing_activity_actor( site, true ) );
    REQUIRE( bind_animal_work( job, you, chosen, here, tracker ) );
    you.assign_activity( job );
    REQUIRE( you.activity );
    std::ostringstream saved;
    JsonOut out( saved );
    you.activity.serialize( out );
    player_activity restored;
    restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
    you.activity = restored;
    SECTION( "finish" ) {
        you.activity.moves_left = 1;
        authority.step( 50ms, {} );
        CHECK( chosen.has_effect( sheared ) );
    }
    SECTION( "moved out of range" ) {
        chosen.setpos( here, tripoint_bub_ms( 70, 65, 0 ) );
        authority.step( 50ms, {} );
        CHECK_FALSE( chosen.has_effect( sheared ) );
    }
    SECTION( "manual cancellation" ) {
        you.cancel_activity();
        CHECK_FALSE( chosen.has_effect( sheared ) );
    }
    CHECK_FALSE( you.activity );
    CHECK_FALSE( chosen.has_effect( tied ) );
    CHECK( other.has_effect( tied ) );
    CHECK_FALSE( other.has_effect( sheared ) );
}

TEST_CASE( "realtime_stash_keeps_selected_pet_and_checks_inventory",
           "[realtime_native][realtime_single_work]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    you.setpos( here, origin );
    const auto site = origin + tripoint_rel_ms::east;
    monster &other = spawn_test_monster( "mon_dog", site );
    monster &chosen = spawn_test_monster( "mon_dog", origin + tripoint_rel_ms::north );
    auto &tracker = get_creature_tracker();
    native_player_simulation authority( *g, here, you, tracker, get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    chosen.setpos( here, site );
    for( monster *dog : { &other, &chosen } ) {
        dog->friendly = -1;
        dog->add_effect( efftype_id( "pet" ), 1_turns, true );
        dog->storage_item = cata::make_value<item>( itype_id( "backpack" ) );
    }
    you.set_wielded_item( item( itype_id( "tshirt" ) ) );
    auto shirt = you.get_wielded_item();
    const auto other_count = other.inv.size();
    const auto chosen_count = chosen.inv.size();
    SECTION( "duplicate source is rejected before taking anything" ) {
        CHECK_FALSE( stash_activity_actor::start_realtime( you, chosen, { { shirt, 1 }, { shirt, 1 } },
                     here, tracker ) );
        CHECK( shirt );
        CHECK_FALSE( you.activity );
        return;
    }
    REQUIRE( stash_activity_actor::start_realtime( you, chosen, { { shirt, 1 } }, here, tracker ) );
    REQUIRE( you.activity.id() == activity_id( "ACT_STASH" ) );
    SECTION( "reload resolves the exact animal even if it moved within reach" ) {
        std::ostringstream saved;
        JsonOut out( saved );
        you.activity.serialize( out );
        player_activity restored;
        restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
        you.activity = restored;
        chosen.setpos( here, origin + tripoint_rel_ms::north );
        authority.step( 50ms, {} );
        REQUIRE( chosen.inv.size() == chosen_count + 1 );
        CHECK( chosen.inv.back().typeId() == itype_id( "tshirt" ) );
        CHECK_FALSE( you.get_wielded_item() );
    }
    SECTION( "other pet on the original tile cannot take over" ) {
        chosen.setpos( here, tripoint_bub_ms( 70, 65, 0 ) );
        authority.step( 50ms, {} );
        CHECK( chosen.inv.size() == chosen_count );
        CHECK( you.get_wielded_item() == shirt );
    }
    SECTION( "removed bag leaves the item with the player" ) {
        chosen.storage_item.reset();
        authority.step( 50ms, {} );
        CHECK( chosen.inv.size() == chosen_count );
        CHECK( you.get_wielded_item() == shirt );
    }
    SECTION( "replaced item stays with its owner" ) {
        shirt.remove_item();
        you.set_wielded_item( item( itype_id( "tshirt" ) ) );
        authority.step( 50ms, {} );
        CHECK( chosen.inv.size() == chosen_count );
        CHECK( you.get_wielded_item() );
    }
    CHECK_FALSE( you.activity );
    CHECK( other.inv.size() == other_count );
}

TEST_CASE( "realtime_play_checks_pet_relationship_and_continuous_reach",
           "[realtime_native][realtime_single_work]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    you.setpos( here, origin );
    monster &dog = spawn_test_monster( "mon_dog", origin + tripoint_rel_ms::east );
    dog.friendly = -1;
    dog.add_effect( efftype_id( "pet" ), 1_turns, true );
    auto &tracker = get_creature_tracker();
    native_player_simulation authority( *g, here, you, tracker, get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    player_activity job( play_with_pet_activity_actor( dog.get_name() ) );
    REQUIRE( bind_animal_work( job, you, dog, here, tracker ) );
    you.assign_activity( job );
    REQUIRE( valid_animal_work( you.activity, you, here, tracker ) );
    SECTION( "opposite edges of neighboring tiles" ) {
        you.set_realtime_tile_position( 0.05, 0.5 );
        dog.set_realtime_tile_position( 0.95, 0.5 );
        CHECK_FALSE( valid_animal_work( you.activity, you, here, tracker ) );
        you.set_realtime_tile_position( 0.5, 0.5 );
        you.cancel_activity();
    }
    SECTION( "pet effect expired" ) {
        dog.remove_effect( efftype_id( "pet" ) );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
    }
}

TEST_CASE( "realtime_tent_uses_one_kit_and_preserves_changed_tiles",
           "[realtime_native][realtime_single_work]" )
{
    using namespace realtime;
    const int minutes = GENERATE( 30, 50, 90 );
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    const auto door = origin + tripoint_rel_ms::east;
    const auto center = door + tripoint_rel_ms::east;
    const auto corner = center + tripoint_rel_ms( 1, 1, 0 );
    for( const auto &tile : here.points_in_radius( center, 1 ) ) {
        here.ter_set( tile, ter_str_id( "t_pavement" ) );
    }
    you.setpos( here, origin );
    const itype_id kit_id( "tent_kit" );
    you.set_wielded_item( item( kit_id ) );
    item_location kit = you.get_wielded_item();
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, minutes );
    player_activity job( tent_placement_activity_actor( 120000, tripoint_rel_ms::east, 1,
                         item(), furn_str_id( "f_canvas_wall" ), furn_str_id( "f_groundsheet" ),
                         std::nullopt, furn_str_id( "f_canvas_door" ) ) );
    job.targets = { kit };
    REQUIRE( bind_tent_site( job, here, center, 1 ) );
    you.assign_activity( job );
    REQUIRE( authority.estimated_activity_time() == 41700ms );
    authority.step( 50ms, {} );
    REQUIRE( you.activity );
    REQUIRE( kit );
    CHECK_FALSE( here.has_furn( center ) );
    SECTION( "cancel does not drop a second kit" ) {
        you.cancel_activity();
        CHECK( kit );
        CHECK( here.i_at( door ).empty() );
    }
    SECTION( "remove the kit" ) {
        kit.remove_item();
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK_FALSE( here.has_furn( center ) );
    }
    SECTION( "last tile occupied" ) {
        here.furn_set( corner, furn_str_id( "f_chair" ) );
        you.activity.moves_left = 1;
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( kit );
        CHECK_FALSE( here.has_furn( center ) );
        CHECK( here.furn( corner ) == furn_str_id( "f_chair" ).id() );
    }
    SECTION( "save and complete, then pack" ) {
        std::ostringstream saved;
        JsonOut out( saved );
        you.activity.serialize( out );
        player_activity restored;
        restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
        you.activity = restored;
        you.activity.moves_left = 1;
        authority.step( 50ms, {} );
        REQUIRE_FALSE( you.activity );
        CHECK_FALSE( kit );
        REQUIRE( here.furn( center ) == furn_str_id( "f_groundsheet" ).id() );
        CHECK( here.furn( door ) == furn_str_id( "f_canvas_door" ).id() );
        you.setpos( here, center );
        player_activity pack( tent_deconstruct_activity_actor( 100, 1, center, kit_id ) );
        REQUIRE( bind_tent_site( pack, here, center, 1 ) );
        you.assign_activity( pack );
        const bool changed = GENERATE( true, false );
        if( changed ) {
            here.furn_set( corner, furn_str_id( "f_chair" ) );
        }
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        if( changed ) {
            CHECK( here.furn( corner ) == furn_str_id( "f_chair" ).id() );
            CHECK( here.has_furn( center ) );
            CHECK( here.i_at( center ).empty() );
        } else {
            CHECK_FALSE( here.has_furn( center ) );
            REQUIRE( here.i_at( center ).size() == 1 );
            CHECK( here.i_at( center ).begin()->typeId() == kit_id );
        }
    }
}

TEST_CASE( "realtime_cable_follow_up_is_delivered_once_outside_the_step",
           "[realtime_native][realtime_single_work]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    item cord( itype_id( "long_extension_cable" ) );
    you.wield( cord );
    item_location source = you.get_wielded_item();
    REQUIRE( source );
    source->link().length = item::LINK_RESPOOL_THRESHOLD + 2;
    source->link().source = link_state::needs_reeling;
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    you.assign_activity( invoke_item_activity_actor( source, "link_up" ) );
    you.activity.auto_resume = true;
    you.assign_activity( reel_cable_activity_actor( 400, source ) );
    authority.step( 50ms, {} );
    CHECK_FALSE( authority.take_link_request( false ) );
    REQUIRE( source->link_length() == -1 );
    SECTION( "cancel while reeling" ) {
        you.cancel_activity();
        you.resume_backlog_activity();
        CHECK_FALSE( you.activity );
        CHECK_FALSE( authority.take_link_request( false ) );
        CHECK( source->link_length() == -1 );
    }
    SECTION( "finish" ) {
        const bool interrupted = GENERATE( false, true );
        authority.step( 50ms, {} );
        authority.step( 50ms, {} );
        REQUIRE( source->link_length() != -1 );
        REQUIRE( you.activity.id().str() == "ACT_INVOKE_ITEM" );
        const auto request = authority.take_link_request( interrupted );
        CHECK( request.has_value() == !interrupted );
        if( request ) {
            CHECK( *request == source );
        }
        CHECK_FALSE( authority.take_link_request( false ) );
        CHECK_FALSE( you.activity );
    }
}

TEST_CASE( "realtime_lock_work_stops_if_the_door_changes",
           "[realtime_native][realtime_single_work]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    const auto site = origin + tripoint_rel_ms::east;
    you.setpos( here, origin );
    here.ter_set( site, ter_str_id( "t_door_locked" ) );
    item picks( itype_id( "picklocks" ) );
    you.wield( picks );
    item_location tool = you.get_wielded_item();
    REQUIRE( tool );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    you.assign_activity( lockpick_activity_actor::use_item( 500, tool, here.get_abs( site ) ) );
    REQUIRE( you.activity );
    authority.step( 50ms, {} );
    REQUIRE( you.activity );
    CHECK( you.activity.moves_left < 500 );
    here.ter_set( site, ter_str_id( "t_door_locked_peep" ) );
    authority.step( 50ms, {} );
    CHECK_FALSE( you.activity );
    CHECK( here.ter( site ) == ter_str_id( "t_door_locked_peep" ).id() );
}

TEST_CASE( "realtime_lumber_keeps_original_log_until_completion",
           "[realtime_native][realtime_single_work]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    you.setpos( here, origin );
    item saw( itype_id( "test_hacksaw" ) );
    you.wield( saw );
    item_location tool = you.get_wielded_item();
    REQUIRE( tool );
    item_location log = here.add_item_or_charges_ret_loc( origin, item( itype_id( "log" ) ) );
    REQUIRE( log );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const bool prepaid = GENERATE( false, true );
    if( prepaid ) {
        // A legacy job consumed its log before assignment. Leave the other log alone.
        you.assign_activity( chop_planks_activity_actor( to_moves<int>( 20_minutes ) ) );
        you.activity.placement = here.get_abs( origin );
        you.activity.moves_left = 1;
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( log );
        return;
    }
    REQUIRE( iuse::lumber( &you, &*tool, origin ).has_value() );
    authority.step( 50ms, {} );
    REQUIRE( you.activity );
    REQUIRE( log );
    SECTION( "cancel" ) {
        you.cancel_activity();
        authority.step( 50ms, {} );
        CHECK( log );
    }
    SECTION( "finish" ) {
        you.activity.moves_left = 1;
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK_FALSE( log );
    }
    SECTION( "replacement is not consumed" ) {
        log.remove_item();
        item_location other = here.add_item_or_charges_ret_loc( origin, item( itype_id( "log" ) ) );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( other );
    }
}

TEST_CASE( "realtime_cutting_ticks_once_per_work_second",
           "[realtime_native][realtime_single_work]" )
{
    using namespace realtime;
    const int minutes = GENERATE( 30, 50, 90 );
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    const auto site = origin + tripoint_rel_ms::east;
    you.setpos( here, origin );
    const furn_str_id original( "test_f_boltcut2" );
    here.furn_set( site, original );
    item battery( itype_id( "test_battery_disposable" ) );
    battery.ammo_set( battery.ammo_default(), 8 );
    item cutter( itype_id( "test_boltcutter_elec" ) );
    cutter.put_in( battery, pocket_type::MAGAZINE_WELL );
    you.wield( cutter );
    item_location tool = you.get_wielded_item();
    REQUIRE( tool );
    REQUIRE( tool->ammo_remaining() == 8 );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, minutes );
    you.assign_activity( boltcutting_activity_actor( site, tool ) );
    REQUIRE( authority.estimated_activity_time() == 200ms );
    authority.step( 50ms, {} );
    REQUIRE( you.activity );
    CHECK( tool->ammo_remaining() == 7 );
    SECTION( "finish without charging an extra second" ) {
        authority.step( 50ms, {} );
        authority.step( 50ms, {} );
        CHECK( tool->ammo_remaining() == 4 );
        CHECK( authority.estimated_activity_time() == 50ms );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( tool->ammo_remaining() == 3 );
        CHECK( here.furn( site ) == furn_str_id( "test_f_boltcut1" ).id() );
    }
    SECTION( "replacement cancels before spending power" ) {
        here.furn_set( site, furn_str_id( "f_chair" ) );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( tool->ammo_remaining() == 7 );
        CHECK( here.furn( site ) == furn_str_id( "f_chair" ).id() );
    }
    SECTION( "missing tool" ) {
        tool.remove_item();
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( here.furn( site ) == original.id() );
    }
}

TEST_CASE( "realtime_rubble_work_does_not_remove_replacement_furniture",
           "[realtime_native][realtime_single_work]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    const auto site = origin + tripoint_rel_ms::east;
    you.setpos( here, origin );
    you.set_mutation( trait_id( "BURROW" ) );
    here.furn_set( site, furn_str_id( "f_rubble" ) );
    constexpr player_id player{ 1 };
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player, 30 );
    iexamine::rubble( you, site );
    REQUIRE( you.activity );
    const int before = you.activity.moves_left;
    authority.step( 50ms, {} );
    REQUIRE( you.activity );
    CHECK( you.activity.moves_left < before );
    here.furn_set( site, furn_str_id( "f_chair" ) );
    authority.step( 50ms, {} );
    CHECK_FALSE( you.activity );
    CHECK( here.furn( site ) == furn_str_id( "f_chair" ).id() );
}

TEST_CASE( "realtime_npc_notices_a_visible_monster_before_melee_range",
           "[realtime_npc_response]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    you.setpos( here, origin + tripoint_rel_ms::south );
    npc &person = spawn_npc( origin.xy(), "test_talker" );
    monster &threat = spawn_test_monster( "mon_zombie", origin + tripoint_rel_ms( 10, 0, 0 ) );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    here.build_map_cache( 0, true );
    const bool blocked = GENERATE( false, true );
    if( blocked ) {
        here.ter_set( origin + tripoint_rel_ms( 5, 0, 0 ), ter_str_id( "t_wall" ) );
        here.build_map_cache( 0, true );
    }
    person.regen_ai_cache();
    if( blocked ) {
        CHECK_FALSE( person.sees( here, threat ) );
        CHECK( person.current_target() != &threat );
    } else {
        REQUIRE( person.sees( here, threat ) );
        CHECK( person.current_target() == &threat );
    }
}

TEST_CASE( "realtime_riding_preserves_native_cost_and_shared_pose", "[realtime_native][riding]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms start( 65, 65, 0 );
    const auto east = start + tripoint_rel_ms::east;
    you.setpos( here, start + tripoint_rel_ms::west );
    monster &horse = spawn_test_monster( "mon_horse", start );
    horse.friendly = -1;
    horse.add_effect( efftype_id( "pet" ), 1_turns, true );
    horse.set_realtime_tile_position( 0.4, 0.6 );
    on_out_of_scope cleanup( [&] {
        if( you.is_mounted() ) {
            you.remove_effect( efftype_id( "riding" ) );
            you.mounted_creature = nullptr;
            horse.mounted_player = nullptr;
            horse.remove_effect( efftype_id( "ridden" ) );
        }
        g->set_safe_mode( SAFE_MODE_ON );
    } );
    constexpr player_id player{ 1 };
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player, 30 );
    local_transport transport;
    game_session session( authority, transport );
    you.set_moves( 125 );
    you.mount_creature( horse );
    REQUIRE( you.is_mounted() );
    authority.settle_interaction_moves( 125 );
    REQUIRE( authority.checkpoint().activity_move_credit == -100000 );
    CHECK( you.realtime_tile_position()[0] == Approx( 0.4 ) );
    CHECK( you.realtime_tile_position()[1] == Approx( 0.6 ) );
    session.step( 50ms );
    const auto check_pair = [&] {
        const auto pos = authority.player_position();
        const auto state = authority.snapshot( player, { { { pos.x - 1, pos.y - 1, pos.z },
                { pos.x + 1, pos.y + 1, pos.z } } } );
        const entity_id animal{ horse.realtime_entity_id() };
        const entity_id rider{ you.realtime_entity_id() };
        REQUIRE( animal.value != rider.value );
        REQUIRE( state.entities.count( animal ) );
        REQUIRE( state.entities.count( rider ) );
        CHECK( state.entities.at( animal ).position == pos );
        CHECK( state.entities.at( rider ).position == pos );
        CHECK( horse.pos_abs() == you.pos_abs() );
        CHECK( horse.realtime_tile_position() == you.realtime_tile_position() );
        CHECK( horse.facing == you.facing );
    };
    check_pair();
    SECTION( "mounted navigation uses live terrain and the rider's paired pose" ) {
        const auto destination = east + tripoint_rel_ms::east;
        here.build_map_cache( 0, true );
        REQUIRE( you.sees( here, destination ) );
        SECTION( "a passable chair is avoided during planning" ) {
            here.furn_set( east, furn_str_id( "f_chair" ) );
            CHECK_FALSE( mounted_travel_tile( here, you, here.get_abs( east ) ) );
            authority.start_local_travel( here.get_abs( destination ) );
            REQUIRE( authority.local_travel_active() );
            for( int i = 0; i < 120 && authority.local_travel_active(); ++i ) {
                session.step( 50ms );
                CHECK( you.pos_bub( here ) != east );
                check_pair();
            }
            CHECK_FALSE( authority.local_travel_active() );
            CHECK( you.pos_bub( here ) == destination );
        }
        SECTION( "new obstruction or restraint cancels before moving" ) {
            authority.start_local_travel( here.get_abs( east ) );
            REQUIRE( authority.local_travel_active() );
            const auto before = authority.player_position();
            SECTION( "obstacle" ) {
                here.furn_set( east, furn_str_id( "f_chair" ) );
            }
            SECTION( "restraint" ) {
                horse.add_effect( efftype_id( "tied" ), 1_turns, true );
            }
            session.step( 50ms );
            CHECK_FALSE( authority.local_travel_active() );
            CHECK( authority.player_position() == before );
            check_pair();
        }
        return;
    }
    player_command move;
    move.sequence = 1;
    move.movement.x = 1;
    REQUIRE( session.submit( player, move ) );
    SECTION( "native speed and burden determine the first stride" ) {
        const int cost = you.mounted_move_cost( 50 * here.move_cost( start ), false );
        const auto before = authority.player_position();
        const int stamina = you.get_stamina();
        session.step( 50ms );
        CHECK( authority.player_position().x - before.x ==
               Approx( std::min( 0.5, 0.05 * 2.4375 * you.get_speed() / cost ) ) );
        for( int i = 0; i < 6; ++i ) {
            session.step( 50ms );
            check_pair();
        }
        CHECK( you.pos_bub( here ).x() > start.x() );
        CHECK( you.get_stamina() == stamina );
    }
    SECTION( "a restrained pet cannot be moved by the rider" ) {
        horse.add_effect( efftype_id( "tied" ), 1_turns, true );
        const auto before = authority.player_position();
        session.step( 50ms );
        CHECK( authority.player_position() == before );
        check_pair();
    }
    SECTION( "mountable furniture blocks a horse even when passable on foot" ) {
        here.furn_set( east, furn_str_id( "f_chair" ) );
        REQUIRE( here.passable( east ) );
        REQUIRE( you.mount_obstacle( here, east ) );
        for( int i = 0; i < 6; ++i ) {
            session.step( 50ms );
        }
        CHECK( you.pos_bub( here ) == start );
        check_pair();
    }
    SECTION( "unsuitable mount cannot take the rider into deep water" ) {
        here.ter_set( east, ter_str_id( "t_water_dp" ) );
        for( int i = 0; i < 6; ++i ) {
            session.step( 50ms );
        }
        CHECK_FALSE( authority.take_water_request() );
        CHECK( you.pos_bub( here ) == start );
        check_pair();
    }
    CHECK( you.get_moves() == 125 );
}

TEST_CASE( "realtime_furniture_uses_swept_player_motion", "[realtime_native][furniture]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms start( 65, 65, 0 );
    const auto chair = start + tripoint_rel_ms::east;
    const auto beyond = chair + tripoint_rel_ms::east;
    const furn_str_id wooden( "f_chair" );
    here.furn_set( chair, wooden );
    here.build_map_cache( 0, true );
    you.setpos( here, start );
    you.set_realtime_tile_position( 0.5, 0.5 );
    you.set_moves( 125 );
    you.grab( object_type::FURNITURE, tripoint_rel_ms::east );
    on_out_of_scope cleanup( [&] {
        if( you.activity ) {
            you.cancel_activity();
        }
        you.grab( object_type::NONE );
        g->set_safe_mode( SAFE_MODE_ON );
    } );
    constexpr player_id player{ 1 };
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player, 30 );
    local_transport transport;
    game_session session( authority, transport );
    const auto begin = [&]( int x, int y ) {
        player_command move;
        move.sequence = 1;
        move.movement.x = x;
        move.movement.y = y;
        REQUIRE( session.submit( player, move ) );
        session.step( 50ms );
        REQUIRE( you.activity.id() == activity_id( "ACT_FURNITURE_MOVE" ) );
        REQUIRE( you.pos_bub( here ) == start );
        REQUIRE( here.has_furn( chair ) );
    };
    const auto complete = [&]( bool cancel = false ) {
        player_command idle;
        idle.sequence = 2;
        idle.combat.cancel_pressed = cancel;
        REQUIRE( session.submit( player, idle ) );
        for( int i = 0; i < 40 && you.activity; ++i ) {
            const auto before = authority.player_position();
            session.step( 50ms );
            const auto after = authority.player_position();
            CHECK( std::hypot( after.x - before.x, after.y - before.y ) <= 0.500001 );
        }
        CHECK_FALSE( you.activity );
    };
    SECTION( "a replacement chair cannot inherit an unfinished push" ) {
        begin( 1, 0 );
        here.furn_set( chair, furn_str_id( "f_null" ) );
        here.furn_set( chair, wooden );
        complete();
        CHECK( you.pos_bub( here ) == start );
        CHECK( here.furn( chair ).id() == wooden );
        CHECK_FALSE( here.has_furn( beyond ) );
        CHECK( you.get_grab_type() == object_type::NONE );
    }
    SECTION( "push and follow" ) {
        begin( 1, 0 );
        // The two squares need not have the same revision.
        storage_revision( here, beyond );
        here.furn_set( beyond, wooden );
        here.furn_set( beyond, furn_str_id( "f_null" ) );
        complete();
        CHECK( you.pos_bub( here ) == chair );
        CHECK( here.furn( beyond ).id() == wooden );
        CHECK_FALSE( here.has_furn( chair ) );
        CHECK( you.grab_point == tripoint_rel_ms::east );
    }
    SECTION( "pull after clearing the old tile" ) {
        begin( -1, 0 );
        complete();
        CHECK( you.pos_bub( here ) == start + tripoint_rel_ms::west );
        CHECK( here.furn( start ).id() == wooden );
        CHECK_FALSE( here.has_furn( chair ) );
    }
    SECTION( "holding push keeps the chair one tile ahead with no idle ticks" ) {
        here.set_furniture_turns( chair, 2 );
        begin( 1, 0 );
        player_command keep;
        keep.movement.x = 1;
        keep.sequence = 1;
        const auto end = here.get_abs( beyond + tripoint_rel_ms::east );
        for( int i = 0; i < 80 && you.pos_abs() != end; ++i ) {
            const auto before = authority.player_position();
            ++keep.sequence;
            REQUIRE( session.submit( player, keep ) );
            session.step( 50ms );
            const auto after = authority.player_position();
            CAPTURE( i, before.x, after.x );
            REQUIRE( after.x > before.x );
            CHECK( after.x - before.x <= 0.500001 );
            const auto draw = local_furniture_offsets();
            REQUIRE( draw.size() == 1 );
            CHECK( draw.front().tile.x() + .5 + draw.front().shift[0] == Approx( after.x + 1.0 ) );
            CHECK( here.furn( here.get_bub( draw.front().tile ) ).id() == wooden );
            CHECK( here.furniture_turns( here.get_bub( draw.front().tile ) ) == 2 );
        }
        REQUIRE( you.pos_abs() == end );
        player_command idle;
        idle.sequence = keep.sequence + 1;
        REQUIRE( session.submit( player, idle ) );
        for( int i = 0; i < 20; ++i ) {
            session.step( 50ms );
        }
        CHECK( you.pos_abs() == end );
        CHECK_FALSE( you.activity );
        CHECK( local_furniture_offsets().empty() );
    }
    SECTION( "walk sideways with the chair" ) {
        begin( 0, -1 );
        complete();
        CHECK( you.pos_bub( here ) == start + tripoint_rel_ms::north );
        CHECK( here.furn( chair + tripoint_rel_ms::north ).id() == wooden );
        CHECK( you.grab_point == tripoint_rel_ms::east );
    }
    SECTION( "change direction before committing the push" ) {
        begin( 1, 0 );
        player_command turn;
        turn.sequence = 2;
        turn.movement.y = -1;
        REQUIRE( session.submit( player, turn ) );
        session.step( 50ms );
        player_command idle;
        idle.sequence = 3;
        REQUIRE( session.submit( player, idle ) );
        for( int i = 0; i < 40 && you.activity; ++i ) {
            session.step( 50ms );
        }
        CHECK_FALSE( here.has_furn( beyond ) );
        CHECK( you.pos_bub( here ) == start + tripoint_rel_ms::north );
        CHECK( here.furn( chair + tripoint_rel_ms::north ).id() == wooden );
        CHECK( you.grab_point == tripoint_rel_ms::east );
    }
    SECTION( "the walker also needs space to move sideways" ) {
        begin( 0, -1 );
        here.ter_set( start + tripoint_rel_ms::north, ter_str_id( "t_wall" ) );
        complete();
        CHECK( here.furn( chair ).id() == wooden );
        CHECK( you.pos_bub( here ) == start );
        CHECK( you.get_grab_type() == object_type::FURNITURE );
    }
    SECTION( "walk diagonally away from the chair" ) {
        begin( -1, -1 );
        complete();
        CHECK( you.pos_bub( here ) == start + tripoint_rel_ms::north_west );
        CHECK( here.furn( start + tripoint_rel_ms::north ).id() == wooden );
        CHECK( you.grab_point == tripoint_rel_ms::east );
    }
    SECTION( "cancel before commitment" ) {
        begin( 1, 0 );
        complete( true );
        CHECK( here.furn( chair ).id() == wooden );
        CHECK( you.get_grab_type() == object_type::NONE );
    }
    SECTION( "replaced furniture cannot be pushed" ) {
        begin( 1, 0 );
        here.furn_set( chair, furn_str_id( "f_dresser" ) );
        complete();
        CHECK( here.furn( chair ).id() == furn_str_id( "f_dresser" ) );
        CHECK_FALSE( here.has_furn( beyond ) );
    }
    SECTION( "diagonal move cannot cut a corner" ) {
        begin( 1, -1 );
        here.ter_set( beyond, ter_str_id( "t_wall" ) );
        complete();
        CHECK( here.furn( chair ).id() == wooden );
        CHECK( you.pos_bub( here ) == start );
    }
    SECTION( "blocks an occupied destination without deleting its items" ) {
        begin( 1, 0 );
        const auto rock = here.add_item_or_charges_ret_loc( beyond, item( itype_id( "rock" ) ) );
        complete();
        CHECK( here.furn( chair ).id() == wooden );
        REQUIRE( rock );
        CHECK( rock.pos_bub( here ) == beyond );
    }
    SECTION( "save during a push does not advance the furniture twice" ) {
        begin( 1, 0 );
        player_command idle;
        idle.sequence = 2;
        REQUIRE( session.submit( player, idle ) );
        session.step( 50ms );
        REQUIRE( here.furn( beyond ).id() == wooden );
        REQUIRE( you.activity );
        std::ostringstream saved;
        JsonOut out( saved );
        you.activity.serialize( out );
        player_activity loaded;
        loaded.deserialize( json_loader::from_string( saved.str() ).get_object() );
        you.activity = loaded;
        for( int i = 0; i < 40 && you.activity; ++i ) {
            session.step( 50ms );
        }
        CHECK_FALSE( you.activity );
        CHECK( you.pos_bub( here ) == chair );
        CHECK( here.furn( beyond ).id() == wooden );
        CHECK_FALSE( here.has_furn( beyond + tripoint_rel_ms::east ) );
    }
    SECTION( "dresser contents move exactly once" ) {
        here.furn_set( chair, furn_str_id( "f_dresser" ) );
        here.add_item_or_charges( chair, item( itype_id( "rock" ) ) );
        begin( 1, 0 );
        complete();
        CHECK( here.furn( beyond ).id() == furn_str_id( "f_dresser" ) );
        CHECK( here.i_at( chair ).empty() );
        REQUIRE( here.i_at( beyond ).size() == 1 );
        CHECK( here.i_at( beyond ).begin()->typeId() == itype_id( "rock" ) );
    }
    CHECK( you.get_moves() == 125 );
}

TEST_CASE( "realtime_elevator_rechecks_both_landings_and_preserves_continuous_positions",
           "[realtime_native][elevator]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_avatar();
    clear_npcs();
    clear_map( 0, 1 );
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    REQUIRE( here.supports_zlevels() );
    const tripoint_bub_ms start( 65, 65, 0 );
    const auto panel = start + point::west;
    const auto lower = here.get_abs( start );
    const auto upper = lower + tripoint_rel_ms::above;
    const auto console = here.get_abs( panel );
    const auto omt = project_to<coords::omt>( console );
    const tripoint_abs_omt above( omt.xy(), 1 );
    const auto old_lower = overmap_buffer.ter( omt );
    const auto old_upper = overmap_buffer.ter( above );
    on_out_of_scope restore( [&] {
        overmap_buffer.ter_set( omt, old_lower );
        overmap_buffer.ter_set( above, old_upper );
        if( here.get_abs_sub().z() != 0 ) {
            g->vertical_shift( 0 );
            g->update_map( you, true );
        }
        g->set_safe_mode( SAFE_MODE_ON );
    } );
    overmap_buffer.ter_set( omt, oter_id( "field" ) );
    overmap_buffer.ter_set( above, oter_id( "field" ) );
    for( const int z : { 0, 1 } ) {
        for( int x = -1; x <= 5; ++x ) {
            for( int y = -2; y <= 2; ++y ) {
                const bool cabin = x >= 0 && x < 5 && std::abs( y ) <= 1;
                here.ter_set( start + tripoint_rel_ms( x, y, z ), ter_id( cabin ? "t_elevator" : "t_floor" ) );
            }
        }
        here.ter_set( tripoint_bub_ms( panel.xy(), z ), ter_id( "t_elevator_control" ) );
    }
    you.setpos( here, start );
    you.set_realtime_tile_position( 0.25, 0.65 );
    const auto item_tile = start + point::east;
    const auto dest = item_tile + tripoint_rel_ms::above;
    item &parcel = here.add_item( item_tile, item( itype_id( "rock" ) ) );
    parcel.set_var( "elevator_test", "original" );
    auto original = parcel.get_safe_reference();
    here.add_item( dest, item( itype_id( "rock" ) ) );
    const auto separate = start + tripoint_rel_ms( 0, 3, 0 );
    here.ter_set( separate, ter_id( "t_elevator" ) );
    here.add_item( separate, item( itype_id( "apple" ) ) );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    auto trip = elevator_session::open( you, here, console );
    REQUIRE( trip );
    REQUIRE( trip->serves( 1 ) );
    CHECK_FALSE( trip->travel( 0 ) );
    CHECK_FALSE( trip->travel( 99 ) );
    bool travelled = false;
    SECTION( "the manifest follows the people actually aboard when the choice is made" ) {
        auto &person = spawn_npc( item_tile.xy(), "test_talker" );
        person.set_realtime_tile_position( 0.3, 0.7 );
        monster &dog = spawn_test_monster( "mon_dog", start + point::south );
        dog.set_realtime_tile_position( 0.23, 0.47 );
        const auto npc_id = person.getID();
        const auto before = you.get_moves();
        REQUIRE( trip->travel( 1 ) );
        authority.settle_interaction_moves( before );
        CHECK_FALSE( trip->travel( 1 ) );
        CHECK( you.pos_abs() == upper );
        CHECK( authority.player_position().z == 1 );
        CHECK( authority.player_position().x == Approx( upper.x() + 0.25 ) );
        CHECK( authority.player_position().y == Approx( upper.y() + 0.65 ) );
        CHECK( here.get_abs_sub().z() == 1 );
        REQUIRE( g->find_npc( npc_id ) );
        CHECK( g->find_npc( npc_id )->pos_abs() == upper + point::east );
        CHECK( g->find_npc( npc_id )->realtime_tile_position()[1] == Approx( 0.7 ) );
        CHECK( dog.pos_abs() == upper + point::south );
        CHECK( dog.realtime_tile_position()[0] == Approx( 0.23 ) );
        CHECK_FALSE( original );
        CHECK( here.i_at( here.get_bub( lower + point::east ) ).empty() );
        const auto items = here.i_at( here.get_bub( upper + point::east ) );
        REQUIRE( items.size() == 2 );
        CHECK( std::count_if( items.begin(), items.end(), []( const item &it ) {
            return it.get_var( "elevator_test" ) == "original";
        } ) == 1 );
        CHECK( here.i_at( here.get_bub( lower + tripoint_rel_ms( 0, 3, 0 ) ) ).size() == 1 );
        authority.step( 50ms, {} );
        CHECK( authority.player_position().z == 1 );
        travelled = true;
    }
    SECTION( "a stationary chassis rides the platform without snapping" ) {
        const auto at = start + tripoint_rel_ms( 3, 0, 0 );
        auto *cart = here.add_vehicle( vproto_id( "shopping_cart" ), at, 0_degrees, 0, 0 );
        REQUIRE( cart );
        const auto anchor = cart->pos_abs();
        cart->realtime_pose = vehicle_pose{ anchor.x() + 0.55, anchor.y() + 0.4, 17.0, 0.0 };
        REQUIRE( elevator_footprint( *cart ).size() > 1 );
        REQUIRE( trip->travel( 1 ) );
        CHECK( cart->pos_abs() == anchor + tripoint_rel_ms::above );
        REQUIRE( cart->realtime_pose );
        CHECK( cart->realtime_pose->x == Approx( anchor.x() + 0.55 ) );
        CHECK( cart->realtime_pose->y == Approx( anchor.y() + 0.4 ) );
        CHECK( cart->realtime_pose->heading == Approx( 17.0 ) );
        CHECK_FALSE( here.veh_at( anchor ) );
        REQUIRE( here.veh_at( cart->pos_abs() ) );
        authority.step( 50ms, {} );
        CHECK( authority.player_position().x == Approx( upper.x() + 0.25 ) );
        travelled = true;
    }
    SECTION( "a rotated landing turns the cabin, loose cargo and vehicle together" ) {
        overmap_buffer.ter_set( omt, oter_id( "house_2story_second_north" ) );
        overmap_buffer.ter_set( above, oter_id( "house_2story_second_east" ) );
        const auto corner = here.get_bub( project_to<coords::ms>( omt ) );
        const auto rotated = [&]( const tripoint_bub_ms &p ) {
            return tripoint_bub_ms( ( p.xy() - corner.xy() ).rotate( 1, { SEEX * 2, SEEY * 2 } ) +
                                    corner.xy(), 1 );
        };
        here.ter_set( rotated( panel ), ter_id( "t_elevator_control" ) );
        for( int x = 0; x < 5; ++x ) {
            for( int y = -1; y <= 1; ++y ) {
                here.ter_set( rotated( start + tripoint_rel_ms( x, y, 0 ) ), ter_id( "t_elevator" ) );
            }
        }
        const auto at = start + tripoint_rel_ms( 3, 0, 0 );
        auto *cart = here.add_vehicle( vproto_id( "shopping_cart" ), at, 0_degrees, 0, 0 );
        REQUIRE( cart );
        const auto anchor = cart->pos_abs();
        cart->realtime_pose = vehicle_pose{ anchor.x() + 0.55, anchor.y() + 0.4, 17.0, 0.0 };
        const auto arrival = here.get_abs( rotated( start ) );
        const auto parked = here.get_abs( rotated( at ) );
        const auto cargo = here.get_abs( rotated( item_tile ) );
        auto turn = elevator_session::open( you, here, console );
        REQUIRE( turn );
        REQUIRE( turn->travel( 1 ) );
        CHECK( you.pos_abs() == arrival );
        CHECK( you.realtime_tile_position()[0] == Approx( 0.35 ) );
        CHECK( you.realtime_tile_position()[1] == Approx( 0.25 ) );
        CHECK( cart->pos_abs() == parked );
        REQUIRE( cart->realtime_pose );
        CHECK( cart->realtime_pose->x == Approx( parked.x() + 0.6 ) );
        CHECK( cart->realtime_pose->y == Approx( parked.y() + 0.55 ) );
        CHECK( cart->realtime_pose->heading == Approx( 107.0 ) );
        CHECK_FALSE( original );
        CHECK( here.i_at( here.get_bub( cargo ) ).size() == 1 );
        travelled = true;
    }
    SECTION( "an occupant steps off through a reachable exit" ) {
        monster &other = spawn_test_monster( "mon_dog", dest );
        REQUIRE( trip->travel( 1 ) );
        CHECK( other.posz() == 1 );
        CHECK_FALSE( here.has_flag( ter_furn_flag::TFLAG_ELEVATOR, other.pos_bub( here ) ) );
        travelled = true;
    }
    SECTION( "no exit through a closed wall" ) {
        spawn_test_monster( "mon_dog", dest );
        for( int x = -1; x <= 5; ++x ) {
            for( int y = -2; y <= 2; ++y ) {
                if( ( x == -1 || x == 5 || std::abs( y ) == 2 ) && !( x == -1 && y == 0 ) ) {
                    here.ter_set( start + tripoint_rel_ms( x, y, 1 ), ter_id( "t_wall" ) );
                }
            }
        }
    }
    SECTION( "a new car in the destination prevents departure" ) {
        REQUIRE( here.add_vehicle( vproto_id( "shopping_cart" ), dest, 0_degrees, 0, 0 ) );
    }
    SECTION( "a vehicle overlaps the edge without its centre entering" ) {
        const auto outside = start + tripoint_rel_ms( 5, 0, 0 );
        auto *cart = here.add_vehicle( vproto_id( "shopping_cart" ), outside, 0_degrees, 0, 0 );
        REQUIRE( cart );
        const auto anchor = cart->pos_abs();
        cart->realtime_pose = vehicle_pose{ anchor.x() + 0.2, anchor.y() + 0.5, 0.0, 0.0 };
    }
    SECTION( "a vehicle starts rolling during selection" ) {
        auto *cart = here.add_vehicle( vproto_id( "shopping_cart" ), item_tile, 0_degrees, 0, 0 );
        REQUIRE( cart );
        cart->velocity = 100;
    }
    SECTION( "replaced source controls" ) {
        here.ter_set( panel, ter_id( "t_floor" ) );
        here.ter_set( panel, ter_id( "t_elevator_control" ) );
        CHECK_FALSE( trip->available() );
    }
    SECTION( "a destination platform was rebuilt" ) {
        here.ter_set( dest, ter_id( "t_floor" ) );
        here.ter_set( dest, ter_id( "t_elevator" ) );
    }
    SECTION( "a person cannot operate the elevator after moving away" ) {
        you.setpos( here, item_tile );
        CHECK_FALSE( trip->available() );
    }
    if( !travelled ) {
        CHECK_FALSE( trip->travel( 1 ) );
        CHECK( you.posz() == 0 );
        REQUIRE( original );
        CHECK( here.i_at( item_tile ).size() == 1 );
        CHECK( here.i_at( dest ).size() == 1 );
    }
}

TEST_CASE( "realtime_stairs_sync_position_and_revalidate_haul", "[realtime_native][hauling][stairs]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_avatar();
    clear_map( 0, 1 );
    clear_npcs();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    you.set_realtime_tile_position( 0.75, 0.25 );
    const auto lower = you.pos_abs();
    const auto upper = lower + tripoint_rel_ms::above;
    here.ter_set( here.get_bub( lower ), ter_str_id( "t_stairs_up" ) );
    here.ter_set( here.get_bub( upper ), ter_str_id( "t_stairs_down" ) );
    here.build_map_cache( 0 );
    on_out_of_scope cleanup( [&] {
        you.stop_hauling();
        if( you.pos_abs() == upper ) {
            here.ter_set( here.get_bub( lower ), ter_str_id( "t_stairs_up" ) );
            g->vertical_move( -1, false );
        }
        g->set_safe_mode( SAFE_MODE_ON );
    } );
    auto load = here.add_item_or_charges_ret_loc( here.get_bub( lower ), item( itype_id( "rock" ) ) );
    REQUIRE( load );
    you.start_hauling( { load } );
    REQUIRE( you.is_hauling() );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    you.set_moves( 125 );
    g->vertical_move( 1, false );
    const int cost = 125 - you.get_moves();
    REQUIRE( cost > 0 );
    authority.settle_interaction_moves( 125 );
    REQUIRE( you.pos_abs() == upper );
    CHECK( authority.player_position().z == upper.z() );
    CHECK( authority.player_position().x == Approx( upper.x() + 0.5 ) );
    CHECK( you.realtime_tile_position()[1] == Approx( 0.5 ) );
    CHECK( authority.checkpoint().activity_move_credit == -1000 * cost );
    REQUIRE( you.activity.get_str_value( 1 ) == "stairs" );
    REQUIRE( load );
    SECTION( "removing the departure stairs leaves the load downstairs" ) {
        here.ter_set( here.get_bub( lower ), ter_str_id( "t_floor" ) );
        for( int i = 0; i < 10 && you.activity; ++i ) {
            authority.step( 50ms, {} );
        }
        REQUIRE( load );
        CHECK( load.pos_abs() == lower );
        CHECK_FALSE( you.is_hauling() );
    }
    SECTION( "the same stack can return down the stairs" ) {
        for( int i = 0; i < 10 && you.activity; ++i ) {
            authority.step( 50ms, {} );
        }
        REQUIRE( you.haul_list.size() == 1 );
        CHECK( you.haul_list.front().pos_abs() == upper );
        g->vertical_move( -1, false );
        authority.settle_interaction_moves( 125 );
        REQUIRE( you.pos_abs() == lower );
        CHECK( authority.player_position().z == lower.z() );
        for( int i = 0; i < 10 && you.activity; ++i ) {
            authority.step( 50ms, {} );
        }
        REQUIRE( you.haul_list.size() == 1 );
        CHECK( you.haul_list.front().pos_abs() == lower );
        CHECK( here.i_at( here.get_bub( upper ) ).empty() );
    }
    CHECK_FALSE( you.activity );
    CHECK( you.get_moves() == 125 );
}

TEST_CASE( "realtime_haul_follows_committed_tile_crossings", "[realtime_native][hauling]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope cleanup( [] {
        get_avatar().stop_hauling();
        g->set_safe_mode( SAFE_MODE_ON );
    } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms start( 65, 65, 0 );
    const auto east = start + tripoint_rel_ms::east;
    you.setpos( here, start );
    you.set_moves( 125 );
    auto load = here.add_item_or_charges_ret_loc( start, item( itype_id( "rock" ) ) );
    auto other = here.add_item_or_charges_ret_loc( start, item( itype_id( "stick" ) ) );
    REQUIRE( load );
    REQUIRE( other );
    you.start_hauling( { load } );
    REQUIRE( you.is_hauling() );
    constexpr player_id player{ 1 };
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player, 30 );
    local_transport transport;
    game_session session( authority, transport );
    player_command move;
    move.sequence = 1;
    move.movement.x = 1.0;
    REQUIRE( session.submit( player, move ) );
    const auto before = authority.player_position();
    session.step( 50ms );
    CHECK( authority.player_position().x > before.x );
    REQUIRE( you.pos_bub( here ) == start );
    CHECK_FALSE( you.activity );
    REQUIRE( load );
    for( int i = 0; i < 20 && you.pos_bub( here ) == start; ++i ) {
        session.step( 50ms );
    }
    REQUIRE( you.pos_bub( here ) == east );
    REQUIRE( you.activity.get_str_value( 0 ) == "realtime_haul" );
    REQUIRE( load );
    move.sequence = 2;
    move.movement.x = 0;
    SECTION( "cancel before transfer keeps the original" ) {
        move.combat.cancel_pressed = true;
        REQUIRE( session.submit( player, move ) );
        session.step( 50ms );
        CHECK_FALSE( you.is_hauling() );
        CHECK( load );
        CHECK( here.i_at( east ).empty() );
    }
    SECTION( "a replacement on the source tile is not the selected item" ) {
        load.remove_item();
        auto replacement = here.add_item_or_charges_ret_loc( start, item( itype_id( "rock" ) ) );
        REQUIRE( session.submit( player, move ) );
        session.step( 50ms );
        CHECK_FALSE( you.is_hauling() );
        CHECK( replacement );
        CHECK( here.i_at( east ).empty() );
    }
    SECTION( "only the selected load follows successive crossings" ) {
        REQUIRE( session.submit( player, move ) );
        session.step( 50ms );
        REQUIRE_FALSE( you.activity );
        REQUIRE( you.haul_list.size() == 1 );
        CHECK( you.haul_list.front().pos_abs() == here.get_abs( east ) );
        CHECK_FALSE( load );
        move.sequence = 3;
        move.movement.x = 1;
        REQUIRE( session.submit( player, move ) );
        for( int i = 0; i < 20 && you.pos_bub( here ) == east; ++i ) {
            session.step( 50ms );
        }
        session.step( 50ms );
        REQUIRE( you.pos_bub( here ) == east + tripoint_rel_ms::east );
        REQUIRE( you.haul_list.size() == 1 );
        CHECK( you.haul_list.front().pos_abs() == you.pos_abs() );
        CHECK( here.i_at( east ).empty() );
    }
    CHECK( other );
    CHECK( you.get_moves() == 125 );
}

TEST_CASE( "realtime_personal_achievements", "[personal_achievement]" )
{
    using namespace realtime;
    clear_map();
    clear_avatar();
    auto &host = get_avatar();
    auto &here = get_map();
    const tripoint_bub_ms start( 65, 65, 0 );
    host.setpos( here, start );
    avatar a;
    avatar b;
    int id = 83420;
    for( avatar *who : { &a, &b } ) {
        who->set_body();
        who->normalize();
        who->setID( character_id( ++id ) );
        who->setpos( here, start + ( who == &a ? tripoint::east : tripoint::west ) );
    }
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    REQUIRE( sim.attach_guest( player_id{ 2 }, a, 0 ) );
    REQUIRE( sim.attach_guest( player_id{ 3 }, b, 0 ) );
    const auto before = earned_achievements( host );
    const auto initial = earned_achievements( b );
    const auto kill = []( avatar &who ) {
        get_event_bus().send<event_type::character_kills_monster>( who.getID(), mtype_id( "mon_zombie" ), 1 );
    };
    kill( a );
    const auto earned = earned_achievements( a );
    REQUIRE( earned.size() > initial.size() );
    CHECK( guest_notice( a ) );
    CHECK_FALSE( guest_notice( b ) );
#if defined(TILES) && defined(ENABLE_FP3D)
    for( avatar *viewer : { &a, &b } ) {
        fp3d_multiplayer::inventory_session server;
        fp3d_multiplayer::inventory_snapshot snapshot;
        REQUIRE( snapshot.read( server.handle( *viewer, here, "open" ) ) );
        CHECK( snapshot.earned_achievements == ( viewer == &a ? earned : initial ) );
    }
#endif
    CHECK( earned_achievements( b ) == initial );
    CHECK( earned_achievements( host ) == before );
    sim.detach_guest( player_id{ 2 } );
    std::ostringstream saved;
    JsonOut out( saved );
    a.serialize( out );
    avatar restored;
    restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
    REQUIRE( sim.attach_guest( player_id{ 4 }, restored, 0 ) );
    CHECK( earned_achievements( restored ) == earned );
    kill( b );
    CHECK( earned_achievements( b ) == earned );
    CHECK( earned_achievements( host ) == before );
    sim.detach_guest( player_id{ 3 } );
    sim.detach_guest( player_id{ 4 } );
}

TEST_CASE( "distant_guest_confirms_a_multilevel_hole", "[open_drop]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_avatar();
    clear_map();
    set_time_to_day();
    auto &host = get_avatar();
    auto &here = get_map();
    host.setpos( here, tripoint_bub_ms( 64, 64, 0 ) );
    const bool click = GENERATE( false, true );
    const auto start = host.pos_abs() + point( 82, 0 );
    const auto edge = start + point::east * ( click ? 2 : 1 );
    const auto middle = edge + tripoint::below;
    const auto bottom = middle + tripoint::below;
    auto upper = region_for( here, start );
    auto lower = region_for( here, middle );
    auto floor = region_for( here, bottom );
    REQUIRE( upper );
    REQUIRE( lower );
    REQUIRE( floor );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 83423 ) );
    for( auto *area : { upper.get(), lower.get(), floor.get() } ) {
        const swap_map context( *area );
        const auto center = area == upper.get() ? edge : area == lower.get() ? middle : bottom;
        for( const auto &p : area->points_in_radius( area->get_bub( center ), 3 ) ) {
            area->furn_set( p, furn_id( "f_null" ) );
            area->ter_set( p, ter_id( "t_floor" ) );
        }
        if( center != bottom ) {
            area->ter_set( area->get_bub( center ), ter_id( "t_open_air" ) );
        }
        area->build_map_cache( center.z(), true );
    }
    { // A bashed frame restores its supporting roof without waiting for a reload.
        const swap_map context( *upper );
        const auto frame = upper->get_bub( edge );
        lower->ter_set( lower->get_bub( middle ), ter_id( "t_rock" ) );
        upper->ter_set( frame, ter_id( "t_door_frame" ) );
        upper->destroy( frame );
        CHECK_FALSE( upper->is_open_air( frame ) );
        CHECK( upper->passable( frame ) );
        upper->ter_set( frame, ter_id( "t_open_air" ) );
        lower->ter_set( lower->get_bub( middle ), ter_id( "t_open_air" ) );
    }
    guest.setpos( *upper, upper->get_bub( start ) );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const on_out_of_scope detach( [&] { sim.detach_guest( remote ); } );
    player_command move;
    if( click ) {
        guest.recalc_sight_limits();
        REQUIRE( sim.guest_travel( remote, edge, false ) );
    } else {
        move.movement.x = 1;
    }
    const auto step = [&] {
        ++move.sequence;
        sim.step( 50ms, { { remote, move } } );
    };
    for( int i = 0; i < 50 && !sim.guest_drop_request( remote ); ++i ) {
        step();
    }
    REQUIRE( sim.guest_drop_request( remote ) );
    CHECK( guest.pos_abs() == edge + point::west );
    sim.answer_guest_water( remote, sim.guest_water_request( remote ), true );
    step();
    CHECK( guest.pos_abs() == bottom );
    CHECK( host.posz() == 0 );
    CHECK( sim.guest_map( remote ).inbounds( bottom ) );
}

TEST_CASE( "realtime_confirmed_open_drop", "[open_drop]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map( -2, 0 );
    clear_avatar();
    set_time_to_day();
    auto &host = get_avatar();
    auto &here = get_map();
    const int role = GENERATE( 0, 1, 2 );
    const bool accept = GENERATE( false, true );
    CAPTURE( role, accept );
    const tripoint_bub_ms bank( 65, 65, 0 );
    const auto edge = bank + tripoint::east;
    const auto bottom = edge + tripoint::below;
    const auto goal = here.get_abs( bottom );
    const auto origin = here.get_abs( bank );
    const auto other = bank + tripoint::north * 3;
    const on_out_of_scope reset( [&] {
        if( here.get_abs_sub().z() != 0 ) {
            g->vertical_shift( 0 );
        }
        host.setpos( here, bank );
        g->set_safe_mode( SAFE_MODE_ON );
    } );
    g->set_safe_mode( SAFE_MODE_OFF );
    here.ter_set( edge, ter_str_id( "t_open_air" ) );
    here.ter_set( bottom, ter_str_id( "t_floor" ) );
    host.setpos( here, role == 2 ? other : bank );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 83425 ) );
    guest.setpos( here, role == 2 ? bank : other );
    here.build_map_cache( -1, true );
    here.build_map_cache( 0, true );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    if( role ) {
        REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    }
    const on_out_of_scope detach( [&] {
        if( role ) {
            sim.detach_guest( remote );
        }
    } );
    avatar &walker = role == 2 ? guest : host;
    player_command move;
    move.movement.x = 1;
    bool asked = false;
    for( int i = 0; i < 25 && !asked; ++i ) {
        ++move.sequence;
        sim.step( 50ms, { { role == 2 ? remote : player_id{ 1 }, move } } );
        if( role == 2 && sim.guest_drop_request( remote ) ) {
            sim.answer_guest_water( remote, sim.guest_water_request( remote ), accept );
            asked = true;
        } else if( const auto tile = sim.take_water_request() ) {
            REQUIRE( role != 2 );
            sim.answer_water_request( *tile, accept );
            asked = true;
        }
    }
    REQUIRE( asked );
    REQUIRE( walker.pos_abs() == origin );
    ++move.sequence;
    sim.step( 50ms, { { role == 2 ? remote : player_id{ 1 }, move } } );
    CHECK( walker.pos_abs() == ( accept ? goal : origin ) );
}

TEST_CASE( "realtime_foot_ramps_cross_both_ways", "[realtime_native][foot_ramp]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_avatar();
    clear_map();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    const int role = GENERATE( 0, 1, 2 ); // solo, host with guest, guest
    const std::string prefix = GENERATE( "t_ramp_", "t_sidewalk_ramp_", "t_earth_ramp_",
                                        "t_concrete_ramp_", "t_railroad_ramp_" );
    CAPTURE( role, prefix );
    const tripoint_bub_ms low( 65, 65, 0 );
    const auto high = low + tripoint::east;
    const auto top = high + tripoint::above;
    const auto start = here.get_abs( low );
    const auto landing = here.get_abs( top );
    const auto other = low + tripoint::north * 3;
    const auto spectator = here.get_abs( other );
    const on_out_of_scope reset( [&] {
        if( here.get_abs_sub().z() != 0 ) {
            g->vertical_shift( 0 );
        }
        host.setpos( here, low );
        g->set_safe_mode( SAFE_MODE_ON );
    } );
    here.ter_set( low, ter_str_id( prefix + "up_low" ) );
    here.ter_set( high, ter_str_id( prefix + "up_high" ) );
    here.ter_set( low + tripoint::above, ter_str_id( prefix + "down_low" ) );
    here.ter_set( top, ter_str_id( prefix + "down_high" ) );
    here.ter_set( top + tripoint::east, ter_id( "t_pavement" ) );
    host.setpos( here, role == 2 ? other : low );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 82132 ) );
    guest.setpos( here, role == 2 ? low : other );
    here.build_map_cache( 0, true );
    here.build_map_cache( 1, true );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    if( role ) {
        REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    }
    const on_out_of_scope detach( [&] {
        if( role ) {
            sim.detach_guest( remote );
        }
    } );
    avatar &walker = role == 2 ? guest : host;
    player_command move;
    const auto walk = [&]( int dx, tripoint_abs_ms goal ) {
        move.movement.x = dx;
        for( int i = 0; i < 25 && walker.pos_abs() != goal; ++i ) {
            ++move.sequence;
            sim.step( 50ms, { { role == 2 ? remote : player_id{ 1 }, move } } );
        }
    };
    SECTION( "bridge deck and return" ) {
        walk( 1, landing );
        REQUIRE( walker.pos_abs() == landing );
        CHECK( here.get_abs_sub().z() == ( role == 2 ? 0 : 1 ) );
        if( role ) {
            CHECK( ( role == 2 ? host : guest ).pos_abs() == spectator );
            CHECK( sim.guest_map( remote ).get_abs_sub().z() == guest.posz() );
        }
        walk( 1, landing + tripoint::east );
        REQUIRE( walker.pos_abs() == landing + tripoint::east );
        walk( -1, start );
        CHECK( walker.pos_abs() == start );
        CHECK( here.get_abs_sub().z() == 0 );
    }
    SECTION( "another player occupies the landing" ) {
        avatar blocker;
        blocker.set_body();
        blocker.normalize();
        blocker.setID( character_id( 82133 ) );
        blocker.setpos( here, top );
        REQUIRE( sim.attach_guest( player_id{ 3 }, blocker, 0 ) );
        const on_out_of_scope release( [&] { sim.detach_guest( player_id{ 3 } ); } );
        walk( 1, landing );
        CHECK( walker.pos_abs() == start );
        CHECK( blocker.pos_abs() == landing );
    }
    SECTION( "solid landing blocks the crossing" ) {
        here.ter_set( top, ter_id( "t_wall" ) );
        walk( 1, landing );
        CHECK( walker.pos_abs() == start );
    }
}

TEST_CASE( "realtime_water_entry_requires_a_choice_before_swimming", "[realtime_native][swimming]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms bank( 65, 65, 0 );
    const auto water = bank + tripoint_rel_ms::east;
    here.ter_set( water, ter_str_id( "t_water_dp" ) );
    you.setpos( here, bank );
    you.set_moves( 125 );
    constexpr player_id player{ 1 };
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player, 30 );
    local_transport transport;
    game_session session( authority, transport );
    player_command move;
    move.sequence = 1;
    move.movement.x = 1.0;
    REQUIRE( session.submit( player, move ) );
    std::optional<tripoint_abs_ms> request;
    for( int i = 0; i < 18 && !request; ++i ) {
        session.step( 50ms );
        request = authority.take_water_request();
    }
    REQUIRE( request );
    REQUIRE( *request == here.get_abs( water ) );
    REQUIRE( you.pos_bub( here ) == bank );
    const auto before = authority.player_position();
    SECTION( "declining does not reopen the prompt while holding the key" ) {
        authority.answer_water_request( *request, false );
        session.step( 50ms );
        CHECK_FALSE( authority.take_water_request() );
        CHECK( authority.player_position() == before );
    }
    SECTION( "water entry checks the trap once and never on a declined crossing" ) {
        here.trap_set( water, trap_id( "tr_bubblewrap" ) );
        REQUIRE_FALSE( here.tr_at( water ).is_null() );
        REQUIRE_FALSE( you.knows_trap( water ) );
        const bool accept = GENERATE( true, false );
        authority.answer_water_request( *request, accept );
        session.step( 50ms );
        const bool resolved = here.tr_at( water ).is_null() || you.knows_trap( water );
        CHECK( resolved == accept );
        CHECK( you.pos_bub( here ) == ( accept ? water : bank ) );
        if( accept ) {
            here.remove_trap( water );
            here.trap_set( water, trap_id( "tr_bubblewrap" ) );
            you.add_known_trap( water, trap_id( "tr_null" ).obj() );
            move.sequence++;
            move.movement.x = 0;
            REQUIRE( session.submit( player, move ) );
            session.step( 50ms );
            CHECK_FALSE( here.tr_at( water ).is_null() );
            CHECK_FALSE( you.knows_trap( water ) );
        }
    }
    SECTION( "accepting preserves continuous movement and native move balance" ) {
        authority.answer_water_request( *request, true );
        session.step( 50ms );
        CHECK( you.pos_bub( here ) == water );
        CHECK( authority.player_position().x - before.x <= 0.5 );
        CHECK( you.get_moves() == 125 );
    }
}

TEST_CASE( "realtime_npc_service_uses_fixed_work_time", "[realtime_native][realtime_single_work]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    you.setpos( get_map(), tripoint_bub_ms( 65, 65, 0 ) );
    constexpr player_id player{ 1 };
    const int minutes = GENERATE( 30, 50, 90 );
    native_player_simulation authority( *g, get_map(), you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player, minutes );
    local_transport transport;
    game_session session( authority, transport );
    you.assign_activity( activity_id( "ACT_WAIT_NPC" ), to_moves<int>( 3_seconds ) );
    you.activity.str_values.emplace_back( "Helper" );
    REQUIRE( authority.estimated_activity_time() == 150ms );
    session.step( 50ms );
    session.step( 50ms );
    CHECK( you.activity.moves_left == 100 );
    session.step( 50ms );
    CHECK_FALSE( you.activity );
}

TEST_CASE( "realtime_item_identity_follows_activity_targets_and_stack_changes",
           "[realtime_session][savegame]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_map();
    clear_avatar();
    map &here = get_map();
    avatar &you = get_avatar();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    item bottle( itype_id( "bottle_plastic" ) );
    REQUIRE( bottle.put_in( item( itype_id( "water_clean" ), calendar::turn, 2 ),
                            pocket_type::CONTAINER ).success() );
    you.set_wielded_item( bottle );
    item_location held = you.get_wielded_item();
    REQUIRE( held );
    item_location water( held, &held->only_item() );
    you.activity.targets.push_back( water );
    constexpr player_id player{ 1 };
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player, 30 );
    const entity_id bottle_id{ held->realtime_item_id };
    const entity_id water_id{ water->realtime_item_id };
    REQUIRE( bottle_id.value != 0 );
    REQUIRE( water_id.value != 0 );
    CHECK( bottle_id.value != water_id.value );
    const auto pos = authority.player_position();
    const auto state = authority.snapshot( player, { { { pos.x - 1, pos.y - 1, pos.z },
            { pos.x + 1, pos.y + 1, pos.z } } } );
    REQUIRE( state.entities.count( water_id ) );
    const auto &details = state.entities.at( water_id ).inventory_item;
    REQUIRE( details );
    CHECK( details->quantity == 2 );
    CHECK( details->type_id == "water_clean" );
    CHECK( details->carrier == entity_id{ you.realtime_entity_id() } );
    const auto encode = []( const auto &object ) {
        std::ostringstream saved;
        JsonOut json( saved );
        object.serialize( json );
        return saved.str();
    };
    SECTION( "repeated saves in one tick refresh quantity and retire removed targets" ) {
        water->charges = 1;
        authority.prepare_save();
        const auto nearby = [&]() {
            return authority.snapshot( player, { { { pos.x - 1, pos.y - 1, pos.z },
                    { pos.x + 1, pos.y + 1, pos.z } } } );
        };
        const auto changed = nearby();
        REQUIRE( changed.entities.count( water_id ) );
        REQUIRE( changed.entities.at( water_id ).inventory_item );
        CHECK( changed.entities.at( water_id ).inventory_item->quantity == 1 );
        you.activity.targets.clear();
        authority.prepare_save();
        const auto removed = nearby();
        CHECK( removed.entities.count( water_id ) == 0 );
        CHECK( removed.entities.count( bottle_id ) == 1 );
    }
    SECTION( "a nested target selected between simulation ticks is bound before saving" ) {
        item next( itype_id( "bottle_plastic" ) );
        REQUIRE( next.put_in( item( itype_id( "water_clean" ), calendar::turn, 1 ),
                              pocket_type::CONTAINER ).success() );
        item_location ground = here.add_item_or_charges_ret_loc( you.pos_bub( here ), next );
        REQUIRE( ground );
        item_location contents( ground, &ground->only_item() );
        you.activity.targets.push_back( contents );
        REQUIRE( contents->realtime_item_id == 0 );
        const auto before = authority.time();
        const auto saved = authority.prepare_save();
        REQUIRE( ground->realtime_item_id != 0 );
        REQUIRE( contents->realtime_item_id != 0 );
        CHECK( contents->realtime_item_id != ground->realtime_item_id );
        CHECK( saved.simulation.last_entity >= contents->realtime_item_id );
        CHECK( saved.simulation.last_entity >= ground->realtime_item_id );
        CHECK( encode( contents ).find( "realtime_item_id" ) != std::string::npos );
        CHECK( authority.prepare_save().simulation.last_entity == saved.simulation.last_entity );
        CHECK( authority.time().tick.value == before.tick.value );
        CHECK( authority.time().calendar_elapsed == before.calendar_elapsed );
    }
    SECTION( "a split never duplicates the identity and can be merged again" ) {
        item portion = water->split( 1 );
        CHECK( portion.realtime_item_id == 0 );
        REQUIRE( water->merge_charges( portion ) );
        CHECK( water->realtime_item_id == water_id.value );
    }
    SECTION( "nested target is resolved after loading even if its index changed" ) {
        const auto saved = encode( *held );
        auto location = encode( water );
        const auto key = location.find( "\"idx\"" );
        REQUIRE( key != std::string::npos );
        const auto index = location.find_first_of( "0123456789", key );
        REQUIRE( index != std::string::npos );
        location[index] = '9';
        item restored;
        restored.deserialize( json_loader::from_string( saved ).get_object() );
        CHECK( restored.realtime_item_id == bottle_id.value );
        REQUIRE( restored.only_item().realtime_item_id == water_id.value );
        item_location target;
        target.deserialize( json_loader::from_string( location ).get_object() );
        you.set_wielded_item( restored );
        REQUIRE( target );
        CHECK( target.get_item() == &you.get_wielded_item()->only_item() );
    }
    SECTION( "a different stack in the same slot is never substituted" ) {
        const auto location = encode( water );
        water->realtime_item_id = 0;
        item_location target;
        target.deserialize( json_loader::from_string( location ).get_object() );
        CHECK_FALSE( target );
    }
    SECTION( "classic serialization does not expose the simulation ID" ) {
        get_creature_tracker().set_continuous_projection( false );
        CHECK( encode( *held ).find( "realtime_item_id" ) == std::string::npos );
        CHECK( encode( water ).find( "realtime_item_id" ) == std::string::npos );
    }
}

TEST_CASE( "vehicle_pose_save_respects_world_mode_and_native_collisions",
           "[realtime_vehicle][savegame]" )
{
    creature_tracker &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    on_out_of_scope restore( [&] { tracker.set_continuous_projection( previous ); } );
    tracker.set_continuous_projection( true );
    vehicle car( vproto_id( "car" ) );
    car.face.init( units::from_degrees( 359.75 ) );
    car.move = car.face;
    car.turn_dir = car.face.dir();
    car.realtime_entity_id = 42;
    car.velocity = 100;
    car.realtime_pose = realtime::vehicle_pose{ -10.125, 3.75, -0.25, 100.25 };
    const auto encode = []( const vehicle &veh ) {
        std::ostringstream saved;
        JsonOut out( saved );
        veh.serialize( out );
        return saved.str();
    };
    vehicle loaded( vproto_id( "" ) );
    SECTION( "wrapped heading and fractional speed survive loading" ) {
        loaded.deserialize( json_loader::from_string( encode( car ) ).get_object() );
        REQUIRE( loaded.realtime_pose );
        CHECK( loaded.realtime_entity_id == 42 );
        CHECK( loaded.realtime_pose->x == -10.125 );
        CHECK( loaded.realtime_pose->y == 3.75 );
        CHECK( loaded.realtime_pose->speed == 100.25 );
        CHECK( std::abs( to_degrees( loaded.face.dir() ) - 359.75 ) < 0.001 );
        CHECK( loaded.move.dir() == loaded.face.dir() );
        CHECK( std::abs( std::remainder( to_degrees( loaded.turn_dir - loaded.face.dir() ),
                                         360.0 ) ) < 0.001 );
    }
    SECTION( "a fractional pivot stays on its own tile across a save" ) {
        const auto anchor = car.pos_abs();
        car.realtime_pose->x = anchor.x() + 0.9999999;
        car.realtime_pose->y = anchor.y() + 0.125;
        loaded.deserialize( json_loader::from_string( encode( car ) ).get_object() );
        loaded.sm_pos = car.sm_pos;
        realtime::reconcile_loaded_pose( loaded );
        REQUIRE( loaded.realtime_pose );
        CHECK( loaded.realtime_pose->x == car.realtime_pose->x );
        CHECK( loaded.realtime_pose->y == car.realtime_pose->y );
    }
    SECTION( "legacy pivot rounded to the next tile rebuilds the part offsets" ) {
        const auto anchor = car.pos_abs();
        car.realtime_pose->x = anchor.x() + 1.0;
        car.realtime_pose->y = anchor.y() + 0.625;
        loaded.deserialize( json_loader::from_string( encode( car ) ).get_object() );
        loaded.sm_pos = car.sm_pos;
        realtime::reconcile_loaded_pose( loaded );
        REQUIRE( loaded.realtime_pose );
        CHECK( loaded.realtime_pose->x < anchor.x() + 1.0 );
        CHECK( loaded.realtime_pose->x > anchor.x() + 0.999999 );
        CHECK( loaded.realtime_pose->y == car.realtime_pose->y );
        REQUIRE( loaded.part_count() > 0 );
        const auto &part = loaded.part( 0 );
        CHECK( part.precalc[0] == realtime::project_ground_mount( *loaded.realtime_pose,
                part.mount - loaded.pivot_anchor[0] ) );
    }
    SECTION( "an unrelated anchor cannot restore a stale position" ) {
        loaded.deserialize( json_loader::from_string( encode( car ) ).get_object() );
        loaded.sm_pos = tripoint_abs_sm( -9, 5, 0 );
        realtime::reconcile_loaded_pose( loaded );
        CHECK_FALSE( loaded.realtime_pose );
    }
    SECTION( "ramp part elevation survives mount projection" ) {
        REQUIRE( car.part_count() > 0 );
        car.is_on_ramp = true;
        const auto mount = car.part( 0 ).mount;
        for( int i = 0; i < car.part_count(); ++i ) {
            if( car.part( i ).mount == mount ) {
                car.part( i ).precalc[0].z() = 1;
            }
        }
        loaded.deserialize( json_loader::from_string( encode( car ) ).get_object() );
        REQUIRE( loaded.is_on_ramp );
        REQUIRE( loaded.part_count() > 0 );
        loaded.precalc_mounts( 0, loaded.face.dir(), loaded.pivot_anchor[0] );
        CHECK( loaded.part( 0 ).precalc[0].z() == 1 );
    }
    SECTION( "only a bound cruise target survives a continuous save" ) {
        car.cruise_velocity = -400;
        car.realtime_cruise_driver = character_id( 42 );
        car.realtime_cruise_controls = car.realtime_last_part = 8;
        const auto saved = encode( car );
        loaded.deserialize( json_loader::from_string( saved ).get_object() );
        CHECK( loaded.cruise_velocity == -400 );
        CHECK( loaded.realtime_cruise_driver == character_id( 42 ) );
        CHECK( loaded.realtime_cruise_controls == 8 );
        loaded.stop( get_map() );
        CHECK( loaded.cruise_velocity == 0 );
        CHECK( loaded.realtime_cruise_controls == 0 );
        car.realtime_cruise_controls = 0;
        loaded.deserialize( json_loader::from_string( encode( car ) ).get_object() );
        CHECK( loaded.cruise_velocity == 0 );
        CHECK_FALSE( loaded.realtime_cruise_driver.is_valid() );
        tracker.set_continuous_projection( false );
        loaded.deserialize( json_loader::from_string( saved ).get_object() );
        CHECK( loaded.cruise_velocity == -400 );
        CHECK( loaded.realtime_cruise_controls == 0 );
        CHECK( encode( loaded ).find( "realtime_cruise" ) == std::string::npos );
    }
    SECTION( "native stop clears continuous coasting immediately" ) {
        car.stop( get_map() );
        REQUIRE( car.realtime_pose );
        CHECK( car.realtime_pose->speed == 0 );
        CHECK( car.realtime_pose->x == -10.125 );
    }
    SECTION( "a native stop preserves the transform" ) {
        car.velocity = 0;
        loaded.deserialize( json_loader::from_string( encode( car ) ).get_object() );
        REQUIRE( loaded.realtime_pose );
        CHECK( loaded.realtime_pose->speed == 0 );
        CHECK( loaded.realtime_pose->x == -10.125 );
    }
    SECTION( "stale pose cannot override a native turn" ) {
        car.face.init( 90_degrees );
        loaded.deserialize( json_loader::from_string( encode( car ) ).get_object() );
        CHECK_FALSE( loaded.realtime_pose );
        CHECK( loaded.face.dir() == 90_degrees );
    }
    SECTION( "classic saves omit the extension and classic loads ignore it" ) {
        const auto saved = encode( car );
        tracker.set_continuous_projection( false );
        loaded.deserialize( json_loader::from_string( saved ).get_object() );
        CHECK_FALSE( loaded.realtime_pose );
        CHECK( loaded.realtime_entity_id == 0 );
        CHECK( encode( car ).find( "\"realtime_pose\"" ) == std::string::npos );
    }
}

TEST_CASE( "realtime_creature_seconds_preserve_move_ledgers_across_day_lengths",
           "[realtime_native][monster][npc]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_map();
    clear_avatar();
    set_time_to_day();
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    npc &person = spawn_npc( point_bub_ms( 64, 65 ), "test_talker" );
    person.set_moves( 17 );
    person.process_realtime_npc_second( calendar::turn - 48_seconds );
    CHECK( person.get_moves() == 17 );
    monster &zed = spawn_test_monster( "mon_zombie", tripoint_bub_ms( 72, 65, 0 ) );
    zed.set_moves( 13 );
    zed.set_special( "grab", 2 );
    zed.add_effect( efftype_id( "controlled" ), 1_hours );
    const int minutes = GENERATE( 30, 60, 120 );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, minutes );
    for( int step = 1; step <= 40; ++step ) {
        authority.step( 50ms, {} );
        CHECK( zed.special_available( "grab" ) == ( step == 40 ) );
        CHECK( zed.get_moves() == 13 );
        CHECK( person.get_moves() == 17 );
    }
    CHECK( authority.time().action_time == 2000ms );
    CHECK( authority.time().calendar_elapsed == std::chrono::milliseconds( 2880000 / minutes ) );
}

TEST_CASE( "monster_special_recovery_uses_the_world_clock_policy",
           "[realtime][realtime_native][monster][savegame]" )
{
    using namespace std::chrono_literals;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_map();
    set_time_to_day();
    auto &tracker = get_creature_tracker();
    const bool projection = tracker.continuous_projection();
    on_out_of_scope restore( [&] { tracker.set_continuous_projection( projection ); } );
    tracker.set_continuous_projection( true );
    monster source( mtype_id( "mon_zombie" ), tripoint_bub_ms( 65, 65, 0 ) );
    REQUIRE( source.has_special( "grab" ) );
    source.set_special( "grab", 3 );
    source.resume_realtime_actions( 250ms );
    source.realtime_next_decision = 3100ms;
    source.on_unload();
    const auto encode = []( const monster &mon ) {
        std::ostringstream data;
        JsonOut out( data );
        mon.serialize( out );
        return data.str();
    };
    const auto saved = encode( source );
    REQUIRE( saved.find( "realtime_next_status_ms" ) != std::string::npos );
    SECTION( "calendar acceleration cannot skip recovery or charge it twice" ) {
        set_time( calendar::turn + 96_seconds );
        monster loaded;
        loaded.deserialize( json_loader::from_string( saved ).get_object() );
        loaded.on_load();
        REQUIRE_FALSE( loaded.special_available( "grab" ) );
        loaded.resume_realtime_actions( 2450ms );
        CHECK( loaded.realtime_next_decision == 3100ms );
        CHECK( loaded.realtime_next_status == 3250ms );
        CHECK_FALSE( loaded.special_available( "grab" ) );
        loaded.resume_realtime_actions( 2450ms );
        loaded.resume_realtime_actions( 3249ms );
        CHECK_FALSE( loaded.special_available( "grab" ) );
        loaded.resume_realtime_actions( 3250ms );
        CHECK( loaded.special_available( "grab" ) );
        CHECK( loaded.realtime_next_status == 4250ms );
    }
    SECTION( "classic and original realtime turns omit and ignore action deadlines" ) {
        tracker.set_continuous_projection( false );
        CHECK( encode( source ).find( "realtime_next_" ) == std::string::npos );
        monster loaded;
        loaded.deserialize( json_loader::from_string( saved ).get_object() );
        CHECK( loaded.realtime_next_status == 0ms );
        CHECK( loaded.realtime_next_decision == 0ms );
        set_time( calendar::turn + 2_seconds );
        loaded.on_load();
        CHECK_FALSE( loaded.special_available( "grab" ) );
        set_time( calendar::turn + 1_seconds );
        loaded.on_load();
        CHECK( loaded.special_available( "grab" ) );
    }
    SECTION( "a future checkpoint cannot freeze a monster in a fresh simulation" ) {
        source.resume_realtime_actions( 0ms );
        CHECK( source.realtime_next_status == 1000ms );
        CHECK( source.realtime_next_decision == 0ms );
        CHECK_FALSE( source.special_available( "grab" ) );
    }
    SECTION( "disabled specials remain disabled after a long absence" ) {
        source.disable_special( "grab" );
        source.resume_realtime_actions( 24h );
        CHECK_FALSE( source.special_available( "grab" ) );
    }
}

TEST_CASE( "creature_save_keeps_subtile_position_at_tile_edge", "[realtime][savegame]" )
{
    creature_tracker &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    on_out_of_scope restore( [&] { tracker.set_continuous_projection( previous ); } );
    tracker.set_continuous_projection( true );
    monster source( mtype_id( "mon_zombie" ) );
    source.set_realtime_tile_position( 0.9999999, 0.125 );
    std::ostringstream saved;
    JsonOut out( saved );
    const auto precision = saved.precision();
    source.serialize( out );
    CHECK( saved.precision() == precision );
    monster loaded;
    SECTION( "new save" ) {
        loaded.deserialize( json_loader::from_string( saved.str() ).get_object() );
        CHECK( loaded.realtime_tile_position() == source.realtime_tile_position() );
    }
    SECTION( "legacy rounded fraction" ) {
        std::string legacy = saved.str();
        const auto key = legacy.find( "\"realtime_tile_position\"" );
        REQUIRE( key != std::string::npos );
        const auto start = legacy.find( '[', key );
        REQUIRE( start != std::string::npos );
        legacy.replace( start, legacy.find( ']', start ) - start + 1, "[1.000000,0.125]" );
        loaded.deserialize( json_loader::from_string( legacy ).get_object() );
        CHECK( loaded.realtime_tile_position()[0] > 0.999999 );
        CHECK( loaded.realtime_tile_position()[0] < 1.0 );
        CHECK( loaded.realtime_tile_position()[1] == 0.125 );
    }
}

TEST_CASE( "modern_player_needs_use_active_time_at_any_world_day_length",
           "[simulation_mode][realtime_native][realtime_player_status]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    restore_on_out_of_scope restore_temp( get_weather().forced_temperature );
    clear_avatar();
    clear_map();
    set_time_to_day();
    scoped_weather_override clear_weather( WEATHER_CLEAR );
    clear_weather.with_windspeed( 0 );
    get_weather().forced_temperature = units::from_celsius( -10 );
    get_weather().clear_temp_cache();
    auto &here = get_map();
    auto &you = get_avatar();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    you.stomach.empty();
    you.stomach.mod_water( units::from_milliliter( 200 ) );
    you.set_thirst( 100 );
    you.set_pain( 100 );
    you.set_painkiller( 10 );
    const int day_minutes = GENERATE( 25, 50, 90 );
    CAPTURE( day_minutes );
    constexpr player_id player{ 1 };
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player, day_minutes );
    local_transport transport;
    game_session session( authority, transport );
    const time_point before = calendar::turn;
    const int initial_calories = you.get_stored_kcal();
    const bodypart_id torso( "torso" );
    const auto initial_temperature = you.get_part_temp_cur( torso );
    for( int i = 0; i < 200; ++i ) {
        session.step( 50ms );
    }
    CHECK( you.get_part_temp_cur( torso ) < initial_temperature );
    CHECK( you.get_thirst() == 100 );
    CHECK( you.get_pain() == 100 );
    CHECK( you.get_painkiller() == 10 );
    CHECK( you.get_stored_kcal() == initial_calories );
    REQUIRE( you.stomach.status_time() );
    CHECK( *you.stomach.status_time() == time_point::from_turn( 288 ) );
    you.stomach.ate();
    for( int i = 0; i < 20; ++i ) {
        session.step( 50ms );
    }
    CHECK( calendar::turn > before );
    CHECK( you.get_thirst() < 100 );
    // Metabolism has crossed 5 minutes. Medical recovery at 10x has not.
    CHECK( you.get_pain() == 100 );
    CHECK( you.get_painkiller() == 10 );
    CHECK( you.get_stored_kcal() < initial_calories );
    CHECK( you.stomach.time_since_ate() == 28_seconds );
}

TEST_CASE( "realtime_outfit_swap_keeps_both_sets_until_completion",
           "[simulation_mode][realtime_native][armor]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    auto &here = get_map();
    auto &you = get_avatar();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const itype_id storage( "outfit_storage" );
    const itype_id old_layer( "tshirt" );
    const itype_id new_layer( "hat_ball" );
    REQUIRE( you.wear_item( item( old_layer ), false ) );
    item bundle( storage );
    REQUIRE( bundle.put_in( item( new_layer ), pocket_type::CONTAINER ).success() );
    you.set_wielded_item( bundle );
    you.set_moves( 125 );
    constexpr player_id player{ 1 };
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player, 50 );
    local_transport transport;
    game_session session( authority, transport );
    auto held = you.get_wielded_item();
    REQUIRE( held );
    iuse::change_outfit( &you, held.get_item(), you.pos_bub() );
    const activity_id swap( "ACT_OUTFIT_SWAP" );
    REQUIRE( you.activity.id() == swap );
    REQUIRE( you.activity.targets.size() == 2 );
    REQUIRE( authority.estimated_activity_time() );
    session.step( 50ms );
    REQUIRE( you.activity.id() == swap );
    CHECK( you.amount_worn( old_layer ) == 1 );
    CHECK( you.amount_worn( new_layer ) == 0 );
    REQUIRE( held );
    CHECK( held->only_item().typeId() == new_layer );
    CHECK( here.i_at( you.pos_bub() ).empty() );
    SECTION( "save mid-swap and finish without charging wear twice" ) {
        const int remaining = you.activity.moves_left;
        std::ostringstream saved;
        JsonOut out( saved );
        you.activity.serialize( out );
        player_activity restored;
        restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
        you.activity = restored;
        REQUIRE( dynamic_cast<const outfit_swap_actor *>( you.activity.get_actor() ) );
        CHECK( you.activity.moves_left == remaining );
        for( int i = 0; i < 500 && you.activity; ++i ) {
            session.step( 50ms );
        }
        CHECK_FALSE( you.get_wielded_item() );
        CHECK( you.amount_worn( old_layer ) == 0 );
        CHECK( you.amount_worn( new_layer ) == 1 );
        auto ground = here.i_at( you.pos_bub() );
        REQUIRE( ground.size() == 1 );
        REQUIRE( ground.begin()->typeId() == storage );
        CHECK( ground.begin()->only_item().typeId() == old_layer );
    }
    SECTION( "replace the stored item with another of the same type" ) {
        auto original = you.activity.targets.back();
        REQUIRE( original );
        original.remove_item();
        REQUIRE( held->put_in( item( new_layer ), pocket_type::CONTAINER ).success() );
        session.step( 50ms );
        CHECK( held->only_item().typeId() == new_layer );
        CHECK( you.amount_worn( old_layer ) == 1 );
        CHECK( here.i_at( you.pos_bub() ).empty() );
    }
    SECTION( "cancel before transfer" ) {
        player_command cancel;
        cancel.sequence = 1;
        cancel.combat.cancel_pressed = true;
        REQUIRE( session.submit( player, cancel ) );
        session.step( 50ms );
        CHECK( you.amount_worn( old_layer ) == 1 );
        CHECK( held->only_item().typeId() == new_layer );
        CHECK( here.i_at( you.pos_bub() ).empty() );
    }
    CHECK_FALSE( you.activity );
    CHECK( you.get_moves() == 125 );
}

TEST_CASE( "realtime_armor_picker_waits_for_paid_moves_without_repeating_the_change",
           "[simulation_mode][realtime_native][armor]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    auto &here = get_map();
    auto &you = get_avatar();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    you.set_moves( 125 );
    constexpr player_id player{ 1 };
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player, 50 );
    local_transport transport;
    game_session session( authority, transport );
    CHECK( native_menu_action( ACTION_SORT_ARMOR ) );
    CHECK_FALSE( settings_menu_action( ACTION_SORT_ARMOR ) );
    const activity_id menu( "ACT_ARMOR_LAYERS" );
    you.assign_activity( menu );
    REQUIRE( authority.activity_menu_ready( false ) );
    const itype_id type( "backpack" );
    const auto pack = here.add_item_or_charges_ret_loc( you.pos_bub(), item( type ) );
    REQUIRE( pack );
    const int before = you.get_moves();
    REQUIRE( you.wear( pack ) );
    REQUIRE( you.get_moves() < before );
    you.activity.values = { 2, 0 };
    authority.settle_interaction_moves( before );
    const auto credit = authority.checkpoint().activity_move_credit;
    REQUIRE( credit < 0 );
    REQUIRE_FALSE( authority.activity_menu_ready( false ) );
    SECTION( "interruption dismisses the picker but keeps the cost" ) {
        CHECK_FALSE( authority.activity_menu_ready( true ) );
        CHECK_FALSE( you.activity );
        CHECK( authority.checkpoint().activity_move_credit == credit );
        CHECK_FALSE( authority.can_start_interaction() );
    }
    SECTION( "resume the saved tab when the cost has elapsed" ) {
        std::ostringstream saved;
        JsonOut out( saved );
        you.activity.serialize( out );
        player_activity restored;
        restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
        you.activity = restored;
        const auto start = calendar::turn;
        for( int i = 0; i < 200 && !authority.activity_menu_ready( false ); ++i ) {
            session.step( 50ms );
        }
        CHECK( calendar::turn > start );
        REQUIRE( authority.activity_menu_ready( false ) );
        CHECK( you.activity.id() == menu );
        CHECK( you.activity.get_value( 0 ) == 2 );
        CHECK( authority.checkpoint().activity_move_credit == 0 );
        you.activity.set_to_null();
    }
    CHECK( you.amount_worn( type ) == 1 );
    CHECK( you.get_moves() == before );
}

TEST_CASE( "realtime_consumption_menus_wait_outside_the_step_and_return_after_one_serving",
           "[simulation_mode][realtime_native][food]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    restore_on_out_of_scope restore_temperature( get_weather().forced_temperature );
    get_weather().forced_temperature = units::from_celsius( 21 );
    auto &here = get_map();
    auto &you = get_avatar();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    REQUIRE( you.wear_item( item( itype_id( "backpack" ) ), false ) );
    you.set_thirst( 100 );
    constexpr player_id player{ 1 };
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player, 50 );
    local_transport transport;
    game_session session( authority, transport );
    for( const auto action : { ACTION_EAT, ACTION_OPEN_CONSUME } ) {
        CHECK( native_menu_action( action ) );
        CHECK_FALSE( settings_menu_action( action ) );
    }
    const activity_id menu( GENERATE( "ACT_EAT_MENU", "ACT_CONSUME_FOOD_MENU",
                                     "ACT_CONSUME_DRINK_MENU", "ACT_CONSUME_MEDS_MENU" ) );
    CAPTURE( menu.str() );
    REQUIRE( consume_activity_actor::is_consume_menu( menu ) );
    item_location serving;
    if( menu.str() == "ACT_CONSUME_DRINK_MENU" ) {
        item bottle( itype_id( "bottle_plastic" ) );
        REQUIRE( bottle.put_in( item( itype_id( "water_clean" ), calendar::turn, 2 ),
                                pocket_type::CONTAINER ).success() );
        REQUIRE( bottle.seal() );
        auto container = you.i_add( bottle );
        REQUIRE( container );
        serving = item_location( container, &container->only_item() );
    } else {
        const itype_id kind( menu.str() == "ACT_CONSUME_MEDS_MENU" ? "aspirin" : "apple" );
        serving = you.i_add( item( kind, calendar::turn ) );
    }
    REQUIRE( serving );
    if( serving->has_temperature() ) {
        serving->set_item_temperature( units::from_celsius( 21 ) );
    }
    const auto kind = serving->typeId();
    you.set_moves( 125 );
    you.assign_activity( menu );
    const auto start = calendar::turn;
    session.step( 50ms );
    REQUIRE( calendar::turn > start );
    REQUIRE( you.activity.id() == menu );
    CHECK( authority.activity_menu_ready( false ) );
    CHECK( you.get_moves() == 125 );
    const auto backlog = you.backlog.size();
    const std::vector<int> cursor{ 0, 1, 0 };
    you.activity.values = cursor;
    you.activity.str_values = { kind.str() };
    you.activity.targets = { serving };
    SECTION( "interrupt the picker before selection" ) {
        CHECK_FALSE( authority.activity_menu_ready( true ) );
        CHECK_FALSE( you.activity );
        CHECK( serving );
    }
    SECTION( "cancel the picker" ) {
        avatar_action::eat_or_use( you, item_location() );
        CHECK_FALSE( you.activity );
        CHECK( serving );
    }
    SECTION( "interrupt the serving" ) {
        avatar_action::eat_or_use( you, serving );
        REQUIRE( consume_activity_actor::is_realtime_consumption( you.activity, you ) );
        player_command cancel;
        cancel.sequence = 1;
        cancel.combat.cancel_pressed = true;
        REQUIRE( session.submit( player, cancel ) );
        session.step( 50ms );
        CHECK_FALSE( you.activity );
        CHECK( serving );
    }
    SECTION( "return only after the saved serving completes" ) {
        avatar_action::eat_or_use( you, serving );
        REQUIRE( consume_activity_actor::is_realtime_consumption( you.activity, you ) );
        CHECK( you.last_item == kind );
        std::ostringstream saved;
        JsonOut out( saved );
        you.activity.serialize( out );
        player_activity restored;
        restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
        you.activity = restored;
        for( int i = 0; i < 120 && you.activity.id() == activity_id( "ACT_CONSUME" ); ++i ) {
            session.step( 50ms );
        }
        REQUIRE( you.activity.id() == menu );
        CHECK( you.activity.values == cursor );
        CHECK( you.activity.get_str_value( 0 ) == kind.str() );
        CHECK( you.activity.targets.empty() );
        session.step( 50ms );
        CHECK( you.activity.id() == menu );
        if( menu.str() == "ACT_CONSUME_DRINK_MENU" ) {
            REQUIRE( serving );
            CHECK( serving->charges == 1 );
        } else {
            CHECK_FALSE( serving );
        }
        you.activity.set_to_null();
    }
    CHECK( you.backlog.size() == backlog );
    CHECK( you.get_moves() == 125 );
}

TEST_CASE( "realtime_meal_uses_the_same_real_duration_for_different_world_days",
           "[simulation_mode][realtime_native][food]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    auto &here = get_map();
    auto &you = get_avatar();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    REQUIRE( you.wear_item( item( itype_id( "backpack" ) ), false ) );
    item_location food = you.i_add( item( itype_id( "apple" ), calendar::turn ) );
    REQUIRE( food );
    // Test elapsed work independently of the weather inherited from earlier cases.
    food->set_item_temperature( units::from_celsius( 21 ) );
    REQUIRE_FALSE( food->has_own_flag( flag_id( "FROZEN" ) ) );
    you.set_moves( 125 );
    const int day_minutes = GENERATE( 30, 50, 90 );
    CAPTURE( day_minutes );
    constexpr player_id player{ 1 };
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player, day_minutes );
    local_transport transport;
    game_session session( authority, transport );
    const int duration = to_moves<int>( you.get_consume_time( *food ) );
    consume_activity_actor::start_realtime_consumption( you, food );
    REQUIRE( you.activity );
    REQUIRE( you.activity.moves_left == duration );
    session.step( 50ms );
    REQUIRE( food );
    REQUIRE( you.activity.moves_left == duration - to_moves<int>( 1_seconds ) );
    SECTION( "cancelling keeps the serving" ) {
        player_command stop;
        stop.sequence = 1;
        stop.combat.cancel_pressed = true;
        REQUIRE( session.submit( player, stop ) );
        session.step( 50ms );
        CHECK( food );
    }
    SECTION( "manual movement stops eating before consuming the serving" ) {
        player_command walk;
        walk.sequence = 1;
        walk.movement.x = 1.0;
        REQUIRE( session.submit( player, walk ) );
        session.step( 50ms );
        CHECK( food );
        CHECK_FALSE( you.activity );
    }
    SECTION( "losing the item ends the activity" ) {
        food.remove_item();
        session.step( 50ms );
    }
    SECTION( "a serving that freezes during work must remain uneaten" ) {
        food->set_item_temperature( units::from_kelvin( 240 ) );
        REQUIRE( food->has_own_flag( flag_id( "FROZEN" ) ) );
        for( int i = 0; i < 150 && you.activity; ++i ) {
            session.step( 50ms );
        }
        REQUIRE( food );
        CHECK( food->has_own_flag( flag_id( "FROZEN" ) ) );
    }
    SECTION( "completion removes the serving at the expected step" ) {
        // Every 50 ms advances 1440 ms of work, independently of the calendar.
        const int native_seconds = ( duration + 99 ) / 100;
        const int steps = ( native_seconds * 1000 + 1439 ) / 1440;
        CHECK( authority.estimated_activity_time() == ( steps - 1 ) * 50ms );
        for( int i = 1; i < steps; ++i ) {
            REQUIRE( food );
            REQUIRE( you.activity );
            session.step( 50ms );
        }
        CHECK_FALSE( food );
    }
    CHECK_FALSE( you.activity );
    CHECK( you.get_moves() == 125 );
}

TEST_CASE( "realtime_drink_opens_the_bottle_only_on_completion",
           "[simulation_mode][realtime_native][food]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    auto &here = get_map();
    auto &you = get_avatar();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    you.set_thirst( 100 );
    REQUIRE( you.wear_item( item( itype_id( "backpack" ) ), false ) );
    item bottle( itype_id( "bottle_plastic" ) );
    REQUIRE( bottle.put_in( item( itype_id( "water_clean" ), calendar::turn, 2 ),
                            pocket_type::CONTAINER ).success() );
    REQUIRE( bottle.seal() );
    item_location container = you.i_add( bottle );
    REQUIRE( container );
    item_location water( container, &container->only_item() );
    constexpr player_id player{ 1 };
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player, 30 );
    local_transport transport;
    game_session session( authority, transport );
    consume_activity_actor::start_realtime_consumption( you, water );
    REQUIRE( you.activity );
    const int native_seconds = ( you.activity.moves_left + 99 ) / 100;
    const int steps = ( native_seconds * 1000 + 1439 ) / 1440;
    for( int i = 0; i < steps; ++i ) {
        REQUIRE( water );
        REQUIRE( water.parent_pocket() );
        CHECK( water.parent_pocket()->sealed() );
        CHECK( water->charges == 2 );
        session.step( 50ms );
    }
    CHECK_FALSE( you.activity );
    REQUIRE( container );
    REQUIRE( container->num_item_stacks() == 1 );
    item_location left( container, &container->only_item() );
    CHECK( left->charges == 1 );
    CHECK_FALSE( left.parent_pocket()->sealed() );
}

TEST_CASE( "realtime_self_care_validates_target_and_defers_consumption",
           "[simulation_mode][realtime_native][firstaid]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    auto &here = get_map();
    auto &you = get_avatar();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    REQUIRE( you.wear_item( item( itype_id( "backpack" ) ), false ) );
    constexpr player_id player{ 1 };
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player, 30 );
    local_transport transport;
    game_session session( authority, transport );
    const auto cancel = [&]() {
        player_command stop;
        stop.sequence = 1;
        stop.combat.cancel_pressed = true;
        REQUIRE( session.submit( player, stop ) );
        session.step( 50ms );
    };
    SECTION( "medical actions keep the world running" ) {
        CHECK( native_menu_action( ACTION_MEDICAL ) );
        CHECK( native_menu_action( ACTION_BODYSTATUS ) );
        CHECK_FALSE( settings_menu_action( ACTION_MEDICAL ) );
        CHECK_FALSE( settings_menu_action( ACTION_BODYSTATUS ) );
    }
    SECTION( "medical selection lists the dose, not its parent container" ) {
        const bodypart_str_id arm( "arm_l" );
        you.set_part_hp_cur( arm.id(), you.get_part_hp_max( arm.id() ) / 2 );
        const item_location dressing = you.i_add( item( itype_id( "bandages" ) ) );
        REQUIRE( dressing );
        auto pills = here.add_item_or_charges_ret_loc( you.pos_bub() + tripoint_rel_ms::east,
                     item( itype_id( "aspirin" ) ) );
        REQUIRE( pills );
        here.build_map_cache( 0, true );
        const auto supplies = firstaid_activity_actor::realtime_supplies( you );
        CHECK( std::count( supplies.begin(), supplies.end(), dressing ) == 1 );
        CHECK( std::count( supplies.begin(), supplies.end(), pills ) == 1 );
        for( const auto &loc : supplies ) {
            REQUIRE( loc );
            CHECK( loc->typeId() != itype_id( "backpack" ) );
        }
        pills.remove_item();
        const auto refreshed = firstaid_activity_actor::realtime_supplies( you );
        CHECK( std::none_of( refreshed.begin(), refreshed.end(), []( const item_location &loc ) {
            return loc->typeId() == itype_id( "aspirin" );
        } ) );
        REQUIRE( firstaid_activity_actor::start_realtime( you, dressing, arm ) );
        CHECK( firstaid_activity_actor::realtime_supplies( you ).empty() );
        cancel();
    }
    SECTION( "medical supplies require a reachable reusable tool" ) {
        const itype_id type( "prophylactic_antivenom" );
        auto med = you.i_add( item( type ) );
        REQUIRE( med );
        const auto offered = [&] {
            const auto supplies = firstaid_activity_actor::realtime_supplies( you );
            return std::count( supplies.begin(), supplies.end(), med ) == 1;
        };
        CHECK_FALSE( offered() );
        auto tool = you.i_add( item( itype_id( "syringe" ) ) );
        REQUIRE( tool );
        REQUIRE( offered() );
        consume_activity_actor::start_realtime_consumption( you, med );
        REQUIRE( you.activity.id() == activity_id( "ACT_CONSUME" ) );
        REQUIRE( you.activity.targets.size() == 1 );
        REQUIRE( you.activity.targets.front() == tool );
        const bool replace = GENERATE( false, true );
        if( replace ) {
            tool.remove_item();
            tool = you.i_add( item( itype_id( "syringe" ) ) );
        }
        for( int i = 0; i < 650 && you.activity; ++i ) {
            session.step( 50ms );
        }
        CHECK_FALSE( you.activity );
        CHECK( tool );
        CHECK( static_cast<bool>( med ) == replace );
        CHECK( you.has_effect( efftype_id( "prophylactic_antivenom" ) ) == !replace );
    }
    SECTION( "one medication action uses one fixed work budget" ) {
        item_location med = you.i_add( item( itype_id( "aspirin" ), calendar::turn ) );
        REQUIRE( med );
        REQUIRE( consume_activity_actor::supports_realtime_consumption( *med, "consume_drug" ) );
        CHECK_FALSE( consume_activity_actor::supports_realtime_consumption( *med, "heal" ) );
        const efftype_id effect( "pkill1_nsaid" );
        you.set_moves( 125 );
        consume_activity_actor::start_realtime_consumption( you, med );
        REQUIRE( you.activity );
        REQUIRE( you.activity.moves_left == to_moves<int>( 5_seconds ) );
        session.step( 50ms );
        session.step( 50ms );
        REQUIRE( med );
        REQUIRE_FALSE( you.has_effect( effect ) );
        SECTION( "cancel" ) {
            cancel();
            CHECK( med );
            CHECK_FALSE( you.has_effect( effect ) );
        }
        SECTION( "complete" ) {
            session.step( 50ms );
            CHECK( med );
            session.step( 50ms );
            CHECK_FALSE( med );
            CHECK( you.has_effect( effect ) );
            CHECK( authority.can_start_interaction() );
        }
        CHECK( you.get_moves() == 125 );
    }
    SECTION( "first aid follows the selected wound" ) {
        item_location supply = you.i_add( item( itype_id( "bandages" ) ) );
        REQUIRE( supply );
        REQUIRE_FALSE( consume_activity_actor::supports_realtime_consumption( *supply ) );
        const bodypart_str_id arm( "arm_l" );
        const int full = you.get_part_hp_max( arm.id() );
        you.set_part_hp_cur( arm.id(), full );
        CHECK_FALSE( firstaid_activity_actor::start_realtime( you, supply, arm ) );
        you.set_part_hp_cur( arm.id(), full / 2 );
        REQUIRE( firstaid_activity_actor::start_realtime( you, supply, arm ) );
        session.step( 50ms );
        REQUIRE( supply );
        REQUIRE( you.activity );
        SECTION( "cancel" ) {
            cancel();
            CHECK( supply );
        }
        SECTION( "wound already healed" ) {
            you.set_part_hp_cur( arm.id(), full );
            session.step( 50ms );
            CHECK( supply );
        }
        SECTION( "lost item" ) {
            supply.remove_item();
            session.step( 50ms );
        }
        SECTION( "complete" ) {
            for( int step = 0; step < 100 && you.activity; ++step ) {
                session.step( 50ms );
            }
            CHECK_FALSE( supply );
            CHECK( you.has_effect( efftype_id( "bandaged" ), arm.id() ) );
        }
    }
    CHECK_FALSE( you.activity );
}

TEST_CASE( "realtime_reading_only_identifies_a_book_on_completion",
           "[simulation_mode][realtime_native][reading]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    auto &here = get_map();
    auto &you = get_avatar();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    REQUIRE( you.wear_item( item( itype_id( "backpack" ) ), false ) );
    const itype_id title( "novel_western" );
    you.clear_identified();
    item_location book = you.i_add( item( title ) );
    REQUIRE( book );
    here.build_map_cache( 0, true );
    constexpr player_id player{ 1 };
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player, 30 );
    local_transport transport;
    game_session session( authority, transport );
    you.set_moves( 125 );
    REQUIRE( you.read( book ) );
    REQUIRE( read_activity_actor::is_realtime( you.activity ) );
    REQUIRE( authority.estimated_activity_time() );
    const int duration = you.activity.moves_left;
    session.step( 50ms );
    REQUIRE( you.activity );
    CHECK( you.activity.moves_left < duration );
    CHECK_FALSE( you.has_identified( title ) );
    SECTION( "book removed" ) {
        book.remove_item();
        session.step( 50ms );
        CHECK_FALSE( you.has_identified( title ) );
    }
    SECTION( "manual cancellation" ) {
        player_command cancel;
        cancel.sequence = 1;
        cancel.combat.cancel_pressed = true;
        REQUIRE( session.submit( player, cancel ) );
        session.step( 50ms );
        CHECK_FALSE( you.has_identified( title ) );
        CHECK( book );
    }
    SECTION( "skim then read one chapter" ) {
        you.activity.moves_left = 1;
        session.step( 50ms );
        REQUIRE( you.has_identified( title ) );
        REQUIRE_FALSE( you.activity );
        REQUIRE( you.read( book ) );
        REQUIRE( you.activity.moves_left > duration );
        you.activity.moves_left = 1;
        session.step( 50ms );
        CHECK( book );
    }
    CHECK_FALSE( you.activity );
    CHECK( you.get_moves() == 125 );
}

TEST_CASE( "realtime_robot_control_follows_only_the_selected_entity_in_range",
           "[realtime_native][robot][activity]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    const auto site = origin + tripoint_rel_ms( 6, 0, 0 );
    const auto spare = site + tripoint_rel_ms::north;
    you.setpos( here, origin );
    you.set_skill_level( skill_id( "computer" ), 10 );
    // Use ROBOT, not the separate ROBOT_FLYING species excluded by the native selector.
    monster &other = spawn_test_monster( "mon_grocerybot", site );
    monster &chosen = spawn_test_monster( "mon_grocerybot", spare );
    chosen.friendly = other.friendly = 0;
    auto &tracker = get_creature_tracker();
    constexpr player_id player{ 1 };
    const int minutes = GENERATE( 30, 50, 90 );
    native_player_simulation authority( *g, here, you, tracker, get_weather(),
                                        get_timed_events(), get_scent(), player, minutes );
    on_out_of_scope restore( [&] {
        you.activity = player_activity();
        if( tracker.is_projected_monster_at( here.get_abs( site ), &chosen ) ) {
            chosen.setpos( here, spare );
        }
    } );
    chosen.setpos( here, site );
    chosen.set_realtime_tile_position( 0.2, 0.2 );
    other.set_realtime_tile_position( 0.8, 0.8 );
    chosen.realtime_next_decision = other.realtime_next_decision = authority.time().action_time + 10s;
    REQUIRE( start_robot_control( you, chosen, here, tracker ) );
    REQUIRE( you.activity.id() == activity_id( "ACT_ROBOT_CONTROL" ) );
    REQUIRE( authority.estimated_activity_time() );
    REQUIRE_FALSE( start_robot_control( you, other, here, tracker ) );
    const int total = you.activity.moves_total;
    authority.step( 50ms, {} );
    REQUIRE( you.activity.moves_left > 0 );
    REQUIRE( you.activity.moves_left < total );
    std::ostringstream saved;
    JsonOut out( saved );
    you.activity.serialize( out );
    player_activity restored;
    restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
    REQUIRE( restored.monsters.empty() );
    REQUIRE( restored.moves_left == you.activity.moves_left );
    you.activity = std::move( restored );
    REQUIRE( valid_robot_control( you.activity, you, tracker ) );
    REQUIRE( you.activity.monsters.front().lock().get() == &chosen );
    SECTION( "moving within range does not change the selection" ) {
        chosen.setpos( here, spare );
        REQUIRE( valid_robot_control( you.activity, you, tracker ) );
        for( int i = 0; i < 30 && you.activity; ++i ) {
            authority.step( 50ms, {} );
        }
        CHECK_FALSE( you.activity );
        CHECK( chosen.friendly == -1 );
        CHECK( other.friendly == 0 );
    }
    SECTION( "range uses sub-tile positions" ) {
        chosen.setpos( here, origin + tripoint_rel_ms( 10, 0, 0 ) );
        chosen.set_realtime_tile_position( 0.1, 0.5 );
        REQUIRE( valid_robot_control( you.activity, you, tracker ) );
        chosen.set_realtime_tile_position( 0.9, 0.5 );
    }
    SECTION( "no substitution on a shared tile" ) {
        you.activity.monsters.clear();
        you.activity.str_values[1] = "0";
    }
    SECTION( "the robot is no longer hostile" ) {
        chosen.friendly = -1;
    }
    if( !you.activity ) {
        return;
    }
    REQUIRE_FALSE( valid_robot_control( you.activity, you, tracker ) );
    authority.step( 50ms, {} );
    CHECK_FALSE( you.activity );
    CHECK( other.friendly == 0 );
}

TEST_CASE( "realtime_robot_service_keeps_the_chosen_robot_across_save_and_shared_tiles",
           "[realtime_native][robot][activity]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    const auto site = origin + tripoint_rel_ms::east;
    const auto spare = origin + tripoint_rel_ms::north;
    you.setpos( here, origin );
    const skill_id electronics( "electronics" );
    you.set_skill_level( electronics, 2 );
    you.set_knowledge_level( electronics, 2 );
    monster &other = spawn_test_monster( "mon_manhack", site );
    monster &chosen = spawn_test_monster( "mon_manhack", spare );
    chosen.friendly = other.friendly = -1;
    auto &tracker = get_creature_tracker();
    constexpr player_id player{ 1 };
    const int minutes = GENERATE( 30, 50, 90 );
    native_player_simulation authority( *g, here, you, tracker, get_weather(),
                                        get_timed_events(), get_scent(), player, minutes );
    const auto keep = tracker.shared_monster( chosen );
    REQUIRE( keep );
    on_out_of_scope restore( [&] {
        you.activity = player_activity();
        if( tracker.is_projected_monster_at( here.get_abs( site ), keep.get() ) ) {
            keep->setpos( here, spare );
        }
    } );
    chosen.setpos( here, site );
    chosen.set_realtime_tile_position( 0.4, 0.15 );
    other.realtime_next_decision = authority.time().action_time + 10s;
    const entity_id id{ chosen.realtime_entity_id() };
    const efftype_id docile( "docile" );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    const bool reprogram = GENERATE( false, true );
    REQUIRE( can_service_robot( you, chosen ) );
    REQUIRE( start_robot_work( you, chosen, reprogram, here, tracker ) );
    REQUIRE( you.activity.id() == activity_id( "ACT_DISABLE" ) );
    REQUIRE( authority.estimated_activity_time() );
    const int total = you.activity.moves_total;
    authority.step( 50ms, {} );
    REQUIRE( you.activity.moves_left < total );
    REQUIRE( you.activity.moves_left > 0 );
    std::ostringstream saved;
    JsonOut out( saved );
    you.activity.serialize( out );
    player_activity restored;
    restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
    REQUIRE( restored.monsters.empty() );
    REQUIRE( restored.moves_left == you.activity.moves_left );
    you.activity = std::move( restored );
    REQUIRE( robot_work_target( you.activity, you, here, tracker ) == &chosen );
    SECTION( "commit exactly once" ) {
        for( int i = 0; i < 40 && you.activity; ++i ) {
            authority.step( 50ms, {} );
        }
        CHECK_FALSE( you.activity );
        const auto pos = authority.player_position();
        const auto state = authority.snapshot( player, { { { pos.x - 2, pos.y - 2, pos.z },
                { pos.x + 2, pos.y + 2, pos.z } } } );
        CHECK( state.entities.count( id ) == ( reprogram ? 1 : 0 ) );
        CHECK( tracker.is_projected_monster_at( here.get_abs( site ), &chosen ) == reprogram );
        CHECK( chosen.has_effect( docile ) == reprogram );
        CHECK( tracker.is_projected_monster_at( here.get_abs( site ), &other ) );
        CHECK_FALSE( other.has_effect( docile ) );
        if( !reprogram ) {
            REQUIRE( here.i_at( site ).size() == 1 );
            CHECK( here.i_at( site ).begin()->typeId() == itype_id( "bot_manhack" ) );
        }
        return;
    }
    SECTION( "out of continuous reach while still on the same tile" ) {
        you.set_realtime_tile_position( 0.05, 0.5 );
        chosen.set_realtime_tile_position( 0.95, 0.5 );
    }
    SECTION( "the target moves while its neighbor stays" ) {
        chosen.setpos( here, spare );
    }
    SECTION( "a missing identity is never rebound by tile" ) {
        you.activity.monsters.clear();
        you.activity.str_values[1] = "0";
    }
    SECTION( "skills are lost" ) {
        you.set_knowledge_level( electronics, 0 );
        you.set_skill_level( electronics, 0 );
    }
    SECTION( "command cancelled" ) {
        player_command cancel;
        cancel.sequence = 1;
        cancel.combat.cancel_pressed = true;
        authority.step( 50ms, { { player, cancel } } );
    }
    authority.step( 50ms, {} );
    CHECK_FALSE( you.activity );
    CHECK_FALSE( other.has_effect( docile ) );
    CHECK_FALSE( chosen.has_effect( docile ) );
    CHECK( here.i_at( site ).empty() );
}

TEST_CASE( "realtime_pull_uses_one_action_second_and_a_live_entity_selection",
           "[simulation_mode][realtime_native][mutation]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms start( 65, 65, 0 );
    const auto site = start + tripoint_rel_ms( 4, 0, 0 );
    you.setpos( here, start );
    you.set_realtime_tile_position( 0.75, 0.15 );
    const trait_id ability( GENERATE( "LONG_TONGUE2", "GASTROPOD_EXTREMITY2", "GASTROPOD_EXTREMITY3" ) );
    on_out_of_scope restore( [&] {
        you.activity = player_activity();
        if( you.has_trait( ability ) ) {
            you.unset_mutation( ability );
        }
        you.set_realtime_tile_position( 0.5, 0.5 );
        g->set_safe_mode( SAFE_MODE_ON );
    } );
    you.set_mutation( ability );
    monster &animal = spawn_test_monster( "mon_cat", site );
    animal.set_realtime_tile_position( 0.5, 0.15 );
    here.build_map_cache( 0, true );
    const int minutes = GENERATE( 30, 50, 90 );
    constexpr player_id player{ 1 };
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player, minutes );
    const auto defer_ai = [&]( monster &who ) {
        // New arrivals discard stale decision timers unless the status clock is current.
        who.realtime_next_status = authority.time().action_time + 1s;
        who.realtime_next_decision = authority.time().action_time + 10s;
    };
    defer_ai( animal );
    const entity_id selected{ animal.realtime_entity_id() };
    REQUIRE( selected.value != 0 );
    you.activate_mutation( ability );
    REQUIRE( you.activity.id() == activity_id( "ACT_PULL_CREATURE" ) );
    REQUIRE( authority.estimated_activity_time() == 1s );
    for( int step = 0; step < 10; ++step ) {
        authority.step( 50ms, {} );
    }
    REQUIRE_FALSE( authority.finish_pull( selected ) );
    REQUIRE( authority.estimated_activity_time() == 500ms );
    std::ostringstream data;
    JsonOut out( data );
    you.activity.serialize( out );
    player_activity restored;
    restored.deserialize( json_loader::from_string( data.str() ).get_object() );
    REQUIRE( restored.get_str_value( 0 ) == ability.str() );
    REQUIRE( restored.placement == you.pos_abs() );
    you.activity = restored;
    SECTION( "the mutation was lost before completion" ) {
        you.unset_mutation( ability );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        return;
    }
    SECTION( "manual interruption" ) {
        player_command stop;
        stop.sequence = 1;
        stop.combat.cancel_pressed = true;
        authority.step( 50ms, { { player, stop } } );
        CHECK_FALSE( you.activity );
        return;
    }
    for( int step = 0; step < 9; ++step ) {
        authority.step( 50ms, {} );
    }
    REQUIRE_FALSE( authority.activity_menu_ready( false ) );
    authority.step( 50ms, {} );
    REQUIRE( authority.activity_menu_ready( false ) );
    authority.step( 50ms, {} );
    REQUIRE( authority.pull_ready() );
    const auto candidates = authority.pull_targets();
    REQUIRE( candidates.size() == 1 );
    CHECK( candidates.front().id == selected );
    CHECK( candidates.front().dx == Approx( 3.75 ) );
    SECTION( "one commit updates the collision and native positions" ) {
        REQUIRE( authority.finish_pull( selected ) );
        CHECK_FALSE( authority.finish_pull( selected ) );
        REQUIRE( animal.pos_bub( here ) == start + tripoint_rel_ms::east );
        CHECK( animal.realtime_tile_position()[0] == Approx( 0.75 ) );
        CHECK( animal.has_effect( efftype_id( "stunned" ) ) );
        authority.step( 50ms, {} );
        CHECK( animal.pos_bub( here ) == start + tripoint_rel_ms::east );
    }
    SECTION( "damage closes the selector" ) {
        CHECK_FALSE( authority.activity_menu_ready( true ) );
        CHECK_FALSE( authority.finish_pull( selected ) );
        CHECK( animal.pos_bub( here ) == site );
    }
    SECTION( "the selected creature disappeared" ) {
        g->remove_zombie( animal );
        monster &other = spawn_test_monster( "mon_cat", site );
        defer_ai( other );
        authority.step( 50ms, {} );
        REQUIRE( other.realtime_entity_id() != selected.value );
        CHECK_FALSE( authority.finish_pull( selected ) );
        CHECK( other.pos_bub( here ) == site );
    }
    SECTION( "a second animal on the same tile cannot inherit the selection" ) {
        monster &other = spawn_test_monster( "mon_cat", site + tripoint_rel_ms::north );
        other.setpos( here, site );
        other.set_realtime_tile_position( 0.5, 0.85 );
        defer_ai( other );
        authority.step( 50ms, {} );
        const auto options = authority.pull_targets();
        REQUIRE( options.size() == 2 );
        CHECK_FALSE( options[0].id == options[1].id );
        CHECK( options[0].dy != options[1].dy );
        REQUIRE( authority.finish_pull( selected ) );
        CHECK( animal.pos_bub( here ) == start + tripoint_rel_ms::east );
        CHECK( other.pos_bub( here ) == site );
        CHECK_FALSE( other.has_effect( efftype_id( "stunned" ) ) );
    }
    SECTION( "another body entered the line of pull" ) {
        const auto middle = start + tripoint_rel_ms( 2, 0, 0 );
        monster &other = spawn_test_monster( "mon_cat", middle );
        other.set_realtime_tile_position( 0.5, 0.15 );
        defer_ai( other );
        authority.step( 50ms, {} );
        const auto options = authority.pull_targets();
        REQUIRE( options.size() == 1 );
        CHECK( options.front().id.value == other.realtime_entity_id() );
        CHECK_FALSE( authority.finish_pull( selected ) );
        CHECK( animal.pos_bub( here ) == site );
        CHECK( other.pos_bub( here ) == middle );
    }
    SECTION( "selected creature moved outside its range" ) {
        animal.setpos( here, start + tripoint_rel_ms( 30, 0, 0 ) );
        authority.step( 50ms, {} );
        CHECK_FALSE( authority.finish_pull( selected ) );
    }
    SECTION( "new obstacle" ) {
        here.ter_set( start + tripoint_rel_ms::east, ter_id( "t_wall" ) );
        CHECK_FALSE( authority.finish_pull( selected ) );
        CHECK( animal.pos_bub( here ) == site );
    }
    SECTION( "voluntary cancellation" ) {
        CHECK_FALSE( authority.finish_pull( {} ) );
        CHECK( animal.pos_bub( here ) == site );
    }
    CHECK_FALSE( you.activity );
}

TEST_CASE( "realtime_spellcasting_waits_for_a_single_commit_on_the_action_clock",
           "[simulation_mode][realtime_native][magic]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms origin( 65, 65, 0 );
    you.setpos( here, origin );
    here.build_map_cache( 0, true );
    const int minutes = GENERATE( 30, 90 );
    constexpr player_id player{ 1 };
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player, minutes );
    local_transport transport;
    game_session session( authority, transport );
    REQUIRE( native_menu_action( ACTION_CAST_SPELL ) );
    REQUIRE( native_menu_action( ACTION_RECAST_SPELL ) );
    const spell_id id( "test_spell_kiss" );
    you.magic->set_mana( 500 );
    you.magic->learn_spell( id, you, true );
    REQUIRE( you.cast_spell( you.magic->get_spell( id ), false, std::nullopt ) );
    REQUIRE( valid_spell_cast( you, you.activity ) );
    REQUIRE( you.activity.moves_left == 100 );
    CHECK( authority.estimated_activity_time() == 1000ms );
    session.step( 50ms );
    REQUIRE( you.activity.moves_left == 95 );
    REQUIRE( authority.local_attack_progress() );
    CHECK( *authority.local_attack_progress() == Approx( 0.05f ) );
    CHECK_FALSE( authority.activity_menu_ready( false ) );
    SECTION( "pointer casts bind a visible creature before the timer starts" ) {
        you.cancel_activity();
        const spell_id aimed( "test_spell_pew" );
        you.magic->learn_spell( aimed, you, true );
        spell &sp = you.magic->get_spell( aimed );
        const auto tile = origin + point( 3, 0 );
        CHECK_FALSE( pointer_spell_target( you, sp, tile ) );
        auto &target = spawn_test_monster( "mon_zombie", tile );
        here.build_map_cache( 0, true );
        here.update_visibility_cache( 0 );
        REQUIRE( pointer_spell_target( you, sp, tile ) );
        const auto preview = fp3d_spell_mode::footprint( you, sp, here.get_abs( tile ) );
        REQUIRE( preview.valid );
        REQUIRE( preview.area.size() == 1 );
        CHECK( preview.area.front() == here.get_abs( tile ) );
        CHECK_FALSE( fp3d_spell_mode::footprint( you, sp, here.get_abs( origin ) ).valid );
        REQUIRE( you.cast_spell( sp, false, tile ) );
        you.activity.str_values[1] = "pointer:" + std::to_string( target.realtime_entity_id() );
        CHECK( valid_spell_cast( you, you.activity ) );
        you.activity.str_values[1] = "pointer:" + std::to_string( target.realtime_entity_id() + 1 );
        CHECK_FALSE( valid_spell_cast( you, you.activity ) );
    }
    SECTION( "cancel before the next tick" ) {
        player_command cancel;
        cancel.sequence = 1;
        cancel.combat.cancel_pressed = true;
        REQUIRE( session.submit( player, cancel ) );
        session.step( 50ms );
        CHECK_FALSE( you.activity );
    }
    SECTION( "lost spell" ) {
        you.magic->forget_spell( id );
        session.step( 50ms );
        CHECK_FALSE( you.activity );
    }
    SECTION( "displaced" ) {
        you.setpos( here, origin + tripoint_rel_ms::east );
        CHECK_FALSE( valid_spell_cast( you, you.activity ) );
    }
    SECTION( "invalid saved flags" ) {
        you.activity.values.clear();
        session.step( 50ms );
        CHECK_FALSE( you.activity );
    }
    SECTION( "a targeted spell cannot start a picker in a headless session" ) {
        you.cancel_activity();
        const spell_id aimed( "test_spell_pew" );
        you.magic->learn_spell( aimed, you, true );
        REQUIRE( you.cast_spell( you.magic->get_spell( aimed ), false, std::nullopt ) );
        you.activity.moves_left = 1;
        session.step( 50ms );
        REQUIRE( authority.activity_menu_ready( false ) );
        const int mana = you.magic->available_mana();
        finish_spell_cast( you );
        CHECK( spell_cast_ready( you.activity ) );
        // An out-of-range response is rejected before any charge or XP.
        you.activity.coords.push_back( here.get_abs( tripoint_bub_ms( 90, 65, 0 ) ) );
        finish_spell_cast( you );
        CHECK_FALSE( you.activity );
        CHECK( you.magic->available_mana() == mana );
        CHECK( you.magic->get_spell( aimed ).xp() == 0 );
    }
    SECTION( "waiting for target selection never spends mana" ) {
        you.activity.moves_left = 1;
        session.step( 50ms );
        REQUIRE( authority.activity_menu_ready( false ) );
        const int mana = you.magic->available_mana();
        session.step( 50ms );
        CHECK( you.magic->available_mana() >= mana );
        CHECK( spell_cast_ready( you.activity ) );
        CHECK_FALSE( authority.activity_menu_ready( true ) );
        CHECK_FALSE( you.activity );
    }
    SECTION( "insufficient mana at completion" ) {
        you.activity.moves_left = 1;
        session.step( 50ms );
        REQUIRE( authority.activity_menu_ready( false ) );
        you.magic->set_mana( 0 );
        finish_spell_cast( you );
        CHECK_FALSE( you.activity );
        CHECK( you.magic->available_mana() == 0 );
        CHECK( you.magic->get_spell( id ).xp() == 0 );
    }
    SECTION( "item source is bound across save and is charged only on success" ) {
        you.cancel_activity();
        REQUIRE( you.wear_item( item( itype_id( "backpack" ) ), false ) );
        const itype_id book( "test_live_cast_book" );
        item_location source = you.i_add( item( book ) );
        REQUIRE( source );
        you.invoke_item( source.get_item(), "cast_spell" );
        REQUIRE( valid_spell_cast( you, you.activity ) );
        REQUIRE( you.activity.targets.size() == 1 );
        you.activity.moves_left = 1;
        session.step( 50ms );
        REQUIRE( authority.activity_menu_ready( false ) );
        std::ostringstream saved;
        JsonOut out( saved );
        you.activity.serialize( out );
        player_activity restored;
        restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
        REQUIRE( valid_spell_cast( you, restored ) );
        you.activity = std::move( restored );
        const int mana = you.magic->available_mana();
        const int cost = spell( id ).energy_cost( you );
        REQUIRE( cost > 0 );
        SECTION( "same item" ) {
            finish_spell_cast( you );
            CHECK_FALSE( you.activity );
            CHECK( you.magic->available_mana() == mana - cost );
            finish_spell_cast( you );
            CHECK( you.magic->available_mana() == mana - cost );
        }
        SECTION( "identical replacement" ) {
            source.remove_item();
            REQUIRE( you.i_add( item( book ) ) );
            finish_spell_cast( you );
            CHECK_FALSE( you.activity );
            CHECK( you.magic->available_mana() == mana );
        }
        CHECK( you.magic->get_spell( id ).xp() == 0 );
    }
}

TEST_CASE( "realtime_grooming_defers_the_selected_response_and_consumption",
           "[simulation_mode][realtime_native][activity]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    you.setpos( here, origin );
    REQUIRE( you.wear_item( item( itype_id( "backpack" ) ), false ) );
    here.build_map_cache( 0, true );
    const int minutes = GENERATE( 30, 90 );
    constexpr player_id player{ 1 };
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player, minutes );
    const bool beard = GENERATE( false, true );
    const itype_id kit_type( beard ? "survivor_shavingkit" : "survivor_hairtrimmer" );
    item device( kit_type );
    if( beard ) {
        device.ammo_set( itype_id( "soap" ), 2 );
    }
    item_location kit = you.i_add( device );
    REQUIRE( kit );
    const std::string topic = beard ? "TALK_CUT_YOUR_BEARD" : "TALK_CUT_YOUR_HAIR";
    const trait_id style( beard ? "FACIAL_HAIR_ROYALE" : "hair_buzzcut" );
    REQUIRE_FALSE( you.has_trait( style ) );
    dialogue d( get_talker_for( you ), get_talker_for( std::vector<std::string>{ topic } ) );
    d.gen_responses( talk_topic( topic ) );
    std::string choice;
    for( const talk_response &response : d.responses ) {
        const auto effect = response.debug_info.find( "effect" );
        if( effect != response.debug_info.end() && effect->second.find( style.str() ) != std::string::npos ) {
            choice = effect->second;
            break;
        }
    }
    REQUIRE_FALSE( choice.empty() );
    CHECK_FALSE( start_grooming( you, kit, beard, {} ) );
    CHECK_FALSE( start_grooming( you, kit, beard, "obsolete" ) );
    CHECK_FALSE( start_grooming( you, kit, !beard, choice ) );
    REQUIRE( start_grooming( you, kit, beard, choice ) );
    REQUIRE( valid_grooming( you, you.activity ) );
    const int duration = to_moves<int>( beard ? 5_minutes : 30_minutes );
    REQUIRE( you.activity.moves_left == duration );
    authority.step( 50ms, {} );
    REQUIRE( you.activity.moves_left < duration );
    CHECK_FALSE( you.has_trait( style ) );
    if( beard ) {
        REQUIRE( kit->ammo_remaining() == 2 );
    }

    SECTION( "restore the choice before finishing once" ) {
        std::ostringstream saved;
        JsonOut out( saved );
        you.activity.serialize( out );
        player_activity restored;
        restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
        REQUIRE( valid_grooming( you, restored ) );
        you.activity = std::move( restored );
        you.activity.moves_left = 1;
        authority.step( 50ms, {} );
        REQUIRE_FALSE( you.activity );
        CHECK( you.has_trait( style ) );
        authority.step( 50ms, {} );
        if( beard ) {
            CHECK( kit->ammo_remaining() == 1 );
        }
    }
    SECTION( "a replacement cannot take over the interrupted job" ) {
        kit.remove_item();
        item_location replacement = you.i_add( device );
        REQUIRE( replacement );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK_FALSE( you.has_trait( style ) );
        if( beard ) {
            CHECK( replacement->ammo_remaining() == 2 );
        }
    }
    SECTION( "cancel without paying" ) {
        you.cancel_activity();
        authority.step( 50ms, {} );
        CHECK_FALSE( you.has_trait( style ) );
        if( beard ) {
            CHECK( kit->ammo_remaining() == 2 );
        }
    }
    SECTION( "revalidate the selected effect at completion" ) {
        you.activity.str_values[2] = "obsolete";
        you.activity.moves_left = 1;
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK_FALSE( you.has_trait( style ) );
        if( beard ) {
            CHECK( kit->ammo_remaining() == 2 );
        }
    }
    if( beard ) {
        SECTION( "losing soap interrupts shaving" ) {
            kit->ammo_unset();
            authority.step( 50ms, {} );
            CHECK_FALSE( you.activity );
            CHECK_FALSE( you.has_trait( style ) );
        }
    }
}

TEST_CASE( "realtime_toolmod_installation_rechecks_both_objects",
           "[simulation_mode][realtime_native][activity]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    you.setpos( here, origin );
    REQUIRE( you.wear_item( item( itype_id( "backpack" ) ), false ) );
    here.build_map_cache( 0, true );
    const int minutes = GENERATE( 30, 90 );
    constexpr player_id player{ 1 };
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player, minutes );
    const itype_id flashlight( "flashlight" );
    item_location tool = you.i_add( item( flashlight ) );
    item_location mod = you.i_add( item( itype_id( "battery_ups" ) ) );
    REQUIRE( tool );
    REQUIRE( mod );
    REQUIRE( toolmod_available( you, tool, mod ) );
    CHECK_FALSE( toolmod_available( you, tool, tool ) );
    const int before = you.get_moves();
    you.toolmod_add( tool, mod );
    REQUIRE( valid_toolmod( you, you.activity ) );
    SECTION( "install once on the next step" ) {
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK_FALSE( mod );
        CHECK( tool->toolmods().size() == 1 );
        CHECK( you.get_moves() == before );
        authority.step( 50ms, {} );
        CHECK( tool->toolmods().size() == 1 );
    }
    SECTION( "replacement leaves the mod untouched" ) {
        tool.remove_item();
        item_location other = you.i_add( item( flashlight ) );
        REQUIRE( other );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( mod );
        CHECK( other->toolmods().empty() );
    }
    SECTION( "a move before settlement cancels the installation" ) {
        you.setpos( here, origin + tripoint::east );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( mod );
        CHECK( tool->toolmods().empty() );
    }
}

TEST_CASE( "realtime_spell_study_uses_the_selected_source_and_work_seconds",
           "[simulation_mode][realtime_native][reading][magic]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    you.setpos( here, origin );
    REQUIRE( you.wear_item( item( itype_id( "backpack" ) ), false ) );
    const itype_id textbook( "test_spell_study_book" );
    item_location book = you.i_add( item( textbook ) );
    REQUIRE( book );
    here.build_map_cache( 0, true );
    const int minutes = GENERATE( 30, 90 );
    constexpr player_id player{ 1 };
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player, minutes );
    const spell_id id( "test_spell_pew" );
    REQUIRE( native_menu_action( ACTION_READ ) );
    REQUIRE( spell_source_available( you, book, {} ) );
    CHECK_FALSE( you.read( book ) ); // No selector inside a headless step.
    player_activity job( activity_id( "ACT_STUDY_SPELL" ), to_moves<int>( 4_seconds ) );
    job.name = id.str();
    job.str_values = { "", "learn" };
    job.values = { 0, 0, 0 };
    SECTION( "first learning settles once after a restored step" ) {
        const int before = you.get_moves();
        REQUIRE( start_spell_study( you, job, book, {}, {} ) );
        REQUIRE( you.activity.moves_left == you.magic->time_to_learn_spell( you, id ) );
        you.activity.moves_left = to_moves<int>( 4_seconds );
        CHECK( authority.estimated_activity_time() == 150ms );
        authority.step( 50ms, {} );
        REQUIRE( you.activity.moves_left == to_moves<int>( 3_seconds ) );
        std::ostringstream saved;
        JsonOut out( saved );
        you.activity.serialize( out );
        player_activity restored;
        restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
        REQUIRE( valid_spell_study( you, restored ) );
        you.activity = std::move( restored );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.magic->knows_spell( id ) );
        authority.step( 50ms, {} );
        REQUIRE_FALSE( you.activity );
        REQUIRE( you.magic->knows_spell( id ) );
        CHECK( you.get_moves() == before );
        authority.step( 50ms, {} );
        CHECK( you.magic->get_spell( id ).xp() == 0 );
    }
    SECTION( "an identical replacement cannot finish the lesson" ) {
        REQUIRE( start_spell_study( you, job, book, {}, {} ) );
        authority.step( 50ms, {} );
        book.remove_item();
        REQUIRE( you.i_add( item( textbook ) ) );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK_FALSE( you.magic->knows_spell( id ) );
    }
    SECTION( "only the class accepted at selection time is allowed" ) {
        job.name = "test_eoc_spell";
        CHECK_FALSE( start_spell_study( you, job, book, {}, "wrong_class" ) );
        CHECK_FALSE( you.has_trait( trait_id( "test_trait" ) ) );
        REQUIRE( start_spell_study( you, job, book, {}, "test_trait" ) );
        you.activity.moves_left = to_moves<int>( 4_seconds );
        for( int i = 0; i < 3; ++i ) {
            authority.step( 50ms, {} );
        }
        CHECK( you.has_trait( trait_id( "test_trait" ) ) );
        CHECK( you.magic->knows_spell( job.name ) );
    }
    SECTION( "a valid spell not in this book is rejected" ) {
        job.name = "test_fake_spell";
        CHECK_FALSE( start_spell_study( you, job, book, {}, {} ) );
    }
    SECTION( "a movement command cancels learning before the final work second" ) {
        REQUIRE( start_spell_study( you, job, book, {}, {} ) );
        you.activity.moves_left = to_moves<int>( 1_seconds );
        player_command move;
        move.sequence = 1;
        move.movement.x = 1;
        authority.step( 50ms, { { player, move } } );
        CHECK_FALSE( you.activity );
        CHECK_FALSE( you.magic->knows_spell( id ) );
    }
    SECTION( "fixed length study credits only the elapsed work seconds" ) {
        you.magic->learn_spell( id, you, true );
        job.str_values[1] = "study";
        REQUIRE( start_spell_study( you, job, book, {}, {} ) );
        authority.step( 50ms, {} );
        authority.step( 50ms, {} );
        REQUIRE( you.activity );
        CHECK( you.activity.moves_left == to_moves<int>( 2_seconds ) );
        CHECK( you.activity.values.front() == you.magic->get_spell( id ).xp() );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
    }
    SECTION( "an indefinite study stops when the spell changes level elsewhere" ) {
        you.magic->learn_spell( id, you, true );
        spell &known = you.magic->get_spell( id );
        job.str_values = { "gain_level", "study" };
        job.values[1] = known.get_level() + 1;
        REQUIRE( start_spell_study( you, job, book, {}, {} ) );
        authority.step( 50ms, {} );
        REQUIRE( you.activity );
        CHECK_FALSE( authority.estimated_activity_time() );
        known.gain_level( you );
        const int before = known.xp();
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( known.xp() == before );
    }
    SECTION( "the reader charges on launch and after five active minutes" ) {
        auto device = you.i_add( item( itype_id( "test_ebook_reader" ) ) );
        REQUIRE( device );
        item battery( itype_id( "test_battery_disposable" ) );
        battery.ammo_set( battery.ammo_default(), 100 );
        REQUIRE( device->put_in( battery, pocket_type::MAGAZINE_WELL ).success() );
        REQUIRE( device->put_in( item( textbook ), pocket_type::E_FILE_STORAGE ).success() );
        device->set_browsed( true );
        auto files = device->get_contents().ebooks();
        REQUIRE( files.size() == 1 );
        item_location file( device, files.front() );
        CHECK_FALSE( spell_source_available( you, file, {} ) );
        REQUIRE( start_spell_study( you, job, file, device, {} ) );
        CHECK( device->ammo_remaining() == 99 );
        you.activity.values[3] = 299;
        authority.step( 50ms, {} );
        CHECK( device->ammo_remaining() == 98 );
        REQUIRE( you.activity );
        CHECK( you.activity.values[3] == 0 );
        device->ammo_unset();
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK_FALSE( you.magic->knows_spell( id ) );
    }
}

TEST_CASE( "realtime_device_work_preserves_files_and_device_identity",
           "[simulation_mode][realtime_native][realtime_single_work][ereader]" )
{
    using namespace realtime;
    const int minutes = GENERATE( 30, 50, 90 );
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    auto &here = get_map();
    auto &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    const auto site = origin + tripoint_rel_ms::east;
    you.setpos( here, origin );
    item tablet( itype_id( "eink_tablet_pc" ) );
    tablet.ammo_set( itype_id( "battery" ), 50 );
    tablet.set_browsed( true );
    you.set_wielded_item( tablet );
    auto reader = you.get_wielded_item();
    auto card = here.add_item_or_charges_ret_loc( site, item( itype_id( "memory_card" ) ) );
    REQUIRE( reader );
    REQUIRE( card );
    here.build_map_cache( 0, true );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, minutes );
    const itype_id textbook( "test_textbook_fabrication" );
    const auto finish = [&] {
        for( int i = 0; i < 150 && you.activity; ++i ) {
            authority.step( 50ms, {} );
        }
        REQUIRE_FALSE( you.activity );
    };
    const auto save_reload = [&] {
        std::ostringstream saved;
        JsonOut out( saved );
        you.activity.serialize( out );
        player_activity restored;
        restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
        you.activity = restored;
        REQUIRE( file_work( you.activity ) );
    };
    card->set_browsed( false );
    SECTION( "a peripheral does not inherit another device's battery usage" ) {
        tablet.set_browsed( false );
        auto a = here.add_item_or_charges_ret_loc( site, tablet );
        auto b = here.add_item_or_charges_ret_loc( origin + tripoint_rel_ms::west, tablet );
        REQUIRE( a );
        REQUIRE( b );
        REQUIRE( a->efiles().empty() );
        REQUIRE( b->efiles().empty() );
        REQUIRE( start_device_job( you, { reader, { a, b }, EF_BROWSE, {} } ) );
        const auto interval = efile_activity_actor::charge_per_browse_time;
        you.activity.moves_total += to_moves<int>( interval - 11_seconds );
        const int before = reader->ammo_remaining( &you );
        for( int i = 0; i < 7; ++i ) {
            authority.step( 50ms, {} );
        }
        REQUIRE( a->is_browsed() );
        REQUIRE_FALSE( b->is_browsed() );
        save_reload();
        authority.step( 50ms, {} );
        CHECK( reader->ammo_remaining( &you ) == before - reader->ammo_required() );
        CHECK( a->ammo_remaining( &you ) == before );
        CHECK( b->ammo_remaining( &you ) == before );
        REQUIRE( you.activity );
        CHECK( you.activity.index == 1 );
        you.activity.index = to_turns<int>( interval ) - 1;
        save_reload();
        authority.step( 50ms, {} );
        CHECK( b->ammo_remaining( &you ) == before - b->ammo_required() );
        CHECK( reader->ammo_remaining( &you ) == before - reader->ammo_required() );
        finish();
        CHECK( b->is_browsed() );
        return;
    }
    SECTION( "several devices share one ordered work queue" ) {
        const auto second_site = origin + tripoint_rel_ms::west;
        auto second = here.add_item_or_charges_ret_loc( second_site, item( itype_id( "memory_card" ) ) );
        REQUIRE( second );
        second->set_browsed( false );
        const itype_id manual( "manual_electronics" );
        REQUIRE( card->put_in( item( textbook ), pocket_type::E_FILE_STORAGE ).success() );
        REQUIRE( second->put_in( item( manual ), pocket_type::E_FILE_STORAGE ).success() );
        item_location first( card, card->efiles().front() );
        item_location last( second, second->efiles().front() );
        const device_job scan{ reader, { card, second }, EF_BROWSE, {} };
        device_job combo = scan;
        combo.move_after_browse = true;
        CHECK_FALSE( device_job_available( you, { reader, { card, card }, EF_BROWSE, {} } ) );
        SECTION( "each device boots once and only scans its own files" ) {
            REQUIRE( start_device_job( you, scan ) );
            const int low_skill = you.get_skill_level( skill_id( "computer" ) ) < 1 ? 3 : 1;
            const auto duration = 2 * efile_activity_actor::device_bootup_time +
                                  2 * low_skill * efile_activity_actor::time_per_browsed_efile;
            CHECK( you.activity.moves_total == to_moves<int>( duration ) );
            finish();
            CHECK( card->is_browsed() );
            CHECK( second->is_browsed() );
            CHECK( reader->efiles().empty() );
            CHECK( first );
            CHECK( last );
            return;
        }
        SECTION( "import a mixed selection without moving any originals" ) {
            card->set_browsed( true );
            second->set_browsed( true );
            first->set_browsed( true );
            last->set_browsed( true );
            const device_job copy_many{ reader, { card, second }, EF_COPY_ONTO_THIS, { last, first } };
            CHECK_FALSE( device_job_available( you, { reader, { card, second }, EF_COPY_FROM_THIS, { first } } ) );
            CHECK_FALSE( device_job_available( you, { reader, { card }, EF_MOVE_ONTO_THIS, { last } } ) );
            CHECK_FALSE( device_job_available( you, { reader, { card, second }, EF_COPY_ONTO_THIS, { first } } ) );
            REQUIRE( start_device_job( you, copy_many ) );
            authority.step( 50ms, {} );
            save_reload();
            finish();
            REQUIRE( reader->efiles().size() == 2 );
            CHECK( first );
            CHECK( last );
            return;
        }
        SECTION( "a duplicate book stays on the later card" ) {
            REQUIRE( second->put_in( item( textbook ), pocket_type::E_FILE_STORAGE ).success() );
            REQUIRE( start_device_job( you, combo ) );
            finish();
            CHECK( reader->efiles().size() == 2 );
            CHECK( card->efiles().empty() );
            REQUIRE( second->efiles().size() == 1 );
            CHECK( second->efiles().front()->typeId() == textbook );
            return;
        }
        SECTION( "reader and empty card can be scanned before import" ) {
            reader->set_browsed( false );
            last.remove_item();
            CHECK_FALSE( start_device_job( you, combo ) );
            combo.devices.insert( combo.devices.begin(), reader );
            REQUIRE( start_device_job( you, combo ) );
            finish();
            CHECK( reader->is_browsed() );
            CHECK( second->is_browsed() );
            CHECK( reader->efiles().size() == 1 );
            CHECK( card->efiles().empty() );
            return;
        }
        REQUIRE( start_device_job( you, combo ) );
        for( int i = 0; i < 100 && you.activity && !card->is_browsed(); ++i ) {
            authority.step( 50ms, {} );
        }
        REQUIRE( you.activity );
        REQUIRE( card->is_browsed() );
        REQUIRE_FALSE( second->is_browsed() );
        REQUIRE( first );
        REQUIRE( last );
        CHECK( reader->efiles().empty() );
        SECTION( "save after one scan and again after the first move" ) {
            save_reload();
            for( int i = 0; i < 100 && you.activity && reader->efiles().empty(); ++i ) {
                authority.step( 50ms, {} );
            }
            REQUIRE( you.activity );
            REQUIRE( reader->efiles().size() == 1 );
            CHECK( card->efiles().empty() );
            CHECK( last );
            save_reload();
            finish();
            CHECK( reader->efiles().size() == 2 );
            CHECK( second->efiles().empty() );
            return;
        }
        SECTION( "cancel between devices" ) {
            you.cancel_activity();
        }
        SECTION( "new file on a previously scanned card" ) {
            REQUIRE( card->put_in( item( manual ), pocket_type::E_FILE_STORAGE ).success() );
        }
        SECTION( "replaced card in the waiting queue" ) {
            second.remove_item();
            second = here.add_item_or_charges_ret_loc( second_site, item( itype_id( "memory_card" ) ) );
            REQUIRE( second );
            second->set_browsed( false );
        }
        finish();
        CHECK( first );
        CHECK( reader->efiles().empty() );
        return;
    }
    SECTION( "external browse only unlocks the original files" ) {
        REQUIRE( card->put_in( item( textbook ), pocket_type::E_FILE_STORAGE ).success() );
        REQUIRE( start_device_job( you, { reader, { card }, EF_BROWSE, {} } ) );
        authority.step( 50ms, {} );
        save_reload();
        SECTION( "complete" ) {
            finish();
            CHECK( card->is_browsed() );
            REQUIRE( card->efiles().size() == 1 );
            CHECK( card->efiles().front()->is_browsed() );
        }
        SECTION( "new files cannot be unlocked by the old scan" ) {
            REQUIRE( card->put_in( item( itype_id( "efile_junk" ) ), pocket_type::E_FILE_STORAGE ).success() );
            finish();
            CHECK_FALSE( card->is_browsed() );
        }
        return;
    }
    card->set_browsed( true );
    REQUIRE( reader->put_in( item( textbook ), pocket_type::E_FILE_STORAGE ).success() );
    auto file = item_location( reader, reader->efiles().front() );
    file->set_browsed( true );
    const device_job copy{ reader, { card }, EF_COPY_FROM_THIS, { file } };
    REQUIRE( device_job_available( you, copy ) );
    CHECK_FALSE( device_job_available( you, { reader, { reader }, EF_MOVE_FROM_THIS, { file } } ) );
    CHECK_FALSE( device_job_available( you, { reader, { card }, EF_COPY_ONTO_THIS, { file } } ) );
    CHECK_FALSE( device_job_available( you, { reader, { card }, EF_MOVE_FROM_THIS, { file, file } } ) );
    SECTION( "the reader rejects a banned port" ) {
        auto usb = here.add_item_or_charges_ret_loc( site, item( itype_id( "usb_drive" ) ) );
        REQUIRE( usb );
        usb->set_browsed( true );
        CHECK_FALSE( start_device_job( you, { reader, { usb }, EF_COPY_FROM_THIS, { file } } ) );
        return;
    }
    SECTION( "power follows active work seconds through save and reload" ) {
        REQUIRE( start_device_job( you, copy ) );
        const int before = reader->ammo_remaining( &you );
        you.activity.moves_total = you.activity.moves_left +
                                   to_moves<int>( efile_activity_actor::charge_per_transfer_time - 1_seconds );
        save_reload();
        authority.step( 50ms, {} );
        CHECK( reader->ammo_remaining( &you ) == before - reader->ammo_required() );
        save_reload();
        authority.step( 50ms, {} );
        CHECK( reader->ammo_remaining( &you ) == before - reader->ammo_required() );
        you.cancel_activity();
        CHECK( file );
        CHECK( card->efiles().empty() );
        return;
    }
    SECTION( "a batch keeps completed moves on cancel" ) {
        REQUIRE( reader->put_in( item( itype_id( "manual_electronics" ) ),
                                 pocket_type::E_FILE_STORAGE ).success() );
        const auto books = reader->efiles();
        REQUIRE( books.size() == 2 );
        item_location other( reader, books.front() == file.get_item() ? books.back() : books.front() );
        REQUIRE( start_device_job( you, { reader, { card }, EF_MOVE_FROM_THIS, { file, other } } ) );
        for( int i = 0; i < 100 && card->efiles().empty() && you.activity; ++i ) {
            authority.step( 50ms, {} );
        }
        REQUIRE( you.activity );
        you.cancel_activity();
        authority.step( 50ms, {} );
        CHECK( reader->efiles().size() == 1 );
        CHECK( card->efiles().size() == 1 );
        CHECK( file );
        CHECK_FALSE( other );
        return;
    }
    REQUIRE( start_device_job( you, copy ) );
    CHECK( you.activity.realtime_stationary() );
    REQUIRE( authority.estimated_activity_time() );
    for( int i = 0; i < 7; ++i ) {
        authority.step( 50ms, {} );
    }
    REQUIRE( you.activity );
    REQUIRE( card->efiles().empty() );
    REQUIRE( file->realtime_item_id != 0 );
    SECTION( "copy then move back and wipe" ) {
        save_reload();
        finish();
        REQUIRE( file );
        REQUIRE( card->efiles().size() == 1 );
        item_location duplicate( card, card->efiles().front() );
        CHECK( duplicate->realtime_item_id != file->realtime_item_id );
        CHECK_FALSE( start_device_job( you, copy ) );
        CHECK_FALSE( start_device_job( you, { reader, { card }, EF_MOVE_ONTO_THIS, { duplicate } } ) );
        REQUIRE( start_device_job( you, { reader, { reader }, EF_WIPE, { file } } ) );
        finish();
        CHECK( reader->efiles().empty() );
        REQUIRE( start_device_job( you, { reader, { card }, EF_MOVE_ONTO_THIS, { duplicate } } ) );
        authority.step( 50ms, {} );
        save_reload();
        finish();
        CHECK( card->efiles().empty() );
        REQUIRE( reader->efiles().size() == 1 );
        CHECK( reader->efiles().front()->typeId() == textbook );
        return;
    }
    SECTION( "losing power while transferring" ) {
        reader->ammo_unset();
    }
    SECTION( "out of reach" ) {
        you.setpos( here, origin + tripoint_rel_ms::west );
    }
    SECTION( "replacement storage of the same type" ) {
        card.remove_item();
        card = here.add_item_or_charges_ret_loc( site, item( itype_id( "memory_card" ) ) );
        REQUIRE( card );
        card->set_browsed( true );
    }
    finish();
    CHECK( file );
    CHECK( card->efiles().empty() );
}

TEST_CASE( "realtime_reading_keeps_the_external_file_and_reader_separate",
           "[simulation_mode][realtime_native][reading][ereader]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    auto &here = get_map();
    auto &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    const auto site = origin + tripoint_rel_ms::east;
    you.setpos( here, origin );
    REQUIRE( you.wear_item( item( itype_id( "backpack" ) ), false ) );
    const auto make_reader = [&] {
        item tablet( itype_id( "test_ebook_reader" ) );
        item battery( itype_id( "test_battery_disposable" ) );
        battery.ammo_set( battery.ammo_default(), 100 );
        REQUIRE( tablet.put_in( battery, pocket_type::MAGAZINE_WELL ).success() );
        tablet.set_browsed( true );
        return you.i_add( tablet );
    };
    auto reader = make_reader();
    auto card = here.add_item_or_charges_ret_loc( site, item( itype_id( "memory_card" ) ) );
    REQUIRE( reader );
    REQUIRE( card );
    here.build_map_cache( 0, true );
    const int minutes = GENERATE( 30, 50, 90 );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, minutes );
    card->set_browsed( true );
    REQUIRE( can_read_external_storage( you, reader, card ) );
    SECTION( "external spell study ends when the card becomes inaccessible" ) {
        REQUIRE( card->put_in( item( itype_id( "test_spell_study_book" ) ),
                               pocket_type::E_FILE_STORAGE ).success() );
        item_location source( card, card->efiles().front() );
        const spell_id id( "test_spell_pew" );
        player_activity job( activity_id( "ACT_STUDY_SPELL" ), to_moves<int>( 4_seconds ) );
        job.name = id.str();
        job.str_values = { "", "learn" };
        job.values = { 0, 0, 0 };
        REQUIRE( start_spell_study( you, job, source, reader, {} ) );
        authority.step( 50ms, {} );
        REQUIRE( you.activity );
        card->set_browsed( false );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK_FALSE( you.magic->knows_spell( id ) );
        CHECK( reader->ammo_remaining() == 99 );
        CHECK( reader->efiles().empty() );
        CHECK( source );
        return;
    }
    const itype_id textbook( "test_textbook_fabrication" );
    REQUIRE( card->put_in( item( textbook ), pocket_type::E_FILE_STORAGE ).success() );
    item_location book( card, card->efiles().front() );
    you.identify( *book );
    SECTION( "no reading as paper, through another reader or through a banned port" ) {
        auto usb = here.add_item_or_charges_ret_loc( site, item( itype_id( "usb_drive" ) ) );
        REQUIRE( usb );
        usb->set_browsed( true );
        CHECK_FALSE( can_read_external_storage( you, reader, usb ) );
        CHECK_FALSE( can_read_external_storage( you, reader, make_reader() ) );
        CHECK_FALSE( you.read( book ) );
        CHECK_FALSE( you.read( book, card ) );
        card->set_browsed( false );
        CHECK_FALSE( you.read( book, reader ) );
        card->set_browsed( true );
        reader->set_browsed( false );
        CHECK_FALSE( you.read( book, reader ) );
        CHECK( reader->ammo_remaining() == 100 );
        return;
    }
    REQUIRE( you.read( book, reader ) );
    authority.step( 50ms, {} );
    REQUIRE( you.activity );
    REQUIRE( you.activity.targets.size() == 2 );
    CHECK( you.activity.targets.front() == book );
    CHECK( you.activity.targets.back() == reader );
    REQUIRE( reader->realtime_item_id != 0 );
    REQUIRE( card->realtime_item_id != 0 );
    REQUIRE( book->realtime_item_id != 0 );
    REQUIRE( reader->ammo_remaining() == 99 );
    REQUIRE( reader->efiles().empty() );
    std::ostringstream saved;
    JsonOut out( saved );
    you.activity.serialize( out );
    bool continues = false;
    SECTION( "resume the original external file without a second startup charge" ) {
        continues = true;
    }
    SECTION( "same reader model in the same pocket" ) {
        reader.remove_item();
        reader = make_reader();
        REQUIRE( reader );
    }
    SECTION( "same card and book types at the same location" ) {
        card.remove_item();
        card = here.add_item_or_charges_ret_loc( site, item( itype_id( "memory_card" ) ) );
        REQUIRE( card );
        card->set_browsed( true );
        REQUIRE( card->put_in( item( textbook ), pocket_type::E_FILE_STORAGE ).success() );
    }
    SECTION( "reader lost power" ) {
        reader->ammo_consume( reader->ammo_remaining(), you.pos_bub(), &you );
    }
    SECTION( "storage is no longer in reach" ) {
        you.setpos( here, origin + tripoint_rel_ms::west );
    }
    const int charge = reader->ammo_remaining();
    player_activity restored;
    restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
    const int left = restored.moves_left;
    you.activity = std::move( restored );
    authority.step( 50ms, {} );
    REQUIRE( static_cast<bool>( you.activity ) == continues );
    if( continues ) {
        CHECK( you.activity.moves_left < left );
        CHECK( you.activity.targets.front() == book );
        CHECK( you.activity.targets.back() == reader );
    }
    CHECK( reader->ammo_remaining() == charge );
    CHECK( reader->efiles().empty() );
    CHECK( card->efiles().size() == 1 );
}

TEST_CASE( "realtime_ebook_charges_follow_active_reading_across_saves",
           "[simulation_mode][realtime_native][reading][ereader]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    auto &here = get_map();
    auto &you = get_avatar();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    REQUIRE( you.wear_item( item( itype_id( "backpack" ) ), false ) );
    auto device = you.i_add( item( itype_id( "test_ebook_reader" ) ) );
    REQUIRE( device );
    item battery( itype_id( "test_battery_disposable" ) );
    battery.ammo_set( battery.ammo_default(), 100 );
    REQUIRE( device->put_in( battery, pocket_type::MAGAZINE_WELL ).success() );
    REQUIRE( device->put_in( item( itype_id( "test_textbook_fabrication" ) ),
                             pocket_type::E_FILE_STORAGE ).success() );
    device->set_browsed( true );
    auto books = device->get_contents().ebooks();
    REQUIRE( books.size() == 1 );
    item_location book( device, books.front() );
    you.identify( *book );
    here.build_map_cache( 0, true );
    constexpr player_id player{ 1 };
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player, 7 );
    local_transport transport;
    game_session session( authority, transport );
    REQUIRE_FALSE( you.read( book ) );
    REQUIRE( device->ammo_remaining() == 100 );
    SECTION( "browse before reading" ) {
        device->set_browsed( false );
        REQUIRE_FALSE( you.read( book, device ) );
        REQUIRE( efile_activity_actor::start_realtime_browse( you, device ) );
        session.step( 50ms );
        REQUIRE( efile_activity_actor::is_realtime_browse( you.activity ) );
        CHECK_FALSE( device->is_browsed() );
        SECTION( "resume after boot without charging twice" ) {
            std::ostringstream saved;
            JsonOut out( saved );
            you.activity.serialize( out );
            INFO( saved.str() );
            player_activity restored;
            restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
            you.activity = std::move( restored );
            for( int i = 0; i < 100 && you.activity; ++i ) {
                session.step( 50ms );
            }
            REQUIRE_FALSE( you.activity );
            CHECK( device->is_browsed() );
            CHECK( book->is_browsed() );
            CHECK( device->ammo_remaining() == 100 );
            CHECK_FALSE( efile_activity_actor::start_realtime_browse( you, device ) );
            REQUIRE( you.read( book, device ) );
            you.cancel_activity();
        }
        SECTION( "a newly inserted file must not be unlocked by the previous scan" ) {
            REQUIRE( device->put_in( item( itype_id( "efile_junk" ) ),
                                     pocket_type::E_FILE_STORAGE ).success() );
            for( int i = 0; i < 100 && you.activity; ++i ) {
                session.step( 50ms );
            }
            CHECK_FALSE( you.activity );
            CHECK_FALSE( device->is_browsed() );
        }
        SECTION( "power lost while browsing" ) {
            device->ammo_consume( device->ammo_remaining(), you.pos_bub(), &you );
            session.step( 50ms );
            CHECK_FALSE( you.activity );
            CHECK_FALSE( device->is_browsed() );
        }
        return;
    }
    SECTION( "empty device finishes at boot" ) {
        book.remove_item();
        device->set_browsed( false );
        REQUIRE( device->efiles().empty() );
        REQUIRE( efile_activity_actor::start_realtime_browse( you, device ) );
        for( int i = 0; i < 20 && you.activity; ++i ) {
            session.step( 50ms );
        }
        CHECK_FALSE( you.activity );
        CHECK( device->is_browsed() );
        return;
    }
    REQUIRE( you.read( book, device ) );
    REQUIRE( device->ammo_remaining() == 99 );
    SECTION( "a step crosses the five minute boundary after a save" ) {
        for( int i = 0; i < 208; ++i ) {
            session.step( 50ms );
        }
        REQUIRE( you.activity );
        REQUIRE( device->ammo_remaining() == 99 );
        std::ostringstream saved;
        JsonOut out( saved );
        you.activity.serialize( out );
        player_activity restored;
        restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
        you.activity = std::move( restored );
        session.step( 50ms );
        REQUIRE( you.activity );
        CHECK( device->ammo_remaining() == 98 );
        session.step( 50ms );
        CHECK( device->ammo_remaining() == 98 );
    }
    SECTION( "battery depleted" ) {
        device->ammo_consume( device->ammo_remaining(), you.pos_bub(), &you );
        session.step( 50ms );
        CHECK_FALSE( you.activity );
    }
    SECTION( "device contents unavailable" ) {
        device->set_browsed( false );
        session.step( 50ms );
        CHECK_FALSE( you.activity );
        CHECK( device->ammo_remaining() == 99 );
    }
}

TEST_CASE( "realtime_study_stops_at_the_next_knowledge_level",
           "[simulation_mode][realtime_native][reading]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    auto &here = get_map();
    auto &you = get_avatar();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    REQUIRE( you.wear_item( item( itype_id( "backpack" ) ), false ) );
    item_location book = you.i_add( item( itype_id( "test_textbook_fabrication" ) ) );
    REQUIRE( book );
    here.build_map_cache( 0, true );
    constexpr player_id player{ 1 };
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player, 30 );
    local_transport transport;
    game_session session( authority, transport );
    const skill_id skill( "fabrication" );
    you.set_knowledge_level( skill, 0 );
    you.clear_identified();
    const bool room = GENERATE( false, true );
    authority.set_room_work_clock( room );
    const bool already_known = GENERATE( true, false );
    CAPTURE( room, already_known );
    if( already_known ) {
        you.identify( *book );
    }
    REQUIRE( you.read( book, {}, true ) );
    if( !already_known ) {
        REQUIRE_FALSE( you.has_identified( book->typeId() ) );
        const int skim = you.activity.moves_total;
        you.activity.moves_left = 1;
        session.step( 50ms );
        REQUIRE( you.has_identified( book->typeId() ) );
        REQUIRE( read_activity_actor::is_realtime( you.activity ) );
        CHECK( you.activity.moves_left > skim );
        CHECK( you.get_knowledge_level( skill ) == 0 );
    }
    // Exercise the real chapter completion and repeat decisions without simulating hours.
    for( int chapters = 0; chapters < 120 && you.activity; ++chapters ) {
        REQUIRE( you.get_knowledge_level( skill ) == 0 );
        REQUIRE( read_activity_actor::is_realtime( you.activity ) );
        you.activity.moves_left = 1;
        session.step( 50ms );
    }
    CHECK_FALSE( you.activity );
    CHECK( you.get_knowledge_level( skill ) == 1 );
}

TEST_CASE( "realtime_study_keeps_the_book_limit_across_levels_and_saves",
           "[simulation_mode][realtime_native][reading][study_limit]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &you = get_avatar();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    REQUIRE( you.wear_item( item( itype_id( "backpack" ) ), false ) );
    const bool room = GENERATE( false, true );
    const bool electronic = GENERATE( false, true );
    CAPTURE( room, electronic );
    const itype_id manual( "manual_fabrication" );
    item_location device;
    item_location book;
    if( electronic ) {
        device = you.i_add( item( itype_id( "test_ebook_reader" ) ) );
        REQUIRE( device );
        item battery( itype_id( "test_battery_disposable" ) );
        battery.ammo_set( battery.ammo_default(), 100 );
        REQUIRE( device->put_in( battery, pocket_type::MAGAZINE_WELL ).success() );
        REQUIRE( device->put_in( item( manual ), pocket_type::E_FILE_STORAGE ).success() );
        device->set_browsed( true );
        REQUIRE( device->efiles().size() == 1 );
        book = item_location( device, device->efiles().front() );
        book->set_browsed( true );
    } else {
        book = you.i_add( item( manual ) );
    }
    REQUIRE( book );
    const skill_id skill( "fabrication" );
    you.set_knowledge_level( skill, 0 );
    you.clear_identified();
    here.build_map_cache( 0, true );
    native_player_simulation sim( *g, here, you, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    sim.set_room_work_clock( room );
    REQUIRE( start_reading( you, book, device, reading_goal::book_limit ) );
    REQUIRE_FALSE( you.has_identified( manual ) );
    const auto read_until = [&]( int level ) {
        for( int i = 0; i < 300 && you.activity && you.get_knowledge_level( skill ) < level; ++i ) {
            // Let the native chapter completion roll XP and decide whether to repeat.
            you.activity.moves_left = 1;
            const int charge = electronic ? device->ammo_remaining() : 0;
            const int elapsed = electronic ? you.activity.values.at( 1 ) : 0;
            sim.step( 50ms, {} );
            if( electronic && you.activity ) {
                // The room clock can finish the skim instantly. Only a wrap of
                // the five-minute timer should cost power across chapters.
                const int billed = you.activity.values.at( 1 ) < elapsed ? 1 : 0;
                REQUIRE( device->ammo_remaining() == charge - billed );
            }
        }
        REQUIRE( you.get_knowledge_level( skill ) == level );
    };
    read_until( 1 );
    REQUIRE( read_activity_actor::is_realtime( you.activity ) );
    SECTION( "restore the ongoing chapter and automatically stop at the book limit" ) {
        const auto progress = you.activity.get_progress_message( you );
        REQUIRE( progress );
        CHECK( progress->find( "3" ) != std::string::npos );
        std::ostringstream saved;
        JsonOut out( saved );
        you.activity.serialize( out );
        player_activity restored;
        restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
        CHECK( restored.values == you.activity.values );
        you.activity = std::move( restored );
        read_until( 3 );
        CHECK_FALSE( you.activity );
        CHECK_FALSE( you.can_study_until_level( *book ) );
        CHECK_FALSE( start_reading( you, book, device, reading_goal::book_limit ) );
    }
    SECTION( "cancel and change the goal when resuming" ) {
        you.cancel_activity();
        sim.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        REQUIRE( start_reading( you, book, device, reading_goal::next_level ) );
        read_until( 2 );
        CHECK_FALSE( you.activity );
    }
}

TEST_CASE( "realtime_tile_crossing_picks_up_only_matching_reachable_items",
           "[simulation_mode][realtime_native][pickup]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    override_option pickup_enabled( "AUTO_PICKUP", "true" );
    override_option adjacent_enabled( "AUTO_PICKUP_ADJACENT", "true" );
    override_option pickup_combat_guard( "AUTO_PICKUP_SAFEMODE", "false" );
    clear_avatar();
    clear_map();
    set_time_to_day();
    auto &here = get_map();
    auto &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    const auto next = origin + tripoint_rel_ms::east;
    const auto adjacent = next + tripoint_rel_ms::south;
    const auto sealed = next + tripoint_rel_ms::north;
    const itype_id marble_type( "marble" );
    const itype_id hammer_type( "hammer" );
    const item marble( marble_type, calendar::turn, 3 );
    const item hammer( hammer_type );
    auto &rules = get_auto_pickup();
    rules.add_rule( &marble, true );
    rules.add_rule( &hammer, false );
    on_out_of_scope restore_rules( [&] {
        rules.remove_rule( &marble );
        rules.remove_rule( &hammer );
    } );
    you.setpos( here, origin );
    you.set_moves( 125 );
    REQUIRE( you.wear_item( item( itype_id( "backpack" ) ), false ) );
    here.furn_set( sealed, furn_str_id( "f_crate_c" ) );
    here.add_item_or_charges( next, marble );
    here.add_item_or_charges( adjacent, marble );
    here.add_item_or_charges( next, hammer );
    here.add_item_or_charges( sealed, marble );
    here.build_map_cache( 0, true );
    constexpr player_id player{ 1 };
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player, 30 );
    local_transport transport;
    game_session session( authority, transport );
    player_command command;
    command.sequence = 1;
    command.movement.x = 1.0;
    REQUIRE( session.submit( player, command ) );
    session.step( 50ms );
    CHECK( you.pos_bub( here ) == origin );
    CHECK( you.charges_of( marble_type ) == 0 );
    for( int steps = 0; steps < 20 && you.pos_bub( here ) == origin; ++steps ) {
        session.step( 50ms );
    }
    REQUIRE( you.pos_bub( here ) == next );
    CHECK( you.charges_of( marble_type ) == 6 );
    CHECK_FALSE( you.has_amount( hammer_type, 1 ) );
    CHECK_FALSE( here.has_items( adjacent ) );
    CHECK( here.has_items( sealed ) );
    REQUIRE( here.i_at( next ).size() == 1 );
    CHECK( here.i_at( next ).begin()->typeId() == hammer_type );
    CHECK( you.get_moves() == 125 );
    CHECK_FALSE( you.activity );
}




TEST_CASE( "realtime_melee_distance_overrides_leave_native_reach_unchanged",
           "[realtime_melee_reach]" )
{
    const avatar &who = get_avatar();
    const auto profile_for = [&]( const char *id ) {
        const item weapon( itype_id( id ), calendar::turn );
        return realtime::melee_reach_for( weapon.typeId().str(), weapon.reach_range( who ) );
    };
    CHECK( item( itype_id( "q_staff" ), calendar::turn ).reach_range( who ) == 1 );
    CHECK( profile_for( "q_staff" ).max_distance == Approx( 1.50 ) );
    CHECK( profile_for( "q_staff" ).half_angle_degrees == Approx( 45.0 ) );
    CHECK( profile_for( "nodachi" ).max_distance == Approx( 1.50 ) );
    CHECK( profile_for( "fishspear" ).max_distance == Approx( 1.50 ) );
    CHECK( profile_for( "fishspear" ).half_angle_degrees == Approx( 25.0 ) );
    CHECK( profile_for( "heavy_crowbar" ).max_distance == Approx( 1.45 ) );
    CHECK( profile_for( "scythe_fake" ).max_distance == Approx( 1.30 ) );
    CHECK( profile_for( "spear_steel" ).max_distance == Approx( 2.30 ) );
    CHECK( profile_for( "pike" ).max_distance == Approx( 3.30 ) );
    CHECK( realtime::melee_reach_for( "q_staff", 2 ).max_distance == Approx( 2.30 ) );
}


TEST_CASE( "realtime_arrest_offer_checks_identity_and_response",
           "[simulation_mode][realtime_native][realtime_encounter]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    you.setpos( here, origin );
    // Use a base-game creature as the request source. RIOTBOT content is mod-specific.
    monster &source = spawn_test_monster( "mon_zombie", origin + tripoint_rel_ms::east );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    source.anger = 100;
    source.set_dest( you.pos_abs() );
    source.realtime_next_decision = authority.time().action_time + 500ms;
    here.build_map_cache( 0, true );
    REQUIRE( source.attack_target() == &you );
    source.realtime_encounter = mattack::encounter::arrest;
    authority.step( 50ms, {} );
    const auto request = authority.current_encounter();
    REQUIRE( request );
    const auto ready = source.realtime_next_decision;
    const int moves = source.get_moves();
    SECTION( "unoffered option" ) {
        CHECK_FALSE( authority.answer_encounter( request->sequence, mattack::response::trick ) );
        CHECK( source.realtime_next_decision == ready );
    }
    SECTION( "source changed targets" ) {
        source.unset_dest();
        CHECK_FALSE( authority.answer_encounter( request->sequence, mattack::response::accept ) );
        CHECK( source.realtime_next_decision == ready );
    }
    SECTION( "only the action clock receives the native move cost" ) {
        REQUIRE( authority.answer_encounter( request->sequence, mattack::response::decline ) );
        CHECK( source.realtime_next_decision > ready );
        CHECK_FALSE( authority.answer_encounter( request->sequence, mattack::response::decline ) );
    }
    CHECK( source.get_moves() == moves );
    CHECK_FALSE( authority.current_encounter() );
}

TEST_CASE( "realtime_tower_offer_survives_ticks_but_not_a_changed_target",
           "[simulation_mode][realtime_native][realtime_encounter]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_map();
    clear_avatar();
    clear_npcs();
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    you.setpos( here, origin );
    const trait_id red( "MARLOSS" );
    const trait_id blue( "MARLOSS_BLUE" );
    const trait_id threshold( "THRESH_MARLOSS" );
    you.set_mutation( red );
    you.set_mutation( blue );
    const auto site = origin + tripoint_rel_ms::east * 2;
    monster &tower = spawn_test_monster( "mon_fungaloid_tower", site );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    tower.realtime_next_decision = authority.time().action_time + 5s;
    REQUIRE( mattack::fungus_fortify( &tower ) );
    REQUIRE( tower.realtime_encounter == mattack::encounter::tower );
    authority.step( 50ms, {} );
    const auto offer = authority.current_encounter();
    REQUIRE( offer );
    CHECK( offer->source.value == tower.realtime_entity_id() );
    CHECK_FALSE( you.has_trait( threshold ) );
    const auto before = authority.time().action_time;
    REQUIRE( mattack::fungus_fortify( &tower ) );
    authority.step( 50ms, {} );
    REQUIRE( authority.time().action_time > before );
    REQUIRE( authority.current_encounter() );
    CHECK( authority.current_encounter()->sequence == offer->sequence );
    const auto accept = [&] {
        return authority.answer_encounter( offer->sequence, mattack::response::accept );
    };
    SECTION( "only the current token is accepted once" ) {
        CHECK_FALSE( authority.answer_encounter( offer->sequence + 1, mattack::response::accept ) );
        REQUIRE( accept() );
        CHECK( you.has_trait( threshold ) );
        CHECK_FALSE( accept() );
    }
    SECTION( "cancellation never implies consent" ) {
        CHECK_FALSE( authority.answer_encounter( offer->sequence, mattack::response::cancel ) );
        CHECK_FALSE( accept() );
        CHECK( you.has_trait( red ) );
        CHECK( you.has_trait( blue ) );
    }
    SECTION( "blocked path" ) {
        here.ter_set( origin + tripoint_rel_ms::east, ter_str_id( "t_wall" ) );
        CHECK_FALSE( accept() );
    }
    SECTION( "movement" ) {
        you.setpos( here, origin + tripoint_rel_ms::west * 3 );
        CHECK_FALSE( accept() );
    }
    SECTION( "a replacement on the same tile cannot claim the request" ) {
        g->remove_zombie( tower );
        spawn_test_monster( "mon_fungaloid_tower", site );
        CHECK_FALSE( accept() );
    }
    SECTION( "lost eligibility" ) {
        you.unset_mutation( blue );
        CHECK_FALSE( accept() );
    }
    CHECK_FALSE( authority.current_encounter() );
}

TEST_CASE( "realtime_interruption_uses_the_registered_cancel_action",
           "[simulation_mode][realtime_native]" )
{
    using namespace realtime;
    int calls = 0;
    auto previous = exchange_modal_input( { [&] {
            ++calls;
            return false;
        }, {}, false } );
    on_out_of_scope restore( [&] { exchange_modal_input( std::move( previous ) ); } );
    for( const std::string action : { "TEXT.QUIT", "UILIST.QUIT", "QUIT" } ) {
        input_context context( "STRING_INPUT" );
        context.register_action( action );
        CHECK( context.handle_input( 10 ) == action );
        CHECK( context.get_raw_input().sequence.empty() );
        CHECK( modal_input_interrupted() );
        CHECK( calls == 1 );
    }
}

TEST_CASE( "realtime_nested_target_is_rechecked_after_world_update",
           "[simulation_mode][realtime_native]" )
{
    using namespace realtime;
    bool reachable = true;
    int updates = 0;
    auto previous = exchange_modal_input( { [&] {
            ++updates;
            reachable = false;
            return true;
        }, {}, false } );
    on_out_of_scope restore( [&] { exchange_modal_input( std::move( previous ) ); } );
    input_context context( "STRING_INPUT" );
    context.register_action( "TEXT.QUIT" );
    {
        scoped_menu_target device( [&] { return reachable; } );
        SECTION( "gone before update" ) {
            reachable = false;
            CHECK( context.handle_input( 10 ) == "TEXT.QUIT" );
            CHECK( updates == 0 );
        }
        SECTION( "gone during update" ) {
            CHECK( context.handle_input( 10 ) == "TEXT.QUIT" );
            CHECK( updates == 1 );
        }
    }
    CHECK( modal_input_interrupted() );
    CHECK( live_menu_active() );
}

TEST_CASE( "realtime_nested_settings_resume_the_live_menu_once",
           "[simulation_mode][realtime_native]" )
{
    using namespace realtime;
    int resumes = 0;
    auto previous = exchange_modal_input( { [] { return false; }, [&] { ++resumes; }, true } );
    on_out_of_scope restore( [&] { exchange_modal_input( std::move( previous ) ); } );
    REQUIRE( modal_input_interrupted() );
    REQUIRE( live_menu_active() );
    {
        scoped_settings_pause settings;
        CHECK_FALSE( live_menu_active() );
        CHECK_FALSE( modal_input_interrupted() );
        {
            scoped_settings_pause nested;
            CHECK_FALSE( modal_input_interrupted() );
        }
        CHECK( resumes == 0 );
    }
    CHECK( resumes == 1 );
    CHECK( live_menu_active() );
    CHECK( modal_input_interrupted() );
}

TEST_CASE( "realtime_monster_ranks_and_retains_the_actual_target",
           "[simulation_mode][realtime_native][realtime_monster_speed]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    const auto east = origin + tripoint_rel_ms::east;
    you.setpos( here, east );
    monster &zed = spawn_test_monster( "mon_zombie", origin );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    zed.set_realtime_tile_position( 0.1, 0.5 );
    you.set_realtime_tile_position( 0.9, 0.5 );
    here.build_map_cache( 0, true );
    REQUIRE( zed.sees( here, you ) );
    CHECK( zed.rate_target( you, 10, false ) == Approx( 1.8 ) );
    SECTION( "an incidental encounter cannot charge an out-of-range attack" ) {
        zed.unset_dest();
        const int before = zed.get_moves();
        CHECK_FALSE( zed.attack_at( east ) );
        CHECK( zed.get_moves() == before );
    }
    SECTION( "tile adjacency alone does not charge an attack" ) {
        zed.plan();
        REQUIRE( zed.attack_target() == &you );
        const int before = zed.get_moves();
        CHECK_FALSE( zed.attack_at( east ) );
        CHECK( zed.get_moves() == before );
    }
    SECTION( "a shared tile does not make the other occupant self" ) {
        you.setpos( here, origin );
        you.set_realtime_tile_position( 0.9, 0.5 );
        here.build_map_cache( 0, true );
        CHECK( zed.rate_target( you, 10, false ) == Approx( 0.8 ) );
        CHECK( zed.rate_target( zed, 10, false ) > 10 );
        zed.plan();
        REQUIRE( zed.attack_target() == &you );
        CHECK( zed.attack_at( origin ) );
    }
    SECTION( "a replacement cannot inherit the decision" ) {
        zed.plan();
        REQUIRE( zed.attack_target() == &you );
        you.setpos( here, east + tripoint_rel_ms::east );
        npc &replacement = spawn_npc( east.xy(), "test_talker" );
        replacement.set_realtime_tile_position( 0.1, 0.5 );
        here.build_map_cache( 0, true );
        REQUIRE( zed.sees( here, replacement ) );
        CHECK_FALSE( zed.attack_target() );
        CHECK_FALSE( zed.attack_at( east ) );
    }
}

TEST_CASE( "realtime_monster_melee_rejects_a_blocked_diagonal_without_a_popup",
           "[simulation_mode][realtime_native]" )
{
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_map();
    clear_avatar();
    set_time_to_day();
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    map &here = get_map();
    get_avatar().setpos( here, tripoint_bub_ms( 65, 62, 0 ) );
    const tripoint_bub_ms origin( 65, 65, 0 );
    const tripoint_bub_ms corner = origin + tripoint_rel_ms::east;
    const tripoint_bub_ms target = corner + tripoint_rel_ms::south;
    monster &zombie = spawn_test_monster( "mon_zombie", origin );
    npc &person = spawn_npc( target.xy(), "test_talker" );
    zombie.set_realtime_tile_position( 0.9, 0.1 );
    person.set_realtime_tile_position( 0.9, 0.1 );
    creature_tracker &tracker = get_creature_tracker();
    const bool continuous = tracker.continuous_projection();
    on_out_of_scope restore_projection( [&] { tracker.set_continuous_projection( continuous ); } );
    tracker.set_continuous_projection( true );

    here.ter_set( corner, ter_str_id( "t_wall" ) );
    here.build_map_cache( 0, true );
    REQUIRE( zombie.is_adjacent( &person, true ) );
    REQUIRE_FALSE( zombie.sees( here, person ) );
    const int health = person.get_hp();
    CHECK( capture_debugmsg_during( [&] {
        CHECK_FALSE( zombie.attack_at( target ) );
        CHECK_FALSE( zombie.melee_attack( person ) );
    } ).empty() );
    CHECK( person.get_hp() == health );

    here.ter_set( corner, ter_str_id( "t_grass" ) );
    here.build_map_cache( 0, true );
    REQUIRE( zombie.sees( here, person ) );
    CHECK( zombie.attack_at( target ) );
}

TEST_CASE( "realtime_monster_sync_replaces_a_body_between_two_scans_of_one_tick",
           "[simulation_mode][realtime_native][realtime_performance]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_map();
    clear_avatar();
    map &here = get_map();
    avatar &you = get_avatar();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    monster &retiring = spawn_test_monster( "mon_test_zombie", tripoint_bub_ms( 68, 65, 0 ) );
    monster &remaining = spawn_test_monster( "mon_test_zombie", tripoint_bub_ms( 69, 65, 0 ) );
    here.build_map_cache( 0, true );
    constexpr player_id player{ 1 };
    on_out_of_scope restore_safe_mode( []() { g->set_safe_mode( SAFE_MODE_ON ); } );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player, 50 );
    local_transport transport;
    game_session session( authority, transport );
    const auto origin = you.pos_abs();
    const region_bounds region{ { origin.x() - 12.0, origin.y() - 12.0, 0 },
                                { origin.x() + 12.0, origin.y() + 12.0, 0 } };
    const entity_id retired_id{ retiring.realtime_entity_id() };
    const entity_id kept_id{ remaining.realtime_entity_id() };
    REQUIRE( authority.active_monster_count() == 2 );
    session.step( 50ms );
    REQUIRE( authority.active_monster_count() == 2 );

    static std::map<std::string, double> costs;
    costs.clear();
    authority.set_step_sampler( []( const char *stage, double ms ) {
        costs[stage] += ms;
    } );
    monster *replacement = nullptr;
    authority.stage_local_interaction( 1, [&]( avatar &, map & ) {
        retiring.set_hp( 0 );
        replacement = &spawn_test_monster( "mon_test_zombie", tripoint_bub_ms( 70, 65, 0 ) );
    } );
    player_command action;
    action.sequence = 1;
    action.local_interaction = true;
    REQUIRE( session.submit( player, action ) );
    session.step( 50ms );
    authority.set_step_sampler( nullptr );
    REQUIRE( replacement );
    REQUIRE( authority.active_monster_count() == 2 );
    const entity_id new_id{ replacement->realtime_entity_id() };
    REQUIRE( new_id.value != 0 );
    REQUIRE_FALSE( new_id == retired_id );
    for( int i = 0; i < 2; ++i ) {
        const auto state = session.snapshot( player, { region } );
        CHECK( state.entities.count( retired_id ) == 0 );
        CHECK( state.entities.count( kept_id ) == 1 );
        CHECK( state.entities.count( new_id ) == 1 );
        session.step( 50ms );
    }
    double total = 0;
    for( const char *stage : { "realtime_regions", "realtime_calendar_environment",
                               "realtime_monster_sync", "realtime_npc_sync", "realtime_player",
                               "realtime_monster_updates", "realtime_npc_updates", "realtime_world_effects",
                               "realtime_actor_cleanup", "realtime_actor_resync", "realtime_encounters",
                               "realtime_vehicle_sync", "realtime_item_sync", "realtime_finalize" } ) {
        REQUIRE( costs.count( stage ) == 1 );
        CHECK( costs.at( stage ) >= 0 );
        total += costs.at( stage );
    }
    REQUIRE( costs.count( "realtime_step" ) == 1 );
    CHECK( total == Approx( costs.at( "realtime_step" ) ) );
}

TEST_CASE( "ordinary_realtime_zombie_rests_until_it_wanders_or_is_alerted",
           "[simulation_mode][realtime_native]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_map();
    clear_avatar();
    set_time_to_day();
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    map &here = get_map();
    avatar &you = get_avatar();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    for( int y = 56; y <= 74; ++y ) {
        here.ter_set( tripoint_bub_ms( 68, y, 0 ), ter_str_id( "t_wall" ) );
    }
    const tripoint_bub_ms zombie_start( 72, 65, 0 );
    monster &zombie = spawn_test_monster( "mon_zombie", zombie_start );
    here.build_map_cache( 0, true );
    REQUIRE_FALSE( zombie.sees( here, you ) );
    constexpr player_id player{ 1 };
    on_out_of_scope restore_safe_mode( []() { g->set_safe_mode( SAFE_MODE_ON ); } );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player, 30 );
    local_transport transport;
    game_session session( authority, transport );
    monster_ai_profile::statistics decisions;
    restore_on_out_of_scope restore_profile( monster_ai_profile::capture );
    monster_ai_profile::capture = &decisions;
    const auto start_fraction = zombie.realtime_tile_position();
    int quiet_steps = 0;
    for( int i = 0; i < 40; ++i ) {
        session.step( 50ms );
        if( i == 0 ) {
            CHECK( authority.has_dynamic_actors() );
        }
        quiet_steps += !authority.has_dynamic_actors();
    }
    // Probing for a target without finding one should leave the scene idle.
    // The initial decision and periodic status updates still need a refresh.
    CHECK( quiet_steps >= 36 );
    CHECK( zombie.pos_bub( here ) == zombie_start );
    CHECK( zombie.realtime_tile_position() == start_fraction );
    CHECK( decisions.targets.calls == 1 );
    CHECK( decisions.route.calls == 0 );

    SECTION( "the first idle step advances within the current tile" ) {
        for( int i = 0; i < 285 && zombie.realtime_tile_position() == start_fraction; ++i ) {
            session.step( 50ms );
        }
        CHECK( zombie.pos_bub( here ) == zombie_start );
        CHECK( zombie.realtime_tile_position() != start_fraction );
        CHECK( authority.has_dynamic_actors() );
        CHECK( decisions.targets.calls == 2 );
    }
    SECTION( "an audible sound wakes the zombie on the next step" ) {
        zombie.hear_sound( tripoint_bub_ms( 78, 65, 0 ), 50, 6, true );
        REQUIRE( zombie.wandf > 0 );
        session.step( 50ms );
        CHECK( authority.has_dynamic_actors() );
        CHECK( decisions.targets.calls == 2 );
        CHECK( zombie.realtime_tile_position() != start_fraction );
    }
    SECTION( "a newly visible player wakes the zombie within half a second" ) {
        // A vocalization can consume a full action before the first stride.
        zombie.disable_special( "PARROT" );
        zombie.disable_special( "PARROT_AT_DANGER" );
        zombie.anger = 100;
        zombie.morale = 100;
        zombie.aggro_character = true;
        for( int y = 64; y <= 66; ++y ) {
            here.ter_set( tripoint_bub_ms( 68, y, 0 ), ter_str_id( "t_grass" ) );
        }
        here.build_map_cache( 0, true );
        REQUIRE( zombie.sees( here, you ) );
        REQUIRE( zombie.attitude_to( you ) == Creature::Attitude::HOSTILE );
        REQUIRE( zombie.can_move_to( zombie_start + tripoint_rel_ms::west ) );
        for( int i = 0; i < 10; ++i ) {
            session.step( 50ms );
        }
        CHECK( decisions.targets.calls == 2 );
        CHECK( zombie.get_dest() == you.pos_abs() );
        CHECK( zombie.pos_bub( here ) == zombie_start );
        CHECK( zombie.realtime_tile_position()[0] < start_fraction[0] );
    }
    SECTION( "damage wakes the zombie on the next step" ) {
        zombie.set_hp( zombie.get_hp() - 1 );
        session.step( 50ms );
        CHECK( decisions.targets.calls == 2 );
    }
}

TEST_CASE( "realtime_monster_steers_toward_subtile_player_position",
           "[simulation_mode][realtime_native][realtime_monster_speed]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_map();
    clear_avatar();
    set_time_to_day();
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms start( 65, 65, 0 );
    const tripoint_bub_ms zombie_start( 69, 65, 0 );
    you.setpos( here, start );
    you.set_realtime_tile_position( 0.5, 0.85 );
    const ter_str_id wall( "t_wall" );
    for( int x = 67; x <= 70; ++x ) {
        here.ter_set( tripoint_bub_ms( x, 64, 0 ), wall );
        here.ter_set( tripoint_bub_ms( x, 66, 0 ), wall );
    }
    monster &zombie = spawn_test_monster( "mon_test_zombie", zombie_start );
    here.build_map_cache( 0, true );
    REQUIRE( zombie.sees( here, you ) );
    constexpr player_id player{ 1 };
    on_out_of_scope restore_safe_mode( []() { g->set_safe_mode( SAFE_MODE_ON ); } );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player, 30 );
    local_transport transport;
    game_session session( authority, transport );

    const int native_cost = zombie.calc_movecost( here, zombie_start,
                            zombie_start + tripoint_rel_ms::west );
    REQUIRE( native_cost > 0 );
    session.step( 50ms );
    const auto &first_step = zombie.realtime_tile_position();
    CHECK( std::hypot( first_step[0] - 0.5, first_step[1] - 0.5 ) ==
           Approx( 1.95 * 0.05 * zombie.get_speed() / native_cost ) );
    for( int i = 1; i < 4; ++i ) {
        session.step( 50ms );
    }
    CHECK( zombie.pos_bub( here ) == zombie_start );
    CHECK( zombie.realtime_tile_position()[0] < 0.5 );
    CHECK( zombie.realtime_tile_position()[1] > 0.5 );

    for( int i = 0; i < 25; ++i ) {
        session.step( 50ms );
    }
    CHECK( zombie.pos_bub( here ).x() < zombie_start.x() );
    CHECK( zombie.pos_bub( here ).y() == zombie_start.y() );
    CHECK( zombie.realtime_tile_position()[1] > 0.5 );
}

TEST_CASE( "realtime_monster_checks_a_downspout_before_starting_a_stride",
           "[simulation_mode][realtime_native]" )
{
    clear_map();
    clear_avatar();
    map &here = get_map();
    const tripoint_bub_ms origin( 65, 65, 0 );
    const auto target = origin + tripoint_rel_ms::east;
    get_avatar().setpos( here, target );
    monster &zombie = spawn_test_monster( "mon_zombie_hazmat", origin );
    // Keep the hostile target selected without attacking it or bashing the obstacle.
    zombie.add_effect( efftype_id( "pacified" ), 1_minutes );
    zombie.set_dest( get_avatar().pos_abs() );
    std::optional<tripoint_bub_ms> step;
    const auto walk = [&]( const tripoint_bub_ms &tile, float ) {
        step = tile;
        return zombie.calc_movecost( here, origin, tile ) > 0;
    };
    here.ter_set( target, ter_str_id( "t_gutter_downspout" ) );
    REQUIRE_FALSE( zombie.can_move_to( target ) );
    zombie.set_moves( zombie.get_speed() );
    CHECK( capture_debugmsg_during( [&] {
        zombie.move_with_destination( walk );
    } ).empty() );
    CHECK_FALSE( step );
    CHECK( zombie.pos_bub( here ) == origin );

    here.ter_set( target, ter_str_id( "t_grass" ) );
    REQUIRE( zombie.can_move_to( target ) );
    zombie.set_moves( zombie.get_speed() );
    zombie.move_with_destination( walk );
    REQUIRE( step );
    CHECK( *step == target );
}

TEST_CASE( "realtime_monster_stumbles_use_the_continuous_step_callback",
           "[simulation_mode][realtime_native]" )
{
    clear_map();
    clear_avatar();
    map &here = get_map();
    const tripoint_bub_ms start( 65, 65, 0 );
    monster &zombie = spawn_test_monster( "mon_test_zombie", start );
    zombie.add_effect( efftype_id( "stunned" ), 1_minutes );
    std::optional<tripoint_bub_ms> candidate;
    for( int i = 0; i < 200 && !candidate && zombie.pos_bub( here ) == start; ++i ) {
        zombie.set_moves( zombie.get_speed() );
        zombie.move_with_destination( [&]( const tripoint_bub_ms & tile, float ) {
            candidate = tile;
            return true;
        } );
    }
    CHECK( zombie.pos_bub( here ) == start );
    REQUIRE( candidate );
    CHECK( square_dist( start, *candidate ) == 1 );
}

TEST_CASE( "realtime_trap_only_affects_the_entrant_on_a_shared_tile", "[realtime_native][trap]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    const auto tile = origin + tripoint_rel_ms::east;
    you.setpos( here, origin );
    monster &resident = spawn_test_monster( "mon_cat", tile );
    monster &entrant = spawn_test_monster( "mon_cat", origin + tripoint_rel_ms::north );
    auto &tracker = get_creature_tracker();
    native_player_simulation authority( *g, here, you, tracker, get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    entrant.setpos( here, tile );
    resident.set_realtime_tile_position( 0.8, 0.5 );
    entrant.set_realtime_tile_position( 0.2, 0.5 );
    REQUIRE( resident.pos_abs() == entrant.pos_abs() );
    REQUIRE( tracker.shared_monster( resident ) );
    REQUIRE( tracker.shared_monster( entrant ) );
    here.trap_set( tile, trap_id( "tr_light_snare" ) );
    here.creature_on_trap( entrant, false );
    CHECK( here.tr_at( tile ).is_null() );
    CHECK( entrant.has_effect( efftype_id( "lightsnare" ) ) );
    CHECK_FALSE( resident.has_effect( efftype_id( "lightsnare" ) ) );
}

TEST_CASE( "realtime_restraint_stops_a_monster_mid_stride", "[realtime_native][realtime_monster_speed]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_map();
    clear_avatar();
    set_time_to_day();
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    map &here = get_map();
    avatar &you = get_avatar();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    monster &zombie = spawn_test_monster( "mon_zombie", tripoint_bub_ms( 70, 65, 0 ) );
    here.build_map_cache( 0, true );
    REQUIRE( zombie.sees( here, you ) );
    constexpr player_id player{ 1 };
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player, 30 );
    const auto start = zombie.realtime_tile_position();
    for( int i = 0; i < 40 && zombie.realtime_tile_position() == start; ++i ) {
        authority.step( 50ms, {} );
    }
    const auto position = zombie.realtime_tile_position();
    REQUIRE( position != start );
    const auto tile = zombie.pos_abs();
    zombie.add_effect( efftype_id( "beartrap" ), 1_minutes );
    REQUIRE( zombie.has_movement_impairing_effect() );
    authority.step( 50ms, {} );
    CHECK( zombie.pos_abs() == tile );
    CHECK( zombie.realtime_tile_position() == position );
}

TEST_CASE( "realtime_zombies_use_bounded_strides_in_a_crowd",
           "[simulation_mode][realtime_native][realtime_monster_speed]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_map();
    clear_avatar();
    set_time_to_day();
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    map &here = get_map();
    avatar &you = get_avatar();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    monster &rear = spawn_test_monster( "mon_zombie_hulk", tripoint_bub_ms( 71, 65, 0 ) );
    monster &front = spawn_test_monster( "mon_zombie", tripoint_bub_ms( 70, 65, 0 ) );
    front.disable_special( "PARROT" );
    front.disable_special( "PARROT_AT_DANGER" );
    here.build_map_cache( 0, true );
    REQUIRE( rear.sees( here, you ) );
    REQUIRE( front.sees( here, you ) );
    constexpr player_id player{ 1 };
    on_out_of_scope restore_safe_mode( []() { g->set_safe_mode( SAFE_MODE_ON ); } );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player, 30 );
    local_transport transport;
    game_session session( authority, transport );
    const auto position = []( const monster & z ) {
        const auto &offset = z.realtime_tile_position();
        return world_position{ z.pos_abs().x() + offset[0], z.pos_abs().y() + offset[1], z.posz() };
    };
    const world_position rear_start = position( rear );
    const world_position front_start = position( front );
    for( int i = 0; i < 40; ++i ) {
        const world_position rear_before = position( rear );
        const world_position front_before = position( front );
        const bool pushed = fling_queue::moves_on_ground( front.realtime_entity_id() );
        session.step( 50ms );
        const world_position rear_after = position( rear );
        const world_position front_after = position( front );
        CAPTURE( i, rear.pos_abs(), front.pos_abs() );
        CHECK( std::hypot( rear_after.x - rear_before.x, rear_after.y - rear_before.y ) < 0.08 * 1.95 );
        const double distance = std::hypot( front_after.x - front_before.x, front_after.y - front_before.y );
        if( pushed ) {
            // The hulk paid for the shove. The victim follows a one-tile ground
            // trajectory (at most .346 tiles per axis per 50 ms), not a stride.
            CHECK( distance <= .5 );
            CHECK( creature_progress::get( rear.realtime_entity_id() ).has_value() );
            CHECK_FALSE( creature_progress::get( front.realtime_entity_id() ) );
        } else {
            CHECK( distance < 0.05 * 1.95 );
        }
    }
    CHECK( position( rear ).x < rear_start.x );
    CHECK( position( front ).x < front_start.x );
}

TEST_CASE( "realtime_scent_sampling_respects_barriers", "[simulation_mode][realtime_native][scent]" )
{
    clear_map();
    map &here = get_map();
    scent_map trail( *g );
    trail.reset();
    const tripoint_bub_ms p( 65, 65, 0 );
    const auto east = p + point::east;
    trail.set( east, 400 );
    CHECK( trail.sample_realtime( here, p, { 0.5, 0.5 } ) == 0 );
    CHECK( trail.sample_realtime( here, p, { 0.75, 0.5 } ) == 100 );
    CHECK( trail.sample_realtime( here, east, { 0.25, 0.5 } ) == 300 );
    CHECK( trail.get( p ) == 0 );
    CHECK( trail.get( east ) == 400 );
    trail.set( east + point::south, 800 );
    CHECK( trail.sample_realtime( here, p, { 0.75, 0.75 } ) == 125 );
    here.ter_set( east, ter_str_id( "t_wall" ) );
    CHECK( trail.sample_realtime( here, p, { 0.75, 0.75 } ) == 0 );
}

TEST_CASE( "realtime_same_tile_eye_motion_updates_occlusion", "[simulation_mode][realtime_native][vision]" )
{
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_map();
    clear_avatar();
    set_time_to_day();
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    avatar &you = get_avatar();
    map &here = get_map();
    creature_tracker &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    const tripoint_bub_ms start( 65, 65, 0 );
    const tripoint_bub_ms target( 68, 66, 0 );
    you.setpos( here, start );
    npc &person = spawn_npc( target.xy(), "test_talker" );
    here.ter_set( tripoint_bub_ms( 66, 66, 0 ), ter_str_id( "t_wall" ) );
    on_out_of_scope restore( [&] {
        you.set_realtime_tile_position( 0.5, 0.5 );
        you.set_realtime_view_heading( std::nullopt );
        tracker.set_continuous_projection( previous );
        here.set_seen_cache_dirty( 0 );
    } );
    tracker.set_continuous_projection( false );
    here.build_map_cache( 0, true );
    level_cache &cache = here.access_cache( 0 );
    const float classic = cache.seen_cache[target.x()][target.y()];
    tracker.set_continuous_projection( true );
    you.set_realtime_tile_position( 0.5, 0.85 );
    here.build_map_cache( 0, true );
    REQUIRE( cache.realtime_eye );
    CHECK( cache.seen_cache[target.x()][target.y()] == LIGHT_TRANSPARENCY_SOLID );
    CHECK_FALSE( you.Creature::sees( here, person, true ) );
    you.set_realtime_tile_position( 0.5, 0.15 );
    here.build_map_cache( 0, true );
    CHECK( you.pos_bub( here ) == start );
    CHECK( cache.seen_cache[target.x()][target.y()] > 0.1f );
    CHECK( you.Creature::sees( here, person, true ) );
    SECTION( "a zero direct ray preserves alternate senses and a moved eye" ) {
        visibility_variables visibility;
        float &source = cache.sm[target.x()][target.y()];
        float &camera = cache.camera_cache[target.x()][target.y()];
        restore_on_out_of_scope restore_source( source );
        restore_on_out_of_scope restore_camera( camera );
        you.set_realtime_tile_position( 0.5, 0.85 );
        here.build_map_cache( 0, true );
        REQUIRE( cache.seen_cache[target.x()][target.y()] == 0.0f );
        source = 1.0f;
        camera = 0.0f;
        CHECK( here.apparent_light_at_raw( target, visibility ) == lit_level::BLANK );
        visibility.u_clairvoyance = 10;
        CHECK( here.apparent_light_at_raw( target, visibility ) == lit_level::BRIGHT );
        visibility.u_clairvoyance = 0;
        camera = VISIBILITY_FULL;
        CHECK( here.apparent_light_at_raw( target, visibility ) == lit_level::BRIGHT );
        camera = 0.0f;
        you.set_realtime_tile_position( 0.5, 0.15 );
        CHECK( here.apparent_light_at_raw( target, visibility ) == lit_level::BRIGHT );
    }
    SECTION( "queries between redraws follow both sides of a corner" ) {
        you.set_realtime_tile_position( 0.5, 0.85 );
        CHECK( map::apparent_light_helper( cache, target ).obstructed );
        here.build_map_cache( 0, true );
        you.set_realtime_tile_position( 0.5, 0.15 );
        CHECK_FALSE( map::apparent_light_helper( cache, target ).obstructed );
    }
    SECTION( "crouching masks a nearby window only while adjacent" ) {
        here.ter_set( tripoint_bub_ms( 66, 65, 0 ), ter_str_id( "t_window" ) );
        you.toggle_crouch_mode();
        on_out_of_scope stand( [&] {
            you.toggle_crouch_mode();
        } );
        REQUIRE( you.is_crouching() );
        here.build_map_cache( 0, true );
        REQUIRE( cache.transparency_cache[66][65] > LIGHT_TRANSPARENCY_SOLID );
        CHECK( cache.vision_transparency_cache[66][65] == LIGHT_TRANSPARENCY_SOLID );
        you.setpos( here, tripoint_bub_ms( 64, 65, 0 ) );
        here.build_map_cache( 0, true );
        CHECK( cache.vision_transparency_cache[66][65] == cache.transparency_cache[66][65] );
    }
    SECTION( "a camera can see a tile outside the view cone" ) {
        you.set_realtime_view_heading( 270 );
        CHECK_FALSE( you.Creature::sees( here, person, true ) );
        CHECK( map::apparent_light_helper( cache, target ).obstructed );
        cache.camera_cache[target.x()][target.y()] = VISIBILITY_FULL;
        CHECK_FALSE( map::apparent_light_helper( cache, target ).obstructed );
        cache.camera_cache[target.x()][target.y()] = 0;
    }
    SECTION( "haze blocks actors even when checking without a light threshold" ) {
        auto &coefficient = cache.vision_transparency_cache[66][65];
        restore_on_out_of_scope restore_air( coefficient );
        coefficient = 4.0f;
        CHECK_FALSE( you.Creature::sees( here, person, true ) );
    }
    SECTION( "classic visibility is restored without crossing a tile" ) {
        tracker.set_continuous_projection( false );
        here.build_map_cache( 0, true );
        CHECK_FALSE( cache.realtime_eye );
        CHECK( cache.seen_cache[target.x()][target.y()] == Approx( classic ) );
    }
}

TEST_CASE( "realtime_npc_mount_search_binds_the_animal_and_rides_in_substeps",
           "[simulation_mode][realtime_native][npc][mount]" )
{
    using namespace realtime;
    scoped_rng_restore restore_random;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    avatar &you = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms start( 72, 65, 0 );
    const auto west = start + tripoint_rel_ms::west;
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    for( int x = 64; x <= 75; ++x ) {
        here.ter_set( tripoint_bub_ms( x, 64, 0 ), ter_str_id( "t_rock" ) );
        here.ter_set( tripoint_bub_ms( x, 66, 0 ), ter_str_id( "t_rock" ) );
    }
    npc &person = spawn_npc( west.xy(), "test_talker" );
    // Random starting nutrition can exceed the mount limit or divert the
    // follower to a personal need before the first step.
    const auto initial_tile = person.pos_bub( here );
    person.set_base_height( 170 );
    clear_character( person, true );
    person.setpos( here, initial_tile );
    person.set_fac( faction_id( "your_followers" ) );
    person.set_attitude( NPCATT_FOLLOW );
    person.set_skill_level( skill_id( "survival" ), 5 );
    monster &horse = spawn_test_monster( "mon_horse", start );
    horse.friendly = -1;
    horse.add_effect( efftype_id( "pet" ), 1_turns, true );
    horse.set_realtime_tile_position( 0.42, 0.53 );
    on_out_of_scope cleanup( [&] {
        if( person.is_mounted() ) {
            person.remove_effect( efftype_id( "riding" ) );
            person.mounted_creature = nullptr;
            horse.mounted_player = nullptr;
            horse.mounted_player_id = character_id();
            horse.remove_effect( efftype_id( "ridden" ) );
        }
        g->set_safe_mode( SAFE_MODE_ON );
    } );
    here.build_map_cache( 0, true );
    constexpr player_id player{ 1 };
    auto &tracker = get_creature_tracker();
    native_player_simulation authority( *g, here, you, tracker, get_weather(),
                                        get_timed_events(), get_scent(), player, 50 );
    const entity_id rider_id{ person.realtime_entity_id() };
    const entity_id horse_id{ horse.realtime_entity_id() };
    const auto check_pair = [&]() {
        REQUIRE( person.is_mounted() );
        CHECK( person.pos_abs() == horse.pos_abs() );
        CHECK( person.realtime_tile_position() == horse.realtime_tile_position() );
        const auto pos = person.pos_abs();
        const auto state = authority.snapshot( player, { { { pos.x() - 2.0, pos.y() - 2.0, pos.z() },
                { pos.x() + 2.0, pos.y() + 2.0, pos.z() } } } );
        REQUIRE( state.entities.count( rider_id ) == 1 );
        REQUIRE( state.entities.count( horse_id ) == 1 );
        CHECK( state.entities.at( rider_id ).position == state.entities.at( horse_id ).position );
        CHECK( state.entities.at( rider_id ).position.x == Approx( pos.x() +
                person.realtime_tile_position()[0] ) );
    };
    SECTION( "an order can resume after saving without a tile lookup" ) {
        person.setpos( here, start + tripoint_rel_ms( -3, 0, 0 ) );
        CHECK( person.get_weight() <= horse.get_weight() * horse.get_mountable_weight_ratio() );
        REQUIRE( person.can_mount( horse ) );
        talk_function::find_mount( person );
        REQUIRE( person.activity.id() == activity_id( "ACT_FIND_MOUNT" ) );
        std::ostringstream saved;
        JsonOut out( saved );
        person.activity.serialize( out );
        player_activity restored;
        restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
        REQUIRE( restored.monsters.empty() );
        person.chosen_mount.reset();
        person.activity = std::move( restored );
        REQUIRE( mount_search_target( person.activity, tracker ) == &horse );
        const auto before = person.pos_abs();
        authority.step( 50ms, {} );
        CHECK( person.pos_abs() == before );
        CHECK( person.realtime_tile_position()[0] > 0.5 );
        for( int i = 0; i < 80 && !person.is_mounted(); ++i ) {
            authority.step( 50ms, {} );
        }
        check_pair();
        CHECK( person.mounted_creature.get() == &horse );
        CHECK_FALSE( person.has_player_activity() );
        talk_function::dismount( person );
        CHECK_FALSE( person.is_mounted() );
        CHECK_FALSE( horse.mounted_player );
        CHECK_FALSE( horse.mounted_player_id.is_valid() );
    }
    SECTION( "an invalid identity must not select another animal at the tile" ) {
        talk_function::find_mount( person );
        REQUIRE( person.activity.str_values.size() == 3 );
        person.activity.str_values[1] = "0";
        person.activity.monsters.clear();
        authority.step( 50ms, {} );
        CHECK_FALSE( person.is_mounted() );
        CHECK_FALSE( person.has_player_activity() );
    }
    SECTION( "riding uses the original speed and carried weight" ) {
        person.mount_creature( horse );
        REQUIRE( person.realtime_tile_position() == horse.realtime_tile_position() );
        const double before = horse.realtime_tile_position()[0];
        const double speed = 2.4375 * person.get_speed() /
                             person.mounted_move_cost( 50 * here.move_cost( start ), false );
        const double dx = before + 0.5;
        const double dy = horse.realtime_tile_position()[1] - 0.5;
        authority.step( 50ms, {} );
        check_pair();
        CHECK( person.realtime_tile_position()[0] ==
               Approx( before - 0.05 * speed * dx / std::hypot( dx, dy ) ).margin( 0.0001 ) );
        SECTION( "continue across a tile boundary" ) {
            for( int i = 0; i < 40 && person.pos_bub( here ) == start; ++i ) {
                authority.step( 50ms, {} );
                check_pair();
            }
            CHECK( person.pos_bub( here ) == west );
        }
        SECTION( "a wall or low furniture placed mid-stride stops both" ) {
            // Close the far end as well so a legal detour cannot mask a blocked step.
            here.ter_set( start + tripoint_rel_ms::east, ter_str_id( "t_rock" ) );
            if( GENERATE( false, true ) ) {
                here.furn_set( west, furn_str_id( "f_chair" ) );
                REQUIRE( here.passable( west ) );
                CHECK( mount_blocked( person, here, west ) );
            } else {
                here.ter_set( west, ter_str_id( "t_rock" ) );
            }
            CHECK( person.get_path_avoid()( west ) );
            for( int i = 0; i < 10; ++i ) {
                authority.step( 50ms, {} );
                check_pair();
                CHECK( person.pos_bub( here ) == start );
            }
        }
        SECTION( "restraint cancels the outstanding stride" ) {
            horse.add_effect( efftype_id( "beartrap" ), 1_minutes );
            const auto offset = horse.realtime_tile_position();
            authority.step( 50ms, {} );
            check_pair();
            CHECK( horse.realtime_tile_position() == offset );
        }
    }
}

TEST_CASE( "realtime_npc_following_moves_continuously_and_respects_new_walls",
           "[simulation_mode][realtime_native][npc]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_map();
    clear_avatar();
    set_time_to_day();
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    map &here = get_map();
    avatar &you = get_avatar();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const tripoint_bub_ms start( 72, 65, 0 );
    const tripoint_bub_ms west = start + tripoint_rel_ms::west;
    const ter_str_id wall( "t_rock" );
    for( int x = 64; x <= 74; ++x ) {
        here.ter_set( tripoint_bub_ms( x, 64, 0 ), wall );
        here.ter_set( tripoint_bub_ms( x, 66, 0 ), wall );
    }
    here.ter_set( tripoint_bub_ms( 64, 65, 0 ), wall );
    here.ter_set( tripoint_bub_ms( 74, 65, 0 ), wall );
    npc &person = spawn_npc( start.xy(), "test_talker" );
    person.set_fac( faction_id( "your_followers" ) );
    person.set_attitude( NPCATT_FOLLOW );
    here.build_map_cache( 0, true );
    REQUIRE( person.sees( here, you ) );

    SECTION( "the native movement entry still commits a classic grid step" ) {
        person.move_to( west );
        CHECK( person.pos_bub( here ) == west );
        CHECK( person.realtime_tile_position()[0] == 0.5 );
    }
    SECTION( "the authority advances the follower in substeps" ) {
        constexpr player_id player{ 1 };
        on_out_of_scope restore_safe_mode( []() { g->set_safe_mode( SAFE_MODE_ON ); } );
        native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                            get_timed_events(), get_scent(), player, 30 );
        local_transport transport;
        game_session session( authority, transport );
        const tripoint_abs_ms origin = person.pos_abs();
        const entity_id id{ person.realtime_entity_id() };
        const region_bounds region{ { origin.x() - 12.0, origin.y() - 12.0, 0 },
                                   { origin.x() + 12.0, origin.y() + 12.0, 0 } };
        REQUIRE( id.value != 0 );
        session.step( 50ms );
        REQUIRE( person.pos_bub( here ) == start );
        const double npc_cost = person.run_cost( 50 * here.move_cost( start ), false );
    const double expected_stride = 0.05 * 2.4375 * person.get_speed() / npc_cost;
    CHECK( 0.5 - person.realtime_tile_position()[0] == Approx( expected_stride ) );
        const world_snapshot snapshot = session.snapshot( player, { region } );
        REQUIRE( snapshot.entities.count( id ) == 1 );
        CHECK( snapshot.entities.at( id ).kind == entity_kind::npc );
        CHECK( snapshot.entities.at( id ).position.x == origin.x() + person.realtime_tile_position()[0] );

        SECTION( "a restraint cancels an unfinished following step" ) {
            const auto position = person.realtime_tile_position();
            person.add_effect( efftype_id( "beartrap" ), 1_minutes, bodypart_id( "leg_l" ) );
            REQUIRE( person.has_movement_impairing_effect() );
            session.step( 50ms );
            CHECK( person.pos_bub( here ) == start );
            CHECK( person.realtime_tile_position() == position );
        }
        SECTION( "a guard order cancels the unfinished following step" ) {
            const auto position = person.realtime_tile_position();
            talk_function::assign_guard( person );
            session.step( 50ms );
            CHECK( person.pos_bub( here ) == start );
            CHECK( person.realtime_tile_position() == position );
        }
        SECTION( "a new wall stops the current step until the route is clear" ) {
            here.ter_set( west, wall );
            for( int i = 0; i < 20; ++i ) {
                session.step( 50ms );
            }
            CHECK( person.pos_bub( here ) == start );

            here.ter_set( west, ter_str_id( "t_grass" ) );
            here.build_map_cache( 0, true );
            for( int i = 0; i < 100 && person.pos_bub( here ) != west; ++i ) {
                session.step( 50ms );
            }
            CHECK( person.pos_bub( here ) == west );
            CHECK( person.realtime_entity_id() == id.value );
        }
    }
}

TEST_CASE( "room_manifest_uses_modern_world_settings_and_mod_order", "[world][realtime_session]" )
{
    WORLD world( "Room settings" );
    realtime::room_config config;
    CHECK_FALSE( world.configure_realtime_room( config ) );
    world.load_options( json_loader::from_string( R"([
        {"name":"WORLD_SIMULATION_MODE","value":"modern_realtime"},
        {"name":"REALTIME_DAY_MINUTES","value":"50"}
    ])" ).get_array() );
    world.active_mod_order = { mod_id( "dda" ) };
    REQUIRE( world.configure_realtime_room( config ) );
    CHECK( config.world_save_id == world.world_name );
    CHECK( config.day_minutes == 50 );
    REQUIRE( config.data.mods.size() == 1 );
    CHECK( config.data.mods.front().first == "dda" );
    CHECK_FALSE( config.data.game_version.empty() );
    const auto prior = config.data;
    world.active_mod_order.push_back( mod_id( "missing_realtime_test_mod" ) );
    CHECK_FALSE( world.configure_realtime_room( config ) );
    CHECK( config.data == prior );
}

TEST_CASE( "world_simulation_settings_default_to_classic", "[world][simulation_mode]" )
{
    WORLD world( "World simulation settings" );
    CHECK( world.simulation_settings().mode == world_simulation_mode::classic );
    CHECK( world.simulation_settings().day_minutes == 50 );
    CHECK( WORLD().simulation_settings().day_minutes == 50 );
    CHECK_FALSE( world.simulation_settings().keep_inventory_on_death );
    world.load_options( json_loader::from_string( R"([
        {"name":"WORLD_END","value":"keep"},
        {"name":"MULTIPLAYER_KEEP_INVENTORY","value":"true"},
        {"name":"REALTIME_DAY_MINUTES","value":"37"}
    ])" ).get_array() );
    CHECK( world.simulation_settings().mode == world_simulation_mode::classic );
    CHECK( world.simulation_settings().day_minutes == 50 );
    CHECK_FALSE( world.simulation_settings().keep_inventory_on_death );
    CHECK( world.WORLD_OPTIONS.at( "WORLD_END" ).getValue() == "keep" );
    world.load_options( json_loader::from_string( R"([
        {"name":"WORLD_SIMULATION_MODE","value":"modern_realtime"},
        {"name":"REALTIME_DAY_MINUTES","value":"30"}
    ])" ).get_array() );
    CHECK( world.simulation_settings().mode == world_simulation_mode::modern_realtime );
    CHECK( world.simulation_settings().day_minutes == 30 );
    CHECK_FALSE( world.simulation_settings().keep_inventory_on_death );
}

TEST_CASE( "multiplayer_save_recovers_interrupted_publication", "[world][realtime][savegame][mp_recovery]" )
{
    namespace fs = std::filesystem;
    WORLD *world = world_generator->make_new_world( std::vector<mod_id>{} );
    REQUIRE( world );
    on_out_of_scope cleanup( [world]() {
        world_generator->delete_world( world->world_name, true );
    } );
    REQUIRE( world->save() );
    const auto root = world->folder_path().get_unrelative_path();
    const auto records = root / "multiplayer";
    const auto stage = root / ".realtime-pending-123";
    REQUIRE( fs::create_directory( records ) );
    REQUIRE( fs::create_directory( stage ) );
    const auto journal = records / ".publishing";
    const auto guest = records / "test.guest.json";
    const auto memory = records / "test.explored.json";
    const auto master = root / SAVE_MASTER;
    const auto hash = []( const std::string &value ) {
        std::uint64_t result = 14695981039346656037ULL;
        for( const unsigned char byte : value ) {
            result = ( result ^ byte ) * 1099511628211ULL;
        }
        return result;
    };
    const auto read = []( const fs::path &file ) {
        std::string result;
        std::ifstream( file ) >> result;
        return result;
    };
    std::ofstream( master ) << "fresh";
    std::ofstream( stage / "previous" ) << "original";
    std::ofstream( stage / "character" ) << "staged";
    SECTION( "solo master and player recover as one generation" ) {
        const bool committed = GENERATE( false, true );
        const bool first_save = GENERATE( false, true );
        const auto player = root / "solo.sav";
        std::ofstream( journal ) << "MP1 .realtime-pending-123 1\nMASTER "
                                 << !first_save << ' ' << ( first_save ? 0 : hash( "original" ) )
                                 << ' ' << hash( "fresh" ) << '\n';
        if( first_save ) {
            REQUIRE( fs::remove( stage / "previous" ) );
        } else {
            std::ofstream( player ) << "old";
        }
        if( committed ) {
            REQUIRE( rename_file( stage / "character", player ) );
        }
        REQUIRE( realtime::recover_multiplayer_save( root ) );
        CHECK( fs::exists( master ) == ( committed || !first_save ) );
        CHECK( fs::exists( player ) == ( committed || !first_save ) );
        if( committed || !first_save ) {
            CHECK( read( master ) == ( committed ? "fresh" : "original" ) );
            CHECK( read( player ) == ( committed ? "staged" : "old" ) );
        }
        CHECK_FALSE( fs::exists( journal ) );
        CHECK_FALSE( fs::exists( stage ) );
        REQUIRE( realtime::recover_multiplayer_save( root ) );
        return;
    }
    std::ofstream( guest ) << "next";
    std::ofstream( memory ) << "map";
    std::ofstream( stage / "old-0" ) << "prior";
    std::ofstream( journal ) << "MP1 .realtime-pending-123 3\n"
                             << "test.guest.json 1 " << hash( "prior" ) << " " << hash( "next" ) << "\n"
                             << "test.explored.json 0 0 " << hash( "map" ) << "\n"
                             << "MASTER 1 " << hash( "original" ) << " " << hash( "fresh" ) << "\n";
    SECTION( "archive already published" ) {
        fs::rename( stage / "character", root / "published" );
        REQUIRE( realtime::recover_multiplayer_save( root ) );
        CHECK( read( guest ) == "next" );
        CHECK( read( master ) == "fresh" );
        CHECK( read( memory ) == "map" );
    }
    SECTION( "rollback can itself be interrupted" ) {
        fs::rename( stage / "previous", master );
        REQUIRE( realtime::recover_multiplayer_save( root ) );
        CHECK( read( guest ) == "prior" );
        CHECK_FALSE( fs::exists( memory ) );
        CHECK( read( master ) == "original" );
    }
    SECTION( "unpublished master and already published guest" ) {
        fs::rename( master, stage / "master" );
        fs::rename( stage / "previous", master );
        REQUIRE( realtime::recover_multiplayer_save( root ) );
        CHECK( read( guest ) == "prior" );
        CHECK_FALSE( fs::exists( memory ) );
        CHECK( read( master ) == "original" );
    }
    SECTION( "all files checked before restoring any" ) {
        std::ofstream( stage / "old-0" ) << "damaged";
        CHECK_FALSE( realtime::recover_multiplayer_save( root ) );
        CHECK( read( guest ) == "next" );
        CHECK( read( master ) == "fresh" );
        CHECK( read( memory ) == "map" );
        CHECK( fs::exists( journal ) );
        std::ofstream( stage / "old-0" ) << "prior";
        REQUIRE( realtime::recover_multiplayer_save( root ) );
        CHECK( read( guest ) == "prior" );
        CHECK_FALSE( fs::exists( memory ) );
        CHECK( read( master ) == "original" );
    }
    SECTION( "edited files are preserved" ) {
        std::ofstream( memory ) << "modified";
        CHECK_FALSE( realtime::recover_multiplayer_save( root ) );
        CHECK( read( memory ) == "modified" );
        CHECK( read( master ) == "fresh" );
        CHECK( fs::exists( journal ) );
        return;
    }
    SECTION( "invalid relative path" ) {
        std::ofstream( journal ) << "MP1 .realtime-pending-123 2\n../test.guest.json 0 0 0\nMASTER 0 0 0\n";
        CHECK_FALSE( realtime::recover_multiplayer_save( root ) );
        CHECK( fs::exists( journal ) );
        CHECK( read( guest ) == "next" );
        return;
    }
    CHECK_FALSE( fs::exists( journal ) );
    REQUIRE( realtime::recover_multiplayer_save( root ) );
}

TEST_CASE( "solo_new_character_preserves_existing_saves_even_before_menu_refresh",
           "[world][realtime][savegame][solo_respawn]" )
{
    WORLD *world = world_generator->make_new_world( std::vector<mod_id>{} );
    REQUIRE( world );
    on_out_of_scope cleanup( [world]() {
        world_generator->delete_world( world->world_name, true );
    } );
    world->load_options( json_loader::from_string( R"([
        {"name":"WORLD_SIMULATION_MODE","value":"modern_realtime"}
    ])" ).get_array() );
    REQUIRE( world->save() );
    const auto root = world->folder_path().get_unrelative_path();
    const std::string name = "Survivor";
    REQUIRE_FALSE( realtime::new_character_save_id( *world, "" ) );
    CHECK( realtime::new_character_save_id( *world, name ) == name );
    world->add_save( save_t::from_save_id( name ) );
    CHECK( realtime::new_character_save_id( *world, name ) == name + " (2)" );
    const auto plain = root / ( save_t::from_save_id( name + " (2)" ).base_path() + SAVE_EXTENSION );
    const auto compressed = root / ( save_t::from_save_id( name + " (3)" ).base_path() +
                                     SAVE_EXTENSION + ".zzip" );
    std::ofstream( plain ) << "old";
    std::ofstream( compressed ) << "kept";
    CHECK( realtime::new_character_save_id( *world, name ) == name + " (4)" );
    CHECK( std::filesystem::file_size( plain ) == 3 );
    CHECK( std::filesystem::file_size( compressed ) == 4 );
    CHECK( world->world_saves.size() == 1 );
}

TEST_CASE( "realtime_save_stages_both_records_and_rolls_back_a_failed_replacement",
           "[world][realtime][savegame]" )
{
    const bool compressed = GENERATE( false, true );
    WORLD *world = world_generator->make_new_world( std::vector<mod_id>{} );
    REQUIRE( world );
    on_out_of_scope cleanup( [world]() {
        world_generator->delete_world( world->world_name, true );
    } );
    REQUIRE( world->save() );
    const auto root = world->folder_path().get_unrelative_path();
    const auto path = root / ( save_t::from_save_id( "Live" ).base_path() + SAVE_EXTENSION );
    const auto master = root / SAVE_MASTER;
    auto disk = path;
    if( compressed ) {
        disk += ".zzip";
    }
    const auto write_player = []( std::ostream &out ) {
        out << R"({"savegame_loading_version":42,"turn":1,"levx":1,"levy":1,"levz":0,)"
            << R"("om_x":0,"om_y":0,"player":{"name":"Live"}})";
    };
    const auto write_master = []( std::ostream &out ) {
        out << "# version 42\n" << R"({"next_mission_id":1,"next_npc_id":2,"factions":[]})";
    };
    const auto incomplete = []( std::ostream &out ) {
        out << "{}";
    };
    const auto failed = []( std::ostream &out ) {
        out << "partial";
        out.setstate( std::ios::failbit );
    };
    CHECK_FALSE( realtime::can_quickload( path, compressed ) );
    {
        realtime::pending_game_save first( path, compressed );
        REQUIRE( first.prepare( write_player, write_master ) );
        CHECK_FALSE( std::filesystem::exists( disk ) );
        CHECK_FALSE( std::filesystem::exists( master ) );
        REQUIRE( first.commit() );
        CHECK_FALSE( first.commit() );
    }
    REQUIRE( realtime::can_quickload( path, compressed ) );
    {
        realtime::pending_game_save cancelled( path, compressed );
        REQUIRE( cancelled.prepare( incomplete, incomplete ) );
    }
    {
        realtime::pending_game_save broken( path, compressed );
        CHECK_FALSE( broken.prepare( failed, write_master ) );
        CHECK_FALSE( broken.commit() );
        realtime::pending_game_save broken_master( path, compressed );
        CHECK_FALSE( broken_master.prepare( write_player, failed ) );
        CHECK_FALSE( broken_master.commit() );
    }
    REQUIRE( realtime::can_quickload( path, compressed ) );
#if defined(_WIN32)
    {
        realtime::pending_game_save retry( path, compressed );
        REQUIRE( retry.prepare( write_player, write_master ) );
        // A temporary reader can allow reads and writes but prevent replacement.
        std::ifstream reader( disk, std::ios::binary );
        REQUIRE( reader.is_open() );
        auto release = std::async( std::launch::async, [&reader]() {
            std::this_thread::sleep_for( std::chrono::milliseconds( 80 ) );
            reader.close();
        } );
        CHECK( retry.commit() );
        release.get();
        REQUIRE( realtime::can_quickload( path, compressed ) );
    }
#endif
    {
        const auto blocked = root / ( save_t::from_save_id( "Blocked" ).base_path() + SAVE_EXTENSION );
        auto target = blocked;
        if( compressed ) {
            target += ".zzip";
        }
        REQUIRE( std::filesystem::create_directory( target ) );
        const auto folder = root / "multiplayer";
        REQUIRE( std::filesystem::is_directory( folder ) );
        REQUIRE( std::filesystem::is_regular_file( folder / ".publish-lock" ) );
#if defined(_WIN32)
        // A valid save directory can fit even when its journal and temp
        // filenames require the extended Windows path syntax.
        const auto full = std::filesystem::absolute( root );
        REQUIRE( full.native().size() < 231 );
        const auto deep = full / std::string( 231 - full.native().size(), 'p' );
        REQUIRE( std::filesystem::create_directory( deep ) );
        const auto deep_file = deep / path.filename();
        realtime::pending_game_save long_save( deep_file, compressed );
        REQUIRE( long_save.prepare( write_player, write_master ) );
        REQUIRE( long_save.commit() );
        REQUIRE( realtime::can_quickload( deep_file, compressed ) );
        const auto custom = deep / "profile-base-colors.json";
        REQUIRE( copy_file( PATH_INFO::colors(), cata_path( cata_path::root_path::unknown, custom ) ) );
        CHECK( std::filesystem::file_size( custom ) > 0 );
#endif
        // An in-progress publication appearing after prepare must block solo too.
        {
            realtime::pending_game_save solo( path, compressed );
            REQUIRE( solo.prepare( incomplete, incomplete ) );
            const auto journal = folder / ".publishing";
            std::ofstream( journal ) << "busy";
            CHECK_FALSE( solo.commit() );
            REQUIRE( std::filesystem::remove( journal ) );
            REQUIRE( realtime::can_quickload( path, compressed ) );
        }
        const auto guest = folder / "existing.guest.json";
        const auto map_memory = folder / "new.explored.json";
        std::ofstream( guest ) << "prior";
        {
            realtime::pending_game_save broken_sidecar( path, compressed );
            REQUIRE( broken_sidecar.prepare( write_player, write_master ) );
            REQUIRE( broken_sidecar.stage_multiplayer( guest, incomplete ) );
            CHECK_FALSE( broken_sidecar.stage_multiplayer( map_memory, failed ) );
            CHECK_FALSE( broken_sidecar.commit() );
        }
        realtime::pending_game_save replacement( blocked, compressed );
        REQUIRE( replacement.prepare( write_player, incomplete ) );
        REQUIRE( replacement.stage_multiplayer( guest, incomplete ) );
        REQUIRE( replacement.stage_multiplayer( map_memory, incomplete ) );
        CHECK_FALSE( std::filesystem::exists( map_memory ) );
        CHECK_FALSE( replacement.commit() );
        std::string saved;
        std::ifstream( guest ) >> saved;
        CHECK( saved == "prior" );
        CHECK_FALSE( std::filesystem::exists( map_memory ) );
        CHECK( std::filesystem::is_directory( target ) );
    }
    REQUIRE( realtime::can_quickload( path, compressed ) );
    {
        realtime::pending_game_save invalid( path, compressed );
        REQUIRE( invalid.prepare( incomplete, write_master ) );
        REQUIRE( invalid.commit() );
        CHECK_FALSE( realtime::can_quickload( path, compressed ) );
    }
    {
        realtime::pending_game_save restored( path, compressed );
        REQUIRE( restored.prepare( write_player, write_master ) );
        const auto guest = root / "multiplayer" / "existing.guest.json";
        REQUIRE( restored.stage_multiplayer( guest, incomplete ) );
        REQUIRE( restored.commit() );
        std::string saved;
        std::ifstream( guest ) >> saved;
        CHECK( saved == "{}" );
        REQUIRE( realtime::can_quickload( path, compressed ) );
    }
    std::ofstream( master, std::ios::trunc ) << "{";
    CHECK_FALSE( realtime::can_quickload( path, compressed ) );
    for( const auto &entry : std::filesystem::directory_iterator( root ) ) {
        CHECK( entry.path().filename().u8string().find( ".realtime-pending-" ) != 0 );
    }
}

TEST_CASE( "realtime_world_rediscovers_character_saves_after_reopening", "[world][realtime][savegame]" )
{
    const bool compressed = GENERATE( false, true );
    override_option compression( "WORLD_COMPRESSION2", compressed ? "true" : "false" );
    WORLD *world = world_generator->make_new_world( std::vector<mod_id>{} );
    REQUIRE( world );
    on_out_of_scope cleanup( [world]() {
        world_generator->delete_world( world->world_name, true );
    } );
    world->load_options( json_loader::from_string( R"([
        {"name":"WORLD_SIMULATION_MODE","value":"modern_realtime"},
        {"name":"REALTIME_DAY_MINUTES","value":"37"},
        {"name":"MULTIPLAYER_KEEP_INVENTORY","value":"true"}
    ])" ).get_array() );
    REQUIRE( world->save() );
    REQUIRE( world->has_compression_enabled() == compressed );
    const auto directory = world->folder_path();
    const auto character = save_t::from_save_id( "幸存者 01" );
    const auto other = save_t::from_save_id( "Other" );
    const std::string suffix = compressed ? ".sav.zzip" : ".sav";
    const auto put = [&]( const std::string &filename ) {
        write_to_file( directory / filename, []( std::ostream &out ) {
            out << "{}";
        } );
    };
    const std::string main_file = character.base_path() + ".sav";
    if( compressed ) {
        auto archive = zzip::load( ( directory / ( main_file + ".zzip" ) ).get_unrelative_path() );
        REQUIRE( archive );
        REQUIRE( archive->add_file( main_file, "{}" ) );
    } else {
        put( main_file );
    }
    const auto empty = save_t::from_save_id( "Interrupted" );
    std::ofstream( ( directory / ( empty.base_path() + suffix ) ).get_unrelative_path() ).close();
    put( character.base_path() + suffix + ".tmp" );
    put( other.base_path() + suffix + ".bak" );
    put( other.base_path() + ( compressed ? ".sav" : ".sav.zzip" ) );
    REQUIRE( assure_dir_exist( directory / ( other.base_path() + suffix ) ) );
    WORLD reopened( world->world_name );
    REQUIRE( reopened.load_options() );
    REQUIRE( reopened.simulation_settings().day_minutes == 37 );
    CHECK( reopened.simulation_settings().keep_inventory_on_death );
    reopened.refresh_character_saves();
    reopened.refresh_character_saves();
    REQUIRE( reopened.world_saves.size() == 1 );
    CHECK( reopened.save_exists( character ) );
    CHECK_FALSE( reopened.save_exists( other ) );
}

TEST_CASE( "modern_world_settings_round_trip_and_guard_classic_setup",
           "[world][simulation_mode]" )
{
    WORLD *const world = world_generator->make_new_world( std::vector<mod_id>{} );
    REQUIRE( world );
    on_out_of_scope cleanup( [world]() {
        world_generator->delete_world( world->world_name, true );
    } );
    world->load_options( json_loader::from_string( R"([
        {"name":"REALTIME_DAY_MINUTES","value":"50"},
        {"name":"WORLD_SIMULATION_MODE","value":"modern_realtime"}
    ])" ).get_array() );
    REQUIRE( world->save() );

    WORLD reloaded( world->world_name );
    REQUIRE( reloaded.load_options() );
    CHECK( reloaded.simulation_settings().mode == world_simulation_mode::modern_realtime );
    CHECK( reloaded.simulation_settings().day_minutes == 50 );
    CHECK( reloaded.WORLD_OPTIONS.count( "WORLD_SIMULATION_MODE" ) == 0 );
    CHECK( reloaded.WORLD_OPTIONS.count( "REALTIME_DAY_MINUTES" ) == 0 );
    CHECK( reloaded.simulation_settings().interaction_rate == 10 );
    auto settings = reloaded.simulation_settings();
    settings.interaction_rate = 101;
    CHECK_FALSE( reloaded.update_realtime_settings( settings ) );
    settings.interaction_rate = 100;
    settings.day_minutes = 45;
    settings.keep_inventory_on_death = true;
    REQUIRE( reloaded.update_realtime_settings( settings ) );
    WORLD edited( world->world_name );
    REQUIRE( edited.load_options() );
    CHECK( edited.simulation_settings().interaction_rate == 100 );
    CHECK( edited.simulation_settings().day_minutes == 45 );
    CHECK( edited.simulation_settings().keep_inventory_on_death );
    CHECK( edited.WORLD_OPTIONS.count( "REALTIME_INTERACTION_RATE" ) == 0 );

    if( !modern_realtime_preview_available() ) {
        WORLD *const previous = world_generator->active_world;
        on_out_of_scope restore( [previous]() {
            world_generator->set_active_world( previous );
        } );
        world_generator->set_active_world( &reloaded );
        CHECK_THROWS_AS( g->setup(), std::runtime_error );
    }
}

TEST_CASE( "modern_world_invalid_day_length_uses_default", "[world][simulation_mode]" )
{
    WORLD world( "World simulation settings" );
    world.load_options( json_loader::from_string( R"([
        {"name":"WORLD_SIMULATION_MODE","value":"modern_realtime"},
        {"name":"REALTIME_DAY_MINUTES","value":"30.5"},
        {"name":"REALTIME_INTERACTION_RATE","value":"0"}
    ])" ).get_array() );
    CHECK( world.simulation_settings().mode == world_simulation_mode::modern_realtime );
    CHECK( world.simulation_settings().day_minutes == 50 );
    CHECK( world.simulation_settings().interaction_rate == 10 );
}

TEST_CASE( "classic_realtime_turn_timeout_keeps_the_original_move_scale",
           "[simulation_mode][classic_turn_clock][nogame]" )
{
    CHECK( classic_turn_moves_elapsed( 1h, 0.0f ) == 0 );
    CHECK( classic_turn_moves_elapsed( 1h, classic_turn_duration_zero ) == 0 );
    CHECK( classic_turn_moves_elapsed( 250ms, 0.25f ) == 100 );
    CHECK( classic_turn_moves_elapsed( 252ms, 0.25f ) == 100 );
    CHECK( classic_turn_moves_elapsed( 253ms, 0.25f ) == 101 );
    CHECK( classic_turn_moves_elapsed( 500ms, 1.0f ) == 50 );
}

TEST_CASE( "realtime_checkpoint_replans_only_explicit_local_walks", "[realtime_native][savegame]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_map();
    clear_avatar();
    set_time_to_day();
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    const auto goal = origin + tripoint_rel_ms( 4, 0, 0 );
    you.setpos( here, origin );
    here.build_map_cache( 0, true );
    std::ostringstream stream;
    {
        native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                            get_timed_events(), get_scent(), player_id{ 1 }, 30 );
        authority.start_local_travel( here.get_abs( goal ), 1 );
        REQUIRE( authority.local_travel_active() );
        CHECK_FALSE( authority.checkpoint().local_walk );
        authority.start_local_walk( here.get_abs( goal ) );
        authority.step( 50ms, {} );
        REQUIRE( authority.local_travel_active() );
        JsonOut out( stream );
        authority.checkpoint().serialize( out );
    }
    const auto loaded = save_checkpoint::load( json_loader::from_string( stream.str() ).get_object(), 30 );
    REQUIRE( loaded );
    REQUIRE( loaded->local_walk );
    const auto position = you.realtime_tile_position();
    const bool obstructed = GENERATE( false, true );
    if( obstructed ) {
        here.ter_set( goal, ter_str_id( "t_wall" ) );
    }
    here.build_map_cache( 0, true );
    native_player_simulation resumed( *g, here, you, get_creature_tracker(), get_weather(),
                                      get_timed_events(), get_scent(), player_id{ 1 }, 30, &*loaded );
    CHECK( you.realtime_tile_position() == position );
    CHECK( resumed.local_travel_active() == !obstructed );
    for( int step = 0; step < 120 && resumed.local_travel_active(); ++step ) {
        resumed.step( 50ms, {} );
    }
    CHECK_FALSE( resumed.checkpoint().local_walk );
    CHECK( ( you.pos_bub( here ) == goal ) == !obstructed );
}

TEST_CASE( "realtime_walk_opens_only_the_planned_passage_on_approach",
           "[simulation_mode][realtime_native][realtime_door]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_map();
    clear_avatar();
    set_time_to_day();
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms start( 65, 65, 0 );
    const auto door = start + tripoint_rel_ms( 3, 0, 0 );
    const ter_str_id closed( "t_door_c" );
    const ter_str_id opened( "t_door_o" );
    you.setpos( here, start );
    you.set_moves( 125 );
    here.ter_set( door, closed );
    here.build_map_cache( 0, true );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    REQUIRE( walkable_door( here, door ) );
    authority.start_local_travel( here.get_abs( door ) );
    REQUIRE( authority.local_travel_active() );
    authority.step( 50ms, {} );
    REQUIRE( here.ter( door ) == closed.id() );
    const auto finish = [&]() {
        for( int i = 0; i < 90 && authority.local_travel_active(); ++i ) {
            authority.step( 50ms, {} );
        }
        CHECK_FALSE( authority.local_travel_active() );
        CHECK_FALSE( you.activity );
        CHECK( you.get_moves() == 125 );
    };
    SECTION( "open on arrival without spending an extra action" ) {
        finish();
        CHECK( here.ter( door ) == opened.id() );
        CHECK( you.pos_bub( here ) == door );
    }
    SECTION( "an already open door is never toggled closed" ) {
        here.ter_set( door, opened );
        finish();
        CHECK( here.ter( door ) == opened.id() );
        CHECK( you.pos_bub( here ) == door );
    }
    SECTION( "replacement doors require a new route" ) {
        const ter_str_id replacement( GENERATE( "t_door_locked", "t_door_c_peep" ) );
        here.ter_set( door, replacement );
        finish();
        CHECK( here.ter( door ) == replacement.id() );
        CHECK( you.pos_bub( here ) != door );
    }
    SECTION( "canceling a route leaves no delayed interaction" ) {
        authority.cancel_local_travel();
        for( int i = 0; i < 30; ++i ) {
            authority.step( 50ms, {} );
        }
        CHECK( here.ter( door ) == closed.id() );
    }
    SECTION( "an indoor route opens a window and continues to the next tile" ) {
        const auto beyond = door + tripoint_rel_ms::east;
        for( int x = 0; x <= 4; ++x ) {
            const auto center = start + tripoint_rel_ms( x, 0, 0 );
            here.ter_set( center, ter_str_id( x < 3 ? "t_floor" : "t_pavement" ) );
            here.ter_set( center + tripoint_rel_ms::north, ter_str_id( "t_wall" ) );
            here.ter_set( center + tripoint_rel_ms::south, ter_str_id( "t_wall" ) );
        }
        here.ter_set( door, ter_str_id( "t_window_domestic" ) );
        here.build_map_cache( 0, true );
        REQUIRE_FALSE( here.is_outside( door + tripoint_rel_ms::west ) );
        REQUIRE( you.sees( here, beyond ) );
        authority.start_local_travel( here.get_abs( beyond ) );
        REQUIRE( authority.local_travel_active() );
        finish();
        CHECK( here.ter( door ) == ter_str_id( "t_window_open" ).id() );
        CHECK( you.pos_bub( here ) == beyond );
    }
    SECTION( "an inside-only window cannot be opened from the street" ) {
        const ter_str_id window( "t_window_domestic" );
        here.ter_set( door, window );
        here.build_map_cache( 0, true );
        REQUIRE( here.is_outside( you.pos_bub( here ) ) );
        REQUIRE( walkable_door( here, door ) );
        authority.start_local_travel( here.get_abs( door ) );
        finish();
        CHECK( here.ter( door ) == window.id() );
        CHECK( you.pos_bub( here ) != door );
    }
}

TEST_CASE( "modern_native_session_paces_timed_and_instant_interactions",
           "[simulation_mode][realtime_native]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_map();
    clear_avatar();
    set_time_to_day();
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    override_option legacy_turn_duration( "TURN_DURATION", "0.25" );

    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms start( 65, 65, 0 );
    const tripoint_bub_ms door = start + tripoint_rel_ms::east;
    you.setpos( here, start );
    you.set_moves( 125 );
    const ter_str_id pavement( "t_pavement" );
    const ter_str_id closed_door( "t_door_c" );
    const ter_str_id open_door( "t_door_o" );
    here.ter_set( start, pavement );
    here.ter_set( door, closed_door );
    here.build_map_cache( start.z(), true );
    const time_point calendar_start = calendar::turn;
    constexpr player_id player{ 1 };
    on_out_of_scope restore_safe_mode( []() { g->set_safe_mode( SAFE_MODE_ON ); } );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player, 60 );
    local_transport transport;
    game_session session( authority, transport );

    authority.set_room_work_clock( true );
    const tripoint_abs_ms target = here.get_abs( door );
    authority.stage_local_interaction( 1, [target]( avatar & actor, map & world ) {
        start_door_interaction( actor, world, target );
    } );
    player_command open;
    open.sequence = 1;
    open.local_interaction = true;
    REQUIRE( session.submit( player, open ) );
    session.step( 50ms );
    CHECK( here.ter( door ) == open_door.id() );
    CHECK_FALSE( you.activity );
    CHECK( you.get_moves() == 125 );

    you.assign_activity( activity_id( "ACT_WAIT" ), to_moves<int>( 3_seconds ) );
    session.step( 50ms );
    REQUIRE( you.activity );
    CHECK( you.activity.moves_left == to_moves<int>( 2_seconds ) );
    session.step( 50ms );
    REQUIRE( you.activity );
    CHECK( you.activity.moves_left == to_moves<int>( 1_seconds ) );
    session.step( 50ms );
    CHECK_FALSE( you.activity );
    CHECK( you.get_moves() == 125 );
    CHECK( authority.time().action_time == 200ms );
    CHECK( authority.time().calendar_elapsed == 4800ms );
    CHECK( calendar::turn == calendar_start + 4_seconds );

    here.build_map_cache( start.z(), true );
    level_cache &view = here.access_cache( start.z() );
    view.seen_cache[door.x()][door.y()] = 0.6f;
    view.lm[door.x()][door.y()].fill( 4.0f );
    const float light_before = map::apparent_light_helper( view, door ).apparent_light;
    REQUIRE( light_before > 0.0f );

    const auto standing = authority.player_position();
    const double base_stride = 0.05 * you.get_speed() / you.run_cost( 50 * here.move_cost( start ), false );
    player_command move;
    move.sequence = 2;
    move.movement.x = 1;
    REQUIRE( session.submit( player, move ) );
    session.step( 50ms );
    const auto walking = authority.player_position();
    CHECK( walking.x - standing.x == Approx( 2.4375 * base_stride ) );
    CHECK( you.pos_bub( here ) == start );
    CHECK( map::apparent_light_helper( view, door ).apparent_light > light_before );

    move.sequence = 3;
    move.movement.stance = movement_stance::run;
    REQUIRE( session.submit( player, move ) );
    session.step( 50ms );
    CHECK( you.is_running() );
    CHECK( authority.player_position().x - walking.x > walking.x - standing.x );
    const double running_stride = 0.05 * you.get_speed() /
                                  you.run_cost( 50 * here.move_cost( start ), false );
    CHECK( authority.player_position().x - walking.x == Approx( 2.4375 * 1.35 * running_stride ) );

    move.sequence = 4;
    move.movement.stance = movement_stance::walk;
    REQUIRE( session.submit( player, move ) );
    session.step( 50ms );
    CHECK( you.is_walking() );
}

TEST_CASE( "realtime_2d_player_facing_follows_horizontal_displacement",
           "[simulation_mode][realtime_2d_facing]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms start( 65, 65, 0 );
    you.setpos( here, start );
    here.build_map_cache( start.z(), true );
    REQUIRE_FALSE( g->is_tileset_isometric() );
    constexpr player_id player{ 1 };
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player, 50 );
    local_transport transport;
    game_session session( authority, transport );
    player_command move;
    const auto step = [&]( int x, int y ) {
        move.movement.x = x;
        move.movement.y = y;
        ++move.sequence;
        REQUIRE( session.submit( player, move ) );
        session.step( 50ms );
    };
    you.facing = FacingDirection::RIGHT;
    step( -1, 0 );
    CHECK( you.pos_bub( here ) == start );
    CHECK( authority.player_walk_direction()[0] < 0 );
    CHECK( you.facing == FacingDirection::LEFT );
    step( 0, 0 );
    CHECK( you.facing == FacingDirection::LEFT );
    step( 0, -1 );
    CHECK( authority.player_walk_direction()[1] < 0 );
    CHECK( you.facing == FacingDirection::LEFT );
    step( 1, 1 );
    CHECK( authority.player_walk_direction()[0] > 0 );
    CHECK( you.facing == FacingDirection::RIGHT );
}

TEST_CASE( "realtime_passenger_routes_follow_the_selected_cabin_mount",
           "[simulation_mode][realtime_native][realtime_vehicle_entry]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_map();
    clear_npcs();
    clear_avatar();
    set_time_to_day();
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    you.setpos( here, origin + tripoint_rel_ms::north );
    vehicle *car = here.add_vehicle( vproto_id( "none" ), origin, 0_degrees, 0, 0, false );
    REQUIRE( car );
    on_out_of_scope cleanup( [] { clear_vehicles(); } );
    std::vector<int> parts;
    for( int x = 0; x < 4; ++x ) {
        const point_rel_ms mount( x, 0 );
        REQUIRE( car->install_part( here, mount, vpart_id( "frame" ) ) >= 0 );
        const int index = car->install_part( here, mount, vpart_id( x == 0 || x == 3 ? "seat" : "aisle" ) );
        REQUIRE( index >= 0 );
        parts.push_back( index );
    }
    here.rebuild_vehicle_level_caches();
    here.board_vehicle( origin, &you );
    REQUIRE( passenger_seat( *car, you ) == parts.front() );
    here.build_map_cache( 0, true );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    // Passenger routes, movement and safety checks must not depend on enabling
    // the orthographic driving controls.
    const bool driving_controls = GENERATE( false, true );
    CAPTURE( driving_controls );
    authority.set_2d_vehicle_controls( driving_controls );
    const auto pose = ground_vehicle_pose( *car );
    const auto goal = pick_cabin_destination( here, you, pose, mount_position( *car, parts.back() ) );
    REQUIRE( goal );
    REQUIRE( goal->resolve( here, you ) == parts.back() );
    SECTION( "manual strides follow the parked chassis and leave open edges walkable" ) {
        car->realtime_pose = pose;
        car->realtime_pose->heading = 60.0;
        REQUIRE( cabin_stride( *car, you, 0.5, std::sqrt( 0.75 ) ) );
        CHECK_FALSE( cabin_stride( *car, you, -0.5, -std::sqrt( 0.75 ) ) );
        CHECK_FALSE( cabin_stride( *car, you, 1.0, 0.0 ) );
        CHECK_FALSE( cabin_stride( *car, you, 0.0, 0.0 ) );
        walk_in_vehicle( here, *car, you, 0.2, std::sqrt( 0.12 ) );
        CHECK( cabin_stride( *car, you, 1.0, 0.0 ) );
        walk_in_vehicle( here, *car, you, 0.2, std::sqrt( 0.12 ) );
        CHECK( passenger_seat( *car, you ) == parts[1] );
        CHECK( car->boarded_parts().size() == 1 );
    }
    SECTION( "a directed exit never switches to another landing" ) {
        const auto landing = origin + tripoint_rel_ms::west;
        here.ter_set( landing, ter_id( "t_pavement" ) );
        const auto start = authority.player_position();
        REQUIRE( passenger_exit_clear( here, you, *car, landing ) );
        SECTION( "the chosen landing becomes dangerous before the next step" ) {
            authority.start_local_travel( here.get_abs( landing ) );
            REQUIRE( authority.local_travel_active() );
            here.ter_set( landing, ter_id( "t_water_dp" ) );
        }
        SECTION( "the car starts to move vertically" ) {
            car->vertical_velocity = -1;
            authority.start_local_travel( here.get_abs( landing ) );
            CHECK_FALSE( authority.local_travel_active() );
            car->vertical_velocity = 0;
        }
        SECTION( "an empty diagonal is blocked by the corner" ) {
            const auto diagonal = landing + tripoint_rel_ms::north;
            here.ter_set( diagonal, ter_id( "t_pavement" ) );
            here.ter_set( origin + tripoint_rel_ms::north, ter_id( "t_wall" ) );
            REQUIRE_FALSE( passenger_exit_clear( here, you, *car, diagonal ) );
            authority.start_local_travel( here.get_abs( diagonal ) );
        }
        SECTION( "the passenger walks through an open edge" ) {
            const auto destination = here.get_abs( landing );
            authority.start_local_travel( destination );
            REQUIRE( authority.local_travel_active() );
            for( int i = 0; i < 60 && authority.local_travel_active(); ++i ) {
                authority.step( 50ms, {} );
            }
            CHECK_FALSE( authority.local_travel_active() );
            CHECK_FALSE( you.in_vehicle );
            CHECK( you.pos_abs() == destination );
            return;
        }
        authority.step( 50ms, {} );
        CHECK_FALSE( authority.local_travel_active() );
        CHECK( authority.player_position() == start );
        CHECK( passenger_seat( *car, you ) == parts.front() );
    }
    SECTION( "entering a translated seat keeps the actual distance of each step" ) {
        car->realtime_pose = pose;
        car->realtime_pose->x += 0.40;
        you.set_realtime_tile_position( 0.05, 0.5 );
        REQUIRE( cabin_stride( *car, you, 1.0, 0.0 ) );
        CHECK_FALSE( cabin_stride( *car, you, -1.0, 0.0 ) );
        for( int i = 0; i < 6; ++i ) {
            const double before = you.pos_abs().x() + you.realtime_tile_position()[0];
            walk_in_vehicle( here, *car, you, 0.125, 0 );
            const double after = you.pos_abs().x() + you.realtime_tile_position()[0];
            CHECK( after - before == Approx( 0.125 ) );
            CHECK( passenger_seat( *car, you ) == parts.front() );
        }
        CHECK( you.realtime_tile_position()[0] == Approx( 0.80 ) );
    }
    SECTION( "a passenger can reverse at the exact mount boundary" ) {
        walk_in_vehicle( here, *car, you, 0.5, 0 );
        REQUIRE( passenger_seat( *car, you ) == parts[1] );
        REQUIRE( cabin_stride( *car, you, -1.0, 0.0 ) );
        walk_in_vehicle( here, *car, you, -0.125, 0 );
        CHECK( passenger_seat( *car, you ) == parts[0] );
        CHECK( you.realtime_tile_position()[0] == Approx( 0.875 ) );
    }
    SECTION( "manual movement respects a reserved seat even when it is empty" ) {
        npc &other = spawn_npc( ( origin + tripoint_rel_ms::south ).xy(), "test_talker" );
        other.set_fac( faction_id( "your_followers" ) );
        other.set_attitude( NPCATT_FOLLOW );
        REQUIRE( car->part( parts.back() ).set_crew( other ) );
        REQUIRE( car->part( parts.back() ).crew() == &other );
        CHECK_FALSE( authority.start_cabin_travel( *goal ) );
        for( int i = 0; i < 10; ++i ) {
            walk_in_vehicle( here, *car, you, 0.4, 0 );
        }
        CHECK( passenger_seat( *car, you ) == parts[2] );
        CHECK_FALSE( car->part( parts.back() ).has_flag( vp_flag::passenger_flag ) );
        car->part( parts.back() ).unset_crew();
        walk_in_vehicle( here, *car, you, 0.45, 0 );
        CHECK( passenger_seat( *car, you ) == parts.back() );
    }
    SECTION( "fractional motion blocks both entry and exit even with zero legacy velocity" ) {
        REQUIRE( car->velocity == 0 );
        REQUIRE( can_board_mount( here, *car, parts.back(), you.posz() ) );
        CHECK_FALSE( can_board_mount( here, *car, parts.front(), you.posz() ) );
        car->realtime_pose = pose;
        car->realtime_pose->speed = 0.25;
        CHECK_FALSE( can_board_mount( here, *car, parts.back(), you.posz() ) );
        authority.start_local_travel( here.get_abs( origin + tripoint_rel_ms::west ) );
        CHECK_FALSE( authority.local_travel_active() );
        here.unboard_passenger( you, you.pos_bub( here ) );
        you.setpos( here, origin + tripoint_rel_ms::west );
        authority.start_local_travel( car->abs_part_pos( parts.back() ) );
        CHECK_FALSE( authority.local_travel_active() );
    }
    SECTION( "a selected seat follows the chassis across a ramp" ) {
        REQUIRE( here.supports_zlevels() );
        REQUIRE( ensure_part_identity( *car, parts.front() ) );
        const cabin_destination back{ car->get_safe_reference(), car->part( parts.front() ).mount,
                                      car->part( parts.front() ).realtime_part_id };
        REQUIRE( authority.start_cabin_travel( *goal ) );
        const auto raise = [&]( int x, int z ) {
            for( int part : car->parts_at_relative( point_rel_ms( x, 0 ), true ) ) {
                car->part( part ).precalc[0].z() = z;
            }
        };
        // Support the raised mounts through the one-second gravity pass.
        for( int x : { 2, 3 } ) {
            here.ter_set( origin + tripoint_rel_ms( x, 0, 1 ), ter_str_id( "t_floor" ) );
            raise( x, 1 );
        }
        here.rebuild_vehicle_level_caches();
        CHECK( goal->resolve( here, you ) == -1 );
        car->is_on_ramp = true;
        REQUIRE( goal->resolve( here, you ) == parts.back() );
        CHECK_FALSE( can_board_mount( here, *car, parts.back(), 0 ) );
        SECTION( "reject a two-level gap between adjacent mounts" ) {
            raise( 1, -1 );
            here.rebuild_vehicle_level_caches();
            CHECK( next_cabin_seat( here, *car, you, { { 1, parts.back() } }, 0 ) == -1 );
        }
        SECTION( "change the active layer only when the passenger changes mounts" ) {
            on_out_of_scope restore_level( [&] {
                if( here.get_abs_sub().z() != 0 ) {
                    g->vertical_shift( 0 );
                    g->update_map( you, true );
                }
            } );
            for( int end : { parts.back(), parts.front() } ) {
                if( end == parts.front() ) {
                    REQUIRE( authority.start_cabin_travel( back ) );
                }
                for( int i = 0; i < 120 && authority.local_travel_active(); ++i ) {
                    authority.step( 50ms, {} );
                    const int seat = passenger_seat( *car, you );
                    REQUIRE( seat >= 0 );
                    CHECK( you.posz() == car->abs_part_pos( seat ).z() );
                    CHECK( here.get_abs_sub().z() == you.posz() );
                    CHECK( authority.player_position().z == you.posz() );
                }
                CHECK_FALSE( authority.local_travel_active() );
                CAPTURE( authority.player_position().x, pose.x, you.posz(), car->is_on_ramp, car->is_falling,
                         goal->resolve( here, you ), authority.time().tick.value );
                REQUIRE( passenger_seat( *car, you ) == end );
            }
        }
    }
    SECTION( "approach from outside keeps the seat beyond the first aisle" ) {
        here.unboard_passenger( you, you.pos_bub( here ) );
        const double shift = GENERATE( 0.0, 0.40 );
        car->realtime_pose = pose;
        car->realtime_pose->x += shift;
        // Force boarding through the west opening. Leave clearance for the
        // translated chassis at the closed end of the corridor.
        for( int x = -2; x <= 5; ++x ) {
            for( int y : { -1, 1 } ) {
                here.ter_set( origin + tripoint_rel_ms( x, y, 0 ), ter_str_id( "t_wall" ) );
            }
        }
        here.ter_set( origin + tripoint_rel_ms( 5, 0, 0 ), ter_str_id( "t_wall" ) );
        you.setpos( here, origin + tripoint_rel_ms::west );
        here.build_map_cache( 0, true );
        authority.step( 50ms, {} );
        authority.start_local_travel( car->abs_part_pos( parts.back() ) );
        REQUIRE( authority.local_travel_active() );
        auto previous = authority.player_position();
        SECTION( "a moved vehicle invalidates the approach before boarding" ) {
            car->realtime_pose = pose;
            car->realtime_pose->x += 0.15;
            authority.step( 50ms, {} );
            CHECK_FALSE( authority.local_travel_active() );
            CHECK_FALSE( you.in_vehicle );
            CHECK( authority.player_position() == previous );
        }
        SECTION( "walk through intermediate mounts without snapping" ) {
            bool crossed_aisle = false;
            for( int i = 0; i < 160 && authority.local_travel_active(); ++i ) {
                authority.step( 50ms, {} );
                const auto now = authority.player_position();
                CHECK( std::hypot( now.x - previous.x, now.y - previous.y ) <= 0.500001 );
                previous = now;
                crossed_aisle |= passenger_seat( *car, you ) == parts[1];
            }
            CHECK( crossed_aisle );
            CHECK_FALSE( authority.local_travel_active() );
            CHECK( passenger_seat( *car, you ) == parts.back() );
            CHECK( car->boarded_parts().size() == 1 );
            CHECK( previous.x == Approx( pose.x + shift + 3.0 ).margin( 0.001 ) );
        }
    }
    SECTION( "inverse projection follows the rendered turn and sub-tile translation" ) {
        auto visual = pose;
        visual.heading = 90;
        visual.x += 0.35;
        visual.y -= 0.25;
        const auto local = goal->mount - car->pivot_anchor[0];
        const auto picked = pick_cabin_destination( here, you, visual,
                            { visual.x - local.y(), visual.y + local.x(), you.posz() } );
        REQUIRE( picked );
        CHECK( picked->part_id == goal->part_id );
        CHECK_FALSE( pick_cabin_destination( here, you, visual,
                     { visual.x - local.y() + 1.0, visual.y + local.x(), you.posz() } ) );
    }
    SECTION( "steps through the aisle while parked or coasting" ) {
        const bool rolling = GENERATE( false, true );
        if( rolling ) {
            car->realtime_pose = pose;
            car->velocity = 500;
            car->realtime_pose->speed = car->velocity;
        }
        REQUIRE( authority.start_cabin_travel( *goal ) );
        double previous = 0.0;
        for( int i = 0; i < 120 && authority.local_travel_active(); ++i ) {
            authority.step( 50ms, {} );
            REQUIRE( you.in_vehicle );
            const double relative = authority.player_position().x - ground_vehicle_pose( *car ).x;
            CHECK( std::abs( relative - previous ) <= 0.500001 );
            previous = relative;
        }
        CHECK_FALSE( authority.local_travel_active() );
        CHECK( passenger_seat( *car, you ) == parts.back() );
        CHECK( car->boarded_parts().size() == 1 );
        CHECK( previous == Approx( 3.0 ).margin( 0.001 ) );
        if( rolling ) {
            CHECK( ground_vehicle_pose( *car ).x > pose.x );
        }
    }
    SECTION( "switching the camera during a walk preserves the seat destination" ) {
        REQUIRE( authority.start_cabin_travel( *goal ) );
        authority.step( 50ms, {} );
        REQUIRE( authority.local_travel_active() );
        authority.set_2d_vehicle_controls( !driving_controls );
        for( int i = 0; i < 120 && authority.local_travel_active(); ++i ) {
            authority.step( 50ms, {} );
        }
        CHECK_FALSE( authority.local_travel_active() );
        CHECK( passenger_seat( *car, you ) == parts.back() );
        CHECK_FALSE( you.controlling_vehicle );
    }
    SECTION( "a replaced intermediate aisle cannot inherit a partial step" ) {
        REQUIRE( authority.start_cabin_travel( *goal ) );
        authority.step( 50ms, {} );
        const auto before = authority.player_position();
        REQUIRE( before.x > pose.x );
        REQUIRE( car->part( parts[1] ).realtime_part_id != 0 );
        car->part( parts[1] ).realtime_part_id = ++car->realtime_last_part;
        REQUIRE( goal->resolve( here, you ) == parts.back() );
        authority.step( 50ms, {} );
        CHECK_FALSE( authority.local_travel_active() );
        CHECK( authority.player_position() == before );
        CHECK( car->boarded_parts().size() == 1 );
        CHECK( authority.start_cabin_travel( *goal ) );
    }
    SECTION( "a replaced seat cannot inherit the pending walk" ) {
        REQUIRE( authority.start_cabin_travel( *goal ) );
        authority.step( 50ms, {} );
        const auto before = authority.player_position();
        car->part( parts.back() ).realtime_part_id = ++car->realtime_last_part;
        authority.step( 50ms, {} );
        CHECK_FALSE( authority.local_travel_active() );
        CHECK( authority.player_position() == before );
        CHECK_FALSE( authority.start_cabin_travel( *goal ) );
    }
    SECTION( "another passenger blocks the route" ) {
        npc &other = spawn_npc( ( origin + tripoint_rel_ms::south ).xy(), "test_talker" );
        here.board_vehicle( origin + tripoint_rel_ms::east, &other );
        REQUIRE( passenger_seat( *car, other ) == parts[1] );
        CHECK_FALSE( authority.start_cabin_travel( *goal ) );
        CHECK( passenger_seat( *car, you ) == parts.front() );
    }
    SECTION( "taking control cancels a pending walk" ) {
        REQUIRE( authority.start_cabin_travel( *goal ) );
        you.controlling_vehicle = true;
        authority.step( 50ms, {} );
        CHECK_FALSE( authority.local_travel_active() );
        CHECK( passenger_seat( *car, you ) == parts.front() );
        you.controlling_vehicle = false;
    }
}

TEST_CASE( "realtime_follower_uses_the_aisle_of_the_actual_vehicle",
           "[simulation_mode][realtime_native][npc][realtime_vehicle_entry]" )
{
    using namespace realtime;
    scoped_rng_restore restore_random;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_map();
    clear_avatar();
    set_time_to_day();
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    you.setpos( here, origin + tripoint_rel_ms::north );
    npc &person = spawn_npc( ( origin + tripoint_rel_ms::south ).xy(), "test_talker" );
    // Random starting nutrition can exceed the mount limit or divert the
    // follower to a personal need before the first step.
    const auto initial_tile = person.pos_bub( here );
    person.set_base_height( 170 );
    clear_character( person, true );
    person.setpos( here, initial_tile );
    person.set_fac( faction_id( "your_followers" ) );
    person.set_attitude( NPCATT_FOLLOW );
    vehicle *car = here.add_vehicle( vproto_id( "none" ), origin, 0_degrees, 0, 0, false );
    REQUIRE( car );
    on_out_of_scope cleanup( [] { clear_vehicles(); } );
    std::vector<int> parts;
    for( int x = 0; x < 4; ++x ) {
        const point_rel_ms mount( x, 0 );
        REQUIRE( car->install_part( here, mount, vpart_id( "frame" ) ) >= 0 );
        const int part = car->install_part( here, mount, vpart_id( x == 0 || x == 3 ? "seat" : "aisle" ) );
        REQUIRE( part >= 0 );
        parts.push_back( part );
    }
    here.rebuild_vehicle_level_caches();
    here.build_map_cache( 0, true );
    here.board_vehicle( origin, &you );
    here.board_vehicle( origin + tripoint_rel_ms::east, &person );
    REQUIRE( passenger_seat( *car, you ) == parts[0] );
    REQUIRE( passenger_seat( *car, person ) == parts[1] );
    REQUIRE( next_cabin_seat( here, *car, person, { { 3, parts[3] } }, 0 ) == parts[2] );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    authority.set_2d_vehicle_controls( true );
    const auto cabin_x = [&]() {
        return person.pos_abs().x() + person.realtime_tile_position()[0] - ground_vehicle_pose( *car ).x;
    };
    SECTION( "an NPC steps onto the raised aisle without changing the player level" ) {
        car->is_on_ramp = true;
        for( int part : car->parts_at_relative( point_rel_ms( 2, 0 ), true ) ) {
            car->part( part ).precalc[0].z() = 1;
        }
        here.rebuild_vehicle_level_caches();
        REQUIRE( next_cabin_seat( here, *car, person, { { 3, parts[3] } }, 0 ) == parts[2] );
        walk_in_vehicle( here, *car, person, 0.4, 0 );
        CHECK( person.posz() == 0 );
        walk_in_vehicle( here, *car, person, 0.4, 0 );
        CHECK( passenger_seat( *car, person ) == parts[2] );
        CHECK( person.posz() == 1 );
        CHECK( here.get_abs_sub().z() == 0 );
        CHECK( you.posz() == 0 );
    }
    SECTION( "a passenger crossing the driver's tile leaves only their own seat" ) {
        REQUIRE( get_creature_tracker().continuous_projection() );
        person.setpos( here, origin, false );
        person.set_realtime_tile_position( 0.99, 0.5 );
        you.set_realtime_tile_position( 0.1, 0.5 );
        here.unboard_passenger( person, origin );
        CHECK_FALSE( person.in_vehicle );
        CHECK( passenger_seat( *car, person ) == -1 );
        CHECK( you.in_vehicle );
        CHECK( passenger_seat( *car, you ) == parts[0] );
        CHECK( car->boarded_parts().size() == 1 );
    }
    SECTION( "boarding an occupied mount keeps the original passenger" ) {
        here.unboard_passenger( person, person.pos_bub( here ) );
        here.board_vehicle( origin, &person );
        CHECK_FALSE( person.in_vehicle );
        CHECK( you.in_vehicle );
        CHECK( passenger_seat( *car, you ) == parts[0] );
    }
    SECTION( "removing the cabin releases passengers by seat" ) {
        car->unboard_all( here );
        CHECK_FALSE( person.in_vehicle );
        CHECK_FALSE( you.in_vehicle );
        CHECK( car->boarded_parts().empty() );
    }
    SECTION( "another passenger blocks the aisle" ) {
        npc &other = spawn_npc( ( origin + tripoint_rel_ms( 2, 1, 0 ) ).xy(), "test_talker" );
        here.board_vehicle( origin + tripoint_rel_ms( 2, 0, 0 ), &other );
        CHECK( next_cabin_seat( here, *car, person, { { 3, parts[3] } }, 0 ) == -1 );
        walk_in_vehicle( here, *car, person, 0.5, 0 );
        CHECK( cabin_x() < 1.21 );
        CHECK( passenger_seat( *car, other ) == parts[2] );
    }
    SECTION( "displacement does not reset the route or the rider fraction" ) {
        restore_on_out_of_scope restore_control( you.controlling_vehicle );
        you.controlling_vehicle = GENERATE( false, true );
        car->realtime_pose = ground_vehicle_pose( *car );
        car->velocity = 500;
        car->realtime_pose->speed = car->velocity;
        const auto initial = car->realtime_pose->x;
        for( int i = 0; i < 100 && cabin_x() < 2.99; ++i ) {
            const auto before = cabin_x();
            authority.step( 50ms, {} );
            REQUIRE( person.in_vehicle );
            CHECK( std::abs( cabin_x() - before ) <= 0.500001 );
            CHECK( passenger_seat( *car, you ) == parts[0] );
        }
        CHECK( ground_vehicle_pose( *car ).x > initial );
        CHECK( passenger_seat( *car, person ) == parts[3] );
        CHECK( cabin_x() == Approx( 3.0 ).margin( 0.011 ) );
        CHECK( car->boarded_parts().size() == 2 );
    }
    SECTION( "a follower can walk into their own assigned seat" ) {
        REQUIRE( car->part( parts[3] ).set_crew( person ) );
        REQUIRE( car->part( parts[3] ).crew() == &person );
        REQUIRE( next_cabin_seat( here, *car, person, { { 3, parts[3] } }, 0 ) == parts[2] );
        for( int i = 0; i < 5; ++i ) {
            walk_in_vehicle( here, *car, person, 0.4, 0 );
        }
        CHECK( passenger_seat( *car, person ) == parts[3] );
        CHECK( passenger_seat( *car, you ) == parts[0] );
    }
    SECTION( "a new seat assignment removes that destination from the route" ) {
        npc &other = spawn_npc( ( origin + tripoint_rel_ms( 3, 1, 0 ) ).xy(), "test_talker" );
        other.set_fac( faction_id( "your_followers" ) );
        other.set_attitude( NPCATT_FOLLOW );
        REQUIRE( car->part( parts[3] ).set_crew( other ) );
        REQUIRE( car->part( parts[3] ).crew() == &other );
        CHECK( next_cabin_seat( here, *car, person, { { 3, parts[3] } }, 0 ) == -1 );
        car->part( parts[3] ).unset_crew();
        CHECK( next_cabin_seat( here, *car, person, { { 3, parts[3] } }, 0 ) == parts[2] );
    }
    SECTION( "a change in orders or leader interrupts a partial step without ejecting the rider" ) {
        for( int i = 0; i < 40 && cabin_x() <= 1.001; ++i ) {
            authority.step( 50ms, {} );
        }
        const double before = cabin_x();
        REQUIRE( before > 1.001 );
        REQUIRE( before <= 1.500001 );
        SECTION( "the aisle was replaced at the same mount" ) {
            REQUIRE( car->part( parts[2] ).realtime_part_id != 0 );
            car->part( parts[2] ).realtime_part_id = ++car->realtime_last_part;
        }
        SECTION( "the follower is ordered to guard" ) {
            talk_function::assign_guard( person );
        }
        SECTION( "the leader leaves the vehicle" ) {
            here.unboard_vehicle( origin );
            you.setpos( here, origin + tripoint_rel_ms::north );
            REQUIRE_FALSE( you.in_vehicle );
        }
        authority.step( 50ms, {} );
        CHECK( person.in_vehicle );
        CHECK( cabin_x() == Approx( before ) );
    }
}

TEST_CASE( "realtime_vehicle_sync_refreshes_pose_between_saves", "[realtime_native][vehicle]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( []() { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_map();
    clear_avatar();
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms start( 65, 65, 0 );
    you.setpos( here, start );
    vehicle *car = here.add_vehicle( vproto_id( "none" ), start + tripoint_rel_ms::east,
                                     0_degrees, 0, 0, false );
    REQUIRE( car );
    REQUIRE( car->install_part( here, point_rel_ms::zero, vpart_id( "frame" ) ) >= 0 );
    here.rebuild_vehicle_level_caches();
    constexpr player_id player{ 1 };
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player, 30 );
    const entity_id id{ car->realtime_entity_id };
    REQUIRE( id.value != 0 );
    authority.step( std::chrono::milliseconds( 50 ), {} );
    authority.step( std::chrono::milliseconds( 50 ), {} );
    CHECK_FALSE( authority.has_dynamic_actors() );
    const auto initial = authority.prepare_save().simulation.version;
    CHECK( authority.prepare_save().simulation.version == initial );
    car->realtime_pose = ground_vehicle_pose( *car );
    car->realtime_pose->x += 0.125;
    car->realtime_pose->heading = 23.0;
    const auto changed = authority.prepare_save().simulation.version;
    CHECK( authority.has_dynamic_actors() );
    CHECK( changed > initial );
    CHECK( authority.prepare_save().simulation.version == changed );
    const auto pos = authority.player_position();
    const auto state = authority.snapshot( player, { { { pos.x - 3, pos.y - 3, pos.z },
            { pos.x + 3, pos.y + 3, pos.z } } } );
    REQUIRE( state.entities.count( id ) );
    const auto &entry = state.entities.at( id );
    CHECK( entry.position.x == car->realtime_pose->x );
    REQUIRE( entry.motion );
    CHECK( entry.motion->heading_degrees == 23.0 );
}

TEST_CASE( "realtime_walks_through_an_open_car_door_and_off_a_seat", "[realtime_vehicle_entry]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_map();
    clear_avatar();
    set_time_to_day();
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms start( 65, 65, 0 );
    const tripoint_bub_ms door = start + tripoint_rel_ms::east;
    const tripoint_bub_ms seat = door + tripoint_rel_ms::east;
    const tripoint_bub_ms beyond = seat + tripoint_rel_ms::east;
    you.setpos( here, start );
    vehicle *car = here.add_vehicle( vproto_id( "none" ), door, 0_degrees, 0, 0, false );
    REQUIRE( car );
    REQUIRE( car->install_part( here, point_rel_ms::zero, vpart_id( "frame" ) ) >= 0 );
    REQUIRE( car->install_part( here, point_rel_ms::east, vpart_id( "frame" ) ) >= 0 );
    const int door_part = car->install_part( here, point_rel_ms::zero, vpart_id( "door" ) );
    REQUIRE( door_part >= 0 );
    REQUIRE( car->install_part( here, point_rel_ms::east, vpart_id( "seat" ) ) >= 0 );
    here.rebuild_vehicle_level_caches();
    here.build_map_cache( 0, true );
    REQUIRE( here.veh_at( door ) );
    REQUIRE( here.veh_at( seat ).part_with_feature( "BOARDABLE", true ) );
    REQUIRE_FALSE( here.passable( door ) );

    constexpr player_id player{ 1 };
    on_out_of_scope restore_safe_mode( []() { g->set_safe_mode( SAFE_MODE_ON ); } );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player, 50 );
    local_transport transport;
    game_session session( authority, transport );
    player_command walk;
    walk.sequence = 1;
    walk.movement.x = 1;
    REQUIRE( session.submit( player, walk ) );
    for( int i = 0; i < 24; ++i ) {
        session.step( 50ms );
    }
    CHECK( you.pos_bub( here ) == start );

    car->open( here, door_part );
    REQUIRE( here.passable( door ) );
    for( int i = 0; i < 120 && you.pos_bub( here ) != seat; ++i ) {
        session.step( 50ms );
    }
    REQUIRE( you.pos_bub( here ) == seat );
    CHECK( you.in_vehicle );
    CHECK_FALSE( you.controlling_vehicle );

    for( int i = 0; i < 120 && you.pos_bub( here ) != beyond; ++i ) {
        session.step( 50ms );
    }
    CHECK( you.pos_bub( here ) == beyond );
    CHECK_FALSE( you.in_vehicle );
}


TEST_CASE( "realtime_walks_across_parked_small_vehicles", "[realtime_vehicle_entry][small_vehicle]" )
{
    using namespace realtime;
    const std::string prototype = GENERATE( "bicycle", "motorcycle" );
    CAPTURE( prototype );
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_map();
    clear_avatar();
    set_time_to_day();
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms saddle( 65, 65, 0 );
    const tripoint_bub_ms start = saddle + tripoint_rel_ms::south;
    const tripoint_bub_ms beyond = saddle + tripoint_rel_ms::north;
    you.setpos( here, start );
    vehicle *bike = here.add_vehicle( vproto_id( prototype ), saddle, 0_degrees, 0, 0, false );
    REQUIRE( bike );
    here.build_map_cache( 0, true );
    REQUIRE( here.veh_at( saddle ).part_with_feature( "BOARDABLE", true ) );
    REQUIRE( here.passable( saddle ) );

    constexpr player_id player{ 1 };
    on_out_of_scope restore_safe_mode( []() { g->set_safe_mode( SAFE_MODE_ON ); } );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player, 50 );
    local_transport transport;
    game_session session( authority, transport );
    player_command walk;
    walk.sequence = 1;
    walk.movement.y = -1;
    REQUIRE( session.submit( player, walk ) );
    for( int i = 0; i < 120 && you.pos_bub( here ) != saddle; ++i ) {
        session.step( 50ms );
    }
    REQUIRE( you.pos_bub( here ) == saddle );
    CHECK( you.in_vehicle );
    CHECK_FALSE( you.controlling_vehicle );
    for( int i = 0; i < 120 && you.pos_bub( here ) != beyond; ++i ) {
        session.step( 50ms );
    }
    CHECK( you.pos_bub( here ) == beyond );
    CHECK_FALSE( you.in_vehicle );
}

TEST_CASE( "realtime_camera_motion_loses_aim_in_proportion_to_the_turn", "[realtime_camera_aim]" )
{
    using namespace realtime;
    CHECK( camera_aim_arc( { 179.0, 0.0 }, { -179.0, 0.0 } ) == Approx( 2.0 ) );
    CHECK( camera_aim_arc( { 0.0, 0.0 }, { 0.0, 20.0 } ) == Approx( 20.0 ) );
    CHECK( camera_aim_arc( { 0.0, 88.0 }, { 90.0, 88.0 } ) < 3.0 );
    CHECK( camera_aim_arc( { 0.0, 0.0 }, { 0.0, 0.0 } ) == Approx( 0.0 ) );
    constexpr double ready = 120.0;
    constexpr double maximum = 600.0;
    const double small = camera_aim_recoil( ready, maximum, 4.0 );
    const double large = camera_aim_recoil( ready, maximum, 50.0 );
    CHECK( small > ready );
    CHECK( small < large );
    CHECK( large < maximum );
    CHECK( camera_aim_recoil( ready, maximum, 0.0 ) == Approx( ready ) );
    CHECK( camera_aim_recoil( small, maximum, 46.0 ) == Approx( large ) );
}

TEST_CASE( "realtime_ranged_skill_increases_aim_progress_and_accuracy",
           "[realtime_aim_skill]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    const auto sample = []( int level ) {
        clear_map();
        clear_avatar();
        set_time_to_day();
        map &here = get_map();
        avatar &you = get_avatar();
        you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
        item pistol( itype_id( "glock_19" ) );
        pistol.ammo_set( itype_id( "9mm" ), 10 );
        you.set_wielded_item( pistol );
        you.set_skill_level( skill_id( "gun" ), level );
        you.set_skill_level( pistol.gun_skill(), level );
        here.build_map_cache( 0, true );
        constexpr player_id player{ 1 };
        native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                            get_timed_events(), get_scent(), player, 50 );
        local_transport transport;
        game_session session( authority, transport );
        player_command command;
        command.sequence = 1;
        command.combat.aim_held = true;
        const auto origin = authority.player_position();
        command.combat.aim_point = world_position{ origin.x + 5, origin.y, origin.z };
        REQUIRE( session.submit( player, command ) );
        for( int frame = 0; frame < 6; ++frame ) {
            session.step( 50ms );
        }
        REQUIRE( authority.aim_steadiness() );
        return std::array<double, 3>{ *authority.aim_steadiness(), you.recoil,
                 you.get_weapon_dispersion( *you.get_wielded_item() ).max() };
    };
    const auto novice = sample( 0 );
    const auto trained = sample( 8 );
    CHECK( trained[0] > novice[0] );
    CHECK( trained[1] < novice[1] );
    CHECK( trained[2] < novice[2] );
}

TEST_CASE( "explosive_timer_sources_share_realtime_seconds", "[modern_throw]" )
{
    restore_on_out_of_scope restore_calendar( calendar::turn );
    WORLD custom( "fuse sources" );
    restore_on_out_of_scope restore_world( world_generator->active_world );
    world_generator->active_world = &custom;
    const int minutes = GENERATE( 0, 1, 30, 50, 1440 );
    CAPTURE( minutes );
    if( minutes ) {
        custom.load_options( json_loader::from_string( R"([
            {"name":"WORLD_SIMULATION_MODE","value":"modern_realtime"},
            {"name":"REALTIME_DAY_MINUTES","value":")" + std::to_string( minutes ) + R"("}
        ])" ).get_array() );
    }
    const auto expected = [&]( int seconds ) {
        return time_duration::from_turns( minutes ? ( seconds * 1440 + minutes - 1 ) / minutes : seconds );
    };
    item c4( itype_id( "c4" ) );
    c4.convert( itype_id( "c4armed" ) );
    CHECK( c4.countdown_point - calendar::turn == expected( 6 ) );
    realtime_fuse::start( c4, 17_seconds, true );
    CHECK( c4.countdown_point - calendar::turn == expected( 17 ) );
    item grenade( itype_id( "grenade_act" ) );
    CHECK( grenade.countdown_point - calendar::turn == expected( 5 ) );
    item flare( itype_id( "sigflare_lit" ) );
    CHECK( flare.countdown_point - calendar::turn == 60_seconds );
    for( const auto &id : { "mininuke_act", "flashbang_act", "grenade_emp_act", "pipebomb_act",
                            "grenade_inc_act", "firecracker_act" } ) {
        CAPTURE( id );
        item obj{ itype_id( id ) };
        obj.active = true;
        realtime_fuse::start( obj, 7_seconds );
        CHECK( obj.countdown_point - calendar::turn == expected( 7 ) );
        const auto deadline = obj.countdown_point;
        calendar::turn += 1_seconds;
        std::ostringstream data;
        JsonOut writer( data );
        obj.serialize( writer );
        item loaded;
        loaded.deserialize( json_loader::from_string( data.str() ).get_object() );
        CHECK( loaded.countdown_point == deadline );
    }
    item legacy( itype_id( "c4armed" ) );
    legacy.active = true;
    legacy.erase_var( "modern_fuse_turns" );
    legacy.countdown_point = calendar::turn + 4_seconds;
    realtime_fuse::restore( legacy );
    realtime_fuse::restore( legacy );
    CHECK( legacy.countdown_point - calendar::turn == expected( 4 ) );
    if( minutes ) {
        item pack( itype_id( "firecracker_pack_act" ) );
        realtime_fuse::start( pack, 27_seconds, true );
        pack.active = true;
        CHECK( pack.countdown_point - calendar::turn == expected( 2 ) );
        calendar::turn += expected( 2 ) - 1_seconds;
        const auto pos = get_avatar().pos_bub( get_map() );
        CHECK_FALSE( pack.process( get_map(), nullptr, pos ) );
        CHECK( pack.get_var( "pack_remaining", 0 ) == 25 );
        calendar::turn += 1_seconds;
        CHECK_FALSE( pack.process( get_map(), nullptr, pos ) );
        const int after = pack.get_var( "pack_remaining", 0 );
        CHECK( after < 25 );
        CHECK_FALSE( pack.process( get_map(), nullptr, pos ) );
        CHECK( pack.get_var( "pack_remaining", 0 ) == after );
        bool finished = false;
        for( int batch = 0; batch < 7 && !finished; ++batch ) {
            calendar::turn += expected( 1 );
            finished = pack.process( get_map(), nullptr, pos );
        }
        CHECK( finished );
        CHECK( pack.get_var( "pack_remaining", -1 ) == 0 );
    }
}

TEST_CASE( "throwable_fuse_survives_authoritative_throw", "[modern_throw]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( []() { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_map();
    clear_avatar();
    set_time_to_day();
    scoped_weather_override clear_weather( WEATHER_CLEAR );
    map &here = get_map();
    avatar &host = get_avatar();
    const tripoint_bub_ms start( 65, 65, 0 );
    host.setpos( here, start );
    WORLD custom( "throw timers" );
    restore_on_out_of_scope restore_world( world_generator->active_world );
    world_generator->active_world = &custom;
    const int role = GENERATE( 0, 1, 2, 3 );
    CAPTURE( role );
    if( role != 0 ) {
        custom.load_options( json_loader::from_string( R"([
            {"name":"WORLD_SIMULATION_MODE","value":"modern_realtime"},
            {"name":"REALTIME_DAY_MINUTES","value":"30"}
        ])" ).get_array() );
    }
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81523 ) );
    guest.setpos( here, start + point( 0, 4 ) );
    here.build_map_cache( 0, true );
    avatar &who = role == 3 ? guest : host;
    const bool dynamite = role == 1 && GENERATE( false, true );
    if( dynamite ) {
        who.wear_item( item( itype_id( "backpack" ) ) );
        item lighter( itype_id( "lighter" ) );
        lighter.ammo_set( itype_id( "butane" ), 6 );
        REQUIRE( who.i_add( lighter ) );
    }
    who.set_wielded_item( item( itype_id( dynamite ? "dynamite" : "grenade" ) ) );
    if( role == 0 ) {
        who.invoke_item( &*who.get_wielded_item(), "transform", who.pos_bub( here ) );
        REQUIRE( who.get_wielded_item() );
        CHECK( who.get_wielded_item()->countdown_point - calendar::turn == 5_seconds );
        return;
    }
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    if( role >= 2 ) {
        REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    }
    const player_id sender{ role == 3 ? 2u : 1u };
    const auto bar = [&] {
        return role == 3 ? sim.guest_attack_progress( sender ) : sim.local_attack_progress();
    };
    CHECK_FALSE( bar() );
    const auto origin = who.pos_abs();
    player_command command;
    command.sequence = 1;
    command.combat.aim_held = true;
    command.combat.aim_point = world_position{ origin.x() + 4.5, origin.y() + .5, origin.z() };
    sim.step( 50ms, { { sender, command } } );
    const auto reticle = [&] {
        return role == 3 ? sim.guest_steadiness( sender ) : sim.aim_steadiness();
    };
    REQUIRE( reticle() );
    REQUIRE( who.get_wielded_item() );
    const itype_id active_id( dynamite ? "dynamite_act" : "grenade_act" );
    REQUIRE( who.get_wielded_item()->typeId() == active_id );
    const auto deadline = who.get_wielded_item()->countdown_point;
    CHECK( deadline - calendar::turn == ( dynamite ? 960_seconds : 240_seconds ) );
    REQUIRE( bar() );
    const float first = *bar();
    ++command.sequence;
    command.combat.aim_held = false;
    sim.step( 50ms, { { sender, command } } );
    CHECK_FALSE( reticle() );
    REQUIRE( who.get_wielded_item() );
    REQUIRE( bar() );
    CHECK( *bar() < first );
    CHECK( who.get_wielded_item()->countdown_point == deadline );
    ++command.sequence;
    command.combat.aim_held = true;
    command.combat.primary_pressed = true;
    sim.step( 50ms, { { sender, command } } );
    CHECK_FALSE( reticle() );
    REQUIRE_FALSE( who.get_wielded_item() );
    CHECK_FALSE( bar() );
    int landed = 0;
    for( const auto &pos : here.points_in_radius( who.pos_bub( here ), 12 ) ) {
        for( const item &it : here.i_at( pos ) ) {
            if( it.typeId() == active_id ) {
                ++landed;
                CHECK( it.countdown_point == deadline );
            }
        }
    }
    CHECK( landed == 1 );
}

TEST_CASE( "a_realtime_firearm_aims_fires_and_lowers_without_an_aim_activity", "[realtime_ranged]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( []() { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_map();
    clear_avatar();
    set_time_to_day();
    scoped_weather_override clear_weather( WEATHER_CLEAR );
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms start( 65, 65, 0 );
    you.setpos( here, start );
    item pistol( itype_id( "glock_19" ) );
    pistol.ammo_set( itype_id( "9mm" ), 10 );
    you.set_wielded_item( pistol );
    REQUIRE( you.get_wielded_item()->ammo_remaining() == 10 );
    here.build_map_cache( 0, true );
    constexpr player_id player{ 1 };
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player, 30 );
    local_transport transport;
    game_session session( authority, transport );
    player_command command;
    const auto origin = authority.player_position();
    command.combat.aim_point = world_position{ origin.x + 5, origin.y, origin.z };
    command.combat.heading_degrees = 90;
    const auto step = [&] {
        ++command.sequence;
        REQUIRE( session.submit( player, command ) );
        session.step( 50ms );
    };
    command.combat.aim_held = true;
    step();
    REQUIRE( authority.aim_steadiness() );
    const float initial_steadiness = *authority.aim_steadiness();
    for( int frame = 0; frame < 40; ++frame ) {
        session.step( 50ms );
    }
    REQUIRE( authority.aim_steadiness() );
    CHECK( *authority.aim_steadiness() > initial_steadiness );
    CHECK_FALSE( you.activity );
    CHECK( you.get_wielded_item()->ammo_remaining() == 10 );

    command.combat.primary_held = true;
    command.combat.primary_pressed = true;
    step();
    CHECK( you.get_wielded_item()->ammo_remaining() == 9 );
    for( int frame = 0; frame < 30; ++frame ) {
        session.step( 50ms );
    }
    CHECK( you.get_wielded_item()->ammo_remaining() == 9 );
    CHECK_FALSE( you.activity );

    command.combat.aim_held = false;
    command.combat.primary_held = false;
    command.combat.primary_pressed = false;
    step();
    CHECK_FALSE( authority.aim_steadiness() );
}

TEST_CASE( "realtime_auto_fire_continues_after_a_zero_length_projectile",
           "[realtime_ranged][realtime_auto_fire]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( []() { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_map();
    clear_avatar();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms start( 65, 65, 0 );
    you.setpos( here, start );
    item rifle( itype_id( "scar_l" ) );
    rifle.ammo_set( itype_id( "556" ), 15 );
    you.set_wielded_item( rifle );
    item_location gun = you.get_wielded_item();
    REQUIRE( gun->ammo_remaining() == 15 );
    REQUIRE( gun->gun_get_mode_id().str() == "DEFAULT" );
    here.build_map_cache( 0, true );
    constexpr player_id player{ 1 };
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player, 30 );
    local_transport transport;
    game_session session( authority, transport );
    player_command command;
    const auto origin = authority.player_position();
    command.combat.aim_point = origin;
    command.combat.aim_held = true;
    command.combat.cycle_fire_mode = true;
    const auto step = [&] {
        ++command.sequence;
        REQUIRE( session.submit( player, command ) );
        session.step( 50ms );
    };
    step();
    REQUIRE( gun->gun_get_mode_id().str() == "AUTO" );
    command.combat.cycle_fire_mode = false;
    command.combat.primary_held = true;
    step();
    CHECK( you.fire_gun( here, start, 1, *gun ) == 0 );
    CHECK( gun->ammo_remaining() == 15 );

    // Native projectile effects can also resolve to a single projected tile.
    dealt_projectile_attack attack;
    const int hp = you.get_hp();
    CHECK( capture_debugmsg_during( [&] {
        projectile_attack( attack, projectile(), &here, start, start, dispersion_sources(), &you );
    } ).empty() );
    CHECK( attack.end_point == start );
    CHECK( attack.last_hit_critter == nullptr );
    CHECK( attack.missed_by == 1.0 );
    CHECK( you.get_hp() == hp );

    const auto tick = authority.time().tick.value;
    command.combat.aim_point = world_position{ origin.x + 5, origin.y, origin.z };
    for( int frame = 0; frame < 20; ++frame ) {
        step();
    }
    CHECK( authority.time().tick.value > tick );
    CHECK( gun->ammo_remaining() < 14 );
    const int remaining = gun->ammo_remaining();
    command.combat.primary_held = false;
    step();
    session.step( 500ms );
    CHECK( gun->ammo_remaining() == remaining );
}

TEST_CASE( "realtime_sounds_reach_npcs_and_player_once", "[simulation_mode][realtime_native][sound]" )
{
    clear_map();
    clear_avatar();
    scoped_weather_override clear_weather( WEATHER_CLEAR );
    avatar &you = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms start( 65, 65, 0 );
    you.setpos( here, start );
    npc &listener = spawn_npc( ( start + point::east ).xy(), "test_talker" );
    sounds::reset_sounds();
    on_out_of_scope cleanup( [&] {
        you.set_realtime_tile_position( 0.5, 0.5 );
        you.volume = 0;
        sounds::reset_sounds();
    } );
    REQUIRE_FALSE( listener.is_deaf() );
    REQUIRE_FALSE( you.is_deaf() );
    you.volume = listener.volume = 0;
    SECTION( "a queued sound follows the map shift" ) {
        const point_rel_ms shift( SEEX, 0 );
        sounds::sound( start + tripoint_rel_ms( shift, 0 ), 24, sounds::sound_t::movement,
                       "footsteps", true );
        sounds::shift_realtime_sounds( shift );
        const auto pending = sounds::get_monster_sounds();
        REQUIRE( pending.first.size() == 1 );
        CHECK( pending.first.front() == start );
    }
    SECTION( "footsteps keep the original position when the emitter moves" ) {
        you.set_realtime_tile_position( 0.95, 0.5 );
        sounds::movement_sound( you, 24, "footsteps", true );
        you.set_realtime_tile_position( 0.05, 0.5 );
        listener.setpos( here, start + tripoint_rel_ms( 2, 0, 0 ) );
        listener.set_realtime_tile_position( 0.05, 0.5 );
        CHECK( sounds::realtime_sound_distance( start, listener, here, 0.95, 0.5 ) == 1 );
        CHECK( sounds::realtime_sound_distance( start, listener, here, 0.05, 0.5 ) == 2 );
    }
    sounds::process_realtime_listeners( *g, you );
    CHECK( listener.volume > 0 );
    CHECK( you.volume > 0 );
    you.volume = listener.volume = 0;
    sounds::process_realtime_listeners( *g, you );
    CHECK( listener.volume == 0 );
    CHECK( you.volume == 0 );
}

TEST_CASE( "realtime_sound_markers_only_show_unseen_sources", "[realtime_unseen_sound]" )
{
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_map();
    clear_avatar();
    set_time_to_day();
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    get_weather().update_weather();
    sounds::reset_sounds();
    on_out_of_scope clear_sounds( []() { sounds::reset_sounds(); } );
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms start( 65, 65, 0 );
    const tripoint_bub_ms source = start + tripoint_rel_ms( 4, 0, 0 );
    const tripoint_bub_ms wall = start + tripoint_rel_ms( 2, 0, 0 );
    you.setpos( here, start );
    here.build_map_cache( 0, true );
    REQUIRE( you.sees( here, source ) );
    const auto make_sound = [&]() {
        sounds::sound( source, 24, sounds::sound_t::movement, "test footsteps" );
        sounds::process_sound_markers( &you, true );
    };
    make_sound();
    CHECK( sounds::get_realtime_markers().empty() );
    sounds::sound( source, 24, sounds::sound_t::sensory, "test audible pulse" );
    sounds::process_sound_markers( &you, true );
    CHECK( sounds::get_realtime_markers().empty() );

    for( int y = -3; y <= 3; ++y ) {
        here.ter_set( wall + tripoint_rel_ms( 0, y, 0 ), ter_str_id( "t_wall" ) );
    }
    here.build_map_cache( 0, true );
    REQUIRE_FALSE( you.sees( here, source ) );
    REQUIRE( you.can_hear( source, 24 ) );
    make_sound();
    REQUIRE( sounds::get_realtime_markers().size() == 1 );

    here.ter_set( wall, ter_str_id( "t_pavement" ) );
    here.build_map_cache( 0, true );
    REQUIRE( you.sees( here, source ) );
    CHECK( sounds::get_realtime_markers().empty() );
}


TEST_CASE( "monster_health_overlay_waits_for_player_damage", "[monster_damage_hud]" )
{
    clear_map();
    clear_avatar();
    avatar &you = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms start( 65, 65, 0 );
    you.setpos( here, start );
    monster &target = spawn_test_monster( "mon_test_zombie", start + tripoint_rel_ms::east );
    using clock = std::chrono::steady_clock;
    const bodypart_id torso( "torso" );
    CHECK( target.player_hit_bar_until() == clock::time_point{} );
    target.apply_damage( nullptr, torso, 1 );
    CHECK( target.player_hit_bar_until() == clock::time_point{} );
    target.apply_damage( &you, torso, 0 );
    CHECK( target.player_hit_bar_until() == clock::time_point{} );
    const auto before = clock::now();
    target.apply_damage( &you, torso, 1 );
    CHECK( target.player_hit_bar_until() >= before + 3s );
    CHECK( target.player_hit_bar_until() <= clock::now() + 3s );
}


TEST_CASE( "realtime_wait_rechecks_the_selected_deadline_after_live_menu_time",
           "[simulation_mode][realtime_native][wait]" )
{
    using namespace realtime;
    CHECK( native_menu_action( ACTION_WAIT ) );
    const auto opened = calendar::turn_zero + 23_hours + 57_minutes;
    const auto confirmed = opened + 2_minutes;
    CHECK( wait_duration( 3_minutes, true, opened, confirmed ) == 1_minutes );
    CHECK( wait_duration( 3_minutes, false, opened, confirmed ) == 3_minutes );
    CHECK( wait_duration( 9_hours, false, opened, confirmed ) == 9_hours );
    CHECK( wait_duration( 0_turns, false, opened, confirmed ) == 0_turns );
    CHECK_FALSE( wait_duration( 3_minutes, true, opened, opened + 3_minutes ) );
    CHECK_FALSE( wait_duration( 3_minutes, true, opened, opened + 1_days ) );
}

TEST_CASE( "realtime_wait_for_weather_finishes_without_requeuing_the_old_wait",
           "[simulation_mode][realtime_native][wait]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    scoped_weather_override clear( WEATHER_CLEAR );
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    authority.set_room_work_clock( true );
    const activity_id wait( "ACT_WAIT_WEATHER" );
    player_activity job( wait, calendar::INDEFINITELY_LONG, 0 );
    SECTION( "new wait" ) {
        job.str_values = { get_weather().weather_id.str() };
    }
    SECTION( "legacy activity without a recorded weather type" ) {
        REQUIRE( job.str_values.empty() );
    }
    you.assign_activity( job );
    authority.step( 50ms, {} );
    REQUIRE( you.activity.id() == wait );
    REQUIRE( you.activity.get_str_value( 0 ) == get_weather().weather_id.str() );
    const auto backlog = you.backlog.size();
    scoped_weather_override rain( weather_type_id( "rain" ) );
    REQUIRE( get_weather().weather_id != WEATHER_CLEAR );
    authority.step( 50ms, {} );
    CHECK_FALSE( you.activity );
    CHECK( you.backlog.size() == backlog );
    CHECK( authority.checkpoint().activity_move_credit == 0 );
}

TEST_CASE( "realtime_awake_alarm_uses_calendar_seconds_once_even_on_body_ticks",
           "[simulation_mode][realtime_native][wait]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    const int minutes = GENERATE( 30, 50, 90 );
    const int until = GENERATE( 1, 20, 21 );
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, minutes );
    const efftype_id alarm( "alarm_clock" );
    const int seconds = std::max( 1, until * 72 / minutes );
    you.add_effect( alarm, time_duration::from_turns( seconds ), false, 0, false, true );
    REQUIRE( you.has_effect( alarm ) );
    const auto start = calendar::turn;
    const activity_id wait( "ACT_WAIT" );
    you.assign_activity( wait, to_moves<int>( 5_minutes ) );
    for( int tick = 1; tick <= until + 2; ++tick ) {
        CAPTURE( minutes, seconds, tick );
        authority.step( 50ms, {} );
        const auto remaining = time_duration::from_turns( seconds ) - ( calendar::turn - start );
        if( remaining > 0_turns ) {
            CHECK( you.get_effect_dur( alarm ) == remaining );
        } else {
            CHECK_FALSE( you.has_effect( alarm ) );
        }
        REQUIRE( you.activity.id() == wait );
        CHECK( authority.sleep_rate() == 1 );
    }
    CHECK_FALSE( you.has_effect( alarm ) );
    you.cancel_activity();
}

TEST_CASE( "realtime_short_sleep_ends_between_body_updates", "[simulation_mode][realtime_native][sleep]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time( calendar::turn - time_past_midnight( calendar::turn ) + 1_days );
    map &here = get_map();
    avatar &you = get_avatar();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    constexpr player_id player{ 1 };
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player, 30 );
    authority.step( 50ms, {} );
    // A fully rested character immediately rerolls the duration or wakes
    // from sunlight. Exercise the fixed deadline with a tired sleeper.
    you.set_sleepiness( 400 );
    you.fall_asleep( 100_turns );
    REQUIRE( you.get_effect_dur( efftype_id( "sleep" ) ) == 100_turns );
    authority.step( 50ms, {} );
    CAPTURE( authority.time().calendar_elapsed.count() );
    CHECK( authority.time().calendar_elapsed == 88800ms );
    CHECK( you.get_effect_dur( efftype_id( "sleep" ) ) == 14_turns );
    CHECK( authority.sleep_rate() == local_simulation::sleep_calendar_multiplier );
    SECTION( "explicit wake publishes an awake snapshot in the same tick" ) {
        you.get_effect( efftype_id( "sleep" ) ).set_duration( 1_hours );
        player_command wake;
        wake.sequence = 1;
        wake.combat.cancel_pressed = true;
        authority.step( 50ms, { { player, wake } } );
    }
    SECTION( "natural wake publishes an awake snapshot in the same tick" ) {
        authority.step( 50ms, {} );
    }
    const auto after = authority.snapshot( player, {} );
    REQUIRE( after.viewer );
    CHECK_FALSE( after.viewer->asleep );
    CHECK_FALSE( you.in_sleep_state() );
    CHECK( authority.sleep_rate() == 1 );
    CHECK( authority.can_start_interaction() );
    const auto woke = authority.time();
    authority.step( 50ms, {} );
    CHECK( authority.time().calendar_elapsed - woke.calendar_elapsed == 2400ms );
    CHECK( authority.time().action_time == 200ms );
}

TEST_CASE( "realtime_native_menu_cost_is_settled_once_on_the_fixed_work_clock",
           "[simulation_mode][realtime_native][inventory]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    you.set_moves( 125 );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 60 );
    const int before = you.get_moves();
    authority.settle_interaction_moves( before );
    CHECK( authority.can_start_interaction() );
    CHECK_FALSE( authority.interaction_progress() );
    const int cost = 2 * you.get_speed();
    you.mod_moves( -cost );
    authority.settle_interaction_moves( before );
    REQUIRE( you.get_moves() == before );
    REQUIRE_FALSE( authority.can_start_interaction() );
    CHECK( authority.checkpoint().activity_move_credit == -1000 * cost );
    CHECK( authority.interaction_progress() == 0.f );
    authority.step( 50ms, {} );
    CHECK_FALSE( authority.can_start_interaction() );
    REQUIRE( authority.interaction_progress() );
    CHECK( *authority.interaction_progress() > 0.f );
    CHECK( *authority.interaction_progress() < 1.f );
    authority.step( 50ms, {} );
    CHECK( authority.can_start_interaction() );
    CHECK( authority.interaction_progress() == 1.f );
    CHECK( authority.checkpoint().activity_move_credit == 0 );
    CHECK( you.get_moves() == before );
    for( int i = 0; i < 4; ++i ) {
        authority.step( 50ms, {} );
    }
    CHECK_FALSE( authority.interaction_progress() );
}

TEST_CASE( "realtime_pending_instant_job_cannot_refund_a_previous_action_on_load",
           "[simulation_mode][realtime_native][inventory][save]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    constexpr player_id player{ 1 };
    save_checkpoint saved;
    const int cost = 2 * you.get_speed();
    {
        native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                            get_timed_events(), get_scent(), player, 50 );
        const int before = you.get_moves();
        you.mod_moves( -cost );
        authority.settle_interaction_moves( before );
        you.activity = player_activity( activity_id( "ACT_PICKUP" ), 100 );
        saved = authority.prepare_save();
        REQUIRE( saved.activity_move_credit == -1000 * cost );
    }
    native_player_simulation restored( *g, here, you, get_creature_tracker(), get_weather(),
                                       get_timed_events(), get_scent(), player, 50, &saved );
    REQUIRE( restored.checkpoint().activity_move_credit == -1000 * cost );
    player_command cancel;
    cancel.sequence = 1;
    cancel.combat.cancel_pressed = true;
    restored.step( 50ms, { { player, cancel } } );
    CHECK_FALSE( you.activity );
    CHECK_FALSE( restored.can_start_interaction() );
    CHECK( restored.checkpoint().activity_move_credit == -1000 * cost );
    restored.step( 50ms, {} );
    CHECK_FALSE( restored.can_start_interaction() );
    restored.step( 50ms, {} );
    CHECK( restored.can_start_interaction() );
}

TEST_CASE( "realtime_workbench_keeps_the_original_fixture_and_project",
           "[realtime_native][workbench][crafting]" )
{
    using namespace realtime;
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
    you.set_skill_level( skill_id( "fabrication" ), 10 );
    const recipe_id funnel( "makeshift_funnel" );
    item project( &*funnel, 1, item_components(), {} );
    project.set_owner( you );
    project.set_tools_to_continue( true );
    project.set_next_failure_point( you );
    const auto refresh = [&] {
        here.build_map_cache( 0, true );
        here.update_visibility_cache( 0 );
    };
    SECTION( "a vehicle bench follows its part identity rather than the slot" ) {
        auto *car = here.add_vehicle( vproto_id( "none" ), site, 0_degrees, 0, 0, false );
        REQUIRE( car );
        REQUIRE( car->install_part( here, point_rel_ms::zero, vpart_id( "frame" ) ) >= 0 );
        const int table = car->install_part( here, point_rel_ms::zero, vpart_id( "veh_table" ) );
        REQUIRE( table >= 0 );
        here.rebuild_vehicle_level_caches();
        native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                            get_timed_events(), get_scent(), player_id{ 1 }, 50 );
        refresh();
        const vpart_reference selected( *car, table );
        const auto key = workbench_key( you, here, site, &selected );
        REQUIRE_FALSE( key.empty() );
        const auto placed = car->add_item( here, car->part( table ), project );
        REQUIRE( placed );
        item_location target( vehicle_cursor( *car, table ), &**placed );
        REQUIRE( workbench_project( you, here, site, target ) );
        you.assign_activity( craft_activity_actor( target, false ) );
        REQUIRE( you.activity );
        REQUIRE( valid_craft_bench( you, here, you.activity ) );
        car->is_locked = true;
        CHECK( workbench_key( you, here, site ).empty() );
        CHECK_FALSE( valid_craft_bench( you, here, you.activity ) );
        car->is_locked = false;
        REQUIRE( workbench_key( you, here, site ) == key );
        car->part( table ).realtime_part_id = ++car->realtime_last_part;
        CHECK( workbench_key( you, here, site ) != key );
        CHECK_FALSE( valid_craft_bench( you, here, you.activity ) );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( ( **placed ).item_counter == 0 );
    }
    SECTION( "fixed workbench" ) {
        here.furn_set( site, furn_str_id( "f_workbench" ) );
        native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                            get_timed_events(), get_scent(), player_id{ 1 }, 50 );
        refresh();
        const auto key = workbench_key( you, here, site );
        REQUIRE_FALSE( key.empty() );
        auto first = here.add_item_or_charges_ret_loc( site, project );
        auto second = here.add_item_or_charges_ret_loc( site, project );
        REQUIRE( first );
        REQUIRE( second );
        first.remove_item();
        CHECK_FALSE( workbench_project( you, here, site, first ) );
        REQUIRE( workbench_project( you, here, site, second ) );
        REQUIRE( workbench_key( you, here, site ) == key );
        you.assign_activity( craft_activity_actor( second, false ) );
        REQUIRE( you.activity );
        REQUIRE( you.activity.get_str_value( 0 ) == "realtime_workbench" );
        authority.step( 50ms, {} );
        REQUIRE( you.activity );
        const int progress = second->item_counter;
        REQUIRE( progress > 0 );
        authority.prepare_save();
        std::ostringstream saved;
        JsonOut out( saved );
        you.activity.serialize( out );
        player_activity restored;
        restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
        you.activity = std::move( restored );
        REQUIRE( valid_craft_bench( you, here, you.activity ) );
        SECTION( "same bench and project after load" ) {
            authority.step( 50ms, {} );
            CHECK( second->item_counter > progress );
        }
        SECTION( "the same type of bench was rebuilt before the next tick" ) {
            here.furn_set( site, furn_str_id( "f_null" ) );
            here.furn_set( site, furn_str_id( "f_workbench" ) );
            CHECK( workbench_key( you, here, site ) != key );
            CHECK_FALSE( valid_craft_bench( you, here, you.activity ) );
            authority.step( 50ms, {} );
            CHECK_FALSE( you.activity );
            CHECK( second->item_counter == progress );
            CHECK( authority.checkpoint().craft_elapsed_ms == 0 );
        }
        SECTION( "the project was replaced during the selection" ) {
            second.remove_item();
            auto replacement = here.add_item_or_charges_ret_loc( site, project );
            REQUIRE( replacement );
            CHECK_FALSE( workbench_project( you, here, site, second ) );
            CHECK_FALSE( valid_craft_bench( you, here, you.activity ) );
            authority.step( 50ms, {} );
            CHECK_FALSE( you.activity );
            CHECK( replacement->item_counter == 0 );
        }
        SECTION( "walking out of reach" ) {
            you.setpos( here, start + point::west );
            CHECK( workbench_key( you, here, site ).empty() );
            CHECK_FALSE( valid_craft_bench( you, here, you.activity ) );
        }
    }
}

TEST_CASE( "realtime_workbench_repeats_only_requested_batches_with_fresh_materials",
           "[realtime_native][workbench][crafting]" )
{
    using namespace realtime;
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
    you.set_skill_level( skill_id( "tailor" ), 10 );
    here.furn_set( site, furn_str_id( "f_workbench" ) );
    const recipe_id recipe( "string_36" );
    you.learn_recipe( &*recipe );
    const itype_id input( "string_6" );
    const itype_id output( "string_36" );
    for( int i = 0; i < 12; ++i ) {
        REQUIRE_FALSE( here.add_item( start, item( input ) ).is_null() );
    }
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    you.invalidate_crafting_inventory();
    REQUIRE( you.has_recipe( &*recipe ) );
    const bool repeat = GENERATE( false, true );
    CAPTURE( repeat );
    if( repeat ) {
        you.make_all_craft( recipe, 1, site );
    } else {
        you.make_craft( recipe, 1, site );
    }
    const auto count = [&]( const tripoint_bub_ms &tile, const itype_id &id ) {
        const auto stock = here.i_at( tile );
        return std::count_if( stock.begin(), stock.end(), [&]( const item &it ) {
            return it.typeId() == id;
        } );
    };
    REQUIRE( you.activity.id() == activity_id( "ACT_CRAFT" ) );
    REQUIRE( count( start, input ) == 6 );
    authority.prepare_save();
    std::ostringstream saved;
    JsonOut out( saved );
    you.activity.serialize( out );
    player_activity restored;
    restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
    you.activity = std::move( restored );
    you.lastrecipe = recipe_id( "makeshift_funnel" );
    const auto finish_batch = [&] {
        REQUIRE( you.activity.targets.size() == 1 );
        auto previous = you.activity.targets.front();
        REQUIRE( previous );
        REQUIRE( previous->get_making().ident() == recipe );
        REQUIRE( previous.pos_bub( here ) == site );
        previous->item_counter = 9999999;
        authority.step( 50ms, {} );
        CHECK_FALSE( previous );
    };
    finish_batch();
    REQUIRE( count( site, output ) == 1 );
    CHECK( count( start, input ) == ( repeat ? 0 : 6 ) );
    if( repeat ) {
        REQUIRE( you.activity.id() == activity_id( "ACT_CRAFT" ) );
        REQUIRE( valid_craft_bench( you, here, you.activity ) );
        finish_batch();
        CHECK( count( site, output ) == 2 );
    }
    CHECK_FALSE( you.activity );
    CHECK( authority.checkpoint().craft_elapsed_ms == 0 );
}

TEST_CASE( "realtime_craft_preserves_partial_work_across_fixed_steps_and_saves",
           "[simulation_mode][realtime_native][crafting]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    map &here = get_map();
    avatar &you = get_avatar();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    here.build_map_cache( 0, true );
    you.set_skill_level( skill_id( "fabrication" ), 10 );
    REQUIRE( you.wear_item( item( itype_id( "backpack" ) ), false ) );
    const recipe_id funnel( "makeshift_funnel" );
    item project( &*funnel, 1, item_components(), {} );
    project.set_owner( you );
    project.set_tools_to_continue( true );
    project.set_next_failure_point( you );
    auto craft = you.i_add( project );
    REQUIRE( craft );
    constexpr player_id player{ 1 };
    save_checkpoint saved;
    const int original_moves = you.get_moves();
    {
        native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                            get_timed_events(), get_scent(), player, 30 );
        SECTION( "multi-interval charges do not rebill the initial remainder" ) {
            const itype_id thread( "thread" );
            auto spool = you.i_add( item( thread, calendar::turn, 50 ) );
            REQUIRE( spool );
            craft->set_cached_tool_selections( { { usage_from::player, tool_comp( thread, 37 ) } } );
            REQUIRE( you.craft_consume_tools( *craft, 1, true ) );
            CHECK( spool->charges == 32 );
            REQUIRE( you.craft_consume_tools( *craft, 19, false ) );
            CHECK( spool->charges == 13 );
            return;
        }
        you.assign_activity( craft_activity_actor( craft, false ) );
        REQUIRE( you.activity );
        SECTION( "missing tool stops before the next payment" ) {
            craft->set_cached_tool_selections( { { usage_from::player,
                                                  tool_comp( itype_id( "thread" ), 40 ) } } );
            craft->item_counter = 499999;
            authority.step( 50ms, {} );
            CHECK_FALSE( you.activity );
            CHECK( craft->item_counter == 499999 );
            CHECK( authority.checkpoint().craft_elapsed_ms == 0 );
            CHECK( you.get_moves() == original_moves );
            return;
        }
        SECTION( "cancel and replace before the next simulation step" ) {
            authority.step( 50ms, {} );
            REQUIRE( authority.checkpoint().craft_elapsed_ms == 440 );
            const int progress = craft->item_counter;
            you.cancel_activity();
            CHECK( authority.checkpoint().craft_elapsed_ms == 0 );
            you.activity = player_activity( activity_id( "ACT_DATA_HANDLING" ), to_moves<int>( 9_seconds ) );
            const auto snapshot = authority.prepare_save();
            CHECK( snapshot.craft_elapsed_ms == 0 );
            CHECK( snapshot.activity_move_credit == 0 );
            CHECK( authority.estimated_activity_time() == 350ms );
            authority.step( 50ms, {} );
            CHECK( authority.checkpoint().activity_move_credit == 44000 );
            CHECK( craft->item_counter == progress );
            you.cancel_activity();
            return;
        }
        SECTION( "each 50 ms tick advances 1.44 seconds of native work" ) {
            authority.step( 50ms, {} );
            REQUIRE( craft->item_counter > 0 );
            REQUIRE( authority.estimated_activity_time() );
            saved = authority.checkpoint();
            CHECK( saved.craft_elapsed_ms == 440 );
            CHECK( saved.activity_move_credit == 440 * you.get_speed() );
            CHECK( you.get_moves() == original_moves );
        }
    }
    const int first = craft->item_counter;
    std::ostringstream out;
    JsonOut json( out );
    saved.serialize( json );
    const auto loaded = save_checkpoint::load( json_loader::from_string( out.str() ).get_object(), 30 );
    REQUIRE( loaded );
    CHECK( loaded->craft_elapsed_ms == 440 );
    CHECK( loaded->activity_move_credit == saved.activity_move_credit );
    native_player_simulation restored( *g, here, you, get_creature_tracker(), get_weather(),
                                       get_timed_events(), get_scent(), player, 30, &*loaded );
    restored.step( 50ms, {} );
    CHECK( restored.checkpoint().craft_elapsed_ms == 880 );
    CHECK( craft->item_counter == first * 2 );
    restored.step( 50ms, {} );
    CHECK( restored.checkpoint().craft_elapsed_ms == 320 );
    CHECK( craft->item_counter == first * 4 );
    CHECK( you.get_moves() == original_moves );
    you.cancel_activity();
}

TEST_CASE( "realtime_native_pulp_activity_progresses", "[realtime_corpse_activity]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_map();
    clear_avatar();
    set_time_to_day();
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms start( 65, 65, 0 );
    const tripoint_bub_ms target = start + tripoint_rel_ms::east;
    you.setpos( here, start );
    item &corpse = here.add_item_or_charges( target,
                   item::make_corpse( mtype_id( "mon_zombie" ), calendar::turn ) );
    REQUIRE( corpse.is_corpse() );
    REQUIRE( corpse.can_revive() );
    const int initial_damage = corpse.damage();

    constexpr player_id player{ 1 };
    on_out_of_scope restore_safe_mode( []() { g->set_safe_mode( SAFE_MODE_ON ); } );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player, 50 );
    local_transport transport;
    game_session session( authority, transport );
    you.assign_activity( pulp_activity_actor( here.get_abs( target ) ) );
    REQUIRE( you.activity.id() == activity_id( "ACT_PULP" ) );
    for( int i = 0; i < 40 && you.activity && corpse.damage() == initial_damage; ++i ) {
        session.step( 50ms );
    }
    CHECK( corpse.damage() > initial_damage );
}

TEST_CASE( "realtime_single_farm_work_commits_only_at_completion",
           "[realtime_single_work]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_map();
    clear_avatar();
    set_time_to_day();
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    const auto bed = origin + tripoint_rel_ms::east;
    you.setpos( here, origin );
    here.ter_set( bed, ter_str_id( "t_dirtmound" ) );
    here.build_map_cache( 0, true );
    REQUIRE( you.wear_item( item( itype_id( "backpack" ) ), false ) );
    const itype_id seed( "seed_wheat" );
    item seeds( seed );
    seeds.charges = 1;
    you.i_add( seeds );
    const int day_minutes = GENERATE( 30, 50, 90 );
    constexpr player_id player{ 1 };
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player, day_minutes );
    const auto complete = [&] {
        REQUIRE( authority.estimated_activity_time().has_value() );
        for( int i = 0; i < 120 && you.activity; ++i ) {
            authority.step( 50ms, {} );
        }
        CHECK_FALSE( you.activity );
    };
    SECTION( "sowing consumes the seed and changes the bed on completion" ) {
        iexamine::plant_seed( you, bed, seed );
        REQUIRE( you.activity );
        CHECK( here.i_at( bed ).empty() );
        complete();
        CHECK( here.furn( bed ) == furn_str_id( "f_plant_seed" ).id() );
        CHECK_FALSE( here.i_at( bed ).empty() );
    }
    SECTION( "changed bed aborts without consuming the seed" ) {
        iexamine::plant_seed( you, bed, seed );
        here.ter_set( bed, ter_str_id( "t_pavement" ) );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( here.i_at( bed ).empty() );
        CHECK( you.has_charges( seed, 1 ) );
    }
    SECTION( "wheat requires a grass cutting tool" ) {
        here.add_item( bed, seeds );
        here.furn_set( bed, furn_str_id( "f_plant_harvest" ) );
        iexamine::harvest_plant( you, bed, false );
        CHECK_FALSE( you.activity );
        CHECK( here.i_at( bed ).size() == 1 );
    }
    SECTION( "harvesting does not award the crop until completion" ) {
        item planted( itype_id( "seed_carrot" ) );
        planted.set_flag( flag_id( "HIDDEN_ITEM" ) );
        here.add_item( bed, planted );
        REQUIRE( here.i_at( bed ).size() == 1 );
        here.furn_set( bed, furn_str_id( "f_plant_harvest" ) );
        iexamine::harvest_plant( you, bed, false );
        REQUIRE( you.activity );
        authority.step( 50ms, {} );
        REQUIRE( you.activity );
        std::ostringstream saved;
        JsonOut out( saved );
        you.activity.serialize( out );
        player_activity restored;
        restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
        REQUIRE( restored.id() == you.activity.id() );
        REQUIRE( restored.moves_left == you.activity.moves_left );
        you.activity = std::move( restored );
        CHECK( here.furn( bed ) == furn_str_id( "f_plant_harvest" ).id() );
        CHECK( here.i_at( origin ).empty() );
        complete();
        CHECK( here.furn( bed ) != furn_str_id( "f_plant_harvest" ).id() );
        CHECK_FALSE( here.i_at( origin ).empty() );
    }
}

TEST_CASE( "realtime_workout_runs_on_real_seconds_without_a_completion_prompt",
           "[realtime_single_work]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_map();
    clear_avatar();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    you.setpos( here, origin );
    you.set_thirst( 0 );
    const int day_minutes = GENERATE( 30, 50, 90 );
    constexpr player_id player{ 1 };
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player, day_minutes );
    const workout_activity_actor workout( origin );
    you.activity = player_activity( workout );
    you.activity.placement = here.get_abs( origin );
    you.activity.moves_total = to_moves<int>( 2_seconds );
    you.activity.moves_left = you.activity.moves_total;
    you.activity.str_values = { "realtime_workout", here.furn( origin ).id().str() };
    CHECK( authority.estimated_activity_time() == 2s );
    for( int tick = 0; tick < 39; ++tick ) {
        authority.step( 50ms, {} );
        REQUIRE( you.activity );
    }
    CHECK( authority.estimated_activity_time() == 50ms );
    authority.step( 50ms, {} );
    CHECK_FALSE( you.activity );
}

TEST_CASE( "realtime_zone_disassembly_reserves_only_active_work",
           "[realtime_native][realtime_single_work][zones]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    avatar &you = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms start( 65, 65, 0 );
    const auto tile = start + tripoint_rel_ms( 4, 0, 0 );
    you.setpos( here, start );
    const itype_id bundle( "test_rag_bundle" );
    auto favorite = here.add_item_or_charges_ret_loc( tile, item( bundle ) );
    REQUIRE( favorite );
    favorite->is_favorite = true;
    auto busy = here.add_item_or_charges_ret_loc( tile, item( bundle ) );
    REQUIRE( busy );
    busy->set_var( "activity_var", "Other worker" );
    auto source = here.add_item_or_charges_ret_loc( tile, item( bundle ) );
    REQUIRE( source );
    here.build_map_cache( 0, true );
    zone_manager &zones = zone_manager::get_manager();
    zones.add( "Disassemble", zone_type_id( "DISASSEMBLE" ), faction_id( "your_followers" ),
               false, true, here.get_abs( tile ), here.get_abs( tile ) );
    on_out_of_scope clear_zone( [&]() { zones.clear(); } );
    const activity_id parent( "ACT_MULTIPLE_DIS" );
    const activity_id single( "ACT_DISASSEMBLE" );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    you.assign_activity( parent );
    authority.step( 50ms, {} );
    REQUIRE( authority.local_travel_active() );
    REQUIRE( source );
    CHECK_FALSE( source->has_var( "activity_var" ) );
    for( int i = 0; i < 120 && you.activity.id() != single; ++i ) {
        authority.step( 50ms, {} );
    }
    REQUIRE( you.activity.id() == single );
    const auto *job = dynamic_cast<const disassemble_activity_actor *>( you.activity.get_actor() );
    REQUIRE( job );
    item_location partial = job->target;
    REQUIRE( partial );
    REQUIRE( partial.pos_abs() == here.get_abs( tile ) );
    CHECK_FALSE( source );
    authority.step( 50ms, {} );
    REQUIRE( partial );
    const int progress = partial->item_counter;
    REQUIRE( progress > 0 );
    SECTION( "cancel and resume in place" ) {
        you.cancel_activity();
        CHECK_FALSE( partial->has_var( "activity_var" ) );
        you.assign_activity( parent );
        authority.step( 50ms, {} );
        REQUIRE( you.activity.id() == single );
        REQUIRE( partial );
        CHECK( partial->item_counter == progress );
        authority.step( 50ms, {} );
        CHECK( partial->item_counter > progress );
    }
    SECTION( "removed zone releases unfinished item" ) {
        zones.clear();
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        REQUIRE( partial );
        CHECK_FALSE( partial->has_var( "activity_var" ) );
        CHECK( partial->item_counter == progress );
    }
    SECTION( "changed reservation is left intact" ) {
        partial->set_var( "activity_var", "Other worker" );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( partial->get_var( "activity_var" ) == "Other worker" );
    }
    SECTION( "new source on the same tile cannot replace the active work" ) {
        partial.remove_item();
        auto replacement = here.add_item_or_charges_ret_loc( tile, item( bundle ) );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        REQUIRE( replacement );
        CHECK_FALSE( replacement->has_var( "activity_var" ) );
    }
    SECTION( "load and finish once before selecting another item" ) {
        std::ostringstream saved;
        JsonOut out( saved );
        you.activity.serialize( out );
        player_activity loaded;
        loaded.deserialize( json_loader::from_string( saved.str() ).get_object() );
        REQUIRE( loaded.id() == single );
        you.activity = loaded;
        partial->item_counter = 9999999;
        authority.step( 50ms, {} );
        CHECK_FALSE( partial );
        CHECK( you.activity.id() == parent );
        int recovered = 0;
        for( const item &it : here.i_at( tile ) ) {
            if( it.typeId() == itype_id( "string_36" ) ) {
                recovered += it.count();
            }
        }
        CHECK( recovered == 1 );
    }
    REQUIRE( favorite );
    CHECK( favorite->is_favorite );
    CHECK_FALSE( favorite->has_var( "activity_var" ) );
    REQUIRE( busy );
    CHECK( busy->get_var( "activity_var" ) == "Other worker" );
}

TEST_CASE( "realtime_single_disassembly_advances_and_can_stop_after_target_loss",
           "[realtime_single_work]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_map();
    clear_avatar();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    you.setpos( here, origin );
    here.build_map_cache( 0, true );
    REQUIRE( you.wear_item( item( itype_id( "debug_backpack" ) ), false ) );
    REQUIRE( you.i_add( item( itype_id( "test_multitool" ) ) ) );
    auto target = you.i_add( item( itype_id( "test_rag_bundle" ) ) );
    constexpr player_id player{ 1 };
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player, 90 );
    REQUIRE( you.disassemble( target, false ) );
    REQUIRE( authority.estimated_activity_time().has_value() );
    const auto *disassemble = dynamic_cast<const disassemble_activity_actor *>( you.activity.get_actor() );
    REQUIRE( disassemble );
    item_location work = disassemble->target;
    REQUIRE( work );
    authority.step( 50ms, {} );
    REQUIRE( work );
    CHECK( work->item_counter > 0 );
    work.remove_item();
    authority.step( 50ms, {} );
    CHECK_FALSE( you.activity );
}

TEST_CASE( "realtime_migration_cleanup_discards_obsolete_backlog", "[realtime_single_work]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    you.setpos( here, origin );
    here.build_map_cache( 0, true );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    you.assign_activity( migration_cancel_activity_actor() );
    you.backlog.emplace_back( activity_id( "ACT_WAIT" ), 500 );
    authority.step( 50ms, {} );
    CHECK_FALSE( you.activity );
    CHECK( you.backlog.empty() );
}

TEST_CASE( "realtime_tree_communion_uses_the_bound_tree_and_rooting_clock",
           "[realtime_native][realtime_single_work][mutation]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    you.setpos( here, origin );
    const auto tree = origin + tripoint_rel_ms::north;
    here.ter_set( tree, ter_str_id( "t_tree" ) );
    here.build_map_cache( 0, true );
    const auto center = you.pos_abs_omt();
    const auto forest = oter_str_id( "forest" ).id();
    const auto old = overmap_buffer.ter( center );
    std::vector<std::pair<tripoint_abs_omt, om_vision_level>> vision;
    for( int x = -3; x <= 3; ++x ) {
        for( int y = -3; y <= 3; ++y ) {
            const auto cell = center + tripoint_rel_omt( x, y, 0 );
            vision.emplace_back( cell, overmap_buffer.seen( cell ) );
        }
    }
    const on_out_of_scope reset( [&] {
        overmap_buffer.ter_set( center, old );
        for( const auto &entry : vision ) {
            const auto cell = overmap_buffer.get_existing_om_global( entry.first );
            if( cell ) {
                cell.om->set_seen( cell.local, entry.second, true );
            }
        }
    } );
    overmap_buffer.ter_set( center, forest );
    const trait_id trait( "TREE_COMMUNION" );
    you.set_mutation( trait );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    you.activate_mutation( trait );
    REQUIRE( you.activity.id() == activity_id( "ACT_TREE_COMMUNION" ) );
    REQUIRE( you.activity.values.size() == 2 );
    REQUIRE( you.activity.coords.size() == 1 );
    CHECK( you.activity.coords.front() == here.get_abs( tree ) );
    const int delay = you.activity.values[1];
    REQUIRE( delay > 1 );
    SECTION( "calendar credit advances rooting and cancels if the original tree is lost" ) {
        authority.step( 50ms, {} );
        REQUIRE( you.activity );
        CHECK( you.activity.values.front() == delay - 1 );
        here.ter_set( origin + tripoint_rel_ms::east, ter_str_id( "t_tree" ) );
        here.ter_set( tree, ter_str_id( "t_stump" ) );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
    }
    SECTION( "a minute starts after rooting and survives serialization" ) {
        const auto cell = overmap_buffer.get_existing_om_global( center );
        REQUIRE( static_cast<bool>( cell ) );
        cell.om->set_seen( cell.local, om_vision_level::unseen, true );
        you.activity.do_turn( you, false, delay + 59 );
        REQUIRE( you.activity );
        CHECK( you.activity.values.front() == 0 );
        CHECK( overmap_buffer.seen( center ) == om_vision_level::unseen );
        std::ostringstream saved;
        JsonOut out( saved );
        you.activity.serialize( out );
        player_activity restored;
        restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
        you.activity = restored;
        REQUIRE( you.activity.values[1] == delay );
        you.activity.do_turn( you, false, 1 );
        CHECK( overmap_buffer.seen( center ) == om_vision_level::full );
        cell.om->set_seen( cell.local, om_vision_level::unseen, true );
        you.activity.do_turn( you, false, 1 );
        CHECK( overmap_buffer.seen( center ) == om_vision_level::unseen );
    }
    SECTION( "old or truncated jobs cannot apply an unbound report" ) {
        you.activity.values.clear();
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
    }
}

TEST_CASE( "realtime_arcade_uses_the_installed_machine_and_its_power_circuit",
           "[realtime_native][realtime_vehicle][realtime_single_work]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    const auto tile = origin + tripoint_rel_ms::east;
    const auto bank = tile + tripoint_rel_ms::east;
    you.setpos( here, origin );
    on_out_of_scope cleanup( [] { clear_vehicles(); } );
    REQUIRE( place_appliance( here, bank, vpart_id( "ap_battery" ), you ) );
    REQUIRE( place_appliance( here, tile, vpart_id( "ap_arcade_machine" ), you, std::nullopt, 0 ) );
    here.build_map_cache( 0, true );
    const auto appliance = here.veh_at( tile ).avail_part_with_feature( "ARCADE" );
    REQUIRE( appliance );
    auto &car = appliance->vehicle();
    const int index = appliance->part_index();
    auto &battery = here.veh_at( bank )->vehicle();
    for( int i = 0; i < battery.part_count(); ++i ) {
        auto &part = battery.part( i );
        if( part.is_battery() ) {
            part.ammo_set( itype_id( "battery" ), 500 );
        }
    }
    REQUIRE( car.connected_battery_power_level( here ).first > 0 );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    car.is_locked = false;
    car.part( index ).enabled = true;
    auto cabinet = car.part_base( index );
    REQUIRE( !veh_utils::arcade_site( you, here, cabinet ).empty() );
    SECTION( "installed games appear only when enabled and accessible" ) {
        modal_input_state state;
        state.idle = [] { return true; };
        auto previous = exchange_modal_input( std::move( state ) );
        on_out_of_scope restore_input( [&] { exchange_modal_input( std::move( previous ) ); } );
        const auto offered = [&] {
            veh_menu menu( car, "arcade" );
            car.build_interact_menu( menu, &here, tile, false );
            const auto entries = menu.get_items();
            return std::any_of( entries.begin(), entries.end(), []( const auto &entry ) {
                return entry._enabled && entry._hotkey_action == "ARCADE";
            } );
        };
        CHECK( offered() );
        car.part( index ).enabled = false;
        CHECK_FALSE( offered() );
        car.part( index ).enabled = true;
        you.setpos( here, origin + tripoint_rel_ms::west );
        CHECK_FALSE( offered() );
        return;
    }
    SECTION( "an appliance action cannot bypass the menu checks" ) {
        modal_input_state state;
        state.idle = [] { return true; };
        auto previous = exchange_modal_input( std::move( state ) );
        on_out_of_scope restore_input( [&] { exchange_modal_input( std::move( previous ) ); } );
        veh_menu menu( car, "device" );
        menu.watch_part( index );
        int calls = 0;
        menu.add( "use" ).on_submit( [&] { ++calls; } );
        menu.submit( 0 );
        CHECK( calls == 1 );
        car.is_locked = true;
        menu.submit( 0 );
        CHECK( calls == 1 );
        car.is_locked = false;
        car.part( index ).realtime_part_id = ++car.realtime_last_part;
        menu.submit( 0 );
        CHECK( calls == 1 );
        return;
    }
    const morale_type mood( "morale_game" );
    const int before = you.has_morale( mood );
    SECTION( "the grid ran dry between opening and confirming the game" ) {
        car.discharge_battery( here, 1000 );
        REQUIRE( car.part( index ).enabled );
        player_activity play( activity_id( "ACT_GENERIC_GAME" ), to_moves<int>( 1_hours ), 0, 0, "gaming" );
        CHECK_FALSE( veh_utils::bind_arcade( play, you, here, cabinet, "null" ) );
        CHECK( play.targets.empty() );
        CHECK_FALSE( you.activity );
        return;
    }
    SECTION( "the appliance circuit is the only power consumer" ) {
        player_activity play( activity_id( "ACT_GENERIC_GAME" ), to_moves<int>( 1_hours ), 0, 0, "gaming" );
        REQUIRE( veh_utils::bind_arcade( play, you, here, cabinet, "null" ) );
        you.assign_activity( play );
        const auto charge = car.connected_battery_power_level( here ).first;
        you.activity.do_turn( you, false, 60 );
        REQUIRE( you.activity );
        CHECK( you.has_morale( mood ) > before );
        CHECK( car.connected_battery_power_level( here ).first == charge );
        return;
    }
    player_activity game( activity_id( "ACT_GAME" ), to_moves<int>( 15_minutes ), -1, 0, "gaming" );
    REQUIRE( veh_utils::bind_arcade( game, you, here, cabinet, "lightson_game" ) );
    game.moves_left -= to_moves<int>( 59_seconds );
    you.assign_activity( game );
    REQUIRE( veh_utils::valid_arcade( you.activity, you, here ) );
    SECTION( "restore before a complete minute" ) {
        authority.prepare_save();
        std::ostringstream saved;
        JsonOut out( saved );
        you.activity.serialize( out );
        player_activity loaded;
        loaded.deserialize( json_loader::from_string( saved.str() ).get_object() );
        you.activity = std::move( loaded );
        REQUIRE( veh_utils::valid_arcade( you.activity, you, here ) );
        authority.step( 50ms, {} );
        REQUIRE( you.activity );
        CHECK( you.has_morale( mood ) > before );
        return;
    }
    SECTION( "power switch off" ) {
        car.part( index ).enabled = false;
    }
    SECTION( "different machine in the same slot" ) {
        car.part( index ).realtime_part_id = ++car.realtime_last_part;
    }
    SECTION( "player left" ) {
        you.setpos( here, origin + tripoint_rel_ms::west );
    }
    SECTION( "invalid duration" ) {
        you.activity.moves_total += 100;
    }
    SECTION( "invalid saved software" ) {
        you.activity.str_values.front() = "unavailable";
    }
    CHECK_FALSE( veh_utils::valid_arcade( you.activity, you, here ) );
    authority.step( 50ms, {} );
    CHECK_FALSE( you.activity );
    CHECK( you.has_morale( mood ) == before );
}

TEST_CASE( "realtime_leisure_minutes_follow_saved_progress", "[realtime_single_work]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    you.setpos( here, origin );
    here.build_map_cache( 0, true );
    item device( itype_id( "eink_tablet_pc" ) );
    device.ammo_set( itype_id( "battery" ), 50 );
    you.set_wielded_item( device );
    auto target = you.get_wielded_item();
    const int initial = target->ammo_remaining( &you );
    REQUIRE( initial > 3 );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    you.assign_activity( activity_id( "ACT_VIBE" ), to_moves<int>( 3_minutes ) );
    you.activity.targets.push_back( target );
    SECTION( "large step and truncated final step" ) {
        you.activity.do_turn( you, false, 59 );
        CHECK( target->ammo_remaining( &you ) == initial );
        you.activity.do_turn( you, false, 62 );
        CHECK( target->ammo_remaining( &you ) == initial - 2 );
        you.activity.do_turn( you, false, 120 );
        CHECK_FALSE( you.activity );
        CHECK( target->ammo_remaining( &you ) == initial - 3 );
    }
    SECTION( "player scheduler continues from just before a minute" ) {
        you.activity.moves_left -= to_moves<int>( 59_seconds );
        authority.step( 50ms, {} );
        REQUIRE( you.activity );
        CHECK( target->ammo_remaining( &you ) == initial - 1 );
        authority.step( 50ms, {} );
        CHECK( target->ammo_remaining( &you ) == initial - 1 );
    }
    SECTION( "missing device cancels before dispatch" ) {
        target.remove_item();
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
    }
    SECTION( "a different program cannot inherit paid minutes" ) {
        player_activity game( activity_id( "ACT_GAME" ), to_moves<int>( 15_minutes ), -1, 0, "gaming" );
        game.targets.push_back( target );
        game.str_values.emplace_back( "first" );
        player_activity other = game;
        other.str_values.front() = "second";
        CHECK_FALSE( game.can_resume_with( other, you ) );
    }
    SECTION( "a board game has no battery cost" ) {
        you.cancel_activity();
        you.assign_activity( activity_id( "ACT_GENERIC_GAME" ), to_moves<int>( 1_minutes ) );
        you.activity.targets.push_back( target );
        you.activity.str_values.emplace_back( "realtime_board_game" );
        you.activity.moves_left = 100;
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( target->ammo_remaining( &you ) == initial );
    }
}

TEST_CASE( "realtime_wear_checks_each_pickup_target", "[realtime_single_work]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    you.setpos( here, origin );
    here.build_map_cache( 0, true );
    const itype_id shirt( "tshirt" );
    const itype_id pack( "backpack" );
    auto first = here.add_item_or_charges_ret_loc( origin, item( shirt ) );
    auto second = here.add_item_or_charges_ret_loc( origin, item( pack ) );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    SECTION( "malformed quantities leave the original untouched" ) {
        you.assign_activity( wear_activity_actor( { first }, {} ) );
        authority.step( 50ms, {} );
        CHECK( first );
        CHECK_FALSE( you.activity );
        return;
    }
    you.assign_activity( wear_activity_actor( { second, first }, { 0, 0 } ) );
    authority.step( 50ms, {} );
    REQUIRE( you.is_wearing( shirt ) );
    CHECK_FALSE( first );
    REQUIRE( second );
    REQUIRE( you.activity );
    SECTION( "remaining item is still reachable" ) {
        authority.step( 50ms, {} );
        CHECK( you.is_wearing( pack ) );
        CHECK_FALSE( second );
    }
    SECTION( "replacing the second item cannot wear the replacement" ) {
        second.remove_item();
        auto replacement = here.add_item_or_charges_ret_loc( origin, item( pack ) );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.is_wearing( pack ) );
        CHECK( replacement );
    }
    CHECK_FALSE( you.activity );
}

TEST_CASE( "realtime_batch_salvage_tracks_original_items", "[realtime_single_work]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    you.setpos( here, origin );
    here.build_map_cache( 0, true );
    you.set_wielded_item( item( itype_id( "scissors" ) ) );
    auto tool = you.get_wielded_item();
    auto first = here.add_item_or_charges_ret_loc( origin, item( itype_id( "tshirt" ) ) );
    auto second = here.add_item_or_charges_ret_loc( origin, item( itype_id( "tshirt" ) ) );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    you.assign_activity( longsalvage_activity_actor( tool ) );
    REQUIRE( you.activity.id() == activity_id( "ACT_LONGSALVAGE" ) );
    REQUIRE( you.activity.targets.size() == 3 );
    REQUIRE( you.activity.moves_left > 0 );
    auto current = you.activity.targets.back();
    auto pending = you.activity.targets[1];
    auto extra = here.add_item_or_charges_ret_loc( origin, item( itype_id( "tshirt" ) ) );
    SECTION( "only the original batch is processed, one item at a time" ) {
        you.activity.moves_left = 1;
        authority.step( 50ms, {} );
        CHECK_FALSE( current );
        REQUIRE( pending );
        REQUIRE( you.activity.targets.size() == 2 );
        CHECK( you.activity.moves_left == you.activity.moves_total );
        you.activity.moves_left = 1;
        authority.step( 50ms, {} );
        CHECK_FALSE( pending );
    }
    SECTION( "missing target cannot be replaced by another shirt" ) {
        current.remove_item();
        authority.step( 50ms, {} );
        CHECK( pending );
    }
    SECTION( "tool removed before completion" ) {
        tool.remove_item();
        authority.step( 50ms, {} );
        CHECK( first );
        CHECK( second );
    }
    CHECK_FALSE( you.activity );
    CHECK( extra );
}

TEST_CASE( "realtime_fault_mending_revalidates_before_payment", "[realtime_single_work]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    you.setpos( here, origin );
    here.build_map_cache( 0, true );
    you.set_skill_level( skill_id( "electronics" ), 3 );
    you.set_wielded_item( item( itype_id( "mp3" ) ) );
    auto target = you.get_wielded_item();
    const fault_id fault( "fault_electronic_blown_fuse" );
    REQUIRE( target->set_fault( fault, true, false ) );
    auto tool = here.add_item_or_charges_ret_loc( origin, item( itype_id( "screwdriver" ) ) );
    auto scrap = here.add_item_or_charges_ret_loc( origin, item( itype_id( "e_scrap" ) ) );
    you.invalidate_crafting_inventory();
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    you.mend_item( item_location( target ), false );
    REQUIRE( you.activity.id() == activity_id( "ACT_MEND_ITEM" ) );
    REQUIRE( you.activity.moves_total == to_moves<int>( 5_minutes ) );
    authority.step( 50ms, {} );
    REQUIRE( you.activity );
    REQUIRE( you.activity.moves_left < you.activity.moves_total );
    REQUIRE( scrap );
    SECTION( "resume the same repair" ) {
        const int remaining = you.activity.moves_left;
        you.cancel_activity();
        you.mend_item( item_location( target ), false );
        CHECK( you.activity.moves_left == remaining );
        CHECK( scrap );
    }
    SECTION( "another device with the same fault starts from scratch" ) {
        you.cancel_activity();
        auto other = here.add_item_or_charges_ret_loc( origin, item( itype_id( "mp3" ) ) );
        REQUIRE( other->set_fault( fault, true, false ) );
        you.mend_item( item_location( other ), false );
        REQUIRE( you.activity.id() == activity_id( "ACT_MEND_ITEM" ) );
        CHECK( you.activity.targets.front() == other );
        CHECK( you.activity.moves_left == you.activity.moves_total );
        CHECK( scrap );
    }
    SECTION( "fault disappeared" ) {
        target->remove_fault( fault );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( scrap );
    }
    SECTION( "missing tool at completion" ) {
        tool.remove_item();
        you.activity.moves_left = 1;
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( target->has_fault( fault ) );
        CHECK( scrap );
    }
    SECTION( "missing material at completion" ) {
        scrap.remove_item();
        you.activity.moves_left = 1;
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( target->has_fault( fault ) );
    }
    SECTION( "saved job consumes one component on completion" ) {
        std::ostringstream saved;
        JsonOut out( saved );
        you.activity.serialize( out );
        player_activity loaded;
        loaded.deserialize( json_loader::from_string( saved.str() ).get_object() );
        you.activity = loaded;
        you.activity.moves_left = 1;
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        REQUIRE( target );
        CHECK_FALSE( target->has_fault( fault ) );
        CHECK_FALSE( scrap );
        CHECK( tool );
    }
}

TEST_CASE( "realtime_quick_pickup_unloads_only_the_selected_open_pocket",
           "[simulation_mode][realtime_native][realtime_single_work]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_map();
    clear_avatar();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    REQUIRE( you.wear_item( item( itype_id( "backpack" ) ), false ) );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    here.build_map_cache( 0, true );
    const itype_id solid( "test_solid_1ml" );
    const auto tile = you.pos_bub( here ) + tripoint_rel_ms::east;
    auto bag = here.add_item_or_charges_ret_loc( tile,
               item( itype_id( "test_watertight_open_sealed_multipocket_container_2x250ml" ) ) );
    REQUIRE( bag );
    const auto pockets = bag->get_all_contained_pockets();
    REQUIRE( pockets.size() == 2 );
    enum class sibling { open, sealed, protected_pocket, water };
    const auto state = GENERATE( sibling::open, sibling::sealed, sibling::protected_pocket, sibling::water );
    const bool water = state == sibling::water;
    REQUIRE( pockets[0]->insert_item( item( water ? itype_id( "water_clean" ) : solid,
                                           calendar::turn, water ? 1 : 8 ) ).success() );
    REQUIRE( pockets[1]->insert_item( item( solid, calendar::turn, 5 ) ).success() );
    if( state == sibling::sealed ) {
        REQUIRE( pockets[0]->seal() );
    } else if( state == sibling::protected_pocket ) {
        pockets[0]->settings.set_unloadable( false );
    }
    const auto all = plan_container_unload( you, bag );
    REQUIRE( all );
    CHECK( all->counts.size() == ( state == sibling::open ? 2u : 1u ) );
    CHECK( all->for_pocket( 1 ).has_value() == ( state == sibling::open ) );
    CHECK_FALSE( all->for_pocket( 0 ) );
    CHECK_FALSE( all->for_pocket( 3 ) );
    const auto second = all->for_pocket( 2 );
    REQUIRE( second );
    REQUIRE( second->counts.size() == 1 );
    REQUIRE( second->counts.front() == 5 );
    SECTION( "changing the fixture ends the unload across a save" ) {
        REQUIRE( start_container_unload( you, *second ) );
        std::ostringstream saved;
        JsonOut out( saved );
        you.activity.serialize( out );
        player_activity restored;
        restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
        REQUIRE( restored.name == second->site );
        REQUIRE( valid_container_unload( you, restored ) );
        here.furn_set( tile, furn_str_id( "f_locker" ) );
        CHECK_FALSE( valid_container_unload( you, restored ) );
        you.activity = std::move( restored );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( pockets[1]->front().count() == 5 );
    }
    SECTION( "a new seal prevents starting the old selection" ) {
        REQUIRE( pockets[1]->seal() );
        CHECK_FALSE( start_container_unload( you, *second ) );
        CHECK_FALSE( you.activity );
    }
    SECTION( "revalidate the requested pocket, not its neighbor" ) {
        REQUIRE( start_container_unload( you, *second ) );
        REQUIRE( you.activity.index == 2 );
        CHECK( you.activity.moves_total == you.item_handling_cost( pockets[1]->front() ) );
        std::ostringstream saved;
        JsonOut out( saved );
        you.activity.serialize( out );
        player_activity restored;
        restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
        REQUIRE( restored.index == 2 );
        REQUIRE( valid_container_unload( you, restored ) );
        restored.index = 1;
        CHECK_FALSE( valid_container_unload( you, restored ) );
        restored.index = 2;
        you.activity = std::move( restored );
        if( state == sibling::open ) {
            pockets[0]->settings.set_unloadable( false );
        }
        const auto duration = authority.estimated_activity_time();
        REQUIRE( duration );
        for( auto elapsed = 0ms; elapsed < *duration; elapsed += 50ms ) {
            authority.step( 50ms, {} );
        }
        CHECK_FALSE( you.activity );
        REQUIRE( bag );
        const auto remaining = bag->get_all_contained_pockets();
        REQUIRE( remaining.size() == 2 );
        CHECK( remaining[1]->empty() );
        REQUIRE_FALSE( remaining[0]->empty() );
        CHECK( remaining[0]->sealed() == ( state == sibling::sealed ) );
        CHECK( remaining[0]->front().count() == ( water ? 1 : 8 ) );
        CHECK( you.charges_of( solid ) == 5 );
    }
    SECTION( "sealing the selected pocket during the action cancels it" ) {
        REQUIRE( start_container_unload( you, *second ) );
        REQUIRE( pockets[1]->seal() );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( pockets[1]->sealed() );
        CHECK( pockets[1]->front().count() == 5 );
        CHECK( you.charges_of( solid ) == 0 );
    }
}

TEST_CASE( "realtime_container_unload_rechecks_the_selected_stacks",
           "[simulation_mode][realtime_native][realtime_single_work]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_map();
    clear_avatar();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    const auto tile = origin + tripoint_rel_ms::east;
    you.setpos( here, origin );
    REQUIRE( you.wear_item( item( itype_id( "backpack" ) ), false ) );
    constexpr player_id player{ 1 };
    const int minutes = GENERATE( 30, 50, 90 );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player, minutes );
    here.build_map_cache( 0, true );
    auto bag = here.add_item_or_charges_ret_loc( tile, item( itype_id( "backpack" ) ) );
    REQUIRE( bag );
    CHECK_FALSE( plan_container_unload( you, bag ) );
    const itype_id rock( "rock" );
    item thread( itype_id( "thread" ) );
    thread.charges = 20;
    REQUIRE( bag->put_in( item( rock ), pocket_type::CONTAINER ).success() );
    REQUIRE( bag->put_in( thread, pocket_type::CONTAINER ).success() );
    REQUIRE( bag->put_in( item( itype_id( "test_baseball" ) ), pocket_type::CONTAINER ).success() );
    const auto request = plan_container_unload( you, bag );
    REQUIRE( request );
    REQUIRE( request->targets.size() == 4 );
    const auto replace_rock = [&] {
        auto contents = bag->all_items_top( pocket_type::CONTAINER );
        auto it = std::find_if( contents.begin(), contents.end(), [&]( const item *obj ) {
            return obj->typeId() == rock;
        } );
        REQUIRE( it != contents.end() );
        bag->remove_item( **it );
        REQUIRE( bag->put_in( item( rock ), pocket_type::CONTAINER ).success() );
    };
    SECTION( "same type replaced between UI and simulation" ) {
        replace_rock();
        CHECK_FALSE( start_container_unload( you, *request ) );
        CHECK_FALSE( you.activity );
    }
    SECTION( "pocket settings exclude protected contents" ) {
        for( item_pocket *pocket : bag->get_all_contained_pockets() ) {
            pocket->settings.set_unloadable( false );
        }
        CHECK_FALSE( plan_container_unload( you, bag ) );
        CHECK_FALSE( start_container_unload( you, *request ) );
    }
    SECTION( "a liquid cannot open a choice dialog inside the step" ) {
        item bottle( itype_id( "bottle_plastic" ) );
        REQUIRE( bottle.put_in( item( itype_id( "water_clean" ), calendar::turn, 1 ),
                                pocket_type::CONTAINER ).success() );
        auto water = here.add_item_or_charges_ret_loc( tile, bottle );
        REQUIRE( water );
        CHECK_FALSE( plan_container_unload( you, water ) );
    }
    const auto begin_unload = [&] {
        int cost = 0;
        for( const item *obj : bag->all_items_top( pocket_type::CONTAINER ) ) {
            cost += you.item_handling_cost( *obj );
        }
        you.set_moves( 123 );
        REQUIRE( start_container_unload( you, *request ) );
        REQUIRE( you.activity.id() == activity_id( "ACT_UNLOAD" ) );
        CHECK( you.activity.moves_total == cost );
        REQUIRE( valid_container_unload( you, you.activity ) );
        const auto duration = authority.estimated_activity_time();
        REQUIRE( duration );
        REQUIRE( *duration > 50ms );
        authority.step( 50ms, {} );
        REQUIRE( you.activity );
        CHECK( you.activity.moves_left < cost );
        REQUIRE( bag->all_items_top( pocket_type::CONTAINER ).size() == 3 );
        return *duration;
    };
    const auto check_stopped = [&] {
        CHECK_FALSE( you.activity );
        REQUIRE( bag );
        CHECK( bag->all_items_top( pocket_type::CONTAINER ).size() == 3 );
        CHECK( you.amount_of( rock ) == 0 );
    };
    SECTION( "saved references reject a same-type replacement before load" ) {
        begin_unload();
        for( const auto &target : you.activity.targets ) {
            REQUIRE( target );
            REQUIRE( target->realtime_item_id != 0 );
        }
        std::ostringstream saved;
        JsonOut out( saved );
        you.activity.serialize( out );
        replace_rock();
        player_activity restored;
        restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
        CHECK_FALSE( valid_container_unload( you, restored ) );
        you.activity = std::move( restored );
        authority.step( 50ms, {} );
        check_stopped();
    }
    SECTION( "restored activity completes once at the HUD deadline" ) {
        const auto duration = begin_unload();
        std::ostringstream saved;
        JsonOut out( saved );
        you.activity.serialize( out );
        player_activity restored;
        restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
        REQUIRE( valid_container_unload( you, restored ) );
        REQUIRE( restored.moves_left == you.activity.moves_left );
        you.activity = std::move( restored );
        for( auto elapsed = 50ms; elapsed < duration; elapsed += 50ms ) {
            REQUIRE( you.activity );
            authority.step( 50ms, {} );
        }
        CHECK_FALSE( you.activity );
        REQUIRE( bag );
        CHECK( bag->empty() );
        CHECK( you.amount_of( rock ) == 1 );
        authority.step( 50ms, {} );
        CHECK( you.amount_of( rock ) == 1 );
        CHECK( you.get_moves() == 123 );
    }
    SECTION( "cancel" ) {
        begin_unload();
        player_command stop;
        stop.sequence = 1;
        stop.combat.cancel_pressed = true;
        local_transport transport;
        game_session session( authority, transport );
        REQUIRE( session.submit( player, stop ) );
        session.step( 50ms );
        check_stopped();
    }
    SECTION( "out of reach" ) {
        begin_unload();
        you.setpos( here, origin + tripoint_rel_ms::west );
        authority.step( 50ms, {} );
        check_stopped();
    }
    SECTION( "stack replaced while unloading" ) {
        begin_unload();
        replace_rock();
        authority.step( 50ms, {} );
        check_stopped();
    }
    SECTION( "stack split while unloading" ) {
        begin_unload();
        for( item *obj : bag->all_items_top( pocket_type::CONTAINER ) ) {
            if( obj->typeId() == thread.typeId() ) {
                --obj->charges;
            }
        }
        authority.step( 50ms, {} );
        check_stopped();
    }
}

TEST_CASE( "realtime_repair_attempt_charges_once_at_completion",
           "[realtime_single_work]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_map();
    clear_avatar();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    you.setpos( here, origin );
    here.build_map_cache( 0, true );
    you.set_skill_level( skill_id( "tailor" ), 10 );
    REQUIRE( you.wear_item( item( itype_id( "backpack" ) ), false ) );
    item thread( itype_id( "thread" ) );
    thread.charges = 400;
    auto &spool = here.add_item_or_charges( origin, thread );
    auto &kit = here.add_item_or_charges( origin, item( itype_id( "tailors_kit" ) ) );
    REQUIRE( kit.reload( you, { map_cursor( origin ), &spool }, 400 ) );
    const int charges = kit.ammo_remaining();
    auto fix = you.i_add( item( itype_id( "test_baseball" ) ) );
    REQUIRE( fix );
    fix->set_damage( 1000 );
    item leather( itype_id( "leather" ) );
    leather.charges = 10;
    you.i_add_or_drop( leather, 10 );
    constexpr player_id player{ 1 };
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player, 30 );
    player_activity repair( activity_id( "ACT_REPAIR_ITEM" ), 200 );
    repair.targets = { item_location( map_cursor( origin ), &kit ), fix };
    repair.str_values = { "repair_fabric", "realtime_single_repair" };
    you.assign_activity( repair );
    REQUIRE( authority.estimated_activity_time() );
    authority.step( 50ms, {} );
    REQUIRE( you.activity );
    CHECK( kit.ammo_remaining() == charges );
    SECTION( "moved or removed target aborts without using the tool" ) {
        fix.remove_item();
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( kit.ammo_remaining() == charges );
    }
    SECTION( "one attempt ends automatically without prompting on completion" ) {
        for( int i = 0; i < 20 && you.activity; ++i ) {
            authority.step( 50ms, {} );
        }
        CHECK_FALSE( you.activity );
        CHECK( kit.ammo_remaining() < charges );
    }
}

TEST_CASE( "automatic_turrets_hold_fire_for_nonhostile_npcs",
           "[vehicle][turret_npc_safety][realtime_native]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_map();
    clear_avatar();
    set_time_to_day();
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    you.setpos( here, tripoint_bub_ms( 65, 73, 0 ) );
    vehicle *veh = here.add_vehicle( vproto_id( "test_turret_rig" ), origin, 270_degrees, 0, 2,
                                     false, true );
    REQUIRE( veh );
    const int index = veh->install_part( here, point_rel_ms::zero, vpart_id( "turret_m249" ) );
    REQUIRE( index >= 0 );
    vehicle_part &part = veh->part( index );
    part.enabled = true;
    REQUIRE( part.ammo_set( part.get_base().ammo_default() ) > 0 );
    REQUIRE( veh->turret_query( part ).query() == turret_data::status::ready );
    const int ammo = part.ammo_remaining();

    const tripoint_bub_ms intercept( 69, 65, 0 );
    npc &bystander = spawn_npc( intercept.xy(), "test_talker" );
    bystander.set_attitude( NPCATT_NULL );
    talk_function::assign_guard( bystander );
    const tripoint_bub_ms enemy_pos( 74, 65, 0 );
    monster &zombie = spawn_test_monster( "mon_zombie", enemy_pos );
    zombie.add_effect( efftype_id( "beartrap" ), 1_minutes );
    here.build_map_cache( 0, true );

    SECTION( "classic vehicle turret checks the line and fires when it clears" ) {
        CHECK( veh->automatic_fire_turret( part ) == 0 );
        CHECK( part.ammo_remaining() == ammo );
        int skipped = 0;
        CHECK( part.get_targeting_npc( *veh ).auto_find_hostile_target( 20, skipped ) == nullptr );
        bystander.setpos( here, tripoint_bub_ms( 69, 67, 0 ) );
        CHECK( part.get_targeting_npc( *veh ).auto_find_hostile_target( 20, skipped ) == &zombie );
        CHECK( veh->automatic_fire_turret( part ) > 0 );
    }

    SECTION( "real-time automatic turret checks the same protection" ) {
        constexpr player_id player{ 1 };
        native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                            get_timed_events(), get_scent(), player, 50 );
        local_transport transport;
        game_session session( authority, transport );
        // Only the test moves the bystander between the two one-second firing
        // windows. A guard may otherwise decide to chase the zombie.
        bystander.realtime_next_status = authority.time().action_time + 1s;
        bystander.realtime_next_decision = authority.time().action_time + 3s;
        for( int step = 0; step < 20; ++step ) {
            session.step( 50ms );
        }
        REQUIRE( bystander.pos_bub( here ) == intercept );
        CHECK( part.ammo_remaining() == ammo );
        bystander.setpos( here, tripoint_bub_ms( 69, 67, 0 ) );
        for( int step = 0; step < 20; ++step ) {
            session.step( 50ms );
        }
        CHECK( part.ammo_remaining() < ammo );
    }
}
