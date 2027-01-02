/* Main Loop for cataclysm
 * Linux only I guess
 * But maybe not
 * Who knows
 */

// KG: Yes, the above is inaccurate now. It's also a poem, it stays.

// IWYU pragma: no_include <sys/signal.h>
#include <algorithm>
#include <array>
#include <clocale>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>
#if defined(_WIN32)
#include "platform_win.h"
#else
#include <csignal>
#endif

#include <flatbuffers/util.h>

#include "avatar.h"
#include "cached_options.h"
#include "cata_path.h"
#include "color.h"
#include "compatibility.h"
#include "crash.h"
#include "cursesdef.h"
#include "debug.h"
#include "do_turn.h"
#include "event.h"
#include "event_bus.h"
#include "filesystem.h"
#include "game.h"
#include "game_constants.h"
#include "game_ui.h"
#include "get_version.h"
#include "help.h"
#include "input.h"
#include "loading_ui.h"
#include "main_menu.h"
#include "map.h"
#include "npc.h"
#include "overmapbuffer.h"
#include "sdltiles.h"
#include "vehicle.h"
#include "veh_type.h"
#include "worldfactory.h"
#include "mapsharing.h"
#include "memory_fast.h"
#include "options.h"
#include "ordered_static_globals.h"
#include "output.h"
#include "path_info.h"
#include "rng.h"
#include "system_locale.h"
#include "translations.h"
#include "type_id.h"
#include "ui_manager.h"
#include "cata_imgui.h"

#if defined(TILES) && defined(ENABLE_FP3D)
#include "fp3d_compositor.h"
#include "fp3d_multiplayer.h"
#include "fp3d_eos_directory.h"
#include "fp3d_ui_language.h"
#include "fp3d_menu_demo_worker.inc"
#include "fp3d_menu_prewarm.h"
#include "fp3d_menu_startup.h"
#endif

#if defined(EMSCRIPTEN)
#include <emscripten.h>
#endif

#if defined(PREFIX)
#   undef PREFIX
#   include "prefix.h"
#endif

class ui_adaptor;

#if defined(TILES) || defined(SDL_SOUND)
#   if defined(_MSC_VER) && defined(USE_VCPKG)
#      include <SDL3/SDL_version.h>
#   else
#      include <SDL3/SDL_version.h>
#   endif
#endif

#if defined(_WIN32) && defined(TILES) && defined(ENABLE_FP3D)
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_messagebox.h>
#include "json_file_path.h"
#endif

#if defined(__ANDROID__)
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_keyboard.h>
#include <SDL3/SDL_system.h>
#include <android/log.h>
#include <unistd.h>

// Taken from: https://codelab.wordpress.com/2014/11/03/how-to-use-standard-output-streams-for-logging-in-android-apps/
// Force Android standard output to adb logcat output

static int pfd[2];
static pthread_t thr;
static const char *tag = "cdda";

static void *thread_func( void * )
{
    ssize_t rdsz;
    char buf[128];
    for( ;; ) {
        if( ( ( rdsz = read( pfd[0], buf, sizeof buf - 1 ) ) > 0 ) ) {
            if( buf[rdsz - 1] == '\n' ) {
                --rdsz;
            }
            buf[rdsz] = 0;  /* add null-terminator */
            __android_log_write( ANDROID_LOG_DEBUG, tag, buf );
        }
    }
    return 0;
}

int start_logger( const char *app_name )
{
    tag = app_name;

    /* make stdout line-buffered and stderr unbuffered */
    setvbuf( stdout, 0, _IOLBF, 0 );
    setvbuf( stderr, 0, _IONBF, 0 );

    /* create the pipe and redirect stdout and stderr */
    pipe( pfd );
    dup2( pfd[1], 1 );
    dup2( pfd[1], 2 );

    /* spawn the logging thread */
    if( pthread_create( &thr, 0, thread_func, 0 ) == -1 ) {
        return -1;
    }
    pthread_detach( thr );
    return 0;
}

#endif //__ANDROID__

namespace
{

#if defined(_WIN32) and defined(TILES)
// Used only if AttachConsole() works
FILE *CONOUT;
#endif
void exit_handler( int s )
{
    const int old_timeout = inp_mngr.get_timeout();
    inp_mngr.reset_timeout();
    if( s != 2 || query_yn( _( "Really Quit?  All unsaved changes will be lost." ) ) ) {
        deinitDebug();

        int exit_status = 0;
        g.reset();

        catacurses::endwin();

#if defined(__ANDROID__)
        // Avoid capturing SIGABRT on exit on Android in crash report
        // Can be removed once the SIGABRT on exit problem is fixed
        signal( SIGABRT, SIG_DFL );
#endif

        imclient.reset();
        exit( exit_status );
    }
    inp_mngr.set_timeout( old_timeout );
    ui_manager::redraw_invalidated();
    catacurses::doupdate();
}

struct arg_handler {
    //! Handler function to be invoked when this argument is encountered. The handler will be
    //! called with the number of parameters after the flag was encountered, along with the array
    //! of following parameters. It must return an integer indicating how many parameters were
    //! consumed by the call or -1 to indicate that a required argument was missing.
    using handler_method = std::function<int ( int, const char ** )>;

    std::string_view flag;  //!< The commandline parameter to handle (e.g., "--seed").
    std::string_view param_documentation;  //!< Human readable description of this arguments parameter.
    std::string_view documentation;  //!< Human readable documentation for this argument.
    std::string_view help_group; //!< Section of the help message in which to include this argument.
    int num_args; //!< How many further arguments are expected for this parameter (usually 0 or 1).
    handler_method handler;  //!< The callback to be invoked when this argument is encountered.
};

template<typename FirstPassArgs, typename SecondPassArgs>
void printHelpMessage( const FirstPassArgs &first_pass_arguments,
                       const SecondPassArgs &second_pass_arguments )
{
    // Group all arguments by help_group.
    std::multimap<std::string, const arg_handler *> help_map;
    for( const arg_handler &handler : first_pass_arguments ) {
        help_map.emplace( handler.help_group, &handler );
    }
    for( const arg_handler &handler : second_pass_arguments ) {
        help_map.emplace( handler.help_group, &handler );
    }

    std::cout << "Command line parameters:\n";
    std::string current_help_group;
    for( std::pair<const std::string, const arg_handler *> &help_entry : help_map ) {
        if( help_entry.first != current_help_group ) {
            current_help_group = help_entry.first;
            std::cout << "\n" << current_help_group << "\n";
        }

        const arg_handler *handler = help_entry.second;
        std::cout << handler->flag << " " << handler->param_documentation;
        if( !handler->documentation.empty() ) {
            std::cout << "\n    " << handler->documentation << "\n";
        }
    }
    std::cout << std::endl;
}

/**
 * Displays current application version and compile options values
 */
void printVersionMessage()
{
#if defined(TILES)
    const bool hasTiles = true;
#else
    const bool hasTiles = false;
#endif

#if defined(SDL_SOUND)
    const bool hasSound = true;
#else
    const bool hasSound = false;
#endif

    printf( "Cataclysm Dark Days Ahead: %s\n\n"
            "%ctiles, %csound\n\n"
            "data dir: %s\nuser dir: %s\n",
            getVersionString(),
            hasTiles ? '+' : '-',
            hasSound ? '+' : '-',
            PATH_INFO::datadir().c_str(),
            PATH_INFO::user_dir().c_str() );
}

void process_args( const char **argv, int argc, const std::vector<arg_handler> &arg_handlers )
{
    while( argc ) {
        bool arg_handled = false;
        for( const arg_handler &handler : arg_handlers ) {
            if( handler.flag == argv[0] ) {
                argc--;
                argv++;
                if( argc < handler.num_args ) {
                    std::cout << "Missing expected argument to command line parameter " << handler.flag << std::endl;
                    std::exit( 1 );
                }
                int args_consumed = handler.handler( argc, argv );
                if( args_consumed < 0 ) {
                    printf( "Failed parsing parameter '%s'\n", *( argv - 1 ) );
                    std::exit( 1 );
                }
                argc -= args_consumed;
                argv += args_consumed;
                arg_handled = true;
                break;
            }
        }
        // Skip other options.
        if( !arg_handled ) {
            --argc;
            ++argv;
        }
    }
}

struct cli_opts {
    int seed = time( nullptr );
    bool verifyexit = false;
    bool noverify = false;
    bool check_mods = false;
    std::vector<std::string> opts;
    std::string world; /** if set try to load first save in this world on startup */
    bool disable_ascii_art = false;
    std::string menu_demo_worker_output;
    std::string menu_demo_tileset;
    std::string menu_demo_user_gfx;
    int menu_demo_canvas_width = 0;
    int menu_demo_canvas_height = 0;
    bool data_path_explicit = false;
    bool userdir_explicit = false;
};

cli_opts parse_commandline( int argc, const char **argv )
{
    cli_opts result;

    constexpr std::string_view section_default;
    constexpr std::string_view section_map_sharing = "Map sharing";
    constexpr std::string_view section_user_directory = "User directories";
    constexpr std::string_view section_accessibility = "Accessibility";
    const std::vector<arg_handler> first_pass_arguments = {{
            {
                "--seed", "<string of letters and or numbers>",
                "Sets the random number generator's seed value",
                section_default,
                1,
                [&result]( int, const char **params ) -> int {
                    const unsigned char *hash_input = reinterpret_cast<const unsigned char *>( params[0] );
                    result.seed = djb2_hash( hash_input );
                    return 1;
                }
            },
            {
                "--jsonverify", {},
                "Checks the CDDA json files and exits",
                section_default,
                0,
                [&result]( int, const char ** ) -> int {
                    result.verifyexit = true;
                    return 0;
                }
            },
            {
                "--check-mods", "[mod…]",
                "Checks the json files belonging to given CDDA mod and exits",
                section_default,
                1,
                [&result]( int n, const char **params ) -> int {
                    result.check_mods = true;
                    test_mode = true;
                    for( int i = 0; i < n; ++i )
                    {
                        result.opts.emplace_back( params[ i ] );
                    }
                    return 0;
                }
            },
            {
                "--noverify", {},
                "Skips JSON verification",
                section_default,
                0,
                [&result]( int, const char ** ) -> int {
                    result.noverify = true;
                    return 0;
                }
            },
            {
                "--world", "<name>",
                "Load world",
                section_default,
                1,
                [&result]( int, const char **params ) -> int {
                    result.world = params[0];
                    return 1;
                }
            },
            {
                "--menu-demo-worker", "<private output directory>",
                "Run an isolated native game-world title scene worker",
                section_default,
                1,
                [&result]( int, const char **params ) -> int {
                    result.menu_demo_worker_output = params[0];
                    return 1;
                }
            },
            {
                "--menu-demo-tileset", "<tileset id>",
                "Use the main game's active tileset for its isolated demo",
                section_default,
                1,
                [&result]( int, const char **params ) -> int {
                    result.menu_demo_tileset = params[0];
                    return 1;
                }
            },
            {
                "--menu-demo-user-gfx", "<path>",
                "Find user-installed tilesets for the isolated title scene",
                section_default,
                1,
                [&result]( int, const char **params ) -> int {
                    result.menu_demo_user_gfx = params[0];
                    return 1;
                }
            },
            {
                "--menu-demo-canvas", "<width>x<height>",
                "Pixel size the title screen will blit the demo frames at",
                section_default,
                1,
                [&result]( int, const char **params ) -> int {
                    const std::string spec( params[0] );
                    const size_t sep = spec.find( 'x' );
                    if( sep != std::string::npos ) {
                        result.menu_demo_canvas_width = std::atoi( spec.substr( 0, sep ).c_str() );
                        result.menu_demo_canvas_height = std::atoi( spec.substr( sep + 1 ).c_str() );
                    }
                    return 1;
                }
            },
            {
                "--basepath", "<path>",
                "Base path for all game data subdirectories",
                section_default,
                1,
                [&result]( int, const char **params )
                {
                    result.data_path_explicit = true;
                    PATH_INFO::init_base_path( params[0] );
                    PATH_INFO::set_standard_filenames();
                    return 1;
                }
            },
            {
                "--shared", {},
                "Activates the map-sharing mode",
                section_map_sharing,
                0,
                []( int, const char ** ) -> int {
                    MAP_SHARING::setSharing( true );
                    MAP_SHARING::setCompetitive( true );
                    MAP_SHARING::setWorldmenu( false );
                    return 0;
                }
            },
            {
                "--username", "<name>",
                "Instructs map-sharing code to use this name for your character.",
                section_map_sharing,
                1,
                []( int, const char **params ) -> int {
                    MAP_SHARING::setUsername( params[0] );
                    return 1;
                }
            },
            {
                "--addadmin", "<username>",
                "Instructs map-sharing code to use this name for your character and give you "
                "access to the cheat functions.",
                section_map_sharing,
                1,
                []( int, const char **params ) -> int {
                    MAP_SHARING::addAdmin( params[0] );
                    return 1;
                }
            },
            {
                "--adddebugger", "<username>",
                "Informs map-sharing code that you're running inside a debugger",
                section_map_sharing,
                1,
                []( int, const char **params ) -> int {
                    MAP_SHARING::addDebugger( params[0] );
                    return 1;
                }
            },
            {
                "--competitive", {},
                "Instructs map-sharing code to disable access to the in-game cheat functions",
                section_map_sharing,
                0,
                []( int, const char ** ) -> int {
                    MAP_SHARING::setCompetitive( true );
                    return 0;
                }
            },
            {
                "--userdir", "<path>",
                // NOLINTNEXTLINE(cata-text-style): the dot is not a period
                "Base path for user-overrides to files from the ./data directory and named below",
                section_user_directory,
                1,
                [&result]( int, const char **params ) -> int {
                    PATH_INFO::init_user_dir( params[0] );
                    PATH_INFO::set_standard_filenames();
                    result.userdir_explicit = true;
                    return 1;
                }
            },
            {
                "--disable-ascii-art", {},
                "Disable aesthetic ascii art in menus and descriptions.",
                section_accessibility,
                0,
                [&result]( int, const char ** ) -> int {
                    result.disable_ascii_art = true;
                    return 0;
                }
            }
        }
    };

    // The following arguments are dependent on one or more of the previous flags and are run
    // in a second pass.
    const std::vector<arg_handler> second_pass_arguments = {{
            {
                "--worldmenu", {},
                "Enables the world menu in the map-sharing code",
                section_map_sharing,
                0,
                []( int, const char ** ) -> int {
                    MAP_SHARING::setWorldmenu( true );
                    return true;
                }
            },
            {
                "--datadir", "<directory name>",
                "Sub directory from which game data is loaded",
                {},
                1,
                [&result]( int, const char **params ) -> int {
                    result.data_path_explicit = true;
                    PATH_INFO::set_datadir( params[0] );
                    return 1;
                }
            },
            {
                "--savedir", "<directory name>",
                "Subdirectory for game saves",
                section_user_directory,
                1,
                []( int, const char **params ) -> int {
                    PATH_INFO::set_savedir( params[0] );
                    return 1;
                }
            },
            {
                "--configdir", "<directory name>",
                "Subdirectory for game configuration",
                section_user_directory,
                1,
                []( int, const char **params ) -> int {
                    PATH_INFO::set_config_dir( params[0] );
                    return 1;
                }
            },
            {
                "--memorialdir", "<directory name>",
                "Subdirectory for memorials",
                section_user_directory,
                1,
                []( int, const char **params ) -> int {
                    PATH_INFO::set_memorialdir( params[0] );
                    return 1;
                }
            },
            {
                "--optionfile", "<filename>",
                "Name of the options file within the configdir",
                section_user_directory,
                1,
                []( int, const char **params ) -> int {
                    PATH_INFO::set_options( params[0] );
                    return 1;
                }
            },
            {
                "--keymapfile", "<filename>",
                "Name of the keymap file within the configdir",
                section_user_directory,
                1,
                []( int, const char **params ) -> int {
                    PATH_INFO::set_keymap( params[0] );
                    return 1;
                }
            },
            {
                "--autopickupfile", "<filename>",
                "Name of the autopickup options file within the configdir",
                {},
                1,
                []( int, const char **params ) -> int {
                    PATH_INFO::set_autopickup( params[0] );
                    return 1;
                }
            },
            {
                "--motdfile", "<filename>",
                "Name of the message of the day file within the motd directory",
                {},
                1,
                []( int, const char **params ) -> int {
                    PATH_INFO::set_motd( params[0] );
                    return 1;
                }
            },
        }
    };

    if( std::count( argv, argv + argc, std::string( "--help" ) ) ) {
        printHelpMessage( first_pass_arguments, second_pass_arguments );
        std::exit( 0 );
    }

    if( std::count( argv, argv + argc, std::string( "--version" ) ) ) {
        printVersionMessage();
        std::exit( 0 );
    }

    // skip program name
    --argc;
    ++argv;

    process_args( argv, argc, first_pass_arguments );
    process_args( argv, argc, second_pass_arguments );

    return result;
}

#if defined(_WIN32) && defined(TILES) && defined(ENABLE_FP3D)
// Existing portable profile folders can be readable but protected against
// writes. Check before play, without touching any real save or settings file.
static void check_profile_access()
{
    for( const cata_path &dir : { PATH_INFO::savedir_path(), PATH_INFO::config_dir_path() } ) {
        // New profiles may not have a save folder until the first launch.
        assure_dir_exist( dir );
        const auto probe = json_file_path( dir.get_unrelative_path() /
                                         ( ".write-check-" + std::to_string( GetCurrentProcessId() ) ) );
        const HANDLE file = CreateFileW( probe.c_str(), GENERIC_WRITE | DELETE, 0, nullptr, CREATE_NEW,
                                       FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr );
        DWORD written = 0;
        const bool ok = file != INVALID_HANDLE_VALUE &&
                        WriteFile( file, "1", 1, &written, nullptr ) && written == 1;
        const DWORD error = GetLastError();
        if( file != INVALID_HANDLE_VALUE ) {
            CloseHandle( file );
        }
        if( ok ) {
            continue;
        }
        std::error_code ec;
        const auto absolute = std::filesystem::absolute( dir.get_unrelative_path(), ec );
        const auto location = ec ? dir.generic_u8string() : absolute.u8string();
        const std::string message = string_format( fp3d_ui::text(
                    "Cannot write to %s (Windows error %d). Game progress or settings may not be saved. Copy the full game including the user folder to a writable location and restart.",
                    "无法写入 %s（Windows 错误 %d）。游戏进度或设置可能无法保存。请将完整游戏连同 user 文件夹复制到可写目录后重新启动。" ),
                location, error );
        DebugLog( D_WARNING, DC_ALL ) << message;
        if( !std::getenv( "CDDA_FP3D_QA_HIDDEN_TITLE" ) ) {
            SDL_ShowSimpleMessageBox( SDL_MESSAGEBOX_WARNING, "CDDA Modern Mode", message.c_str(), nullptr );
        }
        break;
    }
}
#endif

bool assure_essential_dirs_exist()
{
    using namespace PATH_INFO;
    std::vector<std::string> essential_paths{
        config_dir(),
        savedir(),
        templatedir(),
        user_font(),
        user_sound().get_unrelative_path().u8string(),
        user_gfx().get_unrelative_path().u8string()
    };
    for( const std::string &path : essential_paths ) {
        if( !assure_dir_exist( path ) ) {
            popup( _( "Unable to make directory \"%s\".  Check permissions." ), path );
            return false;
        }
    }
    return true;
}

}  // namespace

#if defined(EMSCRIPTEN)
EM_ASYNC_JS( void, mount_idbfs, (), {
    console.log( "Mounting IDBFS for persistence..." );
    FS.mkdir( '/home/web_user/.cataclysm-dda' );
    FS.mount( IDBFS, {}, '/home/web_user/.cataclysm-dda' );
    await new Promise( function( resolve, reject )
    {
        FS.syncfs( true, function( err ) {
            if( err ) {
                reject( err );
            } else {
                console.log( "Successfully mounted IDBFS." );
                resolve();
            }
        } );
    } );

    let fsNeedsSync = false;
    window.setFsNeedsSync = function setFsNeedsSync()
    {
        if( !fsNeedsSync ) {
            requestAnimationFrame( syncFs );
        }
        fsNeedsSync = true;
    };

    function syncFs()
    {
        console.log( "Persisting to IDBFS..." );
        FS.syncfs( false, function( err ) {
            fsNeedsSync = false;
            if( err ) {
                console.error( err );
            } else {
                console.log( "Successfully persisted to IDBFS..." );
            }
        } );
    }
} );
#endif

#if defined(USE_WINMAIN)
int APIENTRY WinMain( _In_ HINSTANCE /* hInstance */, _In_opt_ HINSTANCE /* hPrevInstance */,
                      _In_ LPSTR /* lpCmdLine */, _In_ int /* nCmdShow */ )
{
    int argc = __argc;
    char **argv = __argv;
#elif defined(__ANDROID__)
extern "C" int SDL_main( int argc, char **argv ) {
#else
int main( int argc, const char *argv[] )
{
#endif
    ordered_static_globals();
#if !defined(_WIN32) || defined(BACKTRACE)
    init_crash_handlers();
#endif
    reset_floating_point_mode();
#if defined(FLATBUFFERS_LOCALE_INDEPENDENT) && (FLATBUFFERS_LOCALE_INDEPENDENT > 0)
    flatbuffers::ClassicLocale::Get();
#endif

#if defined(EMSCRIPTEN)
    mount_idbfs();
#endif

    on_out_of_scope json_member_reporting_guard{ [] {
            // Disable reporting unvisited members if stack unwinding leaves main early.
            Json::globally_report_unvisited_members( false );
        } };

#if defined(_WIN32) and defined(TILES)
    const HANDLE std_output { GetStdHandle( STD_OUTPUT_HANDLE ) }, std_error { GetStdHandle( STD_ERROR_HANDLE ) };
    if( std_output != INVALID_HANDLE_VALUE and std_error != INVALID_HANDLE_VALUE ) {
        if( AttachConsole( ATTACH_PARENT_PROCESS ) ) {
            if( std_output == nullptr ) {
                freopen_s( &CONOUT, "CONOUT$", "w", stdout );
            }
            if( std_error == nullptr ) {
                freopen_s( &CONOUT, "CONOUT$", "w", stderr );
            }
        }
    }
#endif
#if defined(__ANDROID__)
    // Start the standard output logging redirector
    start_logger( "cdda" );

    // On Android first launch, we copy all data files from the APK into the app's writeable folder so std::io stuff works.
    // Use the external storage so it's publicly modifiable data (so users can mess with installed data, save games etc.)
    std::string external_storage_path( SDL_GetAndroidExternalStoragePath() );

    PATH_INFO::init_base_path( external_storage_path );
#else
    // Set default file paths
#if defined(PREFIX)
    PATH_INFO::init_base_path( std::string( PREFIX ) );
#else
    PATH_INFO::init_base_path( "" );
#endif
#endif

#if defined(__ANDROID__)
    PATH_INFO::init_user_dir( external_storage_path );
#else
#   if defined(USE_HOME_DIR) || defined(USE_XDG_DIR) || defined(EMSCRIPTEN)
    PATH_INFO::init_user_dir( "" );
#   else
    PATH_INFO::init_user_dir( "." );
#   endif
#endif
    PATH_INFO::set_standard_filenames();

    MAP_SHARING::setDefaults();

    cli_opts cli = parse_commandline( argc, const_cast<const char **>( argv ) );
#if !defined(__ANDROID__)
    std::filesystem::path portable_root = PATH_INFO::base_path().get_unrelative_path();
#if defined(_WIN32) && defined(TILES) && defined(ENABLE_FP3D)
    if( !cli.data_path_explicit && !dir_exist( PATH_INFO::datadir() ) ) {
        if( const char *base = SDL_GetBasePath() ) {
            const std::filesystem::path executable_dir = std::filesystem::u8path( base ).parent_path();
            const std::filesystem::path shared = executable_dir.parent_path() / "0i1";
            // The local SDL3 installation keeps its profile and models beside
            // the EXE and shares game data with the adjacent runtime.
            if( executable_dir.filename() == "p6-sdl3" &&
                dir_exist( ( shared / "data" / "core" ).generic_string() ) ) {
                PATH_INFO::init_base_path( shared.generic_string() );
                PATH_INFO::set_standard_filenames();
                portable_root = executable_dir;
            }
        }
    }
#endif
    // Portable layout: when no --userdir was supplied, prefer the "user"
    // directory that sits next to the executable. The packaged launcher passes
    // that same directory explicitly, so double-clicking the executable now
    // opens the very same profile (options, saves, tileset) instead of quietly
    // creating a second one under the current working directory.
    if( !cli.userdir_explicit ) {
        const std::filesystem::path portable = portable_root / "user";
        if( dir_exist( portable.generic_string() ) ) {
            PATH_INFO::init_user_dir( portable.generic_string() );
            PATH_INFO::set_standard_filenames();
        }
    }
#endif
#if defined(_WIN32) && defined(TILES) && defined(ENABLE_FP3D)
    if( !cli.menu_demo_worker_output.empty() ) {
        fp3d_menu::set_worker_user_gfx( cli.menu_demo_user_gfx );
        // Only the isolated process uses the lighter native tile loading path.
        _putenv_s( "CDDA_NATIVE_MENU_DEMO", "1" );
        _putenv_s( "CDDA_NATIVE_MENU_GFX", cli.menu_demo_user_gfx.c_str() );
        _putenv_s( "CDDA_NATIVE_MENU_TILESET", cli.menu_demo_tileset.c_str() );
        // A hidden Windows window lets the worker use SDL GPU. Retain the
        // dummy driver for systems without a usable video display.
        SDL_SetHintWithPriority( SDL_HINT_VIDEO_DRIVER, "windows,dummy", SDL_HINT_DEFAULT );
        SDL_SetHintWithPriority( SDL_HINT_AUDIO_DRIVER, "dummy", SDL_HINT_OVERRIDE );
        _putenv_s( "CDDA_FP3D", "0" );
    }
#endif

    if( !dir_exist( PATH_INFO::datadir() ) ) {
        printf( "Fatal: Can't find data directory \"%s\"\nPlease ensure the current working directory is correct or specify data directory with --datadir.  Perhaps you meant to start \"cataclysm-launcher\"?\n",
                PATH_INFO::datadir().c_str() );
        exit( 1 );
    }

    if( !assure_dir_exist( PATH_INFO::user_dir() ) ) {
        printf( "Can't open or create %s. Check permissions.\n",
                PATH_INFO::user_dir().c_str() );
        exit( 1 );
    }

#if defined(EMSCRIPTEN)
    setupDebug( DebugOutput::std_err );
#else
    setupDebug( DebugOutput::file );
#endif
#if defined(_WIN32) && !defined(BACKTRACE)
    // Resolve --userdir and the config directory before caching the log path.
    init_crash_handlers();
#endif
    // NOLINTNEXTLINE(cata-tests-must-restore-global-state)
    json_error_output_colors = json_error_output_colors_t::color_tags;

    /**
     * OS X does not populate locale env vars correctly (they usually default to
     * "C") so don't bother trying to set the locale based on them.
     */
#if !defined(MACOSX)
    if( setlocale( LC_ALL, "" ) == nullptr ) {
        DebugLog( D_WARNING, D_MAIN ) << "Error while setlocale(LC_ALL, '').";
    } else {
#endif
        try {
            std::locale::global( std::locale( "" ) );
        } catch( const std::exception & ) {
            // if user default locale retrieval isn't implemented by system
            try {
                // default to basic C locale
                std::locale::global( std::locale::classic() );
            } catch( const std::exception &err ) {
                debugmsg( "%s", err.what() );
                exit_handler( -999 );
            }
        }
#if !defined(MACOSX)
    }
#endif

    DebugLog( D_INFO, DC_ALL ) << "[main] C locale set to " << setlocale( LC_ALL, nullptr );
    DebugLog( D_INFO, DC_ALL ) << "[main] C++ locale set to " << std::locale().name();

#if defined(TILES) || defined(SDL_SOUND)
    const int linked = SDL_GetVersion();
    DebugLog( D_INFO, DC_ALL ) << "SDL version used during compile is "
                               << SDL_MAJOR_VERSION << "." << SDL_MINOR_VERSION << "." << SDL_MICRO_VERSION;
    DebugLog( D_INFO, DC_ALL ) << "SDL version used during linking and in runtime is "
                               << SDL_VERSIONNUM_MAJOR( linked ) << "." << SDL_VERSIONNUM_MINOR( linked )
                               << "." << SDL_VERSIONNUM_MICRO( linked );
#endif

#if !defined(TILES)
    get_options().init();
    get_options().load();
#endif

#if defined(TILES) && defined(ENABLE_FP3D)
    if( !test_mode ) {
        const auto timeline = std::filesystem::path( PATH_INFO::config_dir() ) /
                              "native_menu_live" / "startup_timeline.txt";
        std::error_code ec;
        std::filesystem::create_directories( timeline.parent_path(), ec );
        fp3d_menu::timeline_set_path( timeline.string() );
        fp3d_menu::timeline_mark( "interface_begin" );
#if defined(_WIN32)
        fp3d_menu::prewarm_requested = cli.menu_demo_worker_output.empty() && cli.world.empty() &&
                                       !cli.verifyexit && !cli.check_mods;
#endif
    }
#endif
    // in test mode don't initialize curses to avoid escape sequences being inserted into output stream
    if( !test_mode ) {
        try {
            // set minimum FULL_SCREEN sizes
            FULL_SCREEN_WIDTH = EVEN_MINIMUM_TERM_WIDTH;
            FULL_SCREEN_HEIGHT = EVEN_MINIMUM_TERM_HEIGHT;
            catacurses::init_interface();
        } catch( const std::exception &err ) {
            // can't use any curses function as it has not been initialized
            std::cerr << "Error while initializing the interface: " << err.what() << std::endl;
            DebugLog( D_ERROR, DC_ALL ) << "Error while initializing the interface: " << err.what() << "\n";
            return 1;
        }
    } else if( cli.check_mods ) {
        get_options().init();
        get_options().load();
    }

    set_language_from_options();

#if defined(_WIN32) && defined(TILES) && defined(ENABLE_FP3D)
    if( !test_mode && cli.menu_demo_worker_output.empty() ) {
        check_profile_access();
    }
#endif
#if defined(TILES) && defined(ENABLE_FP3D)
    fp3d_menu::timeline_mark( "interface_ready" );
#endif

    // The window can draw from here on (SDL, fonts and ImGui are up), so the
    // vanilla loading screen goes up before any of the slow startup work starts.
    loading_ui::begin_startup();
    loading_ui::set_stage( _( "Initializing the game" ) );

    rng_set_engine_seed( cli.seed );

    game_ui::init_ui();

    g = std::make_unique<game>();

    loading_ui::set_stage( _( "Loading the game data" ) );
#if defined(TILES) && defined(ENABLE_FP3D)
    fp3d_menu::timeline_mark( "static_data_begin" );
#endif
    // First load and initialize everything that does not
    // depend on the mods.
    try {
        g->load_static_data();
#if defined(TILES) && defined(ENABLE_FP3D)
        fp3d_menu::timeline_mark( "static_data_done" );
#endif
        if( cli.verifyexit ) {
            exit_handler( 0 );
        }
        if( cli.check_mods ) {
            init_colors();
            const std::vector<mod_id> mods( cli.opts.begin(), cli.opts.end() );
            exit( g->check_mod_data( mods ) && !debug_has_error_been_observed() ? 0 : 1 );
        }
    } catch( const std::exception &err ) {
        debugmsg( "%s", err.what() );
        exit_handler( -999 );
    }

    // Load the colors of ImGui to match the colors set by the user.
    cataimgui::init_colors();

    // set decimal point for float input widgets
    // uses system locale, because that's what imgui uses to parse and display floats
    ImGui::GetPlatformIO().Platform_LocaleDecimalPoint =
        static_cast<unsigned char>( *localeconv()->decimal_point );

    // Override existing settings from cli  options
    if( cli.disable_ascii_art ) {
        get_options().get_option( "ENABLE_ASCII_ART" ).setValue( "false" );
        get_options().get_option( "ENABLE_ASCII_TITLE" ).setValue( "false" );
    }

    if( cli.noverify ) {
        get_options().get_option( "SKIP_VERIFICATION" ).setValue( "true" );
    }

    // Now we do the actual game.

#if defined(DEBUG_CURSES_CURSOR)
    catacurses::curs_set( 2 );
#else
    // I have no clue what this comment is on about
    // Any value works well enough for debugging at least
    catacurses::curs_set( 0 ); // Invisible cursor here, because MAPBUFFER.load() is crash-prone
#endif

#if !defined(_WIN32)
    struct sigaction sigIntHandler;
    sigIntHandler.sa_handler = exit_handler;
    sigemptyset( &sigIntHandler.sa_mask );
    sigIntHandler.sa_flags = 0;
    sigaction( SIGINT, &sigIntHandler, nullptr );
#endif

    if( !assure_essential_dirs_exist() ) {
        exit_handler( -999 );
        return 0;
    }

#if defined(LOCALIZE)
    if( get_option<std::string>( "USE_LANG" ).empty() && !SystemLocale::Language().has_value() ) {
        // The first language choice belongs to the player: the loading layer must
        // not cover it. It is rebuilt afterwards so its texts use the new language.
        loading_ui::end_startup();
        imclient->new_frame(); // we have to prime the pump, because of reasons
        imclient->end_frame();
        const std::string lang = select_language();
        get_options().get_option( "USE_LANG" ).setValue( lang );
        set_language_from_options();
        loading_ui::begin_startup();
        loading_ui::set_stage( _( "Initializing the game" ) );
    }
#endif
    replay_buffered_debugmsg_prompts();
#if defined(TILES) && defined(ENABLE_FP3D)
    if( !cli.menu_demo_worker_output.empty() ) {
        return run_fp3d_native_menu_worker( cli.menu_demo_worker_output,
                                            cli.menu_demo_canvas_width, cli.menu_demo_canvas_height );
    }
#endif

    main_menu::queued_world_to_load = std::move( cli.world );

    while( true ) {
        main_menu menu;
        if( !menu.opening_screen() ) {
            break;
        }

#if defined(TILES) && defined(ENABLE_FP3D)
        fp3d_eos::set_activity( fp3d_multiplayer::session_phase() == fp3d_multiplayer::phase::hosting ?
                                fp3d_eos::activity::multiplayer : fp3d_eos::activity::solo );
        const on_out_of_scope close_room( [] {
            fp3d_eos::set_activity( fp3d_eos::activity::online );
            if( fp3d_multiplayer::session_phase() != fp3d_multiplayer::phase::lobby ) {
                fp3d_multiplayer::stop();
            }
        } );
        fp3d_compositor::apply_world_entry_preferences();
#endif
        shared_ptr_fast<ui_adaptor> ui = g->create_or_get_main_ui_adaptor();
#if defined(TILES) && defined(ENABLE_FP3D)
        fp3d_compositor::finish_iris_world_loading();
#endif
        get_event_bus().send<event_type::game_begin>( getVersionString() );
#if defined(TILES) && defined(ENABLE_FP3D)
        const WORLD *world = world_generator->active_world;
        if( world && world->simulation_settings().mode == world_simulation_mode::modern_realtime ) {
            const bool close_application = g->run_realtime_world( world->simulation_settings().day_minutes );
            // The room and simulation own live references to passengers and vehicles.
            // Detach before freeing MAPBUFFER. Never run the classic graveyard or
            // WORLD_END policy here, even if a nested action left a death quit code.
            turn_handler::cleanup_realtime_session();
            if( close_application ) {
                break;
            }
            continue;
        }
        if( !get_option<bool>( "SURVIVAL_GUIDE_SEEN" ) ) {
            get_help().display_help( true );
        }
#endif
        while( !do_turn() ) {}
    }

#if defined(TILES) && defined(ENABLE_FP3D)
    fp3d_eos::close_directory();
#endif
    exit_handler( -999 );
    return 0;
}
