#include "fp3d_materials.h"
#include "fp3d_material_worker.h"
#include "fp3d_atlas_sampling.h"
#include "fp3d_ultica_walk.h"
#include "fp3d_creature_attack.h"
#include "fp3d_horizons.h"
#include "fp3d_stone.h"
#include "fp3d_model_profile.h"
#include "fp3d_udp_plants.h"
#include "fp3d_vehicle_interior.h"

#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include <array>
#include <bitset>
#include <cmath>
#include <cstdint>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "cata_tiles.h"
#include "catacharset.h"
#include "cursesport.h"
#include "debug.h"
#include "field_type.h"
#include <SDL3/SDL_gpu.h>
#include "fp3d_geometry_curved.h"
#include "fp3d_snapshot.h"
#include "fp3d_gun_bench.h"
#include "fp3d_scene.h"
#include "hash_utils.h"
#include "mapdata.h"
#include "item.h"
#include "itype.h"
#include "mtype.h"
#include "creature.h"
#include "fp3d_evolution.h"
#include "sdltiles.h"
#include "type_id.h"
#include "veh_type.h"

namespace fp3d_evolution
{
float original_height( const std::string &id )
{
    if( const float fitted = fp3d_snapshot::fitted_monster_height( id ); fitted > 0 ) {
        return fitted;
    }
    const mtype_id type( id );
    if( type.is_valid() ) {
        switch( type->size ) {
            case creature_size::tiny: return .35f;
            case creature_size::small: return .8f;
            case creature_size::large: return 2.4f;
            case creature_size::huge: return 3.2f;
            default: break;
        }
    }
    return 1.8f;
}
} // namespace fp3d_evolution

namespace fp3d_materials
{
namespace
{
// Terrain, sprites and all native-visible vehicle part variants share one atlas.
// 2048^2 supplies 1024 independent 64px slots (16 MiB RGBA8888), rather
// than silently dropping traffic and parked wreck vehicle art at 256 slots.
constexpr int atlas_size = 2048;
constexpr int slot_size = 64;
constexpr float material_inset = 2.5f;
constexpr int slots_per_row = atlas_size / slot_size;
constexpr int max_slots = slots_per_row * slots_per_row;
const std::string rolling_trash_can_art = "$prop:f_recycle_bin";
std::shared_ptr<const tileset> selected;
const SDL_Renderer_Ptr *renderer_owner = nullptr;
SDL_Texture_Ptr atlas;
unsigned material_revision = 0;
std::unordered_map<std::string, unsigned> slots;
std::size_t sprite_slots = 0;
// Colour-atlas insertion order is the authoritative 64x64 slot order.
std::vector<std::string> slot_keys;
std::bitset<max_slots> opaque_slots;
std::bitset<max_slots> painted_slots;
std::bitset<max_slots> symbol_slots;
std::unordered_map<unsigned, sprite_alpha_mask> sprite_alpha_masks;
std::unordered_map<unsigned, sprite_alpha_mask> plant_alpha_masks;
std::unordered_map<unsigned, float> fitted_sprite_aspects;
// Body within a composed actor texture, measured in atlas UV space.
std::unordered_map<unsigned, uv_rect> actor_body_bounds;
std::unordered_map<const tile_type *, SDL_Rect> monster_animation_bounds;
std::size_t auxiliary_cursor = 0;
std::size_t iris_auxiliary_cursor = 0;
std::unordered_map<std::string, fp3d_material_aux::maps> auxiliary_cache;
std::vector<auxiliary_tile> auxiliary_slots;
std::unordered_map<std::string, std::optional<std::array<float, 3>>> vehicle_colors;
// Native animation frames per sprite key. Cleared with the atlas because every
// frame occupies a real atlas slot; both the atlas build and the per-frame draw
// read this one table instead of resolving the tileset again.
struct sprite_animation_frame {
    std::string key;
    unsigned loc_rand = 0; // native tick offset that selects this frame
    int ticks = 1;
};
struct sprite_animation {
    std::vector<sprite_animation_frame> frames;
    int total_ticks = 0;
};
std::unordered_map<std::string, sprite_animation> sprite_animations;
// Tile definitions are owned by the selected tileset and invalidated on reload.
std::unordered_map<std::string, const tile_type *> monster_variant_tiles;

season_type season = SPRING;
float texture_width = 1;
float texture_height = 1;
bool bound = false;
bool failed = false;

bool paint_iris_water_bed( SDL_Renderer *renderer, const SDL_Rect &slot )
{
    // Match the period to lookup_gpu's UV span. Wrap the padding as well
    // so filtering at the join between water tiles samples the same silt.
    constexpr int period = slot_size - static_cast<int>( 2 * material_inset );
    constexpr float step = 6.2831853f / period;
    std::array<Uint8, slot_size * slot_size * 4> pixels;
    for( int y = 0; y < slot_size; ++y ) {
        const float v = ( y % period ) * step;
        for( int x = 0; x < slot_size; ++x ) {
            const float u = ( x % period ) * step;
            const int grain = std::lround( 5.f * std::sin( 3.f * u - 5.f * v ) +
                                          3.f * std::sin( 8.f * u + 7.f * v ) +
                                          2.f * std::sin( 19.f * u - 13.f * v ) );
            const int i = ( y * slot_size + x ) * 4;
            pixels[i] = 92 + grain;
            pixels[i + 1] = 80 + grain;
            pixels[i + 2] = 65 + grain;
            pixels[i + 3] = 255;
        }
    }
    SDL_Surface_Ptr surface( CreateSurfaceFromPixels( pixels.data(), slot_size, slot_size, 32,
                             slot_size * 4, SDL_PIXELFORMAT_RGBA32 ) );
    SDL_Texture_Ptr texture( surface ? SDL_CreateTextureFromSurface( renderer, surface.get() ) : nullptr );
    return texture && SDL_SetTextureBlendMode( texture.get(), SDL_BLENDMODE_NONE ) &&
           RenderTexturePixels( renderer, texture.get(), nullptr, &slot ) == 0;
}

#include "fp3d_surface_lookup.inc"

void clear_slots()
{
    face_slots.fill( {} );
    slots.clear();
    sprite_slots = 0;
    slot_keys.clear();
    opaque_slots.reset();
    painted_slots.reset();
    symbol_slots.reset();
    sprite_alpha_masks.clear();
    fp3d_creature_attack::reset();
    plant_alpha_masks.clear();
    fitted_sprite_aspects.clear();
    actor_body_bounds.clear();
    monster_animation_bounds.clear();
    auxiliary_cursor = 0;
    iris_auxiliary_cursor = 0;
    auxiliary_slots.clear();
    auxiliary_cache.clear();
    sprite_animations.clear();
    monster_variant_tiles.clear();
}

unsigned stable_seed( const std::string &id )
{
    std::uint32_t hash = 2166136261u;
    for( unsigned char c : id ) {
        hash = ( hash ^ c ) * 16777619u;
    }
    return hash;
}

// SDL target switches alter viewport/scale. Restore both renderer and target
// state before returning to the game's display-buffer composition.
struct saved_renderer_state {
    SDL_Renderer *renderer;
    SDL_Texture *target;
    SDL_Rect viewport;
    SDL_Rect clip;
    bool clipping;
    bool integer_scale;
    int logical_width;
    int logical_height;
    float scale_x;
    float scale_y;
    SDL_BlendMode blend;
    Uint8 r, g, b, a;

    explicit saved_renderer_state( SDL_Renderer *value ) : renderer( value ),
        target( SDL_GetRenderTarget( value ) ), clipping( SDL_RenderClipEnabled( value ) ),
        integer_scale( GetIntegerRenderScale( value ) ) {
        SDL_GetRenderViewport( renderer, &viewport );
        SDL_GetRenderClipRect( renderer, &clip );
        GetLogicalRenderSize( renderer, &logical_width, &logical_height );
        SDL_GetRenderScale( renderer, &scale_x, &scale_y );
        SDL_GetRenderDrawBlendMode( renderer, &blend );
        SDL_GetRenderDrawColor( renderer, &r, &g, &b, &a );
    }
    ~saved_renderer_state() {
        SDL_SetRenderTarget( renderer, target );
        SetIntegerRenderScale( renderer, integer_scale );
        SetLogicalRenderSize( renderer, logical_width, logical_height );
        SDL_SetRenderViewport( renderer, &viewport );
        SDL_SetRenderScale( renderer, scale_x, scale_y );
        SDL_SetRenderClipRect( renderer, clipping ? &clip : nullptr );
        SDL_SetRenderDrawBlendMode( renderer, blend );
        SDL_SetRenderDrawColor( renderer, r, g, b, a );
    }
};

float atlas_inset( const std::string &id )
{
    return ( id.compare( 0, 2, "t_" ) == 0 || id.compare( 0, 6, "$roof:" ) == 0 ||
             id.compare( 0, 7, "$field:" ) == 0 || id.compare( 0, 8, "$ground:" ) == 0 ) ?
           .5f : material_inset;
}

bool paint( int index, const SDL_Rect &slot, bool *opaque = nullptr, double angle = 0,
            bool terrain = false )
{
    if( index < 0 ) {
        return false;
    }
    const texture *sprite = selected->get_tile( index );
    if( !sprite ) {
        return false;
    }
    const auto [width, height] = sprite->dimension();
    if( width <= 0 || height <= 0 ) {
        return false;
    }
    const float scale = std::min( ( slot_size - 4.0f ) / width, ( slot_size - 4.0f ) / height );
    const int w = std::max( 1, static_cast<int>( width * scale ) );
    const int h = std::max( 1, static_cast<int>( height * scale ) );
    // A grey gutter around a road becomes a bright grid in coarse mip levels.
    const SDL_Rect dest = terrain ? slot : SDL_Rect{ slot.x + ( slot_size - w ) / 2,
                          slot.y + ( slot_size - h ) / 2, w, h };
    const bool drawn = sprite->render_copy_ex( *renderer_owner, &dest, angle, nullptr,
                       SDL_FLIP_NONE ) == 0;
    if( drawn && opaque && *opaque ) {
        *opaque = sprite->preserves_opaque_destination();
    }
    return drawn;
}

bool paint_trimmed( SDL_Renderer *renderer, const SDL_Rect &slot, Uint8 *pixels, int width,
                    int height, bool ground_aligned = false, float *aspect = nullptr, int inset = 2 )
{
    int left = width;
    int top = height;
    int right = -1;
    int bottom = -1;
    for( int y = 0; y < height; ++y ) {
        for( int x = 0; x < width; ++x ) {
            if( pixels[( y * width + x ) * 4 + 3] >= ( aspect ? 32 : 1 ) ) {
                left = std::min( left, x );
                top = std::min( top, y );
                right = std::max( right, x );
                bottom = std::max( bottom, y );
            }
        }
    }
    if( right < left || bottom < top ) {
        return false;
    }
    SDL_Surface_Ptr surface( CreateSurfaceFromPixels( pixels, width, height, 32, width * 4,
                             SDL_PIXELFORMAT_RGBA32 ) );
    SDL_Texture_Ptr cropped( surface ? SDL_CreateTextureFromSurface( renderer, surface.get() ) : nullptr );
    if( !cropped ) {
        return false;
    }
    SDL_SetTextureScaleMode( cropped.get(), SDL_SCALEMODE_NEAREST );
    SDL_SetTextureBlendMode( cropped.get(), SDL_BLENDMODE_NONE );
    SDL_SetRenderDrawColor( renderer, 0, 0, 0, 0 );
    RenderFillRectPixels( renderer, &slot );
    const SDL_Rect source{ left, top, right - left + 1, bottom - top + 1 };
    const int span = slot_size - 2 * inset;
    const float scale = static_cast<float>( span ) / std::max( source.w, source.h );
    // Fitted actors use the whole slot. Their billboard restores this aspect.
    const int w = aspect ? span : std::max( 1, static_cast<int>( source.w * scale ) );
    const int h = aspect ? span : std::max( 1, static_cast<int>( source.h * scale ) );
    const int y = ground_aligned ? slot_size - inset - h : ( slot_size - h ) / 2;
    const SDL_Rect dest{ slot.x + ( slot_size - w ) / 2, slot.y + y, w, h };
    const bool painted = RenderTexturePixels( renderer, cropped.get(), &source, &dest ) == 0;
    if( painted && aspect ) {
        *aspect = static_cast<float>( source.w ) / source.h;
    }
    return painted;
}

using slot_pixels = std::array<Uint8, slot_size * slot_size * 4>;

void replace_slot( SDL_Renderer *renderer, const SDL_Rect &slot, slot_pixels &rgba )
{
    SDL_Surface_Ptr surface( CreateSurfaceFromPixels( rgba.data(), slot_size, slot_size, 32,
                             slot_size * 4, SDL_PIXELFORMAT_RGBA32 ) );
    SDL_Texture_Ptr clean( surface ? SDL_CreateTextureFromSurface( renderer, surface.get() ) : nullptr );
    if( clean ) {
        SDL_SetTextureBlendMode( clean.get(), SDL_BLENDMODE_NONE );
        RenderTexturePixels( renderer, clean.get(), nullptr, &slot );
    }
}

bool remove_monster_shadow( slot_pixels &rgba )
{
    // Some packs bake a translucent footprint into the foreground. Require
    // a solid body and a horizontal patch below it, not just antialiased edges.
    int top = slot_size;
    int bottom = -1;
    for( int i = 0; i < slot_size * slot_size; ++i ) {
        if( rgba[i * 4 + 3] >= 224 ) {
            top = std::min( top, i / slot_size );
            bottom = i / slot_size;
        }
    }
    if( bottom < top ) {
        return false;
    }
    const auto shadow = []( const Uint8 *p ) {
        // Atlas RGB is premultiplied by alpha on the transparent target.
        const auto [lo, hi] = std::minmax( { p[0], p[1], p[2] } );
        return p[3] > 0 && p[3] <= 192 && hi * 255 <= 52 * p[3] + 255 &&
               ( hi - lo ) * 255 <= 8 * p[3] + 255;
    };
    int first = slot_size;
    int last = -1;
    for( int y = ( top + bottom ) / 2; y < slot_size; ++y ) {
        int run = 0;
        for( int x = 0; x < slot_size; ++x ) {
            run = shadow( &rgba[( y * slot_size + x ) * 4] ) ? run + 1 : 0;
            if( run >= 4 ) {
                first = std::min( first, y );
                last = y;
                break;
            }
        }
    }
    for( int y = first; y <= last; ++y ) {
        for( int x = 0; x < slot_size; ++x ) {
            auto *p = &rgba[( y * slot_size + x ) * 4];
            if( shadow( p ) ) {
                std::fill_n( p, 4, 0 );
            }
        }
    }
    return last >= first;
}

void remove_baked_tree_shadow( SDL_Renderer *renderer, const SDL_Rect &slot, bool young )
{
    std::array<Uint8, slot_size * slot_size * 4> rgba{};
    if( ReadRenderPixels( renderer, &slot, SDL_PIXELFORMAT_RGBA32, rgba.data(), slot_size * 4 ) != 0 ) {
        return;
    }
    bool changed = false;
    // Some sprites tint their ground shadow grey or brown. Small saplings
    // can start that shadow higher inside the slot than full-sized trees.
    const int first_shadow_row = young ? slot_size * 2 / 3 : slot_size * 3 / 4 - 1;
    for( size_t i = slot_size * first_shadow_row * 4; i < rgba.size(); i += 4 ) {
        const int alpha = rgba[i + 3];
        const auto [low, high] = std::minmax( { rgba[i], rgba[i + 1], rgba[i + 2] } );
        // The sprite was blended onto a transparent slot, so compare RGB in
        // proportion to alpha. Allow one step for 8-bit blend rounding.
        if( alpha > 0 && alpha <= 220 && high * 255 <= 52 * alpha + 255 &&
            ( high - low ) * 255 <= 8 * alpha + 255 ) {
            std::fill_n( rgba.data() + i, 4, 0 );
            changed = true;
        }
    }
    if( changed ) {
        replace_slot( renderer, slot, rgba );
    }
}

bool paint_native_badge( int index, const SDL_Rect &slot, int inset = 2, int background = -1 )
{
    const texture *sprite = index < 0 ? nullptr : selected->get_tile( index );
    if( !sprite ) {
        return false;
    }
    const auto [fg_w, fg_h] = sprite->dimension();
    const texture *back = background >= 0 ? selected->get_tile( background ) : nullptr;
    const auto [bg_w, bg_h] = back ? back->dimension() : sprite->dimension();
    if( fg_w <= 0 || fg_h <= 0 || bg_w <= 0 || bg_h <= 0 ) {
        return false;
    }
    // Normal tile icons fit each layer into the same square. Preserve their
    // relative placement even when a pack mixes wide and tall source tiles.
    const bool mixed = back && ( fg_w != bg_w || fg_h != bg_h );
    const int width = mixed ? std::max( { fg_w, fg_h, bg_w, bg_h } ) : fg_w;
    const int height = mixed ? width : fg_h;
    SDL_Renderer *renderer = renderer_owner->get();
    SDL_Texture_Ptr native( SDL_CreateTexture( renderer, SDL_PIXELFORMAT_RGBA32,
                            SDL_TEXTUREACCESS_TARGET, width, height ) );
    if( !native ) {
        return false;
    }
    std::vector<Uint8> rgba( static_cast<size_t>( width ) * height * 4 );
    {
        saved_renderer_state saved( renderer );
        if( !SDL_SetRenderTarget( renderer, native.get() ) ) {
            return false;
        }
        SetLogicalRenderSize( renderer, 0, 0 );
        SDL_SetRenderScale( renderer, 1, 1 );
        SDL_SetRenderViewport( renderer, nullptr );
        SDL_SetRenderClipRect( renderer, nullptr );
        SDL_SetRenderDrawColor( renderer, 0, 0, 0, 0 );
        const SDL_Rect full{ 0, 0, width, height };
        // A badge may occupy only three source pixels, including a one-pixel
        // stroke. Crop at native resolution before downscaling that canvas.
        const auto draw = [&]( const texture & art, int w, int h ) {
            const int dest_w = mixed ? std::max( 1, width * w / std::max( w, h ) ) : width;
            const int dest_h = mixed ? std::max( 1, height * h / std::max( w, h ) ) : height;
            const SDL_Rect dest{ ( width - dest_w ) / 2, ( height - dest_h ) / 2, dest_w, dest_h };
            return art.render_copy_ex( *renderer_owner, &dest, 0, nullptr, SDL_FLIP_NONE ) == 0;
        };
        if( !SDL_RenderClear( renderer ) || ( back && !draw( *back, bg_w, bg_h ) ) ||
            !draw( *sprite, fg_w, fg_h ) ||
            ReadRenderPixels( renderer, &full, SDL_PIXELFORMAT_RGBA32, rgba.data(), width * 4 ) != 0 ) {
            return false;
        }
    }
    return paint_trimmed( renderer, slot, rgba.data(), width, height, false, nullptr, inset );
}

// Use the alpha mask already loaded for picking, without a GPU readback.
// Supply the tile for animated monsters to share one stable frame of reference.
SDL_Rect actor_bounds( const texture &current, const tile_type *animation = nullptr )
{
    if( animation ) {
        const auto it = monster_animation_bounds.find( animation );
        if( it != monster_animation_bounds.end() ) {
            return it->second;
        }
    }
    const auto [w, h] = current.dimension();
    int left = w, top = h, right = 0, bottom = 0;
    const auto include = [&]( const texture &art ) {
        if( art.dimension() != current.dimension() ) {
            return;
        }
        for( int y = 0; y < h; ++y ) {
            for( int x = 0; x < w; ++x ) {
                if( art.opaque( ( x + .5f ) / w, ( y + .5f ) / h ) ) {
                    left = std::min( left, x );
                    top = std::min( top, y );
                    right = std::max( right, x + 1 );
                    bottom = std::max( bottom, y + 1 );
                }
            }
        }
    };
    include( current );
    if( animation ) {
        for( const auto &frame : animation->fg ) {
            if( frame.weight > 0 && !frame.obj.empty() && frame.obj.front() >= 0 ) {
                const texture *art = selected->get_tile( frame.obj.front() );
                if( art && art != &current ) {
                    include( *art );
                }
            }
        }
    }
    const SDL_Rect bounds{ left, top, right - left, bottom - top };
    if( animation ) {
        monster_animation_bounds.emplace( animation, bounds );
    }
    return bounds;
}

int monster_foreground( const mtype &type )
{
    const auto &pair = cata_cursesport::colorpairs[type.color.to_color_pair_index()];
    return pair.FG + ( type.color.is_bold() ? 8 : 0 );
}

// Bake missing monster art into the same transparent atlas as other actors.
// The game's font handles UTF-8 even when the pack has no ASCII sheet.
bool paint_monster_symbol( const fp3d_snapshot::sprite &image, const SDL_Rect &slot )
{
    const mtype_id type( image.id );
    const bool known = type.is_valid() && !type->sym.empty() && type->sym != " ";
    const std::string text = known ? type->sym : "?";
    const int color = known ? monster_foreground( *type ) : 15;
    SDL_Renderer *renderer = renderer_owner->get();
    const bool game_font = renderer == get_sdl_renderer().get() && fontwidth > 0 && fontheight > 0;
    const int w = game_font ? std::max( 1, utf8_width( text ) ) * fontwidth : 8;
    const int h = game_font ? fontheight : 8;
    const float scale = ( slot_size - 12.f ) / ( std::max( w, h ) + 2 );
    const int x = std::lround( ( slot.x + slot.w * .5f ) / scale );
    const int y = std::lround( ( slot.y + slot.h * .5f ) / scale );
    SDL_SetRenderScale( renderer, scale, scale );
    bool drawn = true;
    if( game_font ) {
        draw_fp3d_overlay_text( text, point( x, y + h / 2 ), color );
    } else {
        // Standalone renderers have no game font or shared texture cache.
        SDL_SetRenderDrawColor( renderer, 255, 255, 255, 255 );
        const auto ch = UTF8_getch( text );
        drawn = SDL_RenderDebugText( renderer, x - 4, y - 4, ch >= 33 && ch < 127 ? text.c_str() : "?" );
    }
    SDL_SetRenderScale( renderer, 1, 1 );
    return drawn;
}

bool paint_sprite( const fp3d_snapshot::sprite &image, const SDL_Rect &slot,
                   bool frame_lock = false, unsigned loc_rand = 0,
                   std::optional<uv_rect> *body = nullptr, bool *symbol = nullptr )
{
    struct layer {
        const texture *source;
        float x, y, width, height;
    };
    std::vector<layer> layers;
    std::optional<size_t> body_layer;
    float min_x = 0;
    float min_y = 0;
    float max_x = std::max( 1, selected->get_tile_width() );
    float max_y = std::max( 1, selected->get_tile_height() );
    const auto add = [&]( const tile_type & tile, const std::string & seed,
                          std::optional<unsigned> art_roll = std::nullopt, bool body_base = false ) {
        // A locked frame reads the tileset's own weighted frame list with the
        // native tick offset, so every atlas slot holds one real 2D frame.
        // Only the body tile is frame-locked: equipment overlays are separate
        // tiles and keep their existing stable pick.
        const auto sprites = art_roll ? choose_sprites_at( tile, *art_roll ) :
                             choose_sprites( tile, seed );
        // These packs use a separate ground shadow behind the monster body.
        // Keep background-only art, overlays and other packs' coloured bases.
        const bool monster_shadow = image.kind == fp3d_snapshot::sprite_kind::monster &&
                                    layers.empty() && !( symbol && *symbol ) &&
                                    ( fp3d_models::undead() || fp3d_models::family() );
        const int background = ( image.kind == fp3d_snapshot::sprite_kind::held_item || monster_shadow ) &&
                               sprites.foreground >= 0 ? -1 : sprites.background;
        for( bool foreground : { false, true } ) {
            const int index = foreground ? sprites.foreground : background;
            const texture *source = index >= 0 ? selected->get_tile( index ) : nullptr;
            if( !source ) {
                continue;
            }
            const auto [width, height] = source->dimension();
            if( width <= 0 || height <= 0 ) {
                continue;
            }
            const float w = width * tile.pixelscale;
            const float h = height * tile.pixelscale;
            if( body_base && ( foreground || sprites.foreground < 0 ) ) {
                body_layer = layers.size();
            }
            layers.push_back( { source, static_cast<float>( tile.offset.x ),
                                static_cast<float>( tile.offset.y ), w, h } );
            min_x = std::min( min_x, static_cast<float>( tile.offset.x ) );
            min_y = std::min( min_y, static_cast<float>( tile.offset.y ) );
            max_x = std::max( max_x, tile.offset.x + w );
            max_y = std::max( max_y, tile.offset.y + h );
        }
    };
    const tile_type *base = resolve_sprite( *selected, image, season, symbol );
    if( !base ) {
        return false;
    }
    const std::optional<unsigned> art_roll = frame_lock ? std::optional<unsigned>( loc_rand ) :
            base->animated ? std::nullopt : image.monster_sprite_roll;
    add( *base, image.id, art_roll, body != nullptr );
    if( image.kind == fp3d_snapshot::sprite_kind::item && image.multiple_items ) {
        if( const tile_type *highlight = selected->find_tile_type( "highlight_item" ) ) {
            add( *highlight, "highlight_item" );
        }
    }
    for( const auto &overlay : image.overlays ) {
        if( const tile_type *tile = resolve_overlay( *selected, image.male, overlay.first,
                                    overlay.second ) ) {
            add( *tile, overlay.first + overlay.second );
        }
    }
    std::optional<uv_rect> monster_body;
    if( body && body_layer && image.kind == fp3d_snapshot::sprite_kind::monster ) {
        const auto &entry = layers[*body_layer];
        const float w = selected->get_tile_width();
        const float h = selected->get_tile_height();
        // Leave small animals on ordinary tiles at their authored size.
        if( w > 0 && h > 0 && ( entry.width > w || entry.height > h ) ) {
            const auto bounds = actor_bounds( *entry.source, base->animated ? base : nullptr );
            if( bounds.w > 0 && bounds.h > 0 ) {
                const float unit = base->pixelscale;
                min_x = entry.x + bounds.x * unit;
                min_y = entry.y + bounds.y * unit;
                max_x = min_x + bounds.w * unit;
                max_y = min_y + bounds.h * unit;
                // Long animals should not grow to several times their nominal
                // size. Cap width at 4/3 of the height budget without stretching.
                const float size = std::max( { h, max_y - min_y, .75f * ( max_x - min_x ) } );
                monster_body = uv_rect{ min_x, max_y - size, max_x, max_y };
                if( entry.y < 0 && entry.height + entry.y >= h &&
                    ( image.id == "mon_zombie_electric" || image.id == "mon_zombie_static" ||
                      image.id == "mon_zombie_brute_shocker" || image.id == "mon_zombie_nullfield" ||
                      image.id == "mon_skeleton_electric" ) ) {
                    // Animated arcs extend outside the body on all sides.
                    monster_body = uv_rect{ 0, 0, w, h };
                }
            }
        }
    }
    const float width = max_x - min_x;
    const float height = max_y - min_y;
    const float scale = std::min( ( slot_size - 4.0f ) / width, ( slot_size - 4.0f ) / height );
    const float origin_x = slot.x + ( slot_size - width * scale ) / 2 - min_x * scale;
    const float origin_y = slot.y + ( slot_size - height * scale ) / 2 - min_y * scale;
    if( monster_body ) {
        // Draw directly at atlas resolution. Clip the oversized source to
        // this slot so a neighbouring texture cannot be overwritten.
        const SDL_Rect clip{ slot.x + 2, slot.y + 2, slot_size - 4, slot_size - 4 };
        if( !SDL_SetRenderClipRect( renderer_owner->get(), &clip ) ) {
            return false;
        }
        *body = uv_rect{ ( origin_x + monster_body->left * scale ) / atlas_size,
                         ( origin_y + monster_body->top * scale ) / atlas_size,
                         ( origin_x + monster_body->right * scale ) / atlas_size,
                         ( origin_y + monster_body->bottom * scale ) / atlas_size };
    }
    bool painted = false;
    for( size_t i = 0; i < layers.size(); ++i ) {
        const layer &entry = layers[i];
        const SDL_Rect destination{ static_cast<int>( origin_x + entry.x * scale ),
                                    static_cast<int>( origin_y + entry.y * scale ),
                                    std::max( 1, static_cast<int>( entry.width * scale ) ),
                                    std::max( 1, static_cast<int>( entry.height * scale ) ) };
        if( body && body_layer == i && ( image.kind == fp3d_snapshot::sprite_kind::character ||
                                        image.kind == fp3d_snapshot::sprite_kind::held_item ) ) {
            const auto [w, h] = entry.source->dimension();
            const auto bounds = actor_bounds( *entry.source );
            if( bounds.w > 0 && bounds.h > 0 ) {
                const auto atlas_x = [&]( int x ) {
                    return ( destination.x + static_cast<float>( x ) * destination.w / w ) / atlas_size;
                };
                const auto atlas_y = [&]( int y ) {
                    return ( destination.y + static_cast<float>( y ) * destination.h / h ) / atlas_size;
                };
                *body = uv_rect{ atlas_x( bounds.x ), atlas_y( bounds.y ),
                                 atlas_x( bounds.x + bounds.w ), atlas_y( bounds.y + bounds.h ) };
            }
        }
        painted = entry.source->render_copy_ex( *renderer_owner, &destination, 0, nullptr,
                                                SDL_FLIP_NONE ) == 0 || painted;
    }
    if( monster_body ) {
        SDL_SetRenderClipRect( renderer_owner->get(), nullptr );
    }
    return painted;
}
} // namespace

std::string terrain_key( const fp3d_snapshot::cell &tile )
{
    if( tile.wood_wall_tile.first >= 0 ) {
        return "$wood:" + std::to_string( tile.wood_wall_tile.first ) + ":" +
               std::to_string( tile.wood_wall_tile.second ) + ":" + tile.terrain;
    }
    if( tile.ground_connections >= 0 ) {
        return "$ground:" + std::to_string( tile.ground_connections ) + ":" + tile.terrain;
    }
    return tile.roof_connections < 0 ? tile.terrain :
           "$roof:" + std::to_string( tile.roof_connections ) + ":" + tile.terrain;
}

sprite_choice choose_sprites( const tile_type &tile, const std::string &id )
{
    const unsigned seed = stable_seed( id );
    const auto *bg = tile.bg.pick( seed );
    const auto *fg = tile.fg.pick( seed );
    return { bg && !bg->empty() ? bg->front() : -1,
             fg && !fg->empty() ? fg->front() : -1 };
}

sprite_choice choose_sprites_at( const tile_type &tile, unsigned loc_rand )
{
    // Native cata_tiles::draw_tile_at passes `( ticks + seed ) % total_weight`
    // to the same weighted lists; the weights are frame durations in 17 ms
    // ticks. Nothing here re-reads an image or consumes gameplay RNG.
    const auto *bg = tile.bg.pick( loc_rand );
    const auto *fg = tile.fg.pick( loc_rand );
    return { bg && !bg->empty() ? bg->front() : -1,
             fg && !fg->empty() ? fg->front() : -1 };
}

const tile_type *resolve_terrain( const tileset &set, std::string id, season_type current_season,
                                  int subtile )
{
    if( id == "t_nether_basalt" && set.get_tileset_id() == "UNDEAD_PEOPLE_BASE" &&
        !set.find_tile_type( id ) ) {
        id = "t_rock_smooth";
    }
    // Native transition tiles can be only a top-down up/down marker. The mesh
    // supplies the slope; texture it with the corresponding physical surface.
    if( id.compare( 0, 7, "t_ramp_" ) == 0 ) {
        id = "t_pavement";
    } else if( id.compare( 0, 13, "t_earth_ramp_" ) == 0 ) {
        id = "t_dirt";
    } else if( id.compare( 0, 16, "t_sidewalk_ramp_" ) == 0 ) {
        id = "t_sidewalk";
    } else if( id.find( "stairs" ) != std::string::npos && ter_str_id( id ).is_valid() ) {
        if( id.compare( 0, 7, "t_wood_" ) == 0 ) {
            id = "t_floor";
        } else if( id.compare( 0, 12, "t_vitrified_" ) == 0 ) {
            id = "t_vitrified_floor";
        } else {
            id = "t_concrete";
        }
    }
    for( int jumps = 0; jumps < 10 && !id.empty(); ++jumps ) {
        if( auto tile = set.find_tile_type_by_season( id, current_season ) ) {
            if( subtile >= 0 ) {
                if( auto connected = set.find_connected_tile( *tile, subtile, current_season ) ) {
                    return &connected->tile();
                }
            }
            return &tile->tile();
        }
        const ter_str_id definition( id );
        if( !definition.is_valid() ) {
            return nullptr;
        }
        id = definition->looks_like;
    }
    return nullptr;
}

const tile_type *resolve_sprite( const tileset &set, const fp3d_snapshot::sprite &image,
                                 season_type current_season, bool *symbol_art )
{
    if( symbol_art ) {
        *symbol_art = false;
    }
    std::string id = image.id;
    for( int jumps = 0; jumps < 10 && !id.empty(); ++jumps ) {
        if( !image.variant.empty() ) {
            if( auto tile = set.find_tile_type_by_season( id + "_var_" + image.variant, current_season ) ) {
                return &tile->tile();
            }
        }
        if( auto tile = set.find_tile_type_by_season( id, current_season ) ) {
            return &tile->tile();
        }
        if( image.kind == fp3d_snapshot::sprite_kind::monster ) {
            const mtype_id type( id );
            id = type.is_valid() ? type->looks_like : "";
        } else if( image.kind == fp3d_snapshot::sprite_kind::item ||
                   image.kind == fp3d_snapshot::sprite_kind::held_item ) {
            if( id.compare( 0, 7, "corpse_" ) == 0 ) {
                id = "corpse";
            } else {
                id = item::type_is_defined( itype_id( id ) ) ?
                     item::find_type( itype_id( id ) )->looks_like.str() : "";
            }
        } else {
            id.clear();
        }
    }
    if( image.kind != fp3d_snapshot::sprite_kind::monster ) {
        return nullptr;
    }

    // Prefer the pack's own font after exhausting real artwork and aliases.
    // Missing glyphs are drawn with the game font instead of generic art.
    if( symbol_art ) {
        *symbol_art = true;
    }
    const mtype_id original( image.id );
    if( original.is_valid() ) {
        const uint32_t symbol = UTF8_getch( original->sym );
        if( symbol != 0 && symbol < 256 ) {
            const int foreground = monster_foreground( *original );
            const auto ascii = [&]( int color ) {
                const std::string id{ 'A', 'S', 'C', 'I', 'I', '_', static_cast<char>( symbol ),
                                      static_cast<char>( color ), static_cast<char>( -1 ) };
                return set.find_tile_type( id );
            };
            if( const tile_type *tile = ascii( foreground ) ) {
                return tile;
            }
            if( const tile_type *tile = ascii( -1 ) ) {
                return tile;
            }
        }
    }
    return nullptr;
}

const tile_type *resolve_vegetation( const tileset &set, std::string id,
                                     season_type current_season, const face_recipe **undead )
{
    if( id == "t_tree_burnt" && !set.find_tile_type_by_season( id, current_season ) ) {
        id = "t_tree_dead";
    }
    if( id == "t_fungus_colony" && !set.find_tile_type_by_season( id, current_season ) ) {
        id = "f_fungal_clump";
    }
    // Prefer native transparent foregrounds. The UDP grass tiles include a
    // full square of soil, so use the crop stems for missing bamboo stages.
    if( id.compare( 0, 8, "t_bamboo" ) == 0 && !set.find_tile_type_by_season( id, current_season ) ) {
        id = id == "t_bamboo" || id == "t_bamboo_harvested" ? "f_plant_seedling" : "f_plant_mature";
    }
    if( id == "t_tree_apple_vitrified" && !set.find_tile_type_by_season( id, current_season ) ) {
        id = "t_tree_apple";
    }
    if( id == "t_vitrified_bush" && !set.find_tile_type_by_season( id, current_season ) ) {
        id = "t_shrub";
    }
    if( id == "f_mutant_tree_sprout" && !set.find_tile_type_by_season( id, current_season ) ) {
        id = "f_plant_seedling";
    }
    if( ( id == "f_mutant_tree_adult" || id == "f_mutant_tree_sapling" ) &&
        !set.find_tile_type_by_season( id, current_season ) ) {
        id = id == "f_mutant_tree_adult" ? "t_tree" : "t_tree_young";
    }
    if( id == "f_vine_up" && !set.find_tile_type_by_season( id, current_season ) ) { id = "t_shrub"; }
    if( id == "f_plant_unharvested_overgrown" && !set.find_tile_type_by_season( id, current_season ) ) { id = "f_plant_harvest"; }
    if( id == "f_dirtmound_shallow_seedling" && !set.find_tile_type_by_season( id, current_season ) ) { id = "f_plant_seedling"; }
    if( id == "f_dirtmound_shallow_mature" && !set.find_tile_type_by_season( id, current_season ) ) { id = "f_plant_mature"; }
    if( id == "f_dirtmound_shallow_harvest" && !set.find_tile_type_by_season( id, current_season ) ) { id = "f_plant_harvest"; }
    if( id == "f_dirtmound_pile_seedling" && !set.find_tile_type_by_season( id, current_season ) ) { id = "f_plant_seedling"; }
    if( id == "f_dirtmound_pile_mature" && !set.find_tile_type_by_season( id, current_season ) ) { id = "f_plant_mature"; }
    if( id == "f_dirtmound_pile_harvest" && !set.find_tile_type_by_season( id, current_season ) ) { id = "f_plant_harvest"; }
    if( id.compare( 0, 2, "f_" ) != 0 ) {
        return resolve_terrain( set, std::move( id ), current_season );
    }
    for( int jumps = 0; jumps < 10 && !id.empty(); ++jumps ) {
        if( auto tile = set.find_tile_type_by_season( id, current_season ) ) {
            if( undead ) {
                *undead = undead_faces( tile->id() );
            }
            return &tile->tile();
        }
        const furn_str_id definition( id );
        if( !definition.is_valid() ) {
            break;
        }
        id = definition->looks_like;
    }
    return nullptr;
}

const tile_type *resolve_vegetation( const tileset &set, std::string id, season_type current_season )
{
    return resolve_vegetation( set, std::move( id ), current_season, nullptr );
}

const tile_type *resolve_overlay( const tileset &set, bool male, const std::string &overlay,
                                  const std::string &variant )
{
    std::string id = overlay;
    std::string type;
    if( id.compare( 0, 5, "worn_" ) == 0 ) {
        type = "worn_";
        id.erase( 0, 5 );
    } else if( id.compare( 0, 8, "wielded_" ) == 0 ) {
        type = "wielded_";
        id.erase( 0, 8 );
    }
    const std::string gender = male ? "overlay_male_" : "overlay_female_";
    if( !variant.empty() ) {
        std::string variant_id = id;
        for( int attempt = 0; attempt < 2; ++attempt ) {
            for( const std::string &prefix : {
                     gender, std::string( "overlay_" )
                 } ) {
                if( const tile_type *tile = set.find_tile_type( prefix + type + variant_id + "_var_" + variant ) ) {
                    return tile;
                }
            }
            if( variant_id.compare( 0, 16, "mutation_active_" ) != 0 ) {
                break;
            }
            variant_id = "mutation_" + variant_id.substr( 16 );
        }
    }
    for( int jumps = 0; jumps < 10 && !id.empty(); ++jumps ) {
        for( const std::string &prefix : {
                 gender, std::string( "overlay_" )
             } ) {
            if( const tile_type *tile = set.find_tile_type( prefix + type + id ) ) {
                return tile;
            }
        }
        if( id.compare( 0, 16, "mutation_active_" ) == 0 ) {
            id = "mutation_" + id.substr( 16 );
        } else {
            id = item::type_is_defined( itype_id( id ) ) ?
                 item::find_type( itype_id( id ) )->looks_like.str() : "";
        }
    }
    return nullptr;
}

int monster_fall_profile( const std::string &id, const tileset *pack )
{
    if( !pack ) {
        pack = selected.get();
    }
    std::string key = id;
    for( int jump = 0; pack && !key.empty() && jump < 10; ++jump ) {
        if( pack->find_tile_type_by_season( key, season ) ) {
            const int profile = fp3d_creature_walk::is_ultica( pack->get_tileset_id() ) ?
                                fp3d_creature_walk::ultica_species( key ) :
                                fp3d_creature_walk::movement_profile( key );
            return profile ? profile : -1;
        }
        const mtype_id type( key );
        key = type.is_valid() ? type->looks_like : "";
    }
    return -1;
}

bool supports_monster_falls()
{
    return selected && fp3d_creature_walk::supports_falls( selected->get_tileset_id() );
}

int monster_fall_profile( const fp3d_snapshot::sprite &image, unsigned frame_roll )
{
    const int profile = monster_fall_profile( image.id );
    if( profile < fp3d_creature_walk::first_ultica ) {
        return profile;
    }
    const tile_type *tile = resolve_sprite( *selected, image, season );
    if( !tile ) {
        return -1;
    }
    const sprite_choice art = tile->animated ? choose_sprites_at( *tile, frame_roll ) :
                              image.monster_sprite_roll ?
                              choose_sprites_at( *tile, *image.monster_sprite_roll ) :
                              choose_sprites( *tile, image.id );
    return fp3d_creature_walk::fall_art( selected, profile, art.foreground );
}

static unsigned sprite_slot( const uv_rect &uv );

bool supports_attack_cues()
{
    return selected && fp3d_creature_attack::supports( selected->get_tileset_id() );
}

bool native_evolution_pair( const std::string &from, const std::string &to )
{
    if( !supports_attack_cues() || from == to || from == "unknown_monster" || to == "unknown_monster" ) {
        return false;
    }
    const auto *a = selected->find_tile_type( from );
    const auto *b = selected->find_tile_type( to );
    return a && b && !a->fg.empty() && !b->fg.empty();
}

int attack_variant( const fp3d_snapshot::sprite &image, unsigned frame_roll, const uv_rect &uv )
{
    if( !selected || !fp3d_creature_attack::supports( selected->get_tileset_id() ) ||
        image.kind != fp3d_snapshot::sprite_kind::monster || image.id == "unknown_monster" ) {
        return 0;
    }
    const auto &pack = selected->get_tileset_id();
    if( pack == "UNDEAD_PEOPLE_BASE" && image.id == "mon_zombie" &&
        image.attack_frame <= realtime::monster_attack::zombie_last ) {
        if( const int rig = zombie_walk_variant( image ) ) {
            return rig;
        }
    }
    const tile_type *tile = resolve_sprite( *selected, image, season );
    if( !tile ) {
        return 0;
    }
    const auto art = tile->animated ? choose_sprites_at( *tile, frame_roll ) :
                     image.monster_sprite_roll ? choose_sprites_at( *tile, *image.monster_sprite_roll ) :
                     choose_sprites( *tile, image.id );
    if( art.foreground < 0 ) {
        return 0;
    }
    if( realtime::evolution::layer( image.attack_frame ) && image.monster_sprite_roll &&
        image.evolution.from != image.id ) {
        const auto *from = selected->find_tile_type( image.evolution.from );
        if( from && !from->animated &&
            choose_sprites_at( *from, *image.monster_sprite_roll ).foreground == art.foreground ) {
            return 0;
        }
    }
    namespace attack = fp3d_creature_attack;
    const int native = attack::art( selected, art.foreground, attack::species_for( pack, image.id ),
                                    image.attack_frame );
    if( native >= 0 ) {
        return native;
    }
    // The GPU already holds the exact alpha of the painted slot. Use that
    // for small, isometric and oversize cells instead of assuming a 32px tile.
    const unsigned slot = sprite_slot( uv );
    const auto mask = sprite_alpha_masks.find( slot );
    if( mask == sprite_alpha_masks.end() ) {
        return native;
    }
    const int key = attack::atlas_key( slot );
    auto &cells = attack::thread_images().cells;
    auto it = cells.find( key );
    if( it == cells.end() ) {
        const auto &source = cells.at( native );
        const auto &alpha = mask->second;
        auto slot_mask = attack::trace( alpha.width, alpha.height, source.rig,
        [&]( int x, int y ) {
            return alpha.opaque( x, y );
        } );
        // Match the original skin before resizing, cropping or removing the shadow.
        slot_mask.joints = source.joints;
        it = cells.emplace( key, std::move( slot_mask ) ).first;
    }
    return it->second.visible() ? key : 0;
}

int zombie_walk_variant( const fp3d_snapshot::sprite &image )
{
    if( image.kind != fp3d_snapshot::sprite_kind::monster ||
        !image.monster_sprite_roll || !selected ) {
        return 0;
    }
    // Never animate a looks_like, ASCII or unknown-monster substitute.
    const tile_type *direct = selected->find_tile_type( image.id );
    if( !direct || direct->fg.empty() ) {
        return 0;
    }
    if( fp3d_creature_walk::uses_silhouette( selected->get_tileset_id(), image.id ) ) {
        const tile_type *tile = resolve_sprite( *selected, image, season );
        if( !tile || tile->animated ) {
            return 0;
        }
        const int species = fp3d_creature_walk::ultica_species( image.id );
        const sprite_choice art = choose_sprites_at( *tile, *image.monster_sprite_roll );
        return fp3d_creature_walk::ultica_art( selected, species, art.foreground );
    }
    if( selected->get_tileset_id() != "UNDEAD_PEOPLE_BASE" ) {
        return 0;
    }
    const int profile = fp3d_creature_walk::movement_profile( image.id );
    if( profile != 1 ) {
        return profile;
    }
    const tile_type *tile = resolve_sprite( *selected, image, season );
    if( !tile || tile->animated || tile->fg.size() != 35 ) {
        return 0;
    }
    const auto *art = tile->fg.pick( *image.monster_sprite_roll );
    int variant = 0;
    for( const auto &entry : tile->fg ) {
        ++variant;
        if( &entry.obj == art ) {
            return variant;
        }
    }
    return 0;
}

std::string sprite_key( const fp3d_snapshot::sprite &image )
{
    std::string key = "$sprite:" + std::to_string( static_cast<int>( image.kind ) ) +
                      ( image.male ? "m" : "f" );
    const auto append = [&]( const std::string & part ) {
        key += std::to_string( part.size() ) + ":" + part;
    };
    append( image.id );
    append( image.variant );
    if( selected && image.monster_sprite_roll ) {
        auto cached = monster_variant_tiles.find( key );
        if( cached == monster_variant_tiles.end() ) {
            const tile_type *tile = resolve_sprite( *selected, image, season );
            if( tile && ( tile->animated || ( tile->fg.size() <= 1 && tile->bg.size() <= 1 ) ) ) {
                tile = nullptr;
            }
            cached = monster_variant_tiles.emplace( key, tile ).first;
        }
        if( const tile_type *tile = cached->second ) {
            // Key by actual artwork, not unique actor or roll: a horde only
            // needs one atlas slot for each distinct pair of native layers.
            const sprite_choice art = choose_sprites_at( *tile, *image.monster_sprite_roll );
            append( std::to_string( art.background ) );
            append( std::to_string( art.foreground ) );
        }
    }
    if( image.kind == fp3d_snapshot::sprite_kind::character && image.is_avatar ) {
        append( "avatar" );
    }
    if( image.kind == fp3d_snapshot::sprite_kind::field ) {
        append( std::to_string( image.field_intensity ) );
    }
    if( image.kind == fp3d_snapshot::sprite_kind::item && image.multiple_items ) {
        append( "highlight_item" );
    }
    for( const auto &overlay : image.overlays ) {
        append( overlay.first );
        append( overlay.second );
    }
    return key;
}

void set_tileset( std::shared_ptr<const tileset> set, const SDL_Renderer_Ptr &renderer )
{
    ++material_revision;
    // Called only after the native loader finishes, including forced reloads.
    atlas.reset();
    clear_slots();
    vehicle_colors.clear();
    selected = std::move( set );
    fp3d_models::active.store( fp3d_models::identify( selected->get_tileset_id() ) );
    renderer_owner = &renderer;
    failed = false;
    DebugLog( D_INFO, D_MAIN ) << "fp3d: material source=" << selected->get_tileset_id()
                               << "; invalidated atlas";
}

SDL_Texture_Ptr character_icon( const Character &character )
{
    if( !tilecontext || !renderer_owner || !*renderer_owner ) {
        return {};
    }
    constexpr int size = 192;
    SDL_Renderer *renderer = renderer_owner->get();
    SDL_Texture_Ptr icon( SDL_CreateTexture( renderer, SDL_PIXELFORMAT_RGBA32,
                          SDL_TEXTUREACCESS_TARGET, size, size ) );
    if( !icon ) {
        return {};
    }
    saved_renderer_state saved( renderer );
    if( !SDL_SetRenderTarget( renderer, icon.get() ) ) {
        return {};
    }
    SetLogicalRenderSize( renderer, 0, 0 );
    SDL_SetRenderScale( renderer, 1, 1 );
    SDL_SetRenderViewport( renderer, nullptr );
    SDL_SetRenderClipRect( renderer, nullptr );
    SDL_SetRenderDrawColor( renderer, 0, 0, 0, 0 );
    if( !SDL_RenderClear( renderer ) ||
        !tilecontext->draw_character_preview( character, SDL_Rect{ 0, 0, size, size }, {} ) ) {
        return {};
    }
    SDL_SetTextureBlendMode( icon.get(), SDL_BLENDMODE_BLEND );
    SDL_SetTextureScaleMode( icon.get(), SDL_SCALEMODE_NEAREST );
    return icon;
}

static SDL_Texture_Ptr render_item_icon( const fp3d_snapshot::sprite &image, bool placeholder,
        std::optional<uv_rect> *bounds )
{
    if( !selected || !renderer_owner || !*renderer_owner ) {
        return {};
    }
    SDL_Renderer *renderer = renderer_owner->get();
    saved_renderer_state saved( renderer );
    SDL_Texture_Ptr icon( SDL_CreateTexture( renderer, SDL_PIXELFORMAT_RGBA32,
                          SDL_TEXTUREACCESS_TARGET, slot_size, slot_size ) );
    if( !icon || !SDL_SetRenderTarget( renderer, icon.get() ) ) {
        return {};
    }
    SetLogicalRenderSize( renderer, 0, 0 );
    SDL_SetRenderScale( renderer, 1, 1 );
    SDL_SetRenderViewport( renderer, nullptr );
    SDL_SetRenderClipRect( renderer, nullptr );
    SDL_SetRenderDrawColor( renderer, 0, 0, 0, 0 );
    SDL_RenderClear( renderer );
    if( !paint_sprite( image, SDL_Rect{ 0, 0, slot_size, slot_size }, false, 0, bounds ) ) {
        if( !placeholder ) {
            return {};
        }
        SDL_SetRenderDrawColor( renderer, 150, 155, 165, 255 );
        const SDL_Rect rect{ 16, 16, 32, 32 };
        RenderFillRectPixels( renderer, &rect );
    }
    SDL_SetTextureBlendMode( icon.get(), SDL_BLENDMODE_BLEND );
    SDL_FlushRenderer( renderer );
    return icon;
}

SDL_Texture_Ptr item_icon( const fp3d_snapshot::sprite &image, bool placeholder )
{
    return render_item_icon( image, placeholder, nullptr );
}

gun_bench_image bench_icon( const std::string &id, const std::string &variant )
{
    fp3d_snapshot::sprite image;
    image.kind = fp3d_snapshot::sprite_kind::held_item;
    image.id = id;
    image.variant = variant;
    gun_bench_image result;
    std::optional<uv_rect> bounds;
    result.art = render_item_icon( image, false, &bounds );
    if( bounds ) {
        constexpr float factor = static_cast<float>( atlas_size ) / slot_size;
        result.first = { bounds->left * factor, bounds->top * factor };
        result.last = { bounds->right * factor, bounds->bottom * factor };
    }
    return result;
}

static SDL_Texture_Ptr make_icon( const tile_type *tile, const std::string &name,
                                  bool vehicle_tile = false, bool fit_effect = false );

SDL_Texture_Ptr tileset_icon( const std::string &id )
{
    if( !selected || !renderer_owner || !*renderer_owner || id.empty() ) {
        return {};
    }
    // Native overmap IDs can carry the om# namespace prefix. Preserve the
    // actual ID from the map loader, rather than inventing terrain artwork.
    const std::string name = id.rfind( "om#", 0 ) == 0 ? id.substr( 3 ) : id;
    const tile_type *tile = nullptr;
    if( auto found = selected->find_tile_type_by_season( name, season ) ) {
        tile = &found->tile();
    } else if( auto found = selected->find_tile_type_by_season( "overmap_terrain_" + name,
                          season ) ) {
        tile = &found->tile();
    }
    return make_icon( tile, name );
}

SDL_Texture_Ptr hud_effect_icon( const std::string &id )
{
    if( !selected || !renderer_owner || !*renderer_owner ) {
        return {};
    }
    auto found = selected->find_tile_type_by_season( id, season );
    if( !found ) {
        return {};
    }
    return make_icon( &found->tile(), id, false, true );
}

static SDL_Texture_Ptr make_icon( const tile_type *tile, const std::string &name,
                                  bool vehicle_tile, bool fit_effect )
{
    if( !tile ) {
        return {};
    }
    SDL_Renderer *renderer = renderer_owner->get();
    saved_renderer_state saved( renderer );
    SDL_Texture_Ptr icon( SDL_CreateTexture( renderer, SDL_PIXELFORMAT_RGBA32,
                          SDL_TEXTUREACCESS_TARGET, slot_size, slot_size ) );
    if( !icon || !SDL_SetRenderTarget( renderer, icon.get() ) ) {
        return {};
    }
    SetLogicalRenderSize( renderer, 0, 0 );
    SDL_SetRenderScale( renderer, 1, 1 );
    SDL_SetRenderViewport( renderer, nullptr );
    SDL_SetRenderClipRect( renderer, nullptr );
    SDL_SetRenderDrawColor( renderer, 0, 0, 0, 0 );
    SDL_RenderClear( renderer );
    const auto sprites = choose_sprites( *tile, name );
    const SDL_Rect dest{ 0, 0, slot_size, slot_size };
    const auto layer = [&]( int index ) {
        if( !vehicle_tile ) {
            return paint( index, dest );
        }
        // Adjacent mounts must meet at native tile boundaries. Oversized art
        // (e.g. a 32x64 sprite with y offset -32) is clipped to its footprint.
        const texture *sprite = index < 0 ? nullptr : selected->get_tile( index );
        if( !sprite ) {
            return false;
        }
        const auto [w, h] = sprite->dimension();
        const float sx = static_cast<float>( slot_size ) / std::max( 1, selected->get_tile_width() );
        const float sy = static_cast<float>( slot_size ) / std::max( 1, selected->get_tile_height() );
        const SDL_Rect rect{ static_cast<int>( tile->offset.x * sx ),
                             static_cast<int>( tile->offset.y * sy ),
                             static_cast<int>( w * tile->pixelscale * sx ),
                             static_cast<int>( h * tile->pixelscale * sy ) };
        return paint( index, rect, nullptr, 0, true );
    };
    const bool fitted = fit_effect && ( sprites.foreground >= 0 ?
                                        paint_native_badge( sprites.foreground, dest, 0, sprites.background ) :
                                        paint_native_badge( sprites.background, dest, 0 ) );
    if( !fitted ) {
        const bool painted_bg = layer( sprites.background );
        const bool painted_fg = layer( sprites.foreground );
        if( !painted_bg && !painted_fg ) {
            return {};
        }
    } else {
        SDL_SetTextureScaleMode( icon.get(), SDL_SCALEMODE_NEAREST );
    }
    SDL_SetTextureBlendMode( icon.get(), SDL_BLENDMODE_BLEND );
    SDL_FlushRenderer( renderer );
    return icon;
}

std::string vehicle_key( const fp3d_vehicle::part_view &part )
{
    return "$vehicle:" + part.id + ( part.variant.empty() ? "" : "#" + part.variant ) +
           ( part.open ? ":open" : part.broken ? ":broken" : "" );
}

static std::optional<tile_lookup_res> resolve_vehicle_art( const fp3d_vehicle::part_view &part )
{
    std::string name = part.id;
    const auto find = [&]( const std::string &id, const std::string &separator ) {
        std::string variant = part.variant;
        while( !variant.empty() ) {
            if( auto found = selected->find_tile_type_by_season( id + separator + variant, season ) ) {
                return found;
            }
            const auto split = variant.rfind( '_' );
            // The native furniture fallback tries only the full variant.
            if( split == std::string::npos || separator == "_var_" ) {
                break;
            }
            variant.resize( split );
        }
        return selected->find_tile_type_by_season( id, season );
    };
    const auto apply_state = [&]( std::optional<tile_lookup_res> found ) {
        const std::string state = part.open ? "open" : part.broken ? "broken" : "";
        if( found && !state.empty() && found->tile().multitile ) {
            const auto &subtiles = found->tile().available_subtiles;
            if( std::find( subtiles.begin(), subtiles.end(), state ) != subtiles.end() ) {
                const auto &resolved = found->id();
                const auto suffix = resolved.find( "_season_" );
                if( auto tile = selected->find_tile_type_by_season( resolved + "_" + state, season ) ) {
                    return tile;
                }
                if( auto tile = selected->find_tile_type_by_season(
                                    resolved.substr( 0, suffix ) + "_" + state, season ) ) {
                    return tile;
                }
            }
        }
        return found;
    };
    std::unordered_set<std::string> visited;
    std::vector<std::string> fallbacks;
    for( int jumps = 0; jumps < 10 && !name.empty() && visited.insert( name ).second; ++jumps ) {
        if( auto found = find( "vp_" + name, "_" ) ) {
            return apply_state( found );
        }
        const vpart_id definition( name );
        name = definition.is_valid() ? definition->looks_like : jumps == 0 ? part.looks_like : "";
        if( !name.empty() ) {
            fallbacks.push_back( name );
        }
    }
    for( auto it = fallbacks.rbegin(); it != fallbacks.rend(); ++it ) {
        if( auto found = find( *it, "_" ) ) {
            return apply_state( found );
        }
        if( auto found = find( *it, "_var_" ) ) {
            return apply_state( found );
        }
        name = *it;
        for( int jumps = 0; jumps < 10 && !name.empty(); ++jumps ) {
            const furn_str_id furniture( name );
            name = furniture.is_valid() ? furniture->looks_like : "";
            if( auto found = selected->find_tile_type_by_season( name, season ) ) {
                return apply_state( found );
            }
        }
    }
    return std::nullopt;
}

SDL_Texture_Ptr vehicle_icon( const fp3d_vehicle::part_view &part )
{
    if( selected && renderer_owner && *renderer_owner ) {
        if( auto tile = resolve_vehicle_art( part ) ) {
            return make_icon( &tile->tile(), tile->id(), true );
        }
    }
    return {};
}

std::string ground_field_key( const fp3d_snapshot::ground_field &field )
{
    return "$field:" + field.id + "#" + std::to_string( field.intensity ) +
           ":" + std::to_string( field.connections );
}

const tile_type *resolve_ground_field( const tileset &set,
                                      const fp3d_snapshot::ground_field &field,
                                      season_type season, int &rotation )
{
    static const std::array<const char *, 16> subtiles{
        "unconnected", "end_piece", "end_piece", "corner",
        "end_piece", "corner", "edge", "t_connection",
        "end_piece", "edge", "corner", "t_connection",
        "corner", "t_connection", "t_connection", "center" };
    static const std::array<int, 16> rotations{ 0, 0, 1, 0, 3, 3, 1, 0,
                                               2, 0, 1, 1, 2, 3, 2, 0 };
    rotation = 0;
    std::string name = field.id;
    std::unordered_set<std::string> visited;
    for( int tries = 0; tries < 10 && !name.empty() && visited.insert( name ).second;
         ++tries ) {
        for( const auto &candidate : { name + "_int" + std::to_string( field.intensity ), name } ) {
            if( auto found = set.find_tile_type_by_season( candidate, season ) ) {
                const tile_type &base = found->tile();
                const int mask = field.connections & 15;
                const std::string subtile = subtiles[mask];
                if( base.multitile && std::find( base.available_subtiles.begin(),
                                               base.available_subtiles.end(), subtile ) != base.available_subtiles.end() ) {
                    if( auto connected = set.find_tile_type_by_season( candidate + "_" + subtile, season ) ) {
                        rotation = connected->tile().rotates ? rotations[mask] : 0;
                        return &connected->tile();
                    }
                }
                return &base;
            }
        }
        const field_type_str_id definition( name );
        name = definition.is_valid() ? definition->looks_like : "";
    }
    return nullptr;
}

namespace
{
struct field_frame_source {
    std::string key;
    int sprite;
    int ticks;
};

std::vector<field_frame_source> field_frame_sources( const fp3d_snapshot::sprite &image )
{
    int rotation = 0;
    const tile_type *tile = selected ? resolve_ground_field( *selected,
                            { image.id, image.field_intensity }, season, rotation ) : nullptr;
    if( !tile ) {
        return {};
    }
    const std::string key = sprite_key( image );
    const auto &layer = tile->fg.get_weight() > 0 ? tile->fg : tile->bg;
    std::vector<field_frame_source> frames;
    if( tile->animated ) {
        for( const auto &frame : layer ) {
            if( !frame.obj.empty() && frame.obj.front() >= 0 && frame.weight > 0 ) {
                frames.push_back( { key + ":" + std::to_string( frames.size() ),
                                    frame.obj.front(), frame.weight } );
            }
        }
    } else if( const auto *frame = layer.pick( stable_seed( image.id ) );
               frame && !frame->empty() && frame->front() >= 0 ) {
        frames.push_back( { key, frame->front(), 1 } );
    }
    return frames;
}
} // namespace

static std::vector<field_frame> resolve_field_animation( const fp3d_snapshot::sprite &image,
        std::optional<uv_rect> ( *resolve )( const std::string & ) )
{
    std::vector<field_frame> result;
    for( const auto &frame : field_frame_sources( image ) ) {
        result.push_back( { frame.ticks, resolve( frame.key ) } );
    }
    return result;
}


std::vector<field_frame> field_animation_gpu( const fp3d_snapshot::sprite &image )
{
    return resolve_field_animation( image, lookup_gpu );
}

namespace
{
struct sprite_frame_source {
    std::string key;
    unsigned loc_rand; // native tick offset that selects this frame
    int ticks;
};

// Enumerate one sprite's frames exactly as the selected tileset stores them.
// The 2D renderer reads the same weighted lists, where a frame's weight is how
// many 17 ms ticks it stays on screen. Packs without frame art keep the single
// existing static key, so their atlas and appearance are unchanged.
std::vector<sprite_frame_source> sprite_frame_sources( const fp3d_snapshot::sprite &image )
{
    std::vector<sprite_frame_source> frames;
    if( !selected ) {
        return frames;
    }
    const tile_type *tile = resolve_sprite( *selected, image, season );
    const std::string key = sprite_key( image );
    if( tile && tile->animated ) {
        unsigned tick = 0;
        for( const auto &frame : tile->fg ) {
            if( frame.obj.empty() || frame.obj.front() < 0 || frame.weight <= 0 ) {
                continue;
            }
            frames.push_back( { key + ":" + std::to_string( frames.size() ), tick,
                                static_cast<int>( frame.weight ) } );
            tick += static_cast<unsigned>( frame.weight );
        }
    }
    if( frames.size() < 2 ) {
        frames.clear();
        frames.push_back( { key, 0, 1 } );
    }
    return frames;
}

// One cached, owned copy of those frames per sprite key. The atlas build and
// every drawn frame both read it, so a visible creature never re-runs tileset
// lookups per frame.
const sprite_animation &animation_for( const fp3d_snapshot::sprite &image )
{
    const std::string key = sprite_key( image );
    auto entry = sprite_animations.find( key );
    if( entry != sprite_animations.end() ) {
        return entry->second;
    }
    if( sprite_animations.size() > 8192 ) {
        // Bound the cache on long sessions; every entry rebuilds cheaply.
        sprite_animations.clear();
    }
    sprite_animation animation;
    for( const auto &frame : sprite_frame_sources( image ) ) {
        animation.frames.push_back( { frame.key, frame.loc_rand, frame.ticks } );
        animation.total_ticks += std::max( 0, frame.ticks );
    }
    if( animation.frames.empty() ) {
        animation.frames.push_back( { key, 0, 1 } );
        animation.total_ticks = 1;
    }
    return sprite_animations.emplace( key, std::move( animation ) ).first->second;
}
} // namespace

std::vector<field_frame> sprite_animation_gpu( const fp3d_snapshot::sprite &image )
{
    std::vector<field_frame> result;
    for( const auto &frame : animation_for( image ).frames ) {
        result.push_back( { frame.ticks, lookup_gpu( frame.key ) } );
    }
    return result;
}

std::optional<uv_rect> sprite_frame_uv( const fp3d_snapshot::sprite &image,
                                       std::int64_t now_ms, unsigned phase, unsigned *frame_roll )
{
    const sprite_animation &animation = animation_for( image );
    if( animation.total_ticks <= 0 ) {
        return std::nullopt;
    }
    // cata_tiles advances one frame per 17 ms of wall clock (about 60 fps of
    // animation) and offsets every tile by its own hash so a crowd does not
    // pulse in lockstep. Using the clock instead of the frame index keeps the
    // 3D view identical at any render frame rate.
    unsigned tick = static_cast<unsigned>( ( now_ms / 17 + static_cast<std::int64_t>( phase ) ) %
                                          animation.total_ticks );
    for( const auto &frame : animation.frames ) {
        const unsigned duration = static_cast<unsigned>( std::max( 0, frame.ticks ) );
        if( tick < duration ) {
            if( auto uv = lookup_gpu( frame.key ) ) {
                if( frame_roll ) {
                    *frame_roll = frame.loc_rand;
                }
                return uv;
            }
            break;
        }
        tick -= duration;
    }
    if( frame_roll ) {
        *frame_roll = animation.frames.front().loc_rand;
    }
    // A reclaimed frame slot must still show the creature rather than a purple
    // billboard: fall back to the sprite's own resident or first-frame art.
    if( auto uv = lookup_gpu( sprite_key( image ) ) ) {
        return uv;
    }
    return lookup_gpu( animation.frames.front().key );
}

static unsigned sprite_slot( const uv_rect &uv )
{
    return static_cast<int>( uv.top * atlas_size ) / slot_size * slots_per_row +
           static_cast<int>( uv.left * atlas_size ) / slot_size;
}

float sprite_aspect( const std::optional<uv_rect> &uv )
{
    if( uv && !fitted_sprite_aspects.empty() ) {
        const auto found = fitted_sprite_aspects.find( sprite_slot( *uv ) );
        if( found != fitted_sprite_aspects.end() ) {
            return found->second;
        }
    }
    return 1.f;
}

sprite_quad sprite_billboard( const fp3d_snapshot::sprite &image, const std::optional<uv_rect> &uv )
{
    const float height = image.height * image.display_scale;
    const float top = height - fp3d_geometry::billboard_lift;
    if( uv && image.kind == fp3d_snapshot::sprite_kind::monster && symbol_slots[sprite_slot( *uv )] ) {
        return { -height * .5f, height * .5f, 0.f, top, true };
    }
    if( uv && !actor_body_bounds.empty() ) {
        const auto found = actor_body_bounds.find( sprite_slot( *uv ) );
        if( found != actor_body_bounds.end() ) {
            const auto &body = found->second;
            const float scale = top / ( body.bottom - body.top );
            const float center = ( body.left + body.right ) * .5f;
            const float left = ( uv->left - center ) * scale;
            const float right = ( uv->right - center ) * scale;
            return { image.mirrored ? -right : left, image.mirrored ? -left : right,
                     ( body.bottom - uv->bottom ) * scale, ( body.bottom - uv->top ) * scale };
        }
    }
    const float half = height * sprite_aspect( uv ) * .5f;
    return { -half, half, 0.f, top };
}

const sprite_alpha_mask *sprite_alpha( const fp3d_snapshot::sprite &image, std::int64_t now_ms,
                                       sprite_quad *billboard )
{
    const auto uv = sprite_frame_uv( image, now_ms,
                    static_cast<unsigned>( std::hash<tripoint_abs_ms>{}( image.position ) ) );
    if( billboard ) {
        *billboard = sprite_billboard( image, uv );
    }
    if( !uv ) { return nullptr; }
    const auto it = sprite_alpha_masks.find( sprite_slot( *uv ) );
    return it == sprite_alpha_masks.end() ? nullptr : &it->second;
}

namespace
{
struct material_cell_hash {
    std::size_t operator()( const fp3d_snapshot::cell *tile ) const {
        std::size_t hash = std::hash<std::string>{}( tile->terrain );
        cata::hash_combine( hash, tile->roof_connections );
        cata::hash_combine( hash, tile->ground_connections );
        cata::hash_combine( hash, tile->wood_wall_tile.first );
        cata::hash_combine( hash, tile->wood_wall_tile.second );
        cata::hash_combine( hash, tile->kind );
        return hash;
    }
};

struct material_cell_equal {
    bool operator()( const fp3d_snapshot::cell *left, const fp3d_snapshot::cell *right ) const {
        const auto terrain = []( const fp3d_snapshot::cell &tile ) {
            return std::tie( tile.terrain, tile.roof_connections, tile.ground_connections,
                             tile.wood_wall_tile, tile.kind,
                             tile.vegetation, tile.ceiling_surface, tile.ceiling_present );
        };
        if( terrain( *left ) != terrain( *right ) ||
            left->furniture.has_value() != right->furniture.has_value() ) {
            return false;
        }
        if( left->furniture && ( left->furniture->id != right->furniture->id ||
                                left->furniture->shape != right->furniture->shape ) ) {
            return false;
        }
        return std::equal( left->ground_fields.begin(), left->ground_fields.end(),
                           right->ground_fields.begin(), right->ground_fields.end(),
        []( const fp3d_snapshot::ground_field &a, const fp3d_snapshot::ground_field &b ) {
            return std::tie( a.id, a.intensity, a.connections ) ==
                   std::tie( b.id, b.intensity, b.connections );
        } );
    }
};
} // namespace

static bool prepare_impl( const fp3d_snapshot::scene_snapshot &scene, const fp3d_snapshot::cell *preview,
                          const fp3d_snapshot::sprite *pickup_item, bool iris_glass, bool iris_opaque,
                          bool iris_water_bed,
                          const std::vector<fp3d_horizons::visible_region> &horizons, bool resident_only )
{
    if( !selected || !renderer_owner || !*renderer_owner || failed ) {
        return false;
    }
    if( resident_only && ( !atlas || season != scene.season ) ) {
        return false;
    }
    if( season != scene.season ) {
        ++material_revision;
        season = scene.season;
        atlas.reset();
        clear_slots();
        vehicle_colors.clear();
    }
    // Material requests depend on types, not on the number of equal wall
    // tiles. Retained geometry also retains these representative pointers.
    static unsigned request_geometry = 0;
    static const fp3d_snapshot::cell *request_allocation = nullptr;
    static std::size_t request_cell_count = 0;
    static std::vector<const fp3d_snapshot::cell *> material_cells;
    // A visibility-only publication preserves every material input. The
    // representative pointers still require the original cell allocation.
    const bool mask_only = scene.visibility_base && request_geometry == scene.visibility_base;
    if( !scene.geometry_generation || ( !mask_only && request_geometry != scene.geometry_generation ) ||
        request_allocation != scene.cells.data() || request_cell_count != scene.cells.size() ) {
        material_cells.clear();
        std::unordered_set<const fp3d_snapshot::cell *, material_cell_hash, material_cell_equal> unique;
        const fp3d_snapshot::cell *previous = nullptr;
        const material_cell_equal same_recipe;
        for( const auto &tile : scene.cells ) {
            if( previous && same_recipe( previous, &tile ) ) {
                continue;
            }
            if( unique.insert( &tile ).second ) {
                material_cells.push_back( &tile );
            }
            previous = &tile;
        }
        request_allocation = scene.cells.data();
        request_cell_count = scene.cells.size();
    }
    request_geometry = scene.geometry_generation;
    struct request {
        std::string key;
        const fp3d_snapshot::sprite *image = nullptr;
        bool plant = false;
        bool window = false;
        bool furniture = false;
        bool field = false;
        bool fence = false;
        bool vehicle = false;
        const fp3d_vehicle::part_view *vehicle_part = nullptr;
        bool status = false; // Camera-facing badge using a native tileset icon.
        std::string field_id = {};
        int field_intensity = 1;
        int field_connections = 0;
        int field_sprite = -1;
        // One real animation frame of a sprite: the native tick offset that the
        // tileset's own weighted list maps back to this exact frame.
        bool animated_frame = false;
        unsigned sprite_loc_rand = 0;
        bool water_art = false;
    };
    std::vector<request> pending;
    if( scene.camera_cutaway || iris_opaque ) {
        pending.push_back( { solid_white_texture } );
    }
    // Keep the Iris glass texel in the priority set so an atlas reclaim can
    // restore it in the same frame. Only Iris's translucent path requests it.
    if( iris_glass ) {
        pending.push_back( { iris_glass_texture } );
    }
    if( iris_water_bed ) {
        pending.push_back( { iris_water_bed_texture } );
    }
    std::unordered_set<std::string> model_keys;
    // Reserve the tiny shared status icons before terrain fills the atlas.
    // Missing icons in another tileset stay absent rather than purple squares.
    std::unordered_set<std::string> unique_status_icons;
    const auto queue_status = [&]( const std::string &icon ) {
        const std::string key = "$status:" + icon;
        if( !unique_status_icons.insert( icon ).second || slots.count( key ) ||
            pending.size() >= max_slots || !selected->find_tile_type_by_season( icon, season ) ) {
            return;
        }
        request entry;
        entry.key = key;
        entry.status = true;
        pending.push_back( std::move( entry ) );
    };
    queue_status( "animation_hit" );
    const auto queue_actor_status = [&]( const fp3d_snapshot::sprite &image,
                                        const std::string &icon ) {
        if( image.kind == fp3d_snapshot::sprite_kind::character ) {
            queue_status( std::string( image.male ? "overlay_male_" : "overlay_female_" ) +
                          icon.substr( 8 ) );
        }
        queue_status( icon );
    };
    // Stone meshes use a cropped surface. Keep the held-item sprite separate
    // and avoid loading an unused (sometimes missing) floor billboard.
    const auto queue_stone = [&]( const fp3d_snapshot::sprite &image ) {
        if( image.kind != fp3d_snapshot::sprite_kind::item ) {
            return false;
        }
        const char *art = fp3d_stone::item( image.id ).art.source;
        if( !art ) {
            return false;
        }
        if( image.multiple_items ) {
            queue_status( "highlight_item" );
        }
        if( pending.size() < max_slots && ( fp3d_models::undead() || fp3d_models::family() ) ) {
            std::string key = std::string( "$prop:" ) + ( fp3d_models::family() ? image.id : art );
            if( model_keys.insert( key ).second ) {
                pending.push_back( { std::move( key ), nullptr, false, false, true } );
            }
        }
        return true;
    };
    // A badge occupies one shared atlas slot regardless of how many actors
    // carry that effect. All icons come from the currently selected tileset.
    for( const auto &image : scene.sprites ) {
        queue_stone( image );
        if( image.revivable ) {
            queue_status( "zombie_revival_indicator" );
        }
        if( image.alerted ) {
            queue_status( "overlay_hostile_sees_player" );
        }
        if( image.bleeding ) {
            queue_actor_status( image, "overlay_effect_bleed" );
        }
        for( const std::string &icon : image.status_icons ) {
            queue_actor_status( image, icon );
        }
    }
    std::unordered_set<std::string> prepared_fields;
    for( const auto &image : scene.sprites ) {
        if( image.kind == fp3d_snapshot::sprite_kind::field &&
            prepared_fields.insert( sprite_key( image ) ).second ) {
            for( const auto &frame : field_frame_sources( image ) ) {
                if( pending.size() == max_slots ) {
                    break;
                }
                request entry;
                entry.key = frame.key;
                entry.field_sprite = frame.sprite;
                pending.push_back( std::move( entry ) );
            }
        }
    }
    const auto prioritize_cell = [&]( const fp3d_snapshot::cell &tile ) {
        using kind = fp3d_snapshot::terrain_kind;
        const auto *prop = fp3d_furniture::world_prop( tile.terrain );
        if( tile.floor_present && !tile.open_air &&
            ( prop || ( tile.kind != kind::floor && tile.kind != kind::wall ) ) ) {
            for( const char *ground : { "t_dirt", "t_floor" } ) {
                if( pending.size() < max_slots && model_keys.insert( ground ).second &&
                    resolve_terrain( *selected, ground, season ) ) {
                    pending.push_back( { ground, nullptr } );
                }
            }
            if( const char *road = fp3d_snapshot::guardrail_ground( tile.terrain ) ) {
                for( const char *ground : { road, "t_pavement" } ) {
                    if( pending.size() < max_slots && model_keys.insert( ground ).second ) {
                        pending.push_back( { ground, nullptr } );
                    }
                }
            }
        }
        if( prop && tile.terrain.compare( 0, 11, "t_railroad_" ) == 0 &&
            pending.size() < max_slots && model_keys.insert( "t_railroad_rubble" ).second ) {
            pending.push_back( { "t_railroad_rubble", nullptr } );
        }
        if( prop ) {
            std::string key = std::string( "$prop:" ) + ( fp3d_models::undead() ? prop->art : tile.terrain );
            if( pending.size() < max_slots && model_keys.insert( key ).second ) {
                pending.push_back( { std::move( key ), nullptr, false, false, true } );
            }
        }
        if( ( tile.kind == fp3d_snapshot::terrain_kind::ladder ||
              tile.kind == fp3d_snapshot::terrain_kind::downspout ) && pending.size() < max_slots ) {
            std::string key = tile.terrain == "t_vitrified_downspout" ? "t_vitrified_floor" : "t_metal_floor";
            if( model_keys.insert( key ).second ) {
                pending.push_back( { std::move( key ), nullptr } );
            }
        }
        if( ( ( tile.kind == fp3d_snapshot::terrain_kind::fence &&
                !fp3d_snapshot::guardrail_ground( tile.terrain ) &&
                !fp3d_snapshot::is_prison_barrier( tile.terrain ) ) ||
              fp3d_snapshot::is_picket_gate( tile.terrain ) ) && pending.size() < max_slots ) {
            const bool splitrail_gate = fp3d_snapshot::is_wood_fence_gate( tile.terrain ) &&
                                        tile.terrain.compare( 0, 11, "t_splitrail" ) == 0;
            std::string key = splitrail_gate ? "$prop:t_splitrail_fence" :
                              fp3d_snapshot::is_wood_fence_gate( tile.terrain ) ? "$fence:t_privacy_fence" :
                              fp3d_snapshot::is_picket_gate( tile.terrain ) ? "$fence:t_fence" :
                              "$fence:" + tile.terrain;
            if( model_keys.insert( key ).second ) {
                pending.push_back( { std::move( key ), nullptr, false, false, splitrail_gate, false, !splitrail_gate } );
            }
        }
        if( tile.furniture && pending.size() < max_slots ) {
            const std::string &furn_id = tile.furniture->id;
            if( selected->get_tileset_id() == "UNDEAD_PEOPLE_BASE" ) {
                const auto add_art = [&]( const char *art ) {
                    std::string key = std::string( "$prop:" ) + art;
                    if( pending.size() < max_slots && model_keys.insert( key ).second ) {
                        pending.push_back( { std::move( key ), nullptr, false, false, true } );
                    }
                };
                using kind = fp3d_furniture::kind;
                switch( tile.furniture->shape ) {
                    case kind::cardboard_fort:
                        add_art( "blanket" );
                        break;
                    case kind::beaded_curtain:
                    case kind::open_beaded_curtain:
                        add_art( "wooden_bead" );
                        break;
                    case kind::building_rubble:
                        add_art( "rock" );
                        add_art( "brick" );
                        add_art( "scrap" );
                        break;
                    default:
                        break;
                }
            }
            if( ( fp3d_models::undead() && furn_id == "f_planter_seed" ) ||
                furn_id == "f_planter_seedling" || furn_id == "f_planter_mature" ||
                furn_id == "f_planter_harvest" || furn_id == "f_planter_unharvested_overgrown" ||
                tile.furniture->shape == fp3d_furniture::kind::gap_pot ) {
                std::string key = "$plant:" + furn_id;
                if( model_keys.insert( key ).second ) {
                    pending.push_back( { std::move( key ), nullptr, true } );
                }
            }
            if( ( tile.furniture->shape == fp3d_furniture::kind::gap_pot ||
                  tile.furniture->shape == fp3d_furniture::kind::planter ) &&
                pending.size() < max_slots && model_keys.insert( "t_dirt" ).second ) {
                pending.push_back( { "t_dirt", nullptr } );
            }
            // The UndeadPeople bed picture is cloth only. Fetch a second
            // opaque, real wood tile for frame rails instead of stretching
            // beige upholstery on all upright surfaces.
            if( fp3d_models::undead() && ( tile.furniture->shape == fp3d_furniture::kind::bed ||
                  tile.furniture->shape == fp3d_furniture::kind::bed_frame ) &&
                model_keys.insert( "$furniture:f_table" ).second ) {
                pending.push_back( { "$furniture:f_table", nullptr, false, false, true } );
            }
            if( ( tile.furniture->shape == fp3d_furniture::kind::street_light ||
                  tile.furniture->shape == fp3d_furniture::kind::traffic_light ||
                  tile.furniture->shape == fp3d_furniture::kind::floor_lamp ) &&
                model_keys.insert( "t_metal_floor" ).second ) {
                pending.push_back( { "t_metal_floor", nullptr } );
            }
            const auto *prop = fp3d_furniture::world_prop( tile.furniture->id );
            const auto stone = fp3d_stone::furniture_art( tile.furniture->id );
            std::string key = stone.source && selected->get_tileset_id() == "UNDEAD_PEOPLE_BASE" ?
                              std::string( "$prop:" ) + stone.source :
                              prop && fp3d_models::undead() && prop->shape != fp3d_furniture::kind::gap_pot ?
                              std::string( "$prop:" ) + prop->art : "$furniture:" + furn_id;
            if( pending.size() < max_slots && model_keys.insert( key ).second ) {
                pending.push_back( { std::move( key ), nullptr, false, false, true } );
            }
        }
        for( const auto &field : tile.ground_fields ) {
            std::string key = ground_field_key( field );
            if( pending.size() >= max_slots ) {
                break;
            }
            if( model_keys.insert( key ).second ) {
                request entry;
                entry.key = std::move( key );
                entry.field = true;
                entry.field_id = field.id;
                entry.field_intensity = field.intensity;
                entry.field_connections = field.connections;
                pending.push_back( std::move( entry ) );
            }
        }
    };
    if( scene.held_item ) {
        pending.push_back( { sprite_key( *scene.held_item ), &*scene.held_item } );
    }
    if( preview ) {
        prioritize_cell( *preview );
    }
    for( const auto *tile : material_cells ) {
        prioritize_cell( *tile );
    }
    // Every native-visible vehicle shares this atlas with the terrain and
    // its selected tileset. One slot per vpart_id, never one per vehicle.
    // If the atlas is full, the vehicle mesh still renders neutral geometry.
    unsigned excluded_vehicle_art = 0;
    for( const fp3d_vehicle::vehicle_view &vehicle : scene.vehicles ) {
        if( pending.size() < max_slots && selected->get_tileset_id() == "UNDEAD_PEOPLE_BASE" &&
            fp3d_vehicle::is_rolling_trash_can( vehicle ) &&
            model_keys.insert( rolling_trash_can_art ).second ) {
            pending.push_back( { rolling_trash_can_art, nullptr, false, false, true } );
        }
        for( const fp3d_vehicle::part_view &part : vehicle.parts ) {
            const std::string key = vehicle_key( part );
            using fp3d_vehicle::role;
            if( part.kind == role::roof || part.kind == role::door || part.kind == role::body ||
                part.kind == role::frame || part.kind == role::cargo || part.kind == role::armor ||
                part.kind == role::seat ||
                fp3d_vehicle::interior::identify( part.id ) != fp3d_vehicle::interior::fitting::none ||
                part.id.find( "rotor" ) != std::string::npos ||
                part.id.find( "engine_turbine_" ) == 0 ||
                part.id == "crane_medium_internal" || part.id == "turret_mount" ||
                part.id.find( "rail_wheel" ) == 0 || part.id == "spring_plate" ||
                part.id == "boat_board" || part.id == "metal_boat_hull" ||
                part.id == "plastic_boat_hull" || part.id == "carbonfiber_boat_hull" ||
                part.id == "inflatable_section" || part.id == "inflatable_airbag" ||
                part.id == "hand_paddles" || part.id == "folding_seat" ||
                part.id == "roller_drum" || part.id == "forklift_fork" ||
                part.id == "counterweight" || part.id == "crane_medium" ||
                part.id == "rockwheel" || part.id == "vehicle_scoop" ||
                part.id == "tank_small" || part.id == "wheel_wood" || part.id == "wheel_wood_b" ||
                part.id == "seat_wood" || part.id == "wooden_aisle" ||
                part.id == "plow" || part.id.find( "reaper" ) == 0 ||
                part.id.find( "seed_drill" ) == 0 || part.id == "yoke_harness" ||
                part.id == "tank_medium" || part.id.find( "wheel_mount" ) == 0 ) {
                if( resident_only && !vehicle_colors.count( key ) ) {
                    return false;
                }
                auto [color, inserted] = vehicle_colors.try_emplace( key );
                if( inserted ) {
                    if( auto tile = resolve_vehicle_art( part ) ) {
                        const auto sprites = choose_sprites( tile->tile(), tile->id() );
                        color->second = selected->vehicle_swatch( sprites.foreground );
                        if( !color->second ) {
                            color->second = selected->vehicle_swatch( sprites.background );
                        }
                    }
                }
            }
            if( model_keys.insert( key ).second ) {
                if( pending.size() < max_slots ) {
                    pending.push_back( { key, nullptr, false, false, false, false, false,
                                         true, &part } );
                } else {
                    ++excluded_vehicle_art;
                }
            }
        }
    }
    if( excluded_vehicle_art ) {
        DebugLog( D_WARNING, D_MAIN ) << "fp3d: " << excluded_vehicle_art
                                      << " visible vehicle material keys exceed atlas "
                                      << max_slots << " slots; neutral 3D geometry remains visible";
    }
    const auto resident = [&]( const request &entry ) {
        return slots.count( entry.key ) != 0;
    };
    const auto missing_priority = std::count_if( pending.begin(), pending.end(),
                                  [&]( const request &entry ) { return !resident( entry ); } );
    if( resident_only && missing_priority ) {
        return false;
    }
    // Reclaim old entries when the current models cannot fit. Geometry using
    // the old UVs is invalidated before the reused slots are drawn again.
    if( slots.size() + missing_priority > max_slots ) {
        ++material_revision;
        clear_slots();
    }
    pending.erase( std::remove_if( pending.begin(), pending.end(), resident ), pending.end() );
    const auto add = [&]( const std::string &key, const fp3d_snapshot::sprite *image,
                          bool water_art = false ) {
        if( !slots.count( key ) && slots.size() + pending.size() < max_slots &&
        std::none_of( pending.begin(), pending.end(), [&]( const request & entry ) {
        return entry.key == key;
    } ) ) {
            pending.push_back( { key, image } );
            pending.back().water_art = water_art;
        }
    };
    const auto add_cell = [&]( const fp3d_snapshot::cell &tile ) {
        const auto *prop = fp3d_furniture::world_prop( tile.terrain );
        // These use the cropped $prop atlas entry. Requesting the original
        // top-down marker as a second floor can allocate a missing checker.
        const bool terrain_kit = prop && !tile.is_ramp;
        if( prop ) {
            add( tile.ceiling_present || tile.glass_ceiling || tile.cutaway_ceiling ? "t_floor" : "t_dirt", nullptr );
            if( tile.terrain == "t_switchgear_s" ) {
                add( "t_concrete", nullptr );
            }
        }
        if( tile.kind == fp3d_snapshot::terrain_kind::open_door ) {
            const auto closed = fp3d_snapshot::closed_door_id( tile.terrain );
            if( !closed.empty() ) {
                add( closed, nullptr );
            }
        }
        if( tile.terrain == "t_column" || tile.terrain == "t_pillar" ||
            tile.terrain == "t_little_column" || tile.terrain == "t_column_halfway" ||
            tile.terrain == "t_concrete_railing" ) {
            add( "t_concrete", nullptr );
        }
        if( const char *road_surface = fp3d_snapshot::guardrail_ground( tile.terrain ) ) {
            add( road_surface, nullptr );
            add( "t_pavement", nullptr );
        } else if( fp3d_snapshot::is_prison_barrier( tile.terrain ) ) {
            add( "t_floor", nullptr );
        } else if( tile.kind == fp3d_snapshot::terrain_kind::ladder ) {
            add( "t_concrete", nullptr );
        } else if( tile.kind == fp3d_snapshot::terrain_kind::downspout ||
                   tile.kind == fp3d_snapshot::terrain_kind::fence ||
                   fp3d_snapshot::is_picket_gate( tile.terrain ) ) {
            add( "t_dirt", nullptr );
            if( tile.terrain == "t_glass_railing" || tile.terrain == "t_metal_railing" ||
                tile.terrain == "t_fence_metal" ) {
                add( "t_floor", nullptr );
            }
            if( tile.terrain == "t_railing" ) {
                // When a railing borders a metal tower deck, its lower
                // 8cm foundation uses the same metal atlas material.
                add( "t_metal_floor_no_roof", nullptr );
            }
        } else if( tile.kind == fp3d_snapshot::terrain_kind::window ) {
            add( "t_floor", nullptr );
            add( "t_wall", nullptr );
            add( fp3d_scene::default_window_surround( tile ), nullptr );
            const auto before = pending.size();
            add( "$window:" + tile.terrain, nullptr );
            if( pending.size() > before ) {
                pending.back().window = true;
            }
        } else if( tile.kind != fp3d_snapshot::terrain_kind::glass &&
                   // The floor under a cutout already uses t_dirt. Reserving a
                   // second, flat copy of each tree crowds out other foliage.
                   ( tile.terrain != tile.vegetation || tile.terrain.compare( 0, 7, "t_grass" ) == 0 ) &&
                   tile.terrain.compare( 0, 9, "t_treetop" ) != 0 &&
                   !terrain_kit &&
                   tile.terrain.compare( 0, 8, "t_bamboo" ) != 0 && tile.terrain != "t_tree_apple_vitrified" ) {
            const bool connected_water = tile.ground_connections >= 0 &&
                                         fp3d_scene::water_surface_offset( tile ) < 0.f;
            // UltiCa's tall grass contains only blades, unlike the opaque grass floor.
            const bool grass_cutout = fp3d_models::family() && tile.terrain == tile.vegetation &&
                                      tile.terrain.compare( 0, 7, "t_grass" ) == 0;
            add( grass_cutout ? "t_grass" : terrain_key( tile ), nullptr, connected_water );
            if( connected_water && tile.ground_connections < 15 ) {
                add( "t_dirt", nullptr );
            }
        }
        if( !tile.ceiling_surface.empty() ) {
            // An exposed metal walkway can be visible from underneath even
            // when its upper floor is outside the native endpoint cache.
            add( tile.ceiling_surface, nullptr );
        }
        if( tile.ceiling_present || tile.kind == fp3d_snapshot::terrain_kind::glass ||
            tile.kind == fp3d_snapshot::terrain_kind::closed_door ||
            tile.kind == fp3d_snapshot::terrain_kind::open_door ||
            tile.kind == fp3d_snapshot::terrain_kind::damaged_door ) {
            add( "t_floor", nullptr );
        }
        if( !tile.vegetation.empty() ) {
            if( tile.vegetation == tile.terrain && tile.vegetation.compare( 0, 7, "t_grass" ) != 0 ) {
                add( "t_dirt", nullptr );
            }
            const size_t before = pending.size();
            add( "$plant:" + tile.vegetation, nullptr );
            if( pending.size() > before ) {
                pending.back().plant = true;
            }
        }
    };
    if( pickup_item && !queue_stone( *pickup_item ) ) {
        add( sprite_key( *pickup_item ), pickup_item );
    }
    if( preview ) {
        add_cell( *preview );
    }
    for( const auto *tile : material_cells ) {
        add_cell( *tile );
    }
    for( const auto &patch : scene.landscape ) {
        if( patch.ground_present ) {
            add( patch.terrain, nullptr );
        }
        if( patch.building_height > 0 ) {
            add( patch.wall_material, nullptr );
            add( "t_flat_roof", nullptr );
        }
        if( patch.wooded ) {
            const auto before = pending.size();
            add( "$plant:t_tree", nullptr );
            if( pending.size() > before ) {
                pending.back().plant = true;
            }
        }
    }
    const auto add_horizons_materials = [&]( const fp3d_horizons::region &region ) {
        for( const size_t index : region.material_patches ) {
            const auto &patch = region.patches[index];
            if( !patch.material.empty() ) {
                const auto before = pending.size();
                add( patch.material, nullptr );
                if( pending.size() > before && patch.material == "$plant:t_tree" ) {
                    pending.back().plant = true;
                }
            }
            if( !patch.roof.empty() ) {
                add( patch.roof, nullptr );
            }
        }
    };
    for( const auto &visible : horizons ) {
        add_horizons_materials( *visible.data );
        if( const auto *previous = visible.previous() ) {
            add_horizons_materials( *previous );
        }
    }
    // Every visible actor keeps its native idle animation: one atlas slot per
    // real tileset frame, never a per-frame texture upload or a second pass.
    // Frame lists come from the same owned cache the renderer reads.
    std::vector<std::pair<std::string, std::string>> animation_aliases;
    const auto queue_sprite = [&]( const fp3d_snapshot::sprite &image ) {
        if( image.kind == fp3d_snapshot::sprite_kind::field ||
            ( image.kind == fp3d_snapshot::sprite_kind::item && fp3d_stone::item( image.id ).art.source ) ) {
            return;
        }
        const std::string base = sprite_key( image );
        const sprite_animation &animation = animation_for( image );
        if( animation.frames.size() <= 1 ) {
            add( base, &image );
            return;
        }
        std::string first;
        for( const auto &frame : animation.frames ) {
            if( slots.count( frame.key ) ||
                slots.size() + pending.size() >= max_slots ||
                std::any_of( pending.begin(), pending.end(), [&]( const request & entry ) {
                return entry.key == frame.key;
            } ) ) {
                continue;
            }
            if( first.empty() ) {
                first = frame.key;
            }
            request entry;
            entry.key = frame.key;
            entry.image = &image;
            entry.animated_frame = true;
            entry.sprite_loc_rand = frame.loc_rand;
            pending.push_back( std::move( entry ) );
        }
        if( !first.empty() ) {
            animation_aliases.emplace_back( base, std::move( first ) );
        }
    };
    // Keep the original skin resident across atlas rebuilds and view switches.
    // Pending uploads hold pointers until the end of this function.
    std::vector<fp3d_snapshot::sprite> originals;
    for( const auto &image : scene.sprites ) {
        queue_sprite( image );
        if( !image.evolution.from.empty() && native_evolution_pair( image.evolution.from, image.id ) ) {
            originals.push_back( image );
            originals.back().id = image.evolution.from;
        }
    }
    for( const auto &image : originals ) {
        queue_sprite( image );
    }
    if( resident_only || pending.empty() ) {
        return pending.empty();
    }
    SDL_Renderer *renderer = renderer_owner->get();
    saved_renderer_state saved( renderer );
    if( !atlas ) {
        atlas.reset( SDL_CreateTexture( renderer, SDL_PIXELFORMAT_RGBA32,
                                        SDL_TEXTUREACCESS_TARGET, atlas_size, atlas_size ) );
        if( !atlas ) {
            failed = true;
            DebugLog( D_WARNING, D_MAIN ) << "fp3d: material atlas unavailable: " << SDL_GetError();
            return false;
        }
        SDL_SetTextureBlendMode( atlas.get(), SDL_BLENDMODE_NONE );
        SDL_SetTextureScaleMode( atlas.get(), SDL_SCALEMODE_NEAREST );
    }
    if( !SDL_SetRenderTarget( renderer, atlas.get() ) ) {
        failed = true;
        return false;
    }
    SetLogicalRenderSize( renderer, 0, 0 );
    SetIntegerRenderScale( renderer, false );
    SDL_SetRenderScale( renderer, 1, 1 );
    SDL_SetRenderViewport( renderer, nullptr );
    SDL_SetRenderClipRect( renderer, nullptr );
    SDL_SetRenderDrawBlendMode( renderer, SDL_BLENDMODE_NONE );
    const atlas_copy_scope copy_pixels( renderer );
    unsigned missing = 0;
    for( const request &entry : pending ) {
        const std::string &id = entry.key;
        const bool ground_art = id.compare( 0, 8, "$ground:" ) == 0;
        const bool wood_wall_art = id.compare( 0, 6, "$wood:" ) == 0;
        const bool prop_art = id.compare( 0, 6, "$prop:" ) == 0;
        const auto ground_separator = ground_art ? id.find( ':', 8 ) : std::string::npos;
        const bool water_art = entry.water_art && ground_separator != std::string::npos;
        const unsigned index = slots.size();
        face_slots[index] = {};
        const SDL_Rect slot{ static_cast<int>( index % slots_per_row ) * slot_size,
                             static_cast<int>( index / slots_per_row ) * slot_size, slot_size, slot_size };
        if( id == iris_glass_texture || id == solid_white_texture ) {
            const bool opaque = id == solid_white_texture;
            // Packs use texture alpha for translucent shadows, including packs
            // whose shadow shader ignores the pane's per-vertex opacity.
            constexpr Uint8 glass_alpha = static_cast<Uint8>( clear_glass_opacity * 255.f + .5f );
            SDL_SetRenderDrawColor( renderer, 255, 255, 255, opaque ? 255 : glass_alpha );
            RenderFillRectPixels( renderer, &slot );
            opaque_slots.set( index, opaque );
            slots.emplace( id, index );
            slot_keys.push_back( id );
            continue;
        }
        if( id == iris_water_bed_texture ) {
            if( paint_iris_water_bed( renderer, slot ) ) {
                opaque_slots.set( index );
                slots.emplace( id, index );
                slot_keys.push_back( id );
            }
            continue;
        }
        const bool transparent = entry.image || entry.plant || entry.window || entry.field ||
                                 entry.field_sprite >= 0 ||
                                 entry.fence || entry.vehicle || entry.status || water_art;
        bool opaque = !transparent;
        SDL_SetRenderDrawColor( renderer, transparent ? 0 : 180, transparent ? 0 : 180,
                                transparent ? 0 : 180, transparent ? 0 : 255 );
        RenderFillRectPixels( renderer, &slot );
        const tile_type *tile = nullptr;
        const face_recipe *undead_recipe = nullptr;
        const bool udp_furniture = entry.furniture && !prop_art && fp3d_models::undead();
        int wood_wall_rotation = 0;
        auto vehicle_art = entry.vehicle_part ? resolve_vehicle_art( *entry.vehicle_part ) : std::nullopt;
        int field_rotation = 0;
        if( entry.vehicle ) {
            tile = vehicle_art ? &vehicle_art->tile() : nullptr;
        } else if( entry.status ) {
            if( auto found = selected->find_tile_type_by_season( id.substr( 8 ), season ) ) {
                tile = &found->tile();
            }
        } else if( entry.field ) {
            tile = resolve_ground_field( *selected,
            { entry.field_id, entry.field_intensity, entry.field_connections }, season, field_rotation );
        } else if( wood_wall_art ) {
            const auto subtile_end = id.find( ':', 6 );
            const auto rotation_end = id.find( ':', subtile_end + 1 );
            const int subtile = std::stoi( id.substr( 6, subtile_end - 6 ) );
            wood_wall_rotation = std::max( 0, std::stoi( id.substr( subtile_end + 1,
                                           rotation_end - subtile_end - 1 ) ) );
            tile = resolve_terrain( *selected, id.substr( rotation_end + 1 ), season, subtile );
        } else {
            tile = entry.fence ? resolve_terrain( *selected, id.substr( 7 ), season ) :
                   entry.image ? nullptr : entry.furniture ?
                                resolve_vegetation( *selected, id.substr( prop_art ? 6 : 11 ), season,
                                        udp_furniture ? &undead_recipe : nullptr ) :
                                entry.window ?
                                resolve_terrain( *selected, id.substr( 8 ), season ) : entry.plant ?
                                resolve_vegetation( *selected, id.substr( 7 ), season ) :
                                resolve_terrain( *selected, id, season );
        }
        if( tile && prop_art && fp3d_models::undead() && id.compare( 6, 2, "t_" ) == 0 ) {
            undead_recipe = undead_faces( id.substr( 6 ) );
        }
        const bool pack_model = fp3d_models::family() && ( entry.furniture || entry.fence );
        if( pack_model ) {
            tile = model_source( *selected, id.substr( prop_art ? 6 : entry.fence ? 7 : 11 ), season, index );
        }
        if( !tile && entry.furniture && fp3d_models::undead() ) {
            if( id == "$furniture:f_bunkbed_down" ) {
                tile = resolve_vegetation( *selected, "f_bunkbed", season, &undead_recipe );
            } else if( id == "$furniture:f_bed_down" ) {
                tile = resolve_vegetation( *selected, "f_bed", season );
            } else if( id == "$furniture:f_vitrified_mailbox" ) {
                tile = resolve_vegetation( *selected, "f_mailbox", season );
            }
        }
        if( id == "$furniture:f_bed_frame" && selected->get_tileset_id() == "UNDEAD_PEOPLE_BASE" ) {
            // The top-down spring grid is unsuitable for the wooden rails and slats.
            if( const auto *wood = resolve_vegetation( *selected, "f_table", season ) ) {
                tile = wood;
            }
        }
        const bool planter_crop = entry.plant && id.compare( 0, 17, "$plant:f_planter_" ) == 0;
        const bool potted_crop = entry.plant && ( id == "$plant:f_indoor_plant" ||
                                 id == "$plant:f_indoor_plant_y" );
        const bool udp_plant = entry.plant && fp3d_models::undead();
        const bool native_potted_crop = potted_crop && udp_plant;
        const std::string_view plant_id = udp_plant ? std::string_view( id ).substr( 7 ) : std::string_view{};
        const auto crop_id = fp3d_models::udp_field_crop( plant_id );
        const auto foreground = crop_id.empty() ? plant_id : crop_id;
        if( udp_plant && ( plant_id == "f_hedge_short" || plant_id == "f_hedge_tall" ||
                           plant_id == "f_brambles" || plant_id == "t_grass_long" ||
                           plant_id == "t_grass_tall" || plant_id == "f_plant_seed" || !crop_id.empty() ) ) {
            if( auto single = selected->find_tile_type_by_season( std::string( foreground ) + "_unconnected", season ) ) {
                tile = &single->tile();
            }
        }
        if( potted_crop && !native_potted_crop && !fp3d_models::family() ) {
            tile = resolve_vegetation( *selected, "t_shrub", season );
        }
        if( ( udp_furniture && id == "$furniture:f_planter_seed" ) ||
            id == "$furniture:f_planter_seedling" || id == "$furniture:f_planter_mature" ||
            id == "$furniture:f_planter_harvest" ||
            id == "$furniture:f_planter_unharvested_overgrown" ) {
            // The box and soil use the empty planter; foliage is a separate cutout.
            if( const auto *soil = resolve_vegetation( *selected, "f_planter", season,
                                    udp_furniture ? &undead_recipe : nullptr ) ) {
                tile = soil;
            }
        }
        if( planter_crop ) {
            const std::string stage = id.substr( 17 );
            // UndeadPeople supplies transparent crop foregrounds, with the planter
            // in the background layer. Other packs may bake the box into the art.
            if( selected->get_tileset_id() == "UNDEAD_PEOPLE_BASE" ) {
                if( auto native = selected->find_tile_type_by_season( id.substr( 7 ), season ) ) {
                    tile = &native->tile();
                } else if( stage == "unharvested_overgrown" ) {
                    tile = resolve_vegetation( *selected, "f_planter_harvest", season );
                } else {
                    tile = resolve_vegetation( *selected, "f_plant_" + stage, season );
                }
            } else {
                tile = resolve_vegetation( *selected, "f_plant_" + stage, season );
            }
        }
        if( entry.plant && !tile && fp3d_models::family() ) {
            const bool tree = id.compare( 7, 6, "t_tree" ) == 0 || id == "$plant:f_decorative_tree";
            tile = resolve_vegetation( *selected, tree ? "t_tree" :
                                       id == "$plant:f_lotus" ? "f_lilypad" : "t_shrub", season );
        }
        int roof_rotation = 0;
        const bool roof_art = id.compare( 0, 6, "$roof:" ) == 0;
        bool water_subtile = false;
        if( roof_art || ground_art ) {
            const std::size_t prefix = ground_art ? 8 : 6;
            const auto separator = id.find( ':', prefix );
            const int mask = std::stoi( id.substr( prefix, separator - prefix ) ) & 15;
            std::string name = id.substr( separator + 1 );
            if( ground_art ) {
                // Additional tiles belong to the resolved native looks_like ID.
                for( int jumps = 0; jumps < 10 && !name.empty(); ++jumps ) {
                    if( selected->find_tile_type_by_season( name, season ) ) { break; }
                    const ter_str_id definition( name );
                    if( !definition.is_valid() ) { break; }
                    name = definition->looks_like;
                }
            }
            static const std::array<const char *, 16> subtiles{
                "unconnected", "end_piece", "end_piece", "corner",
                "end_piece", "corner", "edge", "t_connection",
                "end_piece", "edge", "corner", "t_connection",
                "corner", "t_connection", "t_connection", "center" };
            static const std::array<int, 16> rotations{ 0, 0, 1, 0, 3, 3, 1, 0,
                                                       2, 0, 1, 1, 2, 3, 2, 0 };
            tile = resolve_terrain( *selected, name, season );
            if( auto connected = selected->find_tile_type_by_season(
                    name + "_" + subtiles[mask], season ); connected &&
                    ( roof_art || ( tile && tile->multitile &&
                      std::find( tile->available_subtiles.begin(), tile->available_subtiles.end(),
                                 subtiles[mask] ) != tile->available_subtiles.end() ) ) ) {
                tile = &connected->tile();
                roof_rotation = rotations[mask];
                water_subtile = water_art && mask != 15;
            }
        }
        bool painted = false;
        bool trimmed_badge = false;
        if( tile && undead_recipe ) {
            const int frame = model_frame( *tile, *undead_recipe );
            const auto *sprite = frame >= 0 ? selected->get_tile( frame ) : nullptr;
            if( sprite ) {
                const auto [w, h] = sprite->dimension();
                if( w == undead_recipe->width && h == undead_recipe->height ) {
                    face_slots[index] = { undead_recipe, false, panel_origin( *undead_recipe ) };
                }
            }
        }
        if( tile && face_slots[index].native_origin ) {
            // One atlas texel per source pixel. Stretching a 32px sprite to
            // 60px before projecting it interpolates the printed details.
            const auto &binding = face_slots[index];
            const auto &recipe = *binding.recipe;
            const auto *sprite = selected->get_tile( model_frame( *tile, recipe ) );
            const SDL_Rect dst{ slot.x + binding.native_origin->x, slot.y + binding.native_origin->y,
                                recipe.width, recipe.height };
            const SDL_Rect clip{ slot.x + 2, slot.y + 2, slot.w - 4, slot.h - 4 };
            const bool trim = dst.w > clip.w || dst.h > clip.h;
            if( !trim || SDL_SetRenderClipRect( renderer, &clip ) ) {
                painted = sprite->render_copy_ex( *renderer_owner, &dst, 0, nullptr, SDL_FLIP_NONE ) == 0;
                if( trim ) { SDL_SetRenderClipRect( renderer, nullptr ); }
                if( painted && opaque ) { opaque = sprite->preserves_opaque_destination(); }
            }
        } else if( tile && face_slots[index].recipe ) {
            painted = paint( model_frame( *tile, *face_slots[index].recipe ), slot, &opaque );
        } else if( tile && wood_wall_art ) {
            const unsigned seed = stable_seed( id );
            const int rotation = tile->rotates ? wood_wall_rotation : 0;
            for( bool foreground : { false, true } ) {
                const auto *choices = ( foreground ? tile->fg : tile->bg ).pick( seed );
                if( choices && !choices->empty() ) {
                    const double angle = foreground && choices->size() == 1 && !selected->is_isometric() ?
                                         -90.0 * ( rotation % 4 ) : 0;
                    painted |= paint( ( *choices )[rotation % choices->size()], slot, &opaque, angle );
                }
            }
        } else if( tile ) {
            const auto sprites = choose_sprites( *tile, vehicle_art ? vehicle_art->id() : id );
            const bool terrain = id.compare( 0, 2, "t_" ) == 0;
            const auto *prop_frames = prop_art ? tile->fg.pick( 0 ) : nullptr;
            if( prop_art && prop_frames && !prop_frames->empty() ) {
                painted = paint( prop_frames->front(), slot, &opaque );
            }
            if( entry.status ) {
                trimmed_badge = paint_native_badge( sprites.foreground, slot );
            }
            if( ( !prop_art && !roof_art && !ground_art && !entry.plant && !entry.window && !entry.field && !entry.fence ) ||
                ( entry.window && sprites.foreground < 0 ) ) {
                painted = paint( sprites.background, slot, &opaque, 0, terrain );
            }
            if( roof_art || ground_art || entry.field ) {
                // Connected ground, coverings and roof edges fill the tile without padding.
                const int rotation = entry.field ? field_rotation : roof_rotation;
                const unsigned seed = stable_seed( entry.field ? entry.field_id + ":" +
                                                  std::to_string( entry.field_connections ) : id );
                for( bool foreground : { false, true } ) {
                    // Native shore sprites have transparent land outside the water.
                    // The world mesh supplies the soil below, including in the reflection pass.
                    if( water_subtile && !foreground ) { continue; }
                    const auto *choices = ( foreground ? tile->fg : tile->bg ).pick( seed );
                    if( !choices || choices->empty() ) { continue; }
                    const int index = ( *choices )[choices->size() > 1 ?
                                      rotation % choices->size() : 0];
                    const texture *source = selected->get_tile( index );
                    if( source ) {
                        const double angle = foreground && choices->size() == 1 ? -90.0 * rotation : 0;
                        const bool drawn = source->render_copy_ex( *renderer_owner, &slot, angle,
                                           nullptr, SDL_FLIP_NONE ) == 0;
                        if( drawn && opaque ) {
                            opaque = source->preserves_opaque_destination();
                        }
                        painted |= drawn;
                    }
                }
            } else if( !prop_art ) {
                painted = trimmed_badge || paint( sprites.foreground, slot, &opaque, 0, terrain ) || painted;
            }
        }
        std::optional<uv_rect> actor_body;
        bool symbol = false;
        if( entry.image ) {
            const bool fit_npc = entry.image->kind == fp3d_snapshot::sprite_kind::character &&
                                 !entry.image->is_avatar;
            const bool padded_monster = entry.image->kind == fp3d_snapshot::sprite_kind::monster &&
                                        fp3d_snapshot::fitted_monster_height( entry.image->id ) == 0.f;
            painted = paint_sprite( *entry.image, slot, entry.animated_frame, entry.sprite_loc_rand,
                                    fit_npc || padded_monster ? &actor_body : nullptr, &symbol );
            if( !painted && entry.image->kind == fp3d_snapshot::sprite_kind::monster ) {
                symbol = true;
                painted = paint_monster_symbol( *entry.image, slot );
            }
            if( symbol ) {
                symbol_slots.set( index );
                actor_body.reset();
            }
            if( painted && actor_body ) {
                actor_body_bounds.emplace( index, *actor_body );
            }
        }
        if( entry.field_sprite >= 0 ) {
            painted = paint( entry.field_sprite, slot );
        }
        if( painted && entry.plant && fp3d_models::family() ) {
            const ter_str_id plant( id.substr( 7 ) );
            if( id == "$plant:f_decorative_tree" ) {
                remove_baked_tree_shadow( renderer, slot, false );
            } else if( plant.is_valid() ) {
                const bool young = plant->has_flag( ter_furn_flag::TFLAG_YOUNG );
                if( young || plant->has_flag( ter_furn_flag::TFLAG_TREE ) || id == "$plant:t_tree_apple_vitrified" ) {
                    remove_baked_tree_shadow( renderer, slot, young );
                }
            }
        }
        const bool trim_grass = entry.plant && fp3d_models::family() &&
                                ( id == "$plant:t_grass_long" || id == "$plant:t_grass_tall" );
        const bool trim_udp = udp_plant && plant_id != "f_lilypad" && plant_id != "f_plant_seed";
        const bool fit_monster = !symbol && entry.image && entry.image->kind == fp3d_snapshot::sprite_kind::monster &&
                                 fp3d_snapshot::fitted_monster_height( entry.image->id ) > 0.f;
        if( painted && ( ( entry.status && !trimmed_badge ) || planter_crop ||
                         potted_crop || trim_udp || trim_grass || fit_monster ) ) {
            // Preserve the sprite silhouette and anchor the trimmed shrubs at ground level.
            std::array<Uint8, slot_size * slot_size * 4> pixels{};
            if( ReadRenderPixels( renderer, &slot, SDL_PIXELFORMAT_RGBA32,
                                      pixels.data(), slot_size * 4 ) == 0 ) {
                if( fit_monster ) {
                    remove_monster_shadow( pixels );
                } else if( potted_crop && fp3d_models::family() ) {
                    // The bloom is above row 15. Below it the stem overlaps
                    // the terracotta rim, so remove only pot and shadow pixels.
                    for( int y = 2; y < slot_size - 2; ++y ) {
                        const int row = ( ( y - 2 ) * 2 + 1 ) * 32 / 120;
                        for( int x = 2; x < slot_size - 2; ++x ) {
                            auto *p = pixels.data() + ( y * slot_size + x ) * 4;
                            if( row > 21 || ( row >= 15 && ( p[3] < 150 ||
                                    ( p[0] > p[1] && p[0] > p[2] ) ) ) ) {
                                std::fill_n( p, 4, 0 );
                            }
                        }
                    }
                } else if( trim_udp ) {
                    // Use only foreground pixels. UDP paints the shadow on the
                    // ground at the left of the root, including on small flowers.
                    for( int y = 2; y < slot_size - 2; ++y ) {
                        for( int x = 2; x < slot_size - 2; ++x ) {
                            auto *p = pixels.data() + ( y * slot_size + x ) * 4;
                            const auto [lo, hi] = std::minmax( { p[0], p[1], p[2] } );
                            const bool shadow = p[3] <= 220 && hi * 255 <= 52 * p[3] + 255 &&
                                                ( hi - lo ) * 255 <= 8 * p[3] + 255;
                            const auto pixel = []( int i ) { return ( ( i - 2 ) * 2 + 1 ) * 32 / 120; };
                            if( shadow || p[3] < 32 ||
                                !fp3d_models::udp_plant_pixel( foreground, pixel( x ), pixel( y ), p ) ) {
                                std::fill_n( p, 4, 0 );
                            }
                        }
                    }
                }
                float aspect = 1.f;
                const bool trimmed = paint_trimmed( renderer, slot, pixels.data(), slot_size,
                                     slot_size, trim_udp || trim_grass || potted_crop || planter_crop,
                                     fit_monster || trim_udp ? &aspect : nullptr );
                if( trimmed && fit_monster ) {
                    fitted_sprite_aspects.emplace( index, aspect );
                }
                if( ( potted_crop || planter_crop ) && !trimmed ) { painted = false; }
            } else if( potted_crop ) {
                painted = false;
            }
        }
        if( !painted && entry.field ) {
            // Sparse packs may omit both the field and its looks_like chain.
            // Retain a readable transparent covering in the native field colour.
            const field_type_str_id definition( entry.field_id );
            if( definition.is_valid() ) {
                const nc_color native = definition->get_intensity_level( entry.field_intensity - 1 ).color;
                const auto &pair = cata_cursesport::colorpairs[native.to_color_pair_index()];
                const SDL_Color shade = windowsPalette[( pair.FG != 0 ? pair.FG : pair.BG ) +
                                                       ( native.is_bold() ? 8 : 0 )];
                SDL_SetRenderDrawColor( renderer, shade.r, shade.g, shade.b, 210 );
                const bool web = entry.field_id.find( "web" ) != std::string::npos;
                const bool debris = entry.field_id.find( "gibs" ) != std::string::npos ||
                                    entry.field_id == "fd_rubble";
                for( int n = 0; n < 4 + 3 * entry.field_intensity; ++n ) {
                    const int x = slot.x + 8 + ( n * 19 ) % 44;
                    const int y = slot.y + 8 + ( n * 29 ) % 44;
                    if( web ) {
                        SDL_RenderLine( renderer, x, slot.y + 5, slot.x + 59 - ( n * 11 ) % 48,
                                            slot.y + 59 );
                        SDL_RenderLine( renderer, slot.x + 5, y, slot.x + 59,
                                            slot.y + 59 - ( n * 13 ) % 48 );
                    } else {
                        const int size = debris ? 4 + n % 5 : 7 + 2 * entry.field_intensity;
                        const SDL_Rect patch{ x - size / 2, y - size / 2, size,
                                              debris ? size : size * 2 / 3 };
                        RenderFillRectPixels( renderer, &patch );
                    }
                }
            }
        } else if( !painted && entry.vehicle ) {
            // VT fallback is a readable neutral solid, not a magenta tile.
            // It must never remove a visible vehicle from the scene.
            ++missing;
            DebugLog( D_INFO, D_MAIN ) << "fp3d: vehicle part missing in selected tileset: " << id;
            SDL_SetRenderDrawColor( renderer, 115, 122, 127, 255 );
            RenderFillRectPixels( renderer, &slot );
        } else if( !painted && ( entry.status || entry.field_sprite >= 0 ) ) {
            // A tileset can intentionally omit this marker: no magenta fallback.
        } else if( !painted && entry.plant ) {
            // Missing cutout vegetation must stay transparent. An opaque
            // debug checker is not foliage and was especially conspicuous
            // when a tree crown spans a second native z-level.
            ++missing;
            DebugLog( D_INFO, D_MAIN ) << "fp3d: plant sprite absent in selected tileset: " << id;
        } else if( !painted ) {
            ++missing;
            DebugLog( D_INFO, D_MAIN ) << "fp3d: missing scene material " << id;
            SDL_SetRenderDrawColor( renderer, 80, 40, 95, 255 );
            for( int y = 0; y < 4; ++y ) {
                for( int x = 0; x < 4; ++x ) {
                    if( ( x + y ) % 2 == 0 ) {
                        const SDL_Rect square{ slot.x + x * 16, slot.y + y * 16, 16, 16 };
                        RenderFillRectPixels( renderer, &square );
                    }
                }
            }
        }
        fp3d_creature_attack::forget_slot( index );
        if( painted && entry.image && ( entry.image->kind == fp3d_snapshot::sprite_kind::monster ||
                                        entry.image->kind == fp3d_snapshot::sprite_kind::item || actor_body ) ) {
            // Once per newly populated atlas slot, including animation frames.
            // Hover/picking only use this CPU bitmask; no per-frame readback.
            std::array<Uint8, slot_size * slot_size * 4> rgba{};
            if( ReadRenderPixels( renderer, &slot, SDL_PIXELFORMAT_RGBA32, rgba.data(), slot_size * 4 ) == 0 ) {
                if( !fit_monster && !symbol && entry.image->kind == fp3d_snapshot::sprite_kind::monster &&
                    remove_monster_shadow( rgba ) ) {
                    replace_slot( renderer, slot, rgba );
                }
                sprite_alpha_mask mask;
                const int inset = actor_body || symbol ? static_cast<int>( material_inset ) : 0;
                const int span = slot_size - 2 * inset;
                mask.width = mask.height = span;
                mask.pixels.resize( span * span );
                for( int y = 0; y < span; ++y ) {
                    for( int x = 0; x < span; ++x ) {
                        mask.pixels[y * span + x] =
                            rgba[( ( y + inset ) * slot_size + x + inset ) * 4 + 3] >= 32;
                    }
                }
                sprite_alpha_masks.insert_or_assign( index, std::move( mask ) );
            }
        } else {
            sprite_alpha_masks.erase( index );
        }
        opaque_slots.set( index, opaque );
        painted_slots.set( index, painted );
        const bool inserted = slots.emplace( id, index ).second;
        if( inserted && id.compare( 0, 8, "$sprite:" ) == 0 ) {
            ++sprite_slots;
        }
        slot_keys.push_back( id );
    }
    // An animated sprite's base key points at its first frame, so a reclaimed
    // frame slot degrades to static art instead of a purple billboard. The
    // alias shares one physical slot and never enters the atlas order.
    for( const auto &alias : animation_aliases ) {
        const auto frame = slots.find( alias.second );
        if( frame != slots.end() ) {
            if( slots.emplace( alias.first, frame->second ).second ) {
                // Animation aliases exclusively use sprite_key's namespace.
                ++sprite_slots;
            }
        }
    }
    // Appending slots preserves every existing UV. Only atlas resets above
    // invalidate cached geometry; a new terrain ID changes its own chunk key.
    SDL_FlushRenderer( renderer );
    DebugLog( D_INFO, D_MAIN ) << "fp3d: material atlas slots=" << slots.size()
                               << ", added=" << pending.size() << ", missing=" << missing;
    return true;
}

void prepare( const fp3d_snapshot::scene_snapshot &scene, const fp3d_snapshot::cell *preview,
              const fp3d_snapshot::sprite *pickup_item, bool iris_glass, bool iris_opaque,
              bool iris_water_bed,
              const std::vector<fp3d_horizons::visible_region> &horizons )
{
    prepare_impl( scene, preview, pickup_item, iris_glass, iris_opaque, iris_water_bed, horizons, false );
}

bool scene_materials_resident( const fp3d_snapshot::scene_snapshot &scene,
                               const std::vector<fp3d_horizons::visible_region> &horizons )
{
    // Only native requests here. The world builder separately validates the
    // active pack's white, glass and water slots before reusing materials.
    return prepare_impl( scene, nullptr, nullptr, false, false, false, horizons, true );
}

std::optional<std::array<float, 3>> vehicle_body_color( const std::string &key )
{
    const auto it = vehicle_colors.find( key );
    if( it == vehicle_colors.end() ) {
        return std::nullopt;
    }
    return it->second;
}

std::optional<std::array<float, 3>> sample_vehicle_paint( const std::uint8_t *rgba,
        int width, int height, int pitch )
{
    if( !rgba || width <= 0 || height <= 0 || pitch / 4 < width ) {
        return std::nullopt;
    }
    // Work in the unlit palette of the source sprite. Neighbour support
    // favours a panel's interior over its one-pixel outline and small decals.
    struct cluster {
        std::array<unsigned, 3> rgb{};
        unsigned weight = 0;
    };
    std::array<cluster, 64> clusters{};
    const int columns = std::min( 16, width );
    const int rows = std::min( 16, height );
    const auto pixel = [&]( int x, int y ) {
        return rgba + y * pitch + x * 4;
    };
    for( int row = 0; row < rows; ++row ) {
        for( int column = 0; column < columns; ++column ) {
            const int x = ( 2 * column + 1 ) * width / ( 2 * columns );
            const int y = ( 2 * row + 1 ) * height / ( 2 * rows );
            const auto *p = pixel( x, y );
            if( p[3] < 160 ) {
                continue;
            }
            unsigned support = 1;
            for( const auto &[dx, dy] : { std::pair{ -1, 0 }, { 1, 0 }, { 0, -1 }, { 0, 1 } } ) {
                if( x + dx < 0 || x + dx >= width || y + dy < 0 || y + dy >= height ) {
                    continue;
                }
                const auto *q = pixel( x + dx, y + dy );
                if( q[3] >= 160 && std::abs( p[0] - q[0] ) <= 40 &&
                    std::abs( p[1] - q[1] ) <= 40 && std::abs( p[2] - q[2] ) <= 40 ) {
                    ++support;
                }
            }
            auto &bin = clusters[( p[0] >> 6 ) * 16 + ( p[1] >> 6 ) * 4 + ( p[2] >> 6 )];
            const unsigned weight = support * support;
            bin.weight += weight;
            for( int channel = 0; channel < 3; ++channel ) {
                bin.rgb[channel] += p[channel] * weight;
            }
        }
    }
    // Combine nearby shade bins around their original centroids. RGB
    // distance keeps unrelated hues and high contrast markings apart.
    cluster dominant;
    for( const auto &seed : clusters ) {
        if( !seed.weight ) {
            continue;
        }
        cluster group;
        for( const auto &bin : clusters ) {
            if( !bin.weight ) {
                continue;
            }
            unsigned distance = 0;
            for( int channel = 0; channel < 3; ++channel ) {
                const int delta = static_cast<int>( seed.rgb[channel] / seed.weight ) -
                                  static_cast<int>( bin.rgb[channel] / bin.weight );
                distance += delta * delta;
            }
            if( distance <= 48 * 48 ) {
                group.weight += bin.weight;
                for( int channel = 0; channel < 3; ++channel ) {
                    group.rgb[channel] += bin.rgb[channel];
                }
            }
        }
        if( group.weight > dominant.weight ) {
            dominant = group;
        }
    }
    if( !dominant.weight ) {
        return std::nullopt;
    }
    const float divisor = 255.f * dominant.weight;
    return std::array<float, 3>{ dominant.rgb[0] / divisor, dominant.rgb[1] / divisor,
                                 dominant.rgb[2] / divisor };
}

SDL_Texture *gpu_colour_atlas( SDL_Renderer *renderer )
{
    if( !renderer || !renderer_owner || renderer_owner->get() != renderer ||
        !SDL_GetGPURendererDevice( renderer ) || !atlas || failed || slots.empty() ) {
        return nullptr;
    }
    return atlas.get();
}

std::optional<uv_rect> lookup_gpu( const std::string &id )
{
    const auto it = slots.find( id );
    if( !atlas || failed || it == slots.end() ) {
        return std::nullopt;
    }
    const float x = ( it->second % slots_per_row ) * slot_size;
    const float y = ( it->second / slots_per_row ) * slot_size;
    const float inset = atlas_inset( id );
    // GPU renderer texture coordinates are normalized; no GL binding scale.
    return uv_rect{ ( x + inset ) / atlas_size, ( y + inset ) / atlas_size,
                    ( x + slot_size - inset ) / atlas_size,
                    ( y + slot_size - inset ) / atlas_size };
}

static std::optional<uv_rect> lookup_painted_gpu( const std::string &id )
{
    const auto slot = slots.find( id );
    return slot != slots.end() && painted_slots[slot->second] ? lookup_gpu( id ) : std::nullopt;
}

std::optional<uv_rect> lookup_horizons_gpu( const std::string &id )
{
    return lookup_painted_gpu( id );
}

const sprite_alpha_mask *plant_alpha( const std::string &key )
{
    const auto slot = slots.find( key );
    if( slot == slots.end() ) { return nullptr; }
    const auto found = plant_alpha_masks.find( slot->second );
    return found == plant_alpha_masks.end() ? nullptr : &found->second;
}

bool gpu_rect_is_opaque( const uv_rect &uv )
{
    if( !( uv.left >= 0 && uv.top >= 0 && uv.right < 1 && uv.bottom < 1 &&
           uv.left < uv.right && uv.top < uv.bottom ) ) {
        return false;
    }
    const auto slot = []( float u, float v ) {
        return static_cast<int>( v * slots_per_row ) * slots_per_row +
               static_cast<int>( u * slots_per_row );
    };
    const auto index = slot( uv.left, uv.top );
    return index == slot( uv.right, uv.bottom ) && opaque_slots[index];
}

std::optional<uv_rect> picket_wood_gpu()
{
    if( fp3d_models::family() ) { return pack_faces( "$fence:t_fence" ).side; }
    if( !selected || selected->get_tileset_id() != "UNDEAD_PEOPLE_BASE" ) {
        return std::nullopt;
    }
    const auto stock = lookup_gpu( "$fence:t_fence" );
    if( !stock ) {
        return std::nullopt;
    }
    const float du = ( stock->right - stock->left ) / 31;
    const float dv = ( stock->bottom - stock->top ) / 31;
    return uv_rect{ stock->left + 4 * du, stock->top + 11 * dv,
                    stock->left + 7 * du, stock->top + 14 * dv };
}

unsigned revision()
{
    return material_revision;
}

std::size_t atlas_slot_count()
{
    return slots.size();
}

std::size_t terrain_atlas_slot_count()
{
    // Sprite slots and aliases can only add to the atlas. Existing terrain
    // UVs stay fixed until revision() changes on a repack or tileset reset.
    return slots.size() - sprite_slots;
}

bool ready()
{
    return atlas && !failed && !slots.empty();
}


std::optional<uv_rect> lookup_auxiliary_uv( const std::string &id )
{
    const auto it = slots.find( id );
    if( !atlas || failed || it == slots.end() ) {
        return std::nullopt;
    }
    // Keep identical texel padding and texture extent as the live
    // colour atlas: same per-material UVs across all three atlas textures.
    const float x = ( it->second % slots_per_row ) * slot_size;
    const float y = ( it->second / slots_per_row ) * slot_size;
    const float inset = atlas_inset( id );
    return uv_rect{ ( x + inset ) / atlas_size * texture_width,
                    ( y + inset ) / atlas_size * texture_height,
                    ( x + slot_size - inset ) / atlas_size * texture_width,
                    ( y + slot_size - inset ) / atlas_size * texture_height };
}

static const fp3d_material_aux::maps *store_auxiliary( const std::string &id, unsigned slot,
        fp3d_material_aux::maps data )
{
    const auto inserted = auxiliary_cache.try_emplace( id, std::move( data ) );
    const auto &maps = inserted.first->second;
    if( inserted.second && maps.width == slot_size && maps.height == slot_size ) {
        const auto where = std::lower_bound( auxiliary_slots.begin(), auxiliary_slots.end(),
        slot, []( const auxiliary_tile &entry, unsigned index ) {
            return entry.slot < index;
        } );
        auxiliary_slots.insert( where, { slot, &maps } );
    }
    return &maps;
}

static const fp3d_material_aux::maps *cache_auxiliary( const std::string &id, unsigned slot,
        const Uint8 *pixels )
{
    const auto cached = auxiliary_cache.find( id );
    if( cached != auxiliary_cache.end() ) {
        return &cached->second;
    }
    return store_auxiliary( id, slot,
                            fp3d_material_aux::generate( id, pixels, slot_size, slot_size, slot_size * 4 ) );
}

void publish_auxiliary( auxiliary_worker::batch batch )
{
    if( batch.revision != material_revision ) {
        return;
    }
    for( auto &tile : batch.tiles ) {
        if( tile.slot < slot_keys.size() && tile.key == slot_keys[tile.slot] &&
            tile.data.width == slot_size && tile.data.height == slot_size ) {
            store_auxiliary( tile.key, tile.slot, std::move( tile.data ) );
        }
    }
}

void process_auxiliary( unsigned revision, const std::vector<unsigned> &indices,
                        const std::uint8_t *pixels, auxiliary_worker *worker )
{
    static_assert( slot_size == auxiliary_worker::edge );
    if( !pixels || revision != material_revision || indices.size() > auxiliary_read_limit ) {
        return;
    }
    if( worker ) {
        auxiliary_worker::batch batch{ revision, {} };
        for( const auto slot : indices ) {
            if( slot >= slot_keys.size() ) {
                return;
            }
            batch.tiles.push_back( { slot, slot_keys[slot], {} } );
        }
        if( worker->submit( std::move( batch ), pixels ) ) {
            return;
        }
    }
    for( size_t i = 0; i < indices.size(); ++i ) {
        cache_auxiliary_readback( revision, indices[i], pixels + i * auxiliary_worker::tile_bytes );
    }
}

void cache_auxiliary_readback( unsigned source_revision, unsigned slot, const Uint8 *pixels )
{
    if( pixels && source_revision == material_revision && slot < slot_keys.size() ) {
        cache_auxiliary( slot_keys[slot], slot, pixels );
    }
}

const fp3d_material_aux::maps *auxiliary( const std::string &id )
{
    // No GPU-side effects until a caller explicitly requests PBR data.
    const auto cached = auxiliary_cache.find( id );
    if( cached != auxiliary_cache.end() ) {
        return &cached->second;
    }
    const auto index = slots.find( id );
    if( index == slots.end() || !atlas || failed || bound || !renderer_owner ||
        !*renderer_owner ) {
        return nullptr;
    }
    SDL_Renderer *renderer = renderer_owner->get();
    saved_renderer_state saved( renderer );
    if( !SDL_SetRenderTarget( renderer, atlas.get() ) ) {
        return nullptr;
    }
    // Reading this *one* existing 64x64 atlas tile is deliberately lazy:
    // no 2048x2048 framebuffer readback on startup or every 3D frame.
    const SDL_Rect region{ static_cast<int>( index->second % slots_per_row ) * slot_size,
                           static_cast<int>( index->second / slots_per_row ) * slot_size,
                           slot_size, slot_size };
    std::array<std::uint8_t, slot_size * slot_size * 4> pixels{};
    SDL_FlushRenderer( renderer );
    if( ReadRenderPixels( renderer, &region, SDL_PIXELFORMAT_RGBA32,
                              pixels.data(), slot_size * 4 ) != 0 ) {
        DebugLog( D_WARNING, D_MAIN ) << "fp3d: auxiliary texture sampling unavailable: "
                                       << SDL_GetError();
        return nullptr;
    }
    return cache_auxiliary( id, index->second, pixels.data() );
}

unsigned prefetch_auxiliary( unsigned budget )
{
    unsigned generated = 0;
    // Deterministic traversal; retry a failed read only after a tileset reset,
    // not on every idle game frame.
    while( auxiliary_cursor < slot_keys.size() && generated < budget ) {
        const std::string &id = slot_keys[auxiliary_cursor++];
        const auto material = fp3d_material_aux::classify( id );
        // Sprite cutouts, water, sky, or unknown keys need no invented bump.
        if( material.normal_strength == 0.0f && material.metallic == 0.0f ) {
            continue;
        }
        if( auxiliary( id ) ) {
            ++generated;
        }
    }
    return generated;
}

std::vector<unsigned> visible_auxiliary_slots( const fp3d_snapshot::scene_snapshot &scene )
{
    if( !atlas || failed || bound ) {
        return {};
    }
    struct candidate {
        int distance = 0;
        std::string id;
        unsigned slot = 0;
    };
    std::vector<candidate> wanted;
    std::unordered_set<std::string> found;
    for( const auto &cell : scene.cells ) {
        if( cell.known != fp3d_snapshot::knowledge::visible || cell.exterior_only ) {
            continue;
        }
        const auto relative = cell.position - scene.origin;
        const int dx = std::abs( relative.x() );
        const int dz = std::abs( relative.y() );
        if( dx > 32 || dz > 32 || std::abs( relative.z() ) > 3 ) {
            continue;
        }
        const std::string key = terrain_key( cell );
        const auto slot = slots.find( key );
        if( slot == slots.end() ||
            auxiliary_cache.find( key ) != auxiliary_cache.end() ||
            !found.insert( key ).second ) {
            continue;
        }
        const auto properties = fp3d_material_aux::classify( key );
        if( properties.normal_strength == 0.0f && properties.metallic == 0.0f ) {
            continue;
        }
        // Priority for nearby wall faces: their large, screen-filling texels
        // make an arbitrary atlas-order warmup particularly ineffective.
        const bool wall = cell.kind == fp3d_snapshot::terrain_kind::wall;
        wanted.push_back( { dx * dx + dz * dz - ( wall ? 8 : 0 ), key, slot->second } );
    }
    std::sort( wanted.begin(), wanted.end(), []( const candidate &a,
    const candidate &b ) {
        return a.distance != b.distance ? a.distance < b.distance :
               a.id < b.id;
    } );
    std::vector<unsigned> requested;
    const size_t count = std::min<size_t>( wanted.size(), auxiliary_read_limit );
    requested.reserve( count );
    for( size_t i = 0; i < count; ++i ) {
        requested.push_back( wanted[i].slot );
    }
    return requested;
}

const std::vector<auxiliary_tile> &auxiliary_tiles()
{
    return auxiliary_slots;
}

std::vector<unsigned> iris_auxiliary_slots()
{
    if( !atlas || failed || bound ) {
        return {};
    }
    std::vector<unsigned> requested;
    std::size_t index = iris_auxiliary_cursor;
    for( ; index < slot_keys.size() && requested.size() < auxiliary_read_limit; ++index ) {
        const auto &key = slot_keys[index];
        if( auxiliary_cache.count( key ) ) {
            continue;
        }
        const auto category = fp3d_material_aux::classify( key ).type;
        if( category != fp3d_material_aux::category::unknown ||
            key.compare( 0, 11, "$furniture:" ) == 0 || key.compare( 0, 6, "$prop:" ) == 0 ) {
            requested.push_back( static_cast<unsigned>( index ) );
        }
    }
    // Advance past confirmed or ineligible slots, never past a request
    // awaiting a successful fenced readback.
    iris_auxiliary_cursor = requested.empty() ? index : requested.front();
    return requested;
}

static furniture_uv furniture_surfaces( const std::string &id, unsigned part_index,
        std::optional<uv_rect> ( *lookup_surface )( const std::string & ) )
{
    // Each additional berth copies four bed parts followed by two guardrails.
    // Keep the two-level ladder out of the third bed's texture range.
    if( part_index >= 16 && part_index < 26 ) {
        const unsigned level = 1 + ( part_index - 16 ) / 6;
        const unsigned piece = ( part_index - 16 ) % 6;
        if( piece < 4 && level < static_cast<unsigned>( fp3d_models::bunk_levels( id ) ) ) {
            part_index = piece;
        }
    }
    const auto crop_surface = []( const uv_rect &art, float x0, float y0, float x1, float y1 ) {
        const float width = ( art.right - art.left ) / 31.f;
        const float height = ( art.bottom - art.top ) / 31.f;
        return uv_rect{ art.left + x0 * width, art.top + y0 * height,
                        art.left + x1 * width, art.top + y1 * height };
    };
    if( fp3d_models::family() ) {
        if( ( ( id == "f_indoor_plant" || id == "f_indoor_plant_y" ) && part_index == 2 ) ||
            ( id.compare( 0, 9, "f_planter" ) == 0 && part_index == 1 ) ) {
            if( const auto soil = lookup_painted_gpu( "t_dirt" ) ) {
                return { soil, soil, soil, soil };
            }
        }
        const bool terrain = id.compare( 0, 2, "f_" ) != 0;
        auto faces = pack_faces( ( terrain ? "$prop:" : "$furniture:" ) + id, part_index );
        if( terrain && !faces.side ) { faces = pack_faces( "$fence:" + id ); }
        return faces;
    }
    auto patch = fp3d_stone::furniture_art( id );
    if( !patch.source ) {
        patch = fp3d_stone::item( id ).art;
    }
    if( patch.source ) {
        if( selected && selected->get_tileset_id() == "UNDEAD_PEOPLE_BASE" ) {
            if( const auto art = lookup_painted_gpu( std::string( "$prop:" ) + patch.source ) ) {
                const auto face = crop_surface( *art, patch.left, patch.top, patch.right, patch.bottom );
                return { face, face, face, face };
            }
        }
        return {};
    }
    if( const auto *prop = fp3d_furniture::world_prop( id ) ) {
        if( !selected || selected->get_tileset_id() != "UNDEAD_PEOPLE_BASE" ) {
            return {};
        }
        if( prop->shape == fp3d_furniture::kind::gap_pot ) {
            if( part_index == 2 ) {
                if( const auto soil = lookup_painted_gpu( "t_dirt" ) ) {
                    return { soil, soil, soil, soil };
                }
            }
            return pack_faces( "$furniture:" + id, part_index );
        }
        const auto panels = pack_faces( std::string( "$prop:" ) + prop->art, part_index );
        if( panels.side ) { return panels; }
        auto art = selected->find_tile_type_by_season( prop->art, season );
        const auto *frames = art ? art->tile().fg.pick( 0 ) : nullptr;
        const auto *sprite = frames && !frames->empty() ? selected->get_tile( frames->front() ) : nullptr;
        if( !sprite ) {
            return {};
        }
        const auto source = lookup_surface( std::string( "$prop:" ) + prop->art );
        if( !source ) {
            return {};
        }
        const auto [width, height] = sprite->dimension();
        const int extent = std::max( width, height );
        const float u = ( source->right - source->left ) * width / ( 31.f * extent );
        const float v = ( source->bottom - source->top ) * height / ( 31.f * extent );
        const float left = ( source->left + source->right - 31.f * u ) * .5f;
        const float top = ( source->top + source->bottom - 31.f * v ) * .5f;
        const auto crop = [&]( const std::array<int, 4> &patch ) {
            return uv_rect{ left + patch[0] * u, top + patch[1] * v,
                            left + patch[2] * u, top + patch[3] * v };
        };
        auto bounds = fp3d_furniture::world_prop_shell( *prop, part_index );
        // These native tiles are continuous materials without a projected
        // silhouette. A wide patch preserves the metal, brick or wood grain.
        const std::string_view stock = prop->art;
        if( stock == "t_metal_floor" || stock == "t_brick_wall" || stock == "t_dirt" ||
            stock == "t_floor" || stock == "t_rock" || stock == "t_dirtmound" ) {
            bounds = { 3, 3, 28, 28 };
        }
        const auto shell = crop( bounds );
        furniture_uv result{ shell, shell, shell, shell };
        if( bounds[3] - bounds[1] >= 5 ) {
            const int cut = bounds[1] + ( bounds[3] - bounds[1] ) / 3;
            result.top = crop( { bounds[0], bounds[1], bounds[2], cut } );
            result.front = crop( { bounds[0], cut + 1, bounds[2], bounds[3] } );
        }
        if( prop->panel_part >= 0 && part_index == static_cast<unsigned>( prop->panel_part ) ) {
            if( prop->shape == fp3d_furniture::kind::prop_irradiator ||
                prop->shape == fp3d_furniture::kind::prop_pedestal ||
                prop->shape == fp3d_furniture::kind::prop_stump ||
                prop->shape == fp3d_furniture::kind::prop_hatch ) {
                result.top = crop( prop->panel );
            } else {
                result.front = crop( prop->panel );
            }
        }
        return result;
    }
    if( fp3d_models::undead() ) {
        const auto faces = pack_faces( "$furniture:" + id, part_index );
        if( faces.side ) { return faces; }
    }
    const auto surface = lookup_surface( "$furniture:" + id );
    furniture_uv result{ surface, surface, surface };
    if( id == "f_cardboard_fort" || id == "f_beaded_door" ||
        id == "f_beaded_door_o" || id == "f_rubble" ) {
        if( !selected || selected->get_tileset_id() != "UNDEAD_PEOPLE_BASE" ) {
            return {};
        }
        const auto furniture_art = lookup_painted_gpu( "$furniture:" + id );
        if( id == "f_cardboard_fort" && furniture_art ) {
            const auto blanket = lookup_painted_gpu( "$prop:blanket" );
            if( blanket ) {
                if( part_index < 5 ) {
                    const auto top = crop_surface( *blanket, 14, 10, 20, 15 );
                    const auto fold = part_index % 2 == 0 ? crop_surface( *blanket, 8, 14, 14, 18 ) :
                                      crop_surface( *blanket, 11, 15, 17, 19 );
                    return { top, fold, fold, fold };
                }
                const auto sheet = part_index == 5 ? crop_surface( *furniture_art, 4, 4, 24, 14 ) :
                                   crop_surface( *furniture_art, 14, 5, 23, 15 );
                return { sheet, sheet, sheet, sheet };
            }
        }
        if( id == "f_beaded_door" || id == "f_beaded_door_o" ) {
            if( const auto wood = lookup_painted_gpu( "$prop:wooden_bead" ) ) {
                const auto bead = crop_surface( *wood, 19, 15, 19, 15 );
                return { bead, bead, bead, bead };
            }
        }
        if( id == "f_rubble" ) {
            const auto rock = lookup_painted_gpu( "$prop:rock" );
            const auto brick = lookup_painted_gpu( "$prop:brick" );
            const auto scrap = lookup_painted_gpu( "$prop:scrap" );
            if( rock && brick && scrap ) {
                const auto face = part_index == 3 || part_index == 4 ?
                                  crop_surface( *brick, 13, 14, 19, 19 ) :
                                  part_index == 5 || part_index == 6 ?
                                  crop_surface( *scrap, 20, 11, 24, 13 ) :
                                  crop_surface( *rock, 11, 10, 17, 15 );
                return { face, face, face, face };
            }
        }
        return {};
    }
    const bool display_rack = id == "f_rack" || id == "f_rack_l" || id == "f_rack_wood";
    const bool utility_shelf = id == "f_utility_shelf";
    const bool entertainment_center = id == "f_entertainment_center";
    const bool terminal = id == "f_console" || id == "f_console_broken";
    const bool clothing_rail = id == "f_clothing_rail";
    const bool mannequin = id == "f_mannequin";
    const bool rebuilt_appliance = id == "f_air_conditioner" || id == "f_water_purifier" || terminal;
    const bool road_barricade = id == "f_barricade_road";
    if( ( display_rack || utility_shelf || entertainment_center || rebuilt_appliance ||
          road_barricade || clothing_rail || mannequin ) &&
        ( !selected || selected->get_tileset_id() != "UNDEAD_PEOPLE_BASE" ) ) {
        return {}; // The 3D parts have their own colors in other tilesets.
    }
    if( ( utility_shelf || entertainment_center || rebuilt_appliance || road_barricade ||
          clothing_rail || mannequin ) &&
        !selected->find_tile_type_by_season( id, season ) ) {
        return {};
    }
    if( !surface || !selected ) {
        return result;
    }
    const bool retro = selected->get_tileset_id() == "retrodays";
    if( !retro && selected->get_tileset_id() != "UNDEAD_PEOPLE_BASE" ) {
        return result;
    }
    const auto *appearance = resolve_vegetation( *selected, id, season );
    const auto uses = [&]( const std::string &base ) {
        return appearance && appearance == resolve_vegetation( *selected, base, season );
    };
    const auto crop = [&]( float x0, float y0, float x1, float y1 ) {
        const float width = surface->right - surface->left;
        const float height = surface->bottom - surface->top;
        // Endpoints are source pixel centres within the padded 32x32 slot.
        return uv_rect{ surface->left + width *x0 / 31,
                        surface->top + height *y0 / 31,
                        surface->left + width *x1 / 31,
                        surface->top + height *y1 / 31 };
    };
    if( retro ) {
        // These 10x10 glyphs have black backgrounds. Sample the ceramic
        // strokes so the 3D fixtures keep their silhouette from every angle.
        if( uses( "f_sink" ) ) {
            result.top = result.front = result.side = crop( 14, 23, 17, 23 );
        } else if( uses( "f_bathtub" ) ) {
            result.top = result.front = result.side = crop( 14, 14, 17, 14 );
        } else if( uses( "f_toilet" ) ) {
            result.top = result.front = result.side = crop( 17, 20, 20, 20 );
        }
        return result;
    }
    if( road_barricade || uses( "f_barricade_road" ) ) {
        // Preserve only the tape from each plank face. The sprite's black
        // silhouette and gaps between planks are not wood surfaces.
        const auto timber = part_index >= 5 ? crop( 3, 25, 3, 26 ) : crop( 4, 12, 4, 12 );
        result.top = result.front = result.side = result.back = timber;
        if( part_index < 3 ) {
            const float row = 12.f + 5.f * part_index;
            result.front = result.back = crop( 6, row, 25, row + 1.f );
        }
        return result;
    }
    if( terminal ) {
        // The original sprite stacks the monitor above the controls.
        // Lay the monitor on the horizontal face and sample plain cabinet pixels below it.
        result.top = crop( 0, 0, 31, 17 );
        result.front = result.side = result.back = crop( 3, 29, 12, 31 );
        return result;
    }
    if( clothing_rail ) {
        const auto metal = crop( 5, 11, 5, 24 );
        const auto rim = crop( 5, 2, 5, 2 );
        const auto rubber = crop( 7, 29, 7, 30 );
        const auto faces = part_index >= 6 ? rubber : metal;
        return { part_index >= 6 ? rubber : rim, faces, faces, faces };
    }
    // A different sprite layout cannot safely use the UDP wood swatches.
    if( mannequin ) {
        return {};
    }
    // The remaining layouts are specific to the Undead People artwork.
    const bool trashcan = uses( "f_trashcan" );
    if( id == "f_bed_frame" ) {
        result.top = result.front = result.side = crop( 6, 6, 19, 14 );
    } else if( id == "f_air_conditioner" ) {
        const auto sheet = crop( 25, 13, 29, 17 );
        const auto dark = crop( 11, 19, 11, 19 );
        result.top = result.front = result.side = sheet;
        if( part_index <= 1 ) {
            result.top = crop( 4, 4, 27, 7 );
        } else if( part_index == 5 ) {
            result.top = result.front = result.side = dark;
        } else if( part_index >= 7 && part_index <= 11 ) {
            result.top = result.front = result.side = crop( 5, 10, 12, 10 );
        }
    } else if( id == "f_water_purifier" ) {
        const auto casing = crop( 25, 6, 29, 14 );
        result.top = result.front = result.side = casing;
        if( part_index == 1 ) {
            result.front = crop( 25, 17, 29, 18 );
        } else if( part_index == 2 ) {
            result.front = crop( 6, 24, 15, 24 );
        } else if( part_index >= 5 && part_index < 20 ) {
            const unsigned piece = ( part_index - 5 ) % 5;
            const auto filter = piece == 0 ? crop( 6, 13, 7, 18 ) :
                                piece == 4 ? crop( 4, 27, 4, 27 ) :
                                crop( 2, 15, 3, 18 );
            result.top = result.front = result.side = filter;
        }
    } else if( trashcan || uses( "f_metal_trashcan" ) ) {
        // Keep the sprite silhouette and its cast shadow off the cylindrical surfaces.
        if( part_index == 1 ) {
            result.top = trashcan ? crop( 13, 11, 17, 13 ) : crop( 12, 5, 20, 10 );
            result.front = result.side = trashcan ? crop( 14, 15, 17, 16 ) : crop( 12, 13, 20, 15 );
        } else if( part_index == 2 ) {
            result.top = result.front = result.side = trashcan ? crop( 13, 27, 17, 28 ) :
                          crop( 13, 26, 19, 27 );
        } else {
            result.top = result.front = result.side = trashcan ? crop( 13, 19, 17, 26 ) :
                          crop( 12, 17, 20, 25 );
        }
    } else if( uses( "f_coffee_table" ) ) {
        // The artwork is a low table silhouette surrounded by transparency.
        // Map the wooden top, apron and leg wood to their physical parts only.
        const auto wood = crop( 3, 14, 5, 18 );
        result.top = result.front = result.side = wood;
        if( part_index == 0 ) {
            result.top = crop( 3, 13, 28, 18 );
            result.front = result.side = crop( 3, 19, 28, 19 );
        }
    } else if( uses( "f_cupboard" ) ) {
        result.top = crop( 1, 1, 30, 9 );
        result.front = crop( 1, 11, 30, 30 );
        result.side = crop( 1, 12, 3, 29 );
    } else if( uses( "f_crate_c" ) ) {
        result.top = crop( 1, 1, 30, 16 );
        result.front = crop( 1, 18, 30, 30 );
        result.side = crop( 2, 19, 4, 29 );
    } else if( uses( "f_crate_o" ) ) {
        result.top = result.front = result.side = crop( 4, 20, 12, 27 );
        if( part_index == 0 ) {
            result.top = crop( 4, 4, 27, 12 );
        } else if( part_index == 4 ) {
            result.front = crop( 2, 19, 29, 29 );
        }
    } else if( uses( "f_solar_unit" ) || uses( "f_solar_unit_v2" ) ) {
        result.top = part_index < 2 ? crop( 3, 8, 6, 20 ) : crop( 15, 5, 16, 22 );
        result.front = result.side = crop( 15, 5, 16, 22 );
    } else if( uses( "f_locker" ) ) {
        // Preserve both doors together on the cabinet front. The top band
        // belongs only on top; a small panel patch supplies unstriped side metal.
        result.top = crop( 5, 1, 26, 8 );
        result.front = crop( 5, 10, 26, 29 );
        result.side = crop( 8, 21, 12, 26 );
    } else if( uses( "f_wardrobe" ) ) {
        result.top = crop( 3, 2, 28, 6 );
        result.front = crop( 3, 9, 28, 30 );
        result.side = crop( 4, 2, 26, 6 );
    } else if( utility_shelf ) {
        // The UDP sprite includes a baked perspective of the entire shelf.
        // Take a metal upright, plastic shelf top, and edge independently.
        if( part_index < 4 ) {
            result.top = result.front = result.side = result.back = crop( 2, 16, 2, 21 );
        } else {
            result.top = crop( 4, 4, 27, 10 );
            result.front = result.side = result.back = crop( 4, 9, 27, 10 );
        }
    } else if( entertainment_center ) {
        // Never sample the transparent television opening or the full baked
        // silhouette on a single board. Use the matching solid wood pieces.
        const auto wood = crop( 7, 3, 24, 6 );
        const auto edge = crop( 2, 12, 5, 14 );
        result = { wood, edge, edge, wood };
        if( part_index == 4 ) {
            result.front = crop( 8, 19, 23, 22 );
        } else if( part_index == 6 || part_index == 7 ) {
            result.front = part_index == 6 ? crop( 7, 25, 16, 29 ) :
                           crop( 17, 25, 24, 29 );
        } else if( part_index >= 5 ) {
            result.front = crop( 8, 6, 23, 7 );
        }
    } else if( display_rack ) {
        // Use opaque upright and board patches from each rack sprite.
        if( part_index < 4 ) {
            result.top = result.front = result.side = crop( 3, 11, 3, 14 );
        } else {
            result.top = crop( 2, 1, 29, 8 );
            result.front = result.side = crop( 5, 2, 26, 3 );
        }
    } else if( uses( "f_bookcase" ) ) {
        // Only the inset backboard carries the books. Uprights and shelf
        // edges remain timber, even where the front is visible edge-on.
        const auto wood = crop( 3, 2, 12, 5 );
        result.top = result.front = result.side = wood;
        if( part_index == 2 ) {
            result.front = crop( 3, 9, 29, 29 );
        } else if( part_index >= 3 ) {
            result.top = crop( 2, 1, 29, 6 );
        }
    } else if( uses( "f_rack" ) ) {
        result.top = crop( 2, 1, 29, 8 );
        result.front = result.side = crop( 1, 10, 2, 28 );
    } else if( uses( "f_dresser" ) ) {
        result.top = crop( 1, 1, 30, 6 );
        result.front = crop( 1, 8, 30, 30 );
        result.side = crop( 11, 9, 19, 14 );
    } else if( uses( "f_sink" ) ) {
        const auto rim = crop( 7, 10, 25, 10 );
        const auto metal = crop( 12, 2, 12, 4 );
        if( part_index == 0 ) {
            result.front = crop( 2, 14, 29, 30 );
            result.side = crop( 3, 16, 6, 28 );
            result.back = result.side;
            result.top = crop( 7, 6, 24, 8 );
        } else if( part_index < 5 ) {
            result.top = result.front = result.side = rim;
        } else {
            result.top = result.front = result.side = metal;
        }
    } else if( uses( "f_toilet" ) ) {
        // The toilet sprite is 64x80 and centered horizontally in the slot.
        const auto porcelain = crop( 14, 19, 17, 22 );
        result.top = result.front = result.side = porcelain;
        if( part_index == 2 ) {
            result.top = crop( 14, 24, 17, 24 );
        }
    } else if( uses( "f_washer" ) || uses( "f_dryer" ) ) {
        result.top = crop( 3, 1, 28, 4 );
        result.front = crop( 1, 6, 30, 30 );
        result.side = crop( 2, 11, 5, 25 );
    } else if( uses( "f_dishwasher" ) ) {
        result.top = crop( 4, 1, 27, 2 );
        result.front = crop( 1, 8, 30, 30 );
        result.side = crop( 3, 12, 6, 24 );
    } else if( uses( "f_woodstove" ) ) {
        const auto metal = crop( 12, 2, 15, 8 );
        result.top = result.front = result.side = metal;
        if( part_index == 0 ) {
            result.front = crop( 10, 13, 22, 25 );
            result.side = crop( 11, 14, 16, 20 );
        } else if( part_index == 1 ) {
            result.top = crop( 11, 11, 20, 12 );
        }
    } else if( uses( "f_oven" ) ) {
        if( part_index == 0 ) {
            result.top = crop( 3, 6, 28, 10 );
            result.front = crop( 1, 11, 30, 30 );
            result.side = crop( 3, 12, 5, 29 );
        } else {
            result.front = crop( 3, 2, 28, 5 );
            result.top = result.side = crop( 4, 2, 6, 4 );
        }
    } else if( uses( "f_glass_fridge" ) ) {
        result.top = result.front = result.side = crop( 2, 21, 29, 29 );
        if( part_index == 1 ) {
            // The upper blue rectangle is the horizontal sliding glass lid.
            result.top = crop( 0, 0, 31, 19 );
            result.front = result.side = crop( 1, 1, 30, 2 );
        }
    } else if( uses( "f_fridge" ) ) {
        // The 64x80 sprite is letterboxed in the atlas. Sample its opaque
        // appliance pixels after that fit, away from the surrounding shadow.
        result.top = crop( 11, 14, 20, 17 );
        result.front = crop( 10, 17, 21, 30 );
        result.side = crop( 14, 19, 18, 22 );
    } else if( uses( "f_sofa" ) ) {
        result.top = part_index >= 3 ? crop( 2, 4, 5, 27 ) : crop( 8, 11, 22, 16 );
        result.front = result.side = crop( 9, 12, 21, 15 );
    } else if( uses( "f_bench" ) ) {
        const auto wood = crop( 8, 7, 23, 25 );
        const auto frame = crop( 1, 8, 4, 24 );
        result.top = result.front = result.side = part_index == 0 || part_index == 3 ? wood : frame;
    } else if( uses( "f_armchair" ) ) {
        const auto fabric = crop( 10, 5, 21, 10 );
        const auto arm = crop( 4, 13, 7, 20 );
        result.top = result.front = result.side = part_index >= 3 ? arm : fabric;
    } else if( uses( "f_fireplace" ) ) {
        const auto stone = crop( 11, 5, 16, 7 );
        result.top = result.front = result.side = stone;
        if( part_index == 3 ) {
            result.front = crop( 12, 14, 16, 14 );
        } else if( part_index == 4 ) {
            result.front = crop( 3, 15, 28, 15 );
        } else if( part_index == 5 ) {
            result.front = crop( 7, 3, 25, 12 );
        }
    } else if( uses( "f_stool" ) ) {
        const auto metal = crop( 15, 23, 16, 25 );
        result.top = result.front = result.side = metal;
        if( part_index == 0 ) {
            result.top = crop( 11, 12, 21, 17 );
            result.front = result.side = crop( 12, 16, 18, 18 );
        }
    } else if( uses( "f_tourist_table" ) ) {
        const auto metal = crop( 7, 23, 7, 27 );
        result.top = result.front = result.side = metal;
        if( part_index == 0 ) {
            result.top = crop( 3, 3, 28, 20 );
            result.front = result.side = crop( 9, 21, 15, 21 );
        }
    } else if( uses( "f_sign" ) || uses( "f_sign_warning" ) ) {
        const auto wood = crop( 15, 21, 16, 28 );
        result.top = result.front = result.side = wood;
        if( part_index == 1 ) {
            result.front = crop( 6, 8, 24, 18 );
        }
    } else if( uses( "f_table" ) ) {
        // Flat overhead grain. Side/legs use a small neutral grain patch.
        result.top = crop( 1, 1, 30, 30 );
        result.front = result.side = crop( 12, 13, 16, 18 );
    } else if( uses( "f_desk" ) ) {
        result.top = crop( 2, 2, 29, 29 );
        result.front = result.side = crop( 9, 12, 13, 18 );
    } else if( uses( "f_counter" ) ) {
        result.top = crop( 2, 2, 29, 29 );
        result.front = result.side = crop( 11, 10, 16, 15 );
    } else if( id == "f_bed_down" || uses( "f_bed" ) || uses( "f_bed_down" ) ) {
        // UndeadPeople bed sprite = top-down mattress weave only; use wood
        // from another real furniture texture for bed frame and four legs.
        const auto table = lookup_surface( "$furniture:f_table" );
        const auto separate = []( const uv_rect &rect, float x0, float y0, float x1, float y1 ) {
            const float du = rect.right - rect.left;
            const float dv = rect.bottom - rect.top;
            return uv_rect{ rect.left + du * x0 / 31, rect.top + dv * y0 / 31,
                            rect.left + du * x1 / 31, rect.top + dv * y1 / 31 };
        };
        const auto wood = table ? std::optional<uv_rect>(
                              separate( *table, 12, 12, 17, 20 ) ) : surface;
        result.top = result.front = result.side = wood;
        if( part_index == 1 ) { // mattress, no fabric on wooden frame
            result.top = crop( 3, 3, 28, 28 );
            result.front = result.side = crop( 13, 11, 19, 17 );
        } else if( part_index == 2 ) { // blanket top
            result.top = crop( 3, 16, 28, 28 );
            result.front = result.side = crop( 13, 12, 19, 17 );
        } else if( part_index == 3 ) { // pillow top
            result.top = crop( 4, 3, 27, 11 );
            result.front = result.side = crop( 12, 10, 17, 13 );
        }
    } else if( id == "f_mailbox" || id == "f_vitrified_mailbox" ) {
        // Small mailbox sprite: red painted box plus a *separate* wooden
        // pedestal. The fake 2D cast shadow is not a 3D material.
        const auto post = crop( 13, 20, 16, 28 );
        result.top = result.front = result.side = post;
        if( part_index == 2 || part_index == 3 ) {
            result.top = crop( 10, 7, 25, 10 );
            result.front = crop( 10, 11, 25, 21 );
            result.side = crop( 10, 12, 15, 18 );
        } else if( part_index == 4 ) {
            result.top = result.front = result.side = crop( 25, 10, 27, 16 );
        }
    } else if( id == "f_utility_pole" ) {
        // The large 2D pole has its own shadow and the ground baked in.
        // Only the vertical trunk is used on the solid wooden column.
        const auto timber = crop( 16, 10, 19, 24 );
        result.top = result.front = result.side = timber;
        if( part_index >= 1 ) {
            result.top = result.front = result.side = crop( 11, 11, 14, 14 );
        }
    } else if( id == "f_battery" ) {
        // A battery has steel outer rails, recessed dark centre and two
        // different indicator lights.  The 2D sprite already contains a
        // pseudo-3D rim: only sample *its corresponding physical component*.
        const auto dark_steel = crop( 3, 9, 5, 22 );
        const auto silver = crop( 8, 4, 23, 6 );
        const auto black = crop( 11, 15, 12, 17 ); // Plain dark panel; no duplicate painted LEDs.
        result.top = result.front = result.side = dark_steel;
        if( part_index == 3 || part_index == 4 ) {
            result.top = result.front = result.side = silver;
        } else if( part_index == 5 ) {
            result.top = result.front = result.side = black;
        } else if( part_index == 6 || part_index == 7 ) {
            result.top = result.front = result.side = crop( 7, 12, 9, 21 );
        } else if( part_index == 8 ) {
            result.top = result.front = result.side = crop( 14, 9, 18, 13 );
        } else if( part_index == 9 ) {
            result.top = result.front = result.side = crop( 14, 18, 18, 22 );
        } else if( part_index >= 10 ) {
            result.top = result.front = result.side = crop( 10, 3, 11, 5 );
        }
    } else if( id == "f_street_light" || id == "f_traffic_light" ||
               id == "f_floor_lamp" || id == "f_floor_lamp_on" ) {
        // Keep the real metal pole neutral; the complete large 2D sprite
        // contains a substantial cast shadow and must not be extruded.
        if( const auto metal = lookup_surface( "t_metal_floor" ) ) {
            result.top = result.front = result.side = metal;
        }
        if( id == "f_street_light" && part_index >= 3 ) {
            result.top = crop( 10, 7, 24, 12 );
            result.front = result.side = crop( 10, 8, 23, 12 );
        } else if( id == "f_traffic_light" && part_index >= 2 ) {
            result.top = crop( 13, 7, 20, 10 );
            result.front = crop( 12, 8, 22, 27 );
            result.side = crop( 12, 11, 14, 23 );
        } else if( id == "f_floor_lamp" || id == "f_floor_lamp_on" ) {
            // The source shade is trapezoidal and the powered frame includes
            // a huge fake 2D light halo.  Only sample opaque shade pixels.
            const auto metal = crop( 14, 20, 18, 25 );
            result.top = result.front = result.side = metal;
            if( part_index == 0 || part_index == 1 ) {
                result.top = crop( 12, 27, 20, 28 );
                result.front = result.side = crop( 12, 28, 20, 30 );
            } else if( part_index == 3 ) {
                result.top = crop( 13, 3, 19, 5 );
                result.front = result.side = crop( 13, 6, 19, 11 );
            } else if( part_index == 4 ) {
                result.top = result.front = result.side = crop( 8, 12, 23, 13 );
            } else if( part_index == 5 ) {
                result.top = result.front = result.side = crop( 13, 3, 19, 4 );
            }
        }
    } else if( uses( "f_workbench" ) ) {
        // Workbench sprite: top-down patterned surface plus a fake shadow.
        const auto wood = crop( 5, 8, 9, 12 );
        result.top = result.front = result.side = wood;
        if( part_index == 0 ) {
            result.top = crop( 2, 2, 27, 27 );
        }
    } else if( uses( "f_displaycase" ) || uses( "f_displaycase_b" ) ) {
        // The actual 2D sprite is front-elevation art: its upper blue area
        // must NOT be turned into an extra glass cabinet. Use only the
        // lower pair of drawers (pixel rows 15..30).
        const auto painted_metal = crop( 11, 16, 16, 20 );
        result.top = result.front = result.side = painted_metal;
        if( part_index == 1 ) {
            result.front = crop( 2, 15, 29, 23 ); // upper drawer
        } else if( part_index == 2 ) {
            result.front = crop( 2, 24, 29, 30 ); // lower drawer
        } else if( part_index == 3 ) {
            result.top = crop( 3, 16, 6, 17 );   // plain cabinet paint; no drawer handles
        }
    } else if( uses( "f_filing_cabinet" ) ) {
        // The 2D sprite contains three drawn drawers, while the desired 3D
        // cabinet has four. Repeat the drawn handle motif on every separate
        // front slab: do not sample the sprite's black left-side shadow.
        const auto steel = crop( 10, 7, 15, 10 );
        result.top = result.front = result.side = steel;
        if( part_index == 1 ) {
            result.top = crop( 8, 5, 23, 9 );
        } else if( part_index >= 2 && part_index <= 5 ) {
            result.front = crop( 8, 13, 22, 17 );
            result.top = crop( 10, 9, 20, 11 );
        }
    } else if( uses( "f_vending_c" ) || uses( "f_vending_o" ) ||
               uses( "f_vending_reinforced" ) ) {
        const bool reinforced = uses( "f_vending_reinforced" );
        // All images are front-elevation 2D drawings with black outside
        // x=6..24. Extract painted chassis, red header, real product window,
        // coin controls and the delivery hatch as distinct 3D faces.
        const auto shell = reinforced ? crop( 9, 3, 14, 5 ) :
                           crop( 10, 3, 15, 5 );
        result.top = result.front = result.side = shell;
        if( part_index == 1 ) {
            result.top = crop( 8, 2, 22, 5 );
            result.front = crop( 8, 3, 22, 6 );
        } else if( part_index == 2 ) {
            result.front = reinforced ? crop( 8, 10, 21, 19 ) :
                           crop( 8, 10, 19, 20 );
            result.top = crop( 9, 9, 19, 11 );
        } else if( part_index == 3 ) {
            result.front = reinforced ? crop( 19, 17, 23, 24 ) :
                           crop( 19, 18, 23, 24 );
        } else if( part_index == 4 ) {
            result.front = crop( 9, 24, 20, 27 );
        } else if( part_index == 5 ) {
            result.front = crop( 8, 27, 23, 29 );
        }
    } else if( uses( "f_piano" ) ) {
        // The sprite is an oblique miniature piano; never stamp the whole
        // isometric drawing onto the top or the vertical body.
        const auto black = crop( 7, 12, 10, 16 );
        result.top = result.front = result.side = black;
        if( part_index == 1 ) {
            result.top = crop( 10, 22, 23, 25 ); // actual white-key strip
            result.front = crop( 10, 24, 23, 25 );
        } else if( part_index == 2 ) {
            result.top = crop( 7, 6, 22, 12 ); // black polished lid
        }
    } else if( uses( "f_pool_table" ) ) {
        // One pure green overhead felt tile; never map the full square as a
        // vertical elevation. The wood is inferred from darker pixel patches.
        const auto rail = crop( 2, 23, 4, 26 );
        result.top = result.front = result.side = rail;
        if( part_index == 1 ) {
            result.top = crop( 3, 3, 28, 28 );
        }
    } else if( uses( "f_anvil" ) ) {
        // Actual forged grey lies in the silhouette's y=17..27 region.
        // Old y=13..17 crops sampled transparent black above the anvil.
        const auto steel = crop( 13, 19, 17, 22 );
        result.top = result.front = result.side = steel;
        if( part_index == 0 || part_index == 1 ) {
            result.front = result.side = crop( 13, 24, 18, 27 );
        } else if( part_index == 3 || part_index == 4 || part_index == 5 ) {
            result.top = crop( 11, 18, 21, 21 );
        }
    } else if( uses( "f_kiln_empty" ) || uses( "f_kiln_full" ) ||
               uses( "f_clay_kiln" ) ) {
        // The source art is a 32x32 2D overhead/oblique sprite. Sample only
        // its actual hand-laid rock pixels for 3D blocks, not the black
        // sprite border or the painted fake hole. Index 0 is the coal bed
        // and 1 is the sooty inner backing; every other part is one stone.
        const auto pale = crop( 22, 18, 27, 21 );
        const auto mid = crop( 4, 19, 8, 22 );
        const auto highlight = crop( 24, 19, 28, 22 );
        if( part_index == 0 ) {
            result.top = crop( 12, 25, 19, 28 );
            result.front = result.side = crop( 11, 22, 20, 24 );
        } else if( part_index == 1 ) {
            result.top = result.front = result.side = crop( 11, 22, 20, 24 );
        } else {
            switch( part_index % 4 ) {
                case 0:
                    result.top = highlight;
                    result.front = mid;
                    result.side = pale;
                    break;
                case 1:
                    result.top = pale;
                    result.front = highlight;
                    result.side = mid;
                    break;
                case 2:
                    result.top = pale;
                    result.front = mid;
                    result.side = highlight;
                    break;
                default:
                    result.top = highlight;
                    result.front = pale;
                    result.side = mid;
                    break;
            }
        }
    } else if( uses( "f_kiln_metal_empty" ) || uses( "f_kiln_metal_full" ) ||
               uses( "f_kiln_portable_empty" ) || uses( "f_kiln_portable_full" ) ) {
        // The steel kiln is a taller appliance with a vent/chimney, not
        // the short round stone brazier. No black background patches.
        const auto shell = crop( 12, 14, 17, 18 );
        result.top = result.front = result.side = shell;
        if( part_index == 5 ) {
            result.front = crop( 8, 20, 15, 26 ); // furnace opening
        } else if( part_index == 6 ) {
            result.front = crop( 5, 17, 7, 24 ); // indicator LEDs
        } else if( part_index == 3 || part_index == 4 ) {
            result.top = result.front = result.side = crop( 19, 7, 21, 13 );
        }
    } else if( uses( "f_tablesaw" ) ) {
        const auto metal = crop( 5, 11, 9, 16 );
        result.top = result.front = result.side = metal;
        if( part_index == 0 ) {
            result.top = crop( 3, 3, 28, 9 );
            result.front = crop( 3, 12, 28, 24 );
        } else if( part_index == 5 ) {
            result.top = result.front = result.side = crop( 13, 3, 18, 8 );
        }
    } else if( uses( "f_planter" ) || uses( "f_planter_harvest" ) ||
               uses( "f_planter_mature" ) || uses( "f_planter_seed" ) ||
               uses( "f_planter_seedling" ) ) {
        // Dark dirt inside a wooden top-down planter, framed with real rails.
        const auto wood = crop( 3, 26, 6, 29 );
        result.top = result.front = result.side = wood;
        if( part_index == 1 ) {
            result.top = crop( 6, 7, 26, 22 );
        } else if( part_index >= 2 ) {
            result.top = crop( 2, 3, 29, 5 );
        }
    } else if( uses( "f_camp_chair" ) ) {
        const auto frame = crop( 7, 4, 7, 11 );
        result.top = result.front = result.side = frame;
        if( part_index == 0 ) {
            result.top = crop( 8, 16, 23, 18 );
            result.front = result.side = crop( 8, 19, 23, 20 );
        } else if( part_index == 1 ) {
            result.front = result.back = crop( 11, 4, 21, 12 );
        }
    } else if( uses( "f_chair" ) ) {
        // The sprite has black outlines on both sides of this wooden leg.
        const auto wood = crop( 6, 24, 6, 28 );
        if( part_index == 0 ) {
            result.top = crop( 7, 17, 24, 18 );
            result.front = crop( 8, 19, 23, 20 );
            result.side = wood;
        } else if( part_index == 1 ) {
            result.top = result.side = wood;
            result.front = crop( 8, 3, 23, 13 );
            result.back = result.front;
        } else {
            result.top = result.front = result.side = wood;
        }
    } else if( const auto catalog = fp3d_furniture::describe( id );
               catalog && static_cast<unsigned>( catalog->shape ) >=
               static_cast<unsigned>( fp3d_furniture::kind::udp_alien ) ) {
        // UndeadPeople art frequently combines a drawn top plane above a
        // frontal pseudo-3D elevation. These must be split in UV space:
        // the whole image must NEVER be wrapped around all six cuboid faces.
        // Our generic extraction keeps the silhouette's top and lower body
        // separate, and supplies narrow neutral material strips for 3D sides.
        const auto &shape = catalog->shape;
        const bool flat = shape == fp3d_furniture::kind::udp_mat ||
                          shape == fp3d_furniture::kind::udp_ground_cable ||
                          shape == fp3d_furniture::kind::udp_alien_scar ||
                          shape == fp3d_furniture::kind::udp_bridge_flat ||
                          shape == fp3d_furniture::kind::udp_ash_decal ||
                          shape == fp3d_furniture::kind::udp_leaf_litter ||
                          shape == fp3d_furniture::kind::udp_rubble;
        const bool bale = shape == fp3d_furniture::kind::udp_hay_bale ||
                          shape == fp3d_furniture::kind::udp_archery_bale;
        const bool chimney = shape == fp3d_furniture::kind::udp_chimney;
        const bool scanner = shape == fp3d_furniture::kind::udp_mri ||
                             shape == fp3d_furniture::kind::udp_ct;
        const auto top = flat ? crop( 2, 2, 29, 29 ) :
                         bale ? crop( 9, 9, 23, 21 ) :
                         scanner ? crop( 8, 4, 25, 14 ) :
                         crop( 5, 3, 26, 11 );
        const auto front = bale ? crop( 7, 9, 26, 26 ) :
                           scanner ? crop( 6, 7, 26, 26 ) :
                           crop( 5, 13, 26, 28 );
        const auto neutral = flat ? top :
                             bale ? crop( 7, 10, 12, 19 ) :
                             scanner ? crop( 3, 13, 7, 22 ) :
                             crop( 9, 16, 13, 22 );
        result.top = top;
        result.front = front;
        result.side = result.back = neutral;
        if( chimney ) {
            // Stone shaft and painted red tile roof are DIFFERENT regions.
            const bool roof = part_index >= 2;
            result.top = roof ? crop( 8, 2, 23, 7 ) : crop( 10, 15, 22, 22 );
            result.front = roof ? crop( 7, 3, 25, 12 ) : crop( 11, 14, 21, 28 );
            result.side = result.back = roof ? crop( 9, 5, 15, 10 ) :
                                                crop( 11, 17, 15, 24 );
        }
        if( shape == fp3d_furniture::kind::udp_archery_bale ) {
            // Use the bulls-eye on the end cap and straw for the curved drum.
            result.front = crop( 6, 9, 26, 26 );
            result.side = result.back = crop( 20, 11, 27, 24 );
        }
        if( shape == fp3d_furniture::kind::udp_punching_bag && part_index >= 3 &&
            part_index <= 4 ) {
            result.top = result.front = result.side = result.back =
                crop( 10, 12, 21, 24 );
        }
        // Supporting legs/bolts/rails use actual color patches, not a tiny
        // repetition of the original entire painted cabinet/medical scanner.
        if( part_index != 0 ) {
            const auto &pieces = fp3d_furniture::parts( shape );
            if( part_index < pieces.size() ) {
                const auto &p = pieces[part_index];
                const bool front_panel = p.z > .20f && p.depth < .20f &&
                                         p.top - p.bottom > .16f;
                if( !chimney ) {
                    result.front = front_panel ? front : neutral;
                    result.top = p.width > .35f && p.depth > .25f ? top : neutral;
                }
            }
        }
    }
    return result;
}


bool has_undead_panels( const std::string &id )
{
    const auto found = slots.find( "$furniture:" + id );
    if( found == slots.end() || !painted_slots[found->second] ) {
        return false;
    }
    const auto *recipe = face_slots[found->second].recipe;
    return recipe && recipe->mask == 8 && recipe->details[0].first >= 0;
}

furniture_uv lookup_furniture_gpu( const std::string &id, unsigned part_index )
{
    return furniture_surfaces( id, part_index, lookup_gpu );
}

furniture_uv vehicle_wire_box_uv( const fp3d_vehicle::part_view &part )
{
    if( !selected || selected->get_tileset_id() != "UNDEAD_PEOPLE_BASE" ||
        !selected->find_tile_type_by_season( "vp_box", season ) ) {
        return {};
    }
    const auto source = lookup_gpu( vehicle_key( part ) );
    if( !source ) { return {}; }
    const float u = ( source->right - source->left ) / 31.f;
    const float v = ( source->bottom - source->top ) / 31.f;
    const auto crop = [&]( int x, int y ) {
        // Sample only the verified opaque texels, excluding the dark outline.
        return uv_rect{ source->left + ( x + .2f ) * u, source->top + ( y + .2f ) * v,
                        source->left + ( x + .8f ) * u, source->top + ( y + .8f ) * v };
    };
    const auto bright = part.broken ? crop( 25, 12 ) : crop( 2, 7 );
    const auto metal = part.broken ? crop( 21, 26 ) : crop( 18, 27 );
    const auto dark = part.broken ? crop( 27, 26 ) : crop( 2, 27 );
    return { bright, metal, dark, metal };
}

furniture_uv rolling_trash_can_uv()
{
    if( !selected || selected->get_tileset_id() != "UNDEAD_PEOPLE_BASE" ||
        !selected->find_tile_type_by_season( "f_recycle_bin", season ) ) {
        return {};
    }
    const auto source = lookup_gpu( rolling_trash_can_art );
    if( !source ) {
        return {};
    }
    const float u = ( source->right - source->left ) / 31.f;
    const float v = ( source->bottom - source->top ) / 31.f;
    const auto crop = [&]( int x0, int y0, int x1, int y1 ) {
        return uv_rect{ source->left + x0 * u, source->top + y0 * v,
                        source->left + x1 * u, source->top + y1 * v };
    };
    // Sample the opaque plastic and lid separately from the pseudo-3D sprite.
    const auto green = crop( 4, 16, 8, 25 );
    return { crop( 13, 3, 15, 5 ), green, green, green };
}

std::optional<std::array<float, 3>> rolling_trash_can_color()
{
    if( selected ) {
        if( auto tile = selected->find_tile_type_by_season( "f_recycle_bin", season ) ) {
            const auto sprites = choose_sprites( tile->tile(), tile->id() );
            return selected->vehicle_swatch( sprites.foreground >= 0 ?
                                              sprites.foreground : sprites.background );
        }
    }
    return std::nullopt;
}

void release()
{
    ++material_revision;
    atlas.reset();
    clear_slots();
    vehicle_colors.clear();
    selected.reset();
    fp3d_models::active.store( fp3d_models::pack::generic );
    renderer_owner = nullptr;
    failed = false;
}
} // namespace fp3d_materials
#endif
