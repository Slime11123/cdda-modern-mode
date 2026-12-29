#pragma once
#ifndef CATA_SRC_FP3D_EVOLUTION_H
#define CATA_SRC_FP3D_EVOLUTION_H

#include <algorithm>
#include <cmath>
#include <vector>

#include "fp3d_creature_attack.h"
#include "realtime_evolution.h"

namespace fp3d_evolution
{
using fp3d_creature_attack::silhouette;
float original_height( const std::string &id );
struct box {
    float x, y, w, h;
};
struct strip {
    box uv, dst;
};
struct layer {
    std::vector<strip> strips;
    bool draw_background = true;
    template<class Emit>
    void mesh( bool left, Emit emit ) const {
        for( const auto &part : strips ) {
            const auto &u = part.uv;
            const auto &p = part.dst;
            const float a = left ? 1 - u.x - u.w : u.x;
            const float x = left ? 1 - p.x - p.w : p.x;
            emit( a, u.y + u.h, x, p.y + p.h );
            emit( a + u.w, u.y + u.h, x + p.w, p.y + p.h );
            emit( a + u.w, u.y, x + p.w, p.y );
            emit( a, u.y, x, p.y );
        }
    }
};
struct skin {
    const silhouette &s;
    box rect;
    box bounds() const {
        return { rect.x + rect.w * s.l / s.w, rect.y + rect.h * s.t / s.h,
                 rect.w * ( s.r - s.l ) / s.w, rect.h * ( s.b - s.t ) / s.h };
    }
};

struct pose {
    layer parts[2];
};
inline float ease( float t ) {
    t = std::clamp( t, 0.f, 1.f );
    return t * t * ( 3.f - 2.f * t );
}

// Work in a single foot-anchored raster, even when the two native cells
// have different padding, resolution, pivots or billboard dimensions.
// Each output pixel belongs to exactly one original skin (no alpha fade).
inline pose draw( const skin &a, const skin &b, int frame ) {
    pose result;
    const int tick = frame - realtime::evolution::first;
    if( tick <= 1 || tick >= realtime::evolution::steps - 2 ) {
        result.parts[tick > 1].strips.push_back( { { 0, 0, 1, 1 }, { 0, 0, 1, 1 } } );
        return result;
    }
    const float t = tick / float( realtime::evolution::steps - 1 );
    const float change = ease( ( t - .29f ) / .47f );
    const auto mix = [change]( float x, float y ) { return x + ( y - x ) * change; };
    const auto old = a.bounds(), next = b.bounds();
    const float width = mix( old.w, next.w ), height = mix( old.h, next.h );
    const int w = std::max( 1, int( std::round( mix( a.s.r - a.s.l, b.s.r - b.s.l ) ) ) );
    const int h = std::max( 1, int( std::round( mix( a.s.b - a.s.t, b.s.b - b.s.t ) ) ) );
    const float dx = width / w, dy = height / h;
    const float origin = mix( old.x, next.x ), foot = mix( old.y + old.h, next.y + next.h );
    const float tuck = ease( t / .24f ) - ease( ( t - .32f ) / .34f );
    const float rise = ease( ( t - .43f ) / .29f ) - ease( ( t - .74f ) / .22f );
    const float pulse = std::sin( t * 24.f ) * tuck;
    const float spread = std::clamp( next.w / old.w - 1.f, 0.f, 1.f );
    const int rows = std::max( 1, h + int( std::round( h * ( .06f * rise - .14f * tuck + .025f * pulse ) ) ) );
    struct pixel {
        int source = -1, u = 0, v = 0;
    };
    const int margin = 2 + w / 4, stride = w + 2 * margin;
    std::vector<pixel> grid( rows * stride );
    for( int y = 0; y < rows; ++y ) {
        const float v = ( y + .5f ) / rows;
        const float upper = 1 - ease( ( v - .35f ) / .53f );
        const float rib = std::max( 0.f, 1 - std::abs( v - .42f ) * 3.1f );
        const int lean = std::round( upper * w * ( .083f * tuck - .05f * rise + .022f * pulse ) );
        const int swell = std::round( rib * w * ( .063f * tuck + .038f * rise + .025f * pulse ) );
        const int side = std::clamp( swell, 0, margin - std::abs( lean ) );
        const int span = w + 2 * side;
        for( int i = 0; i < span; ++i ) {
            const int x = margin + lean - side + i;
            const float u = ( i + .5f ) / span;
            const auto sample = [&]( const silhouette &s, int source ) {
                // Broad new appendages unfurl outwards from the shoulder girdle.
                const float wing = source * spread * upper * ( 1.f - ease( ( t - .41f ) / .36f ) );
                const float stance = ( 1 - source ) * change * spread * ease( ( v - .46f ) / .26f );
                const float fx = u + ( u - .5f ) * ( .46f * wing + .74f * stance );
                const float fy = v - std::abs( u - .5f ) * .22f * wing;
                if( fx < 0 || fx >= 1 || fy < 0 || fy >= 1 ) {
                    return pixel{};
                }
                const int sx = s.l + int( fx * ( s.r - s.l ) );
                const int sy = s.t + int( fy * ( s.b - s.t ) );
                return s.mask[sy * s.w + sx] ? pixel{ source, sx, sy } : pixel{};
            };
            const auto before = sample( a.s, 0 ), after = sample( b.s, 1 );
            // A ragged front opens at the ribs. Skin, exposed bones, head,
            // extremities and finally the stance change at different times.
            const float grain = ( ( 17 * i + 31 * y + 7 * i * y ) % 23 - 11 ) * .004f;
            const float legs = ease( ( v - .50f ) / .22f );
            const float front = .28f + .57f * std::abs( v - .40f ) +
                                ( 1 - legs ) * .31f * std::abs( u - .49f ) + grain * ( 1 - .72f * legs );
            const float boundary = front + ( after.source < 0 ? .038f : 0.f );
            grid[y * stride + x] = t >= boundary ? after : before;
        }
    }
    // When differently posed limbs cross, keep the torso connected to the
    // stance. Fill single-pixel cracks only where adjacent opaque pixels
    // belonged to the two different skins.
    for( int y = 1; y + 1 < rows; ++y ) {
        for( int x = 1; x + 1 < stride; ++x ) {
            const int i = y * stride + x;
            if( grid[i].source < 0 ) {
                for( int d : { stride, 1, stride + 1, stride - 1 } ) {
                    if( grid[i - d].source >= 0 && grid[i + d].source >= 0 &&
                        grid[i - d].source != grid[i + d].source ) {
                        grid[i] = grid[i - d];
                        break;
                    }
                }
            }
        }
    }
    // Discard clipped remnants of the old limbs and wait until new tips
    // touch the body. Preserve intrinsically separate native details (spores,
    // sparks and shadows) when their source component is still intact.
    if( t > .20f && t < .81f ) {
        std::vector<int> labels( grid.size(), -1 ), queue;
        int main = -1, largest = 0;
        std::vector<bool> clipped;
        for( int start = 0; start < int( grid.size() ); ++start ) {
            if( grid[start].source < 0 || labels[start] != -1 ) {
                continue;
            }
            const int label = clipped.size();
            clipped.push_back( false );
            queue.clear();
            queue.push_back( start );
            labels[start] = label;
            for( size_t j = 0; j < queue.size(); ++j ) {
                const int k = queue[j];
                const auto &p = grid[k];
                const auto &s = p.source ? b.s : a.s;
                for( int oy = -1; oy <= 1; ++oy ) {
                    for( int ox = -1; ox <= 1; ++ox ) {
                        const int n = k + oy * stride + ox;
                        if( n < 0 || n >= int( grid.size() ) || k % stride + ox < 0 || k % stride + ox >= stride ) {
                            continue;
                        }
                        if( grid[n].source < 0 ) {
                            if( p.u + ox >= 0 && p.u + ox < s.w && p.v + oy >= 0 && p.v + oy < s.h &&
                                s.mask[( p.v + oy ) * s.w + p.u + ox] ) {
                                clipped[label] = true;
                            }
                        } else if( labels[n] == -1 ) {
                            labels[n] = label;
                            queue.push_back( n );
                        }
                    }
                }
            }
            if( int( queue.size() ) > largest ) {
                main = label;
                largest = queue.size();
            }
        }
        for( size_t i = 0; i < grid.size(); ++i ) {
            if( labels[i] >= 0 && labels[i] != main && clipped[labels[i]] ) {
                grid[i].source = -1;
            }
        }
    }
    for( int y = 0; y < rows; ++y ) {
        for( int x = 0; x < stride; ) {
            const pixel p = grid[y * stride + x];
            if( p.source < 0 ) {
                ++x;
                continue;
            }
            const auto &art = p.source ? b : a;
            const auto &r = art.rect;
            const float sw = art.s.w, sh = art.s.h;
            const int start = x++;
            while( x < stride ) {
                const auto &q = grid[y * stride + x];
                if( q.source != p.source || q.v != p.v || q.u != p.u + x - start ) {
                    break;
                }
                ++x;
            }
            result.parts[p.source].strips.push_back( {
                { p.u / sw, p.v / sh, ( x - start ) / sw, 1 / sh },
                { ( origin + ( start - margin ) * dx - r.x ) / r.w,
                  ( foot + ( y - rows ) * dy - r.y ) / r.h, ( x - start ) * dx / r.w, dy / r.h }
            } );
        }
    }
    // Both foreground passes share a single native ground shadow.
    result.parts[1].draw_background = result.parts[0].strips.empty();
    return result;
}
} // namespace fp3d_evolution
#endif
