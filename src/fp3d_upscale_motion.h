#pragma once
#ifndef CATA_SRC_FP3D_UPSCALE_MOTION_H
#define CATA_SRC_FP3D_UPSCALE_MOTION_H

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>

#include "fp3d_gpu_camera_math.h"

namespace fp3d_upscale
{
using fp3d_gpu_camera_math::matrix4;

inline matrix4 multiply( const matrix4 &a, const matrix4 &b )
{
    matrix4 result;
    for( int row = 0; row < 4; ++row ) {
        for( int column = 0; column < 4; ++column ) {
            for( int source = 0; source < 4; ++source ) {
                result.elements[4 * row + column] += a.elements[4 * row + source] *
                                                       b.elements[4 * source + column];
            }
        }
    }
    return result;
}

inline std::optional<matrix4> inverse( const matrix4 &source )
{
    double augmented[4][8]{};
    for( int row = 0; row < 4; ++row ) {
        for( int column = 0; column < 4; ++column ) {
            augmented[row][column] = source.elements[4 * row + column];
        }
        augmented[row][row + 4] = 1.;
    }
    for( int column = 0; column < 4; ++column ) {
        int pivot = column;
        for( int row = column + 1; row < 4; ++row ) {
            if( std::abs( augmented[row][column] ) > std::abs( augmented[pivot][column] ) ) {
                pivot = row;
            }
        }
        const double divisor = augmented[pivot][column];
        if( !std::isfinite( divisor ) || std::abs( divisor ) < 1.e-10 ) {
            return std::nullopt;
        }
        std::swap( augmented[pivot], augmented[column] );
        for( auto &value : augmented[column] ) {
            value /= divisor;
        }
        for( int row = 0; row < 4; ++row ) {
            if( row != column ) {
                const double scale = augmented[row][column];
                for( int i = 0; i < 8; ++i ) {
                    augmented[row][i] -= scale * augmented[column][i];
                }
            }
        }
    }
    matrix4 result;
    for( int row = 0; row < 4; ++row ) {
        for( int column = 0; column < 4; ++column ) {
            result.elements[4 * row + column] = augmented[row][column + 4];
        }
    }
    return result;
}

inline matrix4 jittered( matrix4 view, float x, float y, unsigned width, unsigned height )
{
    if( !width || !height ) {
        return view;
    }
    for( int column = 0; column < 4; ++column ) {
        view.elements[column] += 2.f * x / width * view.elements[12 + column];
        view.elements[4 + column] -= 2.f * y / height * view.elements[12 + column];
    }
    return view;
}

inline std::optional<matrix4> previous_from_current(
    const matrix4 &current_jittered, const matrix4 &previous_view,
    const std::array<float, 3> &current_origin_in_previous )
{
    const auto unproject = inverse( current_jittered );
    if( !unproject ) {
        return std::nullopt;
    }
    const matrix4 shift{ { 1, 0, 0, current_origin_in_previous[0],
                          0, 1, 0, current_origin_in_previous[1],
                          0, 0, 1, current_origin_in_previous[2],
                          0, 0, 0, 1 } };
    return multiply( previous_view, multiply( shift, *unproject ) );
}

// Matrix is previous unjittered clip space from current jittered clip space.
// Output is previous minus current in *render pixels*, positive Y downward.
inline std::optional<std::array<float, 2>> static_motion(
    const matrix4 &reproject, float depth, float x, float y, float width, float height,
    const std::array<float, 2> &jitter )
{
    if( !( depth >= 0.f && depth < 1.f ) || !( width > 0.f && height > 0.f ) ) {
        return std::nullopt;
    }
    const auto previous = reproject.transform( 2.f * x / width - 1.f, 1.f - 2.f * y / height, depth );
    if( !std::isfinite( previous[3] ) || previous[3] <= 1.e-5f ) {
        return std::nullopt;
    }
    const float dx = ( .5f + .5f * previous[0] / previous[3] ) * width - x + jitter[0];
    const float dy = ( .5f - .5f * previous[1] / previous[3] ) * height - y + jitter[1];
    if( !std::isfinite( dx ) || !std::isfinite( dy ) ||
        std::abs( dx ) > width || std::abs( dy ) > height ) {
        return std::nullopt;
    }
    return std::array<float, 2>{ dx, dy };
}
} // namespace fp3d_upscale
#endif // CATA_SRC_FP3D_UPSCALE_MOTION_H
