#pragma once
#ifndef CATA_SRC_FP3D_IRIS_TANGENTS_H
#define CATA_SRC_FP3D_IRIS_TANGENTS_H

#include "fp3d_geometry.h"

namespace fp3d_iris
{
// Build from final model coordinates so a rotated door, sloped roof, or vehicle
// keeps its tangent aligned to its texture. The indexed model separates UV seams.
inline std::vector<std::uint32_t> packed_mesh_tangents( const fp3d_geometry::mesh &mesh )
{
    using vec3 = std::array<float, 3>;
    struct derivatives {
        vec3 du{};
        vec3 dv{};
    };
    const auto dot = []( const vec3 &a, const vec3 &b ) {
        return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
    };
    std::vector<derivatives> sums( mesh.vertices.size() );
    for( size_t i = 0; i < mesh.indices.size(); i += 3 ) {
        const auto a = mesh.indices[i], b = mesh.indices[i + 1], c = mesh.indices[i + 2];
        const auto &v0 = mesh.vertices[a], &v1 = mesh.vertices[b], &v2 = mesh.vertices[c];
        const float u1 = v1.uv[0] - v0.uv[0], v_1 = v1.uv[1] - v0.uv[1];
        const float u2 = v2.uv[0] - v0.uv[0], v_2 = v2.uv[1] - v0.uv[1];
        const float det = u1 * v_2 - u2 * v_1;
        if( !std::isfinite( det ) || det == 0.f ) {
            continue;
        }
        // The determinant magnitude is a UV-area weight. Only its sign is
        // needed to orient the derivatives toward increasing U and V.
        const float sign = std::copysign( 1.f, det );
        for( size_t axis = 0; axis < 3; ++axis ) {
            const float p1 = v1.position[axis] - v0.position[axis];
            const float p2 = v2.position[axis] - v0.position[axis];
            const float du = sign * ( p1 * v_2 - p2 * v_1 );
            const float dv = sign * ( p2 * u1 - p1 * u2 );
            for( const auto index : { a, b, c } ) {
                sums[index].du[axis] += du;
                sums[index].dv[axis] += dv;
            }
        }
    }
    std::vector<std::uint32_t> packed( mesh.vertices.size() );
    for( size_t i = 0; i < mesh.vertices.size(); ++i ) {
        const vec3 &normal = mesh.vertices[i].normal;
        auto &[tangent, bitangent] = sums[i];
        const float n2 = dot( normal, normal );
        if( !( n2 > 0.f ) ) {
            continue;
        }
        const float projection = dot( normal, tangent ) / n2;
        for( size_t axis = 0; axis < 3; ++axis ) {
            tangent[axis] -= projection * normal[axis];
        }
        const float length2 = dot( tangent, tangent );
        if( !std::isfinite( length2 ) || !( length2 > 0.f ) ) {
            continue;
        }
        const vec3 cross{ tangent[1] * normal[2] - tangent[2] * normal[1],
                          tangent[2] * normal[0] - tangent[0] * normal[2],
                          tangent[0] * normal[1] - tangent[1] * normal[0] };
        const float encode = 127.f / std::sqrt( length2 );
        const auto byte = [encode]( float v ) -> std::uint32_t {
            return static_cast<std::uint8_t>( std::lround( std::clamp( v * encode, -127.f, 127.f ) ) );
        };
        // Iris uses cross(tangent, normal) times W to recover the bitangent.
        const std::uint32_t w = dot( cross, bitangent ) < 0.f ? 129 : 127;
        packed[i] = byte( tangent[0] ) | ( byte( tangent[1] ) << 8 ) |
                    ( byte( tangent[2] ) << 16 ) | ( w << 24 );
    }
    return packed;
}
} // namespace fp3d_iris
#endif // CATA_SRC_FP3D_IRIS_TANGENTS_H
