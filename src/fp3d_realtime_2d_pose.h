#pragma once
#ifndef CATA_SRC_FP3D_REALTIME_2D_POSE_H
#define CATA_SRC_FP3D_REALTIME_2D_POSE_H

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <unordered_map>

#include "character.h"
#include "creature.h"
#include "realtime_vehicle.h"
#include "vehicle.h"

namespace fp3d_realtime_2d_pose
{
struct position {
    double x;
    double y;
    int z;
    bool operator==( const position &other ) const {
        return x == other.x && y == other.y && z == other.z;
    }
};

inline bool smooth_between( position a, position b )
{
    return a.z == b.z && !( a == b ) && std::hypot( a.x - b.x, a.y - b.y ) <= .85;
}

inline position blend( position a, position b, double alpha )
{
    if( !smooth_between( a, b ) ) {
        return b;
    }
    alpha = std::clamp( alpha, 0.0, 1.0 );
    return { a.x + ( b.x - a.x ) * alpha, a.y + ( b.y - a.y ) * alpha, b.z };
}

struct chassis_sample {
    std::uint64_t id;
    int z;
    realtime::vehicle_pose pose;
};

using chassis_samples = std::unordered_map<std::uint64_t, chassis_sample>;
using riders = std::unordered_map<int, std::uint64_t>;
inline chassis_samples old_chassis;
inline chassis_samples new_chassis;
inline riders old_riders;
inline riders new_riders;

inline bool continuous_chassis( const chassis_sample &a, const chassis_sample &b )
{
    return a.id && a.id == b.id && a.z == b.z &&
           std::hypot( b.pose.x - a.pose.x, b.pose.y - a.pose.y ) <= 3.0 &&
           std::abs( std::remainder( b.pose.heading - a.pose.heading, 360.0 ) ) <= 60.0;
}

inline realtime::vehicle_pose blend_chassis( const chassis_sample &a, const chassis_sample &b,
        double alpha )
{
    auto pose = b.pose;
    if( continuous_chassis( a, b ) ) {
        alpha = std::clamp( alpha, 0.0, 1.0 );
        pose.x = a.pose.x + ( b.pose.x - a.pose.x ) * alpha;
        pose.y = a.pose.y + ( b.pose.y - a.pose.y ) * alpha;
        pose.heading = a.pose.heading + std::remainder( b.pose.heading - a.pose.heading, 360.0 ) * alpha;
    }
    return pose;
}

inline position reproject_rider( position p, const realtime::vehicle_pose &native,
                                const realtime::vehicle_pose &visual )
{
    constexpr double radians = 3.14159265358979323846 / 180.0;
    const double angle = ( visual.heading - native.heading ) * radians;
    const double x = p.x - native.x;
    const double y = p.y - native.y;
    return { visual.x + x * std::cos( angle ) - y * std::sin( angle ),
             visual.y + x * std::sin( angle ) + y * std::cos( angle ), p.z };
}

using samples = std::unordered_map<std::uint64_t, position>;
inline samples prior;
inline samples latest;
inline double fraction = 1.0;
inline bool moving = false;
// Changes only when the authoritative realtime world advances or the camera
// has to be rebuilt. Presentation caches use this invalidation boundary.
inline std::uint64_t presentation_generation = 1;

inline position native( const Creature &who )
{
    const auto tile = who.pos_abs();
    const auto &offset = who.realtime_tile_position();
    return { tile.x() + offset[0], tile.y() + offset[1], tile.z() };
}

inline void clear()
{
    // Release peak bucket storage on world/view exit. Consecutive 2D
    // captures still reuse their allocations inside capture().
    samples{}.swap( prior );
    samples{}.swap( latest );
    chassis_samples{}.swap( old_chassis );
    chassis_samples{}.swap( new_chassis );
    riders{}.swap( old_riders );
    riders{}.swap( new_riders );
    moving = false;
    fraction = 1.0;
}

template<typename Range>
void capture( Range &&creatures, bool contiguous )
{
    prior.swap( latest );
    latest.clear();
    moving = false;
    for( const Creature &who : creatures ) {
        const auto id = who.realtime_entity_id();
        if( !id ) {
            continue;
        }
        const position now = native( who );
        latest.emplace( id, now );
        const auto was = prior.find( id );
        moving |= contiguous && was != prior.end() && smooth_between( was->second, now );
    }
    if( !contiguous ) {
        prior.clear();
    }
    old_chassis.swap( new_chassis );
    old_riders.swap( new_riders );
    new_chassis.clear();
    new_riders.clear();
    if( !contiguous ) {
        old_chassis.clear();
        old_riders.clear();
    }
}

inline void capture_vehicle( const vehicle &veh )
{
    const auto id = veh.realtime_entity_id;
    if( !id || ( !veh.realtime_pose && !veh.is_on_ramp ) || new_chassis.count( id ) ||
        !realtime::supports_continuous_ground_motion( veh ) ) {
        return;
    }
    const chassis_sample now{ id, veh.pos_abs().z(), realtime::ground_vehicle_pose( veh ) };
    new_chassis.emplace( id, now );
    for( const int seat : veh.boarded_parts() ) {
        new_riders.emplace( veh.part( seat ).passenger_id.get_value(), id );
    }
    const auto was = old_chassis.find( id );
    if( was != old_chassis.end() && continuous_chassis( was->second, now ) ) {
        const auto &a = was->second.pose;
        const auto &b = now.pose;
        moving |= a.x != b.x || a.y != b.y || a.heading != b.heading;
    }
}

inline realtime::vehicle_pose rendered_vehicle( const vehicle &veh )
{
    const auto pose = realtime::ground_vehicle_pose( veh );
    const auto now = new_chassis.find( veh.realtime_entity_id );
    if( now != new_chassis.end() && now->second.z == veh.pos_abs().z() &&
        now->second.pose.x == pose.x && now->second.pose.y == pose.y && now->second.pose.heading == pose.heading ) {
        const auto was = old_chassis.find( veh.realtime_entity_id );
        if( was != old_chassis.end() ) {
            return blend_chassis( was->second, now->second, fraction );
        }
    }
    return pose;
}

inline position blend_passenger( position was, position now, const chassis_sample &a,
                                 const chassis_sample &b, double alpha )
{
    if( !continuous_chassis( a, b ) || was.z != now.z || alpha >= 1.0 ) {
        return now;
    }
    const auto start = reproject_rider( was, a.pose, b.pose );
    return reproject_rider( blend( start, now, alpha ), b.pose, blend_chassis( a, b, alpha ) );
}

inline std::array<double, 2> offset( const Creature &who )
{
    const auto id = who.realtime_entity_id();
    if( moving && id ) {
        const auto was = prior.find( id );
        const auto now = latest.find( id );
        if( was != prior.end() && now != latest.end() && now->second == native( who ) ) {
            auto p = blend( was->second, now->second, fraction );
            if( const auto *rider = who.as_character() ) {
                const int passenger = rider->getID().get_value();
                const auto before = old_riders.find( passenger );
                const auto after = new_riders.find( passenger );
                if( before != old_riders.end() || after != new_riders.end() ) {
                    // Never blend across boarding, leaving or changing vehicles.
                    p = now->second;
                    if( rider->in_vehicle && before != old_riders.end() && after != new_riders.end() &&
                        before->second == after->second ) {
                        p = blend_passenger( was->second, now->second, old_chassis.at( before->second ),
                                             new_chassis.at( after->second ), fraction );
                    }
                }
            }
            const auto tile = who.pos_abs();
            return { p.x - tile.x(), p.y - tile.y() };
        }
    }
    const auto &native_offset = who.realtime_tile_position();
    return { native_offset[0], native_offset[1] };
}
} // namespace fp3d_realtime_2d_pose
#endif // CATA_SRC_FP3D_REALTIME_2D_POSE_H
