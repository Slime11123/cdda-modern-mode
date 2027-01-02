#include "fp3d_inventory.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include <SDL3_image/SDL_image.h>
#include <cstdlib>
#include <chrono>
#include <cmath>
#include <vector>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <numeric>
#include "avatar.h"
#include "calendar.h"
#include "cata_catch.h"
#include "cata_imgui.h"
#include "cata_scope_helpers.h"
#include "cata_tiles.h"
#include "color_loader.h"
#include "sdl_geometry.h"
#include "sdltiles.h"
#include "fp3d_compositor.h"
#include "fp3d_save_preview.h"
#include "fp3d_camera.h"
#include "fp3d_iris_pack.h"
#include "fp3d_input.h"
#include "fp3d_snapshot.h"
#include "fp3d_shaderpacks.h"
#include "fp3d_interaction.h"
#include "fp3d_map.h"
#include "fp3d_quick_menu.h"
#include "game.h"
#include "item.h"
#include "item_location.h"
#include "item_pocket.h"
#include "json.h"
#include "json_loader.h"
#include "main_menu.h"
#include "map.h"
#include "map_helpers.h"
#include "monster.h"
#include "output.h"
#include "options_helpers.h"
#include "fp3d_materials.h"
#include "fp3d_geometry_curved.h"
#include "overmapbuffer.h"
#include "player_activity.h"
#include "player_helpers.h"
#include "realtime_game_save.h"
#include "worldfactory.h"
#include "zzip.h"
#include "rng.h"

TEST_CASE( "modern_realtime_worlds_are_playable_by_default", "[simulation_mode]" )
{
    CHECK( modern_realtime_preview_available() );
}

TEST_CASE( "room_world_is_selectable_before_creating_a_character", "[room_preview][simulation_mode]" )
{
    const WORLD *active = world_generator->active_world;
    WORLD *created = world_generator->make_new_world( false, {}, true );
    REQUIRE( created );
    const std::string name = created->world_name;
    const on_out_of_scope cleanup( [&] {
        world_generator->delete_world( name, true );
    } );
    CHECK( world_generator->active_world == active );
    CHECK( world_generator->get_world( name ) == created );
    CHECK( created->simulation_settings().mode == world_simulation_mode::modern_realtime );
    CHECK( created->world_saves.empty() );
    const auto preview = fp3d_save_preview::for_room( *created, std::nullopt );
    const auto guest = fp3d_save_preview::room_preview::decode( preview.encode() );
    REQUIRE( guest );
    CHECK( guest->world == name );
    CHECK( guest->character == preview.character );
    CHECK( WORLD( "regular world" ).simulation_settings().mode == world_simulation_mode::classic );
}

TEST_CASE( "room_preview_uses_save_browser_details_and_bounded_pixels", "[room_preview]" )
{
    using namespace fp3d_save_preview;
    REQUIRE( world_generator->active_world );
    WORLD &world = *world_generator->active_world;
    const save_t save = save_t::from_save_id( "RoomPreview" + std::to_string( SDL_GetTicksNS() ) );
    const auto base = world.folder_path() / save.base_path();
    const auto image_path = ( base + ".preview.png" ).get_unrelative_path();
    const auto info_path = ( base + ".preview.json" ).get_unrelative_path();
    const on_out_of_scope cleanup( [&]() {
        std::error_code ignored;
        std::filesystem::remove( image_path, ignored );
        std::filesystem::remove( info_path, ignored );
    } );
    {
        std::ofstream info( info_path );
        info << R"({"days":11,"mods":["dda","magiclysm"]})";
        REQUIRE( info.good() );
    }
    const auto missing = for_room( world, save );
    CHECK( missing.pixels.empty() );
    CHECK( missing.days == 11 );
    REQUIRE( missing.mods.size() == 2 );
    CHECK( missing.mods.back() == "magiclysm" );
    const SDL_Surface_Ptr image( SDL_CreateSurface( 640, 360, SDL_PIXELFORMAT_RGB24 ) );
    REQUIRE( image );
    REQUIRE( SDL_FillSurfaceRect( image.get(), nullptr, SDL_MapSurfaceRGB( image.get(), 0, 10, 255 ) ) );
    REQUIRE( IMG_SavePNG( image.get(), image_path.generic_u8string().c_str() ) );
    const auto host = for_room( world, save );
    REQUIRE( host.width == 480 );
    REQUIRE( host.height == 270 );
    const auto wire = host.encode();
    const auto guest = room_preview::decode( wire );
    REQUIRE( guest );
    CHECK( guest->world == world.world_name );
    CHECK( guest->character == save.decoded_name() );
    CHECK( guest->days == 11 );
    CHECK( guest->mods == missing.mods );
    CHECK( guest->difficulty == host.difficulty );
    REQUIRE( guest->pixels.size() == 480 * 270 * 3 );
    CHECK( ( guest->pixels == host.pixels ) );
    CHECK( guest->pixels[0] == 0 );
    CHECK( guest->pixels[1] == 10 );
    CHECK( static_cast<unsigned char>( guest->pixels[2] ) == 255 );
    CHECK_FALSE( room_preview::decode( wire.substr( 0, wire.size() - 1 ) ) );
    CHECK_FALSE( room_preview::decode( wire + "x" ) );
    CHECK_FALSE( room_preview::decode( "invalid" ) );
    const auto empty = for_room( world, std::nullopt );
    CHECK( empty.character.empty() );
    CHECK( empty.pixels.empty() );
    CHECK( empty.days == -1 );
}

TEST_CASE( "load_world_badge_and_filters_follow_world_mode_even_without_characters",
           "[save_mode_filter]" )
{
    using namespace fp3d_save_preview;
    const bool has_character = GENERATE( false, true );
    const bool live = GENERATE( false, true );
    WORLD world;
    if( live ) {
        world.load_options( json_loader::from_string(
                                R"([{"name":"WORLD_SIMULATION_MODE","value":"modern_realtime"}])" ).get_array() );
    }
    if( has_character ) {
        world.world_saves.push_back( save_t::from_save_id( "PreviewCharacter" ) );
    }
    REQUIRE( world.world_saves.empty() == !has_character );
    CHECK( is_realtime_world( world ) == live );
    CHECK( matches_save_mode( std::nullopt, world ) );
    CHECK( matches_save_mode( world_simulation_mode::classic, world ) == !live );
    CHECK( matches_save_mode( world_simulation_mode::modern_realtime, world ) == live );
}

TEST_CASE( "missing_user_palettes_use_packaged_defaults_and_preserve_overrides", "[profile_colors]" )
{
    WORLD *const world = world_generator->make_new_world( std::vector<mod_id>{} );
    REQUIRE( world );
    on_out_of_scope cleanup( [world]() {
        world_generator->delete_world( world->world_name, true );
    } );
    REQUIRE( world->save() );
    const cata_path root = world->folder_path();
    const cata_path blocked = root / "blocked";
    std::ofstream( blocked.get_unrelative_path() ) << "not a directory";
    for( const auto &bundled : { PATH_INFO::colors(), PATH_INFO::datadir_path() / "raw" /
                                "imgui_styles" / "default_style.json" } ) {
        const auto name = bundled.get_unrelative_path().filename();
        const auto custom = root / "config" / name;
        CHECK( user_color_file_or_default( blocked / name, bundled ) == bundled );
        REQUIRE( user_color_file_or_default( custom, bundled ) == custom );
        CHECK( std::filesystem::file_size( custom.get_unrelative_path() ) ==
               std::filesystem::file_size( bundled.get_unrelative_path() ) );
        std::ofstream( custom.get_unrelative_path() ) << "[]";
        REQUIRE( user_color_file_or_default( custom, bundled ) == custom );
        CHECK( std::filesystem::file_size( custom.get_unrelative_path() ) == 2 );
    }
}

TEST_CASE( "modern_realtime_quicksave_writes_and_registers_character_without_legacy_moves",
           "[realtime_quicksave]" )
{
    const bool compressed = GENERATE( false, true );
    override_option compression( "WORLD_COMPRESSION2", compressed ? "true" : "false" );
    WORLD *const previous = world_generator->active_world;
    WORLD *const world = world_generator->make_new_world( std::vector<mod_id>{} );
    REQUIRE( world );
    const std::string world_name = world->world_name;
    on_out_of_scope restore_world( [previous, world_name] {
        world_generator->set_active_world( previous );
        world_generator->delete_world( world_name, true );
    } );
    world_generator->set_active_world( world );
    clear_avatar();
    clear_map();
    avatar &you = get_avatar();
    you.setpos( get_map(), tripoint_bub_ms( 65, 65, 0 ) );
    // A previous do_turn test can leave legacy moves on the shared game.
    // Flush them to a different slot in this disposable world.
    if( g->get_moves_since_last_save() != 0 ) {
        you.set_save_id( "QuickSaveSetup" );
        REQUIRE( g->quicksave() );
    }
    const size_t initial_saves = world->world_saves.size();
    you.name = "RealtimeQuickSaveFirstName";
    you.set_save_id( "RealtimeQuickSaveFixture" );
    const save_t entry = save_t::from_save_id( you.get_save_id() );
    const auto path = ( world->folder_path() / ( entry.base_path() + ".sav" ) ).get_unrelative_path();
    REQUIRE( g->get_moves_since_last_save() == 0 );

    g->quicksave();
    CHECK_FALSE( std::filesystem::exists( path ) );
    CHECK_FALSE( world->save_exists( entry ) );

    world->load_options( json_loader::from_string( R"([
        {"name":"WORLD_SIMULATION_MODE","value":"modern_realtime"}
    ])" ).get_array() );
    REQUIRE( world->save() );
    REQUIRE( world->has_compression_enabled() == compressed );
    // A blocked map-memory directory must not publish a partial first save.
    const auto memory = path.parent_path() / ( entry.base_path() + ".mm1" );
    std::ofstream( memory ) << "blocked";
    REQUIRE( std::filesystem::is_regular_file( memory ) );
    CHECK_FALSE( g->quicksave() );
    CHECK_FALSE( world->save_exists( entry ) );
    REQUIRE( std::filesystem::remove( memory ) );
    const auto playtime = path.parent_path() / ( entry.base_path() + ".pt" );
    REQUIRE( std::filesystem::create_directory( playtime ) );
    REQUIRE( g->quicksave() );
    REQUIRE( std::filesystem::remove( playtime ) );
    REQUIRE( world->save_exists( entry ) );
    CHECK( realtime::can_quickload( path, compressed ) );
    for( const auto &suffix : { ".apu.json", ".ano.json" } ) {
        CHECK( realtime::save_record_present( path.parent_path() / ( entry.base_path() + suffix ) ) );
    }
    std::filesystem::path disk_path = path;
    if( compressed ) {
        disk_path += ".zzip";
    }
    REQUIRE( std::filesystem::is_regular_file( disk_path ) );
    const auto read_disk = [&]() -> std::string {
        if( compressed ) {
            auto archive = zzip::load( disk_path );
            REQUIRE( archive );
            const auto bytes = archive->get_file( path.filename() );
            REQUIRE_FALSE( bytes.empty() );
            return std::string( reinterpret_cast<const char *>( bytes.data() ), bytes.size() );
        }
        std::ifstream saved( disk_path, std::ios::binary );
        REQUIRE( saved.good() );
        std::ostringstream text;
        text << saved.rdbuf();
        return text.str();
    };
    CHECK( read_disk().find( "RealtimeQuickSaveFirstName" ) != std::string::npos );

    // Simulate a completed publication with a journal that could not be
    // removed (e.g. a virus scanner still had the file open). Do not reload.
    const auto previous_stage = path.parent_path() / ".realtime-pending-4567";
    const auto journal = path.parent_path() / "multiplayer" / ".publishing";
    REQUIRE( std::filesystem::create_directory( previous_stage ) );
    std::ofstream( journal ) << "MP1 .realtime-pending-4567 1\nMASTER 1 0 0\n";
    REQUIRE( std::filesystem::is_regular_file( journal ) );
    you.name = "RealtimeQuickSaveSecondName";
    REQUIRE( g->get_moves_since_last_save() == 0 );
    REQUIRE( g->quicksave() );
    CHECK_FALSE( std::filesystem::exists( journal ) );
    CHECK_FALSE( std::filesystem::exists( previous_stage ) );
    CHECK( world_generator->last_character_name == you.get_save_id() );
    CHECK( realtime::can_quickload( path, compressed ) );
    CHECK( read_disk().find( "RealtimeQuickSaveSecondName" ) != std::string::npos );
    CHECK( world->world_saves.size() == initial_saves + 1 );

    // Save-and-quit calls save() directly. An unrecognised journal must
    // block publication, preserve the previous generation and allow retry.
    const auto last_good = read_disk();
    const auto quit_before = g->uquit;
    std::ofstream( journal ) << "incomplete";
    you.name = "RealtimeSaveQuitFixture";
    CHECK_FALSE( g->save() );
    CHECK( g->uquit == quit_before );
    CHECK( read_disk() == last_good );
    REQUIRE( std::filesystem::remove( journal ) );
    REQUIRE( g->save() );
    CHECK( read_disk().find( "RealtimeSaveQuitFixture" ) != std::string::npos );
    CHECK( realtime::can_quickload( path, compressed ) );

    restore_on_out_of_scope restore_world_queue( main_menu::queued_world_to_load );
    restore_on_out_of_scope restore_character_queue( main_menu::queued_save_id_to_load );
    restore_on_out_of_scope restore_quit( g->uquit );
    main_menu::queued_world_to_load.clear();
    main_menu::queued_save_id_to_load.clear();
    g->uquit = QUIT_NO;
    const int previous_moves = you.get_moves();
    on_out_of_scope restore_moves( [&you, previous_moves] {
        you.set_moves( previous_moves );
    } );
    you.set_moves( 37 );
    SECTION( "broken record leaves the current session alone" ) {
        std::ofstream( disk_path, std::ios::binary | std::ios::trunc ) << "{}";
        REQUIRE_FALSE( realtime::can_quickload( path, compressed ) );
        g->quickload();
        CHECK( g->uquit == QUIT_NO );
        CHECK( you.get_moves() == 37 );
        CHECK( main_menu::queued_world_to_load.empty() );
        CHECK( main_menu::queued_save_id_to_load.empty() );
    }
    SECTION( "reload uses the stable identifier after a rename" ) {
        g->quickload();
        CHECK( g->uquit == QUIT_NOSAVED );
        CHECK( main_menu::queued_world_to_load == world_name );
        CHECK( main_menu::queued_save_id_to_load == you.get_save_id() );
    }
}

TEST_CASE( "fp3d_character_save_restores_its_view_mode_after_renderer_restart",
           "[.fp3d_saved_view_gl]" )
{
    override_option follow_saved_view( "FP3D_VIEW", "auto" );
    override_option modern_controls( "FP3D_CONTROLS", "modern" );
    override_option modern_hud( "FP3D_UI_STYLE", "hud" );
    REQUIRE( SDL_InitSubSystem( SDL_INIT_VIDEO ) );
    on_out_of_scope quit_video( []() { SDL_QuitSubSystem( SDL_INIT_VIDEO ); } );
    SDL_Window_Ptr window( SDL_CreateWindow( "Hidden saved camera regression", 128, 128,
                           SDL_WINDOW_HIDDEN ) );
    REQUIRE( window );
    SDL_SetHintWithPriority( SDL_HINT_GPU_DRIVER, "direct3d12", SDL_HINT_OVERRIDE );
    SDL_Renderer_Ptr renderer( SDL_CreateRenderer( window.get(), "gpu" ) );
    REQUIRE( renderer );
    fp3d_compositor::attach( renderer.get(), window.get() );
    on_out_of_scope cleanup( []() { fp3d_compositor::release(); } );
    clear_avatar();
    avatar &you = get_avatar();
    const auto save = [&]() {
        std::ostringstream output;
        JsonOut json( output );
        you.serialize( json );
        return output.str();
    };
    const auto load = [&]( const std::string &saved ) {
        // Match game::load: deserialize into a fresh avatar, with no old ID.
        you = avatar();
        you.deserialize( json_loader::from_string( saved ).get_object() );
    };
    const auto stored_mode = []( const std::string &saved ) {
        const JsonObject data = json_loader::from_string( saved ).get_object();
        data.allow_omitted_members();
        return data.get_string( "fp3d_view_mode" );
    };
    std::string overhead_save;
    std::string first_person_save;
    std::string two_d_save;
    for( const std::string mode : { "overhead", "third_person", "first_person", "2d" } ) {
        CAPTURE( mode );
        fp3d_compositor::apply_modes( true, true );
        fp3d_compositor::set_camera_mode( mode == "overhead" ? fp3d_camera::view_mode::overhead :
                                         mode == "third_person" ? fp3d_camera::view_mode::third_person :
                                         fp3d_camera::view_mode::first_person );
        fp3d_compositor::apply_modes( mode != "2d", true );
        const auto saved = save();
        CHECK( stored_mode( saved ) == mode );
        if( mode == "overhead" ) { overhead_save = saved; }
        if( mode == "first_person" ) { first_person_save = saved; }
        if( mode == "2d" ) { two_d_save = saved; }
        fp3d_compositor::release();
        fp3d_compositor::attach( renderer.get(), window.get() );
        // Start in the opposite rendering mode, as when another character
        // changed the shared F5 preference before this character was loaded.
        fp3d_compositor::apply_modes( mode == "2d", true );
        load( saved );
        CHECK( fp3d_compositor::view_3d() == ( mode != "2d" ) );
        CHECK( fp3d_compositor::overhead() == ( mode == "overhead" ) );
        CHECK( fp3d_compositor::saved_view_mode() == mode );
        CHECK( stored_mode( save() ) == mode );
    }
    // Different character saves in one process keep their own modes.
    load( overhead_save );
    CHECK( fp3d_compositor::overhead() );
    load( two_d_save );
    CHECK_FALSE( fp3d_compositor::view_3d() );
    load( overhead_save );
    CHECK( fp3d_compositor::overhead() );
    load( first_person_save );
    CHECK( fp3d_compositor::view_3d() );
    CHECK_FALSE( fp3d_compositor::overhead() );
    // Saves predating this optional field load normally and cannot inherit
    // the previous character's overhead camera.
    auto legacy = first_person_save;
    const auto field = legacy.find( "fp3d_view_mode" );
    REQUIRE( field != std::string::npos );
    legacy.replace( field, std::string( "fp3d_view_mode" ).size(), "legacy_view_mode" );
    load( overhead_save );
    load( legacy );
    CHECK( fp3d_compositor::view_3d() );
    CHECK_FALSE( fp3d_compositor::overhead() );

    // Deliberately selecting 2D overrides a saved 3D renderer but retains its
    // preferred camera for F7. Control and HUD selections are independent.
    override_option start_2d( "FP3D_VIEW", "2d" );
    load( overhead_save );
    fp3d_compositor::apply_world_entry_preferences();
    CHECK_FALSE( fp3d_compositor::view_3d() );
    CHECK( fp3d_compositor::preferred_overhead() );
    CHECK( fp3d_compositor::controls() == fp3d_input::mode::modern_2d );
    CHECK( fp3d_compositor::uses_hud() );
}

TEST_CASE( "fp3d_retired_shader_selection_uses_native_gpu", "[.][iris_selection_upgrade]" )
{
    const char *fixture = std::getenv( "CATA_IRIS_TEST_RETIRED_SELECTION" );
    REQUIRE( fixture );
    const auto selected_file = std::filesystem::u8path( fp3d_shaderpacks::directory() ) / ".selected";
    const auto saved_bytes = [&]() {
        std::ifstream file( selected_file, std::ios::binary );
        REQUIRE( file );
        return std::string( std::istreambuf_iterator<char>( file ), std::istreambuf_iterator<char>() );
    };
    const auto saved = saved_bytes();
    REQUIRE( saved == std::string( fixture ) + "\r\n" );
    CHECK( fp3d_shaderpacks::selected() == "off" );
    CHECK_FALSE( fp3d_shaderpacks::selected_iris_pack().source );
    CHECK( fp3d_shaderpacks::poll_iris_compilation().stages.empty() );
    const auto packs = fp3d_shaderpacks::scan();
    REQUIRE_FALSE( packs.empty() );
    CHECK( packs.front().id == "off" );
    CHECK( std::none_of( packs.begin(), packs.end(), []( const auto &pack ) {
        return pack.id == "cinematic" || pack.id == "warm";
    } ) );
    CHECK_FALSE( fp3d_shaderpacks::choose( fixture ) );
    CHECK( saved_bytes() == saved );
}

TEST_CASE( "fp3d_open_structure_live_gpu_continuous_wheel",
           "[.fp3d_open_structure_live_gpu]" )
{
    const auto pack = fp3d_shaderpacks::selected();
    if( pack != "off" ) {
        const auto selection = fp3d_shaderpacks::selected_iris_pack();
        REQUIRE( selection.source );
        REQUIRE( selection.source->error.empty() );
    }
    CAPTURE( pack );
    REQUIRE( SDL_InitSubSystem( SDL_INIT_VIDEO ) );
    on_out_of_scope quit_video( []() { SDL_QuitSubSystem( SDL_INIT_VIDEO ); } );
    SDL_Window_Ptr window( SDL_CreateWindow( "SDL3 canopy zoom regression", 800, 600, 0 ) );
    REQUIRE( window );
    SDL_SetHintWithPriority( SDL_HINT_GPU_DRIVER, "direct3d12", SDL_HINT_OVERRIDE );
    SDL_Renderer_Ptr renderer( SDL_CreateRenderer( window.get(), "gpu" ) );
    REQUIRE( renderer );
    GeometryRenderer_Ptr geometry = std::make_unique<DefaultGeometryRenderer>();
    tileset_cache cache;
    restore_on_out_of_scope restore_tiles( tilecontext );
    tilecontext = std::make_shared<cata_tiles>( renderer, geometry, cache );
    tilecontext->load_tileset( "UltimateCataclysm", false, false, false );
    fp3d_compositor::attach( renderer.get(), window.get() );
    on_out_of_scope cleanup( []() { fp3d_compositor::release(); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    auto &you = get_avatar();
    auto &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto player = you.pos_bub( here );
    for( int y = -2; y <= 2; ++y ) {
        for( int x = -2; x <= 2; ++x ) {
            const auto p = player + tripoint_rel_ms( x, y, 0 );
            REQUIRE( here.ter_set( p, ter_str_id( x && y && std::abs( x ) == 2 &&
                                                std::abs( y ) == 2 ? "t_column" : "t_pavement" ) ) );
            REQUIRE( here.ter_set( p + tripoint_rel_ms::above, ter_str_id( "t_flat_roof" ) ) );
        }
    }
    fp3d_snapshot::prepare_view( you, here );
    fp3d_compositor::apply_modes( true, true );
    fp3d_compositor::restore_view_mode( "overhead" );
    fp3d_compositor::set_input_context( "DEFAULTMODE" );
    fp3d_compositor::set_viewport( 0, 0, 800, 600, 800, 600 );
    auto opaque_scene = fp3d_snapshot::capture_camera( you, here, fp3d_snapshot::render_above,
                        fp3d_snapshot::render_below, true );
    auto &vehicle = opaque_scene.vehicles.emplace_back();
    vehicle.origin = opaque_scene.origin + tripoint_rel_ms::above;
    for( const auto &id : { "controls", "windshield", "wheel" } ) {
        auto &part = vehicle.parts.emplace_back();
        part.id = id;
        part.native_position = vehicle.origin;
        if( part.id == "windshield" ) {
            part.kind = fp3d_vehicle::role::window;
        } else if( part.id == "wheel" ) {
            part.kind = fp3d_vehicle::role::wheel;
        }
    }
    fp3d_compositor::publish( opaque_scene );
    int selected = 0;
    for( auto &cell : opaque_scene.cells ) {
        selected += cell.open_structure_above;
        cell.open_structure_above = false;
    }
    REQUIRE( selected == 25 );
    const int moves = you.get_moves();
    const auto turn = calendar::turn;
    const auto draw = [&]() {
        fp3d_compositor::tick();
        fp3d_compositor::compose();
        fp3d_compositor::gpu_world_qa_after_present( SDL_RenderPresent( renderer.get() ) );
        REQUIRE( SDL_WaitForGPUIdle( SDL_GetGPURendererDevice( renderer.get() ) ) );
    };
    if( pack != "off" && std::getenv( "CATA_IRIS_COMPILER" ) ) {
        for( int attempt = 0; attempt < 500 && !fp3d_shaderpacks::iris_gpu_frame_active(); ++attempt ) {
            draw();
            if( fp3d_shaderpacks::loading_progress().phase == fp3d_shaderpacks::iris_load_phase::failed ) {
                break;
            }
            SDL_Delay( 50 );
        }
        INFO( fp3d_shaderpacks::loading_progress().error );
        REQUIRE( fp3d_shaderpacks::iris_gpu_frame_active() );
    }
    const auto center_pixels = [&]() {
        auto image = fp3d_compositor::copy_view();
        REQUIRE( image );
        REQUIRE( SDL_SetRenderTarget( renderer.get(), image.get() ) );
        const SDL_Rect crop{ 375, 275, 50, 50 };
        SDL_Surface_Ptr raw( SDL_RenderReadPixels( renderer.get(), &crop ) );
        REQUIRE( raw );
        SDL_Surface_Ptr rgba( SDL_ConvertSurface( raw.get(), SDL_PIXELFORMAT_RGBA32 ) );
        REQUIRE( rgba );
        REQUIRE( SDL_SetRenderTarget( renderer.get(), nullptr ) );
        std::vector<Uint32> pixels;
        for( int y = 0; y < rgba->h; ++y ) {
            const auto *row = reinterpret_cast<const Uint32 *>(
                                  static_cast<const Uint8 *>( rgba->pixels ) + y * rgba->pitch );
            pixels.insert( pixels.end(), row, row + rgba->w );
        }
        return pixels;
    };
    SDL_Event wheel{};
    wheel.type = SDL_EVENT_MOUSE_WHEEL;
    wheel.wheel.windowID = SDL_GetWindowID( window.get() );
    wheel.wheel.mouse_x = 410;
    wheel.wheel.mouse_y = 305;
    const auto zoom = [&]( float amount ) {
        wheel.wheel.y = amount;
        REQUIRE( fp3d_compositor::process_event( wheel ) );
    };
    zoom( -40.f );
    CHECK( fp3d_compositor::overhead_distance() == fp3d_camera::orbit_max_distance );
    for( int n = 0; n < 4; ++n ) {
        draw();
    }
    // Continuous zoom from far to near and back. The one snapshot published
    // above feeds every frame, including both opacity thresholds.
    double total_ms = 0;
    double worst_ms = 0;
    constexpr int frames = 40;
    for( const float step : { 1.f, -1.f } ) {
        for( int n = 0; n < frames; ++n ) {
            zoom( step );
            const auto begin = std::chrono::steady_clock::now();
            draw();
            const double elapsed = std::chrono::duration<double, std::milli>(
                                       std::chrono::steady_clock::now() - begin ).count();
            total_ms += elapsed;
            worst_ms = std::max( worst_ms, elapsed );
        }
        CHECK( fp3d_compositor::overhead_distance() == ( step > 0 ?
               fp3d_camera::orbit_min_distance : fp3d_camera::orbit_max_distance ) );
        REQUIRE( fp3d_compositor::copy_view() );
    }
    zoom( 40.f );
    for( int n = 0; n < 4; ++n ) {
        draw();
    }
    const auto faded = center_pixels();
    fp3d_compositor::publish( std::move( opaque_scene ) );
    for( int n = 0; n < 4; ++n ) {
        draw();
    }
    const auto opaque = center_pixels();
    CHECK( fp3d_compositor::overhead_distance() == fp3d_camera::orbit_min_distance );
    REQUIRE( faded.size() == opaque.size() );
    const auto differing = std::inner_product( faded.begin(), faded.end(), opaque.begin(), 0,
                           std::plus<>(), std::not_equal_to<>() );
    CHECK( differing > 250 );
    if( const char *path = std::getenv( "CDDA_FP3D_OPEN_STRUCTURE_TIMING" ) ) {
        std::ofstream timing( path, std::ios::app );
        timing << "pack=" << pack << ", frames=" << frames * 2
               << ", mean_draw_wait_ms=" << total_ms / ( frames * 2 )
               << ", max_draw_wait_ms=" << worst_ms << ", changed_pixels=" << differing << '\n';
    }
    // Exercise first-person submission and native 2D drawing in the same fixture.
    fp3d_compositor::restore_view_mode( "first_person" );
    CHECK( fp3d_compositor::view_3d() );
    CHECK_FALSE( fp3d_compositor::overhead() );
    fp3d_compositor::publish_camera( you, here, false );
    for( int n = 0; n < 4; ++n ) {
        draw();
    }
    REQUIRE( fp3d_compositor::copy_view() );
    fp3d_compositor::restore_view_mode( "2d" );
    CHECK_FALSE( fp3d_compositor::view_3d() );
    restore_on_out_of_scope restore_posx( POSX );
    restore_on_out_of_scope restore_posy( POSY );
    POSX = 12;
    POSY = 9;
    SDL_Texture_Ptr canvas( SDL_CreateTexture( renderer.get(), SDL_PIXELFORMAT_RGBA8888,
                            SDL_TEXTUREACCESS_TARGET, 800, 600 ) );
    REQUIRE( canvas );
    REQUIRE( SDL_SetRenderTarget( renderer.get(), canvas.get() ) );
    std::multimap<point, formatted_text> strings;
    color_block_overlay_container blocks;
    tilecontext->draw( point::zero, player, 800, 600, strings, blocks );
    SDL_Surface_Ptr pixels( SDL_RenderReadPixels( renderer.get(), nullptr ) );
    REQUIRE( pixels );
    REQUIRE( SDL_SetRenderTarget( renderer.get(), nullptr ) );
    CHECK( you.get_moves() == moves );
    CHECK( calendar::turn == turn );
}

TEST_CASE( "fp3d_context_dropdown_preserves_world_brightness", "[.fp3d_context_brightness]" )
{
    const bool three_d = GENERATE( false, true );
    CAPTURE( three_d );
    REQUIRE( SDL_InitSubSystem( SDL_INIT_VIDEO ) );
    on_out_of_scope quit_video( []() { SDL_QuitSubSystem( SDL_INIT_VIDEO ); } );
    SDL_Window_Ptr window( SDL_CreateWindow( "Context brightness regression", 800, 600,
                           SDL_WINDOW_HIDDEN ) );
    REQUIRE( window );
    SDL_SetHintWithPriority( SDL_HINT_GPU_DRIVER, "direct3d12", SDL_HINT_OVERRIDE );
    SDL_Renderer_Ptr renderer( SDL_CreateRenderer( window.get(), "gpu" ) );
    REQUIRE( renderer );
    GeometryRenderer_Ptr geometry = std::make_unique<DefaultGeometryRenderer>();
    cataimgui::client ui( renderer, window, geometry );
    tileset_cache cache;
    restore_on_out_of_scope restore_tiles( tilecontext );
    tilecontext = std::make_shared<cata_tiles>( renderer, geometry, cache );
    tilecontext->load_tileset( "UltimateCataclysm", false, false, false );
    fp3d_compositor::attach( renderer.get(), window.get() );
    on_out_of_scope cleanup( []() { fp3d_compositor::release(); } );
    fp3d_compositor::apply_modes( three_d, true );
    if( three_d ) { fp3d_compositor::restore_view_mode( "overhead" ); }
    fp3d_compositor::set_input_context( "DEFAULTMODE" );
    fp3d_compositor::set_viewport( 0, 0, 800, 600, 800, 600 );

    SDL_Texture_Ptr base( SDL_CreateTexture( renderer.get(), SDL_PIXELFORMAT_ARGB8888,
                          SDL_TEXTUREACCESS_TARGET, 800, 600 ) );
    REQUIRE( base );
    REQUIRE( SDL_SetRenderTarget( renderer.get(), base.get() ) );
    REQUIRE( SDL_SetRenderDrawColor( renderer.get(), 22, 29, 31, 255 ) );
    REQUIRE( SDL_RenderClear( renderer.get() ) );
    REQUIRE( SDL_SetRenderTarget( renderer.get(), nullptr ) );
    if( three_d ) {
        clear_avatar();
        clear_map();
        set_time_to_day();
        avatar &you = get_avatar();
        map &here = get_map();
        you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
        fp3d_snapshot::prepare_view( you, here );
        fp3d_compositor::publish_camera( you, here, true );
    }
    const auto compose = [&]() {
        REQUIRE( SDL_RenderTexture( renderer.get(), base.get(), nullptr, nullptr ) );
        fp3d_compositor::compose();
        ui.present_overlay();
    };
    for( int i = 0; i < 5; ++i ) {
        compose();
        fp3d_compositor::gpu_world_qa_after_present( SDL_RenderPresent( renderer.get() ) );
        REQUIRE( SDL_WaitForGPUIdle( SDL_GetGPURendererDevice( renderer.get() ) ) );
    }
    const auto pixel_at = [&]( int x, int y ) {
        const SDL_Rect sample{ x, y, 1, 1 };
        Uint32 pixel = 0;
        REQUIRE( ReadRenderPixels( renderer.get(), &sample, SDL_PIXELFORMAT_RGBA8888,
                                   &pixel, sizeof( pixel ) ) == 0 );
        return pixel;
    };
    compose();
    const Uint32 before = pixel_at( 400, 340 );
    const Uint32 under_popup = pixel_at( 170, 137 );
    if( three_d ) { REQUIRE( before != 0x161d1fff ); }
    fp3d_compositor::set_input_context( "MODERN_2D_CONTEXT" );
    CHECK( fp3d_compositor::context_dropdown_open() );
    CHECK_FALSE( fp3d_compositor::captures_game_input() );
    auto popup = fp3d_quick_menu::create_dropdown( {
        { "Test", "Context action", ACTION_EXAMINE, nullptr }
    }, point( 100, 100 ) );
    for( int frame = 0; frame < 3; ++frame ) {
        REQUIRE( SDL_SetRenderTarget( renderer.get(), base.get() ) );
        ui.new_frame();
        popup->draw();
        ui.end_frame();
        REQUIRE( SDL_SetRenderTarget( renderer.get(), nullptr ) );
        compose();
        CHECK( pixel_at( 400, 340 ) == before );
    }
    CHECK( pixel_at( 170, 137 ) != under_popup );
    popup.reset();
    fp3d_compositor::set_input_context( "DEFAULTMODE" );
    compose();
    CHECK( pixel_at( 400, 340 ) == before );
    CHECK( pixel_at( 170, 137 ) == under_popup );
}

// Explicit opt-in: briefly opens a dedicated SDL3 window, without a player save.
TEST_CASE( "fp3d_right_drag_live_gpu_switches_rooms_without_a_native_redraw",
           "[.fp3d_cutaway_live_gpu]" )
{
    const bool modern = GENERATE( false, true );
    CAPTURE( modern );
    REQUIRE( SDL_InitSubSystem( SDL_INIT_VIDEO ) );
    on_out_of_scope quit_video( []() { SDL_QuitSubSystem( SDL_INIT_VIDEO ); } );
    SDL_Window_Ptr window( SDL_CreateWindow( "SDL3 room cutaway regression (temporary)", 800, 600, 0 ) );
    REQUIRE( window );
    SDL_SetHintWithPriority( SDL_HINT_GPU_DRIVER, "direct3d12", SDL_HINT_OVERRIDE );
    SDL_Renderer_Ptr renderer( SDL_CreateRenderer( window.get(), "gpu" ) );
    REQUIRE( renderer );
    GeometryRenderer_Ptr geometry = std::make_unique<DefaultGeometryRenderer>();
    tileset_cache cache;
    restore_on_out_of_scope restore_tiles( tilecontext );
    tilecontext = std::make_shared<cata_tiles>( renderer, geometry, cache );
    tilecontext->load_tileset( "UltimateCataclysm", false, false, false );
    fp3d_compositor::attach( renderer.get(), window.get() );
    on_out_of_scope cleanup( []() { fp3d_compositor::release(); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    auto &you = get_avatar();
    auto &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto player = you.pos_bub( here );
    for( int dy = -5; dy <= -1; ++dy ) {
        for( int dx = -4; dx <= 4; ++dx ) {
            const auto p = player + tripoint_rel_ms( dx, dy, 0 );
            const bool wall = dx == -4 || dx == 4 || dx == 0 || dy == -5 || dy == -1;
            here.ter_set( p, ter_str_id( wall ? "t_wall" : "t_floor" ) );
            here.ter_set( p + tripoint_rel_ms::above, ter_str_id( "t_flat_roof" ) );
        }
    }
    here.furn_set( player + tripoint_rel_ms( -2, -3, 0 ), furn_str_id( "f_bookcase" ) );
    here.furn_set( player + tripoint_rel_ms( 2, -3, 0 ), furn_str_id( "f_table" ) );
    fp3d_snapshot::prepare_view( you, here );
    fp3d_compositor::apply_modes( true, modern );
    fp3d_compositor::restore_view_mode( "overhead" );
    fp3d_compositor::set_input_context( "DEFAULTMODE" );
    fp3d_compositor::set_viewport( 0, 0, 800, 600, 800, 600 );
    // Publish exactly once: all later frames must use camera-only updates.
    fp3d_compositor::publish_camera( you, here, true );
    REQUIRE( SDL_RaiseWindow( window.get() ) );
    // Windows delivers activation asynchronously, especially after another
    // temporary GPU test window has just closed. Still require real focus.
    for( int attempt = 0; attempt < 40 && SDL_GetKeyboardFocus() != window.get(); ++attempt ) {
        SDL_Delay( 50 );
        SDL_PumpEvents();
    }
    REQUIRE( SDL_GetKeyboardFocus() == window.get() );
    const int moves = you.get_moves();
    const auto turn = calendar::turn;
    const auto frame = [&]( const char *name ) {
        for( int n = 0; n < 4; ++n ) {
            fp3d_compositor::tick();
            fp3d_compositor::compose();
            fp3d_compositor::gpu_world_qa_after_present( SDL_RenderPresent( renderer.get() ) );
            REQUIRE( SDL_WaitForGPUIdle( SDL_GetGPURendererDevice( renderer.get() ) ) );
            SDL_Delay( 20 );
        }
        auto image = fp3d_compositor::copy_view();
        REQUIRE( image );
        REQUIRE( SDL_SetRenderTarget( renderer.get(), image.get() ) );
        SDL_Surface_Ptr raw( SDL_RenderReadPixels( renderer.get(), nullptr ) );
        REQUIRE( raw );
        SDL_Surface_Ptr pixels( SDL_ConvertSurface( raw.get(), SDL_PIXELFORMAT_RGBA32 ) );
        REQUIRE( pixels );
        REQUIRE( SDL_SetRenderTarget( renderer.get(), nullptr ) );
        if( const char *directory = std::getenv( "CDDA_FP3D_CUTAWAY_IMAGES" ) ) {
            const auto path = std::filesystem::u8path( directory ) / name;
            REQUIRE( SDL_SaveBMP( pixels.get(), path.string().c_str() ) );
        }
        std::vector<Uint32> result;
        for( int y = 0; y < pixels->h; ++y ) {
            const auto *row = reinterpret_cast<const Uint32 *>(
                                  static_cast<const Uint8 *>( pixels->pixels ) + y * pixels->pitch );
            result.insert( result.end(), row, row + pixels->w );
        }
        return result;
    };
    const auto normal = frame( "normal.bmp" );
    const auto view = fp3d_camera::orbit_pose( { fp3d_compositor::overhead_azimuth(),
                      fp3d_camera::orbit_elevation_degrees, fp3d_compositor::overhead_distance() }, 0, 0 );
    const auto cursor = [&]( int x ) {
        const auto projected = fp3d_camera::project( view, 800.f / 600.f, x, 0, -3 );
        REQUIRE( projected );
        return point( std::lround( ( ( *projected )[0] + 1 ) * 400 ),
                      std::lround( ( 1 - ( *projected )[1] ) * 300 ) );
    };
    SDL_Event button{};
    button.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    button.button.windowID = SDL_GetWindowID( window.get() );
    button.button.button = SDL_BUTTON_RIGHT;
    button.button.x = 400;
    button.button.y = 300;
    REQUIRE( fp3d_compositor::process_event( button ) );
    const auto drag = [&]( int x ) {
        const auto mouse = cursor( x );
        SDL_Event event{};
        event.type = SDL_EVENT_MOUSE_MOTION;
        event.motion.windowID = button.button.windowID;
        event.motion.state = SDL_BUTTON_RMASK;
        event.motion.x = mouse.x;
        event.motion.y = mouse.y;
        REQUIRE( fp3d_compositor::process_event( event ) );
        SDL_Delay( 200 );
        fp3d_compositor::tick();
        REQUIRE( fp3d_compositor::right_camera_dragging() );
    };
    drag( -2 );
    const auto a = frame( "room-a.bmp" );
    drag( 2 );
    const auto b = frame( "room-b.bmp" );
    button.type = SDL_EVENT_MOUSE_BUTTON_UP;
    const auto end = cursor( 2 );
    button.button.x = end.x;
    button.button.y = end.y;
    REQUIRE( fp3d_compositor::process_event( button ) );
    CHECK_FALSE( fp3d_compositor::right_camera_dragging() );
    // Neutralise ordinary hover outlines before comparing the restored roof.
    const auto leave = [&]() {
        SDL_Event motion{};
        motion.type = SDL_EVENT_MOUSE_MOTION;
        motion.motion.windowID = button.button.windowID;
        motion.motion.x = -1;
        motion.motion.y = -1;
        fp3d_compositor::process_event( motion );
    };
    leave();
    const auto released = frame( "released.bmp" );
    const auto different = [&]( const std::vector<Uint32> &left, const std::vector<Uint32> &right ) {
        REQUIRE( left.size() == right.size() );
        REQUIRE( left.size() == 800 * 600 );
        size_t count = 0;
        // Building crop; exclude the animated sky. copy_view is vertically flipped.
        for( int y = 250; y < 400; ++y ) {
            for( int x = 300; x < 500; ++x ) { count += left[y * 800 + x] != right[y * 800 + x]; }
        }
        return count;
    };
    CHECK( different( normal, a ) > 100 );
    CHECK( different( normal, b ) > 100 );
    CHECK( different( a, b ) > 100 );
    CHECK( different( normal, released ) < 10 );
    // Menu and focus changes restore the same geometry without another publication.
    button.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    REQUIRE( fp3d_compositor::process_event( button ) );
    drag( -2 );
    fp3d_compositor::set_input_context( "TEST_MODAL" );
    CHECK_FALSE( fp3d_compositor::right_camera_dragging() );
    fp3d_compositor::set_input_context( "DEFAULTMODE" );
    leave();
    CHECK( different( normal, frame( "menu-restored.bmp" ) ) < 10 );
    REQUIRE( fp3d_compositor::process_event( button ) );
    drag( -2 );
    SDL_Event focus{};
    focus.type = SDL_EVENT_WINDOW_FOCUS_LOST;
    focus.window.windowID = button.button.windowID;
    fp3d_compositor::process_event( focus );
    CHECK_FALSE( fp3d_compositor::right_camera_dragging() );
    leave();
    CHECK( different( normal, frame( "focus-restored.bmp" ) ) < 10 );
    // Exercise native publications and actual GPU submissions while walking.
    // The original cutaway regression covered only a stationary camera.
    SDL_Event hover{};
    hover.type = SDL_EVENT_MOUSE_MOTION;
    hover.motion.windowID = button.button.windowID;
    hover.motion.x = 430;
    hover.motion.y = 340;
    fp3d_compositor::process_event( hover );
    double moving_capture_ms = 0;
    double moving_draw_ms = 0;
    double worst_step_ms = 0;
    constexpr int moving_steps = 16;
    for( int step = 0; step < moving_steps; ++step ) {
        you.setpos( here, player + tripoint_rel_ms( step % 8, 1, 0 ) );
        const auto begin = std::chrono::steady_clock::now();
        fp3d_snapshot::prepare_view( you, here );
        fp3d_compositor::publish_camera( you, here, true );
        const auto captured = std::chrono::steady_clock::now();
        fp3d_compositor::tick();
        fp3d_compositor::compose();
        fp3d_compositor::gpu_world_qa_after_present( SDL_RenderPresent( renderer.get() ) );
        REQUIRE( SDL_WaitForGPUIdle( SDL_GetGPURendererDevice( renderer.get() ) ) );
        const auto end_step = std::chrono::steady_clock::now();
        moving_capture_ms += std::chrono::duration<double, std::milli>( captured - begin ).count();
        moving_draw_ms += std::chrono::duration<double, std::milli>( end_step - captured ).count();
        worst_step_ms = std::max( worst_step_ms,
                                std::chrono::duration<double, std::milli>( end_step - begin ).count() );
        REQUIRE( fp3d_compositor::copy_view() );
    }
    if( const char *path = std::getenv( "CDDA_FP3D_MOVEMENT_GPU_TIMING" ) ) {
        std::ofstream out( path, std::ios::app );
        out << "modern=" << modern << ", steps=" << moving_steps
            << ", mean_prepare_publish_ms=" << moving_capture_ms / moving_steps
            << ", mean_draw_wait_ms=" << moving_draw_ms / moving_steps
            << ", worst_total_ms=" << worst_step_ms << '\n';
    }
    CHECK( you.get_moves() == moves );
    CHECK( calendar::turn == turn );
    // E follows the current cursor in both control profiles, including after
    // moving it between two objects without another native publication.
    you.setpos( here, player );
    here.ter_set( player, ter_str_id( "t_stairs_up" ) );
    here.ter_set( player + tripoint_rel_ms::east, ter_str_id( "t_door_c" ) );
    here.ter_set( player + tripoint_rel_ms::west, ter_str_id( "t_door_c" ) );
    here.furn_set( player + tripoint_rel_ms::south, furn_str_id( "f_table" ) );
    fp3d_snapshot::prepare_view( you, here );
    fp3d_compositor::publish_camera( you, here, true );
    SDL_Delay( 250 );
    frame( "e-targets.bmp" );
    const auto interact_at = [&]( int dx, int dy, float height, action_id expected ) {
        const auto projected = fp3d_camera::project( view, 800.f / 600.f, dx, height, dy );
        REQUIRE( projected );
        hover.motion.x = std::lround( ( ( *projected )[0] + 1 ) * 400 );
        hover.motion.y = std::lround( ( 1 - ( *projected )[1] ) * 300 );
        fp3d_compositor::process_event( hover );
        const auto target = fp3d_compositor::interaction_target();
        REQUIRE( target );
        CHECK( target->position == here.get_abs( player + tripoint_rel_ms( dx, dy, 0 ) ) );
        REQUIRE( fp3d_compositor::interaction_available() );
        SDL_Event key{};
        key.type = SDL_EVENT_KEY_DOWN;
        key.key.windowID = button.button.windowID;
        key.key.key = SDLK_E;
        key.key.scancode = SDL_SCANCODE_E;
        REQUIRE( fp3d_compositor::process_event( key ) );
        CHECK( fp3d_input::world_gestures().poll( SDL_GetTicks() ).empty() );
        key.key.repeat = true;
        REQUIRE( fp3d_compositor::process_event( key ) );
        key.key.repeat = false;
        SDL_Event text{};
        text.type = SDL_EVENT_TEXT_INPUT;
        text.text.windowID = button.button.windowID;
        text.text.text = "e";
        REQUIRE( fp3d_compositor::process_event( text ) );
        key.type = SDL_EVENT_KEY_UP;
        REQUIRE( fp3d_compositor::process_event( key ) );
        const auto command = fp3d_input::world_gestures().poll( SDL_GetTicks() );
        REQUIRE( command == "FP3D_INTERACT" );
        const auto intent = fp3d_interaction::resolve( command, target, you, here );
        REQUIRE( intent );
        CHECK( intent->action == expected );
        REQUIRE( intent->position );
        CHECK( *intent->position == player + tripoint_rel_ms( dx, dy, 0 ) );
        CHECK( fp3d_input::world_gestures().poll( SDL_GetTicks() ).empty() );
    };
    interact_at( 1, 0, 1.2f, ACTION_OPEN );
    interact_at( -1, 0, 1.2f, ACTION_OPEN );
    interact_at( 0, 1, .7f, ACTION_EXAMINE_AND_PICKUP );
    REQUIRE( fp3d_interaction::begin_direction_selection( ACTION_GRAB ) );
    const auto confirm = fp3d_interaction::resolve( "FP3D_INTERACT",
                         fp3d_compositor::interaction_target(), you, here );
    REQUIRE( confirm );
    CHECK( confirm->action == ACTION_GRAB );
    CHECK( confirm->position == player + tripoint_rel_ms::south );
    SDL_Event held_key{};
    held_key.type = SDL_EVENT_KEY_DOWN;
    held_key.key.windowID = button.button.windowID;
    held_key.key.key = SDLK_E;
    held_key.key.scancode = SDL_SCANCODE_E;
    REQUIRE( fp3d_compositor::process_event( held_key ) );
    CHECK( fp3d_input::world_gestures().poll( SDL_GetTicks() + 1001 ) == "FP3D_INTERACT_LONG" );
    held_key.type = SDL_EVENT_KEY_UP;
    REQUIRE( fp3d_compositor::process_event( held_key ) );
    CHECK( fp3d_input::world_gestures().poll( SDL_GetTicks() + 1001 ).empty() );
    leave();
    CHECK_FALSE( fp3d_interaction::resolve( "FP3D_INTERACT",
                 fp3d_compositor::interaction_target(), you, here ) );
    // An invalid mouse target must not fall back to the stairs at our feet.
    CHECK( you.get_moves() == moves );
    CHECK( calendar::turn == turn );
}

// Export an actual native world save before the test runner removes its scratch world.
// The caller supplies a fresh QA destination; never overwrite an existing directory.
TEST_CASE( "fp3d_export_pending_activity_for_official_readback", "[.fp3d_save_compat_export]" )
{
    const char *export_dir = std::getenv( "CDDA_FP3D_COMPAT_EXPORT_DIR" );
    REQUIRE( export_dir );
    const auto destination = std::filesystem::u8path( export_dir );
    REQUIRE_FALSE( std::filesystem::exists( destination ) );
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    you.abort_automove();
    you.cancel_activity();
    you.omt_path.clear();
    you.wear_item( item( itype_id( "backpack" ) ), false );
    REQUIRE_FALSE( you.top_items_loc().empty() );
    auto bag = you.top_items_loc().front();
    REQUIRE( bag->typeId() == itype_id( "backpack" ) );
    auto pockets = bag->get_all_contained_pockets();
    REQUIRE( pockets.size() >= 2 );
    const auto tile = you.pos_bub( here ) + tripoint_rel_ms::north;
    here.add_item_or_charges( tile, item( itype_id( "bottle_plastic" ) ) );
    here.build_map_cache( 0 );
    here.update_visibility_cache( 0 );
    auto objects = here.i_at( tile );
    REQUIRE( objects.size() == 1 );
    item_location bottle( map_cursor( tile ), &*objects.begin() );
    REQUIRE( pockets[1]->can_contain( *bottle ).success() );
    fp3d_inventory::operation transfer;
    transfer.kind = fp3d_inventory::operation_kind::insert;
    transfer.destination = bag;
    transfer.destination_pocket = 1;
    transfer.items.emplace_back( bottle, 1 );
    REQUIRE( fp3d_inventory::execute( transfer, you, here ) );
    REQUIRE( you.has_activity( activity_id( "ACT_INSERT_ITEM" ) ) );
    CHECK( you.activity.values == std::vector<int> { 1 } );
    CHECK( you.activity.str_values.front() == "fp3d_target_pocket" );
    const auto note_position = you.pos_abs_omt();
    const std::string note = "!:Y;新版 3D 存档兼容核验";
    std::string error;
    REQUIRE( fp3d_map::write_note( note_position, note, error ) );
    CHECK( overmap_buffer.note( note_position ) == note );
    you.set_moves( 0 );
    REQUIRE( g->save() );
    CHECK( you.has_activity( activity_id( "ACT_INSERT_ITEM" ) ) );
    REQUIRE( world_generator->active_world );
    const auto source = world_generator->active_world->folder_path().get_unrelative_path();
    std::filesystem::copy( source, destination, std::filesystem::copy_options::recursive );
    REQUIRE( std::filesystem::exists( destination / "mods.json" ) );
    REQUIRE( std::filesystem::exists( destination / "worldoptions.json" ) );
    std::ofstream report( destination.parent_path() / "fixture.json" );
    REQUIRE( report.good() );
    JsonOut json( report );
    json.start_object();
    json.member( "world", world_generator->active_world->world_name );
    json.member( "activity", you.activity.id().str() );
    json.member( "preferred_pocket", 1 );
    json.member( "note", note );
    json.member( "note_x", note_position.x() );
    json.member( "note_y", note_position.y() );
    json.member( "turn", to_turn<int>( calendar::turn ) );
    json.member( "ground_items", objects.size() );
    json.end_object();
}

TEST_CASE( "pointer_melee_live_sdl3_sprite_hover_is_white_or_red_in_both_views",
           "[.pointer_melee_live_gpu]" )
{
    const bool overhead = GENERATE( false, true );
    const bool modern = GENERATE( false, true );
    CAPTURE( overhead, modern );
    REQUIRE( SDL_InitSubSystem( SDL_INIT_VIDEO ) );
    on_out_of_scope quit_video( []() { SDL_QuitSubSystem( SDL_INIT_VIDEO ); } );
    SDL_Window_Ptr window( SDL_CreateWindow( "SDL3 pointer melee regression", 800, 600, 0 ) );
    REQUIRE( window );
    SDL_SetHintWithPriority( SDL_HINT_GPU_DRIVER, "direct3d12", SDL_HINT_OVERRIDE );
    SDL_Renderer_Ptr renderer( SDL_CreateRenderer( window.get(), "gpu" ) );
    REQUIRE( renderer );
    GeometryRenderer_Ptr geometry = std::make_unique<DefaultGeometryRenderer>();
    tileset_cache cache;
    restore_on_out_of_scope restore_tiles( tilecontext );
    restore_on_out_of_scope restore_posx( POSX );
    restore_on_out_of_scope restore_posy( POSY );
    POSX = 12;
    POSY = 9;
    tilecontext = std::make_shared<cata_tiles>( renderer, geometry, cache );
    tilecontext->load_tileset( "UltimateCataclysm", false, false, false );
    fp3d_compositor::attach( renderer.get(), window.get() );
    on_out_of_scope cleanup( []() { fp3d_compositor::release(); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    auto &you = get_avatar();
    auto &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto center = you.pos_bub( here );
    monster &zed = spawn_test_monster( "mon_zombie", center + tripoint_rel_ms( 0, -2, 0 ) );
    fp3d_snapshot::prepare_view( you, here );
    fp3d_compositor::apply_modes( overhead, modern );
    if( overhead && !fp3d_compositor::overhead() ) { fp3d_compositor::toggle_camera(); }
    fp3d_compositor::set_input_context( "DEFAULTMODE" );
    fp3d_compositor::set_viewport( 0, 0, 800, 600, 800, 600 );
    if( overhead ) { fp3d_compositor::publish_camera( you, here, true ); }
    REQUIRE( SDL_RaiseWindow( window.get() ) );
    for( int n = 0; n < 600 && SDL_GetKeyboardFocus() != window.get(); ++n ) {
        SDL_Delay( 50 );
        SDL_PumpEvents();
    }
    REQUIRE( SDL_GetKeyboardFocus() == window.get() );
    SDL_Texture_Ptr canvas( SDL_CreateTexture( renderer.get(), SDL_PIXELFORMAT_RGBA8888,
                                            SDL_TEXTUREACCESS_TARGET, 800, 600 ) );
    REQUIRE( canvas );
    const auto mouse_at = [&]( point p ) {
        SDL_WarpMouseInWindow( window.get(), p.x, p.y );
        SDL_PumpEvents();
        SDL_Event motion{};
        motion.type = SDL_EVENT_MOUSE_MOTION;
        motion.motion.windowID = SDL_GetWindowID( window.get() );
        motion.motion.x = p.x;
        motion.motion.y = p.y;
        fp3d_compositor::process_event( motion );
    };
    int render_number = 0;
    const auto render = [&]() {
        SDL_Surface_Ptr raw;
        if( overhead ) {
            for( int n = 0; n < 3; ++n ) {
                fp3d_compositor::tick();
                fp3d_compositor::compose();
                fp3d_compositor::gpu_world_qa_after_present( SDL_RenderPresent( renderer.get() ) );
                REQUIRE( SDL_WaitForGPUIdle( SDL_GetGPURendererDevice( renderer.get() ) ) );
            }
            auto image = fp3d_compositor::copy_view();
            REQUIRE( image );
            REQUIRE( SDL_SetRenderTarget( renderer.get(), image.get() ) );
            raw.reset( SDL_RenderReadPixels( renderer.get(), nullptr ) );
        } else {
            REQUIRE( SDL_SetRenderTarget( renderer.get(), canvas.get() ) );
            std::multimap<point, formatted_text> strings;
            color_block_overlay_container blocks;
            tilecontext->draw( point::zero, center, 800, 600, strings, blocks );
            raw.reset( SDL_RenderReadPixels( renderer.get(), nullptr ) );
        }
        REQUIRE( raw );
        SDL_Surface_Ptr pixels( SDL_ConvertSurface( raw.get(), SDL_PIXELFORMAT_RGBA32 ) );
        REQUIRE( pixels );
        if( const char *directory = std::getenv( "CDDA_POINTER_MELEE_IMAGES" ) ) {
            const auto file = std::filesystem::u8path( directory ) /
                              ( std::to_string( overhead ) + "-" + std::to_string( modern ) + "-" +
                                std::to_string( render_number++ ) + ".bmp" );
            REQUIRE( SDL_SaveBMP( pixels.get(), file.string().c_str() ) );
        }
        REQUIRE( SDL_SetRenderTarget( renderer.get(), nullptr ) );
        int red = 0;
        for( int y = 0; y < pixels->h; ++y ) {
            const Uint8 *row = static_cast<const Uint8 *>( pixels->pixels ) + y * pixels->pitch;
            for( int x = 0; x < pixels->w; ++x ) {
                red += row[x * 4] > 230 && row[x * 4 + 1] < 80 && row[x * 4 + 2] < 80;
            }
        }
        return red;
    };
    mouse_at( point( -1, -1 ) );
    render();
    std::optional<point> hit;
    if( overhead ) {
        const auto scene = fp3d_snapshot::capture( you, here );
        const auto image = std::find_if( scene.sprites.begin(), scene.sprites.end(), [&]( const auto &sprite ) {
            return sprite.kind == fp3d_snapshot::sprite_kind::monster && sprite.position == zed.pos_abs();
        } );
        REQUIRE( image != scene.sprites.end() );
        const auto *alpha = fp3d_materials::sprite_alpha( *image, SDL_GetTicks() );
        REQUIRE( alpha );
        fp3d_camera::orbit orbit;
        orbit.azimuth = fp3d_compositor::overhead_azimuth();
        orbit.distance = fp3d_compositor::overhead_distance();
        const auto view = fp3d_camera::orbit_pose( orbit, 0, 0 );
        const fp3d_camera::frustum camera( view.yaw, view.pitch, 800.f / 600.f );
        const float h = image->height * image->display_scale;
        for( int y = 0; y < alpha->height && !hit; ++y ) {
            for( int x = 0; x < alpha->width && !hit; ++x ) {
                if( !alpha->opaque( x, y ) ) { continue; }
                const auto world = fp3d_geometry::billboard_position( { 0.f, image->elevation, -2.f },
                                   { camera.right_x(), 0.f, camera.right_z() },
                                   { camera.up_x(), camera.up_y(), camera.up_z() },
                                   ( ( x + .5f ) / alpha->width - .5f ) * h,
                                   ( 1.f - ( y + .5f ) / alpha->height ) * ( h - .04f ) );
                const auto projected = fp3d_camera::project( view, 800.f / 600.f, world[0], world[1], world[2] );
                if( !projected ) { continue; }
                const point p( std::lround( ( ( *projected )[0] + 1 ) * 400 ),
                               std::lround( ( 1 - ( *projected )[1] ) * 300 ) );
                mouse_at( p );
                if( fp3d_compositor::pointer_monster( true ) == zed.pos_abs() ) { hit = p; }
            }
        }
    } else {
        for( int y = 0; y < 600 && !hit; y += 2 ) {
            for( int x = 0; x < 800 && !hit; x += 2 ) {
                if( tilecontext->monster_at_pixel( point( x, y ) ) == zed.pos_abs() ) { hit = point( x, y ); }
            }
        }
    }
    REQUIRE( hit );
    mouse_at( *hit );
    CHECK_FALSE( fp3d_interaction::can_quick_melee( you, here, zed.pos_bub( here ) ) );
    const int white_red_pixels = render();
    item polearm( itype_id( "pike" ) );
    you.wield( polearm );
    REQUIRE( fp3d_interaction::can_quick_melee( you, here, zed.pos_bub( here ) ) );
    const auto rng = rng_get_engine();
    const int moves = you.get_moves();
    const int red_pixels = render();
    CHECK( red_pixels > white_red_pixels + 4 );
    CHECK( you.get_moves() == moves );
    CHECK( rng_get_engine() == rng );
    // Neither view sends a left press into the first-person held-attack queue.
    SDL_Event button{};
    button.button.windowID = SDL_GetWindowID( window.get() );
    button.button.button = SDL_BUTTON_LEFT;
    button.button.x = hit->x;
    button.button.y = hit->y;
    button.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    CHECK_FALSE( fp3d_compositor::process_event( button ) );
    button.type = SDL_EVENT_MOUSE_BUTTON_UP;
    CHECK_FALSE( fp3d_compositor::process_event( button ) );
    CHECK( fp3d_input::world_gestures().poll( SDL_GetTicks() + 1000 ).empty() );
    fp3d_compositor::set_input_context( "TEST_MODAL" );
    CHECK_FALSE( tilecontext->monster_at_pixel( *hit ) );
    CHECK_FALSE( fp3d_compositor::pointer_monster( true ) );
    if( !overhead ) { CHECK( render() < red_pixels ); }
    fp3d_compositor::set_input_context( "DEFAULTMODE" );
    mouse_at( point( -1, -1 ) );
    CHECK( render() < red_pixels );
    CHECK_FALSE( tilecontext->monster_at_pixel( point( -1, -1 ) ) );
    CHECK_FALSE( fp3d_compositor::pointer_monster( true ) );
}
#endif
