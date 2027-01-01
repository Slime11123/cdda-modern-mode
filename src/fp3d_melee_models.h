#pragma once
#ifndef CATA_SRC_FP3D_MELEE_MODELS_H
#define CATA_SRC_FP3D_MELEE_MODELS_H

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <string_view>

#include "fp3d_held_tools.h"

namespace fp3d_held_tools
{
// The first grip is the origin. Local +Y follows the handle, +X is the
// cutting edge. All construction is in millimetres until builder::face().
enum class form {
    sword, greatsword, katana, sabre, rapier, dagger, knife, kris, machete,
    kukri, cleaver, awl, axe, pick, hammer, halberd, polehammer, poleblade,
    scythe, spear, fork, shovel, broom, staff, sport, bat, baton, mace, board,
    macuahuitl, tonfa, flail, whip, knuckle, claw, fist, shears, chainsaw, saw,
    lamp, pan
};

struct recipe {
    std::string_view id;
    form style;
    int mm;
    unsigned metal;
    unsigned shaft;
    unsigned trim;
    bool paired;
};

inline constexpr recipe melee_catalog[] = {
#include "fp3d_melee_catalog.inc"
};

inline const recipe *melee_recipe( std::string_view id )
{
    const auto end = std::end( melee_catalog );
    const auto it = std::lower_bound( std::begin( melee_catalog ), end, id,
    []( const recipe &r, std::string_view key ) {
        return r.id < key;
    } );
    return it != end && it->id == id ? it : nullptr;
}

class melee_builder : private builder
{
    using f = form;
    const recipe &r;
    const f style;
    const float len;
    const unsigned metal, haft, trim;
    const bool paired;
    float second = 0.f;
    static constexpr unsigned leather = 0x4d3029, cord = 0x252433;

    bool has( std::string_view token ) const {
        return r.id.find( token ) != std::string_view::npos;
    }

    static unsigned tint( unsigned rgb, float factor ) {
        unsigned out = 0;
        for( int shift : { 0, 8, 16 } ) {
            out |= std::min( 255u, static_cast<unsigned>( ( ( rgb >> shift ) & 255 ) * factor ) ) << shift;
        }
        return out;
    }

    void band( float y, float height, float rad, unsigned color, float width = 1 ) {
        rod( 0, y, 0, y + height, rad, rad, color, 12, width );
    }

    void wrap( float y, float length, float radius, unsigned color ) {
        band( y, length, radius, color, .87f );
        for( float i = 5; i < length - 3; i += 13 ) {
            band( y + i, 2.3f, radius + .7f, tint( color, 1.36f ), .87f );
        }
        band( y, 4, radius + 1, trim, .89f );
        band( y + length - 4, 4, radius + 1, trim, .89f );
    }

    // Convex, bevelled cross-sections. Sweep the ridge, spine and sharpened
    // edge separately, including the reverse side visible in third person.
    using section = std::array<point, 8>;
    static section cross( float x, float y, float w, float depth ) {
        return { { { x + w, y, 0 }, { x + w * .61f, y, depth * .73f },
                { x, y, depth }, { x - .79f * w, y, depth * .77f },
                { x - w, y, 0 }, { x - .79f * w, y, -depth * .77f },
                { x, y, -depth }, { x + w * .61f, y, -depth * .73f } } };
    }
    void bevel( const section &a, const section &b, unsigned color ) {
        constexpr float light[] = { 1.42f, 1.06f, .85f, 1.19f, 1.14f, .82f, 1.03f, 1.38f };
        for( int i = 0; i < 8; ++i ) {
            const auto j = ( i + 1 ) % 8;
            face( a[i], b[i], b[j], a[j], tint( color, light[i] ) );
        }
    }
    void cap( const section &side, bool top, unsigned color ) {
        for( int i = 1; i < 7; ++i ) {
            const int k = top ? 7 - i : i;
            const auto &tip = side[k + ( top ? -1 : 1 )];
            face( side[0], side[k], tip, tip, color );
        }
    }

    void blade( float y, float length, float width, float bend = 0, bool leaf = false ) {
        const float depth = std::clamp( width * .17f, 2.2f, 6.f );
        const bool wide = style == f::cleaver || style == f::machete;
        const float base = leaf ? .32f : wide ? .7f : 1.f;
        auto last = cross( 0, y, width * base, depth );
        cap( last, false, metal );
        for( int i = 1; i <= 16; ++i ) {
            const float t = i / 16.f;
            float x = bend * t * t;
            if( style == f::kris ) {
                x += width * .32f * std::sin( 25.132741f * t );
            } else if( style == f::kukri ) {
                x -= width * 1.15f * std::sin( 3.141593f * t );
            }
            float w = leaf ? .32f + .83f * std::sin( t * 3.141593f ) :
                      wide ? .7f + .38f * t : 1.f - .29f * t;
            if( style == f::kukri || style == f::sabre ) {
                w += .39f * std::sin( std::max( 0.f, t - .48f ) * 5.9f );
            }
            if( t > .8125f && style != f::cleaver ) {
                const float tip = ( t - .8125f ) / .1875f;
                if( style == f::katana || style == f::knife || wide ) {
                    x -= .60f * width * tip * tip;
                }
                w *= std::max( .012f, 1.f - ( wide ? .62f : 1.f ) * tip * tip );
            }
            const auto next = cross( x, y + length * t, w * width, depth * ( .4f + .6f * w ) );
            bevel( last, next, metal );
            last = next;
        }
        cap( last, true, metal );
    }

    void guard( float y, float span ) {
        const bool fencing = style == f::rapier && !has( "estoc" );
        if( style == f::katana || fencing ) {
            const float guard = fencing ? 59.f : 41.f;
            band( y, 6, guard, fencing ? metal : dark, .92f );
            band( y + 2, 2, guard + .8f, trim, .92f );
            if( fencing ) {
                rod( 0, y - 24, 0, y, 21, guard, metal, 16 );
                rod( 0, y, 0, y + 16, guard, 11, tint( metal, .8f ), 16 );
            }
        } else {
            const float rise = has( "jian" ) || has( "kriegsmesser" ) ? 19.f : -8.f;
            for( int s : { -1, 1 } ) {
                rod( 0, y, s * span, y + rise, 10, 5.5f, metal, 8, 1.2f );
                rod( s * span, y + rise, s * ( span + 7 ), y + rise, 7, 8, trim, 8 );
            }
            band( y - 8, 19, 20, trim, .78f );
        }
        if( fencing || style == f::sabre || has( "broadsword" ) || has( "trench" ) ) {
            const unsigned col = fencing ? metal : trim;
            rod( 13, y, 68, y - 11, 6, 6, col, 8 );
            rod( 68, y - 11, 64, -22, 6, 6, col, 8 );
            rod( 64, -22, 42, -60, 6, 5, col, 8 );
            rod( 42, -60, 0, -67, 5, 6, col, 8 );
        }
    }

    void edged() {
        const bool small = len < 520 || style == f::knife || style == f::dagger || style == f::awl;
        second = paired ? std::clamp( len * .104f, 108.f, 168.f ) : 0.f;
        const float h = ( small ? 49.f : 69.f ) + second;
        const float bottom = !paired && ( style == f::katana || has( "longsword" ) ) && len > 800 ?
                             -155.f : small ? -58.f : -79.f;
        const float rad = small ? 13.2f : 15.7f;
        unsigned grip = style == f::katana || small ? cord : leather;
        if( has( "wood" ) || has( "bokken" ) || has( "hunting" ) ) {
            grip = haft;
        } else if( has( "swiss" ) || has( "boxcutter" ) ) {
            grip = red;
        }
        wrap( bottom, h - bottom, rad, grip );
        rod( 0, bottom - 13, 0, bottom, rad * .84f, rad * 1.38f, metal, 10, .83f );
        band( bottom - 9, 4, rad * 1.26f, trim, .85f );
        if( style == f::katana ) {
            for( float y = bottom + 10; y < h - 11; y += 17 ) {
                for( int s : { -1, 1 } ) {
                    rod( -9, y - 6, 9, y + 6, 2, 2, trim, 5, .65f, s * 12.6f );
                    rod( -9, y + 6, 9, y - 6, 2, 2, trim, 5, .65f, s * 12.6f );
                }
            }
        } else if( small ) {
            for( int s : { -1, 1 } ) {
                block( 0, 29 * s, 6, 6, 25, trim );
            }
        }
        const float length = std::max( 38.f, len + bottom - h - 14 );
        if( style == f::awl ) {
            rod( 0, h, 0, h + length * .8f, 5, 4, metal, 8 );
            rod( 0, h + length * .8f, 0, h + length, 4, .4f, bright, 6 );
            return;
        }
        if( !small || has( "combat" ) || style == f::dagger || has( "trench" ) ||
            style == f::katana || has( "bayonet" ) || has( "KABAR" ) ) {
            guard( h, small ? 34 : style == f::greatsword ? 176 : style == f::sabre ? 59 : 96 );
        }
        float width = small ? 15 : 25;
        float bend = 0;
        if( style == f::rapier ) {
            width = has( "estoc" ) ? 13 : 6;
        } else if( style == f::katana || style == f::sabre ) {
            width = style == f::katana ? 17 : 21;
            bend = -length * ( style == f::katana ? .057f : has( "scimitar" ) ? .175f : .108f );
            band( h + 7, 18, width + 1, trim, .4f );
        } else if( style == f::cleaver || style == f::machete || style == f::kukri ) {
            width = style == f::cleaver ? 44 : 27;
            bend = width * ( style == f::kukri ? 1.65f : .65f );
        } else if( style == f::greatsword ) {
            width = 32;
            band( h, 112, 24, leather, .48f );
            for( int s : { -1, 1 } ) {
                rod( 0, h + 112, 69 * s, h + 147, 13, 1, metal, 6, .64f );
            }
        }
        blade( h + 2, length, width, bend );
        if( has( "rambo" ) || has( "combat" ) || has( "serrated" ) ) {
            for( int i = 0; i < 7; ++i ) {
                rod( -11, h + 8 + i * 6, -18, h + 12 + i * 6, 4, .4f, edge, 4 );
            }
        }
    }

    // A socketed axe head with a flared, curved edge and bevel on both sides.
    void axe_head( float y, float size, int s ) {
        const unsigned head = has( "fire_ax" ) ? red : metal;
        const auto point_at = [&]( int row, int column, int side ) -> point {
                const float t = row / 3.f - 1.f;
                const float x = column == 0 ? 0 : ( column == 1 ? .81f : 1.f ) - .096f * t * t;
                const float h = column == 0 ? .20f : .55f;
                const float z = column == 0 ? .18f : column == 1 ? .075f : .005f;
                return { x * s * size, y + ( h * t - .10f * x ) * size, z * side * size };
        };
        for( int j = 0; j < 6; ++j ) {
            for( int side : { -1, 1 } ) {
                const int a = s == side ? j : j + 1, b = s == side ? j + 1 : j;
                for( int col : { 0, 1 } ) {
                    face( point_at( a, col, side ), point_at( a, col + 1, side ),
                          point_at( b, col + 1, side ), point_at( b, col, side ), col ? bright : head );
                }
            }
            face( point_at( j, 2, s ), point_at( j, 2, -s ), point_at( j + 1, 2, -s ),
                  point_at( j + 1, 2, s ), bright );
        }
        for( int end : { 0, 6 } ) {
            const int side = end == 0 ? -s : s;
            for( int col : { 0, 1 } ) {
                face( point_at( end, col, side ),
                      point_at( end, col + 1, side ),
                      point_at( end, col + 1, -side ),
                      point_at( end, col, -side ), col ? bright : edge );
            }
        }
    }

    void pole( float top, float radius ) {
        const float head = std::clamp( .18f * len, 83.f, 248.f );
        if( style == f::spear || style == f::poleblade ) {
            const bool sharp = has( "point" ) || has( "sharpen" ) || has( "wood" );
            const bool curved = style == f::poleblade;
            const float length = curved ? .30f * len : sharp ? .62f * head : head;
            const float base = top - length;
            const float w = curved ? 32.f : sharp ? 15.f : has( "pike" ) ? 19.f : 25.f;
            band( base - 38, 47, radius + 3, metal );
            for( int i = 0; i < 5; ++i ) {
                band( base - 75 + i * 8, 6, radius + 1, i % 2 ? trim : leather );
            }
            blade( base, length, w, curved ? -.15f * length : 0, !curved && !sharp );
            if( has( "qiang" ) || has( "dory" ) ) {
                for( int i = -3; i <= 3; ++i ) {
                    rod( 0, base - 37, i * 16, base - 186 + i * i * 3, 7, 1, red, 6, .7f, 14 );
                }
            }
        } else if( style == f::fork ) {
            const int teeth = has( "rake" ) ? 9 : has( "pitchfork" ) ? 5 : 3;
            const float span = len < 500 ? 12 : teeth > 5 ? 155 : 75;
            block( 0, top - head, span * 2 + 5, radius, radius, metal );
            for( int i = 0; i < teeth; ++i ) {
                const float x = ( 2.f * i / ( teeth - 1 ) - 1.f ) * span;
                rod( x, top - head, x * 1.11f, top, radius * .50f, .45f, metal, 7 );
            }
        } else if( style == f::halberd || style == f::axe ) {
            const bool halberd = style == f::halberd;
            const float size = std::clamp( .162f * len, 74.f, 167.f );
            const float y = top - ( halberd ? head : .5f * size );
            band( y - 49, 92, radius + 10, dark, 1.1f );
            band( y - 61, 12, radius + 7, trim );
            axe_head( y, size, 1 );
            if( halberd ) {
                blade( y + 29, head - 29, 19.f, 0, true );
                rod( 0, y + 20, -96, y - 45, 26, 2, metal, 6, .5f );
            } else if( has( "battleaxe" ) ) {
                axe_head( y, size * .85f, -1 );
            } else if( has( "fire" ) || has( "crash" ) ) {
                rod( 0, y, -98, y + 24, 26, 1, red, 6 );
            } else {
                block( -28, y, 62, 56, 41, metal );
            }
        } else if( style == f::pick || style == f::scythe ) {
            const bool hook = style == f::scythe;
            const float span = std::clamp( len * .46f, 77.f, 595.f );
            const float base = top - .15f * span;
            band( base - 20, 42, radius + 5, dark );
            for( int s : { 1, -1 } ) {
                if( hook && s < 0 ) {
                    break;
                }
                for( int j = 0; j < 9; ++j ) {
                    const float t = j / 9.f, next = ( j + 1 ) / 9.f;
                    const auto drop = [&]( float x ) {
                        return base + span * x * ( .52f - ( hook ? .94f : .77f ) * x );
                    };
                    const float width = std::min( .095f * span, 30.f );
                    const float taper = s == -1 ? .66f : .98f;
                    rod( s * t * span, drop( t ), s * next * span, drop( next ),
                         width * ( 1 - taper * t ), width * ( 1 - taper * next ), metal, 6,
                         hook ? .19f : s == -1 ? 1.5f : .64f );
                }
            }
        } else if( style == f::shovel || style == f::broom ) {
            const float base = top - head;
            const float w = has( "snow" ) || has( "broom" ) ? 170.f : 99.f;
            band( base - 57, 85, 20, dark );
            if( style == f::shovel ) {
                auto a = cross( 0, base, w * .48f, 9 );
                auto b = cross( 0, base + .22f * head, w, 13 );
                auto c = cross( 0, top - .2f * head, w * .87f, 9 );
                auto d = cross( 0, top, has( "snow" ) ? w : 25, 2 );
                cap( a, false, edge );
                bevel( a, b, edge );
                bevel( b, c, metal );
                bevel( c, d, metal );
                cap( d, true, bright );
            } else {
                block( 0, base, 2 * w, 35, 48, haft );
                for( int i = -8; i <= 8; ++i ) {
                    rod( i * w / 8, base, i * w / 7, top, 11, 13, i % 2 ? 0xba9661 : 0xdbb371, 6, 2 );
                }
            }
        } else {
            const bool spiked = style == f::polehammer || has( "warhammer" );
            const float y = top - ( style == f::polehammer ? 145 : 57 );
            const float width = has( "mjolnir" ) ? 73 : spiked ? 31 : 49;
            rod( -85, y, 86, y, width, width, tint( metal, .64f ), 8 );
            for( int s : { 1, -1 } ) {
                if( s < 0 && spiked ) {
                    rod( -65, y, -192, y + 49, width, 1, metal, 6, .74f );
                } else {
                    rod( s * 69, y, s * 89, y, width + 2, width + 2, trim, 8 );
                    rod( s * 89, y, s * 104, y, width + 4, width, metal, 8 );
                }
            }
            if( style == f::polehammer ) {
                rod( 0, y, 0, top, 26, .5f, metal, 6 );
            }
            band( y - width - 26, 25, 21, metal );
        }
    }

    void club( float top, float start ) {
        if( style == f::bat || style == f::baton ) {
            const bool bat = style == f::bat;
            const float radius = has( "log" ) ? 81 : bat ? 34 : has( "club" ) ? 32 : 15;
            const int sides = has( "kanabo" ) ? 8 : 14;
            const float middle = start + ( top - start ) * .56f;
            rod( 0, start, 0, middle, 15, radius, haft, sides );
            rod( 0, middle, 0, top - 14, radius, radius * .99f, haft, sides );
            rod( 0, top - 14, 0, top, radius, radius * .8f, haft, sides );
            if( bat ) {
                band( middle + 3, 12, radius + .8f, trim );
                band( middle + 21, 4, radius + .8f, leather );
            }
            if( has( "wire" ) ) {
                for( int i = 0; i < 16; ++i ) {
                    band( top - 29 - 15 * i, 4, radius + 3, steel );
                }
            }
            if( has( "nail" ) || has( "bolt" ) || has( "kanabo" ) || has( "wire" ) ) {
                const float reach = has( "nail" ) || has( "spiked" ) ? 49.f : 13.f;
                for( int i = 0; i < 11; ++i ) {
                    const float y = middle + ( top - middle ) * ( i + .5f ) / 11;
                    for( int s : { -1, 1 } ) {
                        rod( 22 * s, y, ( radius + reach ) * s, y + 8, 7,
                             reach > 20 ? .45f : 5.5f, steel, 6, 1, i % 2 ? 14 : -14 );
                    }
                }
            }
        } else if( style == f::board || style == f::macuahuitl ) {
            const bool tooth = style == f::macuahuitl;
            const float w = tooth ? 58 : 42;
            block( 0, .5f * ( top + start ), 2 * w, top - start, 28, haft );
            if( tooth || has( "nail" ) ) {
                for( int i = 0; i < 12; ++i ) {
                    const float y = top - 26 - ( top - start ) * i / 14;
                    for( int s : { -1, 1 } ) {
                        rod( ( w - 5 ) * s, y, ( w + 28 ) * s, y + 5, tooth ? 22 : 4, tooth ? 14 : .6f,
                             tooth ? 0x35454d : metal, 4, tooth ? .34f : 1.f );
                    }
                }
            }
        } else if( style == f::mace ) {
            const float y = top - 84;
            const bool spikes = has( "morningstar" );
            rod( 0, y - 66, 0, y - 28, 20, 49, metal );
            band( y - 28, 56, 49, tint( metal, .67f ) );
            rod( 0, y + 28, 0, y + 67, 49, 17, metal );
            for( int s : { -1, 1 } ) {
                if( spikes ) {
                    for( int t = -1; t <= 1; ++t ) {
                        rod( 29 * s, y + 25 * t, 104 * s, y + 82 * t, 14, 1, bright, 7 );
                        rod( 20 * s, y + 23 * t, 74 * s, y + 62 * t, 12, 1, metal, 7, 1, 29 * s );
                    }
                } else {
                    for( int k = -1; k <= 1; ++k ) {
                        rod( s * ( 48 - 12 * std::abs( k ) ), y - 47, s * ( 66 - 13 * std::abs( k ) ),
                             y + 33, 14, 12, metal, 6, .5f, k * 31 );
                    }
                }
            }
            band( y - 80, 13, 23, trim );
            rod( 0, y + 58, 0, top, 18, 3, trim, 8 );
        } else if( style == f::tonfa ) {
            rod( -81, top, len - 81, top, 15, 17, haft, 12 );
            rod( len - 98, top, len - 81, top, 18, 18, trim, 12 );
        } else if( style == f::sport ) {
            if( has( "crutches" ) ) {
                for( int s : { -1, 1 } ) {
                    rod( 0, 95, s * 77, top, 11, 12, metal );
                }
                block( 0, top, 215, 47, 53, rubber );
            } else {
                rod( 0, top - 45, has( "golf" ) ? 88 : 265, top, 20, 31, metal, 8, .52f );
            }
        } else if( style == f::lamp ) {
            const bool lit = has( "lit" ) || has( "_on" );
            rod( 0, top - 110, 0, top - 60, 19, 36, dark );
            band( top - 60, 53, 36, has( "flash" ) ? rubber : leather );
            band( top - 8, 8, 34, lit ? 0xffdf75 : metal );
            if( lit && has( "torch" ) ) {
                for( int i = -2; i < 3; ++i ) {
                    rod( i * 10, top, i * 17 + 18, top + 163 - i * i * 18, 25, 1,
                         i % 2 ? yellow : 0xf66522, 6 );
                }
            }
        } else if( style == f::pan ) {
            const float radius = .28f * len;
            rod( -9, top - radius, 9, top - radius, radius, radius, metal, 20 );
            rod( 9, top - radius, 14, top - radius, radius - 8, radius - 8, dark, 20 );
        } else {
            band( top - 40, 40, 17, metal );
            band( top - 48, 7, 18, trim );
            if( has( "cane" ) || has( "wizard" ) ) {
                rod( 0, top - 8, 53, top, 15, 18, haft );
                rod( 53, top, 76, top - 37, 18, 11, trim );
            }
        }
    }

    void compact() {
        if( paired ) {
            // A heavy hand weapon needs a second purchase. For a stone
            // place the grips on opposite ends of the same central mass.
            second = 104.f;
            if( has( "rock" ) ) {
                rod( 0, -49, 0, 47, 45, 97, 0x706f70, 8 );
                rod( 0, 47, 0, 149, 97, 41, 0x978e81, 8 );
                return;
            }
            wrap( 49, 108, 15, rubber );
        }
        wrap( -49, 101, 13, leather );
        if( style == f::fist ) {
            if( has( "tazer" ) ) {
                block( 0, 55, 72, 51, 39, rubber );
                for( int s : { -1, 1 } ) {
                    band( 75, 7, 18, yellow );
                    rod( 22 * s, 78, 22 * s, 103, 5, 4, steel );
                }
            } else if( has( "brick" ) ) {
                block( 15, 6, 91, 187, 61, red );
            } else {
                const float radius = has( "large" ) ? 98 : 42;
                rod( 0, -radius, 0, 0, .6f * radius, radius, 0x797571, 7 );
                rod( 0, 0, 0, radius, radius, .41f * radius, 0x988e7e, 7 );
            }
        } else if( style == f::shears ) {
            for( int s : { -1, 1 } ) {
                rod( -s * 15, -47, 0, 63, 8, 6, rubber, 7 );
                rod( 0, 63, s * 14, std::max( 118.f, len - 62 ), 11, 1, metal, 6, .29f, s * 3 );
            }
            block( 0, 63, 10, 10, 16, trim );
        } else {
            const bool blades = style == f::claw || has( "katar" ) || has( "dagger" );
            const unsigned co = has( "brass" ) ? brass : metal;
            block( 41, 0, 12, 103, 18, co );
            for( int i = 0; i <= 4; ++i ) {
                const float y = i * 24.f - 48;
                rod( 0, y, 43, y, 5, 5, co, 7 );
                if( ( has( "nail" ) || has( "skewer" ) || has( "studded" ) ) && i < 4 ) {
                    rod( 44, y + 12, 85, y + 12, 6, .5f, steel, 6 );
                }
            }
            const int n = style == f::claw ? 1 : 0;
            for( int i = -n; blades && i <= n; ++i ) {
                rod( 43, i * 31, std::max( 138.f, len ), i * 39 + 12, n ? 11 : 21, .6f, metal, 6, .32f );
            }
        }
    }

    void flex() {
        const float start = style == f::flail && len > 900 ? len * .56f : paired ? 171.f : 94.f;
        band( -66, start + 69, 14, haft );
        wrap( -61, 115, 16, leather );
        band( start - 14, 22, 17, trim );
        if( paired ) {
            second = std::min( 295.f, start - 50 );
            wrap( second - 48, 95, 16, leather );
        }
        const float reach = std::clamp( len - start, 120.f, 815.f );
        float x = 0, y = start;
        for( int j = 1; j <= 22; ++j ) {
            const float t = j / 22.f;
            const float nx = reach * ( style == f::flail ? .27f * std::sin( 1.6f * t ) :
                                       .34f * std::sin( 5.4f * t ) );
            const float ny = start - reach * t * t * .72f;
            const float rad = style == f::flail ? 7 : 9 - 6 * t;
            rod( x, y, nx, ny, rad, rad, style == f::flail ? ( j % 2 ? metal : edge ) :
                 has( "razor" ) ? steel : leather, 7 );
            x = nx;
            y = ny;
        }
        if( style == f::flail ) {
            rod( x, y, x + 25, y - 117, 34, 45, metal, 9 );
            for( int s : { 1, -1 } ) {
                rod( x, y - 78, x + 79 * s, y - 88, 17, .5f, metal, 7 );
            }
        }
    }

    void power_saw() {
        const bool chain = style == f::chainsaw;
        const bool pole = has( "polesaw" ) || has( "spear" );
        const float y = pole ? len * .63f : chain ? 258 : 108;
        const float end = std::max( y + 140, len - 92 );
        const unsigned paint = has( "elec" ) ? 0x427585 : 0xd95a23;
        band( -66, y + 75, 15, rubber );
        block( -41, 0, 15, 133, 27, paint );
        block( -20, -62, 61, 18, 30, paint );
        block( -20, 61, 61, 18, 30, paint );
        if( paired ) {
            second = pole ? 344 : chain ? 181 : 114;
        }
        if( chain ) {
            block( -91, y - 33, 121, 223, 131, paint );
            block( -91, y - 30, 113, 112, 144, rubber );
            for( int i = 0; i < 6; ++i ) {
                block( -95, y - 67 + 14 * i, 93, 6, 148, edge );
            }
            for( int s : { 1, -1 } ) {
                block( -21, y - 79, 51, 22, 30, rubber, 58 * s );
            }
            block( -12, y - 7, 18, 113, 23, rubber );
            block( -33, y + 33, 113, 14, 117, dark );
        }
        const float x = chain ? -80 : 0;
        const float width = chain ? 74 : 42;
        block( x, ( end + y ) / 2, width, end - y, 13, metal );
        block( x, ( end + y ) / 2, width * .32f, ( end - y ) * .72f, 14, edge );
        for( int s : { 1, -1 } ) {
            block( x + s * width / 2, ( end + y ) / 2, 6, end - y, 15, dark );
            if( chain || s == 1 ) {
                for( float p = y + 34; p < end; p += 18 ) {
                    rod( x + s * width / 2, p, x + s * ( width / 2 + 9 ), p + 5, 6, 2, steel, 5 );
                }
            }
        }
        if( has( "_on" ) ) {
            block( -25, 36, 8, 11, 33, 0x8ad63c );
        }
    }

    void shaft() {
        const bool is_pole = style == f::polehammer || style == f::poleblade ||
                             style == f::spear || style == f::halberd || style == f::staff;
        const float rear = is_pole && len > 1200 ? std::min( 515.f, len * .28f ) :
                           std::clamp( len * .115f, 58.f, 185.f );
        const float top = std::max( 115.f, len - rear );
        const float radius = len < 400 ? 11 : is_pole ? 15 : 14;
        if( paired ) {
            second = std::clamp( .32f * len, 112.f, is_pole ? 365.f : 286.f );
        }
        const float start = second + 55;
        const float head = std::clamp( .18f * len, 83.f, 248.f );
        float end = top;
        if( style == f::poleblade ) {
            end -= .30f * len;
        } else if( style == f::spear || style == f::shovel || style == f::fork || style == f::broom ) {
            end -= head;
            if( style == f::spear && ( has( "point" ) || has( "sharpen" ) || has( "wood" ) ) ) {
                end += head * .38f;
            }
        } else if( style == f::halberd ) {
            end -= head;
        } else if( style == f::tonfa || style == f::bat || style == f::baton ||
                   style == f::board || style == f::macuahuitl ) {
            end = start;
        } else if( style == f::mace || style == f::polehammer || style == f::lamp || style == f::pan ) {
            end = top - ( style == f::polehammer ? 135 : style == f::pan ? .28f * len : 81 );
        }
        rod( 0, -rear, 0, std::max( end, start ), radius + 1, radius, haft );
        band( -rear, 12, radius + 4, metal );
        band( -rear + 12, 4, radius + 3, trim );
        wrap( -51, 103, radius + 1, is_pole ? leather : rubber );
        if( paired ) {
            wrap( second - 53, 106, radius + 1, leather );
        }
        if( style >= f::axe && style <= f::broom ) {
            pole( top, radius );
        } else {
            club( style == f::tonfa ? start : top, start );
        }
    }

    public:
        melee_builder( fp3d_geometry::mesh &target, const recipe &profile, bool both ) :
            builder( target ), r( profile ), style( r.style ), len( static_cast<float>( r.mm ) ),
            metal( r.metal ), haft( r.shaft ), trim( r.trim ), paired( both ) {}

        // Return the support palm's distance from the main grip, in metres.
        float make() {
            if( style <= f::awl ) {
                edged();
            } else if( style == f::whip || style == f::flail ) {
                flex();
            } else if( style == f::chainsaw || style == f::saw ) {
                power_saw();
            } else if( style >= f::knuckle && style <= f::shears ) {
                compact();
            } else {
                shaft();
            }
            // Clock the blade about its handle so both the bevel and the flat
            // remain visible to the wielder. Never rotate the support offset.
            const float a = style <= f::broom ? -.64f : -.28f;
            const float c = std::cos( a ), s = std::sin( a );
            for( auto &v : mesh.vertices ) {
                for( auto *p : { &v.position, &v.normal } ) {
                    const float x = ( *p )[0], z = ( *p )[2];
                    ( *p )[0] = c * x - s * z;
                    ( *p )[2] = s * x + c * z;
                }
            }
            return second * scale;
        }
};

} // namespace fp3d_held_tools
#endif // CATA_SRC_FP3D_MELEE_MODELS_H
