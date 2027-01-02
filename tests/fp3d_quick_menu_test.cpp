#include "fp3d_quick_menu.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include <cmath>
#include <limits>
#include <string_view>
#include <filesystem>
#include <fstream>
#include <iterator>
#include "avatar.h"
#include "calendar.h"
#include "cata_catch.h"
#include "cata_scope_helpers.h"
#include "fp3d_input.h"
#include "fp3d_wheel_label.h"
#include "fp3d_ui_language.h"
#include "game.h"
#include "input_context.h"
#include "input.h"
#include "rng.h"
#include "path_info.h"

TEST_CASE( "Wheel labels shrink by whole glyphs even when no text fits", "[fp3d][wheel]" )
{
    using fp3d_quick_menu::fit_wheel_label;
    const auto fits = []( const std::string &label ) {
        return utf8_width( label ) <= 9;
    };
    CHECK( fit_wheel_label( "车辆操作：检查 / 维修 / 拆卸 / 加油", false, fits ) == "车辆操作…" );
    CHECK( fit_wheel_label( "开门", false, fits ) == "开门" );
    CHECK( fit_wheel_label( "车辆零件 ×12", true, fits ) == "车辆… ×12" );
    int calls = 0;
    CHECK( fit_wheel_label( "A ×123", true, [&]( const std::string & ) {
        return ++calls > 2;
    } ) == "… ×123" );
    CHECK( calls == 2 );
}

TEST_CASE( "fp3d_wheel_hit_regions_match_clockwise_screen_directions", "[fp3d][wheel]" )
{
    const std::array<std::array<float, 2>, 8> points = {{
            {{ 0, -100 }}, {{ 70, -70 }}, {{ 100, 0 }}, {{ 70, 70 }},
            {{ 0, 100 }}, {{ -70, 70 }}, {{ -100, 0 }}, {{ -70, -70 }}
        }
    };
    for( int i = 0; i < 8; ++i ) {
        CAPTURE( i );
        CHECK( fp3d_quick_menu::sector_at( points[i][0], points[i][1], 40, 120 ) == i );
    }
    CHECK( fp3d_quick_menu::sector_at( 0, 0, 40, 120 ) == -1 );
    CHECK( fp3d_quick_menu::sector_at( 20, 10, 40, 120 ) == -1 );
    CHECK( fp3d_quick_menu::sector_at( 0, -121, 40, 120 ) == -1 );
    CHECK( fp3d_quick_menu::sector_at( 0, -120, 40, 120 ) == 0 );
    CHECK( fp3d_quick_menu::sector_at( 0, 0, 0, 120 ) == -1 );
    CHECK( fp3d_quick_menu::sector_at( 0, -100, 120, 40 ) == -1 );
    CHECK( fp3d_quick_menu::sector_at( std::numeric_limits<float>::quiet_NaN(), 0, 40, 120 ) == -1 );
}

TEST_CASE( "The ninth wheel sector is present only for 3D character actions", "[fp3d][wheel]" )
{
    const auto basic = fp3d_quick_menu::entries( false );
    const auto character = fp3d_quick_menu::entries( true );
    REQUIRE( basic.size() == 8 );
    REQUIRE( character.size() == 9 );
    REQUIRE( character.back().command );
    CHECK( std::string_view( character.back().command ) == "FP3D_CHARACTER_ACTIONS" );
    for( int i = 0; i < 9; ++i ) {
        const float angle = ( -90.f + i * 40.f ) * .01745329252f;
        CHECK( fp3d_quick_menu::sector_at( 100.f * std::cos( angle ), 100.f * std::sin( angle ),
                                          40.f, 120.f, 9 ) == i );
        if( i < 8 ) {
            CHECK( character[i].action == basic[i].action );
            CHECK( character[i].command == basic[i].command );
        }
    }
}

#if defined(LOCALIZE)
TEST_CASE( "Q wheel labels and descriptions follow the current game language",
           "[fp3d][wheel][localization]" )
{
    const auto previous = TranslationManager::GetInstance().GetCurrentLanguage();
    on_out_of_scope restore_language( [&]() { set_language( previous ); } );
    set_language( "en" );
    const auto english = fp3d_quick_menu::entries( true );
    const std::array<std::string_view, 9> expected_english = {{
        "Throw", "Grab and Drag", "Mutation Abilities", "Bionics", "Reload",
        "Nearby Items", "Survival Menu", "More Actions", "Character Actions"
    }};
    const std::array<std::string_view, 9> expected_chinese = {{
        "投掷", "拖拽", "变异能力", "仿生装置", "装填",
        "附近物品", "生存面板", "更多行动", "角色动作"
    }};
    for( const bool chinese : { true, false, true } ) {
        set_language( chinese ? "zh_CN" : "en" );
        REQUIRE( fp3d_ui::uses_chinese() == chinese );
        const auto options = fp3d_quick_menu::entries( true );
        REQUIRE( options.size() == english.size() );
        for( size_t i = 0; i < options.size(); ++i ) {
            CAPTURE( i, chinese );
            CHECK( std::string_view( options[i].label ) ==
                   ( chinese ? expected_chinese[i] : expected_english[i] ) );
            CHECK( ( std::string_view( options[i].description ) == english[i].description ) ==
                   !chinese );
            CHECK( options[i].action == english[i].action );
            CHECK( options[i].command == english[i].command );
        }
        CHECK( std::string_view( fp3d_quick_menu::entries().front().label ) ==
               ( chinese ? expected_chinese.front() : expected_english.front() ) );
    }
}
TEST_CASE( "Unbound modern action labels follow the game language", "[fp3d][keybinding_mouse_labels]" )
{
    const auto previous = TranslationManager::GetInstance().GetCurrentLanguage();
    on_out_of_scope restore_language( [&]() { set_language( previous ); } );
    input_context context( "UNBOUND_MODERN_LABEL_TEST" );
    for( const bool chinese : { true, false, true } ) {
        set_language( chinese ? "zh_CN" : "en" );
        CHECK( context.get_action_name( "FP3D_INTERACT_LONG" ) ==
               ( chinese ? "长按打开交互菜单" : "Hold to Open Interaction Menu" ) );
        CHECK( context.get_action_name( "FP3D_SLOT_8" ) ==
               ( chinese ? "快捷栏 8" : "Hotbar Slot 8" ) );
    }
}

#endif

TEST_CASE( "fp3d_wheel_choices_are_native_dispatchable_and_read_only", "[fp3d][wheel]" )
{
    const auto &you = get_avatar();
    const auto time = calendar::turn;
    const auto moves = you.get_moves();
    const auto position = you.pos_abs();
    const auto hp = you.get_hp();
    const auto stamina = you.get_stamina();
    const auto engine = rng_get_engine();
    const auto world = get_default_mode_input_context();
    for( const auto &choice : fp3d_quick_menu::entries() ) {
        REQUIRE( choice.label );
        REQUIRE( choice.description );
        CHECK( ( choice.action == ACTION_NULL ) == ( choice.command != nullptr ) );
        const auto command = choice.command ? choice.command : action_ident( choice.action );
        CHECK( world.is_registered_action( command ) );
        CHECK( choice.action != ACTION_PAUSE );
    }
    CHECK( calendar::turn == time );
    CHECK( you.get_moves() == moves );
    CHECK( you.pos_abs() == position );
    CHECK( you.get_hp() == hp );
    CHECK( you.get_stamina() == stamina );
    CHECK( rng_get_engine() == engine );
}

TEST_CASE( "fp3d_wheel_key_is_independent_rebindable_and_registered", "[fp3d][wheel][input]" )
{
    restore_on_out_of_scope restore_manager( inp_mngr );
    inp_mngr = input_manager();
    inp_mngr.init();
    const auto world = get_default_mode_input_context();
    const input_event q( 'q', input_event_t::keyboard_code );
    const input_event v( 'v', input_event_t::keyboard_code );
    const auto original_q = world.input_to_action( q );
    CHECK( fp3d_input::resolve( fp3d_input::mode::first_person_3d, q, 0 ) == "FP3D_ACTIONS" );
    CHECK( fp3d_input::resolve( fp3d_input::mode::modern_2d, q, 0 ) == "FP3D_ACTIONS" );
    CHECK( world.is_registered_action( "FP3D_ACTIONS" ) );
    CHECK( fp3d_input::resolve( fp3d_input::mode::original_2d, q, 0 ).empty() );
    const auto preferences = PATH_INFO::user_keybindings().generic_u8string();
    const bool existed = std::filesystem::exists( preferences );
    std::ifstream input( preferences, std::ios::binary );
    const std::string previous( ( std::istreambuf_iterator<char>( input ) ), {} );
    input.close();
    on_out_of_scope restore_preferences( [&]() {
        if( existed ) {
            std::ofstream( preferences ) << previous;
        } else {
            std::filesystem::remove( preferences );
        }
    } );
    std::filesystem::create_directories( std::filesystem::path( preferences ).parent_path() );
    std::ofstream( preferences ) << R"([{"id":"FP3D_ACTIONS","category":"FP3D","version":3,
        "bindings":[{"input_method":"keyboard_code","key":"v"}]}])";
    inp_mngr = input_manager();
    inp_mngr.init();
    CHECK( fp3d_input::resolve( fp3d_input::mode::first_person_3d, q, 0 ).empty() );
    CHECK( fp3d_input::resolve( fp3d_input::mode::first_person_3d, v, 0 ) == "FP3D_ACTIONS" );
    CHECK( fp3d_input::resolve( fp3d_input::mode::modern_2d, q, 0 ) == "FP3D_ACTIONS" );
    CHECK( fp3d_input::resolve( fp3d_input::mode::modern_2d, v, 0 ) == "listitems" );
    CHECK( world.input_to_action( q ) == original_q );
}
#endif
