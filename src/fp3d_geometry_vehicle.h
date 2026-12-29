#pragma once
#ifndef CATA_SRC_FP3D_GEOMETRY_VEHICLE_H
#define CATA_SRC_FP3D_GEOMETRY_VEHICLE_H

#include "fp3d_geometry_curved.h"

namespace fp3d_geometry
{
template<typename Sink, typename UV>
void vehicle_cuboid( Sink &sink, float x, float z, float w, float d, float bottom, float top,
                     const std::array<float, 3> &color, const std::optional<UV> &decal )
{
    const float l = x - w * .5f, r = x + w * .5f;
    const float n = z - d * .5f, s = z + d * .5f;
    sink.textured( false );
    sink.color( color[0], color[1], color[2] );
    sink.begin( primitive::quads );
    sink.normal( 0, 1, 0 );
    sink.point( l, top, n ); sink.point( l, top, s );
    sink.point( r, top, s ); sink.point( r, top, n );
    sink.normal( 0, 0, -1 );
    sink.point( r, bottom, n ); sink.point( l, bottom, n );
    sink.point( l, top, n ); sink.point( r, top, n );
    sink.normal( 0, 0, 1 );
    sink.point( l, bottom, s ); sink.point( r, bottom, s );
    sink.point( r, top, s ); sink.point( l, top, s );
    sink.normal( -1, 0, 0 );
    sink.point( l, bottom, n ); sink.point( l, bottom, s );
    sink.point( l, top, s ); sink.point( l, top, n );
    sink.normal( 1, 0, 0 );
    sink.point( r, bottom, s ); sink.point( r, bottom, n );
    sink.point( r, top, n ); sink.point( r, top, s );
    sink.normal( 0, -1, 0 );
    sink.point( l, bottom, n ); sink.point( r, bottom, n );
    sink.point( r, bottom, s ); sink.point( l, bottom, s );
    sink.end();

    // A top-down sprite belongs on the part's upper face, in its own
    // mount space. Its UVs never slide when the entire vehicle turns.
    if( decal ) {
        sink.textured( true );
        sink.alpha_cutoff( .25f );
        sink.color( 1, 1, 1 );
        sink.begin( primitive::quads );
        sink.normal( 0, 1, 0 );
        sink.texcoord( decal->left, decal->top );
        sink.point( l + .004f, top + .003f, n + .004f );
        sink.texcoord( decal->left, decal->bottom );
        sink.point( l + .004f, top + .003f, s - .004f );
        sink.texcoord( decal->right, decal->bottom );
        sink.point( r - .004f, top + .003f, s - .004f );
        sink.texcoord( decal->right, decal->top );
        sink.point( r - .004f, top + .003f, n + .004f );
        sink.end();
        sink.alpha_cutoff( std::nullopt );
    }
}

template<typename Sink, typename UV>
void vehicle_wheel( Sink &sink, float x, float z, bool damaged, bool narrow,
                    const std::optional<UV> &decal, float scale = 1.f, bool detailed = false )
{
    const float radius = ( damaged ? .28f : narrow ? .34f : .45f ) * scale;
    const float y = radius + .012f * scale;
    const float half_thickness = ( narrow ? .105f : .20f ) * scale;
    constexpr float pi = 3.14159265358979323846f;
    constexpr int sides = 20;
    sink.textured( false );
    // Round the shoulders into the sidewalls, keeping the center tread
    // exactly on the rolling radius. Reuse the two existing shoulder strips.
    const float shoulder = damaged ? radius : radius * .94f;
    const auto rubber_strip = [&]( float lo, float hi, bool patterned ) {
        sink.begin( primitive::quad_strip );
        for( int i = 0; i <= sides; ++i ) {
            const float a = 2 * pi * i / sides;
            const float rubber = patterned ? ( i % 2 == 0 ? .093f : .080f ) : .086f;
            sink.color( damaged ? .23f : rubber, damaged ? .19f : rubber + .003f,
                        damaged ? .09f : rubber + .004f );
            for( const float u : { lo, hi } ) {
                const bool edge = std::abs( u ) == 1.f;
                const float r = edge ? shoulder : radius;
                const float radial = edge && !damaged ? .60f : 1.f;
                sink.normal( radial * std::cos( a ), radial * std::sin( a ),
                             edge && !damaged ? .80f * u : 0.f );
                sink.point( x + r * std::cos( a ), y + r * std::sin( a ), z + u * half_thickness );
            }
        }
        sink.end();
    };
    if( !damaged ) {
        rubber_strip( -1.f, -.69f, false );
        rubber_strip( -.69f, .69f, detailed );
        rubber_strip( .69f, 1.f, false );
    } else {
        rubber_strip( -1.f, 1.f, false );
    }
    for( float side : { z - half_thickness, z + half_thickness } ) {
        sink.textured( false );
        if( detailed && !damaged ) {
            sink.color( .100f, .103f, .105f );
        } else {
            sink.color( .14f, .15f, .15f );
        }
        sink.begin( primitive::triangle_fan );
        sink.normal( 0, 0, side < z ? -1 : 1 );
        sink.point( x, y, side );
        for( int i = 0; i <= sides; ++i ) {
            const float a = 2 * pi * i / sides;
            sink.point( x + shoulder * std::cos( a ), y + shoulder * std::sin( a ), side );
        }
        sink.end();
        if( decal ) {
            sink.textured( true );
            sink.alpha_cutoff( .22f );
            sink.color( 1, 1, 1 );
            sink.begin( primitive::triangle_fan );
            sink.texcoord( ( decal->left + decal->right ) * .5f,
                          ( decal->top + decal->bottom ) * .5f );
            sink.point( x, y, side + ( side < z ? -.002f : .002f ) );
            for( int i = 0; i <= sides; ++i ) {
                const float a = 2 * pi * i / sides;
                sink.texcoord( ( decal->left + decal->right ) * .5f +
                              ( decal->right - decal->left ) * .5f * std::cos( a ),
                              ( decal->top + decal->bottom ) * .5f +
                              ( decal->bottom - decal->top ) * .5f * std::sin( a ) );
                sink.point( x + radius * .88f * std::cos( a ),
                            y + radius * .88f * std::sin( a ),
                            side + ( side < z ? -.002f : .002f ) );
            }
            sink.end();
            sink.alpha_cutoff( std::nullopt );
        }
        sink.textured( false );
        sink.color( damaged ? .30f : .62f, damaged ? .29f : .63f, .65f );
        sink.begin( primitive::triangle_fan );
        sink.point( x, y, side + ( side < z ? -.004f : .004f ) );
        for( int i = 0; i <= sides; ++i ) {
            const float a = 2 * pi * i / sides;
            sink.point( x + radius * .29f * std::cos( a ),
                        y + radius * .29f * std::sin( a ), side );
        }
        sink.end();
        if( !detailed && !damaged ) {
            // Small cart and motorcycle rims get a dark center cap.
            const float sign = side < z ? -1.f : 1.f;
            sink.color( .20f, .225f, .245f );
            sink.begin( primitive::triangle_fan );
            sink.normal( 0, 0, sign );
            sink.point( x, y, side + sign * .012f );
            for( int i = 0; i <= 8; ++i ) {
                const float a = sign * 2.f * pi * i / 8;
                sink.point( x + radius * .16f * std::cos( a ), y + radius * .16f * std::sin( a ),
                            side + sign * .005f );
            }
            sink.end();
        }
        if( detailed ) {
            // Keep atlas sidewall artwork; the hub details occupy only
            // its central metal region and remain inside the tire radius.
            const float sign = side < z ? -1.f : 1.f;
            const auto ring = [&]( float inner, float outer, float offset,
                                  float red, float green, float blue ) {
                sink.color( red, green, blue );
                sink.begin( primitive::quads );
                sink.normal( 0, 0, sign );
                const auto point = [&]( float angle, float rad ) {
                    sink.point( x + radius * rad * std::cos( angle ),
                                y + radius * rad * std::sin( angle ),
                                side + sign * ( offset + ( rad == outer ? .007f : 0.f ) ) * scale );
                };
                for( int i = 0; i < sides; ++i ) {
                    const float a = sign * 2.f * pi * i / sides;
                    const float b = sign * 2.f * pi * ( i + 1 ) / sides;
                    point( a, inner ); point( a, outer );
                    point( b, outer ); point( b, inner );
                }
                sink.end();
            };
            if( !damaged ) {
                ring( .48f, .60f, .008f, .45f, .47f, .49f );
                ring( .31f, .47f, .007f, .25f, .27f, .28f );
                sink.color( .58f, .60f, .62f );
                sink.begin( primitive::quads );
                sink.normal( 0, 0, sign );
                for( int i = 0; i < 5; ++i ) {
                    const float a = sign * 2.f * pi * i / 5.f;
                    const float b = a + sign * .20f;
                    const auto spoke = [&]( float angle, float rad ) {
                        sink.point( x + radius * rad * std::cos( angle ),
                                    y + radius * rad * std::sin( angle ),
                                    side + sign * .011f * scale );
                    };
                    spoke( a, .22f ); spoke( a, .54f );
                    spoke( b, .54f ); spoke( b, .22f );
                }
                sink.end();
            } else {
                ring( .26f, .45f, .008f, .32f, .30f, .27f );
            }
            // Five small lug heads; no lug geometry on broken hubs.
            if( !damaged ) {
                sink.color( .71f, .72f, .73f );
                sink.begin( primitive::quads );
                sink.normal( 0, 0, sign );
                for( int i = 0; i < 5; ++i ) {
                    const float a = 2.f * pi * i / 5.f;
                    const float cx = x + radius * .16f * std::cos( a );
                    const float cy = y + radius * .16f * std::sin( a );
                    const float r = .018f * scale;
                    const float sz = side + sign * .014f * scale;
                    sink.point( cx - r, cy - sign * r, sz );
                    sink.point( cx + r, cy - sign * r, sz );
                    sink.point( cx + r, cy + sign * r, sz );
                    sink.point( cx - r, cy + sign * r, sz );
                }
                sink.end();
            }
        }
    }
}
} // namespace fp3d_geometry
#endif // CATA_SRC_FP3D_GEOMETRY_VEHICLE_H
