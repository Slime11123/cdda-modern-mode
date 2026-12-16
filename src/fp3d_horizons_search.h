#pragma once
#ifndef CATA_SRC_FP3D_HORIZONS_SEARCH_H
#define CATA_SRC_FP3D_HORIZONS_SEARCH_H

#include <algorithm>
#include <optional>
#include <tuple>
#include <utility>

namespace fp3d_horizons
{
// Search in square rings, but retain row-major tie breaking. The caller
// handles newly exposed native terrain separately, ahead of all other work.
template<typename Score>
std::optional<std::pair<int, int>> closest_request( int cx, int cy, int side,
        int left, int top, int right, int bottom, Score score )
{
    std::optional<std::pair<int, int>> best;
    float priority = 0;
    const auto consider = [&]( int x, int y ) {
        const auto value = score( x, y );
        if( value && ( !best || std::tie( *value, y, x ) <
                       std::tie( priority, best->second, best->first ) ) ) {
            priority = *value;
            best.emplace( x, y );
        }
    };
    const int limit = std::max( { cx - left, right - cx, cy - top, bottom - cy } );
    consider( cx, cy );
    for( int ring = 1; ring <= limit; ++ring ) {
        // At range d the center is at most d + side / sqrt(2) away.
        // The forward bias discounts at most 20% of that. Round the
        // bound down conservatively to keep borderline candidates.
        if( best && .8f * ( ring - 1 ) * side - .2f * side > priority ) {
            break;
        }
        for( int x = std::max( left, cx - ring ); x <= std::min( right, cx + ring ); ++x ) {
            if( cy - ring >= top ) {
                consider( x, cy - ring );
            }
            if( cy + ring <= bottom ) {
                consider( x, cy + ring );
            }
        }
        for( int y = std::max( top, cy - ring + 1 ); y <= std::min( bottom, cy + ring - 1 ); ++y ) {
            if( cx - ring >= left ) {
                consider( cx - ring, y );
            }
            if( cx + ring <= right ) {
                consider( cx + ring, y );
            }
        }
    }
    return best;
}
} // namespace fp3d_horizons
#endif // CATA_SRC_FP3D_HORIZONS_SEARCH_H
