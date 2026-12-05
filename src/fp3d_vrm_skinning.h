#pragma once
#ifndef CATA_SRC_FP3D_VRM_SKINNING_H
#define CATA_SRC_FP3D_VRM_SKINNING_H

#include <cstddef>

#include "fp3d_vrm_pose.h"

namespace fp3d_vrm
{

struct skin_vertex {
    vec3 position{};
    vec3 normal{};
    vec4 color{};
    std::array<vec2, uv_sets> uv{};
    std::array<std::uint16_t, joint_weights> joints{};
    std::array<float, joint_weights> weights{};
    std::array<std::uint32_t, 2> morph_range{};
    vec4 tangent{};
    std::uint32_t pmx_skin_mode = 0;
    vec3 sdef_center{};
    vec3 sdef_half_delta{};
};

// Raw input layout for fp3d_vrm_iris_compute.hlsl.
static_assert( sizeof( skin_vertex ) == 172 && offsetof( skin_vertex, normal ) == 12 &&
               offsetof( skin_vertex, color ) == 24 && offsetof( skin_vertex, uv ) == 40 &&
               offsetof( skin_vertex, joints ) == 72 && offsetof( skin_vertex, weights ) == 88 &&
               offsetof( skin_vertex, morph_range ) == 120 &&
               offsetof( skin_vertex, tangent ) == 128 && offsetof( skin_vertex, pmx_skin_mode ) == 144 &&
               offsetof( skin_vertex, sdef_center ) == 148 && offsetof( skin_vertex, sdef_half_delta ) == 160 );

struct pose_joint {
    std::uint32_t node;
    std::optional<std::uint32_t> skin;
    std::uint32_t joint = 0;
};

// Six float4 rows shared with the vertex shader's raw storage buffer.
struct skin_matrices {
    std::array<vec4, 3> position;
    std::array<vec4, 3> normal;
};

static_assert( joint_weights == 8 && sizeof( skin_matrices ) == 96 );

inline void skin_palette( const model &resource, const std::vector<pose_joint> &bindings,
                          const std::vector<matrix4> &world, const vec3 &model_offset,
                          std::vector<skin_matrices> &palette )
{
    palette.resize( bindings.size() );
    for( std::size_t i = 0; i < bindings.size(); ++i ) {
        const auto &binding = bindings[i];
        const auto &node = world[binding.node];
        const auto position = binding.skin ?
                              multiply( node, resource.skins[*binding.skin].inverse_bind[binding.joint] ) : node;
        const auto normal = normal_matrix( position );
        auto &rows = palette[i];
        for( unsigned axis = 0; axis < 3; ++axis ) {
            // The engine looks north (-Z), the VRM 1.0 humanoid looks +Z.
            const float direction = axis == 1 ? 1.f : -1.f;
            rows.position[axis] = { direction * position[axis], direction * position[axis + 4],
                                    direction * position[axis + 8],
                                    direction * position[axis + 12] + model_offset[axis] };
            rows.normal[axis] = { direction * normal[axis], direction * normal[axis + 4],
                                  direction * normal[axis + 8], 0.f };
        }
    }
}

// Evaluate the same linear blend as the vertex shader once at load time
// for model bounds and transparent draw centers.
inline vec3 skin_position( const skin_vertex &vertex, const std::vector<skin_matrices> &palette )
{
    vec3 result{};
    for( std::size_t i = 0; i < vertex.weights.size(); ++i ) {
        const float weight = vertex.weights[i];
        if( weight == 0.f ) {
            continue;
        }
        const auto &rows = palette[vertex.joints[i]].position;
        for( unsigned axis = 0; axis < result.size(); ++axis ) {
            const auto &row = rows[axis];
            result[axis] += weight * ( row[0] * vertex.position[0] + row[1] * vertex.position[1] +
                                       row[2] * vertex.position[2] + row[3] );
        }
    }
    return result;
}

} // namespace fp3d_vrm

#endif // CATA_SRC_FP3D_VRM_SKINNING_H
