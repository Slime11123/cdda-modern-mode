#include "fp3d_compositor.h"
#include "fp3d_aiming.h"

#if defined(TILES) && defined(ENABLE_FP3D)
#include "fp3d_panel_input.h"
#include "fp3d_realtime_settings_ui.h"
#include "fp3d_curtain.h"
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <vector>
#include "cata_catch.h"
#include "cata_scope_helpers.h"
#include "cata_tiles.h"
#include "filesystem.h"
#include "worldfactory.h"
#include "omdata.h"
#include "overmap.h"
#include "overmapbuffer.h"
#include "fp3d_snapshot.h"
#include "fp3d_iris_pack.h"
#include "fp3d_shaderpacks.h"
#include "fp3d_materials.h"
#include "fp3d_survival_style.h"
#include "fp3d_ui_language.h"
#include "fp3d_map.h"
#include "fp3d_map_zoom.h"
#include "fp3d_survival_transparency.h"
#include "fp3d_survival_zoom.h"
#include "options_helpers.h"
#include "output.h"
#include "path_info.h"
#include "sdl_wrappers.h"
#include "sdl_geometry.h"
#include "map_scale_constants.h"
#include "sdl_utils.h"
#include "avatar.h"
#include "calendar.h"
#include "cata_imgui.h"
#include "title_menu_outline.h"
#include "chargen_sidebar_layout.h"
#include "fp3d_realtime_range.h"
#include "color.h"
#include "fp3d_modern_ui.h"
#include "fp3d_placement.h"
#include "fp3d_peer_scene.h"
#include "fp3d_peer_inventory.h"
#include "fp3d_peer_view.h"
#include "fp3d_targeting.h"
#include "fp3d_hud_layout.h"
#include "catacharset.h"
#include "veh_type.h"
#include "fp3d_input.h"
#include "fp3d_hotbar.h"
#include "input.h"
#include "game.h"
#include "kill_tracker.h"
#include "imgui/imgui.h"
#include "imgui/imgui_internal.h"
#include "fp3d_quick_menu.h"
#include "imgui/imgui_impl_sdl3.h"
#include "imgui/imgui_impl_sdlrenderer3.h"
#include "map.h"
#include "map_helpers.h"
#include "creature_tracker.h"
#include "realtime_vehicle.h"
#include "vehicle.h"
#include "panels.h"
#include "player_helpers.h"
#include "rng.h"
#include "sdltiles.h"
#include "modern_2d_camera.h"
#include "fp3d_dialogue.h"
#include "fp3d_trade.h"
#include "npc.h"
#include "item.h"
#include "trade_ui.h"
#include <cmath>

TEST_CASE( "realtime_weapon_range_overlay_is_overhead_and_aim_only", "[realtime_range_overlay]" )
{
    using namespace fp3d_realtime_range;
    CHECK( visible_radius( true, true, true, 24 ) == 24 );
    CHECK( visible_radius( false, true, true, 24 ) == 0 );
    CHECK( visible_radius( true, false, true, 24 ) == 0 );
    CHECK( visible_radius( true, true, false, 24 ) == 0 );
    CHECK( visible_radius( true, true, true, 0 ) == 0 );
    for( int i : { 0, 15, 32, 65, 127 } ) {
        const auto p = point_at( 24.f, i, 128 );
        CHECK( std::hypot( p.x, p.y ) == Approx( 24.f ) );
    }
}

TEST_CASE( "chargen_sidebar_leaves_room_for_page_content", "[chargen_sidebar]" )
{
    const auto standard = chargen_sidebar::fit( 140, 52, 12, 8 );
    CHECK( standard.width == 18 );
    CHECK( standard.row_height == 3 );
    CHECK( standard.row( 0 ) == 1 );
    CHECK( standard.row( 7 ) + standard.row_height <= 52 );
    const auto short_screen = chargen_sidebar::fit( 100, 24, 12, 8 );
    CHECK( short_screen.row_height == 1 );
    CHECK( short_screen.row( 7 ) < 24 );
    CHECK( chargen_sidebar::fit( 80, 24, 12, 8 ).width == 0 );
}

TEST_CASE( "chargen_inspector_respects_editor_and_screen_sizes", "[chargen_sidebar]" )
{
    CHECK( chargen_sidebar::inspector_width( 128, 40, 20 ) == 28 );
    CHECK( chargen_sidebar::inspector_width( 160, 44, 20 ) == 40 );
    CHECK( chargen_sidebar::inspector_width( 240, 80, 24 ) == 48 );
    CHECK( chargen_sidebar::inspector_width( 120, 40, 20 ) == 0 );
    CHECK( chargen_sidebar::inspector_width( 160, 27, 20 ) == 0 );
    CHECK( chargen_sidebar::inspector_width( 160, 40, 0 ) == 0 );
}

TEST_CASE( "saved_realtime_world_editor_accepts_mouse_and_keyboard", "[realtime_settings_editor]" )
{
    using namespace fp3d_realtime_settings;
    ImGuiContext *previous = ImGui::GetCurrentContext();
    ImGuiContext *context = ImGui::CreateContext();
    ImGui::SetCurrentContext( context );
    on_out_of_scope restore_context( [&] {
        ImGui::DestroyContext( context );
        ImGui::SetCurrentContext( previous );
    } );
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = { 800.f, 600.f };
    io.Fonts->AddFontDefault();
    unsigned char *pixels;
    int width;
    int height;
    io.Fonts->GetTexDataAsRGBA32( &pixels, &width, &height );
    world_simulation_settings draft;
    draft.mode = world_simulation_mode::modern_realtime;
    ImVec2 plus;
    const auto frame = [&]() {
        ImGui::NewFrame();
        ImGui::SetNextWindowPos( { 0.f, 0.f } );
        ImGui::SetNextWindowSize( { 600.f, 400.f } );
        ImGui::Begin( "Settings", nullptr, ImGuiWindowFlags_NoSavedSettings );
        const auto origin = ImGui::GetCursorScreenPos();
        plus = { origin.x + ImGui::GetContentRegionAvail().x - ImGui::GetFrameHeight() / 2,
                 origin.y + ImGui::GetTextLineHeightWithSpacing() + ImGui::GetFrameHeight() / 2 };
        const auto choice = fp3d_realtime_settings::draw( draft );
        ImGui::End();
        ImGui::Render();
        return choice;
    };
    const auto press = [&]( ImGuiKey key ) {
        io.AddKeyEvent( key, true );
        const auto choice = frame();
        io.AddKeyEvent( key, false );
        frame();
        return choice;
    };
    frame();
    io.AddMousePosEvent( plus.x, plus.y );
    frame();
    io.AddMouseButtonEvent( 0, true );
    frame();
    io.AddMouseButtonEvent( 0, false );
    frame();
    CHECK( draft.interaction_rate == 11 );
    press( ImGuiKey_T );
    io.AddInputCharactersUTF8( "75" );
    frame();
    press( ImGuiKey_Enter );
    CHECK( draft.day_minutes == 75 );
    press( ImGuiKey_K );
    CHECK( draft.keep_inventory_on_death );
    CHECK( press( ImGuiKey_S ) == result::save );
    draft.interaction_rate = 101;
    CHECK( press( ImGuiKey_S ) == result::editing );
    draft.interaction_rate = 1;
    draft.day_minutes = 0;
    CHECK( press( ImGuiKey_S ) == result::editing );
    CHECK( press( ImGuiKey_Q ) == result::cancel );
}

TEST_CASE( "title_menu_controls_draw_borders_without_blue_fill", "[title_menu_outline]" )
{
    ImGuiContext *previous = ImGui::GetCurrentContext();
    ImGuiContext *context = ImGui::CreateContext();
    ImGui::SetCurrentContext( context );
    on_out_of_scope restore_context( [&] {
        ImGui::DestroyContext( context );
        ImGui::SetCurrentContext( previous );
    } );
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = { 400.f, 300.f };
    io.Fonts->AddFontDefault();
    unsigned char *pixels;
    int width;
    int height;
    io.Fonts->GetTexDataAsRGBA32( &pixels, &width, &height );
    ImGui::GetStyle().Colors[ImGuiCol_Button] = { 0.f, 0.f, 1.f, 1.f };
    const auto baseline = ImGui::GetStyle().FrameBorderSize;
    ImGui::NewFrame();
    {
        const title_menu_outline::screen_scope title;
        const title_menu_outline::widget_style style;
        const auto button = ImGui::GetStyleColorVec4( ImGuiCol_Button );
        CHECK( button.w == 0.f );
        CHECK( ImGui::GetStyle().FrameBorderSize == 1.f );
        ImGui::SetNextWindowSize( { 320.f, 200.f } );
        REQUIRE( ImGui::Begin( "Title controls", nullptr, ImGuiWindowFlags_NoSavedSettings ) );
        auto *draw = ImGui::GetWindowDrawList();
        const auto count_color = [&]( ImU32 color, int start ) {
            int count = 0;
            for( int n = start; n < draw->VtxBuffer.Size; ++n ) {
                count += draw->VtxBuffer[n].col == color;
            }
            return count;
        };
        int start = draw->VtxBuffer.Size;
        ImGui::Button( "Play", { 100.f, 26.f } );
        CHECK( count_color( ImGui::GetColorU32( ImGuiCol_Border ), start ) > 0 );
        CHECK( count_color( IM_COL32( 0, 0, 255, 255 ), start ) == 0 );
        start = draw->VtxBuffer.Size;
        title_menu_outline::selectable( "Save entry", true, 0, { 150.f, 26.f } );
        CHECK( count_color( ImGui::GetColorU32( ImGuiCol_NavCursor ), start ) > 0 );
        ImGui::End();
    }
    const title_menu_outline::widget_style outside_title;
    CHECK( ImGui::GetStyle().FrameBorderSize == baseline );
    CHECK( ImGui::GetStyleColorVec4( ImGuiCol_Button ).z == 1.f );
    ImGui::EndFrame();
}

TEST_CASE( "survival_weight_progress_clamps_and_warns", "[fp3d][survival_weight]" )
{
    using namespace fp3d_survival_style;
    CHECK( carried_weight( 0, 57 ).fill == 0.f );
    CHECK( carried_weight( 14.3, 57 ).fill == Approx( 14.3 / 57 ) );
    CHECK( carried_weight( 14.3, 57 ).tint == normal );
    CHECK( carried_weight( 79, 100 ).tint == normal );
    CHECK( carried_weight( 80, 100 ).tint == warning );
    CHECK( carried_weight( 100, 100 ).tint == warning );
    CHECK( carried_weight( 101, 100 ).fill == 1.f );
    CHECK( carried_weight( 101, 100 ).tint == danger );
    CHECK( carried_weight( 0, 0 ).fill == 0.f );
    CHECK( carried_weight( 0, 0 ).tint == muted );
    CHECK( carried_weight( 1, 0 ).fill == 1.f );
    CHECK( carried_weight( 1, 0 ).tint == danger );
}

TEST_CASE( "survival_map_wheel_only_changes_the_hovered_canvas", "[survival_map_zoom]" )
{
    ImGuiContext *previous = ImGui::GetCurrentContext();
    ImGuiContext *context = ImGui::CreateContext();
    ImGui::SetCurrentContext( context );
    on_out_of_scope restore_context( [&] {
        ImGui::DestroyContext( context );
        ImGui::SetCurrentContext( previous );
    } );
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = { 400.f, 300.f };
    io.Fonts->AddFontDefault();
    unsigned char *pixels;
    int width;
    int height;
    io.Fonts->GetTexDataAsRGBA32( &pixels, &width, &height );
    io.ConfigInputTrickleEventQueue = false;
    int radius = 32;
    fp3d_map::free_view camera;
    tripoint_abs_omt center( -100, 23, 1 );
    const auto frame = [&]( float x, float wheel ) {
        io.AddMousePosEvent( x, 80.f );
        io.AddMouseWheelEvent( 0.f, wheel );
        ImGui::NewFrame();
        ImGui::SetNextWindowPos( { 0.f, 0.f } );
        ImGui::SetNextWindowSize( io.DisplaySize );
        ImGui::Begin( "Map", nullptr, ImGuiWindowFlags_NoTitleBar );
        ImGui::SetCursorScreenPos( { 100.f, 40.f } );
        ImGui::InvisibleButton( "##map_cells", { 200.f, 200.f } );
        const bool changed = camera.enabled ?
                             fp3d_map::drag_canvas( camera, center, radius, { 200, 200 }, 4 ) :
                             fp3d_map::zoom_canvas( radius );
        ImGui::End();
        ImGui::EndFrame();
        return changed;
    };
    frame( 150, 0 );
    CHECK_FALSE( frame( 50, 1 ) );
    CHECK( radius == 32 );
    for( const int expected : { 18, 12, 8 } ) {
        CHECK( frame( 150, 1 ) );
        CHECK( radius == expected );
    }
    CHECK_FALSE( frame( 150, 1 ) );
    CHECK( frame( 150, -.5f ) );
    CHECK( radius == 12 );
    CHECK( frame( 150, -2 ) );
    CHECK( radius == 32 );
    CHECK_FALSE( frame( 150, -1 ) );
    io.AddMouseButtonEvent( ImGuiMouseButton_Left, true );
    CHECK_FALSE( frame( 150, 1 ) );
    CHECK( radius == 32 );
    io.AddMouseButtonEvent( ImGuiMouseButton_Left, false );
    camera.enabled = true;
    camera.tile = 20;
    REQUIRE( frame( 150, 0 ) );
    io.AddMouseButtonEvent( ImGuiMouseButton_Left, true );
    frame( 150, 0 );
    CHECK_FALSE( frame( 157, 0 ) );
    CHECK( camera.x == Approx( -.35 ) );
    io.AddMouseButtonEvent( ImGuiMouseButton_Left, false );
    frame( 157, 0 );
    const double anchor = center.x() + camera.x - 43. / camera.tile;
    frame( 157, 1 );
    CHECK( camera.tile > 20 );
    CHECK( center.x() + camera.x - 43. / camera.tile == Approx( anchor ) );
    const double start = center.x() + camera.x;
    for( int i = 0; i < 16; ++i ) {
        io.AddMouseButtonEvent( ImGuiMouseButton_Left, true );
        frame( 280, 0 );
        frame( 120, 0 );
        io.AddMouseButtonEvent( ImGuiMouseButton_Left, false );
        frame( 120, 0 );
    }
    CHECK( center.x() > 0 );
    CHECK( center.x() + camera.x == Approx( start + 16 * 160. / camera.tile ) );
    CHECK( center.z() == 1 );
    CHECK( radius <= 32 );
}

TEST_CASE( "survival_map_uses_native_overmap_tiles_without_changing_renderer_or_world",
           "[.survival_map_render]" )
{
    REQUIRE( SDL_InitSubSystem( SDL_INIT_VIDEO ) );
    on_out_of_scope quit_video( []() { SDL_QuitSubSystem( SDL_INIT_VIDEO ); } );
    SDL_Window_Ptr window( SDL_CreateWindow( "Overmap regression", 640, 480, SDL_WINDOW_HIDDEN ) );
    REQUIRE( window );
    SDL_Renderer_Ptr renderer( SDL_CreateRenderer( window.get(), "software" ) );
    REQUIRE( renderer );
    GeometryRenderer_Ptr geometry = std::make_unique<DefaultGeometryRenderer>();
    tileset_cache cache;
    restore_on_out_of_scope restore_tiles( tilecontext );
    tilecontext = std::make_shared<cata_tiles>( renderer, geometry, cache );
    cata_tiles tiles( renderer, geometry, cache );
    const char *pack = std::getenv( "CDDA_OVERMAP_QA_TILESET" );
    tiles.load_tileset( pack ? pack : "Larwick Overmap", false, false, false, true );
    clear_avatar();
    const auto center = get_avatar().pos_abs_omt();
    struct saved_cell {
        tripoint_abs_omt position;
        oter_id terrain;
        om_vision_level vision;
    };
    std::vector<saved_cell> original;
    on_out_of_scope restore_world( [&]() {
        for( const auto &cell : original ) {
            overmap_buffer.ter_set( cell.position, cell.terrain );
            const auto om = overmap_buffer.get_existing_om_global( cell.position );
            om.om->set_seen( om.local, cell.vision, true );
        }
    } );
    for( int y = -9; y <= 9; ++y ) {
        for( int x = -9; x <= 9; ++x ) {
            const auto pos = center + point( x, y );
            original.push_back( { pos, overmap_buffer.ter( pos ), overmap_buffer.seen( pos ) } );
            overmap_buffer.ter_set( pos, oter_str_id( y == 0 ? "road_ew" : x == 0 ? "road_ns" :
                                    y < -3 ? "forest_thick" : "field" ).id() );
            overmap_buffer.set_seen( pos, om_vision_level::full );
        }
    }
    const auto before_rng = rng_get_engine();
    const auto before_time = calendar::turn;
    const auto before_moves = get_avatar().get_moves();
    SDL_Texture_Ptr target( SDL_CreateTexture( renderer.get(), SDL_PIXELFORMAT_RGBA8888,
                            SDL_TEXTUREACCESS_TARGET, 640, 480 ) );
    REQUIRE( target );
    REQUIRE( SDL_SetRenderTarget( renderer.get(), target.get() ) );
    SDL_Rect viewport{ 7, 11, 300, 240 };
    const SDL_Rect clip{ 2, 3, 170, 130 };
    SDL_SetRenderViewport( renderer.get(), &viewport );
    SDL_SetRenderScale( renderer.get(), 1.5f, 1.5f );
    SDL_SetRenderClipRect( renderer.get(), &clip );
    SDL_GetRenderViewport( renderer.get(), &viewport );
    SDL_SetRenderDrawColor( renderer.get(), 12, 34, 56, 78 );
    auto image = tiles.overmap_texture( center, 8 );
    REQUIRE( image );
    CHECK( SDL_GetRenderTarget( renderer.get() ) == target.get() );
    SDL_Rect actual;
    SDL_GetRenderViewport( renderer.get(), &actual );
    CHECK( SDL_RectsEqual( &actual, &viewport ) );
    SDL_GetRenderClipRect( renderer.get(), &actual );
    CHECK( SDL_RectsEqual( &actual, &clip ) );
    float sx, sy;
    SDL_GetRenderScale( renderer.get(), &sx, &sy );
    CHECK( sx == 1.5f );
    CHECK( sy == 1.5f );
    Uint8 r, green, b, a;
    SDL_GetRenderDrawColor( renderer.get(), &r, &green, &b, &a );
    CHECK( r == 12 );
    CHECK( green == 34 );
    CHECK( b == 56 );
    CHECK( a == 78 );
    int width, height;
    REQUIRE( QueryTexturePixels( image.get(), nullptr, nullptr, &width, &height ) == 0 );
    CHECK( width == 17 * tiles.get_tile_width() );
    CHECK( height == 17 * tiles.get_tile_height() );
    SDL_SetRenderTarget( renderer.get(), image.get() );
    SDL_SetRenderViewport( renderer.get(), nullptr );
    SDL_SetRenderScale( renderer.get(), 1, 1 );
    SDL_SetRenderClipRect( renderer.get(), nullptr );
    std::vector<Uint32> pixels( width * height );
    REQUIRE( ReadRenderPixels( renderer.get(), nullptr, SDL_PIXELFORMAT_RGBA8888,
                                  pixels.data(), width * 4 ) == 0 );
    CHECK( std::count_if( pixels.begin(), pixels.end(), []( Uint32 pixel ) {
        return ( pixel >> 8 ) != 0;
    } ) > width * height * .1 );
    if( const char *directory = std::getenv( "CDDA_2D_PANEL_QA_DIR" ) ) {
        SDL_Surface_Ptr surface( CreateSurfaceFromPixels( pixels.data(), width, height,
                                 32, width * 4, SDL_PIXELFORMAT_RGBA8888 ) );
        REQUIRE( surface );
        REQUIRE( SDL_SaveBMP( surface.get(), ( std::filesystem::path( directory ) /
                             "native-overmap.bmp" ).string().c_str() ) );
    }
    const tripoint_abs_omt remote( 2000000, 2000000, 0 );
    REQUIRE_FALSE( static_cast<bool>( overmap_buffer.get_existing_om_global( remote ) ) );
    REQUIRE( tiles.overmap_texture( remote, 32 ) );
    CHECK_FALSE( static_cast<bool>( overmap_buffer.get_existing_om_global( remote ) ) );
    CHECK( rng_get_engine() == before_rng );
    CHECK( calendar::turn == before_time );
    CHECK( get_avatar().get_moves() == before_moves );
    SDL_SetRenderTarget( renderer.get(), nullptr );
}

TEST_CASE( "curtain_panel_closes_by_click_or_escape_and_restores_camera", "[.curtain_panel]" )
{
    override_option view( "FP3D_VIEW", "auto" );
    REQUIRE( fp3d_compositor::requested() );
    REQUIRE( SDL_InitSubSystem( SDL_INIT_VIDEO ) );
    on_out_of_scope quit_video( []() { SDL_QuitSubSystem( SDL_INIT_VIDEO ); } );
    SDL_Window_Ptr window( SDL_CreateWindow( "Curtain panel", 800, 600, SDL_WINDOW_HIDDEN ) );
    REQUIRE( window );
    SDL_Renderer_Ptr renderer( SDL_CreateRenderer( window.get(), "gpu" ) );
    REQUIRE( renderer );
    fp3d_compositor::attach( renderer.get(), window.get() );
    on_out_of_scope cleanup( []() { fp3d_compositor::release(); } );
    fp3d_compositor::set_input_context( "DEFAULTMODE" );
    ImGui::CreateContext();
    on_out_of_scope close_context( []() { ImGui::DestroyContext(); } );
    auto &io = ImGui::GetIO();
    io.DisplaySize = ImVec2( 800, 600 );
    io.IniFilename = nullptr;
    REQUIRE( ImGui_ImplSDLRenderer3_Init( renderer.get() ) );
    on_out_of_scope shutdown( []() { ImGui_ImplSDLRenderer3_Shutdown(); } );
    for( const std::string mode : { "2d", "overhead", "first_person", "third_person" } ) {
        CAPTURE( mode );
        fp3d_compositor::restore_view_mode( mode );
        REQUIRE( fp3d_compositor::saved_view_mode() == mode );
        for( bool click : { true, false } ) {
            CAPTURE( click );
            {
                fp3d_curtain::panel panel( tripoint_abs_ms( 60, 59, 0 ), tripoint_abs_ms( 60, 60, 0 ) );
                const auto draw = [&] {
                    ImGui_ImplSDLRenderer3_NewFrame();
                    ImGui::NewFrame();
                    panel.draw();
                    ImGui::Render();
                };
                draw();
                draw();
                CHECK( panel.get_is_open() );
                CHECK( fp3d_compositor::overhead() == ( mode != "2d" ) );
                CHECK( fp3d_compositor::saved_view_mode() == mode );
                if( click ) {
                    io.AddMousePosEvent( 26, 26 );
                    draw();
                    io.AddMouseButtonEvent( 0, true );
                    draw();
                    io.AddMouseButtonEvent( 0, false );
                } else {
                    io.AddKeyEvent( ImGuiKey_Escape, true );
                }
                draw();
                CHECK_FALSE( panel.get_is_open() );
                io.AddKeyEvent( ImGuiKey_Escape, false );
            }
            CHECK( fp3d_compositor::saved_view_mode() == mode );
            CHECK( fp3d_compositor::overhead() == ( mode == "overhead" ) );
        }
    }
}

TEST_CASE( "fp3d_ui_style_is_independent_of_view_and_controls", "[.fp3d_ui_style]" )
{
    override_option view( "FP3D_VIEW", "auto" );
    REQUIRE( fp3d_compositor::requested() );
    REQUIRE( SDL_InitSubSystem( SDL_INIT_VIDEO ) );
    on_out_of_scope quit_video( []() { SDL_QuitSubSystem( SDL_INIT_VIDEO ); } );
    SDL_Window_Ptr window( SDL_CreateWindow( "UI style regression", 640, 480, SDL_WINDOW_HIDDEN ) );
    REQUIRE( window );
    SDL_SetHintWithPriority( SDL_HINT_GPU_DRIVER, "direct3d12", SDL_HINT_OVERRIDE );
    SDL_Renderer_Ptr renderer( SDL_CreateRenderer( window.get(), "gpu" ) );
    REQUIRE( renderer );
    on_out_of_scope cleanup( []() { fp3d_compositor::release(); } );
    fp3d_compositor::attach( renderer.get(), window.get() );
    fp3d_compositor::set_input_context( "DEFAULTMODE" );
    fp3d_snapshot::scene_snapshot scene;
    scene.hud.status = "3D status";
    fp3d_compositor::publish( scene );
    fp3d_hud::data hud;
    hud.status = "fresh 2D status";
    fp3d_compositor::publish_hud( hud );
    for( int mode = 0; mode < 3; ++mode ) {
        const auto controls = fp3d_compositor::controls();
        const bool is_3d = controls == fp3d_input::mode::first_person_3d;
        for( const std::string style : { "auto", "classic", "hud" } ) {
            CAPTURE( mode, style );
            override_option option( "FP3D_UI_STYLE", style );
            const bool hud_visible = style == "hud" || ( style == "auto" && is_3d );
            CHECK( fp3d_compositor::uses_hud() == hud_visible );
            CHECK( fp3d_compositor::controls() == controls );
            CHECK( fp3d_compositor::active() == is_3d );
            fp3d_compositor::set_viewport( 0, 0, 480, 480, 640, 480 );
            CHECK( fp3d_compositor::viewport_pixels()[2] == ( is_3d && hud_visible ? 640 : 480 ) );
            // Left-side native panels must also keep their space.
            fp3d_compositor::set_viewport( 160, 0, 480, 480, 640, 480 );
            CHECK( fp3d_compositor::viewport_pixels()[0] == 160 );
            CHECK( fp3d_compositor::viewport_pixels()[2] == 480 );
            if( is_3d && style == "classic" ) {
                fp3d_compositor::set_viewport( 0, 0, 480, 480, 640, 480 );
                SDL_SetRenderDrawColor( renderer.get(), 71, 93, 117, 255 );
                REQUIRE( SDL_RenderClear( renderer.get() ) );
                const SDL_Rect sidebar_pixel{ 600, 240, 1, 1 };
                Uint32 before = 0;
                Uint32 after = 0;
                REQUIRE( ReadRenderPixels( renderer.get(), &sidebar_pixel,
                                              SDL_PIXELFORMAT_RGBA8888, &before, 4 ) == 0 );
                fp3d_compositor::compose();
                REQUIRE( ReadRenderPixels( renderer.get(), &sidebar_pixel,
                                              SDL_PIXELFORMAT_RGBA8888, &after, 4 ) == 0 );
                CHECK( after == before );
            }
            const auto lines = fp3d_compositor::hud_lines();
            CHECK( lines.empty() == !hud_visible );
            if( hud_visible ) {
                REQUIRE_FALSE( lines.empty() );
                CHECK( lines.front() == ( is_3d ? "3D status" : "fresh 2D status" ) );
            }
            {
                const fp3d_compositor::scoped_native_modal_hud preparation( true );
                fp3d_compositor::set_input_context( "QUERY_YN" );
                CHECK( fp3d_compositor::hud_lines() == lines );
            }
            CHECK_FALSE( fp3d_compositor::native_modal_hud_active() );
            CHECK( fp3d_compositor::hud_lines() == lines );
            // The achievement popup uses the empty query_popup category. No
            // further gameplay input is dispatched before checking the HUD.
            {
                const fp3d_compositor::scoped_native_modal_hud achievement( true );
                fp3d_compositor::set_input_context( "" );
            }
            CHECK( fp3d_compositor::hud_lines() == lines );
            fp3d_compositor::set_input_context( "REALTIME_PANEL" );
            {
                const fp3d_compositor::scoped_native_modal_hud outer( true );
                {
                    const fp3d_compositor::scoped_native_modal_hud achievement( true );
                    fp3d_compositor::set_input_context( "" );
                }
                CHECK( fp3d_compositor::realtime_panel_active() );
            }
            fp3d_compositor::set_input_context( "INVENTORY" );
            CHECK( fp3d_compositor::hud_lines().empty() );
            fp3d_compositor::set_input_context( "DEFAULTMODE" );
        }
        fp3d_compositor::cycle_mode();
    }
    const auto check_inventory = []( bool modern_ui ) {
        std::string action = action_ident( ACTION_INVENTORY );
        fp3d_input::route_world_inventory( action );
        CHECK( action == ( modern_ui ? fp3d_input::inventory_panel : action_ident( ACTION_INVENTORY ) ) );
        std::string compare = action_ident( ACTION_COMPARE );
        fp3d_input::route_world_inventory( compare );
        CHECK( compare == action_ident( ACTION_COMPARE ) );
    };
    for( const bool three_d : { false, true } ) {
        for( const bool modern : { false, true } ) {
            for( const std::string style : { "classic", "hud" } ) {
                CAPTURE( three_d, modern, style );
                override_option option( "FP3D_UI_STYLE", style );
                fp3d_compositor::apply_modes( three_d, modern );
                const auto expected = !modern ? fp3d_input::mode::original_2d :
                                      three_d ? fp3d_input::mode::first_person_3d : fp3d_input::mode::modern_2d;
                CHECK( fp3d_compositor::view_3d() == three_d );
                CHECK( fp3d_compositor::active() == three_d );
                CHECK( fp3d_compositor::controls() == expected );
                CHECK( fp3d_compositor::uses_hud() == ( style == "hud" ) );
                check_inventory( style == "hud" );
                if( three_d ) {
                    const std::string saved = fp3d_compositor::saved_view_mode();
                    fp3d_compositor::restore_view_mode( "first_person" );
                    CHECK_FALSE( fp3d_compositor::has_time_controls() );
                    fp3d_compositor::restore_view_mode( "overhead" );
                    check_inventory( style == "hud" );
                    CHECK( fp3d_compositor::has_time_controls() == ( style == "hud" ) );
                    fp3d_compositor::restore_view_mode( saved );
                } else {
                    CHECK( fp3d_compositor::has_time_controls() == ( style == "hud" ) );
                }
                SDL_Event settings_key{};
                settings_key.type = SDL_EVENT_KEY_DOWN;
                settings_key.key.key = SDLK_F5;
                // F5 reaches the input dispatcher; it no longer changes modes directly.
                CHECK_FALSE( fp3d_compositor::process_event( settings_key ) );
                CHECK( fp3d_compositor::view_3d() == three_d );
                CHECK( fp3d_compositor::controls() == expected );
                CHECK( fp3d_input::resolve( expected,
                       input_event( 'w', input_event_t::keyboard_code ), 90 ).empty() == !modern );
            }
        }
    }
    // A guest returns from the settings dialog through the session overlay.
    // Re-entering the world must keep both choices, including mixed profiles.
    for( const bool three_d : { false, true } ) {
        for( const bool modern : { true, false, true } ) {
            for( const std::string style : { "hud", "classic", "hud" } ) {
                override_option option( "FP3D_UI_STYLE", style );
                fp3d_compositor::set_peer_session( true, true );
                fp3d_compositor::apply_modes( three_d, modern );
                fp3d_compositor::set_peer_session( true, false );
                const auto before_popup = fp3d_compositor::hud_lines();
                {
                    const fp3d_compositor::scoped_native_modal_hud achievement( true );
                    fp3d_compositor::set_input_context( "" );
                }
                CHECK( fp3d_compositor::hud_lines() == before_popup );
                CHECK_FALSE( fp3d_compositor::native_modal_hud_active() );
                CHECK( fp3d_compositor::uses_hud() == ( style == "hud" ) );
                CHECK( fp3d_compositor::view_3d() == three_d );
                CHECK( ( fp3d_compositor::controls() == fp3d_input::mode::original_2d ) == !modern );
            }
        }
    }
    fp3d_compositor::set_peer_session( false, false );
    fp3d_compositor::set_input_context( "DEFAULTMODE" );
    fp3d_compositor::add_map_overlay( { tripoint_abs_ms::zero, "footstep", 0, {} } );
    REQUIRE_FALSE( fp3d_compositor::map_overlays().empty() );
    fp3d_compositor::set_input_context( "MAIN_MENU" );
    CHECK( fp3d_compositor::hud_lines().empty() );
    CHECK( fp3d_compositor::map_overlays().empty() );
    fp3d_compositor::set_input_context( "MAIN_MENU" );
    fp3d_compositor::set_input_context( "DEFAULTMODE" );
    CHECK( fp3d_compositor::map_overlays().empty() );
}
TEST_CASE( "modern_2d_edge_pan_uses_scaled_renderer_coordinates", "[.modern_2d_edge_coordinates]" )
{
    REQUIRE( SDL_InitSubSystem( SDL_INIT_VIDEO ) );
    on_out_of_scope quit_video( []() { SDL_QuitSubSystem( SDL_INIT_VIDEO ); } );
    SDL_Window_Ptr window( SDL_CreateWindow( "2D edge coordinates regression", 640, 480, SDL_WINDOW_HIDDEN ) );
    REQUIRE( window );
    SDL_Renderer_Ptr renderer( SDL_CreateRenderer( window.get(), "software" ) );
    REQUIRE( renderer );
    for( const int scale : { 1, 2, 4 } ) {
        REQUIRE( SetLogicalRenderSize( renderer.get(), 640 * scale, 480 * scale ) == 0 );
        const point origin( 80 * scale, 24 * scale );
        const point size( 480 * scale, 432 * scale );
        for( const point mouse : { point( 80, 240 ), point( 559, 240 ), point( 320, 24 ),
                                  point( 320, 455 ), point( 80, 24 ), point( 559, 24 ),
                                  point( 80, 455 ), point( 559, 455 ) } ) {
            CAPTURE( scale, mouse );
            float x = 0;
            float y = 0;
            SDL_RenderCoordinatesFromWindow( renderer.get(), mouse.x, mouse.y, &x, &y );
            const point local = point( std::floor( x ), std::floor( y ) ) - origin;
            modern_2d_camera camera;
            for( int frame = 0; frame < 180; ++frame ) {
                camera.update( true, local, size, .016f );
            }
            const point pan = camera.pixels();
            if( mouse.x != 320 ) {
                CHECK( pan.x != 0 );
                CHECK( ( pan.x > 0 ) == ( mouse.x > 320 ) );
            }
            if( mouse.y != 240 ) {
                CHECK( pan.y != 0 );
                CHECK( ( pan.y > 0 ) == ( mouse.y > 240 ) );
            }
        }
    }
}

TEST_CASE( "fp3d_shader_list_rescan_finds_added_pack_without_selecting_it",
           "[fp3d][shader_list]" )
{
    const std::string selected = fp3d_shaderpacks::selected();
    std::string error;
    const auto initial = fp3d_shaderpacks::scan( &error );
    REQUIRE( error.empty() );
    const std::string fixture_id = "fp3d-ui-rescan-test-" + std::to_string( SDL_GetTicksNS() );
    const auto matches = [&]( const fp3d_shaderpacks::entry &pack ) {
        return pack.id == fixture_id;
    };
    CHECK( std::none_of( initial.begin(), initial.end(), matches ) );
    const auto path = std::filesystem::u8path( fp3d_shaderpacks::directory() ) / fixture_id;
    REQUIRE( std::filesystem::create_directory( path ) );
    on_out_of_scope cleanup( [&]() {
        std::error_code remove_error;
        std::filesystem::remove( path, remove_error );
    } );
    const auto refreshed = fp3d_shaderpacks::scan( &error );
    CHECK( error.empty() );
    CHECK( std::any_of( refreshed.begin(), refreshed.end(), matches ) );
    CHECK( fp3d_shaderpacks::selected() == selected );
}


TEST_CASE( "The Q wheel never lightens the world behind it", "[.][fp3d][wheel_exposure]" )
{
    override_option view_mode( "FP3D_VIEW", "2d" );
    override_option control_mode( "FP3D_CONTROLS", "classic" );
    REQUIRE( SDL_InitSubSystem( SDL_INIT_VIDEO ) );
    on_out_of_scope quit_video( []() { SDL_QuitSubSystem( SDL_INIT_VIDEO ); } );
    SDL_SetHintWithPriority( SDL_HINT_GPU_DRIVER, "direct3d12", SDL_HINT_OVERRIDE );
    SDL_Window_Ptr window( SDL_CreateWindow( "Q wheel exposure regression", 1280, 720, SDL_WINDOW_HIDDEN ) );
    REQUIRE( window );
    SDL_Renderer_Ptr renderer( SDL_CreateRenderer( window.get(), "gpu" ) );
    REQUIRE( renderer );
    fp3d_compositor::attach( renderer.get(), window.get() );
    on_out_of_scope release_compositor( []() { fp3d_compositor::release(); } );
    fp3d_compositor::set_input_context( "DEFAULTMODE" );
    fp3d_compositor::cycle_mode();
    REQUIRE( fp3d_compositor::controls() == fp3d_input::mode::modern_2d );
    CHECK_FALSE( fp3d_compositor::needs_separate_ui_overlay() );
    fp3d_compositor::set_viewport( 0, 0, 1280, 720, 1280, 720 );
    fp3d_compositor::set_input_context( "FP3D_WHEEL" );
    CHECK( fp3d_compositor::modern_2d_overlay_open() );
    CHECK( fp3d_compositor::needs_separate_ui_overlay() );

    ImGui::CreateContext();
    on_out_of_scope destroy_context( []() { ImGui::DestroyContext(); } );
    REQUIRE( ImGui_ImplSDL3_InitForSDLRenderer( window.get(), renderer.get() ) );
    on_out_of_scope shutdown_platform( []() { ImGui_ImplSDL3_Shutdown(); } );
    REQUIRE( ImGui_ImplSDLRenderer3_Init( renderer.get() ) );
    on_out_of_scope shutdown_renderer( []() { ImGui_ImplSDLRenderer3_Shutdown(); } );
    ImGui::GetIO().IniFilename = nullptr;
    ImFontConfig font;
    font.SizePixels = 18;
    REQUIRE( ImGui::GetIO().Fonts->AddFontDefault( &font ) );
    auto wheel = fp3d_quick_menu::create();
    const auto draw_menu = [&]( Uint8 gray ) {
        REQUIRE( SDL_SetRenderDrawColor( renderer.get(), gray, gray, gray, 255 ) );
        REQUIRE( SDL_RenderClear( renderer.get() ) );
        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
        wheel->draw();
        ImGui::Render();
        ImGui_ImplSDLRenderer3_RenderDrawData( ImGui::GetDrawData(), renderer.get() );
    };
    const auto check_scrim = [&]( Uint8 gray, int expected ) {
        draw_menu( gray );
        const SDL_Rect corner{ 12, 12, 1, 1 };
        const SDL_Surface_Ptr pixel( SDL_RenderReadPixels( renderer.get(), &corner ) );
        REQUIRE( pixel );
        Uint8 r, g, b, a;
        REQUIRE( SDL_ReadSurfacePixel( pixel.get(), 0, 0, &r, &g, &b, &a ) );
        CHECK( r == Approx( expected ).margin( 2 ) );
        CHECK( g == Approx( expected ).margin( 2 ) );
        CHECK( b == Approx( expected ).margin( 2 ) );
    };
    check_scrim( 0, 0 );
    check_scrim( 220, 149 );
    check_scrim( 0, 0 );
    for( int frame = 0; frame < 3; ++frame ) {
        ImGui::GetIO().AddMousePosEvent( 640, 220 );
        draw_menu( 0 );
    }
    ImGui::GetIO().AddMouseButtonEvent( 0, true );
    draw_menu( 0 );
    CHECK_FALSE( wheel->get_is_open() );
    CHECK( wheel->get_button_action() == action_ident( ACTION_THROW ) );
    fp3d_compositor::set_input_context( "DEFAULTMODE" );
    // The window is closed to input, but its UI adaptor still owns the layer.
    CHECK( fp3d_compositor::needs_separate_ui_overlay() );
    wheel.reset();
    CHECK_FALSE( fp3d_compositor::needs_separate_ui_overlay() );
}

TEST_CASE( "inspection_clipping_keeps_the_target_move_cost_and_lighting",
           "[mp_eye][mp_hud_rows]" )
{
    using fp3d_hud_layout::inspection_rows;
    using entry = fp3d_hud::data::message_entry;
    const std::vector<entry> details = {
        { "<color_red>Seat</color>", c_light_red },
        { "Long description spread across multiple lines with extra words", c_white },
        { "Move cost: 150", c_light_gray },
        { "光照：昏暗，远处的灯光不足以看清周围的事物。", c_yellow }
    };
    const auto narrow = inspection_rows( details, 16, 4 );
    REQUIRE( narrow.size() == 4 );
    CHECK( narrow[0].text == "Seat" );
    CHECK( narrow[0].color == c_light_red );
    CHECK( narrow[1].text.find( "…" ) != std::string::npos );
    CHECK( narrow[2].text == "Move cost: 150" );
    CHECK( narrow[3].text.find( "光照" ) == 0 );
    CHECK( narrow[3].color == c_yellow );
    for( const auto &row : narrow ) {
        CHECK( utf8_width( row.text ) <= 16 );
    }
    const auto tiny = inspection_rows( details, 1, 1 );
    REQUIRE( tiny.size() == 1 );
    CHECK( tiny.front().text == "…" );
    CHECK( inspection_rows( details, 0, 4 ).empty() );
    CHECK( inspection_rows( details, 16, 0 ).empty() );
    const auto wide = inspection_rows( details, 128, 14 );
    REQUIRE( wide.size() == details.size() );
    CHECK( wide.back().text == details.back().text );
}

TEST_CASE( "guest_inspection_follows_the_drawn_component_even_on_the_same_vehicle_tile",
           "[mp_eye][mp_part_pick]" )
{
    using fp3d_vehicle::role;
    using namespace fp3d_multiplayer;
    fp3d_snapshot::scene_snapshot scene;
    scene.origin = tripoint_abs_ms( 64, 64, 0 );
    auto &ground = scene.cells.emplace_back();
    ground.position = scene.origin;
    ground.terrain = "t_pavement";
    auto &car = scene.vehicles.emplace_back();
    car.origin = scene.origin;
    car.realtime_entity_id = 561;
    for( const auto kind : { role::frame, role::seat, role::roof } ) {
        auto &part = car.parts.emplace_back();
        part.index = static_cast<int>( car.parts.size() ) - 1;
        part.kind = kind;
        part.native_position = scene.origin;
        part.id = kind == role::roof ? "roof" : kind == role::seat ? "seat" : "frame";
        part.broken = kind == role::seat;
    }
    peer_view view;
    auto &self = view.players.emplace_back();
    self.x = 64.5;
    self.y = 63.5;
    self.z = view.terrain.z = 0;
    view.terrain.version = 10;
    auto &cell = view.terrain.cells[{ 64, 64 }];
    cell.changed_at = 8;
    cell.first = ground.terrain;
    cell.vehicle = "vp_roof";
    cell.sprite_vehicle = car.realtime_entity_id;
    cell.inspection_text = "Default roof";
    view.terrain.vehicles[car.realtime_entity_id] = std::make_shared<fp3d_vehicle::vehicle_view>( car );
    const fp3d_camera::offset eye{ 0, 0, 10 };
    const auto roof = fp3d_targeting::ray( scene, 0, 90, eye, 20, 0, 0, 1, true, true, 1.f );
    const auto seat = fp3d_targeting::cutaway_tile_target( scene, scene.origin );
    REQUIRE( roof );
    REQUIRE( seat );
    REQUIRE( roof->vehicle_entity_id == car.realtime_entity_id );
    REQUIRE( seat->vehicle_entity_id == car.realtime_entity_id );
    REQUIRE( roof->id == "roof" );
    REQUIRE( seat->id == "seat" );
    for( const auto *hit : { &*roof, &*seat, &*roof } ) {
        view.inspect_tile( scene.origin, false, 0, hit );
        REQUIRE( view.inspection );
        REQUIRE_FALSE( view.inspection->lines.empty() );
        CHECK( view.inspection->lines.front().text == vpart_id( hit->id )->name() );
        CHECK( view.inspection->lines.front().color == ( hit == &*seat ? c_light_red : c_white ) );
        CHECK( view.inspection->icon == "vp_" + hit->id );
    }
    view.inspect_tile( scene.origin, false );
    REQUIRE( view.inspection );
    CHECK( view.inspection->lines.front().text == "Default roof" );
    for( int variant = 0; variant < 5; ++variant ) {
        auto stale = *seat;
        switch( variant ) {
            case 0: ++stale.vehicle_entity_id; break;
            case 1: ++stale.vehicle_part; break;
            case 2: ++stale.vehicle_mount_x; break;
            case 3: stale.vehicle_origin.reset(); break;
            case 4: stale.id = "roof"; break;
        }
        view.inspect_tile( scene.origin, true, 0, &stale );
        CHECK_FALSE( view.inspection );
    }
    cell.remembered = true;
    view.inspect_tile( scene.origin, false, 0, &*seat );
    CHECK_FALSE( view.inspection );
}

TEST_CASE( "guest_minimap_projects_authorized_samples_with_native_settings", "[mp_minimap]" )
{
    constexpr int side = 2 * MAX_VIEW_DISTANCE + 1;
    constexpr SDL_Rect area{ 0, 0, side * 5, side * 3 };
    SDL_Surface_Ptr surface( SDL_CreateSurface( area.w, area.h, SDL_PIXELFORMAT_RGBA8888 ) );
    REQUIRE( surface );
    SDL_Renderer_Ptr renderer( SDL_CreateSoftwareRenderer( surface.get() ) );
    REQUIRE( renderer );
    restore_on_out_of_scope palette( windowsPalette );
    restore_on_out_of_scope colors( get_all_colors() );
    color_loader<SDL_Color>().load( windowsPalette );
    init_colors();
    GeometryRenderer_Ptr geometry = std::make_unique<DefaultGeometryRenderer>();
    pixel_minimap map( renderer, geometry );
    SDL_Texture_Ptr target( SDL_CreateTexture( renderer.get(), SDL_PIXELFORMAT_ARGB8888,
                            SDL_TEXTUREACCESS_TARGET, area.w, area.h ) );
    REQUIRE( target );
    observed_minimap data;
    data.tiles.push_back( { point::zero, c_white } );
    pixel_minimap_settings settings;
    settings.square_pixels = false;
    const auto draw = [&]() {
        map.set_settings( settings );
        map.draw_observed( area, data, target.get() );
        REQUIRE( SDL_GetRenderTarget( renderer.get() ) == nullptr );
        REQUIRE( SDL_SetRenderTarget( renderer.get(), target.get() ) );
        SDL_Surface_Ptr pixels( SDL_RenderReadPixels( renderer.get(), nullptr ) );
        REQUIRE( SDL_SetRenderTarget( renderer.get(), nullptr ) );
        REQUIRE( pixels );
        return pixels;
    };
    const auto sample = []( const SDL_Surface_Ptr &pixels, int x, int y ) {
        SDL_Color color{};
        REQUIRE( SDL_ReadSurfacePixel( pixels.get(), x, y, &color.r, &color.g, &color.b, &color.a ) );
        return static_cast<int>( color.r ) * 65536 + color.g * 256 + color.b;
    };
    const auto count = [&]( const SDL_Surface_Ptr &pixels ) {
        const int cx = area.w / 2;
        const int cy = area.h / 2;
        const int blank = sample( pixels, 1, 1 );
        int marked = 0;
        for( int y = cy - 8; y <= cy + 8; ++y ) {
            for( int x = cx - 8; x <= cx + 8; ++x ) {
                marked += sample( pixels, x, y ) != blank;
            }
        }
        return marked;
    };
    CHECK( count( draw() ) == 15 );
    const auto center_color = [&]() {
        return sample( draw(), area.w / 2, area.h / 2 );
    };
    data.tiles.front().color = c_green;
    const int bright = center_color();
    data.tiles.front().low = true;
    const int dim = center_color();
    CHECK( dim != bright );
    data.night_vision = true;
    CHECK( center_color() != dim );
    data.night_vision = false;
    data.tiles.front().low = false;
    settings.brightness = 50;
    CHECK( center_color() != bright );
    settings.brightness = 100;
    data.tiles.front().color = c_white;
    settings.mode = pixel_minimap_mode::squares;
    CHECK( count( draw() ) == 8 );
    settings.mode = pixel_minimap_mode::dots;
    CHECK( count( draw() ) == 1 );
    settings.mode = pixel_minimap_mode::solid;
    settings.square_pixels = true;
    CHECK( count( draw() ) == 9 );
    settings.scale_to_fit = true;
    map.set_type( pixel_minimap_type::iso );
    CHECK( count( draw() ) > 0 );
    data.tiles.clear();
    CHECK( count( draw() ) == 0 );
    data.actors.push_back( { point::zero, c_yellow } );
    settings.beacon_size = 1;
    const int small = count( draw() );
    REQUIRE( small > 0 );
    settings.beacon_size = 4;
    CHECK( count( draw() ) > small );
    map.set_type( pixel_minimap_type::ortho );
    settings.scale_to_fit = false;
    data.actors.front().color = c_white;
    const int steady = center_color();
    settings.beacon_blink_interval = 1;
    CHECK( center_color() == steady );
    data.actors.front().hostile = true;
    bool pulsed = false;
    for( int i = 0; i < 12 && !pulsed; ++i ) {
        pulsed = center_color() != steady;
        if( !pulsed ) {
            SDL_Delay( 10 );
        }
    }
    CHECK( pulsed );
}

TEST_CASE( "guest_survival_panel_renders_and_routes_live_menu_actions",
           "[mp_sidebar_render][mp_menu_render]" )
{
    SDL_Surface_Ptr surface( SDL_CreateSurface( 1280, 900, SDL_PIXELFORMAT_RGBA8888 ) );
    REQUIRE( surface );
    SDL_Renderer_Ptr renderer( SDL_CreateSoftwareRenderer( surface.get() ) );
    REQUIRE( renderer );
    restore_on_out_of_scope palette( windowsPalette );
    restore_on_out_of_scope colors( get_all_colors() );
    color_loader<SDL_Color>().load( windowsPalette );
    init_colors();
    ImGuiContext *previous = ImGui::GetCurrentContext();
    auto *context = ImGui::CreateContext();
    ImGui::SetCurrentContext( context );
    on_out_of_scope cleanup( [previous]() {
        ImGui::DestroyContext();
        ImGui::SetCurrentContext( previous );
    } );
    REQUIRE( ImGui_ImplSDLRenderer3_Init( renderer.get() ) );
    on_out_of_scope shutdown( []() { ImGui_ImplSDLRenderer3_Shutdown(); } );
    auto &io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = ImVec2( 1280, 900 );
    REQUIRE( io.Fonts->AddFontFromFileTTF( "data/font/unifont.ttf", 18, nullptr,
             io.Fonts->GetGlyphRangesChineseFull() ) );
    auto snapshot = std::make_shared<fp3d_multiplayer::inventory_snapshot>();
    using namespace fp3d_multiplayer;
    peer_view view;
    view.inventory = snapshot;
    const auto draw = [&]() {
        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui::NewFrame();
        ImGui::LogToBuffer();
        view.menu->draw();
        const std::string captured = GImGui->LogBuffer.c_str();
        ImGui::LogFinish();
        ImGui::Render();
        SDL_RenderClear( renderer.get() );
        ImGui_ImplSDLRenderer3_RenderDrawData( ImGui::GetDrawData(), renderer.get() );
        SDL_RenderPresent( renderer.get() );
        return captured;
    };
    SECTION( "guest context offers the pump, appliance and explicit NPC strike" ) {
        view.inventory.reset();
        auto &self = view.players.emplace_back();
        self.x = 4.5;
        self.y = 2.5;
        self.z = view.terrain.z = 0;
        view.terrain.version = 12;
        auto &cell = view.terrain.cells[{ 5, 2 }];
        const auto show = [&]() {
            view.menu.reset();
            view.target = peer_view::action_target{ 5, 2, 120, 120, 0, 0, 12, false, 0, false };
            view.service_menu( "" );
            REQUIRE( view.menu );
            draw();
            return draw();
        };
        cell.first = "t_gas_pump_a";
        CHECK( show().find( "Use Fuel Pump" ) != std::string::npos );
        cell.first = "t_diesel_pump";
        CHECK( show().find( "Use Fuel Pump" ) != std::string::npos );
        cell.first = "t_gas_pump_smashed";
        CHECK( show().find( "Use Fuel Pump" ) == std::string::npos );
        cell.first = "t_floor";
        cell.second = "f_oven";
        CHECK( show().find( "Connect to power grid" ) != std::string::npos );
        cell.second.clear();
        cell.vehicle = "vp_ap_oven";
        cell.grid.emplace().id = 90;
        CHECK( show().find( "Connect to power grid" ) != std::string::npos );
        cell.vehicle.clear();
        cell.grid.reset();
        auto &person = view.creatures[72];
        person.id = 72;
        person.x = 5.5;
        person.y = 2.5;
        person.z = 0;
        person.nickname = "Taylor";
        person.outfit.emplace();
        const auto people = show();
        CHECK( people.find( "Attack" ) != std::string::npos );
        CHECK( people.find( "Character Actions" ) != std::string::npos );
        CHECK_FALSE( view.confirmed_npc_attack );
    }
    SECTION( "Q held item panel stows in one click or reports no space" ) {
        const bool remote = GENERATE( false, true );
        const bool has_pack = GENERATE( false, true );
        CAPTURE( remote, has_pack );
        clear_avatar();
        clear_map();
        map &here = get_map();
        avatar guest;
        guest.set_body();
        guest.normalize();
        guest.setID( character_id( 82441 ) );
        guest.setpos( here, get_avatar().pos_bub( here ) + point::east );
        avatar &actor = remote ? guest : get_avatar();
        fp3d_inventory::hotbar bar;
        const fp3d_inventory::scoped_hotbar use( bar );
        if( has_pack ) {
            REQUIRE( actor.wear_item( item( itype_id( "backpack" ) ), false ) );
        }
        actor.set_wielded_item( item( itype_id( "rock" ) ) );
        actor.get_wielded_item()->realtime_item_id = 82442;
        inventory_session server;
        const auto reply = [&]( const std::string &request ) {
            server.next_request = {};
            view.inventory_deadline = std::chrono::steady_clock::now() + std::chrono::seconds( 2 );
            view.receive_inventory( server.handle( actor, here, request ) );
            REQUIRE( view.inventory );
            REQUIRE( view.inventory->page == fp3d_modern_ui::held_item_page );
        };
        view.inventory.reset();
        if( remote ) {
            view.inventory_start_page = fp3d_modern_ui::held_item_page;
            reply( "open" );
        } else {
            view.menu = fp3d_modern_ui::open_realtime( actor, here, fp3d_modern_ui::held_item_page );
        }
        REQUIRE( view.menu );
        draw();
        const char *label = fp3d_ui::text( "Stow in a suitable pocket", "放到背包合适位置" );
        const auto contents = draw();
        REQUIRE( contents.find( label ) != std::string::npos );
        CHECK( contents.find( fp3d_ui::text( "Choose carried container", "选择背包内容器" ) ) !=
               std::string::npos );
        // Hit the displayed button without assuming a particular font or UI scale.
        bool hovered = false;
        for( float y = io.DisplaySize.y / 2; y < io.DisplaySize.y && !hovered; y += 10 ) {
            io.AddMousePosEvent( io.DisplaySize.x / 2, y );
            draw();
            hovered = GImGui->HoveredWindow && GImGui->HoveredId == GImGui->HoveredWindow->GetID( label );
        }
        REQUIRE( hovered );
        io.AddMouseButtonEvent( ImGuiMouseButton_Left, true );
        draw();
        io.AddMouseButtonEvent( ImGuiMouseButton_Left, false );
        draw();
        if( remote ) {
            REQUIRE( view.inventory->pending.find( "stow" ) != std::string::npos );
            reply( view.inventory->pending );
        } else {
            const auto result = fp3d_modern_ui::take_realtime_operation( *view.menu );
            REQUIRE( result );
            const auto &op = std::get<fp3d_inventory::operation>( *result );
            REQUIRE( op.kind == fp3d_inventory::operation_kind::stow );
            std::string feedback;
            CHECK( fp3d_inventory::execute( op, actor, here, &feedback ) == has_pack );
            fp3d_modern_ui::update_realtime( *view.menu, false, true, feedback );
        }
        REQUIRE( view.menu );
        draw();
        const auto updated = draw();
        CHECK( ( updated.find( label ) == std::string::npos ) == has_pack );
        if( has_pack ) {
            CHECK_FALSE( actor.get_wielded_item() );
            CHECK( actor.has_amount( itype_id( "rock" ), 1 ) );
        } else {
            CHECK( updated.find( fp3d_ui::text( "No suitable pocket in your inventory.",
                                               "背包无合适位置" ) ) != std::string::npos );
            REQUIRE( actor.get_wielded_item() );
            CHECK( actor.get_wielded_item()->typeId() == itype_id( "rock" ) );
        }
        CHECK( here.i_at( actor.pos_bub( here ) ).empty() );
    }
    SECTION( "classic pickup navigation selects a row before confirming, locally and as guest" ) {
        restore_on_out_of_scope restore_manager( inp_mngr );
        inp_mngr = input_manager();
        inp_mngr.init();
        clear_avatar();
        clear_map();
        set_time_to_day();
        map &here = get_map();
        avatar &you = get_avatar();
        REQUIRE( fp3d_compositor::controls() == fp3d_input::mode::original_2d );
        const auto feet = you.pos_bub( here );
        here.build_map_cache( feet.z(), true );
        here.update_visibility_cache( feet.z() );
        const auto rock = here.add_item_or_charges_ret_loc( feet, item( itype_id( "rock" ) ) );
        const auto needle = here.add_item_or_charges_ret_loc( feet, item( itype_id( "needle_bone" ) ) );
        REQUIRE( rock );
        REQUIRE( needle );
        const auto press = [&]( ImGuiKey key ) {
            io.AddKeyEvent( key, true );
            draw();
            io.AddKeyEvent( key, false );
            draw();
        };
        SECTION( "local world and host panel" ) {
            view.inventory.reset();
            view.menu = fp3d_modern_ui::open_realtime( you, here, -1, std::nullopt, true );
            draw();
            draw();
            press( ImGuiKey_DownArrow );
            press( ImGuiKey_J );
            press( ImGuiKey_K );
            CHECK_FALSE( fp3d_modern_ui::take_realtime_operation( *view.menu ) );
            press( ImGuiKey_Enter );
            const auto result = fp3d_modern_ui::take_realtime_operation( *view.menu );
            REQUIRE( result );
            const auto &op = std::get<fp3d_inventory::operation>( *result );
            CHECK( op.kind == fp3d_inventory::operation_kind::pickup );
            REQUIRE( op.items.size() == 1 );
            CHECK( op.items.front().first == needle );
        }
        SECTION( "guest G request and host-authorized pickup" ) {
            avatar guest;
            guest.set_body();
            guest.normalize();
            guest.setpos( here, feet );
            REQUIRE( guest.wear_item( item( itype_id( "backpack" ) ), false ) );
            fp3d_inventory::hotbar bar;
            const fp3d_inventory::scoped_hotbar use( bar );
            inventory_session server;
            view.inventory.reset();
            view.pickup_request = 12;
            view.inventory_deadline = std::chrono::steady_clock::now() + std::chrono::seconds( 2 );
            view.receive_inventory( server.handle( guest, here, "quick_pickup:12" ) );
            REQUIRE( view.inventory );
            REQUIRE( view.inventory->nearby_pickup );
            REQUIRE( view.menu );
            draw();
            draw();
            press( ImGuiKey_J );
            press( ImGuiKey_DownArrow );
            REQUIRE( view.inventory->pending.empty() );
            press( ImGuiKey_Enter );
            REQUIRE( view.inventory->pending.find( "pickup_many" ) != std::string::npos );
            server.next_request = {};
            server.handle( guest, here, view.inventory->pending );
            CHECK_FALSE( rock );
            CHECK( needle );
            CHECK( guest.pos_bub( here ) == feet );
        }
    }
    SECTION( "cable paging retains its own invocation until the new page arrives" ) {
        view.inventory.reset();
        auto &offer = view.selection_offer;
        offer.assignment = 19;
        offer.cable = true;
        offer.link_more = true;
        offer.options.emplace_back( 1, "Original lead" );
        view.service_menu( "" );
        REQUIRE( view.menu );
        draw();
        const auto first = draw();
        REQUIRE( first.find( "Next page" ) != std::string::npos );
        REQUIRE( first.find( "Original lead" ) != std::string::npos );
        ImGuiWindow *window = nullptr;
        for( auto *candidate : GImGui->Windows ) {
            if( candidate->Active && std::string_view( candidate->Name ).find( "Tile Actions##" ) == 0 ) {
                window = candidate;
                break;
            }
        }
        REQUIRE( window );
        ImGui::ActivateItemByID( ImHashStr( "Next page", 0, window->GetID( 1 ) ) );
        draw();
        view.service_menu( "" );
        REQUIRE_FALSE( view.menu );
        REQUIRE( view.selection_menu );
        CHECK_FALSE( view.selection_answered );
        view.service_menu( "" );
        CHECK_FALSE( view.menu );
        offer.link_more = false;
        offer.link_first = vehicle_session::link_page_size;
        offer.options = { { offer.link_first + 1, "Last lead" } };
        view.service_menu( "" );
        REQUIRE( view.menu );
        draw();
        const auto last = draw();
        CHECK( last.find( "Last lead" ) != std::string::npos );
        CHECK( last.find( "Original lead" ) == std::string::npos );
        CHECK( last.find( "Previous page" ) != std::string::npos );
        CHECK( last.find( "Next page" ) == std::string::npos );
        offer = {};
        view.service_menu( "" );
        CHECK_FALSE( view.menu );
        CHECK_FALSE( view.selection_menu );
    }
    SECTION( "guest menu follows the local transparency slider while open" ) {
        using namespace fp3d_survival_transparency;
        override_option style( "FP3D_UI_STYLE", "hud" );
        view.menu = fp3d_modern_ui::open_peer_inventory( snapshot, &renderer );
        REQUIRE( view.menu );
        draw();
        for( const int transparency : { minimum, default_value, maximum } ) {
            CAPTURE( transparency );
            override_option background( option, std::to_string( transparency ) );
            draw();
            const ImU32 rgb = fp3d_compositor::uses_hud() ? fp3d_survival_style::background :
                              IM_COL32_BLACK;
            const ImU32 tint = ( rgb & ~IM_COL32_A_MASK ) |
                               ( static_cast<ImU32>( window_opacity( transparency ) * 255.f + .5f ) << IM_COL32_A_SHIFT );
            bool found = false;
            for( const ImDrawList *list : ImGui::GetDrawData()->CmdLists ) {
                for( const ImDrawVert &vertex : list->VtxBuffer ) {
                    found |= vertex.col == tint;
                }
            }
            CHECK( found );
        }
    }
    SECTION( "inventory shortcut shows only the backpack" ) {
        snapshot->use_menu.backpack_only = true;
        view.menu = fp3d_modern_ui::open_peer_inventory( snapshot, &renderer );
        draw();
        const auto page = draw();
        CHECK( page.find( "Character Equipment" ) != std::string::npos );
        CHECK( page.find( "Drop Items" ) == std::string::npos );
        CHECK( page.find( "Drag here to drop at your feet" ) != std::string::npos );
        CHECK( page.find( "Crafting" ) == std::string::npos );
        CHECK( page.find( "Missions" ) == std::string::npos );
    }
    SECTION( "guest can box select vertically from the nearby left gutter" ) {
        snapshot->feet = tripoint_abs_ms( 152, 161, 0 );
        snapshot->placements.push_back( { *snapshot->feet, "Ground", 0, false } );
        auto &group = snapshot->view.groups.emplace_back();
        group.name = "Ground";
        group.nearby = true;
        group.entries = { 0, 1, 2 };
        for( int i = 0; i < 3; ++i ) {
            snapshot->view.entries.push_back( { {}, "Stone", group.name, true } );
            auto &detail = snapshot->details.emplace_back();
            detail.id = 100 + i;
            detail.sprite = "rock";
            detail.count = 1;
        }
        view.menu = fp3d_modern_ui::open_peer_inventory( snapshot, &renderer );
        draw();
        draw();
        ImGuiWindow *list = nullptr;
        for( auto *window : GImGui->Windows ) {
            if( window->Active && std::string_view( window->Name ).find( "/##拾取列表" ) != std::string_view::npos ) {
                list = window;
            }
        }
        REQUIRE( list );
        const auto mouse = [&]( float x, float y, bool down ) {
            io.AddMousePosEvent( list->DC.CursorStartPos.x + x, list->DC.CursorStartPos.y + y );
            io.AddMouseButtonEvent( ImGuiMouseButton_Left, down );
            draw();
        };
        mouse( 18, 51, false );
        mouse( 18, 51, true );
        mouse( 18, 104, true );
        CHECK_FALSE( ImGui::GetDragDropPayload() );
        mouse( 18, 104, false );
        const auto selected = ImGui::GetColorU32( fp3d_survival_style::selected,
                              fp3d_survival_transparency::child_opacity(
                                  get_option<int>( fp3d_survival_transparency::option ) ) );
        CHECK( std::count_if( list->DrawList->VtxBuffer.begin(), list->DrawList->VtxBuffer.end(),
        [&]( const ImDrawVert &v ) {
            return v.col == selected;
        } ) >= 24 );
        mouse( 62, 51, false );
        mouse( 62, 51, true );
        mouse( 120, 51, true );
        REQUIRE( ImGui::GetDragDropPayload() );
        CHECK( ImGui::GetDragDropPayload()->IsDataType( "FP3D_ITEM" ) );
        ImGuiWindow *sources = nullptr;
        for( auto *window : GImGui->Windows ) {
            if( window->Active && std::string_view( window->Name ).find( "/##拾取来源" ) != std::string_view::npos ) {
                sources = window;
            }
        }
        REQUIRE( sources );
        const float x = sources->DC.CursorStartPos.x + 16 - list->DC.CursorStartPos.x;
        const float y = sources->DC.CursorStartPos.y + 16 - list->DC.CursorStartPos.y;
        mouse( x, y, true );
        mouse( x, y, false );
        CHECK( snapshot->pending.find( "\"place\"" ) != std::string::npos );
        CHECK( snapshot->pending.find( "152" ) != std::string::npos );
        CHECK( snapshot->pending.find( "161" ) != std::string::npos );
    }
    SECTION( "guest drop picker keeps checks across category and container views" ) {
        snapshot->use_menu.active = true;
        snapshot->use_menu.dropping = true;
        snapshot->view.entries.resize( 2 );
        snapshot->details.resize( 2 );
        snapshot->view.groups.resize( 1 );
        snapshot->view.groups.front().name = "Carried";
        snapshot->view.groups.front().entries = { 0, 1 };
        snapshot->view.entries[1].nearby = true;
        snapshot->details[0].sprite = "rock";
        snapshot->details[0].id = 72;
        snapshot->details[0].count = 1;
        snapshot->page_selection.insert( 0 );
        view.menu = fp3d_modern_ui::open_peer_inventory( snapshot, &renderer );
        draw();
        const auto tree = draw();
        CHECK( tree.find( "Confirm drop" ) != std::string::npos );
        CHECK( tree.find( "1 selected" ) != std::string::npos );
        CHECK( tree.find( "Carried" ) != std::string::npos );
        snapshot->use_menu.containers = false;
        const auto categories = draw();
        CHECK( categories.find( "1 selected" ) != std::string::npos );
        CHECK( categories.find( "Carried" ) == std::string::npos );
    }
    SECTION( "the guest map speed picker binds the chosen limit to the current driver" ) {
        override_option view_mode( "FP3D_VIEW", "2d" );
        GeometryRenderer_Ptr geometry = std::make_unique<DefaultGeometryRenderer>();
        tileset_cache cache;
        restore_on_out_of_scope restore_tiles( tilecontext );
        tilecontext = std::make_shared<cata_tiles>( renderer, geometry, cache );
        tilecontext->load_tileset( "retrodays", false, false, false );
        REQUIRE( tilecontext->is_valid() );
        snapshot->page = 4;
        snapshot->revision = 1;
        snapshot->aboard = true;
        snapshot->player = tripoint_abs_omt( 21, 32, 0 );
        view.menu = fp3d_modern_ui::open_peer_inventory( snapshot, &renderer );
        draw();
        const auto label = fp3d_ui::text( "Autodrive speed limit", "自动驾驶限速" );
        CHECK( draw().find( label ) == std::string::npos );
        snapshot->driver_vehicle = 419;
        REQUIRE( draw().find( label ) != std::string::npos );
        const auto active_window = []( std::string_view name ) -> ImGuiWindow * {
            for( auto *candidate : GImGui->Windows ) {
                if( candidate->Active && std::string_view( candidate->Name ).find( name ) != std::string_view::npos ) {
                    return candidate;
                }
            }
            return nullptr;
        };
        auto *sidebar = active_window( fp3d_ui::text( "/Map Markers", "/地图标记" ) );
        REQUIRE( sidebar );
        ImGui::ActivateItemByID( sidebar->GetID( "##autodrive_kmh" ) );
        draw();
        draw();
        auto *picker = active_window( "##Combo_" );
        REQUIRE( picker );
        ImGui::ActivateItemByID( picker->GetID( fp3d_ui::text( "45 km/h", "45 公里/小时" ) ) );
        draw();
        CHECK( snapshot->autodrive_kmh == 45 );
        CHECK( snapshot->pending_speed_vehicle == 419 );
        CHECK_FALSE( snapshot->destination );
        view.menu.reset();
    }
    SECTION( "guest map wheel updates the requested atlas without moving the selection" ) {
        snapshot->page = 4;
        snapshot->revision = 1;
        snapshot->map_radius = 12;
        snapshot->player = tripoint_abs_omt( 21, 32, 0 );
        view.menu = fp3d_modern_ui::open_peer_inventory( snapshot, &renderer );
        draw();
        draw();
        REQUIRE( snapshot->map_center == snapshot->player );
        const auto selection = snapshot->map_selection;
        ImGuiWindow *canvas = nullptr;
        for( auto *child : GImGui->Windows ) {
            if( child->Active && std::string_view( child->Name ).find(
                    fp3d_ui::text( "/Map View", "/地图画布" ) ) != std::string_view::npos ) {
                canvas = child;
                break;
            }
        }
        REQUIRE( canvas );
        const ImVec2 center = canvas->InnerRect.GetCenter();
        io.AddMousePosEvent( center.x, center.y );
        draw();
        io.AddMouseWheelEvent( 0.f, 1.f );
        draw();
        CHECK( snapshot->map_radius == 8 );
        CHECK_FALSE( snapshot->atlas_request().empty() );
        CHECK( snapshot->atlas_radius == 8 );
        io.AddMouseWheelEvent( 0.f, -1.f );
        draw();
        CHECK( snapshot->map_radius == 12 );
        CHECK_FALSE( snapshot->atlas_request().empty() );
        CHECK( snapshot->atlas_radius == 12 );
        CHECK( snapshot->map_center == snapshot->player );
        CHECK( snapshot->map_selection == selection );
    }
    SECTION( "profile skill labels remain literal across remote health revisions" ) {
        snapshot->page = 1;
        snapshot->profile.skills = { { "急救 100% %s", "Description %d", 2, 4, 35 } };
        view.menu = fp3d_modern_ui::open_peer_inventory( snapshot, &renderer );
        draw();
        CHECK( draw().find( "急救 100% %s  2 / 4" ) != std::string::npos );
        for( int frame = 0; frame < 24; ++frame ) {
            const std::string name = "技能" + std::to_string( frame );
            snapshot->profile.skills = { { name, "Skill details", frame, frame + 1, 50 } };
            ++snapshot->health_revision;
            const std::string text = draw();
            CHECK( text.find( name + "  " + std::to_string( frame ) + " / " +
                              std::to_string( frame + 1 ) ) != std::string::npos );
            CHECK( text.find( "急救 100%" ) == std::string::npos );
        }
        snapshot->profile.skills.clear();
        ++snapshot->health_revision;
        CHECK( draw().find( "技能23" ) == std::string::npos );
    }
    SECTION( "sidebar widgets and map visibility refresh without reopening" ) {
        snapshot->page = 8;
        snapshot->profile.sidebar_name = "Guest layout";
        snapshot->profile.sidebar_rows = { "<color_green>Equipped hammer</color>", "Guest compass" };
        snapshot->sidebar.mission = "Guest mission";
        snapshot->sidebar.slots = { "Guest slot" };
        snapshot->profile.sidebar_map = true;
        snapshot->minimap.actors.push_back( { point::zero, c_white } );
        snapshot->minimap.tiles.push_back( { point::east, c_green } );
        view.menu = fp3d_modern_ui::open_peer_inventory( snapshot, &renderer );
        draw();
        const std::string enabled = draw();
        CHECK( enabled.find( "Guest layout" ) != std::string::npos );
        CHECK( enabled.find( "Equipped hammer" ) < enabled.find( "Guest compass" ) );
        CHECK( enabled.find( "Guest compass" ) != std::string::npos );
        CHECK( enabled.find( "Guest mission" ) != std::string::npos );
        CHECK( enabled.find( "Guest slot" ) != std::string::npos );
        CHECK( enabled.find( "Pixel Minimap" ) != std::string::npos );
        if( const char *path = std::getenv( "CDDA_GUEST_SIDEBAR_BMP" ) ) {
            CHECK( SDL_SaveBMP( surface.get(), path ) );
        }
        snapshot->profile.sidebar_map = false;
        snapshot->profile.sidebar_rows = { "New equipment" };
        ++snapshot->health_revision;
        const std::string disabled = draw();
        CHECK( disabled.find( "Equipped hammer" ) == std::string::npos );
        CHECK( disabled.find( "New equipment" ) != std::string::npos );
        CHECK( disabled.find( "Pixel Minimap" ) == std::string::npos );
    }
    SECTION( "follower route preview belongs only to the current reply" ) {
        snapshot->revision = 31;
        view.menu = fp3d_modern_ui::open_peer_inventory( snapshot, &renderer );
        draw();
        view.receive_talk( R"(talk:{"revision":31,"step":3,"entity":5,"name":"Scout","history":"ETA",
                        "lines":["Cancel","Confirm route"],"travel_route":[[9,7,0],[8,7,0],[7,7,0]]})" );
        REQUIRE( view.talking );
        draw();
        const auto shown = draw();
        CHECK( shown.find( "Follower route" ) != std::string::npos );
        CHECK( shown.find( "(7,7,0)" ) != std::string::npos );
        // Reply captions use AddText, so click the second row instead of searching ImGui's log.
        ImGuiWindow *replies = nullptr;
        for( auto *child : GImGui->Windows ) {
            if( child->Active && std::string_view( child->Name ).find( "/Reply Options_" ) != std::string_view::npos ) {
                replies = child;
            }
        }
        REQUIRE( replies );
        const auto start = replies->DC.CursorStartPos;
        io.AddMousePosEvent( start.x + 16, start.y + 62 );
        draw();
        io.AddMouseButtonEvent( 0, true );
        draw();
        io.AddMouseButtonEvent( 0, false );
        draw();
        auto *dialogue = dynamic_cast<fp3d_dialogue::window *>( view.menu.get() );
        REQUIRE( dialogue );
        std::string action;
        dialogue->handle_action( action );
        CHECK( action == "CONFIRM" );
        CHECK_FALSE( snapshot->map_center );
        view.receive_talk( R"(talk:{"revision":31,"step":4,"entity":5,"name":"Scout",
                        "history":"On the way","lines":["OK"]})" );
        CHECK( draw().find( "Follower route" ) == std::string::npos );
    }
    SECTION( "Escape shortcuts expand only the requested personal settings" ) {
        const int target = GENERATE( 0, 1, 2 );
        CAPTURE( target );
        snapshot->page = 7;
        snapshot->more_section = 3;
        snapshot->focus_setting = target == 0 ? ACTION_AUTOPICKUP : target == 1 ? ACTION_COLOR : ACTION_AUTONOTES;
        view.menu = fp3d_modern_ui::open_peer_inventory( snapshot, &renderer );
        draw();
        const auto settings = draw();
        CHECK( snapshot->focus_setting == ACTION_NULL );
        CHECK( ( settings.find( "Enable for this character" ) != std::string::npos ) == ( target == 0 ) );
        CHECK( ( settings.find( "Base color theme" ) != std::string::npos ) == ( target == 1 ) );
        CHECK( settings.find( "Mark known stair connections" ) != std::string::npos );
        CHECK( snapshot->local_menu == ACTION_NULL );
        CHECK( snapshot->pending.empty() );
    }
    SECTION( "the Use Item repair chooser addresses a target outside the inventory page" ) {
        snapshot->revision = 47;
        snapshot->use_index = 0;
        snapshot->sidebar.slots.resize( 8 );
        auto &group = snapshot->view.groups.emplace_back();
        group.entries.push_back( 0 );
        group.name = "Held";
        snapshot->view.entries.push_back( { {}, "Held kit", group.name, false } );
        auto &kit = snapshot->details.emplace_back();
        kit.id = 9111;
        kit.sprite = "tailors_kit";
        kit.count = 1;
        snapshot->use_choices.push_back( { "repair", "Repair item", {}, true, false } );
        auto &picker = snapshot->repair_picker.emplace();
        picker.page = 1;
        picker.from_tool = true;
        picker.rows.push_back( { 9111, 9456, "Damaged ball", false, true } );
        picker.rows.push_back( { 9111, 9457, "Damaged gloves", true, false } );
        view.menu = fp3d_modern_ui::open_peer_inventory( snapshot, &renderer );
        draw();
        draw();
        auto *modal = ImGui::FindWindowByName( "Use Item" );
        REQUIRE( modal );
        REQUIRE( modal->Active );
        ImGui::ActivateItemByID( ImHashStr( "##use_choices", 0, modal->GetID( 0 ) ) );
        draw();
        const auto choices = draw();
        REQUIRE( choices.find( "Damaged ball" ) != std::string::npos );
        CHECK( choices.find( "missing materials" ) != std::string::npos );
        CHECK( choices.find( "Previous page" ) != std::string::npos );
        ImGuiWindow *combo = nullptr;
        for( auto *window : GImGui->Windows ) {
            if( window->Active && std::string_view( window->Name ).find( "##Combo_" ) == 0 ) {
                combo = window;
            }
        }
        REQUIRE( combo );
        ImGui::ActivateItemByID( ImHashStr( "Damaged ball", 0, combo->GetID( 0 ) ) );
        draw();
        CAPTURE( snapshot->pending );
        CHECK( snapshot->pending.find( "repair_once" ) != std::string::npos );
        CHECK( snapshot->pending.find( "\"kit\":9111" ) != std::string::npos );
        CHECK( snapshot->pending.find( "\"garment\":9456" ) != std::string::npos );
        CHECK( snapshot->pending.find( "\"page\":1" ) != std::string::npos );
    }
    SECTION( "guest implant pickers send the displayed socket and selection" ) {
        const bool extract = GENERATE( true, false );
        CAPTURE( extract );
        snapshot->revision = 45;
        snapshot->page = 10;
        snapshot->sidebar.slots.resize( 8 );
        const bionic_id id( extract ? "bio_water_extractor" : "bio_blade" );
        snapshot->implants.push_back( { id, 23, false, true, -1, false } );
        auto &bio = snapshot->implants.back();
        if( extract ) {
            bio.targeted = true;
            snapshot->target_implant = bio.uid;
            auto &picker = snapshot->extraction.emplace();
            picker.available = 6;
            picker.selected = 1;
            picker.more = true;
            picker.source = "Test corpse";
            snapshot->target_sites = { "[x] Test bottle" };
        } else {
            bio.socket = true;
            bio.paged_weapons = true;
            bio.weapon_page = 4;
            bio.candidates = { "Spare blade", "Chosen blade" };
            bio.weapon_ids = { 8601, 8602 };
        }
        view.menu = fp3d_modern_ui::open_peer_inventory( snapshot, &renderer );
        draw();
        const auto initial = draw();
        CAPTURE( initial );
        ImGuiWindow *panel = nullptr;
        for( auto *window : GImGui->Windows ) {
            if( window->Active && std::string_view( window->Name ).find( "Ability Actions" ) != std::string_view::npos ) {
                panel = window;
                break;
            }
        }
        REQUIRE( panel );
        const auto scope = panel->GetID( 23 );
        if( extract ) {
            REQUIRE( initial.find( "Test corpse" ) != std::string::npos );
            REQUIRE( initial.find( "[x] Test bottle" ) != std::string::npos );
            ImGui::ActivateItemByID( ImHashStr( "Next page", 0, scope ) );
            draw();
            CHECK( snapshot->pending.find( "bionic_water_page" ) != std::string::npos );
            snapshot->pending.clear();
            ImGui::ActivateItemByID( ImHashStr( "Extract water", 0, scope ) );
            draw();
            CHECK( snapshot->pending.find( "bionic_fill" ) != std::string::npos );
        } else {
            REQUIRE( initial.find( "Page 5" ) != std::string::npos );
            ImGui::ActivateItemByID( ImHashStr( "##implant_weapon", 0, scope ) );
            draw();
            REQUIRE( draw().find( "Chosen blade" ) != std::string::npos );
            ImGuiWindow *combo = nullptr;
            for( auto *window : GImGui->Windows ) {
                if( window->Active && std::string_view( window->Name ).find( "##Combo_" ) == 0 ) {
                    combo = window;
                }
            }
            REQUIRE( combo );
            ImGui::ActivateItemByID( ImHashStr( "Chosen blade", 0, combo->GetID( "8602" ) ) );
            draw();
            CHECK( snapshot->pending.find( "bionic_weapon" ) != std::string::npos );
            CHECK( snapshot->pending.find( "\"page\":4" ) != std::string::npos );
            CHECK( snapshot->pending.find( "\"weapon\":8602" ) != std::string::npos );
        }
        CHECK( snapshot->pending.find( "\"uid\":23" ) != std::string::npos );
        CHECK( snapshot->pending.find( "\"revision\":45" ) != std::string::npos );
    }
    SECTION( "Use opens a guest chooser and sends only the selected item and row" ) {
        const bool deploy = GENERATE( true, false );
        CAPTURE( deploy );
        snapshot->revision = 42;
        snapshot->use_index = 0;
        snapshot->sidebar.slots.resize( 8 );
        auto &group = snapshot->view.groups.emplace_back();
        group.entries.push_back( 0 );
        group.name = "Held";
        snapshot->view.entries.push_back( { {}, "Selected kit", group.name, false } );
        auto &kit = snapshot->details.emplace_back();
        kit.id = 8123;
        kit.sprite = deploy ? "apartment_fridge" : "tent_kit";
        kit.count = 1;
        const std::string command = deploy ? "deploy_appliance" : "pitch";
        snapshot->use_choices.push_back( { command, "Choose site", {}, true, false } );
        if( deploy ) {
            snapshot->deployments[command].sites = { { "East", 0 }, { "South", 0 } };
        } else {
            kit.tent_directions.labels = std::make_shared<std::vector<std::string>>(
                                                std::initializer_list<std::string>{ "East", "South" } );
        }
        view.menu = fp3d_modern_ui::open_peer_inventory( snapshot );
        draw();
        const auto initial = draw();
        REQUIRE( initial.find( "Selected kit" ) != std::string::npos );
        auto *modal = ImGui::FindWindowByName( "Use Item" );
        REQUIRE( modal );
        REQUIRE( modal->Active );
        ImGui::ActivateItemByID( ImHashStr( deploy ? "##deploy" : "##use_choices", 0, modal->GetID( 0 ) ) );
        draw();
        const auto choices = draw();
        REQUIRE( choices.find( "South" ) != std::string::npos );
        REQUIRE( snapshot->pending.empty() );
        ImGuiWindow *combo = nullptr;
        for( auto *window : GImGui->Windows ) {
            if( window->Active && std::string_view( window->Name ).find( "##Combo_" ) == 0 ) {
                combo = window;
            }
        }
        REQUIRE( combo );
        ImGui::ActivateItemByID( deploy ? ImHashStr( "South", 0, combo->GetID( 1 ) ) : combo->GetID( "South" ) );
        draw();
        CAPTURE( snapshot->pending );
        CHECK( snapshot->pending.find( command ) != std::string::npos );
        CHECK( snapshot->pending.find( "\"slot\":1" ) != std::string::npos );
        if( deploy ) {
            CHECK( snapshot->pending.find( "8123" ) != std::string::npos );
        }
    }
    SECTION( "reopening cargo restores selection before the next page request" ) {
        snapshot->revision = 42;
        snapshot->item_page = 1;
        snapshot->more_items = true;
        snapshot->page_selection = { 0, 1 };
        snapshot->sidebar.slots.resize( 8 );
        auto &cargo = snapshot->view.groups.emplace_back();
        cargo.name = "Guest cargo";
        cargo.nearby = true;
        cargo.vehicle = true;
        cargo.tile = tripoint_abs_ms( 25, 17, 0 );
        cargo.source_sprite = "vp_cargo_space";
        snapshot->selected_source = fp3d_inventory::pickup_source_key{ *cargo.tile, true };
        for( size_t row = 0; row < 2; ++row ) {
            cargo.entries.push_back( row );
            snapshot->view.entries.push_back( { {}, "rock", cargo.name, true } );
            auto &item = snapshot->details.emplace_back();
            item.id = row + 423;
            item.sprite = "rock";
            item.count = 1;
        }
        view.menu = fp3d_modern_ui::open_peer_inventory( snapshot );
        draw();
        REQUIRE( draw().find( "2 selected" ) != std::string::npos );
        ImGuiWindow *panel = nullptr;
        for( auto *child : GImGui->Windows ) {
            if( child->Active && std::string_view( child->Name ).find( "Survival Menu##" ) == 0 &&
                !child->ParentWindow ) {
                panel = child;
                break;
            }
        }
        REQUIRE( panel );
        ImGui::ActivateItemByID( panel->GetID( "Next page" ) );
        draw();
        CHECK( snapshot->pending.find( "inventory_page" ) != std::string::npos );
        CHECK( snapshot->pending.find( "indices" ) != std::string::npos );
        snapshot->pending.clear();
        ImGui::ActivateItemByID( panel->GetID( "Clear selection" ) );
        draw();
        CHECK( draw().find( "2 selected" ) == std::string::npos );
        ImGui::ActivateItemByID( panel->GetID( "Previous page" ) );
        draw();
        CHECK( snapshot->pending.find( "inventory_page" ) != std::string::npos );
        CHECK( snapshot->pending.find( "indices" ) == std::string::npos );
    }
    SECTION( "More menu" ) {
        snapshot->page = 7;
        snapshot->revision = 55;
        snapshot->history.push_back( { "Today", "Observer message", c_yellow } );
        snapshot->faction_names.emplace_back( "Observer faction" );
        view.menu = fp3d_modern_ui::open_peer_inventory( snapshot );
        draw();
        const auto window = []( std::string_view name ) -> ImGuiWindow * {
            for( auto *child : GImGui->Windows ) {
                if( child->Active && std::string_view( child->Name ).find( name ) != std::string_view::npos ) {
                    return child;
                }
            }
            return nullptr;
        };
        auto *categories = window( "/More Categories_" );
        auto *content = window( "/More Content_" );
        REQUIRE( categories );
        REQUIRE( content );
        const auto activate = [&]( ImGuiWindow *parent, const char *label ) {
            CAPTURE( label );
            ImGui::ActivateItemByID( parent->GetID( label ) );
            draw();
            return draw();
        };
        SECTION( "category mouse click and settings dispatch stay local" ) {
            // Once admission has finished the temporary guest world no longer exists.
            REQUIRE( world_generator );
            restore_on_out_of_scope active_world( world_generator->active_world );
            world_generator->active_world = nullptr;
            snapshot->room_mods = { mod_id( "dda" ), mod_id( "test_data" ) };
            const ImVec2 start = categories->DC.CursorStartPos;
            io.AddMousePosEvent( start.x + 10, start.y + 3 * ( categories->CalcFontSize() +
                                 ImGui::GetStyle().ItemSpacing.y ) + 8 );
            draw();
            io.AddMouseButtonEvent( 0, true );
            draw();
            io.AddMouseButtonEvent( 0, false );
            draw();
            REQUIRE( snapshot->more_section == 3 );
            const auto settings = draw();
            CHECK( settings.find( "Auto Pickup Rules" ) != std::string::npos );
            CHECK( settings.find( "Auto Note Rules" ) != std::string::npos );
            CHECK( settings.find( "Color Settings" ) != std::string::npos );
            CHECK( settings.find( "Active World Mods" ) != std::string::npos );
            for( const auto &[label, action] : std::vector<std::pair<const char *, action_id>>{
                     { "2D / 3D Keybindings", ACTION_KEYBINDINGS }, { "Game Settings", ACTION_OPTIONS },
                     { "Browse active mods", ACTION_WORLD_MODS }, { "Help", ACTION_HELP }
                 } ) {
                CAPTURE( label );
                activate( content, label );
                CHECK( std::exchange( snapshot->local_menu, ACTION_NULL ) == action );
                CHECK( snapshot->pending.empty() );
            }
            auto &gestures = fp3d_input::world_gestures();
            restore_on_out_of_scope saved( gestures );
            gestures.set_hold_delay( 800 );
            activate( content, "Reset to 250 ms" );
            CHECK( gestures.hold_delay() == 250 );
            CHECK( snapshot->pending.empty() );
            activate( content, "Mark known stair connections" );
            CHECK( snapshot->pending.find( "note_rule" ) != std::string::npos );
            CHECK( snapshot->pending.find( "@stairs" ) != std::string::npos );
        }
        SECTION( "a seated driver uses the dashboard and discards a stale menu" ) {
            activate( categories, "Vehicles and Activities" );
            auto &self = view.players.emplace_back();
            self.flags = peer_pose::driving;
            self.chassis = view.dashboard.vehicle_id = 876;
            view.dashboard.controls = true;
            view.dashboard.revision = 52;
            view.hud.driving.emplace().controlling = true;
            activate( content, "Vehicle Controls" );
            view.service_menu( "" );
            REQUIRE( view.device_menu );
            CHECK_FALSE( view.target );
            CHECK_FALSE( view.inventory );
            REQUIRE( view.menu );
            const auto status = draw();
            CHECK( status.find( "Stop driving" ) != std::string::npos );
            CHECK( status.find( "Devices" ) != std::string::npos );
            ++view.dashboard.revision;
            view.service_menu( "" );
            CHECK_FALSE( view.device_menu );
            CHECK_FALSE( view.menu );
        }
        SECTION( "missing dashboard cannot turn a seated action into a boarding request" ) {
            const auto text = activate( categories, "Vehicles and Activities" );
            REQUIRE( snapshot->more_section == 2 );
            CHECK( text.find( "Recast Last Spell" ) != std::string::npos );
            auto &self = view.players.emplace_back();
            self.flags = peer_pose::driving;
            self.x = 4.5;
            self.y = 2.5;
            self.z = view.terrain.z = 0;
            view.terrain.version = 33;
            auto &seat = view.terrain.cells[{ 4, 2 }];
            seat.changed_at = 30;
            seat.controls = 876;
            activate( content, "Sleep" );
            REQUIRE( snapshot->activity_choice == panel_action::sleep );
            view.service_menu( "" );
            REQUIRE( view.inventory == snapshot );
            CHECK_FALSE( snapshot->activity_error.empty() );
            activate( content, "Vehicle Controls" );
            REQUIRE( snapshot->activity_choice == panel_action::controls );
            view.service_menu( "" );
            CHECK_FALSE( view.target );
            REQUIRE( view.inventory == snapshot );
            CHECK_FALSE( snapshot->activity_error.empty() );
            self.flags = 0;
            activate( content, "Vehicle Controls" );
            view.service_menu( "" );
            REQUIRE( view.target );
            CHECK( view.target->controls == 876 );
            CHECK( view.target->revision == 33 );
            CHECK_FALSE( view.inventory );
            REQUIRE( view.menu );
            CHECK( draw().find( "Take or release the controls" ) != std::string::npos );
        }
        SECTION( "zones, activity list, diary and messages route to guest data" ) {
            CHECK( draw().find( "Observer message" ) != std::string::npos );
            const auto yellow = ImGui::GetColorU32( cataimgui::imvec4_from_color( snapshot->history.front().color ) );
            for( const char *name : { "/Message List_", "/Message Details_" } ) {
                CAPTURE( name );
                const auto *child = window( name );
                REQUIRE( child );
                const auto &glyphs = child->DrawList->VtxBuffer;
                CHECK( std::any_of( glyphs.begin(), glyphs.end(), [yellow]( const ImDrawVert &v ) {
                    return v.col == yellow;
                } ) );
            }
            CHECK( activate( categories, "Zones and Factions" ).find( "Observer faction" ) !=
                   std::string::npos );
            REQUIRE( snapshot->more_section == 1 );
            activate( categories, "Vehicles and Activities" );
            REQUIRE( snapshot->more_section == 2 );
            CHECK( activate( content, "Action List" ).find( "Movement and work" ) != std::string::npos );
            REQUIRE( snapshot->more_section == 6 );
            activate( content, "Personal diary" );
            CHECK( snapshot->more_section == 5 );
            CHECK( snapshot->pending.find( "diary:" ) == 0 );
            CHECK( snapshot->pending.find( "read" ) != std::string::npos );
        }
    }
}

TEST_CASE( "modern_2d_survival_panel_renders_without_a_3d_scene", "[.modern_2d_panel]" )
{
    override_option view_mode( "FP3D_VIEW", "2d" );
    override_option control_mode( "FP3D_CONTROLS", "classic" );
    REQUIRE( fp3d_compositor::requested() );
    REQUIRE( SDL_InitSubSystem( SDL_INIT_VIDEO ) );
    on_out_of_scope quit_video( []() { SDL_QuitSubSystem( SDL_INIT_VIDEO ); } );
    SDL_Window_Ptr window( SDL_CreateWindow( "2D survival panel regression", 1280, 720, SDL_WINDOW_HIDDEN ) );
    REQUIRE( window );
    SDL_SetHintWithPriority( SDL_HINT_GPU_DRIVER, "direct3d12", SDL_HINT_OVERRIDE );
    SDL_Renderer_Ptr renderer( SDL_CreateRenderer( window.get(), "gpu" ) );
    REQUIRE( renderer );
    GeometryRenderer_Ptr geometry = std::make_unique<DefaultGeometryRenderer>();
    tileset_cache cache;
    restore_on_out_of_scope restore_tiles( tilecontext );
    tilecontext = std::make_shared<cata_tiles>( renderer, geometry, cache );
    restore_on_out_of_scope restore_overmap( std::move( overmap_tilecontext ) );
    overmap_tilecontext = std::make_unique<cata_tiles>( renderer, geometry, cache );
    const char *pack = std::getenv( "CDDA_OVERMAP_QA_TILESET" );
    overmap_tilecontext->load_tileset( pack ? pack : "Larwick Overmap", false, false, false, true );
    on_out_of_scope cleanup( []() { fp3d_compositor::release(); } );
    fp3d_compositor::attach( renderer.get(), window.get() );
    fp3d_compositor::set_input_context( "DEFAULTMODE" );
    REQUIRE( fp3d_compositor::controls() == fp3d_input::mode::original_2d );
    CHECK( fp3d_compositor::survival_menu_available() );
    fp3d_compositor::cycle_mode();
    REQUIRE( fp3d_compositor::controls() == fp3d_input::mode::modern_2d );
    CHECK( fp3d_compositor::survival_menu_available() );
    CHECK_FALSE( fp3d_compositor::turn_based() );
    CHECK_FALSE( fp3d_compositor::active() );
    CHECK_FALSE( fp3d_compositor::copy_view() );

    clear_avatar();
    clear_map();
    avatar &you = get_avatar();
    map &here = get_map();
    color_loader<SDL_Color>().load( windowsPalette );
    init_colors();
    panel_manager::get_manager().init();
    ImGui::CreateContext();
    REQUIRE( ImGui_ImplSDL3_InitForSDLRenderer( window.get(), renderer.get() ) );
    REQUIRE( ImGui_ImplSDLRenderer3_Init( renderer.get() ) );
    on_out_of_scope gui_cleanup( []() {
        ImGui_ImplSDLRenderer3_Shutdown();
        ImGui_ImplSDL3_Shutdown();
        ImGui::DestroyContext();
    } );
    ImGui::GetIO().IniFilename = nullptr;
    REQUIRE( ImGui::GetIO().Fonts->AddFontFromFileTTF( "data/font/unifont.ttf", 18, nullptr,
             ImGui::GetIO().Fonts->GetGlyphRangesChineseFull() ) );
    CHECK_FALSE( fp3d_compositor::needs_separate_ui_overlay() );
    fp3d_compositor::set_input_context( "FP3D_PANEL" );
    CHECK( fp3d_compositor::needs_separate_ui_overlay() );
    const auto time = calendar::turn;
    const int moves = you.get_moves();
    const auto position = you.pos_abs();
    const auto random = rng_get_engine();
    using namespace fp3d_survival_transparency;
    CHECK( window_opacity( minimum ) == Approx( 1.f ) );
    CHECK( window_opacity( default_value ) == Approx( .65f ) );
    CHECK( window_opacity( maximum ) == Approx( .25f ) );
    CHECK( child_opacity( default_value ) < window_opacity( default_value ) );
    CHECK( popup_opacity( minimum ) == Approx( 1.f ) );
    CHECK( popup_opacity( default_value ) == Approx( .9125f ) );
    CHECK( popup_opacity( maximum ) == Approx( .8125f ) );
    for( int value = minimum + 1; value <= maximum; ++value ) {
        CHECK( popup_opacity( value ) > window_opacity( value ) );
    }
    CHECK( window_opacity( maximum + 1 ) == window_opacity( maximum ) );
    SECTION( "3D navigation uses the live driver for local and guest maps" ) {
        auto &tracker = get_creature_tracker();
        const bool previous = tracker.continuous_projection();
        tracker.set_continuous_projection( true );
        on_out_of_scope reset( [&] {
            if( you.in_vehicle ) {
                here.unboard_passenger( you, you.pos_bub( here ) );
            }
            you.controlling_vehicle = false;
            clear_vehicles();
            tracker.set_continuous_projection( previous );
        } );
        vehicle *car = here.add_vehicle( vproto_id( "car" ), tripoint_bub_ms( 65, 65, 0 ),
                                         0_degrees, 100, 0 );
        REQUIRE( car );
        const auto controls = car->get_avail_parts( "CONTROLS" );
        REQUIRE( controls.begin() != controls.end() );
        here.board_vehicle( ( *controls.begin() ).pos_bub( here ), &you );
        you.controlling_vehicle = true;
        car->engine_on = true;
        REQUIRE( realtime::driven_vehicle( here, you ) == car );
        car->realtime_entity_id = 419;
        fp3d_compositor::set_viewport( 0, 0, 1280, 720, 1280, 720 );
        for( const std::string mode : { "first_person", "third_person", "overhead" } ) {
            CAPTURE( mode );
            fp3d_compositor::restore_view_mode( mode );
            fp3d_compositor::apply_modes( true, true );
            fp3d_compositor::set_input_context( "REALTIME_PANEL" );
            REQUIRE( fp3d_compositor::view_3d() );
            REQUIRE( fp3d_input::vehicle_controls_at( you, here ) == car );
            const auto check_map = [&]( cataimgui::window &panel ) {
                ImGui_ImplSDLRenderer3_NewFrame();
                ImGui_ImplSDL3_NewFrame();
                ImGui::NewFrame();
                ImGui::LogToBuffer();
                panel.draw();
                const std::string text = GImGui->LogBuffer.c_str();
                ImGui::LogFinish();
                ImGui::Render();
                CHECK( text.find( fp3d_ui::text( "Autodrive speed limit", "自动驾驶限速" ) ) != std::string::npos );
            };
            check_map( *fp3d_modern_ui::open_realtime( you, here, 4 ) );
            auto snapshot = std::make_shared<fp3d_multiplayer::inventory_snapshot>();
            snapshot->page = 4;
            snapshot->revision = 1;
            snapshot->aboard = true;
            snapshot->driver_vehicle = car->realtime_entity_id;
            snapshot->player = car->pos_abs_omt();
            check_map( *fp3d_modern_ui::open_peer_inventory( snapshot, &renderer ) );
        }
        return;
    }
    SECTION( "survival map wheel reaches the canvas in every camera mode" ) {
        fp3d_compositor::set_viewport( 0, 0, 1280, 720, 1280, 720 );
        for( const std::string mode : { "2d", "first_person", "third_person", "overhead" } ) {
            CAPTURE( mode );
            fp3d_compositor::restore_view_mode( mode == "2d" ? "first_person" : mode );
            fp3d_compositor::apply_modes( mode != "2d", true );
            for( const char *category : { "FP3D_PANEL", "REALTIME_PANEL" } ) {
                CAPTURE( category );
                fp3d_compositor::set_input_context( category );
                SDL_Event event{};
                event.type = SDL_EVENT_MOUSE_WHEEL;
                event.wheel.windowID = SDL_GetWindowID( window.get() );
                event.wheel.mouse_x = 640;
                event.wheel.mouse_y = 360;
                event.wheel.y = 1;
                CHECK_FALSE( fp3d_compositor::process_event( event ) );
            }
        }
        return;
    }
    SECTION( "placement returns to the same inventory and camera" ) {
        override_option scale( "FP3D_SURVIVAL_UI_SCALE", "100" );
        set_time_to_day();
        restore_on_out_of_scope restore_primary( closetilecontext );
        closetilecontext = tilecontext;
        tilecontext->load_tileset( "UltimateCataclysm", false, false, false );
        REQUIRE( tilecontext->is_valid() );
        you.set_wielded_item( item( itype_id( "rock" ) ) );
        here.build_map_cache( you.posz(), true );
        here.update_visibility_cache( you.posz() );
        REQUIRE_FALSE( fp3d_inventory::placement_tiles( you, here ).empty() );
        const auto destination = you.pos_bub( here ) + point( 1, -1 );
        const auto absolute = here.get_abs( destination );
        fp3d_compositor::set_viewport( 0, 0, 1280, 720, 1280, 720 );
        restore_on_out_of_scope restore_posx( POSX );
        restore_on_out_of_scope restore_posy( POSY );
        POSX = 12;
        POSY = 9;
        std::multimap<point, formatted_text> strings;
        color_block_overlay_container blocks;
        tilecontext->draw( point::zero, you.pos_bub( here ), 1280, 720, strings, blocks );
        for( const std::string mode : { "2d", "first_person", "third_person", "overhead" } ) {
            CAPTURE( mode );
            fp3d_compositor::restore_view_mode( mode );
            fp3d_compositor::apply_modes( mode != "2d", true );
            REQUIRE( fp3d_compositor::view_3d() == ( mode != "2d" ) );
            fp3d_compositor::set_input_context( "REALTIME_PANEL" );
            const auto camera = fp3d_compositor::preferred_camera();
            auto panel = fp3d_modern_ui::open_realtime( you, here, 0 );
            const auto draw = [&]() {
                ImGui_ImplSDLRenderer3_NewFrame();
                ImGui_ImplSDL3_NewFrame();
                ImGui::NewFrame();
                ImGui::LogToBuffer();
                panel->draw();
                const std::string captured = GImGui->LogBuffer.c_str();
                ImGui::LogFinish();
                ImGui::Render();
                return captured;
            };
            const char *label = fp3d_ui::text( "Place nearby", "放到周围" );
            draw();
            REQUIRE( draw().find( label ) != std::string::npos );
            ImGuiWindow *gear = nullptr;
            const std::string equipment = fp3d_ui::text( "/Equipment", "/装备" );
            for( ImGuiWindow *child : GImGui->Windows ) {
                if( child->Active && std::string( child->Name ).find( equipment ) != std::string::npos ) {
                    gear = child;
                    break;
                }
            }
            REQUIRE( gear );
            const auto row = gear->GetID( static_cast<const void *>( &*you.get_wielded_item() ) );
            ImGui::ActivateItemByID( ImHashStr( "##item", 0, row ) );
            draw();
            ImGui::ActivateItemByID( gear->ParentWindow->GetID( label ) );
            draw();
            CHECK( draw().find( label ) == std::string::npos );
            CHECK( fp3d_compositor::overhead() == ( mode != "2d" ) );
            CHECK( fp3d_compositor::preferred_camera() == camera );
            REQUIRE( fp3d_modern_ui::close_realtime_popup( *panel ) );
            CHECK( draw().find( label ) != std::string::npos );
            CHECK( fp3d_compositor::preferred_camera() == camera );
            CHECK( panel->get_is_open() );
            CHECK_FALSE( fp3d_modern_ui::take_realtime_operation( *panel ) );
            CHECK( you.get_wielded_item() );
            // The selection survives cancellation. Click the same diagonal in the actual viewport.
            ImGui::ActivateItemByID( gear->ParentWindow->GetID( label ) );
            draw();
            ImVec2 cursor;
            if( mode == "2d" ) {
                const auto top = tilecontext->player_to_screen( destination.xy() );
                cursor = ImVec2( top.x + tilecontext->get_tile_width() / 2,
                                 top.y + tilecontext->get_tile_height() / 2 );
            } else {
                fp3d_compositor::publish_camera( you, here, true );
                for( int i = 0; i < 40 && !fp3d_compositor::placement_view_ready(); ++i ) {
                    fp3d_compositor::compose();
                    fp3d_compositor::gpu_world_qa_after_present( SDL_RenderPresent( renderer.get() ) );
                    REQUIRE( SDL_WaitForGPUIdle( SDL_GetGPURendererDevice( renderer.get() ) ) );
                    SDL_Delay( 20 );
                }
                REQUIRE( fp3d_compositor::placement_view_ready() );
                const auto xy = fp3d_compositor::project_world( absolute.x() + .5, absolute.y() + .5,
                                absolute.z(), .04f );
                REQUIRE( xy );
                cursor = ImVec2( xy->first, xy->second );
            }
            ImGui::GetIO().AddMousePosEvent( cursor.x, cursor.y );
            draw();
            ImGui::GetIO().AddMouseButtonEvent( 0, true );
            draw();
            ImGui::GetIO().AddMouseButtonEvent( 0, false );
            draw();
            const auto result = fp3d_modern_ui::take_realtime_operation( *panel );
            REQUIRE( result );
            const auto &move = std::get<fp3d_inventory::operation>( *result );
            CHECK( move.kind == fp3d_inventory::operation_kind::place );
            CHECK( move.destination_tile == absolute );
            CHECK( fp3d_compositor::preferred_camera() == camera );
        }
        return;
    }
    SECTION( "nearby gutter starts a vertical selection in local and live menus" ) {
        override_option menu_scale( "FP3D_SURVIVAL_UI_SCALE", "100" );
        const auto ground = you.pos_bub( here );
        here.i_clear( ground );
        for( const char *id : { "rock", "needle_bone", "bandages" } ) {
            here.add_item_or_charges( ground, item( itype_id( id ) ) );
        }
        here.build_map_cache( ground.z() );
        here.update_visibility_cache( ground.z() );
        for( bool three_d : { false, true } ) {
            fp3d_compositor::apply_modes( three_d, true );
            for( bool live : { false, true } ) {
                CAPTURE( three_d, live );
                fp3d_compositor::set_input_context( live ? "REALTIME_PANEL" : "FP3D_PANEL" );
                auto panel = live ? fp3d_modern_ui::open_realtime( you, here, 0, std::nullopt ) :
                             fp3d_modern_ui::create( you, here, 100, false, 0 );
                const auto frame = [&]( ImVec2 mouse, bool down ) {
                    ImGui_ImplSDLRenderer3_NewFrame();
                    ImGui_ImplSDL3_NewFrame();
                    ImGui::GetIO().AddMousePosEvent( mouse.x, mouse.y );
                    ImGui::GetIO().AddMouseButtonEvent( ImGuiMouseButton_Left, down );
                    ImGui::NewFrame();
                    panel->draw();
                    ImGui::Render();
                };
                frame( {}, false );
                frame( {}, false );
                ImGuiWindow *list = nullptr;
                for( auto *window : GImGui->Windows ) {
                    if( window->Active && std::string_view( window->Name ).find( "/##拾取列表" ) != std::string_view::npos ) {
                        list = window;
                    }
                }
                REQUIRE( list );
                const ImVec2 start( list->DC.CursorStartPos.x + 18, list->DC.CursorStartPos.y + 55 );
                const ImVec2 end( start.x, start.y + 55 );
                frame( start, false );
                frame( start, true );
                frame( end, true );
                CHECK_FALSE( ImGui::GetDragDropPayload() );
                frame( end, false );
                const auto selected = ImGui::GetColorU32( fp3d_survival_style::selected,
                                      child_opacity( get_option<int>( option ) ) );
                CHECK( std::count_if( list->DrawList->VtxBuffer.begin(), list->DrawList->VtxBuffer.end(),
                [&]( const ImDrawVert &v ) {
                    return v.col == selected;
                } ) >= 24 );
            }
        }
        return;
    }
    SECTION( "realtime 3D locker interaction keeps compact pickup across refreshes" ) {
        override_option render_mode( "FP3D_VIEW", "3d" );
        override_option menu_scale( "FP3D_SURVIVAL_UI_SCALE", "100" );
        const tripoint_bub_ms cabinet = you.pos_bub( here ) + tripoint_rel_ms::east;
        here.furn_set( cabinet, furn_str_id( "f_locker" ) );
        for( const char *mode : { "first_person", "third_person", "overhead" } ) {
            CAPTURE( mode );
            fp3d_compositor::restore_view_mode( mode );
            REQUIRE( fp3d_compositor::view_3d() );
            fp3d_compositor::set_input_context( "REALTIME_PANEL" );
            auto panel = fp3d_modern_ui::open_realtime( you, here, -1, here.get_abs( cabinet ) );
            for( int frame = 0; frame < 2; ++frame ) {
                ImGui_ImplSDLRenderer3_NewFrame();
                ImGui_ImplSDL3_NewFrame();
                ImGui::NewFrame();
                if( frame ) {
                    fp3d_modern_ui::update_realtime( *panel, false, true, std::nullopt );
                }
                ImGui::LogToBuffer();
                panel->draw();
                const std::string captured = GImGui->LogBuffer.c_str();
                ImGui::LogFinish();
                ImGui::Render();
                CHECK( captured.find( fp3d_ui::text( "Pick Up Items", "拾取物品" ) ) != std::string::npos );
                CHECK( captured.find( fp3d_ui::text( "Crafting", "制作" ) ) == std::string::npos );
                CHECK( panel->get_is_open() );
            }
        }
        CHECK( calendar::turn == time );
        CHECK( you.get_moves() == moves );
        CHECK( you.pos_abs() == position );
        CHECK( rng_get_engine() == random );
        return;
    }
    SECTION( "realtime profile and recipe tabs survive scheduled and forced refreshes" ) {
        // The test listener reseeds the game RNG on entry to each section.
        const auto profile_rng = rng_get_engine();
        override_option menu_scale( "FP3D_SURVIVAL_UI_SCALE", "100" );
        fp3d_compositor::set_input_context( "REALTIME_PANEL" );
        for( int page : { 1, 2 } ) {
            auto panel = fp3d_modern_ui::open_realtime( you, here, page, std::nullopt );
            for( int frame = 0; frame < 3; ++frame ) {
                CAPTURE( page, frame );
                ImGui_ImplSDLRenderer3_NewFrame();
                ImGui_ImplSDL3_NewFrame();
                ImGui::NewFrame();
                if( frame ) {
                    fp3d_modern_ui::update_realtime( *panel, false, true,
                                                    frame == 2 ? std::optional<std::string>( "updated" ) : std::nullopt );
                }
                ImGui::LogToBuffer();
                panel->draw();
                const std::string captured = GImGui->LogBuffer.c_str();
                ImGui::LogFinish();
                ImGui::Render();
                CHECK( rng_get_engine() == profile_rng );
                const char *expected = page == 1 ? fp3d_ui::text( "Hunger", "饥饿" ) :
                                       fp3d_ui::text( "Favorites Only", "仅显示收藏" );
                CHECK( captured.find( expected ) != std::string::npos );
            }
        }
        CHECK( calendar::turn == time );
        CHECK( you.get_moves() == moves );
        CHECK( you.pos_abs() == position );
        CHECK( rng_get_engine() == profile_rng );
        return;
    }
    SECTION( "realtime 2D targeted pickup uses the regular survival layout" ) {
        override_option menu_scale( "FP3D_SURVIVAL_UI_SCALE", "100" );
        const tripoint_bub_ms cabinet = you.pos_bub( here ) + tripoint_rel_ms::east;
        here.furn_set( cabinet, furn_str_id( "f_locker" ) );
        auto panel = fp3d_modern_ui::open_realtime( you, here, -1, here.get_abs( cabinet ) );
        fp3d_compositor::set_input_context( "REALTIME_PANEL" );
        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
        ImGui::LogToBuffer();
        panel->draw();
        const std::string captured = GImGui->LogBuffer.c_str();
        ImGui::LogFinish();
        ImGui::Render();
        CHECK( captured.find( fp3d_ui::text( "Crafting", "制作" ) ) != std::string::npos );
        CHECK( captured.find( fp3d_ui::text( "Nearby Items", "附近物品" ) ) != std::string::npos );
        CHECK( captured.find( fp3d_ui::text( "Drag here to drop at your feet", "拖到这里放到脚下" ) ) !=
               std::string::npos );
        const ImU32 outline = ( fp3d_survival_style::accent & ~IM_COL32_A_MASK ) |
                              ( 184u << IM_COL32_A_SHIFT );
        bool found_outline = false;
        for( const ImDrawList *list : ImGui::GetDrawData()->CmdLists ) {
            for( const ImDrawVert &vertex : list->VtxBuffer ) {
                found_outline |= vertex.col == outline;
            }
        }
        CHECK( found_outline );
        return;
    }
    for( int page = 0; page < 9; ++page ) {
        CAPTURE( page );
        auto panel = fp3d_modern_ui::create( you, here, 100, false, page );
        for( int frame = 0; frame < 3; ++frame ) {
            const int transparency = page == 0 ? ( frame == 0 ? minimum : maximum ) : default_value;
            override_option panel_background_option( option, std::to_string( transparency ) );
            CHECK( get_option<int>( option ) == transparency );
            REQUIRE( SDL_SetRenderDrawColor( renderer.get(), 18, 22, 18, 255 ) );
            REQUIRE( SDL_RenderClear( renderer.get() ) );
            ImGui_ImplSDLRenderer3_NewFrame();
            ImGui_ImplSDL3_NewFrame();
            ImGui::NewFrame();
            panel->draw();
            ImGui::Render();
            const ImDrawData *draw_data = ImGui::GetDrawData();
            REQUIRE( draw_data->TotalVtxCount > 0 );
            const ImU32 expected_alpha = static_cast<ImU32>( window_opacity( transparency ) *
                                         255.f + .5f ) << IM_COL32_A_SHIFT;
            const ImU32 expected_background = ( fp3d_survival_style::background & ~IM_COL32_A_MASK ) |
                                             expected_alpha;
            const ImU32 expected_outline =
                ( fp3d_survival_style::accent & ~IM_COL32_A_MASK ) |
                ( 184u << IM_COL32_A_SHIFT );
            bool found_background = false;
            bool found_outline = false;
            bool found_surface = false;
            const int surface_alpha = static_cast<int>( child_opacity( transparency ) * 255.f );
            for( const ImDrawList *list : draw_data->CmdLists ) {
                for( const ImDrawVert &vertex : list->VtxBuffer ) {
                    found_background |= vertex.col == expected_background;
                    found_outline |= vertex.col == expected_outline;
                    found_surface |=
                        ( vertex.col & ~IM_COL32_A_MASK ) ==
                        ( fp3d_survival_style::item & ~IM_COL32_A_MASK ) &&
                        std::abs( static_cast<int>( vertex.col >> IM_COL32_A_SHIFT ) -
                                  surface_alpha ) <= 1;
                }
            }
            CHECK( found_background );
            CHECK( found_outline );
            if( page == 0 ) {
                CHECK( found_surface );
            }
            ImGui_ImplSDLRenderer3_RenderDrawData( ImGui::GetDrawData(), renderer.get() );
            if( frame == 2 ) {
                if( const char *directory = std::getenv( "CDDA_2D_PANEL_QA_DIR" ) ) {
                    std::filesystem::create_directories( directory );
                    std::vector<Uint32> pixels( 1280 * 720 );
                    REQUIRE( ReadRenderPixels( renderer.get(), nullptr, SDL_PIXELFORMAT_RGBA8888,
                                                  pixels.data(), 1280 * 4 ) == 0 );
                    SDL_Surface_Ptr picture( CreateSurfaceFromPixels( pixels.data(), 1280,
                                             720, 32, 1280 * 4, SDL_PIXELFORMAT_RGBA8888 ) );
                    REQUIRE( picture );
                    const auto filename = std::filesystem::path( directory ) /
                                          ( "page-" + std::to_string( page ) + ".png" );
                    CHECK( IMG_SavePNG( picture.get(), filename.u8string().c_str() ) );
                }
            }
            SDL_RenderPresent( renderer.get() );
        }
        CHECK( calendar::turn == time );
        CHECK( you.get_moves() == moves );
        CHECK( you.pos_abs() == position );
        CHECK( rng_get_engine() == random );
    }
#if defined(LOCALIZE)
    SECTION( "survival menu follows the current language" ) {
        const auto previous = TranslationManager::GetInstance().GetCurrentLanguage();
        on_out_of_scope restore_language( [&]() { set_language( previous ); } );
        for( const bool chinese : { false, true, false } ) {
            set_language( chinese ? "zh_CN" : "en" );
            CHECK( fp3d_ui::uses_chinese() == chinese );
            const auto &view = get_options().get_option( "FP3D_VIEW" );
            CHECK( view.getMenuText() == ( chinese ? "画面模式" : "Render Mode" ) );
            CHECK( view.getDefaultText().find( chinese ? "启动器默认" : "Launcher Default" ) !=
                   std::string::npos );
            const auto &zoom = get_options().get_option( "FP3D_SURVIVAL_UI_SCALE" );
            CHECK( zoom.getMenuText() == ( chinese ? "生存菜单界面缩放" : "Survival Menu UI Scale" ) );
            const auto &status = get_options().get_option( "FP3D_HUD_STATUS_VISIBLE" );
            CHECK( status.getMenuText() == ( chinese ? "显示现代 UI：生存状态" :
                                            "Show Modern HUD: Survival Status" ) );
            CHECK( std::string( fp3d_map::marker_color_name( 0 ) ) == ( chinese ? "金色" : "Gold" ) );
            for( const int page : { 0, 8 } ) {
                auto panel = fp3d_modern_ui::create( you, here, 100, false, page );
                std::string log;
                for( int frame = 0; frame < 2; ++frame ) {
                    ImGui_ImplSDLRenderer3_NewFrame();
                    ImGui_ImplSDL3_NewFrame();
                    ImGui::NewFrame();
                    ImGui::LogToBuffer();
                    panel->draw();
                    log.assign( GImGui->LogBuffer.c_str() );
                    ImGui::LogFinish();
                    ImGui::Render();
                }
                if( page == 0 ) {
                    CHECK( log.find( chinese ? "人物装备" : "Character Equipment" ) != std::string::npos );
                    CHECK( log.find( chinese ? "Nearby Items" : "附近物品" ) == std::string::npos );
                } else {
                    CHECK( log.find( chinese ? "原版右侧栏信息" : "Classic Sidebar Information" ) != std::string::npos );
                    CHECK( log.find( chinese ? "Hotbar" : "快捷栏" ) == std::string::npos );
                }
            }
        }
    }
#endif
    SECTION( "recent kills shows per-save monster counts" ) {
        auto &kills = const_cast<kill_tracker &>( g->get_kill_tracker() ).kills;
        restore_on_out_of_scope restore_kills( kills );
        kills.clear();
        auto panel = fp3d_modern_ui::create( you, here, 100, false, 12 );
        const auto draw_log = [&]() {
            ImGui_ImplSDLRenderer3_NewFrame();
            ImGui_ImplSDL3_NewFrame();
            ImGui::NewFrame();
            ImGui::LogToBuffer();
            panel->draw();
            const std::string captured = GImGui->LogBuffer.c_str();
            ImGui::LogFinish();
            ImGui::Render();
            return captured;
        };
        draw_log();
        const std::string tabs = draw_log();
        CHECK( tabs.find( fp3d_ui::text( "Recent Kills", "最近击杀" ) ) != std::string::npos );
        const std::string category_name = fp3d_ui::text( "/Bestiary Categories", "/图鉴分类" );
        ImGuiWindow *categories = nullptr;
        for( ImGuiWindow *candidate : GImGui->Windows ) {
            if( candidate->Active && std::string( candidate->Name ).find( category_name ) !=
                std::string::npos ) {
                categories = candidate;
                break;
            }
        }
        REQUIRE( categories );
        const ImVec2 position( categories->DC.CursorStartPos.x + 12,
                              categories->DC.CursorStartPos.y + 6 );
        for( int frame = 0; frame < 4; ++frame ) {
            ImGui::GetIO().AddMousePosEvent( position.x, position.y );
            ImGui::GetIO().AddMouseButtonEvent( 0, frame == 1 );
            draw_log();
        }
        CHECK( draw_log().find( fp3d_ui::text( "No creature kills recorded in this save.",
                                              "本存档还没有怪物击杀记录。" ) ) != std::string::npos );
        kills[mtype_id( "mon_zombie" )] = 3;
        kills[mtype_id( "mon_zombie_brute" )] = 2;
        kills[mtype_id( "mon_zombie_hulk" )] = 0;
        const std::string populated = draw_log();
        CHECK( populated.find( fp3d_ui::text( "This save: 2 creature types, 5 total kills",
                                             "本存档：2 种怪物，累计击杀 5 只" ) ) != std::string::npos );
        CHECK( populated.find( fp3d_ui::text( "2 results", "筛选结果 2" ) ) != std::string::npos );
        CHECK( calendar::turn == time );
    }
    SECTION( "F7 render toggle preserves controls and camera" ) {
        override_option original_view( "FP3D_VIEW", "2d" );
        override_option options_keys( "FP3D_CONTROLS", "classic" );
        for( const bool modern : { false, true } ) {
            for( const std::string style : { "classic", "hud", "auto" } ) {
                override_option option_style( "FP3D_UI_STYLE", style );
                fp3d_compositor::apply_modes( true, modern );
                REQUIRE( fp3d_compositor::view_3d() );
                fp3d_compositor::set_camera_mode( fp3d_camera::view_mode::third_person );
                REQUIRE( fp3d_compositor::toggle_render_mode() );
                CHECK_FALSE( fp3d_compositor::view_3d() );
                CHECK( fp3d_compositor::preferred_camera() == fp3d_camera::view_mode::third_person );
                CHECK( fp3d_compositor::controls() == ( modern ? fp3d_input::mode::modern_2d :
                                                       fp3d_input::mode::original_2d ) );
                CHECK( fp3d_compositor::uses_hud() == ( style == "hud" ) );
                REQUIRE( fp3d_compositor::toggle_render_mode() );
                CHECK( fp3d_compositor::view_3d() );
                CHECK( fp3d_compositor::preferred_camera() == fp3d_camera::view_mode::third_person );
                CHECK( fp3d_compositor::controls() == ( modern ? fp3d_input::mode::first_person_3d :
                                                       fp3d_input::mode::original_2d ) );
                CHECK( fp3d_compositor::uses_hud() == ( style != "classic" ) );
                CHECK( get_option<std::string>( "FP3D_VIEW" ) == "2d" );
                CHECK( get_option<std::string>( "FP3D_CONTROLS" ) == "classic" );
                CHECK( get_option<std::string>( "FP3D_UI_STYLE" ) == style );
            }
        }
        CHECK( calendar::turn == time );
    }
    SECTION( "survival menu zoom is saved and restored" ) {
        auto &manager = get_options();
        const auto key = fp3d_survival_zoom::option;
        const std::string initial = std::to_string( get_option<int>( key ) );
        const on_out_of_scope restore( [&]() {
            manager.get_option( key ).setValue( initial );
            manager.save();
        } );
        for( int percent : fp3d_survival_zoom::percents ) {
            manager.get_option( key ).setValue( std::to_string( percent ) );
            REQUIRE( manager.save() );
            manager.get_option( key ).setValue( percent == 100 ? "150" : "100" );
            manager.load();
            CHECK( fp3d_modern_ui::scale_percent() == percent );
            auto panel = fp3d_modern_ui::create( you, here );
            REQUIRE( panel );
            CHECK( fp3d_modern_ui::scale_percent() == percent );
        }
        CHECK( calendar::turn == time );
    }
    SECTION( "survival menu transparency" ) {
        CHECK_FALSE( fp3d_compositor::view_3d() );
        CHECK( fp3d_compositor::needs_separate_ui_overlay() );
    }
    SECTION( "quick pickup shares survival menu transparency" ) {
        const tripoint_bub_ms target = you.pos_bub( here );
        here.add_item_or_charges( target, item( itype_id( "bottle_plastic" ) ) );
        for( const bool view_3d : { false, true } ) {
            fp3d_compositor::apply_modes( view_3d, true );
            CHECK( fp3d_compositor::view_3d() == view_3d );
            for( const bool nearby : { false, true } ) {
                const auto pickup_target = nearby ? std::nullopt :
                                           std::optional<tripoint_abs_ms>( here.get_abs( target ) );
                auto pickup = fp3d_modern_ui::create( you, here, 100, nearby, 0, {}, pickup_target );
                REQUIRE( pickup );
                for( const int transparency : { minimum, default_value, maximum } ) {
                    CAPTURE( view_3d, nearby, transparency );
                    override_option background( option, std::to_string( transparency ) );
                    ImGui_ImplSDLRenderer3_NewFrame();
                    ImGui_ImplSDL3_NewFrame();
                    ImGui::NewFrame();
                    pickup->draw();
                    ImGui::Render();
                    const auto tint = []( ImU32 rgb, float alpha ) {
                        return ( rgb & ~IM_COL32_A_MASK ) |
                               ( static_cast<ImU32>( alpha * 255.f + .5f ) << IM_COL32_A_SHIFT );
                    };
                    const ImU32 root = tint( fp3d_survival_style::background,
                                             window_opacity( transparency ) );
                    const ImU32 child = tint( fp3d_survival_style::panel,
                                              child_opacity( transparency ) );
                    const ImU32 surface = tint( fp3d_survival_style::item,
                                                child_opacity( transparency ) );
                    bool found_root = false;
                    bool found_child = false;
                    bool found_surface = false;
                    bool found_opaque_heading = false;
                    for( const ImDrawList *list : ImGui::GetDrawData()->CmdLists ) {
                        for( const ImDrawVert &vertex : list->VtxBuffer ) {
                            found_root |= vertex.col == root;
                            found_child |= vertex.col == child;
                            found_surface |= vertex.col == surface;
                            found_opaque_heading |= vertex.col == fp3d_survival_style::heading;
                        }
                    }
                    CHECK( found_root );
                    CHECK( found_child );
                    CHECK( found_surface );
                    CHECK( found_opaque_heading );
                }
            }
        }
        fp3d_compositor::apply_modes( false, true );
    }
    SECTION( "survival click responds on the release frame" ) {
        auto panel = fp3d_modern_ui::create( you, here, 100, false, 0 );
        const auto draw = [&]() {
            ImGui_ImplSDLRenderer3_NewFrame();
            ImGui_ImplSDL3_NewFrame();
            ImGui::NewFrame();
            panel->draw();
            ImGui::Render();
        };
        const auto pointer = [&]( ImVec2 pos, int button = -1 ) {
            SDL_Event event{};
            event.type = SDL_EVENT_MOUSE_MOTION;
            event.motion.windowID = SDL_GetWindowID( window.get() );
            event.motion.x = pos.x;
            event.motion.y = pos.y;
            ImGui_ImplSDL3_ProcessEvent( &event );
            if( button >= 0 ) {
                event = {};
                event.type = button ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
                event.button.windowID = SDL_GetWindowID( window.get() );
                event.button.button = SDL_BUTTON_LEFT;
                event.button.x = pos.x;
                event.button.y = pos.y;
                ImGui_ImplSDL3_ProcessEvent( &event );
            }
            draw();
        };
        draw();
        draw();
        ImGuiWindow *root = nullptr;
        ImGuiWindow *gear = nullptr;
        for( ImGuiWindow *candidate : GImGui->Windows ) {
            if( candidate->Active && std::string( candidate->Name ).find( fp3d_ui::text( "/Equipment_", "/装备_" ) ) !=
                std::string::npos ) {
                gear = candidate;
                root = candidate->ParentWindow;
            }
        }
        REQUIRE( gear );
        REQUIRE( root );
        const float label_width = ImGui::CalcTextSize( fp3d_ui::text( "   Inventory", "   背包" ) ).x + 13.f;
        const ImVec2 character_tab( root->DC.CursorStartPos.x + label_width + 30.f,
                                   root->Pos.y + 61.f );
        pointer( character_tab );
        pointer( character_tab, 1 );
        pointer( character_tab, 0 );
        CHECK( std::any_of( GImGui->Windows.begin(), GImGui->Windows.end(), []( const auto *candidate ) {
            return candidate->Active && std::string( candidate->Name ).find( fp3d_ui::text( "/Character Profile_", "/人物档案_" ) ) !=
                   std::string::npos;
        } ) );
        const ImVec2 close( root->Pos.x + root->Size.x - 29.f,
                            root->DC.CursorStartPos.y + 10.f );
        pointer( close );
        pointer( close, 1 );
        CHECK( panel->get_is_open() );
        pointer( close, 0 );
        CHECK_FALSE( panel->get_is_open() );
        CHECK( calendar::turn == time );
        CHECK( you.get_moves() == moves );
    }
    SECTION( "game settings toggles third-person avatar fade" ) {
#if defined(LOCALIZE)
        const auto previous = TranslationManager::GetInstance().GetCurrentLanguage();
        on_out_of_scope restore_language( [&]() { set_language( previous ); } );
        const bool chinese = GENERATE( false, true );
        set_language( chinese ? "zh_CN" : "en" );
#endif
        constexpr const char *fade_option = "FP3D_THIRD_PERSON_AVATAR_FADE";
        override_option initial_fade( fade_option, "true" );
        CHECK( get_option<bool>( fade_option ) );
        int view = 1;
        int keys = 1;
        int style = 1;
        auto settings = fp3d_input::create_mode_settings( view, keys, style );
        const auto draw = [&]() {
            ImGui_ImplSDLRenderer3_NewFrame();
            ImGui_ImplSDL3_NewFrame();
            ImGui::NewFrame();
            settings->draw();
            ImGui::Render();
        };
        const auto window_with = []( std::string_view name ) -> ImGuiWindow * {
            for( auto *window : GImGui->Windows ) {
                if( window->WasActive && std::string_view( window->Name ).find( name ) !=
                    std::string_view::npos ) {
                    return window;
                }
            }
            return nullptr;
        };
        draw();
        draw();
        auto *navigation = window_with( "/##mode_navigation" );
        REQUIRE( navigation );
        ImGui::ActivateItemByID( navigation->GetID( fp3d_ui::text( "     Game Settings", "     游戏设置" ) ) );
        draw();
        draw();
        auto *body = window_with( "/##mode_content" );
        REQUIRE( body );
        const auto exercise_setting = [&]( const char *name, const char *label ) {
            const override_option disabled( name, "false" );
            CHECK( get_options().get_option( name ).getMenuText() == label );
            const auto id = body->GetID( label );
            for( bool expected : { true, false } ) {
                ImGui::ActivateItemByID( id );
                draw();
                CHECK( get_option<bool>( name ) == expected );
                draw();
            }
        };
        exercise_setting( "FP3D_REALTIME_AUTO_ATTACK",
                          fp3d_ui::text( "Automatically attack nearby hostiles", "敌对生物靠近玩家时自动攻击" ) );
        exercise_setting( "FP3D_CREATURE_ANIMATION", fp3d_ui::text( "Creature Animation", "生物动画" ) );
        constexpr const char *vegetation = "FP3D_2D_VEGETATION";
        const override_option no_sway( vegetation, "false" );
        const auto label = get_options().get_option( vegetation ).getMenuText();
        CHECK( label == fp3d_ui::text( "Vegetation Sway", "植被随风摇摆" ) );
        const auto toggle = body->GetID( label.c_str() );
        ImGui::ActivateItemByID( toggle );
        draw();
        CHECK( get_option<bool>( vegetation ) );
        draw();
        if( const char *folder = std::getenv( "CDDA_2D_PANEL_QA_DIR" ) ) {
            const auto capture = [&]( const char *name ) {
                SDL_RenderClear( renderer.get() );
                ImGui_ImplSDLRenderer3_RenderDrawData( ImGui::GetDrawData(), renderer.get() );
                SDL_Surface_Ptr picture( SDL_RenderReadPixels( renderer.get(), nullptr ) );
                REQUIRE( picture );
                const auto file = std::filesystem::path( folder ) / name;
                CHECK( IMG_SavePNG( picture.get(), file.u8string().c_str() ) );
            };
            capture( fp3d_ui::uses_chinese() ? "mode-pixel-effects-zh.png" : "mode-pixel-effects.png" );
            const override_option animate( "FP3D_CREATURE_ANIMATION", "true" );
            ImGui::SetScrollY( body, body->ScrollMax.y );
            draw();
            draw();
            capture( fp3d_ui::uses_chinese() ? "mode-creature-zh.png" : "mode-creature.png" );
            ImGui::SetScrollY( body, 0.f );
            draw();
            draw();
        }
        ImGui::ActivateItemByID( toggle );
        draw();
        CHECK_FALSE( get_option<bool>( vegetation ) );
        draw();
        const auto fade = body->GetID( fp3d_ui::text( "Fade Player Near the Third-Person Camera", "第三人称镜头靠近时人物虚化" ) );
        ImGui::ActivateItemByID( fade );
        draw();
        CHECK_FALSE( get_option<bool>( fade_option ) );
        draw();
        ImGui::ActivateItemByID( fade );
        draw();
        CHECK( get_option<bool>( fade_option ) );
        CHECK( calendar::turn == time );
    }
    SECTION( "settings footer persists pending shader options" ) {
        namespace fs = std::filesystem;
        const std::string saved_pack = fp3d_shaderpacks::selected();
        const std::string id = "shader-footer-test-" + std::to_string( SDL_GetTicksNS() );
        const auto pack = fs::u8path( fp3d_shaderpacks::directory() ) / id;
        const auto file = fs::u8path( PATH_INFO::user_dir() ) / "iris-options" / ( id + ".json" );
        REQUIRE( fs::create_directories( pack / "shaders" ) );
        on_out_of_scope restore_pack( [&]() {
            fp3d_shaderpacks::choose( saved_pack );
            fp3d_shaderpacks::stop_iris_compilation();
            std::error_code ignored;
            fs::remove( file, ignored );
            fs::remove_all( pack, ignored );
        } );
        {
            std::ofstream properties( pack / "shaders" / "shaders.properties" );
            REQUIRE( properties );
            properties << "screen = TINT <profile>\nprofile.medium = QUALITY=2\n";
            std::ofstream fragment( pack / "shaders" / "final.fsh" );
            REQUIRE( fragment );
            fragment << "#version 330 compatibility\n//#define TINT\n#define QUALITY 1 // [1 2]\n"
                     "#ifdef TINT\nconst float rgb = 1.0;\n#else\nconst float rgb = 0.0;\n#endif\n"
                     "void main(){ gl_FragColor = vec4(rgb * float(QUALITY)); }\n";
        }
        REQUIRE( fp3d_shaderpacks::choose( id ) );
        using fp3d_iris::shader_configuration;
        const shader_configuration medium{ "medium", {} };
        const shader_configuration edited{ "medium", { { "TINT", "true" } } };
        REQUIRE( fp3d_shaderpacks::apply_iris_configuration( medium ) );
        const auto find_window = []( std::string_view name ) -> ImGuiWindow * {
            for( auto *window : GImGui->Windows ) {
                if( window->WasActive && std::string_view( window->Name ).find( name ) !=
                    std::string_view::npos ) {
                    return window;
                }
            }
            return nullptr;
        };
        for( const bool apply : { false, true } ) {
            CAPTURE( apply );
            int view = 1;
            int keys = 1;
            int style = 1;
            auto settings = fp3d_input::create_mode_settings( view, keys, style );
            const auto draw = [&]() {
                ImGui_ImplSDLRenderer3_NewFrame();
                ImGui_ImplSDL3_NewFrame();
                ImGui::NewFrame();
                settings->draw();
                ImGui::Render();
            };
            draw();
            draw();
            auto *navigation = find_window( "/##mode_navigation" );
            REQUIRE( navigation );
            REQUIRE( navigation->ParentWindow );
            ImGui::ActivateItemByID( navigation->GetID( fp3d_ui::text( "     Shaders", "     光影设置" ) ) );
            draw();
            draw();
            auto *body = find_window( "/##mode_content" );
            REQUIRE( body );
            // The first root-table item is the TINT checkbox. Recreate its
            // screen, table and option ID stack to activate the real widget.
            const ImGuiID root = body->GetID( "" );
            const ImGuiID table = ImHashStr( "##iris_settings", 0, root );
            const int index = 0;
            const ImGuiID option = ImHashData( &index, sizeof( index ), table );
            ImGui::ActivateItemByID( ImHashStr( "###option", 0, option ) );
            draw();
            CHECK( fp3d_shaderpacks::selected_iris_pack().source->configuration == medium );
            ImGui::ActivateItemByID( navigation->GetID( fp3d_ui::text( "     Display Mode", "     画面模式" ) ) );
            draw();
            draw();
            const char *action = apply ? fp3d_ui::text( "Apply Settings", "应用设置" ) :
                                 fp3d_ui::text( "Cancel", "取消" );
            ImGui::ActivateItemByID( navigation->ParentWindow->GetID( action ) );
            draw();
            CHECK_FALSE( settings->get_is_open() );
            REQUIRE( fs::is_regular_file( file ) );
            fp3d_shaderpacks::request_reload();
            CHECK( fp3d_shaderpacks::selected_iris_pack().source->configuration ==
                   ( apply ? edited : medium ) );
        }
    }
    const auto draw_menu = [&]( cataimgui::window &menu, bool clear = true ) {
        if( clear ) {
            SDL_SetRenderDrawColor( renderer.get(), 18, 22, 18, 255 );
            SDL_RenderClear( renderer.get() );
        }
        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
        menu.draw();
        ImGui::Render();
        ImGui_ImplSDLRenderer3_RenderDrawData( ImGui::GetDrawData(), renderer.get() );
    };
    const auto save_menu = [&]( const char *filename ) {
        if( const char *directory = std::getenv( "CDDA_2D_PANEL_QA_DIR" ) ) {
            SDL_Surface_Ptr picture( SDL_RenderReadPixels( renderer.get(), nullptr ) );
            REQUIRE( picture );
            const auto path = std::filesystem::path( directory ) / filename;
            CHECK( IMG_SavePNG( picture.get(), path.u8string().c_str() ) );
        }
    };
    SECTION( "realtime Q toggles auto attack on the first page with and without spells" ) {
#if defined(LOCALIZE)
        const auto previous = TranslationManager::GetInstance().GetCurrentLanguage();
        on_out_of_scope restore_language( [&]() { set_language( previous ); } );
        set_language( "zh_CN" );
#endif
        using namespace fp3d_quick_menu;
        const override_option disabled( "FP3D_REALTIME_AUTO_ATTACK", "false" );
        fp3d_compositor::set_viewport( 0, 0, 1280, 720, 1280, 720 );
        fp3d_compositor::set_input_context( "FP3D_WHEEL" );
        for( bool magic : { false, true } ) {
            for( bool enabled : { false, true } ) {
                const auto options = realtime_entries( magic );
                REQUIRE( options.size() == ( magic ? 10 : 9 ) );
                REQUIRE( options.size() <= realtime_slots );
                const auto row = std::find_if( options.begin(), options.end(), []( const entry &item ) {
                    return item.command && std::string_view( item.command ) == auto_attack_command;
                } );
                REQUIRE( row != options.end() );
                CHECK( std::string_view( row->label ) == ( enabled ?
                       fp3d_ui::text( "Auto attack\n [Enabled]", "自动攻击\n[已开启]" ) :
                       fp3d_ui::text( "Auto attack\n [Disabled]", "自动攻击\n[已关闭]" ) ) );
                auto wheel = create_context( options, fp3d_ui::text( "Quick Actions", "快捷行动" ),
                                             100, realtime_slots );
                const double angle = ( row - options.begin() ) * 6.28318530718 / options.size();
                for( int frame = 0; frame < 3; ++frame ) {
                    ImGui::GetIO().AddMousePosEvent( 640 + 140 * std::sin( angle ), 360 - 140 * std::cos( angle ) );
                    draw_menu( *wheel );
                }
                if( enabled == magic ) {
                    save_menu( enabled ? "q-attack-on.png" : "q-attack-off.png" );
                }
                ImGui::GetIO().AddMouseButtonEvent( 0, true );
                draw_menu( *wheel );
                REQUIRE_FALSE( wheel->get_is_open() );
                REQUIRE( wheel->get_button_action() == auto_attack_command );
                // Closing the last window clears ImGui's queue. Consume the release first.
                ImGui::GetIO().AddMouseButtonEvent( 0, false );
                draw_menu( *wheel );
                toggle_auto_attack();
                CHECK( get_option<bool>( "FP3D_REALTIME_AUTO_ATTACK" ) != enabled );
            }
        }
        CHECK( you.get_moves() == moves );
        CHECK( calendar::turn == time );
    }
    bool test_other_menus = false;
    SECTION( "existing menus and settings controls" ) {
        test_other_menus = true;
    }
    if( !test_other_menus ) {
        return;
    }

    // Exercise the production cursor menu and Q wheel without any 3D snapshot.
    fp3d_compositor::set_viewport( 0, 0, 1280, 720, 1280, 720 );
    fp3d_compositor::set_input_context( "MODERN_2D_CONTEXT" );
    CHECK( fp3d_compositor::modern_2d_overlay_open() );
    const std::vector<fp3d_quick_menu::entry> choices = {
        { "前往此处", "沿原版路径前往此处。", ACTION_NULL, "MODERN_2D_TRAVEL" },
        { "打开", "打开点中的门。", ACTION_OPEN, nullptr },
        { "拾取物品", "此项暂不可用。", ACTION_PICKUP, nullptr, false }
    };
    int selected_view = 1;
    int selected_keys = 1;
    int selected_style = 1;
    auto settings = fp3d_input::create_mode_settings( selected_view, selected_keys, selected_style );
    for( int frame = 0; frame < 3; ++frame ) { draw_menu( *settings ); }
    save_menu( "mode-settings.png" );
    ImGuiWindow *settings_window = nullptr;
    for( auto *candidate : GImGui->Windows ) {
        if( candidate->WasActive && !( candidate->Flags & ImGuiWindowFlags_ChildWindow ) &&
            std::string( candidate->Name ).find( fp3d_ui::text( "Mode Settings##", "模式设置##" ) ) == 0 ) {
            settings_window = candidate;
        }
    }
    REQUIRE( settings_window );
    CHECK( settings_window->Size.x == Approx( 1280 * .85f ).margin( 1.f ) );
    CHECK( settings_window->Size.y == Approx( 720 * .85f ).margin( 1.f ) );
    CHECK( settings_window->Pos.x == Approx( ( 1280 - settings_window->Size.x ) / 2 ).margin( 1.f ) );
    CHECK( settings_window->Pos.y == Approx( ( 720 - settings_window->Size.y ) / 2 ).margin( 1.f ) );
    const auto find_child = []( const char *name ) -> ImGuiWindow * {
        for( auto *candidate : GImGui->Windows ) {
            if( candidate->WasActive && std::string( candidate->Name ).find( name ) != std::string::npos ) {
                return candidate;
            }
        }
        return nullptr;
    };
    const auto click_settings = [&]( const ImVec2 &position ) {
        for( int frame = 0; frame < 4; ++frame ) {
            ImGui::GetIO().AddMousePosEvent( position.x, position.y );
            ImGui::GetIO().AddMouseButtonEvent( 0, frame == 1 );
            draw_menu( *settings );
        }
    };
    auto *body = find_child( "/##mode_content" );
    auto *navigation = find_child( "/##mode_navigation" );
    REQUIRE( body );
    REQUIRE( navigation );
    CHECK( navigation->Size.x == Approx( settings_window->InnerRect.GetWidth() * .24f ).margin( 9.f ) );
    const ImVec2 classic_choice( body->DC.CursorStartPos.x + 25.f,
                                body->DC.CursorStartPos.y + 3 * ( 18.f + 6.f ) - 6.f );
    click_settings( classic_choice );
    CHECK( selected_view == 0 );
    CHECK( selected_keys == 1 );
    CHECK( selected_style == 1 );
    const ImVec2 modern_choice( body->DC.CursorStartPos.x + body->WorkRect.GetWidth() * .75f,
                                classic_choice.y );
    click_settings( modern_choice );
    CHECK( selected_view == 1 );

    const auto open_combo = [&]( const ImVec2 &position ) {
        click_settings( position );
        REQUIRE( ImGui::IsPopupOpen( nullptr, ImGuiPopupFlags_AnyPopupId ) );
        auto *popup = GImGui->OpenPopupStack.back().Window;
        REQUIRE( popup );
        return popup;
    };
    // The combo uses its own ImGui window. Opening it is insufficient if the
    // settings window is then reordered above it and intercepts the click.
    auto *camera_popup = open_combo( ImVec2( body->Pos.x + 100.f, body->Pos.y + 317.f ) );
    const ImVec2 overhead_option( camera_popup->DC.CursorStartPos.x + 25.f,
                                 camera_popup->DC.CursorStartPos.y + 18.f + 6.f + 8.f );
    ImGui::GetIO().AddMousePosEvent( overhead_option.x, overhead_option.y );
    draw_menu( *settings );
    CHECK( GImGui->HoveredWindow == camera_popup );
    click_settings( overhead_option );
    CHECK_FALSE( ImGui::IsPopupOpen( nullptr, ImGuiPopupFlags_AnyPopupId ) );

    const char *settings_captures[] = {
        "mode-display.png", "mode-controls.png", "mode-interface.png", "mode-shaders.png",
        "mode-performance.png"
    };
    const float button_height = ( 18.f + 2 * 5.f ) * 1.35f;
    for( int page = 0; page < 5; ++page ) {
        const ImVec2 item( navigation->DC.CursorStartPos.x + 35.f,
                           navigation->DC.CursorStartPos.y + page * ( button_height + 6.f ) +
                           button_height * .5f );
        click_settings( item );
        auto *active_body = find_child( "/##mode_content" );
        REQUIRE( active_body );
        if( page != 0 ) {
            CHECK( active_body != body );
        }
        body = active_body;
        CHECK( active_body->OuterRectClipped.Max.y < settings_window->InnerRect.Max.y );
        save_menu( settings_captures[page] );
        if( page == 4 ) {
            // The sound duration slider previews every mouse move. The options file
            // should only change after the drag ends, even at high input rates.
            constexpr const char *duration = "REALTIME_SOUND_MARKER_SECONDS";
            const auto original = PATH_INFO::options().get_unrelative_path();
            const auto file = original.parent_path() / ( "slider-" + std::to_string( SDL_GetTicksNS() ) + ".json" );
            PATH_INFO::set_options( file.generic_u8string() );
            on_out_of_scope restore_options( [&]() {
                PATH_INFO::set_options( original.generic_u8string() );
                std::error_code ignored;
                std::filesystem::remove( file, ignored );
            } );
            override_option initial( duration, "1" );
            REQUIRE( get_options().save() );
            const auto before = read_entire_file( file );
            REQUIRE_FALSE( before.empty() );
            const auto move_slider = [&]( float fraction, bool down ) {
                const auto origin = body->DC.CursorStartPos;
                ImGui::GetIO().AddMousePosEvent( origin.x + body->ItemWidthDefault * fraction,
                                                 origin.y + 44.f );
                ImGui::GetIO().AddMouseButtonEvent( 0, down );
                draw_menu( *settings );
            };
            move_slider( .25f, false );
            move_slider( .25f, true );
            const int first = get_option<int>( duration );
            REQUIRE( first > 1 );
            move_slider( .75f, true );
            CHECK( get_option<int>( duration ) > first );
            CHECK( ( read_entire_file( file ) == before ) );
            move_slider( .75f, false );
            CHECK( ( read_entire_file( file ) != before ) );
        }
        if( page == 3 ) {
            for( float y : { 110.f, 198.f } ) {
                auto *popup = open_combo( ImVec2( body->Pos.x + 100.f, body->Pos.y + y ) );
                ImGui::GetIO().AddMousePosEvent( popup->DC.CursorStartPos.x + 20.f,
                                                 popup->DC.CursorStartPos.y + 8.f );
                draw_menu( *settings );
                CHECK( GImGui->HoveredWindow == popup );
                click_settings( ImVec2( settings_window->Pos.x - 10.f, settings_window->Pos.y + 20.f ) );
                CHECK_FALSE( ImGui::IsPopupOpen( nullptr, ImGuiPopupFlags_AnyPopupId ) );
            }
        }
    }
    REQUIRE( SDL_SetWindowSize( window.get(), 1920, 1080 ) );
    REQUIRE( SDL_SyncWindow( window.get() ) );
    settings->mark_resized();
    draw_menu( *settings );
    CHECK( settings_window->Size.x == Approx( 1920 * .85f ).margin( 1.f ) );
    CHECK( settings_window->Size.y == Approx( 1080 * .85f ).margin( 1.f ) );
    REQUIRE( SDL_SetWindowSize( window.get(), 1280, 720 ) );
    REQUIRE( SDL_SyncWindow( window.get() ) );
    CHECK( calendar::turn == time );
    CHECK( you.get_moves() == moves );
    CHECK( you.pos_abs() == position );
    settings.reset();
    auto popup = fp3d_quick_menu::create_dropdown( choices, point( 1250, 710 ) );
    for( int frame = 0; frame < 3; ++frame ) { draw_menu( *popup ); }
    ImGuiWindow *list = nullptr;
    for( auto *candidate : GImGui->Windows ) {
        if( candidate->WasActive && std::string( candidate->Name ).find( "地块操作##" ) == 0 ) {
            list = candidate;
        }
    }
    REQUIRE( list );
    CHECK( list->Pos.x >= 0 );
    CHECK( list->Pos.y >= 0 );
    CHECK( list->Pos.x + list->Size.x <= 1280 );
    CHECK( list->Pos.y + list->Size.y <= 720 );
    save_menu( "context-menu.png" );
    const ImVec2 first_row( list->Pos.x + 30, list->DC.CursorStartPos.y + 14 );
    for( int frame = 0; frame < 3; ++frame ) {
        ImGui::GetIO().AddMousePosEvent( first_row.x, first_row.y );
        ImGui::GetIO().AddMouseButtonEvent( 0, frame == 1 );
        draw_menu( *popup );
    }
    CHECK_FALSE( popup->get_is_open() );
    CHECK( popup->get_button_action() == "MODERN_2D_TRAVEL" );
    popup.reset();

    // Draw the popup over the already composed world. Pixels outside the popup
    // must retain their map color throughout the menu's hover updates.
    constexpr Uint32 map_pixel = 0x122216ff;
    std::vector<Uint32> map_pixels( 1280 * 720, map_pixel );
    REQUIRE( SDL_SetRenderDrawColor( renderer.get(), 0x12, 0x22, 0x16, 0xff ) );
    REQUIRE( SDL_RenderClear( renderer.get() ) );
    auto retained = fp3d_quick_menu::create_dropdown( choices, point( 100, 100 ) );
    for( int frame = 0; frame < 60; ++frame ) {
        ImGui::GetIO().AddMousePosEvent( 125 + frame * 3, 186 );
        draw_menu( *retained, false );
        if( frame > 6 ) {
            for( const auto *window : GImGui->Windows ) {
                CHECK_FALSE( ( window->Active && ( window->Flags & ImGuiWindowFlags_Tooltip ) ) );
            }
        }
    }
    REQUIRE( ReadRenderPixels( renderer.get(), nullptr, SDL_PIXELFORMAT_RGBA8888,
                                  map_pixels.data(), 1280 * 4 ) == 0 );
    int stale_pixels = 0;
    for( int y = 0; y < 720; ++y ) {
        for( int x = 420; x < 1280; ++x ) {
            stale_pixels += map_pixels[y * 1280 + x] != map_pixel;
        }
    }
    CHECK( stale_pixels == 0 );
    CHECK( retained->get_is_open() );
    save_menu( "context-retained-clean.png" );
    retained.reset();

    auto responsive = fp3d_quick_menu::create_dropdown( choices, point( 100, 100 ) );
    for( int frame = 0; frame < 3; ++frame ) {
        ImGui::GetIO().AddMousePosEvent( 130, 122 );
        draw_menu( *responsive );
    }
    ImGui::GetIO().AddMouseButtonEvent( 0, true );
    draw_menu( *responsive );
    CHECK_FALSE( responsive->get_is_open() ); // Respond on press, before release.
    CHECK( responsive->get_button_action() == "MODERN_2D_TRAVEL" );
    ImGui::GetIO().AddMouseButtonEvent( 0, false );
    responsive.reset();
    // The SDL release arrives after the menu has already gone away.
    SDL_Event released{};
    released.type = SDL_EVENT_MOUSE_BUTTON_UP;
    released.button.windowID = SDL_GetWindowID( window.get() );
    released.button.button = SDL_BUTTON_LEFT;
    REQUIRE( ImGui_ImplSDL3_ProcessEvent( &released ) );

    {
        auto aiming = fp3d_quick_menu::create_dropdown( {
            { "瞄准", "进入原版瞄准。", ACTION_FIRE, nullptr, true }
        }, point( 100, 100 ) );
        ImGui::GetIO().AddMousePosEvent( 130, 122 );
        draw_menu( *aiming );
        draw_menu( *aiming );
        ImGui::GetIO().AddMouseButtonEvent( 0, true );
        draw_menu( *aiming );
        CHECK( aiming->get_is_open() );
        CHECK_FALSE( aiming->has_button_action() );
        ImGui::GetIO().AddMouseButtonEvent( 0, false );
        draw_menu( *aiming );
        CHECK_FALSE( aiming->get_is_open() );
        CHECK( aiming->get_button_action() == action_ident( ACTION_FIRE ) );
    }

    fp3d_compositor::set_input_context( "FP3D_WHEEL" );
    CHECK( fp3d_compositor::modern_2d_overlay_open() );
    auto wheel = fp3d_quick_menu::create();
    for( int frame = 0; frame < 3; ++frame ) {
        ImGui::GetIO().AddMousePosEvent( 640, 220 );
        draw_menu( *wheel );
    }
    save_menu( "q-wheel.png" );
    ImGui::GetIO().AddMouseButtonEvent( 0, true );
    draw_menu( *wheel );
    CHECK_FALSE( wheel->get_is_open() );
    CHECK( wheel->get_button_action() == action_ident( ACTION_THROW ) );
    ImGui::GetIO().AddMouseButtonEvent( 0, false );
    wheel.reset();

    auto disabled = fp3d_quick_menu::create_dropdown( choices, point( 100, 100 ) );
    for( int frame = 0; frame < 3; ++frame ) {
        ImGui::GetIO().AddMousePosEvent( 130, 186 );
        ImGui::GetIO().AddMouseButtonEvent( 0, frame == 1 );
        draw_menu( *disabled );
    }
    CHECK( disabled->get_is_open() );
    CHECK_FALSE( disabled->has_button_action() );
    ImGui::GetIO().AddMouseButtonEvent( 1, true );
    draw_menu( *disabled );
    CHECK_FALSE( disabled->get_is_open() );
    CHECK_FALSE( disabled->has_button_action() );
    disabled.reset();

    auto cancelled = fp3d_quick_menu::create_dropdown( choices, point( 100, 100 ) );
    ImGui::GetIO().AddMouseButtonEvent( 1, false );
    draw_menu( *cancelled );
    ImGui::GetIO().AddMousePosEvent( 600, 400 );
    ImGui::GetIO().AddMouseButtonEvent( 0, true );
    draw_menu( *cancelled );
    CHECK_FALSE( cancelled->get_is_open() );
    CHECK_FALSE( cancelled->has_button_action() );
    ImGui::GetIO().AddMouseButtonEvent( 0, false );
    cancelled.reset();

    // All shared interaction interfaces also work before any 3D scene exists.
    {
        restore_on_out_of_scope restore_rng( rng_get_engine() );
        npc speaker;
        speaker.name = "互动界面测试员";
        speaker.set_fac( faction_id( "no_faction" ) );
        speaker.setpos( here, you.pos_bub( here ) + tripoint_rel_ms::north );
        item stock( itype_id( "9mm" ), calendar::turn, 12 );
        stock.set_owner( speaker );
        const auto ammunition = speaker.i_add( stock );
        REQUIRE( ammunition );
        const auto bench = you.pos_bub( here ) + tripoint_rel_ms::east;
        here.furn_set( bench, furn_str_id( "f_counter" ) );
        for( int percent : { 100, 150 } ) {
            CAPTURE( percent );
            ImGui::GetIO().ClearInputMouse();
            fp3d_compositor::set_input_context( "FP3D_PANEL" );
            CHECK( fp3d_compositor::survival_menu_available() );
            auto crafting = fp3d_modern_ui::create( you, here, percent, false, 2, {},
                            std::nullopt, here.get_abs( bench ) );
            for( int frame = 0; frame < 3; ++frame ) { draw_menu( *crafting ); }
            save_menu( percent == 100 ? "workbench-100.png" : "workbench-150.png" );
            crafting.reset();

            int selected_reply = 0;
            {
                fp3d_dialogue::window dialogue( speaker, "你好，需要什么帮助？", selected_reply, true, percent );
                dialogue.set_responses( { { c_white, "a", "我想看看你的物品。" },
                                         { c_white, "b", "再见。" } }, { true, true } );
                CHECK( fp3d_compositor::survival_menu_available() );
                CHECK_FALSE( fp3d_compositor::turn_based() );
                for( int frame = 0; frame < 3; ++frame ) { draw_menu( dialogue ); }
                ImGuiWindow *responses = nullptr;
                for( auto *candidate : GImGui->Windows ) {
                    if( candidate->Active && std::string( candidate->Name ).find( "/回复选项_" ) != std::string::npos ) {
                        responses = candidate;
                    }
                }
                REQUIRE( responses );
                save_menu( percent == 100 ? "dialogue-100.png" : "dialogue-150.png" );
                const ImVec2 reply( responses->DC.CursorStartPos.x + 30,
                                    responses->DC.CursorStartPos.y + 20 * percent / 100.0f );
                for( int frame = 0; frame < 3; ++frame ) {
                    ImGui::GetIO().AddMousePosEvent( reply.x, reply.y );
                    ImGui::GetIO().AddMouseButtonEvent( 0, frame == 1 );
                    draw_menu( dialogue );
                }
                std::string action = "NONE";
                dialogue.handle_action( action );
                CHECK( action == "CONFIRM" );
                CHECK( selected_reply == 0 );
            }
            ImGui::GetIO().ClearInputMouse();
            {
                trade_ui model( you, speaker );
                fp3d_trade::window trading( model, percent );
                CHECK( fp3d_compositor::survival_menu_available() );
                CHECK_FALSE( fp3d_compositor::turn_based() );
                for( int frame = 0; frame < 3; ++frame ) { draw_menu( trading ); }
                save_menu( percent == 100 ? "trade-100.png" : "trade-150.png" );
                ImGui::GetIO().WantTextInput = false;
                trading.handle_action( "QUIT" );
                REQUIRE( trading.process_action() );
                CHECK( ammunition->charges == 12 );
            }
        }
        here.furn_set( bench, furn_str_id( "f_null" ) );
        fp3d_compositor::set_input_context( "FP3D_PANEL" );
    }
    CHECK( calendar::turn == time );
    CHECK( you.get_moves() == moves );
    CHECK( you.pos_abs() == position );
    CHECK( rng_get_engine() == random );
    // Focused text fields accept IME input in 2D too, but world input does not.
    fp3d_compositor::set_input_context( "FP3D_PANEL" );
    CHECK_FALSE( fp3d_compositor::modern_2d_overlay_open() );
    ImGui::GetIO().WantTextInput = true;
    CHECK( fp3d_compositor::menu_text_input() );
    fp3d_compositor::set_input_context( "DEFAULTMODE" );
    CHECK_FALSE( fp3d_compositor::menu_text_input() );
    ImGui::GetIO().WantTextInput = false;

    // Use real character art and an equipable overlay in the SDL renderer.
    you.name = "超长中文姓名用于检查人物档案在小窗口内是否正确换行";
    you.male = true;
    const char *external_tiles = std::getenv( "CDDA_SURVIVAL_QA_TILESET" );
    const std::string primary_tiles = external_tiles ? external_tiles : "UltimateCataclysm";
    override_option tiles( "TILES", primary_tiles );
    tilecontext->load_tileset( primary_tiles, false, false, false );
    const auto texture_pixels = [&]( SDL_Texture *texture ) {
        SDL_Texture *previous = SDL_GetRenderTarget( renderer.get() );
        REQUIRE( SDL_SetRenderTarget( renderer.get(), texture ) );
        on_out_of_scope restore_target( [&]() {
            SDL_SetRenderTarget( renderer.get(), previous );
        } );
        float w = 0;
        float h = 0;
        REQUIRE( SDL_GetTextureSize( texture, &w, &h ) );
        std::vector<Uint32> pixels( static_cast<size_t>( w * h ) );
        REQUIRE( ReadRenderPixels( renderer.get(), nullptr, SDL_PIXELFORMAT_RGBA8888,
                                  pixels.data(), static_cast<int>( w ) * 4 ) == 0 );
        return pixels;
    };
    auto bare_portrait = fp3d_materials::character_icon( you );
    REQUIRE( bare_portrait );
    const auto bare_pixels = texture_pixels( bare_portrait.get() );
    const auto backpack = you.wear_item( item( itype_id( "backpack" ) ), false );
    REQUIRE( backpack );
    auto worn_portrait = fp3d_materials::character_icon( you );
    REQUIRE( worn_portrait );
    CHECK( texture_pixels( worn_portrait.get() ) != bare_pixels );
    you.toggle_trait( trait_id( "QUICK" ) );
    {
        override_option alternative( "TILES", "Chibi_Ultica" );
        tilecontext->load_tileset( "Chibi_Ultica", false, false, false );
        auto alternate_portrait = fp3d_materials::character_icon( you );
        CHECK( alternate_portrait );
    }
    tilecontext->load_tileset( primary_tiles, false, false, false );

    const auto before_turn = calendar::turn;
    const int before_moves = you.get_moves();
    const auto before_rng = rng_get_engine();
    const auto original_background = ImGui::GetColorU32( ImGuiCol_WindowBg );
    const std::array<point, 3> resolutions = { point( 640, 480 ), point( 1280, 720 ),
                                              point( 1920, 1080 ) };
    for( const point &resolution : resolutions ) {
        REQUIRE( SDL_SetWindowSize( window.get(), resolution.x, resolution.y ) );
        REQUIRE( SDL_SyncWindow( window.get() ) );
        // Hidden SDL windows may keep the original swapchain dimensions after
        // resizing. Render to a matching target so the screenshot is exact.
        SDL_Texture_Ptr frame_target( SDL_CreateTexture( renderer.get(), SDL_PIXELFORMAT_RGBA32,
                                      SDL_TEXTUREACCESS_TARGET, resolution.x, resolution.y ) );
        REQUIRE( frame_target );
        SDL_Texture *previous_target = SDL_GetRenderTarget( renderer.get() );
        REQUIRE( SDL_SetRenderTarget( renderer.get(), frame_target.get() ) );
        on_out_of_scope restore_target( [&]() {
            SDL_SetRenderTarget( renderer.get(), previous_target );
        } );
        for( const int percent : { 100, 125, 150 } ) {
            for( const int camera_mode : { 0, 1, 2, 3 } ) {
                CAPTURE( resolution, percent, camera_mode );
                fp3d_compositor::apply_modes( camera_mode != 0, true );
                if( camera_mode != 0 ) {
                    fp3d_compositor::set_camera_mode( static_cast<fp3d_camera::view_mode>( camera_mode - 1 ) );
                }
                fp3d_compositor::set_input_context( "FP3D_PANEL" );
                auto profile = fp3d_modern_ui::create( you, here, percent, false, 1 );
                for( int frame = 0; frame < 3; ++frame ) {
                    draw_menu( *profile );
                }
                auto *profile_child = find_child( "/人物档案" );
                auto *center_child = find_child( "/人物分类" );
                auto *detail_child = find_child( "/人物详情" );
                REQUIRE( profile_child );
                REQUIRE( center_child );
                REQUIRE( detail_child );
                CHECK( profile_child->Pos.x < center_child->Pos.x );
                CHECK( center_child->Pos.x < detail_child->Pos.x );
                CHECK( detail_child->Pos.x + detail_child->Size.x <= resolution.x );
                CHECK( detail_child->Pos.y + detail_child->Size.y <= resolution.y );
                CHECK( ImGui::GetColorU32( ImGuiCol_WindowBg ) == original_background );
                if( resolution == point( 1280, 720 ) && percent == 100 && camera_mode == 0 ) {
                    const char *shots[] = { "character-body.png", "character-equipment.png",
                                           "character-attributes.png", "character-traits.png" };
                    auto *tabs = GImGui->TabBars.GetByKey( center_child->GetID( "人物分类" ) );
                    REQUIRE( tabs );
                    REQUIRE( tabs->Tabs.Size == 4 );
                    for( int i = 0; i < tabs->Tabs.Size; ++i ) {
                        const auto &tab = tabs->Tabs[i];
                        const ImGuiID tab_id = tab.ID;
                        const float x = tabs->BarRect.Min.x + tab.Offset + tab.Width * .5f;
                        const float y = ( tabs->BarRect.Min.y + tabs->BarRect.Max.y ) * .5f;
                        for( int frame = 0; frame < 4; ++frame ) {
                            ImGui::GetIO().AddMousePosEvent( x, y );
                            ImGui::GetIO().AddMouseButtonEvent( 0, frame == 1 );
                            draw_menu( *profile );
                        }
                        CHECK( tabs->SelectedTabId == tab_id );
                        if( i == 1 ) {
                            const float before_height = detail_child->ContentSize.y;
                            const ImVec2 first_gear( center_child->DC.CursorStartPos.x + 30.f,
                                                     center_child->DC.CursorStartPos.y + 135.f );
                            for( int frame = 0; frame < 4; ++frame ) {
                                ImGui::GetIO().AddMousePosEvent( first_gear.x, first_gear.y );
                                ImGui::GetIO().AddMouseButtonEvent( 0, frame == 1 );
                                draw_menu( *profile );
                            }
                            CHECK( detail_child->ContentSize.y > before_height );
                        }
                        save_menu( shots[i] );
                    }
                } else if( resolution == point( 640, 480 ) && percent == 150 && camera_mode == 0 ) {
                    save_menu( "character-480p-150.png" );
                } else if( resolution == point( 1920, 1080 ) && percent == 125 && camera_mode == 2 ) {
                    save_menu( "character-1080p-125.png" );
                }
            }
        }
    }
    CHECK( calendar::turn == before_turn );
    CHECK( you.get_moves() == before_moves );
    CHECK( rng_get_engine() == before_rng );

    fp3d_compositor::apply_modes( false, true );
    fp3d_compositor::set_input_context( "FP3D_PANEL" );
    const tripoint_bub_ms ground = you.pos_bub( here ) + tripoint_rel_ms::north;
    here.ter_set( ground, ter_str_id( "t_floor" ) );
    here.furn_set( ground, furn_str_id( "f_null" ) );
    here.add_item( ground, item( itype_id( "rock" ) ), 144 );
    here.build_map_cache( ground.z() );
    here.update_visibility_cache( ground.z() );
    REQUIRE( here.i_at( ground ).size() >= 128 );
    REQUIRE( SDL_SetWindowSize( window.get(), 1280, 720 ) );
    REQUIRE( SDL_SyncWindow( window.get() ) );
    auto inventory = fp3d_modern_ui::create( you, here, 100, false, 0 );
    for( int frame = 0; frame < 3; ++frame ) {
        draw_menu( *inventory );
    }
    auto *nearby = find_child( "/##拾取列表" );
    REQUIRE( nearby );
    CHECK( nearby->ScrollMax.y > 1000 );
    save_menu( "inventory-long-list.png" );
    inventory.reset();

    item kit( itype_id( "bottle_plastic" ) );
    REQUIRE( kit.put_in( item( itype_id( "bandages" ) ), pocket_type::CONTAINER ).success() );
    kit.set_var( "fp3d_inventory_tree_open", "1" );
    REQUIRE( ( **backpack ).put_in( kit, pocket_type::CONTAINER ).success() );
    REQUIRE( ( **backpack ).put_in( item( itype_id( "hammer" ) ), pocket_type::CONTAINER ).success() );
    inventory = fp3d_modern_ui::create( you, here, 100, false, 0 );
    for( int frame = 0; frame < 3; ++frame ) {
        draw_menu( *inventory );
    }
    auto *carried = find_child( "/我的物品" );
    REQUIRE( carried );
    const float folded_height = carried->ContentSize.y;
    ( **backpack ).set_var( "fp3d_inventory_tree_open", "1" );
    for( int frame = 0; frame < 3; ++frame ) {
        draw_menu( *inventory );
    }
    CHECK( carried->ContentSize.y > folded_height );
    const float folded_pocket_height = carried->ContentSize.y;
    ( **backpack ).set_var( "fp3d_inventory_pocket_open_0", "1" );
    for( int frame = 0; frame < 3; ++frame ) {
        draw_menu( *inventory );
    }
    CHECK( carried->ContentSize.y > folded_pocket_height );
    save_menu( "inventory-compact-tree.png" );

    const auto inventory_mouse = [&]( const ImVec2 &position, bool down ) {
        ImGui::GetIO().AddMousePosEvent( position.x, position.y );
        ImGui::GetIO().AddMouseButtonEvent( ImGuiMouseButton_Left, down );
        draw_menu( *inventory );
    };
    const ImVec2 carried_first( carried->DC.CursorStartPos.x + 65, carried->DC.CursorStartPos.y + 221 );
    const ImVec2 carried_second( carried_first.x + 95, carried_first.y + 38 );
    inventory_mouse( carried_first, false );
    inventory_mouse( carried_first, true );
    inventory_mouse( carried_second, true );
    inventory_mouse( carried_second, false );
    CHECK( std::count_if( carried->DrawList->VtxBuffer.begin(), carried->DrawList->VtxBuffer.end(),
    []( const ImDrawVert &vertex ) {
        return vertex.col == fp3d_survival_style::selected;
    } ) >= 24 );
    save_menu( "inventory-box-selection.png" );
    inventory_mouse( carried_first, false );
    inventory_mouse( carried_first, true );
    inventory_mouse( ImVec2( carried_first.x + 80, carried_first.y ), true );
    REQUIRE( ImGui::GetDragDropPayload() );
    CHECK( ImGui::GetDragDropPayload()->IsDataType( "FP3D_ITEM" ) );
    inventory_mouse( carried_first, false );
    inventory.reset();

    here.i_clear( ground );
    item pickup_bottle( itype_id( "bottle_plastic" ) );
    item bandage( itype_id( "bandages" ) );
    bandage.set_damage( bandage.max_damage() / 2 );
    REQUIRE( pickup_bottle.put_in( bandage, pocket_type::CONTAINER ).success() );
    REQUIRE( pickup_bottle.put_in( item( itype_id( "needle_bone" ) ), pocket_type::CONTAINER ).success() );
    pickup_bottle.set_var( "fp3d_inventory_tree_open", "0" );
    here.add_item_or_charges( ground, pickup_bottle );
    here.add_item_or_charges( ground, bandage );
    here.add_item_or_charges( ground, item( itype_id( "needle_bone" ) ) );
    here.furn_set( ground, furn_str_id( "f_locker" ) );
    here.build_map_cache( ground.z() );
    here.update_visibility_cache( ground.z() );
    auto pickup = fp3d_modern_ui::create( you, here, 100, false, 0, {}, here.get_abs( ground ) );
    const auto mouse_frame = [&]( const ImVec2 &position, bool down ) {
        ImGui::GetIO().AddMousePosEvent( position.x, position.y );
        ImGui::GetIO().AddMouseButtonEvent( 0, down );
        draw_menu( *pickup );
    };
    for( int frame = 0; frame < 3; ++frame ) {
        draw_menu( *pickup );
    }
    auto *sources = find_child( "/##拾取来源" );
    auto *pickup_list = find_child( "/##拾取列表" );
    REQUIRE( sources );
    REQUIRE( pickup_list );
    const float ground_list_height = pickup_list->ContentSize.y;
    const float icon_stride = 44.f + 8.f;
    CHECK( sources->ContentSize.x == Approx( 44.f + icon_stride ).margin( 1.f ) );
    const ImVec2 locker_source( sources->DC.CursorStartPos.x + icon_stride + 22,
                               sources->DC.CursorStartPos.y + 22 );
    mouse_frame( locker_source, false );
    mouse_frame( locker_source, true );
    mouse_frame( locker_source, false );
    draw_menu( *pickup );
    CHECK( pickup_list->ContentSize.y > ground_list_height );
    const float start_y = pickup_list->DC.CursorStartPos.y;
    const ImVec2 first_item( pickup_list->DC.CursorStartPos.x + 65, start_y + 67 );
    const ImVec2 gutter( pickup_list->DC.CursorStartPos.x + 18, first_item.y );
    const ImVec2 second_item( gutter.x, start_y + 108 );
    mouse_frame( gutter, false );
    mouse_frame( gutter, true );
    mouse_frame( second_item, true );
    mouse_frame( second_item, false );
    size_t highlights = 0;
    const ImU32 pickup_selection = ImGui::GetColorU32( fp3d_survival_style::selected,
                                   child_opacity( get_option<int>( option ) ) );
    for( const auto &vertex : pickup_list->DrawList->VtxBuffer ) {
        highlights += vertex.col == pickup_selection;
    }
    CHECK( highlights >= 24 );
    save_menu( "pickup-box-selection.png" );
    mouse_frame( first_item, false );
    mouse_frame( first_item, true );
    mouse_frame( ImVec2( first_item.x - 80, first_item.y ), true );
    REQUIRE( ImGui::GetDragDropPayload() );
    CHECK( ImGui::GetDragDropPayload()->IsDataType( "FP3D_ITEM" ) );
    mouse_frame( first_item, false );

    for( const int percent : { 125, 150 } ) {
        pickup.reset();
        pickup = fp3d_modern_ui::create( you, here, percent, false, 0, {}, here.get_abs( ground ) );
        for( int frame = 0; frame < 3; ++frame ) {
            draw_menu( *pickup );
        }
        sources = find_child( "/##拾取来源" );
        pickup_list = find_child( "/##拾取列表" );
        REQUIRE( sources );
        REQUIRE( pickup_list );
        CHECK( sources->CalcFontSize() == Approx( GImGui->FontBaseSize * percent / 100.f ) );
        CHECK( pickup_list->CalcFontSize() == Approx( GImGui->FontBaseSize * percent / 100.f ) );
        const float empty = pickup_list->ContentSize.y;
        const float factor = percent / 100.f;
        const ImVec2 scaled_locker( sources->DC.CursorStartPos.x + ( icon_stride + 22 ) * factor,
                                    sources->DC.CursorStartPos.y + 22 * factor );
        mouse_frame( scaled_locker, false );
        mouse_frame( scaled_locker, true );
        mouse_frame( scaled_locker, false );
        draw_menu( *pickup );
        CHECK( pickup_list->ContentSize.y > empty );
        save_menu( percent == 125 ? "pickup-125.png" : "pickup-150.png" );
    }

    pickup.reset();
    fp3d_compositor::set_input_context( "DEFAULTMODE" );
    fp3d_compositor::apply_modes( true, true );
    if( fp3d_compositor::view_3d() ) {
        fp3d_compositor::restore_view_mode( "overhead" );
        REQUIRE( fp3d_compositor::overhead() );
        fp3d_compositor::aiming::set_active( true );
        const auto aim_tile = here.get_abs( ground );
        fp3d_compositor::aiming::set_target( aim_tile );
        const int moves_before_orbit = you.get_moves();
        const auto time_before_orbit = calendar::turn;
        const float yaw_before = fp3d_compositor::overhead_azimuth();
        const float distance_before = fp3d_compositor::overhead_distance();
        const bool captured_mouse = ImGui::GetIO().WantCaptureMouse;
        ImGui::GetIO().WantCaptureMouse = false;
        SDL_Event middle{};
        middle.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
        middle.button.windowID = SDL_GetWindowID( window.get() );
        middle.button.button = SDL_BUTTON_MIDDLE;
        middle.button.x = 320;
        middle.button.y = 240;
        REQUIRE( fp3d_compositor::process_event( middle ) );
        SDL_Event drag{};
        drag.type = SDL_EVENT_MOUSE_MOTION;
        drag.motion.windowID = middle.button.windowID;
        drag.motion.state = SDL_BUTTON_MMASK;
        drag.motion.x = 350;
        drag.motion.y = 240;
        drag.motion.xrel = 30;
        CHECK( fp3d_compositor::process_event( drag ) );
        CHECK( fp3d_compositor::overhead_azimuth() == Approx( yaw_before - 10.5f ) );
        SDL_Event wheel{};
        wheel.type = SDL_EVENT_MOUSE_WHEEL;
        wheel.wheel.windowID = middle.button.windowID;
        wheel.wheel.mouse_x = 350;
        wheel.wheel.mouse_y = 240;
        wheel.wheel.y = 1;
        CHECK( fp3d_compositor::process_event( wheel ) );
        CHECK( fp3d_compositor::overhead_distance() == Approx( distance_before - 1.5f ) );
        ImGui::GetIO().WantCaptureMouse = true;
        CHECK_FALSE( fp3d_compositor::process_event( wheel ) );
        ImGui::GetIO().WantCaptureMouse = false;
        wheel.wheel.y = -1;
        CHECK( fp3d_compositor::process_event( wheel ) );
        drag.motion.xrel = -30;
        CHECK( fp3d_compositor::process_event( drag ) );
        middle.type = SDL_EVENT_MOUSE_BUTTON_UP;
        CHECK( fp3d_compositor::process_event( middle ) );
        CHECK_FALSE( fp3d_compositor::process_event( drag ) );
        middle.button.button = SDL_BUTTON_LEFT;
        CHECK_FALSE( fp3d_compositor::process_event( middle ) );
        middle.button.button = SDL_BUTTON_RIGHT;
        CHECK_FALSE( fp3d_compositor::process_event( middle ) );
        CHECK( fp3d_compositor::aiming::target() == aim_tile );
        CHECK( you.get_moves() == moves_before_orbit );
        CHECK( calendar::turn == time_before_orbit );
        ImGui::GetIO().WantCaptureMouse = captured_mouse;
        fp3d_compositor::aiming::set_active( false );
        set_time_to_day();
        here.furn_set( ground, furn_str_id( "f_locker" ) );
        here.build_map_cache( ground.z() );
        here.update_visibility_cache( ground.z() );
        fp3d_compositor::publish_camera( you, here, true );
        const auto submit_world = [&]() {
            fp3d_compositor::compose();
            fp3d_compositor::gpu_world_qa_after_present( SDL_RenderPresent( renderer.get() ) );
            REQUIRE( SDL_WaitForGPUIdle( SDL_GetGPURendererDevice( renderer.get() ) ) );
        };
        submit_world();
        REQUIRE( fp3d_compositor::copy_view() );
        fp3d_compositor::set_input_context( "FP3D_PANEL" );
        pickup = fp3d_modern_ui::create( you, here, 100, false, 0, {}, here.get_abs( ground ) );
        for( int frame = 0; frame < 3; ++frame ) {
            draw_menu( *pickup );
        }
        sources = find_child( "/##拾取来源" );
        REQUIRE( sources );
        const auto white_pixels = [&]() {
            REQUIRE( fp3d_compositor::draw_menu_background( 0, 0, 1280, 720 ) );
            SDL_Surface_Ptr frame( SDL_RenderReadPixels( renderer.get(), nullptr ) );
            REQUIRE( frame );
            SDL_Surface_Ptr pixels( SDL_ConvertSurface( frame.get(), SDL_PIXELFORMAT_RGBA32 ) );
            REQUIRE( pixels );
            size_t count = 0;
            for( int y = 0; y < pixels->h; ++y ) {
                const auto *row = static_cast<const Uint8 *>( pixels->pixels ) + y * pixels->pitch;
                for( int x = 0; x < pixels->w; ++x ) {
                    const Uint8 *p = row + x * 4;
                    count += p[0] >= 250 && p[1] >= 250 && p[2] >= 250;
                }
            }
            return count;
        };
        const size_t normal_pixels = white_pixels();
        const ImVec2 locker_button( sources->DC.CursorStartPos.x + icon_stride + 22,
                                   sources->DC.CursorStartPos.y + 22 );
        mouse_frame( locker_button, false );
        mouse_frame( locker_button, true );
        mouse_frame( locker_button, false );
        submit_world();
        const size_t highlighted_pixels = white_pixels();
        CHECK( highlighted_pixels > normal_pixels + 100 );
        draw_menu( *pickup, false );
        const auto *pickup_window = sources->RootWindow;
        REQUIRE( pickup_window );
        CHECK( pickup_window->Size.y == Approx( ImGui::GetIO().DisplaySize.y * .93f ).margin( 1.f ) );
        CHECK( pickup_window->Pos.y == Approx( ImGui::GetIO().DisplaySize.y * .035f ).margin( 1.f ) );
        save_menu( "pickup-highlight-3d.png" );
        pickup.reset();
        submit_world();
        CHECK( white_pixels() + 100 < highlighted_pixels );

        const auto player = you.pos_bub( here );
        here.furn_set( ground, furn_str_id( "f_null" ) );
        for( int x : { -2, -1, 1, 2 } ) {
            here.ter_set( ground + tripoint_rel_ms( x, 0, 0 ), ter_str_id( "t_wall" ) );
        }
        for( int x = -3; x <= 3; ++x ) {
            here.ter_set( ground + tripoint_rel_ms( x, -3, 0 ), ter_str_id( "t_pavement" ) );
        }
        here.ter_set( ground, ter_str_id( "t_curtains" ) );
        you.setpos( here, ground, false );
        fp3d_snapshot::prepare_view( you, here );
        fp3d_compositor::set_curtain_peek( here.get_abs( ground ), point( 0, -1 ) );
        fp3d_compositor::set_input_context( "LOOK" );
        REQUIRE( fp3d_compositor::active() );
        fp3d_compositor::publish_camera( you, here, true );
        submit_world();
        REQUIRE( fp3d_compositor::draw_menu_background( 0, 0, 1280, 720 ) );
        save_menu( "curtain-peek-overhead.png" );
        you.setpos( here, player, false );
        fp3d_compositor::set_curtain_peek( std::nullopt );
        CHECK_FALSE( fp3d_compositor::active() );
        CHECK( fp3d_compositor::draw_menu_background( 0, 0, 1280, 720 ) );
        fp3d_compositor::set_input_context( "DEFAULTMODE" );
        CHECK( fp3d_compositor::copy_view() );
        fp3d_snapshot::prepare_view( you, here );
        fp3d_compositor::publish_camera( you, here, true );
        submit_world();

        you.setpos( here, ground, false );
        fp3d_snapshot::prepare_view( you, here );
        fp3d_compositor::set_curtain_peek( here.get_abs( ground ), point( 0, -1 ) );
        fp3d_compositor::set_input_context( "LOOK" );
        fp3d_compositor::restore_view_mode( "first_person" );
        REQUIRE( fp3d_compositor::active() );
        fp3d_compositor::publish_camera( you, here, false );
        submit_world();
        REQUIRE( fp3d_compositor::draw_menu_background( 0, 0, 1280, 720 ) );
        save_menu( "curtain-peek-first-person.png" );
        you.setpos( here, player, false );
        fp3d_compositor::set_curtain_peek( std::nullopt );
        CHECK_FALSE( fp3d_compositor::active() );
        CHECK( fp3d_compositor::draw_menu_background( 0, 0, 1280, 720 ) );
    }
}
#endif
