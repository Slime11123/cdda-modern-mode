#pragma once
#ifndef CATA_SRC_FP3D_VEHICLE_TILE_H
#define CATA_SRC_FP3D_VEHICLE_TILE_H

#include <utility>

namespace fp3d_vehicle_tile
{
// Use the cell centre, even for oversized sprites with a nonzero drawing offset.
// Rotate north-facing art east in mount space before applying the one chassis pose.
inline std::pair<float, float> corner( double px, double py, double width, double height,
                                      double dx, double dy, double c, double s,
                                      double u, double v, bool north = true )
{
    const double x = dx + ( north ? -v : u );
    const double y = dy + ( north ? u : v );
    return { static_cast<float>( px + width * ( x * c - y * s ) ),
             static_cast<float>( py + height * ( x * s + y * c ) ) };
}
} // namespace fp3d_vehicle_tile

#endif
