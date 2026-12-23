#pragma once
#ifndef CATA_SRC_FP3D_ATTACK_BAR_H
#define CATA_SRC_FP3D_ATTACK_BAR_H

#include <algorithm>
#include <cmath>
#include <optional>

#include <SDL3/SDL.h>

namespace fp3d_attack_bar
{

inline std::optional<float> progress;

inline SDL_Color health_color( float fraction )
{
    return fraction <= .25f ? SDL_Color{ 219, 70, 61, 255 } :
           fraction <= .55f ? SDL_Color{ 237, 163, 62, 255 } :
           SDL_Color{ 105, 207, 123, 255 };
}

inline void draw_monster( SDL_Renderer *renderer, const SDL_FRect &view, float x, float head,
                          float scale, int hp, int maximum )
{
    if( hp <= 0 || maximum <= 0 ) {
        return;
    }
    const float width = std::clamp( scale * .75f, 24.f, 120.f );
    const float height = std::clamp( scale * .10f, 5.f, 12.f );
    const SDL_FRect track{ std::round( x - width * .5f ), std::round( head - height - 4.f ),
                           width, height };
    if( track.x < view.x || track.y < view.y || track.x + width > view.x + view.w ||
        track.y + height > view.y + view.h ) {
        return;
    }
    const float fraction = std::min( 1.f, static_cast<float>( hp ) / maximum );
    const SDL_Color color = health_color( fraction );
    const SDL_FRect fill{ track.x + 1.f, track.y + 1.f, std::ceil( fraction * ( width - 2.f ) ),
                          height - 2.f };
    SDL_Color old;
    SDL_GetRenderDrawColor( renderer, &old.r, &old.g, &old.b, &old.a );
    SDL_SetRenderDrawColor( renderer, 22, 22, 23, 240 );
    SDL_RenderFillRect( renderer, &track );
    SDL_SetRenderDrawColor( renderer, color.r, color.g, color.b, color.a );
    SDL_RenderFillRect( renderer, &fill );
    SDL_SetRenderDrawColor( renderer, old.r, old.g, old.b, old.a );
}

// Shared by the SDL world views and the guest's ImGui map.
struct warning_bar {
    float width;
    float height;
    float fill;
    SDL_Color color;
};

inline std::optional<warning_bar> warning( float scale, const std::optional<float> &amount,
        bool windup )
{
    if( !windup || !amount ) {
        return std::nullopt;
    }
    const float width = std::clamp( scale * .58f, 16.f, 56.f );
    const float height = std::clamp( scale * .07f, 4.f, 6.f );
    const float fraction = std::clamp( *amount, 0.f, 1.f );
    return warning_bar{ width, height, std::max( 2.f, ( width - 2.f ) * fraction ),
                        fraction >= .7f ? SDL_Color{ 246, 55, 85, 255 } : SDL_Color{ 255, 184, 62, 255 } };
}

inline void draw( SDL_Renderer *renderer, const SDL_FRect &view, float x, float y, float scale,
                  const std::optional<float> &amount = progress, const warning_bar *alert = nullptr )
{
    if( !amount ) {
        return;
    }
    const float width = alert ? alert->width : std::clamp( scale * .72f, 18.f, 76.f );
    const float height = alert ? alert->height : std::clamp( scale * .095f, 4.f, 8.f );
    const SDL_FRect track{ x - width * .5f, y + height, width, height };
    if( track.x < view.x || track.y < view.y || track.x + track.w > view.x + view.w ||
        track.y + track.h > view.y + view.h ) {
        return;
    }
    Uint8 r, g, b, a;
    SDL_GetRenderDrawColor( renderer, &r, &g, &b, &a );
    SDL_SetRenderDrawColor( renderer, 19, 28, 42, 255 );
    SDL_RenderFillRect( renderer, &track );
    if( alert || *amount > 0.f ) {
        const SDL_FRect fill{ track.x + 1.f, track.y + 1.f,
                              alert ? alert->fill : ( width - 2.f ) * *amount, height - 2.f };
        const SDL_Color color = alert ? alert->color : SDL_Color{ 57, 160, 255, 255 };
        SDL_SetRenderDrawColor( renderer, color.r, color.g, color.b, color.a );
        SDL_RenderFillRect( renderer, &fill );
    }
    SDL_SetRenderDrawColor( renderer, r, g, b, a );
}

inline void draw_creature( SDL_Renderer *renderer, const SDL_FRect &view, float x, float y,
                           float scale, const std::optional<float> &amount, bool windup )
{
    if( const auto alert = warning( scale, amount, windup ) ) {
        draw( renderer, view, x, y, scale, amount, &*alert );
    }
}

} // namespace fp3d_attack_bar
#endif // CATA_SRC_FP3D_ATTACK_BAR_H
