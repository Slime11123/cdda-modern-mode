#pragma once
#ifndef CATA_SRC_FP3D_PEER_GRID_H
#define CATA_SRC_FP3D_PEER_GRID_H

#include <cmath>

namespace fp3d_peer_grid
{
// Round the shared origin once. Keep absolute map coordinates out of float
// arithmetic and use the same half-open intervals for drawing and picking.
struct axis {
    double cell;
    double pixel;
    double size;

    axis( double eye, double center, double span ) :
        cell( std::floor( eye ) ),
        pixel( std::floor( center - ( eye - cell ) * span + .5 ) ), size( span ) {}

    float screen( double coordinate ) const {
        return static_cast<float>( pixel + ( coordinate - cell ) * size );
    }

    double world( double position ) const {
        return cell + ( position - pixel ) / size;
    }

    int pick( double position ) const {
        return static_cast<int>( cell + std::floor( ( position - pixel ) / size ) );
    }
};

// Move only the outermost sample centers that would cross a sprite boundary
// under linear magnification. Keep native-size and minified art pixel exact.
inline float linear_inset( float source, float destination )
{
    return destination > source && destination > 1.f ?
           .5f * ( destination - source ) / ( destination - 1.f ) : 0.f;
}
} // namespace fp3d_peer_grid

#endif // CATA_SRC_FP3D_PEER_GRID_H
