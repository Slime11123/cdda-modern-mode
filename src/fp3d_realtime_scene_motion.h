#pragma once
#ifndef CATA_SRC_FP3D_REALTIME_SCENE_MOTION_H
#define CATA_SRC_FP3D_REALTIME_SCENE_MOTION_H

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <unordered_map>
#include <vector>

#include "fp3d_realtime_2d_pose.h"
#include "fp3d_snapshot.h"

namespace fp3d_realtime
{
// Only the local camera's visible entities enter this history. Never feed
// interpolated values back into the next tick, the tracker or the vehicle.
class scene_motion
{
    using point = fp3d_realtime_2d_pose::position;
    using chassis = fp3d_realtime_2d_pose::chassis_sample;
    using offset = std::array<float, 2>;
    struct actor {
        point pos;
        std::uint64_t vehicle;
    };
    struct car {
        chassis sample;
        int pivot_x;
        int pivot_y;
    };
    struct samples {
        std::unordered_map<std::uint64_t, actor> actors;
        std::unordered_map<std::uint64_t, car> cars;
        std::optional<actor> rider;

        void clear() {
            actors.clear();
            cars.clear();
            rider.reset();
        }
    };
    struct vehicle_path {
        size_t index;
        chassis from;
        chassis to;
        realtime::vehicle_pose visual;
    };
    struct path {
        size_t index;
        point from;
        point to;
        std::optional<size_t> vehicle;
    };
    samples previous;
    samples current;
    std::optional<std::uint64_t> captured;
    std::vector<vehicle_path> cars;
    std::vector<path> actors;
    std::vector<path> lights;
    std::optional<path> rider;
    double last_fraction = 1.0;

    static point absolute( const tripoint_abs_ms &tile, offset delta ) {
        return { tile.x() + double( delta[0] ), tile.y() + double( delta[1] ), tile.z() };
    }

    static offset relative( const tripoint_abs_ms &tile, point p ) {
        return { static_cast<float>( p.x - tile.x() ), static_cast<float>( p.y - tile.y() ) };
    }

    std::optional<size_t> vehicle_index( std::uint64_t id ) const {
        for( size_t i = 0; i < cars.size(); ++i ) {
            if( cars[i].to.id == id ) {
                return i;
            }
        }
        return std::nullopt;
    }

    std::optional<path> follow( size_t index, const actor &old, const actor &now ) const {
        using namespace fp3d_realtime_2d_pose;
        if( old.vehicle != now.vehicle || now.pos.z != old.pos.z ) {
            return std::nullopt;
        }
        path track{ index, old.pos, now.pos, std::nullopt };
        if( now.vehicle ) {
            track.vehicle = vehicle_index( now.vehicle );
            if( !track.vehicle ) {
                return std::nullopt;
            }
            // Interpolate walking in the current cabin, then rotate the
            // whole cabin. A seated passenger follows an arc, not a chord.
            const auto &body = cars[*track.vehicle];
            track.from = reproject_rider( old.pos, body.from.pose, body.to.pose );
        }
        if( !smooth_between( track.from, track.to ) ) {
            if( !track.vehicle ) {
                return std::nullopt;
            }
            track.from = track.to;
        }
        return track;
    }

    offset sample( const path &track, const tripoint_abs_ms &tile, double alpha ) const {
        using namespace fp3d_realtime_2d_pose;
        auto p = blend( track.from, track.to, alpha );
        if( track.vehicle && alpha < 1.0 ) {
            const auto &body = cars[*track.vehicle];
            p = reproject_rider( p, body.to.pose, body.visual );
        }
        return relative( tile, p );
    }

    public:
        void capture( const fp3d_snapshot::scene_snapshot &scene, std::uint64_t tick ) {
            if( !captured || tick != *captured ) {
                if( captured && tick > *captured && tick - *captured == 1 ) {
                    std::swap( previous, current );
                } else {
                    previous.clear();
                }
            }
            current.clear();
            captured = tick;
            cars.clear();
            actors.clear();
            lights.clear();
            rider.reset();
            last_fraction = 1.0;
            for( size_t i = 0; i < scene.vehicles.size(); ++i ) {
                const auto &v = scene.vehicles[i];
                const auto id = v.realtime_entity_id;
                if( !id || !v.continuous || v.grade.tilted() || v.grade.lift != 0.f ) {
                    continue;
                }
                const auto p = absolute( v.origin, v.root_offset );
                const chassis now{ id, p.z, { p.x, p.y, v.angle_degrees } };
                current.cars.emplace( id, car{ now, v.pivot_x, v.pivot_y } );
                const auto it = previous.cars.find( id );
                if( it != previous.cars.end() && it->second.pivot_x == v.pivot_x &&
                    it->second.pivot_y == v.pivot_y && continuous_chassis( it->second.sample, now ) ) {
                    cars.push_back( { i, it->second.sample, now, now.pose } );
                }
            }
            for( size_t i = 0; i < scene.sprites.size(); ++i ) {
                const auto &s = scene.sprites[i];
                if( !s.creature_entity_id || !s.realtime_offset || s.is_avatar ) {
                    continue;
                }
                const actor now{ absolute( s.position, *s.realtime_offset ), s.passenger_vehicle_id };
                current.actors.emplace( s.creature_entity_id, now );
                const auto it = previous.actors.find( s.creature_entity_id );
                if( it != previous.actors.end() ) {
                    if( const auto track = follow( i, it->second, now ) ) {
                        actors.push_back( *track );
                    }
                }
            }
            if( scene.rider && scene.rider->continuous && scene.rider_vehicle_id ) {
                current.rider = actor{ absolute( scene.origin, scene.player_offset ), scene.rider_vehicle_id };
                if( previous.rider ) {
                    rider = follow( 0, *previous.rider, *current.rider );
                }
            }
            if( !cars.empty() ) {
                for( size_t i = 0; i < scene.lights.size(); ++i ) {
                    const auto &light = scene.lights[i];
                    if( light.vehicle_id && light.realtime_offset ) {
                        if( const auto body = vehicle_index( light.vehicle_id ) ) {
                            const point p = absolute( light.position, *light.realtime_offset );
                            lights.push_back( { i, p, p, body } );
                        }
                    }
                }
            }
        }

        // Mutates only the snapshot that supplied the indices above. A tick
        // with no new publication finishes the old paths instead of looping.
        bool apply( fp3d_snapshot::scene_snapshot &scene, std::uint64_t tick, double fraction ) {
            const double alpha = captured && tick == *captured ? std::clamp( fraction, 0.0, 1.0 ) : 1.0;
            if( alpha == last_fraction ) {
                return false;
            }
            last_fraction = alpha;
            bool changed = false;
            for( auto &track : cars ) {
                auto &v = scene.vehicles[track.index];
                track.visual = alpha == 1.0 ? track.to.pose : blend_chassis( track.from, track.to, alpha );
                const auto delta = relative( v.origin, { track.visual.x, track.visual.y, track.to.z } );
                const auto heading = static_cast<float>( track.visual.heading );
                changed |= v.root_offset != delta || v.angle_degrees != heading;
                v.root_offset = delta;
                v.angle_degrees = heading;
            }
            for( const auto &track : actors ) {
                auto &s = scene.sprites[track.index];
                const auto delta = sample( track, s.position, alpha );
                changed |= s.realtime_offset != delta;
                s.realtime_offset = delta;
            }
            for( const auto &track : lights ) {
                auto &light = scene.lights[track.index];
                const auto delta = sample( track, light.position, alpha );
                changed |= light.realtime_offset != delta;
                light.realtime_offset = delta;
            }
            if( rider && scene.rider ) {
                const auto delta = sample( *rider, scene.origin, alpha );
                changed |= scene.player_offset != delta;
                scene.player_offset = delta;
                scene.rider->world_x = scene.origin.x() + double( delta[0] );
                scene.rider->world_y = scene.origin.y() + double( delta[1] );
                scene.rider->vehicle_angle = static_cast<float>( cars[*rider->vehicle].visual.heading );
            }
            return changed;
        }
};
} // namespace fp3d_realtime

#endif // CATA_SRC_FP3D_REALTIME_SCENE_MOTION_H
