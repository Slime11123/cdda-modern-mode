#pragma once
#ifndef CATA_SRC_FP3D_ITEM_FLOAT_H
#define CATA_SRC_FP3D_ITEM_FLOAT_H

#include <chrono>
#include <cmath>
#include <cstdint>

#include "fp3d_snapshot.h"

namespace fp3d_item_float
{
struct offset {
    float x = 0;
    float y = 0;
    float lift = 0;
};

inline std::int64_t clock_ms()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch() ).count();
}

// Sample in absolute world coordinates so camera motion, cache refreshes and
// network updates never restart a wave. The logical item always stays put.
inline offset sample( const tripoint_abs_ms &p, std::int64_t ms )
{
    const double phase = p.x() * .91 + p.y() * .67 + p.z() * .37;
    const double t = ms * .001;
    const double swell = std::sin( t * 2.45 + phase );
    const double ripple = std::sin( t * 3.84 - phase * .74 );
    return { static_cast<float>( .052 * std::cos( t * 1.54 + phase ) ),
             static_cast<float>( .038 * std::sin( t * 1.92 - phase ) ),
             static_cast<float>( .036 + .026 * swell + .009 * ripple ) };
}

inline offset sample( const fp3d_snapshot::sprite &image, std::int64_t ms )
{
    return image.floating_item ? sample( image.position, ms ) : offset{};
}

inline offset overhead( const tripoint_abs_ms &p, std::int64_t ms )
{
    auto wave = sample( p, ms );
    wave.y -= wave.lift - .036f;
    return wave;
}
} // namespace fp3d_item_float
#endif
