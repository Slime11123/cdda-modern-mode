#pragma once
#ifndef CATA_SRC_FP3D_HELD_TOOLS_H
#define CATA_SRC_FP3D_HELD_TOOLS_H

#include <cmath>
#include <string_view>

#include "fp3d_geometry.h"

namespace fp3d_held_tools
{
// Same grip frame as HPM1 (+X forward, +Y up, +Z right). Dimensions below
// are in millimetres. Build only on equip, never during a render pass.
enum class family { none, drill, wrench, hammer, torch, bar };

class builder
{
    friend class melee_builder;
    using point = std::array<float, 3>;
    fp3d_geometry::mesh &mesh;
    float scale = .001f;

    void face( point a, point b, point c, point d, unsigned rgb ) {
        point u{}, v{};
        for( int i = 0; i < 3; ++i ) {
            u[i] = b[i] - a[i];
            v[i] = c[i] - a[i];
        }
        point normal{ u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2],
                      u[0] * v[1] - u[1] * v[0] };
        const float length = std::hypot( normal[0], normal[1], normal[2] );
        if( length < .0001f ) {
            return;
        }
        fp3d_geometry::vertex vertex;
        vertex.normal = { normal[0] / length, normal[1] / length, normal[2] / length };
        vertex.color = { ( rgb >> 16 ) / 255.f, ( rgb >> 8 & 255 ) / 255.f, ( rgb & 255 ) / 255.f, 1.f };
        const auto first = static_cast<std::uint32_t>( mesh.vertices.size() );
        const point corners[]{ a, b, c, d };
        for( int i = 0; i < ( c == d ? 3 : 4 ); ++i ) {
            const auto &p = corners[i];
            vertex.position = { p[0] * scale, p[1] * scale, p[2] * scale };
            mesh.vertices.push_back( vertex );
        }
        mesh.indices.insert( mesh.indices.end(), { first, first + 1, first + 2 } );
        if( c != d ) {
            mesh.indices.insert( mesh.indices.end(), { first, first + 2, first + 3 } );
        }
    }

    void rod( float ax, float ay, float bx, float by, float r, float end, unsigned color,
              int sides = 12, float width = 1, float z = 0 ) {
        const float length = std::hypot( bx - ax, by - ay );
        const float nx = ( ay - by ) / length;
        const float ny = ( bx - ax ) / length;
        const auto ring = [&]( int i, float x, float y, float radius ) -> point {
            const float angle = ( i + .5f ) * 6.2831853f / sides;
            const float t = radius * std::cos( angle );
            return { x + nx * t, y + ny * t, z + width * radius * std::sin( angle ) };
        };
        for( int i = 0; i < sides; ++i ) {
            const auto a = ring( i, ax, ay, r );
            const auto b = ring( i + 1, ax, ay, r );
            const auto c = ring( i + 1, bx, by, end );
            const auto d = ring( i, bx, by, end );
            face( a, b, c, d, color );
            if( i > 0 && i + 1 < sides ) {
                face( ring( 0, ax, ay, r ), b, a, a, color );
                face( ring( 0, bx, by, end ), d, c, c, color );
            }
        }
    }

    void block( float x, float y, float length, float height, float depth, unsigned color, float z = 0 ) {
        rod( x - length / 2, y, x + length / 2, y, height * .707107f, height * .707107f,
             color, 4, depth / height, z );
    }

    static constexpr unsigned rubber = 0x232b35, edge = 0x697886, steel = 0xa8b6c3,
                              bright = 0xdce5eb, dark = 0x414c58, yellow = 0xffb31d,
                              red = 0xc63c25, brass = 0xf1ae56, copper = 0xc77642;
public:
    explicit builder( fp3d_geometry::mesh &target ) : mesh( target ) {}

    // The nock is the local origin. The whole shaft shares the bow's material pass.
    void nocked_arrow() {
        rod( 0, 0, 736, 0, 4, 4, 0xb78b54, 8 );
        rod( 735, 0, 746, 0, 5, 7, 0x3c444d, 8 );
        rod( 746, 0, 778, 0, 10, 1, 0xa7b1bb, 4 );
        block( 65, 0, 73, 22, 2, 0xc14c30 );
        block( 65, 0, 73, 2, 22, 0xede9cd );
    }

    family make( std::string_view id ) {
        if( id == "corded_powerdrill" || id == "cordless_drill" || id == "cordless_impact_wrench" ) {
            const bool cord = id == "corded_powerdrill";
            const bool impact = id == "cordless_impact_wrench";
            const unsigned body = cord ? 0x24849a : impact ? red : yellow;
            rod( -9, -60, 6, 63, 17, 21, rubber, 8, .82f );
            rod( -20, -55, -8, 53, 7, 10, body, 8 );
            block( 20, 37, 18, 25, 22, rubber );
            block( 23, 54, 13, 8, 41, red );
            rod( -65, 81, -48, 81, 24, 34, rubber );
            rod( -48, 81, 42, 81, 34, 31, body );
            for( int i = 0; i < 4; ++i ) {
                rod( -43 + i * 6, 81, -40 + i * 6, 81, 35, 35, dark );
            }
            block( 3, 81, 39, 17, 67, rubber );
            block( 4, 82, 27, 4, 68, bright );
            rod( 42, 81, 59, 81, 32, 29, rubber, 16 );
            for( int i = 0; i < 3; ++i ) {
                rod( 47 + 4 * i, 81, 48 + 4 * i, 81, 32, 32, edge, 16 );
            }
            rod( 59, 81, 82, 81, 26, 16, impact ? steel : dark );
            rod( 82, 81, 94, 81, 16, 12, steel );
            if( impact ) {
                rod( 94, 81, 131, 81, 16, 16, dark, 8 );
                rod( 131, 81, 134, 81, 15, 15, rubber, 6 );
            } else {
                rod( 94, 81, 163, 81, 4, 4, bright, 8 );
                for( int i = 0; i < 9; ++i ) {
                    rod( 115 + i * 5, 81, 118 + i * 5, 81, 5, 4, edge, 6 );
                }
                rod( 163, 81, 170, 81, 4, .5f, steel, 8 );
            }
            if( cord ) {
                rod( -10, -56, -16, -83, 9, 6, rubber );
                rod( -16, -83, -51, -125, 5, 4, rubber );
            } else {
                block( 1, -61, 86, 18, 56, body );
                block( 5, -84, 98, 33, 63, rubber );
                block( 4, -97, 96, 6, 64, dark );
                block( 47, -71, 17, 10, 48, red );
                block( 6, -82, 53, 10, 64, body );
            }
            return family::drill;
        }
        if( id == "wrench" || id == "wrench_small" || id == "wrench_large" || id == "wrench_48" ||
            id == "lug_wrench" || id == "socket_wrench_set" ) {
            if( id == "lug_wrench" ) {
                rod( 0, -75, 0, 385, 10, 10, steel );
                rod( -225, 155, 225, 155, 10, 10, steel );
                for( int s : { -1, 1 } ) {
                    rod( 197 * s, 155, 230 * s, 155, 15, 17, dark, 8 );
                    rod( 0, 155 + 197 * s, 0, 155 + 230 * s, 15, 17, dark, 8 );
                }
            } else if( id == "socket_wrench_set" ) {
                rod( 0, -62, 0, 54, 15, 14, rubber );
                rod( 0, 54, 0, 163, 9, 9, bright );
                rod( -15, 160, 13, 160, 22, 22, steel );
                rod( 13, 160, 54, 160, 14, 15, dark, 8 );
            } else if( id == "wrench_48" ) {
                rod( 0, -470, 0, 550, 26, 32, red, 8, .67f );
                block( 0, 535, 95, 110, 60, red );
                block( -32, 623, 36, 165, 44, steel );
                block( 12, 688, 107, 44, 49, dark );
                rod( -32, 552, -32, 602, 37, 37, rubber );
            } else {
                scale *= id == "wrench_small" ? .65f : id == "wrench_large" ? 1.7f : 1.f;
                rod( 0, -63, 0, 115, 13, 17, steel, 8, .52f );
                block( 0, 30, 15, 124, 15, edge );
                rod( 0, 101, -9, 146, 17, 32, steel, 8, .44f );
                rod( -27, 138, -16, 195, 14, 6, bright, 6, .94f );
                rod( 10, 132, 30, 173, 16, 6, steel, 6, .9f );
                block( 0, 129, 28, 18, 27, rubber );
                for( int i = -2; i <= 2; ++i ) {
                    rod( i * 4 - 1, 129, i * 4 + 1, 129, 16, 16, edge );
                }
            }
            return family::wrench;
        }
        const bool sledge = id == "hammer_sledge" || id == "hammer_sledge_short" ||
                            id == "hammer_sledge_engineer" || id == "hammer_sledge_heavy";
        if( sledge || id == "hammer" || id == "hammer_bronze" || id == "primitive_hammer" ||
            id == "makeshift_hammer" ) {
            const bool crude = id == "primitive_hammer" || id == "makeshift_hammer";
            const bool heavy = id == "hammer_sledge_heavy";
            const float top = !sledge ? 187 : id == "hammer_sledge_short" ? 253 :
                              id == "hammer_sledge_engineer" ? 347 : 524;
            const float bottom = top > 400 ? -259 : -66;
            rod( 0, bottom + ( crude ? 0 : 2 ), 0, top + 7, 16, 13, 0xbe7a40, 10, .78f );
            if( !crude ) {
                rod( 0, bottom, 0, 57, 17, 16, rubber, 10, .85f );
                rod( 0, 50, 0, 59, 17, 17, yellow, 10, .85f );
            }
            if( sledge || crude ) {
                const float r = heavy ? 52 : crude ? 28 : 39;
                const float w = r * 1.95f;
                rod( -w, top, w, top, r, r, crude ? 0x88796c : dark, 8 );
                for( int s : { -1, 1 } ) {
                    rod( w * s, top, ( w + 10 ) * s, top, r, r - 5, crude ? edge : steel, 8 );
                }
                if( crude ) {
                    block( 0, top, 23, 57, 55, 0xb8a275 );
                }
            } else {
                const unsigned head = id == "hammer_bronze" ? copper : steel;
                rod( -26, top, 24, top, 21, 19, head, 8, .8f );
                rod( 24, top, 51, top, 16, 11, dark );
                rod( 51, top, 64, top, 16, 17, bright );
                for( int s : { -1, 1 } ) {
                    rod( -20, top + 6, -51, top - 1, 12, 8, head, 6, .64f, 7 * s );
                    rod( -49, top, -76, top - 21, 8, 3, head, 6, .84f, 7 * s );
                }
            }
            return family::hammer;
        }
        if( id == "welder" || id == "welder_crude" || id == "oxy_torch" || id == "propane_torch" ) {
            if( id == "oxy_torch" || id == "propane_torch" ) {
                const bool gas = id == "propane_torch";
                rod( 0, -85, 0, 61, gas ? 28 : 15, gas ? 28 : 15, gas ? 0x3883bd : dark );
                rod( 0, 61, 0, 79, gas ? 28 : 16, 12, steel );
                block( 3, 86, 37, 21, 25, brass );
                rod( -23, 88, -16, 88, 17, 17, red );
                for( int s : { -1, 1 } ) {
                    rod( 16, 86, 154, 119, 5, 5, brass, 8, 1, 6 * s );
                    if( !gas ) {
                        rod( 0, -77, -21, -160, 5, 5, s == 1 ? red : 0x227466, 8, 1, s * 6 );
                    }
                }
                rod( 150, 119, 180, 118, 12, 10, steel );
                rod( 179, 118, 195, 99, 9, 6, copper );
            } else {
                rod( -11, -64, 6, 56, 17, 20, rubber, 10, .85f );
                rod( -13, -68, -6, -42, 20, 18, dark );
                block( 22, 32, 16, 39, 21, red );
                rod( -17, 59, 61, 59, 24, 19, id == "welder" ? 0x287ebb : edge );
                rod( 54, 59, 77, 70, 15, 11, rubber );
                rod( 75, 70, 119, 92, 9, 9, brass );
                rod( 117, 92, 148, 84, 10, 10, steel );
                rod( 144, 85, 182, 73, 14, 11, copper );
                rod( 182, 73, 186, 72, 8, 8, dark );
                rod( 186, 72, 202, 67, 2, 2, bright );
                rod( -11, -66, -31, -132, 10, 8, rubber );
                rod( -31, -132, -81, -163, 8, 7, rubber );
            }
            return family::torch;
        }
        if( id == "crowbar" || id == "heavy_crowbar" || id == "makeshift_crowbar" ||
            id == "exodii_prybar" || id == "halligan" || id == "nail_puller_bronze" ) {
            const float top = id == "heavy_crowbar" ? 865 : id == "halligan" ? 475 :
                              id == "exodii_prybar" ? 542 : id == "nail_puller_bronze" ? 146 : 303;
            const float bottom = top > 800 ? -565 : -.4f * top;
            const float r = top > 400 ? 16 : 11;
            const unsigned paint = id == "makeshift_crowbar" ? 0x89614a :
                                   id == "nail_puller_bronze" ? copper : id == "crowbar" ? red : dark;
            rod( 0, bottom, 0, top, r, r, paint, 8 );
            rod( 0, bottom + 2, -14, bottom - 42, r, 4, steel, 6, 1.6f );
            if( id == "halligan" || id == "exodii_prybar" ) {
                rod( -36, top, 91, top, 22, 3, steel, 8 );
                rod( -25, top, -59, top - 76, 16, 5, edge, 6, 1.6f );
            } else {
                rod( 0, top - 3, 12, top + 24, r, r, paint, 8 );
                rod( 10, top + 22, 39, top + 30, r, r, paint, 8 );
                rod( 36, top + 30, 62, top + 10, r, r, steel, 8 );
                for( int s : { -1, 1 } ) {
                    rod( 59, top + 12, 72, top - 20, 8, 3, bright, 6, .9f, 5 * s );
                }
            }
            return family::bar;
        }
        return family::none;
    }
};

} // namespace fp3d_held_tools
#endif // CATA_SRC_FP3D_HELD_TOOLS_H
