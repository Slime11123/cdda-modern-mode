#pragma once
#ifndef CATA_SRC_FP3D_VRM_ROTATION_H
#define CATA_SRC_FP3D_VRM_ROTATION_H

#include <algorithm>
#include <cmath>
#include <numeric>

#include "fp3d_vrm_data.h"

namespace fp3d_vrm
{

inline constexpr vec4 identity_rotation{ 0.f, 0.f, 0.f, 1.f };

inline vec4 inverse_rotation( const vec4 &q )
{
    return { -q[0], -q[1], -q[2], q[3] };
}

inline vec4 normalized_rotation( vec4 q )
{
    const float length_squared = std::inner_product( q.begin(), q.end(), q.begin(), 0.f );
    if( !std::isfinite( length_squared ) || length_squared < 1e-12f ) {
        return identity_rotation;
    }
    const float inverse_length = 1.f / std::sqrt( length_squared );
    for( auto &part : q ) {
        part *= inverse_length;
    }
    return q;
}

inline vec4 compose_rotation( const vec4 &a, const vec4 &b )
{
    return { a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1],
             a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
             a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3],
             a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2] };
}

inline vec3 rotate_vector( const vec4 &rotation, const vec3 &vector )
{
    const auto rotated = compose_rotation( compose_rotation( rotation,
                                           { vector[0], vector[1], vector[2], 0.f } ), inverse_rotation( rotation ) );
    return { rotated[0], rotated[1], rotated[2] };
}

inline vec4 interpolate_rotation( const vec4 &start, vec4 finish, const float t )
{
    float cosine = std::inner_product( start.begin(), start.end(), finish.begin(), 0.f );
    if( cosine < 0.f ) {
        for( float &part : finish ) {
            part = -part;
        }
        cosine = -cosine;
    }
    float first = 1.f - t;
    float second = t;
    if( cosine < .9995f ) {
        const float angle = std::acos( std::max( 0.f, cosine ) );
        const float divisor = std::sin( angle );
        first = std::sin( first * angle ) / divisor;
        second = std::sin( second * angle ) / divisor;
    }
    return normalized_rotation( { first * start[0] + second * finish[0], first * start[1] + second * finish[1],
                                  first * start[2] + second * finish[2], first * start[3] + second * finish[3] } );
}

} // namespace fp3d_vrm

#endif // CATA_SRC_FP3D_VRM_ROTATION_H
