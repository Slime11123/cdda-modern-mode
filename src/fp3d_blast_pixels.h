#pragma once
#ifndef CATA_SRC_FP3D_BLAST_PIXELS_H
#define CATA_SRC_FP3D_BLAST_PIXELS_H

#include <algorithm>
#include <cmath>

namespace fp3d_spell_fx
{
constexpr float blast_ms = 720.f;

// A source that vanished cannot keep a recovery pose on the map. Collapse
// its afterimage toward the old position, independently of any destination.
template<class Emit>
void departure_pixels( float ms, bool ascending, bool merging, unsigned hue, unsigned light,
                       Emit emit )
{
    if( ms < 0 || ms >= blast_ms ) {
        return;
    }
    const float t = ms / blast_ms;
    const float fade = std::min( 1.f, ( 1.f - t ) * 2.5f );
    for( int i = 0; i < 20; ++i ) {
        const float a = 2.4f * i + t * ( merging ? 3.f : 1.1f );
        const float r = ( 1.f - t ) * ( 6 + i % 6 );
        const int x = std::lround( r * std::cos( a ) );
        const int y = std::lround( r * std::sin( a ) + ( merging ? 8.f : ascending ? -23.f : -11.f ) * t );
        const int n = 1 + static_cast<int>( ( 1 - t ) * ( 1 + i % 4 ) );
        for( int j = 0; j < n; ++j ) {
            emit( x + ( ascending ? 0 : j ), y + ( ascending ? j : 0 ), j == 0 ? light : hue, fade );
        }
    }
}

// A short, tile-sized sprite burst independent of the lifetime of the
// monster. No gameplay RNG, shrapnel simulation or area-of-effect preview.
template<class Emit>
void blast_pixels( float ms, unsigned hue, unsigned light, Emit emit )
{
    if( ms < 0 || ms >= blast_ms ) {
        return;
    }
    const float t = ms / blast_ms;
    const float spread = 1 - ( 1 - t ) * ( 1 - t );
    const float fade = std::min( 1.f, 1.6f * ( 1 - t ) );
    const auto disk = [&]( float x, float y, float radius, unsigned rgb, float alpha ) {
        const int n = static_cast<int>( radius );
        for( int i = -n; i <= n; ++i ) {
            const int half = static_cast<int>( std::sqrt( radius * radius - i * i ) );
            for( int j = -half; j <= half; ++j ) {
                emit( int( std::round( x ) ) + j, int( std::round( y ) ) + i, rgb, fade * alpha );
            }
        }
    };
    for( int i = 0; i < 12; ++i ) {
        const float theta = i * 2.4f;
        const float r = ( 9 + i % 5 ) * spread;
        const float x = r * std::cos( theta );
        const float y = r * std::sin( theta ) - t * t * 7;
        const float size = ( 2 + i % 3 ) * ( 1 - t );
        disk( x, y, size + 1, t > .51f ? 0x5a5865 : hue, .68f );
        disk( x, y - 1, size, t > .44f ? hue : light, .94f );
    }
    if( t < .44f ) {
        disk( 0, 0, 8 - 17 * t, 0xfffbe1, 1.f );
    }
    for( int i = 0; i < 22; ++i ) {
        const float theta = 2.4f * i + .35f;
        const float r = 4 + ( 12 + i % 7 ) * spread;
        const int x = std::lround( std::cos( theta ) * r );
        const int y = std::lround( std::sin( theta ) * r + t * t * 8 );
        emit( x, y, light, fade );
        emit( x - ( x > 0 ? 1 : -1 ), y, hue, fade );
    }
}
} // namespace fp3d_spell_fx
#endif
