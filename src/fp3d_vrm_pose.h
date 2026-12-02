#pragma once
#ifndef CATA_SRC_FP3D_VRM_POSE_H
#define CATA_SRC_FP3D_VRM_POSE_H

#include <vector>

#include "fp3d_vrm_model.h"

namespace fp3d_vrm
{

// glTF node transforms and inverse bind matrices use column-major storage.
matrix4 multiply( const matrix4 &a, const matrix4 &b );
matrix4 local_matrix( const node_transform &pose );
std::optional<node_transform> decompose_local_matrix( const matrix4 &matrix );
std::vector<node_transform> rest_pose( const model &resource );
std::vector<matrix4> world_matrices( const model &resource,
                                     const std::vector<node_transform> *pose = nullptr );
vec3 transform_point( const matrix4 &matrix, const vec3 &position );
matrix4 normal_matrix( const matrix4 &matrix );
vec3 transform_normal( const matrix4 &matrix, const vec3 &normal );
vec3 unit_vector( const vec3 &vector );

} // namespace fp3d_vrm

#endif // CATA_SRC_FP3D_VRM_POSE_H
