#include "worldfactory.h"
#include "fp3d_ui_language.h"
#include "world_panel_style.h"
#include "title_menu_outline.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <ctime>
#include <exception>
#include <iterator>
#include <memory>
#include <set>
#include <unordered_map>
#include <utility>

#include "cata_utility.h"
#include "catacharset.h"
#include "char_validity_check.h"
#include "color.h"
#include "cursesdef.h"
#include "debug.h"
#include "enums.h"
#include "filesystem.h"
#include "get_version.h"
#include "input.h"
#include "fp3d_menu.h"
#include "input_context.h"
#include "input_popup.h"
#include "json.h"
#include "json_loader.h"
#include "mod_manager.h"
#include "output.h"
#include "path_info.h"
#include "point.h"
#include "popup.h"
#include "realtime_game_save.h"
#include "realtime_session.h"
#include "sounds.h"
#include "string_formatter.h"
#include "string_input_popup.h"
#include "text_snippets.h"
#include "translations.h"
#include "uilist.h"
#include "ui_manager.h"
#include "zzip.h"
#include "zzip_stack.h"

// single instance of world generator
std::unique_ptr<worldfactory> world_generator;

/**
  * Max utf-8 character worldname length.
  * 0 index is inclusive.
  */
static const int max_worldname_len = 32;
static constexpr std::string_view world_mode_key = "WORLD_SIMULATION_MODE";
static constexpr std::string_view day_minutes_key = "REALTIME_DAY_MINUTES";
static constexpr std::string_view interaction_rate_key = "REALTIME_INTERACTION_RATE";
static constexpr std::string_view keep_inventory_key = "MULTIPLAYER_KEEP_INVENTORY";

save_t::save_t( const std::string &name ): name( name ) {}

std::string save_t::decoded_name() const
{
    return name;
}

std::string save_t::base_path() const
{
    return base64_encode( name );
}

save_t save_t::from_save_id( const std::string &save_id )
{
    return save_t( save_id );
}

save_t save_t::from_base_path( const std::string &base_path )
{
    return save_t( base64_decode( base_path ) );
}

static std::string get_next_valid_worldname()
{
    return SNIPPET.expand( "<world_name>" );
}

// Keep the deserialization fallback at 10 for worlds predating the rate option.
static world_simulation_settings new_world_settings()
{
    world_simulation_settings settings;
    settings.interaction_rate = 5;
    return settings;
}

WORLD::WORLD() : simulation( new_world_settings() )
{
    world_name = get_next_valid_worldname();
    WORLD_OPTIONS = get_options().get_world_defaults();

    world_saves.clear();
    active_mod_order = world_generator->get_mod_manager().get_default_mods();
}

WORLD::WORLD( const std::string &name ) : simulation( new_world_settings() )
{
    world_name = name;
    WORLD_OPTIONS = get_options().get_world_defaults();

    world_saves.clear();
    active_mod_order = world_generator->get_mod_manager().get_default_mods();
}

void WORLD::COPY_WORLD( const WORLD *world_to_copy )
{
    world_name = world_to_copy->world_name + "_copy";
    WORLD_OPTIONS = world_to_copy->WORLD_OPTIONS;
    simulation = world_to_copy->simulation;
    active_mod_order = world_to_copy->active_mod_order;
}

cata_path WORLD::folder_path() const
{
    return PATH_INFO::savedir_path() / world_name;
}

bool WORLD::save_exists( const save_t &name ) const
{
    return std::find( world_saves.begin(), world_saves.end(), name ) != world_saves.end();
}

void WORLD::add_save( const save_t &name )
{
    if( !save_exists( name ) ) {
        world_saves.push_back( name );
    }
}

void WORLD::refresh_character_saves()
{
    const bool live = simulation.mode == world_simulation_mode::modern_realtime;
    // Use exactly the suffix that game::load will open. In particular, never
    // offer an interrupted .sav.zzip.tmp compaction as a second character.
    std::string suffix = SAVE_EXTENSION;
    if( has_compression_enabled() ) {
        suffix += zzip_suffix;
    }
    world_saves.clear();
    for( const cata_path &file : get_files_from_path( suffix, folder_path(), false, true ) ) {
        const std::string name = file.get_unrelative_path().filename().u8string();
        if( name.size() <= suffix.size() ||
            !realtime::save_record_present( file.get_unrelative_path() ) ) {
            continue;
        }
        const std::string stem = name.substr( 0, name.size() - suffix.size() );
        if( stem == "#" || ( live && stem.front() != '#' ) ) {
            continue;
        }
        const save_t candidate = save_t::from_base_path( stem );
        if( !candidate.decoded_name().empty() && ( !live || candidate.base_path() == stem ) ) {
            add_save( candidate );
        }
    }
}

const world_simulation_settings &WORLD::simulation_settings() const
{
    return simulation;
}

int realtime::interaction_rate()
{
    return world_generator && world_generator->active_world &&
           world_generator->active_world->simulation_settings().mode == world_simulation_mode::modern_realtime ?
           world_generator->active_world->simulation_settings().interaction_rate :
           world_simulation_settings::default_interaction_rate;
}

bool WORLD::update_realtime_settings( const world_simulation_settings &settings )
{
    if( simulation.mode != world_simulation_mode::modern_realtime || settings.mode != simulation.mode ||
        settings.day_minutes < world_simulation_settings::min_day_minutes ||
        settings.day_minutes > world_simulation_settings::max_day_minutes ||
        settings.interaction_rate < 1 ||
        settings.interaction_rate > world_simulation_settings::max_interaction_rate ) {
        return false;
    }
    const auto previous = simulation;
    simulation = settings;
    if( !save_options() ) {
        simulation = previous;
        return false;
    }
    return true;
}

bool WORLD::configure_realtime_room( realtime::room_config &room ) const
{
    if( simulation.mode != world_simulation_mode::modern_realtime || world_name.empty() ) {
        return false;
    }
    realtime::data_manifest manifest;
    manifest.game_version = getVersionString();
    for( const mod_id &id : active_mod_order ) {
        if( !id.is_valid() ) {
            return false;
        }
        manifest.mods.emplace_back( id.str(), id->version );
    }
    room.world_save_id = world_name;
    room.day_minutes = simulation.day_minutes;
    room.data = std::move( manifest );
    return true;
}

worldfactory::worldfactory()
    : active_world( nullptr )
    , mman_ui( *mman )
{
    // prepare tab display order
    tabs.emplace_back(
    [this]( const catacurses::window & win, WORLD * w, bool b ) {
        return show_worldgen_tab_modselection( win, w, b );
    } );
    tabs.emplace_back(
    [this]( const catacurses::window & win, WORLD * w, bool b ) {
        return show_worldgen_tab_options( win, w, b );
    } );
}

worldfactory::~worldfactory() = default;

WORLD *worldfactory::add_world( std::unique_ptr<WORLD> retworld )
{
    if( !retworld->save() ) {
        return nullptr;
    }
    if( get_option<bool>( "WORLD_COMPRESSION2" ) ) {
        cata_path dictionary_folder = PATH_INFO::compression_folder_path();
        cata_path maps_dict = dictionary_folder / "maps.dict";
        cata_path mmr_dict = dictionary_folder / "mmr.dict";
        cata_path overmaps_dict = dictionary_folder / "overmaps.dict";

        if( !copy_file( maps_dict, retworld->folder_path() / "maps.dict" ) ||
            !copy_file( mmr_dict, retworld->folder_path() / "mmr.dict" ) ||
            !copy_file( overmaps_dict, retworld->folder_path() / "overmaps.dict" ) ) {
            return nullptr;
        }
    }
    return ( all_worlds[ retworld->world_name ] = std::move( retworld ) ).get();
}

WORLD *worldfactory::make_new_world( const std::vector<mod_id> &mods )
{
    std::unique_ptr<WORLD> retworld = std::make_unique<WORLD>();
    retworld->active_mod_order = mods;
    retworld->create_timestamp();
    return add_world( std::move( retworld ) );
}

WORLD *worldfactory::make_new_world( const std::string &name, const std::vector<mod_id> &mods )
{
    if( !is_lexically_valid( std::filesystem::u8path( name ) ) ) {
        return nullptr;
    }
    std::unique_ptr<WORLD> retworld = std::make_unique<WORLD>( name );
    retworld->active_mod_order = mods;
    retworld->create_timestamp();
    return add_world( std::move( retworld ) );
}

WORLD *worldfactory::make_new_world( bool show_prompt, const std::string &world_to_copy,
                                     bool realtime_only )
{
    // World to return after generating
    std::unique_ptr<WORLD> retworld = std::make_unique<WORLD>();

    if( !world_to_copy.empty() ) {
        retworld->COPY_WORLD( world_generator->get_world( world_to_copy ) );
    }

    if( realtime_only ) {
        retworld->simulation.mode = world_simulation_mode::modern_realtime;
    }
    if( show_prompt ) {
        if( world_to_copy.empty() ) {
            if( show_worldgen_basic( retworld.get(), realtime_only ) < 0 ) {
                return nullptr;
            }
        } else if( show_worldgen_advanced( retworld.get() ) < 0 ) {
            return nullptr;
        }
    }

    for( mod_id checked_mod : retworld->active_mod_order ) {
        if( !mman_ui->confirm_mod_compatibility( checked_mod, retworld->active_mod_order ) ) {
            popup( _( "Unable to create new world, some active mods are incompatible." ) );
            return nullptr;
        }
    }

    retworld->create_timestamp();

    return add_world( std::move( retworld ) );
}

static std::optional<std::string> prompt_world_name( const std::string &title,
        const std::string &cur_worldname )
{
    string_input_popup_imgui popup( 50, cur_worldname );
    popup.set_max_input_length( max_worldname_len );
    popup.set_label( title );

    input_context ctxt( "STRING_INPUT" );
    popup.set_description( string_format(
                               _( "Press [<color_c_yellow>%s</color>] to randomize the world name." ),
                               ctxt.get_desc( "PICK_RANDOM_WORLDNAME", 1U ) ) );

    popup.add_callback( callback_input{ "PICK_RANDOM_WORLDNAME" }, [&popup]() {
        popup.set_text( get_next_valid_worldname() );
        return true;
    } );
    std::string message = popup.query();
    return message;
}

int worldfactory::show_worldgen_advanced( WORLD *world )
{
    // set up window
    catacurses::window wf_win;
    ui_adaptor ui;

    const auto init_windows = [&]( ui_adaptor & ui ) {
        const int iMinScreenWidth = std::max( FULL_SCREEN_WIDTH, TERMX / 2 );
        const int iOffsetX = TERMX > FULL_SCREEN_WIDTH ? ( TERMX - iMinScreenWidth ) / 2 : 0;
        wf_win = catacurses::newwin( TERMY, iMinScreenWidth, point( iOffsetX, 0 ) );
        ui.position_from_window( wf_win );
    };
    init_windows( ui );
    ui.on_screen_resize( init_windows );

    int curtab = 0;

    ui.on_redraw( [&]( const ui_adaptor & ) {
        draw_worldgen_tabs( wf_win, static_cast<size_t>( curtab ) );
        wnoutrefresh( wf_win );
    } );

    const size_t numtabs = tabs.size();
    bool done = false;
    while( !done ) {
        while( static_cast<size_t>( curtab ) < numtabs ) {
            ui_manager::redraw();
            curtab += tabs[curtab]( wf_win, world, true );
        }
        if( curtab >= 0 ) {
            std::optional<std::string> ret = prompt_world_name( _( "Choose a new name for this world." ),
                                             world->world_name );
            if( !ret.has_value() ) {
                // return to settings tab
                curtab = 1;
            } else if( ret.value().empty() ) {
                // no name entered
                if( query_yn( _( "World name is empty.  Randomize the name?" ) ) ) {
                    world->world_name = pick_random_name();
                }
            } else {
                // done, generate world
                world->world_name = ret.value();
                done = true;
            }
        } else if( curtab < 0 ) {
            break;
        }
    }
    return curtab;
}

WORLD *worldfactory::make_new_world( special_game_type special_type )
{
    std::string worldname;
    switch( special_type ) {
        case special_game_type::TUTORIAL:
            worldname = "TUTORIAL";
            break;
        default:
            return nullptr;
    }

    // Look through all worlds and see if a world named worldname already exists. If so, then just return it instead of
    // making a new world.
    if( has_world( worldname ) ) {
        return all_worlds[worldname].get();
    }

    std::unique_ptr<WORLD> special_world = std::make_unique<WORLD>();
    special_world->world_name = worldname;

    special_world->WORLD_OPTIONS["WORLD_END"].setValue( "delete" );

    special_world->create_timestamp();

    if( !special_world->save() ) {
        return nullptr;
    }

    return ( all_worlds[worldname] = std::move( special_world ) ).get();
}

void worldfactory::set_active_world( WORLD *world )
{
    world_generator->active_world = world;
    if( world ) {
        get_options().set_world_options( &world->WORLD_OPTIONS );
    } else {
        get_options().set_world_options( nullptr );
    }
}

bool WORLD::save() const
{
    if( !assure_dir_exist( folder_path() ) ) {
        debugmsg( "Unable to create or open world[%s] directory for saving", world_name );
        DebugLog( D_ERROR, DC_ALL ) << "Unable to create or open world[" << world_name <<
                                    "] directory for saving";
        return false;
    }

    if( !save_timestamp() || !save_options() ) {
        return false;
    }

    world_generator->get_mod_manager().save_mods_list( this );
    return true;
}

bool WORLD::save_options() const
{
    const cata_path savefile = folder_path() / PATH_INFO::worldoptions();
    return write_to_file( savefile, [&]( std::ostream & fout ) {
        JsonOut jout( fout );

        jout.start_array();

        if( simulation.mode == world_simulation_mode::modern_realtime ) {
            jout.start_object();
            jout.member( "name", world_mode_key );
            jout.member( "value", "modern_realtime" );
            jout.end_object();
            jout.start_object();
            jout.member( "name", day_minutes_key );
            jout.member( "value", std::to_string( simulation.day_minutes ) );
            jout.end_object();
            jout.start_object();
            jout.member( "name", interaction_rate_key );
            jout.member( "value", std::to_string( simulation.interaction_rate ) );
            jout.end_object();
            jout.start_object();
            jout.member( "name", keep_inventory_key );
            jout.member( "value", simulation.keep_inventory_on_death ? "true" : "false" );
            jout.end_object();
        }

        for( const auto &elem : WORLD_OPTIONS ) {
            // Skip hidden option because it is set by mod and should not be saved
            if( !elem.second.getDefaultText().empty() ) {
                jout.start_object();

                jout.member( "info", elem.second.getTooltip() );
                jout.member( "default", elem.second.getDefaultText( false ) );
                jout.member( "name", elem.first );
                jout.member( "value", elem.second.getValue( true ) );

                jout.end_object();
            }
        }

        jout.end_array();
    }, _( "world data" ) );
}

void worldfactory::init()
{
    load_last_world_info();

    all_worlds.clear();

    // The validity of a world is determined by the existence of any
    // option files or the master save file.
    static const auto is_save_dir = []( const std::string & maybe_save_dir ) {
        return file_exist( maybe_save_dir + "/" + PATH_INFO::worldoptions() ) ||
               file_exist( maybe_save_dir + "/" + SAVE_MASTER );
    };

    const auto add_existing_world = [&]( const std::string & world_dir ) {
        // the directory name is the name of the world
        std::string worldname;
        size_t name_index = world_dir.find_last_of( "/\\" );
        worldname = world_dir.substr( name_index + 1 );

        // create and store the world
        all_worlds[worldname] = std::make_unique<WORLD>();
        // give the world a name
        all_worlds[worldname]->world_name = worldname;
        const auto path = all_worlds[worldname]->folder_path().get_unrelative_path();
        if( !realtime::recover_multiplayer_save( path ) ) {
            DebugLog( D_WARNING, DC_ALL ) << "Skipping world with busy or incomplete multiplayer save: "
                                          << path.u8string();
            all_worlds.erase( worldname );
            return;
        }

        bool save = false;

        // load timestamp or create for legacy world
        if( !all_worlds[worldname]->load_timestamp() ) {
            all_worlds[worldname]->create_timestamp();
            save = true;
        }

        mman->load_mods_list( all_worlds[worldname].get() );

        // load options into the world
        if( !all_worlds[worldname]->load_options() ) {
            all_worlds[worldname]->WORLD_OPTIONS = get_options().get_world_defaults();
            all_worlds[worldname]->WORLD_OPTIONS["WORLD_END"].setValue( "delete" );
            save = true;
        }

        all_worlds[worldname]->refresh_character_saves();
        if( save ) {
            all_worlds[worldname]->save();
        }
    };

    // This returns files as well, but they are going to be discarded later as
    // we look for files *within* these dirs. If it's a file, there won't be
    // any files inside it and is_save_dir will return false.
    for( const std::string &dir : get_files_from_path( "", PATH_INFO::savedir(), false ) ) {
        if( !is_save_dir( dir ) ) {
            continue;
        }
        add_existing_world( dir );
    }
}

bool worldfactory::has_world( const std::string &name ) const
{
    return all_worlds.count( name ) > 0;
}

const std::map<std::string, std::unique_ptr<WORLD>> &worldfactory::get_all_worlds() const
{
    return all_worlds;
}

std::vector<std::string> worldfactory::all_worldnames() const
{
    std::vector<std::string> result;
    result.reserve( all_worlds.size() );
    for( const auto &elem : all_worlds ) {
        result.push_back( elem.first );
    }
    return result;
}

WORLD *worldfactory::pick_world( bool show_prompt, bool empty_only )
{
    std::vector<std::string> world_names = all_worldnames();

    // Filter out special worlds (TUTORIAL | DEFENSE) from world_names.
    for( std::vector<std::string>::iterator it = world_names.begin(); it != world_names.end(); ) {
        const WORLD &world = *get_world( *it );
        if( *it == "TUTORIAL" || *it == "DEFENSE" ||
            ( empty_only && !world.world_saves.empty() ) ||
            ( !show_prompt && world.simulation_settings().mode == world_simulation_mode::modern_realtime ) ) {
            it = world_names.erase( it );
        } else {
            ++it;
        }
    }
    // If there is only one world to pick from, autoreturn it.
    if( world_names.size() == 1 ) {
        return get_world( world_names[0] );
    }
    // If there are no worlds to pick from, immediately try to make one.
    else if( world_names.empty() ) {
        return make_new_world( show_prompt );
    }
    // If we're skipping prompts, return the world with 0 save if there is one
    else if( !show_prompt ) {
        for( const std::string &name : world_names ) {
            if( get_world( name )->world_saves.empty() ) {
                return get_world( name );
            }
        }
        // if there isn't any, adhere to old logic: return the alphabetically first one
        return get_world( world_names[0] );
    }

#if defined(TILES)
    const title_menu_outline::screen_scope use_world_picker_style;
    uilist dialog;
    dialog.title = _( "Pick a world to enter game" );
    for( size_t i = 0; i < world_names.size(); ++i ) {
        dialog.entries.emplace_back( static_cast<int>( i ), true, MENU_AUTOASSIGN,
                                     string_format( "%s (%zu)", world_names[i],
                                             get_world( world_names[i] )->world_saves.size() ) );
    }
    dialog.entries.emplace_back( static_cast<int>( world_names.size() ), true, 'q',
                                 _( "<- Back to Main Menu" ), c_yellow, c_yellow );
    dialog.query();
    if( dialog.ret < 0 || static_cast<size_t>( dialog.ret ) >= world_names.size() ) {
        return nullptr;
    }
    return get_world( world_names[dialog.ret] );
#else

    const int iTooltipHeight = 3;
    int iContentHeight = 0;
    int iMinScreenWidth = 0;
    size_t num_pages = 1;

    std::set<int> mapLines;
    mapLines.insert( 3 );

    std::map<int, std::vector<std::string> > world_pages;
    std::map<int, inclusive_rectangle<point>> button_map;
    point world_list_top_left;
    int world_list_width = 0;
    int sel = 0;
    size_t selpage = 0;

    catacurses::window w_worlds_border;
    catacurses::window w_worlds_tooltip;
    catacurses::window w_worlds_header;
    catacurses::window w_worlds;

    ui_adaptor ui;

    const auto on_move = []( bool is_error ) {
        sfx::play_variant_sound( is_error ? "menu_error" : "menu_move", "default", 100 );
    };

    const auto init_windows = [&]( ui_adaptor & ui ) {
        iContentHeight = TERMY - 3 - iTooltipHeight;
        iMinScreenWidth = std::max( FULL_SCREEN_WIDTH, TERMX / 2 );
        const int iOffsetX = TERMX > FULL_SCREEN_WIDTH ? ( TERMX - iMinScreenWidth ) / 2 : 0;
        num_pages = world_names.size() / iContentHeight + 1; // at least 1 page

        world_pages.clear();
        size_t worldnum = 0;
        for( size_t i = 0; i < num_pages; ++i ) {
            for( int j = 0; j < iContentHeight && worldnum < world_names.size(); ++j ) {
                world_pages[i].push_back( world_names[ worldnum++ ] );
            }
        }

        w_worlds_border  = catacurses::newwin( TERMY, iMinScreenWidth,
                                               point( iOffsetX, 0 ) );
        w_worlds_tooltip = catacurses::newwin( iTooltipHeight, iMinScreenWidth - 2,
                                               point( 1 + iOffsetX, 1 ) );
        w_worlds_header  = catacurses::newwin( 1, iMinScreenWidth - 2,
                                               point( 1 + iOffsetX, 1 + iTooltipHeight ) );
        w_worlds         = catacurses::newwin( iContentHeight, iMinScreenWidth - 2,
                                               point( 1 + iOffsetX, iTooltipHeight + 2 ) );

        world_list_top_left = point( getbegx( w_worlds ), getbegy( w_worlds ) );
        world_list_width = iMinScreenWidth - 2;

        ui.position_from_window( w_worlds_border );
    };
    init_windows( ui );
    ui.on_screen_resize( init_windows );

    ui.on_redraw( [&]( const ui_adaptor & ) {
        button_map.clear();
        draw_border( w_worlds_border, BORDER_COLOR, _( "World selection" ) );
        wattron( w_worlds_border, BORDER_COLOR );
        mvwaddch( w_worlds_border, point( 0, 4 ), LINE_XXXO ); // |-
        mvwaddch( w_worlds_border, point( iMinScreenWidth - 1, 4 ), LINE_XOXX ); // -|

        for( const int &mapLine : mapLines ) {
            mvwaddch( w_worlds_border, point( mapLine + 1, TERMY - 1 ), LINE_XXOX ); // _|_
        }
        wattroff( w_worlds_border, BORDER_COLOR );

        wnoutrefresh( w_worlds_border );

        wattron( w_worlds_header, BORDER_COLOR );
        mvwhline( w_worlds_header, point::zero, LINE_OXOX, getmaxx( w_worlds_border ) );
        for( const int &mapLine : mapLines ) {
            mvwaddch( w_worlds_header, point( mapLine, 0 ), LINE_OXXX ); // ^|^
        }
        wattroff( w_worlds_header, BORDER_COLOR );

        wnoutrefresh( w_worlds_header );

        //Clear the lines
        mvwrectf( w_worlds, point::zero, c_black, ' ', getmaxx( w_worlds ), iContentHeight );
        for( const int &mapLine : mapLines ) {
            mvwvline( w_worlds, point( mapLine, 1 ), BORDER_COLOR, LINE_XOXO, iContentHeight - 2 );
        }
        mvwrectf( w_worlds_tooltip, point::zero, c_black, ' ', getmaxx( w_worlds ), iTooltipHeight );

        //Draw World Names
        for( size_t i = 0; i < world_pages[selpage].size(); ++i ) {
            const bool sel_this = static_cast<int>( i ) == sel;
            inclusive_rectangle<point> btn( world_list_top_left + point( 4, i ),
                                            world_list_top_left + point( world_list_width - 1, i ) );
            button_map.emplace( static_cast<int>( i ), btn );

            mvwprintz( w_worlds, point( 0, static_cast<int>( i ) ), c_white, "%d", i + 1 );
            wmove( w_worlds, point( 4, static_cast<int>( i ) ) );

            std::string world_name = ( world_pages[selpage] )[i];
            size_t saves_num = get_world( world_name )->world_saves.size();

            if( sel_this ) {
                wprintz( w_worlds, hilite( c_yellow ), "» " );
            } else {
                wprintz( w_worlds, c_yellow, "  " );
            }

            const std::string txt = string_format( "%s (%lu)", world_name, saves_num );
            const int remaining = world_list_width - ( utf8_width( txt, true ) + 6 );
            wprintz( w_worlds, sel_this ? hilite( c_white ) : c_white, txt );
            if( sel_this && remaining > 0 ) {
                wprintz( w_worlds, hilite( c_white ), std::string( remaining, ' ' ) );
            }
        }

        //Draw Tabs
        wmove( w_worlds_header, point( 7, 0 ) );

        for( size_t i = 0; i < num_pages; ++i ) {
            //skip empty pages
            if( !world_pages[i].empty() ) {
                nc_color tabcolor = ( selpage == i ) ? hilite( c_white ) : c_white;
                wprintz( w_worlds_header, c_white, "[" );
                wprintz( w_worlds_header, tabcolor, _( "Page %lu" ), i + 1 );
                wprintz( w_worlds_header, c_white, "]" );
                wputch( w_worlds_header, BORDER_COLOR, LINE_OXOX );
            }
        }

        wnoutrefresh( w_worlds_header );

        fold_and_print( w_worlds_tooltip, point::zero, 78, c_white, _( "Pick a world to enter game" ) );
        wnoutrefresh( w_worlds_tooltip );

        wnoutrefresh( w_worlds );
    } );

    input_context ctxt( "PICK_WORLD_DIALOG" );
    ctxt.register_navigate_ui_list();
    ctxt.register_action( "HELP_KEYBINDINGS" );
    ctxt.register_action( "QUIT" );
    ctxt.register_action( "NEXT_TAB" );
    ctxt.register_action( "PREV_TAB" );
    ctxt.register_action( "CONFIRM" );
    // for mouse selection
    ctxt.register_action( "SELECT" );
    ctxt.register_action( "MOUSE_MOVE" );

    while( true ) {
        ui_manager::redraw();

        std::string action = ctxt.handle_input();
        const size_t recmax = world_pages[selpage].size();
        const size_t scroll_rate = recmax > 20 ? 10 : 3;

        // handle mouse click
        if( action == "SELECT" || action == "MOUSE_MOVE" ) {
            std::optional<point> coord = ctxt.get_coordinates_text( catacurses::stdscr );
            if( !!coord ) {
                int cnt = run_for_point_in<int, point>( button_map, *coord,
                [&sel, &on_move]( const std::pair<int, inclusive_rectangle<point>> &p ) {
                    if( sel != p.first ) {
                        on_move( false );
                        sel = p.first;
                    }
                } );
                if( cnt > 0 ) {
                    if( action == "SELECT" ) {
                        action = "CONFIRM";
                    }
                    ui_manager::redraw();
                }
            }
        }

        if( action == "QUIT" ) {
            break;
        } else if( !world_pages[selpage].empty() &&
                   navigate_ui_list( action, sel, scroll_rate, recmax, true ) ) {
            on_move( recmax < 2 );
        } else if( action == "NEXT_TAB" ) {
            sel = 0;

            do {
                //skip empty pages
                selpage++;
                if( selpage >= world_pages.size() ) {
                    selpage = 0;
                }
            } while( world_pages[selpage].empty() );
        } else if( action == "PREV_TAB" ) {
            sel = 0;
            do {
                //skip empty pages
                if( selpage != 0 ) {
                    selpage--;
                } else {
                    selpage = world_pages.size() - 1;
                }
            } while( world_pages[selpage].empty() );
        } else if( action == "CONFIRM" ) {
            return get_world( world_pages[selpage][sel] );
        }
    }

    return nullptr;
#endif
}

void worldfactory::remove_world( const std::string &worldname )
{
    auto it = all_worlds.find( worldname );
    if( it != all_worlds.end() ) {
        WORLD *wptr = it->second.get();
        if( active_world == wptr ) {
            get_options().set_world_options( nullptr );
            active_world = nullptr;
        }
        all_worlds.erase( it );
    }
}

void worldfactory::load_last_world_info()
{
    cata_path lastworld_path = PATH_INFO::lastworld();
    if( !file_exist( lastworld_path ) ) {
        return;
    }

    try {
        JsonValue jsin = json_loader::from_path( lastworld_path );
        JsonObject data = jsin.get_object();
        last_world_name = data.get_string( "world_name" );
        last_character_name = data.get_string( "character_name" );
    } catch( std::exception const &e ) {
        DebugLog( D_INFO, DC_ALL ) <<  e.what();
        last_world_name = std::string{};
        last_character_name = std::string{};
    }
}

void worldfactory::save_last_world_info() const
{
    // This is only the menu's last selection. A read-only configuration
    // directory should not interrupt loading or a committed save-and-quit.
    if( !write_to_file( PATH_INFO::lastworld(), [&]( std::ostream & file ) {
        JsonOut jsout( file, true );
        jsout.start_object();
        jsout.member( "world_name", last_world_name );
        jsout.member( "character_name", last_character_name );
        jsout.end_object();
    }, nullptr ) ) {
        DebugLog( D_WARNING, DC_ALL ) << "Could not update the last world selection in "
                                     << PATH_INFO::lastworld().generic_u8string();
    }
}

std::string worldfactory::pick_random_name()
{
    // TODO: add some random worldname parameters to name generator
    return get_next_valid_worldname();
}

int worldfactory::show_worldgen_tab_options( const catacurses::window &, WORLD *world,
        bool with_tabs )
{
    get_options().set_world_options( &world->WORLD_OPTIONS );
    const std::string action = get_options().show( false, true, with_tabs );
    get_options().set_world_options( nullptr );
    if( action == "PREV_TAB" ) {
        return -1;

    } else if( action == "NEXT_TAB" ) {
        return 1;

    } else if( action == "QUIT" ) {
        return -999;
    }

    return 0;
}

std::map<int, inclusive_rectangle<point>> worldfactory::draw_mod_list( const catacurses::window &w,
                                       int &start, size_t cursor, const std::vector<mod_id> &mods,
                                       bool is_active_list, const std::string &text_if_empty,
                                       const catacurses::window &w_shift, bool recalc_start,
                                       const std::vector<mod_id> &potential_conflicts )
{
    werase( w );
    werase( w_shift );

    std::map<int, inclusive_rectangle<point>> ent_map;

    const int iMaxRows = getmaxy( w );
    size_t iModNum = mods.size();
    size_t iActive = cursor;
    bool first_line_is_category = false;

    if( mods.empty() ) {
        center_print( w, 0, c_red, text_if_empty );
    } else {
        int iCatSortNum = 0;
        std::string sLastCategoryName;
        std::map<int, std::string> mSortCategory;
        mSortCategory[0] = sLastCategoryName;

        for( size_t i = 0; i < mods.size(); ++i ) {
            std::string category_name = _( "MISSING MODS" );
            if( mods[i].is_valid() ) {
                category_name = mods[i]->obsolete ? _( "OBSOLETE MODS" ) : mods[i]->category.second.translated();
            }
            if( sLastCategoryName != category_name ) {
                sLastCategoryName = category_name;
                mSortCategory[ i + iCatSortNum++ ] = sLastCategoryName;
                iModNum++;
                if( i == 0 ) {
                    first_line_is_category = true;
                }
            }
        }

        const int wwidth = getmaxx( w ) - 1 - 3; // border (1) + ">> " (3)

        unsigned int iNum = 0;
        bool bKeepIter = false;

        for( size_t i = 0; i <= iActive; i++ ) {
            if( !mSortCategory[i].empty() ) {
                iActive++;
            }
        }

        if( recalc_start ) {
            calcStartPos( start, iActive, iMaxRows, iModNum );
        }

        for( int i = 0; i < start; i++ ) {
            if( !mSortCategory[i].empty() ) {
                iNum++;
            }
        }

        int larger = ( iMaxRows > static_cast<int>( iModNum ) ) ? static_cast<int>( iModNum ) : iMaxRows;
        for( auto iter = mods.begin(); iter != mods.end(); ) {
            if( iNum >= static_cast<size_t>( start ) && iNum < static_cast<size_t>( start ) + larger ) {
                if( !mSortCategory[iNum].empty() ) {
                    bKeepIter = true;
                    trim_and_print( w, point( 1, iNum - start ), wwidth, c_magenta, mSortCategory[iNum] );

                } else {
                    if( iNum == iActive ) {
                        //mvwprintw( w, iNum - start + iCatSortOffset, 1, "   " );
                        if( is_active_list ) {
                            mvwprintz( w, point( 1, iNum - start ), c_yellow, ">> " );
                        } else {
                            mvwprintz( w, point( 1, iNum - start ), c_blue, ">> " );
                        }
                    }

                    const mod_id &mod_entry_id = *iter;
                    std::string mod_entry_name;
                    nc_color mod_entry_color = c_white;
                    if( mod_entry_id.is_valid() ) {
                        const MOD_INFORMATION &mod = *mod_entry_id;
                        mod_entry_name = mod.name();
                        if( mod.obsolete ) {
                            mod_entry_color = c_dark_gray;
                        }
                    } else {
                        mod_entry_color = c_light_red;
                        mod_entry_name = _( "N/A" );

                    }
                    mod_entry_name += string_format( _( " [%s]" ), mod_entry_id.str() );
                    if( !mman_ui->confirm_mod_compatibility( mod_entry_id, potential_conflicts ) ) {
                        mod_entry_name += _( " --- INCOMPATIBLE!" );
                        mod_entry_color = c_pink;
                    }
                    trim_and_print( w, point( 4, iNum - start ), wwidth, mod_entry_color, mod_entry_name );
                    ent_map.emplace( static_cast<int>( std::distance( mods.begin(), iter ) ),
                                     inclusive_rectangle<point>( point( 1, iNum - start ), point( 3 + wwidth, iNum - start ) ) );

                    if( w_shift ) {
                        // get shift information for the active item
                        std::string shift_display;
                        const size_t iPos = std::distance( mods.begin(), iter );

                        if( mman_ui->can_shift_up( iPos, mods ) ) {
                            shift_display += "<color_blue>+</color> ";
                        } else {
                            shift_display += "<color_dark_gray>+</color> ";
                        }

                        if( mman_ui->can_shift_down( iPos, mods ) ) {
                            shift_display += "<color_blue>-</color>";
                        } else {
                            shift_display += "<color_dark_gray>-</color>";
                        }

                        trim_and_print( w_shift, point( 1, 2 + iNum - start ), 3, c_white, shift_display );
                    }
                }
            }

            if( bKeepIter ) {
                bKeepIter = false;
            } else {
                ++iter;
            }

            iNum++;
        }
    }

    // Ensure that the scrollbar starts at zero position
    if( first_line_is_category && iActive == 1 ) {
        draw_scrollbar( w, 0, iMaxRows, static_cast<int>( iModNum ), point::zero );
    } else {
        draw_scrollbar( w, static_cast<int>( iActive ), iMaxRows, static_cast<int>( iModNum ),
                        point::zero );
    }

    wnoutrefresh( w );
    wnoutrefresh( w_shift );

    return ent_map;
}

void worldfactory::show_active_world_mods( const std::vector<mod_id> &world_mods )
{
#if defined(TILES) && defined(ENABLE_FP3D)
    mman_ui->show_active_mods_imgui( world_mods );
    return;
#else
    ui_adaptor ui;
    catacurses::window w_border;
    catacurses::window w_mods;
    std::map<int, inclusive_rectangle<point>> ent_map;
    bool recalc_start = false;

    const auto init_windows = [&]( ui_adaptor & ui ) {
        recalc_start = true;
        const int iMinScreenWidth = std::max( FULL_SCREEN_WIDTH, TERMX / 2 );
        const int iOffsetX = TERMX > FULL_SCREEN_WIDTH ? ( TERMX - iMinScreenWidth ) / 2 : 0;

        w_border = catacurses::newwin( TERMY - 11, iMinScreenWidth, point( iOffsetX, 4 ) );
        w_mods   = catacurses::newwin( TERMY - 13, iMinScreenWidth - 1, point( iOffsetX, 5 ) );

        ui.position_from_window( w_border );
    };
    init_windows( ui );
    ui.on_screen_resize( init_windows );

    int start = 0;
    int cursor = 0;
    const size_t num_mods = world_mods.size();

    input_context ctxt( "DEFAULT" );
    ctxt.register_navigate_ui_list();
    ctxt.register_action( "QUIT" );
    ctxt.register_action( "CONFIRM" );
    ctxt.register_action( "HELP_KEYBINDINGS" );

    // for mouse selection
    ctxt.register_action( "SELECT" );
    ctxt.register_action( "MOUSE_MOVE" );
    ctxt.register_action( "SEC_SELECT" );

    ui.on_redraw( [&]( const ui_adaptor & ) {
        draw_border( w_border, BORDER_COLOR, _( "Active world mods" ) );
        wnoutrefresh( w_border );

        ent_map = draw_mod_list( w_mods, start, static_cast<size_t>( cursor ), world_mods,
                                 true, _( "--NO ACTIVE MODS--" ), catacurses::window(), recalc_start );
        wnoutrefresh( w_mods );
    } );

    while( true ) {
        ui_manager::redraw();

        const std::string action = fp3d_menu::read( ctxt, { {
            _( "Active world mods" ), w_mods, [&]( int row ) {
                run_for_point_in<int, point>( ent_map, point( 1, row ),
                [&cursor]( const std::pair<int, inclusive_rectangle<point>> &p ) {
                    cursor = p.first;
                } );
            }, {}
        } } );
        const int recmax = static_cast<int>( num_mods );
        const int scroll_rate = recmax > 20 ? 10 : 3;

        if( !world_mods.empty() && action == "MOUSE_MOVE" ) {
            std::optional<point> coord = ctxt.get_coordinates_text( w_mods );
            if( !!coord ) {
                run_for_point_in<int, point>( ent_map, *coord,
                [&cursor]( const std::pair<int, inclusive_rectangle<point>> &p ) {
                    cursor = p.first;
                } );
            }
        }

        if( navigate_ui_list( action, cursor, scroll_rate, recmax, true ) ) {
            recalc_start = true;
        } else if( action == "QUIT" || action == "CONFIRM" ||
                   action == "SELECT" || action == "SEC_SELECT" ) {
            break;
        }
    }
#endif
}

int worldfactory::show_worldgen_tab_modselection( const catacurses::window &win, WORLD *world,
        bool with_tabs )
{
#if defined(TILES) && defined(ENABLE_FP3D)
    ( void )win;
    return mman_ui->show_manager_imgui( world->active_mod_order, with_tabs );
#else
    // Use active_mod_order of the world,
    // saves us from writing 'world->active_mod_order' all the time.
    std::vector<mod_id> &active_mod_order = world->active_mod_order;
    {
        std::vector<mod_id> tmp_mod_order;
        // clear active_mod_order and re-add all the mods, his ensures
        // that changes (like changing dependencies) get updated
        tmp_mod_order.swap( active_mod_order );
        for( auto &elem : tmp_mod_order ) {
            mman_ui->try_add( elem, active_mod_order );
        }
    }

    input_context ctxt( "MODMANAGER_DIALOG" );
    ctxt.register_navigate_ui_list();
    ctxt.register_action( "LEFT", to_translation( "Switch to other list" ) );
    ctxt.register_action( "RIGHT", to_translation( "Switch to other list" ) );
    ctxt.register_action( "HELP_KEYBINDINGS" );
    ctxt.register_action( "QUIT" );
    ctxt.register_action( "NEXT_CATEGORY_TAB" );
    ctxt.register_action( "PREV_CATEGORY_TAB" );
    if( with_tabs ) {
        ctxt.register_action( "NEXT_TAB" );
        ctxt.register_action( "PREV_TAB" );
    }
    ctxt.register_action( "CONFIRM", to_translation( "Activate / deactivate mod" ) );
    ctxt.register_action( "MOVE_MOD_UP" );
    ctxt.register_action( "MOVE_MOD_DOWN" );
    ctxt.register_action( "SAVE_DEFAULT_MODS" );
    ctxt.register_action( "VIEW_MOD_DESCRIPTION" );
    ctxt.register_action( "FILTER" );
    // for mouse selection
    ctxt.register_action( "SELECT" );
    ctxt.register_action( "MOUSE_MOVE" );

    point filter_pos;
    int filter_view_len = 0;
    std::string current_filter = "init me!";
    std::unique_ptr<string_input_popup> fpopup;
    bool recalc_start = false;

    catacurses::window w_header1;
    catacurses::window w_header2;
    catacurses::window w_shift;
    catacurses::window w_list;
    catacurses::window w_active;
    catacurses::window w_description;
    std::vector<catacurses::window> header_windows;

    ui_adaptor ui;

    const auto init_windows = [&]( ui_adaptor & ui ) {
        recalc_start = true;
        const int iMinScreenWidth = std::max( FULL_SCREEN_WIDTH, TERMX / 2 );
        const int iOffsetX = TERMX > FULL_SCREEN_WIDTH ? ( TERMX - iMinScreenWidth ) / 2 : 0;

        w_header1     = catacurses::newwin( 1, iMinScreenWidth / 2 - 5,
                                            point( 1 + iOffsetX, 3 ) );
        w_header2     = catacurses::newwin( 1, iMinScreenWidth / 2 - 4,
                                            point( iMinScreenWidth / 2 + 3 + iOffsetX, 3 ) );
        w_shift       = catacurses::newwin( TERMY - 14, 5,
                                            point( iMinScreenWidth / 2 - 3 + iOffsetX, 3 ) );
        w_list        = catacurses::newwin( TERMY - 16, iMinScreenWidth / 2 - 4,
                                            point( iOffsetX, 5 ) );
        w_active      = catacurses::newwin( TERMY - 16, iMinScreenWidth / 2 - 4,
                                            point( iMinScreenWidth / 2 + 2 + iOffsetX, 5 ) );
        w_description = catacurses::newwin( 5, iMinScreenWidth - 4,
                                            point( 1 + iOffsetX, TERMY - 6 ) );

        header_windows.clear();
        header_windows.push_back( w_header1 );
        header_windows.push_back( w_header2 );

        // Specify where the popup's string would be printed
        filter_pos = point( 2, TERMY - 11 );
        filter_view_len = iMinScreenWidth / 2 - 11;
        if( fpopup ) {
            point inner_pos = filter_pos + point( 2, 0 );
            fpopup->window( win, inner_pos, inner_pos.x + filter_view_len );
        }

        ui.position_from_window( win );
    };
    init_windows( ui );
    ui.on_screen_resize( init_windows );

    std::vector<std::string> headers;
    headers.emplace_back( _( "Mod List" ) );
    headers.emplace_back( _( "Mod Load Order" ) );

    size_t active_header = 0;
    std::array<int, 2> startsel = {0, 0};
    std::array<size_t, 2> cursel = {0, 0};
    size_t iCurrentTab = 0;
    size_t sel_top_tab = 0;
    std::vector<mod_id> current_tab_mods;
    std::map<int, inclusive_rectangle<point>> inact_mod_map;
    std::map<int, inclusive_rectangle<point>> act_mod_map;
    std::map<int, inclusive_rectangle<point>> mod_tab_map;
    std::map<size_t, inclusive_rectangle<point>> top_tab_map;

    struct mod_tab {
        std::string id;
        std::vector<mod_id> mods;
        std::vector<mod_id> mods_unfiltered;

        explicit mod_tab( std::string id, std::vector<mod_id> mods, std::vector<mod_id> mods_unfiltered ) :
            id( std::move( id ) ), mods( std::move( mods ) ), mods_unfiltered( std::move( mods_unfiltered ) ) {}
    };
    std::vector<mod_tab> all_tabs;

    for( const std::pair<std::string, translation> &tab : get_mod_list_tabs() ) {
        all_tabs.emplace_back( tab.first, std::vector<mod_id> {}, std::vector<mod_id> {} );
    }

    const std::map<std::string, std::string> &cat_tab_map = get_mod_list_cat_tab();
    for( const mod_id &mod : mman->get_usable_mods() ) {
        int cat_idx = mod->category.first;
        const std::string &cat_id = get_mod_list_categories()[cat_idx].first;

        std::string dest_tab = "tab_default";
        const auto iter = cat_tab_map.find( cat_id );
        if( iter != cat_tab_map.end() ) {
            dest_tab = iter->second;
        }

        for( mod_tab &tab : all_tabs ) {
            if( tab.id == dest_tab ) {
                tab.mods_unfiltered.push_back( mod );
                break;
            }
        }
    }

    // Helper function for determining the currently selected mod
    const auto get_selected_mod = [&]() -> const MOD_INFORMATION* {
        const std::vector<mod_id> &current_tab_mods = all_tabs[iCurrentTab].mods;
        if( current_tab_mods.empty() )
        {
            return nullptr;
        } else if( active_header == 0 )
        {
            if( !current_tab_mods.empty() ) {
                return &current_tab_mods[cursel[0]].obj();
            }
            return nullptr;
        } else if( !active_mod_order.empty() )
        {
            return &active_mod_order[cursel[1]].obj();
        }
        return nullptr;
    };

    // Helper function for applying filter to mod tabs
    const auto apply_filter = [&]( const std::string & filter_str ) {
        if( filter_str == current_filter ) {
            return;
        }
        const MOD_INFORMATION *selected_mod = nullptr;
        if( active_header == 0 ) {
            selected_mod = get_selected_mod();
        }
        for( mod_tab &tab : all_tabs ) {
            if( filter_str.empty() ) {
                tab.mods = tab.mods_unfiltered;
            } else {
                tab.mods.clear();
                for( const mod_id &mod : tab.mods_unfiltered ) {
                    std::string name = ( *mod ).name();
                    if( lcmatch( name, filter_str ) ) {
                        tab.mods.push_back( mod );
                    }
                }
            }
        }
        startsel[0] = 0;
        cursel[0] = 0;
        // Try to restore cursor position
        const std::vector<mod_id> &curr_tab = all_tabs[iCurrentTab].mods;
        for( size_t i = 0; i < curr_tab.size(); i++ ) {
            if( &*curr_tab[i] == selected_mod ) {
                cursel[0] = i;
                break;
            }
        }
        current_filter = filter_str;
    };
    apply_filter( "" );

    ui.on_redraw( [&]( const ui_adaptor & ) {
        mod_tab_map.clear();
        if( with_tabs ) {
            top_tab_map = draw_worldgen_tabs( win, sel_top_tab );
        } else {
            werase( win );
            draw_border_below_tabs( win );
            wattron( win, c_light_gray );
            mvwaddch( win, point( 0, 2 ), LINE_OXXO ); // .-
            mvwhline( win, point( 1, 2 ), LINE_OXOX, getmaxx( win ) - 2 ); // -
            mvwaddch( win, point( getmaxx( win ) - 1, 2 ), LINE_OOXX ); // -.
            wattroff( win, c_light_gray );
        }
        draw_modselection_borders( win, ctxt );

        // Redraw headers
        for( size_t i = 0; i < headers.size(); ++i ) {
            werase( header_windows[i] );
            const int header_x = ( getmaxx( header_windows[i] ) - utf8_width( headers[i] ) ) / 2;
            mvwprintz( header_windows[i], point( header_x, 0 ), c_cyan, headers[i] );

            if( active_header == i ) {
                mvwputch( header_windows[i], point( header_x - 3, 0 ), c_red, '<' );
                mvwputch( header_windows[i], point( header_x + utf8_width( headers[i] ) + 2, 0 ),
                          c_red, '>' );
            }
            wnoutrefresh( header_windows[i] );
        }

        // Redraw description
        werase( w_description );

        if( const MOD_INFORMATION *selmod = get_selected_mod() ) {
            // NOLINTNEXTLINE(cata-use-named-point-constants)
            int num_lines = fold_and_print( w_description, point( 1, 0 ),
                                            getmaxx( w_description ) - 1,
                                            c_white, mman_ui->get_information( selmod ) );
            int window_height = catacurses::getmaxy( w_description );
            int window_width = catacurses::getmaxx( w_description );
            if( num_lines > window_height ) {
                // The description didn't fit in the window, so provide a
                // hint for how to see the whole thing
                std::string message = string_format( _( "…%s = View full description " ),
                                                     ctxt.get_desc( "VIEW_MOD_DESCRIPTION" ) );
                nc_color color = c_green;
                print_colored_text( w_description, point( window_width - utf8_width( message ), window_height - 1 ),
                                    color, color, message );
            }
        }

        // Draw tab names
        int xpos = 0;
        wmove( win, point( 2, 4 ) );
        for( size_t i = 0; i < get_mod_list_tabs().size(); i++ ) {
            wprintz( win, c_white, "[" );
            wprintz( win, ( iCurrentTab == i ) ? hilite( c_light_green ) : c_light_green,
                     "%s", get_mod_list_tabs()[i].second );
            wprintz( win, c_white, "]" );
            wputch( win, BORDER_COLOR, LINE_OXOX );
            point tabpos( point( 2 + ++xpos, 4 ) );
            int tabwidth = utf8_width( get_mod_list_tabs()[i].second.translated(), true );
            mod_tab_map.emplace( static_cast<int>( i ),
                                 inclusive_rectangle<point>( tabpos, tabpos + point( tabwidth, 0 ) ) );
            xpos += tabwidth + 2;
        }

        // Draw filter
        if( fpopup ) {
            mvwprintz( win, filter_pos, c_cyan, "< " );
            mvwprintz( win, filter_pos + point( filter_view_len + 2, 0 ), c_cyan, " >" );
            // This call makes popup draw its string at position specified on popup initialization
            fpopup->query_string( /*loop=*/false, /*draw_only=*/true );
        } else {
            mvwprintz( win, filter_pos, c_light_gray, "< " );
            const char *help = current_filter.empty() ? _( "[%s] Filter" ) : _( "[%s] Filter: " );
            wprintz( win, c_light_gray, help, ctxt.get_desc( "FILTER" ) );
            wprintz( win, c_white, current_filter );
            wprintz( win, c_light_gray, " >" );
        }

        wnoutrefresh( w_description );
        wnoutrefresh( win );

        // Draw selected tab
        const mod_tab &current_tab = all_tabs[iCurrentTab];
        const char *msg = current_tab.mods_unfiltered.empty() ?
                          _( "--NO AVAILABLE MODS--" ) : _( "--NO RESULTS FOUND--" );
        inact_mod_map = draw_mod_list( w_list, startsel[0], cursel[0], current_tab.mods,
                                       active_header == 0, msg, catacurses::window(), recalc_start, active_mod_order );

        // Draw active mods
        act_mod_map = draw_mod_list( w_active, startsel[1], cursel[1], active_mod_order,
                                     active_header == 1, _( "--NO ACTIVE MODS--" ), w_shift, recalc_start );
    } );

    const auto set_filter = [&]() {
        fpopup = std::make_unique<string_input_popup>();
        fpopup->max_length( 256 );
        // current_filter is modified by apply_filter(), we have to copy the value
        // NOLINTNEXTLINE(performance-unnecessary-copy-initialization)
        const std::string old_filter = current_filter;
        fpopup->text( current_filter );

        // On next redraw, call resize callback which will configure how popup is rendered
        ui.mark_resize();

        for( ;; ) {
            ui_manager::redraw();
            fpopup->query_string( /*loop=*/false );

            if( fpopup->canceled() ) {
                apply_filter( old_filter );
                break;
            } else if( fpopup->confirmed() ) {
                break;
            } else {
                apply_filter( fpopup->text() );
            }
        }

        fpopup.reset();
    };

    int tab_output = 0;
    while( tab_output == 0 ) {
        ui_manager::redraw();

        recalc_start = false;

        std::string action = ctxt.handle_input();
        size_t recmax = active_header == 0 ? static_cast<int>( all_tabs[iCurrentTab].mods.size() ) :
                        static_cast<int>( active_mod_order.size() );
        size_t scroll_rate = recmax > 20 ? 10 : 3;

        // Mouse selection
        if( action == "MOUSE_MOVE" || action == "SELECT" ) {
            bool found_opt = false;
            sel_top_tab = 0;
            std::optional<point> coord = ctxt.get_coordinates_text( win );
            if( !!coord ) {
                // Mod tabs
                bool new_val = false;
                found_opt = run_for_point_in<int, point>( mod_tab_map, *coord,
                [&iCurrentTab, &new_val]( const std::pair<int, inclusive_rectangle<point>> &p ) {
                    if( static_cast<int>( iCurrentTab ) != p.first ) {
                        new_val = true;
                        iCurrentTab = clamp<int>( p.first, 0, get_mod_list_tabs().size() - 1 );
                    }
                } ) > 0;
                if( new_val ) {
                    active_header = 0;
                    startsel[0] = 0;
                    cursel[0] = 0;
                    recalc_start = true;
                }
            }
            if( !found_opt && !!coord && with_tabs ) {
                // Top tabs
                found_opt = run_for_point_in<size_t, point>( top_tab_map, *coord,
                [&sel_top_tab]( const std::pair<size_t, inclusive_rectangle<point>> &p ) {
                    sel_top_tab = p.first;
                } ) > 0;
                if( found_opt ) {
                    if( action == "SELECT" ) {
                        tab_output = sel_top_tab;
                    }
                }
            }
            if( !found_opt ) {
                // Inactive mod list
                coord = ctxt.get_coordinates_text( w_list );
                if( !!coord ) {
                    found_opt = run_for_point_in<int, point>( inact_mod_map, *coord,
                    [&cursel]( const std::pair<int, inclusive_rectangle<point>> &p ) {
                        cursel[0] = p.first;
                    } );
                }
                if( found_opt ) {
                    active_header = 0;
                    if( action == "SELECT" ) {
                        action = "CONFIRM";
                    }
                }
            }
            if( !found_opt ) {
                // Active mod list
                coord = ctxt.get_coordinates_text( w_active );
                if( !!coord ) {
                    found_opt = run_for_point_in<int, point>( act_mod_map, *coord,
                    [&cursel]( const std::pair<int, inclusive_rectangle<point>> &p ) {
                        cursel[1] = p.first;
                    } );
                }
                if( found_opt ) {
                    active_header = 1;
                    if( action == "SELECT" ) {
                        action = "CONFIRM";
                    }
                }
            }
        }

        if( navigate_ui_list( action, cursel[active_header], scroll_rate, recmax, true ) ) {
            recalc_start = true;
        } else if( action == "LEFT" || action == "RIGHT" ) {
            active_header = inc_clamp_wrap( active_header, action == "RIGHT", headers.size() );
            recalc_start = true;
        } else if( action == "CONFIRM" ) {
            const std::vector<mod_id> &current_tab_mods = all_tabs[iCurrentTab].mods;
            if( active_header == 0 && !current_tab_mods.empty() ) {
                // try-add
                mman_ui->try_add( current_tab_mods[cursel[0]], active_mod_order );
            } else if( active_header == 1 && !active_mod_order.empty() ) {
                // try-rem
                mman_ui->try_rem( cursel[1], active_mod_order );
                if( active_mod_order.empty() ) {
                    // switch back to other list, we can't change
                    // anything in the empty active mods list.
                    active_header = 0;
                }
            }
        } else if( action == "MOVE_MOD_DOWN" ) {
            if( active_header == 1 && active_mod_order.size() > 1 ) {
                mman_ui->try_shift( '+', cursel[1], active_mod_order );
            }
            recalc_start = true;
        } else if( action == "MOVE_MOD_UP" ) {
            if( active_header == 1 && active_mod_order.size() > 1 ) {
                mman_ui->try_shift( '-', cursel[1], active_mod_order );
            }
            recalc_start = true;
        } else if( action == "NEXT_CATEGORY_TAB" ) {
            if( active_header == 0 ) {
                if( ++iCurrentTab >= get_mod_list_tabs().size() ) {
                    iCurrentTab = 0;
                }

                startsel[0] = 0;
                cursel[0] = 0;
                recalc_start = true;
            }

        } else if( action == "PREV_CATEGORY_TAB" ) {
            if( active_header == 0 ) {
                if( --iCurrentTab > get_mod_list_tabs().size() ) {
                    iCurrentTab = get_mod_list_tabs().size() - 1;
                }

                startsel[0] = 0;
                cursel[0] = 0;
                recalc_start = true;
            }
        } else if( action == "NEXT_TAB" ) {
            tab_output = 1;
        } else if( action == "PREV_TAB" ) {
            tab_output = -1;
        } else if( action == "SAVE_DEFAULT_MODS" ) {
            if( mman->set_default_mods( active_mod_order ) ) {
                popup( _( "Saved list of active mods as default" ) );
                draw_modselection_borders( win, ctxt );
            }
        } else if( action == "VIEW_MOD_DESCRIPTION" ) {
            if( const MOD_INFORMATION *selmod = get_selected_mod() ) {
                popup( "%s", mman_ui->get_information( selmod ) );
            }
        } else if( action == "QUIT" ) {
            tab_output = -999;
        } else if( action == "FILTER" ) {
            set_filter();
            recalc_start = true;
        }
        // RESOLVE INPUTS
        if( active_mod_order.empty() ) {
            cursel[1] = 0;
        }

        if( active_header == 1 ) {
            if( active_mod_order.empty() ) {
                cursel[1] = 0;
            } else {
                // If it goes below 0, it'll loop back to max (or at least, greater than AMO size*10.
                if( cursel[1] > active_mod_order.size() * 10 ) {
                    cursel[1] = 0;
                }
                // If it goes above AMO.size(), cap to size.
                else if( cursel[1] >= active_mod_order.size() ) {
                    cursel[1] = active_mod_order.size() - 1;
                }
            }
        }
        // end RESOLVE INPUTS
    }
    return tab_output;
#endif
}

namespace
{

enum wg_button_id {
    wg_btn_mods = 0,
    wg_btn_advanced,
    wg_btn_reset,
    wg_btn_randomize,
    wg_btn_finish,
    wg_btn_back,
    wg_btn_count
};

/** Selectable element of the create world panel. */
enum class wg_focus_kind {
    name,
    random_name,
    slider,
    world_option,
    simulation_mode,
    day_minutes,
    interaction_rate,
    keep_inventory,
    button
};

struct wg_focus_entry {
    wg_focus_kind kind = wg_focus_kind::name;
    // Slider index, world option index, or id of the bottom button.
    int index = 0;
    inclusive_rectangle<point> rect;
};

/** One settings row: heading and description on the left, current preset on the right. */
struct wg_row {
    std::string label;
    std::string value;
    std::vector<std::string> desc;
    int top = 0;
    int height = 1;
    wg_focus_kind kind = wg_focus_kind::slider;
    int index = 0;
};

struct wg_row_hit {
    wg_focus_kind kind = wg_focus_kind::slider;
    int index = 0;
    inclusive_rectangle<point> left_arrow;
    inclusive_rectangle<point> center;
    inclusive_rectangle<point> right_arrow;
};

struct wg_button {
    int id = 0;
    std::string text;
    point text_pos = point::zero;
    inclusive_rectangle<point> rect;
};

/** Geometry and texts of the panel, shared by drawing and mouse hit testing. */
struct wg_layout {
    int win_w = 80;
    int win_h = 24;
    int inner_x1 = 78;
    int content_x0 = 2;
    int content_x1 = 76;
    int name_y = 1;
    int separator_y = 2;
    int content_top = 3;
    int content_bottom = 3;
    int viewport_h = 1;
    int divider_x = 1;
    int left_w = 1;
    int right_x = 2;
    int right_w = 1;
    int field_x = 1;
    int field_w = 1;
    int random_btn_x = 1;
    int bottom_separator_y = 1;
    int btn_row0 = 1;
    int btn_row1 = 2;
    int top_row = 0;
    int content_size = 0;
    int scroll_pos = 0;
    std::string random_text;
    std::vector<wg_row> rows;
};

} // namespace

int worldfactory::show_worldgen_basic( WORLD *world, bool realtime_only )
{
    catacurses::window w_confirmation;

    ui_adaptor ui;

    input_context ctxt( "WORLDGEN_CONFIRM_DIALOG" );
    // dialog actions
    ctxt.register_action( "WORLDGEN_CONFIRM.QUIT" );
    ctxt.register_action( "PICK_RANDOM_WORLDNAME" );
    ctxt.register_action( "CONFIRM" );
    ctxt.register_action( "HELP_KEYBINDINGS" );
    ctxt.register_action( "PICK_MODS" );
    ctxt.register_action( "ADVANCED_SETTINGS" );
    ctxt.register_action( "FINALIZE" );
    ctxt.register_action( "RANDOMIZE" );
    ctxt.register_action( "RESET" );
    // list navigation, the mouse wheel only scrolls the center area
    ctxt.register_action( "UP" );
    ctxt.register_action( "DOWN" );
    ctxt.register_action( "PAGE_UP" );
    ctxt.register_action( "PAGE_DOWN" );
    ctxt.register_action( "HOME" );
    ctxt.register_action( "END" );
    ctxt.register_action( "SCROLL_UP" );
    ctxt.register_action( "SCROLL_DOWN" );
    ctxt.register_leftright();
    // mouse selection
    ctxt.register_action( "SELECT" );
    ctxt.register_action( "MOUSE_MOVE" );

    const auto init_windows = [&]( ui_adaptor & ui ) {
        const int iMinScreenWidth = std::min( TERMX, std::clamp( TERMX * 4 / 5, FULL_SCREEN_WIDTH, 132 ) );
        const int iOffsetX = TERMX > FULL_SCREEN_WIDTH ? ( TERMX - iMinScreenWidth ) / 2 : 0;

        const int dialog_height = std::min( TERMY, std::clamp( TERMY * 9 / 10, 22, 42 ) );
        const int dialog_y = ( TERMY - dialog_height ) / 2;
        w_confirmation = catacurses::newwin( dialog_height, iMinScreenWidth, point( iOffsetX, dialog_y ) );
        ui.position_from_window( w_confirmation );
    };
    init_windows( ui );
    ui.on_screen_resize( init_windows );

    bool noname = false;
    bool custom_opts = false;
    bool advanced_view = false;
    // Follow the focused row when it would scroll out of the center area.  The mouse wheel turns
    // this off so that scrolling never drags the focus back.
    bool follow_focus = true;

    std::string worldname = world->world_name;

    std::vector<option_slider_id> wg_sliders; // option sliders
    std::vector<int> wg_slevels; // current slider levels
    for( const option_slider &osl : option_slider::get_all() ) {
        if( osl.context() == "WORLDGEN" ) {
            wg_sliders.emplace_back( osl.id );
            wg_slevels.emplace_back( osl.default_level() );
        }
    }
    const std::vector<int> wg_slvl_default = wg_slevels; // save default slider levels

    // World options reachable from the advanced view of this panel.
    std::vector<std::string> adv_options;
    for( const char *option_id : {
             "WORLD_END", "WANDER_SPAWNS", "BLACK_ROAD", "CHARACTER_POINT_POOLS", "META_PROGRESS"
         } ) {
        if( world->WORLD_OPTIONS.count( option_id ) > 0 ) {
            adv_options.emplace_back( option_id );
        }
    }

    wg_focus_kind sel_kind = wg_focus_kind::name;
    int sel_index = 0;
    int top_row = 0;
    int page_step = 1;

    std::vector<wg_focus_entry> focus_entries;
    std::vector<wg_row_hit> row_hits;
    std::vector<wg_button> button_hits;

    // Text of one bottom button, including its key binding like the previous panel did.
    const auto button_text = [&]( const char *action, const std::string &label, bool focused ) {
        const nc_color key = focused ? c_yellow : c_light_gray;
        return string_format( " %s %s ", label,
                              colorize( "[" + ctxt.get_desc( action, 1U ) + "]", key ) );
    };

    const auto button_action = []( int id ) -> const char * {
        switch( id ) {
            case wg_btn_mods:
                return "PICK_MODS";
            case wg_btn_advanced:
                return "ADVANCED_SETTINGS";
            case wg_btn_reset:
                return "RESET";
            case wg_btn_randomize:
                return "RANDOMIZE";
            case wg_btn_finish:
                return "FINALIZE";
            default:
                return "WORLDGEN_CONFIRM.QUIT";
        }
    };

    const auto bottom_button_labels = [&]() {
        std::vector<std::pair<int, std::string>> ret;
        ret.emplace_back( wg_btn_mods, _( "Mods" ) );
        ret.emplace_back( wg_btn_advanced,
                          advanced_view ? _( "Basic settings" ) : _( "Advanced settings" ) );
        ret.emplace_back( wg_btn_reset, _( "Reset" ) );
        ret.emplace_back( wg_btn_randomize, _( "Randomize" ) );
        ret.emplace_back( wg_btn_back, _( "Back" ) );
        ret.emplace_back( wg_btn_finish, _( "Finish" ) );
        return ret;
    };

    // Layout is computed from the current window and font metrics, and reused by the drawing code
    // and by the mouse hit testing, so clicks always match what was painted.
    const auto build_layout = [&]() -> wg_layout {
        wg_layout L;
        L.win_h = getmaxy( w_confirmation );
        L.win_w = getmaxx( w_confirmation );
        L.inner_x1 = L.win_w - 2;

        L.content_x0 = 2;
        L.name_y = 1;
        L.separator_y = 2;
        L.content_top = 3;

        L.btn_row1 = L.win_h - 3;
        L.btn_row0 = L.btn_row1 - 1;
        L.bottom_separator_y = L.btn_row0 - 1;
        L.content_bottom = L.bottom_separator_y - 1;
        L.viewport_h = std::max( 1, L.content_bottom - L.content_top + 1 );

        // Two columns sharing one divider: descriptions on the left, presets on the right.
        L.content_x1 = std::max( L.content_x0 + 20, L.inner_x1 - 1 );
        const int usable = L.content_x1 - L.content_x0 + 1;
        L.left_w = std::min( std::max( 8, usable * 43 / 100 ), std::max( 8, usable - 18 ) );
        L.divider_x = L.content_x0 + L.left_w;
        L.right_x = L.divider_x + 2;
        L.right_w = std::max( 6, L.content_x1 - L.right_x + 1 );
        const int left_text_w = std::max( 4, L.left_w - 1 );

        // World name row: label, editable name box, random name button.
        L.random_text = button_text( "PICK_RANDOM_WORLDNAME", _( "Random name" ),
                                     sel_kind == wg_focus_kind::random_name );
        const int random_w = utf8_width( L.random_text, true );
        L.field_x = L.content_x0 + utf8_width( _( "World name:" ) ) + 2;
        L.random_btn_x = std::max( L.field_x + 12, L.content_x1 - random_w + 1 );
        // The name box stays moderate; the random name button keeps the right edge.
        const int name_box_max = std::max( 12, usable * 2 / 5 );
        L.field_w = std::min( std::max( 6, L.random_btn_x - L.field_x - 2 ), name_box_max );

        // Settings rows of the active view.
        L.rows.clear();
        const auto add_simulation_rows = [&] {
            const bool modern = world->simulation.mode == world_simulation_mode::modern_realtime;
            wg_row mode_row;
            mode_row.label = fp3d_ui::text( "Modern realtime mode", "现代实时模式" );
            mode_row.value = modern ? _( "On" ) : _( "Off" );
            mode_row.desc = foldstring( realtime_only ?
                                        fp3d_ui::text( "Multiplayer requires Modern Real-Time mode.",
                                                "多人房间仅支持现代实时模式。" ) :
                                        fp3d_ui::text( "Experimental. Playing requires the modern simulation.",
                                                "实验功能，使用现代实时模拟。" ), left_text_w );
            mode_row.height = static_cast<int>( mode_row.desc.size() ) + 2;
            mode_row.kind = wg_focus_kind::simulation_mode;
            L.rows.emplace_back( std::move( mode_row ) );
            if( modern ) {
                wg_row day_row;
                day_row.label = fp3d_ui::text( "Real minutes per game day", "游戏一天对应的现实分钟数" );
                day_row.value = std::to_string( world->simulation.day_minutes );
                day_row.height = 2;
                day_row.kind = wg_focus_kind::day_minutes;
                L.rows.emplace_back( std::move( day_row ) );
                wg_row rate_row;
                rate_row.label = fp3d_ui::text( "Interaction speed", "互动时间缩减倍率" );
                rate_row.value = std::to_string( world->simulation.interaction_rate ) + "×";
                rate_row.desc = foldstring( fp3d_ui::text(
                    "Solo and multiplayer jobs use a fixed 50-minute day, then divide the result by this speed. "
                    "Jobs originally under 2 seconds are instant, others take at least 2 real seconds. "
                    "Illness, poisoning, medicine, withdrawal, pain relief, healing and prolonged effects use only the multiplier. "
                    "Combat and sleep are unchanged.",
                    "单机和联机的工作都按固定 50 分钟一天换算，再除以此倍率。原耗时不足 2 秒的互动即时完成，其余至少用现实 2 秒。"
                    "疾病、中毒、药效、戒断、缓痛、伤口愈合、血液恢复及长时状态只应用倍率。战斗和睡眠不受影响。" ), left_text_w );
                rate_row.height = static_cast<int>( rate_row.desc.size() ) + 2;
                rate_row.kind = wg_focus_kind::interaction_rate;
                L.rows.emplace_back( std::move( rate_row ) );
                wg_row keep_row;
                keep_row.label = fp3d_ui::text( "Keep inventory on death", "死亡不掉落" );
                keep_row.value = world->simulation.keep_inventory_on_death ? _( "On" ) : _( "Off" );
                keep_row.desc = foldstring( fp3d_ui::text(
                    "In solo or multiplayer, keep carried items and equipment on respawn. "
                    "When off, they stay with the corpse.",
                    "单人和联机均生效。开启后复活保留随身物品和装备，关闭时物品留在遗体中。" ), left_text_w );
                keep_row.height = static_cast<int>( keep_row.desc.size() ) + 2;
                keep_row.kind = wg_focus_kind::keep_inventory;
                L.rows.emplace_back( std::move( keep_row ) );
            }
        };
        if( advanced_view ) {
            add_simulation_rows();
            for( size_t i = 0; i < adv_options.size(); ++i ) {
                const options_manager::cOpt &opt = world->WORLD_OPTIONS.at( adv_options[i] );
                wg_row row;
                row.kind = wg_focus_kind::world_option;
                row.index = static_cast<int>( i );
                row.label = opt.getMenuText();
                row.value = opt.getValueName();
                row.height = 2; // heading plus one gap line
                L.rows.emplace_back( row );
            }
        } else {
            for( size_t i = 0; i < wg_sliders.size(); ++i ) {
                wg_row row;
                row.index = static_cast<int>( i );
                row.label = wg_sliders[i]->name().translated();
                if( custom_opts ) {
                    row.value = _( "Custom" );
                    row.desc = foldstring(
                                   _( "Advanced options were changed; the preset levels no longer match." ),
                                   left_text_w );
                } else {
                    row.value = wg_sliders[i]->level_name( wg_slevels[i] ).translated();
                    row.desc = foldstring( wg_sliders[i]->level_desc( wg_slevels[i] ).translated(),
                                           left_text_w );
                }
                row.height = 1 + static_cast<int>( row.desc.size() ) + 1;
                L.rows.emplace_back( row );
            }
            add_simulation_rows();
        }

        const int row_count = static_cast<int>( L.rows.size() );
        L.content_size = 0;
        for( const wg_row &row : L.rows ) {
            L.content_size += row.height;
        }

        // Keep the focused row inside the visible area.
        int focus_row = -1;
        for( int i = 0; i < row_count; ++i ) {
            if( L.rows[i].kind == sel_kind && L.rows[i].index == sel_index ) {
                focus_row = i;
                break;
            }
        }
        if( follow_focus && focus_row >= 0 && focus_row < row_count ) {
            if( top_row > focus_row ) {
                top_row = focus_row;
            }
            int used = 0;
            for( int i = top_row; i <= focus_row; ++i ) {
                used += L.rows[i].height;
            }
            while( used > L.viewport_h && top_row < focus_row ) {
                used -= L.rows[top_row].height;
                ++top_row;
            }
        }
        top_row = std::max( 0, std::min( top_row, std::max( 0, row_count - 1 ) ) );
        if( L.content_size <= L.viewport_h ) {
            top_row = 0;
        } else {
            // Never leave a gap at the bottom of the viewport.
            while( top_row > 0 ) {
                int remaining = 0;
                for( int i = top_row - 1; i < row_count; ++i ) {
                    remaining += L.rows[i].height;
                }
                if( remaining <= L.viewport_h ) {
                    --top_row;
                } else {
                    break;
                }
            }
        }
        L.top_row = top_row;
        L.scroll_pos = 0;
        for( int i = 0; i < top_row; ++i ) {
            L.scroll_pos += L.rows[i].height;
        }
        int y = L.content_top;
        for( int i = top_row; i < row_count; ++i ) {
            L.rows[i].top = y;
            y += L.rows[i].height;
        }

        // Selectable elements, in keyboard order: name, random name, rows, bottom buttons.
        focus_entries.clear();
        row_hits.clear();
        focus_entries.push_back( wg_focus_entry{ wg_focus_kind::name, 0,
                                inclusive_rectangle<point>( point( L.field_x - 1, L.name_y ),
                                        point( L.field_x + L.field_w, L.name_y ) ) } );
        focus_entries.push_back( wg_focus_entry{ wg_focus_kind::random_name, 0,
                                inclusive_rectangle<point>( point( L.random_btn_x, L.name_y ),
                                        point( L.random_btn_x + random_w - 1, L.name_y ) ) } );

        for( int i = 0; i < row_count; ++i ) {
            const wg_row &row = L.rows[i];
            if( realtime_only && row.kind == wg_focus_kind::simulation_mode ) {
                continue; // Informational in a multiplayer room.
            }
            if( i < top_row || row.top > L.content_bottom ) {
                // Off screen rows keep their place in the keyboard order but cannot be clicked.
                focus_entries.push_back( wg_focus_entry{ row.kind, row.index,
                                        inclusive_rectangle<point>( point( -1, -1 ), point( -1, -1 ) ) } );
                continue;
            }
            const int first_y = row.top;
            const int last_y = std::min( row.top + std::max( 0, row.height - 2 ), L.content_bottom );
            focus_entries.push_back( wg_focus_entry{ row.kind, row.index,
                                    inclusive_rectangle<point>( point( L.content_x0, first_y ),
                                            point( L.content_x1, last_y ) ) } );
            wg_row_hit hit;
            hit.kind = row.kind;
            hit.index = row.index;
            const int arrow_y = first_y;
            const int right_arrow_x = L.right_x + L.right_w - 1;
            hit.left_arrow = inclusive_rectangle<point>( point( L.right_x, arrow_y ),
                             point( L.right_x + 2, arrow_y ) );
            hit.center = inclusive_rectangle<point>( point( L.right_x + 3, arrow_y ),
                         point( right_arrow_x - 3, arrow_y ) );
            hit.right_arrow = inclusive_rectangle<point>( point( right_arrow_x - 2, arrow_y ),
                              point( right_arrow_x, arrow_y ) );
            row_hits.push_back( hit );
        }

        // Bottom buttons: three equally wide columns, two equally high rows, centered.
        button_hits.clear();
        const std::vector<std::pair<int, std::string>> labels = bottom_button_labels();
        std::vector<std::string> texts;
        texts.reserve( labels.size() );
        int max_text_w = 0;
        for( const std::pair<int, std::string> &entry : labels ) {
            const bool focused = sel_kind == wg_focus_kind::button && sel_index == entry.first;
            texts.emplace_back( button_text( button_action( entry.first ), entry.second, focused ) );
            max_text_w = std::max( max_text_w, utf8_width( texts.back(), true ) );
        }
        int cell_w = max_text_w + 2;
        const int available_w = std::max( 3, L.win_w - 4 );
        if( cell_w * 3 > available_w ) {
            cell_w = std::max( 8, available_w / 3 );
        }
        const int group_x = std::max( 2, ( L.win_w - cell_w * 3 ) / 2 );
        for( size_t i = 0; i < texts.size(); ++i ) {
            const int col = static_cast<int>( i ) % 3;
            const int text_row = static_cast<int>( i ) / 3;
            const int cell_x = group_x + col * cell_w;
            const int cell_y = text_row == 0 ? L.btn_row0 : L.btn_row1;
            const int text_w = utf8_width( texts[i], true );
            wg_button btn;
            btn.id = labels[i].first;
            btn.text = texts[i];
            btn.text_pos = point( cell_x + std::max( 0, ( cell_w - text_w ) / 2 ), cell_y );
            btn.rect = inclusive_rectangle<point>( point( cell_x, cell_y ),
                                                   point( cell_x + cell_w - 1, cell_y ) );
            button_hits.push_back( btn );
            focus_entries.push_back( wg_focus_entry{ wg_focus_kind::button, btn.id, btn.rect } );
        }

        return L;
    };

    ui.on_redraw( [&]( const ui_adaptor & ) {
        const wg_layout L = build_layout();
        follow_focus = false;
        page_step = std::max( 1, L.viewport_h / 3 );

        werase( w_confirmation );
        draw_border( w_confirmation, c_dark_gray );

        // Title stays left aligned, as in the reference layout.
        mvwprintz( w_confirmation, point( 2, 0 ), c_yellow, _( "Create World" ) );
        if( advanced_view ) {
            const std::string view_txt = string_format( "[ %s ]", _( "Advanced settings" ) );
            mvwprintz( w_confirmation, point( L.win_w - utf8_width( view_txt ) - 2, 0 ), c_light_gray,
                       view_txt );
        }

        const auto horizontal_rule = [&]( int rule_y ) {
            wattron( w_confirmation, BORDER_COLOR );
            mvwaddch( w_confirmation, point( 0, rule_y ), LINE_XXXO );
            mvwhline( w_confirmation, point( 1, rule_y ), LINE_OXOX, L.win_w - 2 );
            mvwaddch( w_confirmation, point( L.win_w - 1, rule_y ), LINE_XOXX );
            wattroff( w_confirmation, BORDER_COLOR );
        };
        horizontal_rule( L.bottom_separator_y );
#if defined(TILES)
        std::vector<world_panel_style::button> surface_buttons;
        surface_buttons.push_back( { L.random_btn_x, L.name_y,
                                     utf8_width( L.random_text, true ), false,
                                     sel_kind == wg_focus_kind::random_name } );
#endif

        // World name row.
        const bool name_focus = sel_kind == wg_focus_kind::name;
        mvwprintz( w_confirmation, point( L.content_x0, L.name_y ),
                   name_focus ? c_yellow : c_white, _( "World name:" ) );
        const nc_color field_border = name_focus ? c_yellow : BORDER_COLOR;
        mvwputch( w_confirmation, point( L.field_x - 1, L.name_y ), field_border, '[' );
        mvwputch( w_confirmation, point( L.field_x + L.field_w, L.name_y ), field_border, ']' );
        nc_color name_color = c_white;
        if( noname ) {
            name_color = c_yellow;
        } else if( worldname.empty() ) {
            name_color = c_light_gray;
        }
        const std::string name_shown = noname ? _( "________NO NAME ENTERED!________" ) :
                                       ( worldname.empty() ? _( "Unnamed world" ) : worldname );
        trim_and_print( w_confirmation, point( L.field_x, L.name_y ), L.field_w, name_color,
                        name_shown );
        nc_color random_color = c_white;
        print_colored_text( w_confirmation, point( L.random_btn_x, L.name_y ), random_color, c_white,
                            L.random_text );

        // Settings rows.
        wattron( w_confirmation, BORDER_COLOR );
        mvwvline( w_confirmation, point( L.divider_x, L.content_top ), LINE_XOXO, L.viewport_h );
        wattroff( w_confirmation, BORDER_COLOR );

        for( int i = L.top_row; i < static_cast<int>( L.rows.size() ); ++i ) {
            const wg_row &row = L.rows[i];
            if( row.top > L.content_bottom ) {
                break;
            }
            const bool row_sel = sel_kind == row.kind && sel_index == row.index;
            trim_and_print( w_confirmation, point( L.content_x0, row.top ), L.left_w - 1,
                            row_sel ? c_yellow : c_white, row.label );
            for( size_t k = 0; k < row.desc.size(); ++k ) {
                const int desc_y = row.top + 1 + static_cast<int>( k );
                if( desc_y > L.content_bottom ) {
                    break;
                }
                trim_and_print( w_confirmation, point( L.content_x0, desc_y ),
                                L.left_w - 1, c_light_gray, row.desc[k] );
            }

            const int right_arrow_x = L.right_x + L.right_w - 1;
            const nc_color arrow_color = row_sel ? c_yellow : c_light_gray;
            if( !realtime_only || row.kind != wg_focus_kind::simulation_mode ) {
                mvwprintz( w_confirmation, point( L.right_x, row.top ), arrow_color, "[<]" );
                mvwprintz( w_confirmation, point( right_arrow_x - 2, row.top ), arrow_color, "[>]" );
            }
            const int box_left = L.right_x + 3;
            const int box_right = right_arrow_x - 3;
            if( box_right > box_left ) {
                const int inner_w = box_right - box_left + 1;
                const int value_w = utf8_width( row.value );
                const int value_x = box_left + std::max( 0, ( inner_w - value_w ) / 2 );
                trim_and_print( w_confirmation, point( value_x, row.top ), inner_w,
                                row_sel ? c_yellow : c_white, row.value );
            }
        }

        scrollbar()
        .border_color( BORDER_COLOR )
        .offset_x( L.inner_x1 )
        .offset_y( L.content_top )
        .content_size( L.content_size )
        .viewport_pos( L.scroll_pos )
        .viewport_size( L.viewport_h )
        .apply( w_confirmation, true );

        for( const wg_button &btn : button_hits ) {
            const bool selected = sel_kind == wg_focus_kind::button && sel_index == btn.id;
            const bool primary = btn.id == wg_btn_finish;
            const nc_color btn_color = primary || selected ? c_yellow : c_white;
            const std::string text = remove_color_tags( btn.text );
            const int cell_width = btn.rect.p_max.x - btn.text_pos.x + 1;
            trim_and_print( w_confirmation, btn.text_pos, cell_width, btn_color, text );
#if defined(TILES)
            surface_buttons.push_back( { btn.rect.p_min.x, btn.text_pos.y,
                                         btn.rect.p_max.x - btn.rect.p_min.x + 1, primary, selected } );
#endif
        }

#if defined(TILES)
        world_panel_style::refresh_native( w_confirmation, surface_buttons );
#else
        wnoutrefresh( w_confirmation );
#endif
    } );

    const auto focus_pos = [&]() -> int {
        for( size_t i = 0; i < focus_entries.size(); ++i ) {
            if( focus_entries[i].kind == sel_kind && focus_entries[i].index == sel_index ) {
                return static_cast<int>( i );
            }
        }
        return -1;
    };

    const auto set_focus = [&]( wg_focus_kind kind, int index ) {
        sel_kind = kind;
        sel_index = index;
        follow_focus = true;
    };

    const auto move_focus = [&]( int delta ) {
        const int pos = focus_pos();
        if( pos < 0 || focus_entries.empty() ) {
            set_focus( wg_focus_kind::name, 0 );
            return;
        }
        const int target = clamp<int>( pos + delta, 0, static_cast<int>( focus_entries.size() ) - 1 );
        sel_kind = focus_entries[target].kind;
        sel_index = focus_entries[target].index;
        follow_focus = true;
    };

    // Changing a preset level follows the existing rules: shared presets cannot describe
    // customized advanced options, so those are reset (after confirmation) first.
    const auto change_slider_level = [&]( int index, int delta ) {
        if( index < 0 || index >= static_cast<int>( wg_sliders.size() ) ) {
            return;
        }
        if( custom_opts ) {
            if( query_yn( _( "Currently using customized advanced options.  "
                             "Reset world options to defaults?" ) ) ) {
                world->WORLD_OPTIONS = get_options().get_world_defaults();
                wg_slevels = wg_slvl_default;
                custom_opts = false;
            }
            return;
        }
        const int max_level = std::max( 0, wg_sliders[index]->count() - 1 );
        const int level = clamp<int>( wg_slevels[index] + delta, 0, max_level );
        if( level != wg_slevels[index] ) {
            wg_slevels[index] = level;
            wg_sliders[index]->apply_opts( level, world->WORLD_OPTIONS );
        }
    };

    const auto change_world_option = [&]( int index, int delta ) {
        if( index < 0 || index >= static_cast<int>( adv_options.size() ) ) {
            return;
        }
        options_manager::cOpt &opt = world->WORLD_OPTIONS.at( adv_options[index] );
        if( delta < 0 ) {
            opt.setPrev();
        } else {
            opt.setNext();
        }
        custom_opts = true;
    };

    const auto change_setting = [&]( wg_focus_kind kind, int index, int delta ) {
        switch( kind ) {
            case wg_focus_kind::slider:
                change_slider_level( index, delta );
                break;
            case wg_focus_kind::world_option:
                change_world_option( index, delta );
                break;
            case wg_focus_kind::simulation_mode:
                if( !realtime_only ) {
                    world->simulation.mode = world->simulation.mode == world_simulation_mode::classic ?
                                             world_simulation_mode::modern_realtime : world_simulation_mode::classic;
                }
                break;
            case wg_focus_kind::keep_inventory:
                world->simulation.keep_inventory_on_death = !world->simulation.keep_inventory_on_death;
                break;
            case wg_focus_kind::interaction_rate:
                world->simulation.interaction_rate = std::clamp( world->simulation.interaction_rate + delta,
                        1, world_simulation_settings::max_interaction_rate );
                break;
            case wg_focus_kind::day_minutes:
                world->simulation.day_minutes = std::clamp( world->simulation.day_minutes + delta,
                                                world_simulation_settings::min_day_minutes,
                                                world_simulation_settings::max_day_minutes );
                break;
            default:
                break;
        }
    };

    do {
        ui_manager::redraw();

        std::string action = ctxt.handle_input();
        std::optional<point> mouse_coord;
        if( action == "SELECT" || action == "MOUSE_MOVE" ) {
            mouse_coord = ctxt.get_coordinates_text( w_confirmation );
        }

        // Bottom button activated this iteration, by mouse click or by a key binding.
        std::optional<int> activated;
        bool edit_name = false;
        bool randomize_name = false;

        if( mouse_coord.has_value() ) {
            const point coord = *mouse_coord;
            const bool clicking = action == "SELECT";
            bool handled = false;
            for( const wg_row_hit &hit : row_hits ) {
                if( hit.left_arrow.contains( coord ) || hit.right_arrow.contains( coord ) ) {
                    set_focus( hit.kind, hit.index );
                    if( clicking ) {
                        const int delta = hit.left_arrow.contains( coord ) ? -1 : 1;
                        change_setting( hit.kind, hit.index, delta );
                    }
                    handled = true;
                    break;
                }
                if( hit.center.contains( coord ) ) {
                    set_focus( hit.kind, hit.index );
                    if( clicking && ( hit.kind == wg_focus_kind::simulation_mode ||
                                      hit.kind == wg_focus_kind::keep_inventory ) ) {
                        change_setting( hit.kind, hit.index, 1 );
                    }
                    handled = true;
                    break;
                }
            }
            if( !handled ) {
                for( const wg_button &btn : button_hits ) {
                    if( btn.rect.contains( coord ) ) {
                        set_focus( wg_focus_kind::button, btn.id );
                        if( clicking ) {
                            activated = btn.id;
                        }
                        handled = true;
                        break;
                    }
                }
            }
            if( !handled ) {
                for( const wg_focus_entry &entry : focus_entries ) {
                    if( entry.kind != wg_focus_kind::name || !entry.rect.contains( coord ) ) {
                        continue;
                    }
                    set_focus( wg_focus_kind::name, 0 );
                    if( clicking ) {
                        edit_name = true;
                    }
                    handled = true;
                    break;
                }
            }
            if( !handled ) {
                for( const wg_focus_entry &entry : focus_entries ) {
                    if( entry.kind != wg_focus_kind::random_name || !entry.rect.contains( coord ) ) {
                        continue;
                    }
                    set_focus( wg_focus_kind::random_name, 0 );
                    if( clicking ) {
                        randomize_name = true;
                    }
                    break;
                }
            }
        }

        if( action == "PICK_RANDOM_WORLDNAME" ) {
            set_focus( wg_focus_kind::random_name, 0 );
            randomize_name = true;
        } else if( action == "FINALIZE" || action == "RESET" || action == "RANDOMIZE" ||
                   action == "ADVANCED_SETTINGS" || action == "PICK_MODS" ||
                   action == "WORLDGEN_CONFIRM.QUIT" ) {
            int button_id = wg_btn_back;
            if( action == "FINALIZE" ) {
                button_id = wg_btn_finish;
            } else if( action == "RESET" ) {
                button_id = wg_btn_reset;
            } else if( action == "RANDOMIZE" ) {
                button_id = wg_btn_randomize;
            } else if( action == "ADVANCED_SETTINGS" ) {
                button_id = wg_btn_advanced;
            } else if( action == "PICK_MODS" ) {
                button_id = wg_btn_mods;
            }
            set_focus( wg_focus_kind::button, button_id );
            activated = button_id;
        } else if( action == "UP" || action == "DOWN" || action == "PAGE_UP" ||
                   action == "PAGE_DOWN" || action == "HOME" || action == "END" ) {
            if( action == "HOME" ) {
                move_focus( -static_cast<int>( focus_entries.size() ) );
            } else if( action == "END" ) {
                move_focus( static_cast<int>( focus_entries.size() ) );
            } else if( action == "PAGE_UP" ) {
                move_focus( -page_step );
            } else if( action == "PAGE_DOWN" ) {
                move_focus( page_step );
            } else if( action == "UP" ) {
                move_focus( -1 );
            } else {
                move_focus( 1 );
            }
        } else if( action == "SCROLL_UP" || action == "SCROLL_DOWN" ) {
            // The wheel only moves the settings list, it never changes a value.
            top_row += action == "SCROLL_UP" ? -1 : 1;
            follow_focus = false;
        } else if( action == "LEFT" || action == "RIGHT" ) {
            const int delta = action == "LEFT" ? -1 : 1;
            if( sel_kind == wg_focus_kind::button ) {
                set_focus( wg_focus_kind::button,
                           clamp<int>( sel_index + delta, wg_btn_mods, wg_btn_count - 1 ) );
            } else {
                change_setting( sel_kind, sel_index, delta );
            }
        } else if( action == "CONFIRM" ) {
            switch( sel_kind ) {
                case wg_focus_kind::name:
                    edit_name = true;
                    break;
                case wg_focus_kind::random_name:
                    randomize_name = true;
                    break;
                case wg_focus_kind::slider:
                    break;
                case wg_focus_kind::world_option:
                case wg_focus_kind::simulation_mode:
                case wg_focus_kind::day_minutes:
                case wg_focus_kind::interaction_rate:
                case wg_focus_kind::keep_inventory:
                    change_setting( sel_kind, sel_index, 1 );
                    break;
                case wg_focus_kind::button:
                    activated = sel_index;
                    break;
                default:
                    break;
            }
        }

        if( edit_name ) {
            const std::optional<std::string> ret = prompt_world_name( _( "World name:" ), worldname );
            if( ret.has_value() && !ret.value().empty() ) {
                world->world_name = worldname = ret.value();
                noname = false;
            }
        }
        if( randomize_name ) {
            world->world_name = worldname = pick_random_name();
            noname = false;
        }

        if( activated.has_value() ) {
            switch( *activated ) {
                case wg_btn_mods:
                    show_worldgen_tab_modselection( w_confirmation, world, false );
                    break;
                case wg_btn_advanced:
                    advanced_view = !advanced_view;
                    top_row = 0;
                    follow_focus = true;
                    break;
                case wg_btn_reset:
                    if( query_yn( _( "Are you sure you want to reset this world?" ) ) ) {
                        world->WORLD_OPTIONS = get_options().get_world_defaults();
                        world->simulation = new_world_settings();
                        if( realtime_only ) {
                            world->simulation.mode = world_simulation_mode::modern_realtime;
                        }
                        world->world_saves.clear();
                        world->active_mod_order = world_generator->get_mod_manager().get_default_mods();
                        wg_slevels = wg_slvl_default;
                        custom_opts = false;
                        follow_focus = true;
                    }
                    break;
                case wg_btn_randomize:
                    for( int i = 0; i < static_cast<int>( wg_sliders.size() ); ++i ) {
                        wg_slevels[i] = wg_sliders[i]->random_level();
                        wg_sliders[i]->apply_opts( wg_slevels[i], world->WORLD_OPTIONS );
                    }
                    custom_opts = false;
                    break;
                case wg_btn_finish:
                    if( worldname.empty() ) {
                        noname = true;
                        ui.invalidate_ui();
                        if( !query_yn( _( "Are you SURE you're finished?  "
                                          "World name will be randomly generated." ) ) ) {
                            noname = false;
                            break;
                        }
                        noname = false;
                        world->world_name = pick_random_name();
                        if( !valid_worldname( world->world_name ) ) {
                            break;
                        }
                        return 1;
                    } else if( valid_worldname( worldname ) &&
                               query_yn( _( "Are you SURE you're finished?" ) ) ) {
                        world->world_name = worldname;
                        return 1;
                    }
                    break;
                case wg_btn_back:
                    if( query_yn( _( "Do you want to abort World Generation?" ) ) ) {
                        world->world_name = worldname;
                        return -999;
                    }
                    break;
                default:
                    break;
            }
        }
    } while( true );

    return 0;
}

void worldfactory::draw_modselection_borders( const catacurses::window &win,
        const input_context &ctxtp )
{

    const int iMinScreenWidth = std::max( FULL_SCREEN_WIDTH, TERMX / 2 );

    // make appropriate lines: X & Y coordinate of starting point, length, horizontal/vertical type
    std::array<int, 5> xs = {{1, 1, iMinScreenWidth / 2 + 2, iMinScreenWidth / 2 - 4, iMinScreenWidth / 2 + 2}};
    std::array<int, 5> ys = {{TERMY - 11, 4, 4, 3, 3}};
    std::array<int, 5> ls = {{iMinScreenWidth - 2, iMinScreenWidth / 2 - 4, iMinScreenWidth / 2 - 2, TERMY - 14, 1}};
    std::array<bool, 5> hv = {{true, true, true, false, false}}; // horizontal line = true, vertical line = false

    wattron( win, BORDER_COLOR );

    for( int i = 0; i < 5; ++i ) {
        const point p( xs[i], ys[i] );
        if( hv[i] ) {
            mvwhline( win, p, LINE_OXOX, ls[i] ); // -
        } else {
            mvwvline( win, p, LINE_XOXO, ls[i] ); // |
        }
    }

    // Add in connective characters
    mvwaddch( win, point( 0, 4 ), LINE_XXXO ); // |-
    mvwaddch( win, point( 0, TERMY - 11 ), LINE_XXXO ); // |-
    mvwaddch( win, point( iMinScreenWidth / 2 + 2, 4 ), LINE_XXXO ); // |-

    mvwaddch( win, point( iMinScreenWidth - 1, 4 ), LINE_XOXX ); // -|
    mvwaddch( win, point( iMinScreenWidth - 1, TERMY - 11 ), LINE_XOXX ); // -|
    mvwaddch( win, point( iMinScreenWidth / 2 - 4, 4 ), LINE_XOXX ); // -|

    mvwaddch( win, point( iMinScreenWidth / 2 - 4, 2 ), LINE_OXXX ); // -.-
    mvwaddch( win, point( iMinScreenWidth / 2 + 2, 2 ), LINE_OXXX ); // -.-

    mvwaddch( win, point( iMinScreenWidth / 2 - 4, TERMY - 11 ), LINE_XXOX ); // _|_
    mvwaddch( win, point( iMinScreenWidth / 2 + 2, TERMY - 11 ), LINE_XXOX ); // _|_

    wattroff( win, BORDER_COLOR );

    // Add tips & hints
    fold_and_print( win, point( 2, TERMY - 10 ), getmaxx( win ) - 4, c_light_gray,
                    _( "[<color_yellow>%s</color>] = save <color_cyan>Mod Load Order</color> as default <color_red>|</color> "
                       "[<color_yellow>%s</color>/<color_yellow>%s</color>] = switch Main-Tab <color_red>|</color> "
                       "[<color_yellow>%s</color>/<color_yellow>%s</color>] = switch "
                       "<color_cyan>Mod List</color> and <color_cyan>Mod Load Order</color> <color_red>|</color> "
                       "[<color_yellow>%s</color>/<color_yellow>%s</color>] = switch <color_cyan>Mod List</color> Tab <color_red>|</color> "
                       "[<color_yellow>%s</color>] = keybindings" ),
                    ctxtp.get_desc( "SAVE_DEFAULT_MODS" ),
                    ctxtp.get_desc( "PREV_TAB" ),
                    ctxtp.get_desc( "NEXT_TAB" ),
                    ctxtp.get_desc( "LEFT" ),
                    ctxtp.get_desc( "RIGHT" ),
                    ctxtp.get_desc( "PREV_CATEGORY_TAB" ),
                    ctxtp.get_desc( "NEXT_CATEGORY_TAB" ),
                    ctxtp.get_desc( "HELP_KEYBINDINGS" )
                  );
    wnoutrefresh( win );
}

std::map<size_t, inclusive_rectangle<point>> worldfactory::draw_worldgen_tabs(
            const catacurses::window &w, size_t current )
{
    werase( w );

    static const std::vector<std::string> tab_strings {
        translate_marker( "World Mods" ),
        translate_marker( "World Options" )
    };

    std::vector<std::string> tab_strings_translated( tab_strings );
    std::for_each( tab_strings_translated.begin(),
                   tab_strings_translated.end(), []( std::string & str )->void { str = _( str ); } );

    std::map<size_t, inclusive_rectangle<point>> tab_map =
                draw_tabs( w, tab_strings_translated, current );
    draw_border_below_tabs( w );
    return tab_map;
}

bool worldfactory::valid_worldname( const std::string &name, bool automated ) const
{
    std::string msg;

    if( name.empty() ) {
        msg = _( "World name cannot be empty!" );
    } else if( name == "save" || name == "TUTORIAL" || name == "DEFENSE" ) {
        msg = string_format( _( "%s is a reserved name!" ), name );
    } else if( has_world( name ) ) {
        msg = string_format( _( "A world named %s already exists!" ), name );
    } else {
        // just check the raw bytes because unicode characters are always acceptable
        bool allowed = true;
        for( const char ch : name ) {
            // Convert to unsigned char because `std::isprint` is undefined for
            // values unrepresentable by unsigned char which is not EOF.
            const unsigned char uc = static_cast<unsigned char>( ch );
            if( !is_char_allowed( uc ) ) {
                if( std::isprint( uc ) ) {
                    msg = string_format( _( "World name contains invalid character: '%c'" ), uc );
                } else {
                    msg = string_format( _( "World name contains invalid character: 0x%x" ), uc );
                }
                allowed = false;
                break;
            }
        }
        if( allowed ) {
            return true;
        }
    }
    if( !automated ) {
        popup( msg, PF_GET_KEY );
    }
    return false;
}

bool WORLD::create_timestamp()
{
#if defined( TIME_UTC ) && !defined( MACOSX ) && !defined(__ANDROID__)
    std::timespec t;
    if( std::timespec_get( &t, TIME_UTC ) != TIME_UTC ) {
        return false;
    }
#else
    // MinGW-w64 with pthread, MacOS, Android, etc
    timespec t;
    if( clock_gettime( CLOCK_REALTIME, &t ) != 0 ) {
        return false;
    }
#endif

    std::array<char, sizeof( "yyyymmddHHMMSS" )> ts;
    // Using UTC time instead of local time with time zone offset, because %z
    // returns the localized time zone name instead of the time zone offset on
    // MinGW-w64, which does not conform to the standard.
    const std::size_t ts_len = strftime( ts.data(), ts.size(), "%Y%m%d%H%M%S",
                                         std::gmtime( &t.tv_sec ) );
    if( !ts_len ) {
        return false;
    }

    std::ostringstream str;
    str.imbue( std::locale::classic() );
    str << std::string_view( ts.data(), ts_len );
    str << std::setw( 9 ) << std::setfill( '0' ) << t.tv_nsec;
    timestamp = str.str();
    return true;
}

bool WORLD::save_timestamp() const
{
    if( timestamp.empty() ) {
        return true;
    }

    const cata_path path = folder_path() / PATH_INFO::world_timestamp();
    return write_to_file( path, [this]( std::ostream & file ) {
        JsonOut jsout( file );
        jsout.write( timestamp );
    }, _( "world timestamp" ) );
}

bool WORLD::load_timestamp()
{
    const cata_path path = folder_path() / PATH_INFO::world_timestamp();
    return read_from_file_optional_json( path, [this]( const JsonValue & jv ) {
        const std::string ts = jv.get_string();
        // Sanitize the string since it is used in paths
        for( const char ch : ts ) {
            if( ch < '0' || ch > '9' ) {
                jv.throw_error( "Invalid character encountered in world timestamp." );
            }
        }
        timestamp = ts;
    } );
}

void WORLD::load_options( const JsonArray &options_json )
{
    options_manager &opts = get_options();
    world_simulation_settings settings;

    for( JsonObject jo : options_json ) {
        jo.allow_omitted_members();
        const std::string key = jo.get_string( "name" );
        const std::string stored = jo.get_string( "value" );
        if( key == world_mode_key ) {
            if( stored == "modern_realtime" ) {
                settings.mode = world_simulation_mode::modern_realtime;
            }
            continue;
        }
        if( key == keep_inventory_key ) {
            settings.keep_inventory_on_death = stored == "true";
            continue;
        }
        if( key == interaction_rate_key ) {
            int rate = 0;
            const char *end = stored.data() + stored.size();
            const auto parsed = std::from_chars( stored.data(), end, rate );
            if( parsed.ec == std::errc{} && parsed.ptr == end && rate >= 1 &&
                rate <= world_simulation_settings::max_interaction_rate ) {
                settings.interaction_rate = rate;
            }
            continue;
        }
        if( key == day_minutes_key ) {
            int minutes = 0;
            const char *end = stored.data() + stored.size();
            const auto parsed = std::from_chars( stored.data(), end, minutes );
            if( parsed.ec == std::errc{} && parsed.ptr == end &&
                minutes >= world_simulation_settings::min_day_minutes &&
                minutes <= world_simulation_settings::max_day_minutes ) {
                settings.day_minutes = minutes;
            }
            continue;
        }
        const std::string name = opts.migrateOptionName( key );
        const std::string value = opts.migrateOptionValue( key, stored );

        if( opts.has_option( name ) && opts.get_option( name ).getPage() == "world_default" ) {
            WORLD_OPTIONS[ name ].setValue( value );
        }
    }
    simulation = settings.mode == world_simulation_mode::classic ? world_simulation_settings{} :
                 settings;
    // for legacy saves, try to simulate old city_size based density
    if( WORLD_OPTIONS.count( "CITY_SPACING" ) == 0 ) {
        WORLD_OPTIONS["CITY_SPACING"].setValue( 5 - get_option<int>( "CITY_SIZE" ) / 3 );
    }
}

bool WORLD::load_options()
{
    WORLD_OPTIONS = get_options().get_world_defaults();
    simulation = {};

    const cata_path path = folder_path() / PATH_INFO::worldoptions();
    return read_from_file_optional_json( path, [this]( const JsonValue & jsin ) {
        this->load_options( jsin );
    } );
}

void load_world_option( const JsonObject &jo )
{
    JsonArray arr = jo.get_array( "options" );
    if( arr.empty() ) {
        jo.throw_error_at( "options", "no options specified" );
    }
    for( const std::string line : arr ) {
        get_options().get_option( line ).setValue( "true" );
    }
}

//load external option from json
void load_external_option( const JsonObject &jo )
{
    std::string name = jo.get_string( "name" );
    std::string stype = jo.get_string( "stype" );
    bool stub = jo.get_bool( "stub", false );
    // This is a hack to aid in migrating options to external without overriding already-set options.
    // See doc/JSON/OPTIONS.md for more information.
    if( stub ) {
        jo.allow_omitted_members();
        return;
    }
    options_manager &opts = get_options();
    if( !opts.has_option( name ) ) {
        opts.add_external( name, "external_options", stype );
    }
    options_manager::cOpt &opt = opts.get_option( name );
    // TODO: Hook up to cata_variant instead?
    if( stype == "float" ) {
        opt.setValue( static_cast<float>( jo.get_float( "value" ) ) );
    } else if( stype == "int" ) {
        opt.setValue( jo.get_int( "value" ) );
    } else if( stype == "bool" ) {
        if( jo.get_bool( "value" ) ) {
            opt.setValue( "true" );
        } else {
            opt.setValue( "false" );
        }
    } else if( stype == "string" || stype == "string_input" ) {
        opt.setValue( jo.get_string( "value" ) );
    } else {
        jo.throw_error_at( "stype", "Unknown or unsupported stype for external option" );
    }
    options_manager::update_options_cache();
}

bool WORLD::has_compression_enabled() const
{
    cata_path world_folder_path = folder_path();
    return std::filesystem::exists( ( world_folder_path / "maps.dict" ).get_unrelative_path() ) ||
           std::filesystem::exists( ( world_folder_path / "mmr.dict" ).get_unrelative_path() ) ||
           std::filesystem::exists( ( world_folder_path / "overmaps.dict" ).get_unrelative_path() );
}

bool WORLD::set_compression_enabled( bool enabled ) const
{
    // Return immediately if we're already in the desired state.
    if( enabled == has_compression_enabled() ) {
        return true;
    }
    static_popup popup;
    cata_path world_folder_path = folder_path();
    if( enabled ) {
        cata_path dictionary_folder = PATH_INFO::compression_folder_path();
        cata_path maps_dict = dictionary_folder / "maps.dict";
        cata_path mmr_dict = dictionary_folder / "mmr.dict";
        cata_path overmaps_dict = dictionary_folder / "overmaps.dict";

        std::vector<cata_path> folders_to_clean;
        std::vector<cata_path> files_to_clean;

        {
            std::vector<cata_path> maps_folders = get_directories( world_folder_path / "maps" );
            std::filesystem::path maps_dict_path = maps_dict.get_unrelative_path();
            size_t done = 0;
            for( const cata_path &map_folder : maps_folders ) {
                popup.message( _( "Compressing maps [%d/%d]" ), done++, maps_folders.size() );
                ui_manager::redraw();
                refresh_display();
                inp_mngr.pump_events();
                if( !zzip::create_from_folder( ( map_folder + zzip_suffix ).get_unrelative_path(),
                                               map_folder.get_unrelative_path(), maps_dict_path ) ) {
                    return false;
                }
            }
            folders_to_clean = std::move( maps_folders );
        }
        {
            std::vector<cata_path> overmaps = get_files_from_path( "o.", world_folder_path );
            files_to_clean.reserve( files_to_clean.size() + overmaps.size() );
            size_t done = 0;
            std::error_code ec;
            assure_dir_exist( world_folder_path / zzip_overmap_directory );
            std::filesystem::path world_folder_unrelative_path = world_folder_path.get_unrelative_path();
            for( const cata_path &overmap : overmaps ) {
                // Some random other files might have `o.` in the name. We only care about the actual
                // overmap files whose names start with `o.`.
                std::filesystem::path overmap_file_path = overmap.get_unrelative_path();
                std::filesystem::path overmap_file_name = overmap_file_path.filename();
                if( overmap_file_name.generic_u8string().find( "o." ) != 0 ) {
                    continue;
                }
                popup.message( _( "Compressing overmaps [%d/%d]" ), done++, overmaps.size() );
                ui_manager::redraw();
                refresh_display();
                inp_mngr.pump_events();

                // Each overmap gets put into its own zzip indexed by its own file name.
                std::optional<zzip> overmap_zzip = zzip::create_from_folder_with_files( (
                                                       world_folder_path / zzip_overmap_directory / overmap_file_name +
                                                       zzip_suffix ).get_unrelative_path(),
                                                   world_folder_unrelative_path, { overmap_file_path }, 0,
                                                   overmaps_dict.get_unrelative_path() );
                if( !overmap_zzip ) {
                    return false;
                }
                files_to_clean.push_back( overmap );
            }
        }
        {
            std::vector<cata_path> character_map_memories;
            size_t done = 0;
            // Each of these is a folder for per-character map memory.
            // We compress each into a zzip_stack, with the same folder name for simplicity.
            // Each map memory region file inside the folders is compressed separately.
            character_map_memories = get_files_from_path( ".mm1", folder_path(), false, true );
            for( const cata_path &character_map_memory_folder : character_map_memories ) {
                popup.message( _( "Compressing map memory [%d/%d]" ), done++, character_map_memories.size() );
                ui_manager::redraw();
                refresh_display();
                inp_mngr.pump_events();

                std::vector<cata_path> character_map_memory_files = get_files_from_path( ".mmr",
                        character_map_memory_folder, false, true );
                std::filesystem::path mmr_path = character_map_memory_folder.get_unrelative_path();
                for( const cata_path &map_memory : character_map_memory_files ) {
                    std::filesystem::path map_memory_filename = map_memory.get_unrelative_path().filename();
                    std::shared_ptr<zzip_stack> map_memory_zzip = zzip_stack::create_from_folder_with_files(
                                character_map_memory_folder.get_unrelative_path(),
                                mmr_path, { mmr_path / map_memory_filename }, 0,
                                mmr_dict.get_unrelative_path() );
                    if( !map_memory_zzip ) {
                        return false;
                    }
                }

                files_to_clean.insert( files_to_clean.end(), character_map_memory_files.begin(),
                                       character_map_memory_files.end() );
            }
        }
        {
            std::vector<cata_path> saves;
            size_t done = 0;
            std::error_code ec;
            saves = get_files_from_path( ".sav", world_folder_path );
            for( const cata_path &save : saves ) {
                popup.message( _( "Compressing main save files [%d/%d]" ), done++, saves.size() );
                ui_manager::redraw();
                refresh_display();
                inp_mngr.pump_events();

                // Each save gets put into its own zzip indexed by its own file name.
                std::filesystem::path save_file_path = save.get_unrelative_path();
                std::filesystem::path save_file_name = save_file_path.filename();

                // But first, we have to do some surgery.
                // Current the first line of a save file is a hokey line like
                // # version <number>
                // This is outdated from a time when the file had to be loaded linearly
                // in text. We now parse to a binary format and can random access anything
                // in constant time. The new format encodes the version as a regular json
                // member. The compressed save load path requires that. So first we test if
                // the first line is this format and we insert it manually textually if it is.
                std::string savefile_contents = read_entire_file( save_file_path );
                if( savefile_contents.empty() ) {
                    // Eh just skip it.
                    continue;
                }
                if( savefile_contents[0] == '#' ) {
                    // Parse the version header.
                    std::string temp_savefile_contents = std::move( savefile_contents );
                    savefile_contents.clear();
                    size_t newline = temp_savefile_contents.find( '\n' );
                    size_t char_after_open_brace = temp_savefile_contents.find_first_not_of( '{', newline + 1 );
                    std::string_view header{ temp_savefile_contents.data(), newline };
                    std::string_view savefile_json{ temp_savefile_contents.data() + char_after_open_brace, temp_savefile_contents.size() - char_after_open_brace };
                    int temp_savefile_version = std::strtol( header.data() + header.find_last_of( ' ' ), nullptr, 10 );
                    savefile_contents.reserve( savefile_json.size() + 32 ); // 30 for text and 2 for digits.
                    savefile_contents.append( "{\"savegame_loading_version\":" );
                    savefile_contents.append( std::to_string( temp_savefile_version ) );
                    savefile_contents.append( ",\n" );
                    savefile_contents.append( savefile_json );
                };

                std::optional<zzip> save_zzip = zzip::load( ( world_folder_path / save_file_name +
                                                zzip_suffix ).get_unrelative_path() );
                if( !save_zzip ) {
                    return false;
                }
                save_zzip->add_file( save_file_name, savefile_contents );
                files_to_clean.push_back( save );
            }
        }
        copy_file( maps_dict, folder_path() / "maps.dict" );
        copy_file( overmaps_dict, folder_path() / "overmaps.dict" );
        copy_file( mmr_dict, folder_path() / "mmr.dict" );
        size_t done = 0;
        size_t to_do = folders_to_clean.size() + files_to_clean.size();
        for( const cata_path &folder : folders_to_clean ) {
            popup.message( _( "Cleaning up [%d/%d]" ), done++, to_do );
            ui_manager::redraw();
            refresh_display();
            inp_mngr.pump_events();
            std::error_code ec;
            std::filesystem::remove_all( folder.get_unrelative_path(), ec );
        }
        for( const cata_path &file : files_to_clean ) {
            popup.message( _( "Cleaning up [%d/%d]" ), done++, to_do );
            ui_manager::redraw();
            refresh_display();
            inp_mngr.pump_events();
            std::error_code ec;
            std::filesystem::remove( file.get_unrelative_path(), ec );
        }
    } else {
        cata_path maps_dict = world_folder_path / "maps.dict";
        cata_path overmaps_dict = world_folder_path / "overmaps.dict";
        cata_path mmr_dict = world_folder_path / "mmr.dict";
        std::vector<cata_path> zzips_to_clean;

        std::vector<cata_path> maps_zzips = get_files_from_path( "zzip", folder_path() / "maps", false,
                                            true );
        std::vector<cata_path> overmap_zzips = get_files_from_path( "zzip",
                                               folder_path() / zzip_overmap_directory,
                                               false, true );
        std::vector<cata_path> character_map_memory_folders = get_files_from_path( ".mm1",
                world_folder_path, false, true );
        std::vector<cata_path> save_zzips = get_files_from_path( ".sav" + std::string( zzip_suffix ),
                                            world_folder_path,
                                            false, true );

        zzips_to_clean.reserve( maps_zzips.size() + overmap_zzips.size() +
                                character_map_memory_folders.size() * 3 );

        size_t done = 0;
        {
            std::filesystem::path maps_dict_path = maps_dict.get_unrelative_path();
            for( const cata_path &map_zzip : maps_zzips ) {
                popup.message( _( "Decompressing maps [%d/%d]" ), done++, maps_zzips.size() );
                ui_manager::redraw();
                refresh_display();
                inp_mngr.pump_events();
                std::filesystem::path zzip_path = map_zzip.get_unrelative_path();
                std::filesystem::path dest_folder_name = zzip_path.parent_path() / zzip_path.stem();
                if( !zzip::extract_to_folder( zzip_path, dest_folder_name, maps_dict_path ) ) {
                    return false;
                }
            }
            zzips_to_clean.insert( zzips_to_clean.end(), maps_zzips.begin(), maps_zzips.end() );
        }
        {
            size_t done = 0;
            std::filesystem::path overmaps_dict_path = overmaps_dict.get_unrelative_path();
            zzips_to_clean.reserve( zzips_to_clean.size() + overmap_zzips.size() );
            std::filesystem::path dest_folder_name = folder_path().get_unrelative_path();
            for( cata_path &overmap_zzip : overmap_zzips ) {

                popup.message( _( "Decompressing overmaps [%d/%d]" ), done++, overmap_zzips.size() );
                ui_manager::redraw();
                refresh_display();
                inp_mngr.pump_events();

                std::filesystem::path zzip_path = overmap_zzip.get_unrelative_path();
                if( !zzip::extract_to_folder( zzip_path, dest_folder_name, overmaps_dict_path ) ) {
                    return false;
                }
                zzips_to_clean.push_back( std::move( overmap_zzip ) );
            }
            zzips_to_clean.push_back( world_folder_path / zzip_overmap_directory );
        }
        {
            size_t done = 0;
            std::filesystem::path mmr_dict_path = mmr_dict.get_unrelative_path();
            std::vector<cata_path> character_map_memory_zzips;
            for( const cata_path &character_map_memory_zzip : character_map_memory_folders ) {
                popup.message( _( "Decompressing map memory [%d/%d]" ), done++,
                               character_map_memory_folders.size() );
                ui_manager::redraw();
                refresh_display();
                inp_mngr.pump_events();

                std::filesystem::path zzip_path = character_map_memory_zzip.get_unrelative_path();
                // We reuse the same folder for the map memory files.
                const std::filesystem::path &dest_folder_name = zzip_path;
                if( !zzip_stack::extract_to_folder( zzip_path, dest_folder_name, mmr_dict_path ) ) {
                    return false;
                }

                character_map_memory_zzips.emplace_back( character_map_memory_zzip /
                        dest_folder_name.filename().concat( ".cold" + std::string(
                                    zzip_suffix ) ) ); // NOLINT(cata-u8-path)
                character_map_memory_zzips.emplace_back( character_map_memory_zzip /
                        dest_folder_name.filename().concat( ".warm" + std::string(
                                    zzip_suffix ) ) ); // NOLINT(cata-u8-path)
                character_map_memory_zzips.emplace_back( character_map_memory_zzip /
                        dest_folder_name.filename().concat( ".hot" + std::string( zzip_suffix ) ) ); // NOLINT(cata-u8-path)
            }
            zzips_to_clean.insert( zzips_to_clean.end(), character_map_memory_zzips.begin(),
                                   character_map_memory_zzips.end() );
        }
        {
            size_t done = 0;
            std::filesystem::path dest_folder_name = world_folder_path.get_unrelative_path();
            for( cata_path &save_zzip : save_zzips ) {

                popup.message( _( "Decompressing main save files [%d/%d]" ), done++, overmap_zzips.size() );
                ui_manager::redraw();
                refresh_display();
                inp_mngr.pump_events();

                std::filesystem::path zzip_path = save_zzip.get_unrelative_path();
                if( !zzip::extract_to_folder( zzip_path, dest_folder_name ) ) {
                    return false;
                }
                zzips_to_clean.push_back( std::move( save_zzip ) );
            }
        }
        remove_file( maps_dict );
        remove_file( overmaps_dict );
        remove_file( mmr_dict );
        done = 0;
        for( const cata_path &zzip_to_clean : zzips_to_clean ) {
            popup.message( _( "Cleaning up [%d/%d]" ), done++, zzips_to_clean.size() );
            ui_manager::redraw();
            refresh_display();
            inp_mngr.pump_events();
            std::error_code ec;
            std::filesystem::remove( zzip_to_clean.get_unrelative_path(), ec );
        }
    }
    return true;
}

mod_manager &worldfactory::get_mod_manager()
{
    return *mman;
}

WORLD *worldfactory::get_world( const std::string &name )
{
    const auto iter = all_worlds.find( name );
    if( iter == all_worlds.end() ) {
        debugmsg( "Requested non-existing world %s, prepare for crash", name );
        return nullptr;
    }
    return iter->second.get();
}

std::string worldfactory::get_world_name( const size_t index )
{
    size_t i = 0;
    for( const auto &elem : all_worlds ) {
        if( i == index ) {
            return elem.first;
        }
        i++;
    }
    return "";
}

size_t worldfactory::get_world_index( const std::string &name )
{
    size_t i = 0;
    for( const auto &elem : all_worlds ) {
        if( elem.first == name ) {
            return i;
        }
        i++;
    }
    return 0;
}

// Helper predicate to exclude files from deletion when resetting a world directory.
static bool isForbidden( const cata_path &candidate )
{
    std::filesystem::path candidate_path = candidate.get_unrelative_path();
    std::string filename = candidate_path.filename().generic_u8string();
    return filename == PATH_INFO::worldoptions()
           || filename == "mods.json"
           || candidate_path.extension().generic_u8string() == ".dict";
}

void worldfactory::delete_world( const std::string &worldname, const bool delete_folder )
{
    cata_path worldpath = get_world( worldname )->folder_path();
    std::set<std::filesystem::path> directory_paths;

    if( delete_folder ) {
        std::filesystem::remove_all( worldpath.get_unrelative_path() );
        remove_world( worldname );
        return;
    }

    // Clear out everything except options and mods and compression dictionaries.
    // It would be easier to delete and recreate the world, but some people,
    // like the author of this code, use symlinks to have world contents located
    // 'elsewhere', and doing so would break such use cases.
    auto file_paths = get_files_from_path( "", worldpath, true, true );
    auto end = std::remove_if( file_paths.begin(), file_paths.end(), isForbidden );
    file_paths.erase( end, file_paths.end() );

    for( cata_path &file_path : file_paths ) {
        std::filesystem::path folder_path = file_path.get_unrelative_path().parent_path();
        while( folder_path.filename() != std::filesystem::u8path( worldname ) ) {
            directory_paths.insert( folder_path );
            folder_path = folder_path.parent_path();
        }
    }

    for( cata_path &file : file_paths ) {
        remove_file( file );
    }

    // Trying to remove a non-empty parent directory before a child
    // directory will fail.  Removing directories in reverse order
    // will prevent this situation from arising.
    for( auto it = directory_paths.rbegin(); it != directory_paths.rend(); ++it ) {
        remove_directory( *it );
    }
    get_world( worldname )->world_saves.clear();
}
