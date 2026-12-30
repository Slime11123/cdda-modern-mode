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
    for( std::uint32_t offset = 0; offset < count; ) {
        const std::uint32_t i = first + offset;
        const auto base = mesh.indices[i];
        const auto &a = mesh.vertices[base];
        const auto &b = mesh.vertices[mesh.indices[i + 1]];
        const auto &c = mesh.vertices[mesh.indices[i + 2]];
        // primitive_mesh_sink emits each planar body panel as ABC, ACD.
        // Separate triangle centroids can fall on opposite sides of a roof
        // or doorway. Keep one receiver across that artificial diagonal.
        const bool panel = count - offset >= 6 &&
                           ( count - offset == 6 || mesh.indices[i + 6] != base ) &&
                           mesh.indices[i + 1] == base + 1 &&
                           mesh.indices[i + 2] == base + 2 && mesh.indices[i + 3] == base &&
                           mesh.indices[i + 4] == base + 2 && mesh.indices[i + 5] == base + 3 &&
                           a.normal == b.normal && a.normal == c.normal &&
                           a.normal == mesh.vertices[base + 3].normal;
        const auto coordinate = [&]( std::size_t axis ) {
            const float sum = a.position[axis] + b.position[axis] + c.position[axis];
            const float center = panel ? ( sum + mesh.vertices[base + 3].position[axis] ) * .25f :
                                 sum / 3.f;
            return static_cast<int>( std::floor( center ) );
        };
        const receiver_column column{ coordinate( 0 ), coordinate( 2 ) };
        const std::uint32_t length = panel ? 6 : 3;
        if( result.size && result.spans[result.size - 1].column == column ) {
            result.spans[result.size - 1].index_count += length;
        } else {
            if( result.size == result.spans.size() ) {
                return {};
            }
            result.spans[result.size++] = { i, length, column };
        }
        offset += length;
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
