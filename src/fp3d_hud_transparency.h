#pragma once
#ifndef CATA_SRC_FP3D_HUD_TRANSPARENCY_H
#define CATA_SRC_FP3D_HUD_TRANSPARENCY_H

#include <algorithm>

namespace fp3d_hud_transparency
{
inline constexpr char option[] = "FP3D_HUD_TRANSPARENCY";
inline constexpr int minimum = 0;
inline constexpr int maximum = 100;
inline constexpr int default_value = 20;

// Keep the original contrast between information cards and passive panels at
// the default setting, while allowing both to reach either end of the slider.
constexpr int background_alpha( int transparency, int original_alpha )
{
    const int value = std::clamp( transparency, minimum, maximum );
    if( value < default_value ) {
        return 255 - ( ( 255 - original_alpha ) * value + default_value / 2 ) / default_value;
    }
    constexpr int span = maximum - default_value;
    return ( original_alpha * ( maximum - value ) + span / 2 ) / span;
}
} // namespace fp3d_hud_transparency

#endif // CATA_SRC_FP3D_HUD_TRANSPARENCY_H
