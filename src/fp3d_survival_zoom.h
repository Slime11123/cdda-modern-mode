#pragma once
#ifndef CATA_SRC_FP3D_SURVIVAL_ZOOM_H
#define CATA_SRC_FP3D_SURVIVAL_ZOOM_H

#include <algorithm>
#include <array>

namespace fp3d_survival_zoom
{
inline constexpr char option[] = "FP3D_SURVIVAL_UI_SCALE";
inline constexpr std::array<int, 3> percents = { 100, 125, 150 };

constexpr int index( int percent )
{
    percent = std::clamp( percent, percents.front(), percents.back() );
    return ( percent - percents.front() + 12 ) / 25;
}
}
#endif // CATA_SRC_FP3D_SURVIVAL_ZOOM_H
