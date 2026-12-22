#include "fp3d_npc_dialogue.h"

#if defined(_WIN32) && defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <thread>

#include "avatar.h"
#include "calendar.h"
#include "cata_catch.h"
#include "cata_scope_helpers.h"
#include "dialogue.h"
#include "fp3d_compositor.h"
#include "fp3d_dialogue.h"
#include "fp3d_peer_inventory.h"
#include "creature_tracker.h"
#include "realtime_player_simulation.h"
#include "realtime_messages.h"
#include "scent_map.h"
#include "timed_event.h"
#include "fp3d_input.h"
#include "fp3d_ui_language.h"
#include "game.h"
#include "imgui/imgui_impl_sdl3.h"
#include "imgui/imgui_impl_sdlrenderer3.h"
#include "imgui/imgui.h"
#include "imgui/imgui_internal.h"
#include "imgui/imgui_stdlib.h"
#include "item.h"
#include "map.h"
#include "map_helpers.h"
#include "messages.h"
#include "monster.h"
#include "npc.h"
#include "npc_speech.h"
#include "options_helpers.h"
#include "player_helpers.h"
#include "sdl_wrappers.h"
#include "talker.h"
#include "weather.h"
#include "weather_type.h"

TEST_CASE( "fp3d_npc_prompt_soft_wrap_preserves_the_input_and_clipboard",
           "[fp3d][npc_prompt_wrap]" )
{
    ImGuiContext *old_context = ImGui::GetCurrentContext();
    ImGuiContext *context = ImGui::CreateContext();
    const on_out_of_scope restore( [&]() {
        ImGui::DestroyContext( context );
        ImGui::SetCurrentContext( old_context );
    } );
    ImGui::SetCurrentContext( context );
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = ImVec2( 900, 600 );
    io.DeltaTime = 1.f / 60;
    REQUIRE( io.Fonts->AddFontFromFileTTF( "data/font/unifont.ttf", 16.f, nullptr,
                                          io.Fonts->GetGlyphRangesChineseFull() ) );
    unsigned char *pixels = nullptr;
    int width = 0;
    int height = 0;
    io.Fonts->GetTexDataAsAlpha8( &pixels, &width, &height );
    REQUIRE( pixels );
    std::string copied;
    ImGui::GetPlatformIO().Platform_ClipboardUserData = &copied;
    ImGui::GetPlatformIO().Platform_SetClipboardTextFn = []( ImGuiContext *, const char *text ) {
        *static_cast<std::string *>( ImGui::GetPlatformIO().Platform_ClipboardUserData ) = text;
    };

    const std::string original = "A sentence that needs wrapping in a narrow box. "
                                 "中文提示词也要自动折行。\nKeep this manual newline. " +
                                 std::string( 210, 'z' );
    std::string prompt = original;
    ImGuiWindow *field = nullptr;
    ImGuiID id = 0;
    const auto draw = [&]( float field_width, bool focus = false ) {
        ImGui::NewFrame();
        ImGui::SetNextWindowPos( ImVec2( 20, 20 ), ImGuiCond_Always );
        ImGui::SetNextWindowSize( ImVec2( 720, 480 ), ImGuiCond_Always );
        ImGui::Begin( "Prompt QA" );
        id = ImGui::GetID( "##prompt" );
        if( focus ) {
            ImGui::SetKeyboardFocusHere();
        }
        ImGui::InputTextMultiline( "##prompt", &prompt, ImVec2( field_width, 100 ),
                                   ImGuiInputTextFlags_CddaSoftWrap );
        for( ImGuiWindow *window : context->Windows ) {
            if( window->Active && std::string( window->Name ).find( "/##prompt" ) != std::string::npos ) {
                field = window;
            }
        }
        ImGui::End();
        ImGui::Render();
    };
    for( int frame = 0; frame < 3; ++frame ) {
        draw( 145 );
    }
    REQUIRE( field );
    CHECK( field->ScrollMax.y > 50.f );
    for( int frame = 0; frame < 3; ++frame ) {
        draw( 500 );
    }
    CHECK( field->ScrollMax.y < 50.f );
    CHECK( prompt == original );
    draw( 145, true );
    draw( 145 );
    const ImGuiInputTextState *state = ImGui::GetInputTextState( id );
    REQUIRE( state );
    const float narrow = state->SoftWrapWidth;
    draw( 280 );
    CHECK( state->SoftWrapWidth > narrow );
    CHECK( prompt == original );

    io.AddKeyEvent( ImGuiMod_Ctrl, true );
    draw( 145 );
    io.AddKeyEvent( ImGuiKey_A, true );
    draw( 145 );
    io.AddKeyEvent( ImGuiKey_A, false );
    draw( 145 );
    io.AddKeyEvent( ImGuiKey_C, true );
    draw( 145 );
    io.AddKeyEvent( ImGuiKey_C, false );
    io.AddKeyEvent( ImGuiMod_Ctrl, false );
    draw( 145 );
    CHECK( copied == original );

    io.AddInputCharactersUTF8( "内容" );
    draw( 145 );
    CHECK( prompt == "内容" );
}

TEST_CASE( "NPC long term memories are bounded, isolated and opt-in",
           "[fp3d][npc_memory]" )
{
    npc first;
    npc second;
    const character_id player( 10 );
    const character_id other( 11 );
    fp3d_ai_api::settings config;
    CHECK_FALSE( config.includes( fp3d_ai_api::long_term_memory ) );
    fp3d_npc_dialogue::remember_player_event( first, player, "not recorded", config );
    config.context |= 1 << fp3d_ai_api::long_term_memory;
    CHECK( fp3d_npc_dialogue::player_memories( first, player, config ).empty() );
    for( int i = 0; i < 18; ++i ) {
        fp3d_npc_dialogue::remember_player_event( first, player, "promise " + std::to_string( i ),
                config );
    }
    auto memories = fp3d_npc_dialogue::player_memories( first, player, config );
    REQUIRE( memories.size() == 12 );
    CHECK( memories.front() == "promise 17" );
    CHECK( memories.back() == "promise 6" );
    CHECK( fp3d_npc_dialogue::player_memories( first, other, config ).empty() );
    CHECK( fp3d_npc_dialogue::player_memories( second, player, config ).empty() );
    config.context &= ~( 1 << fp3d_ai_api::long_term_memory );
    CHECK( fp3d_npc_dialogue::player_memories( first, player, config ).empty() );
    fp3d_npc_dialogue::remember_player_event( first, player, "disabled", config );
    config.context |= 1 << fp3d_ai_api::long_term_memory;
    CHECK( fp3d_npc_dialogue::player_memories( first, player, config ) == memories );
    fp3d_npc_dialogue::reset();
    CHECK( fp3d_npc_dialogue::player_memories( first, player, config ) == memories );
}

TEST_CASE( "NPC gear observations require sight and exclude personal inventory",
           "[fp3d][npc_equipment]" )
{
    clear_avatar();
    clear_map();
    restore_on_out_of_scope restore_turn( calendar::turn );
    set_time_to_day();
    const scoped_weather_override clear_weather( WEATHER_CLEAR );
    get_weather().update_weather();
    on_out_of_scope cleanup( []() {
        clear_avatar();
        clear_npcs();
    } );

    map &here = get_map();
    avatar &player = get_avatar();
    const tripoint_bub_ms start( 60, 60, 0 );
    player.setpos( here, start );
    npc &observer = spawn_npc( start.xy() + point( 2, 0 ), "test_talker" );
    clear_character( observer );
    // clear_character resets position to (60, 60, 0). Restore the intended LOS fixture.
    observer.setpos( here, start + point( 2, 0 ) );
    REQUIRE( observer.pos_bub( here ) == start + point( 2, 0 ) );
    REQUIRE( player.wear_item( item( itype_id( "backpack" ) ), false ) );
    item held( itype_id( "hammer" ) );
    const std::string held_name = held.type_name( 1, true, false, false );
    REQUIRE( player.wield( held ) );
    const item_location hidden = player.i_add( item( itype_id( "bandages" ) ),
                                 true, nullptr, nullptr, false, false );
    REQUIRE( hidden );
    here.build_map_cache( 0, false );
    const auto visible = fp3d_npc_dialogue::observe_player_equipment( observer, player, here );
    REQUIRE( visible );
    CHECK( visible->wielded == held_name );
    REQUIRE( visible->worn.size() == 1 );
    CHECK( visible->worn.front() == item( itype_id( "backpack" ) ).type_name( 1, true, false, false ) );

    const tripoint_bub_ms middle = start + point::east;
    here.ter_set( middle, ter_str_id( "t_wall" ) );
    here.build_map_cache( 0, false );
    CHECK_FALSE( fp3d_npc_dialogue::observe_player_equipment( observer, player, here ) );
    here.ter_set( middle, ter_str_id( "t_floor" ) );
    here.build_map_cache( 0, false );
    CHECK( fp3d_npc_dialogue::observe_player_equipment( observer, player, here ) );
}

TEST_CASE( "NPC nearby context reports only living creatures it can see",
           "[fp3d][npc_creature_context]" )
{
    clear_avatar();
    clear_map();
    restore_on_out_of_scope restore_turn( calendar::turn );
    set_time_to_day();
    const scoped_weather_override clear_weather( WEATHER_CLEAR );
    get_weather().update_weather();
    on_out_of_scope cleanup( []() {
        clear_avatar();
        clear_creatures();
        clear_npcs();
    } );

    map &here = get_map();
    const tripoint_bub_ms start( 60, 60, 0 );
    get_avatar().setpos( here, start + point::south );
    npc &observer = spawn_npc( start.xy(), "test_talker" );
    clear_character( observer );
    monster &nearby = spawn_test_monster( "mon_zombie", start + point( 2, 0 ) );
    nearby.set_hp( 1 );
    spawn_test_monster( "mon_zombie", start + point( 0, -2 ) );
    here.ter_set( start + point::north, ter_str_id( "t_wall" ) );
    here.build_map_cache( 0, false );

    const auto observed = fp3d_npc_dialogue::observe_nearby_creatures( observer, here, 8 );
    REQUIRE( observed.size() == 1 );
    CHECK( observed.front().name == nearby.disp_name() );
    CHECK( observed.front().distance == 2 );
    CHECK( observed.front().condition == "badly injured" );
    CHECK( fp3d_npc_dialogue::observe_nearby_creatures( observer, here, 1 ).empty() );
    nearby.set_hp( 0 );
    CHECK( fp3d_npc_dialogue::observe_nearby_creatures( observer, here, 8 ).empty() );
}

TEST_CASE( "fp3d_npc_dialogue_loopback", "[.fp3d_npc_dialogue]" )
{
    const char *endpoint = std::getenv( "CDDA_NPC_DIALOGUE_TEST_URL" );
    REQUIRE( endpoint );
    REQUIRE( std::string( endpoint ).rfind( "http://127.0.0.1:", 0 ) == 0 );
    clear_avatar();
    clear_map();
    set_time_to_day();
    restore_on_out_of_scope restore_turn( calendar::turn );
    const scoped_weather_override clear_weather( WEATHER_CLEAR );
    get_weather().update_weather();
    const fp3d_ai_api::settings original = fp3d_ai_api::current();
    on_out_of_scope cleanup( [&]() {
        fp3d_npc_dialogue::reset();
        fp3d_ai_api::save( original );
        clear_avatar();
        clear_npcs();
    } );
    fp3d_ai_api::settings config;
    config.base_url = endpoint;
    config.api_key = "npc-dialogue-test";
    config.model = "fixture";
    config.dialogue_enabled = true;
    config.radius = 14;
    CHECK_FALSE( config.includes( fp3d_ai_api::visible_player_equipment ) );
    CHECK_FALSE( config.includes( fp3d_ai_api::visible_nearby_creatures ) );
    config.context &= ~( 1 << fp3d_ai_api::weather );
    config.context |= ( 1 << fp3d_ai_api::visible_player_equipment ) |
                      ( 1 << fp3d_ai_api::visible_nearby_creatures ) |
                      ( 1 << fp3d_ai_api::long_term_memory );
    config.system_prompt = "NPC AI integration fixture.";
    REQUIRE( fp3d_ai_api::save( config ) );
    REQUIRE( fp3d_ai_api::load() == config );
    REQUIRE( fp3d_ai_api::test_connection( config ).status == fp3d_ai_api::test_status::success );

    static const itype_id backpack( "backpack" );
    static const itype_id water( "water_clean" );
    static const trait_id mind_control( "DEBUG_MIND_CONTROL" );
    avatar &player = get_avatar();
    map &here = get_map();
    player.setpos( here, tripoint_bub_ms( 60, 60, 0 ) );
    player.set_mutation( mind_control );
    REQUIRE( player.wear_item( item( backpack ), false ) );
    npc &speaker = spawn_npc( player.pos_bub().xy() + point::east, "test_talker" );
    clear_character( speaker );
    speaker.set_attitude( NPCATT_NULL );
    REQUIRE( speaker.wear_item( item( backpack ), false ) );
    const item_location stored_water = speaker.i_add( item( water, calendar::turn, 1 ).in_its_container(),
                                       true, nullptr, nullptr, false, false );
    REQUIRE( stored_water );
    here.build_map_cache( 0, false );

    {
        // The native title worker must stay offline even with a configured, enabled API.
        const char *prior = std::getenv( "CDDA_NATIVE_MENU_DEMO" );
        const std::string previous_demo = prior ? prior : "";
        const on_out_of_scope restore_demo( [&]() {
            _putenv_s( "CDDA_NATIVE_MENU_DEMO", previous_demo.c_str() );
        } );
        REQUIRE( _putenv_s( "CDDA_NATIVE_MENU_DEMO", "1" ) == 0 );
        const auto before = fp3d_ai_api::request_log_snapshot();
        CHECK_FALSE( fp3d_npc_dialogue::player_enabled() );
        CHECK_FALSE( fp3d_npc_dialogue::ask( speaker, "Could I have some water?" ) );
        fp3d_npc_dialogue::on_turn();
        CHECK_FALSE( fp3d_npc_dialogue::on_idle() );
        CHECK( fp3d_ai_api::test_connection( config ).status ==
               fp3d_ai_api::test_status::disabled_in_menu_demo );
        const auto after = fp3d_ai_api::request_log_snapshot();
        CHECK( after.requests == before.requests );
        CHECK( after.http_attempts == before.http_attempts );
        CHECK( npc_speech::active().empty() );
    }

    // A single NPC within the configured range can speak without advancing a world turn.
    speaker.setpos( here, player.pos_bub() + tripoint_rel_ms( 12, 0, 0 ) );
    const time_point idle_turn = calendar::turn;
    const int idle_moves = player.get_moves();
    const auto idle_deadline = std::chrono::steady_clock::now() + std::chrono::seconds( 3 );
    while( npc_speech::active().empty() && std::chrono::steady_clock::now() < idle_deadline ) {
        fp3d_npc_dialogue::on_idle();
        std::this_thread::sleep_for( std::chrono::milliseconds( 20 ) );
    }
    REQUIRE( npc_speech::active().size() == 1 );
    CHECK( npc_speech::active().front().text == "It's quiet here." );
    CHECK( calendar::turn == idle_turn );
    CHECK( player.get_moves() == idle_moves );
    fp3d_npc_dialogue::reset();
    speaker.setpos( here, player.pos_bub() + point::east );

    dialogue conversation( get_talker_for( player ), get_talker_for( speaker ) );
    auto gift = fp3d_npc_dialogue::ask( speaker, "Could I have some water?" );
    REQUIRE( gift );
    REQUIRE( gift->gifts.size() == 1 );
    REQUIRE( gift->response.wait_for( std::chrono::seconds( 5 ) ) == std::future_status::ready );
    const auto accepted = fp3d_npc_dialogue::poll( *gift, conversation, speaker );
    REQUIRE( accepted );
    CHECK( accepted->text == "Here's the water." );
    const auto remembered = fp3d_npc_dialogue::player_memories( speaker, player.getID(), config );
    REQUIRE( remembered.size() == 1 );
    CHECK( remembered.front().find( "NPC gave the player a requested supply." ) != std::string::npos );
    CHECK_FALSE( stored_water );
    CHECK( player.charges_of( water ) == 1 );
    CHECK_FALSE( fp3d_npc_dialogue::poll( *gift, conversation, speaker ) );
    CHECK( player.charges_of( water ) == 1 );
    REQUIRE( npc_speech::active().size() == 1 );
    CHECK( npc_speech::active().front().text == accepted->text );
    const auto messages = Messages::recent_messages( 8 );
    CHECK( std::any_of( messages.begin(), messages.end(), [&]( const auto &entry ) {
        return entry.second.find( accepted->text ) != std::string::npos;
    } ) );

    std::this_thread::sleep_for( std::chrono::milliseconds( 2050 ) );
    auto stale = fp3d_npc_dialogue::ask( speaker, "Old request" );
    REQUIRE( stale );
    using fp3d_ai_api::request_kind;
    using fp3d_ai_api::request_log;
    using fp3d_ai_api::test_status;
    request_log waiting = fp3d_ai_api::request_log_snapshot();
    for( int i = 0; waiting.requests < 4 && i < 50; ++i ) {
        std::this_thread::sleep_for( std::chrono::milliseconds( 2 ) );
        waiting = fp3d_ai_api::request_log_snapshot();
    }
    REQUIRE( waiting.requests == 4 );
    REQUIRE_FALSE( waiting.entries.front().status );
    CHECK( waiting.entries.front().kind == request_kind::player_dialogue );
    std::this_thread::sleep_for( std::chrono::milliseconds( 40 ) );
    CHECK( fp3d_ai_api::request_log_snapshot().entries.front().wait_ms > waiting.entries.front().wait_ms );
    fp3d_npc_dialogue::reset();
    REQUIRE( stale->response.wait_for( std::chrono::seconds( 5 ) ) == std::future_status::ready );
    const auto discarded = fp3d_npc_dialogue::poll( *stale, conversation, speaker );
    REQUIRE( discarded );
    CHECK( discarded->text.empty() );
    CHECK( npc_speech::active().empty() );

    static const std::array<point, 5> nearby = { {
            point( 0, 1 ), point( -1, 0 ), point( 0, -1 ), point( 1, 1 ), point( -1, -1 )
        } };
    for( const point &offset : nearby ) {
        npc &neighbor = spawn_npc( player.pos_bub().xy() + offset, "test_talker" );
        clear_character( neighbor );
        neighbor.set_attitude( NPCATT_NULL );
    }
    here.build_map_cache( 0, false );
    static const activity_id wait_activity( "ACT_WAIT" );
    player.activity = player_activity( wait_activity, 100000 );
    fp3d_npc_dialogue::on_turn();
    // Fast-forward past the old turn-based response deadline before the server replies.
    for( int i = 0; i < 90; ++i ) {
        calendar::turn += 1_turns;
        fp3d_npc_dialogue::on_turn();
    }
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds( 3 );
    while( npc_speech::active().empty() && std::chrono::steady_clock::now() < deadline ) {
        std::this_thread::sleep_for( std::chrono::milliseconds( 45 ) );
        calendar::turn += 1_turns;
        fp3d_npc_dialogue::on_turn();
    }
    REQUIRE( npc_speech::active().size() == 1 );
    const npc_speech::line first_line = npc_speech::active().front();
    CHECK( first_line.text == "今天晚上比昨天冷多了，我刚在门口站了一会儿，手都冻僵了。等会儿我们再把窗户检查一遍。" );
    CHECK( first_line.expires - std::chrono::steady_clock::now() > std::chrono::seconds( 7 ) );
    for( int i = 0; i < 120; ++i ) {
        calendar::turn += 1_turns;
        fp3d_npc_dialogue::on_turn();
    }
    REQUIRE( npc_speech::active().size() == 1 );
    CHECK( npc_speech::active().front().text == first_line.text );
    CHECK( npc_speech::active().front().expires == first_line.expires );

    std::this_thread::sleep_until( first_line.expires + std::chrono::milliseconds( 25 ) );
    fp3d_npc_dialogue::on_turn();
    REQUIRE( npc_speech::active().size() == 1 );
    CHECK( npc_speech::active().front().text == "I'll find another blanket." );
    CHECK( npc_speech::active().front().expires - std::chrono::steady_clock::now() >
           std::chrono::milliseconds( 4800 ) );
    CHECK( player.activity.id() == wait_activity );
    player.activity.set_to_null();

    config.context &= ~( ( 1 << fp3d_ai_api::inventory ) |
                         ( 1 << fp3d_ai_api::visible_player_equipment ) |
                         ( 1 << fp3d_ai_api::visible_nearby_creatures ) |
                         ( 1 << fp3d_ai_api::long_term_memory ) );
    CHECK( config.includes( fp3d_ai_api::equipment ) );
    REQUIRE( fp3d_ai_api::save( config ) );
    const item_location second_bottle = speaker.i_add( item( water, calendar::turn, 1 ).in_its_container(),
                                        true, nullptr, nullptr, false, false );
    REQUIRE( second_bottle );
    std::this_thread::sleep_for( std::chrono::milliseconds( 2050 ) );
    auto hidden_gift = fp3d_npc_dialogue::ask( speaker, "May I have another drink?" );
    REQUIRE( hidden_gift );
    CHECK( hidden_gift->gifts.empty() );
    REQUIRE( hidden_gift->response.wait_for( std::chrono::seconds( 5 ) ) == std::future_status::ready );
    const auto private_stock = fp3d_npc_dialogue::poll( *hidden_gift, conversation, speaker );
    REQUIRE( private_stock );
    CHECK( private_stock->text == "Here, take this bottle." );
    CHECK_FALSE( second_bottle );
    CHECK( player.charges_of( water ) == 2 );
    fp3d_npc_dialogue::reset();

    std::this_thread::sleep_for( std::chrono::milliseconds( 2050 ) );
    speaker.op_of_u.anger = speaker.hostile_anger_level() - 1;
    dialogue new_conversation( get_talker_for( player ), get_talker_for( speaker ) );
    auto provoke = fp3d_npc_dialogue::ask( speaker, "You're a coward." );
    REQUIRE( provoke );
    REQUIRE( provoke->response.wait_for( std::chrono::seconds( 5 ) ) == std::future_status::ready );
    const auto angry = fp3d_npc_dialogue::poll( *provoke, new_conversation, speaker );
    REQUIRE( angry );
    CHECK( angry->text == "Say that again." );
    CHECK( angry->hostile );
    CHECK( speaker.is_enemy() );

    config.model = "fixture-error";
    CHECK( fp3d_ai_api::test_connection( config ).status == test_status::http_error );
    CHECK( fp3d_ai_api::test_connection( {} ).status == test_status::missing_fields );
    const request_log log = fp3d_ai_api::request_log_snapshot();
    REQUIRE( log.entries.size() == 9 );
    CHECK( log.requests == 9 );
    CHECK( log.http_attempts == 9 );
    CHECK( log.succeeded == 7 );
    CHECK( log.failed == 2 );
    CHECK( log.longest_wait_ms >= 500 );
    CHECK( log.completed_wait_ms >= log.longest_wait_ms );
    CHECK( log.tokens.input == 186 );
    CHECK( log.tokens.output == 54 );
    CHECK( log.tokens.total == 240 );
    CHECK( log.tokens.reports == 6 );
    CHECK( log.entries[0].status == test_status::missing_fields );
    CHECK( log.entries[1].http_status == 429 );
    CHECK( log.entries[4].kind == request_kind::npc_chatter );
    CHECK( log.entries[4].http_status == 200 );
    CHECK_FALSE( log.entries[5].tokens.total );
    CHECK( log.entries[7].kind == request_kind::npc_chatter );
    CHECK( log.entries[8].tokens.total == 40 );
}

TEST_CASE( "fp3d_realtime_npc_dialogue_loopback", "[.fp3d_npc_dialogue]" )
{
    using namespace std::chrono_literals;
    using namespace fp3d_npc_dialogue;
    const char *endpoint = std::getenv( "CDDA_NPC_DIALOGUE_TEST_URL" );
    REQUIRE( endpoint );
    REQUIRE( std::string( endpoint ).rfind( "http://127.0.0.1:", 0 ) == 0 );
    clear_avatar();
    clear_map();
    clear_npcs();
    restore_on_out_of_scope restore_turn( calendar::turn );
    set_time_to_day();
    const scoped_weather_override clear_weather( WEATHER_CLEAR );
    get_weather().update_weather();
    const auto original = fp3d_ai_api::current();
    const on_out_of_scope cleanup( [&]() {
        fp3d_npc_dialogue::reset();
        fp3d_ai_api::save( original );
        clear_avatar();
        clear_npcs();
    } );
    fp3d_npc_dialogue::reset();
    fp3d_ai_api::settings config;
    REQUIRE( config.guest_dialogue );
    config.base_url = endpoint;
    config.api_key = "npc-dialogue-test";
    config.model = "fixture";
    config.dialogue_enabled = true;
    config.ambient_per_minute = 10;
    config.radius = 8;
    config.context &= ~( 1 << fp3d_ai_api::weather );
    config.system_prompt = "NPC AI integration fixture.";
    REQUIRE( fp3d_ai_api::save( config ) );
    map &area = get_map();
    avatar &host = get_avatar();
    host.setpos( area, tripoint_bub_ms( 60, 60, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 76231 ) );
    guest.name = "Partner";
    guest.recalc_sight_limits();
    guest.setpos( area, tripoint_bub_ms( 80, 60, 0 ) );
    npc &person = spawn_npc( point_bub_ms( 81, 60 ), "test_talker" );
    clear_character( person );
    person.setpos( area, tripoint_bub_ms( 81, 60, 0 ) );
    person.set_attitude( NPCATT_NULL );
    person.chatbin.first_topic = "TALK_STRANGER_NEUTRAL";
    area.build_map_cache( 0, true );
    area.update_visibility_cache( 0 );
    const auto wait_for_line = [&]() {
        const auto until = std::chrono::steady_clock::now() + 6s;
        while( std::chrono::steady_clock::now() < until ) {
            if( on_realtime() ) {
                return true;
            }
            std::this_thread::sleep_for( 40ms );
        }
        return false;
    };
    SECTION( "single player runs the ambient scheduler" ) {
        host.setpos( area, tripoint_bub_ms( 80, 60, 0 ) );
        REQUIRE( wait_for_line() );
        REQUIRE( npc_speech::active().size() == 1 );
        CHECK( npc_speech::active().front().text == "It's quiet here." );
    }
    SECTION( "multiplayer" ) {
        realtime::native_player_simulation sim( *g, area, host, get_creature_tracker(), get_weather(),
                                                get_timed_events(), get_scent(), realtime::player_id{ 1 }, 30 );
        REQUIRE( sim.attach_guest( realtime::player_id{ 2 }, guest, 0 ) );
        sim.step( 50ms, {} );
        SECTION( "guest ambient line outside host hearing" ) {
            REQUIRE( wait_for_line() );
            CHECK( npc_speech::heard_by( guest, person ) == "It's quiet here." );
            CHECK( npc_speech::active().empty() );
        }
        SECTION( "host still hears local NPCs when guest AI is disabled" ) {
            config.guest_dialogue = false;
            REQUIRE( fp3d_ai_api::save( config ) );
            npc &local = spawn_npc( point_bub_ms( 61, 60 ), "test_talker" );
            local.set_attitude( NPCATT_NULL );
            area.build_map_cache( 0, true );
            REQUIRE( wait_for_line() );
            REQUIRE( npc_speech::active().size() == 1 );
            CHECK( npc_speech::active().front().speaker == local.getID() );
            CHECK( npc_speech::heard_by( guest, person ).empty() );
        }
        SECTION( "concurrent players have independent requests and revocable permissions" ) {
            npc &local = spawn_npc( point_bub_ms( 61, 60 ), "test_talker" );
            local.set_attitude( NPCATT_NULL );
            area.build_map_cache( 0, true );
            auto remote = ask( person, "Guest test", guest );
            auto own = ask( local, "Host test" );
            REQUIRE( remote );
            REQUIRE( own );
            REQUIRE( remote->response.wait_for( 5s ) == std::future_status::ready );
            REQUIRE( own->response.wait_for( 5s ) == std::future_status::ready );
            config.guest_dialogue = false;
            REQUIRE( fp3d_ai_api::save( config ) );
            dialogue guest_chat( get_talker_for( guest ), get_talker_for( person ) );
            dialogue host_chat( get_talker_for( host ), get_talker_for( local ) );
            const auto rejected = poll( *remote, guest_chat, person );
            const auto accepted = poll( *own, host_chat, local );
            REQUIRE( rejected );
            CHECK( rejected->text.empty() );
            REQUIRE( accepted );
            CHECK( accepted->text == "Hello host." );
            CHECK( npc_speech::heard_by( guest, person ).empty() );
        }
        SECTION( "host authorizes and answers guest dialogue" ) {
            fp3d_multiplayer::inventory_session server;
            fp3d_multiplayer::inventory_snapshot client;
            REQUIRE( client.read( server.handle( guest, area, "open" ) ) );
            const auto send = [&]( int step, const std::string &action ) {
                server.next_request = {};
                return server.handle( guest, area, fp3d_multiplayer::dialogue_request(
                                          client.revision, step, action, -1, person.getID().get_value(), "Guest test" ) );
            };
            const auto page = send( 0, "start" );
            INFO( page );
            REQUIRE( page.find( "talk:{" ) == 0 );
            CHECK( page.find( "npc-dialogue-test" ) == std::string::npos );
            CHECK( page.find( endpoint ) == std::string::npos );
            const auto waiting = send( 1, "AI_FREE_DIALOGUE" );
            INFO( waiting );
            REQUIRE( waiting.find( "waiting" ) != std::string::npos );
            std::string result;
            const auto until = std::chrono::steady_clock::now() + 5s;
            while( result.empty() && std::chrono::steady_clock::now() < until ) {
                const realtime::scoped_player_messages scope( &guest );
                result = server.check_talk( guest, area );
                std::this_thread::sleep_for( 20ms );
            }
            INFO( result );
            REQUIRE( result.find( "Hello partner." ) != std::string::npos );
            CHECK( npc_speech::heard_by( guest, person ) == "Hello partner." );
            CHECK( npc_speech::active().empty() );
            config.guest_dialogue = false;
            REQUIRE( fp3d_ai_api::save( config ) );
            REQUIRE_FALSE( fp3d_ai_api::load()->guest_dialogue );
            CHECK_FALSE( guest_enabled() );
            CHECK( player_enabled() );
            CHECK( send( 3, "AI_FREE_DIALOGUE" ).find( "failed" ) != std::string::npos );
            CHECK_FALSE( ask( person, "Guest test", guest ) );
        }
    }
}

TEST_CASE( "fp3d_npc_dialogue_input", "[.fp3d_npc_dialogue]" )
{
    REQUIRE( fp3d_compositor::requested() );
    REQUIRE( SDL_InitSubSystem( SDL_INIT_VIDEO ) );
    on_out_of_scope quit_video( []() { SDL_QuitSubSystem( SDL_INIT_VIDEO ); } );
    SDL_Window_Ptr window( SDL_CreateWindow( "NPC dialogue input regression", 1280, 720,
                           SDL_WINDOW_HIDDEN ) );
    REQUIRE( window );
    SDL_Renderer_Ptr renderer( SDL_CreateRenderer( window.get(), "gpu" ) );
    REQUIRE( renderer );
    const override_option view_mode( "FP3D_VIEW", "2d" );
    const override_option control_mode( "FP3D_CONTROLS", "modern" );
    fp3d_compositor::attach( renderer.get(), window.get() );
    on_out_of_scope release_compositor( []() { fp3d_compositor::release(); } );
    fp3d_compositor::set_input_context( "DEFAULTMODE" );
    REQUIRE( fp3d_compositor::survival_menu_available() );

    ImGui::CreateContext();
    REQUIRE( ImGui_ImplSDL3_InitForSDLRenderer( window.get(), renderer.get() ) );
    REQUIRE( ImGui_ImplSDLRenderer3_Init( renderer.get() ) );
    on_out_of_scope release_imgui( []() {
        ImGui_ImplSDLRenderer3_Shutdown();
        ImGui_ImplSDL3_Shutdown();
        ImGui::DestroyContext();
    } );
    ImGui::GetIO().IniFilename = nullptr;
    const auto draw = [&]( cataimgui::window &menu, bool capture = false ) {
        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
        if( capture ) {
            ImGui::LogToBuffer();
        }
        menu.draw();
        std::string content;
        if( capture ) {
            content = GImGui->LogBuffer.c_str();
            ImGui::LogFinish();
        }
        ImGui::Render();
        ImGui_ImplSDLRenderer3_RenderDrawData( ImGui::GetDrawData(), renderer.get() );
        return content;
    };
    const auto find_window = []( std::string_view name ) -> ImGuiWindow * {
        for( ImGuiWindow *candidate : GImGui->Windows ) {
            if( candidate->Active && std::string_view( candidate->Name ).find( name ) != std::string_view::npos ) {
                return candidate;
            }
        }
        return nullptr;
    };
    npc speaker;
    speaker.name = "Test NPC";
    for( int percent : { 100, 150 } ) {
        CAPTURE( percent );
        int selected = 0;
        fp3d_dialogue::window dialogue( speaker, "你好，需要什么帮助？", selected, true, percent );
        dialogue.set_responses( { { c_white, "a", "再见。" } }, { true } );
        dialogue.enable_free_dialogue();
        for( int i = 0; i < 3; ++i ) {
            draw( dialogue );
        }
        ImGuiWindow *dialogue_window = find_window( "NPC dialogue##" );
        REQUIRE( dialogue_window );
        ImGui::ActivateItemByID( dialogue_window->GetID( "##free_dialogue" ) );
        draw( dialogue );
        draw( dialogue );
        REQUIRE( fp3d_compositor::menu_text_input() );
        SDL_Event text_event{};
        text_event.text.type = SDL_EVENT_TEXT_INPUT;
        text_event.text.windowID = SDL_GetWindowID( window.get() );
        text_event.text.text = "能给我一点水吗？";
        CHECK_FALSE( fp3d_compositor::process_event( text_event ) );
        REQUIRE( ImGui_ImplSDL3_ProcessEvent( &text_event ) );
        draw( dialogue );
        CHECK( dialogue.free_input() == "能给我一点水吗？" );
        std::string action = "ANY_INPUT";
        dialogue.handle_action( action );
        CHECK( action == "NONE" );
        ImGui::GetIO().AddKeyEvent( ImGuiKey_Enter, true );
        draw( dialogue );
        action = "ANY_INPUT";
        dialogue.handle_action( action );
        CHECK( action == "AI_FREE_DIALOGUE" );
        ImGui::GetIO().AddKeyEvent( ImGuiKey_Enter, false );
        dialogue.free_dialogue_pending();
        CHECK( draw( dialogue, true ).find( fp3d_ui::text( "Waiting for a reply", "等待对方回复" ) ) !=
               std::string::npos );
        dialogue.free_dialogue_result( false );
        CHECK( dialogue.free_input() == "能给我一点水吗？" );
        dialogue.free_dialogue_result( true );
        CHECK( dialogue.free_input().empty() );
        draw( dialogue );
    }

    int view = 0;
    int controls = 1;
    int style = 1;
    auto settings_window = fp3d_input::create_mode_settings( view, controls, style );
    draw( *settings_window );
    draw( *settings_window );
    ImGuiWindow *navigation = find_window( "/##mode_navigation" );
    REQUIRE( navigation );
    ImGui::ActivateItemByID( navigation->GetID( fp3d_ui::text( "     API Settings", "     API 设置" ) ) );
    draw( *settings_window );
    ImGuiWindow *body = find_window( "/##mode_content" );
    REQUIRE( body );
    const char *heading = fp3d_ui::text( "Request Log and Usage", "请求日志与用量" );
    ImGui::ActivateItemByID( body->GetID( heading ) );
    const std::string visible = draw( *settings_window, true );
    CHECK( visible.find( heading ) != std::string::npos );
    const char *summary = fp3d_ai_api::request_log_snapshot().requests > 0 ?
                          fp3d_ui::text( "HTTP attempts", "HTTP 尝试" ) :
                          fp3d_ui::text( "No API requests this session.", "本次运行还没有 API 请求。" );
    CHECK( visible.find( summary ) != std::string::npos );
}
#endif
