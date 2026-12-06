#pragma once
#ifndef CATA_SRC_FP3D_IRIS_MODEL_RECEIVERS_H
#define CATA_SRC_FP3D_IRIS_MODEL_RECEIVERS_H

#include "fp3d_geometry.h"

namespace fp3d_iris
{
using receiver_column = std::array<int, 2>;

struct receiver_span {
    std::uint32_t first_index = 0;
    std::uint32_t index_count = 0;
    receiver_column column{};
};

struct receiver_spans {
    // A pathological mesh alternating tile on every triangle must not turn
    // into an unbounded number of per-frame color and shadow submissions.
    std::array<receiver_span, 8> spans{};
    std::size_t size = 0;
};

inline receiver_spans partition_receiver_triangles( const fp3d_geometry::mesh &mesh,
        std::uint32_t first, std::uint32_t count )
{
    receiver_spans result;
    if( !count || count % 3 || first > mesh.indices.size() ||
        count > mesh.indices.size() - first ) {
        return result;
    }
    for( std::uint32_t offset = 0; offset < count; offset += 3 ) {
        const std::uint32_t i = first + offset;
        const auto &a = mesh.vertices[mesh.indices[i]].position;
        const auto &b = mesh.vertices[mesh.indices[i + 1]].position;
        const auto &c = mesh.vertices[mesh.indices[i + 2]].position;
        const receiver_column column{
            static_cast<int>( std::floor( ( a[0] + b[0] + c[0] ) / 3.f ) ),
            static_cast<int>( std::floor( ( a[2] + b[2] + c[2] ) / 3.f ) )
        };
        if( result.size && result.spans[result.size - 1].column == column ) {
            result.spans[result.size - 1].index_count += 3;
        } else {
            if( result.size == result.spans.size() ) {
                return {};
            }
            result.spans[result.size++] = { i, 3, column };
        }
    }
    return result;
}

// Index order: anchor, horizontal neighbour, vertical-on-map neighbour,
// diagonal. Do not let a diagonal look through either closed corner edge.
inline std::array<float, 4> avatar_receiver_weights( float x, float z, bool x_open,
        bool z_open, bool diagonal_open )
{
    x = x_open && std::isfinite( x ) ? std::min( std::abs( x ), 1.f ) : 0.f;
    z = z_open && std::isfinite( z ) ? std::min( std::abs( z ), 1.f ) : 0.f;
    const float diagonal = x * z;
    return { ( 1.f - x ) * ( 1.f - z ) + ( diagonal_open ? 0.f : diagonal ),
             x * ( 1.f - z ), ( 1.f - x ) * z, diagonal_open ? diagonal : 0.f };
}

inline std::uint32_t blend_avatar_receiver( const std::array<float, 4> &weights,
        const std::array<std::uint32_t, 4> &samples )
{
    float block = 0.f;
    float sky = 0.f;
    for( std::size_t i = 0; i < samples.size(); ++i ) {
        block += weights[i] * ( samples[i] & 15u );
        sky += weights[i] * ( samples[i] >> 4 );
    }
    return static_cast<std::uint32_t>( std::lround( block ) ) |
           ( static_cast<std::uint32_t>( std::lround( sky ) ) << 4 );
}
} // namespace fp3d_iris

#endif // CATA_SRC_FP3D_IRIS_MODEL_RECEIVERS_H
