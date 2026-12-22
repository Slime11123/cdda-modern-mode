#pragma once

#include <cmath>
#include <optional>

#include <SDL3/SDL_render.h>

#include "fp3d_aim_reticle.h"
#include "reach_feedback.h"

namespace fp3d_aim_reticle
{
inline bool draw( SDL_Renderer *renderer, const SDL_FRect &view, std::optional<float> steadiness,
                  std::optional<SDL_FPoint> center = std::nullopt )
{
    const float x = center ? center->x : view.x + view.w / 2.f;
    const float y = center ? center->y : view.y + view.h / 2.f;
    const float aim = steadiness.value_or( 0.f );
    const float span = std::min( view.w, view.h );
    const auto shape = corners( radius( span, aim ) );
    const float width = std::clamp( span / 540.f, 1.25f, 3.f );
    auto tint = color( aim, steadiness.has_value() );
    switch( modern_reach::reticle ) {
        case modern_reach::cue::empty: tint = { 245, 245, 245 }; break;
        case modern_reach::cue::ready: tint = { 103, 255, 174 }; break;
        case modern_reach::cue::distant: tint = { 255, 222, 107 }; break;
        case modern_reach::cue::blocked: tint = { 255, 100, 83 }; break;
        case modern_reach::cue::off: break;
    }
    // Each segment is a filled strip; a dark, wider pass keeps the shape legible
    // against the sky and brightly lit surfaces. Submit all four corners together.
    std::array<SDL_Vertex, 4 * 4 * 6> vertices{};
    const auto stroke = [&]( float thickness, SDL_FColor color ) {
        std::size_t v = 0;
        for( const auto &corner : shape ) {
            for( std::size_t i = 1; i < corner.size(); ++i ) {
                const auto &a = corner[i - 1];
                const auto &b = corner[i];
                const float dx = b.x - a.x;
                const float dy = b.y - a.y;
                const float half = thickness * .5f / std::hypot( dx, dy );
                const float nx = -dy * half;
                const float ny = dx * half;
                const SDL_FPoint p{ x + a.x + nx, y + a.y + ny };
                const SDL_FPoint q{ x + a.x - nx, y + a.y - ny };
                const SDL_FPoint r{ x + b.x + nx, y + b.y + ny };
                const SDL_FPoint s{ x + b.x - nx, y + b.y - ny };
                for( const SDL_FPoint pt : { p, q, r, r, q, s } ) {
                    vertices[v++] = { pt, color, {} };
                }
            }
        }
        return SDL_RenderGeometry( renderer, nullptr, vertices.data(), static_cast<int>( v ), nullptr, 0 );
    };
    const bool outline = stroke( width + 2.f, { .035f, .027f, .022f, 1.f } );
    const bool ink = stroke( width, { tint[0] / 255.f, tint[1] / 255.f, tint[2] / 255.f, 1.f } );
    // At small resolutions SDL's software rasterizer can round away a
    // sub-two-pixel center mark, so keep a full two-pixel minimum.
    const float dot_size = std::max( 2.f, std::ceil( width ) );
    const SDL_FRect dot_shadow{ x - .5f * dot_size - 1.f, y - .5f * dot_size - 1.f,
                                dot_size + 2.f, dot_size + 2.f };
    const SDL_FRect dot{ x - .5f * dot_size, y - .5f * dot_size, dot_size, dot_size };
    SDL_SetRenderDrawColor( renderer, 16, 14, 12, 255 );
    const bool shadow = SDL_RenderFillRect( renderer, &dot_shadow );
    SDL_SetRenderDrawColor( renderer, 242, 242, 242, 255 );
    return SDL_RenderFillRect( renderer, &dot ) && outline && ink && shadow;
}
} // namespace fp3d_aim_reticle
