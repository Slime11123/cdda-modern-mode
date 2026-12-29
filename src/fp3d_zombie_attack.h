#pragma once

#include "fp3d_zombie_fall.h"
#include "realtime_monster_attack.h"

namespace fp3d_zombie_attack
{
using fp3d_zombie_fall::joint;
struct key {
    int tick;
    joint body, near_hand, far_hand;
};

// In source pixels, facing right. The two wrists have separate arcs and
// the shoulders settle only after the warning has reached its deadline.
inline constexpr key keys[] = {
    { 0,  {0,0},   {10,16}, {26,15} },
    { 4,  {0,0},   {13,15}, {26,14} },
    { 10, {-1,0},  {18,11}, {26,7} },
    { 13, {-1,-1}, {18,9},  {26,4} },
    { 16, {-1,-1}, {18,9},  {26,4} },
    { 18, {1,0},   {20,12}, {28,10} },
    { 20, {3,2},   {22,22}, {29,17} },
    { 22, {3,2},   {22,22}, {29,17} },
    { 27, {2,2},   {21,20}, {28,15} },
    { 34, {1,1},   {17,17}, {27,14} },
    { 42, {0,0},   {13,16}, {26,15} },
    { 49, {0,0},   {10,16}, {26,15} }
};

inline constexpr key claw[] = {
    { 0,  {0,0},   {10,16}, {26,15} },
    { 7,  {-1,0},  {10,13}, {25,16} },
    { 15, {-1,0},  {13,7},  {24,18} },
    { 18, {1,0},   {20,8},  {25,19} },
    { 20, {3,1},   {27,13}, {25,20} },
    { 24, {3,2},   {24,20}, {26,18} },
    { 33, {1,1},   {15,20}, {26,15} },
    { 47, {0,0},   {10,16}, {26,15} }
};
inline constexpr key pull[] = {
    { 0,  {0,0},   {10,16}, {26,15} },
    { 9,  {-1,1},  {13,18}, {24,14} },
    { 16, {-1,1},  {15,18}, {23,13} },
    { 20, {3,0},   {24,17}, {31,11} },
    { 27, {3,0},   {24,17}, {31,11} },
    { 35, {-1,0},  {15,15}, {23,12} },
    { 48, {0,0},   {10,16}, {26,15} }
};
inline constexpr key gnaw[] = {
    { 0,  {0,0},   {10,16}, {26,15} },
    { 13, {-2,-1}, {9,17},  {24,16} },
    { 16, {-2,-1}, {9,17},  {24,16} },
    { 20, {4,2},   {13,20}, {27,20} },
    { 23, {4,2},   {13,20}, {27,20} },
    { 30, {2,1},   {12,18}, {27,18} },
    { 46, {0,0},   {10,16}, {26,15} }
};

template<size_t N>
inline key sample( int tick, const key ( &sequence )[N] )
{
    key a = sequence[0];
    for( const auto &b : sequence ) {
        if( tick < b.tick ) {
            const float t = float( tick - a.tick ) / ( b.tick - a.tick );
            const auto mix = [t]( joint p, joint q ) -> joint {
                return { std::round( p.x + t * ( q.x - p.x ) ), std::round( p.y + t * ( q.y - p.y ) ) };
            };
            return { tick, mix( a.body, b.body ), mix( a.near_hand, b.near_hand ), mix( a.far_hand, b.far_hand ) };
        }
        a = b;
    }
    return a;
}

template<class Emit>
void mesh( int variant, int frame, bool mirror, Emit emit )
{
    using namespace realtime::monster_attack;
    const int tick = ( frame - first ) % span;
    const int action = ( frame - first ) / span;
    const auto k = action == bite ? sample( tick, gnaw ) : action == rake ? sample( tick, claw ) :
                   action == realtime::monster_attack::grab ? sample( tick, pull ) : sample( tick, keys );
    const auto quad = [&]( int l, int t, int r, int b, int dx, int dy ) {
        const auto vertex = [&]( int x, int y ) {
            const float u = ( mirror ? 32 - x : x ) / 32.f;
            emit( u, y / 32.f, u + ( mirror ? -dx : dx ) / 32.f, ( y + dy ) / 32.f );
        };
        if( mirror ) {
            std::swap( l, r );
        }
        vertex( l, b );
        vertex( r, b );
        vertex( r, t );
        vertex( l, t );
    };
    if( tick == 0 || tick >= 49 || ( k.near_hand.x == 10 && k.near_hand.y == 16 &&
                                     k.far_hand.x == 26 && k.far_hand.y == 15 &&
                                     k.body.x == 0 && k.body.y == 0 ) ) {
        quad( 0, 0, 32, 32, 0, 0 );
        return;
    }
    // UDP #15 has a lower shoulder and a shorter reach. Keep the original
    // weighted foreground for every patch, including the hands and sleeves.
    const int offset = variant == 15 ? 1 : 0;
    const int top = 12 + offset, bottom = 19 + offset;
    const int split = 20 - offset;
    const int dx = k.body.x, dy = k.body.y;
    const int nx = k.near_hand.x - 10, ny = k.near_hand.y - 16;
    const int fx = k.far_hand.x - 26, fy = k.far_hand.y - 15;
    const auto arm = [&]( joint shoulder, joint wrist ) {
        // Reuse short overlapping sleeve strips to fill the bent elbow.
        const int n = std::max( 1, int( std::ceil( std::hypot( wrist.x - shoulder.x,
                                    wrist.y - shoulder.y ) / 2.f ) ) );
        for( int i = 0; i < n; ++i ) {
            const float t = float( i ) / n;
            const int x = std::lround( shoulder.x + ( wrist.x - shoulder.x ) * t );
            const int y = std::lround( shoulder.y + ( wrist.y - shoulder.y ) * t + 5 * t * ( 1 - t ) );
            if( offset ) {
                // On the short sleeve only these three columns precede the
                // fingers. Stamping the hand here would repeat every nail.
                quad( 20, 13, 23, 17, x - 21, y - 15 );
            } else {
                quad( 23, top + 1, 28, bottom - 1, x - 25, y - 15 );
            }
        }
    };
    if( fy != 0 || fx != 0 ) {
        arm( { 18.f + dx, 15.f + dy }, k.far_hand );
    }
    // On #15 the far knuckle outline starts one row above the sleeve.
    // Give it to the fist even when the head lunges independently.
    quad( fy == 0 && fx == 0 ? split : 23, top - offset, 32, bottom, fx, fy );
    const int head = action == bite ? std::lround( dx * .75f ) : 0;
    quad( 0, 0, offset ? 23 : 32, top, dx + head, dy );
    if( head ) {
        quad( 12, top - 2, 20, top, dx + head / 2, dy + 1 );
    }
    if( nx > 3 ) {
        // Cover the printed knuckles at the resting position with the sleeve.
        quad( 0, top, 8, bottom, dx, dy );
        quad( 13, top, split, bottom, dx, dy );
        quad( 21, top, 26, bottom, dx - 13, dy );
    } else {
        quad( 0, top, split, bottom, dx, dy );
    }
    // Keep the complete legs and both knees on the original rows.
    // Only the waist bridges the shoulder movement.
    constexpr int hips = 23;
    for( int y = bottom; y < hips; ++y ) {
        const int shift = std::lround( dx * float( hips - y ) / ( hips - bottom ) );
        quad( 0, y, 32, y + 1, shift, 0 );
        if( dy < 0 && y == bottom ) {
            quad( 0, y, 32, y + 1, shift, dy );
        }
    }
    quad( 0, hips, 32, 32, 0, 0 );
    if( nx > 3 ) {
        arm( { 11.f + dx, 15.f + dy }, k.near_hand );
    }
    quad( 7 - offset, top + 1, 14, bottom, nx, ny );
}
} // namespace fp3d_zombie_attack
