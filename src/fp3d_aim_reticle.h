#pragma once

#include <algorithm>
#include <array>
#include <cstddef>

namespace fp3d_aim_reticle
{
// An absent/invalid target is drawn at the widest opening, in neutral gray.
inline float progress( double current, double floor, double ceiling )
{
    const double range = ceiling - floor;
    if( !( range > 0.0 ) ) {
        return 0.f;
    }
    return static_cast<float>( std::clamp( ( ceiling - current ) / range, 0.0, 1.0 ) );
}

struct point {
    float x;
    float y;
};
using corner = std::array<point, 5>;

inline std::array<corner, 4> corners( float radius )
{
    // Rounded chevrons with open gaps between them, mirroring the reference.
    constexpr corner north{{ { -.35f, -.65f }, { -.19f, -.80f }, { 0.f, -1.f },
                              { .19f, -.80f }, { .35f, -.65f } }};
    std::array<corner, 4> result{};
    for( std::size_t i = 0; i < north.size(); ++i ) {
        const float x = north[i].x * radius;
        const float y = north[i].y * radius;
        result[0][i] = { x, y };
        result[1][i] = { -y, x };
        result[2][i] = { -x, -y };
        result[3][i] = { y, -x };
    }
    return result;
}

inline float radius( float viewport_span, float steadiness )
{
    const float open = std::clamp( viewport_span * .046f, 22.f, 68.f );
    return open * ( 1.f - .65f * steadiness );
}

using rgb = std::array<unsigned char, 3>;
inline rgb color( float steadiness, bool valid )
{
    if( !valid ) {
        return { 205, 209, 214 };
    }
    constexpr rgb low{ 255, 117, 102 };
    constexpr rgb mid{ 255, 222, 107 };
    constexpr rgb high{ 103, 255, 174 };
    const bool first = steadiness <= .5f;
    const rgb &from = first ? low : mid;
    const rgb &to = first ? mid : high;
    const float weight = first ? 2.f * steadiness : 2.f * steadiness - 1.f;
    rgb result{};
    for( std::size_t i = 0; i < result.size(); ++i ) {
        result[i] = static_cast<unsigned char>( from[i] + ( to[i] - from[i] ) * weight + .5f );
    }
    return result;
}
} // namespace fp3d_aim_reticle