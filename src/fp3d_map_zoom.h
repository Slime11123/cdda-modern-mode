#pragma once
#ifndef CATA_SRC_FP3D_MAP_ZOOM_H
#define CATA_SRC_FP3D_MAP_ZOOM_H

#include <algorithm>
#include <array>
#include <cmath>

#include "fp3d_map.h"
#include "imgui/imgui.h"

namespace fp3d_map
{
inline constexpr std::array<int, 4> radii = { 8, 12, 18, 32 };

inline int range_index( int radius )
{
    const auto it = std::lower_bound( radii.begin(), radii.end(), radius );
    return it == radii.end() ? static_cast<int>( radii.size() ) - 1 : it - radii.begin();
}

// Keep the camera in fractions of an overmap tile relative to the latest
// atlas centre. Rebase only near its edges, preserving the exact pixel offset.
inline bool move_view( free_view &view, tripoint_abs_omt &center, int &radius,
                       ImVec2 size, ImVec2 drag, ImVec2 pointer, float wheel )
{
    const float side = std::max( { size.x, size.y, 1.f } );
    const float minimum = side / 58.f;
    const float maximum = side / 6.f;
    if( view.tile <= 0 ) {
        view.tile = std::clamp( std::min( size.x, size.y ) / 25.f, minimum, maximum );
    }
    const float old = view.tile;
    view.tile = std::clamp( old * std::pow( 1.18f, std::clamp( wheel, -8.f, 8.f ) ), minimum, maximum );
    // Keep the world point under the cursor stable when zooming.
    const double zoom = wheel == 0 ? 0. : 1. / old - 1. / view.tile;
    view.x += ( pointer.x - size.x * .5 ) * zoom - drag.x / view.tile;
    view.y += ( pointer.y - size.y * .5 ) * zoom - drag.y / view.tile;
    const double half = side / ( 2. * view.tile );
    const int buffer = std::min( 32, static_cast<int>( std::ceil( half ) ) + 6 );
    // Keep a loaded window while zooming in. This avoids churn on the guest.
    if( radius >= buffer && radius < buffer + 10 &&
        std::abs( view.x ) + half < radius && std::abs( view.y ) + half < radius ) {
        return false;
    }
    const int dx = static_cast<int>( std::round( view.x ) );
    const int dy = static_cast<int>( std::round( view.y ) );
    view.x -= dx;
    view.y -= dy;
    center += tripoint_rel_omt( dx, dy, 0 );
    radius = buffer;
    return true;
}

inline ImVec2 image_origin( const free_view &view, ImVec2 top, ImVec2 size, int radius )
{
    return { top.x + size.x * .5f - static_cast<float>( radius + .5 + view.x ) * view.tile,
             top.y + size.y * .5f - static_cast<float>( radius + .5 + view.y ) * view.tile };
}

// The invisible button owns the drag even if the pointer leaves the canvas.
inline bool drag_canvas( free_view &view, tripoint_abs_omt &center, int &radius,
                         ImVec2 size, float threshold )
{
    const auto &io = ImGui::GetIO();
    const auto top = ImGui::GetItemRectMin();
    const bool hovered = ImGui::IsItemHovered();
    if( hovered ) {
        ImGui::SetItemKeyOwner( ImGuiKey_MouseWheelY );
    }
    ImVec2 drag{};
    if( ImGui::IsItemActive() && ImGui::IsMouseDragging( ImGuiMouseButton_Left, threshold ) ) {
        drag = ImGui::GetMouseDragDelta( ImGuiMouseButton_Left, threshold );
        ImGui::ResetMouseDragDelta( ImGuiMouseButton_Left );
        ImGui::SetMouseCursor( ImGuiMouseCursor_ResizeAll );
    }
    return move_view( view, center, radius, size, drag,
                      { io.MousePos.x - top.x, io.MousePos.y - top.y },
                      hovered && !ImGui::IsItemActive() ? io.MouseWheel : 0.f );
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
