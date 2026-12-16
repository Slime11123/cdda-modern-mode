#pragma once

#include <cmath>
#include <optional>
#include <SDL3/SDL.h>

namespace fp3d_realtime_range
{
inline int radius = 0;

inline int visible_radius( bool aiming, bool overhead, bool has_ranged_mode, int range )
{
    return aiming && overhead && has_ranged_mode && range > 0 ? range : 0;
}

inline SDL_FPoint point_at( float range, int index, int segment_count )
{
    constexpr float tau = 6.283185307179586f;
    const float angle = tau * index / segment_count;
    return { range * std::cos( angle ), range * std::sin( angle ) };
}

template<typename Project>
void draw( SDL_Renderer *renderer, const SDL_Rect &view, Project project )
{
    if( radius <= 0 || view.w <= 0 || view.h <= 0 ) {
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
        const auto a = project( point_at( radius, i, segments ) );
        const auto b = project( point_at( radius, i + 1, segments ) );
        if( a && b ) {
            SDL_RenderLine( renderer, a->x, a->y, b->x, b->y );
        }
    }
    SDL_SetRenderDrawColor( renderer, red, green, blue, alpha );
    SDL_SetRenderDrawBlendMode( renderer, old_blend );
    SDL_SetRenderClipRect( renderer, had_clip ? &old_clip : nullptr );
}
} // namespace fp3d_realtime_range
