#pragma once
#ifndef CATA_SRC_FP3D_UDP_GEOMETRY_H
#define CATA_SRC_FP3D_UDP_GEOMETRY_H

#include <algorithm>
#include <array>
#include <cmath>

#include "fp3d_geometry_curved.h"
#include "fp3d_materials.h"
#include "fp3d_furniture.h"

namespace fp3d_geometry
{
// Sweep a section inside the same physical bounds used by furniture picking.
// Four long edges have independent projections. The narrow cut edges use
// stock, so labels, drawers and handles stop exactly at the front bevel.
inline void udp_solid( primitive_mesh_sink &sink, const fp3d_furniture::part &p,
                       const fp3d_materials::furniture_uv &faces, float radius = 1.f,
                       bool padded = false )
{
    using fp3d_materials::uv_rect;
    const uv_rect stock = faces.side.value_or( uv_rect{ 0, 0, 1, 1 } );
    const auto top = faces.top.value_or( stock );
    const auto front = faces.front.value_or( stock );
    const auto rear = faces.back.value_or( stock );
    const float w = p.width * .5f, d = p.depth * .5f, h = p.top - p.bottom;
    // Narrow rails and handles need a cut corner but no extra tiers of
    // sub-pixel bevels. Keep the panel at full height on those pieces.
    const bool trim = std::min( { 2 * w, 2 * d, h } ) < .059f && !padded;
    const float edge = trim ? 0.f : std::min( { padded ? .044f : .014f, w * .24f, d * .24f, h * .21f } );
    const float cut = std::min( { padded ? .064f : .019f, w * .38f, d * .38f } );
    const int count = p.round ? ( w < .08f ? 8 : 16 ) : 8;
    struct point { float x, z; };
    const auto section = [&]( float size, float inset ) {
        std::array<point, 16> loop{};
        const float a = ( w - inset ) * size, b = ( d - inset ) * size;
        if( p.round ) {
            for( int i = 0; i < count; ++i ) {
                const float angle = 6.283185307f * i / count;
                loop[i] = { -a * std::sin( angle ), -b * std::cos( angle ) };
            }
        } else {
            const float c = cut - .5f * inset;
            loop = { { { -a + c, b }, { a - c, b }, { a, b - c }, { a, c - b },
                       { a - c, -b }, { c - a, -b }, { -a, c - b }, { -a, b - c } } };
        }
        return loop;
    };
    const auto put = [&]( point q, float y, const uv_rect &uv, float u, float v ) {
        sink.texcoord( uv.left + ( uv.right - uv.left ) * u, uv.top + ( uv.bottom - uv.top ) * v );
        sink.point( p.x + q.x, y, p.z + q.z );
    };
    const auto cap = [&]( const auto &loop, bool upper ) {
        sink.normal( 0, upper ? 1.f : -1.f, 0 );
        sink.begin( primitive::triangle_fan );
        const float scale = upper ? radius : 1.f;
        for( int i = 0; i < count; ++i ) {
            const auto q = loop[upper ? i : count - 1 - i];
            put( q, upper ? p.top : p.bottom, upper ? top : stock,
                 .5f + .5f * q.x / ( scale * ( w - edge ) ),
                 .5f + .5f * q.z / ( scale * ( d - edge ) ) );
        }
        sink.end();
    };
    const auto band = [&]( const auto &a, float y0, const auto &b, float y1, bool panel ) {
        sink.begin( primitive::quads );
        for( int i = 0; i < count; ++i ) {
            const int j = ( i + 1 ) % count;
            const float dx = a[j].x - a[i].x, dz = a[j].z - a[i].z;
            const float nx = -dz * ( y1 - y0 ), nz = dx * ( y1 - y0 );
            const float ny = dz * ( b[i].x - a[i].x ) - dx * ( b[i].z - a[i].z );
            const float inv = 1.f / std::sqrt( std::max( 1e-20f, nx * nx + ny * ny + nz * nz ) );
            sink.normal( nx * inv, ny * inv, nz * inv );
            const bool label = panel && p.round && i >= count / 4 && i < 3 * count / 4 &&
                               ( front.left != stock.left || front.top != stock.top ||
                                 front.right != stock.right || front.bottom != stock.bottom );
            const auto &uv = label || ( panel && !p.round && i == 0 ) ? front :
                             panel && !p.round && i == 4 ? rear : stock;
            const float u = label ? 2.f * i / count - .5f : p.round ? float( i ) / count : 0.f;
            const float du = label ? 2.f / count : p.round ? 1.f / count : 1.f;
            const float v0 = panel ? 1.f : 1.f - ( y0 - p.bottom ) / h;
            const float v1 = panel ? 0.f : 1.f - ( y1 - p.bottom ) / h;
            put( a[i], y0, uv, u, v0 );
            put( a[j], y0, uv, u + du, v0 );
            put( b[j], y1, uv, u + du, v1 );
            put( b[i], y1, uv, u, v1 );
        }
        sink.end();
    };
    sink.textured( faces.side.has_value() );
    const auto base = section( 1, 0 );
    const auto shoulder = radius == 1.f ? base : section( radius, 0 );
    if( trim ) {
        cap( base, false );
        band( base, p.bottom, shoulder, p.top, true );
        cap( shoulder, true );
        return;
    }
    const auto sole = section( 1, edge ), lid = section( radius, edge );
    cap( sole, false );
    band( sole, p.bottom, base, p.bottom + edge, false );
    band( base, p.bottom + edge, shoulder, p.top - edge, true );
    band( shoulder, p.top - edge, lid, p.top, false );
    cap( lid, true );
}

// Revolve a rolled lip around a real opening. Positive local Z is the
// visible face. A planter collar is rotated onto the soil plane by the caller.
inline void udp_ring( primitive_mesh_sink &sink, const fp3d_furniture::part &p,
                      const fp3d_materials::furniture_uv &faces )
{
    const float rx = p.width * .5f, ry = ( p.top - p.bottom ) * .5f;
    const float half = p.depth * .5f;
    const float hole = std::clamp( p.inner, .1f, .92f );
    const float bevel = std::min( ( 1.f - hole ) * .25f, half / std::max( rx, ry ) );
    const float step = bevel * std::min( rx, ry );
    const auto side = faces.side.value_or( fp3d_materials::uv_rect{ 0, 0, 1, 1 } );
    const auto front = faces.front.value_or( side );
    const int sides = rx < .1f ? 8 : 16;
    struct slice { float radius, depth; };
    const slice path[] = { { 1, -half }, { 1, half - step }, { 1 - bevel, half },
        { hole + bevel, half }, { hole, half - step }, { hole, -half }, { 1, -half } };
    sink.textured( faces.side.has_value() );
    sink.begin( primitive::quads );
    for( int i = 0; i < sides; ++i ) {
        const float a = i * 6.283185307f / sides, b = ( i + 1 ) * 6.283185307f / sides;
        const float cx = std::cos( ( a + b ) * .5f ), sy = std::sin( ( a + b ) * .5f );
        for( int j = 0; j < 6; ++j ) {
            const auto u = path[j], v = path[j + 1];
            const float nx = cx * ( v.depth - u.depth ) / rx;
            const float ny = sy * ( v.depth - u.depth ) / ry;
            const float nz = u.radius - v.radius;
            const float length = std::sqrt( nx * nx + ny * ny + nz * nz );
            sink.normal( nx / length, ny / length, nz / length );
            const auto put = [&]( float angle, slice s, int k ) {
                const float x = s.radius * std::cos( angle ), y = s.radius * std::sin( angle );
                const auto &uv = j == 2 ? front : side;
                const bool wall = j == 0 || j == 4;
                const float tx = wall ? float( k ) / sides : .5f + .5f * x;
                const float ty = wall ? .5f - .5f * s.depth / half : .5f - .5f * y;
                sink.texcoord( uv.left + tx * ( uv.right - uv.left ), uv.top + ty * ( uv.bottom - uv.top ) );
                sink.point( p.x + x * rx, p.bottom + ry + y * ry, p.z + s.depth );
            };
            put( a, u, i );
            put( b, u, i + 1 );
            put( b, v, i + 1 );
            put( a, v, i );
        }
    }
    sink.end();
}

// Facets of slings, bellows, basins and other shaped parts share the
// direction of projection within each triangle. Never interpolate across
// atlas slots at the boundary between the lid and the front.
inline void udp_project_facets( mesh &out, size_t first, const fp3d_furniture::part &p,
                                const fp3d_materials::furniture_uv &faces )
{
    if( !faces.side ) { return; }
    for( size_t i = first; i < out.vertices.size(); ++i ) {
        auto &v = out.vertices[i];
        const auto [nx, ny, nz] = v.normal;
        const bool flat = std::abs( ny ) >= std::max( std::abs( nx ), std::abs( nz ) );
        const bool lateral = !flat && std::abs( nx ) > std::abs( nz );
        const auto &uv = flat && ny > 0 && faces.top ? *faces.top :
                         !flat && !lateral && nz > 0 && faces.front ? *faces.front : *faces.side;
        const float x = ( v.position[0] - p.x ) / p.width;
        const float z = ( v.position[2] - p.z ) / p.depth;
        const float u = std::clamp( .5f + ( lateral ? -z : x ), 0.f, 1.f );
        const float t = std::clamp( flat ? .5f + z : ( p.top - v.position[1] ) / ( p.top - p.bottom ), 0.f, 1.f );
        v.uv = { uv.left + u * ( uv.right - uv.left ), uv.top + t * ( uv.bottom - uv.top ) };
    }
}

// A closed low-poly shell for berries, globes and knobs. Use a fan of
// triangles at each pole instead of collapsing entire quads to a point.
inline void udp_globe( primitive_mesh_sink &sink, const fp3d_furniture::part &p,
                       const fp3d_materials::furniture_uv &faces )
{
    const int n = p.width < .2f ? 8 : 12;
    const int bands = n / 2;
    const float w = p.width * .5f, h = ( p.top - p.bottom ) * .5f, d = p.depth * .5f;
    const auto side = faces.side.value_or( fp3d_materials::uv_rect{ 0, 0, 1, 1 } );
    sink.textured( faces.side.has_value() );
    sink.begin( primitive::triangles );
    for( int j = 0; j < bands; ++j ) {
        for( int i = 0; i < n; ++i ) {
            const bool lid = j == bands - 1;
            const bool front = !lid && j > 0 && i >= n / 4 && i < 3 * n / 4;
            const auto &uv = lid && faces.top ? *faces.top : front && faces.front ? *faces.front : side;
            const auto put = [&]( int x, int y ) {
                const float angle = 6.283185307f * ( x % n ) / n;
                const float lat = 3.141592654f * ( float( y ) / bands - .5f );
                const float r = y == 0 || y == bands ? 0.f : std::cos( lat );
                const float a = -r * std::sin( angle ), b = std::sin( lat ), c = -r * std::cos( angle );
                const float nx = a / w, ny = b / h, nz = c / d;
                const float scale = 1.f / std::sqrt( nx * nx + ny * ny + nz * nz );
                sink.normal( nx * scale, ny * scale, nz * scale );
                const float u = lid || front ? .5f + .5f * a : float( x ) / n;
                const float v = lid ? .5f + .5f * c : .5f - .5f * b;
                sink.texcoord( uv.left + u * ( uv.right - uv.left ), uv.top + v * ( uv.bottom - uv.top ) );
                sink.point( p.x + a * w, p.bottom + h * ( 1 + b ), p.z + c * d );
            };
            if( j > 0 ) { put( i, j ); put( i + 1, j ); put( i + 1, j + 1 ); }
            if( !lid ) { put( i, j ); put( i + 1, j + 1 ); put( i, j + 1 ); }
        }
    }
    sink.end();
}
} // namespace fp3d_geometry
#endif
