#pragma once
#ifndef CATA_SRC_REALTIME_CAMERA_AIM_H
#define CATA_SRC_REALTIME_CAMERA_AIM_H

#include <algorithm>
#include <array>
#include <cmath>

namespace realtime
{
inline double camera_aim_arc( const std::array<double, 2> &from, const std::array<double, 2> &to )
{
    constexpr double rad = 3.14159265358979323846 / 180.0;
    const double half_yaw = .5 * std::remainder( to[0] - from[0], 360.0 ) * rad;
    const double half_pitch = .5 * ( to[1] - from[1] ) * rad;
    const double pitch = std::sin( half_pitch );
    const double yaw = std::sin( half_yaw );
    const double haversine = pitch * pitch + std::cos( from[1] * rad ) *
                             std::cos( to[1] * rad ) * yaw * yaw;
    return 2.0 * std::asin( std::sqrt( std::clamp( haversine, 0.0, 1.0 ) ) ) / rad;
}

inline double camera_aim_recoil( double recoil, double maximum, double degrees )
{
    if( degrees <= 0.0 || recoil >= maximum ) {
        return recoil;
    }
    // Keep a proportional share of aim already earned, independent of turns per second.
    return maximum - ( maximum - recoil ) * std::exp( -degrees / 70.0 );
}
} // namespace realtime
#endif
