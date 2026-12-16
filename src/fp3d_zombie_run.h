#pragma once
#include "fp3d_creature_walk.h"

namespace fp3d_creature_walk
{
inline bool running( int variant )
{
    if( variant < first_profile ) {
        return false;
    }
    const auto id = profiles[variant - first_profile].id;
    return id == "mon_zombie_runner" || id == "mon_zombie_runner_dusted" ||
           id == "mon_zombie_runner_fungalize";
}

template<typename Emit>
void action_mesh( int variant, int frame, bool mirror, Emit emit )
{
    if( !running( variant ) ) {
        mesh( variant, frame, mirror, emit );
        return;
    }
    // Plant, push off, flight, knee drive and reach. Feet alternate by half a cycle.
    struct leg_pose {
        float heel, lift, knee;
    };
    static constexpr leg_pose run[] = {
        { 7, 0, 2 }, { 4, 0, 3 }, { 1, 0, 3 }, { -2, 0, 2 },
        { -5, 0, 1 }, { -8, 1, 0 }, { -10, 3, 1 }, { -10, 5, 2 },
        { -8, 6, 3 }, { -6, 6, 4 }, { -3, 5, 5 }, { 0, 5, 5 },
        { 4, 5, 4 }, { 7, 5, 3 }, { 9, 4, 2 }, { 9, 2, 1 }
    };
    constexpr float bounce[] = { -1, 0, 1, 1, 0, -1, -2, -2 };
    const float bob = bounce[frame % 8];
    const auto strip = [&]( float l, float r, float top, float bottom, auto deform ) {
        if( mirror ) {
            std::swap( l, r );
        }
        const auto vertex = [&]( float x, float y ) {
            const auto [dx, dy] = deform( x, y );
            emit( ( mirror ? 32 - x : x ) / 32, y / 32,
                  ( mirror ? 32 - x - dx : x + dx ) / 32, ( y + dy ) / 32 );
        };
        vertex( l, bottom );
        vertex( r, bottom );
        vertex( r, top );
        vertex( l, top );
    };
    // The rear arm occupies x=6..14, well inside the transparent margin.
    // Swing the elbow and wrist around the shoulder instead of the tile edge.
    constexpr float swing[] = { -4, -3, -1, 1, 3, 5, 6, 6, 5, 4, 2, 0, -2, -4, -5, -5 };
    const float reach = swing[frame];
    const auto lean = []( float y ) { return ( 22 - y ) * .11f; };
    const auto body = [&]( float, float y ) {
        return std::pair<float, float>{ lean( y ), bob };
    };
    strip( 10, 32, 0, 10, body );
    strip( 20, 32, 10, 15, body );
    strip( 20, 32, 15, 21, [&]( float x, float ) {
        const float extension = ( x - 20 ) / 12;
        return std::pair<float, float>{ .55f - extension * reach * .55f,
               bob + extension * reach * .45f };
    } );
    // Keep a continuous chest behind the moving upper arm.
    strip( 14, 20, 10, 19, [&]( float x, float y ) {
        return std::pair<float, float>{ lean( y ) - ( x == 14 && y == 19 ? 5.f : 0.f ), bob };
    } );
    strip( 7, 19, 19, 22, body );
    // Row 22 already contains the bent thigh. Move it with the leg and
    // exclude isolated atlas pixels outside the two sole boundaries.
    for( bool near : { false, true } ) {
        const auto &leg = run[( frame + ( near ? 0 : 8 ) ) % 16];
        const float foot_x = near ? 3.f : 17.f;
        const float foot_y = near ? 30.f : 32.f;
        const int bands = near ? 4 : 5;
        for( int j = 0; j < bands; ++j ) {
            strip( near ? ( j == 0 ? 6 : 1 ) : 13, near ? 12 : 21, 22 + j * 2, 24 + j * 2,
            [&]( float, float y ) {
                const float f = ( y - 22 ) / ( foot_y - 22 );
                const float bend = 4 * f * ( 1 - f ) * leg.knee * .75f;
                return std::pair<float, float>{ f * ( 12 + leg.heel - foot_x ) + bend,
                       ( 1 - f ) * bob + f * ( 32 - foot_y - leg.lift * .82f ) };
            } );
        }
    }
    for( int j = 0; j < 2; ++j ) {
        strip( 6, 15, j == 0 ? 10 : 15, j == 0 ? 15 : 19, [&]( float, float y ) {
            const float f = ( y - 10 ) / 9;
            return std::pair<float, float>{ lean( y ) + reach * f,
                   bob + f * ( 1.5f - std::abs( reach ) * .3f ) };
        } );
    }
}
} // namespace fp3d_creature_walk
