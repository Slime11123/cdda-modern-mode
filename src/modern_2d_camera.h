#pragma once
#ifndef CATA_SRC_MODERN_2D_CAMERA_H
#define CATA_SRC_MODERN_2D_CAMERA_H

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include "point.h"

// Fine, reversible wheel steps. The native renderer lays out and picks tiles
// using the same integral scale, so the HUD is not resampled with the world.
inline int modern_2d_zoom_step( int current, bool zoom_in )
{
    static constexpr std::array levels{
        4, 5, 6, 7, 8, 9, 10, 11, 12, 14, 16, 18, 20, 22, 25, 28, 32, 36,
        40, 45, 50, 56, 63, 71, 80, 90, 101, 113, 127, 143, 160, 180, 192
    };
    if( zoom_in ) {
        const auto next = std::upper_bound( levels.begin(), levels.end(), current );
        return next == levels.end() ? levels.back() : *next;
    }
    const auto next = std::lower_bound( levels.begin(), levels.end(), current );
    return next == levels.begin() ? levels.front() : *( next - 1 );
}

class right_camera_drag
{
    public:
        void begin( point cursor, uint64_t now ) {
            start = cursor;
            started = now;
            held = true;
            moved = false;
        }
        bool holding() const {
            return held;
        }
        void move( point cursor ) {
            if( !held ) {
                return;
            }
            moved = moved || std::abs( cursor.x - start.x ) >= 6 ||
                    std::abs( cursor.y - start.y ) >= 6;
        }
        bool dragging( uint64_t now ) const {
            return held && moved && now - started >= 180;
        }
        bool release_at( point cursor ) {
            move( cursor );
            return release();
        }
        bool release() {
            const bool click = held && !moved;
            cancel();
            return click;
        }
        void cancel() {
            held = false;
        }
    private:
        point start;
        uint64_t started = 0;
        bool held = false;
        bool moved = false;
};

// Screen-space look-ahead only. Never changes the avatar or its perception.
class modern_2d_camera
{
    public:
        point pixels() const {
            return point( std::lround( x ), std::lround( y ) );
        }

        bool update( bool enabled, const point &mouse, const point &size, float seconds ) {
            const point before = pixels();
            if( !enabled || size.x <= 1 || size.y <= 1 ) {
                x = y = 0;
                return before != pixels();
            }
            // Outside the map (including the sidebar), smoothly return home.
            const bool inside = mouse.x >= 0 && mouse.y >= 0 && mouse.x < size.x && mouse.y < size.y;
            const float dx = mouse.x - ( size.x - 1 ) * .5f;
            const float dy = mouse.y - ( size.y - 1 ) * .5f;
            const float distance = std::hypot( dx, dy );
            // Measure from the actual viewport edges, including on ultrawide displays.
            // Keep the pan direction radial and ease into the outer 6.5% of the short side.
            const int inset = std::min( { mouse.x, mouse.y, size.x - 1 - mouse.x, size.y - 1 - mouse.y } );
            const float band = std::min( size.x, size.y ) * .065f;
            const float t = inside ? std::clamp( 1.f - inset / band, 0.f, 1.f ) : 0.f;
            const float strength = t * t * ( 3.f - 2.f * t );
            const float reach = std::min( size.x, size.y ) * .45f;
            const float factor = distance > 0 ? strength * reach / distance : 0;
            const float tx = dx * factor;
            const float ty = dy * factor;
            const float blend = 1 - std::exp( -6 * std::clamp( seconds, 0.0f, .05f ) );
            x += ( tx - x ) * blend;
            y += ( ty - y ) * blend;
            if( std::abs( tx - x ) < .1f ) {
                x = tx;
            }
            if( std::abs( ty - y ) < .1f ) {
                y = ty;
            }
            return before != pixels();
        }

    private:
        float x = 0;
        float y = 0;
};

#endif
