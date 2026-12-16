#pragma once
#ifndef CATA_SRC_FP3D_RELOAD_RING_H
#define CATA_SRC_FP3D_RELOAD_RING_H

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

#include <SDL3/SDL.h>

namespace fp3d_reload_ring
{

inline std::optional<float> progress;

inline std::optional<float> fraction( bool reloading, int total_moves, int moves_left )
{
    if( !reloading || total_moves <= 0 || moves_left <= 0 ) {
        return std::nullopt;
    }
    return 1.f - std::clamp( static_cast<float>( moves_left ) / total_moves, 0.f, 1.f );
}

inline SDL_FPoint arc_point( float x, float y, float radius, float turn )
{
    constexpr float full_turn = 6.283185307179586f;
    const float angle = turn * full_turn;
    return { x + std::sin( angle ) * radius, y - std::cos( angle ) * radius };
}

inline void draw( SDL_Renderer *renderer, const SDL_FRect &view, float x, float y, float scale )
{
    if( !progress ) {
        return;
    }
    const float outer = std::clamp( scale * .23f, 9.f, 22.f );
    const float inner = outer - std::clamp( outer * .25f, 2.6f, 5.f );
    if( x - outer < view.x || x + outer > view.x + view.w ||
        y - outer < view.y || y + outer > view.y + view.h ) {
        return;
    }
    const auto band = [&]( float turn, SDL_FColor color ) {
        constexpr int segments = 40;
        std::array<SDL_Vertex, ( segments + 1 ) * 2> vertices{};
        std::array<int, segments * 6> indices{};
        const int count = std::clamp( static_cast<int>( std::ceil( turn * segments ) ), 1, segments );
        for( int i = 0; i <= count; ++i ) {
            const float t = turn * i / count;
            vertices[2 * i] = { arc_point( x, y, outer, t ), color, {} };
            vertices[2 * i + 1] = { arc_point( x, y, inner, t ), color, {} };
            if( i < count ) {
                const int j = 2 * i;
                const std::array<int, 6> face{ j, j + 1, j + 2, j + 2, j + 1, j + 3 };
                std::copy( face.begin(), face.end(), indices.begin() + 6 * i );
            }
        }
        SDL_RenderGeometry( renderer, nullptr, vertices.data(), 2 * ( count + 1 ),
                            indices.data(), 6 * count );
    };
    band( 1.f, { .10f, .12f, .16f, 1.f } );
    if( *progress > 0.f ) {
        band( *progress, { 1.f, .78f, .28f, 1.f } );
    }
}

} // namespace fp3d_reload_ring
#endif // CATA_SRC_FP3D_RELOAD_RING_H
