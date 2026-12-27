#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>
#include <vector>

#include "realtime_monster_fall.h"

namespace fp3d_zombie_fall
{
using realtime::monster_fall::first;
using realtime::monster_fall::last;

// Authored in a 32-pixel side view, facing right. Separate contacts for
// hips, chest, skull, leading elbow and palm, trailing knee and boot.
struct joint {
    float x, y;
};
struct pose {
    joint hip, chest, skull;
    int nod;
    joint elbow, palm, knee, boot;
    int fore, hind, reach;
};
inline constexpr pose poses[] = {
    { {16,21},{15,14},{15,6}, 0,{22,15},{28,15},{12,26},{10,30},0,0,0 },
    { {15,21},{16,14},{16,6}, 4,{22,15},{28,14},{13,26},{10,30},1,0,0 },
    { {14,22},{16,15},{17,7}, 8,{21,16},{27,15},{14,27},{10,30},3,0,1 },
    { {13,24},{16,17},{18,9},12,{21,19},{27,18},{15,28},{10,30},5,1,2 },
    { {13,25},{17,18},{20,11},15,{22,21},{27,22},{16,29},{10,30},7,1,4 },
    { {13,25},{18,19},{23,13},19,{22,24},{27,27},{16,29},{ 8,30},9,2,6 },
    { {13,25},{19,21},{25,16},23,{21,26},{27,30},{15,29},{ 7,29},10,4,7 },
    { {12,26},{20,24},{27,20},36,{19,28},{26,30},{12,29},{ 5,28},10,7,8 },
    { {10,27},{19,27},{27,26},70,{21,30},{30,30},{ 7,29},{ 1,26},10,10,9 },
    { {10,26},{19,25},{27,23},51,{20,29},{28,30},{ 6,28},{ 1,26},9,8,8 },
    { {10,27},{19,27},{27,25},66,{21,30},{30,30},{ 6,29},{ 0,29},10,10,9 },
    // The hands draw in, the head lifts, the elbows give way.
    { {10,27},{19,27},{27,24},55,{20,30},{28,30},{ 6,29},{ 0,29},10,10,8 },
    { {10,27},{19,26},{27,22},37,{18,29},{26,30},{ 7,29},{ 1,29},9,10,6 },
    { {11,27},{19,24},{26,19},20,{17,28},{23,30},{ 9,29},{ 2,29},7,10,5 },
    { {12,26},{19,22},{25,16},12,{18,26},{23,30},{11,29},{ 4,29},5,9,4 },
    { {12,26},{19,23},{26,18},27,{17,27},{23,30},{11,29},{ 4,29},7,9,5 },
    { {11,27},{19,26},{27,23},48,{20,30},{28,30},{ 9,29},{ 3,29},9,10,7 },
    { {11,27},{19,27},{27,25},64,{20,30},{29,30},{ 9,29},{ 2,29},10,10,8 },
    { {11,27},{19,27},{27,24},57,{20,30},{28,30},{10,29},{ 3,29},10,9,7 },
    // Plant the hand, tuck a knee, raise the pelvis, then unload the arm.
    { {12,26},{19,25},{26,22},38,{17,29},{23,30},{12,29},{ 5,29},8,8,6 },
    { {12,25},{19,23},{26,19},24,{18,27},{23,30},{14,29},{ 7,29},6,7,5 },
    { {12,23},{19,21},{26,17},17,{20,26},{23,30},{15,29},{ 8,29},5,5,4 },
    { {12,21},{19,20},{25,15},13,{20,25},{23,30},{16,28},{ 9,30},4,3,3 },
    { {12,22},{19,21},{25,17},27,{19,26},{23,30},{16,29},{ 9,30},6,4,3 },
    { {12,21},{18,19},{24,14},18,{20,24},{23,29},{15,27},{10,30},4,2,2 },
    { {13,21},{17,17},{22,11},12,{21,22},{25,25},{15,26},{10,30},3,1,2 },
    { {14,21},{16,15},{19,8}, 8,{21,19},{27,20},{14,26},{10,30},2,0,1 },
    { {15,20},{15,13},{15,5},-4,{21,16},{27,16},{12,25},{10,30},0,0,0 },
    { {16,22},{16,15},{18,7},10,{22,17},{28,17},{13,26},{10,30},2,1,0 },
    { {16,21},{16,14},{16,6}, 4,{22,16},{28,15},{12,26},{10,30},1,0,0 },
    { {16,21},{15,14},{15,6}, 0,{22,15},{28,15},{12,26},{10,30},0,0,0 }
};
static_assert( std::size( poses ) == last - first + 1 );

struct run {
    int x, y, end;
    struct { int x, y; } dst;
};

// Rasterise each bone separately onto the original pixel grid. Sample
// backwards from integer destination cells, so bent joints cannot leave
// holes between neighbouring texels. Consecutive translations share a quad.
struct painter {
    int w, h, floor;
    std::vector<run> runs;
    void dot( int x, int y, int u, int v ) {
        if( u < 0 || v < 0 || u >= w || v >= h || y >= floor ) {
            return;
        }
        if( !runs.empty() ) {
            auto &prev = runs.back();
            if( prev.dst.y == y && prev.y == v && prev.end == u &&
                prev.dst.x + u - prev.x == x ) {
                ++prev.end;
                return;
            }
        }
        runs.push_back( { u, v, u + 1, { x, y } } );
    }

    void patch( int l, int t, int r, int b, joint source, joint target, float angle,
                float scale_x = 1.f, float scale_y = 1.f ) {
        const float c = std::cos( angle ), s = std::sin( angle );
        const float mx = ( l + r - 1 ) * .5f - source.x, my = ( t + b - 1 ) * .5f - source.y;
        const float cx = target.x + c * mx * scale_x - s * my * scale_y;
        const float cy = target.y + s * mx * scale_x + c * my * scale_y;
        const float rx = ( std::abs( c ) * ( r - l ) * scale_x + std::abs( s ) * ( b - t ) * scale_y ) * .5f;
        const float ry = ( std::abs( s ) * ( r - l ) * scale_x + std::abs( c ) * ( b - t ) * scale_y ) * .5f;
        for( int y = std::floor( cy - ry ); y <= cy + ry; ++y ) {
            for( int x = std::floor( cx - rx ); x <= cx + rx; ++x ) {
                const float dx = x - target.x, dy = y - target.y;
                const int u = std::lround( source.x + ( dx * c + dy * s ) / scale_x );
                const int v = std::lround( source.y + ( dy * c - dx * s ) / scale_y );
                if( u >= l && u < r && v >= t && v < b ) {
                    dot( x, y, u, v );
                }
            }
        }
    }
    void bone( int l, int t, int r, int b, joint a, joint z, joint p, joint q ) {
        const float ax = z.x - a.x, ay = z.y - a.y, dx = q.x - p.x, dy = q.y - p.y;
        const float angle = std::atan2( dy, dx ) - std::atan2( ay, ax );
        const float length = std::clamp( std::hypot( dx, dy ) / std::max( 1.f, std::hypot( ax, ay ) ), .68f, 1.55f );
        patch( l,t,r,b,a,p,angle, std::abs( ax ) > std::abs( ay ) ? length : 1.f,
               std::abs( ax ) > std::abs( ay ) ? 1.f : length );
    }
};

// The far foot stays planted longer than the trailing foot. The second
// push ends in a one-knee crouch before the two legs straighten.
inline void humanoid( painter &out, const pose &k, int l, int t, int r, int b, bool hulk, bool reaching )
{
    const float sx = ( r - l ) / 32.f, sy = ( b - t ) / 32.f;
    const auto x = [&]( float n ) { return int( std::lround( l + n * sx ) ); };
    const auto y = [&]( float n ) { return int( std::lround( t + n * sy ) ); };
    const auto pt = [&]( joint p ) -> joint { return { l + p.x * sx, t + p.y * sy }; };
    const auto limb = [&]( int left, int top, int right, int bottom, joint a, joint z, joint p, joint q ) {
        out.bone( x( left ), y( top ), x( right ), y( bottom ), pt( a ), pt( z ), pt( p ), pt( q ) );
    };
    const float down = k.hind * .1f;
    const joint rear_hip{ k.hip.x + 3, k.hip.y };
    const joint rear_knee{ 19 - down * 7, 26 + down * 3 };
    const joint rear_boot{ 21 - down * 15, 30 - down };
    const int split = hulk ? 14 : 16;
    limb( split, 24, 32, 32, {20,26},{21,30},rear_knee,rear_boot );
    limb( split - 1, 20, 29, 28, {18,21},{20,26},rear_hip,rear_knee );
    limb( 0, 24, split + 1, 32, {12,26},{10,30},k.knee,k.boot );
    limb( 2, 19, split + 1, 28, {13,21},{12,26},{k.hip.x - 2,k.hip.y},k.knee );
    const int neck = hulk ? 9 : reaching ? 12 : 14;
    const int shoulder = hulk ? 21 : reaching ? 20 : 22;
    // Layer the far arm first. The nearer elbow remains visible across the ribs.
    const joint far_elbow{ k.elbow.x + 4, k.elbow.y - 2 };
    const joint far_palm{ k.palm.x + 7, k.palm.y - 1 };
    if( k.fore >= 4 && ( reaching || hulk ) ) {
        limb( 16, 12, 26, 19, {17,15},{23,15},k.chest,far_elbow );
        limb( 21, 11, 32, 20, {22,15},{28,15},far_elbow,far_palm );
    }
    limb( 0, neck - 1, shoulder + 2, 24, {16,21},{15,14},k.hip,k.chest );
    if( hulk ) {
        limb( 0, 0, 15, 16, {8,12},{10,5}, {k.chest.x-4,k.chest.y+1},
              {k.chest.x-4+down*4,k.chest.y-6+down*2} );
    }
    if( reaching || hulk ) {
        limb( 15, 12, 25, 20, {16,15},{22,15},k.chest,k.elbow );
        limb( 20, 11, 32, 19, {22,15},{28,15},k.elbow,k.palm );
    } else {
        const float reach = std::min( 1.f, k.fore * .17f );
        const joint elbow{ k.elbow.x - 3 * ( 1 - reach ), k.elbow.y + 2 * ( 1 - reach ) };
        const joint hand{ k.palm.x - 8 * ( 1 - reach ), k.palm.y + 6 * ( 1 - reach ) };
        limb( 13, 11, 21, 20, {16,13},{17,18},k.chest,elbow );
        limb( 14, 14, 22, 23, {17,15},{18,21},elbow,hand );
    }
    // The skull lags the chest on impact and leads it on recovery.
    const float angle = k.nod * .01745329252f;
    out.patch( x( hulk ? 13 : 0 ), y( 0 ), x( hulk ? 26 : 32 ), y( neck ),
               pt( hulk ? joint{19,5} : joint{15,6} ), pt( k.skull ), angle );
}

inline void low_body( painter &out, const pose &k, int l, int t, int r, int b,
                      int hip, int split, bool many, bool air )
{
    const float w = r - l, h = b - t;
    const float fore = k.fore * .1f, hind = k.hind * .1f;
    const int floor = air ? out.h : b;
    const int drop = std::max( 1, b - hip - 1 );
    const int land = std::lround( ( floor - b ) * fore );
    const int dx = std::lround( w * k.reach * .009f );
    // Fold feet towards the outside. Each leg has a planted pad, a bending
    // joint and a separate root. Front legs buckle before the hindquarters.
    const int legs = many ? 4 : 2;
    for( int i = 0; i < legs; ++i ) {
        const bool front = i >= legs / 2;
        const int a = many ? l + i * ( r - l ) / legs : front ? split : l;
        const int z = many ? l + ( i + 1 ) * ( r - l ) / legs : front ? r : split;
        const float f = front ? fore : hind;
        const float sign = front ? 1.f : -1.f;
        const float root = hip - 1;
        const int start = std::lround( root + land + f * drop * .54f );
        const int end = b + land;
        for( int y = start; y < end; ++y ) {
            const float p = ( y - start ) / float( std::max( 1, end - start - 1 ) );
            const int v = std::lround( root + p * ( b - 1 - root ) );
            const float bend = p * ( 2 - p );
            const int shift = std::lround( dx * ( 1 - p ) +
                              sign * f * w * ( many ? .13f : .12f ) * bend );
            // Overlap the folded upper leg with the body. The last row is
            // always sampled from the pad, even in a two-pixel crouch.
            for( int x = a; x < z; ++x ) {
                out.dot( x + shift, y, x, v );
            }
        }
    }
    // Lower the spine one column at a time so the shoulders hit first.
    // The muzzle keeps moving after the rib cage has settled.
    for( int y = hip; y >= t; --y ) {
        const float lift = float( hip - y ) / std::max( 1, hip - t );
        for( int x = l; x < r; ++x ) {
            const float u = ( x - l ) / w;
            const float contact = hind + ( fore - hind ) * std::clamp( ( u - .2f ) * 1.65f, 0.f, 1.f );
            const float tip = std::max( 0.f, ( u - .65f ) / .35f );
            const int dy = land + std::lround( drop * contact * .74f + tip * h * .09f * fore );
            const int tuck = std::lround( lift * h * ( many ? .15f : .04f ) * contact );
            const int shift = std::lround( ( 1 - lift ) * k.reach * .12f );
            out.dot( x + dx + shift, y + dy + tuck, x, y );
        }
    }
}
} // namespace fp3d_zombie_fall
