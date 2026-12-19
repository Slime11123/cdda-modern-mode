#pragma once

#include <algorithm>
#include <vector>

#include "cuboid_rectangle.h"

namespace fp3d_multiplayer
{
// A single frame can contain simultaneous hits on adjacent creatures.  Place
// the newest first, using the projected text bounds including their padding.
class hit_layout
{
    using box = half_open_rectangle<point>;
    std::vector<box> used;

    public:
        point place( const point &anchor, const point &size, const box &viewport ) {
            if( size.x > viewport.p_max.x - viewport.p_min.x ||
                size.y > viewport.p_max.y - viewport.p_min.y ) {
                return anchor;
            }
            const point start( std::clamp( anchor.x, viewport.p_min.x, viewport.p_max.x - size.x ),
                               std::clamp( anchor.y, viewport.p_min.y, viewport.p_max.y - size.y ) );
            box row( start, start + size );
            // All labels have the same font height. Sorted rows let each pass
            // clear every obstruction once, even with a dense group of hits.
            for( auto it = used.rbegin(); it != used.rend(); ++it ) {
                if( row.overlaps( *it ) ) {
                    row.p_max.y = it->p_min.y;
                    row.p_min.y = row.p_max.y - size.y;
                }
            }
            if( row.p_min.y < viewport.p_min.y ) {
                row = box( start, start + size );
                for( const auto &other : used ) {
                    if( row.overlaps( other ) ) {
                        row.p_min.y = other.p_max.y;
                        row.p_max.y = row.p_min.y + size.y;
                    }
                }
                if( row.p_max.y > viewport.p_max.y ) {
                    // No free row. Keep the hit visible without moving newer hits.
                    return start;
                }
            }
            used.insert( std::lower_bound( used.begin(), used.end(), row,
            []( const box &a, const box &b ) {
                return a.p_min.y < b.p_min.y;
            } ), row );
            return row.p_min;
        }
};
} // namespace fp3d_multiplayer
