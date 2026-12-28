#pragma once
#ifndef CATA_SRC_FP3D_SPELL_MAP_H
#define CATA_SRC_FP3D_SPELL_MAP_H

#include <algorithm>

#include "fp3d_realtime_range.h"
#include "imgui/imgui.h"

namespace fp3d_realtime_range
{
template<typename Project>
void draw_spell_map( ImDrawList &list, const fp3d_spell_mode::preview &preview, float size,
                     Project screen )
{
    const auto rgba = []( SDL_Color c ) {
        return IM_COL32( c.r, c.g, c.b, c.a );
    };
    const auto colors = palette( preview );
    const auto lo = list.GetClipRectMin();
    const auto hi = list.GetClipRectMax();
    const auto fill = [&]( const std::vector<tripoint_abs_ms> &tiles, SDL_Color color, bool dots ) {
        for( const auto &p : tiles ) {
            const auto a = screen( p.x() + .04, p.y() + .04 );
            const auto b = screen( p.x() + .96, p.y() + .96 );
            if( b.x < lo.x || b.y < lo.y || a.x >= hi.x || a.y >= hi.y ) {
                continue;
            }
            list.AddRectFilled( a, b, rgba( color ) );
            if( dots ) {
                list.AddCircleFilled( screen( p.x() + .5, p.y() + .5 ),
                                      std::clamp( size * .12f, 2.f, 5.f ), rgba( colors.dot ) );
            }
        }
    };
    fill( preview.wave, colors.wave, false );
    fill( preview.area, colors.area, size >= 8.f );
    list.AddCircle( screen( preview.target.x() + .5, preview.target.y() + .5 ),
                    std::clamp( size * .36f, 5.f, 18.f ), rgba( colors.target ), 24, 2.f );
}
} // namespace fp3d_realtime_range
#endif // CATA_SRC_FP3D_SPELL_MAP_H
