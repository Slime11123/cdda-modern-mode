#pragma once
#ifndef CATA_SRC_FP3D_MAP_ZOOM_H
#define CATA_SRC_FP3D_MAP_ZOOM_H

#include <algorithm>
#include <array>
#include <cmath>

#include "imgui/imgui.h"

namespace fp3d_map
{
inline constexpr std::array<int, 4> radii = { 8, 12, 18, 32 };

inline int range_index( int radius )
{
    const auto it = std::lower_bound( radii.begin(), radii.end(), radius );
    return it == radii.end() ? static_cast<int>( radii.size() ) - 1 : it - radii.begin();
}

// Call immediately after the map canvas item. Leave the marker and objective lists scrollable.
inline bool zoom_canvas( int &radius )
{
    if( !ImGui::IsItemHovered() || ImGui::IsItemActive() ) {
        return false;
    }
    ImGui::SetItemKeyOwner( ImGuiKey_MouseWheelY );
    const float wheel = ImGui::GetIO().MouseWheel;
    if( wheel == 0 ) {
        return false;
    }
    const int last = static_cast<int>( radii.size() ) - 1;
    const int steps = std::clamp( static_cast<int>( std::abs( wheel ) ), 1, last );
    const int index = std::clamp( range_index( radius ) + ( wheel > 0 ? -steps : steps ), 0, last );
    if( radii[index] == radius ) {
        return false;
    }
    radius = radii[index];
    return true;
}
} // namespace fp3d_map

#endif // CATA_SRC_FP3D_MAP_ZOOM_H
