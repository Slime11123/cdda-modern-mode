#pragma once
#ifndef CATA_SRC_FP3D_FLING_H
#define CATA_SRC_FP3D_FLING_H

#include <algorithm>
#include <cmath>

namespace fp3d_fling
{
// High five bits of the existing 16-bit posture word, in 4 cm increments.
// Zero also tells client prediction it can resume normal walking.
constexpr int mask = 0xf800;
// Height never exceeds 1.12 m; reserve an otherwise unused top code for
// authority-only ground movement to disable walk prediction without fake lift.
constexpr int ground_motion = mask;
inline int encode( float height, bool ground = false ) {
    if( ground ) {
        return ground_motion;
    }
    return height > 0 ? std::clamp( int( std::lround( height * 25.f ) ), 1, 30 ) << 11 : 0;
}
inline float lift( int flags ) {
    const int motion = flags & mask;
    return motion == ground_motion ? 0.f : ( motion >> 11 ) * .04f;
}
// Storeys are 2.2 m high. Leave room for a standing model and the camera
// collision margin under a roof, preserving the shape of the arc.
inline float clearance( float height, bool covered ) {
    return covered ? height * .30f : height;
}
// A smaller vertical projection keeps the feet near their tile in top-down 2D.
constexpr float sprite_scale = .52f;
} // namespace fp3d_fling
#endif
