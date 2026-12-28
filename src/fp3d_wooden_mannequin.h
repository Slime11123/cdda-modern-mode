#pragma once
#ifndef CATA_SRC_FP3D_WOODEN_MANNEQUIN_H
#define CATA_SRC_FP3D_WOODEN_MANNEQUIN_H

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#include "fp3d_furniture.h"
#include "fp3d_geometry_curved.h"

namespace fp3d_mannequin
{
// Horizontal sections in centimetres, from the sole upwards. Positive Z faces
// the viewer. Order is shared with f_mannequin in tools/fp3d_undead_faces.py.
struct ring {
    float y, x, z, rx, rz;
};
using profile = std::vector<ring>;

inline const std::array<profile, 19> &pieces()
{
    static const std::array<profile, 19> wood{{
            // Rounded crown, full cheeks and a chin slightly forward of the neck.
            { { 128, 4, 7, 8, 8 }, { 131, 4, 6, 14, 14 }, { 139, 3, 4, 21, 19 },
                { 149, 2, 2, 26, 23 }, { 159, 2, 1, 26, 23 }, { 169, 2, 0, 23, 21 },
                { 176, 2, 0, 17, 16 }, { 179, 2, 0, 12, 11 }, { 180, 2, 0, 6, 6 } },
            { { 120, 0, 0, 10, 9 }, { 126, 0, 1, 8, 8 }, { 135, 1, 2, 9, 9 } },
            // Shoulder line, rib cage, waist and hip block.
            { { 95, 0, 1, 16, 11 }, { 101, 0, 1, 19, 13 }, { 112, 0, 0, 22, 14 },
                { 118, 0, -1, 23, 13 }, { 123, 0, -1, 20, 10 }, { 126, 0, 0, 10, 8 } },
            { { 83, 1, 0, 16, 11 }, { 89, 0, 1, 15, 11 }, { 99, 0, 1, 17, 12 } },
            { { 67, 2, -2, 8, 8 }, { 72, 2, -2, 17, 12 }, { 79, 2, -1, 19, 13 },
                { 85, 1, 0, 16, 11 }, { 87, 1, 0, 14, 10 } },
            // Image left: elbow out, palm turned in towards the hip.
            { { 89, -43, 1, 6, 6 }, { 94, -42, 0, 9, 8 }, { 101, -37, 0, 11, 8 },
                { 114, -26, -1, 11, 9 }, { 120, -24, -1, 8, 7 }, { 123, -23, -1, 4, 4 } },
            { { 73, -43, 12, 6, 5 }, { 81, -45, 8, 8, 8 }, { 91, -44, 2, 8, 8 },
                { 96, -41, 1, 5, 5 } },
            { { 61, -37, 16, 5, 4 }, { 65, -40, 16, 9, 6 }, { 71, -43, 14, 8, 6 },
                { 76, -43, 12, 5, 4 } },
            { { 66, -32, 17, 2, 2 }, { 70, -34, 18, 4, 3 }, { 74, -39, 15, 3, 3 } },
            // Image right: straighter arm with the hand just below the waist.
            { { 91, 33, -3, 5, 5 }, { 97, 32, -3, 7, 7 }, { 113, 28, -3, 9, 9 },
                { 119, 26, -2, 8, 7 }, { 123, 24, -2, 4, 4 } },
            { { 70, 37, 5, 5, 5 }, { 82, 35, 1, 7, 7 }, { 90, 33, -3, 7, 7 },
                { 95, 33, -3, 5, 5 } },
            { { 57, 35, 9, 4, 4 }, { 63, 38, 8, 8, 6 }, { 69, 37, 6, 7, 6 },
                { 73, 37, 5, 5, 4 } },
            { { 60, 30, 10, 2, 2 }, { 65, 30, 11, 4, 3 }, { 69, 34, 9, 3, 3 } },
            // Splayed leading leg, ankle and turned-out toe.
            { { 34, -19, 8, 6, 6 }, { 40, -18, 8, 9, 9 }, { 59, -12, 3, 11, 11 },
                { 69, -9, 0, 11, 11 }, { 76, -8, 0, 8, 8 } },
            { { 6, -31, 6, 5, 5 }, { 13, -29, 6, 6, 6 }, { 28, -24, 5, 9, 9 },
                { 35, -20, 7, 7, 7 }, { 39, -19, 8, 6, 6 } },
            { { 0, -36, 14, 10, 15 }, { 4, -36, 14, 11, 16 }, { 7, -33, 10, 9, 12 },
                { 11, -31, 6, 6, 6 } },
            // The supporting leg sits farther back in the sprite.
            { { 33, 7, -4, 6, 6 }, { 39, 8, -4, 9, 9 }, { 58, 13, -5, 11, 11 },
                { 69, 13, -5, 11, 11 }, { 76, 12, -4, 8, 8 } },
            { { 6, 5, -11, 5, 5 }, { 14, 5, -10, 6, 6 }, { 27, 6, -9, 9, 9 },
                { 34, 7, -5, 7, 7 }, { 38, 7, -4, 6, 6 } },
            { { 0, 10, -3, 10, 15 }, { 4, 10, -3, 11, 16 }, { 7, 7, -7, 9, 12 },
                { 11, 5, -11, 6, 6 } }
        }};
    return wood;
}

// Use the same pose for picking and mesh generation, including both feet.
inline const std::vector<fp3d_furniture::part> &bounds()
{
    static const auto parts = [] {
        std::vector<fp3d_furniture::part> result;
        for( const auto &p : pieces() ) {
            float left = p.front().x, right = left, back = p.front().z, front = back;
            for( const ring &r : p ) {
                left = std::min( left, r.x - r.rx );
                right = std::max( right, r.x + r.rx );
                back = std::min( back, r.z - r.rz );
                front = std::max( front, r.z + r.rz );
            }
            result.push_back( { ( left + right ) / 200, ( back + front ) / 200,
                                ( right - left ) / 100, ( front - back ) / 100,
                                p.front().y / 100, p.back().y / 100, true } );
        }
        return result;
    }();
    return parts;
}

template<typename Sink, typename Faces>
inline void draw( Sink &sink, unsigned index, const Faces &faces )
{
    const profile &p = pieces().at( index );
    using uv = typename decltype( faces.side )::value_type;
    const uv side = faces.side.value_or( uv{ 0, 0, 1, 1 } );
    const uv front = faces.front.value_or( side );
    const uv top = faces.top.value_or( side );
    sink.textured( bool( faces.side ) );
    if( faces.side ) {
        sink.color( 1.f, 1.f, 1.f );
    } else {
        sink.color( .61f, .42f, .25f );
    }
    struct direction {
        float x, z;
    };
    constexpr int sides = 12;
    static constexpr direction circle[] = {
        { 1, 0 }, { .8660254f, .5f }, { .5f, .8660254f }, { 0, 1 },
        { -.5f, .8660254f }, { -.8660254f, .5f }, { -1, 0 }, { -.8660254f, -.5f },
        { -.5f, -.8660254f }, { 0, -1 }, { .5f, -.8660254f }, { .8660254f, -.5f }
    };
    // Project the crown as a single disk and use the rest of the head for
    // the face. Projecting each ring separately would smear the top row.
    const ring &rim = index == 0 ? p[5] : p.back();
    const auto vertex = [&]( const ring &r, direction d, const uv &patch, bool cap ) {
        const ring &disk = index == 0 && r.y >= rim.y ? rim : r;
        const float u = .5f + d.x * .5f * ( cap ? r.rx / disk.rx : 1.f );
        const float v = cap ? .5f + d.z * .5f * r.rz / disk.rz :
                        ( rim.y - r.y ) / ( rim.y - p.front().y );
        sink.texcoord( patch.left + u * ( patch.right - patch.left ),
                       patch.top + v * ( patch.bottom - patch.top ) );
        sink.point( ( r.x + d.x * r.rx ) / 100, r.y / 100, ( r.z + d.z * r.rz ) / 100 );
    };

    sink.begin( fp3d_geometry::primitive::quads );
    for( size_t j = 1; j < p.size(); ++j ) {
        const ring &lo = p[j - 1];
        const ring &hi = p[j];
        const bool crown = lo.y >= rim.y;
        for( int i = 0; i < sides; ++i ) {
            const direction a = circle[i], b = circle[( i + 1 ) % sides];
            // Account for both the taper and lateral displacement of each ring.
            const float nx = ( a.x + b.x ) / ( lo.rx + hi.rx );
            const float nz = ( a.z + b.z ) / ( lo.rz + hi.rz );
            const float dx = hi.x - lo.x + .5f * ( a.x + b.x ) * ( hi.rx - lo.rx );
            const float dz = hi.z - lo.z + .5f * ( a.z + b.z ) * ( hi.rz - lo.rz );
            const float ny = -( nx * dx + nz * dz ) / ( hi.y - lo.y );
            const float length = std::sqrt( nx * nx + ny * ny + nz * nz );
            sink.normal( nx / length, ny / length, nz / length );
            const uv &patch = crown ? top : ( nz > 0 ? front : side );
            vertex( lo, a, patch, crown );
            vertex( hi, a, patch, crown );
            vertex( hi, b, patch, crown );
            vertex( lo, b, patch, crown );
        }
    }
    sink.end();
    for( bool upper : { false, true } ) {
        const ring &r = upper ? p.back() : p.front();
        const uv &patch = upper ? top : side;
        sink.normal( 0, upper ? 1.f : -1.f, 0 );
        sink.begin( fp3d_geometry::primitive::triangle_fan );
        vertex( r, { 0, 0 }, patch, true );
        for( int i = 0; i <= sides; ++i ) {
            vertex( r, circle[( upper ? sides - i : i ) % sides], patch, true );
        }
        sink.end();
    }
}

} // namespace fp3d_mannequin

#endif // CATA_SRC_FP3D_WOODEN_MANNEQUIN_H
