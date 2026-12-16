#pragma once
#ifndef CATA_SRC_REALTIME_MAP_SHIFT_H
#define CATA_SRC_REALTIME_MAP_SHIFT_H

#include <bitset>
#include <cstddef>
#include <vector>

#include "coordinates.h"

namespace realtime
{

// map::shift admits at most one submap per axis. Each floor and both memory
// layers have the same wrap columns, even when a diagonal shift changes rows.
template<int Width, int Step>
void shift_cached_bits( std::bitset<Width * Width> &bits, const point_rel_sm &shift )
{
    static_assert( Step > 0 && Step <= Width );
    const int amount = ( shift.x() + shift.y() * Width ) * Step;
    if( amount > 0 ) {
        bits >>= static_cast<std::size_t>( amount );
    } else if( amount < 0 ) {
        bits <<= static_cast<std::size_t>( -amount );
    }
    if( shift.x() == 0 ) {
        return;
    }
    static const auto keep_west = [] {
        std::bitset<Width * Width> keep;
        keep.set();
        for( int y = 0; y < Width; ++y ) {
            for( int x = Width - Step; x < Width; ++x ) {
                keep.reset( y * Width + x );
            }
        }
        return keep;
    }();
    static const auto keep_east = keep_west << Step;
    bits &= shift.x() > 0 ? keep_west : keep_east;
}

// Preserve processing order, including multiple entries at one location.
template<typename InBounds>
void shift_locations( std::vector<tripoint_bub_ms> &locations, const tripoint_rel_ms &offset,
                      InBounds in_bounds )
{
    auto out = locations.begin();
    for( const auto &location : locations ) {
        const tripoint_bub_ms shifted = location + offset;
        if( in_bounds( shifted ) ) {
            *out++ = shifted;
        }
    }
    locations.erase( out, locations.end() );
}

} // namespace realtime

#endif // CATA_SRC_REALTIME_MAP_SHIFT_H
