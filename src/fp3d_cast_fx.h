#pragma once
#ifndef CATA_SRC_FP3D_CAST_FX_H
#define CATA_SRC_FP3D_CAST_FX_H

#include "fp3d_creature_attack.h"
#include "fp3d_skill_pixels.h"

namespace fp3d_creature_attack
{
// A visible, identified monster may have only a font glyph in this pack.
// Preserve the entire original quad and animate only the surrounding pixels.
inline constexpr int glyph = -1;

// Local pixel accents only. Projectile travel, blast radius and hit feedback
// are owned by the simulation and the existing world effects.
struct accent {
    float l, t, r, b;
    unsigned rgb;
};

template<class Emit>
void cast_fx( int key, int frame, bool mirror, Emit emit )
{
    namespace attack = realtime::monster_attack;
    if( frame < ( key == glyph ? attack::first : attack::special_first ) || frame > attack::maximum ) {
        return;
    }
    const int style = ( frame - attack::first ) / attack::span;
    const int tick = ( frame - attack::first ) % attack::span;
    if( style == attack::zombie_voice || tick < 3 || tick >= 43 ) {
        return;
    }
    const auto &cells = thread_images().cells;
    const auto it = cells.find( key );
    if( key != glyph && ( it == cells.end() || !it->second.visible() ) ) {
        return;
    }
    static const silhouette symbol{ 32, 32, 6, 4, 26, 28, 0, nullptr, {} };
    const auto &s = key == glyph ? symbol : it->second;
    const int w = s.r - s.l, h = s.b - s.t;
    const auto *port = find_port( s.joints, style );
    const bool left = faces_left( port, s.joints );
    const bool face = style == attack::acid_spray || style == attack::scream ||
                      style == attack::mimic || style == attack::whistle || style == attack::feed ||
                      style == attack::haze || style == attack::sludge || style == attack::drain;
    const bool muzzle = style == attack::shoot;
    const bool central = style == attack::detonate || style == attack::cast_spell ||
                         ( style >= attack::revive && !face && style != attack::throw_arc &&
                           style != attack::deploy && style != attack::web && style != attack::operate &&
                           style != attack::broadcast && style != attack::pull_field &&
                           style != attack::corrosive_cut && style != attack::photo );
    const float target = !s.joints ? .35f : ( face ? s.joints->face_y : s.joints->y ) / 255.f;
    float ox = ( s.l + s.r ) * .5f, oy = s.t + h * .44f;
    if( style == attack::searchlight ) {
        oy = s.t + h * .18f;
    } else if( key == glyph ) {
        if( !central ) {
            ox = s.r;
        }
    } else if( port ) {
        const float x = s.l + w * ( port->x / 255.f ), y = s.t + h * ( port->y / 255.f );
        float best = 1e9f;
        for( const auto &p : strips( s, key, frame ) ) {
            const int i = std::clamp( int( x ) - p.u, 0, p.length - 1 );
            const float dx = p.u + i + .5f - x, dy = p.v + .5f - y;
            const float dist = dx * dx + dy * dy;
            if( dist < best ) {
                best = dist;
                ox = p.x + i + ( left ? 0 : 1 );
                oy = p.y + .5f;
            }
        }
    } else if( !central && s.joints && style >= attack::revive ) {
        // Follow the actual jaw or hand through the motion, including
        // overlapping forearms. Never use the rightmost shadow pixel.
        const float contact = ( face ? s.joints->face_x : s.joints->x ) / 255.f;
        const float x = s.l + w * ( left ? 1 - contact : contact );
        const float y = s.t + target * h;
        float best = 1e9f;
        for( const run &p : strips( s, key, frame ) ) {
            const int i = std::clamp( int( x ) - p.u, 0, p.length - 1 );
            const float dx = p.u + i + .5f - x, dy = p.v + .5f - y;
            if( dx * dx + dy * dy < best ) {
                best = dx * dx + dy * dy;
                ox = p.x + i + ( left ? 0 : 1 );
                oy = p.y + .5f;
            }
        }
    } else if( !central ) {
        // Find the tip on the current pose, including overhangs, recoil,
        // weighted animation frames, and cropped or doubled atlas slots.
        const float row = s.t + target * h;
        float best = -1e6f;
        for( const run &p : strips( s, key, frame ) ) {
            if( p.y > s.t + .81f * h ) {
                continue;
            }
            const float edge = left ? p.x : p.x + p.length;
            const float score = ( left ? -edge : edge ) -
                                std::abs( p.y + .5f - row ) * ( muzzle ? .28f : face ? 1.38f : .65f );
            if( score > best ) {
                best = score;
                ox = edge;
                oy = p.y + .5f;
            }
        }
    }
    // Work on a coarse pixel grid. Draw each cell once, coalescing adjacent
    // colours so overlapping spark cores have no z fighting in 3D.
    constexpr int side = 56, origin = 24;
    std::array<unsigned, side * side> ink{};
    const auto dot = [&]( int x, int y, unsigned c ) {
        if( x >= -origin && x < side - origin && y >= -origin && y < side - origin ) {
            ink[( y + origin ) * side + x + origin] = c;
        }
    };
    const auto line = [&]( int x, int y, int a, int b, unsigned c ) {
        const int n = std::max( 1, std::max( std::abs( a - x ), std::abs( b - y ) ) );
        for( int i = 0; i <= n; ++i ) {
            dot( x + std::lround( float( ( a - x ) * i ) / n ),
                 y + std::lround( float( ( b - y ) * i ) / n ), c );
        }
    };
    const auto star = [&]( int x, int y, int r, unsigned edge, unsigned core ) {
        line( x - r, y, x + r, y, edge );
        line( x, y - r, x, y + r, edge );
        dot( x, y, core );
    };
    const auto arc = [&]( int x, int y, int r, float a, float b, unsigned col ) {
        const int n = std::max( 1, int( 2 * r * ( b - a ) ) );
        for( int i = 0; i <= n; ++i ) {
            const float angle = a + ( b - a ) * i / n;
            dot( x + std::lround( r * std::cos( angle ) ),
                 y + std::lround( r * std::sin( angle ) ), col );
        }
    };
    const int age = tick - 20;
    const int charge = std::min( 4, tick / 4 );
    constexpr unsigned white = 0xfffbe1;
    constexpr float tau = 6.2831853f;
    const float step = std::max( 1.f, std::round( std::max( w, h ) / 32.f ) );
    switch( style ) {
        case attack::acid_spray:
            if( age < 0 ) {
                line( 0, 0, 0, charge / 2, 0x96d725 );
                dot( 0, 0, 0xeaff8e );
                if( tick > 10 ) {
                    dot( 1, 1, 0x6cb62c );
                }
            } else {
                for( int i = 0; i < 6; ++i ) {
                    const int t = age - i * 2;
                    if( t < 0 || t > 12 ) {
                        continue;
                    }
                    const int x = 2 + t + t / 2, y = t * ( t - 7 ) / 18 + i % 3 - 1;
                    line( x - 2, y + 1, x, y + 1, 0x568e19 );
                    line( x - 2, y, x + 1, y, 0xabe12d );
                    dot( x, y, 0xedff9a );
                    dot( x - 1, y - 2 - i % 2, 0x9fe142 );
                }
            }
            break;
        case attack::scream:
            if( age < 0 ) {
                for( int dy : { -1, 1 } ) {
                    line( 2, dy, 2 + charge, dy * ( 1 + charge / 2 ), 0xffcd83 );
                }
            } else {
                for( int i : { 0, 5, 10 } ) {
                    const int t = age - i;
                    if( t < 0 || t > 12 ) {
                        continue;
                    }
                    const int r = 2 + t;
                    arc( 0, 0, r + 1, -.89f, .89f, 0xe37b58 );
                    arc( 0, 0, r, -.9f, .9f, t < 8 ? 0xfff3cb : 0xffb775 );
                }
            }
            break;
        case attack::discharge: {
            if( age >= 14 ) {
                break;
            }
            const int reach = age < 0 ? charge + 1 : 18 - age / 2;
            const int seed = tick / 2;
            int x = 0, y = 0;
            for( int i = 1; i <= 6; ++i ) {
                const int a = reach * i / 6;
                const int b = i == 6 ? 0 : ( seed * ( i + 3 ) + i * 5 ) % 7 - 3;
                line( x, y + 1, a, b + 1, 0x4281f8 );
                line( x, y, a, b, 0xc6fdff );
                if( age >= 0 && ( i == 2 || i == 4 ) ) {
                    const int sign = i == 2 ? -1 : 1;
                    line( a, b, a + 2, b + 3 * sign, 0x6ecaff );
                    line( a + 2, b + 3 * sign, a + 5, b + ( seed % 3 + 2 ) * sign, 0x9df3ff );
                }
                x = a;
                y = b;
            }
            star( 0, 0, 2, 0x56dfff, white );
            break;
        }
        case attack::detonate: {
            const int r = age < 0 ? 3 + charge + tick % 3 : 6 + age / 2;
            for( int i = 0; i < 10; ++i ) {
                const float a = tau * i / 10 + tick * .04f;
                const int d = r + ( i % 3 );
                const int x = std::lround( std::cos( a ) * d ), y = std::lround( std::sin( a ) * d );
                if( age < 0 || age < 11 ) {
                    line( x, y, x * 3 / 4, y * 3 / 4, 0xee5028 );
                }
                dot( x, y, age > 12 ? 0xe66939 : 0xffc54c );
            }
            if( age < 9 ) {
                star( 0, 0, age < 0 ? 1 + tick % 3 : 6 - age / 2, 0xff8c2d, white );
                if( tick >= 15 ) {
                    arc( 0, 0, r - 2, 0.f, tau, 0xffdb62 );
                }
            }
            break;
        }
        case attack::shoot:
            if( age >= 0 && age < 6 ) {
                const int n = 8 - age;
                line( 0, 0, n + 2, 0, 0xff982d );
                for( const int dy : { -1, 1 } ) {
                    line( 1, 0, n - 1, dy * ( n / 2 ), 0xff9626 );
                    line( 1, dy, n - 2, dy, 0xffd551 );
                }
                line( 0, 0, n, 0, white );
            } else if( age >= 6 && age < 16 ) {
                dot( age / 2, -age / 3, 0xbac3cd );
                dot( age / 2 - 1, -age / 3 - 1, 0x8e99a5 );
            }
            break;
        case attack::cast_spell: {
            const int r = age < 0 ? 4 + charge * 2 : 12 + age / 4;
            for( int i = 0; i < 6; ++i ) {
                const float a = tau * i / 6 + tick * .062f;
                arc( 0, 0, r, a, a + ( age < 10 ? .74f : .3f ), age < 10 ? 0xaa80ff : 0x8169d1 );
                const int x = std::lround( r * std::cos( a ) ), y = std::lround( r * std::sin( a ) );
                star( x, y, age < 12 ? 1 : 0, 0x81e6ff, white );
            }
            if( age >= 0 && age < 10 ) {
                star( 0, 0, 6 - age / 2, 0xcfa1ff, white );
                arc( 0, 0, 2 + age / 2, 0.f, tau, 0xb3f7ff );
            }
            break;
        }
        default:
            if( style >= attack::revive ) {
                const int feet = std::clamp( int( ( s.b - oy ) / step ), 3, 19 );
                skill_pixels( style, tick, feet, dot, line, arc, star );
            } else if( key == glyph && age >= 0 && age < 10 ) {
                const int r = 3 + age / 2;
                if( style == attack::bite || style == attack::clamp ) {
                    line( 0, -r, r, 0, white );
                    line( 0, r, r, 0, white );
                } else if( style == attack::rake || style == attack::lash ) {
                    for( int y : { -3, 0, 3 } ) {
                        line( 0, y, r, y - r, 0xffb788 );
                    }
                } else {
                    arc( 0, 0, r, -1, 1, 0xffd08e );
                    star( r, 0, 2, 0xff935d, white );
                }
            }
            break;
    }
    for( int y = 0; y < side; ++y ) {
        for( int x = 0; x < side; ++x ) {
            const unsigned c = ink[y * side + x];
            if( !c ) {
                continue;
            }
            const int start = x;
            while( x + 1 < side && ink[y * side + x + 1] == c ) {
                ++x;
            }
            const auto edge = [&]( int col ) {
                const float u = ( std::floor( ox ) + ( left ? -1.f : 1.f ) * ( col - origin ) * step ) / s.w;
                return mirror ? 1 - u : u;
            };
            const float a = edge( start ), b = edge( x + 1 );
            const float top = std::floor( oy ) + ( y - origin ) * step;
            emit( accent{ std::min( a, b ), top / s.h, std::max( a, b ), ( top + step ) / s.h, c } );
        }
    }
}
} // namespace fp3d_creature_attack
#endif
