#if defined(TILES)

#include "pixel_minimap.h"

#if defined(ENABLE_FP3D)
#include "fp3d_realtime_2d_pose.h"
#include "avatar.h"
#include "game.h"
#include "realtime_regions.h"
#endif

#include <algorithm>
#include <array>
#include <bitset>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <iterator>
#include <limits>
#include <memory>
#include <optional>
#include <tuple>
#include <utility>
#include <vector>

#include "cached_options.h"
#include "cata_assert.h"
#include "cata_scope_helpers.h"
#include "cata_tiles.h"
#include "cata_utility.h"
#include "character.h"
#include "color.h"
#include "creature.h"
#include "creature_tracker.h"
#include "debug.h"
#include "level_cache.h"
#include "lightmap.h"
#include "map.h"
#include "map_scale_constants.h"
#include "mapdata.h"
#include "math_defines.h"
#include "mdarray.h"
#include "monster.h"
#include "pixel_minimap_projectors.h"
#include "sdl_utils.h"
#include "type_id.h"
#include "vehicle.h"
#include "viewer.h"
#include "vpart_position.h"

class game;

// NOLINTNEXTLINE(cata-static-declarations)
extern std::unique_ptr<game> g;

namespace
{

const point total_tiles_count = { MAX_VIEW_DISTANCE * 2 + 1, MAX_VIEW_DISTANCE * 2 + 1 };

point get_pixel_size( const point &tile_size, pixel_minimap_mode mode )
{
    switch( mode ) {
        case pixel_minimap_mode::solid:
            return tile_size;

        case pixel_minimap_mode::squares:
            return { std::max( tile_size.x - 1, 1 ), std::max( tile_size.y - 1, 1 ) };

        case pixel_minimap_mode::dots:
            return { point::south_east };
    }

    return {};
}

/// Returns a number in range [0..1]. The range lasts for @param phase_length_ms (milliseconds).
float get_animation_phase( int phase_length_ms )
{
    if( phase_length_ms == 0 ) {
        return 0.0f;
    }

    return std::fmod<float>( SDL_GetTicks(), phase_length_ms ) / phase_length_ms;
}

//creates the texture that individual minimap updates are drawn to
//later, the main texture is drawn to the display buffer
//the surface is needed to determine the color format needed by the texture
SDL_Texture_Ptr create_cache_texture( const SDL_Renderer_Ptr &renderer, int tile_width,
                                      int tile_height )
{
    return CreateTexture( renderer,
                          SDL_PIXELFORMAT_ARGB8888,
                          SDL_TEXTUREACCESS_TARGET,
                          tile_width,
                          tile_height );
}

SDL_Color get_map_color_at( const tripoint_bub_ms &p )
{
    const map &here = get_map();
    if( const optional_vpart_position vp = here.veh_at( p ) ) {
        const vpart_display vd = vp->vehicle().get_display_of_tile( vp->mount_pos() );
        if( !vd.id.is_null() ) {
            return curses_color_to_SDL( vd.color );
        }
    }

    if( const furn_id &furn_id = here.furn( p ) ) {
        return curses_color_to_SDL( furn_id->color() );
    }

    return curses_color_to_SDL( here.ter( p )->color() );
}

void beacon_pulse( const pixel_minimap_settings &settings, int &flicker, int &mixture )
{
    //handles the enemy faction red highlights
    //this value should be divisible by 200
    const int indicator_length = settings.beacon_blink_interval * 200; //default is 2000 ms, 2 seconds

    flicker = 100;
    mixture = 0;

    if( indicator_length > 0 ) {
        const float t = get_animation_phase( 2 * indicator_length );
        const float s = std::sin( 2 * M_PI * t );

        flicker = lerp_clamped( 25, 100, std::abs( s ) );
        mixture = lerp_clamped( 0, 100, std::max( s, 0.0f ) );
    }
}

SDL_Color hostile_color( SDL_Color color, int flicker, int mixture )
{
    const SDL_Color red_pixel{ 0xff, 0, 0, 0xff };
    return adjust_color_brightness( mix_colors( color, red_pixel, mixture ), flicker );
}

SDL_Color lit_pixel( SDL_Color color, bool low, bool nv, int brightness )
{
    if( nv ) {
        color = low ? color_pixel_nightvision( color ) : color_pixel_overexposed( color );
    } else if( low ) {
        color = color_pixel_grayscale( color );
    }
    return adjust_color_brightness( color, brightness );
}

SDL_Color get_critter_color( Creature *critter, int flicker, int mixture )
{
    SDL_Color result = curses_color_to_SDL( critter->symbol_color() );

    if( const monster *m = dynamic_cast<monster *>( critter ) ) {
        //faction status (attacking or tracking) determines if red highlights get applied to creature
        const monster_attitude matt = m->attitude( &get_player_character() );

        if( MATT_ATTACK == matt || MATT_FOLLOW == matt ) {
            result = hostile_color( result, flicker, mixture );
        }
    }

    return result;
}

} // namespace

// Evict out-of-window submaps before allocating slots, so a map change
// never requires two windows' worth of textures.
class pixel_minimap::shared_texture_pool
{
    public:
        shared_texture_pool( const SDL_Renderer_Ptr &renderer, const point &chunk_size,
                             const std::function<SDL_Texture_Ptr()> &generator )
            : chunk_size( chunk_size ) {
            const size_t pool_size = side * side;
            // Huge HUD sizes and renderers without the required maximum texture size
            // still use the original per-submap targets.
            const Sint64 limit = SDL_GetNumberProperty( SDL_GetRendererProperties( renderer.get() ),
                                 SDL_PROP_RENDERER_MAX_TEXTURE_SIZE_NUMBER, 0 );
            if( chunk_size.x > 0 && chunk_size.y > 0 &&
                chunk_size.x <= std::numeric_limits<int>::max() / side &&
                chunk_size.y <= std::numeric_limits<int>::max() / side &&
                ( limit <= 0 || ( chunk_size.x <= limit / side && chunk_size.y <= limit / side ) ) ) {
                atlas.reset( SDL_CreateTexture( renderer.get(), SDL_PIXELFORMAT_ARGB8888,
                                                SDL_TEXTUREACCESS_TARGET,
                                                chunk_size.x * side, chunk_size.y * side ) );
                if( atlas && ( !SDL_SetTextureBlendMode( atlas.get(), SDL_BLENDMODE_BLEND ) ||
                               !SDL_SetTextureScaleMode( atlas.get(), SDL_SCALEMODE_NEAREST ) ) ) {
                    atlas.reset();
                }
            }

            texture_pool.reserve( pool_size );
            inactive_index.reserve( pool_size );

            for( size_t i = 0; i < pool_size; ++i ) {
                if( !atlas ) {
                    texture_pool.emplace_back( generator() );
                }
                inactive_index.push_back( i );
            }
        }

        //reserves a texture from the inactive group and returns tracking info
        SDL_Texture_Ptr request_tex( size_t &index ) {
            if( inactive_index.empty() ) {
                // A modal debug prompt would refresh the HUD inside cache insertion.
                DebugLog( D_ERROR, D_SDL ) << "Minimap texture pool exhausted";
                return nullptr;
            }
            index = inactive_index.back();
            inactive_index.pop_back();
            return atlas ? SDL_Texture_Ptr{} : std::move( texture_pool[index] );
        }

        //releases the provided texture back into the inactive pool to be used again
        //called automatically in the submap cache destructor
        void release_tex( size_t index, SDL_Texture_Ptr &&ptr ) {
            if( index == invalid_index ) {
                return;
            }
            inactive_index.push_back( index );
            if( !atlas ) {
                texture_pool[index] = std::move( ptr );
            }
        }

        SDL_Texture *shared_target() const {
            return atlas.get();
        }

        SDL_Rect atlas_slot( size_t index ) const {
            return { static_cast<int>( index % side ) * chunk_size.x,
                     static_cast<int>( index / side ) * chunk_size.y, chunk_size.x, chunk_size.y };
        }

        static constexpr size_t invalid_index = std::numeric_limits<size_t>::max();

    private:
        static constexpr int side = MAPSIZE + 1;
        point chunk_size;
        SDL_Texture_Ptr atlas;
        std::vector<SDL_Texture_Ptr> texture_pool;
        std::vector<size_t> inactive_index;
};

struct pixel_minimap::submap_cache {
    //the color stored for each submap tile
    std::array<SDL_Color, SEEX *SEEY> minimap_colors = {};
    //the texture updates are drawn to
    SDL_Texture_Ptr chunk_tex;
    //the submap being handled
    size_t texture_index = shared_texture_pool::invalid_index;
    //the list of updates to apply to the texture
    //reduces render target switching to once per submap
    std::vector<point> update_list;
    //flag used to indicate that the texture needs to be cleared before first use
    bool ready = false;
    shared_texture_pool &pool;

    //reserve the SEEX * SEEY submap tiles
    explicit submap_cache( shared_texture_pool &pool ) :
        pool( pool ) {
        chunk_tex = pool.request_tex( texture_index );
    }

    //handle the release of the borrowed texture
    ~submap_cache() {
        pool.release_tex( texture_index, std::move( chunk_tex ) );
    }

    submap_cache( const submap_cache & ) = delete;
    submap_cache( submap_cache && ) = delete;

    SDL_Color &color_at( const point &p ) {
        cata_assert( p.x < SEEX );
        cata_assert( p.y < SEEY );

        return minimap_colors[p.y * SEEX + p.x];
    }
};

pixel_minimap::pixel_minimap( const SDL_Renderer_Ptr &renderer,
                              const GeometryRenderer_Ptr &geometry ) :
    renderer( renderer ),
    geometry( geometry ),
    type( pixel_minimap_type::ortho ),
    screen_rect{ 0, 0, 0, 0 }
{
}

pixel_minimap::~pixel_minimap() = default;

void pixel_minimap::set_type( pixel_minimap_type type )
{
    if( this->type != type ) {
        this->type = type;
        reset();
    }
}

void pixel_minimap::set_settings( const pixel_minimap_settings &settings )
{
    this->settings = settings;
    reset();
}

//draws individual updates to the submap cache texture
//the render target will be set back to display_buffer after all submaps are updated
void pixel_minimap::flush_cache_updates()
{
    SDL_Texture *const atlas = tex_pool->shared_target();
    bool atlas_bound = false;
    SDL_Rect previous_clip{};
    bool was_clipped = false;
    for( auto &mcp : cache ) {
        if( mcp.second.update_list.empty() ||
            mcp.second.texture_index == shared_texture_pool::invalid_index ) {
            continue;
        }

        SDL_Rect slot{};
        if( atlas ) {
            if( !atlas_bound ) {
                if( !SDL_SetRenderTarget( renderer.get(), atlas ) ) {
                    return;
                }
                atlas_bound = true;
                was_clipped = SDL_RenderClipEnabled( renderer.get() );
                SDL_GetRenderClipRect( renderer.get(), &previous_clip );
            }
            slot = tex_pool->atlas_slot( mcp.second.texture_index );
            SDL_SetRenderClipRect( renderer.get(), &slot );
        } else {
            if( !mcp.second.chunk_tex ) {
                continue;
            }
            SetRenderTarget( renderer, mcp.second.chunk_tex );
        }
        const point origin( slot.x, slot.y );

        if( !mcp.second.ready ) {
            mcp.second.ready = true;

            SetRenderDrawColor( renderer, 0x00, 0x00, 0x00, 0x00 );
            if( atlas ) {
                SDL_BlendMode previous_blend = SDL_BLENDMODE_NONE;
                SDL_GetRenderDrawBlendMode( renderer.get(), &previous_blend );
                SDL_SetRenderDrawBlendMode( renderer.get(), SDL_BLENDMODE_NONE );
                RenderFillRect( renderer, &slot );
                SDL_SetRenderDrawBlendMode( renderer.get(), previous_blend );
            } else {
                RenderClear( renderer );
            }

            for( int y = 0; y < SEEY; ++y ) {
                for( int x = 0; x < SEEX; ++x ) {
                    const point tile_pos = origin + projector->get_tile_pos( { x, y }, { SEEX, SEEY } );
                    const point tile_size = projector->get_tile_size();

                    const SDL_Rect rect = SDL_Rect{ tile_pos.x, tile_pos.y, tile_size.x, tile_size.y };

                    geometry->rect( renderer, rect, SDL_Color() );
                }
            }
        }

        for( const point &p : mcp.second.update_list ) {
            const point tile_pos = origin + projector->get_tile_pos( p, { SEEX, SEEY } );
            const SDL_Color tile_color = mcp.second.color_at( p );

            if( pixel_size.x == 1 && pixel_size.y == 1 ) {
                SetRenderDrawColor( renderer, tile_color.r, tile_color.g, tile_color.b, tile_color.a );
                RenderDrawPoint( renderer, tile_pos );
            } else {
                geometry->rect( renderer, tile_pos, pixel_size.x, pixel_size.y, tile_color );
            }
        }

        mcp.second.update_list.clear();
    }
    if( atlas_bound ) {
        SDL_SetRenderClipRect( renderer.get(), was_clipped ? &previous_clip : nullptr );
    }
}

void pixel_minimap::update_cache_at( const tripoint_bub_sm &sm_pos )
{
    const map &here = get_map();
    const level_cache &access_cache = here.access_cache( sm_pos.z() );
    const bool nv_goggle = get_player_character().get_vision_modes()[NV_GOGGLES];

    submap_cache &cache_item = get_cache_at( here.get_abs_sub() + rebase_rel( sm_pos ) );
    const tripoint_bub_ms ms_pos = coords::project_to<coords::ms>( sm_pos );

    for( int y = 0; y < SEEY; ++y ) {
        for( int x = 0; x < SEEX; ++x ) {
            const tripoint_bub_ms p = ms_pos + tripoint{x, y, 0};
            const lit_level lighting = access_cache.visibility_cache[p.x()][p.y()];

            SDL_Color color;

            if( lighting == lit_level::BLANK || lighting == lit_level::DARK ) {
                // TODO: Map memory?
                color = { Uint8( pixel_minimap_r ), Uint8( pixel_minimap_g ), Uint8( pixel_minimap_b ), Uint8( pixel_minimap_a ) };
            } else {
                color = lit_pixel( get_map_color_at( p ), lighting == lit_level::LOW, nv_goggle,
                                   settings.brightness );
            }

            SDL_Color &current_color = cache_item.color_at( { x, y } );

            if( current_color != color ) {
                current_color = color;
                cache_item.update_list.emplace_back( x, y );
            }
        }
    }
}

pixel_minimap::submap_cache &pixel_minimap::get_cache_at( const tripoint_abs_sm &abs_sm_pos )
{
    auto it = cache.find( abs_sm_pos );

    if( it == cache.end() ) {
        it = cache.try_emplace( abs_sm_pos, *tex_pool ).first;
    }

    return it->second;
}

void pixel_minimap::process_cache( const tripoint_bub_ms &center )
{
    // The camera can stay on the same absolute tile while a guest map
    // becomes active. Match the keys used by update_cache_at, not the camera.
    const tripoint_abs_sm origin = get_map().get_abs_sub() + tripoint_rel_sm( 0, 0, center.z() );
    for( auto it = cache.begin(); it != cache.end(); ) {
        const tripoint_rel_sm offset = it->first - origin;
        if( offset.z() != 0 || offset.x() < 0 || offset.y() < 0 ||
            offset.x() >= MAPSIZE || offset.y() >= MAPSIZE ) {
            it = cache.erase( it );
        } else {
            ++it;
        }
    }

    for( int y = 0; y < MAPSIZE; ++y ) {
        for( int x = 0; x < MAPSIZE; ++x ) {
            update_cache_at( { x, y, center.z()} );
        }
    }

    flush_cache_updates();
}

void pixel_minimap::set_screen_rect( const SDL_Rect &screen_rect, bool use_cache )
{
    if( this->screen_rect == screen_rect && main_tex && ( !use_cache || tex_pool ) && projector ) {
        return;
    }

    this->screen_rect = screen_rect;
    terrain_center.reset();

    projector = create_projector( screen_rect );
    pixel_size = get_pixel_size( projector->get_tile_size(), settings.mode );

    const point size_on_screen = projector->get_tiles_size( total_tiles_count );

    if( settings.scale_to_fit ) {
        main_tex_clip_rect = SDL_Rect{ 0, 0, size_on_screen.x, size_on_screen.y };
        screen_clip_rect = fit_rect_inside( main_tex_clip_rect, screen_rect );

        main_tex = create_cache_texture( renderer, size_on_screen.x, size_on_screen.y );
        terrain_tex = create_cache_texture( renderer, size_on_screen.x, size_on_screen.y );
        SDL_SetTextureScaleMode( main_tex.get(), SDL_SCALEMODE_LINEAR );
        SDL_SetTextureScaleMode( terrain_tex.get(), SDL_SCALEMODE_LINEAR );

    } else {
        const point d( ( size_on_screen.x - screen_rect.w ) / 2, ( size_on_screen.y - screen_rect.h ) / 2 );

        main_tex_clip_rect = SDL_Rect{
            std::max( d.x, 0 ),
            std::max( d.y, 0 ),
            size_on_screen.x - 2 * std::max( d.x, 0 ),
            size_on_screen.y - 2 * std::max( d.y, 0 )
        };

        screen_clip_rect = SDL_Rect{
            screen_rect.x - std::min( d.x, 0 ),
            screen_rect.y - std::min( d.y, 0 ),
            main_tex_clip_rect.w,
            main_tex_clip_rect.h
        };

        main_tex = create_cache_texture( renderer, size_on_screen.x, size_on_screen.y );
        terrain_tex = create_cache_texture( renderer, size_on_screen.x, size_on_screen.y );
    }

    cache.clear();
    if( !use_cache ) {
        tex_pool.reset();
        return;
    }

    const point chunk_size = projector->get_tiles_size( { SEEX, SEEY } );

    const auto chunk_texture_generator = [&chunk_size, this]() {
        SDL_Texture_Ptr result = create_cache_texture( renderer, chunk_size.x, chunk_size.y );
        SetTextureBlendMode( result, SDL_BLENDMODE_BLEND );
        return result;
    };

    tex_pool = std::make_unique<shared_texture_pool>( renderer, chunk_size, chunk_texture_generator );
}

void pixel_minimap::reset()
{
    projector.reset();
    cache.clear();
    main_tex.reset();
    terrain_tex.reset();
    terrain_center.reset();
    terrain_generation = 0;
    tex_pool.reset();
}

void pixel_minimap::render( const tripoint_bub_ms &center, SDL_Texture *output )
{
    std::uint64_t generation = 0;
#if defined(ENABLE_FP3D)
    generation = fp3d_realtime_2d_pose::presentation_generation;
#endif
    const bool redraw_terrain = !get_creature_tracker().continuous_projection() ||
                                !terrain_center || *terrain_center != center ||
                                terrain_generation != generation;
    if( redraw_terrain ) {
        // Only the terrain pass reads the submap textures. Interpolated
        // frames still redraw the live beacons below, including their pulse.
        process_cache( center );
        SetRenderTarget( renderer, terrain_tex );
        SetRenderDrawColor( renderer, pixel_minimap_r, pixel_minimap_g, pixel_minimap_b, pixel_minimap_a );
        RenderClear( renderer );
        render_cache( center );
        terrain_center = center;
        terrain_generation = generation;
    }
    SetRenderTarget( renderer, main_tex );
    SetRenderDrawColor( renderer, pixel_minimap_r, pixel_minimap_g, pixel_minimap_b, pixel_minimap_a );
    RenderClear( renderer );
    RenderCopy( renderer, terrain_tex, nullptr, nullptr );
    render_critters( center );
    blit( output );
}

void pixel_minimap::blit( SDL_Texture *output )
{
    if( output ) {
        if( SDL_SetRenderTarget( renderer.get(), output ) ) {
            SetRenderDrawColor( renderer, pixel_minimap_r, pixel_minimap_g, pixel_minimap_b,
                                pixel_minimap_a );
            RenderClear( renderer );
            RenderCopy( renderer, main_tex, &main_tex_clip_rect, &screen_clip_rect );
        }
    } else {
        set_displaybuffer_rendertarget();
        RenderCopy( renderer, main_tex, &main_tex_clip_rect, &screen_clip_rect );
    }
}

void pixel_minimap::render_cache( const tripoint_bub_ms &center )
{
    const tripoint_abs_sm sm_center = get_map().get_abs_sub() + rebase_rel(
                                          coords::project_to<coords::sm>
                                          ( center ) );
    const tripoint_rel_sm sm_offset {
        total_tiles_count.x / SEEX / 2,
        total_tiles_count.y / SEEY / 2, 0
    };

    point_rel_ms ms_offset;
    tripoint_bub_sm quotient;
    point_sm_ms remainder;
    std::tie( quotient, remainder ) = coords::project_remain<coords::sm>( center );

    point_sm_ms ms_base_offset = point_sm_ms( ( total_tiles_count.x / 2 ) % SEEX,
                                 ( total_tiles_count.y / 2 ) % SEEY );
    ms_offset = ms_base_offset - remainder;

    for( const auto &elem : cache ) {
        const tripoint_rel_sm rel_pos = elem.first - sm_center;

        if( std::abs( rel_pos.x() ) > sm_offset.x() + 1 ||
            std::abs( rel_pos.y() ) > sm_offset.y() + 1 ||
            rel_pos.z() != 0 ) {
            continue;
        }

        const tripoint_rel_sm sm_pos = tripoint_rel_sm( rel_pos ) + sm_offset;
        const tripoint_rel_ms ms_pos = coords::project_to<coords::ms>( sm_pos ) + ms_offset;

        const SDL_Rect chunk_rect = projector->get_chunk_rect( ms_pos.xy().raw(), {SEEX, SEEY} );

        if( SDL_Texture *const atlas = tex_pool->shared_target() ) {
            if( elem.second.ready ) {
                const SDL_Rect slot = tex_pool->atlas_slot( elem.second.texture_index );
                RenderTexturePixels( renderer.get(), atlas, &slot, &chunk_rect );
            }
        } else if( elem.second.chunk_tex ) {
            RenderCopy( renderer, elem.second.chunk_tex, nullptr, &chunk_rect );
        }
    }
}

point pixel_minimap::beacon_extent() const
{
    return {
        std::max<int>( projector->get_tile_size().x *settings.beacon_size / 2, 2 ),
        std::max<int>( projector->get_tile_size().y *settings.beacon_size / 2, 2 )
    };
}

void pixel_minimap::draw_observed( const SDL_Rect &area, const observed_minimap &frame,
                                   SDL_Texture *output )
{
    if( !renderer || !output || drawing || area.w <= 0 || area.h <= 0 ) {
        return;
    }
    restore_on_out_of_scope restore_drawing( drawing );
    drawing = true;
    SDL_Texture *const previous_target = SDL_GetRenderTarget( renderer.get() );
    set_screen_rect( area, false );
    if( !main_tex || !SDL_SetRenderTarget( renderer.get(), main_tex.get() ) ) {
        return;
    }
    SetRenderDrawColor( renderer, pixel_minimap_r, pixel_minimap_g, pixel_minimap_b, pixel_minimap_a );
    RenderClear( renderer );
    const point center( total_tiles_count.x / 2, total_tiles_count.y / 2 );
    for( const auto &tile : frame.tiles ) {
        const point pos = projector->get_tile_pos( center + tile.offset, total_tiles_count );
        const SDL_Color base = curses_color_to_SDL( tile.color );
        const SDL_Color color = tile.remembered ? color_pixel_darken( color_pixel_grayscale( base ) ) :
                                lit_pixel( base, tile.low, frame.night_vision, settings.brightness );
        geometry->rect( renderer, pos, pixel_size.x, pixel_size.y, color );
    }
    int flicker, mixture;
    beacon_pulse( settings, flicker, mixture );
    const point size = beacon_extent();
    for( const auto &actor : frame.actors ) {
        const point pos = projector->get_tile_pos( center + actor.offset, total_tiles_count );
        const SDL_Color color = curses_color_to_SDL( actor.color );
        draw_beacon( { pos.x, pos.y, size.x, size.y },
                     actor.hostile ? hostile_color( color, flicker, mixture ) : color );
    }
    blit( output );
    SDL_SetRenderTarget( renderer.get(), previous_target );
}

void pixel_minimap::render_critters( const tripoint_bub_ms &center )
{
    const map &m = get_map();

    int flicker, mixture;
    beacon_pulse( settings, flicker, mixture );

    const level_cache &access_cache = m.access_cache( center.z() );

    const point_rel_ms start( center.x() - total_tiles_count.x / 2,
                              center.y() - total_tiles_count.y / 2 );
    const point beacon_size = beacon_extent();

    creature_tracker &creatures = get_creature_tracker();
    const auto draw_at = [&]( int x, int y ) {
        const tripoint_bub_ms p = start + tripoint_bub_ms( x, y, center.z() );
        if( !m.inbounds( p ) ) {
            // p might be out-of-bounds when peeking at submap boundary. Example: center=(64,59,-5), start=(4,-1) -> p=(4,-1,-5)
            return;
        }
        const lit_level lighting = access_cache.visibility_cache[p.x()][p.y()];

        if( lighting == lit_level::DARK || lighting == lit_level::BLANK ) {
            return;
        }

        Creature *critter = creatures.creature_at( p, true );

        if( critter == nullptr || !get_player_view().sees( m, *critter ) ) {
            return;
        }

        const point critter_pos = projector->get_tile_pos( { x, y }, total_tiles_count );
        const SDL_Rect critter_rect = SDL_Rect{ critter_pos.x, critter_pos.y, beacon_size.x, beacon_size.y };
        const SDL_Color critter_color = get_critter_color( critter, flicker, mixture );

        draw_beacon( critter_rect, critter_color );
    };
#if defined(ENABLE_FP3D)
    if( g && creatures.continuous_projection() ) {
        // Collect occupied cells anew each frame. Keep row order and the
        // native creature_at priority on mounts and shared projections.
        std::vector<int> occupied;
        const auto add = [&]( const Creature &actor ) {
            const auto pos = actor.pos_bub( m );
            const int x = pos.x() - start.x();
            const int y = pos.y() - start.y();
            if( pos.z() == center.z() && x >= 0 && x < total_tiles_count.x &&
                y >= 0 && y < total_tiles_count.y ) {
                occupied.push_back( y * total_tiles_count.x + x );
            }
        };
        for( const Creature &actor : g->all_creatures() ) {
            add( actor );
        }
        for( const auto &guest : realtime::online_guests() ) {
            if( guest.second ) {
                add( *guest.second );
            }
        }
        std::sort( occupied.begin(), occupied.end() );
        occupied.erase( std::unique( occupied.begin(), occupied.end() ), occupied.end() );
        for( const int index : occupied ) {
            draw_at( index % total_tiles_count.x, index / total_tiles_count.x );
        }
        return;
    }
#endif
    for( int y = 0; y < total_tiles_count.y; y++ ) {
        for( int x = 0; x < total_tiles_count.x; x++ ) {
            draw_at( x, y );
        }
    }
}

//the main call for drawing the pixel minimap to the screen
void pixel_minimap::draw( const SDL_Rect &screen_rect, const tripoint_bub_ms &center,
                          SDL_Texture *output )
{
    if( !g || drawing || screen_rect.w <= 0 || screen_rect.h <= 0 ) {
        return;
    }
    restore_on_out_of_scope restore_drawing( drawing );
    drawing = true;

    SDL_Texture *const previous_target = output ? SDL_GetRenderTarget( renderer.get() ) : nullptr;
    set_screen_rect( screen_rect );
    render( center, output );
    if( output ) {
        SDL_SetRenderTarget( renderer.get(), previous_target );
    }
}

void pixel_minimap::draw_beacon( const SDL_Rect &rect, const SDL_Color &color )
{
    for( int x = -rect.w, x_max = rect.w; x <= x_max; ++x ) {
        for( int y = -rect.h + std::abs( x ), y_max = rect.h - std::abs( x ); y <= y_max; ++y ) {
            const int divisor = 2 * ( std::abs( y ) == rect.h - std::abs( x ) ? 1 : 0 ) + 1;

            SetRenderDrawColor( renderer, color.r / divisor, color.g / divisor, color.b / divisor, 0xFF );
            RenderDrawPoint( renderer, point( rect.x + x, rect.y + y ) );
        }
    }
}

std::unique_ptr<pixel_minimap_projector> pixel_minimap::create_projector(
    const SDL_Rect &max_screen_rect )
const
{
    switch( type ) {
        case pixel_minimap_type::ortho:
            return std::make_unique<pixel_minimap_ortho_projector> ( total_tiles_count, max_screen_rect,
                    settings.square_pixels );

        case pixel_minimap_type::iso:
            return std::make_unique<pixel_minimap_iso_projector>( total_tiles_count, max_screen_rect,
                    settings.square_pixels );
    }

    return nullptr;
}

#endif // SDL_TILES
