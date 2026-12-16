#pragma once
#ifndef CATA_SRC_FP3D_SPRITE_WALK_H
#define CATA_SRC_FP3D_SPRITE_WALK_H

#include <cmath>
#include <cstdint>
#include <unordered_map>

#include "coordinates.h"

namespace fp3d_sprite_walk
{
inline constexpr char option[] = "FP3D_SPRITE_WALK_ANIMATION";
inline constexpr uint64_t step_ms = 140;

struct pose {
    float x = 0.f;
    float y = 0.f;
    float stretch = 0.f;
    float sway = 0.f;
    bool active = false;

    pose at_camera_anchor() const {
        return { 0.f, 0.f, stretch, sway, active };
    }
};

// Presentation-only observation of confirmed movement. One adjacent step
// eases into the destination; teleports and floor/vehicle changes snap.
class tracker
{
    public:
        void begin_frame() {
            ++frame;
        }

        pose update( int actor, tripoint_abs_ms tile, uint64_t now, bool eligible = true ) {
            if( actor < 0 ) {
                return {};
            }
            if( !eligible ) {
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
            const auto [it, inserted] = states.try_emplace( actor, state{ tile, now, frame } );
            state &v = it->second;
            // A static screen can wait indefinitely for input. Consecutive
            // draws are still continuous even if no clock-driven frame ran.
            if( inserted || now < v.seen || ( frame ? frame - v.frame > 1 : now - v.seen > max_gap ) ) {
                v = state{ tile, now, frame };
                return {};
            }
            v.seen = now;
            v.frame = frame;
            if( tile != v.tile ) {
                const auto delta = v.tile - tile;
                if( delta.z() != 0 || std::abs( delta.x() ) > 1 || std::abs( delta.y() ) > 1 ) {
                    v = state{ tile, now, frame };
                    return {};
                }
                // A new turn can arrive before the last pose reached the old
                // destination. Continue from that pose rather than snapping.
                const pose previous = at( v, now );
                v.x = delta.x() + previous.x;
                v.y = delta.y() + previous.y;
                v.x = std::fmax( -1.2f, std::fmin( 1.2f, v.x ) );
                v.y = std::fmax( -1.2f, std::fmin( 1.2f, v.y ) );
                v.tile = tile;
                v.start = now;
                v.alt = !v.alt;
                v.moving = true;
            }
            return at( v, now );
        }

        void reset() {
            states.clear();
            sweep_at = 0;
            frame = 0;
        }

    private:
        static constexpr uint64_t max_gap = 440;
        struct state {
            tripoint_abs_ms tile;
            uint64_t seen;
            uint64_t frame;
            uint64_t start = 0;
            float x = 0.f;
            float y = 0.f;
            bool alt = false;
            bool moving = false;
        };

        static pose at( const state &v, uint64_t now ) {
            if( !v.moving || now < v.start || now - v.start >= step_ms ) {
                return {};
            }
            const float t = static_cast<float>( now - v.start ) / step_ms;
            const float remain = ( 1.f - t ) * ( 1.f - t );
            const float beat = std::sin( 3.14159265f * t );
            return { v.x * remain, v.y * remain, beat * .038f,
                     beat * ( v.alt ? .04f : -.04f ), true };
        }

        uint64_t sweep_at = 0;
        uint64_t frame = 0;
        std::unordered_map<int, state> states;
};
} // namespace fp3d_sprite_walk
#endif
