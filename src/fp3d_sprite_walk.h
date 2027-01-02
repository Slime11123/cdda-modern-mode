#pragma once
#ifndef CATA_SRC_FP3D_SPRITE_WALK_H
#define CATA_SRC_FP3D_SPRITE_WALK_H

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <unordered_map>

#include "coordinates.h"

namespace fp3d_sprite_walk
{
inline constexpr char option[] = "FP3D_SPRITE_WALK_ANIMATION";
inline constexpr uint64_t step_ms = 140; // Translation of one confirmed turn-based move.
inline constexpr uint64_t run_ms = 112; // Original 6-7 frames at 60 Hz.
inline constexpr uint64_t walk_ms = 2 * run_ms;
enum class gait { idle, walk, run };

// Local sprite coordinates: right and up from the centre of the feet.
// Rotate the entire outfit about mid-body, keeping the ground shadow separate.
struct transform {
    float cosine = 1.f;
    float sine = 0.f;
    float dx = 0.f;
    float dy = 0.f;

    struct vertex {
        float x;
        float y;
    };

    vertex project( float x, float y ) const {
        return { cosine * x + sine * y + dx, cosine * y - sine * x + dy };
    }

    vertex inverse( float x, float y ) const {
        return { cosine * ( x - dx ) - sine * ( y - dy ),
                 cosine * ( y - dy ) + sine * ( x - dx ) };
    }
};

struct pose {
    float x = 0.f;
    float y = 0.f;
    float lift = 0.f; // Fraction of the unscaled body height.
    float tilt = 0.f; // Clockwise degrees in screen space.
    bool active = false;

    pose at_camera_anchor() const {
        return { 0.f, 0.f, lift, tilt, active };
    }

    transform placement( float height ) const {
        if( tilt == 0.f ) {
            return { 1.f, 0.f, 0.f, height * lift };
        }
        const float radians = tilt * ( 3.14159265f / 180.f );
        const float c = std::cos( radians );
        const float s = std::sin( radians );
        return { c, s, -.5f * height * s, height * ( lift + .5f * ( 1.f - c ) ) };
    }
};

// Presentation only. Realtime poses already include movement and camera
// interpolation. Only turn-based actors need translation towards a new tile.
class tracker
{
    public:
        void begin_frame() {
            ++frame;
        }

        pose update( int actor, tripoint_abs_ms tile, uint64_t now, gait mode = gait::walk ) {
            if( actor < 0 ) {
                return {};
            }
            return observe( actor, tile.x(), tile.y(), tile.z(), now, mode, false );
        }

        pose realtime( uint64_t actor, double x, double y, int z, uint64_t now, gait mode = gait::walk ) {
            // A freshly spawned body may not have an entity ID on its first draw.
            return actor ? observe( actor, x, y, z, now, mode, true ) : pose{};
        }

        void reset() {
            states.clear();
            sweep_at = 0;
            frame = 0;
        }

    private:
        static constexpr uint64_t max_gap = 440;
        struct state {
            double x;
            double y;
            int z;
            uint64_t seen;
            uint64_t frame;
            bool continuous;
            uint64_t phase = 0; // Walk-time milliseconds into this step. Running advances twice as fast.
            gait mode = gait::idle;
            bool alt = false;
            pose from = {};
        };

        static pose at( const state &v ) {
            const uint64_t duration = v.continuous ? walk_ms : 2 * step_ms;
            if( v.mode == gait::idle || v.phase >= duration ) {
                return {};
            }
            const float t = static_cast<float>( v.phase ) / duration;
            const float remain = ( 1.f - t ) * ( 1.f - t );
            const float arc = std::sin( 3.14159265f * t ) * ( v.from.active ? 1.f - remain : 1.f );
            // Keep the original tile translation time even on a slower walking arc.
            const float travel = 1.f - std::min( 1.f, v.mode == gait::run ? t : 2.f * t );
            return { v.from.x * travel * travel, v.from.y * travel * travel,
                     v.from.lift * remain + .11f * arc,
                     v.from.tilt * remain + ( v.alt ? 3.4f : -3.4f ) * arc, true };
        }

        pose observe( uint64_t actor, double x, double y, int z, uint64_t now, gait mode,
                      bool continuous ) {
            if( mode == gait::idle ) {
                states.erase( actor );
                return {};
            }
            if( now < sweep_at || now - sweep_at >= 1000 ) {
                for( auto it = states.begin(); it != states.end(); ) {
                    if( frame ? frame - it->second.frame > 1 :
                        now < it->second.seen || now - it->second.seen > max_gap ) {
                        it = states.erase( it );
                    } else {
                        ++it;
                    }
                }
                sweep_at = now;
            }
            const state initial{ x, y, z, now, frame, continuous };
            const auto [it, inserted] = states.try_emplace( actor, initial );
            state &v = it->second;
            // Turn-based screens can wait indefinitely between adjacent draws.
            if( inserted || continuous != v.continuous || now < v.seen || frame - v.frame > 1 ||
                ( ( continuous || !frame ) && now - v.seen > max_gap ) || z != v.z ) {
                v = initial;
                return {};
            }
            // Use the previous rate up to this sample. Switching gait mid-step
            // changes only the following interval, never the current pose.
            const auto elapsed = std::min( now - v.seen, max_gap );
            v.phase += elapsed * ( v.mode == gait::run ? 2 : 1 );
            v.seen = now;
            v.frame = frame;
            const double dx = v.x - x;
            const double dy = v.y - y;
            const double distance_sq = dx * dx + dy * dy;
            if( continuous ? distance_sq > .85 * .85 : std::abs( dx ) > 1 || std::abs( dy ) > 1 ) {
                v = initial;
                return {};
            }
            // A teammate moving refreshes the whole roster. Fast positions are
            // rounded to 1/1024 tile per axis, reliable ones to six decimals.
            // Ignore that half-unit discrepancy without moving the reference
            // point, so even very slow real movement accumulates per actor.
            constexpr double position_noise = .0005;
            if( std::abs( dx ) > position_noise || std::abs( dy ) > position_noise ) {
                if( !continuous ) {
                    // A new turn can arrive before the previous pose landed.
                    v.from = at( v );
                    v.from.x = std::clamp( static_cast<float>( dx ) + v.from.x, -1.2f, 1.2f );
                    v.from.y = std::clamp( static_cast<float>( dy ) + v.from.y, -1.2f, 1.2f );
                }
                if( !continuous || v.mode == gait::idle || elapsed > ( v.mode == gait::run ? run_ms : walk_ms ) ) {
                    v.phase = 0;
                    v.alt = !v.alt;
                } else if( v.phase >= walk_ms ) {
                    v.phase -= walk_ms;
                    v.alt = !v.alt;
                }
                v.x = x;
                v.y = y;
                v.mode = mode;
            }
            // Without fresh motion finish this landing, then stay at rest.
            const auto result = at( v );
            if( !result.active ) {
                v.mode = gait::idle;
                v.phase = 0;
            }
            return result;
        }

        uint64_t sweep_at = 0;
        uint64_t frame = 0;
        std::unordered_map<uint64_t, state> states;
};
} // namespace fp3d_sprite_walk
#endif
