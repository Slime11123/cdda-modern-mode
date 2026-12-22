#pragma once

#include <cmath>
#include "fp3d_compositor.h"
#include "reach_feedback.h"

namespace modern_reach
{
// Use the rendered sprite centre when the reticle actually touches it.
// The authority still checks the attack arc, distance, vision and terrain.
inline double bearing( const fp3d_targeting::target &hit, double x, double y )
{
    const auto offset = hit.creature_offset.value_or( std::array<float, 2>{} );
    return std::atan2( hit.position.x() + .5 + offset[0] - x,
                       y - hit.position.y() - .5 - offset[1] ) * 57.295779513;
}

cue check_target( avatar &you, map &here, int range,
                  const std::optional<fp3d_targeting::target> &hit );
void play_thrust();
} // namespace modern_reach
