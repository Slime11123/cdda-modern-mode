#pragma once
#ifndef CATA_SRC_PLANAR_VISIBILITY_H
#define CATA_SRC_PLANAR_VISIBILITY_H

#include <cstdlib>

#include "coordinates.h"

namespace planar_visibility
{
// Same tie-breaking as the native 2-D Bresenham traversal. Neither end
// tile blocks this ray. Allow the compiler to inline the transparency
// check, instead of dispatching through std::function for every cell.
template<typename Transparent>
bool clear_interior( const point_bub_ms &from, const point_bub_ms &to,
                     int slope, const Transparent &transparent )
{
    const int dx = to.x() - from.x();
    const int dy = to.y() - from.y();
    const int ax = std::abs( dx );
    const int ay = std::abs( dy );
    const int sx = ( dx > 0 ) - ( dx < 0 );
    const int sy = ( dy > 0 ) - ( dy < 0 );
    int x = from.x();
    int y = from.y();
    if( ax == ay ) {
        for( int i = 1; i < ax; ++i ) {
            x += sx;
            y += sy;
            if( !transparent( x, y ) ) {
                return false;
            }
        }
    } else if( ax > ay ) {
        for( int i = 1; i < ax; ++i ) {
            if( slope > 0 ) {
                y += sy;
                slope -= ax * 2;
            }
            x += sx;
            slope += ay * 2;
            if( !transparent( x, y ) ) {
                return false;
            }
        }
        // Nonzero offsets can end beside the requested minor coordinate.
        y += slope > 0 ? sy : 0;
        return y == to.y() || transparent( to.x(), y );
    } else {
        for( int i = 1; i < ay; ++i ) {
            if( slope > 0 ) {
                x += sx;
                slope -= ay * 2;
            }
            y += sy;
            slope += ax * 2;
            if( !transparent( x, y ) ) {
                return false;
            }
        }
        x += slope > 0 ? sx : 0;
        return x == to.x() || transparent( x, to.y() );
    }
    return true;
}
} // namespace planar_visibility

#endif
