#pragma once
#ifndef CATA_SRC_FP3D_SKILL_PIXELS_H
#define CATA_SRC_FP3D_SKILL_PIXELS_H

#include <algorithm>
#include <cmath>

#include "realtime_monster_attack.h"

namespace fp3d_creature_attack
{
// Only sprite-local cues. No target position, path, gameplay RNG or new
// map information is needed on the rendering side.
template<class Dot, class Line, class Arc, class Star>
void skill_pixels( int style, int tick, int feet, const Dot &dot, const Line &line,
                   const Arc &arc, const Star &star )
{
    namespace a = realtime::monster_attack;
    const int age = tick - ( a::impact - a::first );
    const int power = std::clamp( std::min( tick - 2, 43 - tick ), 1, 16 );
    const int t = std::max( 0, age );
    const int r = 3 + power / 2;
    constexpr float tau = 6.2831853f;
    constexpr unsigned ivory = 0xfffbe1, gold = 0xffbd4a, ice = 0xa6fcff;
    const auto wave = []( float x ) { return static_cast<int>( std::lround( std::sin( x ) * 3 ) ); };
    const auto leaf = [&]( int x, int y, int dir, unsigned light ) {
        line( x, y, x + dir * 2, y - 2, 0x44945e );
        line( x + dir, y, x + dir * 2, y - 1, light );
    };
    const auto mote = [&]( int x, int y, unsigned rim, unsigned light ) {
        dot( x, y + 1, rim );
        dot( x + 1, y, rim );
        dot( x, y, light );
    };
    const auto chevron = [&]( int x, int y, int n, unsigned c ) {
        line( x - n, y + n, x, y, c );
        line( x, y, x + n, y + n, c );
    };
    switch( style ) {
        case a::revive:
        case a::summon: {
            const bool dead = style == a::revive;
            const unsigned rim = dead ? 0x488d88 : 0x864dc6;
            const unsigned bright = dead ? 0x85ffd1 : 0xe6aaff;
            const int radius = 4 + power / 2 + t / 4;
            for( int i = 0; i < 30; ++i ) {
                const float angle = tau * i / 30 + tick * .06f;
                const int x = std::lround( radius * std::cos( angle ) );
                const int y = feet - 2 + std::lround( 3 * std::sin( angle ) );
                dot( x, y, i % 3 ? rim : bright );
                if( i % 5 == 0 ) {
                    const int n = ( tick + i * 7 ) % ( power + 2 );
                    line( x, y - n, x, y - n - 2, rim );
                    dot( x, y - n - 2, bright );
                }
            }
            if( age >= 0 && age < 17 ) {
                const int y = -4 - t / 2;
                if( dead ) {
                    for( int side : { -1, 1 } ) {
                        const int x = side * ( 7 + t / 4 );
                        line( x, y - 2, x, y + 3, bright );
                        line( x - 2, y, x + 2, y, bright );
                        dot( x, y, ivory );
                    }
                } else {
                    for( int i = 0; i < 3; ++i ) {
                        const float angle = i * tau / 3 + tick * .1f;
                        arc( 0, y, 4 + t / 4, angle, angle + 1.47f, bright );
                    }
                    star( 0, y, 2, gold, ivory );
                }
            }
            break;
        }
        case a::empower:
        case a::rally: {
            const bool rank = style == a::empower;
            for( int i = 0; i < 3; ++i ) {
                const int phase = ( tick + 6 * i ) % 18;
                const int y = 4 - phase;
                if( rank ) {
                    const int span = 2 + power / 5;
                    chevron( 0, y + 1, span, 0xb94e26 );
                    chevron( 0, y, span, phase > 11 ? 0xf78e34 : gold );
                    dot( 0, y, ivory );
                } else {
                    for( int side : { -1, 1 } ) {
                        const int x = side * ( 12 - phase / 2 );
                        line( x, y / 2, x + 2 * side, y / 2 - 2, 0x8abefa );
                        dot( x, y / 2, ice );
                    }
                }
            }
            break;
        }
        case a::roots:
        case a::barricade:
        case a::sprout: {
            const bool wall = style == a::barricade;
            for( int i = -2; i <= 2; ++i ) {
                if( !i ) {
                    continue;
                }
                const int dir = i > 0 ? 1 : -1;
                const int x = i * ( style == a::sprout ? 3 : 5 );
                const int length = std::max( 1, power - 4 * ( std::abs( i ) - 1 ) + ( i > 0 ? 1 : -1 ) );
                int tip = x;
                for( int n = 0; n < length; ++n ) {
                    const int y = feet - n;
                    tip = wall ? x : x + dir * wave( n * .47f + i ) / 2;
                    dot( tip, y, wall ? 0xa3849e : 0x39774b );
                    dot( tip + dir, y, wall ? 0xe4c5a7 : 0x8ed15e );
                    if( !wall && n % 5 == 3 ) {
                        leaf( tip, y, n % 2 ? dir : -dir, 0xb1ef6b );
                    }
                }
                if( wall ) {
                    chevron( tip, feet - length, 2, ivory );
                } else {
                    leaf( tip, feet - length, dir, 0xe1ff81 );
                }
            }
            break;
        }
        case a::spore_burst:
        case a::bloom:
        case a::haze: {
            const bool haze = style == a::haze;
            if( style == a::bloom ) {
                for( int i = 0; i < 8; ++i ) {
                    const float angle = tau * i / 8;
                    arc( std::lround( r * std::cos( angle ) ), std::lround( r * std::sin( angle ) ),
                         2, 0, tau, 0xf5a697 );
                }
            }
            for( int i = 0; i < ( haze ? 12 : 22 ); ++i ) {
                const float angle = i * 2.4f;
                const int dist = age < 0 ? 2 + power / 3 : 3 + ( t * ( 4 + i % 4 ) ) / 7;
                const int x = haze ? dist + wave( angle ) : std::lround( dist * std::cos( angle ) );
                const int y = -t / 3 + std::lround( dist * std::sin( angle ) * .72f );
                if( haze ) {
                    arc( x, y, 1 + power / 5, angle, angle + 2.6f, i % 2 ? 0x94bb58 : 0xd6de7a );
                } else if( t < 14 || i % 3 ) {
                    mote( x, y, 0x9b8490, i % 2 ? 0xffefd0 : 0xe4b8d9 );
                }
            }
            break;
        }
        case a::ingest:
        case a::divide_body:
        case a::fuse:
        case a::morph: {
            const bool split = style == a::divide_body;
            const bool hungry = style == a::ingest;
            const unsigned rim = hungry || split ? 0x2a9d83 : 0xb4485c;
            const unsigned light = hungry || split ? 0xb4ff92 : 0xffb08f;
            for( int side : { -1, 1 } ) {
                const int dist = split ? 2 + power * 2 / 3 : 15 - power * 2 / 3;
                const int y = wave( tick * .18f + side );
                if( hungry ) {
                    for( int i = -2; i <= 2; ++i ) {
                        const int x = side * ( 14 - ( tick + 4 * i + 15 ) % 14 );
                        line( x, 2 * i, x + side * 2, 3 * i, rim );
                        dot( x, 2 * i, light );
                    }
                } else {
                    const int x = side * dist;
                    arc( x, y, 2 + power / 5, 0, tau, rim );
                    arc( x, y - 1, 1 + power / 5, 3.6f, 5.7f, light );
                    if( style == a::morph ) {
                        for( int k = 0; k < 3; ++k ) {
                            mote( x, feet - ( tick + 7 * k ) % 20, rim, light );
                        }
                    } else {
                        line( x - side * 2, y, side * 2, y / 2, rim );
                    }
                }
            }
            break;
        }
        case a::feed:
            for( int i = 0; i < 5; ++i ) {
                const int n = ( tick + 3 * i ) % 11;
                mote( 1 + n / 2, n * n / 11 - i % 3, 0x957441, i % 2 ? 0xb3dd69 : 0xffda89 );
            }
            break;
        case a::disappear:
        case a::teleport:
        case a::takeoff:
        case a::conceal:
            for( int i = 0; i < 13; ++i ) {
                const int x = ( i * 13 ) % 23 - 11;
                const int y = ( i * 7 + tick ) % 22 - 11;
                const int n = 1 + power / 4;
                if( style == a::takeoff ) {
                    line( x, y, x, y + n, ice );
                } else {
                    const bool portal = style == a::teleport;
                    line( x, y, x + n, y, portal ? 0x9461e4 : 0x605c93 );
                    dot( x + n, y, portal ? 0x96fcff : 0xb7afd6 );
                }
            }
            break;
        case a::mimic:
        case a::whistle:
        case a::rattle:
        case a::broadcast:
        case a::dance: {
            const bool notes = style == a::dance || style == a::whistle;
            const unsigned color = style == a::broadcast ? ice : notes ? 0xf49cc4 : gold;
            for( int i = 0; i < 3; ++i ) {
                const int n = ( tick + 6 * i ) % 18;
                const int x = 2 + n / 2;
                if( notes ) {
                    const int y = 3 - n;
                    const int offset = style == a::dance && i == 1 ? -x : x;
                    mote( offset, y, 0x9459a5, color );
                    line( offset + 1, y, offset + 1, y - 4, color );
                    line( offset + 1, y - 4, offset + 3, y - 3, ivory );
                } else if( style == a::rattle ) {
                    const int y = wave( n * .83f );
                    line( x, y, x + 1, y - 2, color );
                    line( x + 1, y - 2, x + 2, y, ivory );
                } else if( style == a::mimic ) {
                    const int h = 1 + std::abs( wave( n * .45f ) );
                    line( x, -h, x, h, color );
                    dot( x, 0, ivory );
                } else {
                    arc( 0, 0, x, -.68f, .68f, color );
                }
            }
            break;
        }
        case a::searchlight:
        case a::photo:
        case a::dazzle:
            if( style == a::searchlight ) {
                const int y = std::lround( 9 * std::sin( tick * .17f ) );
                line( 1, 0, 15, y - 3, 0xc8a562 );
                line( 1, 0, 15, y + 3, 0xc8a562 );
                line( 2, 0, 15, y, ivory );
                arc( 15, y, 3, 0, tau, 0xffda85 );
            } else {
                const int n = age < 0 ? 1 + power / 6 : std::max( 1, 10 - t );
                star( 0, 0, n, style == a::photo ? ice : gold, ivory );
                if( n > 2 ) {
                    line( -n / 2, -n / 2, n / 2, n / 2, ivory );
                    line( -n / 2, n / 2, n / 2, -n / 2, ivory );
                }
            }
            break;
        case a::heal:
        case a::operate:
            for( int i : { -1, 1 } ) {
                const int y = 5 - ( tick + 8 * i ) % 16;
                star( i * 6, y, 2, 0x57ecae, ivory );
            }
            if( style == a::operate ) {
                const int offset = wave( tick * .26f );
                line( 0, offset, 10, offset - 1, 0x70c2ed );
                line( 2, -offset, 9, 2, ivory );
                dot( 10, offset, 0xff5257 );
            }
            break;
        case a::dynamo:
        case a::shock_charge:
            for( int i : { -1, 1 } ) {
                const int x = style == a::dynamo ? i * 6 : i * 2;
                const int y = wave( i + tick * .41f );
                line( x + 3, y - 6, x - 2, y, ice );
                line( x - 2, y, x + 2, y, ivory );
                line( x + 2, y, x - 3, y + 6, 0x48abff );
            }
            break;
        case a::throw_arc:
        case a::deploy:
        case a::sludge: {
            const bool drone = style == a::deploy;
            const int x = std::min( 19, t ), y = drone ? -t / 2 : t * ( t - 16 ) / 11;
            if( style == a::sludge ) {
                for( int i = 0; i < 5; ++i ) {
                    const int n = std::max( 0, x - 2 * i );
                    mote( n, n * ( n - 11 ) / 18 + i % 2, 0x74498b, 0xd599d7 );
                }
            } else if( drone ) {
                line( x - 2, y, x + 2, y, 0x9db3c1 );
                line( x - 1, y - 1, x + 1, y - 1, ivory );
                dot( x, y, 0xff4f28 );
                if( age >= 0 ) {
                    line( x - 3, y - 2, x + 3, y - 2, tick % 2 ? ice : 0x668b9f );
                }
            } else {
                mote( x, y, 0x59493c, 0xdfbc91 );
                if( t > 2 ) {
                    line( x - 2, y + 1, x - 5, y + ( t < 10 ? 3 : -2 ), 0xd1bb9c );
                }
            }
            break;
        }
        case a::pull_field:
        case a::drain:
        case a::mind_wave: {
            const bool psi = style == a::mind_wave;
            const unsigned c = psi ? 0xe293ff : style == a::drain ? 0xfc4c68 : 0x6de2ff;
            for( int i = 0; i < 3; ++i ) {
                const int x = 14 - ( tick + 5 * i ) % 14;
                if( psi ) {
                    arc( 0, 0, x, -1, 1, c );
                    arc( 0, 0, x, 2.2f, 4.1f, c );
                } else {
                    const int y = ( i - 1 ) * x / 3;
                    line( x, y, x + 3, y + i - 1, c );
                    dot( x, y, ivory );
                }
            }
            break;
        }
        case a::corrosive_cut:
        case a::web:
            for( int i = -1; i <= 1; ++i ) {
                if( style == a::web ) {
                    line( 0, 0, r + 4, i * 7, 0xe2edf5 );
                    arc( 0, 0, r + 3 * i, -.48f, .48f, 0xafc2d7 );
                } else {
                    const int y = t / 2 + 2 * i;
                    line( 0, y, 5, y - 5, 0xccff66 );
                    mote( 6, y - 6, 0x689e30, ivory );
                }
            }
            break;
        default:
            break;
    }
}
} // namespace fp3d_creature_attack
#endif
