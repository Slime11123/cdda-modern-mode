#if defined(TILES)
#include "fp3d_fling.h"
#include "realtime_fling.h"
#include "cata_tiles.h"
#include "tile_variation.h"
#include "fp3d_vehicle_tile.h"
#include "fp3d_vehicle_art.h"
#if defined(ENABLE_FP3D)
#include "fp3d_materials.h"
#include "fp3d_player_hit.h"
#include "fp3d_pixel_effects.h"
#include "fp3d_item_float.h"
#include "fp3d_creature_motion.h"
#include "fp3d_evolution.h"
#include "fp3d_debris.h"
#include "fp3d_debris_motion.h"
#include "fp3d_zombie_speed.h"
#include "fp3d_interaction.h"
#include "cata_scope_helpers.h"
#include "fp3d_input.h"
#include "fp3d_attack_bar.h"
#include "fp3d_peer_grid.h"
#include "fp3d_peer_view.h"
#include "realtime_creature_progress.h"
#include "fp3d_reload_ring.h"
#include "fp3d_realtime_range.h"
#include "fp3d_realtime_2d_pose.h"
#include "realtime_furniture.h"
#include "realtime_regions.h"
#include "realtime_sight.h"
#include "fp3d_admission.h"
#include "fp3d_peer_inventory.h"
#include "fp3d_multiplayer.h"
#include "imgui/imgui.h"
#include "fp3d_compositor.h"
#endif

#include <algorithm>
#include <array>
#include <bitset>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <tuple>
#include <unordered_set>
#include <unordered_map>
#include <variant>

#include "action.h"
#include "avatar.h"
#include "crash.h"
#include "cached_options.h"
#include "calendar.h"
#include "cata_assert.h"
#include "cata_path.h"
#include "cata_utility.h"
#include "catacharset.h"
#include "character.h"
#include "character_id.h"
#include "clzones.h"
#include "colony.h"
#include "color.h"
#include "creature_tracker.h"
#include "cursesdef.h"
#include "cursesport.h"
#include "debug.h"
#include "dialogue.h"
#include "enum_conversions.h"
#include "enums.h"
#include "field.h"
#include "field_type.h"
#include "flexbuffer_json.h"
#include "game.h"
#include "graffiti_tile.h"
#include "input.h"
#include "item.h"
#include "item_factory.h"
#include "itype.h"
#include "json.h"
#include "json_loader.h"
#include "level_cache.h"
#include "lightmap.h"
#include "line.h"
#include "magic_enchantment.h"
#include "map.h"
#include "map_extras.h"
#include "map_memory.h"
#include "map_scale_constants.h"
#include "mapdata.h"
#include "maptile_fwd.h"
#include "mdarray.h"
#include "mod_tileset.h"
#include "monster.h"
#include "monstergenerator.h"
#include "mtype.h"
#include "mutation.h"
#include "npc.h"
#include "npc_attack.h"
#include "omdata.h"
#include "output.h"
#include "overlay_ordering.h"
#include "overmap.h"
#include "path_info.h"
#include "pixel_minimap.h"
#include "profession.h"
#include "realtime_vehicle.h"
#include "rect_range.h"
#include "scent_map.h"
#include "sdl_utils.h"
#include "sdl_wrappers.h"
#include "sdltiles.h"
#include "sounds.h"
#include "string_formatter.h"
#include "submap.h"
#include "tileray.h"
#include "translation.h"
#include "trap.h"
#include "type_id.h"
#include "units_utility.h"
#include "value_ptr.h"
#include "veh_type.h"
#include "vehicle.h"
#include "viewer.h"
#include "vpart_position.h"
#include "weather.h"
#include "weather_type.h"
#include "weighted_list.h"

#define dbg(x) DebugLog((x),D_SDL) << __FILE__ << ":" << __LINE__ << ": "

static const efftype_id effect_ridden( "ridden" );

static const itype_id itype_corpse( "corpse" );

static const trait_id trait_INATTENTIVE( "INATTENTIVE" );

static const trap_str_id tr_unfinished_construction( "tr_unfinished_construction" );

static const std::string ITEM_HIGHLIGHT( "highlight_item" );
static const std::string ZOMBIE_REVIVAL_INDICATOR( "zombie_revival_indicator" );

static const std::array<std::string, 8> multitile_keys = {{
        "center",
        "corner",
        "edge",
        "t_connection",
        "end_piece",
        "unconnected",
        "open",
        "broken"
    }
};

static const std::string empty_string;
static const std::array<std::string, 17> TILE_CATEGORY_IDS = {{
        "", // TILE_CATEGORY::NONE,
        "vehicle_part", // TILE_CATEGORY::VEHICLE_PART,
        "terrain", // TILE_CATEGORY::TERRAIN,
        "item", // TILE_CATEGORY::ITEM,
        "furniture", // TILE_CATEGORY::FURNITURE,
        "trap", // TILE_CATEGORY::TRAP,
        "field", // TILE_CATEGORY::FIELD,
        "lighting", // TILE_CATEGORY::LIGHTING,
        "monster", // TILE_CATEGORY::MONSTER,
        "bullet", // TILE_CATEGORY::BULLET,
        "hit_entity", // TILE_CATEGORY::HIT_ENTITY,
        "weather", // TILE_CATEGORY::WEATHER,
        "overmap_terrain", // TILE_CATEGORY::OVERMAP_TERRAIN
        "overmap_vision_level", // TILE_CATEGORY::OVERMAP_VISION_LEVEL
        "overmap_weather", // TILE_CATEGORY::OVERMAP_WEATHER
        "map_extra", // TILE_CATEGORY::MAP_EXTRA
        "overmap_note", // TILE_CATEGORY::OVERMAP_NOTE
    }
};

static_assert( TILE_CATEGORY_IDS.size() == static_cast<size_t>( TILE_CATEGORY::last ),
               "TILE_CATEGORY_IDS must match list of TILE_CATEGORY values" );

namespace
{

std::string get_ascii_tile_id( const uint32_t sym, const int FG, const int BG )
{
    return std::string( { 'A', 'S', 'C', 'I', 'I', '_', static_cast<char>( sym ),
                          static_cast<char>( FG ), static_cast<char>( BG )
                        } );
}

int ascii_foreground( const nc_color col )
{
    // Same palette and bold mapping as wattron in cursesport.cpp.
    const auto &pair = cata_cursesport::colorpairs[col.to_color_pair_index()];
    return pair.FG + ( col.is_bold() ? 8 : 0 );
}

pixel_minimap_mode pixel_minimap_mode_from_string( const std::string &mode )
{
    if( mode == "solid" ) {
        return pixel_minimap_mode::solid;
    } else if( mode == "squares" ) {
        return pixel_minimap_mode::squares;
    } else if( mode == "dots" ) {
        return pixel_minimap_mode::dots;
    }

    debugmsg( "Unsupported pixel minimap mode \"" + mode + "\"." );
    return pixel_minimap_mode::solid;
}

// Generic function for hashing points. Untype them to use them.
auto simple_point_hash = []( const point &p )
{
    return p.x + p.y * 65536;
};

} // namespace

int msgtype_to_tilecolor( const game_message_type type, const bool bOldMsg )
{
    const int iBold = bOldMsg ? 0 : 8;

    switch( type ) {
        case m_good:
            return iBold + catacurses::green;
        case m_bad:
            return iBold + catacurses::red;
        case m_mixed:
        case m_headshot:
            return iBold + catacurses::magenta;
        case m_neutral:
            return iBold + catacurses::white;
        case m_warning:
        case m_critical:
            return iBold + catacurses::yellow;
        case m_info:
        case m_grazing:
            return iBold + catacurses::blue;
        default:
            break;
    }

    return -1;
}

formatted_text::formatted_text( const std::string &text, const int color,
                                const direction text_direction )
    : text( text ), color( color )
{
    switch( text_direction ) {
        case direction::NORTHWEST:
        case direction::WEST:
        case direction::SOUTHWEST:
            alignment = text_alignment::right;
            break;
        case direction::NORTH:
        case direction::CENTER:
        case direction::SOUTH:
            alignment = text_alignment::center;
            break;
        default:
            alignment = text_alignment::left;
            break;
    }
}

cata_tiles::cata_tiles( const SDL_Renderer_Ptr &renderer, const GeometryRenderer_Ptr &geometry,
                        tileset_cache &cache ) :
    renderer( renderer ),
    geometry( geometry ),
    cache( cache ),
    minimap( renderer, geometry )
{
    cata_assert( renderer );

    tile_height = 0;
    tile_width = 0;

    in_animation = false;
    do_draw_explosion = false;
    do_draw_custom_explosion = false;
    do_draw_bullet = false;
    do_draw_hit = false;
    do_draw_line = false;
    do_draw_cursor = false;
    do_draw_highlight = false;
    do_draw_weather = false;
    do_draw_sct = false;
    do_draw_zones = false;

    nv_goggles_activated = false;

    on_options_changed();
}

cata_tiles::~cata_tiles() = default;

void cata_tiles::on_options_changed()
{
    memory_map_mode = get_option <std::string>( "MEMORY_MAP_MODE" );

    minimap->set_settings( pixel_minimap_settings::from_options() );
}

pixel_minimap_settings pixel_minimap_settings::from_options()
{
    pixel_minimap_settings settings;

    settings.mode =
        pixel_minimap_mode_from_string( get_option<std::string>( "PIXEL_MINIMAP_MODE" ) );
    settings.brightness = get_option<int>( "PIXEL_MINIMAP_BRIGHTNESS" );
    settings.beacon_size = get_option<int>( "PIXEL_MINIMAP_BEACON_SIZE" );
    settings.beacon_blink_interval = get_option<int>( "PIXEL_MINIMAP_BLINK" );
    settings.square_pixels = get_option<bool>( "PIXEL_MINIMAP_RATIO" );
    settings.scale_to_fit = get_option<bool>( "PIXEL_MINIMAP_SCALE_TO_FIT" );

    return settings;
}

void tileset::clear()
{
    tile_values.clear();
    shadow_tile_values.clear();
    night_tile_values.clear();
    overexposed_tile_values.clear();
    memory_tile_values.clear();
#if defined(ENABLE_FP3D)
    vehicle_swatches.clear();
#endif
    duplicate_ids.clear();
    tile_ids.clear();
    for( std::unordered_map<std::string, season_tile_value> &m : tile_ids_by_season ) {
        m.clear();
    }
    item_layer_data.clear();
    field_layer_data.clear();
}

const tile_type *tileset::find_tile_type( const std::string &id ) const
{
    const auto iter = tile_ids.find( id );
    return iter != tile_ids.end() ? &iter->second : nullptr;
}

#if defined(ENABLE_FP3D)
std::optional<std::array<float, 3>> tileset::vehicle_swatch( int index ) const
{
    return index >= 0 && static_cast<size_t>( index ) < vehicle_swatches.size() ?
           vehicle_swatches[index] : std::nullopt;
}

void tileset::cache_vehicle_swatches( SDL_Surface &source, int first, int width, int height )
{
    const SDL_Surface_Ptr rgba( SDL_ConvertSurface( &source, SDL_PIXELFORMAT_RGBA32 ) );
    if( !rgba || !SDL_LockSurface( rgba.get() ) ) {
        return;
    }
    const int columns = rgba->w / width;
    const int count = columns * ( rgba->h / height );
    vehicle_swatches.resize( first + count );
    const auto *pixels = static_cast<const Uint8 *>( rgba->pixels );
    for( int i = 0; i < count; ++i ) {
        const int x = i % columns * width;
        const int y = i / columns * height;
        vehicle_swatches[first + i] = fp3d_materials::sample_vehicle_paint(
                                         pixels + y * rgba->pitch + x * 4, width, height, rgba->pitch );
    }
    SDL_UnlockSurface( rgba.get() );
}
#endif

std::optional<tile_lookup_res>
tileset::find_tile_type_by_season( const std::string &id, season_type season ) const
{
    cata_assert( season < season_type::NUM_SEASONS );
    const auto iter = tile_ids_by_season[season].find( id );

    if( iter == tile_ids_by_season[season].end() ) {
        return std::nullopt;
    }
    const tileset::season_tile_value &res = iter->second;
    if( res.season_tile ) {
        return res.season_tile;
    } else if( res.default_tile ) { // can skip this check, but just in case
        return tile_lookup_res( iter->first, *res.default_tile );
    }
    debugmsg( "empty record found in `tile_ids_by_season` for key: %s", id );
    return std::nullopt;
}

std::optional<tile_lookup_res> tileset::find_connected_tile( tile_lookup_res base,
        int subtile, season_type season ) const
{
    if( base.tile().multitile && subtile >= 0 &&
        subtile < static_cast<int>( multitile_keys.size() ) ) {
        const auto &key = multitile_keys[subtile];
        const auto &available = base.tile().available_subtiles;
        if( std::find( available.begin(), available.end(), key ) != available.end() ) {
            return find_tile_type_by_season( base.id() + "_" + key, season );
        }
    }
    return std::nullopt;
}

tile_type &tileset::create_tile_type( const std::string &id, tile_type &&new_tile_type )
{
    // Must overwrite existing tile
    // TODO: c++17 - replace [] + find() with insert_or_assign()
    tile_ids[id] = std::move( new_tile_type );
    auto inserted = tile_ids.find( id );

    const std::string &inserted_id = inserted->first;
    tile_type &inserted_tile = inserted->second;

    // populate cache by season
    constexpr size_t suffix_len = 15;
    // NOLINTNEXTLINE(cata-use-mdarray,modernize-avoid-c-arrays)
    constexpr char season_suffix[NUM_SEASONS][suffix_len] = {
        "_season_spring", "_season_summer", "_season_autumn", "_season_winter"
    };
    bool has_season_suffix = false;
    for( int i = 0; i < NUM_SEASONS; i++ ) {
        if( string_ends_with( id, season_suffix[i] ) ) {
            has_season_suffix = true;
            // key is id without _season suffix
            season_tile_value &value = tile_ids_by_season[i][id.substr( 0,
                                       id.size() - strlen( season_suffix[i] ) )];
            // value stores reference to string id with _season suffix
            value.season_tile = tile_lookup_res( inserted_id, inserted_tile );
            break;
        }
    }
    // tile doesn't have _season suffix, add it as "default" into all four seasons
    if( !has_season_suffix ) {
        for( auto &by_season_map : tile_ids_by_season ) {
            by_season_map[id].default_tile = &inserted_tile;
        }
    }

    return inserted_tile;
}

void cata_tiles::load_tileset( const std::string &tileset_id, const bool precheck,
                               const bool force, const bool pump_events, const bool terrain )
{
    if( tileset_ptr && tileset_ptr->get_tileset_id() == tileset_id && !force ) {
        return;
    }
    // TODO: move into clear or somewhere else.
    // reset the overlay ordering from the previous loaded tileset
    tileset_mutation_overlay_ordering.clear();

#if defined(ENABLE_FP3D)
    const bool fp3d_primary = fp3d_compositor::requested() && !precheck && !terrain &&
                             this == closetilecontext.get();
    if( fp3d_primary ) {
        // The native loader may pump events while replacing resources.
        fp3d_materials::release();
    }
#endif
#if defined(ENABLE_FP3D)
    monster_sprites.clear();
    last_monster_hover = nullptr;
#endif
    tileset_ptr = cache.load_tileset( tileset_id, renderer, precheck, force, pump_events, terrain );
#if defined(ENABLE_FP3D)
    if( fp3d_primary ) {
        fp3d_materials::set_tileset( tileset_ptr, renderer );
    }
#endif

    set_draw_scale( 16 );

    // Precalculate fog transparency
    // On isometric tilesets, fog intensity scales with zlevel_height in tile_config.json
    fog_alpha = is_isometric() ? std::min( std::max( int( 255.0f - 255.0f * pow( 155.0f / 255.0f,
                                           zlevel_height / 100.0f ) ), 40 ), 150 ) : 100;
}

void cata_tiles::reinit()
{
    set_draw_scale( 16 );
    RenderClear( renderer );
}

static void get_tile_information( const cata_path &config_path, std::string &json_path,
                                  std::string &tileset_path, std::string &layering_path )
{
    const std::string default_json = PATH_INFO::defaulttilejson();
    const std::string default_tileset = PATH_INFO::defaulttilepng();
    const std::string default_layering = PATH_INFO::defaultlayeringjson();

    // Get JSON and TILESET vars from config
    const auto reader = [&]( std::istream & fin ) {
        while( !fin.eof() ) {
            std::string sOption;
            fin >> sOption;

            if( string_starts_with( sOption, "JSON" ) ) {
                fin >> json_path;
                dbg( D_INFO ) << "JSON path set to [" << json_path << "].";
            } else if( string_starts_with( sOption, "TILESET" ) ) {
                fin >> tileset_path;
                dbg( D_INFO ) << "TILESET path set to [" << tileset_path << "].";
            } else if( string_starts_with( sOption, "LAYERING" ) ) {
                fin >> layering_path;
                dbg( D_INFO ) << "LAYERING path set to [" << layering_path << "].";

            } else {
                getline( fin, sOption );
            }
        }
    };

    if( !read_from_file( config_path, reader ) ) {
        json_path = default_json;
        tileset_path = default_tileset;
        layering_path = default_layering;
    }

    if( json_path.empty() ) {
        json_path = default_json;
        dbg( D_INFO ) << "JSON set to default [" << json_path << "].";
    }
    if( tileset_path.empty() ) {
        tileset_path = default_tileset;
        dbg( D_INFO ) << "TILESET set to default [" << tileset_path << "].";
    }
    if( layering_path.empty() ) {
        layering_path = default_layering;
        dbg( D_INFO ) << "TILESET set to default [" << layering_path << "].";
    }
}

// Isolated title worker only; no change to player tile atlases or picking.
static bool native_menu_tile_loader()
{
#if defined(ENABLE_FP3D)
    return std::getenv( "CDDA_NATIVE_MENU_DEMO" ) != nullptr;
#else
    return false;
#endif
}

template<typename PixelConverter>
static SDL_Surface_Ptr apply_color_filter( const SDL_Surface_Ptr &original,
        PixelConverter pixel_converter )
{
    cata_assert( original );
    SDL_Surface_Ptr surf = create_surface_32( original->w, original->h );
    cata_assert( surf );
    throwErrorIf( !SDL_BlitSurface( original.get(), nullptr, surf.get(), nullptr ),
                  "SDL_BlitSurface failed" );

    SDL_Color *pix = static_cast<SDL_Color *>( surf->pixels );

    for( int y = 0, ey = surf->h; y < ey; ++y ) {
        for( int x = 0, ex = surf->w; x < ex; ++x, ++pix ) {
            if( pix->a == 0x00 ) {
                // This check significantly improves the performance since
                // vast majority of pixels in the tilesets are completely transparent.
                continue;
            }
            *pix = pixel_converter( *pix );
        }
    }

    return surf;
}

static bool is_contained( const SDL_Rect &smaller, const SDL_Rect &larger )
{
    return smaller.x >= larger.x &&
           smaller.y >= larger.y &&
           smaller.x + smaller.w <= larger.x + larger.w &&
           smaller.y + smaller.h <= larger.y + larger.h;
}

void tileset_cache::loader::copy_surface_to_texture( const SDL_Surface_Ptr &surf,
        const point &offset, std::vector<texture> &target )
{
    cata_assert( surf );
    const rect_range<SDL_Rect> input_range( sprite_width, sprite_height,
                                            point( surf->w / sprite_width,
                                                    surf->h / sprite_height ) );

    const std::shared_ptr<SDL_Texture> texture_ptr = CreateTextureFromSurface( renderer, surf );
    cata_assert( texture_ptr );

    std::shared_ptr<sprite_alpha_mask> alpha;
#if defined(ENABLE_FP3D)
    const bool title_worker = native_menu_tile_loader();
    // Game atlases keep their existing masks. Only in the private title worker,
    // opt a compatible pack back into masks so its rigs can match silhouettes.
    const std::string title_pack = title_worker ? get_option<std::string>( "TILES" ) : std::string{};
    const bool title_creature_masks = title_worker &&
                                      ( title_pack == "UNDEAD_PEOPLE_BASE" ||
                                        fp3d_creature_walk::is_ultica( title_pack ) );
    if( &target == &ts.tile_values && ( !title_worker || title_creature_masks ) ) {
        alpha = std::make_shared<sprite_alpha_mask>();
        alpha->width = surf->w;
        alpha->height = surf->h;
        alpha->pixels.resize( surf->w * surf->h );
        Uint32 key = 0;
        const bool keyed = SDL_GetSurfaceColorKey( surf.get(), &key );
        Uint8 kr = 0, kg = 0, kb = 0, ka = 0;
        if( keyed ) {
            SDL_GetRGBA( key, SDL_GetPixelFormatDetails( surf->format ), SDL_GetSurfacePalette( surf.get() ),
                         &kr, &kg, &kb, &ka );
        }
        for( int y = 0; y < surf->h; ++y ) {
            for( int x = 0; x < surf->w; ++x ) {
                Uint8 r, g, b, a = 0;
                SDL_ReadSurfacePixel( surf.get(), x, y, &r, &g, &b, &a );
                alpha->pixels[y * surf->w + x] = a >= 32 && !( keyed && r == kr && g == kg && b == kb );
            }
        }
    }
#endif
    for( const SDL_Rect rect : input_range ) {
        cata_assert( offset.x % sprite_width == 0 );
        cata_assert( offset.y % sprite_height == 0 );
        const point pos( offset + point( rect.x, rect.y ) );
        cata_assert( pos.x % sprite_width == 0 );
        cata_assert( pos.y % sprite_height == 0 );
        const size_t index = this->offset + ( pos.x / sprite_width ) + ( pos.y / sprite_height ) *
                             ( tile_atlas_width / sprite_width );
        cata_assert( index < target.size() );
        cata_assert( target[index].dimension() == std::make_pair( 0, 0 ) );
        target[index] = texture( texture_ptr, rect );
        target[index].set_alpha( alpha );
    }
}

void tileset_cache::loader::create_textures_from_tile_atlas( const SDL_Surface_Ptr &tile_atlas,
        const point &offset )
{
    cata_assert( tile_atlas );

    /** perform color filter conversion here */
    using tiles_pixel_color_entry = std::tuple<std::vector<texture>*, std::string>;
    std::array<tiles_pixel_color_entry, 5> tile_values_data = {{
            { std::make_tuple( &ts.tile_values, "color_pixel_none" ) },
            { std::make_tuple( &ts.shadow_tile_values, "color_pixel_grayscale" ) },
            { std::make_tuple( &ts.night_tile_values, "color_pixel_nightvision" ) },
            { std::make_tuple( &ts.overexposed_tile_values, "color_pixel_overexposed" ) },
            { std::make_tuple( &ts.memory_tile_values, tilecontext->memory_map_mode ) }
        }
    };
    for( tiles_pixel_color_entry &entry : tile_values_data ) {
        std::vector<texture> *tile_values = std::get<0>( entry );
        // The spectator does not need night-vision or memorized terrain.
        // Keep the real low-light atlas for the night scene.
        if( native_menu_tile_loader() && tile_values != &ts.tile_values &&
            tile_values != &ts.shadow_tile_values ) {
            continue;
        }
        color_pixel_function_pointer color_pixel_function = get_color_pixel_function( std::get<1>
                ( entry ) );
        if( !color_pixel_function ) {
            // TODO: Move it inside apply_color_filter.
            copy_surface_to_texture( tile_atlas, offset, *tile_values );
        } else {
            copy_surface_to_texture( apply_color_filter( tile_atlas, color_pixel_function ), offset,
                                     *tile_values );
        }
    }
}

template<typename T>
static void extend_vector_by( std::vector<T> &vec, const size_t additional_size )
{
    vec.resize( vec.size() + additional_size );
}

void tileset_cache::loader::load_tileset( const cata_path &img_path, const bool pump_events )
{
    cata_assert( sprite_width > 0 );
    cata_assert( sprite_height > 0 );
    const SDL_Surface_Ptr tile_atlas = load_image( img_path.get_unrelative_path().u8string().c_str() );
    cata_assert( tile_atlas );
    tile_atlas_width = tile_atlas->w;

    if( R >= 0 && R <= 255 && G >= 0 && G <= 255 && B >= 0 && B <= 255 ) {
        const Uint32 key = SDL_MapSurfaceRGB( tile_atlas.get(), 0, 0, 0 );
        throwErrorIf( !SDL_SetSurfaceColorKey( tile_atlas.get(), true, key ),
                      "SDL_SetSurfaceColorKey failed" );
        throwErrorIf( !SDL_SetSurfaceRLE( tile_atlas.get(), 1 ), "SDL_SetSurfaceRLE failed" );
    }

    const int max_texture_size = SDL_GetNumberProperty( SDL_GetRendererProperties( renderer.get() ),
                                 SDL_PROP_RENDERER_MAX_TEXTURE_SIZE_NUMBER, 0 );
    int max_texture_width = max_texture_size;
    int max_texture_height = max_texture_size;
    // Software rendering stores textures as surfaces with run-length encoding, which makes
    // extracting a part in the middle of the texture slow. Therefore this "simulates" that the
    // renderer only supports one tile
    // per texture. Each tile will go on its own texture object.
    if( std::string_view( SDL_GetRendererName( renderer.get() ) ) == "software" ) {
        // Small shared sheets avoid tens of thousands of software textures
        // while keeping the source rectangle small for the CPU blitter.
        const int group = native_menu_tile_loader() ? 8 : 1;
        max_texture_width = sprite_width * group;
        max_texture_height = sprite_height * group;
    }
    // for debugging only: force a very small maximal texture size, as to trigger
    // splitting the tile atlas.
#if 0
    // +1 to check correct rounding
    max_texture_width = sprite_width * 10 + 1;
    max_texture_height = sprite_height * 20 + 1;
#endif

    const int min_tile_xcount = 128;
    const int min_tile_ycount = min_tile_xcount * 2;

    if( max_texture_width == 0 ) {
        max_texture_width = sprite_width * min_tile_xcount;
        DebugLog( D_INFO, DC_ALL ) << "SDL_RendererInfo max_texture_width was set to 0. " <<
                                   " Changing it to " << max_texture_width;
    } else {
        throwErrorIf( max_texture_width < sprite_width,
                      "Maximal texture width is smaller than tile width" );
    }

    if( max_texture_height == 0 ) {
        max_texture_height = sprite_height * min_tile_ycount;
        DebugLog( D_INFO, DC_ALL ) << "SDL_RendererInfo max_texture_height was set to 0. " <<
                                   " Changing it to " << max_texture_height;
    } else {
        throwErrorIf( max_texture_height < sprite_height,
                      "Maximal texture height is smaller than tile height" );
    }

    // Number of tiles in each dimension that fits into a (maximal) SDL texture.
    // If the tile atlas contains more than that, we have to split it.
    const int max_tile_xcount = max_texture_width / sprite_width;
    const int max_tile_ycount = max_texture_height / sprite_height;
    // Range over the tile atlas, wherein each rectangle fits into the maximal
    // SDL texture size. In other words: a range over the parts into which the
    // tile atlas needs to be split.
    const rect_range<SDL_Rect> output_range(
        max_tile_xcount * sprite_width,
        max_tile_ycount * sprite_height,
        point( divide_round_up( tile_atlas->w, max_texture_width ),
               divide_round_up( tile_atlas->h, max_texture_height ) ) );

    const int expected_tilecount = ( tile_atlas->w / sprite_width ) *
                                   ( tile_atlas->h / sprite_height );
#if defined(ENABLE_FP3D)
    // Keep a compact CPU swatch per native sprite, including unprefixed
    // looks_like art. The source pixels are available here before GPU upload.
    if( fp3d_compositor::requested() ) {
        ts.cache_vehicle_swatches( *tile_atlas, offset, sprite_width, sprite_height );
    }
#endif
    extend_vector_by( ts.tile_values, expected_tilecount );
    extend_vector_by( ts.shadow_tile_values, expected_tilecount );
    if( !native_menu_tile_loader() ) {
        extend_vector_by( ts.night_tile_values, expected_tilecount );
        extend_vector_by( ts.overexposed_tile_values, expected_tilecount );
        extend_vector_by( ts.memory_tile_values, expected_tilecount );
    }

    for( const SDL_Rect sub_rect : output_range ) {
        cata_assert( sub_rect.x % sprite_width == 0 );
        cata_assert( sub_rect.y % sprite_height == 0 );
        cata_assert( sub_rect.w % sprite_width == 0 );
        cata_assert( sub_rect.h % sprite_height == 0 );
        SDL_Surface_Ptr smaller_surf;

        if( is_contained( SDL_Rect{ 0, 0, tile_atlas->w, tile_atlas->h }, sub_rect ) ) {
            // can use tile_atlas directly, it is completely contained in the output rectangle
        } else {
            // Need a temporary surface that contains the parts of the tile atlas that fit
            // into sub_rect. But doesn't always need to be as large as sub_rect.
            const int w = std::min( tile_atlas->w - sub_rect.x, sub_rect.w );
            const int h = std::min( tile_atlas->h - sub_rect.y, sub_rect.h );
            smaller_surf = ::create_surface_32( w, h );
            cata_assert( smaller_surf );
            const SDL_Rect inp{ sub_rect.x, sub_rect.y, w, h };
            throwErrorIf( !SDL_BlitSurface( tile_atlas.get(), &inp, smaller_surf.get(),
                                           nullptr ), "SDL_BlitSurface failed" );
        }
        const SDL_Surface_Ptr &surf_to_use = smaller_surf ? smaller_surf : tile_atlas;
        cata_assert( surf_to_use );

        create_textures_from_tile_atlas( surf_to_use, point( sub_rect.x, sub_rect.y ) );

        if( pump_events ) {
            inp_mngr.pump_events();
        }
    }

    size = expected_tilecount;
}

void cata_tiles::set_draw_scale( int scale )
{
    cata_assert( tileset_ptr );
    const int mult = tileset_ptr->get_tile_pixelscale() * scale;
    const int div = 16;
    tile_width = tileset_ptr->get_tile_width() * mult / div;
    tile_height = tileset_ptr->get_tile_height() * mult / div;
    max_tile_extent = tileset_ptr->get_max_tile_extent();
    // Rounding down because the extent may be negative
    max_tile_extent.p_min.x = divide_round_down( max_tile_extent.p_min.x * mult, div );
    max_tile_extent.p_min.y = divide_round_down( max_tile_extent.p_min.y * mult, div );
    max_tile_extent.p_max.x = divide_round_down( max_tile_extent.p_max.x * mult, div );
    max_tile_extent.p_max.y = divide_round_down( max_tile_extent.p_max.y * mult, div );
    zlevel_height = tileset_ptr->get_zlevel_height();
}

void tileset_cache::loader::load( const std::string &tileset_id, const bool precheck,
                                  const bool pump_events, const bool terrain )
{
    std::string json_conf;
    std::string layering;
    std::string tileset_path;
    cata_path tileset_root;

    bool has_layering = true;

    const auto tset_iter = TILESETS.find( tileset_id );
    if( tset_iter != TILESETS.end() ) {
        tileset_root = tset_iter->second;
        dbg( D_INFO ) << '"' << tileset_id << '"' << " tileset: found config file path: " <<
                      tileset_root;
        get_tile_information( tileset_root / PATH_INFO::tileset_conf(),
                              json_conf, tileset_path, layering );
        dbg( D_INFO ) << "Current tileset is: " << tileset_id;
    } else {
        dbg( D_ERROR ) << "Tileset \"" << tileset_id << "\" from options is invalid";
        json_conf = PATH_INFO::defaulttilejson();
        tileset_path = PATH_INFO::defaulttilepng();
        layering = PATH_INFO::defaultlayeringjson();
    }

    cata_path json_path = tileset_root / std::filesystem::u8path( json_conf );
    cata_path img_path = tileset_root / std::filesystem::u8path( tileset_path );
    cata_path layering_path = tileset_root / std::filesystem::u8path( layering );

    dbg( D_INFO ) << "Attempting to Load LAYERING file " << layering_path;
    std::ifstream layering_file( layering_path.get_unrelative_path(),
                                 std::ifstream::in | std::ifstream::binary );

    if( !layering_file.good() ) {
        has_layering = false;
        //throw std::runtime_error(std::string("Failed to open layering info json: ") + layering_path);
    }

    dbg( D_INFO ) << "Attempting to Load JSON file " << json_path;
    std::optional<JsonValue> config_json = json_loader::from_path_opt( json_path );

    if( !config_json.has_value() ) {
        throw std::runtime_error( std::string( "Failed to open tile info json: " ) +
                                  json_path.generic_u8string() );
    }

    JsonObject config = ( *config_json ).get_object();
    config.allow_omitted_members();

    // "tile_info" section must exist.
    if( !config.has_member( "tile_info" ) ) {
        config.throw_error( "\"tile_info\" missing" );
    }

    for( const JsonObject curr_info : config.get_array( "tile_info" ) ) {
        ts.tile_height = curr_info.get_int( "height" );
        ts.tile_width = curr_info.get_int( "width" );
        ts.max_tile_extent = half_open_rectangle<point>( point::zero, { ts.tile_width, ts.tile_height } );
        ts.zlevel_height = curr_info.get_int( "zlevel_height", 0 );
        ts.tile_isometric = curr_info.get_bool( "iso", false );
        ts.tile_pixelscale = curr_info.get_float( "pixelscale", 1.0f );
        ts.prevent_occlusion_min_dist = curr_info.get_float( "retract_dist_min", -1.0f );
        ts.prevent_occlusion_max_dist = curr_info.get_float( "retract_dist_max", 0.0f );
    }

    if( precheck ) {
        config.allow_omitted_members();
        return;
    }

    ts.clear();

    // Load tile information if available.
    offset = 0;
    load_internal( config, tileset_root, img_path, pump_events );

    // Load mod tilesets if available
    for( const mod_tileset &mts : all_mod_tilesets ) {
        // Set sprite_id offset to separate from other tilesets.
        sprite_id_offset = offset;
        tileset_root = mts.get_base_path();
        json_path = mts.get_full_path();

        if( !mts.is_compatible( tileset_id ) ) {
            dbg( D_ERROR ) << "Mod tileset in \"" << json_path << "\" is not compatible with \""
                           << tileset_id << "\".";
            continue;
        }
        dbg( D_INFO ) << "Attempting to Load JSON file " << json_path;
        std::optional<JsonValue> mod_config_json_opt = json_loader::from_path_opt( json_path );

        if( !mod_config_json_opt.has_value() ) {
            throw std::runtime_error( std::string( "Failed to open tile info json: " ) +
                                      json_path.generic_u8string() );
        }

        JsonValue &mod_config_json = *mod_config_json_opt;

        const auto mark_visited = []( const JsonObject & jobj ) {
            // These fields have been visited in load_mod_tileset
            jobj.get_string_array( "compatibility" );
        };

        int num_in_file = 1;
        if( mod_config_json.test_array() ) {
            for( const JsonObject mod_config : mod_config_json.get_array() ) {
                if( mod_config.get_string( "type" ) == "mod_tileset" ) {
                    mark_visited( mod_config );
                    if( num_in_file == mts.num_in_file() ) {
                        // visit this if it exists, it's used elsewhere
                        if( mod_config.has_member( "compatibility" ) ) {
                            mod_config.get_member( "compatibility" );
                        }
                        load_internal( mod_config, tileset_root, img_path, pump_events );
                        break;
                    }
                    num_in_file++;
                }
            }
        } else {
            JsonObject mod_config = mod_config_json.get_object();
            mark_visited( mod_config );
            load_internal( mod_config, tileset_root, img_path, pump_events );
        }
    }

    // loop through all tile ids and eliminate empty/invalid things
    for( auto it = ts.tile_ids.begin(); it != ts.tile_ids.end(); ) {
        // second is the tile_type describing that id
        tile_type &td = it->second;
        process_variations_after_loading( td.fg );
        process_variations_after_loading( td.bg );
        // All tiles need at least foreground or background data, otherwise they are useless.
        if( td.bg.empty() && td.fg.empty() ) {
            dbg( D_ERROR ) << "tile " << it->first << " has no (valid) foreground nor background";
            ts.tile_ids.erase( it++ );
        } else {
            ++it;
        }
    }

    if( !ts.find_tile_type( terrain ? "unknown_terrain" : "unknown" ) ) {
        dbg( D_ERROR ) << "The tileset you're using has no '" << ( terrain ? "unknown_terrain" : "unknown" )
                       << "' tile defined!";
    }
    ensure_default_item_highlight();

    ts.tileset_id = tileset_id;

    // set up layering data
    if( has_layering ) {
        JsonValue layering_json = json_loader::from_path( layering_path );
        JsonObject layer_config = layering_json.get_object();
        layer_config.allow_omitted_members();

        // "variants" section must exist.
        if( !layer_config.has_member( "variants" ) ) {
            layer_config.throw_error( "\"variants\" missing" );
        }

        load_layers( layer_config );
    }

}

void tileset_cache::loader::load_internal( const JsonObject &config,
        const cata_path &tileset_root,
        const cata_path &img_path, const bool pump_events )
{
    if( config.has_array( "tiles-new" ) ) {
        // new system, several entries
        // When loading multiple tileset images this defines where
        // the tiles from the most recently loaded image start from.
        for( const JsonObject tile_part_def : config.get_array( "tiles-new" ) ) {
            const cata_path tileset_image_path = tileset_root / tile_part_def.get_string( "file" );
            R = -1;
            G = -1;
            B = -1;
            if( tile_part_def.has_object( "transparency" ) ) {
                JsonObject tra = tile_part_def.get_object( "transparency" );
                R = tra.get_int( "R" );
                G = tra.get_int( "G" );
                B = tra.get_int( "B" );
            }
            sprite_width = tile_part_def.get_int( "sprite_width", ts.tile_width );
            sprite_height = tile_part_def.get_int( "sprite_height", ts.tile_height );
            // Now load the tile definitions for the loaded tileset image.
            sprite_offset.x = tile_part_def.get_int( "sprite_offset_x", 0 );
            sprite_offset.y = tile_part_def.get_int( "sprite_offset_y", 0 );
            sprite_offset_retracted.x = tile_part_def.get_int( "sprite_offset_x_retracted", sprite_offset.x );
            sprite_offset_retracted.y = tile_part_def.get_int( "sprite_offset_y_retracted", sprite_offset.y );
            sprite_pixelscale = tile_part_def.get_float( "pixelscale", 1.0 );
            // Update maximum tile extent
            ts.max_tile_extent = half_open_rectangle<point> {
                {
                    std::min( ts.max_tile_extent.p_min.x,
                              std::min( sprite_offset.x, sprite_offset_retracted.x ) ),
                    std::min( ts.max_tile_extent.p_min.y,
                              std::min( sprite_offset.y, sprite_offset_retracted.y ) ),
                }, {
                    std::max( ts.max_tile_extent.p_max.x,
                              sprite_width + std::max( sprite_offset.x, sprite_offset_retracted.x ) ),
                    std::max( ts.max_tile_extent.p_max.y,
                              sprite_height + std::max( sprite_offset.y, sprite_offset_retracted.y ) ),
                }
            };
            // First load the tileset image to get the number of available tiles.
            dbg( D_INFO ) << "Attempting to Load Tileset file " << tileset_image_path;
            load_tileset( tileset_image_path, pump_events );
            load_tilejson_from_file( tile_part_def );
            if( tile_part_def.has_member( "ascii" ) ) {
                load_ascii( tile_part_def );
            }
            // Make sure the tile definitions of the next tileset image don't
            // override the current ones.
            offset += size;
            if( pump_events ) {
                inp_mngr.pump_events();
            }
        }
    } else {
        sprite_width = ts.tile_width;
        sprite_height = ts.tile_height;
        sprite_offset = point::zero;
        sprite_offset_retracted = point::zero;
        sprite_pixelscale = 1.0;
        R = -1;
        G = -1;
        B = -1;
        // old system, no tile file path entry, only one array of tiles
        dbg( D_INFO ) << "Attempting to Load Tileset file " << img_path;
        load_tileset( img_path, pump_events );
        load_tilejson_from_file( config );
        offset = size;
    }

    // allows a tileset to override the order of mutation images being applied to a character
    if( config.has_array( "overlay_ordering" ) ) {
        load_overlay_ordering_into_array( config, tileset_mutation_overlay_ordering );
    }

    // offset should be the total number of sprites loaded from every tileset image
    // eliminate any sprite references that are too high to exist
    // also eliminate negative sprite references
}

void tileset_cache::loader::load_layers( const JsonObject &config )
{
    for( const JsonObject item : config.get_array( "variants" ) ) {
        if( item.has_member( "context" ) && ( item.has_array( "item_variants" ) ||
                                              item.has_array( "field_variants" ) ) ) {

            std::string context;
            std::set<std::string> flags;
            std::string append_suffix;
            furn_str_id furn_exists;
            ter_str_id ter_exists;
            if( item.has_string( "context" ) ) {
                context = item.get_string( "context" );
                furn_exists = furn_str_id( context );
                ter_exists = ter_str_id( context );
                if( !furn_exists.is_valid() && !ter_exists.is_valid() ) {
#if defined(ENABLE_FP3D)
                    // During title loading, furniture/terrain ids aren't yet
                    // registered. Full validation happens during world loading.
                    if( !main_menu_tileset_preload_in_progress() ) {
#endif
                        debugmsg( "Layering data: %s not a valid furniture/terrain object", context );
#if defined(ENABLE_FP3D)
                    }
#endif
                }
            }
            //currently, only one flag can be defined, and must be in an array
            else if( item.has_array( "context" ) ) {
                context = item.get_array( "context" ).next_value().get_string();
            }

            if( item.has_string( "append_variants" ) ) {
                append_suffix = item.get_string( "append_variants" );
                if( append_suffix.empty() ) {
                    config.throw_error( "append_variants cannot be empty string" );
                }
            }
            std::vector<layer_context_sprites> item_layers;
            std::vector<layer_context_sprites> field_layers;
            if( item.has_array( "item_variants" ) ) {
                for( const JsonObject vars : item.get_array( "item_variants" ) ) {
                    if( vars.has_member( "item" ) && vars.has_member( "layer" ) ) {
                        layer_context_sprites lcs;
                        lcs.id = vars.get_string( "item" );

                        lcs.layer = vars.get_int( "layer" );
                        point offset;
                        if( vars.has_member( "offset_x" ) ) {
                            offset.x = vars.get_int( "offset_x" );
                        }
                        if( vars.has_member( "offset_y" ) ) {
                            offset.y = vars.get_int( "offset_y" );
                        }
                        lcs.offset = offset;
                        lcs.append_suffix = append_suffix;

                        int total_weight = 0;
                        if( vars.has_array( "sprite" ) ) {
                            for( const JsonObject sprites : vars.get_array( "sprite" ) ) {
                                std::string id = sprites.get_string( "id" );
                                int weight = sprites.get_int( "weight", 1 );
                                lcs.sprite.emplace( id, weight );
                                total_weight += weight;
                            }
                        } else {
                            //default if unprovided = item name
                            lcs.sprite.emplace( lcs.id, 1 );
                            total_weight = 1;
                        }
                        lcs.total_weight = total_weight;
                        item_layers.push_back( lcs );
                    } else {
                        config.throw_error( "items configured incorrectly" );
                    }
                }
                // sort them based on layering so we can draw them correctly
                std::sort( item_layers.begin(), item_layers.end(), []( const layer_context_sprites & a,
                const layer_context_sprites & b ) {
                    return a.layer < b.layer;
                } );
                ts.item_layer_data.emplace( context, item_layers );
            }
            if( item.has_array( "field_variants" ) ) {
                for( const JsonObject vars : item.get_array( "field_variants" ) ) {
                    if( vars.has_member( "field" ) && vars.has_array( "sprite" ) ) {
                        layer_context_sprites lcs;
                        lcs.id = vars.get_string( "field" );
                        point offset;
                        if( vars.has_member( "offset_x" ) ) {
                            offset.x = vars.get_int( "offset_x" );
                        }
                        if( vars.has_member( "offset_y" ) ) {
                            offset.y = vars.get_int( "offset_y" );
                        }
                        lcs.offset = offset;

                        int total_weight = 0;
                        for( const JsonObject sprites : vars.get_array( "sprite" ) ) {
                            std::string id = sprites.get_string( "id" );
                            int weight = sprites.get_int( "weight", 1 );
                            lcs.sprite.emplace( id, weight );

                            total_weight += weight;
                        }
                        lcs.total_weight = total_weight;
                        field_layers.push_back( lcs );
                    } else {
                        config.throw_error( "fields configured incorrectly" );
                    }
                }
                ts.field_layer_data.emplace( context, field_layers );
            }
        } else {
            config.throw_error( "layering configured incorrectly" );
        }
    }

}

void tileset_cache::loader::process_variations_after_loading(
    weighted_int_list<std::vector<int>> &vs ) const
{
    // loop through all of the variations
    for( auto &v : vs ) {
        // in a given variation, erase any invalid sprite ids
        v.obj.erase(
            std::remove_if(
                v.obj.begin(),
                v.obj.end(),
        [&]( int id ) {
            return id >= offset || id < 0;
        } ),
        v.obj.end()
        );
    }
    // erase any variations with no valid sprite ids left
    vs.erase(
        std::remove_if(
            vs.begin(),
            vs.end(),
    [&]( const weighted_object<int, std::vector<int>> &o ) {
        return o.obj.empty();
    }
        ),
    vs.end()
    );
    // populate the bookkeeping table used for selecting sprite variations
    vs.precalc();
}

void tileset_cache::loader::add_ascii_subtile( tile_type &curr_tile, const std::string &t_id,
        int sprite_id, const std::string &s_id )
{
    const std::string m_id = t_id + "_" + s_id;
    tile_type curr_subtile;
    curr_subtile.fg.add( std::vector<int>( {sprite_id} ), 1 );
    curr_subtile.rotates = true;
    curr_tile.available_subtiles.push_back( s_id );
    ts.create_tile_type( m_id, std::move( curr_subtile ) );
}

void tileset_cache::loader::load_ascii( const JsonObject &config )
{
    if( !config.has_member( "ascii" ) ) {
        config.throw_error( "\"ascii\" section missing" );
    }
    for( const JsonObject entry : config.get_array( "ascii" ) ) {
        load_ascii_set( entry );
    }
}

void tileset_cache::loader::load_ascii_set( const JsonObject &entry )
{
    // tile for ASCII char 0 is at `in_image_offset`,
    // the other ASCII chars follow from there.
    const int in_image_offset = entry.get_int( "offset" );
    if( in_image_offset >= size ) {
        entry.throw_error_at( "offset", "invalid offset (out of range)" );
    }
    // color, of the ASCII char. Can be -1 to indicate all/default colors.
    int FG = -1;
    const std::string scolor = entry.get_string( "color", "DEFAULT" );
    if( scolor == "BLACK" ) {
        FG = catacurses::black;
    } else if( scolor == "RED" ) {
        FG = catacurses::red;
    } else if( scolor == "GREEN" ) {
        FG = catacurses::green;
    } else if( scolor == "YELLOW" ) {
        FG = catacurses::yellow;
    } else if( scolor == "BLUE" ) {
        FG = catacurses::blue;
    } else if( scolor == "MAGENTA" ) {
        FG = catacurses::magenta;
    } else if( scolor == "CYAN" ) {
        FG = catacurses::cyan;
    } else if( scolor == "WHITE" ) {
        FG = catacurses::white;
    } else if( scolor == "DEFAULT" ) {
        FG = -1;
    } else {
        entry.throw_error_at( "color", "invalid color for ASCII" );
    }
    // Add an offset for bold colors (ncurses has this bold attribute,
    // this mimics it). bold does not apply to default color.
    if( FG != -1 && entry.get_bool( "bold", false ) ) {
        FG += 8;
    }
    const int base_offset = offset + in_image_offset;
    // Finally load all 256 ASCII chars (actually extended ASCII)
    for( int ascii_char = 0; ascii_char < 256; ascii_char++ ) {
        const int index_in_image = ascii_char + in_image_offset;
        if( index_in_image < 0 || index_in_image >= size ) {
            // Out of range is ignored for now.
            continue;
        }
        const std::string id = get_ascii_tile_id( ascii_char, FG, -1 );
        tile_type curr_tile;
        curr_tile.offset = sprite_offset;
        curr_tile.offset_retracted = sprite_offset_retracted;
        curr_tile.pixelscale = sprite_pixelscale;
        auto &sprites = *curr_tile.fg.add( std::vector<int>( {index_in_image + offset} ), 1 );
        switch( ascii_char ) {
            // box bottom/top side (horizontal line)
            case LINE_OXOX_C:
                sprites[0] = 205 + base_offset;
                break;
            // box left/right side (vertical line)
            case LINE_XOXO_C:
                sprites[0] = 186 + base_offset;
                break;
            // box top left
            case LINE_OXXO_C:
                sprites[0] = 201 + base_offset;
                break;
            // box top right
            case LINE_OOXX_C:
                sprites[0] = 187 + base_offset;
                break;
            // box bottom right
            case LINE_XOOX_C:
                sprites[0] = 188 + base_offset;
                break;
            // box bottom left
            case LINE_XXOO_C:
                sprites[0] = 200 + base_offset;
                break;
            // box bottom north T (left, right, up)
            case LINE_XXOX_C:
                sprites[0] = 202 + base_offset;
                break;
            // box bottom east T (up, right, down)
            case LINE_XXXO_C:
                sprites[0] = 208 + base_offset;
                break;
            // box bottom south T (left, right, down)
            case LINE_OXXX_C:
                sprites[0] = 203 + base_offset;
                break;
            // box X (left down up right)
            case LINE_XXXX_C:
                sprites[0] = 206 + base_offset;
                break;
            // box bottom east T (left, down, up)
            case LINE_XOXX_C:
                sprites[0] = 184 + base_offset;
                break;
        }
        if( ascii_char == LINE_XOXO_C || ascii_char == LINE_OXOX_C ) {
            curr_tile.rotates = false;
            curr_tile.multitile = true;
            add_ascii_subtile( curr_tile, id, 206 + base_offset, "center" );
            add_ascii_subtile( curr_tile, id, 201 + base_offset, "corner" );
            add_ascii_subtile( curr_tile, id, 186 + base_offset, "edge" );
            add_ascii_subtile( curr_tile, id, 203 + base_offset, "t_connection" );
            add_ascii_subtile( curr_tile, id, 210 + base_offset, "end_piece" );
            add_ascii_subtile( curr_tile, id, 219 + base_offset, "unconnected" );
        }
        ts.create_tile_type( id, std::move( curr_tile ) );
    }
}

void tileset_cache::loader::load_tilejson_from_file( const JsonObject &config )
{
    if( !config.has_member( "tiles" ) ) {
        config.throw_error( "\"tiles\" section missing" );
    }

    for( const JsonObject entry : config.get_array( "tiles" ) ) {
        std::vector<std::string> ids;
        if( entry.has_string( "id" ) ) {
            ids.push_back( entry.get_string( "id" ) );
        } else if( entry.has_array( "id" ) ) {
            ids = entry.get_string_array( "id" );
        }
        for( const std::string &t_id : ids ) {
            tile_type &curr_tile = load_tile( entry, t_id );
            curr_tile.offset = sprite_offset;
            curr_tile.offset_retracted = sprite_offset_retracted;
            curr_tile.pixelscale = sprite_pixelscale;
            bool t_multi = entry.get_bool( "multitile", false );
            bool t_rota = entry.get_bool( "rotates", t_multi );
            int t_h3d = entry.get_int( "height_3d", 0 );
            if( t_multi ) {
                // fetch additional tiles
                for( const JsonObject subentry : entry.get_array( "additional_tiles" ) ) {
                    const std::string s_id = subentry.get_string( "id" );
                    const std::string m_id = str_cat( t_id, "_", s_id );
                    tile_type &curr_subtile = load_tile( subentry, m_id );
                    curr_subtile.offset = sprite_offset;
                    curr_subtile.offset_retracted = sprite_offset_retracted;
                    curr_subtile.pixelscale = sprite_pixelscale;
                    curr_subtile.rotates = true;
                    curr_subtile.height_3d = t_h3d;
                    curr_subtile.animated = subentry.get_bool( "animated", false );
                    curr_tile.available_subtiles.push_back( s_id );
                }
            } else if( entry.has_array( "additional_tiles" ) ) {
                try {
                    entry.throw_error( "Additional tiles defined, but 'multitile' is not true." );
                } catch( const JsonError &err ) {
                    debugmsg( "(json-error)\n%s", err.what() );
                }
            }
            // write the information of the base tile to curr_tile
            curr_tile.multitile = t_multi;
            curr_tile.rotates = t_rota;
            curr_tile.height_3d = t_h3d;
            curr_tile.animated = entry.get_bool( "animated", false );
        }
    }
    dbg( D_INFO ) << "Tile Width: " << ts.tile_width << " Tile Height: " << ts.tile_height <<
                  " Tile Definitions: " << ts.tile_ids.size();
}

/**
 * Load a tile definition and add it to the @ref tileset::tile_ids map.
 * All loaded tiles go into one vector (@ref tileset::tile_values), their index in it is their id.
 * The JSON data (loaded here) contains tile ids relative to the associated image.
 * They are translated into global ids by adding the @p offset, which is the number of
 * previously loaded tiles (excluding the tiles from the associated image).
 * @param id The id of the new tile definition (which is the key in @ref tileset::tile_ids).
 * Any existing definition of the same id is overridden.
 * @return A reference to the loaded tile inside the @ref tileset::tile_ids map.
 */
tile_type &tileset_cache::loader::load_tile( const JsonObject &entry, const std::string &id )
{
    if( ts.find_tile_type( id ) ) {
        ts.duplicate_ids.insert( id );
    }
    tile_type curr_subtile;

    load_tile_spritelists( entry, curr_subtile.fg, "fg" );
    load_tile_spritelists( entry, curr_subtile.bg, "bg" );

    return ts.create_tile_type( id, std::move( curr_subtile ) );
}

void tileset_cache::loader::load_tile_spritelists( const JsonObject &entry,
        weighted_int_list<std::vector<int>> &vs,
        std::string_view objname ) const
{
    // json array indicates rotations or variations
    if( entry.has_array( objname ) ) {
        JsonArray g_array = entry.get_array( objname );
        // int elements of array indicates rotations
        // create one variation, populate sprite_ids with list of ints
        if( g_array.test_int() ) {
            std::vector<int> v;
            for( const int entry : g_array ) {
                const int sprite_id = entry + sprite_id_offset;
                if( sprite_id >= 0 ) {
                    v.push_back( sprite_id );
                }
            }
            vs.add( v, 1 );
        }
        // object elements of array indicates variations
        // create one variation per object
        else if( g_array.test_object() ) {
            for( const JsonObject vo : g_array ) {
                std::vector<int> v;
                int weight = vo.get_int( "weight" );
                // negative weight is invalid
                if( weight < 0 ) {
                    vo.throw_error_at( objname, "Invalid weight for sprite variation (<0)" );
                }
                // int sprite means one sprite
                if( vo.has_int( "sprite" ) ) {
                    const int sprite_id = vo.get_int( "sprite" ) + sprite_id_offset;
                    if( sprite_id >= 0 ) {
                        v.push_back( sprite_id );
                    }
                }
                // array sprite means rotations
                else if( vo.has_array( "sprite" ) ) {
                    for( const int entry : vo.get_array( "sprite" ) ) {
                        const int sprite_id = entry + sprite_id_offset;
                        if( sprite_id >= 0 ) {
                            v.push_back( sprite_id );
                        }
                    }
                }
                if( v.size() != 1 &&
                    v.size() != 2 &&
                    v.size() != 4 ) {
                    vo.throw_error_at( objname, "Invalid number of sprites (not 1, 2, or 4)" );
                }
                vs.add( v, weight );
            }
        }
    }
    // json int indicates a single sprite id
    else if( entry.has_int( objname ) && entry.get_int( objname ) >= 0 ) {
        vs.add( std::vector<int>( {entry.get_int( objname ) + sprite_id_offset} ), 1 );
    }
}

static std::map<tripoint_bub_ms, int> display_npc_attack_potential()
{
    avatar &you = get_avatar();
    npc avatar_as_npc;
    std::ostringstream os;
    JsonOut jsout( os );
    jsout.write( you );
    JsonValue jsin = json_loader::from_string( os.str() );
    jsin.read( avatar_as_npc );
    avatar_as_npc.regen_ai_cache();
    avatar_as_npc.evaluate_best_attack( nullptr );
    std::map<tripoint_bub_ms, int> effectiveness_map;
    std::vector<npc_attack_rating> effectiveness =
        avatar_as_npc.get_current_attack()->all_evaluations( avatar_as_npc, nullptr );
    for( const npc_attack_rating &effectiveness_at_point : effectiveness ) {
        if( !effectiveness_at_point.value() ) {
            continue;
        }
        effectiveness_map[effectiveness_at_point.target()] = *effectiveness_at_point.value();
    }
    return effectiveness_map;
}

#if defined(ENABLE_FP3D)
static uint64_t next_weather_frame = 0;
static uint64_t next_water_frame = 0;
static const texture *lit_sprite( const tileset &tiles, int index, lit_level light, bool night_vision );

namespace
{
// Keep the original water tile (including its shoreline). Blending a small
// fraction of a decorative bed over it is equivalent to reducing the opacity
// of the surface over that bed, without looking into a hidden lower storey.
class pixel_water
{
    public:
        pixel_water( const tileset &tiles, int w, int h, bool iso ) :
            tiles( tiles ), width( w ), height( h ), iso( iso ), tick( SDL_GetTicks() / 80 ) {}

        void add( const SDL_Renderer_Ptr &renderer, const ter_t &terrain, const point_abs_ms &pos,
                  point origin, lit_level light, bool night_vision, ImDrawList *peer = nullptr ) {
            const std::string &id = terrain.id.str();
            const std::string &liquid = terrain.liquid_source_item_id.str();
            if( terrain.has_flag( ter_furn_flag::TFLAG_WATER_CUBE ) ||
                ( liquid != "water" && liquid != "salt_water" && liquid != "water_murky" ) ||
                id.find( "_bed" ) != std::string::npos || id == "t_bulkhead_roof" ) {
                return;
            }
            const bool deep = terrain.has_flag( ter_furn_flag::TFLAG_DEEP_WATER );
            const bool fast = terrain.has_flag( ter_furn_flag::TFLAG_CURRENT ) || id == "t_swater_surf";
            const bool pool = id.find( "t_water_pool" ) == 0;
            const bool murky = liquid == "water_murky";
            const uint32_t seed = fp3d_pixel_effects::mix( uint32_t( pos.x() ) * 73856093u ^
                                  uint32_t( pos.y() ) * 19349663u );
            const float fade = light == lit_level::LOW ? .36f : 1.f;
            const float bed_alpha = ( murky ? .055f : deep ? .075f : .17f ) * fade;
            const int h = iso ? width / 2 : height;
            origin.y += height - h;
            if( !iso ) {
                const tile_type *bed = pool ? floor : deep ? rock : sand;
                if( !bed ) {
                    bed = dirt;
                }
                const auto *indices = bed ? bed->fg.pick( seed & 0x7fffffff ) : nullptr;
                if( indices && !indices->empty() ) {
                    const texture *image = lit_sprite( tiles, indices->front(), light, night_vision );
                    if( image ) {
                        const float x = origin.x;
                        const float y = origin.y;
                        if( peer ) {
                            image->draw_water_bed( *peer, origin, width, h, bed_alpha );
                        } else {
                            image->render_quad( renderer, {{ { x, y }, { x + width, y },
                                    { x + width, y + h }, { x, y + h } }}, bed_alpha );
                        }
                    }
                }
            }
            // Integer steps in a 32-unit tile. Clip each strip at the bank.
            const auto strip = [&]( int x, int y, int length, SDL_FColor color ) {
                const int inset = iso ? std::abs( y - 16 ) + 1 : 0;
                const int x0 = std::max( inset, x );
                const int x1 = std::min( 32 - inset, x + length );
                if( x0 >= x1 ) {
                    return;
                }
                const float left = origin.x + x0 * width / 32;
                const float right = origin.x + std::max( x0 * width / 32 + 1, x1 * width / 32 );
                const float top = origin.y + y * h / 32;
                const float bottom = top + std::max( 1, h / 32 );
                if( peer ) {
                    peer->AddRectFilled( { left, top }, { right, bottom },
                                         ImGui::ColorConvertFloat4ToU32( { color.r, color.g, color.b, color.a } ) );
                    return;
                }
                const int i = vertices.size();
                vertices.push_back( { { left, top }, color, {} } );
                vertices.push_back( { { right, top }, color, {} } );
                vertices.push_back( { { right, bottom }, color, {} } );
                vertices.push_back( { { left, bottom }, color, {} } );
                elements.insert( elements.end(), { i, i + 1, i + 2, i, i + 2, i + 3 } );
            };
            if( !deep && !pool && width >= 16 ) {
                // Stationary pebbles give the passing glints a reference point.
                const int x = 5 + seed % 21;
                const int y = 7 + ( seed >> 8 ) % 18;
                strip( x, y, 4, { .08f, .14f, .14f, bed_alpha } );
                strip( x + 1, y - 1, 2, { .87f, .82f, .58f, bed_alpha } );
            }
            const int bands = width < 16 ? 1 : 2;
            for( int lane = 0; lane < bands; ++lane ) {
                // Adjacent tiles sample the same travelling wave front. The
                // absolute coordinates keep it anchored while the camera pans.
                const uint32_t row = fp3d_pixel_effects::mix( uint32_t( pos.y() ) * 2 + lane );
                const uint32_t shift = row + ( fast ? tick * ( 5 + row % 4 ) / 4 : tick / ( 2 + row % 2 ) );
                const uint32_t cell = uint32_t( pos.x() ) - ( shift >> 5 );
                for( int prev = 0; prev <= 1; ++prev ) {
                    const uint32_t wave = fp3d_pixel_effects::mix( ( cell - prev ) * 2654435761u ^ row );
                    const int x = int( shift & 31 ) - 32 * prev + int( ( wave >> 12 ) % 11 );
                    const int y = 5 + lane * 15 + ( wave & 7 );
                    const int len = 3 + ( wave >> 8 ) % 8;
                    const float pulse = std::abs( int( ( tick + wave ) % 48 ) - 24 ) / 24.f;
                    const float alpha = fade * ( fast ? .48f : .34f ) * ( .2f + .8f * pulse );
                    const SDL_FColor shine = night_vision ? SDL_FColor{ .6f, 1.f, .6f, alpha } :
                                             SDL_FColor{ .76f, .96f, 1.f, alpha };
                    strip( x, y + 1, len + 3, { .025f, .13f, .22f, alpha * .52f } );
                    strip( x + 1, y, len, shine );
                    strip( x + len + 1, y + ( ( wave & 32 ) ? -1 : 1 ), 2 + ( wave >> 16 ) % 4, shine );
                    if( fast && ( wave & 64 ) ) {
                        strip( x + len + 7, y - 1, 2, shine );
                    }
                }
            }
            active = true;
        }

        void flush( SDL_Renderer *renderer ) {
            if( elements.empty() ) {
                return;
            }
            SDL_BlendMode old = SDL_BLENDMODE_NONE;
            SDL_GetRenderDrawBlendMode( renderer, &old );
            SDL_SetRenderDrawBlendMode( renderer, SDL_BLENDMODE_BLEND );
            SDL_RenderGeometry( renderer, nullptr, vertices.data(), vertices.size(),
                                elements.data(), elements.size() );
            SDL_SetRenderDrawBlendMode( renderer, old );
            vertices.clear();
            elements.clear();
        }

        uint64_t next_frame() const {
            return active ? ( tick + 1 ) * 80 : 0;
        }

    private:
        const tileset &tiles;
        int width, height;
        bool iso;
        uint64_t tick;
        bool active = false;
        const tile_type *sand = tiles.find_tile_type( "t_sand_center" );
        const tile_type *rock = tiles.find_tile_type( "t_rock_floor_center" );
        const tile_type *floor = tiles.find_tile_type( "t_floor_center" );
        const tile_type *dirt = tiles.find_tile_type( "t_dirt" );
        std::vector<SDL_Vertex> vertices;
        std::vector<int> elements;
};
} // namespace

static thread_local fp3d_debris::shifts shaking_doors;

bool cata_tiles::sprite_walk_redraw_due( uint64_t now ) const
{
    return ( next_water_frame && now >= next_water_frame ) ||
           ( next_wind_frame && now >= next_wind_frame ) ||
           ( next_weather_frame && now >= next_weather_frame ) ||
           ( sprite_walk_frame_active && now >= sprite_walk_frame && now - sprite_walk_frame >= 16 );
}
#endif

#if defined(ENABLE_FP3D)
static thread_local point dragged_sprite_pixels;
#endif

void cata_tiles::draw( const point &dest, const tripoint_bub_ms &center, int width, int height,
                       std::multimap<point, formatted_text> &overlay_strings,
                       color_block_overlay_container &color_blocks, const point &pixel_offset )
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

    map &here = get_map();
#if defined(ENABLE_FP3D)
    const auto eye_pos = here.get_abs( center );
    const scoped_crash_stage stage( "drawing map (ms)", eye_pos.x(), eye_pos.y(), eye_pos.z() );
    const bool skip_covered_map = fp3d_compositor::covers_map( eye_pos );
    const bool drawing_realtime_creatures = !skip_covered_map && !fp3d_compositor::view_3d() &&
                                            get_creature_tracker().continuous_projection();
    drawing_realtime_vehicles = drawing_realtime_creatures && !is_isometric();
#else
    constexpr bool skip_covered_map = false;
    constexpr bool drawing_realtime_creatures = false;
    constexpr bool title_demo = false;
#endif
#if defined(ENABLE_FP3D)
    const bool title_demo = is_native_menu_demo_worker();
    shaking_doors.clear();
    if( !skip_covered_map && !fp3d_compositor::view_3d() && !fp3d_debris::local.empty() ) {
        shaking_doors = fp3d_debris::prepare( fp3d_debris::local, fp3d_debris::clock::now(), tile_width,
                                             title_demo );
    }
    animate_sprite_steps = !skip_covered_map && !fp3d_compositor::view_3d() &&
                           ( title_demo || get_option<bool>( fp3d_sprite_walk::option ) );
    if( animate_sprite_steps ) {
        sprite_steps.begin_frame();
    } else {
        sprite_steps.reset();
    }
    animate_creature_steps = !skip_covered_map && !fp3d_compositor::view_3d() &&
                             ( title_demo || get_option<bool>( "FP3D_CREATURE_ANIMATION" ) ) &&
                             tileset_ptr && ( tileset_ptr->get_tileset_id() == "UNDEAD_PEOPLE_BASE" ||
                                              fp3d_creature_walk::is_ultica( tileset_ptr->get_tileset_id() ) );
    if( !animate_creature_steps ) {
        creature_steps.reset();
    }
    sprite_walk_frame = animate_sprite_steps || animate_creature_steps ||
                        get_option<bool>( "FP3D_CREATURE_ANIMATION" ) ? SDL_GetTicks() : 0;
    sprite_walk_frame_active = false;
    monster_sprites.clear();
    drawing_occupant = nullptr;
    drawing_monster = nullptr;
    monster_viewport = { dest.x, dest.y, width, height };
#endif
    if( !skip_covered_map ) {
        //set clipping to prevent drawing over stuff we shouldn't
        SDL_Rect clipRect = {dest.x, dest.y, width, height};
        printErrorIf( !SDL_SetRenderClipRect( renderer.get(), &clipRect ),
                      "SDL_SetRenderClipRect failed" );

        //fill render area with black to prevent artifacts where no new pixels are drawn
        geometry->rect( renderer, clipRect, SDL_Color() );
    }

    const point s = get_window_base_tile_counts( point( width, height ) );

    init_light();
    const visibility_variables &cache = here.get_visibility_variables_cache();

    o = is_isometric() ? center.xy().raw() : center.xy().raw() - point( POSX, POSY );

    const point previous_op = op;
    op = dest - pixel_offset;
    if( op != previous_op ) {
        set_draw_cache_dirty();
    }
    screentile_width = s.x;
    screentile_height = s.y;

    const int num_ranges = is_isometric() ? 1 + fov_3d_z_range : 1;
    std::vector<half_open_rectangle<point>> z_any_tile_range( num_ranges );
    for( int z = 0; z < num_ranges; ++z ) {
        z_any_tile_range[z] = get_window_any_tile_range( { width, height }, -z );
        if( pixel_offset != point::zero ) {
            // Include partially exposed tiles at both ends of the shifted viewport.
            const int col_scale = is_isometric() ? 2 : 1;
            const int row_scale = is_isometric() ? 4 : 1;
            const int row_size = is_isometric() ? tile_width : tile_height;
            z_any_tile_range[z].p_min += point(
                                            divide_round_down( pixel_offset.x * col_scale, tile_width ),
                                            divide_round_down( pixel_offset.y * row_scale, row_size ) );
            z_any_tile_range[z].p_max += point(
                                            -divide_round_down( -pixel_offset.x * col_scale, tile_width ),
                                            -divide_round_down( -pixel_offset.y * row_scale, row_size ) );
        }
    }
    const half_open_rectangle<point> &top_any_tile_range = z_any_tile_range[0];
    const half_open_rectangle<point> &bottom_any_tile_range = z_any_tile_range[num_ranges - 1];
    cata_assert( top_any_tile_range.p_min.x == bottom_any_tile_range.p_min.x );
    cata_assert( top_any_tile_range.p_max.x == bottom_any_tile_range.p_max.x );
    cata_assert( top_any_tile_range.p_min.y >= bottom_any_tile_range.p_min.y );
    cata_assert( top_any_tile_range.p_max.y >= bottom_any_tile_range.p_max.y );
    const int min_col = top_any_tile_range.p_min.x;
    const int max_col = top_any_tile_range.p_max.x;
    const int min_row = bottom_any_tile_range.p_min.y;
    const int max_row = top_any_tile_range.p_max.y;

    avatar &you = get_avatar();
    //limit the render area to maximum view range (121x121 square centered on player)
    const tripoint_bub_ms you_pos = you.pos_bub( here );
    const point min_visible( you_pos.x() % SEEX, you_pos.y() % SEEY );
    const point max_visible( ( you_pos.x() % SEEX ) + ( MAPSIZE - 1 ) * SEEX,
                             ( you_pos.y() % SEEY ) + ( MAPSIZE - 1 ) * SEEY );
    const int draw_min_z = std::max( you.posz() - fov_3d_z_range, -OVERMAP_DEPTH );

    const level_cache &ch = here.access_cache( center.z() );

    // Map memory should be at least the size of the view range
    // so that new tiles can be memorized, and at least the size of the display
    // since at farthest zoom displayed area may be bigger than view range.
    point min_mm_reg = min_visible;
    point max_mm_reg = max_visible;
    if( is_isometric() ) {
        std::optional<point> northmost = tile_to_player( { min_col, min_row } );
        if( !northmost.has_value() ) {
            northmost = tile_to_player( { min_col + 1, min_row } );
        }
        std::optional<point> southmost = tile_to_player( { max_col, max_row } );
        if( !southmost.has_value() ) {
            southmost = tile_to_player( { max_col - 1, max_row } );
        }
        std::optional<point> westmost = tile_to_player( { min_col, max_row } );
        if( !westmost.has_value() ) {
            westmost = tile_to_player( { min_col + 1, max_row } );
        }
        std::optional<point> eastmost = tile_to_player( { max_col, min_row } );
        if( !eastmost.has_value() ) {
            eastmost = tile_to_player( { max_col - 1, min_row } );
        }
        if( northmost.has_value() && southmost.has_value()
            && westmost.has_value() && eastmost.has_value() ) {
            min_mm_reg = point( std::min( min_mm_reg.x, westmost->x ),
                                std::min( min_mm_reg.y, northmost->y ) );
            max_mm_reg = point( std::max( max_mm_reg.x, eastmost->x ),
                                std::max( max_mm_reg.y, southmost->y ) );
        }
    } else {
        std::optional<point> northwest = tile_to_player( { min_col, min_row } );
        std::optional<point> southeast = tile_to_player( { max_col, max_row } );
        if( northwest.has_value() && southeast.has_value() ) {
            min_mm_reg = point( std::min( min_mm_reg.x, northwest->x ),
                                std::min( max_mm_reg.y, northwest->y ) );
            max_mm_reg = point( std::max( max_mm_reg.x, southeast->x ),
                                std::max( max_mm_reg.y, southeast->y ) );
        }
    }

    //invalidate draw_points_cache if viewport dimensions have changed
    point_rel_ms top_left( min_col, min_row );
    point_rel_ms bottom_right( max_col, max_row );
    if( top_left != here.prev_top_left || bottom_right != here.prev_bottom_right || o != here.prev_o ) {
        set_draw_cache_dirty();
    }
    here.prev_top_left = top_left;
    here.prev_bottom_right = bottom_right;
    here.prev_o = o;

    you.prepare_map_memory_region(
        here.get_abs( tripoint_bub_ms( min_mm_reg.x, min_mm_reg.y, center.z() ) ),
        here.get_abs( tripoint_bub_ms( max_mm_reg.x, max_mm_reg.y, center.z() ) )
    );

    //set up a default tile for the edges outside the render area
    visibility_type offscreen_type = visibility_type::HIDDEN;
    if( cache.u_is_boomered ) {
        offscreen_type = visibility_type::BOOMER_DARK;
    }

    //retrieve night vision goggle status once per draw
    auto vision_cache = you.get_vision_modes();
    nv_goggles_activated = vision_cache[NV_GOGGLES];

    // check that the creature for which we'll draw the visibility map is still alive at that point
    if( g->display_overlay_state( ACTION_DISPLAY_VISIBILITY ) &&
        g->displaying_visibility_creature ) {
        const Creature *creature = g->displaying_visibility_creature;
        const auto is_same_creature_predicate = [&creature]( const Creature & c ) {
            return creature == &c;
        };
        if( g->get_creature_if( is_same_creature_predicate ) == nullptr )  {
            g->displaying_visibility_creature = nullptr;
        }
    }
    const point half_tile( tile_width / 2, 0 );
    const point quarter_tile( tile_width / 4, tile_height / 4 );
    std::unordered_map<tripoint_bub_ms, std::vector<const Creature *>> realtime_creatures;
    if( drawing_realtime_creatures ) {
        for( const Creature &critter : g->all_creatures() ) {
            const auto pos = critter.pos_bub( here );
            const Character *ch = critter.as_character();
            if( pos.z() >= draw_min_z && pos.z() <= center.z() && !( ch && ch->is_mounted() ) ) {
                realtime_creatures[pos].push_back( &critter );
            }
        }
#if defined(ENABLE_FP3D)
        for( const auto &remote : fp3d_multiplayer::admission_server::visible_guests() ) {
            const auto p = remote.first->pos_bub( here );
            if( p.z() == center.z() && here.inbounds( p ) ) {
                realtime_creatures[p].push_back( remote.first );
            }
        }
#endif
        for( auto &entry : realtime_creatures ) {
            if( entry.second.size() > 1 ) {
                std::stable_sort( entry.second.begin(), entry.second.end(),
                []( const Creature *a, const Creature *b ) {
                    return a->realtime_tile_position()[1] < b->realtime_tile_position()[1];
                } );
            }
        }
    }
    const auto apply_visible = [&]( const tripoint_bub_ms & np, const level_cache & ch, map & here ) {
        return np.y() < min_visible.y || np.y() > max_visible.y ||
               np.x() < min_visible.x || np.x() > max_visible.x ||
               would_apply_vision_effects( here.get_visibility( ch.visibility_cache[np.x()][np.y()],
                                           cache ) );
    };
    std::map<tripoint_bub_ms, int> npc_attack_rating_map;
    int max_npc_effectiveness = 0;
    if( !skip_covered_map && g->display_overlay_state( ACTION_DISPLAY_NPC_ATTACK_POTENTIAL ) ) {
        npc_attack_rating_map = display_npc_attack_potential();
        for( const std::pair<const tripoint_bub_ms, int> &pair : npc_attack_rating_map ) {
            max_npc_effectiveness = std::max( pair.second, max_npc_effectiveness );
        }
    }

    if( !skip_covered_map && here.draw_points_cache_dirty ) {
        here.draw_points_cache_dirty = false;
        // overlay_strings and color_blocks are generated with draw_points and thus are cleared together
        auto &points = here.draw_points_cache;
        points.erase( points.begin(), points.lower_bound( draw_min_z ) );
        points.erase( points.upper_bound( center.z() ), points.end() );
        for( auto &layer : points ) {
            auto &rows = layer.second;
            rows.erase( rows.begin(), rows.lower_bound( min_row ) );
            rows.erase( rows.lower_bound( max_row ), rows.end() );
        }
        here.overlay_strings_cache.clear();
        here.color_blocks_cache = {};

        if( g->display_overlay_state( ACTION_DISPLAY_VEHICLE_AI ) ) {
            for( const wrapped_vehicle &elem : here.get_vehicles() ) {
                const vehicle &veh = *elem.v;
                const point_bub_ms veh_pos = veh.pos_bub( here ).xy();
                for( const auto &overlay_data : veh.get_debug_overlay_data() ) {
                    const point_bub_ms pt = veh_pos + std::get<0>( overlay_data );
                    const int color = std::get<1>( overlay_data );
                    const std::string &text = std::get<2>( overlay_data );
                    overlay_strings.emplace( player_to_screen( pt ),
                                             formatted_text( text, color,
                                                     text_alignment::left ) );
                }
            }
        }

        // Reuse row allocations and resolve map/cache lookups outside the tile loops.
        std::array<const level_cache *, OVERMAP_LAYERS> level_caches{};
        std::array<std::map<int, std::vector<tile_render_info>> *, OVERMAP_LAYERS> layer_rows{};
        for( int z = center.z(); z >= draw_min_z; --z ) {
            level_caches[z + OVERMAP_DEPTH] = &here.access_cache( z );
            layer_rows[z + OVERMAP_DEPTH] = &points[z];
        }
        const bool debug_scent = g->display_overlay_state( ACTION_DISPLAY_SCENT );
        const bool debug_scent_type = g->display_overlay_state( ACTION_DISPLAY_SCENT_TYPE );
        const bool debug_radiation = g->display_overlay_state( ACTION_DISPLAY_RADIATION );
        const bool debug_attack = g->display_overlay_state( ACTION_DISPLAY_NPC_ATTACK_POTENTIAL );
        const bool debug_temperature = g->display_overlay_state( ACTION_DISPLAY_TEMPERATURE );
        const bool debug_visibility = g->display_overlay_state( ACTION_DISPLAY_VISIBILITY );
        const bool debug_lighting = g->display_overlay_state( ACTION_DISPLAY_LIGHTING );
        const bool debug_transparency = g->display_overlay_state( ACTION_DISPLAY_TRANSPARENCY );

        creature_tracker &creatures = get_creature_tracker();
        for( int row = min_row; row < max_row; row ++ ) {
            std::array<std::vector<tile_render_info> *, OVERMAP_LAYERS> columns{};
            for( int z = center.z(); z >= draw_min_z; --z ) {
                auto &entries = ( *layer_rows[z + OVERMAP_DEPTH] )[row];
                entries.clear();
                entries.reserve( std::max( 0, max_col - min_col ) );
                columns[z + OVERMAP_DEPTH] = &entries;
            }
            for( int col = min_col; col < max_col; col ++ ) {
                const std::optional<point> temp = tile_to_player( { col, row } );
                if( !temp.has_value() ) {
                    continue;
                }
                for( int zlevel = center.z(); zlevel >= draw_min_z; zlevel -- ) {
                    // todo: conversion slightly simplified, a couple of calls already use pos as tripoint_bub_ms
                    const tripoint_bub_ms pos( point_bub_ms( temp.value() ), zlevel );
                    const tripoint_abs_ms pos_global = here.get_abs( pos );
                    const int &x = pos.x();
                    const int &y = pos.y();
                    const bool is_center_z = zlevel == center.z();
                    const level_cache &ch2 = *level_caches[zlevel + OVERMAP_DEPTH];
                    auto &entries = *columns[zlevel + OVERMAP_DEPTH];

                    // light level is used for choosing between grayscale filter and normal lit tiles.
                    lit_level ll;
                    // invisible to normal eyes
                    std::array<bool, 5> invisible;
                    invisible[0] = false;

                    if( y < min_visible.y || y > max_visible.y || x < min_visible.x || x > max_visible.x ) {
                        if( has_memory_at( pos_global ) ) {
                            ll = lit_level::MEMORIZED;
                            invisible[0] = true;
                        } else if( has_draw_override( pos ) ) {
                            ll = lit_level::DARK;
                            invisible[0] = true;
                        } else {
                            if( would_apply_vision_effects( offscreen_type ) ) {
                                entries.emplace_back( tile_render_info::common{ pos, 0},
                                        tile_render_info::vision_effect{ offscreen_type } );
                            }
                            break;
                        }
                    } else {
                        ll = ch2.visibility_cache[x][y];
                    }

                    if( is_center_z ) {
                        // Add scent value to the overlay_strings list for every visible tile when
                        // displaying scent
                        if( debug_scent && !invisible[0] ) {
                            const int scent_value = get_scent().get( pos );
                            if( scent_value > 0 ) {
                                here.overlay_strings_cache.emplace( player_to_screen( point_bub_ms( x, y ) ) + half_tile,
                                                                    formatted_text( std::to_string( scent_value ),
                                                                            8 + catacurses::yellow, direction::NORTH ) );
                            }
                        }

                        // Add scent type to the overlay_strings list for every visible tile when
                        // displaying scent
                        if( debug_scent_type && !invisible[0] ) {
                            const scenttype_id scent_type = get_scent().get_type( pos );
                            if( !scent_type.is_empty() ) {
                                here.overlay_strings_cache.emplace( player_to_screen( point_bub_ms( x, y ) ) + half_tile,
                                                                    formatted_text( scent_type.c_str(),
                                                                            8 + catacurses::yellow, direction::NORTH ) );
                            }
                        }

                        if( debug_radiation ) {
                            const auto rad_override = radiation_override.find( pos );
                            const bool rad_overridden = rad_override != radiation_override.end();
                            if( rad_overridden || !invisible[0] ) {
                                const int rad_value = rad_overridden ? rad_override->second :
                                                      here.get_radiation( pos );
                                catacurses::base_color col;
                                if( rad_value > 0 ) {
                                    col = catacurses::green;
                                } else {
                                    col = catacurses::cyan;
                                }
                                here.overlay_strings_cache.emplace( player_to_screen( point_bub_ms( x, y ) ) + half_tile,
                                                                    formatted_text( std::to_string( rad_value ),
                                                                            8 + col, direction::NORTH ) );
                            }
                        }

                        if( debug_attack ) {
                            if( npc_attack_rating_map.count( pos ) ) {
                                const int val = npc_attack_rating_map.at( pos );
                                short color;
                                if( val <= 0 ) {
                                    color = catacurses::red;
                                } else if( val == max_npc_effectiveness ) {
                                    color = catacurses::cyan;
                                } else {
                                    color = catacurses::white;
                                }
                                here.overlay_strings_cache.emplace( player_to_screen( point_bub_ms( x, y ) ) + half_tile,
                                                                    formatted_text( std::to_string( val ), color,
                                                                            direction::NORTH ) );
                            }
                        }

                        // Add temperature value to the overlay_strings list for every visible tile when
                        // displaying temperature
                        if( debug_temperature && !invisible[0] ) {
                            const units::temperature temp_value = get_weather().get_temperature( pos );
                            const float celsius_temp_value = units::to_celsius( temp_value );
                            short color;
                            const short bold = 8;
                            if( celsius_temp_value > 40 ) {
                                color = catacurses::red;
                            } else if( celsius_temp_value > 25 ) {
                                color = catacurses::yellow + bold;
                            } else if( celsius_temp_value > 10 ) {
                                color = catacurses::green + bold;
                            } else if( celsius_temp_value > 0 ) {
                                color = catacurses::white + bold;
                            } else if( celsius_temp_value > -10 ) {
                                color = catacurses::cyan + bold;
                            } else {
                                color = catacurses::blue + bold;
                            }

                            std::string temp_str;
                            if( get_option<std::string>( "USE_CELSIUS" ) == "celsius" ) {
                                temp_str = string_format( "%.0f", celsius_temp_value );
                            } else if( get_option<std::string>( "USE_CELSIUS" ) == "kelvin" ) {
                                temp_str = string_format( "%.0f", units::to_kelvin( temp_value ) );
                            } else {
                                temp_str = string_format( "%.0f", units::to_fahrenheit( temp_value ) );
                            }
                            here.overlay_strings_cache.emplace( player_to_screen( point_bub_ms( x, y ) ),
                                                                formatted_text( temp_str, color,
                                                                        text_alignment::left ) );
                        }

                        if( debug_visibility &&
                            g->displaying_visibility_creature && !invisible[0] ) {
                            const bool visibility = g->displaying_visibility_creature->sees( here, pos );

                            // color overlay.
                            SDL_Color block_color = visibility ? windowsPalette[catacurses::green] :
                                                    SDL_Color{ 192, 192, 192, 255 };
                            block_color.a = 100;
                            here.color_blocks_cache.first = SDL_BLENDMODE_BLEND;
                            here.color_blocks_cache.second.emplace( player_to_screen( point_bub_ms( x, y ) ), block_color );

                            // overlay string
                            std::string visibility_str = visibility ? "+" : "-";
                            here.overlay_strings_cache.emplace( player_to_screen( point_bub_ms( x, y ) ) + quarter_tile,
                                                                formatted_text( visibility_str, catacurses::black,
                                                                        direction::NORTH ) );
                        }

                        static std::vector<SDL_Color> lighting_colors;
                        // color hue in the range of [0..10], 0 being white,  10 being blue
                        auto draw_debug_tile = [&]( const int color_hue, const std::string & text ) {
                            if( lighting_colors.empty() ) {
                                SDL_Color white = { 255, 255, 255, 255 };
                                SDL_Color blue = { 0, 0, 255, 255 };
                                lighting_colors = color_linear_interpolate( white, blue, 9 );
                            }
                            point tile_pos = player_to_screen( point_bub_ms( x, y ) );

                            // color overlay
                            SDL_Color color = lighting_colors[std::min( std::max( 0, color_hue ), 10 )];
                            color.a = 100;
                            here.color_blocks_cache.first = SDL_BLENDMODE_BLEND;
                            here.color_blocks_cache.second.emplace( tile_pos, color );

                            // string overlay
                            here.overlay_strings_cache.emplace(
                                tile_pos + quarter_tile,
                                formatted_text( text, catacurses::black, direction::NORTH ) );
                        };

                        if( debug_lighting ) {
                            if( g->displaying_lighting_condition == 0 ) {
                                const float light = here.ambient_light_at( {x, y, center.z()} );
                                // note: lighting will be constrained in the [1.0, 11.0] range.
                                int intensity =
                                    static_cast<int>( std::max( 1.0, LIGHT_AMBIENT_LIT - light + 1.0 ) ) - 1;
                                draw_debug_tile( intensity, string_format( "%.1f", light ) );
                            }
                        }

                        if( debug_transparency ) {
                            const float tr = here.light_transparency( tripoint_bub_ms{x, y, center.z()} );
                            int intensity =  tr <= LIGHT_TRANSPARENCY_SOLID ? 10 :  static_cast<int>
                                             ( ( tr - LIGHT_TRANSPARENCY_OPEN_AIR ) * 8 );
                            draw_debug_tile( intensity, string_format( "%.2f", tr ) );
                        }
                    }

                    if( !invisible[0] ) {
                        const visibility_type vis_type = here.get_visibility( ll, cache );
                        if( would_apply_vision_effects( vis_type ) ) {
                            const auto show_in_darkness = [&]( const Creature *critter ) {
                                return critter && ( critter->has_flag( mon_flag_ALWAYS_VISIBLE ) ||
                                                    you.sees_with_specials( *critter ) );
                            };
                            const auto has_visible_actor = [&] {
                                if( !drawing_realtime_creatures ) {
                                    return show_in_darkness( creatures.creature_at( pos, true ) );
                                }
                                const auto occupants = realtime_creatures.find( pos );
                                return occupants != realtime_creatures.end() &&
                                       std::any_of( occupants->second.begin(), occupants->second.end(), show_in_darkness );
                            };
                            if( has_draw_override( pos ) || has_memory_at( pos_global ) || has_visible_actor() ) {
                                invisible[0] = true;
                            } else {
                                entries.emplace_back( tile_render_info::common{ pos, 0},
                                        tile_render_info::vision_effect{ vis_type } );
                                break;
                            }
                        }
                    }
                    for( int i = 0; i < 4; i++ ) {
                        const tripoint_bub_ms np = pos + neighborhood[i];
                        invisible[1 + i] = apply_visible( np, ch2, here );
                    }

                    entries.emplace_back( tile_render_info::common{ pos, 0},
                            tile_render_info::sprite{ ll, invisible } );
                    // Stop building draw points below when floor reached
                    if( here.dont_draw_lower_floor( pos ) ) {
                        break;
                    }
                }
            }
        }
    }
    if( !skip_covered_map ) {
        overlay_strings = here.overlay_strings_cache;
        color_blocks = here.color_blocks_cache;
    } else {
        overlay_strings.clear();
        color_blocks.second.clear();
    }
    // Multiplayer names and speech bubbles share the HUD layout on both peers.
    // List all layers for a single z-level
    const std::array<decltype( &cata_tiles::draw_furniture ), 11> drawing_layers = {{
            &cata_tiles::draw_terrain, &cata_tiles::draw_furniture, &cata_tiles::draw_graffiti, &cata_tiles::draw_trap, &cata_tiles::draw_part_con,
            &cata_tiles::draw_field_or_item,
            &cata_tiles::draw_vpart_no_roof, &cata_tiles::draw_vpart_roof,
            &cata_tiles::draw_critter_at, &cata_tiles::draw_zone_mark,
            &cata_tiles::draw_zombie_revival_indicators
        }
    };

    // Skip drawing shadow of critters above if there is no shadow sprite
    bool do_draw_shadow = false;
    if( !skip_covered_map && find_tile_looks_like( "shadow", TILE_CATEGORY::NONE, "" ) ) {
        do_draw_shadow = true;
    }
    const auto draw_creatures = [&]( tile_render_info &p, lit_level ll,
    const std::array<bool, 5> &invisible ) {
        const bool vision_only = std::holds_alternative<tile_render_info::vision_effect>( p.var );
        bool drawn = false;
        if( !drawing_realtime_creatures || monster_override.count( p.com.pos ) != 0 ) {
            if( !vision_only ) {
                drawn = draw_critter_at( p.com.pos, ll, p.com.height_3d, invisible, false );
            }
        } else if( const auto it = realtime_creatures.find( p.com.pos ); it != realtime_creatures.end() ) {
            const int ground_height = p.com.height_3d;
            for( const Creature *critter : it->second ) {
                int sprite_height = ground_height;
                auto actor_visibility = invisible;
                lit_level actor_light = ll;
                if( invisible[0] && realtime::sees_creature_sprite( you, here, *critter ) ) {
                    // Like 3D, show a creature seen at its exact position, not the hidden floor.
                    actor_visibility[0] = false;
                    actor_light = lit_level::LOW;
                } else if( vision_only ) {
                    continue;
                }
                if( draw_critter_sprite( p.com.pos, actor_light, sprite_height, actor_visibility, critter,
                                         true ) ) {
                    p.com.height_3d = std::max( p.com.height_3d, sprite_height );
                    drawn = true;
                }
            }
        }
        if( !vision_only && !drawn && do_draw_shadow && here.dont_draw_lower_floor( p.com.pos ) ) {
            draw_critter_above( p.com.pos, ll, p.com.height_3d, invisible );
        }
    };

#if defined(ENABLE_FP3D)
    std::vector<realtime::furniture_offset> dragged;
    if( drawing_realtime_vehicles ) {
        // Interpolate on the very same clock as the walker and the camera.
        const auto add_drag = [&]( const avatar &walker ) {
            if( const auto grip = realtime::dragging_furniture( walker ) ) {
                const auto offset = fp3d_realtime_2d_pose::offset( walker );
                dragged.push_back( grip->at( walker.pos_abs().x() + offset[0],
                                             walker.pos_abs().y() + offset[1] ) );
            }
        };
        add_drag( you );
        for( const auto &remote : realtime::online_guests() ) {
            add_drag( *remote.second );
        }
    }
    std::vector<std::pair<tile_render_info *, point>> moving_fixtures;
    const auto &weather = get_weather();
    plant_wind.update( SDL_GetTicks(), weather.windspeed,
                       !skip_covered_map && !fp3d_compositor::view_3d() && center.z() >= 0 &&
                       !you.is_underwater() );
    next_wind_frame = 0;
    std::optional<pixel_water> water;
    if( !skip_covered_map && !fp3d_compositor::view_3d() &&
        ( title_demo || get_option<bool>( "FP3D_2D_WATER" ) ) && !you.is_underwater() && tileset_ptr ) {
        water.emplace( *tileset_ptr, tile_width, tile_height, is_isometric() );
    }
#endif
    // Multi z-level draw mode
    // Start drawing from the lowest visible z-level (some off-screen tiles
    // are considered visible here to simplify the logic.)
    // Preserve the native visibility and memory passes, while omitting the
    // eleven sprite layers hidden behind an opaque first-person scene.
    int cur_zlevel = skip_covered_map ? center.z() + 1 :
                     std::max( center.z() - fov_3d_z_range, -OVERMAP_DEPTH );
    while( cur_zlevel <= center.z() ) {
        const half_open_rectangle<point> &cur_any_tile_range = is_isometric()
                ? z_any_tile_range[center.z() - cur_zlevel] : top_any_tile_range;
        // For each row
        for( int row = cur_any_tile_range.p_min.y; row < cur_any_tile_range.p_max.y; row ++ ) {
            auto &entries = here.draw_points_cache[cur_zlevel][row];
            // Set base height for each tile
            for( tile_render_info &p : entries ) {
                p.com.height_3d = ( cur_zlevel - center.z() ) * zlevel_height;
            }
            // For each layer
            for( auto f : drawing_layers ) {
                if( drawing_realtime_vehicles && f == &cata_tiles::draw_critter_at ) {
                    continue;
                }
                // For each tile
                for( tile_render_info &p : entries ) {
                    if( const tile_render_info::vision_effect * const
                        var = std::get_if<tile_render_info::vision_effect>( &p.var ) ) {
                        if( f == &cata_tiles::draw_terrain ) {
                            apply_vision_effects( p.com.pos, var->vis, p.com.height_3d );
                        } else if( drawing_realtime_creatures && f == &cata_tiles::draw_critter_at ) {
                            draw_creatures( p, lit_level::LOW, { true, true, true, true, true } );
                        }
                    } else if( const tile_render_info::sprite * const
                               var = std::get_if<tile_render_info::sprite>( &p.var ) ) {

                        // Get visibility variables
                        lit_level ll = var->ll;
                        std::array<bool, 5> invisible = var->invisible;

#if defined(ENABLE_FP3D)
                        // Defer just the moving fixture until the rows underneath are complete.
                        if( !dragged.empty() && !invisible[0] &&
                            ( f == &cata_tiles::draw_furniture || f == &cata_tiles::draw_field_or_item ) ) {
                            const auto pos = here.get_abs( p.com.pos );
                            const auto drag = std::find_if( dragged.begin(), dragged.end(), [&]( const auto &d ) {
                                return d.tile == pos;
                            } );
                            if( drag != dragged.end() ) {
                                if( f == &cata_tiles::draw_furniture ) {
                                    moving_fixtures.emplace_back( &p, point(
                                            std::lround( tile_width * drag->shift[0] ),
                                            std::lround( tile_height * drag->shift[1] ) ) );
                                }
                                continue;
                            }
                        }
#endif
                        if( f == &cata_tiles::draw_vpart_no_roof || f == &cata_tiles::draw_vpart_roof ) {
                            int temp_height_3d = p.com.height_3d;
                            // Reset height_3d to base when drawing vehicles
                            p.com.height_3d = ( cur_zlevel - center.z() ) * zlevel_height;
                            // Draw
                            if( !( this->*f )( p.com.pos, ll, p.com.height_3d, invisible, false ) ) {
                                // If no vpart drawn, revert height_3d changes
                                p.com.height_3d = temp_height_3d;
                            }
                        } else if( f == &cata_tiles::draw_critter_at ) {
                            draw_creatures( p, ll, invisible );
                        } else {
                            // Draw
                            ( this->*f )( p.com.pos, ll, p.com.height_3d, invisible, false );
                        }
                    }
                }
#if defined(ENABLE_FP3D)
                // Between terrain and furniture so boats, items and actors stay dry.
                if( water && f == &cata_tiles::draw_terrain && cur_zlevel == center.z() ) {
                    for( const tile_render_info &p : entries ) {
                        const auto *sprite = std::get_if<tile_render_info::sprite>( &p.var );
                        const auto &pos = p.com.pos;
                        if( sprite && !sprite->invisible[0] && here.inbounds( pos ) &&
                            terrain_override.count( pos ) == 0 ) {
                            const ter_t &terrain = here.ter( pos ).obj();
                            if( terrain.has_flag( ter_furn_flag::TFLAG_SWIMMABLE ) ) {
                                water->add( renderer, terrain, here.get_abs( pos ).xy(),
                                            player_to_screen( pos.xy() ), sprite->ll, nv_goggles_activated );
                            }
                        }
                    }
                    water->flush( renderer.get() );
                }
#endif
            }
        }
#if defined(ENABLE_FP3D)
        for( const auto &[entry, shift] : moving_fixtures ) {
            const auto &sprite = std::get<tile_render_info::sprite>( entry->var );
            dragged_sprite_pixels = shift;
            draw_furniture( entry->com.pos, sprite.ll, entry->com.height_3d, sprite.invisible, false );
            draw_field_or_item( entry->com.pos, sprite.ll, entry->com.height_3d, sprite.invisible, false );
            dragged_sprite_pixels = point::zero;
        }
        moving_fixtures.clear();
#endif
        if( drawing_realtime_vehicles ) {
            draw_realtime_vehicles( here, cur_zlevel, center.z() );
            for( int row = cur_any_tile_range.p_min.y; row < cur_any_tile_range.p_max.y; ++row ) {
                for( tile_render_info &p : here.draw_points_cache[cur_zlevel][row] ) {
                    const auto *sprite = std::get_if<tile_render_info::sprite>( &p.var );
                    if( sprite ) {
                        draw_creatures( p, sprite->ll, sprite->invisible );
                    } else {
                        draw_creatures( p, lit_level::LOW, { true, true, true, true, true } );
                    }
                }
            }
        }
        cur_zlevel += 1;
    }
    drawing_realtime_vehicles = false;

#if defined(ENABLE_FP3D)
    next_water_frame = water ? water->next_frame() : 0;
    next_weather_frame = 0;
    if( !skip_covered_map && !fp3d_compositor::view_3d() ) {
        static fp3d_pixel_effects::storm_clock storm;
        fp3d_pixel_effects::frame effects( tile_width, tile_height, is_isometric(), center.z(), storm,
                                          title_demo );
        if( effects.replaces_animation() && do_draw_weather ) {
            void_weather();
        }
        const auto visit_visible_tiles = [&]( const auto &visit ) {
            for( int row = top_any_tile_range.p_min.y; row < top_any_tile_range.p_max.y; ++row ) {
                for( const tile_render_info &p : here.draw_points_cache[center.z()][row] ) {
                    const auto *sprite = std::get_if<tile_render_info::sprite>( &p.var );
                    if( sprite && !sprite->invisible[0] && here.inbounds( p.com.pos ) ) {
                        visit( p.com.pos );
                    }
                }
            }
        };
        if( effects.lighting_enabled() ) {
            visit_visible_tiles( [&]( const tripoint_bub_ms &p ) {
                if( ch.sm[p.x()][p.y()] > 0.f ) {
                    effects.add_source( here, ch, p );
                }
            } );
        }
        if( effects.enabled() ) {
            visit_visible_tiles( [&]( const tripoint_bub_ms &p ) {
                effects.add( here, ch, p, player_to_screen( p.xy() ) );
            } );
            next_weather_frame = effects.draw( renderer.get() );
        }
        auto &bursts = fp3d_debris::local;
        const auto now = fp3d_debris::clock::now();
        for( const auto &fx : bursts ) {
            if( fx.shake ) {
                continue;
            }
            const auto p = here.get_bub( fx.pos );
            if( p.z() != center.z() || !here.inbounds( p ) ) {
                continue;
            }
            const auto light = ch.visibility_cache[p.x()][p.y()];
            if( !title_demo && would_apply_vision_effects( here.get_visibility( light, cache ) ) ) {
                continue;
            }
            const point screen = player_to_screen( p.xy() );
            draw_debris( fx.tile, screen.x + tile_width * .5f,
                         screen.y + ( is_isometric() ? tile_height - tile_width * .25f : tile_height * .5f ),
                         tile_width, std::chrono::duration<float, std::milli>( now - fx.created ).count(),
                         fp3d_debris::seed_for( fx.pos.x(), fx.pos.y(), fx.tile ), light == lit_level::LOW );
        }
        if( !bursts.empty() ) {
            sprite_walk_frame = SDL_GetTicks();
            sprite_walk_frame_active = true;
        }
    }
#endif

    // display number of monsters to spawn in mapgen preview
    for( int row = top_any_tile_range.p_min.y; !skip_covered_map && row < top_any_tile_range.p_max.y; row ++ ) {
        for( const tile_render_info &p : here.draw_points_cache[center.z()][row] ) {
            const tile_render_info::sprite *const
            var = std::get_if<tile_render_info::sprite>( &p.var );
            if( !var ) {
                continue;
            }
            const auto mon_override = monster_override.find( p.com.pos );
            if( mon_override != monster_override.end() ) {
                const int count = std::get<1>( mon_override->second );
                const bool more = std::get<2>( mon_override->second );
                if( count > 1 || more ) {
                    std::string text = "x" + std::to_string( count );
                    if( more ) {
                        text += "+";
                    }
                    overlay_strings.emplace( player_to_screen( p.com.pos.xy() ) + half_tile,
                                             formatted_text( text, catacurses::red,
                                                     direction::NORTH ) );
                }
            }
            if( !var->invisible[0] ) {
                here.memory_cache_ter_set_dirty( p.com.pos, false );
            }
        }
    }
    // tile overrides are already drawn in the previous code
    void_radiation_override();
    void_terrain_override();
    void_furniture_override();
    void_graffiti_override();
    void_trap_override();
    void_field_override();
    void_item_override();
    void_vpart_override();
    void_draw_below_override();
    void_monster_override();

    // Realtime interpolation redraws this pass at display frequency. Memory
    // changes only at an authoritative step, so keep the completed pass while
    // actors are being interpolated between steps.
#if defined(ENABLE_FP3D)
    static std::uint64_t last_memory_generation = 0;
    const bool reuse_realtime_memory = get_creature_tracker().continuous_projection() &&
                                       !fp3d_compositor::view_3d() &&
                                       last_memory_generation == fp3d_realtime_2d_pose::presentation_generation;
    last_memory_generation = fp3d_realtime_2d_pose::presentation_generation;
#else
    constexpr bool reuse_realtime_memory = false;
#endif
    // The omniscient title camera never revisits offscreen tiles through player
    // memory. Keep normal on-screen drawing, but skip the second 121x121 pass.
    for( int mem_y = min_visible.y; !title_demo && !reuse_realtime_memory && mem_y <= max_visible.y; mem_y++ ) {
        for( int mem_x = min_visible.x; mem_x <= max_visible.x; mem_x++ ) {
            const point colrow = player_to_tile( { mem_x, mem_y } );
            if( !skip_covered_map && is_isometric() && top_any_tile_range.contains( colrow ) ) {
                continue;
            }
            const tripoint_bub_ms p( mem_x, mem_y, center.z() );
            lit_level lighting = ch.visibility_cache[p.x()][p.y()];
            // `apply_vision_effects` does not memorize anything so we only need
            // to call `would_apply_vision_effects` here.
            if( would_apply_vision_effects( here.get_visibility( lighting, cache ) ) ) {
                continue;
            }
            int height_3d = 0;
            std::array<bool, 5> invisible;
            invisible[0] = false;
            for( int i = 0; i < 4; i++ ) {
                const tripoint_bub_ms np = p + neighborhood[i];
                invisible[1 + i] = apply_visible( np, ch, here );
            }
            //calling draw to memorize (and only memorize) everything.
            //bypass cache check in case we learn something new about the terrain's connections
            draw_terrain( p, lighting, height_3d, invisible, true );
            if( here.memory_cache_dec_is_dirty( p ) ) {
                you.memorize_clear_decoration( here.get_abs( p ), "" );
                draw_furniture( p, lighting, height_3d, invisible, true );
                draw_trap( p, lighting, height_3d, invisible, true );
                draw_part_con( p, lighting, height_3d, invisible, true );
                draw_vpart_no_roof( p, lighting, height_3d, invisible, true );
                draw_vpart_roof( p, lighting, height_3d, invisible, true );
                here.memory_cache_dec_set_dirty( p, false );
            }
        }
    }

    if( skip_covered_map ) {
#if defined(ENABLE_FP3D)
        fp3d_compositor::clear_map_overlays();
        if( fp3d_compositor::overhead() ) {
            // Reuse native animation selection, visibility and lifetime rules.
            // Only their draw requests are copied; no hidden terrain is drawn.
            collecting_3d_overlays = true;
            draw_footsteps_frame( center );
            if( do_draw_explosion ) { draw_explosion_frame(); }
            if( do_draw_custom_explosion ) { draw_custom_explosion_frame(); }
            if( do_draw_bullet ) { draw_bullet_frame(); }
            if( do_draw_hit ) { draw_hit_frame(); }
            if( do_draw_line ) { draw_line(); }
            if( do_draw_cursor ) { draw_cursor(); }
            if( do_draw_highlight ) { draw_highlight(); }
            if( do_draw_zones ) { draw_zones_frame(); }
            if( do_draw_async_anim ) { draw_async_anim(); }
            if( do_draw_sct ) { draw_sct_frame( overlay_strings ); }
            if( !do_draw_explosion && !do_draw_custom_explosion && !do_draw_bullet &&
                !do_draw_hit && !do_draw_line && !do_draw_cursor && !do_draw_highlight &&
                !do_draw_sct && !do_draw_zones && !do_draw_async_anim &&
                you.view_offset != tripoint_rel_ms::zero && !you.in_vehicle &&
                !is_native_menu_demo_worker() ) {
                draw_from_id_string( "cursor", TILE_CATEGORY::NONE, empty_string,
                                     tripoint_bub_ms( g->ter_view_p.xy(), center.z() ),
                                     0, 0, lit_level::LIT, false );
            }
            if( !do_draw_explosion && !do_draw_custom_explosion && !do_draw_bullet &&
                !do_draw_hit && !do_draw_line && !do_draw_cursor && !do_draw_highlight &&
                !do_draw_sct && !do_draw_zones && !do_draw_async_anim &&
                you.view_offset != tripoint_rel_ms::zero && !you.in_vehicle &&
                !is_native_menu_demo_worker() ) {
                draw_from_id_string( "cursor", TILE_CATEGORY::NONE, empty_string,
                                     tripoint_bub_ms( g->ter_view_p.xy(), center.z() ),
                                     0, 0, lit_level::LIT, false );
            }
            if( you.controlling_vehicle ) {
                if( const auto offset = g->get_veh_dir_indicator_location( true ) ) {
                    draw_from_id_string( "cursor", you.pos_bub( here ) + offset->xy(),
                                         0, 0, lit_level::LIT, false );
                }
            }
            collecting_3d_overlays = false;
        } else if( do_draw_sct && get_creature_tracker().continuous_projection() ) {
            collecting_3d_overlays = true;
            draw_sct_frame( overlay_strings );
            collecting_3d_overlays = false;
        }
#endif
        // Consume transient native overlays without submitting hidden 2D draws.
        // Keep persistent animations owned by their original callers.
        void_hit();
        void_line();
        void_weather();
        void_sct();
        void_zones();
        void_cursor();
        void_highlight();
        in_animation = false;
        return;
    }

    in_animation = do_draw_explosion || do_draw_custom_explosion ||
                   do_draw_bullet || do_draw_hit || do_draw_line ||
                   do_draw_cursor || do_draw_highlight || do_draw_weather ||
                   do_draw_sct || do_draw_zones || do_draw_async_anim;

    draw_footsteps_frame( center );
    if( in_animation ) {
        if( do_draw_explosion ) {
            draw_explosion_frame();
        }
        if( do_draw_custom_explosion ) {
            draw_custom_explosion_frame();
        }
        if( do_draw_bullet ) {
            draw_bullet_frame();
        }
        if( do_draw_hit ) {
            draw_hit_frame();
            void_hit();
        }
        if( do_draw_line ) {
            draw_line();
            void_line();
        }
        if( do_draw_weather ) {
            draw_weather_frame();
            void_weather();
        }
        if( do_draw_sct ) {
            draw_sct_frame( overlay_strings );
            void_sct();
        }
        if( do_draw_zones ) {
            draw_zones_frame();
            void_zones();
        }
        if( do_draw_cursor ) {
            draw_cursor();
            void_cursor();
        }
        if( do_draw_highlight ) {
            draw_highlight();
            void_highlight();
        }
        if( do_draw_async_anim ) {
            draw_async_anim();
        }
    } else if( you.view_offset != tripoint_rel_ms::zero && !you.in_vehicle ) {
#if defined(ENABLE_FP3D)
        // The isolated title demonstration pans the viewport with view_offset.
        // Its look-around crosshair is not part of the scene, so keep it out of
        // the streamed frames.
        if( !is_native_menu_demo_worker() ) {
#endif
            // check to see if player is located at ter
            draw_from_id_string( "cursor", TILE_CATEGORY::NONE, empty_string,
                                 tripoint_bub_ms( g->ter_view_p.xy(), center.z() ), 0, 0, lit_level::LIT,
                                 false );
#if defined(ENABLE_FP3D)
        }
#endif
    }
    if( you.controlling_vehicle ) {
        std::optional<tripoint_rel_ms> indicator_offset = g->get_veh_dir_indicator_location( true );
        if( indicator_offset ) {
            draw_from_id_string( "cursor", TILE_CATEGORY::NONE, empty_string,
                                 tripoint_bub_ms( you.pos_bub().xy(), center.z() ) + indicator_offset->xy(),
                                 0, 0, lit_level::LIT, false );
        }
    }

#if defined(ENABLE_FP3D)
    draw_monster_hover();
    draw_monster_health_bars();
    if( ( fp3d_attack_bar::progress || fp3d_reload_ring::progress ||
          fp3d_realtime_range::radius > 0 || fp3d_spell_mode::overlay ) &&
        !fp3d_compositor::view_3d() && !you.is_dead_state() &&
        you.pos_bub( here ).z() == center.z() ) {
        const auto position = you.pos_bub( here ).xy();
        const point anchor = player_to_screen( position );
        const point step_x = player_to_screen( position + point_rel_ms( 1, 0 ) ) - anchor;
        const point step_y = player_to_screen( position + point_rel_ms( 0, 1 ) ) - anchor;
        const auto offset = fp3d_realtime_2d_pose::offset( you );
        const float dx = static_cast<float>( offset[0] - .5 );
        const float dy = static_cast<float>( offset[1] - .5 );
        const float shift_x = std::round( dx * step_x.x + dy * step_y.x );
        const float shift_y = std::round( dx * step_x.y + dy * step_y.y );
        const SDL_FRect view{ static_cast<float>( monster_viewport.x ),
                              static_cast<float>( monster_viewport.y ),
                              static_cast<float>( monster_viewport.w ),
                              static_cast<float>( monster_viewport.h ) };
        const float x = anchor.x + tile_width * .5f + shift_x;
        const float y = anchor.y + shift_y;
        const float floor_y = y + ( is_isometric() ? tile_height - tile_width * .25f :
                                    tile_height * .5f );
        fp3d_realtime_range::draw( renderer.get(), monster_viewport, fp3d_realtime_range::radius,
        [&]( SDL_FPoint d ) {
            return std::optional<SDL_FPoint>( SDL_FPoint{
                x + d.x * step_x.x + d.y * step_y.x,
                floor_y + d.x * step_x.y + d.y * step_y.y
            } );
        }, fp3d_realtime_range::square_spell );
        const auto &local_spell = fp3d_spell_mode::overlay;
        fp3d_realtime_range::draw_spell( renderer.get(), monster_viewport, center.z(),
                                        local_spell ? &*local_spell : nullptr,
        [&]( const tripoint_abs_ms &p, float sx, float sy ) -> std::optional<SDL_FPoint> {
            const auto tile = here.get_bub( p );
            if( !here.inbounds( tile ) ) {
                return std::nullopt;
            }
            const auto xy = player_to_screen( tile.xy() );
            return SDL_FPoint{ xy.x + tile_width * .5f + sx * step_x.x + sy * step_y.x,
                               xy.y + ( is_isometric() ? tile_height - tile_width * .25f :
                                        tile_height * .5f ) + sx * step_x.y + sy * step_y.y };
        } );
        fp3d_attack_bar::draw( renderer.get(), view, x, y + tile_height, tile_width );
        fp3d_reload_ring::draw( renderer.get(), view, x,
                                y - std::clamp( tile_height * .26f, 12.f, 28.f ), tile_width );
    }
#endif
    printErrorIf( !SDL_SetRenderClipRect( renderer.get(), nullptr ),
                  "SDL_SetRenderClipRect failed" );
}

#if defined(ENABLE_FP3D)
bool cata_tiles::monster_sprite_hit::opaque_at( const point &pixel ) const
{
    // Reject distant sprites before inverse rotation and alpha lookup.
    if( rect.w <= 0 || rect.h <= 0 ||
        ( angle == 0 && ( pixel.y + .5f < rect.y || pixel.y + .5f > rect.y + rect.h ||
                          pixel.x + .5f < rect.x + std::min( 0.f, shear ) ||
                          pixel.x + .5f > rect.x + rect.w + std::max( 0.f, shear ) ) ) ) {
        return false;
    }
    const float radians = -angle * 3.14159265358979323846f / 180.f;
    const float y = pixel.y + .5f - rect.y - rect.h * .5f;
    const float x = pixel.x + .5f - rect.x - rect.w * .5f - shear * ( y / rect.h + .5f );
    float u = ( x * std::cos( radians ) - y * std::sin( radians ) ) / rect.w + .5f;
    float v = ( x * std::sin( radians ) + y * std::cos( radians ) ) / rect.h + .5f;
    if( flip & SDL_FLIP_HORIZONTAL ) { u = 1.f - u; }
    if( flip & SDL_FLIP_VERTICAL ) { v = 1.f - v; }
    return art.opaque( u, v );
}

static point realtime_sprite_pixel( const point &cursor )
{
    // Camera pan is already baked into the drawn rectangles. Only undo display scaling.
    const int scale = std::max( 1, get_scaling_factor() );
    return point( divide_round_down( cursor.x, scale ), divide_round_down( cursor.y, scale ) );
}

bool cata_tiles::has_realtime_sprite( uint64_t entity, const tripoint_abs_ms &position ) const
{
    return entity && std::any_of( monster_sprites.begin(), monster_sprites.end(),
    [&]( const monster_sprite_hit &sprite ) {
        return sprite.entity_id == entity && sprite.position == position;
    } );
}

std::vector<std::pair<tripoint_abs_ms, uint64_t>> cata_tiles::realtime_sprite_hits(
    const point &cursor ) const
{
    const point pixel = realtime_sprite_pixel( cursor );
    if( pixel.x < monster_viewport.x || pixel.y < monster_viewport.y ||
        pixel.x >= monster_viewport.x + monster_viewport.w ||
        pixel.y >= monster_viewport.y + monster_viewport.h ) {
        return {};
    }
    return collect_sprite_hits( monster_sprites, pixel );
}

std::vector<std::pair<tripoint_abs_ms, uint64_t>> cata_tiles::collect_sprite_hits(
    const std::vector<monster_sprite_hit> &sprites, const point &pixel )
{
    std::vector<std::pair<tripoint_abs_ms, uint64_t>> result;
    for( auto it = sprites.rbegin(); it != sprites.rend(); ++it ) {
        if( !it->entity_id || !it->opaque_at( pixel ) ) {
            continue;
        }
        const auto same_actor = [&]( const auto &hit ) {
            return hit.second == it->entity_id;
        };
        if( std::none_of( result.begin(), result.end(), same_actor ) ) {
            result.emplace_back( it->position, it->entity_id );
        }
    }
    return result;
}

const cata_tiles::monster_sprite_hit *cata_tiles::monster_sprite_at_pixel( const point &cursor ) const
{
    const point pixel = get_creature_tracker().continuous_projection() ?
                        realtime_sprite_pixel( cursor ) : cursor;
    if( fp3d_compositor::view_3d() || !fp3d_compositor::world_pointer_input() ||
        pixel.x < monster_viewport.x || pixel.y < monster_viewport.y ||
        pixel.x >= monster_viewport.x + monster_viewport.w ||
        pixel.y >= monster_viewport.y + monster_viewport.h ) {
        return nullptr;
    }
    map &here = get_map();
    const auto &creatures = get_creature_tracker();
    for( auto it = monster_sprites.rbegin(); it != monster_sprites.rend(); ++it ) {
        if( !it->opaque_at( pixel ) ) { continue; }
        if( !it->identity ) {
            return nullptr; // NPC layer in front of a monster.
        }
        const bool present = creatures.continuous_projection() ?
                             creatures.is_projected_monster_at( it->position, it->identity ) :
                             creatures.creature_at( it->position, true ) == it->identity;
        if( present && ( !creatures.continuous_projection() ||
                         it->identity->realtime_entity_id() == it->entity_id ) &&
            !it->identity->is_dead_state() && get_avatar().sees( here, *it->identity ) ) {
            return &*it;
        }
    }
    return nullptr;
}

std::optional<tripoint_abs_ms> cata_tiles::monster_at_pixel( const point &pixel ) const
{
    const auto *hit = monster_sprite_at_pixel( pixel );
    return hit ? std::optional<tripoint_abs_ms>( hit->position ) : std::nullopt;
}

bool cata_tiles::update_monster_hover( const point &pixel )
{
    const auto *hit = monster_sprite_at_pixel( pixel );
    const auto *hovered = hit ? hit->identity : nullptr;
    const bool changed = hovered != last_monster_hover;
    last_monster_hover = hovered;
    return changed;
}

bool cata_tiles::monster_health_redraw_due() const
{
    return monster_health_redraw_at &&
           std::chrono::steady_clock::now() >= *monster_health_redraw_at;
}

void cata_tiles::draw_monster_health_bars()
{
    monster_health_redraw_at.reset();
    if( monster_sprites.empty() || fp3d_compositor::view_3d() || is_native_menu_demo_worker() ) {
        return;
    }
    const bool live = get_creature_tracker().continuous_projection();
    const bool show_health = fp3d_compositor::controls() == fp3d_input::mode::modern_2d;
    if( !live && !show_health ) {
        return;
    }

    const auto now = std::chrono::steady_clock::now();
    std::unordered_set<const monster *> drawn;
    std::unordered_set<std::uint64_t> bars;
    const SDL_FRect view{ static_cast<float>( monster_viewport.x ), static_cast<float>( monster_viewport.y ),
                          static_cast<float>( monster_viewport.w ), static_cast<float>( monster_viewport.h ) };
    const int width = std::clamp( tile_width * 3 / 4, 5, 120 );
    const int height = std::clamp( tile_height / 8, 3, 12 );
    for( const monster_sprite_hit &hit : monster_sprites ) {
        if( live && hit.entity_id && bars.insert( hit.entity_id ).second ) {
            fp3d_attack_bar::draw_creature( renderer.get(), view, hit.rect.x + hit.rect.w * .5f,
                                   hit.rect.y + hit.rect.h, tile_width,
                                   realtime::creature_progress::get( hit.entity_id ),
                                   realtime::creature_progress::winding_up( hit.entity_id ) );
        }
        if( !show_health || !hit.identity ) {
            continue;
        }
        // This list was populated during this very redraw, only for monsters in vision.
        const monster &target = *hit.identity;
        const auto expires = target.player_hit_bar_until();
        if( expires <= now || target.is_dead_state() || target.get_hp_max() <= 0 ||
            !drawn.insert( &target ).second ) {
            continue;
        }
        const point top_left( static_cast<int>( std::lround( hit.rect.x + hit.rect.w * .5f ) ) -
                              width / 2, static_cast<int>( std::floor( hit.rect.y ) ) - height - 2 );
        const float hp = std::clamp( static_cast<float>( target.get_hp() ) / target.get_hp_max(),
                                     0.f, 1.f );
        const int fill = std::clamp( static_cast<int>( std::ceil( hp * ( width - 2 ) ) ), 1, width - 2 );
        const SDL_Color color = fp3d_attack_bar::health_color( hp );
        geometry->rect( renderer, top_left, width, height, SDL_Color{ 22, 22, 23, 240 } );
        geometry->rect( renderer, top_left + point( 1, 1 ), fill, height - 2, color );
        if( !monster_health_redraw_at || expires < *monster_health_redraw_at ) {
            monster_health_redraw_at = expires;
        }
    }
}

void cata_tiles::draw_monster_hover()
{
    point mouse;
    MousePositionPixels( &mouse.x, &mouse.y );
    const auto *hovered = monster_sprite_at_pixel( mouse );
    last_monster_hover = hovered ? hovered->identity : nullptr;
    if( !hovered ) { return; }
    const SDL_FColor color = fp3d_interaction::can_quick_melee( get_avatar(), get_map(),
                             get_map().get_bub( hovered->position ) ) ?
                             SDL_FColor{ 1.f, .12f, .12f, 1.f } : SDL_FColor{ 1.f, 1.f, 1.f, 1.f };
    std::vector<SDL_Vertex> vertices;
    std::vector<int> indices;
    for( const auto &hit : monster_sprites ) {
        if( hit.identity != hovered->identity ) { continue; }
        const auto [w, h] = hit.art.dimension();
        const float radians = hit.angle * 3.14159265358979323846f / 180.f;
        const auto screen = [&]( float x, float y ) {
            float u = x / w;
            float v = y / h;
            if( hit.flip & SDL_FLIP_HORIZONTAL ) { u = 1.f - u; }
            if( hit.flip & SDL_FLIP_VERTICAL ) { v = 1.f - v; }
            x = ( u - .5f ) * hit.rect.w;
            y = ( v - .5f ) * hit.rect.h;
            return SDL_FPoint{ hit.rect.x + hit.rect.w * .5f + v * hit.shear +
                               x * std::cos( radians ) - y * std::sin( radians ),
                               hit.rect.y + hit.rect.h * .5f + x * std::sin( radians ) + y * std::cos( radians ) };
        };
        hit.art.alpha_edges( [&]( int x1, int y1, int x2, int y2 ) {
            const SDL_FPoint a = screen( x1, y1 );
            const SDL_FPoint b = screen( x2, y2 );
            const float len = std::hypot( b.x - a.x, b.y - a.y );
            if( len < .001f ) { return; }
            const float dx = -( b.y - a.y ) / len;
            const float dy = ( b.x - a.x ) / len;
            const int first = vertices.size();
            vertices.push_back( { { a.x + dx, a.y + dy }, color, {} } );
            vertices.push_back( { { b.x + dx, b.y + dy }, color, {} } );
            vertices.push_back( { { b.x - dx, b.y - dy }, color, {} } );
            vertices.push_back( { { a.x - dx, a.y - dy }, color, {} } );
            indices.insert( indices.end(), { first, first + 1, first + 2, first, first + 2, first + 3 } );
        } );
    }
    if( !indices.empty() ) {
        SDL_RenderGeometry( renderer.get(), nullptr, vertices.data(), vertices.size(), indices.data(), indices.size() );
    }
}
#endif

void cata_tiles::set_draw_cache_dirty()
{
    get_map().draw_points_cache_dirty = true;
}

void cata_tiles::draw_minimap( const point &dest, const tripoint_bub_ms &center, int width,
                               int height, SDL_Texture *output )
{
    minimap->set_type( is_isometric() ? pixel_minimap_type::iso : pixel_minimap_type::ortho );
    minimap->draw( SDL_Rect{ dest.x, dest.y, width, height }, center, output );
}

point cata_tiles::get_window_base_tile_counts(
    const point &size, const point &tile_size, const bool iso )
{
    if( iso ) {
        //  |---sx---|
        //  w        |
        //  ~
        //         1\  }h
        //  /\/\/\/\2\ --
        //  \/\/\/\3\/  |
        //  /\/\/\/\4\  sy
        //  \/\/\/\5\/  |
        //  /\/\/\/\6\ --
        //
        // The rhombuses above represent the basic tiles excluding any extra
        // pixel that represents things in the z direction. `w = tile_width / 2`
        // is half basic tile width and `h = tile_width / 4` is half basic tile
        // height. `tile_height` is unrelated to and can be large than the basic
        // tile height `tile_width / 2`.
        //
        // There is no strict requirement about the exact position of pixels
        // in a sprite, except that the basic tiles should be able to densely
        // tile the screen area, and any extra pixels should only be used to
        // represent the z direction because they will be occluded by sprites in
        // the next row and occlude sprites in the previous row.
        //
        // Only the area from (0, 0) to (tile_width, tile_width / 2) is
        // considered when checking which tiles are on-screen, and the exact
        // position of pixels is disregarded. The numbers in the figure above
        // denote the first to the last drawn cells in the vertical direction.
        // Therefore, we can see that,
        //
        // cols = 1 + divide_round_up(sx, w)
        // rows = 1 + divide_round_up(sy, h)
        // ||
        // \/
        const int columns = divide_round_up( size.x * 2, tile_size.x ) + 1;
        const int rows = divide_round_up( size.y * 4, tile_size.x ) + 1;
        return point( columns, rows );
    } else {
        // Only the area from (0, 0) to (tile_width, tile_height) is considered
        // when checking which tiles are on-screen.
        const int columns = divide_round_up( size.x, tile_size.x );
        const int rows = divide_round_up( size.y, tile_size.y );
        return point( columns, rows );
    }
}

point cata_tiles::get_window_base_tile_counts( const point &size ) const
{
    return get_window_base_tile_counts(
               size, point( tile_width, tile_height ), is_isometric() );
}

half_open_rectangle<point> cata_tiles::get_window_any_tile_range(
    const point &size, const int z ) const
{
    // (following comments in get_window_base_tile_counts)
    //
    // Based on the maximum tile extent, these ensure that any tile that can be
    // possibly on screen is included in the range.
    if( is_isometric() ) {
        // z-level below => negative z_height => smaller row_beg and row_end
        const int z_height = zlevel_height * z;
        const int col_beg = divide_round_down( ( tile_width - max_tile_extent.p_max.x ) * 2,
                                               tile_width );
        const int col_end = divide_round_up( ( size.x - max_tile_extent.p_min.x ) * 2,
                                             tile_width ) + 1;
        const int row_beg = divide_round_down( ( z_height + tile_height
                                               - max_tile_extent.p_max.y ) * 4,
                                               tile_width );
        // The difference between the default sprite height `tile_height` and
        // base tile height `tile_width / 2` should be added to the tile extent
        // here. Because `player_to_screen` shifts the sprite up by this extra
        // height, it means this extra height should be subtracted from the
        // minimum extent.
        // (sy + zh - miny + th - tw / 2) / (tw / 4) + 1 =>
        const int row_end = divide_round_up( ( size.y + z_height
                                               - max_tile_extent.p_min.y + tile_height ) * 4,
                                             tile_width ) - 1;
        return { { col_beg, row_beg }, { col_end, row_end } };
    } else {
        const int col_beg = divide_round_down( tile_width - max_tile_extent.p_max.x, tile_width );
        const int col_end = divide_round_up( size.x - max_tile_extent.p_min.x, tile_width );
        const int row_beg = divide_round_down( tile_height - max_tile_extent.p_max.y, tile_height );
        const int row_end = divide_round_up( size.y - max_tile_extent.p_min.y, tile_height );
        return { { col_beg, row_beg }, { col_end, row_end } };
    }
}

half_open_rectangle<point> cata_tiles::get_window_full_base_tile_range( const point &size ) const
{
    if( is_isometric() ) {
        // (following comments in get_window_base_tile_counts)
        //
        // Only the area from (0, 0) to (tile_width, tile_width / 2) is
        // considered when checking which tiles are fully on-screen, and the
        // exact position of pixels is disregarded. In the figure above, as
        // opposed to 1-6, only 2-5 are fully shown on-screen. Therefore, we can
        // see that,
        //
        // cols = divide_round_down(sx, w) - 1
        // rows = divide_round_down(sy, h) - 1
        // ||
        // \/
        const int columns = divide_round_down( size.x * 2, tile_width ) - 1;
        const int rows = divide_round_down( size.y * 4, tile_width ) - 1;
        //NOLINTNEXTLINE(cata-use-named-point-constants): the name would be confusing here (screen 'NSWE' are not map NSWE)
        return { { 1, 1 }, { columns + 1, rows + 1 } };
    } else {
        // Only the area from (0, 0) to (tile_width, tile_height) is considered
        // when checking which tiles are fully on-screen.
        const int columns = divide_round_down( size.x, tile_width );
        const int rows = divide_round_down( size.y, tile_height );
        return { point::zero, { columns, rows } };
    }
}

std::optional<point_bub_ms> cata_tiles::tile_to_player(
    const point &colrow, const point_bub_ms &o, const point &base_tile_cnt,
    const bool iso )
{
    if( iso ) {
        // (following comments in get_window_base_tile_counts)
        //
        // Based on the screen tile pattern, the player position can be calculated
        // from the column and row numbers as follows
        if( modulo( colrow.y - base_tile_cnt.y / 2, 2 )
            != modulo( colrow.x - base_tile_cnt.x / 2, 2 ) ) {
            return std::nullopt;
        }
        return o + point_rel_ms {
            divide_round_down( colrow.x - colrow.y - base_tile_cnt.x / 2
                               + base_tile_cnt.y / 2, 2 ),
            divide_round_down( colrow.y + colrow.x - base_tile_cnt.y / 2
                               - base_tile_cnt.x / 2, 2 ),
        };
    } else {
        return point_rel_ms( colrow ) + o;
    }
}

std::optional<point> cata_tiles::tile_to_player( const point &colrow ) const
{
    std::optional<point_bub_ms> ret = tile_to_player(
                                          colrow, point_bub_ms( o ),
                                          point( screentile_width, screentile_height ), is_isometric() );
    if( ret.has_value() ) {
        return ret.value().raw();
    } else {
        return std::nullopt;
    }
}

point cata_tiles::player_to_tile( const point_bub_ms &pos ) const
{
    // (calculate the screen position according to cata_tiles::tile_to_player)
    if( is_isometric() ) {
        // (division rounded down):
        //
        // pos.x = ( col - row - sx / 2 + sy / 2 ) / 2 + o.x;
        // pos.y = ( row + col - sy / 2 - sx / 2 ) / 2 + o.y;
        // ( col - sx / 2 ) % 2 = ( row - sy / 2 ) % 2
        // ||
        // \/
        const int col = pos.y() + pos.x() + screentile_width / 2 - o.y - o.x;
        const int row = pos.y() - pos.x() + screentile_height / 2 - o.y + o.x;
        return { col, row };
    } else {
        return pos.raw() - o;
    }
}

point cata_tiles::player_to_screen( const point_bub_ms &pos ) const
{
    const point colrow = player_to_tile( pos );
    if( is_isometric() ) {
        // To ensure the first fully drawn basic tile (col or row = 1, according
        // to the definition in get_window_full_base_tile_range) starts at 0,
        return op + point{
            // left = ( col - 1 ) * ( tw / 2.0 ) =>
            divide_round_down( ( colrow.x - 1 ) * tile_width, 2 ),
            // top = ( row - 1 ) * ( tw / 4.0 ) - th + tw / 2.0 =>
            // (shifted so that sprites with default height end at the basic height
            // of `tile_width / 4`)
            divide_round_down( ( colrow.y + 1 ) * tile_width, 4 ) - tile_height,
        };
    } else {
        return op + point{ colrow.x * tile_width, colrow.y * tile_height };
    }
}

std::array<double, 2> cata_tiles::screen_tile_fraction( const point &pixel, const point &tile_size,
        const point &window_size, const point_rel_ms &relative_tile, bool iso )
{
    // Sample the pixel centre in the same panned viewport as screen_to_player.
    if( !iso ) {
        return { ( pixel.x + 0.5 ) / tile_size.x - window_size.x / tile_size.x / 2 - relative_tile.x(),
                 ( pixel.y + 0.5 ) / tile_size.y - window_size.y / tile_size.y / 2 - relative_tile.y() };
    }
    // Invert player_to_tile at the diamond's centre. Sprite height does not
    // affect the floor plane, even when the art extends above the diamond.
    const point base = get_window_base_tile_counts( window_size, tile_size, true );
    const double col = ( pixel.x + 0.5 ) * 2.0 / tile_size.x - base.x / 2;
    const double row = ( pixel.y + 0.5 ) * 4.0 / tile_size.x - base.y / 2;
    // Integer edge ties belong to the tile chosen by screen_to_player.
    return { std::clamp( 0.5 + ( col - row ) / 2 - relative_tile.x(), 0.0, 1.0 ),
             std::clamp( 0.5 + ( col + row ) / 2 - relative_tile.y(), 0.0, 1.0 ) };
}

point_bub_ms cata_tiles::screen_to_player(
    const point &scr_pos, const point &tile_size,
    const point &win_size, const point_bub_ms &center,
    const bool iso )
{
    // `scr_pos` is the offset from the window origin
    const point base_tile = get_window_base_tile_counts( win_size, tile_size, iso );
    if( iso ) {
        // Unlike `player_to_screen`, not shifting vertically here because only
        // the base tile is considered.
        //
        // col = round_down( x / ( tw / 2.0 ) ) + 1 =>
        // row = round_down( y / ( tw / 4.0 ) ) + 1 =>
        const point colrow( divide_round_down( scr_pos.x * 2, tile_size.x ) + 1,
                            divide_round_down( scr_pos.y * 4, tile_size.x ) + 1 );
        const std::optional<point_bub_ms> player_1 = tile_to_player(
                    colrow, center, base_tile, iso );
        const std::optional<point_bub_ms> player_2 = tile_to_player(
                    //NOLINTNEXTLINE(cata-use-named-point-constants): the name would be confusing here (screen 'NSWE' are not map NSWE)
                    colrow + point( 1, 0 ), center, base_tile, iso );
        // We do not know the precise shape of the base tile, assuming rhombuses.
        // TODO: maybe let tilesets provide the exact shape of the base tile.
        if( player_1.has_value() ) {
            // cell at `colrow` => |/|
            const point pos_in_cell = scr_pos - point(
                                          // relative to top-right of the cell:
                                          // dx = x - col * ( tw / 2.0 ) =>
                                          divide_round_down( colrow.x * tile_size.x, 2 ),
                                          // dy = y - ( row - 1 ) * ( tw / 4.0 ) =>
                                          divide_round_down( ( colrow.y - 1 ) * tile_size.x, 4 ) );
            if( pos_in_cell.y * 2 <= -pos_in_cell.x ) {
                // top-left of the cell, which is one tile north of player_1
                return player_1.value() + point_rel_ms( 0, -1 );
            } else {
                // lower-right of the cell, which is player_1
                return player_1.value();
            }
        } else {
            // cell at `colrow` => |\|
            const point pos_in_cell = scr_pos - point(
                                          // relative to top-left of the cell:
                                          // dx = x - ( col - 1 ) * ( tw / 2.0 ) =>
                                          divide_round_down( ( colrow.x - 1 ) * tile_size.x, 2 ),
                                          // dy = y - ( row - 1 ) * ( tw / 4.0 ) =>
                                          divide_round_down( ( colrow.y - 1 ) * tile_size.x, 4 ) );
            if( pos_in_cell.y * 2 <= pos_in_cell.x ) {
                // top-right of the cell, which is one tile north of player_2
                return player_2.value() + point_rel_ms( 0, -1 );
            } else {
                // lower-left of the cell, which is one tile northwest of player_2
                return player_2.value() + point_rel_ms( -1, -1 );
            }
        }
    } else {
        return tile_to_player( point( divide_round_down( scr_pos.x, tile_size.x ),
                                      divide_round_down( scr_pos.y, tile_size.y ) ),
                               // similar to the subtraction by `POSX`/`POSY` in cata_tiles::draw
                               center - point_rel_ms( win_size.x / tile_size.x / 2,
                                       win_size.y / tile_size.y / 2 ),
                               base_tile, iso ).value();
    }
}

bool cata_tiles::draw_from_id_string( const std::string &id, const tripoint_bub_ms &pos,
                                      int subtile,
                                      int rota,
                                      lit_level ll, bool apply_night_vision_goggles )
{
    int nullint = 0;
    return cata_tiles::draw_from_id_string( id, TILE_CATEGORY::NONE, empty_string, pos, subtile,
                                            rota, ll, apply_night_vision_goggles, nullint, 0 );
}

bool cata_tiles::draw_from_id_string( const std::string &id, TILE_CATEGORY category,
                                      const std::string &subcategory, const tripoint_bub_ms &pos,
                                      int subtile, int rota, lit_level ll,
                                      bool apply_night_vision_goggles )
{
    int nullint = 0;
    return cata_tiles::draw_from_id_string( id, category, subcategory, pos, subtile, rota,
                                            ll, apply_night_vision_goggles, nullint, 0 );
}

bool cata_tiles::draw_from_id_string( const std::string &id, TILE_CATEGORY category,
                                      const std::string &subcategory, const tripoint_bub_ms &pos,
                                      int subtile, int rota, lit_level ll,
                                      bool apply_night_vision_goggles, int &height_3d, int intensity )
{
    return cata_tiles::draw_from_id_string_internal( id, category, subcategory, pos, subtile, rota,
            ll, -1, apply_night_vision_goggles, height_3d, intensity, "", point() );
}

bool cata_tiles::draw_from_id_string( const std::string &id, TILE_CATEGORY category,
                                      const std::string &subcategory, const tripoint_bub_ms &pos,
                                      int subtile, int rota, lit_level ll,
                                      bool apply_night_vision_goggles, int &height_3d )
{
    return cata_tiles::draw_from_id_string_internal( id, category, subcategory, pos, subtile, rota,
            ll, -1, apply_night_vision_goggles, height_3d, 0, "", point() );
}

bool cata_tiles::draw_from_id_string( const std::string &id, TILE_CATEGORY category,
                                      const std::string &subcategory, const tripoint_bub_ms &pos,
                                      int subtile, int rota, lit_level ll,
                                      bool apply_night_vision_goggles, int &height_3d,
                                      int intensity_level, const std::string &variant )
{
    return cata_tiles::draw_from_id_string_internal( id, category, subcategory, pos, subtile, rota,
            ll, -1, apply_night_vision_goggles, height_3d, intensity_level,
            variant, point() );
}

bool cata_tiles::draw_from_id_string( const std::string &id, TILE_CATEGORY category,
                                      const std::string &subcategory, const tripoint_bub_ms &pos,
                                      int subtile, int rota, lit_level ll,
                                      bool apply_night_vision_goggles, int &height_3d,
                                      int intensity_level, const std::string &variant,
                                      const point &offset )
{
    return cata_tiles::draw_from_id_string_internal( id, category, subcategory, pos, subtile, rota,
            ll, -1, apply_night_vision_goggles, height_3d, intensity_level,
            variant, offset );
}
bool cata_tiles::draw_from_id_string_internal( const std::string &id, const tripoint_bub_ms &pos,
        int subtile,
        int rota,
        lit_level ll, int retract, bool apply_night_vision_goggles, int &height_3d )
{
    return cata_tiles::draw_from_id_string_internal( id, TILE_CATEGORY::NONE, empty_string, pos,
            subtile,
            rota, ll, retract, apply_night_vision_goggles, height_3d, 0, "", point() );
}

std::optional<tile_lookup_res>
cata_tiles::find_tile_with_season( const std::string &id ) const
{
#if defined(_WIN32) && defined(ENABLE_FP3D)
    if( fp3d_multiplayer::rendering_season >= 0 ) {
        return tileset_ptr->find_tile_type_by_season( id,
                static_cast<season_type>( fp3d_multiplayer::rendering_season ) );
    }
#endif
    const season_type season = season_of_year( calendar::turn );
    return tileset_ptr->find_tile_type_by_season( id, season );
}

template<typename T>
std::optional<tile_lookup_res>
cata_tiles::find_tile_looks_like_by_string_id( std::string_view id, TILE_CATEGORY category,
        const int looks_like_jumps_limit ) const
{
    const string_id<T> s_id( id );
    if( !s_id.is_valid() ) {
        return std::nullopt;
    }
    const T &obj = s_id.obj();
    return find_tile_looks_like( obj.looks_like, category, "", looks_like_jumps_limit - 1 );
}

std::optional<tile_lookup_res>
cata_tiles::find_tile_looks_like( const std::string &id, TILE_CATEGORY category,
                                  const std::string &variant,
                                  const int looks_like_jumps_limit ) const
{
    if( id.empty() || looks_like_jumps_limit <= 0 ) {
        return std::nullopt;
    }

    /*
    *  Note on memory management:
    *  This method must returns pointers to the objects (std::string *id  and tile_type * tile)
    *  that are valid when this method returns. Ideally they should have the lifetime
    *  that is equal or exceeds lifetime of `this` or `this::tileset_ptr`.
    *  For example, `id` argument may have shorter lifetime and thus should not be returned!
    *  The result of `find_tile_with_season` is OK to be returned, because it's guaranteed to
    *  return pointers to the keys and values that are stored inside the `tileset_ptr`.
    */
    // Try the variant first
    if( !variant.empty() ) {
        if( category != TILE_CATEGORY::VEHICLE_PART ) {
            //indicates a sprite suffix
            if( variant[0] == '_' ) {
                if( auto ret = find_tile_with_season( id + variant ) ) {
                    return ret; // with variant
                }
            } else if( auto ret = find_tile_with_season( id + "_var_" + variant ) ) {
                return ret; // with variant
            }
        } else {
            std::string_view variant_chunk = variant;
            while( !variant_chunk.empty() ) {
                if( auto ret = find_tile_with_season( id + "_" + std::string( variant_chunk ) ) ) {
                    return ret; // with variant, but vehicle parts have weird variant suffixes
                }
                const size_t next_start = variant_chunk.rfind( '_' );
                if( next_start != std::string::npos ) {
                    variant_chunk = variant_chunk.substr( 0, next_start );
                } else {
                    variant_chunk = variant_chunk.substr( 0, 0 );
                }
            }
        }
    }
    if( auto ret = find_tile_with_season( id ) ) {
        return ret; // no variant
    }

    // Then do looks_like
    switch( category ) {
        case TILE_CATEGORY::FURNITURE:
            return find_tile_looks_like_by_string_id<furn_t>( id, category,
                    looks_like_jumps_limit );
        case TILE_CATEGORY::TERRAIN:
            return find_tile_looks_like_by_string_id<ter_t>( id, category, looks_like_jumps_limit );
        case TILE_CATEGORY::FIELD:
            return find_tile_looks_like_by_string_id<field_type>( id, category,
                    looks_like_jumps_limit );
        case TILE_CATEGORY::MONSTER:
            return find_tile_looks_like_by_string_id<mtype>( id, category, looks_like_jumps_limit );
        case TILE_CATEGORY::OVERMAP_VISION_LEVEL: {
            size_t id_end = id.find( '$' );
            om_vision_level level = io::string_to_enum<om_vision_level>( id.substr( id_end + 1 ) );
            oter_vision_id vision_id( id.substr( 0, id_end ) );
            // This shouldn't fail, but better safe than sorry
            const oter_vision::level *viewed = vision_id->viewed( level );
            if( viewed != nullptr && !viewed->looks_like.empty() ) {
                return find_tile_looks_like( viewed->looks_like, TILE_CATEGORY::OVERMAP_TERRAIN, variant,
                                             looks_like_jumps_limit - 1 );
            }
            return std::nullopt;
        }
        case TILE_CATEGORY::OVERMAP_TERRAIN: {
            std::optional<tile_lookup_res> ret;
            const oter_type_str_id type_tmp( id );
            if( !type_tmp.is_valid() ) {
                return ret;
            }

            int jump_limit = looks_like_jumps_limit;
            for( const std::string &looks_like : type_tmp.obj().looks_like ) {

                ret = find_tile_looks_like( looks_like, category, "", jump_limit - 1 );
                if( ret.has_value() ) {
                    return ret;
                }

                jump_limit--;
                if( jump_limit <= 0 ) {
                    return ret;
                }
            }

            return ret;
        }

        case TILE_CATEGORY::VEHICLE_PART: {
            const int lljl = looks_like_jumps_limit - 1;
            // The unprefixed looks_like fallback above has already tried its
            // variant and base tiles. Only follow the part chain once, via vp_.
            if( !string_starts_with( id, "vp_" ) ) {
                return std::nullopt;
            }
            const vpart_id vpid( id.substr( 3 ) );
            if( !vpid.is_valid() ) {
                return std::nullopt;
            }
            const std::string &looks_like = vpid->looks_like;
            if( looks_like.empty() ) {
                return std::nullopt;
            }
            if( auto ret = find_tile_looks_like( "vp_" + looks_like, category, variant, lljl ) ) {
                return ret;
            }
            if( auto ret = find_tile_looks_like( looks_like, category, variant, lljl ) ) {
                return ret;
            }
            if( auto ret = find_tile_looks_like( looks_like, TILE_CATEGORY::FURNITURE, variant, lljl ) ) {
                return ret;
            }
            return std::nullopt;
        }

        case TILE_CATEGORY::ITEM: {
            if( !item::type_is_defined( itype_id( id ) ) ) {
                if( string_starts_with( id, "corpse_" ) ) {
                    return find_tile_looks_like(
                               "corpse", category, "", looks_like_jumps_limit - 1
                           );
                }
                return std::nullopt;
            }
            const itype *new_it = item::find_type( itype_id( id ) );
            return find_tile_looks_like( new_it->looks_like.str(), category, variant,
                                         looks_like_jumps_limit - 1 );
        }

        default:
            return std::nullopt;
    }
}

const tile_type *resolve_character_overlay( const tileset &set, bool male, const std::string &overlay,
        const std::string &variant, std::string &draw_id )
{
    const auto lookup = [&]( const std::string &key ) -> const tile_type * {
        draw_id.clear();
        str_append( draw_id, male ? "overlay_male_" : "overlay_female_", key );
        if( const auto *tile = set.find_tile_type( draw_id ) ) {
            return tile;
        }
        draw_id.clear();
        str_append( draw_id, "overlay_", key );
        if( const auto *tile = set.find_tile_type( draw_id ) ) {
            return tile;
        }
        // Some packs only supply facial hair for one body sprite.
        if( string_starts_with( key, "mutation_FACIAL_HAIR_" ) ) {
            draw_id.clear();
            str_append( draw_id, male ? "overlay_female_" : "overlay_male_", key );
            return set.find_tile_type( draw_id );
        }
        return nullptr;
    };

    const bool active = string_starts_with( overlay, "mutation_active_" );
    if( !variant.empty() ) {
        if( const auto *tile = lookup( overlay + "_var_" + variant ) ) {
            return tile;
        }
        if( active ) {
            if( const auto *tile = lookup( "mutation_" + overlay.substr( 16 ) + "_var_" + variant ) ) {
                return tile;
            }
        }
    }
    // A failed variant lookup must not strip the active state from the base lookup.
    if( const auto *tile = lookup( overlay ) ) {
        return tile;
    }
    if( string_starts_with( overlay, "mutation_" ) ) {
        const std::string id = active ? "mutation_" + overlay.substr( 16 ) : overlay;
        if( active ) {
            if( const auto *tile = lookup( id ) ) {
                return tile;
            }
        }
        if( id == "mutation_FACIAL_HAIR_BEARD_VERY_LONG" ) {
            if( const auto *tile = lookup( "mutation_FACIAL_HAIR_BEARD_LONG" ) ) {
                return tile;
            }
        }
        if( id == "mutation_FACIAL_HAIR_BEARD_VERY_LONG" || id == "mutation_FACIAL_HAIR_BEARD_LONG" ) {
            return lookup( "mutation_FACIAL_HAIR_BEARD" );
        }
        return nullptr;
    }

    const std::string prefix = string_starts_with( overlay, "worn_" ) ? "worn_" :
                               string_starts_with( overlay, "wielded_" ) ? "wielded_" : "";
    std::string id = overlay.substr( prefix.size() );
    for( int cnt = 1; cnt < 10 && !id.empty() && item::type_is_defined( itype_id( id ) ); ++cnt ) {
        id = item::find_type( itype_id( id ) )->looks_like.str();
        if( id.empty() ) {
            break;
        }
        // Inherited equipment often shares its parent's art, including
        // variants. Keep the worn/wielded prefix throughout the chain.
        if( !variant.empty() ) {
            if( const auto *tile = lookup( prefix + id + "_var_" + variant ) ) {
                return tile;
            }
        }
        if( const auto *tile = lookup( prefix + id ) ) {
            return tile;
        }
    }
    return nullptr;
}

bool cata_tiles::find_overlay_looks_like( const bool male, const std::string &overlay,
        const std::string &variant, std::string &draw_id )
{
    return resolve_character_overlay( *tileset_ptr, male, overlay, variant, draw_id ) != nullptr;
}

void cata_tiles::set_disable_occlusion( const bool val )
{
    disable_occlusion = val;
}

static unsigned animated_tile_roll( const tile_type &tile, unsigned seed )
{
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    const auto frame = std::chrono::duration_cast<std::chrono::milliseconds>( now ).count() / 17;
    const int weight = tile.fg.get_weight() > 1 ? tile.fg.get_weight() : tile.bg.get_weight();
    return weight > 0 ? ( frame + seed ) % weight : 0;
}

#if defined(ENABLE_FP3D)
static std::optional<fp3d_evolution::pose> growth_pose( const std::shared_ptr<const tileset> &set,
        const std::string &from, const std::string &to, unsigned roll, int frame )
{
    namespace evo = fp3d_evolution;
    if( !set || !fp3d_creature_attack::supports( set->get_tileset_id() ) ||
        from == to || from == "unknown_monster" || to == "unknown_monster" ) {
        return std::nullopt;
    }
    const auto skin = [&]( const std::string &id ) -> std::optional<evo::skin> {
        const auto *tile = set->find_tile_type( id );
        if( !tile || tile->fg.empty() ) {
            return std::nullopt;
        }
        const auto *images = tile->fg.pick( tile->animated ? animated_tile_roll( *tile, roll ) : roll );
        if( !images || images->empty() ) {
            return std::nullopt;
        }
        const int key = fp3d_creature_attack::art( set, images->front(), 0, frame );
        if( key >= 0 ) {
            return std::nullopt;
        }
        const auto &s = fp3d_creature_attack::thread_images().cells.at( key );
        return evo::skin{ s, { float( tile->offset.x ), float( tile->offset.y ),
                          float( s.w * tile->pixelscale ), float( s.h * tile->pixelscale ) } };
    };
    const auto a = skin( from ), b = skin( to );
    if( !a || !b || &a->s == &b->s ) {
        return std::nullopt;
    }
    return evo::draw( *a, *b, frame );
}
#endif

bool cata_tiles::draw_from_id_string_internal( const std::string &id, TILE_CATEGORY category,
        const std::string &subcategory, const tripoint_bub_ms &pos,
        int subtile, int rota, lit_level ll, int retract,
        bool apply_night_vision_goggles, int &height_3d,
        int intensity_level, const std::string &variant,
        const point &offset )
{
#if defined(ENABLE_FP3D)
    if( collecting_3d_overlays ) {
        std::string name = id;
        if( const tile_type *tile = tileset_ptr->find_tile_type( id ) ) {
            if( subtile >= 0 && subtile < static_cast<int>( multitile_keys.size() ) && tile->multitile ) {
                const auto &key = multitile_keys[subtile];
                if( std::find( tile->available_subtiles.begin(), tile->available_subtiles.end(), key ) !=
                    tile->available_subtiles.end() ) {
                    name += "_" + key;
                }
            }
        }
        fp3d_compositor::add_map_overlay( { get_map().get_abs( pos ), name, rota, {}, 0 } );
        return true;
    }
#endif
    bool nv_color_active = apply_night_vision_goggles && get_option<bool>( "NV_GREEN_TOGGLE" );
    // If the ID string does not produce a drawable tile
    // it will revert to the "unknown" tile.
    // The "unknown" tile is one that is highly visible so you kinda can't miss it :D

    const tile_type *tt = nullptr;
    std::optional<tile_lookup_res> res;

    // translate from player-relative to screen relative tile position
    point screen_pos = player_to_screen( pos.xy() );

    if( retract < 0 && ( prevent_occlusion_transp || prevent_occlusion_retract ) ) {
        if( prevent_occlusion == 0 || disable_occlusion ) {
            retract = 0;
        } else if( prevent_occlusion == 1 ) {
            retract = 100;
        } else {
            const float distance = is_isometric() ? o.distance( pos.raw().xy() ) :
                                   point( static_cast<int>( o.x + ( screentile_width / 2.0f ) ),
                                          static_cast<int>( o.y - 1 + ( screentile_height / 2.0f ) ) ).distance( pos.raw().xy() );
            const float d_min = prevent_occlusion_min_dist > 0.0 ? prevent_occlusion_min_dist :
                                tileset_ptr->get_prevent_occlusion_min_dist();
            const float d_max = prevent_occlusion_max_dist > 0.0 ? prevent_occlusion_max_dist :
                                tileset_ptr->get_prevent_occlusion_max_dist();

            const float d_range = d_max - d_min;
            const float d_slope = d_range <= 0.0f ? 100.0 : 1.0 / d_range;

            retract = static_cast<int>( 100.0 * ( 1.0 - std::clamp( ( distance - d_min ) * d_slope, 0.0f,
                                                  1.0f ) ) );
        }

        // Adding to the id like this breaks the fragile string handling that vision level uses for looks_like.
        if( prevent_occlusion_transp && retract > 0 && category != TILE_CATEGORY::OVERMAP_VISION_LEVEL ) {
            res = find_tile_looks_like( id + "_transparent", category, variant );
            if( res ) {
                tt = &res -> tile();
            }
        }
    }

    // check if there is an available intensity tile and if there is use that instead of the basic tile
    // this is only relevant for fields
    if( intensity_level > 0 ) {
        res = find_tile_looks_like( id + "_int" + std::to_string( intensity_level ), category, variant );
        if( res ) {
            tt = &res -> tile();
        }
    }
    // if a tile with intensity hasn't already been found then fall back to a base tile
    if( !res ) {
        res = find_tile_looks_like( id, category, variant );
        if( res ) {
            tt = &res -> tile();
        }
    }

    map &here = get_map();
    const std::string &found_id = res ? res->id() : id;

    if( !tt ) {
#if defined(ENABLE_FP3D)
        if( category == TILE_CATEGORY::MONSTER && zombie_step >= realtime::monster_attack::first ) {
            // The identified actor has no tile in this pack. Keep the glyph
            // perfectly still, but preserve the skill cue for this viewer.
            zombie_profile = fp3d_creature_attack::glyph;
        }
#endif
        // Use fog overlay as fallback for transparent terrain
        if( category == TILE_CATEGORY::TERRAIN && !here.dont_draw_lower_floor( tripoint_bub_ms( pos ) ) ) {
            draw_zlevel_overlay( tripoint_bub_ms( pos ), ll, height_3d );

            // t_open_air is plentiful at high z-levels
            // Skipping the rest of the fallback code will significantly improve performance
            if( id == "t_open_air" ) {
                return true;
            }
        }

        uint32_t sym = UNKNOWN_UNICODE;
        nc_color col = c_white;
        if( category == TILE_CATEGORY::FURNITURE ) {
            const furn_str_id fid( found_id );
            if( fid.is_valid() ) {
                const furn_t &f = fid.obj();
                sym = f.symbol();
                col = f.color();
            }
        } else if( category == TILE_CATEGORY::TERRAIN ) {
            const ter_str_id tid( found_id );
            if( tid.is_valid() ) {
                const ter_t &t = tid.obj();
                sym = t.symbol();
                col = t.color();
            }
        } else if( category == TILE_CATEGORY::MONSTER ) {
            const mtype_id mid( found_id );
            if( mid.is_valid() ) {
                const mtype &mt = mid.obj();
                sym = UTF8_getch( mt.sym );
                col = mt.color;
            }
        } else if( category == TILE_CATEGORY::VEHICLE_PART ) {
            const vpart_id vpid( string_starts_with( found_id, "vp_" ) ? found_id.substr( 3 ) : found_id );
            if( vpid.is_valid() ) {
                const vpart_info &vpi = *vpid;
                if( vpi.variants.count( variant ) ) {
                    const vpart_variant &vv = vpi.variants.at( variant );
                    if( subtile == open_ ) {
                        sym = '\'';
                    } else {
                        sym = vv.get_symbol_curses( 90_degrees * rota, subtile == broken );
                    }
                    col = vpi.color;
                    subtile = -1;
                    rota = 0;
                } else if( ll != lit_level::MEMORIZED ) {
                    debugmsg( "invalid variant '%s' on vpart_id '%s'", variant, vpid.str() );
                }
            } else if( ll != lit_level::MEMORIZED ) {
                debugmsg( "invalid vpart_id '%s'", vpid.str() );
            }
        } else if( category == TILE_CATEGORY::FIELD ) {
            const field_type_id fid = field_type_id( found_id );
            sym = fid->get_intensity_level().symbol;
            col = fid->get_intensity_level().color;
        } else if( category == TILE_CATEGORY::TRAP ) {
            const trap_str_id tmp( found_id );
            if( tmp.is_valid() ) {
                const trap &t = tmp.obj();
                sym = t.sym;
                col = t.color;
            }
        } else if( category == TILE_CATEGORY::ITEM ) {
            item tmp;
            if( string_starts_with( found_id, "corpse_" ) ) {
                tmp = item( itype_corpse, calendar::turn_zero );
            } else {
                tmp = item( itype_id( found_id ), calendar::turn_zero );
            }
            if( !variant.empty() ) {
                tmp.set_itype_variant( variant );
            } else {
                tmp.clear_itype_variant();
            }
            sym = static_cast<uint8_t>( tmp.symbol().empty() ? ' ' : tmp.symbol().front() );
            col = tmp.color();
        } else if( category == TILE_CATEGORY::OVERMAP_WEATHER ) {
            const weather_type_id weather_def( id );
            if( weather_def.is_valid() ) {
                sym = weather_def->symbol;
                col = weather_def->map_color;
            }
        } else if( category == TILE_CATEGORY::OVERMAP_VISION_LEVEL ) {
            size_t id_end = id.find( '$' );
            om_vision_level level = io::string_to_enum<om_vision_level>( id.substr( id_end + 1 ) );
            oter_vision_id vision_id( id.substr( 0, id_end ) );
            // if we have gotten this far, this call can't fail, because the id never would have
            // been generated to get it. Nonetheless, better safe than sorry
            if( const oter_vision::level *viewed = vision_id->viewed( level ) ) {
                sym = viewed->symbol;
                col = viewed->color;
            }
        } else if( category == TILE_CATEGORY::OVERMAP_TERRAIN ) {
            const oter_type_str_id tmp( id );
            if( tmp.is_valid() ) {
                if( !tmp->is_linear() ) {
                    // if rota is for a omt with connections, it can be outside the bounds of
                    // om_direction::type. We can't do anything about that now, so just stay inbounds
                    rota %= om_direction::size;
                    sym = tmp->get_rotated( static_cast<om_direction::type>( rota ) )->get_uint32_symbol();
                } else {
                    sym = tmp->get_uint32_symbol();
                }
                col = tmp->get_color();
            }
        } else if( category == TILE_CATEGORY::OVERMAP_NOTE ) {
            sym = static_cast<uint8_t>( id[5] );
            col = color_from_string( id.substr( 7, id.length() - 1 ) );
        }
        // Special cases for walls
        switch( sym ) {
            case LINE_XOXO:
            case LINE_XOXO_UNICODE:
                sym = LINE_XOXO_C;
                break;
            case LINE_OXOX:
            case LINE_OXOX_UNICODE:
                sym = LINE_OXOX_C;
                break;
            case LINE_XXOO:
            case LINE_XXOO_UNICODE:
                sym = LINE_XXOO_C;
                break;
            case LINE_OXXO:
            case LINE_OXXO_UNICODE:
                sym = LINE_OXXO_C;
                break;
            case LINE_OOXX:
            case LINE_OOXX_UNICODE:
                sym = LINE_OOXX_C;
                break;
            case LINE_XOOX:
            case LINE_XOOX_UNICODE:
                sym = LINE_XOOX_C;
                break;
            case LINE_XXXO:
            case LINE_XXXO_UNICODE:
                sym = LINE_XXXO_C;
                break;
            case LINE_XXOX:
            case LINE_XXOX_UNICODE:
                sym = LINE_XXOX_C;
                break;
            case LINE_XOXX:
            case LINE_XOXX_UNICODE:
                sym = LINE_XOXX_C;
                break;
            case LINE_OXXX:
            case LINE_OXXX_UNICODE:
                sym = LINE_OXXX_C;
                break;
            case LINE_XXXX:
            case LINE_XXXX_UNICODE:
                sym = LINE_XXXX_C;
                break;
            default:
                // sym goes unchanged
                break;
        }

        if( sym != 0 && sym < 256 ) {
            std::string generic_id = get_ascii_tile_id( sym, ascii_foreground( col ), -1 );

            // do not rotate fallback tiles!
            if( sym != LINE_XOXO_C && sym != LINE_OXOX_C ) {
                rota = 0;
            }
            if( tileset_ptr->find_tile_type( generic_id ) ) {
                return draw_from_id_string_internal( generic_id, pos, subtile, rota,
                                                     ll, retract, nv_color_active, height_3d );
            }
            // Try again without color this time (using default color).
            generic_id = get_ascii_tile_id( sym, -1, -1 );
            if( tileset_ptr->find_tile_type( generic_id ) ) {
                return draw_from_id_string_internal( generic_id, pos, subtile, rota,
                                                     ll, retract, nv_color_active, height_3d );
            }
        }
    }

    // if id is not found, try to find a tile for the category+subcategory combination
    const std::string &category_id = TILE_CATEGORY_IDS[static_cast<size_t>( category )];
    if( !tt ) {
        if( !category_id.empty() && !subcategory.empty() ) {
            tt = tileset_ptr->find_tile_type( "unknown_" + category_id + "_" + subcategory );
        }
    }

    // if at this point we have no tile, try just the category
    if( !tt ) {
        if( !category_id.empty() ) {
            tt = tileset_ptr->find_tile_type( "unknown_" + category_id );
        }
    }

    // if we still have no tile, we're out of luck, fall back to unknown
    if( !tt ) {
        tt = tileset_ptr->find_tile_type( "unknown" );
    }

    //  this really shouldn't happen, but the tileset creator might have forgotten to define
    // an unknown tile
    if( !tt ) {
        return false;
    }

    const tile_type &display_tile = *tt;
    // check to see if the display_tile is multitile, and if so if it has the key related to
    // subtile
    if( subtile != -1 && display_tile.multitile ) {
        const auto &display_subtiles = display_tile.available_subtiles;
        const auto end = std::end( display_subtiles );
        if( std::find( begin( display_subtiles ), end, multitile_keys[subtile] ) != end ) {
            // append subtile name to tile and re-find display_tile
            return draw_from_id_string_internal(
                       found_id + "_" + multitile_keys[subtile], category, subcategory, pos, -1, rota, ll,
                       retract, nv_color_active, height_3d, 0, "", point() );
        }
    }

    // seed the PRNG to get a reproducible random int
    // TODO: faster solution here
    unsigned int seed = 0;
    creature_tracker &creatures = get_creature_tracker();
    // TODO: determine ways other than category to differentiate more types of sprites
    switch( category ) {
        case TILE_CATEGORY::TERRAIN:
        case TILE_CATEGORY::FIELD:
        case TILE_CATEGORY::LIGHTING:
            // stationary map tiles, seed based on map coordinates
            seed = simple_point_hash( here.get_abs( pos ).raw().xy() );
            break;
        case TILE_CATEGORY::VEHICLE_PART:
            // vehicle parts, seed based on coordinates within the vehicle
            // TODO: also use some vehicle id, for less predictability
        {
            // new scope for variable declarations
            const auto vp_override = vpart_override.find( tripoint_bub_ms( pos ) );
            const bool vp_overridden = vp_override != vpart_override.end();
            if( vp_overridden ) {
                const vpart_id &vp_id = std::get<0>( vp_override->second );
                if( vp_id ) {
                    const point_rel_ms &mount = std::get<4>( vp_override->second );
                    seed = simple_point_hash( mount.raw() );
                }
            } else {
                const optional_vpart_position vp = here.veh_at( pos );
                if( vp ) {
                    seed = simple_point_hash( vp->mount_pos().raw() );
                }
            }
        }
        break;
        case TILE_CATEGORY::FURNITURE: {
            // If the furniture is not movable, we'll allow seeding by the position
            // since we won't get the behavior that occurs where the tile constantly
            // changes when the player grabs the furniture and drags it, causing the
            // seed to change.
            const furn_str_id fid( found_id );
            if( fid.is_valid() ) {
                const furn_t &f = fid.obj();
                if( !f.is_movable() ) {
                    seed = simple_point_hash( here.get_abs( pos ).raw().xy() );
                }
            }
        }
        break;
        case TILE_CATEGORY::OVERMAP_WEATHER:
        case TILE_CATEGORY::OVERMAP_TERRAIN:
        case TILE_CATEGORY::OVERMAP_VISION_LEVEL:
        case TILE_CATEGORY::MAP_EXTRA:
            seed = simple_point_hash( pos.raw().xy() );
            break;
        case TILE_CATEGORY::NONE:
            // graffiti
            if( found_id == "graffiti" ) {
                seed = std::hash<std::string> {}( here.graffiti_at( pos ) );
            } else if( string_starts_with( found_id, "graffiti" ) ) {
                seed = simple_point_hash( here.get_abs( pos ).raw().xy() );
            }
            break;
        case TILE_CATEGORY::ITEM:
        case TILE_CATEGORY::TRAP:
        case TILE_CATEGORY::BULLET:
            // TODO: come up with ways to make random sprites consistent for these types
            break;
        case TILE_CATEGORY::HIT_ENTITY:
            seed = hit_sprite_seed;
            break;
        case TILE_CATEGORY::WEATHER:
            seed = rng_bits(); // Doesn't need to be deterministic
            break;
        case TILE_CATEGORY::MONSTER:
#if defined(ENABLE_FP3D)
            // Several realtime bodies may share this tile. Use the one being drawn.
            if( realtime::life::drawing ) {
                seed = tile_variation::entity_seed( realtime::life::drawing );
                break;
            }
            if( drawing_monster ) {
                seed = tile_variation::monster_seed( *drawing_monster );
                break;
            }
#endif
            if( monster_override.find( tripoint_bub_ms( pos ) ) == monster_override.end() ) {
                if( const monster *mon = creatures.creature_at<monster>( pos ) ) {
                    seed = tile_variation::monster_seed( *mon );
                }
            }
            break;
        default:
            // player
            if( string_starts_with( found_id, "player_" ) ) {
                seed = std::hash<std::string> {}( get_player_character().name );
                break;
            }
            // NPC
            if( string_starts_with( found_id, "npc_" ) ) {
                if( npc *const guy = creatures.creature_at<npc>( pos ) ) {
                    seed = guy->getID().get_value();
                    break;
                }
            }
    }

    // make sure we aren't going to rotate the tile if it shouldn't be rotated
    if( !display_tile.rotates && !( category == TILE_CATEGORY::NONE )
        && !( category == TILE_CATEGORY::MONSTER ) ) {
        rota = 0;
    }

    unsigned int loc_rand = 0;
    // only bother mixing up a hash/random value if the tile has some sprites to randomly pick
    // between
    if( display_tile.fg.size() > 1 || display_tile.bg.size() > 1 ) {
        loc_rand = tile_variation::mix_seed( seed );

        // idle tile animations:
        if( display_tile.animated ) {
            loc_rand = animated_tile_roll( display_tile, loc_rand );
        }
    }

    if( ! prevent_occlusion_retract ) {
        retract = 0;
    }

    // Sprite direction arrays in orthographic tilesets use the north frame as
    // the canonical overhead view. In realtime, rotate that art with the vehicle
    // instead of selecting east/west side-view alternatives by part type.
    const bool prefer_vehicle_top = drawing_realtime_vehicles &&
                                    category == TILE_CATEGORY::VEHICLE_PART &&
                                    ll != lit_level::MEMORIZED;
    fp3d_vegetation::pose foliage;
#if defined(ENABLE_FP3D)
    if( plant_wind.active() && res && ll != lit_level::MEMORIZED && pos.z() >= 0 &&
        ( category == TILE_CATEGORY::TERRAIN || category == TILE_CATEGORY::FURNITURE ) &&
        here.is_outside( pos ) ) {
        // Use the original layer, even for a seasonal or connected sprite.
        if( category == TILE_CATEGORY::TERRAIN && !terrain_override.count( pos ) ) {
            const ter_t &ter = here.ter( pos ).obj();
            foliage = plant_wind.sample( ter, ter.id.str(), here.get_abs( pos ).xy() );
        } else if( category == TILE_CATEGORY::FURNITURE && !furniture_override.count( pos ) ) {
            const furn_t &furn = here.furn( pos ).obj();
            foliage = plant_wind.sample( furn, furn.id.str(), here.get_abs( pos ).xy() );
        }
    }
    if( category == TILE_CATEGORY::FURNITURE || category == TILE_CATEGORY::ITEM ) {
        screen_pos += dragged_sprite_pixels;
    }
    if( !shaking_doors.empty() && ll != lit_level::MEMORIZED &&
        ( category == TILE_CATEGORY::TERRAIN || category == TILE_CATEGORY::FURNITURE ) ) {
        // A connected door may be drawn via a sub-tile or a looks_like alias.
        // Match the underlying object, never the floor or occupant at that cell.
        const auto &object = category == TILE_CATEGORY::TERRAIN ? here.ter( pos ).obj().id.str() :
                             here.furn( pos ).obj().id.str();
        screen_pos.x += fp3d_debris::shift( shaking_doors, here.get_abs( pos ), object );
    }
#endif
    draw_tile_at( display_tile, screen_pos, loc_rand, rota, ll,
                  nv_color_active, retract, height_3d, offset, prefer_vehicle_top, foliage );

    return true;
}

#if defined(ENABLE_FP3D)
bool tileset::character_ground_shadow( const tile_type &tile ) const
{
    // In these packs the background of the four standard human bases is
    // a floor shadow. Equipment, mutations and background-only art stay intact.
    return !tile.bg.empty() && !tile.fg.empty() &&
           ( tileset_id == "UNDEAD_PEOPLE_BASE" || fp3d_creature_walk::is_ultica( tileset_id ) ) &&
           ( &tile == find_tile_type( "player_male" ) || &tile == find_tile_type( "player_female" ) ||
             &tile == find_tile_type( "npc_male" ) || &tile == find_tile_type( "npc_female" ) );
}

std::pair<float, float> texture::crown_bounds() const
{
    if( crown.first >= 0.f ) {
        return crown;
    }
    // Trees and saplings often share an atlas cell size but not a silhouette.
    // Measure the original sprite once, independent of zoom or lighting.
    const auto empty_row = [&]( int y ) {
        for( int x = 0; x < srcrect.w; ++x ) {
            if( alpha->opaque( srcrect.x + x, srcrect.y + y ) ) {
                return false;
            }
        }
        return true;
    };
    int first = 0;
    int end = srcrect.h;
    if( alpha ) {
        while( first < end && empty_row( first ) ) {
            ++first;
        }
        while( end > first && empty_row( end - 1 ) ) {
            --end;
        }
    }
    // Stay above the fork even on short crowns. Everything from this
    // source row down (including trunk, roots and shadow) is rigid.
    const int hinge = first + ( end - first ) * 45 / 100;
    crown = { first / float( srcrect.h ), hinge / float( srcrect.h ) };
    return crown;
}

// Keep moving sprite edges inside their own atlas cell. Only guard the
// exterior: insetting every limb or one-pixel strip would open seams.
namespace
{
struct sprite_atlas_uv {
    float inset;
    const SDL_Rect &src;
    const SDL_Texture *tex;

    sprite_atlas_uv( SDL_Renderer *renderer, SDL_Texture *texture, const SDL_Rect &rect ) :
        inset( 0.f ), src( rect ), tex( texture ) {
        // SDL software geometry truncates source edges to whole texels.
        // An inward offset there would erase the last column and row.
        if( std::string_view( SDL_GetRendererName( renderer ) ) != "software" ) {
            SDL_ScaleMode mode = SDL_SCALEMODE_NEAREST;
            SDL_GetTextureScaleMode( texture, &mode );
            inset = mode == SDL_SCALEMODE_LINEAR ? .5f : .03125f;
        }
    }

    float edge( float t, int origin, int size, int total ) const {
        const float pos = t * size;
        const float nearest = std::round( pos );
        // Preserve fractional leg joints. Snap only floating point noise
        // on exact pixel boundaries, including mirrored coordinates.
        if( nearest >= inset && nearest <= size - inset && std::abs( pos - nearest ) < .0001f ) {
            return fp3d_creature_attack::texel_edge( t, origin, size, total );
        }
        return ( origin + std::clamp( pos, inset, size - inset ) ) / total;
    }

    ImVec2 operator()( float u, float v ) const {
        return { edge( u, src.x, src.w, tex->w ), edge( v, src.y, src.h, tex->h ) };
    }

    template<typename Emit>
    void movement( int variant, int frame, bool mirror, Emit emit ) const {
        using fp3d_creature_walk::movement_mesh;
        if( !mirror || inset > 0 ) {
            movement_mesh( variant, frame, mirror, false, emit );
            return;
        }
        // SDL software triangles include the left boundary of a sloped quad.
        // With reversed UVs this can read x == width. Draw the outer texel
        // column forwards, keeping its original width, colour and silhouette.
        struct corner {
            float u, v, x, y;
        };
        corner q[4];
        int n = 0;
        movement_mesh( variant, frame, true, false, [&]( float u, float v, float x, float y ) {
            q[n++] = { u, v, x, y };
            if( n != 4 ) {
                return;
            }
            n = 0;
            auto &[a, b, c, d] = q;
            const bool slope = a.x != d.x || b.x != c.x || a.y != b.y || c.y != d.y;
            if( slope && a.u == 0 && d.u == 0 && b.u == c.u && b.u > 0 ) {
                const float strip = std::min( b.u, 1.f / src.w );
                const float t = strip / b.u;
                const auto split = [t, strip]( corner l, corner r ) {
                    return corner{ strip, l.v + t * ( r.v - l.v ),
                                   l.x + t * ( r.x - l.x ), l.y + t * ( r.y - l.y ) };
                };
                const auto lo = split( a, b ), hi = split( d, c );
                emit( strip, a.v, a.x, a.y );
                emit( 0.f, lo.v, lo.x, lo.y );
                emit( 0.f, hi.v, hi.x, hi.y );
                emit( strip, d.v, d.x, d.y );
                if( t == 1.f ) {
                    return;
                }
                a = lo;
                d = hi;
            }
            for( const auto &p : q ) {
                emit( p.u, p.v, p.x, p.y );
            }
        } );
    }
};

// Only bend cutout foliage. The ordinary sprite path keeps opaque ground tiles
// pixel-identical to calm weather, including atlases with transparent padding.
template<typename DrawTrunk>
bool draw_foliage( SDL_Renderer *renderer, ImDrawList *list, SDL_Texture *atlas,
                   const SDL_Rect &src, const texture &art, const SDL_FRect &dst, float tile_height,
                   fp3d_vegetation::pose pose, int turns, const DrawTrunk &draw_trunk )
{
    if( pose.ground_cover && dst.h <= tile_height ) {
        return false;
    }
    const float left = std::max( 0.f, .5f - .499f * tile_height / dst.w );
    const float top = std::max( 0.f, 1.f - .999f * tile_height / dst.h );
    if( art.opaque( left, top ) && art.opaque( .999f - left, top ) &&
        art.opaque( left, .999f ) && art.opaque( .999f - left, .999f ) ) {
        return false;
    }
    float tip = 0.f;
    float split = 1.f - std::min( 1.f, tile_height / dst.h ) * ( pose.ground_cover ? 1.f : pose.base );
    int cut = 0;
    if( pose.tree ) {
        if( turns != 0 ) {
            return false; // No reliable upright silhouette on rotated fallback art.
        }
        std::tie( tip, split ) = art.crown_bounds();
        cut = std::lround( dst.y + split * dst.h );
        split = ( cut - dst.y ) / dst.h;
    }
    if( split <= tip ) {
        return false;
    }
    const float reach = std::min( tile_height, ( split - tip ) * dst.h );
    const float crest = tip + .25f * ( split - tip );
    const sprite_atlas_uv uv( renderer, atlas, src );
    // A full-size, clipped copy keeps the trunk's original texel sampling even
    // at fractional zoom, where splitting its triangles changes rounding.
    const float rows[] = { 0.f, crest, split, 1.f };
    SDL_Vertex vertices[8];
    constexpr int indices[] = { 0, 1, 3, 0, 3, 2, 2, 3, 5, 2, 5, 4, 4, 5, 7, 4, 7, 6 };
    const int count = pose.tree ? 3 : 4;
    const int index_count = ( count - 1 ) * 6;
    for( int row = 0; row < count; ++row ) {
        const float v = rows[row];
        const float offset = row < 2 ? reach : 0.f;
        for( int col = 0; col < 2; ++col ) {
            const SDL_FPoint pos{ dst.x + col * dst.w + pose.bend * offset, dst.y + v * dst.h };
            float s = col;
            float t = v;
            for( int i = 0; i < turns; ++i ) {
                const float next = 1.f - t;
                t = s;
                s = next;
            }
            const auto tex = row < 2 ? uv( s, t ) :
                             ImVec2( ( src.x + s * src.w ) / atlas->w, ( src.y + t * src.h ) / atlas->h );
            vertices[row * 2 + col] = { pos, { 1, 1, 1, 1 }, { tex.x, tex.y } };
        }
    }
    if( list ) {
        list->PushTextureID( reinterpret_cast<ImTextureID>( atlas ) );
        list->PrimReserve( index_count, count * 2 );
        for( int i = 0; i < index_count; ++i ) {
            list->PrimWriteIdx( static_cast<ImDrawIdx>( list->_VtxCurrentIdx + indices[i] ) );
        }
        for( int i = 0; i < count * 2; ++i ) {
            const auto &p = vertices[i];
            list->PrimWriteVtx( { p.position.x, p.position.y }, { p.tex_coord.x, p.tex_coord.y }, IM_COL32_WHITE );
        }
        list->PopTextureID();
    } else if( !SDL_RenderGeometry( renderer, atlas, vertices, count * 2, indices, index_count ) ) {
        return false;
    }
    if( pose.tree ) {
        draw_trunk( cut );
    }
    return true;
}
} // namespace

bool texture::render_zombie_walk( const SDL_Renderer_Ptr &renderer, const SDL_FRect &rect,
                                  int variant, int frame, bool mirror,
                                  const fp3d_evolution::layer *growth ) const
{
    const auto *profile = variant >= fp3d_creature_walk::first_gait ?
                          &fp3d_creature_walk::movement_body( variant ) : nullptr;
    const bool falling = ( frame >= fp3d_zombie_fall::first && frame <= fp3d_zombie_fall::last ) ||
                         realtime::life::special( frame );
    if( !sdl_texture_ptr || ( !falling && variant >= 0 && ( srcrect.w != ( profile ? profile->width : 32 ) ||
                                           srcrect.h != ( profile ? profile->height : 32 ) ) ) ) {
        return false;
    }
    // Pixel translations may need one quad per texel. Reuse the scratch
    // buffer across draws without growing the stack for ordinary walking.
    static thread_local std::vector<SDL_Vertex> vertices;
    static thread_local std::vector<int> indices;
    const size_t pieces = falling ? ( profile ? profile->width * profile->height : 32 * 32 ) :
                          fp3d_creature_walk::max_pose_pieces;
    if( vertices.size() < pieces * 4 ) {
        vertices.resize( pieces * 4 );
        indices.resize( pieces * 6 );
    }
    int count = 0;
    int used = 0;
    const sprite_atlas_uv sample( renderer.get(), sdl_texture_ptr.get(), srcrect );
    const auto vertex = [&]( float u, float v, float x, float y ) {
        if( mirror ) {
            u = 1.f - u;
        }
        if( static_cast<size_t>( count ) == vertices.size() ) {
            vertices.resize( vertices.size() * 2 );
            indices.resize( indices.size() * 2 );
        }
        const auto uv = sample( u, v );
        const auto offset = [&]( float t, int size, float extent ) {
            return !growth && variant < 0 && !falling ? fp3d_creature_attack::pixel_offset( t, size, extent ) :
                   t * extent;
        };
        vertices[count++] = { { rect.x + offset( x, srcrect.w, rect.w ),
                rect.y + offset( y, srcrect.h, rect.h ) }, { 1.f, 1.f, 1.f, 1.f },
            { uv.x, uv.y } };
        if( count % 4 == 0 ) {
            for( int i : { 0, 1, 2, 0, 2, 3 } ) {
                indices[used++] = count - 4 + i;
            }
        }
    };
    if( growth ) {
        growth->mesh( mirror, vertex );
    } else {
        sample.movement( variant, frame, mirror, vertex );
    }
    if( !SDL_RenderGeometry( renderer.get(), sdl_texture_ptr.get(), vertices.data(), count, indices.data(), used ) ) {
        return false;
    }
    if( growth ) {
        return true;
    }
    count = used = 0;
    fp3d_creature_attack::cast_fx( variant, frame, mirror, [&]( const fp3d_creature_attack::accent &p ) {
        if( static_cast<size_t>( count ) == vertices.size() ) {
            vertices.resize( vertices.size() * 2 );
            indices.resize( indices.size() * 2 );
        }
        const SDL_FColor color{ ( p.rgb >> 16 ) / 255.f, ( p.rgb >> 8 & 255 ) / 255.f,
                                ( p.rgb & 255 ) / 255.f, 1.f };
        const auto corner = [&]( float u, float v ) {
            vertices[count++] = { { rect.x + u * rect.w, rect.y + v * rect.h }, color, {} };
        };
        corner( p.l, p.b );
        corner( p.r, p.b );
        corner( p.r, p.t );
        corner( p.l, p.t );
        for( int i : { 0, 1, 2, 0, 2, 3 } ) {
            indices[used++] = count - 4 + i;
        }
    } );
    return !count || SDL_RenderGeometry( renderer.get(), nullptr, vertices.data(), count, indices.data(), used );
}
#endif

static const texture *lit_sprite( const tileset &tiles, int index, lit_level light, bool night_vision )
{
    const texture *variant = nullptr;
    if( light == lit_level::MEMORIZED ) {
        variant = tiles.get_memory_tile( index );
    } else if( night_vision ) {
        variant = light == lit_level::LOW ? tiles.get_night_tile( index ) :
                  tiles.get_overexposed_tile( index );
    } else if( light == lit_level::LOW ) {
        variant = tiles.get_shadow_tile( index );
    }
    return variant ? variant : tiles.get_tile( index );
}

bool cata_tiles::draw_sprite_at(
    const tile_type &tile, const weighted_int_list<std::vector<int>> &svlist,
    const point &p, unsigned int loc_rand, bool rota_fg, int rota, lit_level ll,
    bool apply_night_vision_goggles, int retract, int &height_3d, const point &offset,
    bool prefer_vehicle_top, fp3d_vegetation::pose foliage )
{
    const std::vector<int> *picked = svlist.pick( loc_rand );
    if( !picked ) {
        return true;
    }
    const std::vector<int> &spritelist = *picked;
    if( spritelist.empty() ) {
        return true;
    }

    int ret = 0;
    // blit foreground based on rotation
    bool rotate_sprite = false;
    int sprite_num = 0;
    if( !rota_fg && spritelist.size() == 1 ) {
        // don't rotate, a background tile without manual rotations
        rotate_sprite = false;
        sprite_num = 0;
    } else if( spritelist.size() == 1 ) {
        // just one tile, apply SDL sprite rotation if not in isometric mode
        rotate_sprite = true;
        sprite_num = 0;
    } else {
        // multiple rotated tiles defined, don't apply sprite rotation after picking one
        rotate_sprite = false;
        // two tiles, tile 0 is N/S, tile 1 is E/W
        // four tiles, 0=N, 1=E, 2=S, 3=W
        // extending this to more than 4 rotated tiles will require changing rota to degrees
        sprite_num = rota % spritelist.size();
    }

    const bool vehicle_top_frame = prefer_vehicle_top && ( vehicle_tile || spritelist.size() > 1 );
    if( vehicle_top_frame ) {
        sprite_num = 0;
        // Also turn the overhead sprite for vehicles on the ordinary grid path.
        rotate_sprite = true;
    }
    const int sprite_index = spritelist[sprite_num];
    const texture *sprite_tex = lit_sprite( *tileset_ptr, sprite_index, ll, apply_night_vision_goggles );

    if( !sprite_tex || !sprite_tex->sdl_texture_ptr ) {
        sprite_tex = tileset_ptr->get_tile( sprite_index );
    }
    if( !sprite_tex || !sprite_tex->sdl_texture_ptr ) {
        return false;
    }
    int width = 0;
    int height = 0;
    std::tie( width, height ) = sprite_tex->dimension();

    const point &tile_offset = retract <= 0
                               ? tile.offset
                               : ( retract >= 100
                                   ? tile.offset_retracted
                                   : tile.offset
                                   + ( ( tile.offset_retracted - tile.offset ) * retract ) / 100
                                 );
    SDL_Rect destination;
    // Using divide_round_down because the offset might be negative.
    destination.x = p.x + divide_round_down( ( tile_offset.x + offset.x ) * tile_width,
                    tileset_ptr->get_tile_width() );
    destination.y = p.y + divide_round_down( ( tile_offset.y + offset.y - height_3d ) * tile_width,
                    tileset_ptr->get_tile_width() );
    destination.w = width * tile_width * tile.pixelscale / tileset_ptr->get_tile_width();
    destination.h = height * tile_height * tile.pixelscale / tileset_ptr->get_tile_height();

    if( vehicle_tile ) {
        const auto &transform = *vehicle_tile;
        const std::array<SDL_FPoint, 4> uv = {{{ 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 }}};
        std::array<SDL_FPoint, 4> corners;
        for( std::size_t i = 0; i < corners.size(); ++i ) {
            const double x = ( tile_offset.x + offset.x + uv[i].x * width * tile.pixelscale ) /
                             tileset_ptr->get_tile_width() - 0.5;
            const double y = ( tile_offset.y + offset.y + uv[i].y * height * tile.pixelscale ) /
                             tileset_ptr->get_tile_height() - 0.5;
            const auto vertex = fp3d_vehicle_tile::corner( transform.pivot.x,
                                transform.pivot.y - height_3d * tile_width / double( tileset_ptr->get_tile_width() ),
                                tile_width, tile_height, transform.mount_x, transform.mount_y,
                                transform.c, transform.s, x, y, vehicle_top_frame );
            corners[i] = { vertex.first, vertex.second };
        }
        printErrorIf( !sprite_tex->render_quad( renderer, corners, 1.f, true ), "SDL_RenderGeometry failed" );
        height_3d += tile.height_3d;
        return true;
    }

#if defined(ENABLE_FP3D)
    if( foliage.animated && destination.w > 0 && destination.h > 0 ) {
        const int turns = rotate_sprite && !is_isometric() ? rota % 4 : 0;
        const texture *art = tileset_ptr->get_tile( sprite_index );
        if( art && turns >= 0 && ( turns % 2 == 0 || destination.w == destination.h ) ) {
            const SDL_FRect rect{ float( destination.x ), float( destination.y ),
                                  float( destination.w ), float( destination.h ) };
            const auto trunk = [&]( int cut ) {
                SDL_Rect visible{ destination.x, cut, destination.w, destination.y + destination.h - cut };
                SDL_Rect clip{};
                const bool clipped = SDL_RenderClipEnabled( renderer.get() );
                if( clipped ) {
                    SDL_GetRenderClipRect( renderer.get(), &clip );
                    if( !SDL_GetRectIntersection( &clip, &visible, &visible ) ) {
                        return;
                    }
                }
                SDL_SetRenderClipRect( renderer.get(), &visible );
                sprite_tex->render_copy_ex( renderer, &destination, 0, nullptr, SDL_FLIP_NONE );
                SDL_SetRenderClipRect( renderer.get(), clipped ? &clip : nullptr );
            };
            if( draw_foliage( renderer.get(), nullptr, sprite_tex->sdl_texture_ptr.get(),
                              sprite_tex->srcrect, *art, rect, tile_height, foliage, turns, trunk ) ) {
                if( !next_wind_frame ) {
                    next_wind_frame = SDL_GetTicks() + 33;
                }
                height_3d += tile.height_3d;
                return true;
            }
        }
    }
    const bool walking_zombie = zombie_step >= 0 && rota_fg &&
                                ( zombie_step >= fp3d_zombie_fall::first ||
                                  zombie_profile >= fp3d_creature_walk::first_profile || svlist.size() == 35 );
    if( ( drawing_character_step.active || walking_zombie ) && !collecting_3d_overlays &&
        ( !rotate_sprite || rota == 0 || rota == -1 ) ) {
        // Body, clothes and held overlays share the same subpixel placement.
        const auto &step = drawing_character_step;
        const float anchor_x = p.x + .5f * tile_width;
        const float anchor_y = p.y + tile_height;
        const bool shadow = !rota_fg && tileset_ptr->character_ground_shadow( tile );
        const auto transform = shadow ? fp3d_sprite_walk::transform{} : step.placement( tile_height );
        const point_bub_ms tile_zero{};
        const point origin = player_to_screen( tile_zero );
        const point dx = player_to_screen( point_bub_ms( 1, 0 ) ) - origin;
        const point dy = player_to_screen( point_bub_ms( 0, 1 ) ) - origin;
        const float ox = step.x * dx.x + step.y * dy.x;
        const float oy = step.x * dx.y + step.y * dy.y;
        const auto corner = [&]( float x, float y ) -> SDL_FPoint {
            const auto vertex = transform.project( x - anchor_x, anchor_y - y );
            return { anchor_x + ox + vertex.x, anchor_y + oy - vertex.y };
        };
        const float x0 = destination.x;
        const float x1 = destination.x + destination.w;
        const float y0 = destination.y;
        const float y1 = destination.y + destination.h;
        const bool flip = rotate_sprite && rota == -1;
        const std::array<SDL_FPoint, 4> corners = {{
                corner( flip ? x1 : x0, y0 ), corner( flip ? x0 : x1, y0 ),
                corner( flip ? x0 : x1, y1 ), corner( flip ? x1 : x0, y1 )
            }};
        if( drawing_occupant && !shadow ) {
            const auto center = corner( ( x0 + x1 ) * .5f, ( y0 + y1 ) * .5f );
            const SDL_FRect rect{ center.x - ( x1 - x0 ) * .5f, center.y - ( y1 - y0 ) * .5f,
                                 x1 - x0, y1 - y0 };
            monster_sprites.push_back( { drawing_occupant->pos_abs(), drawing_monster,
                                        *tileset_ptr->get_tile( sprite_index ), rect, step.tilt,
                                        flip ? SDL_FLIP_HORIZONTAL : SDL_FLIP_NONE,
                                        drawing_occupant->realtime_entity_id() } );
        }
        bool animated = false;
        if( walking_zombie && growth_layer ) {
            animated = sprite_tex->render_zombie_walk( renderer, { x0 + ox, y0 + oy, x1 - x0, y1 - y0 },
                       -1, zombie_step, flip, growth_layer );
        } else if( walking_zombie && zombie_step >= realtime::monster_attack::first &&
            zombie_step <= realtime::monster_attack::maximum && zombie_profile != 1 ) {
            const int art = zombie_profile == fp3d_creature_attack::glyph ? zombie_profile :
                            fp3d_creature_attack::art( tileset_ptr, sprite_index, zombie_profile, zombie_step );
            animated = art && sprite_tex->render_zombie_walk( renderer,
                       { x0 + ox, y0 + oy, x1 - x0, y1 - y0 }, art, zombie_step, flip );
        } else if( walking_zombie && zombie_step >= fp3d_zombie_fall::first && ( zombie_step <= fp3d_zombie_fall::last || realtime::life::special( zombie_step ) ) ) {
            animated = sprite_tex->render_zombie_walk( renderer, { x0 + ox, y0 + oy, x1 - x0, y1 - y0 },
                       fp3d_creature_walk::fall_art( tileset_ptr, zombie_profile, sprite_index ), zombie_step, flip );
        } else if( walking_zombie && zombie_profile >= fp3d_creature_walk::first_ultica ) {
            const int pose = tile.animated ? 0 :
                             fp3d_creature_walk::ultica_art( tileset_ptr, zombie_profile, sprite_index );
            animated = pose && sprite_tex->render_zombie_walk( renderer,
                       { x0 + ox, y0 + oy, x1 - x0, y1 - y0 }, pose, zombie_step, flip );
        } else if( walking_zombie ) {
            int variant = 0;
            for( const auto &entry : svlist ) {
                ++variant;
                if( &entry.obj == picked ) {
                    animated = sprite_tex->render_zombie_walk( renderer, { x0 + ox, y0 + oy, x1 - x0, y1 - y0 },
                               zombie_profile == 1 ? variant : zombie_profile, zombie_step, flip );
                    break;
                }
            }
        }
        if( !animated ) {
            printErrorIf( !sprite_tex->render_quad( renderer, corners, 1.f, true ), "SDL_RenderGeometry failed" );
        }
        height_3d += tile.height_3d;
        return true;
    }
#endif

    if( rotate_sprite ) {
        if( rota == -1 ) {
            // flip horizontally
            ret = sprite_tex->render_copy_ex(
                      renderer, &destination, 0, nullptr,
                      static_cast<SDL_FlipMode>( SDL_FLIP_HORIZONTAL ) );
        } else {
            switch( rota % 4 ) {
                default:
                case 0:
                    // unrotated (and 180, with just two sprites)
                    ret = sprite_tex->render_copy_ex( renderer, &destination, 0, nullptr,
                                                      SDL_FLIP_NONE );
                    break;
                case 1:
                    // 90 degrees (and 270, with just two sprites)
#if defined(_WIN32) && defined(CROSS_LINUX)
                    // For an unknown reason, additional offset is required in direct3d mode
                    // for cross-compilation from Linux to Windows
                    if( direct3d_mode ) {
                        destination.y -= 1;
                    }
#endif
                    if( !is_isometric() ) {
                        // never rotate isometric tiles
                        ret = sprite_tex->render_copy_ex( renderer, &destination, -90, nullptr,
                                                          SDL_FLIP_NONE );
                    } else {
                        ret = sprite_tex->render_copy_ex( renderer, &destination, 0, nullptr,
                                                          SDL_FLIP_NONE );
                    }
                    break;
                case 2:
                    // 180 degrees, implemented with flips instead of rotation
                    if( !is_isometric() ) {
                        // never flip isometric tiles vertically
                        ret = sprite_tex->render_copy_ex(
                                  renderer, &destination, 0, nullptr,
                                  static_cast<SDL_FlipMode>( SDL_FLIP_HORIZONTAL | SDL_FLIP_VERTICAL ) );
                    } else {
                        ret = sprite_tex->render_copy_ex( renderer, &destination, 0, nullptr,
                                                          SDL_FLIP_NONE );
                    }
                    break;
                case 3:
                    // 270 degrees
#if defined(_WIN32) && defined(CROSS_LINUX)
                    // For an unknown reason, additional offset is required in direct3d mode
                    // for cross-compilation from Linux to Windows
                    if( direct3d_mode ) {
                        destination.x -= 1;
                    }
#endif
                    if( !is_isometric() ) {
                        // never rotate isometric tiles
                        ret = sprite_tex->render_copy_ex( renderer, &destination, 90, nullptr,
                                                          SDL_FLIP_NONE );
                    } else {
                        ret = sprite_tex->render_copy_ex( renderer, &destination, 0, nullptr,
                                                          SDL_FLIP_NONE );
                    }
                    break;
            }
        }
    } else {
        // don't rotate, same as case 0 above
        ret = sprite_tex->render_copy_ex( renderer, &destination, 0, nullptr, SDL_FLIP_NONE );
    }

#if defined(ENABLE_FP3D)
    if( drawing_occupant && !collecting_3d_overlays &&
        ( rota_fg || !tileset_ptr->character_ground_shadow( tile ) ) ) {
        double angle = 0;
        SDL_FlipMode flip = SDL_FLIP_NONE;
        if( rotate_sprite ) {
            if( rota == -1 ) { flip = SDL_FLIP_HORIZONTAL; }
            else if( !is_isometric() ) {
                if( rota % 4 == 1 ) { angle = -90; }
                if( rota % 4 == 3 ) { angle = 90; }
                if( rota % 4 == 2 ) { flip = static_cast<SDL_FlipMode>( SDL_FLIP_HORIZONTAL | SDL_FLIP_VERTICAL ); }
            }
        }
        const SDL_FRect rect{ static_cast<float>( destination.x ), static_cast<float>( destination.y ),
                             static_cast<float>( destination.w ), static_cast<float>( destination.h ) };
        monster_sprites.push_back( { drawing_occupant->pos_abs(), drawing_monster,
                                    *tileset_ptr->get_tile( sprite_index ), rect, angle, flip,
                                    drawing_occupant->realtime_entity_id() } );
    }
#endif
    printErrorIf( ret != 0, "RenderTextureRotatedPixels() failed" );
    // this reference passes all the way back up the call chain back to
    // cata_tiles::draw() here.draw_points_cache[z][row][col].com.height_3d
    // where we are accumulating the height of every sprite stacked up in a tile
    height_3d += tile.height_3d;
    return true;
}

bool cata_tiles::draw_tile_at(
    const tile_type &tile, const point &p, unsigned int loc_rand, int rota,
    lit_level ll, bool apply_night_vision_goggles, int retract, int &height_3d,
    const point &offset, bool prefer_vehicle_top, fp3d_vegetation::pose foliage )
{
#if defined(ENABLE_FP3D)
    if( !growth_layer || growth_layer->draw_background )
#endif
    {
        int fake_int = height_3d;
        draw_sprite_at( tile, tile.bg, p, loc_rand, /*fg:*/ false, rota, ll,
                        apply_night_vision_goggles, retract, fake_int, offset, prefer_vehicle_top );
    }
    draw_sprite_at( tile, tile.fg, p, loc_rand, /*fg:*/ true, rota, ll,
                    apply_night_vision_goggles, retract, height_3d, offset, prefer_vehicle_top, foliage );
    return true;
}

bool cata_tiles::would_apply_vision_effects( const visibility_type visibility ) const
{
    return visibility != visibility_type::CLEAR;
}

bool cata_tiles::apply_vision_effects( const tripoint_bub_ms &pos,
                                       const visibility_type visibility,
                                       int &height_3d )
{
    if( !would_apply_vision_effects( visibility ) ) {
        return false;
    }
    std::string light_name;
    switch( visibility ) {
        case visibility_type::HIDDEN:
            light_name = "lighting_hidden";
            break;
        case visibility_type::LIT:
            light_name = "lighting_lowlight_light";
            break;
        case visibility_type::BOOMER:
            light_name = "lighting_boomered_light";
            break;
        case visibility_type::BOOMER_DARK:
            light_name = "lighting_boomered_dark";
            break;
        case visibility_type::DARK:
            light_name = "lighting_lowlight_dark";
            break;
        case visibility_type::CLEAR:
            // should never happen
            break;
    }

    // lighting is never rotated, though, could possibly add in random rotation?
    draw_from_id_string( light_name, TILE_CATEGORY::LIGHTING, empty_string, pos, 0, 0,
                         lit_level::LIT, false, height_3d );

    return true;
}

bool cata_tiles::has_memory_at( const tripoint_abs_ms &p ) const
{
    const memorized_tile &mt = get_avatar().get_memorized_tile( p );
    return !mt.get_ter_id().empty() || !mt.get_dec_id().empty();
}

const memorized_tile &cata_tiles::get_terrain_memory_at( const tripoint_abs_ms &p ) const
{
    const memorized_tile &mt = get_avatar().get_memorized_tile( p );
    if( !mt.get_ter_id().empty() ) {
        return mt;
    }
    return mm_submap::default_tile;
}

const memorized_tile &cata_tiles::get_furniture_memory_at( const tripoint_abs_ms &p ) const
{
    const memorized_tile &mt = get_avatar().get_memorized_tile( p );
    if( string_starts_with( mt.get_dec_id(), "f_" ) ) {
        return mt;
    }
    return mm_submap::default_tile;
}

const memorized_tile &cata_tiles::get_trap_memory_at( const tripoint_abs_ms &p ) const
{
    const memorized_tile &mt = get_avatar().get_memorized_tile( p );
    if( string_starts_with( mt.get_dec_id(), "tr_" ) ) {
        return mt;
    }
    return mm_submap::default_tile;
}

const memorized_tile &cata_tiles::get_vpart_memory_at( const tripoint_abs_ms &p ) const
{
    const memorized_tile &mt = get_avatar().get_memorized_tile( p );
    if( string_starts_with( mt.get_dec_id(), "vp_" ) ) {
        return mt;
    }
    return mm_submap::default_tile;
}

void cata_tiles::draw_square_below( const point_bub_ms &p, const nc_color &col,
                                    const int sizefactor )
{
    const SDL_Color sdlcol = curses_color_to_SDL( col );
    SDL_Rect sdlrect;
    const point screen = player_to_screen( p );
    if( is_isometric() ) {
        // See comments in get_window_base_tile_counts for an explanation of tile width and height
        // tw / sizefactor * 3.0 / 4.0
        sdlrect.w = ( tile_width * 3 ) / ( sizefactor * 4 );
        if( tile_width % 2 != sdlrect.w % 2 ) {
            sdlrect.w++;
        }
        // (tw / 2.0) / sizefactor * 3.0 / 4.0
        sdlrect.h = ( tile_width * 3 ) / ( sizefactor * 8 );
        if( tile_width / 2 % 2 != sdlrect.h % 2 ) {
            sdlrect.h++;
        }
        // scrx + (tw - rectw) / 2.0
        sdlrect.x = screen.x + divide_round_down( tile_width - sdlrect.w, 2 );
        // scry + th - tw / 2.0 + (tw / 2.0 - recth) / 2.0
        // Adding th and subtracting tw/2 here to cancel out the shifting in player_to_screen.
        sdlrect.y = screen.y + tile_height + divide_round_down( -tile_width - sdlrect.h * 2, 4 );
    } else {
        sdlrect.w = tile_width / sizefactor;
        if( tile_width % 2 != sdlrect.w % 2 ) {
            sdlrect.w++;
        }
        sdlrect.h = tile_height / sizefactor;
        if( tile_height % 2 != sdlrect.h % 2 ) {
            sdlrect.h++;
        }
        sdlrect.x = screen.x + divide_round_down( tile_width - sdlrect.w, 2 );
        sdlrect.y = screen.y + divide_round_down( tile_height - sdlrect.h, 2 );
    }
    geometry->rect( renderer, sdlrect, sdlcol );
}

bool cata_tiles::draw_terrain_below( const tripoint_bub_ms &p, const lit_level, int &,
                                     const std::array<bool, 5> &invisible, const bool memorize_only )
{
    if( memorize_only ) {
        return false;
    }

    map &here = get_map();
    const auto low_override = draw_below_override.find( p );
    const bool low_overridden = low_override != draw_below_override.end();
    if( low_overridden ? !low_override->second :
        ( invisible[0] || here.dont_draw_lower_floor( p ) ) ) {
        return false;
    }

    tripoint_bub_ms pbelow = p + tripoint::below;
    nc_color col = c_dark_gray;

    const ter_t &curr_ter = here.ter( pbelow ).obj();
    const furn_t &curr_furn = here.furn( pbelow ).obj();
    int part_below;
    int sizefactor = 2;
    if( curr_furn.has_flag( ter_furn_flag::TFLAG_SEEN_FROM_ABOVE ) || curr_furn.movecost < 0 ) {
        col = curr_furn.color();
    } else if( const vehicle *veh = here.veh_at_internal( pbelow, part_below ) ) {
        const int roof = veh->roof_at_part( part_below );
        const auto vpobst = vpart_position( const_cast<vehicle &>( *veh ),
                                            part_below ).obstacle_at_part();
        col = ( roof >= 0 || vpobst ) ? c_light_gray : c_magenta;
        sizefactor = ( roof >= 0 || vpobst ) ? 4 : 2;
    } else if( curr_ter.has_flag( ter_furn_flag::TFLAG_SEEN_FROM_ABOVE ) ||
               curr_ter.has_flag( ter_furn_flag::TFLAG_NO_FLOOR ) ||
               curr_ter.has_flag( ter_furn_flag::TFLAG_NO_FLOOR_WATER ) ||
               curr_ter.movecost == 0 ) {
        col = curr_ter.color();
    } else {
        sizefactor = 4;
        col = curr_ter.color();
    }

    draw_square_below( pbelow.xy(), col, sizefactor );
    return true;
}

bool cata_tiles::draw_terrain( const tripoint_bub_ms &p, const lit_level ll, int &height_3d,
                               const std::array<bool, 5> &invisible, const bool memorize_only )
{
    map &here = get_map();
    const auto override = terrain_override.find( p );
    const bool overridden = override != terrain_override.end();
    bool neighborhood_overridden = overridden;
    if( !neighborhood_overridden ) {
        for( const point &dir : neighborhood ) {
            if( terrain_override.find( p + dir ) != terrain_override.end() ) {
                neighborhood_overridden = true;
                break;
            }
        }
    }
    // first memorize the actual terrain
    const ter_id &t = here.ter( p );
    const std::string &tname = t.id().str();
    // Legacy mode does not draw fog sprites
    if( fov_3d_z_range == 0 && tname == "t_open_air" ) {
        return false;
    }
    if( t && !invisible[0] ) {
        int subtile = 0;
        int rotation = 0;
        const std::bitset<NUM_TERCONN> &connect_group = t.obj().connect_to_groups;
        const std::bitset<NUM_TERCONN> &rotate_group = t.obj().rotate_to_groups;

        if( connect_group.any() ) {
            get_connect_values( p, subtile, rotation, connect_group, rotate_group, {} );
            // re-memorize previously seen terrain in case new connections have been seen
            here.memory_cache_ter_set_dirty( p, true );
        } else {
            get_terrain_orientation( p, rotation, subtile, {}, invisible, rotate_group );
            // do something to get other terrain orientation values
        }
        if( here.memory_cache_ter_is_dirty( p ) ) {
            get_avatar().memorize_terrain( here.get_abs( p ), tname, subtile, rotation );
        }
        // draw the actual terrain if there's no override
        if( !neighborhood_overridden ) {
            return memorize_only
                   ? false
                   : draw_from_id_string( tname, TILE_CATEGORY::TERRAIN, empty_string, p, subtile,
                                          rotation, ll, nv_goggles_activated, height_3d );
        }
    }
    if( invisible[0] ? overridden : neighborhood_overridden ) {
        // and then draw the override terrain
        const ter_id &t2 = overridden ? override->second : t;
        if( t2 ) {
            // both the current and neighboring overrides may change the appearance
            // of the tile, so always re-calculate it.
            int subtile = 0;
            int rotation = 0;
            const std::bitset<NUM_TERCONN> &connect_group = t2.obj().connect_to_groups;
            const std::bitset<NUM_TERCONN> &rotate_group = t2.obj().rotate_to_groups;

            if( connect_group.any() ) {
                get_connect_values( p, subtile, rotation, connect_group, rotate_group,
                                    terrain_override );
            } else {
                get_terrain_orientation( p, rotation, subtile, terrain_override, invisible,
                                         rotate_group );
            }
            const std::string &tname = t2.id().str();
            // tile overrides are never memorized
            // tile overrides are always shown with full visibility
            const lit_level lit = overridden ? lit_level::LIT : ll;
            const bool nv = overridden ? false : nv_goggles_activated;
            return memorize_only
                   ? false
                   : draw_from_id_string( tname, TILE_CATEGORY::TERRAIN, empty_string, p, subtile,
                                          rotation, lit, nv, height_3d );
        }
    } else if( invisible[0] ) {
        // try drawing memory if invisible and not overridden
        const memorized_tile &mt = get_terrain_memory_at( here.get_abs( p ) );
        if( !mt.get_ter_id().empty() ) {
            return memorize_only
                   ? false
                   : draw_from_id_string(
                       mt.get_ter_id(), TILE_CATEGORY::TERRAIN, empty_string, p, mt.get_ter_subtile(),
                       mt.get_ter_rotation(), lit_level::MEMORIZED, nv_goggles_activated, height_3d );
        }
    }
    return false;
}

bool cata_tiles::draw_furniture( const tripoint_bub_ms &p, const lit_level ll, int &height_3d,
                                 const std::array<bool, 5> &invisible, const bool memorize_only )
{
    avatar &you = get_avatar();
    const auto override = furniture_override.find( p );
    const bool overridden = override != furniture_override.end();
    bool neighborhood_overridden = overridden;
    if( !neighborhood_overridden ) {
        for( const point &dir : neighborhood ) {
            if( furniture_override.find( p + dir ) != furniture_override.end() ) {
                neighborhood_overridden = true;
                break;
            }
        }
    }
    map &here = get_map();
    // first memorize the actual furniture
    const furn_id &f = here.furn( p );
    if( f && !invisible[0] ) {
        const std::array<int, 4> neighborhood = {
            static_cast<int>( here.furn( p + point::south ) ),
            static_cast<int>( here.furn( p + point::east ) ),
            static_cast<int>( here.furn( p + point::west ) ),
            static_cast<int>( here.furn( p + point::north ) )
        };
        int subtile = 0;
        int rotation = 0;
        const std::bitset<NUM_TERCONN> &connect_group = f.obj().connect_to_groups;
        const std::bitset<NUM_TERCONN> &rotate_group = f.obj().rotate_to_groups;

        if( connect_group.any() ) {
            get_furn_connect_values( p, subtile, rotation, connect_group, rotate_group, {} );
        } else {
            get_tile_values_with_ter( p, f.to_i(), neighborhood, subtile, rotation, rotate_group );
        }
        const std::string &fname = f.id().str();
        if( !( you.get_grab_type() == object_type::FURNITURE
               && p == you.pos_bub() + you.grab_point )
            && here.memory_cache_dec_is_dirty( p ) ) {
            you.memorize_decoration( here.get_abs( p ), fname, subtile, rotation );
        }
        // draw the actual furniture if there's no override
        if( !neighborhood_overridden ) {
            return memorize_only
                   ? false
                   : draw_from_id_string( fname, TILE_CATEGORY::FURNITURE, empty_string, p, subtile,
                                          rotation, ll, nv_goggles_activated, height_3d );
        }
    }
    if( invisible[0] ? overridden : neighborhood_overridden ) {
        // and then draw the override furniture
        const furn_id &f2 = overridden ? override->second : f;
        if( f2 ) {
            // both the current and neighboring overrides may change the appearance
            // of the tile, so always re-calculate it.
            const auto furn = [&]( const tripoint_bub_ms & q, const bool invis ) -> furn_id {
                const auto it = furniture_override.find( q );
                return it != furniture_override.end() ? it->second :
                ( !overridden || !invis ) ? here.furn( q ) : furn_str_id::NULL_ID().id();
            };
            const std::array<int, 4> neighborhood = {
                static_cast<int>( furn( p + point::south, invisible[1] ) ),
                static_cast<int>( furn( p + point::east, invisible[2] ) ),
                static_cast<int>( furn( p + point::west, invisible[3] ) ),
                static_cast<int>( furn( p + point::north, invisible[4] ) )
            };
            int subtile = 0;
            int rotation = 0;
            const std::bitset<NUM_TERCONN> &connect_group = f.obj().connect_to_groups;
            const std::bitset<NUM_TERCONN> &rotate_group = f.obj().rotate_to_groups;

            if( connect_group.any() ) {
                get_furn_connect_values( p, subtile, rotation, connect_group, rotate_group, {} );
            } else {
                get_tile_values_with_ter( p, f.to_i(), neighborhood, subtile, rotation, rotate_group );
            }
            get_tile_values_with_ter( p, f2.to_i(), neighborhood, subtile, rotation, 0 );
            const std::string &fname = f2.id().str();
            // tile overrides are never memorized
            // tile overrides are always shown with full visibility
            const lit_level lit = overridden ? lit_level::LIT : ll;
            const bool nv = overridden ? false : nv_goggles_activated;
            return memorize_only
                   ? false
                   : draw_from_id_string( fname, TILE_CATEGORY::FURNITURE, empty_string, p, subtile,
                                          rotation, lit, nv, height_3d );
        }
    } else if( invisible[0] ) {
        // try drawing memory if invisible and not overridden
        const memorized_tile &mt = get_furniture_memory_at( here.get_abs( p ) );
        if( !mt.get_dec_id().empty() ) {
            return memorize_only
                   ? false
                   : draw_from_id_string(
                       mt.get_dec_id(), TILE_CATEGORY::FURNITURE, empty_string, p, mt.get_dec_subtile(),
                       mt.get_dec_rotation(), lit_level::MEMORIZED, nv_goggles_activated, height_3d );
        }
    }
    return false;
}

bool cata_tiles::draw_trap( const tripoint_bub_ms &p, const lit_level ll, int &height_3d,
                            const std::array<bool, 5> &invisible, const bool memorize_only )
{
    const auto override = trap_override.find( p );
    const bool overridden = override != trap_override.end();
    bool neighborhood_overridden = overridden;
    if( !neighborhood_overridden ) {
        for( const point &dir : neighborhood ) {
            if( trap_override.find( p + dir ) != trap_override.end() ) {
                neighborhood_overridden = true;
                break;
            }
        }
    }

    avatar &you = get_avatar();
    map &here = get_map();
    // first memorize the actual trap
    const trap &tr = here.tr_at( p );
    if( !tr.is_null() && !invisible[0] && tr.can_see( p, you ) ) {
        const std::array<int, 4> neighborhood = {
            static_cast<int>( here.tr_at( p + point::south ).loadid ),
            static_cast<int>( here.tr_at( p + point::east ).loadid ),
            static_cast<int>( here.tr_at( p + point::west ).loadid ),
            static_cast<int>( here.tr_at( p + point::north ).loadid )
        };
        int subtile = 0;
        int rotation = 0;
        get_tile_values( tr.loadid.to_i(), neighborhood, subtile, rotation, 0 );
        const std::string trname = tr.loadid.id().str();
        if( here.memory_cache_dec_is_dirty( p ) ) {
            you.memorize_decoration( here.get_abs( p ), trname, subtile, rotation );
        }
        // draw the actual trap if there's no override
        if( !neighborhood_overridden ) {
            return memorize_only
                   ? false
                   : draw_from_id_string( trname, TILE_CATEGORY::TRAP, empty_string, p, subtile,
                                          rotation, ll, nv_goggles_activated, height_3d );
        }
    }
    if( overridden || ( !invisible[0] && neighborhood_overridden &&
                        tr.can_see( p, you ) ) ) {
        // and then draw the override trap
        const trap_id &tr2 = overridden ? override->second : tr.loadid;
        if( tr2 ) {
            // both the current and neighboring overrides may change the appearance
            // of the tile, so always re-calculate it.
            const auto tr_at = [&]( const tripoint_bub_ms & q, const bool invis ) -> trap_id {
                const auto it = trap_override.find( q );
                return it != trap_override.end() ? it->second :
                ( !overridden || !invis ) ? here.tr_at( q ).loadid : tr_null;
            };
            const std::array<int, 4> neighborhood = {
                static_cast<int>( tr_at( p + point::south, invisible[1] ) ),
                static_cast<int>( tr_at( p + point::east, invisible[2] ) ),
                static_cast<int>( tr_at( p + point::west, invisible[3] ) ),
                static_cast<int>( tr_at( p + point::north, invisible[4] ) )
            };
            int subtile = 0;
            int rotation = 0;
            get_tile_values( tr2.to_i(), neighborhood, subtile, rotation, 0 );
            const std::string &trname = tr2.id().str();
            // tile overrides are never memorized
            // tile overrides are always shown with full visibility
            const lit_level lit = overridden ? lit_level::LIT : ll;
            const bool nv = overridden ? false : nv_goggles_activated;
            return memorize_only
                   ? false
                   : draw_from_id_string( trname, TILE_CATEGORY::TRAP, empty_string, p, subtile,
                                          rotation, lit, nv, height_3d );
        }
    } else if( invisible[0] ) {
        // try drawing memory if invisible and not overridden
        const memorized_tile &mt = get_trap_memory_at( here.get_abs( p ) );
        if( !mt.get_dec_id().empty() ) {
            return memorize_only
                   ? false
                   : draw_from_id_string(
                       mt.get_dec_id(), TILE_CATEGORY::TRAP, empty_string, p, mt.get_dec_subtile(),
                       mt.get_dec_rotation(),
                       lit_level::MEMORIZED, nv_goggles_activated, height_3d );
        }
    }
    return false;
}

bool cata_tiles::draw_part_con( const tripoint_bub_ms &p, const lit_level ll, int &height_3d,
                                const std::array<bool, 5> &invisible, const bool memorize_only )
{
    map &here = get_map();
    if( here.partial_con_at( p ) != nullptr && !invisible[0] ) {
        avatar &you = get_avatar();
        std::string const &trname = tr_unfinished_construction.str();
        if( here.memory_cache_dec_is_dirty( p ) ) {
            you.memorize_decoration( here.get_abs( p ), trname, 0, 0 );
        }
        return memorize_only
               ? false
               : draw_from_id_string( trname, TILE_CATEGORY::TRAP, empty_string, p, 0,
                                      0, ll, nv_goggles_activated, height_3d );
    }
    return false;
}

bool cata_tiles::draw_graffiti( const tripoint_bub_ms &p, const lit_level ll, int &height_3d,
                                const std::array<bool, 5> &invisible, const bool memorize_only )
{
    if( memorize_only ) {
        return false;
    }

    map &here = get_map();
    const auto override = graffiti_override.find( p );
    const bool overridden = override != graffiti_override.end();
    if( overridden ? !override->second : ( invisible[0] || !here.has_graffiti_at( p ) ) ) {
        return false;
    }
    const lit_level lit = overridden ? lit_level::LIT : ll;
    const int rotation = here.passable( p ) ? 1 : 0;
    const std::string tile = graffiti_tile_id( here.graffiti_at( p ) );
    return draw_from_id_string( tileset_ptr->find_tile_type( tile ) ? tile : "graffiti",
                                TILE_CATEGORY::NONE, empty_string, p, 0, rotation, lit, false, height_3d );
}

bool cata_tiles::draw_field_or_item( const tripoint_bub_ms &p, const lit_level ll, int &height_3d,
                                     const std::array<bool, 5> &invisible, const bool memorize_only )
{
    if( memorize_only ) {
        return false;
    }

    const auto fld_override = field_override.find( p );
    const bool fld_overridden = fld_override != field_override.end();
    map &here = get_map();
    const field &f = here.field_at( p );
    const field_type_id &fld = fld_overridden ?
                               fld_override->second : f.displayed_field_type();
    bool ret_draw_field = false;
    bool ret_draw_items = false;

    auto draw_layer_field = [&]( const std::string & terfurn_key,
    const lit_level & ll, const field_entry & fe, const std::array<int, 4> &neighborhood ) {
        auto itt = tileset_ptr->field_layer_data.find( terfurn_key );
        if( itt != tileset_ptr->field_layer_data.end() ) {
            const bool nv = nv_goggles_activated;
            int subtile = 0;
            int rotation = 0;
            get_tile_values( fld.to_i(), neighborhood, subtile, rotation, 0 );

            // go through all the layer variants
            for( const layer_context_sprites &layer_var : itt->second ) {
                if( fld.id().str() == layer_var.id ) {

                    // get the sprite to draw
                    // roll is based on the maptile seed to keep visuals consistent
                    int roll = simple_point_hash( p.xy().raw() ) % layer_var.total_weight;
                    std::string sprite_to_draw;
                    for( const auto &sprite_list : layer_var.sprite ) {
                        roll = roll - sprite_list.second;
                        if( roll < 0 ) {
                            sprite_to_draw = sprite_list.first;
                            break;
                        }
                    }

                    // if we have found info on the item go through and draw its stuff
                    ret_draw_field = draw_from_id_string( sprite_to_draw, TILE_CATEGORY::FIELD, empty_string, p,
                                                          subtile, rotation, ll, nv, height_3d, fe.get_field_intensity(), "", layer_var.offset );
                    break;
                }
            }
            return true;
        }
        return false;
    };

    auto draw_layer_item = [&]( const std::string & terfurn_key, const maptile & tile,
                                std::string & variant,
    bool & drawtop ) {
        // go through all the layer variants
        auto itt = tileset_ptr->item_layer_data.find( terfurn_key );
        if( itt != tileset_ptr->item_layer_data.end() ) {
            for( const layer_context_sprites &layer_var : itt->second ) {
                for( const item &i : tile.get_items() ) {
                    if( i.typeId().str() == layer_var.id ) {
                        // if an item matches draw it and break
                        const std::string layer_it_category = i.typeId()->get_item_type_string();
                        const lit_level layer_lit = ll;
                        const bool layer_nv = nv_goggles_activated;

                        // get the sprite to draw
                        // roll is based on the item seed to keep visuals consistent
                        int roll = i.seed % layer_var.total_weight;
                        std::string sprite_to_draw;
                        for( const auto &sprite_list : layer_var.sprite ) {
                            roll = roll - sprite_list.second;
                            if( roll < 0 ) {
                                sprite_to_draw = sprite_list.first;
                                break;
                            }
                        }

                        if( i.has_itype_variant() ) {
                            variant = i.itype_variant().id;
                        }
                        if( !layer_var.append_suffix.empty() ) {
                            variant += layer_var.append_suffix;
                        }
                        // if we have found info on the item go through and draw its stuff
                        draw_from_id_string( sprite_to_draw, TILE_CATEGORY::ITEM, layer_it_category, p, 0,
                                             0, layer_lit, layer_nv, height_3d, 0, variant, layer_var.offset );

                        // if the top item is already being layered don't draw it later
                        if( i.typeId() == tile.get_uppermost_item().typeId() ) {
                            drawtop = false;
                        }

                        break;
                    }
                }
            }
            return true;
        }
        return false;
    };

    // go through each field and draw it
    if( !fld_overridden ) {
        const maptile &tile = here.maptile_at( p );

        for( const std::pair<const field_type_id, field_entry> &fd_pr : f ) {
            const field_type_id &fld = fd_pr.first;
            if( !invisible[0] && fld.obj().display_field ) {
                const lit_level lit = ll;

                auto has_field = [&]( field_type_id fld, const tripoint_bub_ms & q,
                const bool invis ) -> field_type_id {
                    // go through the fields and see if they are equal
                    field_type_id found = fd_null;
                    for( std::pair<const field_type_id, field_entry> &this_fld : here.field_at( q ) )
                    {
                        if( this_fld.first == fld ) {
                            found = fld;
                        }
                    }
                    const auto it = field_override.find( q );
                    return it != field_override.end() ? it->second :
                           ( !fld_overridden || !invis ) ?  found : fd_null;
                };
                // for rotation information
                const std::array<int, 4> neighborhood = { {
                        static_cast<int>( has_field( fld, p + point::south, invisible[1] ) ),
                        static_cast<int>( has_field( fld, p + point::east, invisible[2] ) ),
                        static_cast<int>( has_field( fld, p + point::west, invisible[3] ) ),
                        static_cast<int>( has_field( fld, p + point::north, invisible[4] ) )
                    }
                };

                int subtile = 0;
                int rotation = 0;
                get_tile_values( fld.to_i(), neighborhood, subtile, rotation, 0 );

                //get field intensity
                int intensity = fd_pr.second.get_field_intensity();

                // start by drawing the layering data if available
                bool has_drawn_field = draw_layer_field( tile.get_furn_t().id.str(), lit, fd_pr.second,
                                       neighborhood );
                if( !has_drawn_field ) {
                    has_drawn_field = draw_layer_field( tile.get_ter_t().id.str(), lit, fd_pr.second,
                                                        neighborhood );
                }
                if( !has_drawn_field ) {
                    draw_from_id_string( fld.id().str(), TILE_CATEGORY::FIELD, empty_string,
                                         p, subtile, rotation, ll, nv_goggles_activated, height_3d, intensity );
                }
            }
        }
    } else {
        // draw the override
        const field_type_id &fld = fld_override->second;
        if( fld.obj().display_field ) {
            const lit_level lit = lit_level::LIT;

            auto field_at = [&]( const tripoint_bub_ms & q, const bool invis ) -> field_type_id {
                const auto it = field_override.find( q );
                return it != field_override.end() ? it->second :
                ( !fld_overridden || !invis ) ? here.field_at( q ).displayed_field_type() : fd_null;
            };
            // for rotation information
            const std::array<int, 4> neighborhood = {
                static_cast<int>( field_at( p + point::south, invisible[1] ) ),
                static_cast<int>( field_at( p + point::east, invisible[2] ) ),
                static_cast<int>( field_at( p + point::west, invisible[3] ) ),
                static_cast<int>( field_at( p + point::north, invisible[4] ) )
            };

            int subtile = 0;
            int rotation = 0;
            get_tile_values( fld.to_i(), neighborhood, subtile, rotation, 0 );

            //get field intensity
            int intensity = fld_overridden ? 0 : here.field_at( p ).displayed_intensity();
            ret_draw_field = draw_from_id_string( fld.id().str(), TILE_CATEGORY::FIELD, empty_string,
                                                  p, subtile, rotation, lit, false, height_3d, intensity );
        }
    }

    bool covered_corpse = false;
#if defined(ENABLE_FP3D)
    if( !realtime::life::local.empty() && !invisible[0] && !collecting_3d_overlays && tileset_ptr &&
        get_creature_tracker().continuous_projection() && get_option<bool>( "FP3D_CREATURE_ANIMATION" ) &&
        fp3d_creature_walk::supports_falls( tileset_ptr->get_tileset_id() ) ) {
        const auto spot = here.get_abs( p );
        for( const auto &body : realtime::life::local ) {
            if( body.position != spot ) {
                continue;
            }
            const auto now = realtime::life::clock::now();
            const int frame = body.frame( now );
            if( frame < 0 ) {
                continue;
            }
            const auto saved = drawing_character_step;
            const float weight = std::max( 0.f, 1.f - ( frame - realtime::life::collapse ) / 12.f );
            drawing_character_step.x = body.offset_x * weight;
            drawing_character_step.y = body.offset_y * weight;
            drawing_character_step.active = true;
            zombie_profile = fp3d_materials::monster_fall_profile( body.type, tileset_ptr.get() );
            zombie_step = frame;
            realtime::life::drawing = body.entity;
            int height = height_3d;
            ret_draw_items |= draw_from_id_string( body.type, TILE_CATEGORY::MONSTER, empty_string,
                                                  p, corner, body.left ? -1 : 0, ll, false, height );
            realtime::life::drawing = 0;
            zombie_step = -1;
            zombie_profile = 0;
            drawing_character_step = saved;
            sprite_walk_frame_active = true;
            const maptile &ground = here.maptile_at( p );
            if( ground.get_item_count() && here.sees_some_items( p, get_player_character() ) ) {
                const item &top = ground.get_uppermost_item();
                covered_corpse |= top.is_corpse() && top.get_mtype() && top.get_mtype()->id.str() == body.type;
            }
        }
    }
#endif
    if( !covered_corpse && fld.obj().display_items ) {
        const auto it_override = item_override.find( p );
        const bool it_overridden = it_override != item_override.end();

        itype_id it_id;
        mtype_id mon_id;
        std::string variant;
        bool hilite = false;
        bool drawtop = true;
        const itype *it_type;
        const maptile &tile = here.maptile_at( p );

        if( !invisible[0] ) {
            bool has_drawn_item = draw_layer_item( tile.get_furn_t().id.str(), tile, variant, drawtop );
            // start by drawing the layering data if available
            // attempt furniture ids, then flags, then terrain ids, then flags
            if( !has_drawn_item ) {
                for( const std::string &f : tile.get_furn_t().get_flags() ) {
                    has_drawn_item |= draw_layer_item( f, tile, variant, drawtop );
                }
                if( !has_drawn_item ) {
                    has_drawn_item = draw_layer_item( tile.get_ter_t().id.str(), tile, variant, drawtop );
                    if( !has_drawn_item ) {
                        for( const std::string &f : tile.get_ter_t().get_flags() ) {
                            draw_layer_item( f, tile, variant, drawtop );
                        }
                    }
                }
            }
        }

        variant.clear();
        if( drawtop || it_overridden ) {
            if( it_overridden ) {
                it_id = std::get<0>( it_override->second );
                mon_id = std::get<1>( it_override->second );
                hilite = std::get<2>( it_override->second );
                it_type = item::find_type( it_id );
            } else if( !invisible[0] && here.sees_some_items( p, get_player_character() ) ) {
                const item &itm = tile.get_uppermost_item();
                if( itm.has_itype_variant() ) {
                    variant = itm.itype_variant().id;
                }
                const mtype *const mon = itm.get_mtype();
                it_id = itm.typeId();
                mon_id = mon ? mon->id : mtype_id::NULL_ID();
                hilite = tile.get_item_count() > 1;
                it_type = itm.type;
            } else {
                it_type = nullptr;
            }
            if( it_type && !it_id.is_null() ) {

                const std::string disp_id = it_id == itype_corpse && mon_id ?
                                            "corpse_" + mon_id.str() : it_id.str();
                const std::string it_category = it_type->get_item_type_string();
                const lit_level lit = it_overridden ? lit_level::LIT : ll;
                const bool nv = it_overridden ? false : nv_goggles_activated;

                point drift = point::zero;
#if defined(ENABLE_FP3D)
                if( !it_overridden && !here.has_furn( p ) && !get_player_character().is_underwater() &&
                    tile.get_ter_t().has_flag( ter_furn_flag::TFLAG_SWIMMABLE ) &&
                    !tile.get_ter_t().has_flag( ter_furn_flag::TFLAG_WATER_CUBE ) &&
                    !here.veh_at( p ) && get_option<bool>( "FP3D_2D_WATER" ) ) {
                    const auto wave = fp3d_item_float::overhead( here.get_abs( p ), fp3d_item_float::clock_ms() );
                    const int width = tileset_ptr->get_tile_width();
                    drift = point( std::lround( wave.x * width ), std::lround( wave.y * width ) );
                }
#endif
                ret_draw_items = draw_from_id_string( disp_id, TILE_CATEGORY::ITEM, it_category, p, 0,
                                                      0, lit, nv, height_3d, 0, variant, drift );
                if( ret_draw_items && hilite ) {
                    draw_from_id_string( ITEM_HIGHLIGHT, TILE_CATEGORY::NONE, empty_string, p, 0, 0,
                                         lit_level::LIT, false, height_3d, 0, empty_string, drift );
                }
            }
        }
        // we may still need to draw the highlight
        else if( tile.get_item_count() > 1 && here.sees_some_items( p, get_player_character() ) ) {
            draw_item_highlight( p, height_3d );
        }
    }
    return ret_draw_field && ret_draw_items;
}

bool cata_tiles::draw_vpart_below( const tripoint_bub_ms &p, const lit_level /*ll*/,
                                   int &/*height_3d*/,
                                   const std::array<bool, 5> &invisible, const bool memorize_only )
{
    if( memorize_only ) {
        return false;
    }

    const auto low_override = draw_below_override.find( p );
    const bool low_overridden = low_override != draw_below_override.end();
    if( low_overridden ? !low_override->second : ( invisible[0] ||
            get_map().dont_draw_lower_floor( p ) ) ) {
        return false;
    }
    tripoint_bub_ms pbelow( p + tripoint::below );
    int height_3d_below = 0;
    std::array<bool, 5> below_invisible;
    std::fill( below_invisible.begin(), below_invisible.end(), false );
    return draw_vpart_no_roof( pbelow, lit_level::LOW, height_3d_below, below_invisible,
                               memorize_only );
}

bool cata_tiles::draw_vpart_no_roof( const tripoint_bub_ms &p, lit_level ll, int &height_3d,
                                     const std::array<bool, 5> &invisible, const bool memorize_only )
{
    return draw_vpart( p, ll, height_3d, invisible, false, memorize_only );
}

bool cata_tiles::draw_vpart_roof( const tripoint_bub_ms &p, lit_level ll, int &height_3d,
                                  const std::array<bool, 5> &invisible, const bool memorize_only )
{
    return draw_vpart( p, ll, height_3d, invisible, true, memorize_only );
}

void cata_tiles::draw_realtime_vehicles( map &here, int z, int view_z )
{
    constexpr double radians_per_degree = 3.14159265358979323846 / 180.0;
    const auto level = here.draw_points_cache.find( z );
    if( level == here.draw_points_cache.end() ) {
        return;
    }
    const auto &rows = level->second;
    std::set<vehicle *> vehicles = here.get_cache_ref( z ).vehicle_list;
    for( const int adjacent : { z - 1, z + 1 } ) {
        if( here.inbounds_z( adjacent ) ) {
            for( vehicle *veh : here.get_cache_ref( adjacent ).vehicle_list ) {
                if( veh->is_on_ramp ) {
                    vehicles.insert( veh );
                }
            }
        }
    }
    for( const vehicle *veh : vehicles ) {
        if( !realtime::supports_continuous_ground_motion( *veh ) ) {
            continue;
        }
        const realtime::vehicle_pose pose = fp3d_realtime_2d_pose::rendered_vehicle( *veh );
        const double c = std::cos( pose.heading * radians_per_degree );
        const double s = std::sin( pose.heading * radians_per_degree );
        const tripoint_abs_ms origin = veh->pos_abs();
        const point pixels = player_to_screen( here.get_bub( origin ).xy() );
        const SDL_FPoint pivot = {
            static_cast<float>( pixels.x + ( pose.x - origin.x() ) * tile_width ),
            static_cast<float>( pixels.y + ( pose.y - origin.y() ) * tile_height )
        };
        std::set<point_rel_ms> drawn_mounts;
        for( int i = 0; i < veh->part_count(); ++i ) {
            const vehicle_part &part = veh->part( i );
            const int part_z = origin.z() + part.precalc[0].z();
            const bool above_view = veh->is_on_ramp && z == view_z && part_z == z + 1;
            if( part.removed || part.is_fake || ( part_z != z && !above_view ) ||
                !drawn_mounts.insert( part.mount ).second ) {
                continue;
            }
            const point_rel_ms local = part.mount - veh->pivot_anchor[0];
            const tripoint_bub_ms p = here.get_bub( tripoint_abs_ms(
                                            static_cast<int>( std::floor( pose.x + local.x() * c - local.y() * s ) ),
                                            static_cast<int>( std::floor( pose.y + local.x() * s + local.y() * c ) ), z ) );
            const auto row = rows.find( player_to_tile( p.xy() ).y );
            if( row == rows.end() || vpart_override.count( p ) != 0 ) {
                continue;
            }
            const auto entry = std::find_if( row->second.begin(), row->second.end(),
            [&]( const tile_render_info & candidate ) {
                return candidate.com.pos == p;
            } );
            if( entry == row->second.end() ) {
                continue;
            }
            const auto *sprite = std::get_if<tile_render_info::sprite>( &entry->var );
            if( !sprite || sprite->invisible[0] ||
                ( above_view && !get_avatar().sees( here, tripoint_bub_ms( p.xy(), part_z ) ) ) ||
                veh->part_displayed_at( part.mount, false, true, true ) < 0 ) {
                continue;
            }
            const vpart_display vd = veh->get_display_of_tile( part.mount, false, false );
            if( vd.id.is_null() ) {
                continue;
            }
            vehicle_tile = rigid_vehicle_tile{ pivot, static_cast<double>( local.x() ),
                                               static_cast<double>( local.y() ), c, s };
            int sprite_height = veh->is_on_ramp ? 0 : ( z - view_z ) * zlevel_height;
            const int subtile = vd.is_open ? open_ : vd.is_broken ? broken : 0;
            const bool drawn = draw_from_id_string( "vp_" + vd.id.str(), TILE_CATEGORY::VEHICLE_PART,
                                                   empty_string, p, subtile, angle_to_dir4( 270_degrees ),
                                                   sprite->ll, nv_goggles_activated, sprite_height, 0, vd.variant.id );
            if( drawn && vd.has_cargo ) {
                draw_item_highlight( p, sprite_height );
            }
            if( drawn && !vd.carried_furn.empty() ) {
                draw_from_id_string( vd.carried_furn, TILE_CATEGORY::FURNITURE, empty_string, p, 0,
                                     angle_to_dir4( 0_degrees ), sprite->ll, nv_goggles_activated, sprite_height );
            }
            vehicle_tile.reset();
        }
    }
}

bool cata_tiles::draw_vpart( const tripoint_bub_ms &p, lit_level ll, int &height_3d,
                             const std::array<bool, 5> &invisible, bool roof, const bool memorize_only )
{
    const auto override = vpart_override.find( p );
    const bool overridden = override != vpart_override.end();
    map &here = get_map();
    // first memorize the actual vpart
    const optional_vpart_position ovp = here.veh_at( p );
    if( ovp && !invisible[0] ) {
        const vehicle &veh = ovp->vehicle();
        const vpart_display vd = veh.get_display_of_tile( ovp->mount_pos() );
        if( !vd.id.is_null() ) {
            const int subtile = vd.is_open ? open_ : vd.is_broken ? broken : 0;
            const int rotation = angle_to_dir4( 270_degrees - veh.face.dir() );
            avatar &you = get_avatar();
            if( !veh.forward_velocity() && !veh.player_in_control( here, you )
                && !( you.get_grab_type() == object_type::VEHICLE
                      && veh.get_points().count( ( you.pos_abs() + you.grab_point ) ) )
                && here.memory_cache_dec_is_dirty( p ) ) {
                you.memorize_decoration( here.get_abs( p ), vd.get_tileset_id(), subtile, rotation );
            }
            if( !overridden ) {
                if( drawing_realtime_vehicles && realtime::supports_continuous_ground_motion( veh ) ) {
                    return false;
                }
                int height_3d_temp = height_3d;
                const bool ret = memorize_only
                                 ? false
                                 : draw_from_id_string( "vp_" + vd.id.str(), TILE_CATEGORY::VEHICLE_PART,
                                                        empty_string, p, subtile, rotation, ll,
                                                        nv_goggles_activated, height_3d_temp, 0, vd.variant.id );
                if( ret && vd.has_cargo ) {
                    draw_item_highlight( p, height_3d_temp );
                }
                // Do not increment height_3d for roof vparts
                if( !roof ) {
                    height_3d = height_3d_temp;
                }
                if( ret && !vd.carried_furn.empty() ) {
                    draw_from_id_string( vd.carried_furn,
                                         TILE_CATEGORY::FURNITURE, empty_string, p, 0, angle_to_dir4( 0_degrees ), ll, nv_goggles_activated,
                                         height_3d );
                }
                return ret;
            }
        }
    }
    if( overridden ) {
        // and then draw the override vpart
        const vpart_id &vp2 = std::get<0>( override->second );
        if( vp2 ) {
            const char part_mod = std::get<1>( override->second );
            const int subtile = part_mod == 1 ? open_ : part_mod == 2 ? broken : 0;
            const int rotation = angle_to_dir4( 270_degrees - std::get<2>( override->second ) );
            const int draw_highlight = std::get<3>( override->second );
            const std::string vpname = "vp_" + vp2.str();
            // tile overrides are never memorized
            // tile overrides are always shown with full visibility
            int height_3d_temp = height_3d;
            const bool ret = memorize_only
                             ? false
                             : draw_from_id_string( vpname, TILE_CATEGORY::VEHICLE_PART, empty_string, p, subtile,
                                                    rotation, lit_level::LIT, false, height_3d_temp );
            if( ret && draw_highlight ) {
                draw_item_highlight( p, height_3d_temp );
            }
            if( !roof ) {
                height_3d = height_3d_temp;
            }
            return ret;
        }
    } else if( !roof && invisible[0] ) {
        // try drawing memory if invisible and not overridden
        const memorized_tile &t = get_vpart_memory_at( here.get_abs( p ) );
        std::string_view tid = t.get_dec_id();
        if( !tid.empty() ) {
            int height_3d_temp = height_3d;
            std::string_view tvar;
            const size_t variant_separator = tid.find( vehicles::variant_separator );
            if( variant_separator != std::string::npos ) {
                tvar = tid.substr( variant_separator + 1 );
                tid = tid.substr( 0, variant_separator );
            }
            return memorize_only
                   ? false
                   : draw_from_id_string(
                       std::string( tid ), TILE_CATEGORY::VEHICLE_PART, empty_string, p, t.get_dec_subtile(),
                       t.get_dec_rotation(), lit_level::MEMORIZED, nv_goggles_activated, height_3d_temp, 0,
                       std::string( tvar ) );
        }
    }
    return false;
}

bool cata_tiles::draw_critter_at_below( const tripoint_bub_ms &p, const lit_level, int &,
                                        const std::array<bool, 5> &invisible, const bool memorize_only )
{
    const map &here = get_map();

    if( memorize_only ) {
        return false;
    }

    // Check if we even need to draw below. If not, bail.
    const auto low_override = draw_below_override.find( p );
    const bool low_overridden = low_override != draw_below_override.end();
    if( low_overridden ? !low_override->second : ( invisible[0] ||
            here.dont_draw_lower_floor( p ) ) ) {
        return false;
    }

    tripoint_bub_ms pbelow( p + tripoint::below );

    // Get the critter at the location below. If there isn't one,
    // we can bail.
    const Creature *critter = get_creature_tracker().creature_at( pbelow, true );
    if( critter == nullptr ) {
        return false;
    }

    Character &you = get_player_character();
    // Check if the player can actually see the critter. We don't care if
    // it's via infrared or not, just whether or not they're seen. If not,
    // we can bail.
    if( !you.sees( here, *critter ) && !you.sees_with_specials( *critter ) ) {
        return false;
    }

    draw_square_below( pbelow.xy(), c_red, 2 );

    return true;
}

bool cata_tiles::draw_critter_at( const tripoint_bub_ms &p, lit_level ll, int &height_3d,
                                  const std::array<bool, 5> &invisible, const bool memorize_only )
{
    if( memorize_only ) {
        return false;
    }
    return draw_critter_sprite( p, ll, height_3d, invisible,
                                get_creature_tracker().creature_at( p, true ), false );
}

bool cata_tiles::draw_critter_sprite( const tripoint_bub_ms &p, lit_level ll, int &height_3d,
                                     const std::array<bool, 5> &invisible, const Creature *pcritter,
                                     [[maybe_unused]] bool realtime )
{
    const map &here = get_map();
    bool result;
    bool is_player;
    bool sees_player;
    Creature::Attitude attitude;
    Character &you = get_player_character();
#if defined(ENABLE_FP3D)
    struct realtime_visibility {
        bool viewer_sees = false;
        bool creature_cached = false;
        bool creature_sees_viewer = false;
    };
    static std::unordered_map<std::uint64_t, realtime_visibility> visibility_memo;
    static std::uint64_t visibility_generation = 0;
    const bool memoize_visibility = realtime && pcritter &&
                                    get_creature_tracker().continuous_projection() &&
                                    !fp3d_compositor::view_3d() && pcritter->realtime_entity_id() != 0;
    if( memoize_visibility && visibility_generation != fp3d_realtime_2d_pose::presentation_generation ) {
        visibility_memo.clear();
        visibility_generation = fp3d_realtime_2d_pose::presentation_generation;
    }
    bool viewer_sees = false;
    if( memoize_visibility ) {
        const auto id = pcritter->realtime_entity_id();
        const auto found = visibility_memo.find( id );
        if( found != visibility_memo.end() ) {
            viewer_sees = found->second.viewer_sees;
        } else {
            viewer_sees = you.sees( here, *pcritter );
            visibility_memo[id].viewer_sees = viewer_sees;
        }
    }
#else
    constexpr bool memoize_visibility = false;
    bool viewer_sees = false;
#endif
    const auto creature_sees_viewer = [&]( const Creature &creature ) {
        if( !memoize_visibility || creature.realtime_entity_id() == 0 ) {
            return creature.sees( here, you );
        }
        auto &entry = visibility_memo[creature.realtime_entity_id()];
        if( !entry.creature_cached ) {
            entry.creature_sees_viewer = creature.sees( here, you );
            entry.creature_cached = true;
        }
        return entry.creature_sees_viewer;
    };
#if defined(ENABLE_FP3D)
    const float lift = realtime && pcritter ?
                       fp3d_fling::sprite_scale * realtime::fling_queue::height( pcritter->realtime_entity_id() ) : 0.f;
    std::array<double, 2> offset{};
    if( realtime && pcritter ) {
        offset = fp3d_realtime_2d_pose::offset( *pcritter );
        float x = static_cast<float>( offset[0] - 0.5 );
        float y = static_cast<float>( offset[1] - 0.5 );
        if( pcritter->is_avatar() && !is_isometric() && tile_width > 0 && tile_height > 0 ) {
            // Cancel the same integer camera shift applied to the terrain.
            x = std::round( ( offset[0] - 0.5 ) * tile_width ) / tile_width;
            y = std::round( ( offset[1] - 0.5 ) * tile_height ) / tile_height;
        }
        y -= lift;
        drawing_character_step = { x, y, 0.f, 0.f, x != 0.f || y != 0.f };
    }
    on_out_of_scope reset_realtime_pose( [&]() {
        if( realtime ) {
            drawing_character_step = {};
        }
    } );
#endif
    const bool always_visible = pcritter && pcritter->has_flag( mon_flag_ALWAYS_VISIBLE );
    const auto override = monster_override.find( p );
    if( override != monster_override.end() ) {
        const mtype_id id = std::get<0>( override->second );
        if( !id ) {
            return false;
        }
        is_player = false;
        sees_player = false;
        attitude = std::get<3>( override->second );
        const std::string &chosen_id = id.str();
        const std::string &ent_subcategory = id.obj().species.empty() ?
                                             empty_string : id.obj().species.begin()->str();
        result = draw_from_id_string( chosen_id, TILE_CATEGORY::MONSTER, ent_subcategory, p,
                                      corner, 0, lit_level::LIT, false, height_3d );
    } else if( !invisible[0] || always_visible ) {
        if( pcritter == nullptr ) {
            return false;
        }
        const Creature &critter = *pcritter;

        if( !( memoize_visibility ? viewer_sees : you.sees( here, critter ) ) ) {
            const_dialogue d( get_const_talker_for( you ), get_const_talker_for( critter ) );
            enchant_cache::special_vision sees_with_special = you.enchantment_cache->get_vision( d );
            if( !sees_with_special.is_empty() ) {
                const enchant_cache::special_vision_descriptions special_vis_desc =
                    you.enchantment_cache->get_vision_description_struct( sees_with_special, d );
                return draw_from_id_string( special_vis_desc.id, TILE_CATEGORY::NONE, empty_string, p, 0, 0,
                                            lit_level::LIT, false, height_3d );
            }
            return false;
        }
        result = false;
        sees_player = false;
        is_player = false;
        attitude = Creature::Attitude::ANY;
#if defined(ENABLE_FP3D)
        const auto draw_contact_shadow = [&]() {
            if( !collecting_3d_overlays && !fp3d_compositor::view_3d() && !is_isometric() &&
                !invisible[0] && tile_width >= 16 &&
                ( is_native_menu_demo_worker() || get_option<bool>( "FP3D_2D_LIGHTING" ) ) ) {
                const point offset( std::lround( drawing_character_step.x * tile_width ),
                                    std::lround( ( drawing_character_step.y + lift ) * tile_height ) );
                fp3d_pixel_effects::contact_shadow( renderer.get(), player_to_screen( p.xy() ) + offset,
                                                   tile_width, tile_height );
            }
        };
#endif
        const monster *m = dynamic_cast<const monster *>( &critter );
        if( m != nullptr ) {
            const TILE_CATEGORY ent_category = TILE_CATEGORY::MONSTER;
            std::string ent_subcategory = empty_string;
            if( !m->type->species.empty() ) {
                ent_subcategory = m->type->species.begin()->str();
            }
            const int subtile = corner;
            // depending on the toggle flip sprite left or right
            int rot_facing = -2;
            if( m->facing == FacingDirection::RIGHT ) {
                rot_facing = 0;
            } else if( m->facing == FacingDirection::LEFT ) {
                rot_facing = -1;
            }
#if defined(ENABLE_FP3D)
            drawing_monster = !collecting_3d_overlays && ( realtime || !fp3d_compositor::active() ) ? m : nullptr;
            drawing_occupant = drawing_monster;
            draw_contact_shadow();
            on_out_of_scope reset_drawing_monster( [&]() {
                drawing_monster = nullptr;
                drawing_occupant = nullptr;
            } );
#endif
            if( rot_facing >= -1 ) {
                std::string chosen_id = m->type->id.str();
                if( m->has_effect( effect_ridden ) ) {
                    int pl_under_height = 6;
                    if( m->mounted_player ) {
                        draw_entity_with_overlays( *m->mounted_player, p, ll, pl_under_height );
                    }
                    const std::string prefix = "rid_";
                    std::string copy_id = chosen_id;
                    const std::string ridden_id = copy_id.insert( 0, prefix );
                    const tile_type *tt = tileset_ptr->find_tile_type( ridden_id );
                    if( tt ) {
                        chosen_id = ridden_id;
                    }
                }

                if( m->has_flag( mon_flag_COPY_SUMMONER_LOOK ) && m->get_summoner() != nullptr ) {
                    const Character *caster_char = m->get_summoner()->as_character();
                    if( caster_char != nullptr ) {
                        // caster is character
                        draw_entity_with_overlays( *caster_char, p, ll, height_3d, m->facing );
                        result = true;
                    }
                    const monster *caster_mon = m->get_summoner()->as_monster();
                    if( caster_mon != nullptr ) {
                        // caster is another monster
                        result = draw_from_id_string( caster_mon->type->id.str(), ent_category, ent_subcategory, p,
                                                      subtile, rot_facing, ll, false, height_3d );
                    }
                } else if( m->has_flag( mon_flag_COPY_AVATAR_LOOK ) ) {
                    draw_entity_with_overlays( *get_avatar().as_character(), p, ll, height_3d, m->facing );
                } else {
#if defined(ENABLE_FP3D)
                    zombie_profile = 0;
                    if( animate_creature_steps && !collecting_3d_overlays ) {
                        const tile_type *direct = tileset_ptr->find_tile_type( chosen_id );
                        if( direct && !direct->fg.empty() ) {
                            zombie_profile = fp3d_creature_walk::uses_silhouette( tileset_ptr->get_tileset_id(), chosen_id ) ?
                                             fp3d_creature_walk::ultica_species( chosen_id ) :
                                             fp3d_creature_walk::movement_profile( chosen_id );
                        }
                    }
                    if( zombie_profile ) {
                        const auto pos = m->pos_abs();
                        const uint64_t actor = realtime ? m->realtime_entity_id() : 0;
                        zombie_step = creature_steps.update( actor ? actor : reinterpret_cast<uintptr_t>( m ),
                                      pos.x() + double( drawing_character_step.x ),
                                      pos.y() + double( drawing_character_step.y ), pos.z(), sprite_walk_frame,
                                      fp3d_creature_walk::playback_rate( *m ) );
                        sprite_walk_frame_active |= zombie_step >= 0;
                    }
                    if( realtime && !collecting_3d_overlays && tileset_ptr && get_option<bool>( "FP3D_CREATURE_ANIMATION" ) ) {
                        static const efftype_id downed( "downed" );
                        const bool grounded = m->has_effect( downed );
                        const int phase = ( grounded || !realtime::life::revived.empty() ) &&
                                          chosen_id != "unknown_monster" ?
                                          realtime::life::pose( m, m->realtime_entity_id() ) : -1;
                        const int down = phase >= 0 ? realtime::life::select( phase, true, grounded ) : -1;
                        if( down >= 0 && fp3d_creature_walk::supports_falls( tileset_ptr->get_tileset_id() ) ) {
                            zombie_step = down;
                            zombie_profile = fp3d_materials::monster_fall_profile( chosen_id, tileset_ptr.get() );
                            sprite_walk_frame_active = true;
                        } else if( chosen_id != "unknown_monster" && !m->has_effect( downed ) &&
                                   fp3d_creature_attack::supports( tileset_ptr->get_tileset_id() ) ) {
                            const int attack = realtime::monster_attack::pose( m->realtime_entity_id() );
                            if( attack >= 0 ) {
                                zombie_step = attack;
                                const auto &pack = tileset_ptr->get_tileset_id();
                                const auto *tile = tileset_ptr->find_tile_type( chosen_id );
                                zombie_profile = tile && fp3d_creature_attack::udp_zombie( pack, chosen_id, attack,
                                                 tile->animated, tile->fg.size() ) ? 1 :
                                                 fp3d_creature_attack::species_for( pack, chosen_id );
                                sprite_walk_frame_active = true;
                            }
                        }
                    }
#endif
#if defined(ENABLE_FP3D)
                    const auto *event = realtime && !collecting_3d_overlays &&
                                        !realtime::life::special( zombie_step ) ?
                                        realtime::evolution::lookup( m->realtime_entity_id(), chosen_id, true ) : nullptr;
                    const int frame = event ? event->frame( realtime::evolution::clock::now() ) : -1;
                    const auto growth = frame >= 0 && ( zombie_step < fp3d_zombie_fall::first ||
                                        zombie_step > fp3d_zombie_fall::last ) &&
                                        get_option<bool>( "FP3D_CREATURE_ANIMATION" ) ?
                                        growth_pose( tileset_ptr, event->from, chosen_id,
                                                tile_variation::monster_roll( m ), frame ) : std::nullopt;
                    if( growth ) {
                        zombie_step = frame;
                        sprite_walk_frame_active = true;
                        const int base = height_3d;
                        for( int i = 0; i < 2; ++i ) {
                            if( !growth->parts[i].strips.empty() ) {
                                growth_layer = &growth->parts[i];
                                height_3d = base;
                                result = draw_from_id_string( i ? chosen_id : event->from, ent_category,
                                         ent_subcategory, p, subtile, rot_facing, ll, false, height_3d );
                                growth_layer = nullptr;
                            }
                        }
                    } else if( realtime::life::opening( zombie_step ) ) {
                        zombie_step = -1;
                        result = draw_from_id_string( "corpse_" + chosen_id, TILE_CATEGORY::ITEM, empty_string,
                                                      p, 0, 0, ll, false, height_3d );
                    } else
#endif
                    {
                        result = draw_from_id_string( chosen_id, ent_category, ent_subcategory, p,
                                                      subtile, rot_facing, ll, false, height_3d );
                    }
#if defined(ENABLE_FP3D)
                    zombie_step = -1;
#endif
                }

                draw_entity_with_overlays( *m, p, ll, height_3d );
                sees_player = creature_sees_viewer( *m );
                attitude = m->attitude_to( you );
            }
        }
        const Character *pl = dynamic_cast<const Character *>( &critter );
        if( pl != nullptr ) {
#if defined(ENABLE_FP3D)
            if( pl->is_avatar() && is_native_menu_demo_worker() ) {
                // Avatar is only an invulnerable and invisible camera anchor.
                // Neither it nor its equipment belongs in the menu scene.
                return false;
            }
#endif
#if defined(ENABLE_FP3D)
            if( animate_sprite_steps ) {
                using fp3d_multiplayer::peer_pose;
                const auto gait = pl->is_mounted() ? fp3d_sprite_walk::gait::idle :
                                  peer_pose::walking_gait( peer_pose::posture( *pl, here ) );
                const auto tile = pl->pos_abs();
                // Use the unrounded sub-tile position, before camera compensation.
                const auto step = realtime ?
                                  sprite_steps.realtime( pl->realtime_entity_id(), tile.x() + offset[0],
                                          tile.y() + offset[1], tile.z(), sprite_walk_frame, gait ) :
                                  sprite_steps.update( pl->getID().get_value(), tile, sprite_walk_frame, gait );
                if( realtime ) {
                    drawing_character_step.tilt = step.tilt;
                    drawing_character_step.lift = step.lift;
                    drawing_character_step.active |= step.active;
                } else {
                    // The 2D camera follows the avatar's confirmed tile immediately.
                    // Only animate its gait here; translating it again makes it lag
                    // behind the camera. Independent NPCs keep their full step.
                    drawing_character_step = pl->is_avatar() ? step.at_camera_anchor() : step;
                }
                sprite_walk_frame_active |= step.active;
            }
            drawing_occupant = realtime && !collecting_3d_overlays && pl->is_npc() ? pl : nullptr;
            if( !pl->in_vehicle && !pl->is_mounted() ) {
                draw_contact_shadow();
            }
            on_out_of_scope reset_walk_pose( [&]() {
                drawing_occupant = nullptr;
                if( !realtime ) {
                    drawing_character_step = {};
                }
            } );
#endif
            draw_entity_with_overlays( *pl, p, ll, height_3d );
            result = true;
            if( pl->is_avatar() ) {
                is_player = true;
            } else {
                sees_player = creature_sees_viewer( *pl );
                attitude = pl->attitude_to( you );
            }
        }
    } else {
        // invisible
        if( pcritter == nullptr ) {
            return false;
        }
        const_dialogue d( get_const_talker_for( you ), get_const_talker_for( *pcritter ) );
        const enchant_cache::special_vision sees_with_special = you.enchantment_cache->get_vision( d );
        if( !sees_with_special.is_empty() ) {

            const bool scope_is_blocking = you.is_avatar() &&
                                           ( get_creature_tracker().continuous_projection() ?
                                             you.as_avatar()->cant_see( p ) && !sees_with_special.ignores_aiming_cone :
                                             you.as_avatar()->cant_see( p ) || sees_with_special.ignores_aiming_cone );
            if( !scope_is_blocking ) {
                const enchant_cache::special_vision_descriptions special_vis_desc =
                    you.enchantment_cache->get_vision_description_struct( sees_with_special, d );
                return draw_from_id_string( special_vis_desc.id, TILE_CATEGORY::NONE, empty_string, p,
                                            0, 0, lit_level::LIT, false, height_3d );
            } else {
                return false;
            }
        } else {
            return false;
        }
    }

    if( result && !is_player && show_creature_overlay_icons ) {
        std::string draw_id = "overlay_" + Creature::attitude_raw_string( attitude );
        if( sees_player && !you.has_trait( trait_INATTENTIVE ) ) {
            draw_id += "_sees_player";
        }
        if( tileset_ptr->find_tile_type( draw_id ) ) {
            draw_from_id_string( draw_id, TILE_CATEGORY::NONE, empty_string, p, 0, 0,
                                 lit_level::LIT, false, height_3d );
        }
    }
    return result;
}

bool cata_tiles::draw_critter_above( const tripoint_bub_ms &p, lit_level ll, int &height_3d,
                                     const std::array<bool, 5> &invisible )
{
    if( invisible[0] ) {
        return false;
    }

    tripoint_bub_ms scan_p( p + tripoint::above );
    map &here = get_map();
    Character &you = get_player_character();
    const Creature *pcritter = nullptr;
    // Search for a creature above
    while( pcritter == nullptr && scan_p.z() <= OVERMAP_HEIGHT &&
           !here.dont_draw_lower_floor( scan_p ) &&
           scan_p.z() - you.posz() <= fov_3d_z_range ) {
        pcritter = get_creature_tracker().creature_at( scan_p, true );
        scan_p.z()++;
    }

    // Abort if no creature found
    if( pcritter == nullptr ) {
        return false;
    }
    const Creature &critter = *pcritter;

    // Draw shadow
    if( draw_from_id_string( "shadow", TILE_CATEGORY::NONE, empty_string, p,
                             0, 0, ll, false, height_3d ) && scan_p.z() - 1 > you.posz() && you.sees( here, critter ) ) {

        bool is_player = false;
        bool sees_player = false;
        Creature::Attitude attitude = Creature::Attitude::ANY;

        // Get critter status disposition if monster
        const monster *m = dynamic_cast<const monster *>( &critter );
        if( m != nullptr ) {
            sees_player = m->sees( here, you );
            attitude = m->attitude_to( you );
        }

        // Get critter status disposition if character
        const Character *pl = dynamic_cast<const Character *>( &critter );
        if( pl != nullptr ) {
            if( pl->is_avatar() ) {
                is_player = true;
            } else {
                sees_player = pl->sees( here, you );
                attitude = pl->attitude_to( you );
            }
        }

        // Draw overlay for shadow owner
        if( !is_player ) {
            std::string draw_id = "overlay_" + Creature::attitude_raw_string( attitude );
            if( sees_player && !you.has_trait( trait_INATTENTIVE ) ) {
                draw_id += "_sees_player";
            }
            if( tileset_ptr->find_tile_type( draw_id ) ) {
                draw_from_id_string( draw_id, TILE_CATEGORY::NONE, empty_string, p, 0, 0,
                                     lit_level::LIT, false, height_3d );
            }
        }
        return true;
    } else {
        return false;
    }
}

bool cata_tiles::draw_zone_mark( const tripoint_bub_ms &p, lit_level ll, int &height_3d,
                                 const std::array<bool, 5> &invisible, const bool memorize_only )
{
    if( memorize_only ) {
        return false;
    }

    if( invisible[0] ) {
        return false;
    }

    if( !g->is_zones_manager_open() ) {
        return false;
    }

    const zone_manager &mgr = zone_manager::get_manager();
    const tripoint_abs_ms abs = get_map().get_abs( p );
    const zone_data *zone = mgr.get_bottom_zone( abs );

    if( zone && zone->has_options() ) {
        const mark_option *option = dynamic_cast<const mark_option *>( &zone->get_options() );

        if( option && !option->get_mark().empty() ) {
            return draw_from_id_string( option->get_mark(), TILE_CATEGORY::NONE, empty_string, p,
                                        0, 0, ll, nv_goggles_activated, height_3d );
        }
    }

    return false;
}

bool cata_tiles::draw_zombie_revival_indicators( const tripoint_bub_ms &pos, const lit_level /*ll*/,
        int &height_3d, const std::array<bool, 5> &invisible, const bool memorize_only )
{
    if( memorize_only ) {
        return false;
    }

    map &here = get_map();
    if( tileset_ptr->find_tile_type( ZOMBIE_REVIVAL_INDICATOR ) && !invisible[0] &&
        item_override.find( pos ) == item_override.end() &&
        here.could_see_items( pos, get_player_character() ) ) {
        for( item &i : here.i_at( pos ) ) {
            if( i.can_revive() ) {
#if defined(ENABLE_FP3D)
                if( !realtime::life::local.empty() && i.get_mtype() &&
                    get_option<bool>( "FP3D_CREATURE_ANIMATION" ) && fp3d_creature_walk::supports_falls( tileset_ptr->get_tileset_id() ) &&
                    std::any_of( realtime::life::local.begin(), realtime::life::local.end(), [&]( const auto &body ) {
                        return body.covers( here.get_abs( pos ), "corpse_" + i.get_mtype()->id.str(), realtime::life::clock::now() );
                    } ) ) {
                    continue;
                }
#endif
                return draw_from_id_string( ZOMBIE_REVIVAL_INDICATOR, TILE_CATEGORY::NONE,
                                            empty_string, pos, 0, 0, lit_level::LIT, false, height_3d );
            }
        }
    }
    return false;
}

void cata_tiles::draw_zlevel_overlay( const tripoint_bub_ms &p, const lit_level ll, int &height_3d )
{
    // Draws zlevel fog using geometry renderer
    // Slower than sprites so only use as fallback when sprite missing
    const point screen = player_to_screen( p.xy() );
    SDL_Rect draw_rect;
    if( is_isometric() ) {
        // See comments in get_window_base_tile_counts for an explanation of tile width
        // and height.
        //
        // Because different tilesets may have different tile shapes, we cannot
        // draw a tile that fits every tileset, so this only acts as a placeholder
        // and the tilesets should make a tile that matches the shape of other
        // sprites.
        draw_rect.x = screen.x;
        // scry
        // + th - tw / 2.0   /* cancel out the shifting in player_to_screen */
        // - height_3d
        // + tw / 8.0        /* shift 1/4 of normal height to avoid overlap among overlays */
        draw_rect.y = screen.y + tile_height - tile_width * 3 / 8 - height_3d;
        draw_rect.w = tile_width;
        // Make the tile half the normal height to avoid overlap among overlays
        draw_rect.h = tile_width / 4;
    } else {
        draw_rect.x = screen.x;
        draw_rect.y = screen.y - height_3d;
        draw_rect.w = tile_width;
        draw_rect.h = tile_height;
    }

    // Overlay color is based on light level
    SDL_Color fog_color = curses_color_to_SDL( c_black );
    if( ll == lit_level::BRIGHT_ONLY || ll == lit_level::BRIGHT || ll == lit_level::LIT ) {
        fog_color = curses_color_to_SDL( c_light_gray );
    } else if( ll == lit_level::LOW ) {
        fog_color = curses_color_to_SDL( c_dark_gray );
    }
    // Setting for fog transparency
    // On isometric tilesets, fog intensity scales with zlevel_height in tile_config.json
    fog_color.a = fog_alpha;

    // Change blend mode for transparency to work
    // Disable after to avoid visual bugs
    SetRenderDrawBlendMode( renderer, SDL_BLENDMODE_BLEND );
    geometry->rect( renderer, draw_rect, fog_color );
    SetRenderDrawBlendMode( renderer, SDL_BLENDMODE_NONE );
}

#if defined(ENABLE_FP3D)
std::vector<std::string> cata_tiles::peer_layers( const Character &who )
{
    const auto overrides = who.get_functioning_mutations( true, false,
    []( const mutation_branch &mut ) {
        return mut.override_look.has_value();
    } );
    const auto base = who.is_avatar() ? ( who.male ? "player_male" : "player_female" ) :
                      ( who.male ? "npc_male" : "npc_female" );
    std::vector<std::string> result{ overrides.empty() ? base : overrides.front()->override_look->id };
    for( const auto &overlay : overrides.empty() ? who.get_overlay_ids() :
         who.get_overlay_ids_when_override_look() ) {
        std::string id;
        if( find_overlay_looks_like( who.male, overlay.first, overlay.second, id ) ) {
            result.push_back( id );
        }
    }
    // Legacy inventory portraits include the base in the 64-entry limit.
    if( result.size() > 64 ) {
        result.erase( result.begin() + 1, result.end() - 63 );
    }
    return result;
}

// The preview renderer fits all resolved layers to one shared bounding box.
static thread_local const std::vector<std::string> *peer_preview_layers = nullptr;

SDL_Texture_Ptr fp3d_multiplayer::inventory_snapshot::portrait_texture( const avatar &context ) const
{
    restore_on_out_of_scope reset( peer_preview_layers );
    peer_preview_layers = &portrait_layers;
    return fp3d_materials::character_icon( context );
}

void texture::draw_water_bed( ImDrawList &list, point origin, int width, int height, float opacity ) const
{
    if( auto *tex = sdl_texture_ptr.get() ) {
        const auto &r = srcrect;
        list.AddImage( reinterpret_cast<ImTextureID>( tex ), { float( origin.x ), float( origin.y ) },
                       { float( origin.x + width ), float( origin.y + height ) },
                       { float( r.x ) / tex->w, float( r.y ) / tex->h },
                       { float( r.x + r.w ) / tex->w, float( r.y + r.h ) / tex->h },
                       IM_COL32( 255, 255, 255, int( 255 * opacity ) ) );
    }
}

void cata_tiles::draw_peer_water( ImDrawList &list, const std::string &id, point_abs_ms world,
                                  point screen, int size, lit_level light, bool night_vision ) const
{
    const ter_str_id terrain( id );
    if( tileset_ptr && terrain.is_valid() && terrain->has_flag( ter_furn_flag::TFLAG_SWIMMABLE ) ) {
        pixel_water water( *tileset_ptr, size, size, false );
        water.add( renderer, *terrain, world, screen, light, night_vision, &list );
    }
}

void cata_tiles::draw_debris( const std::string &id, float x, float y, float size, float ms,
                              unsigned seed, bool dim, ImDrawList *list ) const
{
    if( !tileset_ptr || size <= 0 || ms < 0 || ms >= fp3d_debris::duration.count() ) {
        return;
    }
    const bool glass = id.find( "window" ) != std::string::npos || id.find( "glass" ) != std::string::npos;
    const bool wood = id.find( "wood" ) != std::string::npos || id.find( "door" ) != std::string::npos ||
                      id.find( "table" ) != std::string::npos || id.find( "bookcase" ) != std::string::npos;
    const bool metal = id.find( "metal" ) != std::string::npos || id.find( "steel" ) != std::string::npos ||
                       id.find( "bars" ) != std::string::npos;
    const SDL_Color base = glass ? SDL_Color{ 158, 217, 231, 255 } :
                           metal ? SDL_Color{ 156, 161, 171, 255 } :
                           wood ? SDL_Color{ 173, 122, 76, 255 } : SDL_Color{ 157, 149, 136, 255 };
    // Resolve on the displaying client, never send host atlas indices.
    const auto category = string_starts_with( id, "vp_" ) ? TILE_CATEGORY::VEHICLE_PART :
                          furn_str_id( id ).is_valid() ? TILE_CATEGORY::FURNITURE : TILE_CATEGORY::TERRAIN;
    auto found = find_tile_looks_like( id, category, "" );
    if( found && found->tile().multitile ) {
        for( const auto *suffix : { "_center", "_unconnected", "_edge" } ) {
            auto tile = find_tile_with_season( found->id() + suffix );
            if( tile && !tile->tile().fg.empty() ) {
                found = tile;
                break;
            }
        }
    }
    const texture *art = nullptr;
    if( found ) {
        const auto &tile = found->tile();
        const auto *images = ( tile.fg.empty() ? tile.bg : tile.fg ).pick( seed );
        if( images && !images->empty() ) {
            art = tileset_ptr->get_tile( images->front() );
        }
    }
    SDL_Texture *atlas = art ? art->sdl_texture_ptr.get() : nullptr;
    // A common quad stream keeps SDL and ImGui trajectories, shading and UVs aligned.
    std::vector<SDL_Vertex> vertices;
    std::vector<int> indices;
    SDL_BlendMode saved = SDL_BLENDMODE_NONE;
    if( !list ) {
        SDL_GetRenderDrawBlendMode( renderer.get(), &saved );
        SDL_SetRenderDrawBlendMode( renderer.get(), SDL_BLENDMODE_BLEND );
        vertices.reserve( 256 );
        indices.reserve( 384 );
    }
    const auto quad = [&]( const std::array<ImVec2, 4> &v, SDL_Color tint, float shade, float alpha,
                           const SDL_FRect *uv = nullptr ) {
        const float light = shade * ( dim ? .54f : 1.f );
        const SDL_FColor c{ light * tint.r / 255.f, light * tint.g / 255.f, light * tint.b / 255.f, alpha };
        const SDL_FRect r = uv ? *uv : SDL_FRect{};
        const ImVec2 coords[] = { { r.x, r.y }, { r.x + r.w, r.y },
                                  { r.x + r.w, r.y + r.h }, { r.x, r.y + r.h } };
        if( list ) {
            const ImU32 color = ImGui::ColorConvertFloat4ToU32( { c.r, c.g, c.b, c.a } );
            if( uv ) {
                list->AddImageQuad( reinterpret_cast<ImTextureID>( atlas ), v[0], v[1], v[2], v[3],
                                    coords[0], coords[1], coords[2], coords[3], color );
            } else {
                list->AddQuadFilled( v[0], v[1], v[2], v[3], color );
            }
        } else {
            const int first = vertices.size();
            for( int i = 0; i < 4; ++i ) {
                vertices.push_back( { { v[i].x, v[i].y }, c, { coords[i].x, coords[i].y } } );
            }
            for( int j : { 0, 1, 2, 0, 2, 3 } ) {
                indices.push_back( first + j );
            }
        }
    };
    using fp3d_debris::chip;
    std::array<chip, 22> chips;
    int count = 0;
    fp3d_debris::simulate( seed, ms, glass, [&]( const chip &p ) {
        chips[count++] = p;
    } );
    std::sort( chips.begin(), chips.begin() + count, []( const chip &a, const chip &b ) {
        return a.ground < b.ground;
    } );
    // First batch: contact shadows, shaded sides and opaque colour beneath
    // the sampled patch, including on very thin or partially transparent art.
    for( int pass = 0; pass < ( atlas ? 2 : 1 ); ++pass ) {
        for( int i = 0; i < count; ++i ) {
            const chip &p = chips[i];
            const float cx = std::round( x + size * p.x ), cy = std::round( y + size * p.y );
            const float half = std::max( 1.f, std::round( p.size * size * .5f ) );
            const float height = half * ( glass ? .49f : wood && i % 2 ? .64f : .92f );
            const float a = std::cos( p.angle ), b = std::sin( p.angle );
            const auto at = [&]( float u, float v, float depth = 0.f ) {
                return ImVec2( cx + a * u - b * v + depth, cy + b * u + a * v + depth );
            };
            const float d = glass ? 0.f : std::max( 1.f, std::round( half * .47f ) );
            const std::array<ImVec2, 4> face = { at( -half, -height ), at( half, -height ),
                       at( half, height ), at( -half, height ) };
            if( !pass ) {
                const float ground = std::round( y + size * p.ground + half );
                quad( { ImVec2( cx - half, ground ), ImVec2( cx + half, ground ),
                        ImVec2( cx + half, ground + 1 ), ImVec2( cx - half, ground + 1 ) },
                      { 10, 9, 13, 255 }, 1.f, .35f * p.alpha );
                if( d > 0 ) {
                    quad( { at( -half, -height, d ), at( half, -height, d ),
                            at( half, height, d ), at( -half, height, d ) }, base, .40f, p.alpha );
                }
                quad( face, base, .72f + ( p.sample % 23 ) * .012f, p.alpha );
                continue;
            }
            const auto &r = art->srcrect;
            const int span = std::max( 1, std::min( r.w, r.h ) / 8 );
            unsigned sample = p.sample;
            for( int attempt = 0; attempt < 10; ++attempt ) {
                sample = sample * 1664525u + 1013904223u;
                const int u = ( sample >> 16 ) % ( r.w - span + 1 );
                const int v = ( sample & 65535u ) % ( r.h - span + 1 );
                if( !art->opaque( ( u + span * .5f ) / r.w, ( v + span * .5f ) / r.h ) ) {
                    continue;
                }
                const SDL_FRect uv{ float( r.x + u ) / atlas->w, float( r.y + v ) / atlas->h,
                                    float( span ) / atlas->w, float( span ) / atlas->h };
                quad( face, { 255, 255, 255, 255 }, .8f + ( i % 3 ) * .1f, p.alpha, &uv );
                break;
            }
        }
        if( !list && !indices.empty() ) {
            SDL_RenderGeometry( renderer.get(), pass ? atlas : nullptr, vertices.data(),
                                vertices.size(), indices.data(), indices.size() );
            vertices.clear();
            indices.clear();
        }
    }
    if( !list ) {
        SDL_SetRenderDrawBlendMode( renderer.get(), saved );
    }
}

bool cata_tiles::draw_peer_tile( ImDrawList &list, const std::string &id, float x, float y,
                                 float size, bool left, lit_level light, bool night_vision,
                                 const ImVec2 *cursor, TILE_CATEGORY category, uint64_t entity_id,
                                 int connections, int rotation_override, int walk_frame,
                                 const std::string &evolving_from, const fp3d_evolution::layer *growth,
                                 fp3d_vegetation::pose foliage, const fp3d_sprite_walk::transform *stride ) const
{
    if( !tileset_ptr ) {
        return false;
    }
    if( category == TILE_CATEGORY::MONSTER && string_starts_with( id, "rid_" ) &&
        !tileset_ptr->find_tile_type( id ) && !mtype_id( id ).is_valid() &&
        mtype_id( id.substr( 4 ) ).is_valid() ) {
        return draw_peer_tile( list, id.substr( 4 ), x, y, size, left, light, night_vision, cursor,
                               category, entity_id, connections, rotation_override, walk_frame, evolving_from, growth );
    }
    if( category == TILE_CATEGORY::MONSTER && !growth && !evolving_from.empty() &&
        realtime::evolution::layer( walk_frame ) ) {
        const unsigned seed = tile_variation::mix_seed( tile_variation::entity_seed( entity_id ) );
        if( const auto pose = growth_pose( tileset_ptr, evolving_from, id, seed, walk_frame ) ) {
            bool pointed = false;
            for( int i = 0; i < 2; ++i ) {
                if( !pose->parts[i].strips.empty() ) {
                    pointed |= draw_peer_tile( list, i ? id : evolving_from, x, y, size, left, light,
                                               night_vision, cursor, category, entity_id, connections,
                                               rotation_override, walk_frame, {}, &pose->parts[i] );
                }
            }
            return pointed;
        }
    }
    // Use the same variant chain and looks_like fallback as native map tiles.
    bool symbol_attack = false;
    auto found = [&] {
        if( category == TILE_CATEGORY::MONSTER ) {
            // Modded monsters need not have a mon_ prefix. Keep symbol art
            // in the same draw and alpha-picking path as regular sprites.
            if( auto art = find_tile_looks_like( id, category, "" ) ) {
                return art;
            }
            symbol_attack = walk_frame >= realtime::monster_attack::first && walk_frame <= realtime::monster_attack::maximum;
            const mtype_id type( id );
            if( type.is_valid() ) {
                const auto sym = UTF8_getch( type->sym );
                if( sym != 0 && sym < 256 ) {
                    for( const int fg : { ascii_foreground( type->color ), -1 } ) {
                        if( auto glyph = find_tile_with_season( get_ascii_tile_id( sym, fg, -1 ) ) ) {
                            left = false;
                            return glyph;
                        }
                    }
                }
            }
            if( auto unknown = find_tile_with_season( "unknown_monster" ) ) {
                return unknown;
            }
            return find_tile_with_season( "unknown" );
        }
        if( category == TILE_CATEGORY::ITEM ) {
            const auto split = id.find( vehicles::variant_separator );
            const auto &base = split == std::string::npos ? id : id.substr( 0, split );
            const auto variant = split == std::string::npos ? "" : id.substr( split + 1 );
            if( auto art = find_tile_looks_like( base, category, variant ) ) {
                return art;
            }
            // Resolve a missing mod sprite without constructing a random item on every frame.
            const itype_id type( base );
            if( item::type_is_defined( type ) ) {
                const itype *definition = item::find_type( type );
                const auto sym = UTF8_getch( definition->sym );
                if( sym != 0 && sym < 256 ) {
                    for( const int fg : { ascii_foreground( definition->color ), -1 } ) {
                        if( auto glyph = find_tile_with_season( get_ascii_tile_id( sym, fg, -1 ) ) ) {
                            return glyph;
                        }
                    }
                }
                if( auto art = find_tile_with_season( "unknown_item_" + definition->get_item_type_string() ) ) {
                    return art;
                }
            }
            if( auto art = find_tile_with_season( "unknown_item" ) ) {
                return art;
            }
            return find_tile_with_season( "unknown" );
        }
        if( category == TILE_CATEGORY::VEHICLE_PART || string_starts_with( id, "vp_" ) ) {
            const auto split = id.find( vehicles::variant_separator );
            const auto end = split == std::string::npos ? split : id.find( vehicles::variant_separator, split + 1 );
            const auto variant = split == std::string::npos ? "" : id.substr( split + 1, end - split - 1 );
            const auto state = end == std::string::npos ? "" : id.substr( end + 1 );
            auto art = find_tile_looks_like( id.substr( 0, split ), TILE_CATEGORY::VEHICLE_PART, variant );
            return fp3d_vehicle::state_tile( art, state == "open", state == "broken",
            [&]( const std::string &key ) {
                return find_tile_with_season( key );
            } );
        }
        if( category == TILE_CATEGORY::TERRAIN || string_starts_with( id, "t_" ) ) {
            return find_tile_looks_like( id, TILE_CATEGORY::TERRAIN, "" );
        }
        if( category == TILE_CATEGORY::FIELD || category == TILE_CATEGORY::FURNITURE ) {
            return find_tile_looks_like( id, category, "" );
        }
        if( string_starts_with( id, "f_" ) ) {
            return find_tile_looks_like( id, TILE_CATEGORY::FURNITURE, "" );
        }
        if( string_starts_with( id, "mon_" ) ) {
            return find_tile_looks_like( id, TILE_CATEGORY::MONSTER, "" );
        }
        return find_tile_with_season( id );
    }();
    if( !found ) {
        return false;
    }
    int rotation = 0;
    if( connections >= 0 ) {
        int subtile = 0;
        int turns = 0;
        const bool overlay = category == TILE_CATEGORY::FIELD || category == TILE_CATEGORY::TRAP;
        get_rotation_and_subtile( connections & 15, overlay ? 0 : CHAR_MAX, turns, subtile );
        rotation = rotation_override >= 0 ? rotation_override : turns;
        const auto &key = multitile_keys[subtile];
        const auto &available = found->tile().available_subtiles;
        if( found->tile().multitile &&
            std::find( available.begin(), available.end(), key ) != available.end() ) {
            if( auto connected = find_tile_with_season( found->id() + "_" + key ) ) {
                found = connected;
            }
        }
    }
    const auto &tile = found->tile();
    if( !tile.rotates ) {
        rotation = 0;
    }
    const float scale = size / std::max( 1, tileset_ptr->get_tile_width() );
    bool hit = false;
    unsigned roll = entity_id ? tile_variation::mix_seed( tile_variation::entity_seed( entity_id ) ) : 0;
    if( tile.animated && ( tile.fg.size() > 1 || tile.bg.size() > 1 ) ) {
        roll = animated_tile_roll( tile, roll );
    } else if( category != TILE_CATEGORY::MONSTER ) {
        roll = 0;
    }
    const auto layer = [&]( const weighted_int_list<std::vector<int>> &images, bool foreground ) {
        const auto *indices = images.pick( roll );
        if( !indices || indices->empty() ) {
            return;
        }
        const int index = ( *indices )[rotation % indices->size()];
        const auto *sprite = lit_sprite( *tileset_ptr, index, light, night_vision );
        // A partially populated light atlas may have an empty slot at a valid index.
        if( !sprite || !sprite->sdl_texture_ptr ) {
            sprite = tileset_ptr->get_tile( index );
        }
        if( !sprite || !sprite->sdl_texture_ptr ) {
            return;
        }
        auto *tex = sprite->sdl_texture_ptr.get();
        const auto &r = sprite->srcrect;
        const ImVec2 start( x + tile.offset.x * scale, y + tile.offset.y * scale );
        const ImVec2 end( start.x + r.w * tile.pixelscale * scale,
                          start.y + r.h * tile.pixelscale * scale );
        float du = 0.f;
        float dv = 0.f;
        if( ( connections >= 0 || string_starts_with( id, "vp_" ) ) && tile.pixelscale * scale > 1.f ) {
            SDL_ScaleMode mode = SDL_SCALEMODE_NEAREST;
            if( SDL_GetTextureScaleMode( tex, &mode ) && mode == SDL_SCALEMODE_LINEAR ) {
                du = fp3d_peer_grid::linear_inset( r.w, end.x - start.x );
                dv = fp3d_peer_grid::linear_inset( r.h, end.y - start.y );
            }
        }
        const float u = ( r.x + du ) / tex->w;
        const float v = ( r.y + dv ) / tex->h;
        const float u2 = ( r.x + r.w - du ) / tex->w;
        const float v2 = ( r.y + r.h - dv ) / tex->h;
        if( foreground && foliage.animated && end.x > start.x && end.y > start.y ) {
            const int turns = indices->size() == 1 && !is_isometric() ? rotation % 4 : 0;
            const auto *art = tileset_ptr->get_tile( index );
            const auto trunk = [&]( int cut ) {
                list.PushClipRect( { std::floor( start.x ), float( cut ) },
                                   { std::ceil( end.x ), std::ceil( end.y ) }, true );
                list.AddImage( reinterpret_cast<ImTextureID>( tex ), start, end, { u, v }, { u2, v2 } );
                list.PopClipRect();
            };
            if( art && ( turns % 2 == 0 || r.w == r.h ) &&
                draw_foliage( renderer.get(), &list, tex, r, *art,
                              { start.x, start.y, end.x - start.x, end.y - start.y }, size, foliage, turns, trunk ) ) {
                return;
            }
        }
        const bool attack = walk_frame >= realtime::monster_attack::first && walk_frame <= realtime::monster_attack::maximum && id != "unknown_monster" &&
                            fp3d_creature_attack::supports( tileset_ptr->get_tileset_id() );
        const bool falling = walk_frame >= fp3d_zombie_fall::first && ( walk_frame <= fp3d_zombie_fall::last || realtime::life::special( walk_frame ) ) &&
                             fp3d_creature_walk::supports_falls( tileset_ptr->get_tileset_id() );
        if( foreground && walk_frame >= 0 && category == TILE_CATEGORY::MONSTER &&
            ( growth || falling || attack || ( walk_frame < fp3d_zombie_fall::first &&
                                     tileset_ptr->find_tile_type( id ) == &tile ) ) ) {
            using namespace fp3d_creature_walk;
            const auto &pack = tileset_ptr->get_tileset_id();
            int variant = 0;
            if( growth ) {
                variant = -1;
            } else if( attack && symbol_attack ) {
                variant = fp3d_creature_attack::glyph;
            } else if( attack && !fp3d_creature_attack::udp_zombie( pack, id, walk_frame, tile.animated, images.size() ) ) {
                variant = fp3d_creature_attack::art( tileset_ptr, index,
                          fp3d_creature_attack::species_for( pack, id ), walk_frame );
            } else if( falling ) {
                variant = fp3d_materials::monster_fall_profile( id, tileset_ptr.get() );
                variant = fall_art( tileset_ptr, variant, index );
            } else if( is_ultica( pack ) || pack == "UNDEAD_PEOPLE_BASE" ) {
                if( uses_silhouette( pack, id ) ) {
                    const int species = ultica_species( id );
                    variant = species && !tile.animated ? ultica_art( tileset_ptr, species, index ) : 0;
                } else {
                    variant = movement_profile( id );
                    if( variant == 1 ) {
                        variant = 0;
                        if( images.size() == 35 ) {
                            for( const auto &entry : images ) {
                                ++variant;
                                if( &entry.obj == indices ) {
                                    break;
                                }
                            }
                        }
                    }
                }
            }
            const auto *body = variant >= first_gait ? &movement_body( variant ) : nullptr;
            if( growth || falling || ( attack && variant ) || ( variant && r.w == ( body ? body->width : 32 ) &&
                              r.h == ( body ? body->height : 32 ) ) ) {
                const sprite_atlas_uv sprite_uv( renderer.get(), tex, r );
                ImVec2 points[4], uv[4], source[4];
                int n = 0;
                const auto vertex = [&]( float a, float b, float px, float py ) {
                    source[n] = { a, b };
                    const float sample = left ? 1.f - a : a;
                    uv[n] = sprite_uv( sample, b );
                    if( !growth && attack && variant < 0 ) {
                        namespace pixels = fp3d_creature_attack;
                        points[n] = { start.x + pixels::pixel_offset( px, r.w, end.x - start.x ),
                                      start.y + pixels::pixel_offset( py, r.h, end.y - start.y ) };
                    } else {
                        points[n] = { start.x + px * ( end.x - start.x ), start.y + py * ( end.y - start.y ) };
                    }
                    if( ++n == 4 ) {
                        list.AddImageQuad( reinterpret_cast<ImTextureID>( tex ), points[0], points[1],
                                           points[2], points[3], uv[0], uv[1], uv[2], uv[3] );
                        // Match the two ImGui triangles even when the attack bends the body.
                        if( cursor && !hit ) {
                            const auto cross = []( ImVec2 a, ImVec2 b, ImVec2 c ) {
                                return ( b.x - a.x ) * ( c.y - a.y ) - ( b.y - a.y ) * ( c.x - a.x );
                            };
                            for( int j : { 1, 2 } ) {
                                const float area = cross( points[0], points[j], points[j + 1] );
                                if( std::abs( area ) < .00001f ) {
                                    continue;
                                }
                                const float u1 = cross( points[0], *cursor, points[j + 1] ) / area;
                                const float u2 = cross( points[0], points[j], *cursor ) / area;
                                const float u0 = 1.f - u1 - u2;
                                if( std::min( { u0, u1, u2 } ) < 0.f ) {
                                    continue;
                                }
                                const float sx = u0 * source[0].x + u1 * source[j].x + u2 * source[j + 1].x;
                                const float sy = u0 * source[0].y + u1 * source[j].y + u2 * source[j + 1].y;
                                const auto *art = tileset_ptr->get_tile( index );
                                hit = art && art->opaque( left ? 1.f - sx : sx, sy );
                                break;
                            }
                        }
                        n = 0;
                    }
                };
                if( growth ) {
                    growth->mesh( left, vertex );
                    return;
                }
                sprite_uv.movement( variant, walk_frame, left, vertex );
                // Accents are cosmetic. Never extend the peer's click target.
                fp3d_creature_attack::cast_fx( variant, walk_frame, left,
                [&]( const fp3d_creature_attack::accent &p ) {
                    const float w = end.x - start.x, h = end.y - start.y;
                    list.AddRectFilled( { start.x + p.l * w, start.y + p.t * h },
                                        { start.x + p.r * w, start.y + p.b * h },
                                        IM_COL32( ( p.rgb >> 16 ), ( ( p.rgb >> 8 ) & 255 ), ( p.rgb & 255 ), 255 ) );
                } );
                return;
            }
        }
        const bool shadow = !foreground && category == TILE_CATEGORY::NONE &&
                            tileset_ptr->character_ground_shadow( tile );
        if( !shadow && cursor && cursor->x >= start.x && cursor->x < end.x &&
            cursor->y >= start.y && cursor->y < end.y ) {
            const float sx = ( cursor->x - start.x ) / ( end.x - start.x );
            const float sy = ( cursor->y - start.y ) / ( end.y - start.y );
            // Shaded/night variants share the original sprite's alpha mask.
            const texture *art = tileset_ptr->get_tile( index );
            const float flipped = std::min( 1.f - sx, std::nextafter( 1.f, 0.f ) );
            hit = hit || ( art && art->opaque( left ? flipped : sx, sy ) );
        }
        const int begin = list.VtxBuffer.Size;
        if( category == TILE_CATEGORY::MONSTER || ( stride && !shadow ) ) {
            const sprite_atlas_uv sprite_uv( renderer.get(), tex, r );
            list.AddImage( reinterpret_cast<ImTextureID>( tex ), start, end,
                           sprite_uv( left ? 1.f : 0.f, 0.f ), sprite_uv( left ? 0.f : 1.f, 1.f ) );
        } else {
            const bool mirror = left && !shadow;
            list.AddImage( reinterpret_cast<ImTextureID>( tex ), start, end,
                           ImVec2( mirror ? u2 : u, v ), ImVec2( mirror ? u : u2, v2 ) );
        }
        if( stride && !shadow ) {
            const ImVec2 anchor( x + .5f * size, y + size );
            for( int i = begin; i < list.VtxBuffer.Size; ++i ) {
                auto &p = list.VtxBuffer[i].pos;
                const auto vertex = stride->project( p.x - anchor.x, anchor.y - p.y );
                p = { anchor.x + vertex.x, anchor.y - vertex.y };
            }
        }
        const int turns = rotation % 4;
        if( foreground && turns && indices->size() == 1 && !is_isometric() ) {
            for( int i = begin; i < list.VtxBuffer.Size; ++i ) {
                auto &p = list.VtxBuffer[i].pos;
                for( int n = 0; n < turns; ++n ) {
                    p = ImVec2( x + p.y - y, y + size - ( p.x - x ) );
                }
            }
        }
    };
    if( !growth || growth->draw_background ) {
        layer( tile.bg, false );
    }
    layer( tile.fg, true );
    return hit;
}
#endif

bool cata_tiles::draw_character_preview( const Character &ch, const SDL_Rect &bounds,
        const std::vector<std::pair<std::string, std::string>> &gear )
{
    if( !tileset_ptr || bounds.w <= 0 || bounds.h <= 0 ) {
        return false;
    }

    struct preview_sprite {
        const texture *image;
        float x;
        float y;
        float w;
        float h;
    };
    std::vector<preview_sprite> sprites;

    // Tile offsets are stored in unscaled tileset pixels. Keep every clothing,
    // hair and mutation layer aligned with the character's base sprite.
    const auto add_tile = [&]( const std::string & id ) {
        auto found = find_tile_with_season( id );
        if( !found ) {
            return false;
        }
        const size_t previous = sprites.size();
        const tile_type &tile = found->tile();
        const auto add_list = [&]( const weighted_int_list<std::vector<int>> &list ) {
            const std::vector<int> *indices = list.pick( 0 );
            if( !indices || indices->empty() ) {
                return;
            }
            const texture *image = tileset_ptr->get_tile( indices->front() );
            if( !image ) {
                return;
            }
            const auto [width, height] = image->dimension();
            if( width > 0 && height > 0 ) {
                sprites.push_back( { image, static_cast<float>( tile.offset.x ),
                                     static_cast<float>( tile.offset.y ),
                                     width * tile.pixelscale, height * tile.pixelscale } );
            }
        };
        add_list( tile.bg );
        add_list( tile.fg );
        return sprites.size() != previous;
    };

#if defined(ENABLE_FP3D)
    if( peer_preview_layers ) {
        for( const auto &layer : *peer_preview_layers ) {
            add_tile( layer );
        }
        if( sprites.empty() ) {
            return false;
        }
    } else
#endif
    {
        const std::vector<trait_id> appearance_overrides = ch.get_functioning_mutations(
                    true, false, []( const mutation_branch & mut ) {
            return mut.override_look.has_value();
        } );
        if( appearance_overrides.empty() ) {
            const std::string base_id = ch.male ? "player_male" : "player_female";
            if( !add_tile( base_id ) ) {
                add_tile( ch.male ? "npc_male" : "npc_female" );
            }
        } else {
            add_tile( appearance_overrides.front().obj().override_look->id );
        }

        if( sprites.empty() ) {
            return false;
        }

        const auto overlays = appearance_overrides.empty() ?
                              ch.get_overlay_ids() : ch.get_overlay_ids_when_override_look();
        for( const auto &overlay : overlays ) {
            std::string draw_id;
            if( find_overlay_looks_like( ch.male, overlay.first, overlay.second, draw_id ) ) {
                add_tile( draw_id );
            }
        }

        // Preview clothing planned for creation; it is cached by the summary UI
        // rather than rerolling the profession item groups on every paint.
        if( appearance_overrides.empty() ) {
            for( const auto &layer : gear ) {
                std::string draw_id;
                if( find_overlay_looks_like( ch.male, layer.first, layer.second, draw_id ) ) {
                    add_tile( draw_id );
                }
            }
        }
    }
    float min_x = sprites.front().x;
    float min_y = sprites.front().y;
    float max_x = sprites.front().x + sprites.front().w;
    float max_y = sprites.front().y + sprites.front().h;
    for( const preview_sprite &sprite : sprites ) {
        min_x = std::min( min_x, sprite.x );
        min_y = std::min( min_y, sprite.y );
        max_x = std::max( max_x, sprite.x + sprite.w );
        max_y = std::max( max_y, sprite.y + sprite.h );
    }

    const float image_w = std::max( 1.0f, max_x - min_x );
    const float image_h = std::max( 1.0f, max_y - min_y );
    const float scale = std::min( { 12.0f, bounds.w * 0.8f / image_w,
                                   bounds.h * 0.85f / image_h } );
    const float origin_x = bounds.x + ( bounds.w - image_w * scale ) / 2;
    const float origin_y = bounds.y + ( bounds.h - image_h * scale ) / 2;

    SDL_Rect previous_clip{};
    const bool had_clip = SDL_RenderClipEnabled( renderer.get() );
    if( had_clip ) {
        SDL_GetRenderClipRect( renderer.get(), &previous_clip );
    }
    SDL_SetRenderClipRect( renderer.get(), &bounds );
    for( const preview_sprite &sprite : sprites ) {
        const SDL_Rect dest = {
            static_cast<int>( std::lround( origin_x + ( sprite.x - min_x ) * scale ) ),
            static_cast<int>( std::lround( origin_y + ( sprite.y - min_y ) * scale ) ),
            std::max( 1, static_cast<int>( std::lround( sprite.w * scale ) ) ),
            std::max( 1, static_cast<int>( std::lround( sprite.h * scale ) ) )
        };
        sprite.image->render_copy_ex( renderer, &dest, 0, nullptr, SDL_FLIP_NONE );
    }
    SDL_SetRenderClipRect( renderer.get(), had_clip ? &previous_clip : nullptr );
    return true;
}

void cata_tiles::draw_entity_with_overlays( const Character &ch, const tripoint_bub_ms &p,
        lit_level ll, int &height_3d, const FacingDirection facing_override )
{
    std::vector<trait_id> override_look_muts = ch.get_functioning_mutations( true,
    false, []( const mutation_branch & mut ) {
        return mut.override_look.has_value();
    } );

    // TODO: make monster show proper effects instead of inheriting the one of a character
    const FacingDirection facing = facing_override == FacingDirection::NONE ? ch.facing :
                                   facing_override;

    // first draw the character itself(i guess this means a tileset that
    // takes this seriously needs a naked sprite)
    int prev_height_3d = height_3d;
    if( override_look_muts.empty() ) {
        std::string ent_name;

        if( ch.is_npc() ) {
            ent_name = ch.male ? "npc_male" : "npc_female";
        } else {
            ent_name = ch.male ? "player_male" : "player_female";
        }
        // depending on the toggle flip sprite left or right
        if( facing == FacingDirection::RIGHT ) {
            draw_from_id_string( ent_name, TILE_CATEGORY::NONE, "", p, corner, 0, ll, false,
                                 height_3d );
        } else if( facing == FacingDirection::LEFT ) {
            draw_from_id_string( ent_name, TILE_CATEGORY::NONE, "", p, corner, -1, ll, false,
                                 height_3d );
        }
    } else {
        mutation_branch::OverrideLook override_look = override_look_muts.at(
                    0 ).obj().override_look.value();
        TILE_CATEGORY category;
        if( to_TILE_CATEGORY.find( override_look.tile_category ) != to_TILE_CATEGORY.end() ) {
            category = to_TILE_CATEGORY.at( override_look.tile_category );
        } else {
            debugmsg( "invalid tile category %s", override_look.tile_category );
            category = TILE_CATEGORY::NONE;
        }
        if( facing == FacingDirection::RIGHT ) {
            draw_from_id_string( override_look.id, category, "", p, corner, 0, ll, false,
                                 height_3d );
        } else if( facing == FacingDirection::LEFT ) {
            draw_from_id_string( override_look.id, category, "", p, corner, -1, ll, false,
                                 height_3d );
        }
    }

    // next up, draw all the overlays
    std::vector<std::pair<std::string, std::string>> overlays = override_look_muts.empty() ?
            ch.get_overlay_ids() : ch.get_overlay_ids_when_override_look();
    for( const std::pair<std::string, std::string> &overlay : overlays ) {
        std::string draw_id = overlay.first;
        if( find_overlay_looks_like( ch.male, overlay.first, overlay.second, draw_id ) ) {
            int overlay_height_3d = prev_height_3d;
            if( facing == FacingDirection::RIGHT ) {
                draw_from_id_string( draw_id, TILE_CATEGORY::NONE, "", p, corner, /*rota:*/ 0, ll,
                                     false, overlay_height_3d );
            } else if( facing == FacingDirection::LEFT ) {
                draw_from_id_string( draw_id, TILE_CATEGORY::NONE, "", p, corner, /*rota:*/ -1, ll,
                                     false, overlay_height_3d );
            }
            // the tallest height-having overlay is the one that counts
            height_3d = std::max( height_3d, overlay_height_3d );
        }
    }
#if defined(ENABLE_FP3D)
    if( ch.is_avatar() && !fp3d_compositor::view_3d() && get_creature_tracker().continuous_projection() &&
        fp3d_player_hit::active( ch.realtime_entity_id() ) ) {
        draw_from_id_string( "animation_hit", p, 0, 0, lit_level::LIT, false );
    }
#endif
}

void cata_tiles::draw_entity_with_overlays( const monster &mon, const tripoint_bub_ms &p,
        lit_level ll, int &height_3d )
{
    // TODO: move drawing the monster from draw_critter_at() here

    std::vector<std::pair<std::string, std::string>> overlays = mon.get_overlay_ids();
    for( const std::pair<std::string, std::string> &overlay : overlays ) {
        std::string draw_id = overlay.first;
        if( find_overlay_looks_like( true, overlay.first, overlay.second, draw_id ) ) {
            int overlay_height_3d = height_3d;
            if( mon.facing == FacingDirection::RIGHT ) {
                draw_from_id_string( draw_id, TILE_CATEGORY::NONE, "", p, corner, /*rota:*/ 0, ll,
                                     false, overlay_height_3d );
            } else if( mon.facing == FacingDirection::LEFT ) {
                draw_from_id_string( draw_id, TILE_CATEGORY::NONE, "", p, corner, /*rota:*/ -1, ll,
                                     false, overlay_height_3d );
            }

            height_3d = std::max( height_3d, overlay_height_3d );
        }
    }
}

bool cata_tiles::draw_item_highlight( const tripoint_bub_ms &pos, int &height_3d )
{
    return draw_from_id_string( ITEM_HIGHLIGHT, TILE_CATEGORY::NONE, empty_string, pos, 0, 0,
                                lit_level::LIT, false, height_3d );
}

std::shared_ptr<const tileset> tileset_cache::load_tileset( const std::string &tileset_id,
        const SDL_Renderer_Ptr &renderer, const bool precheck, const bool force, const bool pump_events,
        const bool terrain )
{
    if( !force ) {
        const auto it = tilesets_.find( tileset_id );
        if( it != tilesets_.end() ) {
            if( std::shared_ptr<tileset> cached = it->second.lock() ) {
                if( precheck || !cached->get_tileset_id().empty() ) {
                    return cached;
                }
            }
        }
    }

    // A far or overmap context can share the same pack ID. Keep the previous
    // tileset immutable while the main context and 3D atlas change versions.
    auto replacement = std::make_shared<tileset>();
    loader loader( *replacement, renderer );
    loader.load( tileset_id, precheck, pump_events, terrain );
    tilesets_.insert_or_assign( tileset_id, replacement );
    return replacement;
}

void tileset_cache::loader::ensure_default_item_highlight()
{
    if( ts.find_tile_type( ITEM_HIGHLIGHT ) ) {
        return;
    }
    const Uint8 highlight_alpha = 127;

    int index = ts.tile_values.size();

    const SDL_Surface_Ptr surface = create_surface_32( ts.tile_width, ts.tile_height );
    cata_assert( surface );
    throwErrorIf( !SDL_FillSurfaceRect( surface.get(), nullptr, SDL_MapSurfaceRGBA( surface.get(), 0, 0, 127,
                                highlight_alpha ) ), "SDL_FillSurfaceRect failed" );
    ts.tile_values.emplace_back( CreateTextureFromSurface( renderer, surface ),
                                 SDL_Rect{ 0, 0, ts.tile_width, ts.tile_height } );
    ts.tile_ids[ITEM_HIGHLIGHT].fg.add( std::vector<int>( {index} ), 1 );
}

/* Animation Functions */
/* -- Inits */
void cata_tiles::init_explosion( const tripoint_bub_ms &p, int radius )
{
    do_draw_explosion = true;
    exp_pos = p;
    exp_rad = radius;
}
void cata_tiles::init_custom_explosion_layer( const std::map<tripoint_bub_ms, explosion_tile>
        &layer )
{
    do_draw_custom_explosion = true;
    custom_explosion_layer = layer;
}
void cata_tiles::init_draw_bullet( const tripoint_bub_ms &p, std::string name )
{
    do_draw_bullet = true;
    bul_pos = p;
    bul_id = std::move( name );
}
void cata_tiles::init_draw_hit( const tripoint_bub_ms &p, std::string name, unsigned seed )
{
    do_draw_hit = true;
    hit_pos = p;
    hit_entity_id = std::move( name );
    hit_sprite_seed = seed;
}
void cata_tiles::init_draw_line( const tripoint_bub_ms &p, std::vector<tripoint_bub_ms> trajectory,
                                 std::string name, bool target_line )
{
    do_draw_line = true;
    is_target_line = target_line;
    line_pos = p;
    line_endpoint_id = std::move( name );
    line_trajectory = std::move( trajectory );
}
void cata_tiles::init_draw_cursor( const tripoint_bub_ms &p )
{
    do_draw_cursor = true;
    cursors.emplace_back( p );
}
void cata_tiles::init_draw_highlight( const tripoint_bub_ms &p )
{
    do_draw_highlight = true;
    highlights.emplace_back( p );
}
void cata_tiles::init_draw_weather( weather_printable weather, std::string name )
{
    do_draw_weather = true;
    weather_name = std::move( name );
    anim_weather = std::move( weather );
}
void cata_tiles::init_draw_sct()
{
    do_draw_sct = true;
}
void cata_tiles::init_draw_zones( const tripoint_bub_ms &_start, const tripoint_bub_ms &_end,
                                  const tripoint_rel_ms &_offset )
{
    do_draw_zones = true;
    zone_start = _start;
    zone_end = _end;
    zone_offset = _offset;
}
void cata_tiles::init_draw_async_anim( const tripoint_bub_ms &p, const std::string &tile_id )
{
    do_draw_async_anim = true;
    async_anim_layer[ p ] = tile_id;
}
void cata_tiles::init_draw_radiation_override( const tripoint_bub_ms &p, const int rad )
{
    radiation_override.emplace( p, rad );
}
void cata_tiles::init_draw_terrain_override( const tripoint_bub_ms &p, const ter_id &id )
{
    terrain_override.emplace( p, id );
}
void cata_tiles::init_draw_furniture_override( const tripoint_bub_ms &p, const furn_id &id )
{
    furniture_override.emplace( p, id );
}
void cata_tiles::init_draw_graffiti_override( const tripoint_bub_ms &p, const bool has )
{
    graffiti_override.emplace( p, has );
}
void cata_tiles::init_draw_trap_override( const tripoint_bub_ms &p, const trap_id &id )
{
    trap_override.emplace( p, id );
}
void cata_tiles::init_draw_field_override( const tripoint_bub_ms &p, const field_type_id &id )
{
    field_override.emplace( p, id );
}
void cata_tiles::init_draw_item_override( const tripoint_bub_ms &p, const itype_id &id,
        const mtype_id &mid, const bool hilite )
{
    item_override.emplace( p, std::make_tuple( id, mid, hilite ) );
}
void cata_tiles::init_draw_vpart_override( const tripoint_bub_ms &p, const vpart_id &id,
        const int part_mod, const units::angle &veh_dir, const bool hilite, const point_rel_ms &mount )
{
    vpart_override.emplace( p, std::make_tuple( id, part_mod, veh_dir, hilite, mount ) );
}
void cata_tiles::init_draw_below_override( const tripoint_bub_ms &p, const bool draw )
{
    draw_below_override.emplace( p, draw );
}
void cata_tiles::init_draw_monster_override( const tripoint_bub_ms &p, const mtype_id &id,
        const int count,
        const bool more, const Creature::Attitude att )
{
    monster_override.emplace( p, std::make_tuple( id, count, more, att ) );
}

/* -- Void Animators */
void cata_tiles::void_explosion()
{
    do_draw_explosion = false;
    exp_pos = {-1, -1, -1};
    exp_rad = -1;
}
void cata_tiles::void_custom_explosion()
{
    do_draw_custom_explosion = false;
    custom_explosion_layer.clear();
}
void cata_tiles::void_bullet()
{
    do_draw_bullet = false;
    bul_pos = { -1, -1, -1 };
    bul_id.clear();
}
void cata_tiles::void_hit()
{
    do_draw_hit = false;
    hit_pos = { -1, -1, -1 };
    hit_entity_id.clear();
}
void cata_tiles::void_line()
{
    do_draw_line = false;
    is_target_line = false;
    line_pos = { -1, -1, -1 };
    line_endpoint_id.clear();
    line_trajectory.clear();
}
void cata_tiles::void_cursor()
{
    do_draw_cursor = false;
    cursors.clear();
}
void cata_tiles::void_highlight()
{
    do_draw_highlight = false;
    highlights.clear();
}
void cata_tiles::void_weather()
{
    do_draw_weather = false;
    weather_name.clear();
    anim_weather.vdrops.clear();
}
void cata_tiles::void_sct()
{
    do_draw_sct = false;
}
void cata_tiles::void_zones()
{
    do_draw_zones = false;
}
void cata_tiles::void_async_anim()
{
    do_draw_async_anim = false;
    async_anim_layer.clear();
}
void cata_tiles::void_radiation_override()
{
    radiation_override.clear();
}
void cata_tiles::void_terrain_override()
{
    terrain_override.clear();
}
void cata_tiles::void_furniture_override()
{
    furniture_override.clear();
}
void cata_tiles::void_graffiti_override()
{
    graffiti_override.clear();
}
void cata_tiles::void_trap_override()
{
    trap_override.clear();
}
void cata_tiles::void_field_override()
{
    field_override.clear();
}
void cata_tiles::void_item_override()
{
    item_override.clear();
}
void cata_tiles::void_vpart_override()
{
    vpart_override.clear();
}
void cata_tiles::void_draw_below_override()
{
    draw_below_override.clear();
}
void cata_tiles::void_monster_override()
{
    monster_override.clear();
}

bool cata_tiles::has_draw_override( const tripoint_bub_ms &p ) const
{
    return radiation_override.find( p ) != radiation_override.end() ||
           terrain_override.find( p ) != terrain_override.end() ||
           furniture_override.find( p ) != furniture_override.end() ||
           graffiti_override.find( p ) != graffiti_override.end() ||
           trap_override.find( p ) != trap_override.end() ||
           field_override.find( p ) != field_override.end() ||
           item_override.find( p ) != item_override.end() ||
           vpart_override.find( p ) != vpart_override.end() ||
           draw_below_override.find( p ) != draw_below_override.end() ||
           monster_override.find( p ) != monster_override.end();
}

/* -- Animation Renders */
void cata_tiles::draw_explosion_frame()
{
    std::string exp_name = "explosion";
    int subtile = 0;
    int rotation = 0;

    for( int i = 1; i < exp_rad; ++i ) {
        subtile = corner;
        rotation = 0;

        draw_from_id_string( exp_name, exp_pos + point( -i, -i ),
                             subtile, rotation++, lit_level::LIT, nv_goggles_activated );
        draw_from_id_string( exp_name, exp_pos + point( -i, i ),
                             subtile, rotation++, lit_level::LIT, nv_goggles_activated );
        draw_from_id_string( exp_name, exp_pos + point( i, i ),
                             subtile, rotation++, lit_level::LIT, nv_goggles_activated );
        draw_from_id_string( exp_name, exp_pos + point( i, -i ),
                             subtile, rotation, lit_level::LIT, nv_goggles_activated );

        subtile = edge;
        for( int j = 1 - i; j < 0 + i; j++ ) {
            rotation = 0;
            draw_from_id_string( exp_name, exp_pos + point( j, -i ),
                                 subtile, rotation, lit_level::LIT, nv_goggles_activated );
            draw_from_id_string( exp_name, exp_pos + point( j, i ),
                                 subtile, rotation, lit_level::LIT, nv_goggles_activated );

            rotation = 1;
            draw_from_id_string( exp_name, exp_pos + point( -i, j ),
                                 subtile, rotation, lit_level::LIT, nv_goggles_activated );
            draw_from_id_string( exp_name, exp_pos + point( i, j ),
                                 subtile, rotation, lit_level::LIT, nv_goggles_activated );
        }
    }
}

void cata_tiles::draw_custom_explosion_frame()
{
    // TODO: Make the drawing code handle all the missing tiles: <^>v and *
    // TODO: Add more explosion tiles, like "strong explosion", so that it displays more info
    static const std::string exp_strong = "explosion";
    static const std::string exp_medium = "explosion_medium";
    static const std::string exp_weak = "explosion_weak";
    int subtile = 0;
    int rotation = 0;

    for( const auto &pr : custom_explosion_layer ) {
        const explosion_neighbors ngh = pr.second.neighborhood;
        const nc_color col = pr.second.color;

        switch( ngh ) {
            case N_NORTH:
            case N_SOUTH:
                subtile = edge;
                rotation = 1;
                break;
            case N_WEST:
            case N_EAST:
                subtile = edge;
                rotation = 0;
                break;
            case N_NORTH | N_SOUTH:
            case N_NORTH | N_SOUTH | N_WEST:
            case N_NORTH | N_SOUTH | N_EAST:
                subtile = edge;
                rotation = 1;
                break;
            case N_WEST | N_EAST:
            case N_WEST | N_EAST | N_NORTH:
            case N_WEST | N_EAST | N_SOUTH:
                subtile = edge;
                rotation = 0;
                break;
            case N_SOUTH | N_EAST:
                subtile = corner;
                rotation = 0;
                break;
            case N_NORTH | N_EAST:
                subtile = corner;
                rotation = 1;
                break;
            case N_NORTH | N_WEST:
                subtile = corner;
                rotation = 2;
                break;
            case N_SOUTH | N_WEST:
                subtile = corner;
                rotation = 3;
                break;
            case N_NO_NEIGHBORS:
            case N_WEST | N_EAST | N_NORTH | N_SOUTH:
                // Needs some special tile
                subtile = edge;
                break;
        }

        const tripoint_bub_ms &p = pr.first;
        std::string explosion_tile_id;
        // Use target sprite if exist, otherwise col will determine fallback sprite
        if( pr.second.tile_name &&
            find_tile_looks_like( *pr.second.tile_name, TILE_CATEGORY::NONE, "" ) ) {
            explosion_tile_id = *pr.second.tile_name;
        } else if( col == c_red ) {
            explosion_tile_id = exp_strong;
        } else if( col == c_yellow ) {
            explosion_tile_id = exp_medium;
        } else if( col == c_black ) {
            // c_black results in no fallback sprite
            return;
        } else {
            explosion_tile_id = exp_weak;
        }

        draw_from_id_string( explosion_tile_id, p, subtile, rotation, lit_level::LIT,
                             nv_goggles_activated );
    }
}
void cata_tiles::draw_bullet_frame()
{
    draw_from_id_string( bul_id, TILE_CATEGORY::BULLET, empty_string, bul_pos, 0, 0,
                         lit_level::LIT, false );
}
void cata_tiles::draw_hit_frame()
{
    std::string hit_overlay = "animation_hit";

    draw_from_id_string( hit_entity_id, TILE_CATEGORY::HIT_ENTITY, empty_string, hit_pos, 0, 0,
                         lit_level::LIT, false );
    draw_from_id_string( hit_overlay, hit_pos, 0, 0, lit_level::LIT, false );
}
void cata_tiles::draw_line()
{
    map &here = get_map();

    if( line_trajectory.empty() ) {
        return;
    }
    static std::string line_overlay = "animation_line";
    if( !is_target_line || get_player_view().sees( here, line_pos ) ) {
        for( auto it = line_trajectory.begin(); it != line_trajectory.end() - 1; ++it ) {
            draw_from_id_string( line_overlay, *it, 0, 0, lit_level::LIT, false );
        }
    }

    draw_from_id_string( line_endpoint_id, line_trajectory.back(), 0, 0, lit_level::LIT, false );
}
void cata_tiles::draw_cursor()
{
    for( const tripoint_bub_ms &p : cursors ) {
        draw_from_id_string( "cursor", p, 0, 0, lit_level::LIT, false );
    }
}
void cata_tiles::draw_highlight()
{
    for( const tripoint_bub_ms &p : highlights ) {
        draw_from_id_string( "highlight", p, 0, 0, lit_level::LIT, false );
    }
}
void cata_tiles::draw_weather_frame()
{

    for( auto &vdrop : anim_weather.vdrops ) {
        // TODO: Z-level awareness if weather ever happens on anything but z-level 0.
        point p( vdrop.first, vdrop.second );
        if( !is_isometric() ) {
            // currently in ASCII screen coordinates
            const std::optional temp = tile_to_player( p );
            if( !temp.has_value() ) {
                continue;
            }
            p = temp.value();
        }
        const tripoint_bub_ms pos( point_bub_ms( p ), 0 );
        draw_from_id_string( weather_name, TILE_CATEGORY::WEATHER, empty_string, pos, 0, 0,
                             lit_level::LIT, nv_goggles_activated );
    }
}

void cata_tiles::draw_sct_frame( std::multimap<point, formatted_text> &overlay_strings )
{
    const bool use_font = get_option<bool>( "ANIMATION_SCT_USE_FONT" );
    tripoint_bub_ms player_pos = get_player_character().pos_bub();

    for( const scrollingcombattext::cSCT &sct : SCT.vSCT ) {
        const point iD( sct.getPosX(), sct.getPosY() );
        const int full_text_length = utf8_width( sct.getText() );

#if defined(ENABLE_FP3D)
        if( collecting_3d_overlays ) {
            const bool perspective = !fp3d_compositor::overhead();
            const auto primary = sct.getMsgType( "first" );
            const bool player_hit = perspective &&
                                    sct.getInitPosX() == player_pos.x() && sct.getInitPosY() == player_pos.y() &&
                                    ( primary == m_bad || sct.getMsgType( "second" ) == m_bad );
            const point anchor = perspective ? point( sct.getInitPosX(), sct.getInitPosY() ) : iD;
            const tripoint_bub_ms pos( point_bub_ms( anchor ), player_pos.z() );
            const int rise = perspective ? 3 * sct.getStep() +
                             4 * std::min( 6, sct.getStepOffset() ) +
                             ( sct.getType() == "hp" ? 20 : 0 ) : 0;
            fp3d_compositor::add_map_overlay( { get_map().get_abs( pos ), {}, 0, sct.getText(),
                msgtype_to_tilecolor( player_hit ? m_bad : primary,
                                     sct.getStep() >= scrollingcombattext::iMaxSteps / 2 ),
                rise, player_hit } );
            continue;
        }
#endif

        point iOffset;

        for( int j = 0; j < 2; ++j ) {
            std::string sText = sct.getText( ( j == 0 ) ? "first" : "second" );
            int FG = msgtype_to_tilecolor( sct.getMsgType( ( j == 0 ) ? "first" : "second" ),
                                           sct.getStep() >= scrollingcombattext::iMaxSteps / 2 );

            if( use_font ) {
                const direction direction = sct.getDirection();
                // Compensate for string length offset added at SCT creation
                // (it will be readded using font size and proper encoding later).
                const int direction_offset = ( -displace_XY( direction ).x + 1 ) *
                                             full_text_length / 2;

                overlay_strings.emplace(
                    player_to_screen( iD + point_bub_ms( direction_offset, 0 ) ),
                    formatted_text( sText, FG, direction ) );
            } else {
                for( char &it : sText ) {
                    const std::string generic_id = get_ascii_tile_id( it, FG, -1 );

                    if( tileset_ptr->find_tile_type( generic_id ) ) {
                        draw_from_id_string( generic_id, TILE_CATEGORY::NONE, empty_string,
                                             iD + tripoint_bub_ms( point_bub_ms( iOffset ), player_pos.z() ),
                                             0, 0, lit_level::LIT, false );
                    }

                    if( is_isometric() ) {
                        iOffset.y++;
                    }
                    iOffset.x++;
                }
            }
        }
    }
}

void cata_tiles::draw_zones_frame()
{
    tripoint_bub_ms player_pos = get_player_character().pos_bub();
    for( int iY = zone_start.y(); iY <= zone_end.y(); ++ iY ) {
        for( int iX = zone_start.x(); iX <= zone_end.x(); ++iX ) {
            draw_from_id_string( "highlight", TILE_CATEGORY::NONE, empty_string,
                                 tripoint_bub_ms( iX, iY, player_pos.z() ) + zone_offset.xy(),
                                 0, 0, lit_level::LIT, false );
        }
    }

}

void cata_tiles::draw_async_anim()
{
    // game::draw_async_anim can be called multiple times, storing each animation to be played in async_anim_layer
    // Iterate through every tripoint-tileid pair in async_anim_layer
    for( const auto &anim : async_anim_layer ) {
        const tripoint_bub_ms p = anim.first;
        const std::string tile_id = anim.second;
        // Only draw if sprite found
        if( find_tile_looks_like( tile_id, TILE_CATEGORY::NONE, "" ) ) {
            draw_from_id_string( tile_id, p, 0, 0, lit_level::LIT, nv_goggles_activated );
        }
    }
}

static const std::string &footstep_tile_id( const tileset &tiles, int floor_delta )
{
    static const std::string id_footstep = "footstep";
    static const std::string id_footstep_above = "footstep_above";
    static const std::string id_footstep_below = "footstep_below";
    if( floor_delta > 0 && tiles.find_tile_type( id_footstep_above ) ) {
        return id_footstep_above;
    }
    if( floor_delta < 0 && tiles.find_tile_type( id_footstep_below ) ) {
        return id_footstep_below;
    }
    return id_footstep;
}

void cata_tiles::draw_sound_marker( const point &anchor, int floor_delta, float opacity )
{
    if( !tileset_ptr || opacity <= 0.f ) {
        return;
    }
    const tile_type *tile = tileset_ptr->find_tile_type( footstep_tile_id( *tileset_ptr, floor_delta ) );
    if( !tile ) {
        return;
    }
    const float sx = static_cast<float>( tile_width ) / tileset_ptr->get_tile_width();
    const float sy = static_cast<float>( tile_height ) / tileset_ptr->get_tile_height();
    const float x = anchor.x - tile_width / 2.f + tile->offset.x * sx;
    const float y = anchor.y - tile_height / 2.f + tile->offset.y * sy;
    const auto draw_layer = [&]( const weighted_int_list<std::vector<int>> &layer ) {
        const auto *indices = layer.pick( 0 );
        if( !indices || indices->empty() ) {
            return;
        }
        const texture *image = tileset_ptr->get_tile( indices->front() );
        if( !image ) {
            return;
        }
        const auto [width, height] = image->dimension();
        const float right = x + width * sx * tile->pixelscale;
        const float bottom = y + height * sy * tile->pixelscale;
        image->render_quad( renderer, {{ { x, y }, { right, y }, { right, bottom }, { x, bottom } }},
                            opacity );
    };
    draw_layer( tile->bg );
    draw_layer( tile->fg );
}

void cata_tiles::draw_footsteps_frame( const tripoint_bub_ms &center )
{
    for( const tripoint_bub_ms &pos : sounds::get_footstep_markers() ) {
        draw_from_id_string( footstep_tile_id( *tileset_ptr, pos.z() - center.z() ), pos, 0, 0,
                             lit_level::LIT, false );
    }
}
/* END OF ANIMATION FUNCTIONS */

void cata_tiles::tile_loading_report_dups()
{

    std::vector<std::string> dups_list;
    const std::unordered_set<std::string> &dups_set = tileset_ptr->get_duplicate_ids();
    std::copy( dups_set.begin(), dups_set.end(), std::back_inserter( dups_list ) );
    // NOLINTNEXTLINE(cata-use-localized-sorting)
    std::sort( dups_list.begin(), dups_list.end() );

    std::string res;
    for( const std::string &s : dups_list ) {
        res += s;
        res += " ";
    }
    DebugLog( D_INFO, DC_ALL ) << "Have duplicates: " << res;
}

void cata_tiles::init_light()
{
    g->reset_light_level();
}

void cata_tiles::get_terrain_orientation( const tripoint_bub_ms &p, int &rota, int &subtile,
        const std::map<tripoint_bub_ms, ter_id> &ter_override, const std::array<bool, 5> &invisible,
        const std::bitset<NUM_TERCONN> &rotate_group )
{
    map &here = get_map();
    const bool overridden = ter_override.find( p ) != ter_override.end();
    const auto ter = [&]( const tripoint_bub_ms & q, const bool invis ) -> ter_str_id {
        const auto override_it = ter_override.find( q );
        return override_it != ter_override.end() ? override_it->second.id() :
        ( !overridden || !invis ) ? here.ter( q ).id() : ter_str_id::NULL_ID();
    };

    // get terrain at x,y
    const ter_id &tid = ter( p, invisible[0] );
    if( tid == ter_str_id::NULL_ID() ) {
        subtile = 0;
        rota = 0;
        return;
    }

    // get terrain neighborhood
    const std::array<ter_id, 4> neighborhood = {
        ter( p + point::south, invisible[1] ),
        ter( p + point::east, invisible[2] ),
        ter( p + point::west, invisible[3] ),
        ter( p + point::north, invisible[4] )
    };

    char val = 0;

    // populate connection information
    for( int i = 0; i < 4; ++i ) {
        if( neighborhood[i] == tid ) {
            val += 1 << i;
        }
    }

    uint8_t rotation_targets = here.get_known_rotates_to( p, rotate_group, {} );
    get_rotation_and_subtile( val, rotation_targets, rota, subtile );
}

void cata_tiles::get_rotation_and_subtile( const char val, const char rot_to, int &rotation,
        int &subtile )
{
    const bool no_rotation = rot_to == CHAR_MAX;
    switch( val ) {
        // no connections
        case 0:
            subtile = unconnected;
            if( no_rotation ) {
                rotation = 0;
                break;
            }
            rotation = get_rotation_unconnected( rot_to );
            break;
        // all connections
        case 15:
            subtile = center;
            rotation = 0;
            break;
        // end pieces
        // rotations:
        //
        // --> edge index
        // Nw, Ws, Sw, Es,
        // Ne, Wn, Se, En,  |
        // N+, W+, S+, E+,  V  get_rotation_... return index
        // N-, W-, S-, E-
        //
        // (Nw = north end piece, rotated to west)
        case 8:
            // vertical end piece S
            subtile = end_piece;
            if( no_rotation ) {
                rotation = 2;
                break;
            }
            rotation = 2 + 4 * get_rotation_edge_ns( rot_to );
            break;
        case 4:
            // horizontal end piece E
            subtile = end_piece;
            if( no_rotation ) {
                rotation = 3;
                break;
            }
            rotation = 3 + 4 * get_rotation_edge_ew( rot_to );
            break;
        case 2:
            // horizontal end piece W
            subtile = end_piece;
            if( no_rotation ) {
                rotation = 1;
                break;
            }
            rotation = 1 + 4 * get_rotation_edge_ew( rot_to );
            break;
        case 1:
            // vertical end piece N
            subtile = end_piece;
            if( no_rotation ) {
                rotation = 0;
                break;
            }
            rotation = 4 * get_rotation_edge_ns( rot_to );
            break;
        // edges
        // rotations:
        //
        // --> edge index
        // NSw, EWs,
        // NSe, EWn,  |
        // NS+, EW+,  V  get_rotation_... return index
        // NS-, EW-,
        //
        // (NSw = north-south edge, rotated to west)
        case 9:
            // vertical edge
            subtile = edge;
            if( no_rotation ) {
                rotation = 0;
                break;
            }
            rotation = 2 * get_rotation_edge_ns( rot_to );
            break;
        case 6:
            // horizontal edge
            subtile = edge;
            if( no_rotation ) {
                rotation = 1;
                break;
            }
            rotation = 1 + 2 * get_rotation_edge_ew( rot_to );
            break;
        // corners
        case 12:
            subtile = corner;
            rotation = 2;
            break;
        case 10:
            subtile = corner;
            rotation = 1;
            break;
        case 3:
            subtile = corner;
            rotation = 0;
            break;
        case 5:
            subtile = corner;
            rotation = 3;
            break;
        // all t_connections
        case 14:
            subtile = t_connection;
            rotation = 2;
            break;
        case 11:
            subtile = t_connection;
            rotation = 1;
            break;
        case 7:
            subtile = t_connection;
            rotation = 0;
            break;
        case 13:
            subtile = t_connection;
            rotation = 3;
            break;
    }
}

int cata_tiles::get_rotation_edge_ns( const char rot_to )
{
    if( ( rot_to & static_cast<int>( NEIGHBOUR::EAST ) ) == static_cast<int>( NEIGHBOUR::EAST ) ) {
        if( ( rot_to & static_cast<int>( NEIGHBOUR::WEST ) ) == static_cast<int>( NEIGHBOUR::WEST ) ) {
            // EW
            return 2;
        } else {
            // Ew
            return 1;
        }
    } else { // east -
        if( ( rot_to & static_cast<int>( NEIGHBOUR::WEST ) ) == static_cast<int>( NEIGHBOUR::WEST ) ) {
            // eW
            return 0;
        } else {
            // ew
            return 3;
        }
    }
}

int cata_tiles::get_rotation_edge_ew( const char rot_to )
{
    if( ( rot_to & static_cast<int>( NEIGHBOUR::NORTH ) ) == static_cast<int>( NEIGHBOUR::NORTH ) ) {
        if( ( rot_to & static_cast<int>( NEIGHBOUR::SOUTH ) ) == static_cast<int>( NEIGHBOUR::SOUTH ) ) {
            // NS
            return 2;
        } else {
            // Ns
            return 1;
        }
    } else { // north -
        if( ( rot_to & static_cast<int>( NEIGHBOUR::SOUTH ) ) == static_cast<int>( NEIGHBOUR::SOUTH ) ) {
            // nS
            return 0;
        } else {
            // ns
            return 3;
        }
    }
}

int cata_tiles::get_rotation_unconnected( const char rot_to )
{
    int rotation = 0;
    switch( rot_to ) {
        // Catch no and all first for performance; these are the last sprites!
        case 0: // NONE
            rotation = 15;
            break;
        case 15: // ALL
            rotation = 12;
            break;

        // Cases for single tile to rotate to -> easy
        case static_cast<int>( NEIGHBOUR::NORTH ):
            rotation = 2;
            break;
        case static_cast<int>( NEIGHBOUR::EAST ):
            rotation = 3;
            break;
        case static_cast<int>( NEIGHBOUR::SOUTH ):
            rotation = 0;
            break;
        case static_cast<int>( NEIGHBOUR::WEST ):
            rotation = 1;
            break;
        // Two tiles, resulting in diagonal
        case 10: // NE
            rotation = 6;
            break;
        case 3: // SE
            rotation = 7;
            break;
        case 5: // SW
            rotation = 4;
            break;
        case 12: // NW
            rotation = 5;
            break;
        // Cases for three tiles to rotate to -> easy
        // Arranged to fallback / modulo to fitting index 0-4
        case 14: // 3 but south --> modulo = north
            rotation = 10;
            break;
        case 11: // 3 but west --> modulo = east
            rotation = 11;
            break;
        case 7: // 3 but north --> modulo = south
            rotation = 8;
            break;
        case 13: // 3 but east --> modulo = west
            rotation = 9;
            break;
        // Two opposing tiles, (No tiles, all tiles; see first cases)
        case 9: // N-S
            rotation = 14;
            break;
        case 6: // E-W
            rotation = 13;
            break;
    }

    return rotation;
}

void cata_tiles::get_connect_values( const tripoint_bub_ms &p, int &subtile, int &rotation,
                                     const std::bitset<NUM_TERCONN> &connect_group,
                                     const std::bitset<NUM_TERCONN> &rotate_to_group,
                                     const std::map<tripoint_bub_ms, ter_id> &ter_override )
{
    map &here = get_map();

    uint8_t connections = here.get_known_connections( p, connect_group, ter_override );
    uint8_t rotation_targets = here.get_known_rotates_to( p, rotate_to_group, ter_override );
    get_rotation_and_subtile( connections, rotation_targets, rotation, subtile );
}

void cata_tiles::get_furn_connect_values( const tripoint_bub_ms &p, int &subtile, int &rotation,
        const std::bitset<NUM_TERCONN> &connect_group, const std::bitset<NUM_TERCONN> &rotate_to_group,
        const std::map<tripoint_bub_ms, furn_id> &furn_override )
{
    map &here = get_map();

    uint8_t connections = here.get_known_connections_f( p, connect_group, furn_override );
    uint8_t rotation_targets = here.get_known_rotates_to_f( p, rotate_to_group, {}, {} );
    get_rotation_and_subtile( connections, rotation_targets, rotation, subtile );
}

void cata_tiles::get_tile_values( const int t, const std::array<int, 4> &tn, int &subtile,
                                  int &rotation, const char rotation_targets )
{
    std::array<bool, 4> connects;
    char val = 0;
    for( int i = 0; i < 4; ++i ) {
        connects[i] = ( tn[i] == t );
        if( connects[i] ) {
            val += 1 << i;
        }
    }
    get_rotation_and_subtile( val, rotation_targets, rotation, subtile );
}

void cata_tiles::get_tile_values_with_ter(
    const tripoint_bub_ms &p, const int t, const std::array<int, 4> &tn, int &subtile, int &rotation,
    const std::bitset<NUM_TERCONN> &rotate_to_group )
{
    map &here = get_map();
    uint8_t rotation_targets = here.get_known_rotates_to_f( p, rotate_to_group, {} );
    //check if furniture should connect to itself
    if( here.has_flag( ter_furn_flag::TFLAG_NO_SELF_CONNECT, p ) ||
        here.has_flag( ter_furn_flag::TFLAG_ALIGN_WORKBENCH, p ) ) {
        //if we don't ever connect to ourself just return unconnected to be used further
        get_rotation_and_subtile( 0, rotation_targets, rotation, subtile );
    } else {
        //if we do connect to ourself (tables, counters etc.) calculate based on neighbours
        get_tile_values( t, tn, subtile, rotation, rotation_targets );
    }
    // calculate rotation for unconnected tiles based on surrounding walls
    // if not any rotates_to neighbours
    if( subtile == unconnected && ( rotation_targets == 0 || rotation_targets == CHAR_MAX ) ) {
        int val = 0;
        bool use_furniture = false;

        if( here.has_flag( ter_furn_flag::TFLAG_ALIGN_WORKBENCH, p ) ) {
            for( int i = 0; i < 4; ++i ) {
                // align to furniture that has the workbench quality
                const tripoint_bub_ms &pt = p + four_adjacent_offsets[i];
                if( here.has_furn( pt ) && here.furn( pt ).obj().workbench ) {
                    val += 1 << i;
                    use_furniture = true;
                }
            }
        }
        // if still unaligned, try aligning to walls
        if( val == 0 ) {
            for( int i = 0; i < 4; ++i ) {
                const tripoint_bub_ms &pt = p + four_adjacent_offsets[i];
                if( here.has_flag( ter_furn_flag::TFLAG_WALL, pt ) ||
                    here.has_flag( ter_furn_flag::TFLAG_WINDOW, pt ) ||
                    here.has_flag( ter_furn_flag::TFLAG_DOOR, pt ) ) {
                    val += 1 << i;
                }
            }
        }

        rotation = furniture_alignment( val, use_furniture, rotate_to_group.any() );
    }
}

int cata_tiles::furniture_alignment( int val, bool use_furniture, bool has_rotate_group )
{
    int rotation = 0;
    switch( val ) {
        case 4:    // south wall
        case 14:   // north opening T
            rotation = 2;
            break;
        case 2:    // east wall
        case 6:    // southeast corner
        case 5:    // E/W corridor
        case 7:    // east opening T
            rotation = 1;
            break;
        case 8:    // west wall
        case 12:   // southwest corner
        case 13:   // west opening T
            rotation = 3;
            break;
        case 0:    // no walls
        case 1:    // north wall
        case 3:    // northeast corner
        case 9:    // northwest corner
        case 10:   // N/S corridor
        case 11:   // south opening T
        case 15:   // surrounded
        default:   // just in case
            rotation = has_rotate_group ? 15 : 0;
            break;
    }
    return use_furniture ? ( rotation + 2 ) % 4 : rotation;
}

void cata_tiles::do_tile_loading_report()
{
    DebugLog( D_INFO, DC_ALL ) << "Loaded tileset: " << tileset_ptr->get_tileset_id();

    if( !g->is_core_data_loaded() ) {
        // There's nothing to do anymore without the core data.
        return;
    }

    tile_loading_report_seq_types( vehicles::parts::get_all(), TILE_CATEGORY::VEHICLE_PART, "vp_" );
    tile_loading_report_count<ter_t>( ter_t::count(), TILE_CATEGORY::TERRAIN );

    std::map<itype_id, const itype *> items;
    for( const itype *e : item_controller->all() ) {
        items.emplace( e->get_id(), e );
    }
    tile_loading_report_map( items, TILE_CATEGORY::ITEM );

    tile_loading_report_count<furn_t>( furn_t::count(), TILE_CATEGORY::FURNITURE );
    tile_loading_report_count<trap>( trap::count(), TILE_CATEGORY::TRAP );
    tile_loading_report_count<field_type>( field_type::count(), TILE_CATEGORY::FIELD );

    // TODO: LIGHTING

    tile_loading_report_seq_types( MonsterGenerator::generator().get_all_mtypes(),
                                   TILE_CATEGORY::MONSTER );

    // TODO: BULLET
    // TODO: HIT_ENTITY
    std::vector<std::string> weather_overlays;
    for( const weather_type &weather : weather_types::get_all() ) {
        weather_overlays.emplace_back( weather.tiles_animation );
    }
    std::sort( weather_overlays.begin(), weather_overlays.end() );
    weather_overlays.erase( std::unique( weather_overlays.begin(), weather_overlays.end() ),
                            weather_overlays.end() );
    tile_loading_report_seq_ids( weather_overlays, TILE_CATEGORY::WEATHER );
    tile_loading_report_seq_types( weather_types::get_all(), TILE_CATEGORY::OVERMAP_WEATHER );

    std::vector<oter_type_str_id> oter_types;
    for( const oter_t &oter : overmap_terrains::get_all() ) {
        oter_types.push_back( oter.get_type_id() );
    }
    std::sort( oter_types.begin(), oter_types.end() );
    oter_types.erase( std::unique( oter_types.begin(), oter_types.end() ), oter_types.end() );
    tile_loading_report_seq_ids( oter_types, TILE_CATEGORY::OVERMAP_TERRAIN );

    std::vector<std::string> oter_vision_levels;
    for( const oter_vision &level : oter_vision::get_all() ) {
        oter_vision_levels.push_back( level.get_id().str() + "$" +
                                      io::enum_to_string( om_vision_level::details ) );
        oter_vision_levels.push_back( level.get_id().str() + "$" +
                                      io::enum_to_string( om_vision_level::outlines ) );
        oter_vision_levels.push_back( level.get_id().str() + "$" +
                                      io::enum_to_string( om_vision_level::vague ) );
    }
    tile_loading_report_seq_ids( oter_vision_levels, TILE_CATEGORY::OVERMAP_VISION_LEVEL );

    std::vector<map_extra_id> map_extra_ids = MapExtras::get_all_function_names();
    map_extra_ids.erase(
        std::remove_if( map_extra_ids.begin(), map_extra_ids.end(),
    []( const map_extra_id & id ) {
        return !id->autonote;
    } ), map_extra_ids.end() );
    tile_loading_report_seq_ids( map_extra_ids, TILE_CATEGORY::MAP_EXTRA );

    // TODO: OVERMAP_NOTE

    static_assert( static_cast<int>( TILE_CATEGORY::last ) == 17,
                   "If you add more tile categories then update this tile loading report and then "
                   "increment the value in this static_assert accordingly" );

    tile_loading_report_dups();

    // needed until DebugLog ostream::flush bugfix lands
    DebugLog( D_INFO, DC_ALL );
}

template<typename Iter, typename Func>
void cata_tiles::lr_generic( Iter begin, Iter end, Func id_func, TILE_CATEGORY category,
                             const std::string &prefix )
{
    std::string missing_list;
    std::string missing_with_looks_like_list;
    for( ; begin != end; ++begin ) {
        const std::string id_string = id_func( begin );

        if( !tileset_ptr->find_tile_type( prefix + id_string ) &&
            !find_tile_looks_like( id_string, category, "" ) ) {
            missing_list.append( id_string + " " );
        } else if( !tileset_ptr->find_tile_type( prefix + id_string ) ) {
            missing_with_looks_like_list.append( id_string + " " );
        }
    }
    const std::string &category_name = TILE_CATEGORY_IDS[static_cast<size_t>( category )];
    DebugLog( D_INFO, DC_ALL ) << "Missing " << category_name << ": " << missing_list;
    DebugLog( D_INFO, DC_ALL ) << "Missing " << category_name <<
                               " (but looks_like tile exists): " << missing_with_looks_like_list;
}

template <typename maptype>
void cata_tiles::tile_loading_report_map( const maptype &tiletypemap, TILE_CATEGORY category,
        const std::string &prefix )
{
    lr_generic( tiletypemap.begin(), tiletypemap.end(),
    []( const decltype( tiletypemap.begin() ) & v ) {
        // c_str works for std::string and for string_id!
        return v->first.c_str();
    }, category, prefix );
}

template <typename Sequence>
void cata_tiles::tile_loading_report_seq_types( const Sequence &tiletypes, TILE_CATEGORY category,
        const std::string &prefix )
{
    lr_generic( tiletypes.begin(), tiletypes.end(),
    []( const decltype( tiletypes.begin() ) & v ) {
        return v->id.c_str();
    }, category, prefix );
}

template <typename Sequence>
void cata_tiles::tile_loading_report_seq_ids( const Sequence &tiletypes, TILE_CATEGORY category,
        const std::string &prefix )
{
    lr_generic( tiletypes.begin(), tiletypes.end(),
    []( const decltype( tiletypes.begin() ) & v ) {
        // c_str works for std::string and for string_id!
        return v->c_str();
    }, category, prefix );
}

template <typename base_type>
void cata_tiles::tile_loading_report_count( const size_t count, TILE_CATEGORY category,
        const std::string &prefix )
{
    lr_generic( static_cast<size_t>( 0 ), count,
    []( const size_t i ) {
        return int_id<base_type>( i ).id().str();
    }, category, prefix );
}

std::vector<options_manager::id_and_option> cata_tiles::build_renderer_list()
{
#if defined(_WIN32)
    return { { "gpu", no_translation( "SDL3 GPU (Direct3D 12)" ) } };
#else
    std::vector<options_manager::id_and_option> renderer_names;
    std::vector<options_manager::id_and_option> default_renderer_names = {
        { "software", to_translation( "software" ) },
    };
    int numRenderDrivers = SDL_GetNumRenderDrivers();
    for( int ii = 0; ii < numRenderDrivers; ii++ ) {
        const char *name = SDL_GetRenderDriver( ii );
        const std::string_view driver( name );
        if( driver.compare( 0, 6, "opengl" ) == 0 ) {
            continue;
        }
        // First default renderer name we will put first on the list. We can use it later as
        // default value.
        if( name == default_renderer_names.front().first ) {
            renderer_names.emplace( renderer_names.begin(), default_renderer_names.front() );
        } else {
            renderer_names.emplace_back( name, no_translation( name ) );
        }
    }
    DebugLog( D_INFO, DC_ALL ) << "SDL render devices: " << enumerate_as_string( renderer_names,
    []( const options_manager::id_and_option & iao ) {
        return iao.first;
    }, enumeration_conjunction::none );

    return renderer_names.empty() ? default_renderer_names : renderer_names;
#endif
}

std::vector<options_manager::id_and_option> cata_tiles::build_display_list()
{
    std::vector<options_manager::id_and_option> display_names;
    std::vector<options_manager::id_and_option> default_display_names = {
        { "0", to_translation( "Display 0" ) }
    };

    int numdisplays = 0;
    SDL_DisplayID *displays = SDL_GetDisplays( &numdisplays );
    display_names.reserve( numdisplays );
    for( int i = 0 ; i < numdisplays ; i++ ) {
        display_names.emplace_back( std::to_string( i ),
                                    no_translation( SDL_GetDisplayName( displays[i] ) ) );
    }

    SDL_free( displays );
    return display_names.empty() ? default_display_names : display_names;
}

#endif // SDL_TILES
