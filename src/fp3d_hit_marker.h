#pragma once
#ifndef CATA_SRC_FP3D_HIT_MARKER_H
#define CATA_SRC_FP3D_HIT_MARKER_H

#include <algorithm>
#include <cstdint>
#include <optional>

#include <SDL3/SDL.h>

namespace fp3d_hit_marker
{
inline constexpr std::uint64_t duration_ms = 175;
inline std::optional<std::uint64_t> last_hit;
inline bool pending = false;

inline void reset()
{
    pending = false;
    last_hit.reset();
}

inline void confirm( bool local_player, unsigned int creature_hits, std::uint64_t now )
{
    if( local_player && creature_hits > 0 ) {
        last_hit = now;
    }
}

// Combat and turn processing may take longer than the entire flash. Start
// its clock on presentation, once, even if several pellets connected.
inline void begin_frame( bool three_d, std::uint64_t now )
{
    if( pending ) {
        confirm( three_d, 1, now );
        pending = false;
    }
}

inline float opacity( std::uint64_t now )
{
    if( !last_hit || now < *last_hit || now - *last_hit >= duration_ms ) {
        return 0.f;
    }
    const auto elapsed = now - *last_hit;
    return std::min( 1.f, ( duration_ms - elapsed ) / 110.f );
}

inline void draw( SDL_Renderer *renderer, const SDL_FRect &view, float x, float y,
                  std::uint64_t now )
{
    const float alpha = opacity( now );
    if( alpha <= 0.f ) {
        return;
    }
    const float scale = std::clamp( std::min( view.w, view.h ) / 680.f, .8f, 1.65f );
    const float inner = 4.f * scale;
    const float outer = 12.f * scale;
    if( x - outer < view.x || y - outer < view.y ||
        x + outer >= view.x + view.w || y + outer >= view.y + view.h ) {
        return;
    }
    Uint8 red, green, blue, previous_alpha;
    SDL_BlendMode previous_blend;
    SDL_GetRenderDrawColor( renderer, &red, &green, &blue, &previous_alpha );
    SDL_GetRenderDrawBlendMode( renderer, &previous_blend );
    SDL_SetRenderDrawBlendMode( renderer, SDL_BLENDMODE_BLEND );
    SDL_SetRenderDrawColor( renderer, 255, 241, 213, static_cast<Uint8>( 255.f * alpha ) );
    for( const int sx : { -1, 1 } ) {
        for( const int sy : { -1, 1 } ) {
            SDL_RenderLine( renderer, x + sx * inner, y + sy * inner,
                            x + sx * outer, y + sy * outer );
            SDL_RenderLine( renderer, x + sx * inner + 1.f, y + sy * inner,
                            x + sx * outer + 1.f, y + sy * outer );
        }
    }
    SDL_SetRenderDrawBlendMode( renderer, previous_blend );
    SDL_SetRenderDrawColor( renderer, red, green, blue, previous_alpha );
}
} // namespace fp3d_hit_marker
#endif // CATA_SRC_FP3D_HIT_MARKER_H
