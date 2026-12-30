#pragma once
#ifndef CATA_SRC_PLANAR_VISIBILITY_H
#define CATA_SRC_PLANAR_VISIBILITY_H

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <vector>

#include "coordinates.h"

namespace planar_visibility
{
// A batch of rays from one eye shares many empty rectangles. For each
// column intersect the open vertical runs between it and the eye. Only
// skip traversal when the entire bounding box (including corner contacts)
// is clear. The caller supplies the exact transparency predicate.
class clear_rectangles
{
    public:
        template<typename Open>
        clear_rectangles( int width, int height, double from_x, double from_y, const Open &open ) :
            columns( width ) {
            const int cx = std::floor( from_x );
            const int cy = std::floor( from_y );
            if( cx < 0 || cx >= width || cy < 0 || cy >= height ) {
                return;
            }
            for( int direction : { -1, 1 } ) {
                int low = 0;
                int high = height;
                for( int x = cx; x >= 0 && x < width; x += direction ) {
                    if( !open( x, cy ) ) {
                        break;
                    }
                    int first = cy;
                    int last = cy + 1;
                    while( first > low && open( x, first - 1 ) ) {
                        --first;
                    }
                    while( last < high && open( x, last ) ) {
                        ++last;
                    }
                    low = first;
                    high = last;
                    columns[x] = { low, high };
                }
            }
        }

        bool contains( int x, int y ) const {
            return y >= columns[x].first && y < columns[x].last;
        }

    private:
        struct span {
            int first = 0;
            int last = 0;
        };
        std::vector<span> columns;
};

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

// Interior segments report their fraction of the total length. A corner
// touches both side tiles for zero length, and only two solid sides block it.
template<typename Visit>
bool trace_between( double from_x, double from_y, double to_x, double to_y,
                    const Visit &visit )
{
    int x = std::floor( from_x );
    int y = std::floor( from_y );
    const int end_x = std::floor( to_x );
    const int end_y = std::floor( to_y );
    const double dx = to_x - from_x;
    const double dy = to_y - from_y;
    const int sx = ( dx > 0.0 ) - ( dx < 0.0 );
    const int sy = ( dy > 0.0 ) - ( dy < 0.0 );
    const double infinity = std::numeric_limits<double>::infinity();
    const double step_x = sx == 0 ? infinity : 1.0 / std::abs( dx );
    const double step_y = sy == 0 ? infinity : 1.0 / std::abs( dy );
    double next_x = sx == 0 ? infinity : ( x + ( sx > 0 ) - from_x ) / dx;
    double next_y = sy == 0 ? infinity : ( y + ( sy > 0 ) - from_y ) / dy;
    while( x != end_x || y != end_y ) {
        const double cross_x = x == end_x ? infinity : next_x;
        const double cross_y = y == end_y ? infinity : next_y;
        if( std::abs( cross_x - cross_y ) <= 1e-10 ) {
            if( !visit( x + sx, y, 0.0 ) && !visit( x, y + sy, 0.0 ) ) {
                return false;
            }
            x += sx;
            y += sy;
            next_x += step_x;
            next_y += step_y;
        } else if( cross_x < cross_y ) {
            x += sx;
            next_x += step_x;
        } else {
            y += sy;
            next_y += step_y;
        }
        if( x != end_x || y != end_y ) {
            const double enter = std::min( cross_x, cross_y );
            const double leave = std::min( x == end_x ? infinity : next_x, y == end_y ? infinity : next_y );
            if( !visit( x, y, std::max( 0.0, leave - enter ) ) ) {
                return false;
            }
        }
    }
    return true;
}

template<typename Transparent>
bool clear_between( double from_x, double from_y, double to_x, double to_y,
                    const Transparent &transparent )
{
    return trace_between( from_x, from_y, to_x, to_y, [&]( int x, int y, double ) {
        return transparent( x, y );
    } );
}

// Endpoints are exposed surfaces: a visible wall must not hide itself.
// Integrate weather and field extinction over the actual intervening lengths.
template<typename Extinction>
double optical_depth( double from_x, double from_y, double to_x, double to_y,
                      double distance, double open_air, const Extinction &extinction )
{
    double average = open_air;
    const bool clear = trace_between( from_x, from_y, to_x, to_y, [&]( int x, int y, double length ) {
        const double coefficient = extinction( x, y );
        if( coefficient <= 0.0 ) {
            return false;
        }
        average += length * ( coefficient - open_air );
        return true;
    } );
    return clear ? average * distance : std::numeric_limits<double>::infinity();
}
} // namespace planar_visibility

#endif
