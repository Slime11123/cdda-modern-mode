#include "fp3d_input.h"
#include "fp3d_compositor.h"
#include "fp3d_peer_view.h"
#include "fp3d_survival_guide.h"
#include "fp3d_guest.h"
#include "modern_2d_camera.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include <filesystem>
#include <fstream>
#include <iterator>
#include "cached_options.h"
#include "creature_tracker.h"
#include "cata_catch.h"
#include "cata_scope_helpers.h"
#include "fp3d_performance.h"
#include "fp3d_room_ui.h"
#include "game.h"
#include "imgui/imgui_internal.h"
#include "input.h"
#include "input_context.h"
#include "input_enums.h"
#include "options.h"
#include "path_info.h"
#include "realtime_session.h"
#include "sdl_gamepad.h"
#include "sdl_wrappers.h"
#if defined(_WIN32)
#include "fp3d_text_input.h"

TEST_CASE( "Chinese shortcuts bypass composition while editors accept IME commits",
           "[fp3d][input][ime][nogame]" )
{
    using namespace fp3d_text_input;
    CHECK( select_route( false, true, true, true ) == route::physical );
    CHECK( select_route( false, false, false, true ) == route::physical );
    CHECK( select_route( false, false, true, true ) == route::shortcut );
    CHECK( select_route( false, false, true, false ) == route::text );
    CHECK( select_route( true, true, false, true ) == route::text );
    CHECK( select_route( true, false, true, true ) == route::text );

    SDL_KeyboardEvent key{};
    key.key = SDLK_KP_7;
    key.mod = SDL_KMOD_NUM;
    CHECK( shortcut_char( key ) == '7' );
    key.mod = SDL_KMOD_NONE;
    CHECK( shortcut_char( key ) == 0 );
    key.key = SDLK_KP_PLUS;
    CHECK( shortcut_char( key ) == '+' );
    key.mod = SDL_KMOD_CTRL;
    CHECK( shortcut_char( key ) == 0 );
}
#endif


TEST_CASE( "multiplayer_room_code_input_and_player_list", "[room_code][eos_lobby]" )
{
    using namespace fp3d_multiplayer;
    ImGuiContext *previous = ImGui::GetCurrentContext();
    ImGuiContext *context = ImGui::CreateContext();
    ImGui::SetCurrentContext( context );
    const on_out_of_scope restore_context( [&] {
        ImGui::DestroyContext( context );
        ImGui::SetCurrentContext( previous );
    } );
    auto &io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = { 640, 360 };
    io.Fonts->AddFontDefault();
    REQUIRE( io.Fonts->Build() );

    SECTION( "The lobby must not handle typing as a back shortcut" ) {
        input_context input( "SAVE_BROWSER", keyboard_mode::keychar );
        input.register_action( "QUIT" );
        const auto back = [&]( int key ) {
            const input_event event( key, input_event_t::keyboard_char );
            return lobby_back_requested( input.input_to_action( event ), event );
        };
        char code[32] = {};
        const auto frame = [&]( bool focus ) {
            ImGui::NewFrame();
            ImGui::Begin( "Room" );
            if( focus ) {
                ImGui::SetKeyboardFocusHere();
            }
            ImGui::InputTextWithHint( "##room-code", "Enter room code", code, sizeof( code ) );
            ImGui::End();
            ImGui::Render();
        };
        frame( false );
        REQUIRE( back( 'Q' ) );
        frame( true );
        frame( false );
        REQUIRE( ImGui::IsAnyItemActive() );
        CHECK_FALSE( back( 'Q' ) );
        io.AddInputCharactersUTF8( "Qq23 CD45WZ" );
        frame( false );
        CHECK( normalize_code( code ) == "QQ23CD45WZ" );
        CHECK_FALSE( back( 'Q' ) );
        CHECK_FALSE( back( 'q' ) );
        CHECK_FALSE( back( ' ' ) );
        input_event shifted( SDLK_Q, input_event_t::keyboard_code );
        shifted.modifiers.insert( keymod_t::shift );
        CHECK_FALSE( lobby_back_requested( "QUIT", shifted ) );
        CHECK( back( KEY_ESCAPE ) );
        io.AddKeyEvent( ImGuiKey_Enter, true );
        frame( false );
        io.AddKeyEvent( ImGuiKey_Enter, false );
        frame( false );
        CHECK( back( 'Q' ) );
    }

    SECTION( "Only EOS rooms show the current code on both sides" ) {
        lobby_view room;
        const auto draw = [&]( method transport, float width ) {
            ImGui::NewFrame();
            ImGui::SetNextWindowSize( { width, 160 } );
            ImGui::Begin( "Players" );
            ImGui::LogToBuffer();
            draw_room_code( transport, room );
            const std::string text = context->LogBuffer.c_str();
            ImGui::LogFinish();
            ImGui::End();
            ImGui::Render();
            return text;
        };
        CHECK( draw( method::eos, 300 ).empty() );
        room.code = "QQ23CD45WZ";
        for( bool host : { true, false } ) {
            room.host = host;
            for( float width : { 300.f, 130.f } ) {
                const std::string text = draw( method::eos, width );
                CHECK( text.find( room.code ) != std::string::npos );
                CHECK( text.find( fp3d_ui::text( "Room code", "房间代码" ) ) != std::string::npos );
            }
        }
        room.code = "127.0.0.1:27580";
        CHECK( draw( method::lan, 300 ).empty() );
        CHECK( draw( method::ip, 300 ).empty() );
    }
}

TEST_CASE( "multiplayer_guest_escape_routes_to_overlay_work_or_pause", "[guest_escape][nogame]" )
{
    using namespace fp3d_multiplayer;
    int cancel_checks = 0;
    bool working = true;
    const auto cancel = [&] {
        ++cancel_checks;
        return working;
    };
    CHECK( route_guest_escape( true, true, cancel ) == guest_escape::ignore );
    CHECK( route_guest_escape( false, true, cancel ) == guest_escape::dismiss_overlay );
    CHECK( cancel_checks == 0 );
    CHECK( route_guest_escape( false, false, cancel ) == guest_escape::cancelled_work );
    working = false;
    CHECK( route_guest_escape( false, false, cancel ) == guest_escape::open_menu );
    CHECK( cancel_checks == 2 );
}

TEST_CASE( "a global language binding cannot steal a physical or synthetic click",
           "[input_language_click]" )
{
    const std::string language_action = "toggle_language_to_en";
    const input_event left_down( MouseInput::LeftButtonPressed, input_event_t::mouse );
    const input_event left_up( MouseInput::LeftButtonReleased, input_event_t::mouse );
    const input_event keyboard( SDLK_F11, input_event_t::keyboard_code );
    const input_event character_key( 'L', input_event_t::keyboard_char );
    const input_event gamepad_key( JOY_7, input_event_t::gamepad );
    input_event ui_callback;
    ui_callback.type = input_event_t::error;
    ui_callback.text = language_action;

    // Load an old-style conflicting user binding through the real input loader
    // using the test suite's isolated user directory.
    const auto preferences = PATH_INFO::user_keybindings().get_unrelative_path();
    REQUIRE_FALSE( preferences.parent_path().empty() );
    const bool existed = std::filesystem::exists( preferences );
    std::ifstream previous( preferences, std::ios::binary );
    const std::string previous_text( ( std::istreambuf_iterator<char>( previous ) ),
                                     std::istreambuf_iterator<char>() );
    previous.close();
    on_out_of_scope restore_preferences( [&] {
        if( existed ) {
            std::ofstream( preferences, std::ios::binary ) << previous_text;
        } else {
            std::filesystem::remove( preferences );
        }
    } );
    restore_on_out_of_scope restore_manager( inp_mngr );
    std::filesystem::create_directories( preferences.parent_path() );
    {
        std::ofstream fixture( preferences );
        REQUIRE( fixture.is_open() );
        fixture << R"([
            {"id":"toggle_language_to_en","category":"default","version":2,"bindings":[
              {"input_method":"mouse","key":"MOUSE_LEFT_PRESSED"},
              {"input_method":"mouse","key":"MOUSE_LEFT"},
              {"input_method":"keyboard_code","key":"F11"},
              {"input_method":"keyboard_char","key":"L"},
              {"input_method":"gamepad","key":"JOY_7"}]},
            {"id":"SELECT","category":"default","version":2,"bindings":[
              {"input_method":"mouse","key":"MOUSE_LEFT"}]},
            {"id":"FP3D_ATTACK","category":"FP3D","version":2,"bindings":[
              {"input_method":"mouse","key":"MOUSE_LEFT_PRESSED"}]}
        ])";
    }
    inp_mngr = input_manager();
    inp_mngr.init();
    CHECK( inp_mngr.get_input_for_action( language_action ) ==
           std::vector<input_event>{ left_down, left_up, keyboard, character_key, gamepad_key } );

    for( const char *name : { "DEFAULTMODE", "MODERN_2D", "FP3D", "SAVE_BROWSER" } ) {
        CAPTURE( name );
        input_context ctxt( name );
        ctxt.register_action( "SELECT" );
        CHECK( ctxt.input_to_action( left_up ) == "SELECT" );
        CHECK( ctxt.input_to_action( left_down ) == "ERROR" );
        CHECK( ctxt.input_to_action( ui_callback ) == "ERROR" );
        CHECK( ctxt.input_to_action( keyboard ) == language_action );
        CHECK( ctxt.input_to_action( character_key ) == language_action );
        CHECK( ctxt.input_to_action( gamepad_key ) == language_action );
        input_event select_callback = ui_callback;
        select_callback.text = "SELECT";
        CHECK( ctxt.input_to_action( select_callback ) == "SELECT" );
    }

    CHECK( fp3d_input::context().input_to_action( left_down ) == "FP3D_ATTACK" );
    fp3d_input::gestures gestures;
    CHECK( gestures.mouse_button( SDL_BUTTON_LEFT, true, 1 ) );
    CHECK( gestures.poll( 1 ) == "FP3D_ATTACK" );
    CHECK( gestures.mouse_button( SDL_BUTTON_LEFT, false, 2 ) );
}

TEST_CASE( "SDL3 gamepad input retains millisecond delays on the nanosecond event clock",
           "[sdl_gamepad_timing][nogame]" )
{
    restore_on_out_of_scope restore_input( last_input );
    // The synthetic sequence crosses 2^32 nanoseconds without a real controller or timer.
    constexpr Uint64 start = SDL_MS_TO_NS( 4250 );
    const auto tick = [&]( Uint64 elapsed_ms ) {
        SDL_Event scheduler{};
        scheduler.user.type = SDL_GAMEPAD_SCHEDULER;
        scheduler.user.timestamp = start + SDL_MS_TO_NS( elapsed_ms );
        last_input = input_event();
        gamepad::handle_scheduler_event( scheduler );
        return last_input.type == input_event_t::gamepad;
    };

    SECTION( "buttons wait 400 ms then repeat every 200 ms until released" ) {
        SDL_Event press{};
        press.gbutton.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
        press.gbutton.button = SDL_GAMEPAD_BUTTON_SOUTH;
        press.gbutton.down = true;
        press.gbutton.timestamp = start;
        gamepad::handle_button_event( press );
        CHECK( last_input.type == input_event_t::gamepad );
        CHECK_FALSE( tick( 1 ) );
        CHECK_FALSE( tick( 399 ) );
        CHECK( tick( 400 ) );
        CHECK_FALSE( tick( 599 ) );
        CHECK( tick( 600 ) );
        press.gbutton.type = SDL_EVENT_GAMEPAD_BUTTON_UP;
        press.gbutton.down = false;
        press.gbutton.timestamp = start + SDL_MS_TO_NS( 601 );
        gamepad::handle_button_event( press );
        CHECK_FALSE( tick( 800 ) );
    }

    SECTION( "a cardinal stick motion waits 250 ms before emitting input" ) {
        SDL_Event axis{};
        axis.gaxis.type = SDL_EVENT_GAMEPAD_AXIS_MOTION;
        axis.gaxis.axis = SDL_GAMEPAD_AXIS_LEFTX;
        axis.gaxis.value = 30000;
        axis.gaxis.timestamp = start;
        gamepad::handle_axis_event( axis );
        CHECK_FALSE( tick( 1 ) );
        CHECK_FALSE( tick( 249 ) );
        CHECK( tick( 250 ) );
        axis.gaxis.value = 0;
        axis.gaxis.timestamp = start + SDL_MS_TO_NS( 251 );
        gamepad::handle_axis_event( axis );
        CHECK_FALSE( tick( 450 ) );
    }
}

TEST_CASE( "realtime_input_wait_respects_render_and_simulation_deadlines",
           "[fp3d][frame_pacing][nogame]" )
{
    using namespace std::chrono_literals;
    using fp3d_performance::input_wait_ns;
    CHECK( input_wait_ns( 0, 40ms, false ) == 0 );
    CHECK( input_wait_ns( 0, 40ms, true ) == 8'000'000 );
    CHECK( input_wait_ns( 0, 1ns, true ) == 1 );
    CHECK( input_wait_ns( 33'333'334, 50ms, false ) == 8'000'000 );
    CHECK( input_wait_ns( 33'333'334, 10us, false ) == 10'000 );
    CHECK( input_wait_ns( 500'001, 3ms, false ) == 500'001 );
    CHECK( input_wait_ns( 2'500'000, 0ns, false ) == 0 );
    CHECK( input_wait_ns( 2'500'000, -10ms, true ) == 0 );
}

TEST_CASE( "modern_performance_frame_limits_match_saved_options", "[fp3d][performance_settings]" )
{
    auto limit = get_options().get_option( "FP3D_FPS_LIMIT" );
    CHECK( limit.getDefaultValue() == "0" );
    CHECK( get_options().get_option( "FP3D_VSYNC" ).getDefaultValue() == "true" );
    CHECK( fp3d_performance::frame_period_ns( 0 ) == 0 );
    for( int fps : fp3d_performance::frame_limits ) {
        CAPTURE( fps );
        limit.setValue( std::to_string( fps ) );
        CHECK( limit.value_as<int>() == fps );
        if( fps > 0 ) {
            const auto period = fp3d_performance::frame_period_ns( fps );
            CHECK( period * fps >= 1'000'000'000ull );
            CHECK( ( period - 1 ) * fps < 1'000'000'000ull );
        }
    }
    limit.setValue( 17 );
    CHECK( limit.value_as<int>() == 0 );
}

TEST_CASE( "3D world pacing uses one high-resolution deadline and recovers from stalls",
           "[fp3d][performance_settings][frame_pacing]" )
{
    using namespace fp3d_performance;
    CHECK( world_frame_period_ns( 0, 160'000, false ) == 6'250'000 );
    CHECK( world_frame_period_ns( 0, 160'000, true ) == 0 );
    CHECK( world_frame_period_ns( 120, 160'000, true ) == 8'333'334 );
    CHECK( world_frame_period_ns( 60, 59'940, true ) == 0 );
    CHECK( world_frame_period_ns( 0, 0, false ) == 16'666'667 );
    CHECK( world_frame_period_ns( 240, 160'000, false ) == 4'166'667 );

    frame_deadline loop;
    constexpr std::uint64_t period = 6'250'000;
    REQUIRE( loop.admit( 0, period ) );
    CHECK( loop.remaining_ns( 0 ) == period );
    CHECK( loop.remaining_ns( period - 1 ) == 1 );
    CHECK( loop.remaining_ns( period + 1 ) == 0 );
    CHECK_FALSE( loop.admit( 1, period ) );
    CHECK_FALSE( loop.admit( period - 1, period ) );
    CHECK( loop.admit( period + 100'000, period ) );
    CHECK( loop.admit( 2 * period, period ) );
    constexpr std::uint64_t stall = 14 * period + 2'000'000;
    CHECK( loop.admit( stall, period ) );
    CHECK_FALSE( loop.admit( stall + 1, period ) );
    CHECK_FALSE( loop.admit( stall + period - 1, period ) );
    CHECK( loop.admit( stall + period, period ) );
    CHECK( loop.admit( stall + period + 1, 8'333'334 ) );
    CHECK( loop.admit( stall + period + 2, 0 ) );
    CHECK( loop.remaining_ns( stall + period + 2 ) == 0 );
    CHECK( loop.admit( stall + period + 3, period ) );
}

TEST_CASE( "fp3d_idle_snapshot_gate", "[fp3d][performance]" )
{
    fp3d_performance::idle_snapshot_gate gate;
    CHECK( gate.publish( true, 1 ) );
    CHECK_FALSE( gate.consume_reuse() );
    CHECK_FALSE( gate.publish( true, 1 ) );
    CHECK( gate.consume_reuse() );
    CHECK_FALSE( gate.consume_reuse() );
    CHECK( gate.publish( true, 1 ) );
    CHECK_FALSE( gate.consume_reuse() );
    CHECK( gate.publish( true, 2 ) );
    CHECK_FALSE( gate.consume_reuse() );
    CHECK( gate.publish( false, 1 ) );
    CHECK_FALSE( gate.consume_reuse() );
    CHECK( gate.publish( true, 1 ) );
    // A rejected present leaves the full redraw pending.
    CHECK( gate.publish( true, 1 ) );
    CHECK_FALSE( gate.consume_reuse() );
    CHECK_FALSE( gate.publish( true, 1 ) );
    CHECK( gate.publish( false, 1 ) );
    CHECK_FALSE( gate.consume_reuse() );
    CHECK( gate.publish( true, 1 ) );
    CHECK_FALSE( gate.consume_reuse() );
    CHECK_FALSE( gate.publish( true, 1 ) );
    gate = {};
    CHECK_FALSE( gate.consume_reuse() );
}

TEST_CASE( "Legacy turn redraws wait for the frame budget and merge into one snapshot",
           "[fp3d][performance_settings][world_turn_redraw]" )
{
    using namespace fp3d_performance;
    constexpr std::uint64_t last = 10'000'000;
    CHECK( turn_redraw_due( 0, 0, 0, 160'000, true ) );
    CHECK_FALSE( turn_redraw_due( last + 6'249'999, last, 0, 160'000, true ) );
    CHECK( turn_redraw_due( last + 6'250'000, last, 0, 160'000, true ) );
    CHECK_FALSE( turn_redraw_due( last + 6'250'000, last, 60, 160'000, true ) );
    CHECK( turn_redraw_due( last + 16'666'667, last, 60, 160'000, true ) );
    CHECK_FALSE( turn_redraw_due( last + 4'166'667, last, 240, 160'000, true ) );
    CHECK( turn_redraw_due( last + 4'166'667, last, 240, 160'000, false ) );
    constexpr std::uint64_t slow_frame_finished = last + 25'000'000;
    CHECK_FALSE( turn_redraw_due( slow_frame_finished + 1, slow_frame_finished, 0, 160'000, true ) );

    world_redraw_request pending;
    CHECK_FALSE( pending.consume() );
    pending.request();
    pending.request();
    CHECK( pending.consume() );
    CHECK_FALSE( pending.consume() );
    pending.request();
    pending.satisfied(); // A normal scene publication already drew it.
    CHECK_FALSE( pending.consume() );
}

TEST_CASE( "mode_settings_shortcuts_accept_classic_and_modern_key_events", "[fp3d][input]" )
{
    for( const int number : { 5, 6 } ) {
        const int sdl_key = number == 5 ? SDLK_F5 : SDLK_F6;
        CHECK( fp3d_input::is_mode_settings_key( input_event( sdl_key, input_event_t::keyboard_code ) ) );
        CHECK( fp3d_input::is_mode_settings_key( input_event( KEY_F( number ), input_event_t::keyboard_char ) ) );
        CHECK_FALSE( fp3d_input::is_mode_settings_key( input_event( KEY_F( number ), input_event_t::mouse ) ) );
    }
    CHECK_FALSE( fp3d_input::is_mode_settings_key( input_event( SDLK_F4, input_event_t::keyboard_code ) ) );
    CHECK_FALSE( fp3d_input::is_mode_settings_key( input_event( '?', input_event_t::keyboard_char ) ) );
    CHECK_FALSE( fp3d_input::is_mode_settings_key( input_event() ) );
}

TEST_CASE( "help_shows_physical_keys_even_in_character_input_mode", "[guide_keys]" )
{
    restore_on_out_of_scope restore_manager( inp_mngr );
    restore_on_out_of_scope restore_keycode_mode( keycode_mode );
    inp_mngr = input_manager();
    inp_mngr.init();
    for( const bool physical : { false, true } ) {
        keycode_mode = physical;
        for( const auto &category : { "MODERN_2D", "FP3D", "DEFAULTMODE" } ) {
            const std::string action = std::string( category ) == "DEFAULTMODE" ? "inventory" : "FP3D_INTERACT";
            const auto &events = inp_mngr.get_input_for_action( action, category );
            REQUIRE_FALSE( events.empty() );
            const auto label = survival_guide::binding_text( category, action );
            CHECK( label.find( events.front().long_description() ) != std::string::npos );
        }
    }
}

TEST_CASE( "classic_realtime_menus_own_navigation_until_release", "[fp3d][input][classic_pickup]" )
{
    using fp3d_input::mode;
    restore_on_out_of_scope restore_manager( inp_mngr );
    inp_mngr = input_manager();
    inp_mngr.init();
    fp3d_input::movement_keys local;
    fp3d_input::movement_keys guest;
    std::set<int> down;
    const auto held = [&]( int key ) { return down.count( key ) != 0; };
    const auto motion = [&]( fp3d_input::movement_keys &keys, bool menu ) {
        return keys.resolve( mode::original_2d, 90, held, false, false, menu );
    };
    input_context inventory( "INVENTORY" );
    inventory.register_action( "UP" );
    inventory.register_action( "DOWN" );
    for( const int key : { SDLK_UP, SDLK_DOWN, SDLK_LEFT, SDLK_RIGHT, SDLK_H, SDLK_J, SDLK_K,
                           SDLK_L, SDLK_KP_1, SDLK_KP_8, SDLK_9 } ) {
        CAPTURE( key );
        down = { key };
        const auto world = motion( local, false );
        REQUIRE( ( world.x || world.y ) );
        const auto list = motion( local, true );
        CHECK( list.x == 0 );
        CHECK( list.y == 0 );
        if( key == SDLK_UP || key == SDLK_DOWN || key == SDLK_J || key == SDLK_K ) {
            const input_event event( key, input_event_t::keyboard_code );
            CHECK( inventory.input_to_action( event ) == ( world.y > 0 ? "DOWN" : "UP" ) );
        }
        // One player's input capture never stops another player walking.
        CHECK( motion( guest, false ).x == world.x );
        CHECK( motion( guest, false ).y == world.y );
        CHECK( motion( local, false ).x == 0 );
        CHECK( motion( local, false ).y == 0 );
        down.clear();
        motion( local, false );
        down.insert( key );
        CHECK( motion( local, false ).x == world.x );
        CHECK( motion( local, false ).y == world.y );
    }
    down = { SDLK_DOWN, SDLK_J, SDLK_SPACE };
    CHECK( motion( guest, true ).brake );
    down.erase( SDLK_SPACE );
    CHECK_FALSE( motion( guest, true ).brake );
    down = { SDLK_J, SDLK_RIGHT };
    const auto fresh = motion( guest, false );
    CHECK( fresh.x == 1 );
    CHECK( fresh.y == 0 );
    down = { SDLK_W };
    for( const auto modern : { mode::modern_2d, mode::first_person_3d } ) {
        CHECK( local.resolve( modern, 90, held, false, false, true ).y == -1 );
    }
}

TEST_CASE( "realtime_movement_reads_physical_bindings_in_character_input_mode",
           "[fp3d][input][realtime_input]" )
{
    using fp3d_input::mode;
    restore_on_out_of_scope restore_manager( inp_mngr );
    restore_on_out_of_scope restore_keycode_mode( keycode_mode );
    inp_mngr = input_manager();
    inp_mngr.init();
    keycode_mode = false;
    REQUIRE_FALSE( is_keycode_mode_supported() );

    const auto diagonal = []( int key ) { return key == SDLK_W || key == SDLK_D; };
    const auto classic = []( int pressed ) {
        return fp3d_input::resolve_realtime_movement( mode::original_2d, 90,
        [pressed]( int key ) { return pressed == key; }, false, false );
    };
    CHECK( classic( SDLK_W ).y == 0 );
    CHECK( classic( SDLK_D ).x == 0 );
    CHECK( classic( SDLK_UP ).y == -1 );
    CHECK( classic( SDLK_9 ).x == 1 );
    CHECK( classic( SDLK_9 ).y == -1 );
    CHECK( classic( SDLK_KP_1 ).x == -1 );
    CHECK( classic( SDLK_KP_1 ).y == 1 );
    CHECK( classic( SDLK_RIGHT ).heading_degrees == 0 );
    const auto walking = fp3d_input::resolve_realtime_movement( mode::modern_2d, 90, diagonal, false,
                         false );
    CHECK( walking.x == 1 );
    CHECK( walking.y == -1 );
    CHECK( walking.heading_degrees == 0 );

    const auto reverse = []( int key ) { return key == SDLK_S || key == SDLK_A || key == SDLK_SPACE; };
    const auto running = fp3d_input::resolve_realtime_movement( mode::first_person_3d, 90, reverse,
                         true, false );
    CHECK( running.x == -1 );
    CHECK( running.y == 1 );
    CHECK( running.heading_degrees == 90 );
    CHECK( running.stance == realtime::movement_stance::run );
    CHECK( running.brake );

    const auto north = []( int key ) { return key == SDLK_W; };
    const auto crouching = fp3d_input::resolve_realtime_movement( mode::modern_2d, 0, north, false,
                           true );
    CHECK( crouching.x == 0 );
    CHECK( crouching.y == -1 );
    CHECK( crouching.stance == realtime::movement_stance::crouch );
}

TEST_CASE( "flight_controls_share_the_vertical_bindings_with_guests", "[realtime_transport][input]" )
{
    restore_on_out_of_scope restore_manager( inp_mngr );
    inp_mngr = input_manager();
    inp_mngr.init();
    input_context bindings( "DEFAULTMODE", keyboard_mode::keycode );
    for( const auto action : { ACTION_MOVE_UP, ACTION_MOVE_DOWN } ) {
        const int key = action == ACTION_MOVE_UP ? SDLK_PAGEUP : SDLK_PAGEDOWN;
        const auto id = action_ident( action );
        bindings.register_action( id );
        CHECK( bindings.input_to_action( input_event( key, input_event_t::keyboard_code ) ) == id );
        CHECK( fp3d_input::match_peer_shortcut( "DEFAULTMODE", id, SDL_KMOD_NONE,
                                                [key]( int pressed ) { return key == pressed; } ) == key );
    }
}

TEST_CASE( "fp3d_three_modes_keep_2d_movement_independent", "[fp3d][input]" )
{
    restore_on_out_of_scope restore_manager( inp_mngr );
    inp_mngr = input_manager();
    inp_mngr.init();
    using fp3d_input::mode;
    CHECK( fp3d_input::next_mode( mode::original_2d ) == mode::modern_2d );
    CHECK( fp3d_input::next_mode( mode::modern_2d ) == mode::first_person_3d );
    CHECK( fp3d_input::next_mode( mode::first_person_3d ) == mode::original_2d );
    auto original = get_default_mode_input_context();
    const input_event nearby( { keymod_t::shift }, SDLK_V, input_event_t::keyboard_code );
    CHECK( original.input_to_action( nearby ) == action_ident( ACTION_LIST_ITEMS ) );
    CHECK( fp3d_input::match_peer_shortcut( "DEFAULTMODE", action_ident( ACTION_LIST_ITEMS ),
                                            SDL_KMOD_LSHIFT, []( int key ) { return key == SDLK_V; } ) == SDLK_V );
    const input_event inventory( SDLK_I, input_event_t::keyboard_code );
    CHECK( original.input_to_action( inventory ) == action_ident( ACTION_INVENTORY ) );
    CHECK( fp3d_input::match_peer_shortcut( "DEFAULTMODE", action_ident( ACTION_INVENTORY ),
                                            SDL_KMOD_NONE, []( int key ) { return key == SDLK_I; } ) == SDLK_I );
    for( const auto profile : { mode::original_2d, mode::modern_2d, mode::first_person_3d } ) {
        CHECK( fp3d_input::resolve( profile, inventory, 0 ).empty() );
        CHECK( fp3d_input::resolve( profile, inventory, 0, true ).empty() );
    }
    const auto original_w = original.input_to_action( input_event( 'w', input_event_t::keyboard_code ) );
    const input_event tab( SDLK_TAB, input_event_t::keyboard_code );
    CHECK( fp3d_input::resolve( mode::modern_2d, tab, 0 ) == "FP3D_PANEL" );
    CHECK( fp3d_input::resolve( mode::first_person_3d, tab, 0 ) == "FP3D_PANEL" );
    CHECK( fp3d_input::resolve( mode::original_2d, tab, 0 ).empty() );
    for( const auto &entry : {
             std::pair{ SDLK_SPACE, ACTION_PAUSE },
             std::pair{ SDLK_LSHIFT, ACTION_TOGGLE_RUN },
             std::pair{ SDLK_RSHIFT, ACTION_TOGGLE_RUN }
         } ) {
        const input_event key( entry.first, input_event_t::keyboard_code );
        const auto action = action_ident( entry.second );
        CHECK( fp3d_input::resolve( mode::modern_2d, key, 0 ) == action );
        CHECK( original.is_registered_action( action ) );
        CHECK( fp3d_input::resolve( mode::original_2d, key, 0 ).empty() );
    }
    CHECK( fp3d_input::resolve( mode::first_person_3d,
                                input_event( SDLK_RSHIFT, input_event_t::keyboard_code ), 0 ).empty() );
    for( const auto &entry : {
             std::pair{ 'w', tripoint_rel_ms::north },
             std::pair{ 's', tripoint_rel_ms::south },
             std::pair{ 'a', tripoint_rel_ms::west },
             std::pair{ 'd', tripoint_rel_ms::east }
         } ) {
        const input_event key( entry.first, input_event_t::keyboard_code );
        for( int yaw : { 0, 45, 90, 180, 270 } ) {
            CHECK( fp3d_input::resolve( mode::modern_2d, key, yaw ) ==
                   action_ident( get_movement_action_from_delta( entry.second, iso_rotate::yes ) ) );
            CHECK( fp3d_input::resolve( mode::original_2d, key, yaw ).empty() );
        }
    }
    CHECK( fp3d_input::resolve( mode::modern_2d,
                                input_event( 'e', input_event_t::keyboard_code ), 0 ).empty() );
    CHECK( fp3d_input::resolve( mode::modern_2d,
                                input_event( MouseInput::LeftButtonPressed, input_event_t::mouse ), 0 ).empty() );
    input_context menu( "PICKUP" );
    menu.register_action( "CONFIRM" );
    CHECK( menu.input_to_action( input_event( 'w', input_event_t::keyboard_code ) ) == "ERROR" );
    CHECK( !fp3d_input::resolve( mode::first_person_3d,
                                 input_event( 'w', input_event_t::keyboard_code ), 0 ).empty() );
    CHECK( original.input_to_action( input_event( 'w', input_event_t::keyboard_code ) ) == original_w );
}

TEST_CASE( "modern 2D zoom moves by fine reversible steps without wrapping",
           "[fp3d][modern_2d_zoom]" )
{
    CHECK( modern_2d_zoom_step( 16, true ) == 18 );
    CHECK( modern_2d_zoom_step( 16, false ) == 14 );
    CHECK( modern_2d_zoom_step( 64, true ) > 64 );
    CHECK( modern_2d_zoom_step( 4, false ) == 4 );
    CHECK( modern_2d_zoom_step( 192, true ) == 192 );
    int scale = 4;
    int changes = 0;
    for( ; changes < 100 && scale < 192; ++changes ) {
        const int next = modern_2d_zoom_step( scale, true );
        REQUIRE( next > scale );
        CHECK( modern_2d_zoom_step( next, false ) == scale );
        scale = next;
    }
    CHECK( scale == 192 );
    CHECK( changes >= 30 );
}

TEST_CASE( "modern_2d_wheel_zooms_only_in_the_modern_profile", "[fp3d][modern_2d_zoom]" )
{
    restore_on_out_of_scope restore_manager( inp_mngr );
    inp_mngr = input_manager();
    inp_mngr.init();
    using fp3d_input::mode;
    const auto gameplay = get_default_mode_input_context();
    for( const auto &entry : {
             std::pair{ MouseInput::ScrollWheelUp, ACTION_ZOOM_IN },
             std::pair{ MouseInput::ScrollWheelDown, ACTION_ZOOM_OUT }
         } ) {
        const input_event wheel( entry.first, input_event_t::mouse );
        const auto action = action_ident( entry.second );
        CHECK( fp3d_input::resolve( mode::modern_2d, wheel, 0 ) == action );
        CHECK( fp3d_input::resolve( mode::modern_2d, wheel, 0, true ) == action );
        CHECK( fp3d_input::resolve( mode::original_2d, wheel, 0 ).empty() );
        CHECK( fp3d_input::resolve( mode::first_person_3d, wheel, 0 ) != action );
        CHECK( gameplay.is_registered_action( action ) );
        CHECK( gameplay.input_to_action( wheel ) != action );
    }
}

TEST_CASE( "classic gameplay bindings list native actions separately from both modern editors",
           "[fp3d][input][realtime_classic_bindings]" )
{
    auto classic = get_default_mode_input_context();
    auto modern2d = fp3d_input::modern_2d_context();
    auto modern3d = fp3d_input::context();
    for( const std::string action : { "UP", "open", "wield", "HELP_KEYBINDINGS" } ) {
        CAPTURE( action );
        CHECK( classic.is_registered_action( action ) );
    }
    CHECK_FALSE( classic.is_registered_action( "MODERN_2D_NORTH" ) );
    CHECK_FALSE( classic.is_registered_action( "FP3D_FORWARD" ) );
    CHECK( modern2d.is_registered_action( "MODERN_2D_NORTH" ) );
    CHECK_FALSE( modern2d.is_registered_action( "wield" ) );
    CHECK( modern3d.is_registered_action( "FP3D_FORWARD" ) );
    CHECK_FALSE( modern3d.is_registered_action( "wield" ) );
}

TEST_CASE( "fp3d_control_profiles_are_independent_and_rebindable", "[fp3d][input]" )
{
    restore_on_out_of_scope restore_manager( inp_mngr );
    inp_mngr = input_manager();
    inp_mngr.init();
    auto original = get_default_mode_input_context();
    const auto wield_keys = inp_mngr.get_input_for_action( "wield", "DEFAULTMODE" );
    const input_event w( 'w', input_event_t::keyboard_code );
    const input_event r( 'r', input_event_t::keyboard_code );
    const auto original_w = original.input_to_action( w );
    REQUIRE( original_w != "ERROR" );
    REQUIRE_FALSE( original.is_registered_action( "FP3D_FORWARD" ) );
    auto profile = fp3d_input::context();
    CHECK( profile.is_registered_action( "FP3D_FORWARD" ) );
    const input_event map_key( 'm', input_event_t::keyboard_code );
    const auto original_map = original.input_to_action( map_key );
    CHECK( fp3d_input::resolve( fp3d_input::mode::first_person_3d, map_key, 0 ) == "FP3D_MAP" );
    CHECK( original.input_to_action( map_key ) == original_map );
    CHECK( fp3d_input::resolve( fp3d_input::mode::original_2d, map_key, 0 ).empty() );
    CHECK( fp3d_input::resolve( fp3d_input::mode::original_2d, w, 0 ).empty() );
    for( const int yaw : {
             0, 45, 90, 135, 180, 225, 270, 315
         } ) {
        const auto action = fp3d_input::resolve( fp3d_input::mode::first_person_3d, w, yaw );
        CHECK( !action.empty() );
        CHECK( original.is_registered_action( action ) );
        const auto opposite = fp3d_input::resolve( fp3d_input::mode::first_person_3d,
                              input_event( 's', input_event_t::keyboard_code ), yaw );
        CHECK( action != opposite );
    }
    CHECK( fp3d_input::resolve( fp3d_input::mode::first_person_3d,
                                input_event( static_cast<int>( keycode::f6 ), input_event_t::keyboard_code ), 0 ) ==
           action_ident( ACTION_KEYBINDINGS ) );
    // A native menu still owns its own input context, even with matching keys.
    input_context menu( "PICKUP" );
    menu.register_action( "CONFIRM" );
    CHECK( menu.input_to_action( w ) == "ERROR" );
    // Load a saved profile through the native preferences loader. Keep this
    // isolated test user's previous file intact, including on failed checks.
    const auto preferences = PATH_INFO::user_keybindings().generic_u8string();
    const bool existed = std::filesystem::exists( preferences );
    std::ifstream previous( preferences, std::ios::binary );
    const std::string previous_text( ( std::istreambuf_iterator<char>( previous ) ), {} );
    previous.close();
    on_out_of_scope restore_preferences( [&]() {
        if( existed ) {
            std::ofstream( preferences, std::ios::binary ) << previous_text;
        } else {
            std::filesystem::remove( preferences );
        }
    } );
    std::filesystem::create_directories( std::filesystem::path( preferences ).parent_path() );
    std::ofstream( preferences ) << R"([{"id":"FP3D_FORWARD","category":"FP3D","version":3,
        "bindings":[{"input_method":"keyboard_code","key":"r"}]},
        {"id":"MODERN_2D_NORTH","category":"MODERN_2D","version":3,
        "bindings":[{"input_method":"keyboard_code","key":"z"}]},
        {"id":"MODERN_2D_RUN","category":"MODERN_2D","version":3,
        "bindings":[{"input_method":"keyboard_code","key":"x"}]},
        {"id":"FP3D_PANEL","category":"MODERN_2D","version":3,
        "bindings":[{"input_method":"keyboard_code","key":"p","mod":["ctrl"]}]},
        {"id":"MODERN_2D_ZOOM_IN","category":"MODERN_2D","version":3,
        "bindings":[{"input_method":"mouse","key":"SCROLL_DOWN"},{"input_method":"keyboard_code","key":"k"}]},
        {"id":"MODERN_2D_ZOOM_OUT","category":"MODERN_2D","version":3,"bindings":[]}])";
    inp_mngr = input_manager();
    inp_mngr.init();
    CHECK( fp3d_input::resolve( fp3d_input::mode::modern_2d, w, 0 ).empty() );
    CHECK( fp3d_input::resolve( fp3d_input::mode::modern_2d,
                                input_event( 'z', input_event_t::keyboard_code ), 0 ) ==
           action_ident( get_movement_action_from_delta( tripoint_rel_ms::north, iso_rotate::yes ) ) );
    const auto key_p = []( int key ) { return key == SDLK_P; };
    const auto key_tab = []( int key ) { return key == SDLK_TAB; };
    CHECK( fp3d_input::match_peer_shortcut( "MODERN_2D", "FP3D_PANEL", SDL_KMOD_CTRL,
                                            key_p ) == SDLK_P );
    CHECK_FALSE( fp3d_input::match_peer_shortcut( "MODERN_2D", "FP3D_PANEL", SDL_KMOD_NONE,
                                                  key_p ) );
    CHECK_FALSE( fp3d_input::match_peer_shortcut( "MODERN_2D", "FP3D_PANEL", SDL_KMOD_NONE,
                                                  key_tab ) );
    const input_event scroll_down( MouseInput::ScrollWheelDown, input_event_t::mouse );
    const input_event scroll_up( MouseInput::ScrollWheelUp, input_event_t::mouse );
    CHECK( fp3d_input::resolve( fp3d_input::mode::modern_2d, scroll_down, 0 ) ==
           action_ident( ACTION_ZOOM_IN ) );
    CHECK( fp3d_input::resolve( fp3d_input::mode::modern_2d, scroll_up, 0 ).empty() );
    CHECK( fp3d_input::match_peer_shortcut( "MODERN_2D", "MODERN_2D_ZOOM_IN", SDL_KMOD_NONE,
    []( int key ) {
        return key == SDLK_K;
    } ) == SDLK_K );
    CHECK( fp3d_input::match_peer_shortcut( "FP3D", "FP3D_PANEL", SDL_KMOD_NONE,
                                            key_tab ) == SDLK_TAB );
    CHECK( fp3d_input::match_peer_shortcut( "FP3D", "FP3D_RUN", SDL_KMOD_LSHIFT,
                                            []( int key ) { return key == SDLK_LSHIFT; } ) == SDLK_LSHIFT );
    const auto new_north = []( int key ) { return key == SDLK_Z; };
    const auto old_north = []( int key ) { return key == SDLK_W; };
    CHECK( fp3d_input::resolve_realtime_movement( fp3d_input::mode::modern_2d, 0, new_north,
            false, false ).y == -1 );
    CHECK( fp3d_input::resolve_realtime_movement( fp3d_input::mode::modern_2d, 0, old_north,
            false, false ).y == 0 );
    CHECK( fp3d_input::resolve( fp3d_input::mode::first_person_3d, w, 0 ).empty() );
    CHECK( !fp3d_input::resolve( fp3d_input::mode::first_person_3d, r, 0 ).empty() );
    CHECK( original.input_to_action( w ) == original_w );
    CHECK( inp_mngr.get_input_for_action( "wield", "DEFAULTMODE" ) == wield_keys );
    CHECK( fp3d_input::resolve( fp3d_input::mode::original_2d, r, 0 ).empty() );
    const input_event tab( SDLK_TAB, input_event_t::keyboard_code );
    input_event panel_key( 'p', input_event_t::keyboard_code );
    panel_key.modifiers.insert( keymod_t::ctrl );
    CHECK( fp3d_input::resolve( fp3d_input::mode::modern_2d, panel_key, 0 ) == "FP3D_PANEL" );
    CHECK( fp3d_input::resolve( fp3d_input::mode::modern_2d, tab, 0 ).empty() );
    CHECK( fp3d_input::resolve( fp3d_input::mode::first_person_3d, tab, 0 ) == "FP3D_PANEL" );
    CHECK( fp3d_input::resolve( fp3d_input::mode::original_2d, panel_key, 0 ).empty() );
    const input_event shift( SDLK_LSHIFT, input_event_t::keyboard_code );
    const input_event run_key( 'x', input_event_t::keyboard_code );
    CHECK( fp3d_input::resolve( fp3d_input::mode::modern_2d, run_key, 0 ) ==
           action_ident( ACTION_TOGGLE_RUN ) );
    CHECK( fp3d_input::resolve( fp3d_input::mode::modern_2d, shift, 0 ).empty() );
    CHECK( fp3d_input::resolve( fp3d_input::mode::first_person_3d, shift, 0 ) ==
           action_ident( ACTION_TOGGLE_RUN ) );
}

TEST_CASE( "modern_reload_tap_hold_and_cancel", "[fp3d_reload_wheel][input]" )
{
    using namespace fp3d_input;
    const input_event r( 'r', input_event_t::keyboard_code );
    CHECK( resolve( mode::original_2d, r, 0 ).empty() );
    gestures classic;
    CHECK_FALSE( classic.event( r, true, 0, mode::original_2d ) );
    CHECK( classic.poll( 500 ).empty() );
    CHECK( get_default_mode_input_context().is_registered_action( "FP3D_RELOAD_LONG" ) );
    for( const auto profile : { mode::modern_2d, mode::first_person_3d } ) {
        gestures input;
        input.set_hold_delay( 300 );
        REQUIRE( input.event( r, true, 100, profile ) );
        CHECK( input.poll( 399 ).empty() );
        REQUIRE( input.event( r, false, 399, profile ) );
        CHECK( input.poll( 399 ) == action_ident( ACTION_RELOAD_WIELDED ) );
        REQUIRE( input.event( r, true, 500, profile ) );
        REQUIRE( input.event( r, true, 720, profile ) );
        CHECK( input.poll( 800 ) == "FP3D_RELOAD_LONG" );
        CHECK( input.poll( 1200 ).empty() );
        REQUIRE( input.event( r, false, 1250, profile ) );
        CHECK( input.poll( 1250 ).empty() );
        REQUIRE( input.event( r, true, 1500, profile ) );
        REQUIRE( input.event( r, false, 1800, profile ) );
        CHECK( input.poll( 1900 ) == "FP3D_RELOAD_LONG" );
        REQUIRE( input.event( r, true, 2000, profile ) );
        input.cancel();
        CHECK_FALSE( input.event( r, false, 2100, profile ) );
        CHECK( input.poll( 2400 ).empty() );
    }
}

TEST_CASE( "fp3d_gestures_classify_once_and_cancel_without_world_ticks", "[fp3d][input]" )
{
    fp3d_input::gestures input;
    const input_event e( 'e', input_event_t::keyboard_code );
    const input_event f( 'f', input_event_t::keyboard_code );
    const input_event attack( MouseInput::LeftButtonPressed, input_event_t::mouse );
    REQUIRE( input.event( e, true, 100 ) );
    CHECK( input.poll( 200 ).empty() );
    REQUIRE( input.event( e, false, 220 ) );
    CHECK( input.poll( 220 ) == "FP3D_INTERACT" );
    CHECK( input.poll( 800 ).empty() );
    REQUIRE( input.event( f, true, 1000 ) );
    REQUIRE( input.event( f, true, 1200 ) ); // OS repeat must not reset the hold.
    CHECK( input.poll( 1250 ) == "FP3D_PICKUP_LONG" );
    REQUIRE( input.event( f, false, 1300 ) );
    CHECK( input.poll( 1300 ).empty() );
    REQUIRE( input.event( attack, true, 2000 ) );
    CHECK( input.poll( 2000 ) == "FP3D_ATTACK" );
    REQUIRE( input.event( attack, true, 2050 ) );
    CHECK( input.poll( 2050 ).empty() );
    CHECK( input.poll( 2250 ) == "FP3D_ATTACK" );
    CHECK( input.poll( 2251 ).empty() );
    CHECK( input.poll( 2499 ).empty() );
    CHECK( input.poll( 2500 ) == "FP3D_ATTACK" );
    input.cancel();
    CHECK( input.poll( 3000 ).empty() );
    CHECK_FALSE( input.event( attack, false, 3000 ) );
    for( const auto &entry : {
             std::pair{ 'r', ACTION_RELOAD_WIELDED },
             std::pair{ ' ', ACTION_PAUSE }
         } ) {
        CHECK( fp3d_input::resolve( fp3d_input::mode::first_person_3d,
                                    input_event( entry.first, input_event_t::keyboard_code ), 0 ) == action_ident( entry.second ) );
    }
    for( const int yaw : {
             0, 45, 90, 180, 270
         } ) {
        CHECK( fp3d_input::resolve( fp3d_input::mode::first_person_3d,
                                    input_event( 'w', input_event_t::keyboard_code ), yaw, true ) ==
               action_ident( get_movement_action_from_delta( tripoint_rel_ms::north, iso_rotate::no ) ) );
    }
}

TEST_CASE( "modern_control_profiles_bind_crouch_and_prone", "[fp3d_posture_keys]" )
{
    const input_event c( 'c', input_event_t::keyboard_code );
    const input_event z( 'z', input_event_t::keyboard_code );
    for( const auto profile : { fp3d_input::mode::modern_2d, fp3d_input::mode::first_person_3d } ) {
        CHECK( fp3d_input::resolve( profile, c, 0.f ) == action_ident( ACTION_TOGGLE_CROUCH ) );
        CHECK( fp3d_input::resolve( profile, z, 0.f ) == action_ident( ACTION_TOGGLE_PRONE ) );
        fp3d_input::gestures gestures;
        REQUIRE( gestures.event( z, true, 0, profile ) );
        CHECK( gestures.poll( 0 ) == action_ident( ACTION_TOGGLE_PRONE ) );
        CHECK( gestures.event( z, true, 10, profile ) );
        CHECK( gestures.poll( 10 ).empty() );
        CHECK( gestures.event( z, false, 20, profile ) );
        CHECK( gestures.poll( 20 ).empty() );
    }
    CHECK( fp3d_input::resolve( fp3d_input::mode::original_2d, c, 0.f ).empty() );
    CHECK( fp3d_input::resolve( fp3d_input::mode::original_2d, z, 0.f ).empty() );
}

TEST_CASE( "modern_control_profiles_bind_fire_mode", "[fp3d_fire_mode]" )
{
    const input_event b( 'b', input_event_t::keyboard_code );
    CHECK( fp3d_input::modern_2d_context().input_to_action( b ) == "FP3D_FIRE_MODE" );
    CHECK( fp3d_input::context().input_to_action( b ) == "FP3D_FIRE_MODE" );
    for( const auto profile : { fp3d_input::mode::modern_2d, fp3d_input::mode::first_person_3d } ) {
        CHECK( fp3d_input::resolve( profile, b, 0.f ) == action_ident( ACTION_SELECT_FIRE_MODE ) );
        input_event ctrl_b = b;
        ctrl_b.modifiers.insert( keymod_t::ctrl );
        CHECK( fp3d_input::resolve( profile, ctrl_b, 0.f ) != action_ident( ACTION_SELECT_FIRE_MODE ) );
    }
    CHECK( fp3d_input::resolve( fp3d_input::mode::original_2d, b, 0.f ).empty() );
}

TEST_CASE( "fp3d_hotbar_and_modifier_commands_are_independent", "[fp3d][input]" )
{
    INFO( "modifier name code=" << inp_mngr.get_keycode( input_event_t::keyboard_code,
            "LEFT_SHIFT" ) << " SDL=" << SDLK_LSHIFT );
    for( const auto &binding : inp_mngr.get_input_for_action( "FP3D_RUN", "FP3D" ) ) {
        INFO( "run binding=" << binding.get_first_input() );
        CHECK( binding.get_first_input() == SDLK_LSHIFT );
    }
    fp3d_input::gestures input;
    CHECK( input.event( input_event( SDLK_LSHIFT, input_event_t::keyboard_code ), true, 0 ) );
    CHECK( input.poll( 0 ) == action_ident( ACTION_TOGGLE_RUN ) );
    input.cancel();
    const auto &crouch_bindings = inp_mngr.get_input_for_action( "FP3D_CROUCH", "FP3D" );
    REQUIRE_FALSE( crouch_bindings.empty() );
    CHECK( input.event( crouch_bindings.front(), true, 0 ) );
    CHECK( input.poll( 0 ) == action_ident( ACTION_TOGGLE_CROUCH ) );
    input.cancel();
    CHECK( input.event( input_event( SDLK_LALT, input_event_t::keyboard_code ), true, 0 ) );
    CHECK( input.expanded_hud() );
    CHECK( input.poll( 1000 ).empty() );
    input.cancel();
    CHECK_FALSE( input.expanded_hud() );
    CHECK( fp3d_input::resolve( fp3d_input::mode::first_person_3d,
                                input_event( '1', input_event_t::keyboard_code ), 0 ) == "FP3D_SLOT_1" );
    // A lone Shift press resolves to the native run toggle in the 3D profile.
    // The compositor feeds such modifier presses to the gesture queue itself,
    // because the SDL bridge drops them before they reach the dispatcher.
    CHECK( fp3d_input::resolve( fp3d_input::mode::first_person_3d,
                                input_event( SDLK_LSHIFT, input_event_t::keyboard_code ), 0 ) ==
           action_ident( ACTION_TOGGLE_RUN ) );
    CHECK( fp3d_input::resolve( fp3d_input::mode::first_person_3d,
                                input_event( SDLK_LALT, input_event_t::keyboard_code ), 0 ).empty() );
    CHECK( fp3d_input::resolve( fp3d_input::mode::first_person_3d,
                                input_event( MouseInput::ScrollWheelUp, input_event_t::mouse ), 0 ) == "FP3D_SLOT_PREV" );
    CHECK( fp3d_input::resolve( fp3d_input::mode::first_person_3d,
                                input_event( MouseInput::ScrollWheelDown, input_event_t::mouse ), 0 ) == "FP3D_SLOT_NEXT" );
    CHECK( fp3d_input::resolve( fp3d_input::mode::original_2d,
                                input_event( '1', input_event_t::keyboard_code ), 0 ).empty() );
}

TEST_CASE( "modern_turn_inspection_respects_profiles_and_real_time", "[fp3d][turn_inspect]" )
{
    restore_on_out_of_scope restore_manager( inp_mngr );
    inp_mngr = input_manager();
    inp_mngr.init();
    using fp3d_input::mode;
    const input_event look( SDLK_X, input_event_t::keyboard_code );
    const input_event nearby( SDLK_V, input_event_t::keyboard_code );
    const input_event shifted( { keymod_t::shift }, SDLK_V, input_event_t::keyboard_code );
    const input_event insert( { keymod_t::alt }, SDLK_V, input_event_t::keyboard_code );
    const input_event paste( { keymod_t::ctrl }, SDLK_V, input_event_t::keyboard_code );
    const auto original = get_default_mode_input_context();
    CHECK( original.input_to_action( look ) == "look" );
    CHECK( original.input_to_action( nearby ) == "insert" );
    CHECK( original.input_to_action( shifted ) == "listitems" );
    CHECK( fp3d_input::resolve( mode::original_2d, nearby, 0 ).empty() );
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    on_out_of_scope restore_tracker( [&] { tracker.set_continuous_projection( previous ); } );
    tracker.set_continuous_projection( false );
    for( const auto profile : { mode::modern_2d, mode::first_person_3d } ) {
        for( const bool driving : { false, true } ) {
            CHECK( fp3d_input::resolve( profile, look, 90, driving ) == "look" );
            CHECK( fp3d_input::resolve( profile, nearby, 90, driving ) == "listitems" );
            CHECK( fp3d_input::resolve( profile, insert, 90, driving ) == "insert" );
            CHECK( fp3d_input::resolve( profile, paste, 90, driving ).empty() );
            CHECK( fp3d_input::resolve( profile, shifted, 90, driving ).empty() );
        }
        CHECK( fp3d_input::resolve( profile, input_event( 'v', input_event_t::keyboard_char ), 0 ) ==
               "listitems" );
    }
    if( fp3d_compositor::requested() ) {
        const auto previous_mode = fp3d_compositor::controls();
        on_out_of_scope restore_controls( [&]() {
            fp3d_compositor::apply_modes( previous_mode == mode::first_person_3d,
                                          previous_mode != mode::original_2d );
        } );
        input_context inspection( "LOOK" );
        inspection.register_action( "LIST_ITEMS" );
        const input_event inside( 'v', input_event_t::keyboard_char );
        fp3d_compositor::apply_modes( false, false );
        CHECK( inspection.input_to_action( inside ) != "LIST_ITEMS" );
        CHECK( inspection.input_to_action( shifted ) == "LIST_ITEMS" );
        fp3d_compositor::apply_modes( false, true );
        CHECK( inspection.input_to_action( inside ) == "LIST_ITEMS" );
        CHECK( inspection.input_to_action( nearby ) == "LIST_ITEMS" );
        CHECK( inspection.input_to_action( paste ) != "LIST_ITEMS" );
        tracker.set_continuous_projection( true );
        CHECK( inspection.input_to_action( inside ) != "LIST_ITEMS" );
        tracker.set_continuous_projection( false );
    }
    {
        // A guest renderer must not open a local map from a peer snapshot.
        using fp3d_multiplayer::peer_view;
        peer_view client;
        restore_on_out_of_scope restore_peer( peer_view::presented );
        peer_view::presented = &client;
        for( const auto profile : { mode::modern_2d, mode::first_person_3d } ) {
            CHECK( fp3d_input::resolve( profile, look, 0 ).empty() );
            CHECK( fp3d_input::resolve( profile, nearby, 0 ).empty() );
        }
    }
    tracker.set_continuous_projection( true );
    for( const auto profile : { mode::modern_2d, mode::first_person_3d } ) {
        CHECK( fp3d_input::resolve( profile, look, 0 ).empty() );
        CHECK( fp3d_input::resolve( profile, nearby, 0 ).empty() );
    }
}

TEST_CASE( "fp3d_map_intent_reaches_the_native_world_dispatcher", "[fp3d][input][map_dispatch]" )
{
    restore_on_out_of_scope restore_manager( inp_mngr );
    inp_mngr = input_manager();
    inp_mngr.init();
    const auto world = get_default_mode_input_context();
    const input_event key( 'm', input_event_t::keyboard_code );
    const auto native = world.input_to_action( key );
    const auto mapped = fp3d_input::resolve( fp3d_input::mode::first_person_3d, key, 0 );
    REQUIRE( mapped == "FP3D_MAP" );
    CHECK( world.is_registered_action( mapped ) );
    CHECK( fp3d_input::resolve( fp3d_input::mode::original_2d, key, 0 ).empty() );
    CHECK( world.input_to_action( key ) == native );
}
#endif
