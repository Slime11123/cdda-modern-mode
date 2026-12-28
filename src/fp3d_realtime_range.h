#pragma once

#include "fp3d_camera.h"
#include "fp3d_spell_preview.h"
#include <algorithm>
#include <cmath>
#include <optional>
#include <SDL3/SDL.h>

namespace fp3d_realtime_range
{
inline int radius = 0;
inline bool square_spell = false;

inline int visible_radius( bool aiming, bool overhead, bool has_ranged_mode, int range )
{
    return aiming && overhead && has_ranged_mode && range > 0 ? range : 0;
}

inline SDL_FPoint point_at( float range, int index, int segment_count, bool square = false )
{
    constexpr float tau = 6.283185307179586f;
    const float angle = tau * index / segment_count;
    const float x = std::cos( angle );
    const float y = std::sin( angle );
    if( square ) {
        range /= std::max( std::abs( x ), std::abs( y ) );
    }
    return { range * x, range * y };
}

// Same meaning in the tile renderer, 3D view and remote 2D map.
// A blocked cast takes precedence over a variable outcome.
struct spell_colors {
    SDL_Color area;
    SDL_Color dot;
    SDL_Color target;
    SDL_Color wave;
};

inline spell_colors palette( const fp3d_spell_mode::preview &preview )
{
    if( !preview.valid ) {
        return { { 255, 69, 56, 82 }, { 255, 108, 87, 210 }, { 255, 91, 80, 245 }, { 255, 69, 56, 32 } };
    }
    return { preview.variable ? SDL_Color{ 255, 173, 46, 82 } : SDL_Color{ 41, 194, 255, 82 },
             preview.variable ? SDL_Color{ 255, 185, 64, 210 } : SDL_Color{ 95, 216, 255, 210 },
             { 109, 244, 208, 245 }, { 255, 173, 46, 42 } };
}

template<typename Project>
void draw_spell( SDL_Renderer *renderer, const SDL_Rect &view, int z,
                 const fp3d_spell_mode::preview *preview, Project project )
{
    if( !preview || preview->target.z() != z || view.w <= 0 || view.h <= 0 ) {
        return;
    }
    SDL_Rect old_clip{};
    const bool had_clip = SDL_RenderClipEnabled( renderer );
    SDL_GetRenderClipRect( renderer, &old_clip );
    SDL_Rect clip = view;
    if( had_clip && !SDL_GetRectIntersection( &view, &old_clip, &clip ) ) {
        return;
    }
    SDL_SetRenderClipRect( renderer, &clip );
    Uint8 r, g, b, a;
    SDL_GetRenderDrawColor( renderer, &r, &g, &b, &a );
    SDL_BlendMode blend;
    SDL_GetRenderDrawBlendMode( renderer, &blend );
    SDL_SetRenderDrawBlendMode( renderer, SDL_BLENDMODE_BLEND );
    // Project all four corners, including in isometric and perspective views.
    // A small inset keeps adjacent tiles legible without covering the terrain.
    const auto colors = palette( *preview );
    std::vector<SDL_Vertex> mesh;
    mesh.reserve( ( preview->area.size() + preview->wave.size() ) * 6 );
    std::vector<tripoint_abs_ms> dots;
    const auto fill = [&]( const std::vector<tripoint_abs_ms> &tiles, SDL_Color color, bool mark ) {
        const SDL_FColor tint{ color.r / 255.f, color.g / 255.f, color.b / 255.f, color.a / 255.f };
        for( const auto &p : tiles ) {
            if( p.z() != z ) {
                continue;
            }
            const auto a = project( p, -.46f, -.46f );
            const auto b = project( p, .46f, -.46f );
            const auto c = project( p, .46f, .46f );
            const auto d = project( p, -.46f, .46f );
            if( !a || !b || !c || !d ) {
                continue;
            }
            const auto x = std::minmax( { a->x, b->x, c->x, d->x } );
            const auto y = std::minmax( { a->y, b->y, c->y, d->y } );
            if( x.second < clip.x || x.first >= clip.x + clip.w ||
                y.second < clip.y || y.first >= clip.y + clip.h ) {
                continue;
            }
            // At the horizon the five-pixel dots can merge into an opaque
            // stripe. Retain the translucent ground tint at every scale.
            if( mark && x.second - x.first >= 7.f && y.second - y.first >= 7.f ) {
                dots.push_back( p );
            }
            for( const auto &corner : { *a, *b, *c, *a, *c, *d } ) {
                mesh.push_back( { corner, tint, {} } );
            }
        }
    };
    fill( preview->wave, colors.wave, false );
    fill( preview->area, colors.area, true );
    if( !mesh.empty() ) {
        SDL_RenderGeometry( renderer, nullptr, mesh.data(), static_cast<int>( mesh.size() ), nullptr, 0 );
    }
    const auto mark = [&]( const tripoint_abs_ms &p, bool center ) {
        if( p.z() != z ) {
            return;
        }
        const auto xy = project( p, 0.f, 0.f );
        if( !xy || xy->x < view.x || xy->y < view.y ||
            xy->x >= view.x + view.w || xy->y >= view.y + view.h ) {
            return;
        }
        const float x = xy->x;
        const float y = xy->y;
        if( !center ) {
            const SDL_FRect dot{ x - 2.f, y - 2.f, 5.f, 5.f };
            SDL_RenderFillRect( renderer, &dot );
            return;
        }
        SDL_SetRenderDrawColor( renderer, colors.target.r, colors.target.g, colors.target.b, colors.target.a );
        const SDL_FPoint ring[] = { { x, y - 9 }, { x + 9, y }, { x, y + 9 },
                                    { x - 9, y }, { x, y - 9 } };
        SDL_RenderLines( renderer, ring, 5 );
    };
    SDL_SetRenderDrawColor( renderer, colors.dot.r, colors.dot.g, colors.dot.b, colors.dot.a );
    for( const auto &tile : dots ) {
        mark( tile, false );
    }
    mark( preview->target, true );
    SDL_SetRenderDrawColor( renderer, r, g, b, a );
    SDL_SetRenderDrawBlendMode( renderer, blend );
    SDL_SetRenderClipRect( renderer, had_clip ? &old_clip : nullptr );
}

inline void draw_spell_3d( SDL_Renderer *renderer, const SDL_Rect &view,
                           const tripoint_abs_ms &origin, const fp3d_camera::pose &camera,
                           float aspect, const fp3d_spell_mode::preview *preview )
{
    draw_spell( renderer, view, origin.z(), preview,
    [&]( const tripoint_abs_ms &p, float sx, float sy ) -> std::optional<SDL_FPoint> {
        const auto xy = fp3d_camera::project( camera, aspect, p.x() - origin.x() + sx,
                                            .06f, p.y() - origin.y() + sy );
        if( !xy ) {
            return std::nullopt;
        }
        return SDL_FPoint{ view.x + ( 1.f + ( *xy )[0] ) * .5f * view.w,
                           view.y + ( 1.f - ( *xy )[1] ) * .5f * view.h };
    } );
}

template<typename Project>
void draw( SDL_Renderer *renderer, const SDL_Rect &view, int range, Project project, bool square = false )
{
    if( range <= 0 || view.w <= 0 || view.h <= 0 ) {
        return;
    }
    SDL_Rect old_clip{};
    const bool had_clip = SDL_RenderClipEnabled( renderer );
    SDL_GetRenderClipRect( renderer, &old_clip );
    SDL_Rect clip = view;
    if( had_clip && !SDL_GetRectIntersection( &view, &old_clip, &clip ) ) {
        return;
    }
    SDL_SetRenderClipRect( renderer, &clip );
    SDL_BlendMode old_blend;
    SDL_GetRenderDrawBlendMode( renderer, &old_blend );
    Uint8 red, green, blue, alpha;
    SDL_GetRenderDrawColor( renderer, &red, &green, &blue, &alpha );
    SDL_SetRenderDrawBlendMode( renderer, SDL_BLENDMODE_BLEND );
    SDL_SetRenderDrawColor( renderer, 236, 187, 93, 180 );
    constexpr int segments = 128;
    for( int i = 0; i < segments; i += 2 ) {
        const auto a = project( point_at( range, i, segments, square ) );
        const auto b = project( point_at( range, i + 1, segments, square ) );
        if( a && b ) {
            SDL_RenderLine( renderer, a->x, a->y, b->x, b->y );
        }
    }
    SDL_SetRenderDrawColor( renderer, red, green, blue, alpha );
    SDL_SetRenderDrawBlendMode( renderer, old_blend );
    SDL_SetRenderClipRect( renderer, had_clip ? &old_clip : nullptr );
}
} // namespace fp3d_realtime_range
