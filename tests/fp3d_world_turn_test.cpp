#include "fp3d_compositor.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>
#include "avatar.h"
#include "avatar_action.h"
#include "bodypart.h"
#include "fp3d_interaction.h"
#include "calendar.h"
#include "cata_catch.h"
#include "cata_scope_helpers.h"
#include "cata_tiles.h"
#include "timed_event.h"
#include "creature_tracker.h"
#include "do_turn.h"
#include "fp3d_camera.h"
#include "fp3d_hud.h"
#include "fp3d_realtime_approach.h"
#include "fp3d_snapshot.h"
#include "game.h"
#include "gamemode.h"
#include "json.h"
#include "json_loader.h"
#include "map.h"
#include "map_helpers.h"
#include "monster.h"
#include "options_helpers.h"
#include "player_helpers.h"
#include "realtime_player_simulation.h"
#include "rng.h"
#include "scent_map.h"
#include "sdl_geometry.h"
#include "sdltiles.h"
#include "weather.h"
#include "weather_type.h"
#include "worldfactory.h"

namespace
{
struct hidden_world_renderer {
    bool video = SDL_InitSubSystem( SDL_INIT_VIDEO );
    on_out_of_scope quit_video{ [this]() {
        if( video ) {
            SDL_QuitSubSystem( SDL_INIT_VIDEO );
        }
    } };
    SDL_Window_Ptr window;
    SDL_Renderer_Ptr renderer;
    GeometryRenderer_Ptr geometry = std::make_unique<DefaultGeometryRenderer>();
    tileset_cache cache;
    restore_on_out_of_scope<decltype( tilecontext )> old_tiles{ tilecontext };

    hidden_world_renderer() {
        REQUIRE( video );
        window.reset( SDL_CreateWindow( "FP3D hidden world turn regression", 640, 480,
                                       SDL_WINDOW_HIDDEN ) );
        REQUIRE( window );
        SDL_SetHintWithPriority( SDL_HINT_GPU_DRIVER, "direct3d12", SDL_HINT_OVERRIDE );
        renderer.reset( SDL_CreateRenderer( window.get(), "gpu" ) );
        REQUIRE( renderer );
        tilecontext = std::make_shared<cata_tiles>( renderer, geometry, cache );
        REQUIRE( TILESETS.count( "retrodays" ) == 1 );
        tilecontext->load_tileset( "retrodays", false, true, false, false );
    }

    ~hidden_world_renderer() {
        fp3d_compositor::release();
        tilecontext.reset();
    }
};
} // namespace

TEST_CASE( "realtime_player_weariness_cost_is_personal", "[fp3d][mp_weariness]" )
{
    using namespace realtime;
    clear_map();
    clear_avatar();
    clear_npcs();
    map &here = get_map();
    avatar &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    const on_out_of_scope reset( [&] { tracker.set_continuous_projection( previous ); } );
    tracker.set_continuous_projection( false );
    const auto spend = []( avatar &who, int kcal, int expected ) {
        const int stored = who.get_stored_kcal();
        const int sleepiness = who.get_sleepiness();
        const int stamina = who.get_stamina();
        REQUIRE( who.weariness() == 0 );
        who.mod_stored_kcal( -kcal );
        CHECK( who.weariness() == expected );
        CHECK( who.get_stored_kcal() == stored - kcal );
        CHECK( who.get_sleepiness() == sleepiness );
        CHECK( who.get_stamina() == stamina );
        who.mod_stored_kcal( -10, true );
        CHECK( who.weariness() == expected );
        who.mod_stored_kcal( 20 );
        CHECK( who.weariness() == expected - 10 );
    };
    SECTION( "turn based" ) {
        spend( host, 100, 100 );
    }
    SECTION( "realtime" ) {
        const bool multiplayer = GENERATE( false, true );
        CAPTURE( multiplayer );
        avatar guest;
        guest.set_body();
        guest.normalize();
        guest.setID( character_id( 81729 ) );
        guest.setpos( here, tripoint_bub_ms( 64, 65, 0 ) );
        native_player_simulation sim( *g, here, host, tracker, get_weather(),
                                      get_timed_events(), get_scent(), player_id{ 1 }, 30 );
        if( multiplayer ) {
            REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
        }
        const on_out_of_scope detach( [&] {
            if( multiplayer ) {
                sim.detach_guest( player_id{ 2 } );
            }
        } );
        spend( host, 100, 85 );
        if( multiplayer ) {
            spend( guest, 200, 170 );
            CHECK( host.weariness() == 75 );
        }
    }
}

TEST_CASE( "fp3d_world_clocks_survive_view_changes", "[.fp3d_clock_views]" )
{
    using namespace std::chrono_literals;
    const bool live = GENERATE( false, true );
    const bool timed = GENERATE( false, true );
    CAPTURE( live, timed );
    WORLD world( "FP3D clock views" );
    if( live ) {
        world.load_options( json_loader::from_string( R"([
            {"name":"WORLD_SIMULATION_MODE","value":"modern_realtime"}
        ])" ).get_array() );
    }
    WORLD *const previous = world_generator->active_world;
    on_out_of_scope restore_world( [previous]() {
        world_generator->set_active_world( previous );
    } );
    world_generator->set_active_world( &world );
    const auto &settings = world.simulation_settings();
    REQUIRE( ( settings.mode == world_simulation_mode::modern_realtime ) == live );
    REQUIRE( settings.day_minutes == 50 );
    override_option view( "FP3D_VIEW", "auto" );
    override_option controls( "FP3D_CONTROLS", "modern" );
    override_option hud( "FP3D_UI_STYLE", "hud" );
    override_option turn( "TURN_DURATION", timed ? "0.25" : "0" );
    override_option autosave( "AUTOSAVE", "false" );
    override_option spawns( "NPC_SPAWNTIME", "0" );
    hidden_world_renderer display;
    clear_avatar();
    clear_map();
    clear_npcs();
    restore_on_out_of_scope old_time( calendar::turn );
    set_time_to_day();
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    restore_on_out_of_scope old_new_game( g->new_game );
    restore_on_out_of_scope old_quit( g->uquit );
    g->new_game = false;
    g->uquit = QUIT_NO;
    avatar &you = get_avatar();
    map &here = get_map();
    auto &tracker = get_creature_tracker();
    const bool projection = tracker.continuous_projection();
    on_out_of_scope restore_game( [&]() {
        you.abort_automove();
        tracker.set_continuous_projection( projection );
        g->set_safe_mode( SAFE_MODE_ON );
    } );
    tracker.set_continuous_projection( false );
    g->set_safe_mode( SAFE_MODE_OFF );
    const tripoint_bub_ms start( 65, 65, 0 );
    you.setpos( here, start );
    you.set_realtime_tile_position( 0.5, 0.5 );
    you.set_moves( 100 );
    std::vector<tripoint_bub_ms> route;
    for( int i = 0; i <= 10; ++i ) {
        const auto p = start + tripoint_rel_ms( i, 0, 0 );
        here.ter_set( p, ter_str_id( "t_pavement" ) );
        if( i ) {
            route.push_back( p );
        }
    }
    const auto cabinet = start + tripoint_rel_ms::north;
    here.ter_set( cabinet, ter_str_id( "t_floor" ) );
    here.furn_set( cabinet, furn_str_id( "f_locker" ) );
    fp3d_compositor::attach( display.renderer.get(), display.window.get() );
    const auto check_views = [&]() {
        const auto clock = calendar::turn;
        const auto position = you.pos_abs();
        const auto fraction = you.realtime_tile_position();
        const int moves = you.get_moves();
        for( const std::string mode : { "first_person", "third_person", "overhead", "2d" } ) {
            CAPTURE( mode );
            fp3d_compositor::apply_modes( true, true );
            fp3d_compositor::set_camera_mode( mode == "overhead" ? fp3d_camera::view_mode::overhead :
                                             mode == "third_person" ? fp3d_camera::view_mode::third_person :
                                             fp3d_camera::view_mode::first_person );
            fp3d_compositor::apply_modes( mode != "2d", true );
            REQUIRE( fp3d_compositor::saved_view_mode() == mode );
            fp3d_hud::capture( you );
            if( mode != "2d" ) {
                fp3d_snapshot::prepare_view( you, here );
                auto scene = fp3d_snapshot::capture( you, here );
                if( live ) {
                    using namespace fp3d_interaction;
                    // Aim north at the adjacent locker. Other views use the same
                    // live action validation with a tile already selected.
                    auto hit = mode == "first_person" ? fp3d_targeting::ray( scene, 0, 0 ) :
                               tile_target( cabinet, you, here );
                    REQUIRE( hit );
                    REQUIRE( hit->position == here.get_abs( cabinet ) );
                    REQUIRE( can_browse_on_tap( you, here, *hit ) );
                    REQUIRE( refresh_realtime_fixture( *hit, you, here ) );
                    const auto choices = context_2d_entries( cabinet, you, here, &*hit );
                    const auto *tap = default_context_entry( choices, prefer_pickup_on_interact( here, *hit ) );
                    REQUIRE( tap );
                    REQUIRE( tap->action == ACTION_PICKUP );
                    CHECK( interaction_in_range( you, here, *hit, *tap ) );
                    const tile_interaction request{ *hit, *tap, std::nullopt, true,
                                                    fp3d_inventory::pickup_site( here, cabinet ),
                                                    target_binding( here, *hit ) };
                    CHECK( current_target( request, *g, you, here ) );
                    CHECK( std::any_of( choices.begin(), choices.end(), [&]( const auto &entry ) {
                        return entry.visible && entry.enabled && entry.action != ACTION_PICKUP &&
                               entry.action != ACTION_NULL && interaction_in_range( you, here, *hit, entry );
                    } ) );
                }
                fp3d_compositor::publish( std::move( scene ) );
            }
            CHECK( tracker.continuous_projection() == live );
            CHECK( you.pos_abs() == position );
            CHECK( you.realtime_tile_position() == fraction );
            CHECK( you.get_moves() == moves );
            CHECK( calendar::turn == clock );
        }
    };
    const auto before = calendar::turn;
    if( live ) {
        constexpr realtime::player_id player{ 1 };
        realtime::native_player_simulation authority( *g, here, you, tracker, get_weather(),
                get_timed_events(), get_scent(), player, settings.day_minutes );
        realtime::local_transport transport;
        realtime::game_session session( authority, transport );
        realtime::player_command input;
        input.sequence = 1;
        input.movement.x = 1;
        REQUIRE( session.submit( player, input ) );
        session.step( 50ms );
        REQUIRE( you.pos_bub( here ) == start );
        CHECK( you.realtime_tile_position()[0] > 0.5 );
        check_views();
        CHECK( authority.time().calendar_elapsed == 1440ms );
    } else {
        // Exercise the native timeout calculation without blocking for input.
        const float duration = get_option<float>( "TURN_DURATION" );
        CHECK( classic_turn_moves_elapsed( 253ms, duration ) == ( timed ? 101 : 0 ) );
        you.set_destination( route );
        REQUIRE_FALSE( do_turn() );
        CHECK( you.pos_bub( here ) != start );
        check_views();
    }
    CHECK( calendar::turn == before + 1_seconds );
}

// Bounded full world turns. Navigation uses a native destination. Optional
// combat drains AP with native attack primitives before each world turn, so
// neither scenario needs desktop input. Combat covers AI, not the input loop
// or private autosave bookkeeping.
TEST_CASE( "fp3d_full_world_turn_navigation_comparison", "[.fp3d_world_turn_compare]" )
{
    const char *mode = std::getenv( "CDDA_FP3D_COMBAT_MODE" );
    const char *report = std::getenv( "CDDA_FP3D_COMBAT_REPORT" );
    REQUIRE( mode );
    REQUIRE( report );
    const bool modern = std::string( mode ) == "modern";
    const char *combat_flag = std::getenv( "CDDA_FP3D_WORLD_COMBAT" );
    const bool combat = combat_flag && std::string( combat_flag ) == "1";
    REQUIRE( ( modern || std::string( mode ) == "native" ) );
    hidden_world_renderer display;
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    std::vector<tripoint_bub_ms> route;
    for( int step = 1; step <= 10; ++step ) {
        const auto p = you.pos_bub( here ) + tripoint_rel_ms( 0, -step, 0 );
        here.ter_set( p, ter_str_id( "t_pavement" ) );
        route.push_back( p );
    }
    here.ter_set( you.pos_bub( here ), ter_str_id( "t_pavement" ) );
    if( !combat ) {
        you.set_destination( route );
    }
    you.set_moves( 100 );
    monster &enemy = spawn_test_monster( "mon_zombie", you.pos_bub( here ) +
                                         ( combat ? tripoint_rel_ms::north : tripoint_rel_ms( 8, 0, 0 ) ) );
    if( combat ) {
        // Fixture health keeps a short comparison from ending at an input prompt.
        enemy.set_hp( 500 );
    }
    const int enemy_initial_hp = enemy.get_hp();
    const auto enemy_start = enemy.pos_abs();
    const auto player_start = you.pos_abs();
    const int player_initial_hp = you.get_hp();
    g->set_safe_mode( SAFE_MODE_OFF );
    override_option terrain_thread( "FP3D_EXPERIMENTAL_TERRAIN_THREAD",
                                    std::getenv( "CDDA_TEST_TERRAIN_THREAD" ) ? "true" : "false" );
    override_option real_time( "TURN_DURATION", "0" );
    override_option autosave( "AUTOSAVE", "false" );
    override_option npc_spawns( "NPC_SPAWNTIME", "0" );
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    restore_on_out_of_scope old_new_game( g->new_game );
    restore_on_out_of_scope old_quit( g->uquit );
    REQUIRE( g->gametype() == special_game_type::NONE );
    g->new_game = false;
    g->uquit = QUIT_NO;
    on_out_of_scope restore_game( [&]() {
        you.abort_automove();
        g->set_safe_mode( SAFE_MODE_ON );
    } );
    if( modern ) {
        REQUIRE( fp3d_compositor::requested() );
        fp3d_compositor::attach( display.renderer.get(), display.window.get() );
        fp3d_snapshot::scene_snapshot scene;
        scene.origin = you.pos_abs();
        fp3d_compositor::publish( std::move( scene ) );
        REQUIRE( fp3d_compositor::turn_based() );
    } else {
        REQUIRE_FALSE( fp3d_compositor::turn_based() );
    }
    rng_set_engine_seed( 424242 );
    const auto clock = calendar::turn;
    std::ofstream output( report );
    REQUIRE( output.good() );
    JsonOut json( output );
    json.start_array();
    for( int turn = 0; turn < 3; ++turn ) {
        CAPTURE( mode, turn );
        if( !combat ) {
            REQUIRE( you.has_destination() );
        }
        if( modern ) {
            const auto engine = rng_get_engine();
            const int moves = you.get_moves();
            fp3d_hud::capture( you );
            CHECK( rng_get_engine() == engine );
            CHECK( you.get_moves() == moves );
        }
        if( combat ) {
            // Native action primitives exhaust the current action budget. The
            // complete native world turn then runs AI, attacks and AP recovery.
            // No test-side AP refill, clock increment or manual monster attack.
            int attacks = 0;
            while( you.get_moves() > 0 ) {
                REQUIRE( ++attacks <= 8 );
                REQUIRE_FALSE( enemy.is_dead() );
                REQUIRE( enemy.pos_abs() == enemy_start );
                if( modern ) {
                    const auto engine = rng_get_engine();
                    const int moves = you.get_moves();
                    fp3d_snapshot::prepare_view( you, here );
                    const auto target = fp3d_targeting::ray( fp3d_snapshot::capture( you, here ), 0, 0 );
                    REQUIRE( target );
                    REQUIRE( target->position == enemy.pos_abs() );
                    const auto request = fp3d_interaction::resolve( "FP3D_ATTACK", target, you, here );
                    REQUIRE( request );
                    REQUIRE( request->position == enemy.pos_bub( here ) );
                    REQUIRE( request->targeted_melee );
                    CHECK( rng_get_engine() == engine );
                    CHECK( you.get_moves() == moves );
                }
                const int before = you.get_moves();
                if( modern ) {
                    REQUIRE( fp3d_interaction::melee( you, here, enemy.pos_bub( here ) ) );
                } else {
                    avatar_action::move( you, here, tripoint_rel_ms::north );
                }
                REQUIRE( you.get_moves() < before );
                you.movecounter = before - you.get_moves();
                you.action_taken();
            }
            REQUIRE( you.get_moves() <= 0 );
        }
        REQUIRE_FALSE( do_turn() );
        CHECK( calendar::turn == clock + ( turn + 1 ) * 1_seconds );
        if( !combat ) {
            REQUIRE( you.has_destination() );
        }
        json.start_object();
        json.member( "turn", turn );
        json.member( "elapsed_seconds", to_seconds<int>( calendar::turn - clock ) );
        json.member( "x", you.pos_abs().x() );
        json.member( "y", you.pos_abs().y() );
        json.member( "player_moves", you.get_moves() );
        json.member( "command_moves", you.movecounter );
        json.member( "hp", you.get_hp() );
        json.member( "stamina", you.get_stamina() );
        json.member( "hunger", you.get_hunger() );
        json.member( "thirst", you.get_thirst() );
        json.member( "remaining_steps", you.get_auto_move_route().size() );
        json.member( "enemy_x", enemy.pos_abs().x() );
        json.member( "enemy_y", enemy.pos_abs().y() );
        json.member( "enemy_hp", enemy.get_hp() );
        if( combat ) {
            json.member( "scenario", "native_melee_then_full_world_turn" );
            json.member( "enemy_initial_hp", enemy_initial_hp );
            json.member( "enemy_moves", enemy.get_moves() );
            json.member( "pain", you.get_pain() );
            json.member( "head_hp", you.get_part_hp_cur( bodypart_str_id( "head" ).id() ) );
            json.member( "torso_hp", you.get_part_hp_cur( bodypart_str_id( "torso" ).id() ) );
        }
        std::ostringstream engine;
        engine << rng_get_engine();
        json.member( "rng", engine.str() );
        json.end_object();
    }
    if( combat ) {
        CHECK( you.pos_abs() == player_start );
        CHECK( enemy.get_hp() < enemy_initial_hp );
        CHECK( you.get_hp() < player_initial_hp );
    } else {
        CHECK( you.pos_abs() != player_start );
        CHECK( enemy.pos_abs() != enemy_start );
    }
    json.end_array();
    output.flush();
    REQUIRE( output.good() );
}
#endif
