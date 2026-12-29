#pragma once
#ifndef CATA_SRC_FP3D_DEBRIS_MOTION_H
#define CATA_SRC_FP3D_DEBRIS_MOTION_H

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string_view>

namespace fp3d_debris
{
// Stable across cameras and clients. Never draw from the simulation RNG.
inline unsigned seed_for( int x, int y, std::string_view tile ) {
    unsigned h = unsigned( x ) * 0x9e3779b9u ^ unsigned( y ) * 0x85ebca6bu;
    for( char c : tile ) {
        h = ( h ^ static_cast<unsigned char>( c ) ) * 16777619u;
    }
    return h;
}

// Brief recoil, overshoot and settle. The map cell and its hitbox stay fixed.
inline int door_offset( float ms, float size ) {
    if( ms <= 0.f || ms >= 240.f ) {
        return 0;
    }
    const float t = ms / 240.f;
    return std::lround( std::clamp( size * .075f, 1.25f, 5.f ) * ( 1.f - t ) *
                        std::sin( 4.f * 3.14159265f * t ) );
}

struct chip {
    float x, y, ground, size, angle, alpha;
    unsigned sample;
};

// Positions and heights are in tile units. Gravity and the post-impact
// rebound use the same acceleration. Horizontal drag saturates at landing.
template<class Emit>
void simulate( unsigned seed, float ms, bool glass, Emit emit ) {
    if( ms < 0.f || ms >= 720.f ) {
        return;
    }
    const auto random = [&]() {
        seed = seed * 1664525u + 1013904223u;
        return ( seed >> 8 ) / 16777216.f;
    };
    const int count = glass ? 22 : 18;
    for( int i = 0; i < count; ++i ) {
        const float direction = ( i + random() ) * 6.2831853f / count;
        const float speed = 1.3f + 3.8f * random();
        const float up = 1.1f + random() * 3.45f;
        const float spin = ( random() - .5f ) * 17.f;
        const float size = ( glass ? .065f : .086f ) + random() * .105f;
        const float life = .56f + .16f * random();
        const float z = .12f + random() * .34f;
        const float time = ms * .001f;
        const float land = ( up + std::sqrt( up * up + 48.f * z ) ) / 24.f;
        const float rebound = .24f * ( 24.f * land - up );
        const float dt = std::max( 0.f, time - land );
        const float lift = time < land ? z + up * time - 12.f * time * time :
                           std::max( 0.f, dt * ( rebound - 12.f * dt ) );
        const float travel = std::min( time, land + rebound / 12.f );
        const float r = .08f + speed * travel / ( 1.f + travel * 2.45f );
        const float floor = .22f + std::sin( direction ) * r * .64f;
        const float alpha = std::clamp( ( life - time ) / .18f, 0.f, 1.f );
        if( alpha > 0 ) {
            emit( chip{ std::cos( direction ) * r, floor - lift, floor,
                        size * ( .55f + .45f * alpha ), direction + spin * travel, alpha, seed } );
        }
    }
}
} // namespace fp3d_debris
#endif
