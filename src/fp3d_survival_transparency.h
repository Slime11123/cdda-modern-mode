#pragma once
#ifndef CATA_SRC_FP3D_SURVIVAL_TRANSPARENCY_H
#define CATA_SRC_FP3D_SURVIVAL_TRANSPARENCY_H

#include <algorithm>

namespace fp3d_survival_transparency
{
inline constexpr char option[] = "FP3D_SURVIVAL_TRANSPARENCY";
inline constexpr int minimum = 0;
inline constexpr int maximum = 75;
inline constexpr int default_value = 35;

constexpr float window_opacity( int transparency )
{
    return ( 100 - std::clamp( transparency, minimum, maximum ) ) / 100.f;
}

// Tooltips and floating menus need a solid backdrop over lists and text.
constexpr float popup_opacity( int transparency )
{
    return 1.f - ( 1.f - window_opacity( transparency ) ) * .25f;
}

constexpr float child_opacity( int transparency )
{
    // The child sits over the root background. Fade it faster to limit stacked opacity.
    const float opacity = window_opacity( transparency );
    return opacity * opacity;
}
}

#endif // CATA_SRC_FP3D_SURVIVAL_TRANSPARENCY_H
