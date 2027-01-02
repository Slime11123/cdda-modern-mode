#include "weapon_guard.h"
#include "weapon_mode.h"
#include "cursesdef.h" // IWYU pragma: associated
#include "sdltiles.h" // IWYU pragma: associated

#include "cuboid_rectangle.h"
#include "creature_tracker.h"
#include "point.h"

#if defined(TILES)

#include "fp3d_ui_language.h"
#include "fp3d_spell_mode.h"
#include "fp3d_abilities.h"
#include "itype.h"
#include "realtime_spell_choice.h"
#include "scoped_rng.h"
#include "fp3d_modern_ui.h"
#include "magic.h"
#include "player_activity.h"
#include "world_panel_style.h"
#if defined(ENABLE_FP3D)
#include "fp3d_aim_reticle_sdl.h"
#include "fp3d_realtime_range.h"
#include "fp3d_hit_marker.h"
#include "fp3d_body_figure.h"
#include "fp3d_status_icons.h"
#include "fp3d_realtime_2d_pose.h"
#include "fp3d_ultica_walk.h"
#include "fp3d_main_menu_buttons.h"
#include "fp3d_menu_prewarm.h"
#include "fp3d_compositor.h"
#include "fp3d_text_input.h"
#include "fp3d_hud_layout.h"
#include "fp3d_hud_transparency.h"
#include "fp3d_placement.h"
#include "fp3d_peer_scene.h"
#include "fp3d_multiplayer.h"
#include "fp3d_eos_directory_ui.h"
#include "fp3d_room_chat.h"
#include "fp3d_peer_view.h"
#include "fp3d_attack_bar.h"
#include "fp3d_peer_inventory.h"
#include "sdl_utils.h"
#include "mapdata.h"
#include "map_scale_constants.h"
#include "fp3d_admission.h"
#include "fp3d_walk_redraw.h"
#include "fp3d_performance.h"
#include "fp3d_regression.h"
#include "fp3d_shaderpacks.h"
#include "fp3d_input.h"
#include "fp3d_interaction.h"
#include "modern_2d_camera.h"
#include "fp3d_materials.h"
#include "fp3d_player_hit.h"
#include "mod_tileset.h"
#include "fp3d_snapshot.h"
#include "fp3d_entry.h"
#include "fp3d_vrm_catalog.h"
void draw_native_menu_combat_effects();
#endif

#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stack>
#include <stdexcept>
#include <type_traits>
#include <string_view>
#include <unordered_map>
#include <vector>
#if defined(_MSC_VER) && defined(USE_VCPKG)
#   include <SDL3_image/SDL_image.h>
#else
#ifdef _WIN32
#endif
#endif

#include "avatar.h"
#include "loading_ui.h"
#include "cached_options.h"
#include "cata_assert.h"
#include "cata_scope_helpers.h"
#include "cata_tiles.h"
#include "cata_utility.h"
#include "catacharset.h"
#include "color.h"
#include "color_loader.h"
#include "cursesport.h"
#include "debug.h"
#include "filesystem.h"
#include "flag.h"
#include "font_loader.h"
#include "game.h"
#include "game_constants.h"
#include "game_ui.h"
#include "hash_utils.h"
#include "input.h"
#include "input_context.h"
#include "json.h"
#include "line.h"
#include "map.h"
#include "map_extras.h"
#include "mapbuffer.h"
#include "mission.h"
#include "npc.h"
#include "npc_speech.h"
#include "sounds.h"
#include "options.h"
#include "output.h"
#include "overmap.h"
#include "overmap_ui.h"
#include "overmapbuffer.h"
#include "path_info.h"
#include "sdl_geometry.h"
#include "sdl_wrappers.h"
#include "sdl_font.h"
#include "sdl_gamepad.h"
#include "sdlsound.h"
#include "string_formatter.h"
#include "uistate.h"
#include "ui_manager.h"
#include "wcwidth.h"
#include "cata_imgui.h"

std::unique_ptr<cataimgui::client> imclient;

#if defined(ENABLE_FP3D)
static modern_2d_camera edge_camera;
static right_camera_drag realtime_map_drag;

static bool realtime_map_input()
{
    return !fp3d_compositor::view_3d() && fp3d_compositor::world_pointer_input() &&
           get_creature_tracker().continuous_projection();
}
static point modern_2d_pan()
{
    point pan = g && g->get_zoom() > 4 && ( fp3d_compositor::modern_2d_input() || realtime_map_input() ||
                                          fp3d_compositor::modern_2d_overlay_open() ) ?
                edge_camera.pixels() : point::zero;
    if( g && use_tiles && tilecontext &&
        !fp3d_compositor::view_3d() && get_creature_tracker().continuous_projection() ) {
        const avatar &you = get_avatar();
        const auto offset = fp3d_realtime_2d_pose::offset( you );
        const double x = offset[0] - 0.5;
        const double y = offset[1] - 0.5;
        const int width = tilecontext->get_tile_width();
        if( tilecontext->is_isometric() ) {
            pan += point( std::lround( ( x + y ) * width / 2.0 ),
                          std::lround( ( y - x ) * width / 4.0 ) );
        } else {
            pan += point( std::lround( x * width ),
                          std::lround( y * tilecontext->get_tile_height() ) );
        }
    }
    return pan;
}
#endif

#if defined(__linux__)
#   include <cstdlib> // getenv()/setenv()
#endif

#if defined(_WIN32)
#   if 1 // HACK: Hack to prevent reordering of #include "platform_win.h" by IWYU
#       include "platform_win.h"
#   endif
#   include <shlwapi.h>
#endif

#if defined(__ANDROID__)
#include <jni.h>

#include "action.h"
#include "inventory.h"
#include "map.h"
#include "vehicle.h"
#include "vpart_position.h"
#include "worldfactory.h"
#endif

#if defined(EMSCRIPTEN)
#include <emscripten.h>
#endif

#define dbg(x) DebugLog((x),D_SDL) << __FILE__ << ":" << __LINE__ << ": "

static const oter_type_str_id oter_type_forest_trail( "forest_trail" );

static const trait_id trait_DEBUG_CLAIRVOYANCE( "DEBUG_CLAIRVOYANCE" );
static const trait_id trait_DEBUG_NIGHTVISION( "DEBUG_NIGHTVISION" );

//***********************************
//Globals                           *
//***********************************

static tileset_cache ts_cache;
std::shared_ptr<cata_tiles> tilecontext;
// Active while a character-creation preview panel is visible.
static const Character *creation_preview_character = nullptr;
static catacurses::window creation_preview_window;
static std::vector<std::pair<std::string, std::string>> creation_preview_gear;

void set_character_creation_preview( const Character *ch, const catacurses::window &preview,
                                     const std::vector<std::pair<std::string, std::string>> &gear )
{
    creation_preview_character = ch;
    creation_preview_window = preview;
    creation_preview_gear = gear;
}

void clear_character_creation_preview()
{
    creation_preview_character = nullptr;
    creation_preview_window = catacurses::window();
    creation_preview_gear.clear();
}

std::shared_ptr<cata_tiles> closetilecontext;
std::shared_ptr<cata_tiles> fartilecontext;
std::unique_ptr<cata_tiles> overmap_tilecontext;
static uint32_t lastupdate = 0;
static uint32_t interval = 25;
static bool needupdate = false;
static bool need_invalidate_framebuffers = false;
palette_array windowsPalette;

static Font_Ptr font;
static Font_Ptr gui_font;
static Font_Ptr map_font;
static Font_Ptr overmap_font;
#if defined(ENABLE_FP3D)
static void draw_fp3d_hud( const fp3d_multiplayer::peer_view *peer = nullptr,
                           fp3d_hud_layout::preview *preview = nullptr,
                           const fp3d_hud_layout::layout *draft = nullptr );
static point draw_string( Font &font, const SDL_Renderer_Ptr &renderer,
                          const GeometryRenderer_Ptr &geometry, const std::string &str,
                          point p, unsigned char color, const SDL_Color *ink = nullptr );
static void draw_realtime_panel_warnings();
static void draw_iris_load_progress();
#endif

static SDL_Window_Ptr window;
static SDL_Renderer_Ptr renderer;
#if defined(ENABLE_FP3D)
static Uint64 last_display_start_ns = 0;
static Uint64 last_display_complete_ns = 0;
static std::optional<bool> requested_vsync;
static bool actual_vsync = false;
static fp3d_performance::frame_deadline world_frame_clock;
static Uint64 refresh_query_ns = 0;
static Uint64 display_refresh_millihz = 60'000;

static Uint64 active_refresh_millihz( Uint64 now )
{
    if( !refresh_query_ns || now - refresh_query_ns >= 1'000'000'000 ) {
        refresh_query_ns = now;
        const SDL_DisplayID display = SDL_GetDisplayForWindow( window.get() );
        const SDL_DisplayMode *mode = display ? SDL_GetCurrentDisplayMode( display ) : nullptr;
        display_refresh_millihz = mode && std::isfinite( mode->refresh_rate ) &&
                                   mode->refresh_rate >= 20.f && mode->refresh_rate <= 1000.f ?
                                   static_cast<Uint64>( std::lround( mode->refresh_rate * 1'000.f ) ) :
                                   60'000;
    }
    return display_refresh_millihz;
}

static void refresh_renderer_vsync()
{
    const bool enabled = get_option<bool>( "FP3D_VSYNC" );
    if( requested_vsync == enabled ) {
        return;
    }
    requested_vsync = enabled;
    world_frame_clock = {};
    actual_vsync = false;
    const char *driver = renderer ? SDL_GetRendererName( renderer.get() ) : nullptr;
    if( !driver || SDL_strcmp( driver, "software" ) == 0 ) {
        return;
    }
    if( !SDL_SetRenderVSync( renderer.get(), enabled ? 1 : SDL_RENDERER_VSYNC_DISABLED ) ) {
        SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "Could not set VSync: %s", SDL_GetError() );
    }
    int interval = 0;
    actual_vsync = SDL_GetRenderVSync( renderer.get(), &interval ) && interval != 0;
}
#endif
static SDL_PixelFormat format = SDL_PIXELFORMAT_UNKNOWN;
static SDL_Texture_Ptr display_buffer;
#if defined(ENABLE_FP3D)
static bool main_menu_demo_active = false;
static std::optional<float> realtime_pointer_reticle;
static std::weak_ptr<void> title_button_window;
static std::vector<fp3d_menu::title_button> title_buttons;
static int title_sidebar_cells = 0;
static SDL_Rect title_link_cells{};
static SDL_FRect title_link_bounds{};
// The renderer targets the display buffer again when input is polled. Keep
// the window-to-logical scale from the frame that the user actually saw.
static struct {
    SDL_FRect bounds{};
    SDL_FPoint scale{};
    point origin;
    std::optional<point> position;
    std::optional<SDL_FPoint> grab;
} directory_panel;
static int directory_page = 0;
static int directory_page_count = 1;
static Uint64 directory_advance_at = 0;
static bool title_link_input = false;
static bool title_link_pressed = false;

void fp3d_menu::set_title_link( int x, int y, int width )
{
    title_link_cells = { x, y, width, 1 };
}

void fp3d_menu::set_title_link_input( bool enabled )
{
    title_link_input = enabled;
}

void fp3d_menu::set_title_buttons( const catacurses::window &w,
                                   std::vector<title_button> buttons, int sidebar_cells )
{
    title_button_window = w.weak_ptr();
    title_buttons = std::move( buttons );
    title_sidebar_cells = sidebar_cells;
}
static bool menu_atlas_preloading = false;
static bool menu_atlas_needs_game_reload = false;
#include "fp3d_menu_native_capture.inc"
bool main_menu_tileset_preload_in_progress()
{
    return menu_atlas_preloading;
}
bool is_main_menu_demo_active()
{
    return main_menu_demo_active;
}
void set_realtime_pointer_reticle( std::optional<float> steadiness )
{
    realtime_pointer_reticle = steadiness;
}
bool is_native_menu_demo_worker()
{
    return menu_demo_worker_mode;
}
void set_main_menu_demo_active( bool active )
{
    // This flag tracks the title session, including its nested dialogs. The
    // option controls whether the session actually has a running producer.
    main_menu_demo_active = active;
    if( active ) {
        start_native_menu_demo();
    } else {
        stop_native_menu_demo();
        title_link_pressed = false;
        title_link_bounds = {};
    }
    menu_demo_terrain_updated = false;
    if( display_buffer ) {
        SDL_SetTextureBlendMode( display_buffer.get(), active ?
                                 SDL_BLENDMODE_BLEND : SDL_BLENDMODE_NONE );
    }
}
#endif
static GeometryRenderer_Ptr geometry;
#if defined(__ANDROID__)
static SDL_Texture_Ptr touch_joystick;
#endif
static int WindowWidth;        //Width of the actual window, not the curses window
static int WindowHeight;       //Height of the actual window, not the curses window
// input from various input sources. Each input source sets the type and
// the actual input value (key pressed, mouse button clicked, ...)
// This value is finally returned by input_manager::get_input_event.
input_event last_input;

static int inputdelay;         //How long getch will wait for a character to be typed
int fontwidth;          //the width of the font, background is always this size
int fontheight;         //the height of the font, background is always this size
static int TERMINAL_WIDTH;
static int TERMINAL_HEIGHT;
static bool fullscreen;
static int scaling_factor;

using cata_cursesport::cursecell;

//***********************************
//Non-curses, Window functions      *
//***********************************

static void ClearScreen()
{
    SetRenderDrawColor( renderer, 0, 0, 0, 255 );
    RenderClear( renderer );
}

static void InitSDL()
{
    int init_flags = SDL_INIT_VIDEO;
#if defined(SDL_SOUND)
    init_flags |= SDL_INIT_AUDIO;
#endif

#if defined(SDL_HINT_WINDOWS_DISABLE_THREAD_NAMING)
    // Requires SDL 2.0.5. Disables thread naming so that gdb works correctly
    // with the game.
    SDL_SetHint( SDL_HINT_WINDOWS_DISABLE_THREAD_NAMING, "1" );
#endif

#if defined(_WIN32) && defined(SDL_HINT_IME_SHOW_UI)
    // Requires SDL 2.0.20. Shows the native IME UI instead of using SDL's
    // broken implementation on Windows which does not show.
    SDL_SetHint( SDL_HINT_IME_SHOW_UI, "1" );
#endif

#if defined(SDL_HINT_IME_SUPPORT_EXTENDED_TEXT)
    // Requires SDL 2.0.22. Support long IME composition text.
    SDL_SetHint( SDL_HINT_IME_SUPPORT_EXTENDED_TEXT, "1" );
#endif

#if defined(SDL_HINT_WINDOWS_DPI_AWARENESS)
    SDL_SetHint( SDL_HINT_WINDOWS_DPI_AWARENESS, "permonitorv2" );
#endif

#if defined(SDL_HINT_APP_NAME)
    // Requires SDL 2.0.18. String used multiple ways, one of them is the game
    // identifying itself when asking to inhibit screensaver via dbus under
    // Linux.
    SDL_SetHint( SDL_HINT_APP_NAME, _( "Cataclysm: Dark Days Ahead" ) );
#endif

#if defined(__linux__)
    // https://bugzilla.libsdl.org/show_bug.cgi?id=3472#c5
    if( SDL_VERSION == SDL_VERSIONNUM( 2, 0, 5 ) ) {
        const char *xmod = getenv( "XMODIFIERS" );
        if( xmod && strstr( xmod, "@im=ibus" ) != nullptr ) {
            setenv( "XMODIFIERS", "@im=none", 1 );
        }
    }
#endif

    throwErrorIf( !SDL_Init( init_flags ), "SDL_Init failed" );
    throwErrorIf( !TTF_Init(), "TTF_Init failed" );

    if( atexit( SDL_Quit ) ) {
        debugmsg( "atexit failed to register SDL_Quit" );
    }
}

static bool SetupRenderTarget()
{
    SetRenderDrawBlendMode( renderer, SDL_BLENDMODE_NONE );
    display_buffer.reset( SDL_CreateTexture( renderer.get(), SDL_PIXELFORMAT_ARGB8888,
                          SDL_TEXTUREACCESS_TARGET, WindowWidth / scaling_factor, WindowHeight / scaling_factor ) );
    if( printErrorIf( !display_buffer, "Failed to create window buffer" ) ) {
        return false;
    }
#if defined(ENABLE_FP3D)
    // Resizing/recreating the render target must preserve title compositing.
    SDL_SetTextureBlendMode( display_buffer.get(), main_menu_demo_active ?
                             SDL_BLENDMODE_BLEND : SDL_BLENDMODE_NONE );
#endif
    if( printErrorIf( !SDL_SetRenderTarget( renderer.get(), display_buffer.get() ),
                      "SDL_SetRenderTarget failed" ) ) {
        return false;
    }
    ClearScreen();

    return true;
}

static void set_default_texture_filter( SDL_Renderer *renderer )
{
    const auto mode = get_option<std::string>( "SCALING_MODE" );
    SDL_SetDefaultTextureScaleMode( renderer, mode == "linear" ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_NEAREST );
}

static SDL_DisplayID display_for_index( int index )
{
    int count = 0;
    SDL_DisplayID *displays = SDL_GetDisplays( &count );
    const SDL_DisplayID display = displays && index >= 0 && index < count ?
                                  displays[index] : SDL_GetPrimaryDisplay();
    SDL_free( displays );
    return display;
}

static SDL_Window *create_window_on_display( const char *title, SDL_DisplayID display, int width,
        int height, SDL_WindowFlags flags )
{
    const SDL_PropertiesID window_properties = SDL_CreateProperties();
    SDL_SetStringProperty( window_properties, SDL_PROP_WINDOW_CREATE_TITLE_STRING, title );
    SDL_SetNumberProperty( window_properties, SDL_PROP_WINDOW_CREATE_FLAGS_NUMBER, flags );
    SDL_SetNumberProperty( window_properties, SDL_PROP_WINDOW_CREATE_X_NUMBER,
                           SDL_WINDOWPOS_CENTERED_DISPLAY( display ) );
    SDL_SetNumberProperty( window_properties, SDL_PROP_WINDOW_CREATE_Y_NUMBER,
                           SDL_WINDOWPOS_CENTERED_DISPLAY( display ) );
    SDL_SetNumberProperty( window_properties, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, width );
    SDL_SetNumberProperty( window_properties, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, height );
    SDL_Window *result = SDL_CreateWindowWithProperties( window_properties );
    SDL_DestroyProperties( window_properties );
    return result;
}

//Registers, creates, and shows the Window!!
static void WinCreate()
{
    // Common flags used for fulscreen and for windowed
    SDL_WindowFlags window_flags = 0;
#if defined(_WIN32) && defined(ENABLE_FP3D)
    const bool demo_window = std::getenv( "CDDA_NATIVE_MENU_DEMO" ) != nullptr;
    if( const char *hidden = std::getenv( "CDDA_FP3D_QA_HIDDEN_TITLE" );
        demo_window || ( hidden && std::strcmp( hidden, "1" ) == 0 ) ) {
        window_flags |= SDL_WINDOW_HIDDEN;
    }
#else
    constexpr bool demo_window = false;
#endif
    WindowWidth = TERMINAL_WIDTH * fontwidth * scaling_factor;
    WindowHeight = TERMINAL_HEIGHT * fontheight * scaling_factor;
    window_flags |= SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;

#if !defined(__ANDROID__) && !defined(EMSCRIPTEN)
    const auto fullscreen_mode = get_option<std::string>( "FULLSCREEN" );
    if( demo_window ) {
        fullscreen = false;
    } else if( fullscreen_mode == "fullscreen" ) {
        fullscreen = true;
        // It still minimizes, but the screen size is not set to 0 to cause
        // division by zero
        SDL_SetHint( SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS, "0" );
    } else if( fullscreen_mode == "windowedbl" ) {
        fullscreen = true;
        // So you can switch to desktop without the game window obscuring it.
        SDL_SetHint( SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS, "1" );
    } else if( fullscreen_mode == "maximized" ) {
        window_flags |= SDL_WINDOW_MAXIMIZED;
    }
#endif
#if defined(EMSCRIPTEN)
    // Without this, the game only displays in the top-left 1/4 of the window.
    window_flags &= ~SDL_WINDOW_HIGH_PIXEL_DENSITY;
#endif
#if defined(__ANDROID__)
    // Without this, the game only displays in the top-left 1/4 of the window.
    window_flags = SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_MAXIMIZED;
#endif

    const auto display = display_for_index( std::stoi( get_option<std::string>( "DISPLAY" ) ) );

#if defined(__ANDROID__)
    // Fix Back button crash on Android 9
#if defined(SDL_HINT_ANDROID_TRAP_BACK_BUTTON )
    const bool trap_back_button = get_option<bool>( "ANDROID_TRAP_BACK_BUTTON" );
    SDL_SetHint( SDL_HINT_ANDROID_TRAP_BACK_BUTTON, trap_back_button ? "1" : "0" );
#endif

    // Prevent mouse|touch input confusion
#if defined(SDL_HINT_ANDROID_SEPARATE_MOUSE_AND_TOUCH)
    SDL_SetHint( SDL_HINT_ANDROID_SEPARATE_MOUSE_AND_TOUCH, "1" );
#else
    SDL_SetHint( SDL_HINT_MOUSE_TOUCH_EVENTS, "0" );
    SDL_SetHint( SDL_HINT_TOUCH_MOUSE_EVENTS, "0" );
#endif
#endif

    ::window.reset( create_window_on_display( "", display, WindowWidth, WindowHeight, window_flags ) );
    throwErrorIf( !::window, "SDL_CreateWindow failed" );

#if !defined(__ANDROID__) && !defined(EMSCRIPTEN)
    if( fullscreen ) {
        if( fullscreen_mode == "fullscreen" ) {
            SDL_DisplayMode mode{};
            if( SDL_GetClosestFullscreenDisplayMode( display, WindowWidth, WindowHeight,
                    0.f, true, &mode ) ) {
                printErrorIf( !SDL_SetWindowFullscreenMode( ::window.get(), &mode ),
                              "Unable to use the requested fullscreen display mode" );
            }
        }
        fullscreen = SDL_SetWindowFullscreen( ::window.get(), true );
        printErrorIf( !fullscreen, "Unable to enter fullscreen" );
        SDL_SyncWindow( ::window.get() );
        if( fullscreen ) {
            window_flags |= SDL_WINDOW_FULLSCREEN;
        }
    }
    // On Android SDL seems janky in windowed mode so we're fullscreen all the time.
    // Fullscreen mode is now modified so it obeys terminal width/height, rather than
    // overwriting it with this calculation.
    if( window_flags & SDL_WINDOW_FULLSCREEN
        || window_flags & SDL_WINDOW_MAXIMIZED ) {
        SDL_GetWindowSize( ::window.get(), &WindowWidth, &WindowHeight );
        // Ignore previous values, use the whole window, but nothing more.
        TERMINAL_WIDTH = WindowWidth / fontwidth / scaling_factor;
        TERMINAL_HEIGHT = WindowHeight / fontheight / scaling_factor;
    }
#endif
    format = SDL_GetWindowPixelFormat( ::window.get() );
    throwErrorIf( format == SDL_PIXELFORMAT_UNKNOWN, "SDL_GetWindowPixelFormat failed" );
    std::string renderer_name;
#if defined(_WIN32)
    // Only the dummy driver lacks a native window for GPU acceleration.
    const bool use_gpu_renderer = SDL_strcmp( SDL_GetCurrentVideoDriver(), "dummy" ) != 0;
    bool software_renderer = !use_gpu_renderer;
    if( use_gpu_renderer ) {
        renderer_name = "gpu";
        SDL_SetHintWithPriority( SDL_HINT_GPU_DRIVER, "direct3d12", SDL_HINT_OVERRIDE );
    }
#elif !defined(__ANDROID__)
    constexpr bool use_gpu_renderer = false;
    renderer_name = get_option<std::string>( "RENDERER" );
    bool software_renderer = renderer_name.empty() || renderer_name == "software" ||
                             renderer_name.compare( 0, 6, "opengl" ) == 0;
#else
    constexpr bool use_gpu_renderer = false;
    renderer_name = "gpu";
    bool software_renderer = get_option<bool>( "SOFTWARE_RENDERING" );
#endif

#if defined(SDL_HINT_RENDER_BATCHING)
    SDL_SetHint( SDL_HINT_RENDER_BATCHING, get_option<bool>( "RENDER_BATCHING" ) ? "1" : "0" );
#endif
    if( !software_renderer ) {
        dbg( D_INFO ) << "Attempting to initialize accelerated SDL renderer.";

        renderer.reset( SDL_CreateRenderer( ::window.get(),
                                           renderer_name.c_str() ) );
        if( use_gpu_renderer && !demo_window ) {
            throwErrorIf( !renderer || !SDL_GetGPURendererDevice( renderer.get() ),
                          "SDL3 GPU renderer initialization failed" );
        }
        if( renderer ) {
#if defined(ENABLE_FP3D)
            requested_vsync.reset();
            last_display_start_ns = 0;
            last_display_complete_ns = 0;
            refresh_query_ns = 0;
            world_frame_clock = {};
            refresh_renderer_vsync();
#else
            SDL_SetRenderVSync( renderer.get(), 1 );
#endif
            set_default_texture_filter( renderer.get() );
        }
        if( printErrorIf( !renderer,
                          "Failed to initialize accelerated renderer, falling back to software rendering" ) ) {
            software_renderer = true;
        } else if( !SetupRenderTarget() ) {
            throwErrorIf( use_gpu_renderer && !demo_window, "SDL3 GPU display target initialization failed" );
            dbg( D_ERROR ) <<
                           "Failed to initialize display buffer under accelerated rendering, falling back to software rendering.";
            software_renderer = true;
            display_buffer.reset();
            renderer.reset();
        }
    }

    if( software_renderer ) {
        if( get_option<bool>( "FRAMEBUFFER_ACCEL" ) ) {
            SDL_SetHint( SDL_HINT_FRAMEBUFFER_ACCELERATION, "1" );
        }
        renderer.reset( SDL_CreateRenderer( ::window.get(), "software" ) );
        throwErrorIf( !renderer, "Failed to initialize software renderer" );
        set_default_texture_filter( renderer.get() );
        throwErrorIf( !SetupRenderTarget(),
                      "Failed to initialize display buffer under software rendering, unable to continue." );
    }

    SDL_SetWindowMinimumSize( ::window.get(), fontwidth * EVEN_MINIMUM_TERM_WIDTH * scaling_factor,
                              fontheight * EVEN_MINIMUM_TERM_HEIGHT * scaling_factor );

#if defined(__ANDROID__)
    // TODO: Not too sure why this works to make fullscreen on Android behave. :/
    if( window_flags & SDL_WINDOW_FULLSCREEN
        || window_flags & SDL_WINDOW_MAXIMIZED ) {
        SDL_GetWindowSize( ::window.get(), &WindowWidth, &WindowHeight );
    }

    // Load virtual joystick texture
    touch_joystick = CreateTextureFromSurface( renderer, load_image( "android/joystick.png" ) );
#endif

    ClearScreen();

    // Errors here are ignored, worst case: the option does not work as expected,
    // but that won't crash
    if( get_option<std::string>( "HIDE_CURSOR" ) != "show" && SDL_CursorVisible() ) {
        SDL_HideCursor();
    } else {
        SDL_ShowCursor();
    }

#if defined(_WIN32) && defined(ENABLE_FP3D)
    if( fp3d_menu::prewarm_requested && use_gpu_renderer ) {
        fp3d_menu::timeline_mark( "renderer_ready" );
        start_native_menu_demo();
    }
    // The sandbox never receives player input or plays audio.
    if( !std::getenv( "CDDA_NATIVE_MENU_DEMO" ) )
#endif
    {
        if( get_option<bool>( "ENABLE_JOYSTICK" ) ) {
            gamepad::init();
        }
        init_sound();
    }

    DebugLog( D_INFO, DC_ALL ) << "USE_COLOR_MODULATED_TEXTURES is set to " <<
                               get_option<bool>( "USE_COLOR_MODULATED_TEXTURES" );
    //initialize the alternate rectangle texture for replacing RenderFillRectPixels
    if( get_option<bool>( "USE_COLOR_MODULATED_TEXTURES" ) && !software_renderer ) {
        geometry = std::make_unique<ColorModulatedGeometryRenderer>( renderer );
    } else {
        geometry = std::make_unique<DefaultGeometryRenderer>();
    }

    imclient = std::make_unique<cataimgui::client>( renderer, window, geometry );
#if defined(ENABLE_FP3D)
    fp3d_vrm::game_catalog().ensure_directory();
    fp3d_compositor::attach( renderer.get(), window.get() );
#endif
}

static void WinDestroy()
{
#if defined(ENABLE_FP3D)
    fp3d_compositor::release();
#endif
#if defined(__ANDROID__)
    touch_joystick.reset();
#endif
    imclient.reset();
    shutdown_sound();
    tilecontext.reset();
    gamepad::quit();
    geometry.reset();
    format = SDL_PIXELFORMAT_UNKNOWN;
    display_buffer.reset();
    renderer.reset();
    ::window.reset();
}

/// Converts a color from colorscheme to SDL_Color.
static const SDL_Color &color_as_sdl( const unsigned char color )
{
    return windowsPalette[color];
}

#if defined(__ANDROID__)
void draw_terminal_size_preview();
void draw_quick_shortcuts();
void draw_virtual_joystick();

static bool quick_shortcuts_enabled = true;

// For previewing the terminal size with a transparent rectangle overlay when user is adjusting it in the settings
static int preview_terminal_width = -1;
static int preview_terminal_height = -1;
static uint32_t preview_terminal_change_time = 0;

extern "C" {

    static bool visible_display_frame_dirty = false;
    static bool has_visible_display_frame = false;
    static SDL_Rect visible_display_frame;

    JNIEXPORT void JNICALL Java_org_libsdl_app_SDLActivity_onNativeVisibleDisplayFrameChanged(
        JNIEnv *env, jclass jcls, jint left, jint top, jint right, jint bottom )
    {
        ( void )env; // unused
        ( void )jcls; // unused
        has_visible_display_frame = true;
        visible_display_frame_dirty = true;
        visible_display_frame.x = left;
        visible_display_frame.y = top;
        visible_display_frame.w = right - left;
        visible_display_frame.h = bottom - top;
    }

} // "C"

SDL_Rect get_android_render_rect( float DisplayBufferWidth, float DisplayBufferHeight )
{
    // If the display buffer aspect ratio is wider than the display,
    // draw it at the top of the screen so it doesn't get covered up
    // by the virtual keyboard. Otherwise just center it.
    SDL_Rect dstrect;
    float DisplayBufferAspect = DisplayBufferWidth / static_cast<float>( DisplayBufferHeight );
    float WindowHeightLessShortcuts = static_cast<float>( WindowHeight );
    if( !get_option<bool>( "ANDROID_SHORTCUT_OVERLAP" ) && quick_shortcuts_enabled ) {
        WindowHeightLessShortcuts -= get_option<int>( "ANDROID_SHORTCUT_HEIGHT" );
    }
    float WindowAspect = WindowWidth / static_cast<float>( WindowHeightLessShortcuts );
    if( WindowAspect < DisplayBufferAspect ) {
        dstrect.x = 0;
        dstrect.y = 0;
        dstrect.w = WindowWidth;
        dstrect.h = WindowWidth / DisplayBufferAspect;
    } else {
        dstrect.x = 0.5f * ( WindowWidth - ( WindowHeightLessShortcuts * DisplayBufferAspect ) );
        dstrect.y = 0;
        dstrect.w = WindowHeightLessShortcuts * DisplayBufferAspect;
        dstrect.h = WindowHeightLessShortcuts;
    }

    // Make sure the destination rectangle fits within the visible area
    if( get_option<bool>( "ANDROID_KEYBOARD_SCREEN_SCALE" ) && has_visible_display_frame ) {
        int vdf_right = visible_display_frame.x + visible_display_frame.w;
        int vdf_bottom = visible_display_frame.y + visible_display_frame.h;
        if( vdf_right < dstrect.x + dstrect.w ) {
            dstrect.w = vdf_right - dstrect.x;
        }
        if( vdf_bottom < dstrect.y + dstrect.h ) {
            dstrect.h = vdf_bottom - dstrect.y;
        }
    }
    return dstrect;
}

#endif

#if defined(ENABLE_FP3D)
SDL_Texture_Ptr copy_2d_display_buffer()
{
    if( !renderer || !display_buffer ) { return {}; }
    int width = 0;
    int height = 0;
    if( QueryTexturePixels( display_buffer.get(), nullptr, nullptr, &width, &height ) != 0 ) { return {}; }
    SDL_Texture_Ptr image( SDL_CreateTexture( renderer.get(), SDL_PIXELFORMAT_ARGB8888,
                           SDL_TEXTUREACCESS_TARGET, width, height ) );
    if( !image ) { return {}; }
    auto *previous_target = SDL_GetRenderTarget( renderer.get() );
    SDL_Rect viewport;
    SDL_Rect clip;
    const bool viewport_set = SDL_RenderViewportSet( renderer.get() );
    SDL_GetRenderViewport( renderer.get(), &viewport );
    SDL_GetRenderClipRect( renderer.get(), &clip );
    const bool clipped = SDL_RenderClipEnabled( renderer.get() );
    float sx = 1;
    float sy = 1;
    SDL_GetRenderScale( renderer.get(), &sx, &sy );
    on_out_of_scope restore( [&]() {
        SDL_SetRenderTarget( renderer.get(), previous_target );
        SDL_SetRenderScale( renderer.get(), sx, sy );
        SDL_SetRenderViewport( renderer.get(), viewport_set ? &viewport : nullptr );
        SDL_SetRenderClipRect( renderer.get(), clipped ? &clip : nullptr );
    } );
    if( !SDL_SetRenderTarget( renderer.get(), image.get() ) ) { return {}; }
    SDL_SetRenderScale( renderer.get(), 1, 1 );
    SDL_SetRenderViewport( renderer.get(), nullptr );
    SDL_SetRenderClipRect( renderer.get(), nullptr );
    if( RenderTexturePixels( renderer.get(), display_buffer.get(), nullptr, nullptr ) != 0 ) { return {}; }
    return image;
}

static void draw_realtime_range_label( const SDL_Rect &clip, float x, float y, int radius )
{
    if( radius > 0 && font ) {
        const std::string label = string_format(
                                      fp3d_ui::text( "Range: %d tiles", "\u5c04\u7a0b\uff1a%d \u683c" ),
                                      radius );
        const int w = utf8_width( label ) * font->width;
        if( w + 8 < clip.w && font->height + 8 < clip.h ) {
            const point label_pos( std::clamp( static_cast<int>( x ) + 16, clip.x + 4,
                                               clip.x + clip.w - w - 4 ),
                                   std::clamp( static_cast<int>( y ) + 18, clip.y + 4,
                                               clip.y + clip.h - font->height - 4 ) );
            geometry->rect( renderer, label_pos - point( 3, 2 ), w + 6,
                            font->height + 4, SDL_Color{ 28, 30, 32, 255 } );
            draw_string( *font, renderer, geometry, label, label_pos,
                         cata_cursesport::colorpairs[c_yellow.to_color_pair_index()].FG );
        }
    }
}

// Capture only gestures that began on the roster. In particular, dragging the
// room window across the roster must still deliver its release to ImGui.
static bool directory_input( const SDL_Event &ev )
{
    auto &panel = directory_panel;
    if( !fp3d_eos::directory_panel_scope::active() || ev.type == SDL_EVENT_WINDOW_FOCUS_LOST ) {
        panel.grab.reset();
        return false;
    }
    if( ev.type == SDL_EVENT_MOUSE_WHEEL && ev.wheel.y != 0 && directory_page_count > 1 ) {
        const SDL_FPoint cursor{ ev.wheel.mouse_x, ev.wheel.mouse_y };
        if( SDL_PointInRectFloat( &cursor, &panel.bounds ) ) {
            const bool up = ( ev.wheel.y > 0 ) != ( ev.wheel.direction == SDL_MOUSEWHEEL_FLIPPED );
            directory_page = ( directory_page + directory_page_count + ( up ? -1 : 1 ) ) %
                             directory_page_count;
            directory_advance_at = SDL_GetTicks() + 15000;
            return true;
        }
    }
    if( ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN && ev.button.button == SDL_BUTTON_LEFT ) {
        const SDL_FPoint cursor{ ev.button.x, ev.button.y };
        if( SDL_PointInRectFloat( &cursor, &panel.bounds ) ) {
            panel.grab = SDL_FPoint{ cursor.x - panel.bounds.x, cursor.y - panel.bounds.y };
            return true;
        }
    }
    const bool release = ev.type == SDL_EVENT_MOUSE_BUTTON_UP && ev.button.button == SDL_BUTTON_LEFT;
    if( !panel.grab || ( ev.type != SDL_EVENT_MOUSE_MOTION && !release ) ) {
        return false;
    }
    const float x = release ? ev.button.x : ev.motion.x;
    const float y = release ? ev.button.y : ev.motion.y;
    const point delta( std::lround( ( x - panel.grab->x - panel.bounds.x ) * panel.scale.x ),
                       std::lround( ( y - panel.grab->y - panel.bounds.y ) * panel.scale.y ) );
    if( panel.position || delta != point::zero ) {
        panel.position = panel.origin + delta;
    }
    if( release ) {
        panel.grab.reset();
    }
    return true;
}

// Composite above all title dialogs, independently of the backdrop and the
// GitHub link. Keep the user's position when returning from a world.
static void draw_eos_directory()
{
    auto &panel = directory_panel;
    panel.bounds = {};
    if( !fp3d_eos::directory_panel_scope::active() || !font ) {
        panel.grab.reset();
        return;
    }
    const auto &players = fp3d_eos::directory().players;
    int width = 0;
    int height = 0;
    GetLogicalRenderSize( renderer.get(), &width, &height );
    if( width <= 0 || height <= 0 ) {
        SDL_GetCurrentRenderOutputSize( renderer.get(), &width, &height );
    }
    const int cell = std::max( 1, font->width );
    const int row = std::max( 1, font->height ) + 6;
    const int pad = std::max( 6, cell );
    const int cols = std::min( 30, ( width - pad * 3 ) / cell );
    if( cols < 20 || height < row * 4 ) {
        panel.grab.reset();
        return;
    }
    const int count = static_cast<int>( players.size() );
    const int capacity = std::clamp( height / ( row * 3 ) - 1, 1, 10 );
    // Reserve one line while the first real membership snapshot is pending.
    const int pages = std::max( 1, ( count + capacity - 1 ) / capacity );
    const auto now = SDL_GetTicks();
    if( directory_page_count != pages ) {
        directory_page_count = pages;
        directory_page = std::min( directory_page, pages - 1 );
        directory_advance_at = now + 6000;
    } else if( now >= directory_advance_at ) {
        directory_page = ( directory_page + 1 ) % pages;
        directory_advance_at = now + 6000;
    }
    const int page = directory_page;
    const int first = page * capacity;
    const int end = std::min( count, first + capacity );
    const int w = cols * cell + pad * 2;
    // Keep the wheel target under the cursor even on a short last page.
    const int h = row * ( 1 + std::clamp( count, 1, capacity ) ) + pad * 2;
    // Keep the original right-hand anchor until the first actual drag.
    const int x = panel.position ? std::clamp( panel.position->x, 0, width - w ) : width - pad - w;
    const int y = panel.position ? std::clamp( panel.position->y, 0, std::max( 0, height - h ) ) :
                  std::clamp( height - h - 3 * row, pad, height / 2 );
    panel.origin = point( x, y );
    float x1, y1, x2, y2;
    if( SDL_RenderCoordinatesToWindow( renderer.get(), x, y, &x1, &y1 ) &&
        SDL_RenderCoordinatesToWindow( renderer.get(), x + w, y + h, &x2, &y2 ) &&
        x2 > x1 && y2 > y1 ) {
        panel.bounds = { x1, y1, x2 - x1, y2 - y1 };
        panel.scale = { w / panel.bounds.w, h / panel.bounds.h };
    } else {
        panel.grab.reset();
    }
    const SDL_Rect box{ x, y, w, h };
    SDL_BlendMode blend{};
    SDL_GetRenderDrawBlendMode( renderer.get(), &blend );
    SDL_SetRenderDrawBlendMode( renderer.get(), SDL_BLENDMODE_BLEND );
    SDL_SetRenderDrawColor( renderer.get(), 10, 18, 25, 213 );
    RenderFillRectPixels( renderer.get(), &box );
    SDL_SetRenderDrawColor( renderer.get(), 92, 146, 158, 165 );
    RenderRectPixels( renderer.get(), &box );
    const SDL_Rect divider{ x + pad, y + pad + row - 2, w - 2 * pad, 1 };
    RenderFillRectPixels( renderer.get(), &divider );
    std::string title = fp3d_ui::text( "EOS Lobby", "EOS 大厅" );
    if( count > 0 ) {
        title += "  " + std::to_string( count ) + fp3d_ui::text( "", " 人" );
    }
    if( pages > 1 ) {
        title += "  " + std::to_string( page + 1 ) + "/" + std::to_string( pages );
    }
    draw_string( *font, renderer, geometry, title, point( x + pad, y + pad ), 14 );
    if( players.empty() ) {
        draw_string( *font, renderer, geometry, fp3d_eos::directory_message(),
                     point( x + pad, y + pad + row + 3 ), 7 );
    }
    for( int i = first; i < end; ++i ) {
        const auto &player = players[i];
        const auto *status = fp3d_eos::activity_text( player.playing );
        const int label = utf8_width( status );
        const int space = cols - label - 2;
        const std::string name = utf8_width( player.name ) > space ?
                                 utf8_truncate( player.name, space - 1 ) + "…" : player.name;
        const int top = y + pad + ( i - first + 1 ) * row + 3;
        draw_string( *font, renderer, geometry, name, point( x + pad, top ), player.self ? 14 : 15 );
        draw_string( *font, renderer, geometry, status, point( x + w - pad - cell * label, top ),
                     player.playing == fp3d_eos::activity::online ? 10 :
                     player.playing == fp3d_eos::activity::solo ? 11 : 15 );
    }
    SDL_SetRenderDrawBlendMode( renderer.get(), blend );
}
#endif

static void refresh_display_impl( [[maybe_unused]] bool realtime_frame )
{
    if( test_mode ) {
        needupdate = false;
        lastupdate = SDL_GetTicks();
        return;
    }

#if defined(ENABLE_FP3D)
    if( menu_demo_worker_mode ) {
        // The worker schedules terrain draws itself. No swapchain present,
        // gameplay FPS limiter or vsync wait is needed for this target.
        needupdate = false;
        lastupdate = SDL_GetTicks();
        // The worker captures the terrain before the normal compose pass.
        fp3d_compositor::draw_tile_tracers();
        menu_record_worker_frame();
        return;
    }
    refresh_renderer_vsync();
    const int fps_limit = get_option<int>( "FP3D_FPS_LIMIT" );
    const Uint64 now_ns = SDL_GetTicksNS();
    bool ui_redrawn = false;
    if( realtime_frame || fp3d_compositor::world_presentation_paced() ) {
        const Uint64 period = fp3d_performance::world_frame_period_ns(
                                  fps_limit, active_refresh_millihz( now_ns ), actual_vsync );
        if( !world_frame_clock.admit( now_ns, period ) ) {
            // Both native redraw and the input pump use this same deadline.
            // Leave the newest redraw pending; never sleep in a player turn.
            needupdate = true;
            return;
        }
        if( fp3d_compositor::consume_world_turn_redraw() && g ) {
            // Materialize once, only on an admitted frame. Any ordinary game
            // redraw that already published the scene satisfied the request.
            fp3d_regression::turn_probe capture( "world_turn_redraw_capture" );
            fp3d::walk_redraw::scope materialize( false );
            g->invalidate_main_ui_adaptor();
            ui_manager::redraw_invalidated();
            ui_redrawn = true;
        }
    } else {
        world_frame_clock = {};
        if( fps_limit > 0 && last_display_start_ns ) {
            const Uint64 period = fp3d_performance::frame_period_ns( fps_limit );
            const Uint64 elapsed = now_ns - last_display_start_ns;
            if( elapsed < period ) {
                // A menu may wait for input immediately after this redraw.
                SDL_DelayPrecise( period - elapsed );
            }
        }
    }
    last_display_start_ns = SDL_GetTicksNS();
    if( realtime_frame && !ui_redrawn ) {
        fp3d_regression::turn_probe probe( "realtime_ui_redraw" );
        ui_manager::redraw_invalidated();
    }
#endif
    needupdate = false;
    lastupdate = SDL_GetTicks();
#if defined(ENABLE_FP3D)
    fp3d_regression::turn_probe display_probe( "display_prepare" );
#endif
    // Select default target (the window), copy rendered buffer
    // there, present it, select the buffer as target again.
    SetRenderTarget( renderer, nullptr );
    // A full-window viewport must remain automatic across swapchain resizes.
    // An explicit rectangle saved by an overlay can otherwise clip the new area.
    SDL_SetRenderViewport( renderer.get(), nullptr );
    SDL_SetRenderClipRect( renderer.get(), nullptr );
    ClearScreen();
#if defined(ENABLE_FP3D)
    // Reapply after a display-buffer recreation (for example, resizing the window).
    if( main_menu_demo_active && display_buffer ) {
        SDL_SetTextureBlendMode( display_buffer.get(), SDL_BLENDMODE_BLEND );
    }
    if( main_menu_demo_active ) {
        int width = 0;
        int height = 0;
        GetLogicalRenderSize( renderer.get(), &width, &height );
        if( width <= 0 || height <= 0 ) {
            SDL_GetCurrentRenderOutputSize( renderer.get(), &width, &height );
        }
        menu_demo_draw_live_frame( width, height, SDL_GetTicks() );
    }
#endif
#if defined(__ANDROID__)
    SDL_Rect dstrect = get_android_render_rect( TERMINAL_WIDTH * fontwidth,
                       TERMINAL_HEIGHT * fontheight );
    RenderCopy( renderer, display_buffer, NULL, &dstrect );
#else
    RenderCopy( renderer, display_buffer, nullptr, nullptr );
#endif
#if defined(ENABLE_FP3D) && !defined(__ANDROID__)
    // Convert the text's texture-pixel bounds through the actual presentation
    // viewport, including SDL logical presentation and window DPI scaling.
    title_link_bounds = {};
    if( main_menu_demo_active && !title_button_window.expired() &&
        title_link_cells.w > 0 && display_buffer ) {
        SDL_Rect viewport{};
        int bw = 0;
        int bh = 0;
        QueryTexturePixels( display_buffer.get(), nullptr, nullptr, &bw, &bh );
        if( bw > 0 && bh > 0 && SDL_GetRenderViewport( renderer.get(), &viewport ) ) {
            const float sx = static_cast<float>( viewport.w ) / bw;
            const float sy = static_cast<float>( viewport.h ) / bh;
            float x1, y1, x2, y2;
            if( SDL_RenderCoordinatesToWindow( renderer.get(),
                    title_link_cells.x * fontwidth * sx, title_link_cells.y * fontheight * sy,
                    &x1, &y1 ) &&
                SDL_RenderCoordinatesToWindow( renderer.get(),
                    ( title_link_cells.x + title_link_cells.w ) * fontwidth * sx,
                    ( title_link_cells.y + title_link_cells.h ) * fontheight * sy, &x2, &y2 ) ) {
                title_link_bounds = { x1, y1, x2 - x1, y2 - y1 };
            }
        }
    }
#endif

#if defined(__ANDROID__)
    draw_terminal_size_preview();
    if( g ) {
        draw_quick_shortcuts();
    }
    draw_virtual_joystick();
#endif
#if defined(ENABLE_FP3D)
    display_probe.stage( "display_compose" );
    fp3d_compositor::compose();
    fp3d_compositor::draw_context_highlights();
    const auto marker_now = SDL_GetTicks();
    const bool overhead_pointer = fp3d_compositor::overhead() || fp3d_compositor::modern_2d_world();
    if( !fp3d_compositor::view_3d() ) {
        fp3d_hit_marker::begin_frame( false, marker_now );
    } else if( fp3d_compositor::overhead() && !fp3d_compositor::peer_world() &&
               fp3d_compositor::world_pointer_input() ) {
        fp3d_hit_marker::begin_frame( true, marker_now );
    }
    if( ( realtime_pointer_reticle || ( overhead_pointer && fp3d_hit_marker::opacity( marker_now ) > 0.f ) ) &&
        !fp3d_compositor::peer_world() && !fp3d_multiplayer::peer_view::presented &&
        fp3d_compositor::world_pointer_input() &&
        ( !fp3d_compositor::view_3d() || fp3d_compositor::overhead() ) ) {
        const auto bounds = fp3d_compositor::viewport_pixels();
        const SDL_Rect clip{ bounds[0], bounds[1], bounds[2], bounds[3] };
        const SDL_FRect view{ static_cast<float>( clip.x ), static_cast<float>( clip.y ),
                              static_cast<float>( clip.w ), static_cast<float>( clip.h ) };
        float x = 0.0f;
        float y = 0.0f;
        SDL_GetMouseState( &x, &y );
        SDL_RenderCoordinatesFromWindow( renderer.get(), x, y, &x, &y );
        if( x >= view.x && y >= view.y && x < view.x + view.w && y < view.y + view.h ) {
            SDL_SetRenderClipRect( renderer.get(), &clip );
            const bool replace_pointer = fp3d_compositor::overhead() &&
                                         fp3d_hit_marker::opacity( marker_now ) > 0.f;
            if( realtime_pointer_reticle && !replace_pointer ) {
                fp3d_aim_reticle::draw( renderer.get(), view, realtime_pointer_reticle, SDL_FPoint{ x, y } );
            }
            draw_realtime_range_label( clip, x, y, fp3d_realtime_range::radius );
            fp3d_hit_marker::draw( renderer.get(), view, x, y, marker_now );
            SDL_SetRenderClipRect( renderer.get(), nullptr );
        }
    }
    display_probe.stage( "display_hud" );
    // QA: attribute the overlay slice to the HUD panels and the entry overlay,
    // so a per-frame cost there is not reported as one unexplained number.
    const Uint64 fp3d_hud_started = SDL_GetPerformanceCounter();
    if( !fp3d_compositor::peer_world() && !fp3d_multiplayer::peer_view::presented ) {
        draw_fp3d_hud();
    }
    const Uint64 fp3d_hud_drawn = SDL_GetPerformanceCounter();
    if( font ) {
        fp3d_entry::draw( renderer, geometry, *font, fp3d_compositor::viewport_pixels(),
                          fp3d_compositor::captures_game_input() );
    }
    {
        const double fp3d_frequency = SDL_GetPerformanceFrequency();
        const Uint64 fp3d_entry_done = SDL_GetPerformanceCounter();
        fp3d_regression::stage_sample( "hud_panel",
                                       ( fp3d_hud_drawn - fp3d_hud_started ) * 1000.0 / fp3d_frequency );
        fp3d_regression::stage_sample( "hud_entry",
                                       ( fp3d_entry_done - fp3d_hud_drawn ) * 1000.0 / fp3d_frequency );
    }
    display_probe.stage( "display_present" );
    if( imclient ) {
        imclient->present_overlay();
    }
    if( const auto *peer = fp3d_multiplayer::peer_view::presented ) {
        // 3D world presentations can occur between two lobby redraws. The
        // owning panel clears the reference on leave, before it is destroyed.
        if( !fp3d_compositor::peer_world() ) {
            fp3d_multiplayer::peer_view::presented = nullptr;
        }
        if( fp3d_multiplayer::chat::active() && !peer->inventory && !peer->hud_in_overlay ) {
            draw_fp3d_hud( peer );
        }
    }
    draw_eos_directory();
    draw_realtime_panel_warnings();
    draw_iris_load_progress();
    fp3d_compositor::gpu_world_qa_capture_composite();
    // Explicit one-shot migration QA: capture the completed 2D world/HUD
    // before presenting. No per-frame readback in normal gameplay.
    static const char *gpu_capture = std::getenv( "CDDA_FP3D_GPU_2D_CAPTURE" );
    static bool gpu_captured = false;
    if( gpu_capture && *gpu_capture && !gpu_captured &&
        SDL_GetGPURendererDevice( renderer.get() ) && fp3d_compositor::modern_2d_world() ) {
        gpu_captured = true;
        SDL_Surface_Ptr pixels( SDL_RenderReadPixels( renderer.get(), nullptr ) );
        const bool saved = pixels && SDL_SaveBMP( pixels.get(), gpu_capture );
        DebugLog( D_INFO, D_MAIN ) << "fp3d: GPU_2D capture saved=" << saved
                                  << ", path=" << gpu_capture;
    }
#endif
#if defined(ENABLE_FP3D)
    const bool presented = [&] {
        fp3d_regression::turn_probe swapchain( "display_swapchain" );
        return SDL_RenderPresent( renderer.get() );
    }();
    if( presented ) {
        last_display_complete_ns = SDL_GetTicksNS();
    }
    fp3d_compositor::gpu_world_qa_after_present( presented );
    display_probe.stage( "display_finish" );
    if( presented ) {
        fp3d_regression::presented( renderer.get() );
    }
#else
    SDL_RenderPresent( renderer.get() );
#endif
    SetRenderTarget( renderer, display_buffer );
}

void refresh_display()
{
    refresh_display_impl( false );
}

#if defined(ENABLE_FP3D)
static bool guest_frame_wait = false;

std::string wait_for_guest_input( input_context &input )
{
    restore_on_out_of_scope restore( guest_frame_wait );
    guest_frame_wait = true;
    // Each admitted frame needs a new peer pose and a fresh input sample.
    // Respect the display deadline without spending a fixed 12 ms polling
    // the lobby and presenting the previous scene again at high refresh.
    return input.handle_input( 12 );
}

void refresh_realtime_display()
{
    refresh_display_impl( true );
}

void fp3d_performance::wait_for_realtime_input( std::chrono::nanoseconds step_wait )
{
    const Uint64 start = SDL_GetTicksNS();
    const auto display_wait = world_frame_clock.remaining_ns( start );
    const bool minimized = !display_wait && ( SDL_GetWindowFlags( window.get() ) & SDL_WINDOW_MINIMIZED );
    Uint64 budget = input_wait_ns( display_wait, step_wait, minimized );
    if( !budget ) {
        return;
    }

    // SDL leaves the event queued when the destination is null. CheckMessages
    // must still process both edges, in order, with their original timestamps.
    constexpr Uint64 millisecond = 1'000'000;
    const bool serve_peers = fp3d_multiplayer::session_phase() == fp3d_multiplayer::phase::hosting &&
                             fp3d_multiplayer::view().members.size() > 1;
    // Keep the same frame deadline. Only the transport runs between waits,
    // so extra socket polls cannot advance the world or consume SDL events.
    for( Uint64 remaining = budget; remaining >= 2 * millisecond; ) {
        const auto timeout = static_cast<Sint32>( remaining / millisecond - 1 );
        if( SDL_WaitEventTimeout( nullptr, serve_peers ? std::min<Sint32>( 2, timeout ) : timeout ) ) {
            if( SDL_HasEvents( SDL_EVENT_KEY_DOWN, SDL_EVENT_KEY_UP ) ||
                SDL_HasEvents( SDL_EVENT_MOUSE_BUTTON_DOWN, SDL_EVENT_MOUSE_WHEEL ) ||
                SDL_HasEvent( SDL_EVENT_QUIT ) ) {
                return;
            }
            // Coalesce high-rate pointer motion without running another world pass.
            budget = std::min( budget, 2 * millisecond );
            break;
        }
        if( !serve_peers || timeout <= 2 ) {
            break;
        }
        fp3d_multiplayer::tick();
        const Uint64 elapsed = SDL_GetTicksNS() - start;
        remaining = elapsed < budget ? budget - elapsed : 0;
    }
    const Uint64 spent = SDL_GetTicksNS() - start;
    if( spent < budget ) {
        SDL_DelayPrecise( budget - spent );
    }
}

bool fp3d_compositor::request_world_turn_present()
{
    if( !queue_world_turn_redraw() ) {
        return false;
    }
    needupdate = true;
    const Uint64 now_ns = SDL_GetTicksNS();
    // A slow previous frame must not immediately trigger a second
    // off-cycle capture simply because its start is a long time ago.
    const Uint64 last_frame = std::max( last_display_complete_ns, last_display_start_ns );
    if( fp3d_performance::turn_redraw_due( now_ns, last_frame,
                                         get_option<int>( "FP3D_FPS_LIMIT" ),
                                         active_refresh_millihz( now_ns ), actual_vsync ) ) {
        refresh_display();
    } else {
        fp3d_regression::stage_sample( "world_turn_redraw_coalesced", 0 );
    }
    return true;
}
#endif

// only update if the set interval has elapsed
static void try_sdl_update()
{
    uint32_t now = SDL_GetTicks();
#if defined(ENABLE_FP3D)
    if( fp3d_compositor::world_presentation_paced() ) {
        refresh_display();
        return;
    }
    const int fps_limit = get_option<int>( "FP3D_FPS_LIMIT" );
    const uint32_t base_interval = fps_limit > 0 ? ( 1000 + fps_limit - 1 ) / fps_limit : interval;
    const uint32_t effective_interval = fp3d_compositor::presentation_interval( base_interval );
#else
    const uint32_t effective_interval = interval;
#endif
    if( now - lastupdate >= effective_interval ) {
        refresh_display();
    } else {
        needupdate = true;
    }
}

//for resetting the render target after updating texture caches in cata_tiles.cpp
void set_displaybuffer_rendertarget()
{
    SetRenderTarget( renderer, display_buffer );
}

void clear_window_area( const catacurses::window &win_ )
{
    cata_cursesport::WINDOW *const win = win_.get<cata_cursesport::WINDOW>();
    geometry->rect( renderer, point( win->pos.x * fontwidth, win->pos.y * fontheight ),
                    win->width * fontwidth, win->height * fontheight, color_as_sdl( catacurses::black ) );
}

static std::optional<std::pair<tripoint_abs_omt, std::string>> get_mission_arrow(
            const inclusive_cuboid<tripoint_abs_omt> &overmap_area, const tripoint_abs_omt &center )
{
    if( get_avatar().get_active_mission() == nullptr ) {
        return std::nullopt;
    }
    if( !get_avatar().get_active_mission()->has_target() ) {
        return std::nullopt;
    }
    const tripoint_abs_omt mission_target = get_avatar().get_active_mission_target();

    std::string mission_arrow_variant;
    if( overmap_area.contains( mission_target ) ) {
        mission_arrow_variant = "mission_cursor";
        return std::make_pair( mission_target, mission_arrow_variant );
    }

    inclusive_rectangle<point_abs_omt> area_flat( overmap_area.p_min.xy(), overmap_area.p_max.xy() );
    if( area_flat.contains( mission_target.xy() ) ) {
        int area_z = center.z();
        if( mission_target.z() > area_z ) {
            mission_arrow_variant = "mission_arrow_up";
        } else {
            mission_arrow_variant = "mission_arrow_down";
        }
        return std::make_pair( tripoint_abs_omt( mission_target.xy(), area_z ), mission_arrow_variant );
    }

    const std::vector<tripoint_abs_omt> traj = line_to( center,
            tripoint_abs_omt( mission_target.xy(), center.z() ) );

    if( traj.empty() ) {
        debugmsg( "Failed to gen overmap mission trajectory %s %s",
                  center.to_string(), mission_target.to_string() );
        return std::nullopt;
    }

    tripoint_abs_omt arr_pos = traj[0];
    for( auto it = traj.rbegin(); it != traj.rend(); it++ ) {
        if( overmap_area.contains( *it ) ) {
            arr_pos = *it;
            break;
        }
    }

    const int north_border_y = ( overmap_area.p_max.y() - overmap_area.p_min.y() ) / 3;
    const int south_border_y = north_border_y * 2;
    const int west_border_x = ( overmap_area.p_max.x() - overmap_area.p_min.x() ) / 3;
    const int east_border_x = west_border_x * 2;

    tripoint_abs_omt north_pmax( overmap_area.p_max );
    north_pmax.y() = overmap_area.p_min.y() + north_border_y;
    tripoint_abs_omt south_pmin( overmap_area.p_min );
    south_pmin.y() += south_border_y;
    tripoint_abs_omt west_pmax( overmap_area.p_max );
    west_pmax.x() = overmap_area.p_min.x() + west_border_x;
    tripoint_abs_omt east_pmin( overmap_area.p_min );
    east_pmin.x() += east_border_x;

    const inclusive_cuboid<tripoint_abs_omt> north_sector( overmap_area.p_min, north_pmax );
    const inclusive_cuboid<tripoint_abs_omt> south_sector( south_pmin, overmap_area.p_max );
    const inclusive_cuboid<tripoint_abs_omt> west_sector( overmap_area.p_min, west_pmax );
    const inclusive_cuboid<tripoint_abs_omt> east_sector( east_pmin, overmap_area.p_max );

    mission_arrow_variant = "mission_arrow_";
    if( north_sector.contains( arr_pos ) ) {
        mission_arrow_variant += 'n';
    } else if( south_sector.contains( arr_pos ) ) {
        mission_arrow_variant += 's';
    }
    if( west_sector.contains( arr_pos ) ) {
        mission_arrow_variant += 'w';
    } else if( east_sector.contains( arr_pos ) ) {
        mission_arrow_variant += 'e';
    }

    return std::make_pair( tripoint_abs_omt( arr_pos ), mission_arrow_variant );
}

#if defined(ENABLE_FP3D)
// The guest does not have a local world. Scope all terrain and neighbour
// queries to the surveyed cells while the native map texture is drawn.
static thread_local const std::map<tripoint_abs_omt, oter_id> *peer_terrain = nullptr;
static thread_local const std::map<tripoint_abs_omt, int> *peer_vision = nullptr;

SDL_Texture_Ptr fp3d_multiplayer::inventory_snapshot::map_texture(
    const tripoint_abs_omt &center, int radius ) const
{
    if( !overmap_tilecontext ) {
        return {};
    }
    restore_on_out_of_scope reset( peer_terrain );
    restore_on_out_of_scope reset_vision( peer_vision );
    peer_vision = &atlas_vision;
    peer_terrain = &terrain_ids;
    return overmap_tilecontext->overmap_texture( center, radius );
}
#endif

std::pair<std::string, bool> cata_tiles::get_omt_id_rotation_and_subtile(
    const tripoint_abs_omt &omp, int &rota, int &subtile, bool existing_only )
{
    auto oter_at = [existing_only]( const tripoint_abs_omt & p ) {
#if defined(ENABLE_FP3D)
        if( peer_terrain ) {
            const auto found = peer_terrain->find( p );
            return found == peer_terrain->end() ? oter_id( "unexplored" ) : found->second;
        }
#endif
        oter_id cur_ter = existing_only ? overmap_buffer.ter_existing( p ) : overmap_buffer.ter( p );
        if( cur_ter == oter_id() ) {
            return oter_id( "unexplored" );
        }
        om_vision_level vision = overmap_buffer.seen( p );
        if( cur_ter->blends_adjacent( vision ) ) {
            oter_vision::blended_omt info = oter_vision::get_blended_omt_info( p, vision );
            cur_ter = info.id;
        }

        if( !uistate.overmap_show_forest_trails &&
            ( cur_ter->get_type_id() == oter_type_forest_trail ) ) {
            return oter_id( "forest" );
        }

        return cur_ter;
    };

    oter_id ot_id = oter_at( omp );
    const oter_t &ot = *ot_id;
    oter_type_id ot_type_id = ot.get_type_id();
    const oter_type_t &ot_type = *ot_type_id;

    // get terrain neighborhood
    const std::array<oter_type_id, 4> neighborhood = {
        oter_at( omp + point::south )->get_type_id(),
        oter_at( omp + point::east )->get_type_id(),
        oter_at( omp + point::west )->get_type_id(),
        oter_at( omp + point::north )->get_type_id()
    };

    if( ot_type.has_connections() ) {
        // This would be for connected terrain
        char val = 0;

        // populate connection information
        for( int i = 0; i < 4; ++i ) {
            if( ot_type.connects_to( neighborhood[i] ) ) {
                val += 1 << i;
            }
        }

        get_rotation_and_subtile( val, -1, rota, subtile );
    } else if( ot_type.has_flag( oter_flags::water ) ) {
        // water looks nicer if it connects together
        char val = 0;

        // populate connection information
        for( int i = 0; i < 4; ++i ) {
            if( neighborhood[i]->has_flag( oter_flags::water ) ) {
                val += 1 << i;
            }
        }

        get_rotation_and_subtile( val, -1, rota, subtile );
    } else {
        // 'Regular', nonlinear terrain only needs to worry about rotation, not
        // subtile
        ot.get_rotation_and_subtile( rota, subtile );
    }

#if defined(ENABLE_FP3D)
    const auto vision = peer_vision ? ( peer_vision->count( omp ) ?
                        static_cast<om_vision_level>( peer_vision->at( omp ) ) : om_vision_level::full ) :
                        overmap_buffer.seen( omp );
#else
    const auto vision = overmap_buffer.seen( omp );
#endif
    std::string id = ot_id->get_tileset_id( vision );
    bool is_omt = id.substr( 0, 3 ) == "om#";
    return std::make_pair( id.substr( 3 ), is_omt );
}

#if defined(ENABLE_FP3D)
SDL_Texture_Ptr cata_tiles::overmap_texture( const tripoint_abs_omt &center, int radius )
{
    if( !is_valid() || tile_width <= 0 || tile_height <= 0 || radius < 0 || radius > 32 ) {
        return {};
    }
    const int diameter = radius * 2 + 1;
    const int width = diameter * tile_width;
    const int height = diameter * tile_height;
    SDL_Texture_Ptr image( SDL_CreateTexture( renderer.get(), SDL_PIXELFORMAT_RGBA8888,
                           SDL_TEXTUREACCESS_TARGET, width, height ) );
    if( !image ) {
        return {};
    }
    auto *target = SDL_GetRenderTarget( renderer.get() );
    SDL_Rect viewport;
    SDL_Rect clip;
    const bool viewport_set = SDL_RenderViewportSet( renderer.get() );
    SDL_GetRenderViewport( renderer.get(), &viewport );
    SDL_GetRenderClipRect( renderer.get(), &clip );
    const bool clipped = SDL_RenderClipEnabled( renderer.get() );
    int logical_width, logical_height;
    GetLogicalRenderSize( renderer.get(), &logical_width, &logical_height );
    const bool integer_scale = GetIntegerRenderScale( renderer.get() );
    float sx, sy;
    SDL_GetRenderScale( renderer.get(), &sx, &sy );
    Uint8 red, green, blue, alpha;
    SDL_GetRenderDrawColor( renderer.get(), &red, &green, &blue, &alpha );
    SDL_BlendMode blend;
    SDL_GetRenderDrawBlendMode( renderer.get(), &blend );
    restore_on_out_of_scope old_origin( o );
    restore_on_out_of_scope old_offset( op );
    restore_on_out_of_scope old_width( screentile_width );
    restore_on_out_of_scope old_height( screentile_height );
    on_out_of_scope restore( [&]() {
        SDL_SetRenderTarget( renderer.get(), target );
        SetIntegerRenderScale( renderer.get(), integer_scale );
        SetLogicalRenderSize( renderer.get(), logical_width, logical_height );
        SDL_SetRenderScale( renderer.get(), sx, sy );
        SDL_SetRenderViewport( renderer.get(), viewport_set ? &viewport : nullptr );
        SDL_SetRenderClipRect( renderer.get(), clipped ? &clip : nullptr );
        SDL_SetRenderDrawColor( renderer.get(), red, green, blue, alpha );
        SDL_SetRenderDrawBlendMode( renderer.get(), blend );
    } );
    if( !SDL_SetRenderTarget( renderer.get(), image.get() ) ) {
        return {};
    }
    SetLogicalRenderSize( renderer.get(), 0, 0 );
    SDL_SetRenderScale( renderer.get(), 1, 1 );
    SDL_SetRenderViewport( renderer.get(), nullptr );
    const SDL_Rect bounds{ 0, 0, width, height };
    SDL_SetRenderClipRect( renderer.get(), &bounds );
    SDL_SetRenderDrawColor( renderer.get(), 0, 0, 0, 255 );
    SDL_RenderClear( renderer.get() );
    const auto origin = center - point( radius, radius );
    o = origin.xy().raw();
    op = point::zero;
    screentile_width = diameter;
    screentile_height = diameter;
    // Use the same vision, connection, rotation, variation and sprite layering
    // as draw_om. Menu markers and travel controls are drawn by the caller.
    for( int y = 0; y < diameter; ++y ) {
        for( int x = 0; x < diameter; ++x ) {
            const auto position = origin + point( x, y );
            std::string id = "unknown_terrain";
            auto category = TILE_CATEGORY::OVERMAP_TERRAIN;
            int rotation = 0;
            int subtile = -1;
            const bool known = peer_terrain ? peer_terrain->count( position ) != 0 :
                               overmap_buffer.seen( position ) != om_vision_level::unseen &&
                               overmap_buffer.ter_existing( position ) != oter_id();
            if( known ) {
                bool terrain;
                std::tie( id, terrain ) = get_omt_id_rotation_and_subtile( position, rotation, subtile, true );
                if( !terrain ) {
                    category = TILE_CATEGORY::OVERMAP_VISION_LEVEL;
                }
            }
            const auto light = !peer_terrain && overmap_buffer.is_explored( position ) ? lit_level::LOW : lit_level::LIT;
            int height_3d = 0;
            draw_from_id_string( id, category, category == TILE_CATEGORY::OVERMAP_TERRAIN ?
                                 "overmap_terrain" : "", position, subtile, rotation, light, false, height_3d );
            if( known && !peer_terrain ) {
                const auto extra = overmap_buffer.extra( position );
                if( !extra.is_empty() && extra->autonote ) {
                    draw_from_id_string( extra.str(), TILE_CATEGORY::MAP_EXTRA, "map_extra",
                                         position, 0, 0, light, false );
                }
            }
        }
    }
    SDL_SetTextureBlendMode( image.get(), SDL_BLENDMODE_NONE );
    SDL_FlushRenderer( renderer.get() );
    return image;
}
#endif

static point draw_string( Font &font,
                          const SDL_Renderer_Ptr &renderer,
                          const GeometryRenderer_Ptr &geometry,
                          const std::string &str,
                          point p,
                          const unsigned char color, const SDL_Color *ink )
{
    const char *cstr = str.c_str();
    int len = str.length();
    while( len > 0 ) {
        const uint32_t ch32 = UTF8_getch( &cstr, &len );
        const std::string ch = utf32_to_utf8( ch32 );
        font.OutputChar( renderer, geometry, ch, p, color, 1.0f, ink );
        p.x += mk_wcwidth( ch32 ) * font.width;
    }
    return p;
}

void draw_realtime_sound_marker( const point &anchor, const SDL_Rect &clip, int floor_delta,
                                 float opacity )
{
    if( !tilecontext || anchor.x < clip.x || anchor.y < clip.y || anchor.x >= clip.x + clip.w ||
        anchor.y >= clip.y + clip.h ) {
        return;
    }
    SDL_Rect previous_clip;
    const bool clipped = SDL_RenderClipEnabled( renderer.get() );
    SDL_GetRenderClipRect( renderer.get(), &previous_clip );
    SDL_Rect marker_clip = clip;
    if( clipped && !SDL_GetRectIntersection( &previous_clip, &clip, &marker_clip ) ) {
        return;
    }
    SDL_SetRenderClipRect( renderer.get(), &marker_clip );
    tilecontext->draw_sound_marker( anchor, floor_delta, opacity );
    SDL_SetRenderClipRect( renderer.get(), clipped ? &previous_clip : nullptr );
}

namespace
{

struct speech_layout {
    static constexpr int padding = 5;
    static constexpr int tail = 6;
    std::vector<std::string> lines;
    int width = 0;
    int height = 0;

    speech_layout( const std::string &text, const SDL_Rect &clip );
    void draw( const point &anchor, const SDL_Rect &clip ) const;
};

speech_layout::speech_layout( const std::string &text, const SDL_Rect &clip )
{
    if( text.empty() || !font || clip.w < 2 * padding + font->width || clip.h < 2 * padding + font->height ) {
        return;
    }

    const int columns = std::min( 32, ( clip.w - 2 * padding ) / font->width );
    const int rows = ( clip.h - 2 * padding ) / font->height;
    lines = foldstring( remove_color_tags( text ), columns );
    if( lines.empty() ) {
        return;
    }
    if( static_cast<int>( lines.size() ) > rows ) {
        lines.resize( rows );
        lines.back() = utf8_wrapper( lines.back() ).substr_display( 0, columns - 1 ).str() + "…";
    }
    for( const auto &line : lines ) {
        width = std::max( width, utf8_width( line ) * font->width );
    }
    width = std::min( width + 2 * padding, clip.w );
    height = static_cast<int>( lines.size() ) * font->height + 2 * padding;
}

void speech_layout::draw( const point &anchor, const SDL_Rect &clip ) const
{
    if( lines.empty() ) {
        return;
    }
    const point tip( std::clamp( anchor.x, clip.x, clip.x + clip.w - 1 ),
                     std::clamp( anchor.y, clip.y, clip.y + clip.h - 1 ) );
    const int x = std::clamp( tip.x - width / 2, clip.x, clip.x + clip.w - width );
    const int above = tip.y - height - tail;
    const int y = std::clamp( above < clip.y ? tip.y + tail : above, clip.y,
                              clip.y + clip.h - height );

    const SDL_Color gold{ 205, 162, 68, 255 };
    const SDL_Color dark{ 27, 23, 20, 255 };
    const int tail_x = std::clamp( tip.x, x + padding, x + width - padding );
    const int tail_y = tip.y < y ? y + 1 : y + height - 1;
    const auto triangle = [&]( const SDL_Color &color, int half, int end_y ) {
        const SDL_FColor shade{ color.r / 255.f, color.g / 255.f, color.b / 255.f, 1.f };
        const SDL_Vertex vertices[] = {
            { { static_cast<float>( tail_x - half ), static_cast<float>( tail_y ) }, shade, {} },
            { { static_cast<float>( tail_x + half ), static_cast<float>( tail_y ) }, shade, {} },
            { { static_cast<float>( tip.x ), static_cast<float>( end_y ) }, shade, {} }
        };
        SDL_RenderGeometry( renderer.get(), nullptr, vertices, 3, nullptr, 0 );
    };
    geometry->rect( renderer, point( x, y ), width, height, gold );
    if( tip.y < y || tip.y >= y + height ) {
        triangle( gold, 5, tip.y );
        triangle( dark, 3, tip.y < y ? tip.y + 2 : tip.y - 2 );
    }
    geometry->rect( renderer, point( x + 1, y + 1 ), width - 2, height - 2, dark );
    point cursor( x + padding, y + padding );
    for( const auto &line : lines ) {
        draw_string( *font, renderer, geometry, line, cursor, catacurses::white + 8 );
        cursor.y += font->height;
    }
}

} // namespace

void draw_npc_speech_bubble( const std::string &text, const point &anchor, const SDL_Rect &clip )
{
    speech_layout( text, clip ).draw( anchor, clip );
}

#if defined(ENABLE_FP3D)
static bool draw_player_speech( const std::string &text, int x, SDL_Rect &label, const SDL_Rect &clip,
                                std::vector<SDL_Rect> &placed )
{
    const speech_layout bubble( text, clip );
    const int above = bubble.height ? bubble.height + speech_layout::tail + 4 : 0;
    const int left = std::clamp( x - bubble.width / 2, clip.x, clip.x + clip.w - bubble.width );
    const int right = std::max( label.x + label.w, left + bubble.width );
    const int start = std::min( label.x, left );
    SDL_Rect group{ start, label.y - above, right - start, label.h + above };
    if( start < clip.x || right > clip.x + clip.w || group.h > clip.h ||
        label.y >= clip.y + clip.h || label.y + label.h <= clip.y ) {
        return false;
    }
    // Keep the tail attached to its own name, even when two players line up.
    const int low = clip.y + clip.h - group.h;
    const int initial = std::clamp( group.y, clip.y, low );
    group.y = initial;
    const auto collision = [&]() {
        return std::find_if( placed.begin(), placed.end(), [&]( const SDL_Rect &other ) {
            return SDL_HasRectIntersection( &group, &other );
        } );
    };
    auto hit = collision();
    while( hit != placed.end() && group.y >= clip.y ) {
        group.y = hit->y - group.h - 4;
        hit = collision();
    }
    if( group.y < clip.y ) {
        group.y = initial;
        hit = collision();
        while( hit != placed.end() && group.y <= low ) {
            group.y = hit->y + hit->h + 4;
            hit = collision();
        }
        if( group.y > low ) {
            return false;
        }
    }
    placed.push_back( group );
    label.y = group.y + above;
    bubble.draw( point( x, label.y - 4 ), clip );
    return true;
}

void draw_player_captions( std::vector<player_caption> &labels, const SDL_Rect &clip, bool projected )
{
    // Stack upwards from the lowest head, independent of network or sprite order.
    std::sort( labels.begin(), labels.end(), []( const auto &a, const auto &b ) {
        return a.head.y != b.head.y ? a.head.y > b.head.y : a.head.x < b.head.x;
    } );
    std::vector<SDL_Rect> placed;
    for( const auto &[head, name, speech] : labels ) {
        const int width = utf8_width( name ) * ( projected ? fontwidth : map_font->width ) +
                          ( projected ? 8 : 0 );
        if( name.empty() || width <= 0 || width > clip.w || head.x < clip.x ||
            head.x >= clip.x + clip.w || head.y < clip.y || head.y >= clip.y + clip.h ) {
            continue;
        }
        SDL_Rect label{ std::clamp( head.x - width / 2, clip.x, clip.x + clip.w - width ),
                        projected ? head.y - fontheight - 2 : head.y, width,
                        projected ? fontheight + 4 : map_font->height };
        if( !draw_player_speech( speech, head.x, label, clip, placed ) ) {
            continue;
        }
        if( projected ) {
            SDL_SetRenderDrawColor( renderer.get(), 17, 17, 16, 210 );
            RenderFillRectPixels( renderer.get(), &label );
            draw_fp3d_overlay_text( name, point( label.x + width / 2, label.y + fontheight + 2 ), 11 );
        } else {
            draw_string( *map_font, renderer, geometry, name, point( label.x, label.y ), 11 );
        }
    }
}

void draw_fp3d_overlay_text( const std::string &text, const point &position, int color )
{
    if( !font ) {
        return;
    }
    point start = position - point( utf8_width( text ) * font->width / 2, font->height );
    draw_string( *font, renderer, geometry, text, start + point( 1, 1 ), 0 );
    draw_string( *font, renderer, geometry, text, start, color );
}

static void draw_iris_load_progress()
{
    if( !font || !fp3d_compositor::iris_load_overlay_visible() ) {
        return;
    }
    using phase = fp3d_shaderpacks::iris_load_phase;
    const auto progress = fp3d_shaderpacks::loading_progress();
    if( progress.phase != phase::compiling &&
        ( progress.phase != phase::gpu_setup || !fp3d_compositor::view_3d() ) ) {
        return;
    }
    int width = 0;
    int height = 0;
    if( !SDL_GetCurrentRenderOutputSize( renderer.get(), &width, &height ) ||
        width < 24 * font->width || height < 7 * font->height ) {
        return;
    }
    SDL_BlendMode blend;
    Uint8 r, g, b, a;
    SDL_GetRenderDrawBlendMode( renderer.get(), &blend );
    SDL_GetRenderDrawColor( renderer.get(), &r, &g, &b, &a );
    const bool clipped = SDL_RenderClipEnabled( renderer.get() );
    SDL_Rect saved_clip;
    SDL_GetRenderClipRect( renderer.get(), &saved_clip );
    SDL_SetRenderClipRect( renderer.get(), nullptr );
    SDL_SetRenderDrawBlendMode( renderer.get(), SDL_BLENDMODE_BLEND );
    const int card_width = std::min( width - 16, 40 * font->width );
    const int card_height = 2 * font->height;
    const int left = ( width - card_width ) / 2;
    const int top = height - 6 * font->height;
    const auto fill = [&]( const SDL_Rect &rect, SDL_Color color ) {
        SDL_SetRenderDrawColor( renderer.get(), color.r, color.g, color.b, color.a );
        RenderFillRectPixels( renderer.get(), &rect );
    };
    const SDL_Color yellow{ 229, 185, 64, 255 };
    fill( { left, top, card_width, card_height }, yellow );
    fill( { left + 1, top + 1, card_width - 2, card_height - 2 }, { 16, 16, 16, 255 } );
    draw_fp3d_overlay_text( fp3d_shaderpacks::loading_label( progress ),
                            point( width / 2, top + font->height + 3 ), 15 );
    const int inset = std::max( 4, font->width );
    const SDL_Rect track{ left + inset, top + card_height - inset, card_width - 2 * inset,
                          std::max( 2, font->height / 4 ) };
    fill( track, { 63, 58, 42, 255 } );
    const float fraction = progress.phase == phase::gpu_setup ? .95f :
                           progress.total ? .9f * progress.completed / progress.total : 0.f;
    if( fraction > 0 ) {
        fill( { track.x, track.y, static_cast<int>( track.w * fraction ), track.h }, yellow );
    }
    SDL_SetRenderDrawColor( renderer.get(), r, g, b, a );
    SDL_SetRenderDrawBlendMode( renderer.get(), blend );
    SDL_SetRenderClipRect( renderer.get(), clipped ? &saved_clip : nullptr );
    fp3d_regression::iris_loading_progress_drawn( renderer.get(), progress.completed, progress.total );
}

static void draw_fp3d_body_health( const fp3d_hud::data &hud, const SDL_Rect &box, int pad )
{
    using namespace fp3d_body_figure;
    if( hud.body_regions.size() != regions.size() || box.h <= 2 * pad ) {
        return;
    }
    const float scale = std::min( ( box.h - 2 * pad ) / static_cast<float>( height ),
                                  ( box.w - 2 * pad ) / static_cast<float>( width ) );
    const int figure_x = box.x + pad;
    const int figure_y = box.y + pad;

    // Filled, outlined anatomical shapes; the scene remains visible through each part.
    const auto draw_part = [&]( size_t region, const std::vector<point> &outline ) {
        const auto &health = hud.body_regions[region];
        const auto &pair = cata_cursesport::colorpairs[health.color.to_color_pair_index()];
        const int palette = ( pair.FG != 0 ? pair.FG : pair.BG ) +
                            ( health.color.is_bold() ? 8 : 0 );
        const SDL_Color color = windowsPalette[palette];
        std::vector<SDL_Point> points;
        points.reserve( outline.size() + 1 );
        for( const point &p : outline ) {
            points.push_back( { figure_x + static_cast<int>( std::round( p.x * scale ) ),
                                figure_y + static_cast<int>( std::round( p.y * scale ) ) } );
        }
        points.push_back( points.front() );
        SDL_SetRenderDrawColor( renderer.get(), color.r, color.g, color.b, 85 );
        std::vector<int> crossings;
        crossings.reserve( outline.size() );
        for( int y = figure_y; y < figure_y + height * scale; ++y ) {
            crossings.clear();
            for( size_t i = 1; i < points.size(); ++i ) {
                const SDL_Point &a = points[i - 1];
                const SDL_Point &b = points[i];
                if( ( a.y <= y && b.y > y ) || ( b.y <= y && a.y > y ) ) {
                    crossings.push_back( a.x + ( y - a.y ) * ( b.x - a.x ) / ( b.y - a.y ) );
                }
            }
            std::sort( crossings.begin(), crossings.end() );
            for( size_t i = 1; i < crossings.size(); i += 2 ) {
                SDL_RenderLine( renderer.get(), crossings[i - 1], y, crossings[i], y );
            }
        }
        // Missing parts retain a subdued outline, matching the native missing-part state.
        if( health.maximum <= 0 ) {
            SDL_SetRenderDrawColor( renderer.get(), 105, 110, 115, 160 );
        } else {
            SDL_SetRenderDrawColor( renderer.get(), color.r, color.g, color.b, 255 );
        }
        RenderLinesPixels( renderer.get(), points.data(), static_cast<int>( points.size() ) );
    };
    for( size_t i = 0; i < regions.size(); ++i ) {
        draw_part( i, regions[i].outline );
    }
}

struct fp3d_hud_hitbox {
    SDL_Rect bounds;
    std::optional<fp3d_hud::command> command;
    bool inspection = false;
};
static std::vector<fp3d_hud_hitbox> fp3d_hud_hitboxes;

namespace hud_paint
{
namespace style = world_panel_style;

// Keep the world visible behind the log, status readouts and inventory.
constexpr Uint8 log_alpha = 204; // 80% opaque

static Uint8 background_alpha( Uint8 original )
{
    return fp3d_hud_transparency::background_alpha(
               get_option<int>( fp3d_hud_transparency::option ), original );
}

static void color( style::rgb rgb, Uint8 alpha = 255 )
{
    SDL_SetRenderDrawColor( renderer.get(), rgb.r, rgb.g, rgb.b, alpha );
}

static void surface( const SDL_Rect &box, bool border = true, Uint8 alpha = 232 )
{
    color( style::surface, background_alpha( alpha ) );
    RenderFillRectPixels( renderer.get(), &box );
    if( border ) {
        color( style::divider );
        RenderRectPixels( renderer.get(), &box );
    }
}

static void control( const SDL_Rect &box, bool selected, Uint8 alpha = 255 )
{
    color( selected ? style::primary : style::surface, alpha );
    RenderFillRectPixels( renderer.get(), &box );
    color( selected ? style::accent : style::divider );
    RenderRectPixels( renderer.get(), &box );
}

static void label( const std::string &text, point pos, unsigned char index, bool modern = true )
{
    // Match the title menu without changing the global curses palette. Keep
    // semantic colours (danger, healing, player messages) from the caller.
    static constexpr SDL_Color accent{ style::accent.r, style::accent.g, style::accent.b, 255 };
    static constexpr SDL_Color normal{ 235, 232, 224, 255 };
    static constexpr SDL_Color muted{ 182, 178, 169, 255 };
    static constexpr SDL_Color disabled{ 141, 138, 132, 255 };
    const SDL_Color *ink = !modern ? nullptr : index == 11 ? &accent :
                           index == 15 ? &normal : index == 7 ? &muted : index == 8 ? &disabled : nullptr;
    draw_string( *font, renderer, geometry, text, pos, index, ink );
}
} // namespace hud_paint

static bool handle_fp3d_hud_mouse( const SDL_Event &event );
#include "weapon_mode_wheel.inc"

void fp3d_multiplayer::peer_view::queue_hud_below_menu()
{
    // The 2D map is itself an ImGui draw list. Insert the native HUD after
    // that map and before the menu, also in the retained 3D overlay.
    ImDrawList *list = ImGui::GetWindowDrawList();
    list->AddCallback( []( const ImDrawList *, const ImDrawCmd *cmd ) {
        if( presented && presented == cmd->UserCallbackData && !presented->inventory &&
            fp3d_multiplayer::chat::active() ) {
            draw_fp3d_hud( presented );
            presented->hud_in_overlay = true;
        }
    }, this );
    list->AddCallback( ImDrawCallback_ResetRenderState, nullptr );
}

bool fp3d_multiplayer::peer_view::hud_hit( int x, int y, bool include_inspection ) const
{
    const SDL_Point cursor{ x, y };
    return std::any_of( fp3d_hud_hitboxes.begin(), fp3d_hud_hitboxes.end(), [&]( const auto &box ) {
        return ( include_inspection || !box.inspection ) && SDL_PointInRect( &cursor, &box.bounds );
    } );
}

std::optional<fp3d_hud::command> fp3d_multiplayer::peer_view::hud_action( int x, int y ) const
{
    const SDL_Point cursor{ x, y };
    for( const auto &box : fp3d_hud_hitboxes ) {
        if( box.command && SDL_PointInRect( &cursor, &box.bounds ) ) {
            return box.command;
        }
    }
    return std::nullopt;
}

static SDL_Rect chat_history_rect{};
static SDL_Rect chat_latest_rect{};

static fp3d_multiplayer::chat::pointer_target chat_hit( const SDL_Event &ev )
{
    using fp3d_multiplayer::chat::pointer_target;
    const auto *guest = fp3d_multiplayer::peer_view::presented;
    if( guest && ( guest->inventory || guest->menu || guest->death_tick ) ) {
        return pointer_target::outside;
    }
    const bool wheel = ev.type == SDL_EVENT_MOUSE_WHEEL;
    if( ( !wheel && ev.type != SDL_EVENT_MOUSE_BUTTON_DOWN ) ||
        SDL_GetWindowRelativeMouseMode( window.get() ) ) {
        return pointer_target::outside;
    }
    float x = 0, y = 0;
    SDL_RenderCoordinatesFromWindow( renderer.get(), wheel ? ev.wheel.mouse_x : ev.button.x,
                                     wheel ? ev.wheel.mouse_y : ev.button.y, &x, &y );
    const SDL_Point cursor{ static_cast<int>( x ), static_cast<int>( y ) };
    if( SDL_PointInRect( &cursor, &chat_latest_rect ) ) {
        return pointer_target::latest;
    }
    return SDL_PointInRect( &cursor, &chat_history_rect ) ? pointer_target::history :
           pointer_target::outside;
}

static bool handle_fp3d_hud_mouse( const SDL_Event &event )
{
    static SDL_MouseButtonFlags captured = 0;
    static std::optional<fp3d_hud::command> pressed;
    static std::uint64_t pressed_offer = 0;
    // First/third person temporarily have a free pointer for the work HUD.
    if( event.type == SDL_EVENT_WINDOW_FOCUS_LOST ||
        ( !captured && !fp3d_hud::displayed_work_offer && fp3d_compositor::view_3d() &&
          fp3d_compositor::preferred_camera() != fp3d_camera::view_mode::overhead ) ) {
        captured = 0;
        pressed.reset();
        return false;
    }
    if( ( event.type != SDL_EVENT_MOUSE_BUTTON_DOWN && event.type != SDL_EVENT_MOUSE_BUTTON_UP ) ||
        ( event.button.button != SDL_BUTTON_LEFT && event.button.button != SDL_BUTTON_RIGHT ) ) {
        return false;
    }
    const SDL_MouseButtonFlags button = SDL_BUTTON_MASK( event.button.button );
    float x = 0, y = 0;
    SDL_RenderCoordinatesFromWindow( renderer.get(), event.button.x, event.button.y, &x, &y );
    const SDL_Point cursor{ static_cast<int>( std::floor( x ) ), static_cast<int>( std::floor( y ) ) };
    const auto hit = std::find_if( fp3d_hud_hitboxes.rbegin(), fp3d_hud_hitboxes.rend(),
    [&]( const auto &box ) { return SDL_PointInRect( &cursor, &box.bounds ); } );
    const bool on_hud = hit != fp3d_hud_hitboxes.rend() && fp3d_compositor::world_pointer_input() &&
                        ( fp3d_compositor::uses_hud() || hit->command == fp3d_hud::command::work_speed );
    if( event.type == SDL_EVENT_MOUSE_BUTTON_DOWN ) {
        if( !on_hud ) { return false; }
        captured |= button;
        if( event.button.button == SDL_BUTTON_LEFT ) {
            pressed = hit->command;
            pressed_offer = fp3d_hud::displayed_work_offer;
        }
        return true;
    }
    if( !( captured & button ) ) { return false; }
    captured &= ~button;
    if( event.button.button == SDL_BUTTON_LEFT ) {
        if( on_hud && pressed && hit->command == pressed ) {
            if( *pressed == fp3d_hud::command::work_speed ) {
                if( pressed_offer == fp3d_hud::displayed_work_offer ) {
                    fp3d_multiplayer::admission_server::toggle_local_work_speed( pressed_offer );
                }
            } else if( fp3d_compositor::submit_hud_command( *pressed ) ) {
                last_input.type = input_event_t::timeout;
            }
        }
        pressed.reset();
    }
    return true;
}

static void draw_realtime_panel_warnings()
{
    // The regular HUD and its hit boxes are suppressed over interactive menus.
    // Keep urgent information visible without creating an input target.
    if( !font || !fp3d_compositor::realtime_panel_active() ||
        !get_option<bool>( "FP3D_HUD_STATUS_VISIBLE" ) ) {
        return;
    }
    const auto &hud = fp3d_compositor::hud_data();
    const auto area = fp3d_compositor::viewport_pixels();
    const int columns = ( area[2] - 16 ) / font->width;
    int y = area[1] + 2;
    for( const auto &line : fp3d_hud::warning_rows( hud, columns, true ) ) {
        const int width = utf8_width( line ) * font->width;
        const int x = area[0] + ( area[2] - width ) / 2;
        geometry->rect( renderer, point( x - 5, y ), width + 10, font->height + 4,
                        SDL_Color{ 29, 12, 10, 245 } );
        draw_string( *font, renderer, geometry, line, point( x, y + 2 ), 9 );
        y += font->height + 4;
    }
}

template<typename BeginMarker, typename EndMarker>
static void draw_team_markers( const SDL_Rect &clip, int bottom,
                               const std::set<std::uint64_t> &visible, const SDL_Rect &latency,
                               const SDL_Rect &chat_box, int percent, const fp3d_hud_layout::preview *preview,
                               BeginMarker begin_marker, EndMarker end_marker )
{
    using namespace fp3d_multiplayer;
    const int h = font->height;
    const int pad = std::max( 3, h / 5 );
    const auto scaled = [percent]( int size ) {
        return std::max( 1, ( size * percent + 50 ) / 100 );
    };
    const int source_height = 4 * h + 4 * pad;
    const int height = scaled( source_height );
    if( clip.w < 8 * font->width || bottom - clip.y < height + 2 * pad ) {
        return;
    }
    const bool three_d = !preview && fp3d_compositor::view_3d();
    const float angle = three_d ? fp3d_compositor::movement_heading() : 0.f;
    const int cx = clip.x + clip.w / 2;
    const int cy = clip.y + clip.h / 2;
    // Use final scaled panel bounds, including the activity and vehicle rows.
    // Marker placement must not add mouse hitboxes over the game world.
    std::vector<SDL_Rect> placed{ latency, chat_box };
    if( preview ) {
        for( const auto &widget : preview->widgets ) {
            const auto &r = widget.bounds;
            placed.push_back( { r.x, r.y, r.w, r.h } );
        }
    } else {
        for( const auto &panel : fp3d_hud_hitboxes ) {
            if( !panel.command ) {
                placed.push_back( panel.bounds );
            }
        }
    }
    std::vector<chat::player_row> sample;
    if( preview ) {
        sample.push_back( { fp3d_ui::text( "Player", "玩家" ), false, false, chat::presence::online,
                            0, 0xbaf456, 1, 30.f, -10.f } );
    }
    for( const auto &row : preview ? sample : chat::players() ) {
        if( !row.trackable() || ( three_d ? fp3d_compositor::player_on_screen( row.entity ) :
                                  visible.count( row.entity ) != 0 ) ) {
            continue;
        }
        const auto dir = chat::screen_direction( row, angle );
        if( !dir[0] && !dir[1] ) {
            continue;
        }
        const int cols = std::min( 16, ( ( clip.w - 2 * pad ) * 100 / std::max( 100, percent )
                                        - 2 * pad ) / font->width );
        if( cols < 4 ) {
            continue;
        }
        const auto name = utf8_truncate( row.name, cols );
        const auto distance = std::hypot( row.east, row.south );
        auto range = string_format( fp3d_ui::text( "%.1f tiles", "%.1f 格" ), distance );
        if( row.floors ) {
            range += std::string( row.floors > 0 ? " ↑" : " ↓" ) + std::to_string( std::abs( row.floors ) );
        }
        range = utf8_truncate( range, cols );
        const int source_width = 2 * pad + std::max( 4, std::max( utf8_width( name ), utf8_width( range ) ) ) * font->width;
        const int width = scaled( source_width );
        const int left = clip.x + pad, right = clip.x + clip.w - pad - width;
        const int top = clip.y + pad, low = bottom - pad - height;
        if( left > right || top > low ) {
            continue;
        }
        // Project a ray from the player's screen centre onto the usable HUD edge.
        const int ox = std::clamp( cx - width / 2, left, right );
        const int oy = std::clamp( cy - height / 2, top, low );
        const float tx = dir[0] == 0 ? 1.e9f : ( ( dir[0] < 0 ? left : right ) - ox ) / dir[0];
        const float ty = dir[1] == 0 ? 1.e9f : ( ( dir[1] < 0 ? top : low ) - oy ) / dir[1];
        SDL_Rect box{ ox + static_cast<int>( std::round( dir[0] * std::min( tx, ty ) ) ),
                      oy + static_cast<int>( std::round( dir[1] * std::min( tx, ty ) ) ), width, height };
        const auto blocked = [&]( const SDL_Rect &test ) {
            return std::any_of( placed.begin(), placed.end(), [&]( const SDL_Rect &r ) {
                return SDL_HasRectIntersection( &test, &r );
            } );
        };
        if( blocked( box ) ) {
            // The nearest free rectangle touches either the projected point
            // or a panel edge on each axis. Try both axes for crowded corners.
            const SDL_Rect initial = box;
            int best = clip.w + clip.h + 1;
            const auto consider = [&]( int x, int y ) {
                const int distance = std::abs( x - initial.x ) + std::abs( y - initial.y );
                if( distance >= best || x < left || x > right || y < top || y > low ) {
                    return;
                }
                const SDL_Rect candidate{ x, y, width, height };
                if( !blocked( candidate ) ) {
                    best = distance;
                    box = candidate;
                }
            };
            const auto column = [&]( int x ) {
                if( x < left || x > right || std::abs( x - initial.x ) >= best ) {
                    return;
                }
                consider( x, initial.y );
                for( const auto &r : placed ) {
                    consider( x, r.y - height - pad );
                    consider( x, r.y + r.h + pad );
                }
            };
            column( initial.x );
            for( const auto &r : placed ) {
                column( r.x - width - pad );
                column( r.x + r.w + pad );
            }
            if( blocked( box ) ) {
                continue;
            }
        }
        placed.push_back( box );
        const SDL_Rect destination = box;
        if( percent != 100 ) {
            box = { clip.x, clip.y, source_width, source_height };
        }
        begin_marker( box, destination );
        hud_paint::surface( box );
        const int x = box.x + box.w / 2;
        const auto line = [&]( const std::string &text, int y ) {
            hud_paint::label( text, point( x - utf8_width( text ) * font->width / 2, y ), 15 );
        };
        line( name, box.y + pad );
        line( range, box.y + source_height - h - pad );
        const int radius = std::max( 3, h * 2 / 5 );
        const int center = box.y + pad * 2 + h + h / 2;
        SDL_SetRenderDrawColor( renderer.get(), row.color >> 16, ( row.color >> 8 ) & 255, row.color & 255, 255 );
        for( int y = -radius; y <= radius; ++y ) {
            const int half = static_cast<int>( std::sqrt( radius * radius - y * y ) );
            SDL_RenderLine( renderer.get(), x - half, center + y, x + half, center + y );
        }
        hud_paint::color( world_panel_style::accent );
        const float a = h * 0.44f;
        const float y = center + h;
        const auto stroke = [&]( float back, float side ) {
            for( int i = -h / 18; i <= h / 18; ++i ) {
                SDL_RenderLine( renderer.get(), x + ( a * back ) * dir[0] - ( a * side + i ) * dir[1],
                                y + ( a * back ) * dir[1] + ( a * side + i ) * dir[0],
                                x + a * dir[0] - i * dir[1], y + a * dir[1] + i * dir[0] );
            }
        };
        stroke( -1.f, 0.f );
        stroke( 0.f, 0.66f );
        stroke( 0.f, -0.66f );
        end_marker();
    }
}

static void draw_room_chat( const SDL_Rect &box, const SDL_Rect &panel_destination,
                            int rows, int pad, bool preview, bool modern )
{
    constexpr unsigned char fp3d_ui_yellow = 11;
    constexpr unsigned char fp3d_ui_white = 15;
    const int cols = std::max( 1, ( box.w - pad * 2 ) / font->width );
    if( modern ) {
        hud_paint::surface( box, true, hud_paint::log_alpha );
    } else {
        SDL_SetRenderDrawColor( renderer.get(), 8, 12, 16, 150 );
        RenderFillRectPixels( renderer.get(), &box );
        SDL_SetRenderDrawColor( renderer.get(), 220, 220, 220, 185 );
        RenderRectPixels( renderer.get(), &box );
    }
    const auto chat = preview ? std::vector<fp3d_multiplayer::chat::line>{
        { fp3d_ui::text( "Teammate: Ready when you are.", "队友：准备好了。" ) }
    } : fp3d_multiplayer::chat::lines( cols, rows - 1 );
    const bool editing = !preview && fp3d_multiplayer::chat::typing();
    int y = box.y + pad + ( rows - static_cast<int>( chat.size() ) - !editing ) * font->height;
    for( const auto &line : chat ) {
        hud_paint::label( utf8_truncate( line.text, cols ),
                          point( box.x + pad, y ), fp3d_ui_white, modern );
        y += font->height;
    }
    const bool older = !preview && fp3d_multiplayer::chat::reading_history();
    const int button_w = std::min( box.w, std::max( font->height, font->width * 3 ) );
    if( !editing || fp3d_multiplayer::chat::empty_draft() ) {
        const int indent = editing ? 4 : 0;
        const int available = std::max( 1, cols - indent - ( older ? button_w / font->width + 1 : 0 ) );
        const char *hint = !editing && available >= 27 ?
                           fp3d_ui::text( "Enter Chat  /help Host cmds", "回车聊天  /help 获取房主指令" ) :
                           available >= 19 ? fp3d_ui::text( "/help Host commands", "/help 获取房主指令" ) :
                           fp3d_ui::text( "/help Commands", "/help 房主指令" );
        hud_paint::label( utf8_truncate( hint, available ),
                          point( box.x + pad + indent * font->width, box.y + box.h - pad - font->height ),
                          7, modern );
    }
    if( !preview ) {
        chat_history_rect = panel_destination;
    }
    if( older ) {
        const SDL_Rect button{ box.x + box.w - pad - button_w, box.y + box.h - pad - font->height,
                               button_w, font->height };
        if( modern ) {
            hud_paint::control( button, true );
        } else {
            SDL_SetRenderDrawColor( renderer.get(), 50, 66, 84, 255 );
            RenderFillRectPixels( renderer.get(), &button );
        }
        hud_paint::label( "↓", point( button.x + ( button.w - utf8_width( "↓" ) * font->width ) / 2,
                                     button.y ), modern ? fp3d_ui_white : fp3d_ui_yellow, modern );
        const SDL_Rect &d = panel_destination;
        chat_latest_rect = { d.x + ( button.x - box.x ) * d.w / box.w,
                             d.y + ( button.y - box.y ) * d.h / box.h,
                             button.w * d.w / box.w, button.h * d.h / box.h };
    }
}

// Classic sidebars return before the floating HUD is drawn. Keep the chat
// and its input region on the map side in either sidebar layout.
static std::string work_speed_label( const fp3d_hud::activity_view &work )
{
    return work.accelerated ? fp3d_ui::text( "Normal speed", "恢复原速" ) :
           fp3d_ui::text( "Speed up time", "加速时间" );
}

static void draw_classic_work( const SDL_Rect &view,
                               const std::optional<fp3d_hud::activity_view> &work )
{
    constexpr unsigned char fp3d_ui_yellow = 11;
    constexpr unsigned char fp3d_ui_white = 15;
    if( !work || !work->speed_offer ) {
        return;
    }
    const int pad = 5;
    const std::string label = work_speed_label( *work );
    const int w = ( utf8_width( label ) + 2 ) * font->width;
    const int width = std::min( view.w, 46 * font->width );
    if( width < w + 3 * pad ) {
        return;
    }
    const SDL_Rect box{ view.x + ( view.w - width ) / 2, view.y + pad, width, font->height + 4 * pad };
    const SDL_Rect button{ box.x + width - w - pad, box.y + pad, w, box.h - 2 * pad };
    SDL_SetRenderDrawColor( renderer.get(), 14, 16, 19, 232 );
    RenderFillRectPixels( renderer.get(), &box );
    SDL_SetRenderDrawColor( renderer.get(), 83, 59, 34, 255 );
    RenderFillRectPixels( renderer.get(), &button );
    draw_string( *font, renderer, geometry, label, point( button.x + font->width, button.y + pad ),
                 fp3d_ui_yellow );
    const int available = width - w - 3 * pad;
    draw_string( *font, renderer, geometry, utf8_truncate( remove_color_tags( work->title ) + " " +
                 work->remaining, available / font->width ), point( box.x + pad, box.y + pad ), fp3d_ui_white );
    if( work->progress ) {
        const SDL_Rect fill{ box.x + pad, box.y + box.h - 2 * pad,
                             static_cast<int>( available * *work->progress ), pad };
        SDL_SetRenderDrawColor( renderer.get(), 68, 158, 225, 255 );
        RenderFillRectPixels( renderer.get(), &fill );
    }
    fp3d_hud_hitboxes.push_back( { button, fp3d_hud::command::work_speed } );
    fp3d_hud::displayed_work_offer = work->speed_offer;
}

static void draw_classic_room_chat( const SDL_Rect &view )
{
    if( !fp3d_multiplayer::chat::active() || view.w < 100 || view.h < font->height * 4 ) {
        return;
    }
    const int rows = std::clamp( view.h / ( 3 * font->height ), 2, 6 );
    const int height = rows * font->height + 8;
    const SDL_Rect box{ view.x + 6, view.y + view.h - height - font->height * 2,
                        std::min( view.w - 12, 42 * font->width ), height };
    draw_room_chat( box, box, rows, 4, false, false );
}

using minimap_palette = std::unordered_map<std::string_view, std::optional<SDL_Color>>;

template<typename Id>
static std::optional<SDL_Color> minimap_color( minimap_palette &colors, const std::string &name )
{
    auto [it, inserted] = colors.try_emplace( name );
    if( inserted ) {
        const Id id( name );
        if( id.is_valid() ) {
            it->second = curses_color_to_SDL( id->color() );
        }
    }
    return it->second;
}

static void draw_fp3d_hud( const fp3d_multiplayer::peer_view *peer,
                           fp3d_hud_layout::preview *preview, const fp3d_hud_layout::layout *draft )
{
    using fp3d_hud_layout::panel;
    if( !preview ) {
        fp3d_hud_hitboxes.clear();
        fp3d_hud::displayed_work_offer = 0;
        chat_history_rect = {};
        chat_latest_rect = {};
    }
    if( !font ) { return; }
    const bool realtime = peer || ( g && get_creature_tracker().continuous_projection() );
    if( !peer && ( ( realtime && fp3d_compositor::panel_input_active() ) ||
                   fp3d_compositor::hud_lines().empty() ) ) {
        // Classic 2D has no floating hotbar. Keep the same selector at the lower map edge.
        if( !preview && g && !fp3d_compositor::uses_hud() && weapon_mode::input_allowed() &&
            !fp3d_multiplayer::peer_view::presented && !main_menu_demo_active ) {
            auto area = fp3d_compositor::viewport_pixels();
            if( area[2] <= 0 || area[3] <= 0 ) {
                area = {};
                SDL_GetCurrentRenderOutputSize( renderer.get(), &area[2], &area[3] );
            }
            const SDL_Rect view{ area[0], area[1], area[2], area[3] };
            const auto held = get_avatar().get_wielded_item();
            SDL_BlendMode old_blend;
            SDL_GetRenderDrawBlendMode( renderer.get(), &old_blend );
            Uint8 red, green, blue, alpha;
            SDL_GetRenderDrawColor( renderer.get(), &red, &green, &blue, &alpha );
            SDL_SetRenderDrawBlendMode( renderer.get(), SDL_BLENDMODE_BLEND );
            draw_classic_room_chat( view );
            if( realtime ) {
                draw_classic_work( view, fp3d_multiplayer::admission_server::local_activity() );
            }
            weapon_wheel.draw( view, {},
                               held ? held->typeId().str() : "",
                               weapon_mode::selected( get_avatar() ), nullptr, realtime );
            SDL_SetRenderDrawColor( renderer.get(), red, green, blue, alpha );
            SDL_SetRenderDrawBlendMode( renderer.get(), old_blend );
        }
        return;
    }
    const auto &hud = peer ? peer->hud : fp3d_compositor::hud_data();
    auto area = fp3d_compositor::viewport_pixels();
    if( preview ) {
        area = { 0, 0, preview->area.w, preview->area.h };
    } else if( peer ) {
        area = {};
        SDL_GetCurrentRenderOutputSize( renderer.get(), &area[2], &area[3] );
    }
    if( area[2] <= font->width * 4 || area[3] <= font->height * 4 ) { return; }
    const auto &positions = draft ? *draft : fp3d_hud_layout::saved();
    const auto at_position = [&]( panel id, const SDL_Rect &fallback ) {
        auto box = positions.place( id, { fallback.x, fallback.y, fallback.w, fallback.h },
                                    { area[0], area[1], area[2], area[3] } );
        if( positions.sizes[static_cast<int>( id )] ) {
            box.w = std::min( box.w, area[2] );
            box.h = std::min( box.h, area[3] );
            box.x = std::clamp( box.x, area[0], area[0] + area[2] - box.w );
            box.y = std::clamp( box.y, area[1], area[1] + area[3] - box.h );
        }
        if( preview && box.w > 0 && box.h > 0 ) {
            preview->widgets.push_back( { id, box } );
        }
        return SDL_Rect{ box.x, box.y, box.w, box.h };
    };
    const auto visible_panel = [&]( const char *option ) {
        return preview || get_option<bool>( option );
    };
    constexpr unsigned char fp3d_ui_yellow = 11; // YELLOW in data/raw/colors.json
    constexpr unsigned char fp3d_ui_white = 15; // WHITE in data/raw/colors.json
    constexpr unsigned char fp3d_ui_warning = 9;
    static unsigned icon_revision = 0;
    static std::unordered_map<std::string, SDL_Texture_Ptr> hotbar_icons;
    static std::unordered_map<std::string, SDL_Texture_Ptr> effect_icons;
    static SDL_Texture_Ptr status_icons;
    static bool status_icons_load_attempted = false;
    if( icon_revision != fp3d_materials::revision() ) {
        hotbar_icons.clear();
        effect_icons.clear();
        status_icons.reset();
        status_icons_load_attempted = false;
        icon_revision = fp3d_materials::revision();
    }
    if( !preview && realtime && fp3d_compositor::view_3d() && !fp3d_compositor::overhead() ) {
        const auto self = peer ? ( peer->players.empty() ? 0 : peer->players.front().id ) :
                          get_avatar().realtime_entity_id();
        if( fp3d_player_hit::active( self ) ) {
            auto icon = effect_icons.find( "animation_hit" );
            if( icon == effect_icons.end() ) {
                icon = effect_icons.emplace( "animation_hit", fp3d_materials::tileset_icon( "animation_hit" ) ).first;
            }
            if( icon->second ) {
                const int size = std::clamp( area[3] / 10, 32, 128 );
                const SDL_Rect dest{ area[0] + ( area[2] - size ) / 2, area[1] + area[3] / 2 + size / 3,
                                     size, size };
                RenderTexturePixels( renderer.get(), icon->second.get(), nullptr, &dest );
            }
        }
    }
    const bool was_clipped = SDL_RenderClipEnabled( renderer.get() );
    SDL_Rect previous_clip;
    SDL_GetRenderClipRect( renderer.get(), &previous_clip );
    const SDL_Rect clip{ area[0], area[1], area[2], area[3] };
    SDL_SetRenderClipRect( renderer.get(), &clip );
    SDL_BlendMode blend;
    SDL_GetRenderDrawBlendMode( renderer.get(), &blend );
    Uint8 r, green, b, a;
    SDL_GetRenderDrawColor( renderer.get(), &r, &green, &b, &a );
    SDL_SetRenderDrawBlendMode( renderer.get(), SDL_BLENDMODE_BLEND );
    SDL_SetRenderDrawColor( renderer.get(), 10, 16, 22, 200 );
    // Native scrolling combat text is the sole source of floating damage labels.
    // Guests project the same events locally through caption_lines below.
    if( peer ) {
        // Peer scenes skip the local hand/reticle pass. Use the same HUD
        // surface and aim anchor as the guest's reticle, even after release.
        const SDL_FRect frame{ 0, 0, static_cast<float>( area[2] ), static_cast<float>( area[3] ) };
        const auto marker_now = SDL_GetTicks();
        const bool live_3d = !preview && fp3d_compositor::peer_world() && !peer->death_tick;
        if( live_3d ) {
            fp3d_hit_marker::begin_frame( true, marker_now );
        }
        if( live_3d && fp3d_hit_marker::opacity( marker_now ) > 0.f ) {
            float x = frame.w * .5f;
            float y = frame.h * .5f;
            if( fp3d_compositor::overhead() ) {
                if( peer->aim_anchor ) {
                    x = peer->aim_anchor->first;
                    y = peer->aim_anchor->second;
                } else {
                    SDL_GetMouseState( &x, &y );
                    SDL_RenderCoordinatesFromWindow( renderer.get(), x, y, &x, &y );
                }
            }
            fp3d_hit_marker::draw( renderer.get(), frame, x, y, marker_now );
        } else if( peer->aim_anchor && ( fp3d_abilities::aimed_mutation || fp3d_spell_mode::selected || peer->steadiness || modern_reach::active() ) ) {
            fp3d_aim_reticle::draw( renderer.get(), frame, fp3d_abilities::aimed_mutation || fp3d_spell_mode::selected || modern_reach::active() ? 1.f : peer->steadiness,
                                    SDL_FPoint{ peer->aim_anchor->first, peer->aim_anchor->second } );
        }
        if( !preview && !peer->death_tick && peer->aim_anchor ) {
            draw_realtime_range_label( clip, peer->aim_anchor->first, peer->aim_anchor->second,
                                       peer->displayed_aim_range );
        }
        for( const auto &bar : peer->remote_bars ) {
            fp3d_attack_bar::draw( renderer.get(), frame, bar.x, bar.y, bar.scale, bar.progress );
        }
        if( peer->attack_anchor && peer->attack_progress ) {
            fp3d_attack_bar::draw( renderer.get(), frame, peer->attack_anchor->first,
                                   peer->attack_anchor->second, peer->attack_scale, peer->attack_progress );
        }
        for( const auto &line : peer->caption_lines ) {
            const int first = utf8_width( line.first ) * font->width;
            const int second = utf8_width( line.second ) * font->width;
            const int left = line.center.x - ( 1 - line.align ) * ( first + second ) / 2;
            draw_fp3d_overlay_text( line.first, point( left + first / 2, line.center.y ), line.primary );
            if( second ) {
                draw_fp3d_overlay_text( line.second, point( left + first + second / 2, line.center.y ),
                                        line.secondary );
            }
        }
    }

    if( peer && !preview && !fp3d_compositor::uses_hud() ) {
        // Guests have no local avatar. Only draw the observer's replicated data.
        const int width = std::min( 44 * font->width, area[2] / 3 );
        const int columns = std::max( 1, width / font->width - 2 );
        SDL_Rect box{ get_option<std::string>( "SIDEBAR_POSITION" ) == "left" ?
                      area[0] : area[0] + area[2] - width, area[1], width, area[3] };
        fp3d_hud_hitboxes.push_back( { box, std::nullopt, false } );
        SDL_SetRenderClipRect( renderer.get(), &box );
        SDL_SetRenderDrawColor( renderer.get(), 0, 0, 0, 255 );
        RenderFillRectPixels( renderer.get(), &box );
        int y = box.y + font->height / 2;
        const auto line = [&]( const std::string &text, nc_color color ) {
            if( text.empty() || y + font->height > box.y + box.h ) {
                return;
            }
            const auto &pair = cata_cursesport::colorpairs[color.to_color_pair_index()];
            const int fg = ( pair.FG ? pair.FG : pair.BG ) +
                           ( color.is_bold() ? color_loader<SDL_Color>::COLOR_NAMES_COUNT / 2 : 0 );
            draw_string( *font, renderer, geometry, utf8_truncate( text, columns ),
                         point( box.x + font->width, y ), fg );
            y += font->height;
        };
        line( hud.day_time, c_white );
        line( hud.temperature, c_light_gray );
        line( hud.movement_mode + "  " + hud.nearby_sound, c_light_green );
        line( hud.weapon_status, hud.weapon_empty ? c_light_red : c_white );
        for( const auto &part : hud.body_regions ) {
            line( part.label + "  " + std::to_string( part.current ) + "/" +
                  std::to_string( part.maximum ), part.color );
        }
        for( const auto &entry : hud.status_entries ) {
            line( entry.label + "  " + entry.value, c_light_gray );
        }
        for( const auto &warning : fp3d_hud::warning_rows( hud, columns ) ) {
            line( warning, c_light_red );
        }
        if( peer->work ) {
            line( remove_color_tags( peer->work->title ) + " " + peer->work->remaining, c_yellow );
        }
        if( hud.driving ) {
            for( const auto &status : hud.driving->status ) {
                line( status, c_light_green );
            }
        }
        line( hud.mission, c_yellow );
        if( !peer->players.empty() ) {
            const auto &self = peer->players.front();
            std::map<direction, int> threats;
            for( const auto &entry : peer->creatures ) {
                const auto &actor = entry.second;
                if( actor.attitude == "hostile" && peer->creature_sprite_visible( actor ) ) {
                    ++threats[direction_from( tripoint( static_cast<int>( std::round( actor.x - self.x ) ),
                                                        static_cast<int>( std::round( actor.y - self.y ) ),
                                                        actor.z - self.z ) )];
                }
            }
            if( !threats.empty() ) {
                std::string compass = fp3d_ui::text( "Hostiles", "敌对生物" );
                for( const auto &[dir, total] : threats ) {
                    compass += "  " + direction_name_short( dir ) + std::to_string( total );
                }
                line( compass, c_light_red );
            }
        }
        for( const auto &row : hud.expanded ) {
            if( y + 5 * font->height > box.y + box.h ) {
                break;
            }
            line( row, c_light_gray );
        }
        for( const auto &effect : hud.effect_icons ) {
            if( y + 5 * font->height > box.y + box.h ) {
                break;
            }
            line( effect.label, effect.is_hostile_alert() ? c_light_red : c_yellow );
        }
        if( peer->inspection && !peer->menu ) {
            for( const auto &detail : peer->inspection->lines ) {
                if( y + 4 * font->height > box.y + box.h ) {
                    break;
                }
                line( detail.text, detail.color );
            }
        }
        y += font->height / 2;
        const int rows = ( box.y + box.h - y ) / font->height;
        if( rows > 0 ) {
            for( const auto &msg : fp3d_hud::message_rows( hud.messages, columns, rows ) ) {
                line( msg.text, msg.color );
            }
        }
        SDL_SetRenderClipRect( renderer.get(), was_clipped ? &previous_clip : nullptr );
        // Match the classic local lower-left fallback, avoiding the text sidebar.
        const int map_x = box.x == area[0] ? box.x + box.w : area[0];
        const SDL_Rect map_view{ map_x, area[1], area[2] - box.w, area[3] };
        draw_classic_room_chat( map_view );
        if( !preview ) {
            draw_classic_work( map_view, peer->work );
        }
        weapon_wheel.draw( map_view, {}, hud.held_item_icon.id, hud.weapon_mode, peer, realtime );
        SDL_SetRenderDrawColor( renderer.get(), r, green, b, a );
        SDL_SetRenderDrawBlendMode( renderer.get(), blend );
        return;
    }

    const int pad = std::max( 6, font->width / 2 );
    const int left_width = std::max( 15 * font->width, area[2] / 4 );
    const int right_width = std::max( 18 * font->width, area[2] / 4 );
    const int top = area[1] + pad;
    const int bottom = area[1] + area[3] - pad;
    const int slot_size = std::clamp( area[2] / 12, 40, 64 );
    const int slot_gap = std::max( 4, pad / 2 );
    const int hotbar_width = slot_size * 8 + slot_gap * 7;
    const int held_gap = slot_gap * 2;
    const int hotbar_total_width = hotbar_width + slot_size + held_gap;
    const int hotbar_x = area[0] + ( area[2] - hotbar_total_width ) / 2;
    const int hotbar_y = bottom - slot_size;
    const int panel_h = font->height * 6 + 2 * pad;
    const auto warnings = fp3d_hud::warning_rows( hud, ( left_width - 2 * pad ) / font->width );
    const int status_header_rows = 1 + !hud.weapon_status.empty() + static_cast<int>( warnings.size() );
    const int status_height = 2 * pad + font->height *
                              ( status_header_rows + static_cast<int>( hud.status_entries.size() ) );
    const int status_y = hotbar_y - status_height - pad;
    const int health_preferred_height = std::max( 180, font->height * 6 + 2 * pad );
    const int mini = std::min( { 26 * font->width, area[2] / 3, area[3] / 2,
                                 std::max( 1, status_y - top - health_preferred_height - 2 * pad ) } );
    const int effect_row_height = std::max( 22, font->height + 3 );
    const int effect_available = std::max( 0, status_y - top - mini - 3 * pad - 90 );
    const int max_effect_rows = effect_available / effect_row_height;
    const int effect_count = std::min( static_cast<int>( hud.effect_icons.size() ), max_effect_rows );
    const int effect_height = effect_count * effect_row_height;
    const int health_height = std::min( health_preferred_height,
                                       std::max( 90, status_y - top - mini - 2 * pad - effect_height ) );
    // One reusable transparent layer scales text, icons and borders together.
    static SDL_Texture_Ptr panel_layer;
    static int layer_width = 0;
    static int layer_height = 0;
    int output_width = 0;
    int output_height = 0;
    SDL_GetCurrentRenderOutputSize( renderer.get(), &output_width, &output_height );
    if( !panel_layer || layer_width != output_width || layer_height != output_height ) {
        panel_layer.reset( SDL_CreateTexture( renderer.get(), SDL_PIXELFORMAT_ARGB8888,
                                             SDL_TEXTUREACCESS_TARGET, output_width, output_height ) );
        layer_width = output_width;
        layer_height = output_height;
        if( panel_layer ) {
            // Drawing onto a cleared, transparent target already multiplies RGB by
            // alpha. Don't darken panels a second time when moved or resized.
            if( !SDL_SetTextureBlendMode( panel_layer.get(), SDL_BLENDMODE_BLEND_PREMULTIPLIED ) ) {
                SDL_SetTextureBlendMode( panel_layer.get(), SDL_BLENDMODE_BLEND );
            }
            SDL_SetTextureScaleMode( panel_layer.get(), SDL_SCALEMODE_LINEAR );
        }
    }
    if( !panel_layer ) {
        SDL_SetRenderClipRect( renderer.get(), was_clipped ? &previous_clip : nullptr );
        SDL_SetRenderDrawColor( renderer.get(), r, green, b, a );
        SDL_SetRenderDrawBlendMode( renderer.get(), blend );
        return;
    }
    SDL_Texture *const hud_target = SDL_GetRenderTarget( renderer.get() );
    SDL_Rect hud_viewport;
    const bool hud_viewport_set = SDL_RenderViewportSet( renderer.get() );
    SDL_GetRenderViewport( renderer.get(), &hud_viewport );
    float hud_scale_x = 1.0f;
    float hud_scale_y = 1.0f;
    SDL_GetRenderScale( renderer.get(), &hud_scale_x, &hud_scale_y );
    SDL_Rect panel_source{};
    bool panel_scaled = false;
    fp3d_regression::turn_probe panel_probe( "hud_panel_layout" );
    int panel_index = 0;
    const char *const panel_names[] = { "hud_map", "hud_body", "hud_effects", "hud_compass",
                                      "hud_hotbar", "hud_status", "hud_log", "hud_mission",
                                      "hud_time", "hud_extra" };
    const auto scaled_size = [&]( int width, int height, int percent ) {
        const float requested = percent / 100.0f;
        const float scale = std::min( { requested, ( area[2] - 2.0f * pad ) / width,
                                       ( area[3] - 2.0f * pad ) / height } );
        return point( std::max( 1, static_cast<int>( std::round( width * scale ) ) ),
                      std::max( 1, static_cast<int>( std::round( height * scale ) ) ) );
    };
    const auto panel_size = [&]( int width, int height, panel id ) {
        return scaled_size( width, height, positions.scale( id ) );
    };
    SDL_Rect panel_destination{};
    const auto begin_panel = [&]( panel id, const SDL_Rect &source, const SDL_Rect &fallback,
                                  bool inspection = false, bool add_hitbox = true ) {
        panel_destination = at_position( id, fallback );
        const auto &destination = panel_destination;
        panel_probe.stage( "hud_target_switch" );
        if( !preview && add_hitbox ) {
            fp3d_hud_hitboxes.push_back( { destination, std::nullopt, inspection } );
        }
        panel_source = source;
        panel_scaled = source.x != destination.x || source.y != destination.y ||
                       source.w != destination.w || source.h != destination.h;
        if( !panel_scaled ) {
            SDL_SetRenderClipRect( renderer.get(), &source );
            panel_probe.stage( panel_names[std::min( panel_index++, 9 )] );
            return;
        }
        SDL_SetRenderTarget( renderer.get(), panel_layer.get() );
        SDL_SetRenderViewport( renderer.get(), nullptr );
        SDL_SetRenderScale( renderer.get(), hud_scale_x, hud_scale_y );
        SDL_SetRenderClipRect( renderer.get(), &source );
        SDL_SetRenderDrawBlendMode( renderer.get(), SDL_BLENDMODE_NONE );
        SDL_SetRenderDrawColor( renderer.get(), 0, 0, 0, 0 );
        RenderFillRectPixels( renderer.get(), &source );
        SDL_SetRenderDrawBlendMode( renderer.get(), SDL_BLENDMODE_BLEND );
        panel_probe.stage( panel_names[std::min( panel_index++, 9 )] );
    };
    const auto add_hud_button = [&]( const SDL_Rect &source, const SDL_Rect &button,
                                    fp3d_hud::command command ) {
        if( preview ) {
            return;
        }
        const auto &destination = panel_destination;
        const auto x = [&]( int value ) {
            return destination.x + ( value - source.x ) * destination.w / source.w;
        };
        const auto y = [&]( int value ) {
            return destination.y + ( value - source.y ) * destination.h / source.h;
        };
        fp3d_hud_hitboxes.push_back( { { x( button.x ), y( button.y ),
                                        x( button.x + button.w ) - x( button.x ),
                                        y( button.y + button.h ) - y( button.y ) }, command } );
    };
    const auto hud_button = [&]( const SDL_Rect &source, const SDL_Rect &button, const std::string &label,
                                 fp3d_hud::command command, bool enabled = true ) {
        hud_paint::control( button, enabled );
        const int x = button.x + ( button.w - utf8_width( label ) * font->width ) / 2;
        const int y = button.y + ( button.h - font->height ) / 2;
        hud_paint::label( label, point( x, y ), enabled ? fp3d_ui_white : 8 );
        if( enabled ) { add_hud_button( source, button, command ); }
    };
    const auto fit_panel = []( point size, int width, int height ) {
        if( width <= 0 || height <= 0 ) { return point::zero; }
        const float scale = std::min( { 1.f, width / static_cast<float>( size.x ),
                                       height / static_cast<float>( size.y ) } );
        return point( std::max( 1, static_cast<int>( size.x * scale ) ),
                      std::max( 1, static_cast<int>( size.y * scale ) ) );
    };
    const auto end_panel = [&]() {
        const auto &destination = panel_destination;
        panel_probe.stage( "hud_target_composite" );
        if( !panel_scaled ) {
            SDL_SetRenderClipRect( renderer.get(), &clip );
            return;
        }
        SDL_SetRenderTarget( renderer.get(), hud_target );
        SDL_SetRenderViewport( renderer.get(), hud_viewport_set ? &hud_viewport : nullptr );
        SDL_SetRenderScale( renderer.get(), hud_scale_x, hud_scale_y );
        SDL_SetRenderClipRect( renderer.get(), &clip );
        RenderTexturePixels( renderer.get(), panel_layer.get(), &panel_source, &destination );
    };
    const auto component_rect = [&]( panel id, const SDL_Rect &source ) {
        const point size = panel_size( source.w, source.h, id );
        return SDL_Rect{ std::clamp( source.x, clip.x, clip.x + clip.w - size.x ),
                         std::clamp( source.y, clip.y, clip.y + clip.h - size.y ), size.x, size.y };
    };
    auto prompt = peer ? ( peer->inspection && !peer->menu ? peer->inspection->prompt : std::string() ) :
                  fp3d_compositor::interaction_prompt();
    if( !prompt.empty() ) {
        if( realtime && !peer && fp3d_compositor::view_3d() &&
            !fp3d_interaction::direction_selection_pending() ) {
            prompt += fp3d_ui::text( " · Hold for context menu", " · 长按打开智能菜单" );
        }
        prompt = utf8_truncate( prompt, std::max( 1, ( clip.w - 12 ) / font->width ) );
        const int w = utf8_width( prompt ) * font->width + 12;
        const int y = area[1] + ( preview ? area[3] * 2 / 5 : area[3] / 2 + font->height );
        const SDL_Rect hint{area[0] + ( area[2] - w ) / 2, y - 3, w, font->height + 6};
        begin_panel( panel::interaction, hint, component_rect( panel::interaction, hint ), false, false );
        hud_paint::surface( hint, false );
        hud_paint::label( prompt, point( hint.x + 6, hint.y + 3 ), fp3d_ui_white );
        end_panel();
    }
    const point hotbar_size = scaled_size( hotbar_total_width, slot_size, get_option<int>( "FP3D_HUD_HOTBAR_SCALE" ) );
    const SDL_Rect hotbar_dest{ area[0] + ( area[2] - hotbar_size.x ) / 2,
                               bottom - hotbar_size.y, hotbar_size.x, hotbar_size.y };

    const point status_size = panel_size( left_width, status_height, panel::status );
    const SDL_Rect status_dest{ area[0] + pad, hotbar_dest.y - pad - status_size.y,
                               status_size.x, status_size.y };
    const point map_size = panel_size( mini, mini, panel::minimap );
    const SDL_Rect map_dest{ area[0] + pad, top, map_size.x, map_size.y };
    SDL_Rect map_box{ area[0] + pad, top, mini, mini };
    if( visible_panel( "FP3D_HUD_MAP_VISIBLE" ) ) {
        begin_panel( panel::minimap, map_box, map_dest );
        hud_paint::surface( map_box );
        if( peer && !peer->players.empty() ) {
            const auto &me = peer->players.front();
            const int span = preview ? 27 : 2 * MAX_VIEW_DISTANCE + 1;
            const int scale = std::max( 1, std::min( map_box.w, map_box.h ) / span );
            std::unordered_map<unsigned, std::vector<SDL_FRect>> batches;
            // Resolve each registry id once for this draw. The views refer to
            // strings owned by the read-only map and never outlive the frame.
            minimap_palette ground;
            minimap_palette objects;
            for( const auto &[pos, cell] : peer->terrain.cells ) {
                const int x = pos.first - static_cast<int>( std::floor( me.x ) );
                const int y = pos.second - static_cast<int>( std::floor( me.y ) );
                if( ( std::abs( x ) + 1 ) * scale > map_box.w / 2 ||
                    ( std::abs( y ) + 1 ) * scale > map_box.h / 2 ) { continue; }
                SDL_Rect pixel{ map_box.x + map_box.w / 2 + x * scale,
                                map_box.y + map_box.h / 2 + y * scale, scale, scale };
                const auto base = minimap_color<ter_str_id>( ground, cell.first );
                if( !base ) {
                    continue;
                }
                auto color = cell.second.empty() ? *base :
                             minimap_color<furn_str_id>( objects, cell.second ).value_or( *base );
                if( cell.remembered ) {
                    color = adjust_color_brightness( color_pixel_grayscale( color ), 40 );
                }
                const unsigned rgb = !x && !y ? 0xffdc50u : ( color.r << 16 ) | ( color.g << 8 ) | color.b;
                batches[rgb].push_back( { float( pixel.x ), float( pixel.y ), float( scale ), float( scale ) } );
            }
            for( const auto &[rgb, pixels] : batches ) {
                SDL_SetRenderDrawColor( renderer.get(), rgb >> 16, ( rgb >> 8 ) & 255, rgb & 255, 255 );
                SDL_RenderFillRects( renderer.get(), pixels.data(), static_cast<int>( pixels.size() ) );
            }
        } else if( tilecontext && g ) {
            // QA: the minimap re-renders native tiles into the display buffer every
            // frame; keep it separately measurable from the rest of the panels.
            const Uint64 fp3d_minimap_started = SDL_GetPerformanceCounter();
            // The minimap may render a smaller clipped texture when scale-to-fit is disabled.
            // Clear the whole source area first so uncovered pixels do not copy the 3D scene.
            SDL_SetRenderTarget( renderer.get(), display_buffer.get() );
            SDL_SetRenderDrawColor( renderer.get(), 0, 0, 0, 255 );
            RenderFillRectPixels( renderer.get(), &map_box );
            // Native minimap drawing selects its own cache targets and then the
            // display buffer; selecting the HUD target here would submit no drawing.
            tilecontext->draw_minimap( point( map_box.x, map_box.y ),
                                       tripoint_bub_ms( get_avatar().pos_bub( get_map() ).xy(), g->ter_view_p.z() ),
                                       map_box.w, map_box.h );
            // The vanilla minimap restores the game display buffer as its render target.
            // HUD drawing runs after the buffer has already been copied to the window.
            SDL_SetRenderTarget( renderer.get(), panel_scaled ? panel_layer.get() : hud_target );
            SDL_SetRenderClipRect( renderer.get(), &map_box );
            if( display_buffer ) {
                RenderTexturePixels( renderer.get(), display_buffer.get(), &map_box, &map_box );
            }
            hud_paint::color( world_panel_style::divider );
            RenderRectPixels( renderer.get(), &map_box );
            fp3d_regression::stage_sample( "hud_minimap",
                                           ( SDL_GetPerformanceCounter() - fp3d_minimap_started ) * 1000.0 /
                                           SDL_GetPerformanceFrequency() );
        }

        end_panel();
    }
    const int body_y = map_box.y + map_box.h + pad;
    const SDL_Rect body_box{ map_box.x, body_y, mini, health_height };
    const point body_size = panel_size( mini, health_height, panel::health );
    const SDL_Rect body_dest{ map_dest.x, map_dest.y + map_dest.h + pad, body_size.x, body_size.y };
    if( visible_panel( "FP3D_HUD_BODY_VISIBLE" ) ) {
        begin_panel( panel::health, body_box, body_dest );
        draw_fp3d_body_health( hud, body_box, pad );
        end_panel();
    }
    const SDL_Rect effects_box{ map_box.x, body_y + health_height, mini,
                               std::max( effect_row_height, effect_height ) };
    const point effects_size = panel_size( effects_box.w, effects_box.h, panel::effects );
    const int after_body = body_dest.y + body_dest.h;
    SDL_Rect latency_bounds{};
    if( peer ) {
        const std::string latency = fp3d_ui::text( "Latency ", "延迟 " ) +
                                    std::to_string( peer->ping ) + " ms";
        const SDL_Rect source{ area[0] + pad, top, utf8_width( latency ) * font->width + 2 * pad, font->height };
        SDL_Rect destination{ body_dest.x, after_body, source.w, source.h };
        begin_panel( panel::latency, source, component_rect( panel::latency, destination ), false, false );
        latency_bounds = panel_destination;
        hud_paint::surface( source, false, hud_paint::log_alpha );
        hud_paint::label( latency, point( source.x + pad, source.y ), fp3d_ui_yellow );
        end_panel();
    }
    const SDL_Rect effects_dest{ body_dest.x, after_body + ( peer ? font->height + pad : 0 ),
                                 effects_size.x, effects_size.y };
    if( visible_panel( "FP3D_HUD_EFFECTS_VISIBLE" ) ) {
        begin_panel( panel::effects, effects_box, effects_dest );
        int effect_y = body_y + health_height;
        for( const auto &effect : hud.effect_icons ) {
            if( effect_y + effect_row_height > status_y - pad ) {
                break;
            }
            const bool alert = effect.is_hostile_alert();
            SDL_Texture *icon = nullptr;
            if( !alert ) {
                auto cached = effect_icons.find( effect.tile_id );
                if( cached == effect_icons.end() ) {
                    cached = effect_icons.emplace( effect.tile_id,
                                                   fp3d_materials::hud_effect_icon( effect.tile_id ) ).first;
                }
                icon = cached->second.get();
            }
            if( !alert && !icon && !preview && effect.tile_id != "overlay_effect_stunned" &&
                effect.tile_id != "overlay_effect_downed" && effect.tile_id != "overlay_effect_disarmed" ) {
                continue;
            }
            const int size = std::min( font->height, std::max( 0, mini - 2 * pad ) );
            const SDL_Rect dest{ map_box.x + pad, effect_y, size, size };
            hud_paint::surface( { effects_box.x, effect_y, effects_box.w, effect_row_height },
                                false, hud_paint::log_alpha );
            if( alert ) {
                hud_paint::label( "!", point( dest.x + ( size - font->width ) / 2, effect_y ),
                                  fp3d_ui_warning );
            } else if( icon ) {
                RenderTexturePixels( renderer.get(), icon, nullptr, &dest );
            } else {
                SDL_SetRenderDrawColor( renderer.get(), 198, 58, 61, 255 );
                RenderFillRectPixels( renderer.get(), &dest );
            }
            const int available = std::max( 0, mini - size - 3 * pad );
            if( available >= font->width ) {
                hud_paint::label(
                    utf8_truncate( effect.label, available / font->width ),
                    point( dest.x + size + pad, effect_y ), alert ? fp3d_ui_warning : fp3d_ui_white );
            }
            effect_y += effect_row_height;
        }

        end_panel();
    }
    const int compass_width = std::clamp( area[2] / 3, 1, 60 * font->width );
    const int time_width = std::max( 1, std::min( area[2] - 2 * pad, 34 * font->width ) );
    const int compass_x = area[0] + ( area[2] - compass_width ) / 2;
    const bool has_missions = std::any_of( hud.map_markers.begin(), hud.map_markers.end(),
    []( const fp3d_hud::data::map_marker &marker ) {
        return marker.mission_icon != '\0';
    } );
    SDL_Rect compass_box{ compass_x, top, compass_width,
                          font->height * ( has_missions ? 5 : 3 ) + 2 * pad };
    const point compass_size = fit_panel( panel_size( compass_box.w, compass_box.h,
                                         panel::compass ), area[2] - 2 * pad, area[3] );
    const SDL_Rect compass_dest{ area[0] + ( area[2] - compass_size.x ) / 2, top,
                                compass_size.x, compass_size.y };
    if( visible_panel( "FP3D_HUD_COMPASS_VISIBLE" ) ) {
        begin_panel( panel::compass, compass_box, compass_dest );
        hud_paint::surface( compass_box );
        const float heading = std::fmod( fp3d_compositor::heading() + 360.0f, 360.0f );
        const int tick = static_cast<int>( std::round( heading / 45.0f ) ) % 8;
        const char *directions[] = { "N", "NE", "E", "SE", "S", "SW", "W", "NW" };
        const std::string compass = std::string( directions[tick] ) + "  " +
                                    std::to_string( static_cast<int>( heading ) ) + fp3d_ui::text( " deg", "°" );
        hud_paint::label( compass, point( compass_x + pad, top + pad ), fp3d_ui_yellow );
        for( int bearing = 0; bearing < 360; bearing += 15 ) {
            const float delta = std::remainder( static_cast<float>( bearing ) - heading, 360.0f );
            if( std::abs( delta ) > 42.0f ) {
                continue;
            }
            const int x = compass_x + compass_width / 2 + static_cast<int>( delta / 84.0f * compass_width );
            const int y0 = top + font->height + pad;
            const int y1 = y0 + ( bearing % 45 == 0 ? pad : std::max( 2, pad / 2 ) );
            hud_paint::color( world_panel_style::accent, 195 );
            SDL_RenderLine( renderer.get(), x, y0, x, y1 );
            if( bearing % 45 == 0 ) {
                const std::string direction = directions[( bearing / 45 ) % 8];
                const int direction_width = utf8_width( direction ) * font->width;
                const int label_margin = std::max( pad, font->width / 2 );
                const int direction_x = std::clamp( x - direction_width / 2, compass_x + label_margin,
                                                    compass_x + compass_width - label_margin - direction_width );
                hud_paint::label( direction, point( direction_x, y1 ), fp3d_ui_white );
            }
        }
        hud_paint::color( world_panel_style::accent );
        SDL_RenderLine( renderer.get(), compass_x + compass_width / 2, top + font->height + pad,
                        compass_x + compass_width / 2, top + compass_box.h - 2 );
        // Colored X symbols show the bearings of saved overmap notes. A marker
        // outside the visible 84-degree compass arc stays pinned at the relevant edge.
        // The nearest six markers are shown to prevent a crowded compass.
        std::array<std::vector<int>, 2> mission_lanes;
        const int badge_w = font->width + 6;
        const int min_x = compass_x + pad + badge_w / 2;
        const int max_x = compass_x + compass_width - pad - ( badge_w + 1 ) / 2;
        for( const auto &marker : hud.map_markers ) {
            const float delta = marker.mission_icon && marker.distance == 0 ? 0.f :
                                std::remainder( marker.heading - heading, 360.0f );
            if( marker.mission_icon ) {
                if( min_x > max_x ) {
                    continue;
                }
                const int anchor = std::clamp( compass_x + compass_width / 2 +
                                               static_cast<int>( delta / 84.f * compass_width ), min_x, max_x );
                const int step = delta > 0 ? -badge_w - 2 : badge_w + 2;
                bool drawn = false;
                for( int n = 0; n < 4 && !drawn; ++n ) {
                    const int x = anchor + step * n;
                    if( x < min_x || x > max_x ) {
                        break;
                    }
                    for( size_t lane = 0; lane < mission_lanes.size(); ++lane ) {
                        auto &used = mission_lanes[lane];
                        if( std::any_of( used.begin(), used.end(), [&]( int other ) {
                        return std::abs( other - x ) < badge_w + 2;
                        } ) ) {
                            continue;
                        }
                        used.push_back( x );
                        const int y = top + pad + ( 3 + static_cast<int>( lane ) ) * font->height;
                        SDL_Rect badge{ x - badge_w / 2, y, badge_w, font->height };
                        hud_paint::color( world_panel_style::inset );
                        RenderFillRectPixels( renderer.get(), &badge );
                        SDL_SetRenderDrawColor( renderer.get(), marker.red, marker.green, marker.blue, 255 );
                        RenderRectPixels( renderer.get(), &badge );
                        if( marker.tracked ) {
                            SDL_RenderLine( renderer.get(), badge.x + 1, y + 1,
                                            badge.x + badge.w - 2, y + 1 );
                        }
                        hud_paint::label( std::string( 1, marker.mission_icon ),
                                          point( x - font->width / 2, y ), fp3d_ui_white );
                        drawn = true;
                        break;
                    }
                }
                continue;
            }
            const float clipped_delta = std::clamp( delta, -41.0f, 41.0f );
            const int marker_x = compass_x + compass_width / 2 +
                                 static_cast<int>( clipped_delta / 84.0f * compass_width );
            const int marker_y = top + pad + 3 * font->height - 6;
            const int arm = std::max( 3, pad / 2 );
            SDL_SetRenderDrawColor( renderer.get(), 5, 5, 5, 255 );
            for( int extra = -1; extra <= 1; ++extra ) {
                SDL_RenderLine( renderer.get(), marker_x - arm, marker_y - arm + extra,
                                    marker_x + arm, marker_y + arm + extra );
                SDL_RenderLine( renderer.get(), marker_x - arm, marker_y + arm + extra,
                                    marker_x + arm, marker_y - arm + extra );
            }
            SDL_SetRenderDrawColor( renderer.get(), marker.red, marker.green, marker.blue, 255 );
            SDL_RenderLine( renderer.get(), marker_x - arm, marker_y - arm,
                                marker_x + arm, marker_y + arm );
            SDL_RenderLine( renderer.get(), marker_x - arm, marker_y + arm,
                                marker_x + arm, marker_y - arm );
        }

        end_panel();
    }
    SDL_Rect weapon_anchor = hotbar_dest;
    SDL_Rect held_rect{};
    if( visible_panel( "FP3D_HUD_HOTBAR_VISIBLE" ) ) {
        // Index -1 is display-only and independently placed from the shortcut row.
        const int held_width = hotbar_dest.w * slot_size / hotbar_total_width;
        const int row_offset = hotbar_dest.w * ( slot_size + held_gap ) / hotbar_total_width;
        const bool held_resized = positions.sizes[static_cast<int>( panel::held )] != 0;
        const bool hotbar_resized = positions.sizes[static_cast<int>( panel::hotbar )] != 0;
        const bool split = preview || held_resized || hotbar_resized ||
                           positions.custom( panel::held ) || positions.custom( panel::hotbar );
        if( !split ) {
            begin_panel( panel::hotbar, { hotbar_x, hotbar_y, hotbar_total_width, slot_size }, hotbar_dest );
        }
        for( int i = -1; i < 8; ++i ) {
            if( split && i == -1 ) {
                const SDL_Rect source{ hotbar_x, hotbar_y, slot_size, slot_size };
                const point size = panel_size( slot_size, slot_size, panel::held );
                begin_panel( panel::held, source, held_resized ?
                             SDL_Rect{ hotbar_dest.x, bottom - size.y, size.x, size.y } :
                             SDL_Rect{ hotbar_dest.x, hotbar_dest.y, held_width, hotbar_dest.h } );
            } else if( split && i == 0 ) {
                end_panel();
                const SDL_Rect source{ hotbar_x + slot_size + held_gap, hotbar_y, hotbar_width, slot_size };
                const point size = panel_size( hotbar_width, slot_size, panel::hotbar );
                begin_panel( panel::hotbar, source, hotbar_resized ?
                             SDL_Rect{ std::min( hotbar_dest.x + row_offset, clip.x + clip.w - size.x ),
                                       bottom - size.y, size.x, size.y } :
                             SDL_Rect{ hotbar_dest.x + row_offset, hotbar_dest.y,
                                       hotbar_dest.w - row_offset, hotbar_dest.h } );
            }
            const bool held = i == -1;
            if( held && split ) {
                held_rect = panel_destination;
            } else if( !held ) {
                weapon_anchor = panel_destination;
            }
            SDL_Rect slot{ hotbar_x + ( held ? 0 : slot_size + held_gap + i * ( slot_size + slot_gap ) ),
                           hotbar_y, slot_size, slot_size };
            const bool active_slot = !held && i == hud.active_slot;
            hud_paint::control( slot, active_slot, hud_paint::background_alpha( hud_paint::log_alpha ) );
            if( held || i < static_cast<int>( hud.hotbar_icons.size() ) ) {
                const auto &item = held ? hud.held_item_icon : hud.hotbar_icons[i];
                if( !item.id.empty() ) {
                    const std::string key = item.id + "\n" + item.variant;
                    auto icon = hotbar_icons.find( key );
                    if( icon == hotbar_icons.end() ) {
                        fp3d_snapshot::sprite image;
                        image.kind = fp3d_snapshot::sprite_kind::held_item;
                        image.id = item.id;
                        image.variant = item.variant;
                        icon = hotbar_icons.emplace( key, fp3d_materials::item_icon( image ) ).first;
                    }
                    if( icon->second ) {
                        const int icon_size = std::min( slot.w - 2 * pad, slot.h - 2 * pad );
                        const SDL_Rect destination{ slot.x + ( slot.w - icon_size ) / 2,
                                                    slot.y + ( slot.h - icon_size ) / 2, icon_size, icon_size };
                        RenderTexturePixels( renderer.get(), icon->second.get(), nullptr, &destination );
                    } else if( preview ) {
                        const std::string demo = held ? fp3d_ui::text( "Pry", "撬棍" ) :
                                                 i == 0 ? fp3d_ui::text( "Rock", "石头" ) :
                                                 fp3d_ui::text( "Light", "手电" );
                        const int demo_width = utf8_width( demo ) * font->width;
                        hud_paint::label( demo,
                                          point( slot.x + ( slot.w - demo_width ) / 2,
                                                 slot.y + slot.h - font->height - pad ), fp3d_ui_white );
                    }
                }
                if( !held ) {
                    hud_paint::label( std::to_string( i + 1 ),
                                      point( slot.x + pad / 2, slot.y + pad / 2 ),
                                      active_slot ? fp3d_ui_white : fp3d_ui_yellow );
                }
            }
        }

        end_panel();
    }
    SDL_Rect status_box{ area[0] + pad, status_y, left_width, status_height };
    if( visible_panel( "FP3D_HUD_STATUS_VISIBLE" ) ) {
        begin_panel( panel::status, status_box, status_dest );
        hud_paint::surface( status_box, true, hud_paint::log_alpha );
        hud_paint::label(
            utf8_truncate( hud.movement_mode, ( status_box.w - 2 * pad ) / font->width ),
            point( status_box.x + pad, status_box.y + pad ), fp3d_ui_white );
        const int available_columns = ( status_box.w - 2 * pad ) / font->width;
        if( !hud.nearby_sound.empty() ) {
            const int columns = utf8_width( hud.nearby_sound );
            if( columns + utf8_width( hud.movement_mode ) + 1 <= available_columns ) {
                hud_paint::label( hud.nearby_sound,
                                  point( status_box.x + status_box.w - pad - columns * font->width,
                                         status_box.y + pad ), fp3d_ui_yellow );
            }
        }
        int status_line = status_box.y + pad + font->height;
        for( const std::string &warning : warnings ) {
            hud_paint::label( warning, point( status_box.x + pad, status_line ), fp3d_ui_warning );
            status_line += font->height;
        }
        if( !hud.weapon_status.empty() ) {
            hud_paint::label( utf8_truncate( hud.weapon_status, available_columns ),
                              point( status_box.x + pad, status_line ),
                              hud.weapon_empty ? fp3d_ui_warning : fp3d_ui_yellow );
        }

        const int label_x = status_box.x + pad;
        int label_columns = 0;
        for( const auto &entry : hud.status_entries ) {
            label_columns = std::max( label_columns, utf8_width( entry.label ) );
        }
        const int bar_x = label_x + std::max( font->height, label_columns * font->width ) + font->width;
        const int right = status_box.x + status_box.w - pad;
        const int bar_h = std::max( 2, font->height / 3 );
        const int available = std::max( 0, right - bar_x );
        int value_columns = 0;
        for( const auto &entry : hud.status_entries ) {
            value_columns = std::max( value_columns, utf8_width( entry.value ) );
        }
        const int value_space = available >= ( value_columns + 8 ) * font->width ?
                                ( value_columns + 1 ) * font->width : 0;
        if( !status_icons_load_attempted && !hud.status_entries.empty() ) {
            status_icons.reset( fp3d_status_icons::load( renderer.get() ) );
            status_icons_load_attempted = true;
        }
        for( size_t i = 0; i < hud.status_entries.size(); ++i ) {
            const auto &entry = hud.status_entries[i];
            const int y = status_box.y + pad + font->height * ( static_cast<int>( i ) + status_header_rows );
            const bool mana = hud.mana && i + 1 == hud.status_entries.size();
            int cost = 0;
            if( mana ) {
                const auto &selected = fp3d_spell_mode::selected;
                if( !preview && selected && selected->wand.empty() && !fp3d_spell_mode::buttons.weapon &&
                    spell_id( selected->id ).is_valid() &&
                    spell( spell_id( selected->id ) ).energy_source() == magic_energy_type::mana ) {
                    cost = std::max( 0, selected->cost );
                }
                // Faceted crystal, drawn at the same centre as the icon atlas.
                const int cx = ( status_box.x + bar_x ) / 2;
                const int cy = y + font->height / 2;
                const int radius = std::max( 2, ( font->height - 2 ) / 2 );
                for( int dy = -radius; dy <= radius; ++dy ) {
                    const int w = ( radius - std::abs( dy ) ) * 4 / 5;
                    SDL_Rect band{ cx - w, cy + dy, 2 * w + 1, 1 };
                    SDL_SetRenderDrawColor( renderer.get(), 99, 53, 164, 255 );
                    RenderFillRectPixels( renderer.get(), &band );
                    band.x += dy < 0 ? 0 : w;
                    band.w = w + 1;
                    SDL_SetRenderDrawColor( renderer.get(), 189, 146, 255, 255 );
                    RenderFillRectPixels( renderer.get(), &band );
                    band.w = std::max( 1, w - radius / 3 );
                    band.x = cx - band.w / 2;
                    SDL_SetRenderDrawColor( renderer.get(), 245, 228, 255, 255 );
                    RenderFillRectPixels( renderer.get(), &band );
                }
            } else if( status_icons && i < fp3d_status_icons::count ) {
                const SDL_Rect source = fp3d_status_icons::source_rect( static_cast<int>( i ) );
                const SDL_Rect icon = fp3d_status_icons::destination_rect(
                                          { status_box.x, y, bar_x - status_box.x, font->height } );
                RenderTexturePixels( renderer.get(), status_icons.get(), &source, &icon );
            } else {
                hud_paint::label( entry.label, point( label_x, y ), fp3d_ui_white );
            }
            SDL_Rect track{ bar_x, y + ( font->height - bar_h ) / 2, available - value_space, bar_h };
            if( track.w > 0 ) {
                hud_paint::color( world_panel_style::selected_row );
                RenderFillRectPixels( renderer.get(), &track );
                track.w = static_cast<int>( track.w * entry.fill + .5f );
                if( track.w > 0 ) {
                    SDL_SetRenderDrawColor( renderer.get(), ( entry.rgb >> 16 ) & 255,
                                            ( entry.rgb >> 8 ) & 255, entry.rgb & 255, 255 );
                    RenderFillRectPixels( renderer.get(), &track );
                    if( mana && cost > 0 && hud.mana->maximum > 0 ) {
                        const float after = std::clamp( ( static_cast<float>( hud.mana->current ) - cost ) /
                                                       hud.mana->maximum, 0.f, 1.f );
                        const int keep = static_cast<int>( ( available - value_space ) * after + .5f );
                        if( keep < track.w ) {
                            track.x += keep;
                            track.w -= keep;
                            SDL_SetRenderDrawColor( renderer.get(), 224, 199, 255, 255 );
                            RenderFillRectPixels( renderer.get(), &track );
                        }
                    }
                }
            }
            if( value_space > 0 ) {
                const bool shortfall = mana && cost > 0 && hud.mana->current < cost;
                hud_paint::label( entry.value,
                                  point( right - value_space + font->width, y ),
                                  shortfall ? fp3d_ui_warning : fp3d_ui_white );
            }
        }

        end_panel();
    }
    std::set<std::uint64_t> visible_players;
    SDL_Rect chat_bounds{};
    if( preview || fp3d_multiplayer::chat::active() ) {
        const int chat_width = scaled_size( left_width, status_height,
                                            get_option<int>( "FP3D_HUD_STATUS_SCALE" ) ).x;
        const int space = status_dest.y - effects_dest.y - effects_dest.h - 4 * pad;
        const int rows = std::clamp( space / font->height, 2, 6 );
        const int height = rows * font->height + pad * 2;
        const SDL_Rect box{ area[0] + pad, top, chat_width, height };
        const SDL_Rect destination{ status_dest.x, status_dest.y - pad - height, chat_width, height };
        begin_panel( panel::chat, box, component_rect( panel::chat, destination ), false, false );
        chat_bounds = panel_destination;
        draw_room_chat( box, panel_destination, rows, pad, preview != nullptr, true );
        end_panel();
        if( !preview && !fp3d_compositor::view_3d() && tilecontext && map_font ) {
            std::vector<player_caption> labels;
            if( peer ) {
                for( const auto &[anchor, dz, opacity] : peer->sound_labels ) {
                    draw_realtime_sound_marker( anchor, clip, dz, opacity );
                }
                for( const auto &label : peer->labels ) {
                    const SDL_Point p{ label.x, label.body_y };
                    if( label.entity && SDL_PointInRect( &p, &clip ) ) {
                        visible_players.insert( label.entity );
                    }
                    if( label.nickname.empty() && !label.speech.empty() ) {
                        draw_npc_speech_bubble( label.speech, point( label.x, label.y ), clip );
                    } else {
                        labels.push_back( { point( label.x, label.y ), label.nickname, label.speech } );
                    }
                }
            } else if( fp3d_multiplayer::session_phase() == fp3d_multiplayer::phase::hosting ) {
                const auto show = [&]( const avatar &who, const std::string &nickname ) {
                    const auto &here = get_map();
                    const auto p = who.pos_bub( here );
                    if( p.z() != get_avatar().posz() || !here.inbounds( p ) ||
                        ( &who != &get_avatar() && !get_avatar().sees( here, who ) ) ) {
                        return;
                    }
                    const auto offset = fp3d_realtime_2d_pose::offset( who );
                    const auto head = tilecontext->player_to_screen( p.xy() ) +
                                      point( std::lround( offset[0] * tilecontext->get_tile_width() ),
                                             std::lround( ( offset[1] - 1.5 ) * tilecontext->get_tile_height() ) );
                    const SDL_Point center{ head.x, head.y + tilecontext->get_tile_height() * 3 / 2 };
                    if( SDL_PointInRect( &center, &clip ) ) {
                        visible_players.insert( who.realtime_entity_id() );
                        if( &who != &get_avatar() ) {
                            const SDL_FRect bounds{ static_cast<float>( clip.x ), static_cast<float>( clip.y ),
                                                    static_cast<float>( clip.w ), static_cast<float>( clip.h ) };
                            fp3d_attack_bar::draw( renderer.get(), bounds, center.x,
                                                   center.y + tilecontext->get_tile_height() * .5f,
                                                   tilecontext->get_tile_width(),
                                                   fp3d_multiplayer::admission_server::player_progress( who ) );
                        }
                    }
                    labels.push_back( { head, fp3d_multiplayer::admission_server::player_label( who, nickname ),
                                        fp3d_multiplayer::chat::bubble( who.realtime_entity_id() ) } );
                };
                show( get_avatar(), fp3d_multiplayer::host_identity().name );
                for( const auto &guest : fp3d_multiplayer::admission_server::visible_guests() ) {
                    show( *guest.first, guest.second );
                }
            }
            draw_player_captions( labels, clip, false );
        }
    }
    const auto activity = peer ? peer->work : g ?
                          fp3d_multiplayer::admission_server::local_activity() : std::nullopt;
    const int stack_top = area[1] + area[3] / 2;
    const int stack_height = std::max( 0, hotbar_dest.y - pad - stack_top );
    const int log_x = status_dest.x + status_dest.w + pad;
    const int log_available = std::max( 1, area[0] + area[2] - pad - log_x );
    const int default_log_width = std::max( 1, area[2] - left_width - 3 * pad );
    const float requested_log_scale = positions.scale( panel::log ) / 100.0f;
    const bool show_activity = activity && visible_panel( "FP3D_HUD_ACTIVITY_VISIBLE" );
    const bool show_vehicle = hud.driving && visible_panel( "FP3D_HUD_VEHICLE_VISIBLE" ) &&
                              ( preview || !fp3d_compositor::vehicle_status_popup_open() );
    const bool vehicle_buttons = preview || !fp3d_compositor::view_3d() || fp3d_compositor::overhead();
    const int reserved_rows = ( show_activity ? 1 : 0 ) + ( show_vehicle ? 1 : 0 );
    const float fitted_log_scale = reserved_rows ?
                                   std::max( 1.f / panel_h, std::min( requested_log_scale,
                                   static_cast<float>( stack_height ) * ( 1.f - .25f * reserved_rows ) / panel_h ) ) :
                                   requested_log_scale;
    const point log_size( std::max( 1, static_cast<int>( std::round( default_log_width * fitted_log_scale ) ) ),
                          std::max( 1, static_cast<int>( std::round( panel_h * fitted_log_scale ) ) ) );
    const SDL_Rect log_dest{ log_x, hotbar_dest.y - pad - log_size.y,
                            std::min( log_available, log_size.x ), log_size.y };
    // Wrap at the displayed width when a larger panel reaches the screen edge.
    const float log_scale = static_cast<float>( log_size.y ) / panel_h;
    SDL_Rect log_box{ log_scale == 1.0f ? log_x : area[0] + pad,
                     log_scale == 1.0f ? log_dest.y : status_y,
                     std::max( 1, static_cast<int>( log_dest.w / log_scale ) ), panel_h };
    if( visible_panel( "FP3D_HUD_LOG_VISIBLE" ) ) {
        begin_panel( panel::log, log_box, log_dest );
        hud_paint::surface( log_box, true, hud_paint::log_alpha );
        int y = log_box.y + pad;
        const auto log_rows = fp3d_hud::message_rows( hud.messages,
                              ( log_box.w - 2 * pad ) / font->width,
                              ( log_box.h - 2 * pad ) / font->height );
        for( const auto &message : log_rows ) {
            const auto &pair = cata_cursesport::colorpairs[message.color.to_color_pair_index()];
            int palette_index = pair.FG != 0 ? pair.FG : pair.BG;
            if( message.color.is_bold() ) {
                palette_index += color_loader<SDL_Color>::COLOR_NAMES_COUNT / 2;
            }
            // Message types use the player's curses palette, including white,
            // yellow and the dimmer history colours. Do not tint them as menu labels.
            draw_string( *font, renderer, geometry,
                         utf8_truncate( message.text, ( log_box.w - 2 * pad ) / font->width ),
                         point( log_box.x + pad, y ), static_cast<unsigned char>( palette_index ) );
            y += font->height;
        }
        end_panel();
    }
    int activity_bottom = std::min( log_dest.y, status_dest.y ) - pad;
    if( show_vehicle ) {
        const auto &car = *hud.driving;
        const int columns = 48;
        const int w = columns * font->width + 2 * pad;
        std::string detail;
        for( const auto &status : car.status ) {
            if( !detail.empty() ) { detail += "  ·  "; }
            detail += status;
        }
        auto rows = foldstring( detail, columns );
        const int flight_height = vehicle_buttons && car.flight_ready ? font->height + pad / 2 + pad : 0;
        const int h = ( ( vehicle_buttons ? 3 : 2 ) + static_cast<int>( rows.size() ) ) *
                      font->height + ( vehicle_buttons ? 5 : 3 ) * pad + flight_height;
        const int x = std::max( { log_dest.x, body_dest.x + body_dest.w + pad,
                                  effects_dest.x + effects_dest.w + pad } );
        const int activity_reserve = show_activity ? std::max( 2 * pad, stack_height / 5 ) : 0;
        const point size = fit_panel( panel_size( w, h, panel::vehicle ),
                                      area[0] + area[2] - x - pad,
                                      log_dest.y - pad - stack_top - activity_reserve );
        if( size != point::zero ) {
            const SDL_Rect box{ area[0] + pad, area[1] + pad, w, h };
            const SDL_Rect destination{ x, log_dest.y - pad - size.y, size.x, size.y };
            begin_panel( panel::vehicle, box, destination );
            hud_paint::surface( box );
            const int x0 = box.x + pad;
            int text_y = box.y + pad;
            const std::string controls = car.controlling ? fp3d_ui::text( "In control", "已接管" ) : fp3d_ui::text( "Not in control", "未接管" );
            hud_paint::label( utf8_truncate( car.name + " · " + controls, columns ),
                              point( x0, text_y ), fp3d_ui_yellow );
            text_y += font->height;
            const std::string speed = fp3d_ui::text( "Speed ", "车速 " ) + car.speed + "  ·  " + fp3d_ui::text( "Cruise ", "巡航 " ) + car.cruise;
            hud_paint::label( utf8_truncate( speed, columns ),
                              point( x0, text_y ), fp3d_ui_white );
            text_y += font->height + pad / 2;
            SDL_Rect gauge{ x0, text_y, box.w - 2 * pad, std::max( 2, pad / 2 ) };
            hud_paint::color( world_panel_style::selected_row );
            RenderFillRectPixels( renderer.get(), &gauge );
            gauge.w = static_cast<int>( gauge.w * car.speed_fraction );
            hud_paint::color( world_panel_style::accent );
            if( gauge.w ) { RenderFillRectPixels( renderer.get(), &gauge ); }
            text_y += gauge.h + pad / 2;
            for( const auto &row : rows ) {
                hud_paint::label( row, point( x0, text_y ), fp3d_ui_white );
                text_y += font->height;
            }
            if( vehicle_buttons ) {
                const SDL_Rect control{ x0, box.y + box.h - pad - font->height - pad / 2 - flight_height,
                                        ( box.w - 3 * pad ) / 2, font->height + pad / 2 };
                const SDL_Rect devices{ control.x + control.w + pad, control.y, control.w, control.h };
                const bool status_only = realtime && fp3d_compositor::view_3d();
                hud_button( box, control, status_only ? fp3d_ui::text( "Status", "状态" ) :
                            car.controlling ? fp3d_ui::text( "Control", "控制" ) : fp3d_ui::text( "Drive", "驾驶" ),
                            fp3d_hud::command::vehicle_control );
                hud_button( box, devices, fp3d_ui::text( "Devices", "设备" ), fp3d_hud::command::vehicle_devices );
                if( flight_height ) {
                    const SDL_Rect up{ control.x, control.y + flight_height, control.w, control.h };
                    const SDL_Rect down{ devices.x, up.y, devices.w, devices.h };
                    hud_button( box, up, utf8_truncate( car.flight_label( true ), columns / 2 - 1 ),
                                fp3d_hud::command::vehicle_ascend );
                    hud_button( box, down, utf8_truncate( car.flight_label( false ), columns / 2 - 1 ),
                                fp3d_hud::command::vehicle_descend, car.airborne );
                }
            }
            end_panel();
            activity_bottom = std::min( activity_bottom, destination.y - pad );
        }
    }
    if( show_activity ) {
            const int height = 2 * font->height + 3 * pad;
            const int desired = activity->speed_offer ? std::max( hotbar_width, 52 * font->width ) : hotbar_width;
            const int width = std::max( 1, std::min( desired, area[2] - 2 * pad ) );
            const int lower_edge = activity_bottom;
            const int free_height = lower_edge - stack_top;
            point size = panel_size( width, height, panel::activity );
            if( size.y > free_height && free_height > 0 ) {
                size = point( std::max( 1, size.x * free_height / size.y ), free_height );
            }
            if( free_height > 0 && width > 16 * font->width ) {
                const SDL_Rect box{ area[0] + pad, area[1] + pad, width, height };
                const SDL_Rect destination{ area[0] + ( area[2] - size.x ) / 2,
                                            lower_edge - size.y, size.x, size.y };
                begin_panel( panel::activity, box, destination );
                hud_paint::surface( box );
                auto icon = effect_icons.find( activity->icon );
                if( icon == effect_icons.end() ) {
                    icon = effect_icons.emplace( activity->icon, fp3d_materials::tileset_icon( activity->icon ) ).first;
                }
                const int icon_size = height - 2 * pad;
                const SDL_Rect icon_dest{ box.x + pad, box.y + pad, icon_size, icon_size };
                if( icon->second ) { RenderTexturePixels( renderer.get(), icon->second.get(), nullptr, &icon_dest ); }
                const std::string cancel = activity->assisting.entity ?
                                           fp3d_ui::text( "Stop helping", "停止协助" ) :
                                           activity->sleeping ? fp3d_ui::text( "Wake up", "醒来" ) :
                                           fp3d_ui::text( "Cancel", "取消" );
                const int button_width = ( utf8_width( cancel ) + 2 ) * font->width;
                const SDL_Rect button{ box.x + width - pad - button_width, box.y + pad,
                                       button_width, height - 2 * pad };
                hud_button( box, button, cancel, fp3d_hud::command::cancel_activity,
                            activity->can_cancel );
                const int content_x = icon_dest.x + icon_dest.w + pad;
                int content_width = button.x - pad - content_x;
                if( activity->speed_offer && !preview ) {
                    const std::string label = work_speed_label( *activity );
                    const int w = ( utf8_width( label ) + 2 ) * font->width;
                    const SDL_Rect speed{ button.x - pad - w, button.y, w, button.h };
                    hud_button( box, speed, label, fp3d_hud::command::work_speed );
                    fp3d_hud::displayed_work_offer = activity->speed_offer;
                    content_width -= w + pad;
                }
                if( content_width > 0 ) {
                    const int time_width = utf8_width( activity->remaining ) * font->width;
                    const bool show_remaining = realtime && time_width > 0 &&
                                                content_width >= time_width + pad;
                    const std::string inline_time = !realtime && !activity->remaining.empty() ?
                                                    " · " + activity->remaining : "";
                    const int title_width = content_width - ( show_remaining ? time_width + pad : 0 );
                    const std::string title = utf8_truncate( remove_color_tags( activity->title ) + inline_time,
                                              title_width / font->width );
                    hud_paint::label( title, point( content_x, box.y + pad ), fp3d_ui_white );
                    if( show_remaining ) {
                        hud_paint::label( activity->remaining,
                                          point( content_x + content_width - time_width, box.y + pad ), fp3d_ui_yellow );
                    }
                    const SDL_Rect track{ content_x, box.y + pad + font->height + pad,
                                          content_width, std::max( 2, font->height / 3 ) };
                    hud_paint::color( world_panel_style::selected_row );
                    RenderFillRectPixels( renderer.get(), &track );
                    SDL_Rect fill = track;
                    if( activity->progress ) {
                        fill.w = static_cast<int>( track.w * *activity->progress );
                    } else {
                        fill.w = std::max( 1, track.w / 5 );
                        const float phase = ( SDL_GetTicks() % 1800 ) / 900.f;
                        fill.x += static_cast<int>( ( track.w - fill.w ) * ( 1.f - std::abs( phase - 1.f ) ) );
                    }
                    hud_paint::color( world_panel_style::accent );
                    if( fill.w > 0 ) { RenderFillRectPixels( renderer.get(), &fill ); }
                }
                end_panel();
            }
    }
    SDL_Rect mission_box{ area[0] + area[2] - right_width - pad, top, right_width, font->height * 2 + 2 * pad };
    const point mission_size = panel_size( mission_box.w, mission_box.h, panel::mission );
    const SDL_Rect mission_dest{ area[0] + area[2] - pad - mission_size.x, top,
                                mission_size.x, mission_size.y };
    const bool show_mission = visible_panel( "FP3D_HUD_MISSION_VISIBLE" );
    if( show_mission ) {
        begin_panel( panel::mission, mission_box, mission_dest );
        hud_paint::surface( mission_box );
        hud_paint::label( fp3d_ui::text( "Mission Target", "任务目标" ),
                          point( mission_box.x + pad, mission_box.y + pad ), fp3d_ui_yellow );
        if( !hud.mission.empty() ) {
            hud_paint::label( utf8_truncate( hud.mission, ( mission_box.w - 2 * pad ) / font->width ),
                              point( mission_box.x + pad, mission_box.y + pad + font->height ), fp3d_ui_white );
        }

        end_panel();
    }
    const bool time_controls = preview || ( !realtime && g && fp3d_compositor::has_time_controls() );
    constexpr int time_button_count = 4;
    const int time_columns = compass_width < 30 * font->width ? 2 : 4;
    const int time_button_height = font->height + pad;
    const int time_button_rows = time_controls ? time_button_count / time_columns : 0;
    constexpr int time_text_rows = 2;
    SDL_Rect time_box{ area[0] + ( area[2] - time_width ) / 2,
                       compass_box.y + compass_box.h + pad, time_width,
                       font->height * time_text_rows + 2 * pad + time_button_rows * ( time_button_height + pad ) };
    const int time_top = compass_dest.y + compass_dest.h + pad;
    const point time_size = fit_panel( panel_size( time_box.w, time_box.h, panel::time ),
                                      area[2] - 2 * pad,
                                      std::max( 1, stack_top - time_top ) );
    const SDL_Rect time_dest{ area[0] + ( area[2] - time_size.x ) / 2,
                             time_top, time_size.x, time_size.y };
    if( visible_panel( "FP3D_HUD_TIME_VISIBLE" ) ) {
        begin_panel( panel::time, time_box, time_dest );
        hud_paint::surface( time_box );
        hud_paint::label( utf8_truncate( hud.day_time, ( time_box.w - 2 * pad ) / font->width ),
                          point( time_box.x + pad, time_box.y + pad ), fp3d_ui_white );
        hud_paint::label( utf8_truncate( fp3d_ui::text( "Temperature ", "温度 " ) + hud.temperature,
                                         ( time_box.w - 2 * pad ) / font->width ),
                          point( time_box.x + pad, time_box.y + pad + font->height ), fp3d_ui_yellow );
        if( time_controls ) {
            const bool ready = preview || ( !activity && !get_avatar().activity && !get_avatar().is_dead_state() );
            const bool stoppable = preview || ( activity && activity->can_cancel &&
                                                fp3d_hud::is_waiting( get_avatar() ) );
            const std::array buttons{
                std::pair{ fp3d_ui::text( "Stop", "停止" ), fp3d_hud::command::stop_waiting },
                std::pair{ fp3d_ui::text( "Wait", "等待" ), fp3d_hud::command::wait },
                std::pair{ fp3d_ui::text( "5 min", "5 分钟" ), fp3d_hud::command::wait_five },
                std::pair{ fp3d_ui::text( "Sleep", "睡眠" ), fp3d_hud::command::sleep }
            };
            const int gap = std::max( 2, pad / 2 );
            const int w = ( time_box.w - 2 * pad - ( time_columns - 1 ) * gap ) / time_columns;
            const int y = time_box.y + time_text_rows * font->height + 2 * pad;
            if( w > 0 ) {
                for( int i = 0; i < time_button_count; ++i ) {
                    const SDL_Rect box{ time_box.x + pad + ( i % time_columns ) * ( w + gap ),
                                        y + ( i / time_columns ) * ( time_button_height + pad ),
                                        w, time_button_height };
                    const auto &[label, command] = buttons[i];
                    hud_button( time_box, box, utf8_truncate( label, w / font->width ),
                                command, i == 0 ? stoppable : ready );
                }
            }
        }
        end_panel();
    }
    std::string target_sprite;
    static const std::vector<fp3d_hud::data::message_entry> no_details;
    if( peer && peer->inspection ) {
        target_sprite = peer->inspection->icon;
    }
    const auto &details = peer ? ( peer->inspection ? peer->inspection->lines : no_details ) :
                          fp3d_compositor::target_details( &target_sprite );
    static unsigned target_icon_revision = 0;
    static std::string target_icon_id;
    static SDL_Texture_Ptr target_icon;
    if( target_icon_id != target_sprite || target_icon_revision != icon_revision ) {
        target_icon_id = target_sprite;
        target_icon_revision = icon_revision;
        target_icon = target_sprite.empty() ? SDL_Texture_Ptr{} : fp3d_materials::tileset_icon( target_sprite );
    }
    // Anchor inspection to the right column, independent of the clock and
    // its time controls. Explicit HUD positions still take precedence.
    const int look_top = show_mission ? mission_dest.y + mission_dest.h + pad : top;
    const int portrait_size = target_icon ? 2 * font->height : 0;
    const int columns = ( right_width - 2 * pad - portrait_size ) / font->width;
    const int max_rows = std::min( 14, ( stack_top - look_top - 2 * pad ) /
                                  std::max( 1, font->height / 2 ) );
    if( visible_panel( "FP3D_HUD_TARGET_VISIBLE" ) && !details.empty() &&
        columns > 0 && max_rows > 0 ) {
        const auto rows = fp3d_hud_layout::inspection_rows( details, columns, max_rows );
        SDL_Rect look_box{ mission_box.x, look_top, right_width,
                           static_cast<int>( rows.size() ) * font->height + 2 * pad };
        const point look_size = fit_panel( panel_size( look_box.w, look_box.h, panel::target ),
                                          area[2] - 2 * pad, stack_top - look_top );
        const SDL_Rect look_dest{ area[0] + area[2] - pad - look_size.x,
                                 look_top, look_size.x, look_size.y };
        begin_panel( panel::target, look_box, look_dest, true );
        // One borderless surface, retaining the original text colours.
        hud_paint::surface( look_box, false );
        if( target_icon ) {
            const SDL_Rect portrait{ look_box.x + look_box.w - portrait_size - pad,
                                     look_box.y + pad, portrait_size, portrait_size };
            RenderTexturePixels( renderer.get(), target_icon.get(), nullptr, &portrait );
        }
        int row_y = look_box.y + pad;
        for( const auto &row : rows ) {
            int color = cata_cursesport::colorpairs[row.color.to_color_pair_index()].FG;
            if( row.color.is_bold() && color < 8 ) {
                color += 8;
            }
            hud_paint::label( utf8_truncate( row.text, columns ),
                              point( look_box.x + pad, row_y ), std::clamp( color, 1, 15 ) );
            row_y += font->height;
        }
        end_panel();
    }
    if( ( peer || !fp3d_multiplayer::peer_view::presented ) &&
        visible_panel( "FP3D_HUD_HOTBAR_VISIBLE" ) ) {
        if( weapon_mode::held_borders_hotbar( held_rect, weapon_anchor,
                std::max( held_gap, hotbar_dest.w * held_gap / hotbar_total_width ) + 2 ) ) {
            weapon_anchor.w += weapon_anchor.x - held_rect.x;
            weapon_anchor.x = held_rect.x;
        }
        // Never replace the live wheel's choices or press state with preview data.
        weapon_wheel_state sample_wheel;
        auto &wheel = preview ? sample_wheel : weapon_wheel;
        wheel.draw( clip, weapon_anchor, hud.held_item_icon.id, hud.weapon_mode,
                    peer, realtime, preview != nullptr, positions.custom( panel::attack_mode ),
        [&]( const SDL_Rect &badge ) {
            SDL_Rect dest = component_rect( panel::attack_mode, badge );
            if( !positions.custom( panel::attack_mode ) ) {
                const int gap = 6;
                const int left = weapon_anchor.x - gap - dest.w;
                if( left >= clip.x + gap ) {
                    dest.x = left;
                    dest.y = std::clamp( weapon_anchor.y + ( weapon_anchor.h - dest.h ) / 2,
                                         clip.y, clip.y + clip.h - dest.h );
                } else {
                    dest.x = std::clamp( weapon_anchor.x, clip.x, clip.x + clip.w - dest.w );
                    const int above = weapon_anchor.y - gap - dest.h;
                    dest.y = above >= clip.y ? above :
                             std::min( weapon_anchor.y + weapon_anchor.h + gap, clip.y + clip.h - dest.h );
                }
            }
            begin_panel( panel::attack_mode, badge, dest, false, false );
        }, end_panel );
    }
    // Keep a sample available in the editor even when gameplay markers are hidden.
    if( preview || ( positions.show_player_markers && fp3d_multiplayer::chat::active() ) ) {
        draw_team_markers( clip, std::min( status_dest.y, log_dest.y ), visible_players,
                           latency_bounds, chat_bounds, positions.scale( panel::player_marker ), preview,
        [&]( const SDL_Rect &source, const SDL_Rect &destination ) {
            begin_panel( panel::player_marker, source, destination, false, false );
        }, end_panel );
    }
    SDL_SetRenderClipRect( renderer.get(), was_clipped ? &previous_clip : nullptr );
    SDL_SetRenderDrawColor( renderer.get(), r, green, b, a );
    SDL_SetRenderDrawBlendMode( renderer.get(), blend );
}

fp3d_hud_layout::preview fp3d_hud_layout::render_preview( const layout &draft )
{
    constexpr int width = 1600;
    constexpr int height = 900;
    preview result{ nullptr, { 0, 0, width, height }, {} };
    if( !renderer || !font ) {
        return result;
    }
    static SDL_Texture_Ptr texture;
    if( !texture ) {
        texture.reset( SDL_CreateTexture( renderer.get(), SDL_PIXELFORMAT_ARGB8888,
                                          SDL_TEXTUREACCESS_TARGET, width, height ) );
    }
    if( !texture ) {
        return result;
    }

    // Feed the same gameplay renderer an isolated, synthetic snapshot.
    static const fp3d_multiplayer::peer_view sample = [] {
        fp3d_multiplayer::peer_view peer;
        auto &hud = peer.hud;
        const auto text = fp3d_ui::text;
        peer.ping = 35;
        peer.weapon_choices = {
            { "", text( "Normal", "普攻" ), "", false },
            { "SWEEP", text( "Sweep", "横扫攻击" ), "", false }
        };
        peer.inspection.emplace();
        peer.inspection->icon = "t_floor";
        peer.inspection->prompt = text( "E: Interact", "E：交互" );
        peer.inspection->lines = {
            { text( "House / Wood floor", "民宅 / 木地板" ), c_yellow },
            { text( "Lighting: bright", "光照：明亮" ), c_white },
            { text( "Distance: 2 tiles", "距离：2 格" ), c_light_gray }
        };
        hud.day_time = text( "Day 64  07:30", "第64天  07:30" );
        hud.temperature = "21 C";
        hud.mission = text( "Reach the shelter", "前往避难所" );
        hud.map_markers = { { 24.f, 12, 255, 220, 80, '!', true } };
        hud.movement_mode = text( "Walking", "行走" );
        hud.status = text( "Survival status", "生存状态" );
        hud.weapon_status = text( "Crowbar", "撬棍" );
        hud.status_entries = {
            { text( "Stamina", "体力" ), "82%", .82f, 0x82cf6e },
            { text( "Thirst", "口渴" ), "36%", .36f, 0x78bbef },
            { text( "Hunger", "饥饿" ), "50%", .5f, 0xe6c866 },
            { text( "Focus", "专注" ), "90%", .90f, 0xaeb2ea }
        };
        hud.body_regions = {
            { text( "Head", "头部" ), 85, 100, c_green },
            { text( "Torso", "躯干" ), 75, 100, c_green },
            { text( "Left arm", "左臂" ), 64, 100, c_yellow },
            { text( "Right arm", "右臂" ), 90, 100, c_green },
            { text( "Left leg", "左腿" ), 58, 100, c_yellow },
            { text( "Right leg", "右腿" ), 92, 100, c_green }
        };
        hud.effect_icons = { fp3d_hud::data::effect_icon::hostile(),
            { "overlay_effect_bleed", text( "Minor bleeding", "轻微出血" ) }
        };
        hud.messages = {
            { text( "07:30  You pick up a flashlight.", "07:30  你捡起一支手电筒。" ), c_white },
            { text( "07:31  You hear footsteps nearby.", "07:31  你听见附近的脚步声。" ), c_yellow }
        };
        hud.hotbar_icons = { { "rock", "" }, { "flashlight", "" } };
        hud.hotbar_icons.resize( 8 );
        hud.held_item_icon = { "crowbar", "" };
        hud.driving = fp3d_hud::vehicle_view{ text( "Car", "汽车" ), "22 km/h", "30 km/h", .4f,
                                             { text( "Engine running", "发动机运行中" ) }, true };
        peer.work = fp3d_hud::activity_view{ text( "Crafting bandages", "正在制作绷带" ),
                                            "bandages", .55f, text( "4 min", "4 分钟" ), true };
        peer.players.emplace_back();
        peer.players.front().id = 1;
        for( int y = -13; y <= 13; ++y ) {
            for( int x = -13; x <= 13; ++x ) {
                auto &cell = peer.terrain.cells[{ x, y }];
                cell.first = std::abs( x + 5 ) < 2 || std::abs( y - 5 ) < 2 ? "t_pavement" :
                             x > -1 && y < 3 ? "t_floor" : "t_grass";
            }
        }
        return peer;
    }();

    SDL_Texture *previous = SDL_GetRenderTarget( renderer.get() );
    SDL_Rect viewport;
    SDL_GetRenderViewport( renderer.get(), &viewport );
    const bool viewport_set = SDL_RenderViewportSet( renderer.get() );
    SDL_Rect clip;
    SDL_GetRenderClipRect( renderer.get(), &clip );
    const bool clip_set = SDL_RenderClipEnabled( renderer.get() );
    float sx, sy;
    SDL_GetRenderScale( renderer.get(), &sx, &sy );
    Uint8 r, g, b, a;
    SDL_GetRenderDrawColor( renderer.get(), &r, &g, &b, &a );
    if( !SDL_SetRenderTarget( renderer.get(), texture.get() ) ) {
        return result;
    }
    SDL_SetRenderViewport( renderer.get(), nullptr );
    SDL_SetRenderClipRect( renderer.get(), nullptr );
    SDL_SetRenderScale( renderer.get(), 1.f, 1.f );
    SDL_SetRenderDrawColor( renderer.get(), 255, 255, 255, 255 );
    SDL_RenderClear( renderer.get() );
    draw_fp3d_hud( &sample, &result, &draft );
    SDL_SetRenderTarget( renderer.get(), previous );
    SDL_SetRenderScale( renderer.get(), sx, sy );
    SDL_SetRenderViewport( renderer.get(), viewport_set ? &viewport : nullptr );
    SDL_SetRenderClipRect( renderer.get(), clip_set ? &clip : nullptr );
    SDL_SetRenderDrawColor( renderer.get(), r, g, b, a );
    result.texture = texture.get();
    return result;
}
#endif

void cata_tiles::draw_om( const point &dest, const tripoint_abs_omt &center_abs_omt, bool blink )
{
    if( !g ) {
        return;
    }

#if defined(__ANDROID__)
    // Attempted bugfix for Google Play crash - prevent divide-by-zero if no tile
    // width/height specified
    if( tile_width == 0 || tile_height == 0 ) {
        return;
    }
#endif

    int width = OVERMAP_WINDOW_TERM_WIDTH * font->width;
    int height = OVERMAP_WINDOW_TERM_HEIGHT * font->height;

    {
        //set clipping to prevent drawing over stuff we shouldn't
        SDL_Rect clipRect = { dest.x, dest.y, width, height };
        printErrorIf( !SDL_SetRenderClipRect( renderer.get(), &clipRect ),
                      "SDL_SetRenderClipRect failed" );

        //fill render area with black to prevent artifacts where no new pixels are drawn
        geometry->rect( renderer, clipRect, SDL_Color() );
    }

    const point s = get_window_base_tile_counts( { width, height } );
    const half_open_rectangle<point> full_base_range = get_window_full_base_tile_range( { width, height } );

    op = point( dest.x * fontwidth, dest.y * fontheight );
    screentile_width = s.x;
    screentile_height = s.y;

    const half_open_rectangle<point> any_tile_range = get_window_any_tile_range( { width, height }, 0 );
    const int min_col = any_tile_range.p_min.x;
    const int max_col = any_tile_range.p_max.x;
    const int min_row = any_tile_range.p_min.y;
    const int max_row = any_tile_range.p_max.y;
    int height_3d = 0;
    avatar &you = get_avatar();
    const tripoint_abs_omt avatar_pos = you.pos_abs_omt();
    tripoint_abs_omt center_pos = center_abs_omt;
    const bool fast_traveling = g->overmap_data.fast_traveling;
    if( fast_traveling ) {
        center_pos = you.pos_abs_omt();
    }
    const tripoint_abs_omt origin = center_pos - point( s.x / 2, s.y / 2 );
    const tripoint_abs_omt corner_NW = origin + any_tile_range.p_min;
    const tripoint_abs_omt corner_SE = origin + any_tile_range.p_max + point::north_west;
    const inclusive_cuboid<tripoint_abs_omt> overmap_area( corner_NW, corner_SE );
    // Area of fully shown tiles
    const tripoint_abs_omt full_corner_NW = origin + full_base_range.p_min;
    const tripoint_abs_omt full_corner_SE = origin + full_base_range.p_max + point::north_west;
    const inclusive_cuboid<tripoint_abs_omt> full_om_tile_area( full_corner_NW, full_corner_SE );
    // Debug vision allows seeing everything
    const bool has_debug_vision = you.has_trait( trait_DEBUG_NIGHTVISION );
    // sight_points is hoisted for speed reasons.
    const int sight_points = !has_debug_vision ?
                             you.overmap_modified_sight_range( g->light_level( you.posz() ) ) :
                             100;
    const bool showhordes = uistate.overmap_show_hordes;
    const bool show_map_revealed = uistate.overmap_show_revealed_omts;
    std::unordered_set<tripoint_abs_omt> &revealed_highlights = get_avatar().map_revealed_omts;
    const bool viewing_weather = uistate.overmap_debug_weather || uistate.overmap_visible_weather;
    const bool draw_overlays = blink || fast_traveling;
    o = origin.xy().raw();

    const auto global_omt_to_draw_position = []( const tripoint_abs_omt & omp ) {
        // z position is hardcoded to 0 because the things this will be used to draw should not be skipped
        return tripoint_abs_omt( omp.xy(), 0 );
    };

    for( int row = min_row; row < max_row; row++ ) {
        for( int col = min_col; col < max_col; col++ ) {
            const tripoint_abs_omt omp = origin + point( col, row );

            const om_vision_level vision = overmap_buffer.seen( omp );
            const bool los = overmap_buffer.seen_more_than( omp, om_vision_level::details ) &&
                             ( you.overmap_los( omp, sight_points ) || uistate.overmap_debug_mongroup ||
                               you.has_trait( trait_DEBUG_CLAIRVOYANCE ) );
            // the full string from the ter_id including _north etc.
            std::string id;
            TILE_CATEGORY category = TILE_CATEGORY::OVERMAP_TERRAIN;
            int rotation = 0;
            int subtile = -1;
            map_extra_id mx;

            if( viewing_weather ) {
                const tripoint_abs_omt omp_sky( omp.xy(), OVERMAP_HEIGHT );
                if( uistate.overmap_debug_weather ||
                    you.overmap_los( omp_sky, sight_points * 2 ) ) {
                    id = overmap_ui::get_weather_at_point( omp_sky ).c_str();
                    category = TILE_CATEGORY::OVERMAP_WEATHER;
                } else {
                    id = "unexplored_terrain";
                }
            } else if( vision == om_vision_level::unseen ) {
                id = "unknown_terrain";
            } else {
                bool is_omt = false;
                std::tie( id, is_omt ) = get_omt_id_rotation_and_subtile( omp, rotation, subtile );
                mx = overmap_buffer.extra( omp );
                if( !is_omt ) {
                    category = TILE_CATEGORY::OVERMAP_VISION_LEVEL;
                }
            }

            const lit_level ll = overmap_buffer.is_explored( omp ) ? lit_level::LOW : lit_level::LIT;
            // light level is now used for choosing between grayscale filter and normal lit tiles.
            draw_from_id_string( id, category,
                                 category == TILE_CATEGORY::OVERMAP_TERRAIN ? "overmap_terrain" : "",
                                 omp, subtile, rotation, ll, false, height_3d );
            if( !mx.is_empty() && mx->autonote ) {
                draw_from_id_string( mx.str(), TILE_CATEGORY::MAP_EXTRA, "map_extra", omp,
                                     0, 0, ll, false );
            }

            if( draw_overlays && show_map_revealed ) {
                auto it = revealed_highlights.find( omp );
                if( it != revealed_highlights.end() ) {
                    draw_from_id_string( "highlight", omp, 0, 0, lit_level::LIT, false );
                }
            }

            if( vision != om_vision_level::unseen ) {
                if( draw_overlays && uistate.overmap_debug_mongroup ) {
                    const std::vector<mongroup *> mgroups = overmap_buffer.monsters_at( omp );
                    if( !mgroups.empty() ) {
                        auto mgroup_iter = mgroups.begin();
                        std::advance( mgroup_iter, rng( 0, mgroups.size() - 1 ) );
                        draw_from_id_string( ( *mgroup_iter )->type->defaultMonster.str(),
                                             omp, 0, 0, lit_level::LIT, false );
                    }
                }
                if( showhordes && los ) {
                    const int horde_size = overmap_buffer.get_horde_size( omp );
                    if( horde_size >= HORDE_VISIBILITY_SIZE ) {
                        // a little bit of hardcoded fallbacks for hordes
                        if( find_tile_with_season( id ) ) {
                            // NOLINTNEXTLINE(cata-translate-string-literal)
                            draw_from_id_string( string_format( "overmap_horde_%d", horde_size < 10 ? horde_size : 10 ),
                                                 omp, 0, 0, lit_level::LIT, false );
                        } else {
                            switch( horde_size ) {
                                case HORDE_VISIBILITY_SIZE:
                                    draw_from_id_string( "mon_zombie", omp, 0, 0, lit_level::LIT,
                                                         false );
                                    break;
                                case HORDE_VISIBILITY_SIZE + 1:
                                    draw_from_id_string( "mon_zombie_tough", omp, 0, 0,
                                                         lit_level::LIT, false );
                                    break;
                                case HORDE_VISIBILITY_SIZE + 2:
                                    draw_from_id_string( "mon_zombie_brute", omp, 0, 0,
                                                         lit_level::LIT, false );
                                    break;
                                case HORDE_VISIBILITY_SIZE + 3:
                                    draw_from_id_string( "mon_zombie_hulk", omp, 0, 0,
                                                         lit_level::LIT, false );
                                    break;
                                case HORDE_VISIBILITY_SIZE + 4:
                                    draw_from_id_string( "mon_zombie_necro", omp, 0, 0,
                                                         lit_level::LIT, false );
                                    break;
                                default:
                                    draw_from_id_string( "mon_zombie_master", omp, 0, 0,
                                                         lit_level::LIT, false );
                                    break;
                            }
                        }
                    }
                }
            }

            if( ( uistate.place_terrain || uistate.place_special ) &&
                overmap_ui::is_generated_omt( omp.xy() ) ) {
                // Highlight areas that already have been generated
                draw_from_id_string( "highlight", omp, 0, 0, lit_level::LIT, false );
            }

            if( draw_overlays && overmap_buffer.has_vehicle( omp ) ) {
                const std::string tile_id = overmap_buffer.get_vehicle_tile_id( omp );
                if( find_tile_looks_like( tile_id, TILE_CATEGORY::OVERMAP_NOTE, "" ) ) {
                    draw_from_id_string( tile_id, TILE_CATEGORY::OVERMAP_NOTE,
                                         "overmap_note", omp, 0, 0, lit_level::LIT, false );
                } else {
                    const std::string ter_sym = overmap_buffer.get_vehicle_ter_sym( omp );
                    std::string note_name = "note_" + ter_sym + "_cyan";
                    draw_from_id_string( note_name, TILE_CATEGORY::OVERMAP_NOTE,
                                         "overmap_note", omp, 0, 0, lit_level::LIT, false );
                }
            }

            if( draw_overlays && uistate.overmap_show_map_notes ) {
                if( overmap_buffer.has_note( omp ) ) {
                    nc_color ter_color = c_black;
                    std::string ter_sym = " ";
                    // Display notes in all situations, even when not seen
                    std::tie( ter_sym, ter_color, std::ignore ) =
                        overmap_ui::get_note_display_info( overmap_buffer.note( omp ) );

                    std::string note_name = "note_" + ter_sym + "_" + string_from_color( ter_color );
                    draw_from_id_string( note_name, TILE_CATEGORY::OVERMAP_NOTE, "overmap_note",
                                         omp, 0, 0, lit_level::LIT, false );
                } else if( overmap_buffer.is_marked_dangerous( omp ) ) {
                    draw_from_id_string( "note_X_red", TILE_CATEGORY::OVERMAP_NOTE, "overmap_note",
                                         omp, 0, 0, lit_level::LIT, false );

                }
            }
        }
    }

    if( uistate.place_terrain ) {
        const oter_str_id &terrain_id = uistate.place_terrain->id;
        const oter_t &terrain = *terrain_id;
        std::string id = terrain.get_type_id().str();
        int rotation;
        int subtile;
        terrain.get_rotation_and_subtile( rotation, subtile );
        draw_from_id_string( id, global_omt_to_draw_position( center_pos ), subtile, rotation,
                             lit_level::LOW, true );
    }
    if( uistate.place_special ) {
        for( const overmap_special_terrain &s_ter : uistate.place_special->preview_terrains() ) {
            if( s_ter.p.z() == 0 ) {
                const point_rel_omt rp( om_direction::rotate( s_ter.p.xy(), uistate.omedit_rotation ) );
                oter_id rotated_id = s_ter.terrain->get_rotated( uistate.omedit_rotation );
                const oter_t &terrain = *rotated_id;
                std::string id = terrain.get_type_id().str();
                int rotation;
                int subtile;
                terrain.get_rotation_and_subtile( rotation, subtile );

                draw_from_id_string( id, TILE_CATEGORY::OVERMAP_TERRAIN, "overmap_terrain",
                                     global_omt_to_draw_position( center_pos + rp ), 0,
                                     rotation, lit_level::LOW, true );
            }
        }
    }

    auto npcs_near_player = overmap_buffer.get_npcs_near_player( sight_points );

    // draw nearby seen npcs
    for( const shared_ptr_fast<npc> &guy : npcs_near_player ) {
        const tripoint_abs_omt &guy_loc = guy->pos_abs_omt();
        if( guy_loc.z() == center_pos.z() &&
            ( has_debug_vision || overmap_buffer.seen_more_than( guy_loc, om_vision_level::details ) ) &&
            !guy->guaranteed_hostile() ) {
            draw_entity_with_overlays( *guy, global_omt_to_draw_position( guy_loc ),
                                       lit_level::LIT,
                                       height_3d );
        }
    }

    draw_entity_with_overlays( get_player_character(),
                               global_omt_to_draw_position( avatar_pos ),
                               lit_level::LIT, height_3d );
    if( !fast_traveling ) {
        draw_from_id_string( "cursor", global_omt_to_draw_position( center_pos ), 0, 0, lit_level::LIT,
                             false );
    }

    if( draw_overlays ) {
        // Draw path for auto-travel
        for( const tripoint_abs_omt &pos : you.omt_path ) {
            if( pos.z() == center_pos.z() ) {
                draw_from_id_string( "highlight", global_omt_to_draw_position( pos ), 0, 0, lit_level::LIT,
                                     false );
            }
        }

        if( g->follower_path_to_show ) {
            for( const tripoint_abs_omt &pos : g->follower_path_to_show->omt_path ) {
                if( pos.z() == center_pos.z() ) {
                    draw_from_id_string( "highlight", global_omt_to_draw_position( pos ), 0, 0, lit_level::LIT,
                                         false );
                }
            }
        }

        // only draw in full tiles so it doesn't get cut off
        const std::optional<std::pair<tripoint_abs_omt, std::string>> mission_arrow =
                    get_mission_arrow( full_om_tile_area, center_pos );
        if( mission_arrow ) {
            draw_from_id_string( mission_arrow->second, global_omt_to_draw_position( mission_arrow->first ), 0,
                                 0, lit_level::LIT, false );
        }
    }

    if( !viewing_weather && uistate.overmap_show_city_labels ) {

        const auto abs_sm_to_draw_label = [&]( const tripoint_abs_sm & city_pos, const int label_length ) {
            const point_abs_omt omt_pos = global_omt_to_draw_position( project_to<coords::omt>
                                          ( city_pos ) ).xy();
            const point draw_point = player_to_screen( omt_pos );
            // center text on the tile
            return draw_point + point( ( tile_width - label_length * fontwidth ) / 2,
                                       ( tile_height - fontheight ) / 2 );
        };

        // draws a black rectangle behind a label for visibility and legibility
        const auto label_bg = [&]( const tripoint_abs_sm & pos, const std::string & name ) {
            const int name_length = utf8_width( name );
            const point draw_pos = abs_sm_to_draw_label( pos, name_length );
            SDL_Rect clipRect = { draw_pos.x, draw_pos.y, name_length * fontwidth, fontheight };

            geometry->rect( renderer, clipRect, SDL_Color() );

            draw_string( *font, renderer, geometry, name, draw_pos, 11 );
        };

        // the tiles on the overmap are overmap tiles, so we need to use
        // coordinate conversions to make sure we're in the right place.
        const int radius = project_to<coords::sm>( tripoint_abs_omt( std::max( s.x, s.y ),
                           0, 0 ) ).x() / 2;

        for( const city_reference &city : overmap_buffer.get_cities_near(
                 project_to<coords::sm>( center_pos ), radius ) ) {
            const tripoint_abs_omt city_center = project_to<coords::omt>( city.abs_sm_pos );
            if( overmap_buffer.seen_more_than( city_center, om_vision_level::outlines ) &&
                overmap_area.contains( city_center ) ) {
                label_bg( city.abs_sm_pos, city.city->name );
            }
        }

        for( const camp_reference &camp : overmap_buffer.get_camps_near(
                 project_to<coords::sm>( center_pos ), radius ) ) {
            const tripoint_abs_omt camp_center = project_to<coords::omt>( camp.abs_sm_pos );
            if( overmap_buffer.seen_more_than( camp_center, om_vision_level::outlines ) &&
                overmap_area.contains( camp_center ) ) {
                label_bg( camp.abs_sm_pos, camp.camp->camp_name() );
            }
        }
    }

    std::vector<std::pair<nc_color, std::string>> notes_window_text;

    if( fast_traveling ) {
        // We hijack this to avoid repeating code just for this simple notice. Notes will still display normally
        notes_window_text.emplace_back( c_yellow, fp3d_ui::text( "FAST TRAVELING", "快速移动中" ) );
    }

    if( viewing_weather ) {
        // We hijack this to avoid repeating code just for this simple notice. Notes will still display normally
        notes_window_text.emplace_back( c_yellow, _( "WEATHER MODE" ) );
    }

    if( uistate.overmap_show_map_notes ) {
        const std::string &note_text = overmap_buffer.note( center_pos );
        if( !note_text.empty() ) {
            const std::tuple<char, nc_color, size_t> note_info = overmap_ui::get_note_display_info(
                        note_text );
            const size_t pos = std::get<2>( note_info );
            if( pos != std::string::npos ) {
                notes_window_text.emplace_back( std::get<1>( note_info ), note_text.substr( pos ) );
            }
            if( overmap_buffer.is_marked_dangerous( center_pos ) ) {
                notes_window_text.emplace_back( c_red, _( "DANGEROUS AREA!" ) );
            }
        }
    }

    if( has_debug_vision ||
        overmap_buffer.seen_more_than( center_pos, om_vision_level::details ) ) {
        for( const auto &npc : npcs_near_player ) {
            if( !npc->marked_for_death && npc->pos_abs_omt() == center_pos && !npc->guaranteed_hostile() ) {
                notes_window_text.emplace_back( npc->basic_symbol_color(), npc->get_name() );
            }
        }
    }

    for( om_vehicle &v : overmap_buffer.get_vehicle( center_pos ) ) {
        notes_window_text.emplace_back( c_white, v.name );
    }

    if( ! g->overmap_data.message.empty() ) {
        const int padding = 2;
        SDL_Rect message_background_rect = {
            0,
            0,
            fontwidth * utf8_width( g->overmap_data.message ) + padding * 2,
            fontheight + padding * 2
        };
        geometry->rect( renderer, message_background_rect, SDL_Color{ 0, 0, 0, 175 } );
        draw_string( *font, renderer, geometry, g->overmap_data.message, point( padding, padding ),
                     cata_cursesport::colorpairs[c_white.to_color_pair_index()].FG );
    }


    if( !notes_window_text.empty() ) {
        constexpr int padding = 2;

        const auto draw_note_text = [&]( const point & draw_pos, const std::string & name,
        nc_color & color ) {
            char note_fg_color = color == c_yellow ? 11 :
                                 cata_cursesport::colorpairs[color.to_color_pair_index()].FG;
            return draw_string( *font, renderer, geometry, name, draw_pos, note_fg_color );
        };

        // Find screen coordinates to the right of the center tile
        auto center_sm = project_to<coords::sm>( tripoint_abs_omt( center_pos.x() + 1,
                         center_pos.y(), center_pos.z() ) );
        const point_abs_omt omt_pos = global_omt_to_draw_position( project_to<coords::omt>
                                      ( center_sm ) ).xy();
        point draw_point = player_to_screen( omt_pos );
        draw_point += point( padding, padding );

        // Draw notes header. Very simple label at the moment
        nc_color header_color = c_white;
        const std::string header_string = _( "-- Notes: --" );
        SDL_Rect header_background_rect = {
            draw_point.x - padding,
            draw_point.y - padding,
            fontwidth * utf8_width( header_string ) + padding * 2,
            fontheight + padding * 2
        };
        geometry->rect( renderer, header_background_rect, SDL_Color{ 0, 0, 0, 175 } );
        draw_note_text( draw_point, header_string, header_color );
        draw_point.y += fontheight + padding * 2;

        const int starting_x = draw_point.x;

        for( auto &line : notes_window_text ) {
            const auto color_segments = split_by_color( line.second );
            std::stack<nc_color> color_stack;
            nc_color default_color = std::get<0>( line );
            color_stack.push( default_color );
            std::vector<std::tuple<nc_color, std::string>> colored_lines;

            draw_point.x = starting_x;

            int line_length = 0;
            for( auto seg : color_segments ) {
                if( seg.empty() ) {
                    continue;
                }

                if( seg[0] == '<' ) {
                    const color_tag_parse_result::tag_type type = update_color_stack(
                                color_stack, seg, report_color_error::no );
                    if( type != color_tag_parse_result::non_color_tag ) {
                        seg = rm_prefix( seg );
                    }
                }

                nc_color &color = color_stack.empty() ? default_color : color_stack.top();
                colored_lines.emplace_back( color, seg );
                line_length += utf8_width( seg );
            }

            // Draw background first for the whole line
            SDL_Rect background_rect = {
                draw_point.x - padding,
                draw_point.y - padding,
                fontwidth *line_length + padding * 2,
                fontheight + padding * 2
            };
            geometry->rect( renderer, background_rect, SDL_Color{ 0, 0, 0, 175 } );

            // Draw colored text segments
            for( auto &colored_line : colored_lines ) {
                std::string &text = std::get<1>( colored_line );
                draw_point.x = draw_note_text( draw_point, text, std::get<0>( colored_line ) ).x;
            }

            draw_point.y += fontheight + padding;
        }
    }

    printErrorIf( !SDL_SetRenderClipRect( renderer.get(), nullptr ),
                  "SDL_SetRenderClipRect failed" );
}

static bool draw_window( Font_Ptr &font, const catacurses::window &w, const point &offset,
                         const std::vector<world_panel_style::button> *panel_chrome = nullptr )
{
    if( scaling_factor > 1 ) {
        SetLogicalRenderSize( renderer.get(), WindowWidth / scaling_factor,
                                  WindowHeight / scaling_factor );
    }

    cata_cursesport::WINDOW *const win = w.get<cata_cursesport::WINDOW>();

#if defined(ENABLE_FP3D)
    // In the title screen the full-screen curses window is an alpha-only text
    // layer; the live tileset scene is painted behind it at presentation.
    const bool title_canvas = !panel_chrome && main_menu_demo_active &&
                              win->pos.x == 0 && win->pos.y == 0 &&
                              win->width >= TERMX - 1 && win->height >= TERMY - 1;
    const bool title_has_buttons = title_canvas && title_button_window.lock().get() == w.get();
    const auto slide_button_offset = [&]( const fp3d_menu::title_button &button ) {
        return fp3d_menu::title_slide_x_offset( button.slide_remaining,
                                               offset.x + ( button.x + button.width ) * font->width );
    };
    if( title_canvas ) {
        Uint8 r, g, b, a;
        SDL_GetRenderDrawColor( renderer.get(), &r, &g, &b, &a );
        SDL_SetRenderDrawColor( renderer.get(), 0, 0, 0, 0 );
        SDL_RenderClear( renderer.get() );
        SDL_SetRenderDrawColor( renderer.get(), r, g, b, a );
        // Draw the button surfaces underneath the existing localized text.
        if( title_has_buttons ) {
            for( const fp3d_menu::title_button &button : title_buttons ) {
                const point pos = offset + point( button.x * font->width + slide_button_offset( button ),
                                                  button.y * font->height );
                const int bw = button.width * font->width;
                const int bh = button.height * font->height;
                if( pos.x + bw <= 0 ) {
                    continue;
                }
                const int edge = std::max( 1, font->height / 12 );
                const SDL_Color border = button.selected ? SDL_Color{ 220, 163, 57, 255 } :
                                         SDL_Color{ 81, 83, 84, 255 };
                const SDL_Color fill = button.selected ? SDL_Color{ 74, 56, 32, 255 } :
                                       SDL_Color{ 31, 34, 37, 255 };
                if( bw > edge * 2 && bh > edge * 2 ) {
                    geometry->rect( renderer, pos, bw, bh, border );
                    geometry->rect( renderer, pos + point( edge, edge ),
                                    bw - 2 * edge, bh - 2 * edge, fill );
                    if( button.selected ) {
                        geometry->rect( renderer, pos + point( edge, edge ),
                                        std::max( 2, font->width / 3 ), bh - 2 * edge, border );
                    }
                }
            }
        }
    }
#else
    constexpr bool title_canvas = false;
#endif

    const auto panel_color = []( world_panel_style::rgb color ) {
        return SDL_Color{ color.r, color.g, color.b, 255 };
    };
    // TODO: Get this from UTF system to make sure it is exactly the kind of space we need
    static const std::string space_string = " ";

    const bool option_use_draw_ascii_lines_routine = get_option<bool>( "USE_DRAW_ASCII_LINES_ROUTINE" );
    bool update = false;
    for( int j = 0; j < win->height; j++ ) {
        if( !win->line[j].touched ) {
            continue;
        }

        // Although it would be simpler to clear the whole window at
        // once, the code sometimes creates overlapping windows. By
        // only clearing those lines that are touched, we avoid
        // clearing lines that were already drawn in a previous
        // window but are untouched in this one.
        if( !title_canvas && !panel_chrome ) {
            geometry->rect( renderer, point( win->pos.x * font->width, ( win->pos.y + j ) * font->height ),
                            win->width * font->width, font->height,
                            color_as_sdl( catacurses::black ) );
        }
        if( panel_chrome ) {
            for( const world_panel_style::button &button : *panel_chrome ) {
                if( button.y != j ) { continue; }
                const int width = button.width * font->width - 2;
                const int padding = button.padded ? font->height / 3 : 0;
                const int height = font->height - 2 + 2 * padding;
                if( width < 3 || height < 3 ) { continue; }
                const point pos = offset + point( button.x * font->width + 1, j * font->height + 1 - padding );
                if( button.row ) {
                    geometry->rect( renderer, pos, width, height,
                                    panel_color( world_panel_style::selected_row ) );
                    geometry->rect( renderer, pos, 2, height,
                                    panel_color( world_panel_style::accent ) );
                    continue;
                }
                const auto edge = button.focused || button.important ? world_panel_style::accent :
                                  world_panel_style::divider;
                const auto fill = button.important ? world_panel_style::primary :
                                  button.focused ? world_panel_style::selected_row : world_panel_style::inset;
                geometry->rect( renderer, pos, width, height, panel_color( edge ) );
                geometry->rect( renderer, pos + point( 1, 1 ), width - 2, height - 2,
                                panel_color( fill ) );
            }
        }
        update = true;
        win->line[j].touched = false;
#if defined(ENABLE_FP3D)
        const fp3d_menu::title_button *row_button = nullptr;
        int row_slide = 0;
        if( title_has_buttons ) {
            const auto it = std::find_if( title_buttons.begin(), title_buttons.end(),
            [j]( const fp3d_menu::title_button & b ) {
                return b.slide_remaining != 0 && b.y <= j && j < b.y + b.height;
            } );
            if( it != title_buttons.end() ) {
                row_button = &*it;
                row_slide = slide_button_offset( *it );
            }
        }
#endif
        for( int i = 0; i < win->width; i++ ) {
            const cursecell &cell = win->line[j].chars[i];

            point draw( offset + point( i * font->width, j * font->height ) );
#if defined(ENABLE_FP3D)
            // Move the localized label with the button surface, including CJK glyphs.
            if( row_button && row_button->x <= i && i < row_button->x + row_button->width ) {
                draw.x += row_slide;
                if( draw.x + 2 * font->width <= 0 ) {
                    continue;
                }
            }
#endif
            if( draw.x + font->width > WindowWidth || draw.y + font->height > WindowHeight ) {
                // Outside of the display area, would not render anyway
                continue;
            }

            if( cell.ch.empty() ) {
                continue; // second cell of a multi-cell character
            }

            // Spaces are used a lot, so this does help noticeably
            if( cell.ch == space_string ) {
                if( cell.BG != catacurses::black ) {
                    geometry->rect( renderer, draw, font->width, font->height,
                                    color_as_sdl( cell.BG ) );
                }
                continue;
            }
            const int codepoint = UTF8_getch( cell.ch );
            const catacurses::base_color FG = cell.FG;
            const catacurses::base_color BG = cell.BG;
            int cw = ( codepoint == UNKNOWN_UNICODE ) ? 1 : utf8_width( cell.ch );
            if( cw < 1 ) {
                // utf8_width() may return a negative width
                continue;
            }
            bool use_draw_ascii_lines_routine = option_use_draw_ascii_lines_routine;
            unsigned char uc = static_cast<unsigned char>( cell.ch[0] );
            switch( codepoint ) {
                case LINE_XOXO_UNICODE:
                    uc = LINE_XOXO_C;
                    break;
                case LINE_OXOX_UNICODE:
                    uc = LINE_OXOX_C;
                    break;
                case LINE_XXOO_UNICODE:
                    uc = LINE_XXOO_C;
                    break;
                case LINE_OXXO_UNICODE:
                    uc = LINE_OXXO_C;
                    break;
                case LINE_OOXX_UNICODE:
                    uc = LINE_OOXX_C;
                    break;
                case LINE_XOOX_UNICODE:
                    uc = LINE_XOOX_C;
                    break;
                case LINE_XXXO_UNICODE:
                    uc = LINE_XXXO_C;
                    break;
                case LINE_XXOX_UNICODE:
                    uc = LINE_XXOX_C;
                    break;
                case LINE_XOXX_UNICODE:
                    uc = LINE_XOXX_C;
                    break;
                case LINE_OXXX_UNICODE:
                    uc = LINE_OXXX_C;
                    break;
                case LINE_XXXX_UNICODE:
                    uc = LINE_XXXX_C;
                    break;
                case UNKNOWN_UNICODE:
                    use_draw_ascii_lines_routine = true;
                    break;
                default:
                    use_draw_ascii_lines_routine = false;
                    break;
            }
            if( cell.BG != catacurses::black ) {
                geometry->rect( renderer, draw, font->width * cw, font->height,
                                color_as_sdl( BG ) );
            }
            if( use_draw_ascii_lines_routine ) {
                font->draw_ascii_lines( renderer, geometry, uc, draw, FG );
            } else {
                font->OutputChar( renderer, geometry, cell.ch, draw, FG );
            }
        }
    }
    win->draw = false; //We drew the window, mark it as so

    return update;
}

static bool draw_window( Font_Ptr &font, const catacurses::window &w )
{
    cata_cursesport::WINDOW *const win = w.get<cata_cursesport::WINDOW>();
    // Use global font sizes here to make this independent of the
    // font used for this window.
    return draw_window( font, w, point( win->pos.x * ::fontwidth, win->pos.y * ::fontheight ) );
}

static void draw_creation_preview( const catacurses::window &w )
{
    const auto *win = w.get<cata_cursesport::WINDOW>();
    // Render inside the preview curses window, not after presenting the screen.
    // This preserves correct layering when creation dialogs open over it.
    if( win && creation_preview_character && w == creation_preview_window &&
        tilecontext && use_tiles && win->width > 6 && win->height > 8 ) {
        const SDL_Rect bounds = {
            ( win->pos.x + 2 ) * fontwidth,
            ( win->pos.y + 3 ) * fontheight,
            ( win->width - 4 ) * fontwidth,
            ( win->height - 6 ) * fontheight
        };
        tilecontext->draw_character_preview( *creation_preview_character, bounds,
                                             creation_preview_gear );
    }
}

void cata_cursesport::curses_drawwindow( const catacurses::window &w )
{
    if( scaling_factor > 1 ) {
        SetLogicalRenderSize( renderer.get(), WindowWidth / scaling_factor,
                                  WindowHeight / scaling_factor );
    }
    WINDOW *const win = w.get<WINDOW>();
    bool update = false;
    if( g && w == g->w_terrain && use_tiles ) {
#if defined(ENABLE_FP3D)
        fp3d_compositor::set_viewport( win->pos.x * fontwidth * scaling_factor,
                                      win->pos.y * fontheight * scaling_factor,
                                      TERRAIN_WINDOW_TERM_WIDTH * font->width * scaling_factor,
                                      TERRAIN_WINDOW_TERM_HEIGHT * font->height * scaling_factor,
                                      WindowWidth, WindowHeight );
#endif
#if defined(ENABLE_FP3D)
        if( fp3d_compositor::draw_menu_background( win->pos.x * fontwidth, win->pos.y * fontheight,
                TERRAIN_WINDOW_TERM_WIDTH * font->width, TERRAIN_WINDOW_TERM_HEIGHT * font->height ) ) {
            needupdate = true;
            return;
        }
#endif
        // color blocks overlay; drawn on top of tiles and on top of overlay strings (if any).
        color_block_overlay_container color_blocks;

        // Strings with colors do be drawn with map_font on top of tiles.
        std::multimap<point, formatted_text> overlay_strings;

        point pixel_offset = point::zero;
#if defined(ENABLE_FP3D)
        pixel_offset = modern_2d_pan();
        if( menu_demo_worker_mode ) {
            ::draw_native_menu_combat_effects();
        }
#endif
        // game::w_terrain can be drawn by the tilecontext.
        // skip the normal drawing code for it.
        tilecontext->draw(
            point( win->pos.x * fontwidth, win->pos.y * fontheight ),
            g->ter_view_p,
            TERRAIN_WINDOW_TERM_WIDTH * font->width,
            TERRAIN_WINDOW_TERM_HEIGHT * font->height,
            overlay_strings,
            color_blocks, pixel_offset );

        if( pixel_offset != point::zero ) {
            const SDL_Rect terrain_clip = { win->pos.x * fontwidth, win->pos.y * fontheight,
                                            TERRAIN_WINDOW_TERM_WIDTH * fontwidth,
                                            TERRAIN_WINDOW_TERM_HEIGHT * fontheight };
            SDL_SetRenderClipRect( renderer.get(), &terrain_clip );
        }

        // color blocks overlay
        if( !color_blocks.second.empty() ) {
            SDL_BlendMode blend_mode;
            GetRenderDrawBlendMode( renderer, blend_mode ); // save the current blend mode
            SetRenderDrawBlendMode( renderer, color_blocks.first ); // set the new blend mode
            for( const auto &e : color_blocks.second ) {
                geometry->rect( renderer, e.first, tilecontext->get_tile_width(),
                                tilecontext->get_tile_height(), e.second );
            }
            SetRenderDrawBlendMode( renderer, blend_mode ); // set the old blend mode
        }

        // overlay strings
        point prev_coord;
        int x_offset = 0;
        int alignment_offset = 0;
        for( const auto &iter : overlay_strings ) {
            const point coord = iter.first;
            const formatted_text ft = iter.second;

            // Strings at equal coords are displayed sequentially.
            if( coord != prev_coord ) {
                x_offset = 0;
            }

            // Calculate length of all strings in sequence to align them.
            if( x_offset == 0 ) {
                int full_text_length = 0;
                const auto range = overlay_strings.equal_range( coord );
                for( auto ri = range.first; ri != range.second; ++ri ) {
                    full_text_length += utf8_width( ri->second.text );
                }

                alignment_offset = 0;
                if( ft.alignment == text_alignment::center ) {
                    alignment_offset = full_text_length / 2;
                } else if( ft.alignment == text_alignment::right ) {
                    alignment_offset = full_text_length - 1;
                }
            }

            int width = 0;
            for( const char32_t ch : utf8_view( ft.text ) ) {
                const point p0( win->pos.x * fontwidth, win->pos.y * fontheight );
                const point p( coord + p0 + point( ( x_offset - alignment_offset + width ) * map_font->width, 0 ) );

                // Clip to window bounds.
                if( p.x < p0.x || p.x > p0.x + ( TERRAIN_WINDOW_TERM_WIDTH - 1 ) * font->width
                    || p.y < p0.y || p.y > p0.y + ( TERRAIN_WINDOW_TERM_HEIGHT - 1 ) * font->height ) {
                    continue;
                }

                // TODO: draw with outline / BG color for better readability
                map_font->OutputChar( renderer, geometry, utf32_to_utf8( ch ), p, ft.color );
                width += mk_wcwidth( ch );
            }

            prev_coord = coord;
            x_offset = width;
        }

        const auto sound_markers = sounds::get_realtime_markers();
        if( ( !npc_speech::active().empty() || !sound_markers.empty() )
#if defined(ENABLE_FP3D)
            && !fp3d_compositor::covers_map( get_map().get_abs( g->ter_view_p ) )
#endif
          ) {
            const SDL_Rect speech_clip{ win->pos.x * fontwidth, win->pos.y * fontheight,
                                        TERRAIN_WINDOW_TERM_WIDTH * font->width,
                                        TERRAIN_WINDOW_TERM_HEIGHT * font->height };
            SDL_SetRenderClipRect( renderer.get(), &speech_clip );
            for( const auto &speech : npc_speech::active() ) {
                const auto position = get_map().get_bub( speech.position() );
                const point head = tilecontext->player_to_screen( position.xy() ) +
                                   point( tilecontext->get_tile_width() / 2, 0 );
                draw_npc_speech_bubble( speech.text, head, speech_clip );
            }
            for( const sounds::realtime_sound_marker &marker : sound_markers ) {
                const tripoint_bub_ms position = get_map().get_bub( marker.position );
                const point tile_center = tilecontext->player_to_screen( position.xy() ) +
                                          point( tilecontext->get_tile_width() / 2,
                                                 tilecontext->get_tile_height() / 2 );
                draw_realtime_sound_marker( tile_center, speech_clip,
                                            position.z() - g->ter_view_p.z(), marker.opacity );
            }
            SDL_SetRenderClipRect( renderer.get(), nullptr );
        }

        if( pixel_offset != point::zero ) {
            SDL_SetRenderClipRect( renderer.get(), nullptr );
        }
#if defined(ENABLE_FP3D)
        // Only real gameplay's 2D terrain window feeds the title replay.
        if( menu_demo_worker_mode ) {
            set_menu_demo_terrain_bounds( { win->pos.x * fontwidth,
                                            win->pos.y * fontheight,
                                            TERRAIN_WINDOW_TERM_WIDTH * font->width,
                                            TERRAIN_WINDOW_TERM_HEIGHT * font->height } );
        }
#endif
        update = true;
    } else if( g && w == g->w_terrain && map_font ) {
        // When the terrain updates, predraw a black space around its edge
        // to keep various former interface elements from showing through the gaps

        //calculate width differences between map_font and font
        int partial_width = std::max( TERRAIN_WINDOW_TERM_WIDTH * fontwidth - TERRAIN_WINDOW_WIDTH *
                                      map_font->width, 0 );
        int partial_height = std::max( TERRAIN_WINDOW_TERM_HEIGHT * fontheight - TERRAIN_WINDOW_HEIGHT *
                                       map_font->height, 0 );
        //Gap between terrain and lower window edge
        if( partial_height > 0 ) {
            geometry->rect( renderer, point( win->pos.x * map_font->width,
                                             ( win->pos.y + TERRAIN_WINDOW_HEIGHT ) * map_font->height ),
                            TERRAIN_WINDOW_WIDTH * map_font->width + partial_width, partial_height,
                            color_as_sdl( catacurses::black ) );
        }
        //Gap between terrain and sidebar
        if( partial_width > 0 ) {
            geometry->rect( renderer, point( ( win->pos.x + TERRAIN_WINDOW_WIDTH ) * map_font->width,
                                             win->pos.y * map_font->height ),
                            partial_width,
                            TERRAIN_WINDOW_HEIGHT * map_font->height + partial_height,
                            color_as_sdl( catacurses::black ) );
        }
        // Special font for the terrain window
        update = draw_window( map_font, w );
    } else if( g && w == g->w_overmap && use_tiles && use_tiles_overmap ) {
        overmap_tilecontext->draw_om( win->pos, overmap_ui::redraw_info.center,
                                      overmap_ui::redraw_info.blink );
        update = true;
    } else if( g && w == g->w_overmap && overmap_font ) {
        // Special font for the terrain window
        update = draw_window( overmap_font, w );
    } else if( g && w == g->w_pixel_minimap && pixel_minimap_option ) {
        // ensure the space the minimap covers is "dirtied".
        // this is necessary when it's the only part of the sidebar being drawn
        // TODO: Figure out how to properly make the minimap code do whatever it is this does
        draw_window( font, w );

        // Make sure the entire minimap window is black before drawing.
        clear_window_area( w );
        tilecontext->draw_minimap(
            point( win->pos.x * fontwidth, win->pos.y * fontheight ),
        { get_player_character().pos_bub().xy(), g->ter_view_p.z() },
        win->width * font->width, win->height * font->height );
        update = true;

    } else {
        // Either not using tiles (tilecontext) or not the w_terrain window.
        update = draw_window( font, w );
    }
    if( update ) {
        draw_creation_preview( w );
    }
    if( update ) {
        needupdate = true;
    }
}

void world_panel_style::refresh_native( const catacurses::window &w,
                                       const std::vector<button> &chrome )
{
    const auto *win = w.get<cata_cursesport::WINDOW>();
    if( !win || !font ) {
        return;
    }
    const point origin( win->pos.x * fontwidth, win->pos.y * fontheight );
    // Set the same logical size as the native text and paint directly into
    // its SDL render target; this does not rely on an ImGui window or a
    // background surface registered by another screen.
    if( scaling_factor > 1 ) {
        SetLogicalRenderSize( renderer.get(), WindowWidth / scaling_factor,
                              WindowHeight / scaling_factor );
    }
    const SDL_FRect backdrop{ static_cast<float>( origin.x ), static_cast<float>( origin.y ),
                              static_cast<float>( win->width * font->width ),
                              static_cast<float>( win->height * font->height ) };
    const auto color = world_panel_style::surface;
    SDL_SetRenderDrawColor( renderer.get(), color.r, color.g, color.b, 255 );
    SDL_RenderFillRect( renderer.get(), &backdrop );
    auto *native = w.get<cata_cursesport::WINDOW>();
    for( auto &line : native->line ) {
        line.touched = true;
    }
    const bool updated = draw_window( font, w, origin, &chrome );
    if( updated ) {
        draw_creation_preview( w );
    }
    needupdate = updated || needupdate;
}

static int alt_buffer = 0;
static bool alt_down = false;

static void begin_alt_code()
{
    alt_buffer = 0;
    alt_down = true;
}

static bool add_alt_code( char c )
{
    if( alt_down && c >= '0' && c <= '9' ) {
        alt_buffer = alt_buffer * 10 + ( c - '0' );
        return true;
    }
    return false;
}

static int end_alt_code()
{
    alt_down = false;
    return alt_buffer;
}

static SDL_Keycode sdl_keycode_opposite_arrow( SDL_Keycode key )
{
    switch( key ) {
        case SDLK_UP:
            return SDLK_DOWN;
        case SDLK_DOWN:
            return SDLK_UP;
        case SDLK_LEFT:
            return SDLK_RIGHT;
        case SDLK_RIGHT:
            return SDLK_LEFT;
    }
    return 0;
}

static bool sdl_keycode_is_arrow( SDL_Keycode key )
{
    return static_cast<bool>( sdl_keycode_opposite_arrow( key ) );
}

static int arrow_combo_to_numpad( SDL_Keycode mod, SDL_Keycode key )
{
    if( ( mod == SDLK_UP    && key == SDLK_RIGHT ) ||
        ( mod == SDLK_RIGHT && key == SDLK_UP ) ) {
        return KEY_NUM( 9 );
    }
    if( mod == SDLK_UP    && key == SDLK_UP ) {
        return KEY_NUM( 8 );
    }
    if( ( mod == SDLK_UP    && key == SDLK_LEFT ) ||
        ( mod == SDLK_LEFT  && key == SDLK_UP ) ) {
        return KEY_NUM( 7 );
    }
    if( mod == SDLK_RIGHT && key == SDLK_RIGHT ) {
        return KEY_NUM( 6 );
    }
    if( mod == sdl_keycode_opposite_arrow( key ) ) {
        return KEY_NUM( 5 );
    }
    if( mod == SDLK_LEFT  && key == SDLK_LEFT ) {
        return KEY_NUM( 4 );
    }
    if( ( mod == SDLK_DOWN  && key == SDLK_RIGHT ) ||
        ( mod == SDLK_RIGHT && key == SDLK_DOWN ) ) {
        return KEY_NUM( 3 );
    }
    if( mod == SDLK_DOWN  && key == SDLK_DOWN ) {
        return KEY_NUM( 2 );
    }
    if( ( mod == SDLK_DOWN  && key == SDLK_LEFT ) ||
        ( mod == SDLK_LEFT  && key == SDLK_DOWN ) ) {
        return KEY_NUM( 1 );
    }
    return 0;
}

static int arrow_combo_modifier = 0;

static int handle_arrow_combo( SDL_Keycode key )
{
    if( !arrow_combo_modifier ) {
        arrow_combo_modifier = key;
        return 0;
    }
    return arrow_combo_to_numpad( arrow_combo_modifier, key );
}

static void end_arrow_combo()
{
    arrow_combo_modifier = 0;
}

/**
 * Translate SDL key codes to key identifiers used by ncurses, this
 * allows the input_manager to only consider those.
 * @return 0 if the input can not be translated (unknown key?),
 * -1 when a ALT+number sequence has been started,
 * or something that a call to ncurses getch would return.
 */
static int sdl_keysym_to_curses( const SDL_KeyboardEvent &keysym )
{

    const std::string diag_mode = get_option<std::string>( "DIAG_MOVE_WITH_MODIFIERS_MODE" );

    if( diag_mode == "mode1" ) {
        if( keysym.mod & SDL_KMOD_CTRL && sdl_keycode_is_arrow( keysym.key ) ) {
            return handle_arrow_combo( keysym.key );
        } else {
            end_arrow_combo();
        }
    }

    if( diag_mode == "mode2" ) {
        //Shift + Cursor Arrow (diagonal clockwise)
        if( keysym.mod & SDL_KMOD_SHIFT ) {
            switch( keysym.key ) {
                case SDLK_LEFT:
                    return inp_mngr.get_first_char_for_action( "LEFTUP" );
                case SDLK_RIGHT:
                    return inp_mngr.get_first_char_for_action( "RIGHTDOWN" );
                case SDLK_UP:
                    return inp_mngr.get_first_char_for_action( "RIGHTUP" );
                case SDLK_DOWN:
                    return inp_mngr.get_first_char_for_action( "LEFTDOWN" );
            }
        }
        //Ctrl + Cursor Arrow (diagonal counter-clockwise)
        if( keysym.mod & SDL_KMOD_CTRL ) {
            switch( keysym.key ) {
                case SDLK_LEFT:
                    return inp_mngr.get_first_char_for_action( "LEFTDOWN" );
                case SDLK_RIGHT:
                    return inp_mngr.get_first_char_for_action( "RIGHTUP" );
                case SDLK_UP:
                    return inp_mngr.get_first_char_for_action( "LEFTUP" );
                case SDLK_DOWN:
                    return inp_mngr.get_first_char_for_action( "RIGHTDOWN" );
            }
        }
    }

    if( diag_mode == "mode3" ) {
        //Shift + Cursor Left/RightArrow
        if( keysym.mod & SDL_KMOD_SHIFT ) {
            switch( keysym.key ) {
                case SDLK_LEFT:
                    return inp_mngr.get_first_char_for_action( "LEFTUP" );
                case SDLK_RIGHT:
                    return inp_mngr.get_first_char_for_action( "RIGHTUP" );
            }
        }
        //Ctrl + Cursor Left/Right Arrow
        if( keysym.mod & SDL_KMOD_CTRL ) {
            switch( keysym.key ) {
                case SDLK_LEFT:
                    return inp_mngr.get_first_char_for_action( "LEFTDOWN" );
                case SDLK_RIGHT:
                    return inp_mngr.get_first_char_for_action( "RIGHTDOWN" );
            }
        }
    }

    if( diag_mode == "mode4" ) {
        if( ( keysym.mod & SDL_KMOD_SHIFT ) || ( keysym.mod & SDL_KMOD_CTRL ) ) {
            const bool *s = SDL_GetKeyboardState( nullptr );
            const int count = s[SDL_SCANCODE_LEFT] + s[SDL_SCANCODE_RIGHT] + s[SDL_SCANCODE_UP] +
                              s[SDL_SCANCODE_DOWN];
            if( count == 2 ) {
                switch( keysym.key ) {
                    case SDLK_LEFT:
                        if( s[SDL_SCANCODE_UP] ) {
                            return inp_mngr.get_first_char_for_action( "LEFTUP" );
                        }
                        if( s[SDL_SCANCODE_DOWN] ) {
                            return inp_mngr.get_first_char_for_action( "LEFTDOWN" );
                        }
                        return 0;
                    case SDLK_RIGHT:
                        if( s[SDL_SCANCODE_UP] ) {
                            return inp_mngr.get_first_char_for_action( "RIGHTUP" );
                        }
                        if( s[SDL_SCANCODE_DOWN] ) {
                            return inp_mngr.get_first_char_for_action( "RIGHTDOWN" );
                        }
                        return 0;
                    case SDLK_UP:
                        if( s[SDL_SCANCODE_LEFT] ) {
                            return inp_mngr.get_first_char_for_action( "LEFTUP" );
                        }
                        if( s[SDL_SCANCODE_RIGHT] ) {
                            return inp_mngr.get_first_char_for_action( "RIGHTUP" );
                        }
                        return 0;
                    case SDLK_DOWN:
                        if( s[SDL_SCANCODE_LEFT] ) {
                            return inp_mngr.get_first_char_for_action( "LEFTDOWN" );
                        }
                        if( s[SDL_SCANCODE_RIGHT] ) {
                            return inp_mngr.get_first_char_for_action( "RIGHTDOWN" );
                        }
                        return 0;
                }
            } else if( count > 0 ) {
                return 0;
            }
        }
    }

    if( keysym.mod & SDL_KMOD_CTRL && keysym.key >= 'a' && keysym.key <= 'z' ) {
        // ASCII ctrl codes, ^A through ^Z.
        return keysym.key - 'a' + '\1';
    }
    switch( keysym.key ) {
        // This is special: allow entering a Unicode character with ALT+number
        case SDLK_RALT:
        case SDLK_LALT:
            begin_alt_code();
            return -1;
        // The following are simple translations:
        case SDLK_KP_ENTER:
            return KEY_ENTER;
        case SDLK_RETURN:
        case SDLK_RETURN2:
            return '\n';
        case SDLK_BACKSPACE:
        case SDLK_KP_BACKSPACE:
            return KEY_BACKSPACE;
        case SDLK_DELETE:
            return KEY_DC;
        case SDLK_ESCAPE:
            return KEY_ESCAPE;
        case SDLK_TAB:
            if( keysym.mod & SDL_KMOD_SHIFT ) {
                return KEY_BTAB;
            }
            return '\t';
        case SDLK_LEFT:
            return KEY_LEFT;
        case SDLK_RIGHT:
            return KEY_RIGHT;
        case SDLK_UP:
            return KEY_UP;
        case SDLK_DOWN:
            return KEY_DOWN;
        case SDLK_PAGEUP:
            return KEY_PPAGE;
        case SDLK_PAGEDOWN:
            return KEY_NPAGE;
        case SDLK_HOME:
            return KEY_HOME;
        case SDLK_END:
            return KEY_END;
        case SDLK_F1:
            return KEY_F( 1 );
        case SDLK_F2:
            return KEY_F( 2 );
        case SDLK_F3:
            return KEY_F( 3 );
        case SDLK_F4:
            return KEY_F( 4 );
        case SDLK_F5:
            return KEY_F( 5 );
        case SDLK_F6:
            return KEY_F( 6 );
        case SDLK_F7:
            return KEY_F( 7 );
        case SDLK_F8:
            return KEY_F( 8 );
        case SDLK_F9:
            return KEY_F( 9 );
        case SDLK_F10:
            return KEY_F( 10 );
        case SDLK_F11:
            return KEY_F( 11 );
        case SDLK_F12:
            return KEY_F( 12 );
        case SDLK_F13:
            return KEY_F( 13 );
        case SDLK_F14:
            return KEY_F( 14 );
        case SDLK_F15:
            return KEY_F( 15 );
        // Every other key is ignored as there is no curses constant for it.
        // TODO: add more if you find more.
        default:
            return 0;
    }
}

input_event sdl_keysym_to_keycode_evt( const SDL_KeyboardEvent &keysym )
{
    switch( keysym.key ) {
        case SDLK_LCTRL:
        case SDLK_LSHIFT:
        case SDLK_LALT:
        case SDLK_RCTRL:
        case SDLK_RSHIFT:
        case SDLK_RALT:
#if defined(ENABLE_FP3D)
            if( fp3d_input::modifier_binding_editor() ) {
                return input_event( keysym.key, input_event_t::keyboard_code );
            }
#endif
            return input_event();
    }
    input_event evt;
    evt.type = input_event_t::keyboard_code;
    if( keysym.mod & SDL_KMOD_CTRL ) {
        evt.modifiers.emplace( keymod_t::ctrl );
    }
    if( keysym.mod & SDL_KMOD_ALT ) {
        evt.modifiers.emplace( keymod_t::alt );
    }
    if( keysym.mod & SDL_KMOD_SHIFT ) {
        evt.modifiers.emplace( keymod_t::shift );
    }
    evt.sequence.emplace_back( keysym.key );
    return evt;
}

bool handle_resize( int w, int h )
{
    if( w <= 0 || h <= 0 || ( w == WindowWidth && h == WindowHeight ) ) {
        return false;
    }
    WindowWidth = w;
    WindowHeight = h;
    // A minimal window size is set during initialization, but some platforms ignore
    // the minimum size so we clamp the terminal size here for extra safety.
    TERMINAL_WIDTH = std::max( WindowWidth / fontwidth / scaling_factor, EVEN_MINIMUM_TERM_WIDTH );
    TERMINAL_HEIGHT = std::max( WindowHeight / fontheight / scaling_factor, EVEN_MINIMUM_TERM_HEIGHT );
    need_invalidate_framebuffers = true;
    catacurses::stdscr = catacurses::newwin( TERMINAL_HEIGHT, TERMINAL_WIDTH, point::zero );
    throwErrorIf( !SetupRenderTarget(), "SetupRenderTarget failed" );
    game_ui::init_ui();
    ui_manager::screen_resized();
    return true;
}

void resize_term( const int cell_w, const int cell_h )
{
    int w = cell_w * fontwidth * scaling_factor;
    int h = cell_h * fontheight * scaling_factor;
    SDL_SetWindowSize( window.get(), w, h );
    SDL_GetWindowSize( window.get(), &w, &h );
    handle_resize( w, h );
}

void toggle_fullscreen_window()
{
    // Can't enter fullscreen on Emscripten.
#if defined(EMSCRIPTEN)
    return;
#endif

    static int restore_win_w = get_option<int>( "TERMINAL_X" ) * fontwidth * scaling_factor;
    static int restore_win_h = get_option<int>( "TERMINAL_Y" ) * fontheight * scaling_factor;

    if( fullscreen ) {
        if( printErrorIf( !SDL_SetWindowFullscreen( window.get(), 0 ),
                          "SDL_SetWindowFullscreen failed" ) ) {
            return;
        }
        SDL_RestoreWindow( window.get() );
        SDL_SetWindowSize( window.get(), restore_win_w, restore_win_h );
        SDL_SetWindowMinimumSize( window.get(), fontwidth * EVEN_MINIMUM_TERM_WIDTH * scaling_factor,
                                  fontheight * EVEN_MINIMUM_TERM_HEIGHT * scaling_factor );
    } else {
        restore_win_w = WindowWidth;
        restore_win_h = WindowHeight;
        if( printErrorIf( !SDL_SetWindowFullscreen( window.get(), true ),
                          "SDL_SetWindowFullscreen failed" ) ) {
            return;
        }
    }
    int nw = 0;
    int nh = 0;
    SDL_GetWindowSize( window.get(), &nw, &nh );
    handle_resize( nw, nh );
    fullscreen = !fullscreen;
}

#if defined(__ANDROID__)
static float finger_down_x = -1.0f; // in pixels
static float finger_down_y = -1.0f; // in pixels
static float finger_curr_x = -1.0f; // in pixels
static float finger_curr_y = -1.0f; // in pixels
static float second_finger_down_x = -1.0f; // in pixels
static float second_finger_down_y = -1.0f; // in pixels
static float second_finger_curr_x = -1.0f; // in pixels
static float second_finger_curr_y = -1.0f; // in pixels
static float third_finger_down_x = -1.0f; // in pixels
static float third_finger_down_y = -1.0f; // in pixels
static float third_finger_curr_x = -1.0f; // in pixels
static float third_finger_curr_y = -1.0f; // in pixels
// when did the first finger start touching the screen? 0 if not touching, otherwise the time in milliseconds.
static uint32_t finger_down_time = 0;
// the last time we repeated input for a finger hold, 0 if not touching, otherwise the time in milliseconds.
static uint32_t finger_repeat_time = 0;
// the last time a single tap was detected. used for double-tap detection.
static uint32_t last_tap_time = 0;
// when did the hardware back button start being pressed? 0 if not touching, otherwise the time in milliseconds.
static uint32_t ac_back_down_time = 0;
// has a second finger touched the screen while the first was touching?
static bool is_two_finger_touch = false;
// has a third finger touched the screen while the first and second were touching?
static bool is_three_finger_touch = false;
// did this touch start on a quick shortcut?
static bool is_quick_shortcut_touch = false;
static bool quick_shortcuts_toggle_handled = false;
// the current finger repeat delay - will be somewhere between the min/max values depending on user input
uint32_t finger_repeat_delay = 500;
// should we make sure the sdl surface is visible? set to true whenever the SDL window is shown.
static bool needs_sdl_surface_visibility_refresh = true;

// Quick shortcuts container: maps the touch input context category (std::string) to a std::list of input_events.
using quick_shortcuts_t = std::list<input_event>;
std::map<std::string, quick_shortcuts_t> quick_shortcuts_map;

// A copy of the last known input_context from the input manager. It's important this is a copy, as there are times
// the input manager has an empty input_context (eg. when player is moving over slow objects) and we don't want our
// quick shortcuts to disappear momentarily.
input_context touch_input_context;

std::string get_quick_shortcut_name( const std::string &category )
{
    if( category == "DEFAULTMODE" &&
        g->check_zone( zone_type_id( "NO_AUTO_PICKUP" ), get_player_character().pos_bub() ) &&
        get_option<bool>( "ANDROID_SHORTCUT_ZONE" ) ) {
        return "DEFAULTMODE____SHORTCUTS";
    }
    return category;
}

float android_get_display_density()
{
    JNIEnv *env = ( JNIEnv * )SDL_GetAndroidJNIEnv();
    jobject activity = ( jobject )SDL_GetAndroidActivity();
    jclass clazz( env->GetObjectClass( activity ) );
    jmethodID method_id = env->GetMethodID( clazz, "getDisplayDensity", "()F" );
    jfloat ans = env->CallFloatMethod( activity, method_id );
    env->DeleteLocalRef( activity );
    env->DeleteLocalRef( clazz );
    return ans;
}

// given the active quick shortcuts, returns the dimensions of each quick shortcut button.
void get_quick_shortcut_dimensions( quick_shortcuts_t &qsl, float &border, float &width,
                                    float &height )
{
    const float shortcut_dimensions_authored_density = 3.0f; // 480p xxhdpi
    float screen_density_scale = android_get_display_density() / shortcut_dimensions_authored_density;
    border = std::floor( screen_density_scale * get_option<int>( "ANDROID_SHORTCUT_BORDER" ) );
    width = std::floor( screen_density_scale * get_option<int>( "ANDROID_SHORTCUT_WIDTH_MAX" ) );
    float min_width = std::floor( screen_density_scale * std::min(
                                      get_option<int>( "ANDROID_SHORTCUT_WIDTH_MIN" ),
                                      get_option<int>( "ANDROID_SHORTCUT_WIDTH_MAX" ) ) );
    float usable_window_width = WindowWidth * get_option<int>( "ANDROID_SHORTCUT_SCREEN_PERCENTAGE" ) *
                                0.01f;
    if( width * qsl.size() > usable_window_width ) {
        width *= usable_window_width / ( width * qsl.size() );
        if( width < min_width ) {
            width = min_width;
        }
    }
    width = std::floor( width );
    height = std::floor( screen_density_scale * get_option<int>( "ANDROID_SHORTCUT_HEIGHT" ) );
}

// Returns the quick shortcut (if any) under the finger's current position, or finger down position if down == true
input_event *get_quick_shortcut_under_finger( bool down = false )
{

    if( !quick_shortcuts_enabled ) {
        return NULL;
    }

    quick_shortcuts_t &qsl = quick_shortcuts_map[get_quick_shortcut_name(
                                 touch_input_context.get_category() )];

    float border, width, height;
    get_quick_shortcut_dimensions( qsl, border, width, height );

    float finger_y = down ? finger_down_y : finger_curr_y;
    if( finger_y < WindowHeight - height ) {
        return NULL;
    }

    int i = 0;
    bool shortcut_right = get_option<std::string>( "ANDROID_SHORTCUT_POSITION" ) == "right";
    float finger_x = down ? finger_down_x : finger_curr_x;
    for( std::list<input_event>::iterator it = qsl.begin(); it != qsl.end(); ++it ) {
        if( ( i + 1 ) * width > WindowWidth * get_option<int>( "ANDROID_SHORTCUT_SCREEN_PERCENTAGE" ) *
            0.01f ) {
            continue;
        }
        i++;
        if( shortcut_right ) {
            if( finger_x > WindowWidth - ( i * width ) ) {
                return &( *it );
            }
        } else {
            if( finger_x < i * width ) {
                return &( *it );
            }
        }
    }

    return NULL;
}

// when pre-populating a quick shortcut list with defaults, ignore these actions (since they're all handleable by native touch operations)
bool ignore_action_for_quick_shortcuts( const std::string &action )
{
    return ( action == "UP"
             || action == "DOWN"
             || action == "LEFT"
             || action == "RIGHT"
             || action == "LEFTUP"
             || action == "LEFTDOWN"
             || action == "RIGHTUP"
             || action == "RIGHTDOWN"
             || action == "QUIT"
             || action == "CONFIRM"
             || action == "MOVE_SINGLE_ITEM" // maps to ENTER
             || action == "MOVE_ARMOR" // maps to ENTER
             || action == "ANY_INPUT"
             || action ==
             "DELETE_TEMPLATE" // strictly we shouldn't have this one, but I don't like seeing the "d" on the main menu by default. :)
           );
}

// Adds a quick shortcut to a quick_shortcut list, setting shortcut_last_used_action_counter accordingly.
void add_quick_shortcut( quick_shortcuts_t &qsl, input_event &event, bool back,
                         bool reset_shortcut_last_used_action_counter )
{
    if( reset_shortcut_last_used_action_counter && g ) {
        event.shortcut_last_used_action_counter =
            g->get_user_action_counter();    // only used for DEFAULTMODE
    }
    if( back ) {
        qsl.push_back( event );
    } else {
        qsl.push_front( event );
    }
}

// Given a quick shortcut list and a specific key, move that key to the front or back of the list.
void reorder_quick_shortcut( quick_shortcuts_t &qsl, int key, bool back )
{
    for( const auto &event : qsl ) {
        if( event.get_first_input() == key ) {
            input_event event_copy = event;
            qsl.remove( event );
            add_quick_shortcut( qsl, event_copy, back, false );
            break;
        }
    }
}

void reorder_quick_shortcuts( quick_shortcuts_t &qsl )
{
    // Do some manual reordering to make transitions between input contexts more consistent
    // Desired order of keys: < > BACKTAB TAB PPAGE NPAGE . . . . ?
    bool shortcut_right = get_option<std::string>( "ANDROID_SHORTCUT_POSITION" ) == "right";
    if( shortcut_right ) {
        reorder_quick_shortcut( qsl, KEY_PPAGE, false ); // paging control
        reorder_quick_shortcut( qsl, KEY_NPAGE, false );
        reorder_quick_shortcut( qsl, KEY_BTAB, false ); // secondary tabs after that
        reorder_quick_shortcut( qsl, '\t', false );
        reorder_quick_shortcut( qsl, '<', false ); // tabs next
        reorder_quick_shortcut( qsl, '>', false );
        reorder_quick_shortcut( qsl, '?', false ); // help at the start
    } else {
        reorder_quick_shortcut( qsl, KEY_NPAGE, false );
        reorder_quick_shortcut( qsl, KEY_PPAGE, false ); // paging control
        reorder_quick_shortcut( qsl, '\t', false );
        reorder_quick_shortcut( qsl, KEY_BTAB, false ); // secondary tabs after that
        reorder_quick_shortcut( qsl, '>', false );
        reorder_quick_shortcut( qsl, '<', false ); // tabs next
        reorder_quick_shortcut( qsl, '?', false ); // help at the start
    }
}

int choose_best_key_for_action( const std::string &action, const std::string &category )
{
    const std::vector<input_event> &events = inp_mngr.get_input_for_action( action, category );
    int best_key = -1;
    for( const auto &events_event : events ) {
        if( events_event.type == input_event_t::keyboard_char && events_event.sequence.size() == 1 ) {
            bool is_ascii_char = isprint( events_event.sequence.front() ) &&
                                 events_event.sequence.front() < 0xFF;
            bool is_best_ascii_char = best_key >= 0 && isprint( best_key ) && best_key < 0xFF;
            if( best_key < 0 || ( is_ascii_char && !is_best_ascii_char ) ) {
                best_key = events_event.sequence.front();
            }
        }
    }
    return best_key;
}

bool add_key_to_quick_shortcuts( int key, const std::string &category, bool back )
{
    if( key > 0 ) {
        quick_shortcuts_t &qsl = quick_shortcuts_map[get_quick_shortcut_name( category )];
        input_event event = input_event( key, input_event_t::keyboard_char );
        quick_shortcuts_t::iterator it = std::find( qsl.begin(), qsl.end(), event );
        if( it != qsl.end() ) { // already exists
            ( *it ).shortcut_last_used_action_counter =
                g->get_user_action_counter(); // make sure we refresh shortcut usage
        } else {
            add_quick_shortcut( qsl, event, back,
                                true ); // doesn't exist, add it to the shortcuts and refresh shortcut usage
            return true;
        }
    }
    return false;
}
bool add_best_key_for_action_to_quick_shortcuts( std::string action_str,
        const std::string &category, bool back )
{
    int best_key = choose_best_key_for_action( action_str, category );
    return add_key_to_quick_shortcuts( best_key, category, back );
}

bool add_best_key_for_action_to_quick_shortcuts( action_id action, const std::string &category,
        bool back )
{
    return add_best_key_for_action_to_quick_shortcuts( action_ident( action ), category, back );
}

void remove_action_from_quick_shortcuts( std::string action_str, const std::string &category )
{
    quick_shortcuts_t &qsl = quick_shortcuts_map[get_quick_shortcut_name( category )];
    const std::vector<input_event> &events = inp_mngr.get_input_for_action( action_str, category );
    for( const auto &event : events ) {
        qsl.remove( event );
    }
}

void remove_action_from_quick_shortcuts( action_id action, const std::string &category )
{
    remove_action_from_quick_shortcuts( action_ident( action ), category );
}

// Returns true if an expired action was removed
bool remove_expired_actions_from_quick_shortcuts( const std::string &category )
{
    int remove_turns = get_option<int>( "ANDROID_SHORTCUT_REMOVE_TURNS" );
    if( remove_turns <= 0 ) {
        return false;
    }

    // This should only ever be used on "DEFAULTMODE" category for gameplay shortcuts
    if( category != "DEFAULTMODE" ) {
        return false;
    }

    bool ret = false;
    quick_shortcuts_t &qsl = quick_shortcuts_map[get_quick_shortcut_name( category )];
    quick_shortcuts_t::iterator it = qsl.begin();
    while( it != qsl.end() ) {
        if( g->get_user_action_counter() - ( *it ).shortcut_last_used_action_counter > remove_turns ) {
            it = qsl.erase( it );
            ret = true;
        } else {
            ++it;
        }
    }
    return ret;
}

void remove_stale_inventory_quick_shortcuts()
{
    if( get_option<bool>( "ANDROID_INVENTORY_AUTOADD" ) ) {
        quick_shortcuts_t &qsl = quick_shortcuts_map["INVENTORY"];
        quick_shortcuts_t::iterator it = qsl.begin();
        bool in_inventory;
        int key;
        bool valid;
        while( it != qsl.end() ) {
            key = ( *it ).get_first_input();
            valid = inv_chars.valid( key );
            in_inventory = false;
            if( valid ) {
                Character &player_character = get_player_character();
                in_inventory = player_character.inv->invlet_to_position( key ) != INT_MIN;
                if( !in_inventory ) {
                    // We couldn't find this item in the inventory, let's check worn items
                    std::optional<const item *> item = player_character.worn.item_worn_with_inv_let( key );
                    if( item ) {
                        in_inventory = true;
                    }
                }
                if( !in_inventory ) {
                    // We couldn't find it in worn items either, check weapon held
                    item_location wielded = player_character.get_wielded_item();
                    if( wielded && wielded->invlet == key ) {
                        in_inventory = true;
                    }
                }
            }
            if( valid && !in_inventory ) {
                it = qsl.erase( it );
            } else {
                ++it;
            }
        }
    }
}

// Draw preview of terminal size when adjusting values
void draw_terminal_size_preview()
{
    bool preview_terminal_dirty = preview_terminal_width != get_option<int>( "TERMINAL_X" ) * fontwidth
                                  ||
                                  preview_terminal_height != get_option<int>( "TERMINAL_Y" ) * fontheight;
    if( preview_terminal_dirty ||
        ( preview_terminal_change_time > 0 && SDL_GetTicks() - preview_terminal_change_time < 1000 ) ) {
        if( preview_terminal_dirty ) {
            preview_terminal_width = get_option<int>( "TERMINAL_X" ) * fontwidth;
            preview_terminal_height = get_option<int>( "TERMINAL_Y" ) * fontheight;
            preview_terminal_change_time = SDL_GetTicks();
        }
        SetRenderDrawColor( renderer, 255, 255, 255, 255 );
        SDL_Rect previewrect = get_android_render_rect( preview_terminal_width, preview_terminal_height );
        RenderRectPixels( renderer.get(), &previewrect );
        SetRenderDrawColor( renderer, 0, 0, 0, 255 );
    }
}

// Draw quick shortcuts on top of the game view
void draw_quick_shortcuts()
{

    if( !quick_shortcuts_enabled ||
        SDL_TextInputActive( window.get() ) ||
        ( get_option<bool>( "ANDROID_HIDE_HOLDS" ) && !is_quick_shortcut_touch && finger_down_time > 0 &&
          SDL_GetTicks() - finger_down_time >= static_cast<uint32_t>(
              get_option<int>( "ANDROID_INITIAL_DELAY" ) ) ) ) { // player is swipe + holding in a direction
        return;
    }

    bool shortcut_right = get_option<std::string>( "ANDROID_SHORTCUT_POSITION" ) == "right";
    std::string &category = touch_input_context.get_category();
    bool is_default_mode = category == "DEFAULTMODE";
    quick_shortcuts_t &qsl = quick_shortcuts_map[get_quick_shortcut_name( category )];
    if( qsl.empty() || !touch_input_context.get_registered_manual_keys().empty() ) {
        if( category == "DEFAULTMODE" ) {
            const std::string default_gameplay_shortcuts =
                get_option<std::string>( "ANDROID_SHORTCUT_DEFAULTS" );
            for( const auto &c : default_gameplay_shortcuts ) {
                add_key_to_quick_shortcuts( c, category, true );
            }
        } else {
            // This is an empty quick-shortcuts list, let's pre-populate it as best we can from the input context

            // For manual key lists, force-clear them each time since there's no point allowing custom bindings anyway
            if( !touch_input_context.get_registered_manual_keys().empty() ) {
                qsl.clear();
            }

            // First process registered actions
            std::vector<std::string> &registered_actions = touch_input_context.get_registered_actions();
            for( std::vector<std::string>::iterator it = registered_actions.begin();
                 it != registered_actions.end(); ++it ) {
                std::string &action = *it;
                if( ignore_action_for_quick_shortcuts( action ) ) {
                    continue;
                }

                add_best_key_for_action_to_quick_shortcuts( action, category, !shortcut_right );
            }

            // Then process manual keys
            std::vector<input_context::manual_key> &registered_manual_keys =
                touch_input_context.get_registered_manual_keys();
            for( const auto &manual_key : registered_manual_keys ) {
                input_event event( manual_key.key, input_event_t::keyboard_char );
                add_quick_shortcut( qsl, event, !shortcut_right, true );
            }
        }
    }

    // Only reorder quick shortcuts for non-gameplay lists that are likely to have navigational menu stuff
    if( !is_default_mode ) {
        reorder_quick_shortcuts( qsl );
    }

    float border, width, height;
    get_quick_shortcut_dimensions( qsl, border, width, height );
    input_event *hovered_quick_shortcut = get_quick_shortcut_under_finger();
    SDL_Rect rect;
    bool hovered, show_hint;
    int i = 0;
    for( std::list<input_event>::iterator it = qsl.begin(); it != qsl.end(); ++it ) {
        if( ( i + 1 ) * width > WindowWidth * get_option<int>( "ANDROID_SHORTCUT_SCREEN_PERCENTAGE" ) *
            0.01f ) {
            continue;
        }
        input_event &event = *it;
        std::string text = event.text;
        int key = event.get_first_input();
        float default_text_scale = std::floor( 0.75f * ( height /
                                               font->height ) ); // default for single character strings
        float text_scale = default_text_scale;
        if( text.empty() || text == " " ) {
            text = inp_mngr.get_keyname( key, event.type );
            text_scale = std::min( text_scale, 0.75f * ( width / ( font->width * utf8_width( text ) ) ) );
        }
        hovered = is_quick_shortcut_touch && hovered_quick_shortcut == &event;
        show_hint = hovered &&
                    SDL_GetTicks() - finger_down_time > static_cast<uint32_t>
                    ( get_option<int>( "ANDROID_INITIAL_DELAY" ) );
        std::string hint_text;
        if( show_hint ) {
            if( touch_input_context.get_category() == "INVENTORY" && inv_chars.valid( key ) ) {
                Character &player_character = get_player_character();
                // Special case for inventory items - show the inventory item name as help text
                hint_text = player_character.inv->find_item( player_character.inv->invlet_to_position(
                                key ) ).display_name();
                if( hint_text == "none" ) {
                    // We couldn't find this item in the inventory, let's check worn items
                    std::optional<const item *> item = player_character.worn.item_worn_with_inv_let( key );
                    if( item ) {
                        hint_text = item.value()->display_name();
                    }
                }
                if( hint_text == "none" ) {
                    // We couldn't find it in worn items either, must be weapon held
                    item_location wielded = player_character.get_wielded_item();
                    if( wielded && wielded->invlet == key ) {
                        hint_text = player_character.get_wielded_item()->display_name();
                    }
                }
            } else {
                // All other screens - try and show the action name, either from registered actions or manually registered keys
                hint_text = touch_input_context.get_action_name( touch_input_context.input_to_action( event ) );
                if( hint_text == "ERROR" ) {
                    hint_text = touch_input_context.get_action_name_for_manual_key( key );
                }
            }
            if( hint_text == "ERROR" || hint_text == "none" || hint_text.empty() ) {
                show_hint = false;
            }
        }
        if( shortcut_right )
            rect = { WindowWidth - static_cast<int>( ( i + 1 ) * width + border ), static_cast<int>( WindowHeight - height ), static_cast<int>( width - border * 2 ), static_cast<int>( height ) };
        else
            rect = { static_cast<int>( i * width + border ), static_cast<int>( WindowHeight - height ), static_cast<int>( width - border * 2 ), static_cast<int>( height ) };
        if( hovered ) {
            SetRenderDrawColor( renderer, 0, 0, 0, 255 );
        } else {
            SetRenderDrawColor( renderer, 0, 0, 0,
                                get_option<int>( "ANDROID_SHORTCUT_OPACITY_BG" ) * 0.01f * 255.0f );
        }
        SetRenderDrawBlendMode( renderer, SDL_BLENDMODE_BLEND );
        RenderFillRect( renderer, &rect );
        if( hovered ) {
            // draw a second button hovering above the first one
            if( shortcut_right )
                rect = { WindowWidth - static_cast<int>( ( i + 1 ) * width + border ), static_cast<int>( WindowHeight - height * 2.2f ), static_cast<int>( width - border * 2 ), static_cast<int>( height ) };
            else
                rect = { static_cast<int>( i * width + border ), static_cast<int>( WindowHeight - height * 2.2f ), static_cast<int>( width - border * 2 ), static_cast<int>( height ) };
            SetRenderDrawColor( renderer, 0, 0, 196, 255 );
            RenderFillRect( renderer, &rect );

            if( show_hint ) {
                // draw a backdrop for the hint text
                rect = { 0, static_cast<int>( ( WindowHeight - height ) * 0.5f ), static_cast<int>( WindowWidth ), static_cast<int>( height ) };
                SetRenderDrawColor( renderer, 0, 0, 0,
                                    get_option<int>( "ANDROID_SHORTCUT_OPACITY_BG" ) * 0.01f * 255.0f );
                RenderFillRect( renderer, &rect );
            }
        }
        SetRenderDrawBlendMode( renderer, SDL_BLENDMODE_NONE );
        SDL_SetRenderScale( renderer.get(), text_scale, text_scale );
        int text_x, text_y;
        if( shortcut_right ) {
            text_x = ( WindowWidth - ( i + 0.5f ) * width - ( font->width * utf8_width(
                           text ) ) * text_scale * 0.5f ) / text_scale;
        } else {
            text_x = ( ( i + 0.5f ) * width - ( font->width * utf8_width( text ) ) * text_scale * 0.5f ) /
                     text_scale;
        }
        // TODO use draw_string instead
        text_y = ( WindowHeight - ( height + font->height * text_scale ) * 0.5f ) / text_scale;
        font->OutputChar( renderer, geometry, text, point( text_x + 1, text_y + 1 ), 0,
                          get_option<int>( "ANDROID_SHORTCUT_OPACITY_SHADOW" ) * 0.01f );
        font->OutputChar( renderer, geometry, text, point( text_x, text_y ),
                          get_option<int>( "ANDROID_SHORTCUT_COLOR" ),
                          get_option<int>( "ANDROID_SHORTCUT_OPACITY_FG" ) * 0.01f );
        if( hovered ) {
            // draw a second button hovering above the first one
            font->OutputChar( renderer, geometry, text,
                              point( text_x, text_y - ( height * 1.2f / text_scale ) ),
                              get_option<int>( "ANDROID_SHORTCUT_COLOR" ) );
            if( show_hint ) {
                // draw hint text
                text_scale = default_text_scale;
                hint_text = text + " " + hint_text;
                hint_text = remove_color_tags( hint_text );
                const float safe_margin = 0.9f;
                int hint_length = utf8_width( hint_text );
                if( WindowWidth * safe_margin < font->width * text_scale * hint_length ) {
                    text_scale *= ( WindowWidth * safe_margin ) / ( font->width * text_scale *
                                  hint_length );    // scale to fit comfortably
                }
                SDL_SetRenderScale( renderer.get(), text_scale, text_scale );
                text_x = ( WindowWidth - ( ( font->width  * hint_length ) * text_scale ) ) * 0.5f / text_scale;
                text_y = ( WindowHeight - font->height * text_scale ) * 0.5f / text_scale;
                font->OutputChar( renderer, geometry, hint_text, point( text_x + 1, text_y + 1 ), 0,
                                  get_option<int>( "ANDROID_SHORTCUT_OPACITY_SHADOW" ) * 0.01f );
                font->OutputChar( renderer, geometry, hint_text, point( text_x, text_y ),
                                  get_option<int>( "ANDROID_SHORTCUT_COLOR" ),
                                  get_option<int>( "ANDROID_SHORTCUT_OPACITY_FG" ) * 0.01f );
            }
        }
        SDL_SetRenderScale( renderer.get(), 1.0f, 1.0f );
        i++;
        if( ( i + 1 ) * width > WindowWidth ) {
            break;
        }
    }
}

void draw_virtual_joystick()
{

    // Bail out if we don't need to draw the joystick
    if( !get_option<bool>( "ANDROID_SHOW_VIRTUAL_JOYSTICK" ) ||
        finger_down_time <= 0 ||
        SDL_GetTicks() - finger_down_time <= static_cast<uint32_t>
        ( get_option<int>( "ANDROID_INITIAL_DELAY" ) ) ||
        is_quick_shortcut_touch ||
        is_two_finger_touch ||
        is_three_finger_touch ) {
        return;
    }

    SDL_SetTextureAlphaMod( touch_joystick.get(),
                            get_option<int>( "ANDROID_VIRTUAL_JOYSTICK_OPACITY" ) * 0.01f * 255.0f );

    float longest_window_edge = std::max( WindowWidth, WindowHeight );

    SDL_Rect dstrect;

    // Draw deadzone range
    dstrect.w = dstrect.h = ( get_option<float>( "ANDROID_DEADZONE_RANGE" ) ) * longest_window_edge * 2;
    dstrect.x = finger_down_x - dstrect.w / 2;
    dstrect.y = finger_down_y - dstrect.h / 2;
    RenderCopy( renderer, touch_joystick, NULL, &dstrect );

    // Draw repeat delay range
    dstrect.w = dstrect.h = ( get_option<float>( "ANDROID_DEADZONE_RANGE" ) +
                              get_option<float>( "ANDROID_REPEAT_DELAY_RANGE" ) ) * longest_window_edge * 2;
    dstrect.x = finger_down_x - dstrect.w / 2;
    dstrect.y = finger_down_y - dstrect.h / 2;
    RenderCopy( renderer, touch_joystick, NULL, &dstrect );

    // Draw current touch position (50% size of repeat delay range)
    dstrect.w = dstrect.h = dstrect.w / 2;
    dstrect.x = finger_down_x + ( finger_curr_x - finger_down_x ) / 2 - dstrect.w / 2;
    dstrect.y = finger_down_y + ( finger_curr_y - finger_down_y ) / 2 - dstrect.h / 2;
    RenderCopy( renderer, touch_joystick, NULL, &dstrect );

}

void update_finger_repeat_delay()
{
    float delta_x = finger_curr_x - finger_down_x;
    float delta_y = finger_curr_y - finger_down_y;
    float dist = std::sqrt( delta_x * delta_x + delta_y * delta_y );
    float longest_window_edge = std::max( WindowWidth, WindowHeight );
    float t = clamp<float>( ( dist - ( get_option<float>( "ANDROID_DEADZONE_RANGE" ) *
                                       longest_window_edge ) ) /
                            std::max( 0.01f, ( get_option<float>( "ANDROID_REPEAT_DELAY_RANGE" ) ) * longest_window_edge ),
                            0.0f, 1.0f );
    float repeat_delay_min = static_cast<float>( get_option<int>( "ANDROID_REPEAT_DELAY_MIN" ) );
    float repeat_delay_max = static_cast<float>( get_option<int>( "ANDROID_REPEAT_DELAY_MAX" ) );
    finger_repeat_delay = lerp<float>( std::max( repeat_delay_min, repeat_delay_max ),
                                       std::min( repeat_delay_min, repeat_delay_max ),
                                       std::pow( t, get_option<float>( "ANDROID_SENSITIVITY_POWER" ) ) );
}

// TODO: Is there a better way to detect when string entry is allowed?
// ANY_INPUT seems close but is abused by code everywhere.
// Had a look through and think I've got all the cases but can't be 100% sure.
bool is_string_input( input_context &ctx )
{
    std::string &category = ctx.get_category();
    return category == "STRING_INPUT"
           || category == "STRING_EDITOR"
           || category == "HELP_KEYBINDINGS";
}

int get_key_event_from_string( const std::string &str )
{
    if( !str.empty() ) {
        return str[0];
    }
    return -1;
}
// This function is triggered on finger up events, OR by a repeating timer for touch hold events.
void handle_finger_input( uint32_t ticks )
{

    float delta_x = finger_curr_x - finger_down_x;
    float delta_y = finger_curr_y - finger_down_y;
    float dist = std::sqrt( delta_x * delta_x + delta_y * delta_y ); // in pixel space
    bool handle_diagonals = touch_input_context.is_action_registered( "LEFTUP" );
    bool is_default_mode = touch_input_context.get_category() == "DEFAULTMODE";
    if( dist > ( get_option<float>( "ANDROID_DEADZONE_RANGE" )*std::max( WindowWidth,
                 WindowHeight ) ) ) {
        if( !handle_diagonals ) {
            if( delta_x >= 0 && delta_y >= 0 ) {
                last_input = input_event( delta_x > delta_y ? KEY_RIGHT : KEY_DOWN, input_event_t::keyboard_char );
            } else if( delta_x < 0 && delta_y >= 0 ) {
                last_input = input_event( -delta_x > delta_y ? KEY_LEFT : KEY_DOWN, input_event_t::keyboard_char );
            } else if( delta_x >= 0 && delta_y < 0 ) {
                last_input = input_event( delta_x > -delta_y ? KEY_RIGHT : KEY_UP, input_event_t::keyboard_char );
            } else if( delta_x < 0 && delta_y < 0 ) {
                last_input = input_event( -delta_x > -delta_y ? KEY_LEFT : KEY_UP, input_event_t::keyboard_char );
            }
        } else {
            if( delta_x > 0 ) {
                if( std::abs( delta_y ) < delta_x * 0.5f ) {
                    // swipe right
                    last_input = input_event( KEY_RIGHT, input_event_t::keyboard_char );
                } else if( std::abs( delta_y ) < delta_x * 2.0f ) {
                    if( delta_y < 0 ) {
                        // swipe up-right
                        last_input = input_event( JOY_RIGHTUP, input_event_t::gamepad );
                    } else {
                        // swipe down-right
                        last_input = input_event( JOY_RIGHTDOWN, input_event_t::gamepad );
                    }
                } else {
                    if( delta_y < 0 ) {
                        // swipe up
                        last_input = input_event( KEY_UP, input_event_t::keyboard_char );
                    } else {
                        // swipe down
                        last_input = input_event( KEY_DOWN, input_event_t::keyboard_char );
                    }
                }
            } else {
                if( std::abs( delta_y ) < -delta_x * 0.5f ) {
                    // swipe left
                    last_input = input_event( KEY_LEFT, input_event_t::keyboard_char );
                } else if( std::abs( delta_y ) < -delta_x * 2.0f ) {
                    if( delta_y < 0 ) {
                        // swipe up-left
                        last_input = input_event( JOY_LEFTUP, input_event_t::gamepad );

                    } else {
                        // swipe down-left
                        last_input = input_event( JOY_LEFTDOWN, input_event_t::gamepad );
                    }
                } else {
                    if( delta_y < 0 ) {
                        // swipe up
                        last_input = input_event( KEY_UP, input_event_t::keyboard_char );
                    } else {
                        // swipe down
                        last_input = input_event( KEY_DOWN, input_event_t::keyboard_char );
                    }
                }
            }
        }
    } else {
        if( ticks - finger_down_time >= static_cast<uint32_t>
            ( get_option<int>( "ANDROID_INITIAL_DELAY" ) ) ) {
            // Single tap (repeat) - held, so always treat this as a tap
            // We only allow repeats for waiting, not confirming in menus as that's a bit silly
            if( is_default_mode ) {
                last_input = input_event( get_key_event_from_string( get_option<std::string>( "ANDROID_TAP_KEY" ) ),
                                          input_event_t::keyboard_char );
            }
        } else {
            if( last_tap_time > 0 &&
                ticks - last_tap_time < static_cast<uint32_t>( get_option<int>( "ANDROID_INITIAL_DELAY" ) ) ) {
                // Double tap
                last_input = input_event( is_default_mode ? KEY_ESCAPE : KEY_ESCAPE, input_event_t::keyboard_char );
                last_tap_time = 0;
            } else {
                // First tap detected, waiting to decide whether it's a single or a double tap input
                last_tap_time = ticks;
            }
        }
    }
    if( last_input.type != input_event_t::error ) {
        imclient->process_cata_input( last_input );
    }
}

bool android_is_hardware_keyboard_available()
{
    JNIEnv *env = ( JNIEnv * )SDL_GetAndroidJNIEnv();
    jobject activity = ( jobject )SDL_GetAndroidActivity();
    jclass clazz( env->GetObjectClass( activity ) );
    jmethodID method_id = env->GetMethodID( clazz, "isHardwareKeyboardAvailable", "()Z" );
    jboolean ans = env->CallBooleanMethod( activity, method_id );
    env->DeleteLocalRef( activity );
    env->DeleteLocalRef( clazz );
    return ans;
}

void android_vibrate()
{
    int vibration_ms = get_option<int>( "ANDROID_VIBRATION" );
    if( vibration_ms > 0 && !android_is_hardware_keyboard_available() ) {
        JNIEnv *env = ( JNIEnv * )SDL_GetAndroidJNIEnv();
        jobject activity = ( jobject )SDL_GetAndroidActivity();
        jclass clazz( env->GetObjectClass( activity ) );
        jmethodID method_id = env->GetMethodID( clazz, "vibrate", "(I)V" );
        env->CallVoidMethod( activity, method_id, vibration_ms );
        env->DeleteLocalRef( activity );
        env->DeleteLocalRef( clazz );
    }
}
#endif

#if !defined(__ANDROID__)
static bool window_focus = false;
static bool text_input_active_when_regaining_focus = false;
#endif

void StartTextInput()
{
    // prevent sending spurious empty SDL_EVENT_TEXT_EDITING events
    if( SDL_TextInputActive( window.get() ) == true ) {
        return;
    }
#if defined(__ANDROID__)
    SDL_StartTextInput( window.get() );
#else
    if( window_focus ) {
        SDL_StartTextInput( window.get() );
    } else {
        text_input_active_when_regaining_focus = true;
    }
#endif
}

void StopTextInput()
{
#if defined(__ANDROID__)
    SDL_StopTextInput( window.get() );
#else
    if( window_focus ) {
        SDL_StopTextInput( window.get() );
    } else {
        text_input_active_when_regaining_focus = false;
    }
#endif
}

//Check for any window messages (keypress, paint, mousemove, etc)
#if defined(ENABLE_FP3D)
static bool fp3d_preferred_text_input = true;
#endif
static void CheckMessages( bool defer_panel_present = false
#if defined(ENABLE_FP3D)
                           , realtime_frame_input *realtime = nullptr, bool realtime_panel_open = false,
                           bool realtime_right_button_aims = false
#endif
                         )
{
    const bool defer_realtime_redraw =
#if defined(ENABLE_FP3D)
        realtime != nullptr;
#else
        false;
#endif
    service_audio();
#if defined(ENABLE_FP3D)
    if( fp3d_multiplayer::session_phase() != fp3d_multiplayer::phase::lobby ) {
        fp3d_multiplayer::tick();
    } else if( fp3d_multiplayer::view().host && !fp3d_multiplayer::view().code.empty() ) {
        // Nested world creation, including mod selection and naming, blocks the
        // lobby loop. Keep both direct connections and EOS members alive.
        static Uint64 next_lobby_tick = 0;
        const Uint64 now = SDL_GetTicks();
        if( now >= next_lobby_tick ) {
            next_lobby_tick = now + 33;
            fp3d_multiplayer::tick();
        }
    } else if( guest_frame_wait || ( fp3d_multiplayer::chat::active() && inputdelay > 0 && inputdelay <= 16 ) ) {
        // An admitted guest still runs the lobby input loop. Service the wire
        // during its short frame wait without drawing or dispatching game actions.
        static Uint64 next_guest_poll = 0;
        const Uint64 now = SDL_GetTicks();
        if( now >= next_guest_poll ) {
            next_guest_poll = now + ( guest_frame_wait ? 2 : 3 );
            fp3d_multiplayer::tick();
        }
    } else if( fp3d_eos::view().status != fp3d_eos::connection::unavailable ) {
        // Solo games and nested menus do not run the room loop.
        static Uint64 next_directory_tick = 0;
        const Uint64 now = SDL_GetTicks();
        if( now >= next_directory_tick ) {
            next_directory_tick = now + 33;
            fp3d_eos::tick();
        }
    }
    // Animate while waiting for input, without submitting a game action.
    if( !realtime || realtime_panel_open || !realtime_map_input() || fp3d_multiplayer::chat::typing() ||
        ( realtime_map_drag.realtime_dragging() && !( SDL_GetMouseState( nullptr, nullptr ) & SDL_BUTTON_RMASK ) ) ) {
        realtime_map_drag.cancel();
    }
    static Uint32 last_edge_frame = SDL_GetTicks();
    const Uint32 edge_now = SDL_GetTicks();
    // Recompose without returning a fake key/timeout to a modal or running
    // its UI callbacks. This also polls for the first frame and the PNG fallback.
    if( fp3d_menu::popup_frame_due( main_menu_demo_active && !loading_ui::active(), title_link_input,
                                    menu_worker_started, edge_now - lastupdate ) ||
        ( fp3d_eos::directory_panel_scope::active() && edge_now - lastupdate >= 250 ) ) {
        needupdate = true;
    }
    // Realtime polling already runs at the frame cadence. A second 16 ms
    // gate skips alternate frames at high refresh rates.
    const bool live_pan = realtime && !fp3d_compositor::view_3d();
    if( edge_now - last_edge_frame >= ( live_pan ? 1u : 16u ) ) {
        point mouse;
        MousePositionPixels( &mouse.x, &mouse.y );
        if( realtime_map_drag.holding() ) {
            realtime_map_drag.move( mouse );
        }
        bool changed = false;
        if( fp3d_compositor::modern_2d_overlay_open() ) {
            // Keep the clicked tile under its cursor menu; moving through menu
            // rows must not scroll or recenter the map underneath it.
        } else if( g && g->w_terrain && use_tiles ) {
            const auto *terrain = g->w_terrain.get<cata_cursesport::WINDOW>();
            // Mouse state is in window coordinates, while the map is drawn in
            // renderer coordinates (which can also include DPI/logical scaling).
            float logical_x = 0;
            float logical_y = 0;
            SDL_RenderCoordinatesFromWindow( renderer.get(), mouse.x, mouse.y, &logical_x, &logical_y );
            mouse = point( static_cast<int>( std::floor( logical_x ) ),
                           static_cast<int>( std::floor( logical_y ) ) );
            mouse -= point( terrain->pos.x * fontwidth, terrain->pos.y * fontheight );
            const point size( TERRAIN_WINDOW_TERM_WIDTH * fontwidth,
                              TERRAIN_WINDOW_TERM_HEIGHT * fontheight );
            const float seconds = ( edge_now - last_edge_frame ) / 1000.0f;
            if( realtime ) {
                const bool dragging = !modern_reach::active() && realtime_map_drag.realtime_dragging();
                changed = edge_camera.update_drag( realtime_map_input() && g->get_zoom() > 4,
                                                   dragging, mouse, size, seconds );
            } else {
                const bool enabled = fp3d_compositor::modern_2d_input() &&
                                     SDL_GetMouseFocus() == window.get() && g->get_zoom() > 4;
                changed = edge_camera.update( enabled, fp3d_compositor::right_camera_dragging() ?
                                              mouse : size / 2, size, seconds );
            }
        } else {
            changed = edge_camera.update( false, point::zero, point::zero, 0 );
        }
        last_edge_frame = edge_now;
        if( changed ) {
            ui_manager::invalidate_all_ui_adaptors();
            if( defer_realtime_redraw ) {
                needupdate = true;
            } else {
                ui_manager::redraw_invalidated();
                refresh_display();
            }
        }
    }
#if defined(_WIN32)
    // Decide once per poll, after rendering has updated the focused ImGui field.
    // Starting and immediately stopping the IME every frame interrupts composition.
    using fp3d_text_input::route;
    const bool editor = fp3d_multiplayer::chat::typing() ||
                        ( ImGui::GetCurrentContext() && ImGui::GetIO().WantTextInput ) ||
                        ( !realtime && fp3d_compositor::native_editor_active() );
    const bool capture = realtime || fp3d_compositor::captures_game_input() ||
                         fp3d_compositor::modern_2d_input();
    const bool chinese = PRIMARYLANGID( LOWORD( GetKeyboardLayout( 0 ) ) ) == LANG_CHINESE;
    const route keyboard_route = fp3d_text_input::select_route( editor, capture,
                                 fp3d_preferred_text_input, chinese );
    if( keyboard_route == route::text ) {
        StartTextInput();
    } else if( SDL_TextInputActive( window.get() ) || !window_focus ) {
        StopTextInput();
    }
#else
    if( fp3d_compositor::requested() ) {
        if( fp3d_compositor::menu_text_input() || fp3d_multiplayer::chat::typing() ) {
            StartTextInput();
        } else if( fp3d_compositor::captures_game_input() || fp3d_compositor::modern_2d_input() ||
                   !fp3d_preferred_text_input ) {
            StopTextInput();
        } else {
            StartTextInput();
        }
    }
#endif
#endif
    SDL_Event ev;
    bool quit = false;
    bool text_refresh = false;
    bool is_repeat = false;

#if defined(__ANDROID__)
    if( visible_display_frame_dirty ) {
        needupdate = true;
        ui_manager::redraw_invalidated();
        visible_display_frame_dirty = false;
    }

    uint32_t ticks = SDL_GetTicks();

    // Force text input mode if hardware keyboard is available.
    if( android_is_hardware_keyboard_available() && !SDL_TextInputActive( window.get() ) ) {
        StartTextInput();
    }

    // Make sure the SDL surface view is visible, otherwise the "Z" loading screen is visible.
    if( needs_sdl_surface_visibility_refresh ) {
        needs_sdl_surface_visibility_refresh = false;

        // Call Java show_sdl_surface()
        JNIEnv *env = ( JNIEnv * )SDL_GetAndroidJNIEnv();
        jobject activity = ( jobject )SDL_GetAndroidActivity();
        jclass clazz( env->GetObjectClass( activity ) );
        jmethodID method_id = env->GetMethodID( clazz, "show_sdl_surface", "()V" );
        env->CallVoidMethod( activity, method_id );
        env->DeleteLocalRef( activity );
        env->DeleteLocalRef( clazz );
    }

    // Copy the current input context
    if( !input_context::input_context_stack.empty() ) {
        input_context *new_input_context = *--input_context::input_context_stack.end();
        if( new_input_context && *new_input_context != touch_input_context ) {

            // If we were in an allow_text_entry input context, and text input is still active, and we're auto-managing keyboard, hide it.
            if( touch_input_context.allow_text_entry &&
                !new_input_context->allow_text_entry &&
                !is_string_input( *new_input_context ) &&
                SDL_TextInputActive( window.get() ) &&
                get_option<bool>( "ANDROID_AUTO_KEYBOARD" ) ) {
                StopTextInput();
            }

            touch_input_context = *new_input_context;
            needupdate = true;
            ui_manager::redraw_invalidated();
        }
    }

    bool is_default_mode = touch_input_context.get_category() == "DEFAULTMODE";
    quick_shortcuts_t &qsl = quick_shortcuts_map[get_quick_shortcut_name(
                                 touch_input_context.get_category() )];

    // Don't do this logic if we already need an update, otherwise we're likely to overload the game with too much input on hold repeat events
    if( !needupdate ) {

        // Check action weightings and auto-add any immediate-surrounding actions as quick shortcuts
        // This code is based heavily off action.cpp handle_action_menu() which puts common shortcuts at the top
        if( is_default_mode && get_option<bool>( "ANDROID_SHORTCUT_AUTOADD" ) ) {
            static int last_moves_since_last_save = -1;
            if( last_moves_since_last_save != g->get_moves_since_last_save() ) {
                last_moves_since_last_save = g->get_moves_since_last_save();

                // Actions to add
                std::set<action_id> actions;

                // Actions to remove - we only want to remove things that we're 100% sure won't be useful to players otherwise
                std::set<action_id> actions_remove;

                Character &player_character = get_player_character();
                // Check if we're in a potential combat situation, if so, sort a few actions to the top.
                if( !player_character.get_hostile_creatures( MAX_VIEW_DISTANCE ).empty() ) {
                    // Only prioritize movement options if we're not driving.
                    if( !player_character.controlling_vehicle ) {
                        actions.insert( ACTION_CYCLE_MOVE );
                    }
                    // Only prioritize fire weapon options if we're wielding a ranged weapon.
                    item_location wielded = player_character.get_wielded_item();
                    if( wielded ) {
                        if( wielded->is_gun() || wielded->has_flag( flag_REACH_ATTACK ) ) {
                            actions.insert( ACTION_FIRE );
                        }
                    }
                }

                // If we're already running, make it simple to toggle running to off.
                if( player_character.is_running() ) {
                    actions.insert( ACTION_TOGGLE_RUN );
                }
                // If we're already crouching, make it simple to toggle crouching to off.
                if( player_character.is_crouching() ) {
                    actions.insert( ACTION_TOGGLE_CROUCH );
                }
                // If we're already prone, make it simple to toggle prone to off.
                if( player_character.is_prone() ) {
                    actions.insert( ACTION_TOGGLE_PRONE );
                }

                // We're not already running or in combat, so remove cycle walk/run
                if( std::find( actions.begin(), actions.end(), ACTION_CYCLE_MOVE ) == actions.end() ) {
                    actions_remove.insert( ACTION_CYCLE_MOVE );
                }

                map &here = get_map();
                // Check if we can perform one of our actions on nearby terrain. If so,
                // display that action at the top of the list.
                for( int dx = -1; dx <= 1; dx++ ) {
                    for( int dy = -1; dy <= 1; dy++ ) {
                        int x = player_character.posx( here ) + dx;
                        int y = player_character.posy( here ) + dy;
                        int z = player_character.posz();
                        const tripoint pos( x, y, z );
                        const tripoint_bub_ms bub_pos( pos );
                        // Check if we're near a vehicle, if so, vehicle controls should be top.
                        {
                            const optional_vpart_position vp = here.veh_at( bub_pos );
                            if( vp ) {
                                if( const std::optional<vpart_reference> controlpart = vp.part_with_feature( "CONTROLS", true ) ) {
                                    actions.insert( ACTION_CONTROL_VEHICLE );
                                }
                                const std::optional<vpart_reference> openablepart = vp.part_with_feature( "OPENABLE", true );
                                if( openablepart && openablepart->part().open && ( dx != 0 ||
                                        dy != 0 ) ) { // an open door adjacent to us
                                    actions.insert( ACTION_CLOSE );
                                }
                                const std::optional<vpart_reference> curtainpart = vp.part_with_feature( "CURTAIN", true );
                                if( curtainpart && curtainpart->part().open && ( dx != 0 || dy != 0 ) ) {
                                    actions.insert( ACTION_CLOSE );
                                }
                                const std::optional<vpart_reference> cargopart = vp.cargo();
                                if( cargopart && ( !cargopart->items().empty() ) ) {
                                    actions.insert( ACTION_PICKUP );
                                }
                            }
                        }

                        if( dx != 0 || dy != 0 ) {
                            // Check for actions that work on nearby tiles
                            //if( can_interact_at( ACTION_OPEN, here, pos ) ) {
                            // don't bother with open since user can just walk into target
                            //}
                            if( can_interact_at( ACTION_CLOSE, here, bub_pos ) ) {
                                actions.insert( ACTION_CLOSE );
                            }
                            if( can_interact_at( ACTION_EXAMINE, here, bub_pos ) ) {
                                actions.insert( ACTION_EXAMINE );
                            }
                        } else {
                            // Check for actions that work on own tile only
                            if( can_interact_at( ACTION_BUTCHER, here, bub_pos ) ) {
                                actions.insert( ACTION_BUTCHER );
                            } else {
                                actions_remove.insert( ACTION_BUTCHER );
                            }

                            if( can_interact_at( ACTION_MOVE_UP, here, bub_pos ) ) {
                                actions.insert( ACTION_MOVE_UP );
                            } else {
                                actions_remove.insert( ACTION_MOVE_UP );
                            }

                            if( can_interact_at( ACTION_MOVE_DOWN, here, bub_pos ) ) {
                                actions.insert( ACTION_MOVE_DOWN );
                            } else {
                                actions_remove.insert( ACTION_MOVE_DOWN );
                            }
                        }

                        // Check for actions that work on nearby tiles and own tile
                        if( can_interact_at( ACTION_PICKUP, here, bub_pos ) ) {
                            actions.insert( ACTION_PICKUP );
                        }
                    }
                }

                // We're not near a vehicle, so remove control vehicle
                if( std::find( actions.begin(), actions.end(), ACTION_CONTROL_VEHICLE ) == actions.end() ) {
                    actions_remove.insert( ACTION_CONTROL_VEHICLE );
                }

                // We're not able to close anything nearby, so remove it
                if( std::find( actions.begin(), actions.end(), ACTION_CLOSE ) == actions.end() ) {
                    actions_remove.insert( ACTION_CLOSE );
                }

                // We're not able to examine anything nearby, so remove it
                if( std::find( actions.begin(), actions.end(), ACTION_EXAMINE ) == actions.end() ) {
                    actions_remove.insert( ACTION_EXAMINE );
                }

                // We're not able to pickup anything nearby, so remove it
                if( std::find( actions.begin(), actions.end(), ACTION_PICKUP ) == actions.end() ) {
                    actions_remove.insert( ACTION_PICKUP );
                }

                // Check if we can't move because of safe mode - if so, add ability to ignore
                if( g && !g->check_safe_mode_allowed( false ) ) {
                    actions.insert( ACTION_IGNORE_ENEMY );
                    actions.insert( ACTION_TOGGLE_SAFEMODE );
                } else {
                    actions_remove.insert( ACTION_IGNORE_ENEMY );
                    actions_remove.insert( ACTION_TOGGLE_SAFEMODE );
                }

                // Check if we're significantly hungry or thirsty - if so, add eat
                if( player_character.get_hunger() > 100 || player_character.get_thirst() > 40 ) {
                    actions.insert( ACTION_EAT );
                }

                // Check if we're dead tired - if so, add sleep
                if( player_character.get_sleepiness() > sleepiness_levels::DEAD_TIRED ) {
                    actions.insert( ACTION_SLEEP );
                }

                for( const auto &action : actions ) {
                    if( add_best_key_for_action_to_quick_shortcuts( action, touch_input_context.get_category(),
                            !get_option<bool>( "ANDROID_SHORTCUT_AUTOADD_FRONT" ) ) ) {
                        needupdate = true;
                    }
                }

                size_t old_size = qsl.size();
                for( const auto &action_remove : actions_remove ) {
                    remove_action_from_quick_shortcuts( action_remove, touch_input_context.get_category() );
                }
                if( qsl.size() != old_size ) {
                    needupdate = true;
                }
            }
        }

        if( remove_expired_actions_from_quick_shortcuts( touch_input_context.get_category() ) ) {
            needupdate = true;
        }

        // Toggle quick shortcuts on/off
        if( ac_back_down_time > 0 &&
            ticks - ac_back_down_time > static_cast<uint32_t>
            ( get_option<int>( "ANDROID_INITIAL_DELAY" ) ) ) {
            if( !quick_shortcuts_toggle_handled ) {
                quick_shortcuts_enabled = !quick_shortcuts_enabled;
                quick_shortcuts_toggle_handled = true;
                refresh_display();

                // Display an Android toast message
                {
                    JNIEnv *env = ( JNIEnv * )SDL_GetAndroidJNIEnv();
                    jobject activity = ( jobject )SDL_GetAndroidActivity();
                    jclass clazz( env->GetObjectClass( activity ) );
                    jstring toast_message = env->NewStringUTF( quick_shortcuts_enabled ? "Shortcuts visible" :
                                            "Shortcuts hidden" );
                    jmethodID method_id = env->GetMethodID( clazz, "toast", "(Ljava/lang/String;)V" );
                    env->CallVoidMethod( activity, method_id, toast_message );
                    env->DeleteLocalRef( activity );
                    env->DeleteLocalRef( clazz );
                }
            }
        }

        // Handle repeating inputs from touch + holds
        if( !is_quick_shortcut_touch && !is_two_finger_touch && !is_three_finger_touch &&
            finger_down_time > 0 &&
            ticks - finger_down_time > static_cast<uint32_t>
            ( get_option<int>( "ANDROID_INITIAL_DELAY" ) ) ) {
            if( ticks - finger_repeat_time > finger_repeat_delay ) {
                handle_finger_input( ticks );
                finger_repeat_time = ticks;
                // Prevent repeating inputs on the next call to this function if there is a fingerup event
                while( SDL_PollEvent( &ev ) ) {
                    if( ev.type == SDL_EVENT_FINGER_UP ) {
                        third_finger_down_x = third_finger_curr_x = second_finger_down_x = second_finger_curr_x =
                                                  finger_down_x = finger_curr_x = -1.0f;
                        third_finger_down_y = third_finger_curr_y = second_finger_down_y = second_finger_curr_y =
                                                  finger_down_y = finger_curr_y = -1.0f;
                        is_two_finger_touch = false;
                        is_three_finger_touch = false;
                        finger_down_time = 0;
                        finger_repeat_time = 0;
                        // let the next call decide if needupdate should be true
                        break;
                    }
                }
                return;
            }
        }

        // If we received a first tap and not another one within a certain period, this was a single tap, so trigger the input event
        if( !is_quick_shortcut_touch && !is_two_finger_touch && !is_three_finger_touch &&
            last_tap_time > 0 &&
            ticks - last_tap_time >= static_cast<uint32_t>
            ( get_option<int>( "ANDROID_INITIAL_DELAY" ) ) ) {
            // Single tap
            last_tap_time = ticks;
            last_input = input_event( is_default_mode ? get_key_event_from_string(
                                          get_option<std::string>( "ANDROID_TAP_KEY" ) ) : '\n', input_event_t::keyboard_char );
            last_tap_time = 0;
            return;
        }

        // ensure hint text pops up even if player doesn't move finger to trigger a FINGERMOTION event
        if( is_quick_shortcut_touch && finger_down_time > 0 &&
            ticks - finger_down_time > static_cast<uint32_t>
            ( get_option<int>( "ANDROID_INITIAL_DELAY" ) ) ) {
            needupdate = true;
        }
    }
#endif

    last_input = input_event();

    std::optional<point> resize_dims;
    bool render_target_reset = false;
    using cata::options::mouse;

    const auto use_character_input = [&]() {
#if defined(_WIN32) && defined(ENABLE_FP3D)
        return keyboard_route != route::physical;
#elif defined(__ANDROID__) || ( defined(TARGET_OS_IPHONE) && TARGET_OS_IPHONE == 1 )
        return true;
#else
        return SDL_TextInputActive( window.get() );
#endif
    };

    while( SDL_PollEvent( &ev ) ) {
        bool modern_single_press = false;
#if defined(_WIN32) && defined(ENABLE_FP3D)
        // Ignore queued preedit/commit events left over from a closed field.
        if( ( ev.type == SDL_EVENT_TEXT_EDITING || ev.type == SDL_EVENT_TEXT_INPUT ) &&
            !SDL_TextInputActive( window.get() ) ) {
            continue;
        }
#endif
#if defined(ENABLE_FP3D)
        if( directory_input( ev ) ) {
            needupdate = true;
            continue;
        }
        // The tile picker draws on the foreground layer, outside the survival
        // window. Give it first refusal before HUD, camera and world controls.
        if( fp3d_compositor::placement_input_owns( ev, SDL_GetWindowID( window.get() ) ) ) {
            imclient->process_input( &ev );
            fp3d_compositor::panel_pointer_input();
            needupdate = true;
            if( ev.type != SDL_EVENT_MOUSE_MOTION ) {
                // Present each edge so a click cannot be lost behind motion or a release.
                break;
            }
            continue;
        }
#endif
        // A dropdown can close on press. Its release still belongs to the SDL
        // backend even when the HUD, chat or realtime controls consume it.
        const bool mouse_release = ev.type == SDL_EVENT_MOUSE_BUTTON_UP;
        if( mouse_release ) {
            imclient->process_input( &ev );
        }
#if defined(ENABLE_FP3D)
        if( !weapon_mode::wheel_open && fp3d_multiplayer::chat::active() && ( fp3d_multiplayer::chat::typing() ||
                ( realtime && !realtime_panel_open ) ||
                fp3d_multiplayer::session_phase() == fp3d_multiplayer::phase::lobby ) &&
            fp3d_multiplayer::chat::input( ev, chat_hit( ev ) ) ) {
            if( fp3d_multiplayer::chat::typing() ) {
                StartTextInput();
            }
            if( realtime ) {
                realtime->interact_gesture.cancel();
                realtime->reload_gesture.cancel();
                realtime->reload_long = false;
                realtime->primary_held = false;
                realtime->aim_held = false;
                realtime->primary_pressed = false;
                realtime->aim_pressed_at.reset();
            }
            needupdate = true;
            continue;
        }
        if( !realtime_panel_open && weapon_wheel.handle( ev ) ) {
            if( realtime ) {
                realtime->primary_pressed = realtime->primary_held = realtime->aim_held = false;
                realtime->aim_pressed_at.reset();
            }
            needupdate = true;
            continue;
        }
        // Handle the physical click before the generic input queue can replace
        // the release event with a later motion or keyboard event.
        if( ev.type == SDL_EVENT_WINDOW_FOCUS_LOST ) {
            title_link_pressed = false;
        }
        if( main_menu_demo_active && title_link_input &&
            ( ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN || ev.type == SDL_EVENT_MOUSE_BUTTON_UP ) &&
            ev.button.button == SDL_BUTTON_LEFT ) {
            const bool hit = ev.button.x >= title_link_bounds.x &&
                             ev.button.x < title_link_bounds.x + title_link_bounds.w &&
                             ev.button.y >= title_link_bounds.y &&
                             ev.button.y < title_link_bounds.y + title_link_bounds.h;
            if( ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN ) {
                title_link_pressed = hit;
                if( hit ) {
                    continue;
                }
            } else if( title_link_pressed ) {
                title_link_pressed = false;
                if( hit ) {
                    static constexpr const char *url = "https://github.com/Slime11123/cdda-modern-mode";
                    if( SDL_OpenURL( url ) ) {
                        DebugLog( D_INFO, D_MAIN ) << "Title GitHub link: opened " << url;
                    } else {
                        const std::string error = SDL_GetError();
                        DebugLog( D_ERROR, D_MAIN ) << "Title GitHub link: " << error;
                        SDL_ShowSimpleMessageBox( SDL_MESSAGEBOX_ERROR, "GitHub", error.c_str(),
                                                  window.get() );
                    }
                }
                continue;
            }
        }
        if( realtime ) {
            if( ev.type == SDL_EVENT_WINDOW_FOCUS_LOST &&
                ev.window.windowID == SDL_GetWindowID( window.get() ) ) {
                realtime->primary_held = false;
                realtime->primary_pressed = false;
                realtime->aim_held = false;
                realtime->aim_pressed_at.reset();
                realtime->tile_menu_click.reset();
                realtime_map_drag.cancel();
                realtime->reload_pressed = false;
                realtime->cancel_pressed = false;
                realtime->cycle_fire_mode = false;
                realtime->wait_pressed = false;
                realtime->run_pressed = false;
                realtime->crouch_pressed = false;
                realtime->prone_pressed = false;
                realtime->interact_pressed = false;
                realtime->interact_gesture.cancel();
                realtime->reload_gesture.cancel();
                realtime->reload_long = false;
                realtime->interact_long = false;
                realtime->pickup_pressed = false;
                realtime->classic_action.reset();
                realtime->actions_pressed = false;
                realtime->sleep_pressed = false;
                realtime->zones_pressed = false;
                realtime->loot_pressed = false;
                realtime->quicksave_pressed = false;
                realtime->quickload_pressed = false;
                handle_fp3d_hud_mouse( ev );
            } else if( ev.type == SDL_EVENT_QUIT ||
                       ( ev.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED &&
                         ev.window.windowID == SDL_GetWindowID( window.get() ) ) ) {
                realtime->window_close = true;
                continue;
            } else if( !realtime_panel_open && ev.type == SDL_EVENT_MOUSE_MOTION &&
                       ev.motion.windowID == SDL_GetWindowID( window.get() ) &&
                       ( ev.motion.state & SDL_BUTTON_RMASK ) && !fp3d_compositor::view_3d() ) {
                realtime_map_drag.move( point( ev.motion.x, ev.motion.y ) );
            } else if( !realtime_panel_open && ev.type == SDL_EVENT_MOUSE_WHEEL &&
                       ev.wheel.windowID == SDL_GetWindowID( window.get() ) &&
                       ev.wheel.y != 0 && mouse.enabled && g && !fp3d_compositor::view_3d() ) {
                const bool scroll_up = ( ev.wheel.y > 0 ) != ( ev.wheel.direction == SDL_MOUSEWHEEL_FLIPPED );
                const input_event scroll( scroll_up ? MouseInput::ScrollWheelUp : MouseInput::ScrollWheelDown,
                                          input_event_t::mouse );
                const std::string action = fp3d_compositor::controls() == fp3d_input::mode::original_2d ?
                                           get_default_mode_input_context().input_to_action( scroll ) :
                                           fp3d_input::resolve( fp3d_input::mode::modern_2d, scroll, 0.f, false );
                const bool zoom_in = action == action_ident( ACTION_ZOOM_IN );
                if( zoom_in || action == action_ident( ACTION_ZOOM_OUT ) ) {
                    g->set_zoom( modern_2d_zoom_step( g->get_zoom(), zoom_in ) );
                    continue;
                }
            } else if( !realtime_panel_open && ( ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
                         ev.type == SDL_EVENT_MOUSE_BUTTON_UP ) &&
                       ev.button.windowID == SDL_GetWindowID( window.get() ) ) {
                const bool down = ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
                if( ev.button.button == SDL_BUTTON_LEFT || ev.button.button == SDL_BUTTON_RIGHT ) {
                    const bool on_hud = handle_fp3d_hud_mouse( ev );
                    if( ev.button.button == SDL_BUTTON_LEFT ) {
                        realtime->primary_held = down && !on_hud;
                        realtime->primary_pressed |= realtime->primary_held;
                        realtime->primary_with_aim |= realtime->primary_held && realtime->aim_held;
                        if( realtime->primary_held ) {
                            realtime->aim_pressed_at.reset();
                        }
                    } else {
                        const bool in_2d = !fp3d_compositor::view_3d();
                        const bool overhead = fp3d_compositor::overhead();
                        const auto pressed_at = std::exchange( realtime->aim_pressed_at, std::nullopt );
                        const bool quick_aim_click = !down && pressed_at &&
                                                     ev.button.timestamp - *pressed_at <= SDL_MS_TO_NS( 180 );
                        realtime->aim_held = down && !on_hud && realtime_right_button_aims &&
                                             !realtime->tile_menu_click;
                        if( overhead && !on_hud ) {
                            // Pick from the presented camera on release. The compositor
                            // rejects drags, hidden terrain and unbound secondary clicks.
                            fp3d_compositor::process_event( ev );
                            point cursor;
                            if( !down && fp3d_compositor::take_secondary_select( &cursor ) ) {
                                if( !realtime_right_button_aims || quick_aim_click ) {
                                    realtime->tile_menu_click = cursor;
                                } else {
                                    fp3d_compositor::take_secondary_select_target();
                                }
                            }
                        } else if( in_2d && on_hud && !down ) {
                            realtime_map_drag.cancel();
                        } else if( in_2d && !on_hud ) {
                            // Keep weapon aim on the physical button. Only a stationary
                            // click may open a menu, after the gesture has finished.
                            const point cursor( ev.button.x, ev.button.y );
                            if( down ) {
                                realtime_map_drag.begin( cursor, SDL_GetTicks() );
                            } else {
                                if( realtime_map_drag.release_at( cursor ) &&
                                    ( !realtime_right_button_aims || quick_aim_click ) ) {
                                    realtime->tile_menu_click = cursor;
                                }
                            }
                        }
                        if( ( in_2d || overhead ) && realtime->aim_held && !realtime->primary_held ) {
                            realtime->aim_pressed_at = ev.button.timestamp;
                        }
                    }
                    continue;
                }
            } else if( ev.type == SDL_EVENT_KEY_UP && !realtime_panel_open &&
                       ev.key.windowID == SDL_GetWindowID( window.get() ) ) {
                const auto now = static_cast<unsigned>( SDL_NS_TO_MS( ev.key.timestamp ) );
                if( realtime->reload_gesture.event( sdl_keysym_to_keycode_evt( ev.key ), false, now ) ) {
                    const auto reload = realtime->reload_gesture.poll( now );
                    realtime->reload_pressed |= reload == action_ident( ACTION_RELOAD_WIELDED );
                    realtime->reload_long |= reload == "FP3D_RELOAD_LONG";
                    break;
                }
                // A slow frame can deliver both edges before the next frame poll.
                realtime->interact_long |= realtime->interact_gesture.poll( now ) == "FP3D_INTERACT_LONG";
                if( realtime->interact_gesture.event( sdl_keysym_to_keycode_evt( ev.key ), false, now ) ) {
                    realtime->interact_pressed |= realtime->interact_gesture.poll( now ) == "FP3D_INTERACT";
                    // End the poll even if a hold fired on an earlier frame.
                    // Otherwise a queued second press can inherit the old target
                    // when the first hold had no available menu to reset input.
                    break;
                }
            } else if( ev.type == SDL_EVENT_KEY_DOWN && !ev.key.repeat &&
                       ev.key.windowID == SDL_GetWindowID( window.get() ) ) {
                const SDL_Keycode key = ev.key.key;
                const bool text_field = realtime_panel_open && ImGui::GetIO().WantTextInput;
                const bool popup_open = realtime_panel_open &&
                                        ImGui::IsPopupOpen( nullptr, ImGuiPopupFlags_AnyPopupId );
                const auto control_mode = fp3d_compositor::controls();
                const bool classic = control_mode == fp3d_input::mode::original_2d;
                const bool camera_relative = control_mode == fp3d_input::mode::first_person_3d ||
                                             ( fp3d_compositor::view_3d() && !fp3d_compositor::overhead() );
                const auto bindings = camera_relative ?
                                      fp3d_input::context() : fp3d_input::modern_2d_context();
                if( key == SDLK_X && !realtime_panel_open && ( fp3d_spell_mode::selected || fp3d_abilities::aimed_mutation ) &&
                    !( ev.key.mod & ( SDL_KMOD_SHIFT | SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI ) ) ) {
                    realtime->cancel_pressed = true;
                    break;
                }
                const auto key_event_bound = sdl_keysym_to_keycode_evt( ev.key );
                if( key != SDLK_ESCAPE && !text_field && !popup_open &&
                    !classic && bindings.input_to_action( key_event_bound ) == "FP3D_PANEL" ) {
                    realtime->panel_pressed = true;
                    break;
                }
                if( !realtime_panel_open ) {
                    auto key_event = sdl_keysym_to_keycode_evt( ev.key );
                    const bool shift_key = key == SDLK_LSHIFT || key == SDLK_RSHIFT;
                    auto command = classic ? std::string( "ERROR" ) : bindings.input_to_action( shift_key &&
                                   !( ev.key.mod & ( SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI ) ) ?
                                   input_event( key, input_event_t::keyboard_code ) : key_event );
                    // Holding the run key must not hide the displayed 3D interact
                    // binding. An explicit modified shortcut always wins.
                    if( !classic && command == "ERROR" && fp3d_compositor::view_3d() && !shift_key &&
                        ( ev.key.mod & SDL_KMOD_LSHIFT ) &&
                        !( ev.key.mod & ( SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_RSHIFT ) ) &&
                        bindings.input_to_action( input_event( SDLK_LSHIFT, input_event_t::keyboard_code ) ) ==
                        ( camera_relative ? "FP3D_RUN" : "MODERN_2D_RUN" ) ) {
                        input_event plain( key, input_event_t::keyboard_code );
                        if( bindings.input_to_action( plain ) == "FP3D_INTERACT" ) {
                            key_event = std::move( plain );
                            command = "FP3D_INTERACT";
                        }
                    }
                    if( !fp3d_compositor::view_3d() && g &&
                        ( command == "MODERN_2D_ZOOM_IN" || command == "MODERN_2D_ZOOM_OUT" ) ) {
                        g->set_zoom( modern_2d_zoom_step( g->get_zoom(), command == "MODERN_2D_ZOOM_IN" ) );
                        break;
                    }
                    if( command == "FP3D_RELOAD" && control_mode != fp3d_input::mode::original_2d ) {
                        realtime->reload_gesture.set_hold_delay( fp3d_input::world_gestures().hold_delay() );
                        realtime->reload_gesture.event( key_event, true,
                                static_cast<unsigned>( SDL_NS_TO_MS( ev.key.timestamp ) ),
                                camera_relative ? fp3d_input::mode::first_person_3d : fp3d_input::mode::modern_2d );
                        continue;
                    }
                    if( command == "FP3D_FIRE_MODE" ) {
                        realtime->cycle_fire_mode = true;
                        break;
                    }
                    if( command == ( camera_relative ? "FP3D_RUN" : "MODERN_2D_RUN" ) ) {
                        realtime->run_pressed = true;
                        break;
                    }
                    if( command == "FP3D_CROUCH" || command == "FP3D_PRONE" ) {
                        realtime->crouch_pressed = command == "FP3D_CROUCH";
                        realtime->prone_pressed = command == "FP3D_PRONE";
                        break;
                    }
                    const auto hotbar = classic || camera_relative ? command :
                                        fp3d_input::context().input_to_action( key_event );
                    if( hotbar == "FP3D_SLOT_NEXT" || hotbar == "FP3D_SLOT_PREV" ) {
                        realtime->hotbar_slot = hotbar == "FP3D_SLOT_NEXT" ? 8 : 9;
                        break;
                    }
                    if( hotbar.size() == 11 && hotbar.compare( 0, 10, "FP3D_SLOT_" ) == 0 &&
                        hotbar.back() >= '1' && hotbar.back() <= '8' ) {
                        realtime->hotbar_slot = hotbar.back() - '1';
                        break;
                    }
                    if( command == "FP3D_INTERACT" ) {
                        if( fp3d_compositor::view_3d() ) {
                            realtime->interact_gesture.set_hold_delay( fp3d_input::world_gestures().hold_delay() );
                            if( !realtime->interact_gesture.holding() ) {
                                realtime->interact_hit = fp3d_compositor::overhead() ?
                                                         fp3d_compositor::overhead_context_target() :
                                                         fp3d_compositor::interaction_target();
                            }
                            realtime->interact_gesture.event( key_event, true,
                                    static_cast<unsigned>( SDL_NS_TO_MS( ev.key.timestamp ) ),
                                    camera_relative ? fp3d_input::mode::first_person_3d : fp3d_input::mode::modern_2d );
                            // Drain a queued release before polling the hold timeout.
                            continue;
                        }
                        realtime->interact_pressed = true;
                        break;
                    }
                    if( command == "FP3D_ACTIONS" ) {
                        realtime->actions_pressed = true;
                        break;
                    }
                    input_context world_bindings( "DEFAULTMODE", keyboard_mode::keycode );
                    const std::string pickup = action_ident( ACTION_PICKUP );
                    const std::string sleep = action_ident( ACTION_SLEEP );
                    world_bindings.register_action( pickup );
                    world_bindings.register_action( action_ident( ACTION_INVENTORY ) );
                    world_bindings.register_action( action_ident( ACTION_DROP ) );
                    const std::string zones = action_ident( ACTION_ZONES );
                    const std::string loot = action_ident( ACTION_LOOT );
                    world_bindings.register_action( sleep );
                    world_bindings.register_action( zones );
                    world_bindings.register_action( loot );
                    const std::string nearby = action_ident( ACTION_LIST_ITEMS );
                    world_bindings.register_action( nearby );
                    // X is a shared world action in every control profile.
                    // Classic mode keeps the native look window, while the
                    // realtime dispatcher supplies the modern presentation.
                    const std::string look = action_ident( ACTION_LOOK );
                    world_bindings.register_action( look );
                    world_bindings.register_action( action_ident( ACTION_DEBUG ) );
                    const std::string quicksave = action_ident( ACTION_QUICKSAVE );
                    const std::string quickload = action_ident( ACTION_QUICKLOAD );
                    world_bindings.register_action( quicksave );
                    world_bindings.register_action( quickload );
                    if( classic || get_avatar().controlling_vehicle ) {
                        world_bindings.register_action( action_ident( ACTION_MOVE_UP ) );
                        world_bindings.register_action( action_ident( ACTION_MOVE_DOWN ) );
                    }
                    if( classic ) {
                        // Only dispatch actions supported by the live simulation.
                        for( const action_id id : { ACTION_USE, ACTION_MAP, ACTION_PAUSE, ACTION_TOGGLE_RUN, ACTION_TOGGLE_CROUCH, ACTION_TOGGLE_PRONE,
                                ACTION_ACTIONMENU, ACTION_RELOAD_WIELDED, ACTION_RELOAD_WEAPON,
                                ACTION_RELOAD_ITEM, ACTION_WIELD, ACTION_WEAR, ACTION_TAKE_OFF,
                                ACTION_EXAMINE, ACTION_LOOK, ACTION_OPEN, ACTION_CLOSE, ACTION_GRAB,
                                ACTION_CRAFT, ACTION_CONSTRUCT, ACTION_COMPARE, ACTION_CHAT,
                                ACTION_USE_WIELDED, ACTION_READ, ACTION_EAT, ACTION_OPEN_CONSUME,
                                ACTION_SORT_ARMOR, ACTION_MISSIONS, ACTION_MESSAGES, ACTION_MORALE,
                                ACTION_MEDICAL, ACTION_BODYSTATUS, ACTION_PL_INFO, ACTION_DIARY,
                                ACTION_FACTIONS, ACTION_BIONICS, ACTION_MUTATIONS, ACTION_CONTROL_VEHICLE,
                                ACTION_WAIT, ACTION_DISASSEMBLE, ACTION_MEND,
                                ACTION_ZOOM_IN, ACTION_ZOOM_OUT, ACTION_HELP } ) {
                            world_bindings.register_action( action_ident( id ) );
                        }
                    }
                    const auto &world_action = world_bindings.input_to_action( key_event );
                    if( ( world_action == quicksave || world_action == quickload ) &&
                        key != SDLK_F5 && key != SDLK_ESCAPE ) {
                        realtime->quicksave_pressed = world_action == quicksave;
                        realtime->quickload_pressed = world_action == quickload;
                        break;
                    }
                    if( world_action == action_ident( ACTION_INVENTORY ) ||
                        ( world_action == action_ident( ACTION_DROP ) &&
                          ( fp3d_compositor::controls() == fp3d_input::mode::original_2d || key != SDLK_D ) ) ) {
                        realtime->inventory_pressed = world_action == action_ident( ACTION_INVENTORY );
                        realtime->drop_pressed = !realtime->inventory_pressed;
                        break;
                    }
                    if( command == "FP3D_PICKUP" ||
                        world_action == pickup ) {
                        realtime->pickup_pressed = true;
                        break;
                    }
                    if( world_action == nearby ) {
                        realtime->nearby_pressed = true;
                        break;
                    }
                    if( world_action == look || world_action == action_ident( ACTION_DEBUG ) ) {
                        realtime->classic_action = world_action == look ? ACTION_LOOK : ACTION_DEBUG;
                        break;
                    }
                    if( world_action == zones || world_action == loot ) {
                        realtime->zones_pressed = world_action == zones;
                        realtime->loot_pressed = world_action == loot;
                        break;
                    }
                    if( world_action == sleep ) {
                        realtime->sleep_pressed = true;
                        break;
                    }
                    if( get_avatar().controlling_vehicle && ( world_action == action_ident( ACTION_MOVE_UP ) ||
                            world_action == action_ident( ACTION_MOVE_DOWN ) ) ) {
                        realtime->classic_action = look_up_action( world_action );
                        break;
                    }
                    if( classic && world_action != "ERROR" && key != SDLK_F5 && key != SDLK_ESCAPE ) {
                        const action_id id = look_up_action( world_action );
                        switch( id ) {
                            case ACTION_MAP: realtime->map_pressed = true; break;
                            case ACTION_TOGGLE_RUN: realtime->run_pressed = true; break;
                            case ACTION_TOGGLE_CROUCH: realtime->crouch_pressed = true; break;
                            case ACTION_TOGGLE_PRONE: realtime->prone_pressed = true; break;
                            case ACTION_ACTIONMENU: realtime->actions_pressed = true; break;
                            case ACTION_RELOAD_WIELDED: realtime->reload_pressed = true; break;
                            case ACTION_ZOOM_IN:
                            case ACTION_ZOOM_OUT:
                                if( g && !fp3d_compositor::view_3d() ) {
                                    g->set_zoom( modern_2d_zoom_step( g->get_zoom(), id == ACTION_ZOOM_IN ) );
                                }
                                break;
                            default: realtime->classic_action = id; break;
                        }
                        break;
                    }
                }
                if( key == SDLK_F5 || ( key == SDLK_ESCAPE && !popup_open ) ||
                    ( key == SDLK_X && !text_field && !popup_open ) ||
                    ( !classic && !realtime_panel_open && ( key == SDLK_I || key == SDLK_M ||
                                                key == SDLK_R || key == SDLK_PERIOD ) ) ) {
                    realtime->settings_pressed |= key == SDLK_F5;
                    realtime->system_menu_pressed |= key == SDLK_ESCAPE;
                    realtime->inventory_pressed |= key == SDLK_I;
                    realtime->map_pressed |= key == SDLK_M;
                    realtime->cancel_pressed |= key == SDLK_X;
                    realtime->reload_pressed |= key == SDLK_R;
                    realtime->wait_pressed |= key == SDLK_PERIOD;
                    break;
                }
            }
        }
        if( ( !realtime && handle_fp3d_hud_mouse( ev ) ) || fp3d_compositor::process_event( ev ) ) {
            needupdate = true;
            continue;
        }
#endif
        if( !mouse_release ) {
            imclient->process_input( &ev );
        }
#if defined(ENABLE_FP3D)
        if( fp3d_compositor::panel_input_active() ) {
            const bool button_edge = ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
                                     ev.type == SDL_EVENT_MOUSE_BUTTON_UP;
            if( button_edge || ev.type == SDL_EVENT_MOUSE_WHEEL ||
                ( ev.type == SDL_EVENT_MOUSE_MOTION && ev.motion.state ) ) {
                fp3d_compositor::panel_pointer_input();
            }
            // Give ImGui a frame for each click edge instead of adding more
            // later motion and clicks to its trickled input queue.
            modern_single_press = modern_single_press || button_edge;
        }
        if( realtime && fp3d_compositor::context_dropdown_open() &&
            ( ev.type == SDL_EVENT_MOUSE_MOTION || ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
              ev.type == SDL_EVENT_MOUSE_BUTTON_UP ) ) {
            // Present the new hover or button edge before the next queued click.
            modern_single_press = true;
        }
#endif
        switch( ev.type ) {
#if defined(__ANDROID__)
            // SDL will send a focus lost event whenever the app loses focus (eg. lock screen, switch app focus etc.)
            // If we detect it and the game seems in a saveable state, try and do a quicksave. This is a bit dodgy
            // as the player could be ANYWHERE doing ANYTHING (a sub-menu, interacting with an NPC/computer etc.)
            // but it seems to work so far, and the alternative is the player losing their progress as the app is likely
            // to be destroyed pretty quickly when it goes out of focus due to memory usage.
            case SDL_EVENT_WINDOW_FOCUS_LOST:
                if( world_generator &&
                    world_generator->active_world &&
                    g && g->uquit == QUIT_NO &&
                    get_option<bool>( "ANDROID_QUICKSAVE" ) &&
                    !std::uncaught_exception() ) {
                    g->quicksave();
                }
                break;
            // SDL sends a window size changed event whenever the screen rotates orientation
            case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
                WindowWidth = ev.window.data1;
                WindowHeight = ev.window.data2;
                SDL_Delay( 500 );
                SDL_GetWindowSurface( window.get() );
                ui_manager::redraw_invalidated();
                refresh_display();
                needupdate = true;
                break;
#else
            case SDL_EVENT_WINDOW_FOCUS_LOST:
                window_focus = false;
                if( SDL_TextInputActive( window.get() ) ) {
                    text_input_active_when_regaining_focus = true;
                    // Stop text input to not intefere with other programs
                    SDL_StopTextInput( window.get() );
                    // Clear uncommited IME text. TODO: commit IME text instead.
                    last_input = input_event();
                    last_input.type = input_event_t::keyboard_char;
                    last_input.edit.clear();
                    last_input.edit_refresh = true;
                    text_refresh = true;
                } else {
                    text_input_active_when_regaining_focus = false;
                }
                break;
            case SDL_EVENT_WINDOW_FOCUS_GAINED:
                window_focus = true;
                // Restore text input status
                if( text_input_active_when_regaining_focus ) {
                    SDL_StartTextInput( window.get() );
                }
                break;
#endif
            case SDL_EVENT_WINDOW_SHOWN:
            case SDL_EVENT_WINDOW_MINIMIZED:
                break;
            case SDL_EVENT_WINDOW_EXPOSED:
                needupdate = true;
                break;
            case SDL_EVENT_WINDOW_RESTORED:
#if defined(__ANDROID__)
                needs_sdl_surface_visibility_refresh = true;
                if( android_is_hardware_keyboard_available() ) {
                    StopTextInput();
                    StartTextInput();
                }
#endif
                break;
            case SDL_EVENT_WINDOW_RESIZED:
                resize_dims = point( ev.window.data1, ev.window.data2 );
                break;
#if !defined(__ANDROID__)
            case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED: {
                int w = 0;
                int h = 0;
                if( SDL_GetWindowSize( window.get(), &w, &h ) && w > 0 && h > 0 ) {
                    resize_dims = point( w, h );
                }
                needupdate = true;
                break;
            }
#endif
            case SDL_EVENT_RENDER_TARGETS_RESET:
                render_target_reset = true;
                break;
            case SDL_EVENT_KEY_DOWN: {
#if defined(__ANDROID__)
                // Toggle virtual keyboard with Android back button. For some reason I get double inputs, so ignore everything once it's already down.
                if( ev.key.key == SDLK_AC_BACK && ac_back_down_time == 0 ) {
                    ac_back_down_time = ticks;
                    quick_shortcuts_toggle_handled = false;
                }
#endif
                is_repeat = ev.key.repeat;
                //hide mouse cursor on keyboard input
                if( get_option<std::string>( "HIDE_CURSOR" ) != "show" && SDL_CursorVisible() ) {
                    SDL_HideCursor();
                }
                if( use_character_input() ) {
                    int lc = sdl_keysym_to_curses( ev.key );
#if defined(_WIN32) && defined(ENABLE_FP3D)
                    if( lc == 0 && keyboard_route == route::shortcut ) {
                        lc = fp3d_text_input::shortcut_char( ev.key );
                        if( lc > 0 ) {
                            text_refresh = true;
                        }
                    }
#endif
                    if( lc <= 0 ) {
                        // a key we don't know in curses and won't handle.
                        break;
                    } else if( add_alt_code( lc ) ) {
                        // key was handled
                    } else {
                        last_input = input_event( lc, input_event_t::keyboard_char );
#if defined(_WIN32) && defined(ENABLE_FP3D)
                        if( keyboard_route == route::shortcut && lc >= ' ' && lc <= '~' ) {
                            last_input.text = static_cast<char>( lc );
                        }
#endif
#if defined(__ANDROID__)
                        if( !android_is_hardware_keyboard_available() ) {
                            if( !is_string_input( touch_input_context ) && !touch_input_context.allow_text_entry ) {
                                if( get_option<bool>( "ANDROID_AUTO_KEYBOARD" ) ) {
                                    StopTextInput();
                                }

                                // add a quick shortcut
                                if( !last_input.text.empty() ||
                                    !inp_mngr.get_keyname( lc, input_event_t::keyboard_char ).empty() ) {
                                    qsl.remove( last_input );
                                    add_quick_shortcut( qsl, last_input, false, true );
                                    ui_manager::redraw_invalidated();
                                    refresh_display();
                                }
                            } else if( lc == '\n' || lc == KEY_ESCAPE ) {
                                if( get_option<bool>( "ANDROID_AUTO_KEYBOARD" ) ) {
                                    StopTextInput();
                                }
                            }
                        }
#endif
                    }
                } else {
                    input_event key = sdl_keysym_to_keycode_evt( ev.key );
#if defined(ENABLE_FP3D)
                    if( fp3d_compositor::modern_2d_input() ) {
                        const SDL_KeyboardEvent &keysym = ev.key;
                        const bool shift_key = keysym.key == SDLK_LSHIFT || keysym.key == SDLK_RSHIFT;
                        if( shift_key ) {
                            if( keysym.mod & ( SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI ) ) {
                                continue;
                            }
                            key = input_event( keysym.key, input_event_t::keyboard_code );
                        }
                        const auto command = fp3d_input::modern_2d_context().input_to_action( key );
                        modern_single_press = command == "MODERN_2D_WAIT" || command == "MODERN_2D_RUN" ||
                                              command == "FP3D_CROUCH" || command == "FP3D_PRONE" ||
                                              command == "FP3D_FIRE_MODE";
                        if( ( shift_key && command == "ERROR" ) || ( modern_single_press && is_repeat ) ) {
                            continue;
                        }
                    }
#endif
                    last_input = std::move( key );
                }
            }
            break;
            case SDL_EVENT_KEY_UP: {
#if defined(__ANDROID__)
                // Toggle virtual keyboard with Android back button
                if( ev.key.key == SDLK_AC_BACK ) {
                    if( ticks - ac_back_down_time <= static_cast<uint32_t>
                        ( get_option<int>( "ANDROID_INITIAL_DELAY" ) ) ) {
                        if( SDL_TextInputActive( window.get() ) ) {
                            StopTextInput();
                        } else {
                            StartTextInput();
                        }
                    }
                    ac_back_down_time = 0;
                }
#endif
                is_repeat = ev.key.repeat;
                if( use_character_input() ) {
                    if( ev.key.key == SDLK_LALT || ev.key.key == SDLK_RALT ) {
                        int code = end_alt_code();
                        if( code ) {
                            last_input = input_event( code, input_event_t::keyboard_char );
                            last_input.text = utf32_to_utf8( code );
                        }
                    }
                } else if( is_repeat ) {
                    last_input = sdl_keysym_to_keycode_evt( ev.key );
                }
            }
            break;
            case SDL_EVENT_TEXT_INPUT:
                if( !add_alt_code( *ev.text.text ) ) {
                    if( strlen( ev.text.text ) > 0 ) {
                        const unsigned lc = UTF8_getch( ev.text.text );
                        last_input = input_event( lc, input_event_t::keyboard_char );
#if defined(__ANDROID__)
                        if( !android_is_hardware_keyboard_available() ) {
                            if( !is_string_input( touch_input_context ) && !touch_input_context.allow_text_entry ) {
                                if( get_option<bool>( "ANDROID_AUTO_KEYBOARD" ) ) {
                                    StopTextInput();
                                }

                                quick_shortcuts_t &qsl = quick_shortcuts_map[get_quick_shortcut_name(
                                                             touch_input_context.get_category() )];
                                qsl.remove( last_input );
                                add_quick_shortcut( qsl, last_input, false, true );
                                ui_manager::redraw_invalidated();
                                refresh_display();
                            } else if( lc == '\n' || lc == KEY_ESCAPE ) {
                                if( get_option<bool>( "ANDROID_AUTO_KEYBOARD" ) ) {
                                    StopTextInput();
                                }
                            }
                        }
#endif
                    } else {
                        // no key pressed in this event
                        last_input = input_event();
                        last_input.type = input_event_t::keyboard_char;
                    }
                    last_input.text = ev.text.text;
                    text_refresh = true;
                }
                break;
            case SDL_EVENT_TEXT_EDITING: {
                if( strlen( ev.edit.text ) > 0 ) {
                    const unsigned lc = UTF8_getch( ev.edit.text );
                    last_input = input_event( lc, input_event_t::keyboard_char );
                } else {
                    // no key pressed in this event
                    last_input = input_event();
                    last_input.type = input_event_t::keyboard_char;
                }
                // Convert to string explicitly to avoid accidentally using
                // the array out of scope.
                last_input.edit = std::string( ev.edit.text );
                last_input.edit_refresh = true;
                text_refresh = true;
                break;
            }
#if defined(SDL_HINT_IME_SUPPORT_EXTENDED_TEXT)
            case SDL_EVENT_TEXT_EDITING_EXT: {
                if( !ev.editExt.text ) {
                    break;
                }
                if( strlen( ev.editExt.text ) > 0 ) {
                    const unsigned lc = UTF8_getch( ev.editExt.text );
                    last_input = input_event( lc, input_event_t::keyboard_char );
                } else {
                    // no key pressed in this event
                    last_input = input_event();
                    last_input.type = input_event_t::keyboard_char;
                }
                // Convert to string explicitly to avoid accidentally using
                // a pointer that will be freed
                last_input.edit = std::string( ev.editExt.text );
                last_input.edit_refresh = true;
                text_refresh = true;
                SDL_free( ev.editExt.text );
                break;
            }
#endif
            case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
            case SDL_EVENT_GAMEPAD_BUTTON_UP:
                gamepad::handle_button_event( ev );
                break;
            case SDL_EVENT_GAMEPAD_AXIS_MOTION:
                gamepad::handle_axis_event( ev );
                break;
            case SDL_GAMEPAD_SCHEDULER:
                gamepad::handle_scheduler_event( ev );
                break;
            case SDL_EVENT_MOUSE_MOTION:
                if( ! mouse.enabled ) {
                    break;
                }
                if( get_option<std::string>( "HIDE_CURSOR" ) == "show" ||
                    get_option<std::string>( "HIDE_CURSOR" ) == "hidekb" ) {
                    if( !SDL_CursorVisible() ) {
                        SDL_ShowCursor();
                    }

                    // Only monitor motion when cursor is visible
                    last_input = input_event( MouseInput::Move, input_event_t::mouse );
                }
                break;

            case SDL_EVENT_MOUSE_BUTTON_DOWN:
                if( ! mouse.enabled ) {
                    break;
                }
                switch( ev.button.button ) {
                    case SDL_BUTTON_LEFT:
                        last_input = input_event( MouseInput::LeftButtonPressed, input_event_t::mouse );
                        break;
                    case SDL_BUTTON_RIGHT:
                        last_input = input_event( MouseInput::RightButtonPressed, input_event_t::mouse );
                        break;
                    case SDL_BUTTON_X1:
                        last_input = input_event( MouseInput::X1ButtonPressed, input_event_t::mouse );
                        break;
                    case SDL_BUTTON_X2:
                        last_input = input_event( MouseInput::X2ButtonPressed, input_event_t::mouse );
                        break;
                }
                break;

            case SDL_EVENT_MOUSE_BUTTON_UP:
                if( ! mouse.enabled ) {
                    break;
                }
                switch( ev.button.button ) {
                    case SDL_BUTTON_LEFT:
                        last_input = input_event( MouseInput::LeftButtonReleased, input_event_t::mouse );
                        break;
                    case SDL_BUTTON_RIGHT:
                        last_input = input_event( MouseInput::RightButtonReleased, input_event_t::mouse );
                        break;
                    case SDL_BUTTON_X1:
                        last_input = input_event( MouseInput::X1ButtonReleased, input_event_t::mouse );
                        break;
                    case SDL_BUTTON_X2:
                        last_input = input_event( MouseInput::X2ButtonReleased, input_event_t::mouse );
                        break;
                }
                break;

            case SDL_EVENT_MOUSE_WHEEL:
                if( ! mouse.enabled ) {
                    break;
                }
                if( ev.wheel.y > 0 ) {
                    last_input = input_event( MouseInput::ScrollWheelUp, input_event_t::mouse );
                } else if( ev.wheel.y < 0 ) {
                    last_input = input_event( MouseInput::ScrollWheelDown, input_event_t::mouse );
                }
                break;

#if defined(__ANDROID__)
            case SDL_EVENT_FINGER_MOTION:
                if( ev.tfinger.fingerId == 0 ) {
                    if( !is_quick_shortcut_touch ) {
                        update_finger_repeat_delay();
                    }
                    needupdate = true; // ensure virtual joystick and quick shortcuts redraw as we interact
                    ui_manager::redraw_invalidated();
                    finger_curr_x = ev.tfinger.x * WindowWidth;
                    finger_curr_y = ev.tfinger.y * WindowHeight;

                    if( get_option<bool>( "ANDROID_VIRTUAL_JOYSTICK_FOLLOW" ) && !is_two_finger_touch &&
                        !is_three_finger_touch ) {
                        // If we've moved too far from joystick center, offset joystick center automatically
                        float delta_x = finger_curr_x - finger_down_x;
                        float delta_y = finger_curr_y - finger_down_y;
                        float dist = std::sqrt( delta_x * delta_x + delta_y * delta_y );
                        float max_dist = ( get_option<float>( "ANDROID_DEADZONE_RANGE" ) +
                                           get_option<float>( "ANDROID_REPEAT_DELAY_RANGE" ) ) * std::max( WindowWidth, WindowHeight );
                        if( dist > max_dist ) {
                            float delta_ratio = ( dist / max_dist ) - 1.0f;
                            finger_down_x += delta_x * delta_ratio;
                            finger_down_y += delta_y * delta_ratio;
                        }
                    }

                } else if( ev.tfinger.fingerId == 1 ) {
                    second_finger_curr_x = ev.tfinger.x * WindowWidth;
                    second_finger_curr_y = ev.tfinger.y * WindowHeight;
                } else if( ev.tfinger.fingerId == 2 ) {
                    third_finger_curr_x = ev.tfinger.x * WindowWidth;
                    third_finger_curr_y = ev.tfinger.y * WindowHeight;
                }
                break;
            case SDL_EVENT_FINGER_DOWN:
                if( ev.tfinger.fingerId == 0 ) {
                    finger_down_x = finger_curr_x = ev.tfinger.x * WindowWidth;
                    finger_down_y = finger_curr_y = ev.tfinger.y * WindowHeight;
                    finger_down_time = ticks;
                    finger_repeat_time = 0;
                    is_quick_shortcut_touch = get_quick_shortcut_under_finger() != NULL;
                    if( !is_quick_shortcut_touch ) {
                        update_finger_repeat_delay();
                    }
                    ui_manager::redraw_invalidated();
                    needupdate = true; // ensure virtual joystick and quick shortcuts redraw as we interact
                } else if( ev.tfinger.fingerId == 1 ) {
                    if( !is_quick_shortcut_touch ) {
                        second_finger_down_x = second_finger_curr_x = ev.tfinger.x * WindowWidth;
                        second_finger_down_y = second_finger_curr_y = ev.tfinger.y * WindowHeight;
                        is_two_finger_touch = true;
                    }
                } else if( ev.tfinger.fingerId == 2 ) {
                    if( !is_quick_shortcut_touch ) {
                        third_finger_down_x = third_finger_curr_x = ev.tfinger.x * WindowWidth;
                        third_finger_down_y = third_finger_curr_y = ev.tfinger.y * WindowHeight;
                        is_three_finger_touch = true;
                        is_two_finger_touch = false;
                    }
                }
                break;
            case SDL_EVENT_FINGER_UP:
                if( ev.tfinger.fingerId == 0 ) {
                    finger_curr_x = ev.tfinger.x * WindowWidth;
                    finger_curr_y = ev.tfinger.y * WindowHeight;
                    if( is_quick_shortcut_touch ) {
                        input_event *quick_shortcut = get_quick_shortcut_under_finger();
                        if( quick_shortcut ) {
                            last_input = *quick_shortcut;
                            if( get_option<bool>( "ANDROID_SHORTCUT_MOVE_FRONT" ) ) {
                                quick_shortcuts_t &qsl = quick_shortcuts_map[get_quick_shortcut_name(
                                                             touch_input_context.get_category() )];
                                reorder_quick_shortcut( qsl, quick_shortcut->get_first_input(), false );
                            }
                            quick_shortcut->shortcut_last_used_action_counter = g->get_user_action_counter();
                        } else {
                            // Get the quick shortcut that was originally touched
                            quick_shortcut = get_quick_shortcut_under_finger( true );
                            if( quick_shortcut &&
                                ticks - finger_down_time <= static_cast<uint32_t>( get_option<int>( "ANDROID_INITIAL_DELAY" ) )
                                &&
                                finger_curr_y < finger_down_y &&
                                finger_down_y - finger_curr_y > std::abs( finger_down_x - finger_curr_x ) ) {
                                // a flick up was detected, remove the quick shortcut!
                                quick_shortcuts_t &qsl = quick_shortcuts_map[get_quick_shortcut_name(
                                                             touch_input_context.get_category() )];
                                qsl.remove( *quick_shortcut );
                            }
                        }
                    } else {
                        if( is_two_finger_touch ) {
                            // handle zoom in/out
                            if( is_default_mode ) {
                                float x1 = ( finger_curr_x - finger_down_x );
                                float y1 = ( finger_curr_y - finger_down_y );
                                float d1 = std::sqrt( x1 * x1 + y1 * y1 );

                                float x2 = ( second_finger_curr_x - second_finger_down_x );
                                float y2 = ( second_finger_curr_y - second_finger_down_y );
                                float d2 = std::sqrt( x2 * x2 + y2 * y2 );

                                float longest_window_edge = std::max( WindowWidth, WindowHeight );

                                if( std::max( d1, d2 ) < get_option<float>( "ANDROID_DEADZONE_RANGE" ) * longest_window_edge ) {
                                    last_input = input_event( get_key_event_from_string(
                                                                  get_option<std::string>( "ANDROID_2_TAP_KEY" ) ), input_event_t::keyboard_char );
                                } else {
                                    float dot = ( x1 * x2 + y1 * y2 ) / ( d1 * d2 ); // dot product of two finger vectors, -1 to +1
                                    if( dot > 0.0f ) { // both fingers mostly heading in same direction, check for double-finger swipe gesture
                                        float dratio = d1 / d2;
                                        const float dist_ratio = 0.3f;
                                        if( dratio > dist_ratio &&
                                            dratio < ( 1.0f /
                                                       dist_ratio ) ) { // both fingers moved roughly the same distance, so it's a double-finger swipe!
                                            float xavg = 0.5f * ( x1 + x2 );
                                            float yavg = 0.5f * ( y1 + y2 );
                                            if( xavg > 0 && xavg > std::abs( yavg ) ) {
                                                last_input = input_event( get_key_event_from_string(
                                                                              get_option<std::string>( "ANDROID_2_SWIPE_LEFT_KEY" ) ), input_event_t::keyboard_char );
                                            } else if( xavg < 0 && -xavg > std::abs( yavg ) ) {
                                                last_input = input_event( get_key_event_from_string(
                                                                              get_option<std::string>( "ANDROID_2_SWIPE_RIGHT_KEY" ) ), input_event_t::keyboard_char );
                                            } else if( yavg > 0 && yavg > std::abs( xavg ) ) {
                                                last_input = input_event( get_key_event_from_string(
                                                                              get_option<std::string>( "ANDROID_2_SWIPE_DOWN_KEY" ) ), input_event_t::keyboard_char );
                                            } else {
                                                last_input = input_event( get_key_event_from_string(
                                                                              get_option<std::string>( "ANDROID_2_SWIPE_UP_KEY" ) ), input_event_t::keyboard_char );
                                            }
                                        }
                                    } else {
                                        // both fingers heading in opposite direction, check for zoom gesture
                                        float down_x = finger_down_x - second_finger_down_x;
                                        float down_y = finger_down_y - second_finger_down_y;
                                        float down_dist = std::sqrt( down_x * down_x + down_y * down_y );

                                        float curr_x = finger_curr_x - second_finger_curr_x;
                                        float curr_y = finger_curr_y - second_finger_curr_y;
                                        float curr_dist = std::sqrt( curr_x * curr_x + curr_y * curr_y );

                                        const float zoom_ratio = 0.9f;
                                        if( curr_dist < down_dist * zoom_ratio ) {
                                            last_input = input_event( get_key_event_from_string(
                                                                          get_option<std::string>( "ANDROID_PINCH_IN_KEY" ) ), input_event_t::keyboard_char );
                                        } else if( curr_dist > down_dist / zoom_ratio ) {
                                            last_input = input_event( get_key_event_from_string(
                                                                          get_option<std::string>( "ANDROID_PINCH_OUT_KEY" ) ), input_event_t::keyboard_char );
                                        }
                                    }
                                }
                            }
                        } else if( is_three_finger_touch ) {
                            // handle zoom in/out
                            float x1 = ( finger_curr_x - finger_down_x );
                            float y1 = ( finger_curr_y - finger_down_y );
                            float d1 = std::sqrt( x1 * x1 + y1 * y1 );

                            float x2 = ( second_finger_curr_x - second_finger_down_x );
                            float y2 = ( second_finger_curr_y - second_finger_down_y );
                            float d2 = std::sqrt( x2 * x2 + y2 * y2 );

                            float x3 = ( third_finger_curr_x - third_finger_down_x );
                            float y3 = ( third_finger_curr_y - third_finger_down_y );
                            float d3 = std::sqrt( x3 * x3 + y3 * y3 );

                            float longest_window_edge = std::max( WindowWidth, WindowHeight );

                            if( std::max( d1, std::max( d2,
                                                        d3 ) ) < get_option<float>( "ANDROID_DEADZONE_RANGE" ) * longest_window_edge ) {
                                int three_tap_key = 0; //get_option<int>( "ANDROID_3_TAP_KEY" );
                                if( three_tap_key == 0 ) { // not set
                                    quick_shortcuts_enabled = !quick_shortcuts_enabled;

                                    quick_shortcuts_toggle_handled = true;

                                    // Display an Android toast message
                                    {
                                        JNIEnv *env = ( JNIEnv * )SDL_GetAndroidJNIEnv();
                                        jobject activity = ( jobject )SDL_GetAndroidActivity();
                                        jclass clazz( env->GetObjectClass( activity ) );
                                        jstring toast_message = env->NewStringUTF( quick_shortcuts_enabled ? "Shortcuts visible" :
                                                                "Shortcuts hidden" );
                                        jmethodID method_id = env->GetMethodID( clazz, "toast", "(Ljava/lang/String;)V" );
                                        env->CallVoidMethod( activity, method_id, toast_message );
                                        env->DeleteLocalRef( activity );
                                        env->DeleteLocalRef( clazz );
                                    }
                                } else {
                                    last_input = input_event( three_tap_key, input_event_t::keyboard_char );
                                }
                            } else {
                                float dot = ( x1 * x2 + y1 * y2 ) / ( d1 * d2 ); // dot product of two finger vectors, -1 to +1
                                float dot2 = ( x1 * x3 + y1 * y3 ) / ( d1 * d3 ); // dot product of three finger vectors, -1 to +1
                                if( dot > 0.0f &&
                                    dot2 > 0.0f ) { // all fingers mostly heading in same direction, check for triple-finger swipe gesture
                                    float dratio = d1 / d2;
                                    const float dist_ratio = 0.3f;
                                    if( dratio > dist_ratio &&
                                        dratio < ( 1.0f /
                                                   dist_ratio ) ) { // both fingers moved roughly the same distance, so it's a double-finger swipe!
                                        float xavg = 0.5f * ( x1 + x2 );
                                        float yavg = 0.5f * ( y1 + y2 );
                                        if( xavg > 0 && xavg > std::abs( yavg ) ) {
                                            last_input = input_event( '\t', input_event_t::keyboard_char );
                                        } else if( xavg < 0 && -xavg > std::abs( yavg ) ) {
                                            last_input = input_event( KEY_BTAB, input_event_t::keyboard_char );
                                        } else if( yavg > 0 && yavg > std::abs( xavg ) ) {
                                            last_input = input_event( KEY_NPAGE, input_event_t::keyboard_char );
                                        } else {
                                            last_input = input_event( KEY_PPAGE, input_event_t::keyboard_char );
                                        }
                                    }
                                }
                            }

                        } else if( ticks - finger_down_time <= static_cast<uint32_t>(
                                       get_option<int>( "ANDROID_INITIAL_DELAY" ) ) ) {
                            handle_finger_input( ticks );
                        }
                    }
                    third_finger_down_x = third_finger_curr_x = second_finger_down_x = second_finger_curr_x =
                                              finger_down_x = finger_curr_x = -1.0f;
                    third_finger_down_y = third_finger_curr_y = second_finger_down_y = second_finger_curr_y =
                                              finger_down_y = finger_curr_y = -1.0f;
                    is_two_finger_touch = false;
                    is_three_finger_touch = false;
                    finger_down_time = 0;
                    finger_repeat_time = 0;
                    needupdate = true; // ensure virtual joystick and quick shortcuts are updated properly
                    ui_manager::redraw_invalidated();
                    refresh_display(); // as above, but actually redraw it now as well
                } else if( ev.tfinger.fingerId == 1 ) {
                    if( is_two_finger_touch ) {
                        // on second finger release, just remember the x/y position so we can calculate delta once first finger is done
                        // is_two_finger_touch will be reset when first finger lifts (see above)
                        second_finger_curr_x = ev.tfinger.x * WindowWidth;
                        second_finger_curr_y = ev.tfinger.y * WindowHeight;
                    }
                } else if( ev.tfinger.fingerId == 2 ) {
                    if( is_three_finger_touch ) {
                        // on third finger release, just remember the x/y position so we can calculate delta once first finger is done
                        // is_three_finger_touch will be reset when first finger lifts (see above)
                        third_finger_curr_x = ev.tfinger.x * WindowWidth;
                        third_finger_curr_y = ev.tfinger.y * WindowHeight;
                    }
                }

                break;
#endif

            case SDL_EVENT_QUIT:
                quit = true;
                break;
        }
        // ImGui needs separate frames for press and release, even on a fast click.
        if( ( ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN || ev.type == SDL_EVENT_MOUSE_BUTTON_UP ) &&
            ev.button.button == SDL_BUTTON_LEFT && ui_adaptor::has_imgui() ) {
            break;
        }
        // Deliver a wait or toggle before later events can replace it.
        if( modern_single_press || ( text_refresh && !is_repeat ) ) {
            break;
        }
    }
    bool resized = false;
    if( resize_dims.has_value() ) {
        restore_on_out_of_scope prev_last_input( last_input );
        resized = handle_resize( resize_dims.value().x, resize_dims.value().y );
        needupdate = needupdate || resized;
    }
    // resizing already reinitializes the render target
    if( !resized && render_target_reset ) {
        throwErrorIf( !SetupRenderTarget(), "SetupRenderTarget failed" );
        needupdate = true;
        restore_on_out_of_scope prev_last_input( last_input );
        // FIXME: SDL_EVENT_RENDER_TARGETS_RESET only seems to be fired after the first redraw
        // when restoring the window after system sleep, rather than immediately
        // on focus gain. This seems to mess up the first redraw and
        // causes black screen that lasts ~0.5 seconds before the screen
        // contents are redrawn in the following code.
        ui_manager::invalidate( rectangle<point>( point::zero, point( WindowWidth, WindowHeight ) ),
                                false );
        if( !defer_realtime_redraw ) {
            ui_manager::redraw_invalidated();
        }
    }
    if( npc_speech::expire() && g ) {
        g->invalidate_main_ui_adaptor();
        if( !defer_realtime_redraw ) {
            ui_manager::redraw_invalidated();
        }
    }
#if defined(ENABLE_FP3D)
    fp3d_regression::tick();
    if( ( !defer_panel_present || defer_realtime_redraw ) && g && tilecontext &&
        !fp3d_compositor::view_3d() &&
        fp3d_compositor::world_pointer_input() &&
        ( tilecontext->sprite_walk_redraw_due( SDL_GetTicks() ) || tilecontext->monster_health_redraw_due() ) ) {
        // Clear an expired health bar (or finish a visual step) while waiting for input.
        g->invalidate_main_ui_adaptor();
        if( !defer_realtime_redraw ) {
            ui_manager::redraw_invalidated();
        }
    }
    needupdate = fp3d_compositor::tick() || needupdate;
#endif
    if( needupdate && !defer_panel_present
#if defined(ENABLE_FP3D)
        && !guest_frame_wait
#endif
    ) {
        try_sdl_update();
    }
    if( quit ) {
        catacurses::endwin();
        exit( 0 );
    }
}

#if defined(ENABLE_FP3D)
void poll_realtime_frame_input( realtime_frame_input &input, bool panel_open, bool right_button_aims )
{
    input.primary_pressed = false;
    input.primary_with_aim = false;
    input.reload_pressed = false;
    input.reload_long = false;
    if( panel_open || fp3d_compositor::controls() == fp3d_input::mode::original_2d ) {
        input.reload_gesture.cancel();
    }
    input.cancel_pressed = false;
    input.cycle_fire_mode = false;
    input.settings_pressed = false;
    input.quicksave_pressed = false;
    input.quickload_pressed = false;
    input.panel_pressed = false;
    input.classic_action.reset();
    input.inventory_pressed = false;
    input.drop_pressed = false;
    input.pickup_pressed = false;
    input.actions_pressed = false;
    input.sleep_pressed = false;
    input.zones_pressed = false;
    input.loot_pressed = false;
    input.nearby_pressed = false;
    input.map_pressed = false;
    input.wait_pressed = false;
    input.run_pressed = false;
    input.crouch_pressed = false;
    input.prone_pressed = false;
    input.hotbar_slot.reset();
    input.interact_hit.reset();
    input.interact_pressed = false;
    input.interact_long = false;
    input.vehicle_control_pressed = false;
    input.vehicle_devices_pressed = false;
    if( panel_open || !fp3d_compositor::view_3d() ) {
        input.interact_gesture.cancel();
    }
    input.system_menu_pressed = false;
    input.window_close = false;
    input.tile_menu_click.reset();
    const bool was_3d = fp3d_compositor::view_3d();
    const auto camera = fp3d_compositor::preferred_camera();
    CheckMessages( true, &input, panel_open, right_button_aims );
    if( was_3d != fp3d_compositor::view_3d() || camera != fp3d_compositor::preferred_camera() ) {
        realtime_map_drag.cancel();
        input.aim_held = false;
        input.aim_pressed_at.reset();
        // A held key belongs to the camera that received the press.
        input.interact_gesture.cancel();
        input.reload_gesture.cancel();
        input.reload_long = false;
        input.interact_pressed = false;
        input.interact_long = false;
    }
    if( !panel_open ) {
        const auto request = fp3d_compositor::take_hud_command();
        input.cancel_pressed |= request == fp3d_hud::command::cancel_activity;
        input.vehicle_control_pressed = request == fp3d_hud::command::vehicle_control;
        input.vehicle_devices_pressed = request == fp3d_hud::command::vehicle_devices;
        if( request == fp3d_hud::command::vehicle_ascend || request == fp3d_hud::command::vehicle_descend ) {
            input.classic_action = request == fp3d_hud::command::vehicle_ascend ? ACTION_MOVE_UP : ACTION_MOVE_DOWN;
        }
        // CheckMessages may stop at another shortcut before reaching the
        // release. Classify that press at its SDL timestamp on the next pass.
        if( input.reload_gesture.holding() && !SDL_HasEvent( SDL_EVENT_KEY_UP ) ) {
            input.reload_long |= input.reload_gesture.poll( SDL_GetTicks() ) == "FP3D_RELOAD_LONG";
        }
        if( input.interact_gesture.holding() && !SDL_HasEvent( SDL_EVENT_KEY_UP ) ) {
            input.interact_long |= input.interact_gesture.poll( SDL_GetTicks() ) == "FP3D_INTERACT_LONG";
        }
    }
    input.focused = SDL_GetKeyboardFocus() == window.get();
    if( !input.focused ) {
        input.primary_held = false;
        input.primary_pressed = false;
        input.aim_held = false;
        input.aim_pressed_at.reset();
        input.tile_menu_click.reset();
        input.reload_pressed = false;
        input.reload_long = false;
        input.reload_gesture.cancel();
        input.cancel_pressed = false;
        input.cycle_fire_mode = false;
        input.wait_pressed = false;
        input.run_pressed = false;
        input.crouch_pressed = false;
        input.prone_pressed = false;
        input.hotbar_slot.reset();
        input.interact_pressed = false;
        input.interact_long = false;
        input.interact_gesture.cancel();
        input.vehicle_control_pressed = false;
        input.vehicle_devices_pressed = false;
        input.pickup_pressed = false;
        input.actions_pressed = false;
        input.sleep_pressed = false;
        input.zones_pressed = false;
        input.loot_pressed = false;
    }
}
#endif

//***********************************
//Pseudo-Curses Functions           *
//***********************************

// Calculates the new width of the window
int projected_window_width()
{
    return get_option<int>( "TERMINAL_X" ) * fontwidth;
}

// Calculates the new height of the window
int projected_window_height()
{
    return get_option<int>( "TERMINAL_Y" ) * fontheight;
}

// Measures scaling factor for high-dpi displays
static std::pair<float, float> get_display_scale( int display_index )
{
#if SDL_VERSION_ATLEAST(2,26,0)
    SDL_Window *w = create_window_on_display( "probe", display_for_index( display_index ),
                    16, 16, SDL_WINDOW_HIDDEN | SDL_WINDOW_HIGH_PIXEL_DENSITY );
    if( !w ) {
        return std::make_pair( 1.0f, 1.0f );
    }

    int lw = 0;
    int lh = 0;
    SDL_GetWindowSize( w, &lw, &lh );
    int pw;
    int ph;
    SDL_GetWindowSizeInPixels( w, &pw, &ph );
    SDL_DestroyWindow( w );

    float scale_w = lw ? static_cast<float>( pw ) / static_cast<float>( lw ) : 1.0f;
    float scale_h = lh ? static_cast<float>( ph ) / static_cast<float>( lh ) : 1.0f;
    return std::make_pair( scale_w, scale_h );
#else
    ( void )display_index; // avoid unused parameter lint
    return std::make_pair( 1.0f, 1.0f );
#endif
}

static void init_term_size_and_scaling_factor()
{
    scaling_factor = 1;
    point terminal( get_option<int>( "TERMINAL_X" ), get_option<int>( "TERMINAL_Y" ) );

#if !defined(__ANDROID__)

    if( get_option<std::string>( "SCALING_FACTOR" ) == "2" ) {
        scaling_factor = 2;
    } else if( get_option<std::string>( "SCALING_FACTOR" ) == "4" ) {
        scaling_factor = 4;
    }

    if( scaling_factor > 1 ) {

        int max_width;
        int max_height;

        const auto current_display_id = display_for_index( std::stoi( get_option<std::string>( "DISPLAY" ) ) );
        const SDL_DisplayMode *current_display = SDL_GetDesktopDisplayMode( current_display_id );

        if( current_display ) {
            if( get_option<std::string>( "FULLSCREEN" ) == "no" ) {

                // Make a maximized test window to determine maximum windowed size
                SDL_Window_Ptr test_window;
                test_window.reset( create_window_on_display( "test_window", current_display_id,
                                                     EVEN_MINIMUM_TERM_WIDTH * fontwidth,
                                                     EVEN_MINIMUM_TERM_HEIGHT * fontheight,
                                                     SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_MAXIMIZED
                                                   ) );

#if SDL_VERSION_ATLEAST(2,26,0)
                SDL_GetWindowSizeInPixels( test_window.get(), &max_width, &max_height );
#else
                SDL_GetWindowSize( test_window.get(), &max_width, &max_height );
#endif

                // If the video subsystem isn't reset the test window messes things up later
                test_window.reset();
                SDL_QuitSubSystem( SDL_INIT_VIDEO );
                SDL_InitSubSystem( SDL_INIT_VIDEO );

            } else {
                // For fullscreen or window borderless maximum size is the display size
                auto [ dpi_scale_w, dpi_scale_h ] = get_display_scale( current_display_id );
                max_width = dpi_scale_w * current_display->w;
                max_height = dpi_scale_h * current_display->h;
            }
        } else {
            dbg( D_WARNING ) << "Failed to get current Display Mode, assuming infinite display size.";
            max_width = INT_MAX;
            max_height = INT_MAX;
        }

        if( terminal.x * fontwidth > max_width ||
            EVEN_MINIMUM_TERM_WIDTH * fontwidth * scaling_factor > max_width ) {
            if( EVEN_MINIMUM_TERM_WIDTH * fontwidth * scaling_factor > max_width ) {
                dbg( D_WARNING ) << "SCALING_FACTOR set too high for display size, resetting to 1";
                scaling_factor = 1;
                terminal.x = max_width / fontwidth;
                terminal.y = max_height / fontheight;
                get_options().get_option( "SCALING_FACTOR" ).setValue( "1" );
            } else {
                terminal.x = max_width / fontwidth;
            }
        }

        if( terminal.y * fontheight > max_height ||
            EVEN_MINIMUM_TERM_HEIGHT * fontheight * scaling_factor > max_height ) {
            if( EVEN_MINIMUM_TERM_HEIGHT * fontheight * scaling_factor > max_height ) {
                dbg( D_WARNING ) << "SCALING_FACTOR set too high for display size, resetting to 1";
                scaling_factor = 1;
                terminal.x = max_width / fontwidth;
                terminal.y = max_height / fontheight;
                get_options().get_option( "SCALING_FACTOR" ).setValue( "1" );
            } else {
                terminal.y = max_height / fontheight;
            }
        }

        terminal.x -= terminal.x % scaling_factor;
        terminal.y -= terminal.y % scaling_factor;

        terminal.x = std::max( EVEN_MINIMUM_TERM_WIDTH * scaling_factor, terminal.x );
        terminal.y = std::max( EVEN_MINIMUM_TERM_HEIGHT * scaling_factor, terminal.y );

        get_options().get_option( "TERMINAL_X" ).setValue(
            std::max( EVEN_MINIMUM_TERM_WIDTH * scaling_factor, terminal.x ) );
        get_options().get_option( "TERMINAL_Y" ).setValue(
            std::max( EVEN_MINIMUM_TERM_HEIGHT * scaling_factor, terminal.y ) );

        get_options().save();
    }

#endif //__ANDROID__

    TERMINAL_WIDTH = terminal.x / scaling_factor;
    TERMINAL_HEIGHT = terminal.y / scaling_factor;
}

//Basic Init, create the font, backbuffer, etc
void catacurses::init_interface()
{
    last_input = input_event();
    inputdelay = -1;

    InitSDL();

    // The test executable already initialized options before its render fixtures run.
    if( !test_mode ) {
        get_options().init();
        get_options().load();
    }
#if defined(ENABLE_FP3D)
    if( std::getenv( "CDDA_NATIVE_MENU_DEMO" ) ) {
        // A compatible pack is needed for the native creature walk rigs.
        // This runs only in the child process, before the renderer loads the tiles.
        const char *id = std::getenv( "CDDA_NATIVE_MENU_TILESET" );
        const char *fallback = "UltimateCataclysm";
        const char *chosen = id && ( std::string_view( id ) == "UNDEAD_PEOPLE_BASE" ||
                                     fp3d_creature_walk::is_ultica( id ) ) ? id : fallback;
        get_options().get_option( "TILES" ).setValue( chosen );
        if( get_option<std::string>( "TILES" ) != chosen ) {
            get_options().get_option( "TILES" ).setValue( fallback );
        }
        get_options().get_option( "USE_TILES" ).setValue( "true" );
        use_tiles = true;
        use_far_tiles = false;
    }
#endif
    set_language_from_options(); //Prevent translated language strings from causing an error if language not set

    font_loader fl;
    fl.load();
    fl.fontwidth = get_option<int>( "FONT_WIDTH" );
    fl.fontheight = get_option<int>( "FONT_HEIGHT" );
    fl.fontsize = get_option<int>( "FONT_SIZE" );
    fl.fontblending = get_option<bool>( "FONT_BLENDING" );
    fl.map_fontsize = get_option<int>( "MAP_FONT_SIZE" );
    fl.map_fontwidth = get_option<int>( "MAP_FONT_WIDTH" );
    fl.map_fontheight = get_option<int>( "MAP_FONT_HEIGHT" );
    fl.overmap_fontsize = get_option<int>( "OVERMAP_FONT_SIZE" );
    fl.overmap_fontwidth = get_option<int>( "OVERMAP_FONT_WIDTH" );
    fl.overmap_fontheight = get_option<int>( "OVERMAP_FONT_HEIGHT" );
    ::fontwidth = fl.fontwidth;
    ::fontheight = fl.fontheight;

    init_term_size_and_scaling_factor();

    WinCreate();
    using cata::options::mouse;
    if( mouse.enabled ) {
        ImGui::GetIO().ConfigFlags &= ~ImGuiConfigFlags_NoMouse;
    } else {
        ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NoMouse;
    }
    dbg( D_INFO ) << "Initializing SDL Tiles context";
    fartilecontext = std::make_shared<cata_tiles>( renderer, geometry, ts_cache );
    if( use_far_tiles ) {
        try {
            // Disable UIs below to avoid accessing the tile context during loading.
            ui_adaptor dummy( ui_adaptor::disable_uis_below{} );
            fartilecontext->load_tileset( get_option<std::string>( "DISTANT_TILES" ),
                                          /*precheck=*/true, /*force=*/false,
                                          /*pump_events=*/true, /*terrain=*/false );
        } catch( const std::exception &err ) {
            dbg( D_ERROR ) << "failed to check for tileset: " << err.what();
            // use_tiles is the cached value of the USE_TILES option.
            // most (all?) code refers to this to see if cata_tiles should be used.
            // Setting it to false disables this from getting used.
            use_far_tiles = false;
        }
    }
    closetilecontext = std::make_shared<cata_tiles>( renderer, geometry, ts_cache );
    try {
        // Disable UIs below to avoid accessing the tile context during loading.
        ui_adaptor dummy( ui_adaptor::disable_uis_below{} );
        closetilecontext->load_tileset( get_option<std::string>( "TILES" ),
                                        /*precheck=*/true, /*force=*/false,
                                        /*pump_events=*/true, /*terrain=*/false );
        tilecontext = closetilecontext;
    } catch( const std::exception &err ) {
        dbg( D_ERROR ) << "failed to check for tileset: " << err.what();
        // use_tiles is the cached value of the USE_TILES option.
        // most (all?) code refers to this to see if cata_tiles should be used.
        // Setting it to false disables this from getting used.
        use_tiles = false;
    }
    overmap_tilecontext = std::make_unique<cata_tiles>( renderer, geometry, ts_cache );
    try {
        // Disable UIs below to avoid accessing the tile context during loading.
        ui_adaptor dummy( ui_adaptor::disable_uis_below{} );
        overmap_tilecontext->load_tileset( get_option<std::string>( "OVERMAP_TILES" ),
                                           /*precheck=*/true, /*force=*/false,
                                           /*pump_events=*/true, /*terrain=*/true );
    } catch( const std::exception &err ) {
        dbg( D_ERROR ) << "failed to check for overmap tileset: " << err.what();
        // use_tiles is the cached value of the USE_TILES option.
        // most (all?) code refers to this to see if cata_tiles should be used.
        // Setting it to false disables this from getting used.
        use_tiles = false;
    }

    color_loader<SDL_Color>().load( windowsPalette );
    init_colors();

#if defined(SDL_SOUND)
    // initialize sound set
    if( sound_init_success ) {
        load_soundset();
    }
#endif // SOUND

    font = std::make_unique<FontFallbackList>( renderer, format, fl.fontwidth, fl.fontheight,
            windowsPalette, fl.typeface, fl.fontsize, fl.fontblending );
    gui_font = std::make_unique<FontFallbackList>( renderer, format, fl.fontwidth, fl.fontheight,
               windowsPalette, fl.gui_typeface, fl.fontsize, fl.fontblending );
    map_font = std::make_unique<FontFallbackList>( renderer, format, fl.map_fontwidth,
               fl.map_fontheight,
               windowsPalette, fl.map_typeface, fl.map_fontsize, fl.fontblending );
    overmap_font = std::make_unique<FontFallbackList>( renderer, format, fl.overmap_fontwidth,
                   fl.overmap_fontheight,
                   windowsPalette, fl.overmap_typeface, fl.overmap_fontsize, fl.fontblending );
    stdscr = newwin( get_terminal_height(), get_terminal_width(), point::zero );
    //newwin calls `new WINDOW`, and that will throw, but not return nullptr.
    imclient->load_fonts( gui_font, font, windowsPalette, fl.gui_typeface, fl.typeface );
#if defined(__ANDROID__)
    // Make sure we initialize preview_terminal_width/height to sensible values
    preview_terminal_width = TERMINAL_WIDTH * fontwidth;
    preview_terminal_height = TERMINAL_HEIGHT * fontheight;
#endif
}

// This is supposed to be called from init.cpp, and only from there.
#if defined(ENABLE_FP3D)
bool prepare_main_menu_demo_tileset()
{
    if( !use_tiles || !closetilecontext ) {
        return false;
    }
    try {
        // Furniture and terrain JSON is not initialized on the title screen.
        // Suppress premature validation and reload once game data is ready.
        menu_atlas_preloading = true;
        on_out_of_scope finish_preloading( []() { menu_atlas_preloading = false; } );
        closetilecontext->load_tileset( get_option<std::string>( "TILES" ),
                                        /*precheck=*/false, /*force=*/false,
                                        /*pump_events=*/true, /*terrain=*/false );
        tilecontext = closetilecontext;
        menu_atlas_needs_game_reload = true;
        return tilecontext->is_valid();
    } catch( const std::exception &error ) {
        dbg( D_ERROR ) << "2D menu tileset failed to load: " << error.what();
        return false;
    }
}
#endif

void load_tileset()
{
#if defined(ENABLE_FP3D)
    if( std::getenv( "CDDA_NATIVE_MENU_DEMO" ) ) {
        fp3d_menu::timeline_mark( "demo_tileset_begin" );
    }
#endif
    if( !tilecontext || !use_tiles ) {
        return;
    }
#if defined(ENABLE_FP3D)
    const std::string primary_tileset = get_option<std::string>( "TILES" );
    static bool previous_world_had_mod_art = false;
    const bool world_has_mod_art = std::any_of( all_mod_tilesets.begin(), all_mod_tilesets.end(),
    [&]( const mod_tileset & art ) {
        return art.is_compatible( primary_tileset );
    } );
    // JSON finalization runs after the enabled mods have registered their art.
    // Refresh even for the same pack, including when leaving a modded world.
    closetilecontext->load_tileset( primary_tileset, /*precheck=*/false,
                                    /*force=*/menu_atlas_needs_game_reload ||
                                    world_has_mod_art || previous_world_had_mod_art,
                                    /*pump_events=*/true, /*terrain=*/false );
    previous_world_had_mod_art = world_has_mod_art;
    menu_atlas_needs_game_reload = false;
    if( std::getenv( "CDDA_NATIVE_MENU_DEMO" ) ) {
        tilecontext = closetilecontext;
        fp3d_menu::timeline_mark( "demo_tileset_ready" );
        return;
    }
#else
    closetilecontext->load_tileset( get_option<std::string>( "TILES" ),
                                    /*precheck=*/false, /*force=*/false,
                                    /*pump_events=*/true, /*terrain=*/false );
#endif
    if( use_far_tiles ) {
        fartilecontext->load_tileset( get_option<std::string>( "DISTANT_TILES" ),
                                      /*precheck=*/false, /*force=*/false,
                                      /*pump_events=*/true, /*terrain=*/false );
    }
    tilecontext = closetilecontext;
    tilecontext->do_tile_loading_report();

    if( overmap_tilecontext ) {
        overmap_tilecontext->load_tileset( get_option<std::string>( "OVERMAP_TILES" ),
                                           /*precheck=*/false, /*force=*/false,
                                           /*pump_events=*/true, /*terrain=*/true );
        overmap_tilecontext->do_tile_loading_report();
    }
}

//Ends the terminal, destroy everything
void catacurses::endwin()
{
    tilecontext.reset();
    closetilecontext.reset();
    fartilecontext.reset();
    overmap_tilecontext.reset();
    font.reset();
    gui_font.reset();
    map_font.reset();
    overmap_font.reset();
    ui_manager::reset();
    WinDestroy();
}

template<>
SDL_Color color_loader<SDL_Color>::from_rgb( const int r, const int g, const int b )
{
    SDL_Color result;
    result.b = b;       //Blue
    result.g = g;       //Green
    result.r = r;       //Red
    result.a = 0xFF;    // Opaque
    return result;
}

void input_manager::set_timeout( const int delay )
{
    input_timeout = delay;
    inputdelay = delay;
}

void input_manager::pump_events()
{
    if( test_mode ) {
        return;
    }

    // Mapgen and item finalization pump once per record. Bound repeated
    // empty polls during a loading screen while servicing queued input and
    // multiplayer heartbeats. Ordinary game and menu input is unchanged.
    static Uint64 next_loading_poll = 0;
    const bool bulk_load = loading_ui::active() && !loading_ui::startup_active();
    const Uint64 now = SDL_GetTicks();
    if( !bulk_load || now >= next_loading_poll || SDL_HasEvents( SDL_EVENT_FIRST, SDL_EVENT_LAST ) ) {
        next_loading_poll = bulk_load ? now + 16 : 0;
        CheckMessages();
    }

    last_input = input_event();
    previously_pressed_key = 0;
}

input_event input_manager::pump_events_capture_key()
{
    if( test_mode ) {
        return input_event();
    }

    // Handle all events like pump_events(), but hand back the key press that
    // arrived instead of dropping it. The event is still consumed here, so it can
    // never turn into a menu action afterwards.
    last_input = input_event();
    CheckMessages();
    const input_event result = last_input;

    last_input = input_event();
    previously_pressed_key = 0;
    return result;
}

// This is how we're actually going to handle input events, SDL getch
// is simply a wrapper around this.
input_event input_manager::get_input_event( const keyboard_mode preferred_keyboard_mode )
{
#if defined(ENABLE_FP3D)
    fp3d_preferred_text_input = actual_keyboard_mode( preferred_keyboard_mode ) == keyboard_mode::keychar;
#endif
    if( test_mode ) {
        // input should be skipped in caller's code
        throw std::runtime_error( "input_manager::get_input_event called in test mode" );
    }

#if !defined(__ANDROID__) && !(defined(TARGET_OS_IPHONE) && TARGET_OS_IPHONE == 1)
#if !defined(_WIN32) || !defined(ENABLE_FP3D)
    if( actual_keyboard_mode( preferred_keyboard_mode ) == keyboard_mode::keychar
#if defined(ENABLE_FP3D)
        || fp3d_compositor::menu_text_input()
#endif
      ) {
        StartTextInput();
    } else {
        StopTextInput();
    }
#endif
#else
    // TODO: support keycode mode if hardware keyboard is connected?
    ( void ) preferred_keyboard_mode;
#endif

    previously_pressed_key = 0;

    // standards note: getch is sometimes required to call refresh
    // see, e.g., http://linux.die.net/man/3/getch
    // so although it's non-obvious, that refresh() call (and maybe InvalidateRect?) IS supposed to be there
    // however, the refresh call has not effect when nothing has been drawn, so
    // we can skip screen update if `needupdate` is false to improve performance during mouse
    // move events.
    wnoutrefresh( catacurses::stdscr );

    const bool panel_frame =
#if defined(ENABLE_FP3D)
        fp3d_compositor::panel_input_active() && ui_adaptor::has_imgui();
#else
        false;
#endif
    // Present the newly drawn panel once, then let the next frame consume
    // the polled events instead of presenting the old overlay a second time.
    const bool native_modal_frame =
#if defined(ENABLE_FP3D)
        fp3d_compositor::native_modal_hud_active() && ui_adaptor::has_imgui();
#else
        false;
#endif
    if( needupdate || panel_frame || native_modal_frame ) {
        refresh_display();
    } else if( ui_adaptor::has_imgui() ) {
        try_sdl_update();
    }

    if( inputdelay < 0 ) {
        do {
            CheckMessages( panel_frame );
            if( last_input.type != input_event_t::error ) {
                break;
            }
            SDL_Delay( 1 );
        } while( last_input.type == input_event_t::error );
    } else if( inputdelay > 0 ) {
        uint32_t starttime = SDL_GetTicks();
        uint32_t endtime = 0;
        bool timedout = false;
        do {
            CheckMessages( panel_frame );
            endtime = SDL_GetTicks();
            if( last_input.type != input_event_t::error ) {
                break;
            }
#if defined(ENABLE_FP3D)
            // SDL input wins above. A completed host update can end just the
            // guest world wait, never a menu, title or character creation wait.
            if( guest_frame_wait && ( fp3d_multiplayer::guest_update_ready() ||
                                      !world_frame_clock.remaining_ns( SDL_GetTicksNS() ) ) ) {
                last_input.type = input_event_t::timeout;
                break;
            }
#endif
#if defined(_WIN32) && defined(ENABLE_FP3D)
            // Wake just the title's idle wait when a complete new frame is
            // available. Input still has priority and other menus keep their timeout.
            if( title_link_input && main_menu_demo_active &&
                fp3d_menu::new_shared_frame( menu_shm_peek_seq(), menu_shm_last_seq ) ) {
                last_input.type = input_event_t::timeout;
                break;
            }
#endif
            SDL_Delay( 1 );
            timedout = endtime >= starttime + inputdelay;
            if( timedout ) {
                last_input.type = input_event_t::timeout;
            }
        } while( !timedout );
    } else {
        CheckMessages( panel_frame );
    }

    MousePositionPixels( &last_input.mouse_pos.x, &last_input.mouse_pos.y );
    if( last_input.type == input_event_t::keyboard_char ) {
        previously_pressed_key = last_input.get_first_input();
#if defined(__ANDROID__)
        android_vibrate();
#endif
    }
#if defined(__ANDROID__)
    else if( last_input.type == input_event_t::gamepad ) {
        android_vibrate();
    }
#endif

    return last_input;
}

bool gamepad_available()
{
    return gamepad::get_controller() != nullptr;
}

void rescale_tileset( int size )
{
    // zoom is calculated as powers of 2 so need to convert swap zoom between 4 and 64
    if( size <= pow( 2, get_option<int>( "SWAP_ZOOM" ) + 1 ) && use_far_tiles ) {
        tilecontext = fartilecontext;
        g->mark_main_ui_adaptor_resize();
    } else {
        tilecontext = closetilecontext;
        g->mark_main_ui_adaptor_resize();
    }
    tilecontext->set_draw_scale( size );
}

static window_dimensions get_window_dimensions( const catacurses::window &win,
        const point &pos, const point &size )
{
    window_dimensions dim;
    if( use_tiles && g && win == g->w_terrain ) {
        // tiles might have different dimensions than standard font
        dim.scaled_font_size.x = tilecontext->get_tile_width();
        dim.scaled_font_size.y = tilecontext->get_tile_height();
    } else if( map_font && g && win == g->w_terrain ) {
        // map font (if any) might differ from standard font
        dim.scaled_font_size.x = map_font->width;
        dim.scaled_font_size.y = map_font->height;
    } else if( overmap_font && g && win == g->w_overmap ) {
        if( use_tiles && use_tiles_overmap ) {
            // tiles might have different dimensions than standard font
            dim.scaled_font_size.x = overmap_tilecontext->get_tile_width();
            dim.scaled_font_size.y = overmap_tilecontext->get_tile_height();
        } else {
            dim.scaled_font_size.x = overmap_font->width;
            dim.scaled_font_size.y = overmap_font->height;
        }
    } else {
        dim.scaled_font_size.x = fontwidth;
        dim.scaled_font_size.y = fontheight;
    }

    // multiplied by the user's specified scaling factor regardless of whether tiles are in use
    dim.scaled_font_size *= get_scaling_factor();

    if( win ) {
        cata_cursesport::WINDOW *const pwin = win.get<cata_cursesport::WINDOW>();
        dim.window_pos_cell = pwin->pos;
        dim.window_size_cell.x = pwin->width;
        dim.window_size_cell.y = pwin->height;
    } else {
        dim.window_pos_cell = pos;
        dim.window_size_cell = size;
    }

    // the window position is *always* in standard font dimensions!
    dim.window_pos_pixel = point( dim.window_pos_cell.x * fontwidth,
                                  dim.window_pos_cell.y * fontheight );
    // But the size of the window might not be.
    if( use_tiles && g && win == g->w_terrain ) {
        // The terrain GUI has special size during rendering.
        dim.window_size_pixel.x = TERRAIN_WINDOW_TERM_WIDTH * fontwidth;
        dim.window_size_pixel.y = TERRAIN_WINDOW_TERM_HEIGHT * fontheight;
    } else if( use_tiles && use_tiles_overmap && g && win == g->w_overmap ) {
        // The overmap GUI has special size during rendering.
        dim.window_size_pixel.x = OVERMAP_WINDOW_TERM_WIDTH * fontwidth;
        dim.window_size_pixel.y = OVERMAP_WINDOW_TERM_HEIGHT * fontheight;
    } else {
        // Otherwise, the window size corresponds to the window font size.
        dim.window_size_pixel.x = dim.window_size_cell.x * dim.scaled_font_size.x;
        dim.window_size_pixel.y = dim.window_size_cell.y * dim.scaled_font_size.y;
    }

    return dim;
}


int get_window_width()
{
    return WindowWidth;
}

int get_window_height()
{
    return WindowHeight;
}

window_dimensions get_window_dimensions( const catacurses::window &win )
{
    return get_window_dimensions( win, point::zero, point::zero );
}

window_dimensions get_window_dimensions( const point &pos, const point &size )
{
    return get_window_dimensions( {}, pos, size );
}

static std::optional<tripoint_bub_ms> map_coordinates_at( const catacurses::window &capture_win,
        const point &offset, const point &coordinate,
        std::array<double, 2> *fraction = nullptr )
{
    const window_dimensions dim = get_window_dimensions( capture_win );

    const point &win_min = dim.window_pos_pixel;
    const point &win_size = dim.window_size_pixel;
    const point win_max = win_min + win_size;

    // Translate mouse coordinates to map coordinates based on tile size
    // Check if click is within bounds of the window we care about
    const half_open_rectangle<point> win_bounds( win_min, win_max );
    if( !win_bounds.contains( coordinate ) ) {
        return std::nullopt;
    }

    point screen_pos = coordinate - win_min;
#if defined(ENABLE_FP3D)
    if( capture_win == g->w_terrain ) {
        screen_pos += modern_2d_pan() * scaling_factor;
    }
#endif
    const bool use_isometric = g->w_overmap &&
                               capture_win == g->w_overmap ? false : g->is_tileset_isometric();

    const point_bub_ms p = cata_tiles::screen_to_player(
                               screen_pos, dim.scaled_font_size, win_size,
                               point_bub_ms( offset ), use_isometric );
    if( fraction ) {
        *fraction = cata_tiles::screen_tile_fraction( screen_pos, dim.scaled_font_size, win_size,
                    p - point_bub_ms( offset ), use_isometric );
    }

    return tripoint_bub_ms( p, get_map().get_abs_sub().z() );
}

std::optional<tripoint_bub_ms> input_context::get_coordinates( const catacurses::window
        &capture_win, const point &offset, const bool ) const
{
    return coordinate_input_received ?
           map_coordinates_at( capture_win ? capture_win : g->w_terrain, offset, coordinate ) :
           std::nullopt;
}

#if defined(ENABLE_FP3D)
std::optional<tripoint_bub_ms> modern_2d_pointer_hit( std::array<double, 2> &fraction,
        const point *click )
{
    if( !g || !g->w_terrain || g->ter_view_p.z() != get_avatar().posz() ) {
        return std::nullopt;
    }
    point cursor;
    if( click ) {
        cursor = *click;
    } else {
        MousePositionPixels( &cursor.x, &cursor.y );
    }
    fraction = { 0.5, 0.5 };
    auto hit = map_coordinates_at( g->w_terrain, g->ter_view_p.raw().xy(), cursor, &fraction );
    // The loaded map origin need not be the floor shown by the realtime camera.
    if( hit ) {
        hit->z() = g->ter_view_p.z();
    }
    return hit;
}

std::optional<tripoint_bub_ms> modern_2d_pointer_tile()
{
    point cursor;
    MousePositionPixels( &cursor.x, &cursor.y );
    return modern_2d_pointer_tile( cursor );
}

std::optional<tripoint_bub_ms> modern_2d_pointer_tile( const point &cursor )
{
    std::array<double, 2> fraction;
    return modern_2d_pointer_hit( fraction, &cursor );
}
#endif

int get_terminal_width()
{
    return TERMINAL_WIDTH;
}

int get_terminal_height()
{
    return TERMINAL_HEIGHT;
}

int get_scaling_factor()
{
    return scaling_factor;
}

static int map_font_width()
{
    if( use_tiles && tilecontext ) {
        return tilecontext->get_tile_width();
    }
    return ( map_font ? map_font.get() : font.get() )->width;
}

static int map_font_height()
{
    if( use_tiles && tilecontext ) {
        return tilecontext->get_tile_height();
    }
    return ( map_font ? map_font.get() : font.get() )->height;
}

static int overmap_font_width()
{
    if( use_tiles && overmap_tilecontext && use_tiles_overmap ) {
        return overmap_tilecontext->get_tile_width();
    }
    return ( overmap_font ? overmap_font.get() : font.get() )->width;
}

static int overmap_font_height()
{
    if( use_tiles && overmap_tilecontext && use_tiles_overmap ) {
        return overmap_tilecontext->get_tile_height();
    }
    return ( overmap_font ? overmap_font.get() : font.get() )->height;
}

void to_map_font_dim_width( int &w )
{
    w = ( w * fontwidth ) / map_font_width();
}

void to_map_font_dim_height( int &h )
{
    h = ( h * fontheight ) / map_font_height();
}

void to_map_font_dimension( int &w, int &h )
{
    to_map_font_dim_width( w );
    to_map_font_dim_height( h );
}

void from_map_font_dimension( int &w, int &h )
{
    w = ( w * map_font_width() + fontwidth - 1 ) / fontwidth;
    h = ( h * map_font_height() + fontheight - 1 ) / fontheight;
}

void to_overmap_font_dimension( int &w, int &h )
{
    w = ( w * fontwidth ) / overmap_font_width();
    h = ( h * fontheight ) / overmap_font_height();
}

bool is_draw_tiles_mode()
{
    return use_tiles;
}

bool catacurses::supports_256_colors()
{
    // trust SDL to do the right thing instead
    return false;
}

/** Saves a screenshot of the current viewport, as a PNG file, to the given location.
* @param file_path: A full path to the file where the screenshot should be saved.
* @returns `true` if the screenshot generation was successful, `false` otherwise.
*/
bool save_screenshot( const std::string &file_path )
{
    // Note: the viewport is returned by SDL and we don't have to manage its lifetime.
    SDL_Rect viewport;

    // Get the viewport size (width and height of the screen)
    SDL_GetRenderViewport( renderer.get(), &viewport );

    // Create SDL_Surface with depth of 32 bits (note: using zeros for the RGB masks sets a default value, based on the depth; Alpha mask will be 0).
    SDL_Surface_Ptr surface = CreateRGBSurface( 0, viewport.w, viewport.h, 32, 0, 0, 0, 0 );

    // Get data from SDL_Renderer and save them into surface
    if( printErrorIf( ReadRenderPixels( renderer.get(), nullptr, surface->format,
                                            surface->pixels, surface->pitch ) != 0,
                      "save_screenshot: cannot read data from SDL_Renderer." ) ) {
        return false;
    }

    // Save screenshot as PNG file
    if( printErrorIf( !IMG_SavePNG( surface.get(), file_path.c_str() ),
                      std::string( "save_screenshot: cannot save screenshot file: " + file_path ).c_str() ) ) {
        return false;
    }

    return true;
}

#ifdef _WIN32
HWND getWindowHandle()
{
    return static_cast<HWND>( SDL_GetPointerProperty( SDL_GetWindowProperties( ::window.get() ),
                              SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr ) );
}
#endif

void set_title( const std::string &title )
{
    if( ::window ) {
        SDL_SetWindowTitle( ::window.get(), title.c_str() );
    }
}

const SDL_Renderer_Ptr &get_sdl_renderer()
{
    return renderer;
}

#endif // TILES

bool window_contains_point_relative( const catacurses::window &win, const point &p )
{
    const point bound = point( catacurses::getmaxx( win ), catacurses::getmaxy( win ) );
    const half_open_rectangle<point> win_bounds( point::zero, bound );
    return win_bounds.contains( p );
}
