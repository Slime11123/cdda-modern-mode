#pragma once
#ifndef CATA_SRC_FP3D_CAMERA_WATER_H
#define CATA_SRC_FP3D_CAMERA_WATER_H

#include <cmath>

#include "fp3d_camera.h"

namespace fp3d_camera
{
enum class water_cell { dry, shallow, deep, volume };

struct water_sample {
    // An offset surface has a small air gap above it on the lower storey's
    // coordinates. Crossing that gap must not hit the artificial z seam.
    bool clear_recess = false;
    bool submerged = false;
};

template<class ReadColumn>
water_sample sample_water_column( float height, float surface_offset, float shallow_depth,
                                  float deep_depth, ReadColumn &&read )
{
    const int level = static_cast<int>( std::floor( height / floor_height ) );
    const auto here = read( level );
    const auto above = read( level + 1 );
    const float surface = ( level + 1 ) * floor_height + surface_offset;
    const bool surface_above = above == water_cell::shallow || above == water_cell::deep;
    if( here == water_cell::volume ) {
        return { true, !surface_above || height < surface };
    }
    if( surface_above ) {
        const float depth = above == water_cell::deep ? deep_depth : shallow_depth;
        if( height > surface - depth ) {
            return { true, height < surface };
        }
    }
    return {};
}
} // namespace fp3d_camera

#endif // CATA_SRC_FP3D_CAMERA_WATER_H
