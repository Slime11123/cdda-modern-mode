#pragma once
#ifndef CATA_SRC_FP3D_STONE_H
#define CATA_SRC_FP3D_STONE_H

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string_view>
#include "fp3d_geometry.h"

// Local meshes are reusable across the whole map. The atlas rectangle is
// supplied by the instance, so the same vertices survive a tileset reload.
namespace fp3d_stone
{
using point = std::array<float, 3>;
using fp3d_geometry::mesh;

struct stone_art {
    const char *source;
    int left, top, right, bottom;
};

// Opaque interior patches in the 32px UDP foregrounds, excluding outlines,
// background dirt, the drawn top/side boundary and projected shadows.
inline stone_art furniture_art( std::string_view id )
{
    if( id == "f_boulder_small" ) { return { "f_boulder_small", 6, 20, 14, 26 }; }
    if( id == "f_boulder_medium" ) { return { "f_boulder_medium", 6, 10, 20, 20 }; }
    if( id == "f_boulder_large" ) { return { "f_boulder_medium", 9, 8, 23, 21 }; }
    if( id == "f_slab" ) { return { "f_slab", 6, 5, 25, 17 }; }
    if( id == "f_rubble_rock" ) { return { "t_rock_floor", 2, 2, 16, 17 }; }
    if( id == "f_firering" ) { return { "rock", 11, 10, 17, 15 }; }
    if( id == "f_vitrified_firering" ) { return { "t_rock_smooth", 2, 4, 29, 28 }; }
    if( id == "t_drystone_wall_half" ) { return { "t_drystone_wall_half", 2, 2, 29, 29 }; }
    if( id.find( "_mound_" ) != std::string_view::npos ) {
        if( id.substr( 0, 8 ) == "f_gravel" ) { return { "t_railroad_rubble", 1, 1, 30, 30 }; }
        if( id.substr( 0, 8 ) == "f_pebble" ) { return { "rock_flaking", 10, 9, 19, 13 }; }
        if( id.substr( 0, 6 ) == "f_rock" ) { return { "f_rock_mound_mid", 9, 7, 22, 20 }; }
    }
    return {};
}

struct loose_stone {
    stone_art art;
    float width, depth, height;
};
inline loose_stone item( std::string_view id )
{
    if( id == "rock" || id == "feral_human_thrown_rock" ) {
        return { { "rock", 11, 10, 17, 15 }, .19f, .145f, .125f };
    }
    if( id == "rock_large" || id == "boulder_anvil" ) {
        return { { "rock_large", 8, 10, 21, 15 }, .43f, .34f, .29f };
    }
    if( id == "field_stone" ) { return { { "rock_large", 8, 10, 21, 15 }, .29f, .23f, .19f }; }
    if( id == "sharp_rock" ) { return { { "sharp_rock", 14, 11, 18, 13 }, .24f, .115f, .084f }; }
    if( id == "rock_flaking" || id == "flint" ) {
        return { { "rock_flaking", 10, 9, 19, 13 }, .175f, .14f, .095f };
    }
    if( id == "pebble" ) { return { { "pebble", 18, 18, 20, 20 }, .105f, .076f, .053f }; }
    if( id == "material_limestone" ) {
        return { { "material_limestone", 10, 15, 21, 24 }, .16f, .13f, .095f };
    }
    if( id == "material_shrd_limestone" ) {
        return { { "material_shrd_limestone", 10, 15, 21, 24 }, .12f, .07f, .06f };
    }
    if( id == "material_rocksalt" ) {
        return { { "material_rocksalt", 17, 14, 20, 21 }, .145f, .11f, .12f };
    }
    if( id == "spiral_stone" ) { return { { "spiral_stone", 10, 15, 20, 23 }, .19f, .17f, .11f }; }
    if( id == "vortex_stone" ) { return { { "vortex_stone", 10, 15, 20, 23 }, .24f, .20f, .13f }; }
    if( id == "material_gravel" ) {
        return { { "t_railroad_rubble", 3, 4, 19, 21 }, .083f, .062f, .049f };
    }
    return {};
}

// A deterministic integer mixer. Never consume gameplay RNG while drawing.
inline float noise( unsigned n )
{
    n = ( n ^ ( n >> 16 ) ) * 0x7feb352du;
    n = ( n ^ ( n >> 15 ) ) * 0x846ca68bu;
    return ( ( n ^ ( n >> 16 ) ) & 65535u ) / 65535.f;
}

inline void facet( mesh &out, point a, point b, point c, point origin, point size,
                   float shade, bool dark_glass = false, int wall_axis = -1 )
{
    const point u{ b[0] - a[0], b[1] - a[1], b[2] - a[2] };
    const point v{ c[0] - a[0], c[1] - a[1], c[2] - a[2] };
    point normal{ u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2],
                  u[0] * v[1] - u[1] * v[0] };
    const float len = std::hypot( normal[0], normal[1], normal[2] );
    if( len < .0000001f ) { return; }
    for( float &axis : normal ) { axis /= len; }
    // Box projection keeps steep strata readable even on near-vertical faces.
    const bool cap = wall_axis < 0 && std::abs( normal[1] ) >=
                     std::max( std::abs( normal[0] ), std::abs( normal[2] ) );
    const int s = wall_axis >= 0 ? wall_axis : cap || std::abs( normal[2] ) >= std::abs( normal[0] ) ? 0 : 2;
    const int t = cap ? 2 : 1;
    for( const point &p : { a, b, c } ) {
        const float x = .5f + ( p[s] - origin[s] ) / size[s];
        const float y = .5f - ( p[t] - origin[t] ) / size[t];
        out.indices.push_back( static_cast<std::uint32_t>( out.vertices.size() ) );
        out.vertices.push_back( { p, normal, { std::clamp( x, 0.f, 1.f ), std::clamp( y, 0.f, 1.f ) },
            { shade * ( dark_glass ? .26f : 1.f ), shade * ( dark_glass ? .32f : 1.f ),
              shade * ( dark_glass ? .45f : 1.f ), 1.f } } );
    }
}

enum class cut { fractured, rounded, slab, shard };

// A broad embedded foot, asymmetric shoulder and off-centre crown. Each
// perimeter is shared by adjacent facets, including the closing wedge.
inline void stone( mesh &out, unsigned seed, float x, float z, float w, float d,
                   float lo, float hi, cut profile = cut::fractured, float tint = 1.f,
                   bool glass = false )
{
    constexpr float tau = 6.283185307f;
    const bool flat = profile == cut::slab;
    const bool round = profile == cut::rounded;
    const bool sharp = profile == cut::shard;
    const int sides = flat ? 8 : w > .46f ? 10 : round ? 8 : 6;
    const float h = hi - lo;
    const point center{ x, lo + .5f * h, z };
    const point size{ w, h, d };
    const float lean = sharp ? .30f : flat ? 0 : ( noise( seed ) - .5f ) * .25f;
    const point crown{ x + lean * w, hi, z + ( noise( seed + 2 ) - .5f ) * .16f * d };
    const auto triangle = [&]( const point &a, const point &b, const point &c ) {
        facet( out, a, b, c, center, size, tint, glass );
    };
    std::array<point, 10> prev{}, next{};
    for( int level = 0; level < 3; ++level ) {
        for( int i = 0; i < sides; ++i ) {
            const unsigned key = seed * 197u + i * 37u;
            const float angle = tau * ( i + ( flat ? .5f : noise( key ) * .32f ) ) / sides;
            const float radius = ( level == 0 ? .86f : level == 1 ? 1.f : sharp ? .32f :
                                   round ? .65f : .73f ) * ( .79f + .21f * noise( key + level + 1 ) );
            const float y = level == 0 ? 0.f :
                            level == 1 ? ( flat ? .79f : .23f + .28f * noise( key + 8 ) ) :
                            flat ? 1.f : .71f + .23f * noise( key + 9 );
            const float r = flat ? ( level == 2 ? .92f : 1.f ) : radius;
            const auto axis = [&]( float value ) {
                return .5f * r * ( flat ? std::clamp( value * 1.68f, -1.f, 1.f ) : value );
            };
            next[i] = { x + w * ( axis( std::cos( angle ) ) + ( level == 2 ? lean : 0.f ) ),
                        lo + h * y, z + d * axis( std::sin( angle ) ) };
        }
        for( int i = 0; i < sides; ++i ) {
            const int j = ( i + 1 ) % sides;
            if( level == 0 ) {
                triangle( { x, lo, z }, next[i], next[j] );
            } else {
                triangle( prev[i], next[i], prev[j] );
                triangle( next[i], next[j], prev[j] );
            }
            if( level == 2 ) { triangle( crown, next[j], next[i] ); }
        }
        prev = next;
    }
}

inline void loose_mesh( mesh &out, std::string_view id, const loose_stone &piece )
{
    const bool sharp = id == "sharp_rock" || id == "material_shrd_limestone";
    const bool round = id == "pebble" || id == "spiral_stone" || id == "vortex_stone";
    const unsigned seed = static_cast<unsigned>( piece.width * 1000 );
    stone( out, seed, 0, 0, piece.width, piece.depth, 0, piece.height,
           sharp ? cut::shard : round ? cut::rounded : cut::fractured );
    if( id == "material_limestone" || id == "material_rocksalt" || id == "material_gravel" ) {
        stone( out, seed + 11, -.060f, .037f, .085f, .07f, 0, .044f, cut::fractured, .86f );
        stone( out, seed + 22, .056f, .048f, .072f, .09f, 0, .051f );
    }
}

inline bool ground( std::string_view id )
{
    return id == "t_coast_rock_surf" || id == "t_railroad_rubble";
}

// Keep gravel shallow and inexpensive even across large railway yards.
inline void scatter( mesh &out, std::string_view id )
{
    if( id == "t_coast_rock_surf" ) {
        stone( out, 52, -.17f, -.08f, .64f, .53f, 0, .16f, cut::rounded );
        stone( out, 67, .21f, .17f, .47f, .36f, 0, .12f );
        stone( out, 73, .27f, -.21f, .23f, .19f, 0, .08f );
        return;
    }
    for( unsigned i = 0; i < 6; ++i ) {
        const float x = ( noise( 62 + i ) - .5f ) * .82f;
        const float z = ( noise( 18 + i ) - .5f ) * .82f;
        const float w = .042f + .03f * noise( i + 8 );
        const point a{ x - w, 0, z }, b{ x, 0, z + w }, c{ x + w, 0, z }, d{ x, 0, z - w };
        const point top{ x + .01f, w * .47f, z };
        const point size{ .16f, .1f, .16f };
        facet( out, a, b, top, top, size, .92f );
        facet( out, b, c, top, top, size, .92f );
        facet( out, c, d, top, top, size, .92f );
        facet( out, d, a, top, top, size, .92f );
    }
}

inline void pile( mesh &out, std::string_view id, float height )
{
    const bool coarse = id.substr( 0, 12 ) == "f_rock_large";
    const bool pebbles = id.substr( 0, 8 ) == "f_pebble";
    const bool gravel = id.substr( 0, 8 ) == "f_gravel";
    const int count = coarse ? 7 : pebbles || gravel ? 15 : 10;
    const int rows = height > .9f ? 4 : height > .5f ? 3 : 2;
    const float layer = height / ( rows + .45f );
    const unsigned seed = count * 373 + rows * 47;
    // A central mass fills gaps between interlocking courses. Smaller stones
    // use grain from the atlas instead of emitting thousands of tiny meshes.
    stone( out, seed, 0, 0, .73f, .72f, 0, height * .9f, cut::rounded, .77f );
    for( int row = 0; row < rows; ++row ) {
        const float fraction = static_cast<float>( row ) / rows;
        const int n = count - ( count - 4 ) * row / rows;
        const float radius = ( coarse ? .31f : .37f ) * ( 1.f - fraction * .68f );
        for( int i = 0; i < n; ++i ) {
            const unsigned key = seed + row * 103 + i;
            const float angle = 6.2831853f * ( i + row * .47f ) / n;
            const float width = std::min( 1.f - 2 * radius, radius * 7.8f / n );
            const float y = row * layer;
            stone( out, key, radius * std::cos( angle ), radius * std::sin( angle ),
                   width, width * ( .83f + .17f * noise( key ) ), std::max( 0.f, y - layer * .32f ),
                   y + layer * ( .98f + .39f * noise( key + 7 ) ),
                   pebbles ? cut::rounded : cut::fractured, .81f + .28f * noise( key + 9 ) );
        }
    }
    stone( out, seed + 90, 0, 0, .37f, .33f, height * .66f, height,
           pebbles ? cut::rounded : cut::fractured );
}

// Each wall edge remains flush with the neighbouring cell. Recess only
// interior points so connected caves keep their existing cap and cutaway.
inline bool wall( std::string_view id )
{
    return id == "t_rock" || id == "t_rock_red" || id == "t_rock_blue" ||
           id == "t_rock_green" || id == "t_rock_smooth" || id == "t_rock_wall" ||
           id == "t_drystone_wall" || id == "t_nether_basalt";
}

inline void cliff( mesh &out, std::string_view id, float h, unsigned hidden,
                   bool cap, float depth = 1.f )
{
    const bool basalt = id == "t_nether_basalt";
    const bool polished = id == "t_rock_smooth";
    const bool dressed = id == "t_rock_wall";
    const bool fitted = id == "t_drystone_wall" || id == "t_drystone_wall_half";
    const int bands = std::max( 1, static_cast<int>( std::ceil( h ) ) );
    const int rows = 2 * bands;
    const int cols = basalt ? 9 : polished ? 2 : 3;
    const point size{ 1, h, depth };
    const point origin{ 0, h / 2, 0 };
    const float brightness = basalt ? .52f : 1.f;
    if( cap ) {
        const point a{ -.5f, h, -.5f * depth }, b{ .5f, h, -.5f * depth };
        const point c{ .5f, h, .5f * depth }, d{ -.5f, h, .5f * depth };
        facet( out, a, d, b, origin, size, brightness );
        facet( out, b, d, c, origin, size, brightness );
    }
    for( int side = 0; side < 4; ++side ) {
        if( hidden & ( 1u << side ) ) { continue; }
        const auto sample = [&]( int i, int j ) -> point {
            const unsigned key = side * 113 + i * 17 + j * 31 + 5;
            const bool boundary = i == 0 || i == cols || j == 0 || j == rows;
            const bool natural = !boundary && !basalt && !polished && !dressed;
            const float du = natural ? .42f * ( noise( key ) - .5f ) :
                             dressed && !boundary && j % 2 ? .32f : 0.f;
            const float dv = natural && j % 2 ? .41f * ( noise( key + 1 ) - .5f ) : 0.f;
            const float u = ( i + du ) / cols - .5f;
            const float y = j == rows ? h : ( j + dv ) * h / rows;
            // The perfect basalt has repeated column flutes, the dressed
            // stone has shallower staggered courses than the natural rock.
            const float relief = boundary ? 0.f : basalt ? ( i % 3 == 0 ? .069f : .008f ) :
                                 ( fitted ? .065f : dressed ? .032f : polished ? .012f : .13f ) *
                                 noise( key + 2 );
            const float z = .5f * depth - relief;
            if( side == 0 ) { return { -u, y, -z }; }
            if( side == 1 ) { return { .5f - relief, y, -u * depth }; }
            if( side == 2 ) { return { u, y, z }; }
            return { -.5f + relief, y, u * depth };
        };
        const float band_height = h / bands;
        const point scale{ 1, band_height, 1 };
        for( int i = 0; i < cols; ++i ) {
            for( int j = 0; j < rows; ++j ) {
                const auto a = sample( i, j ), b = sample( i + 1, j );
                const auto c = sample( i + 1, j + 1 ), d = sample( i, j + 1 );
                const float tint = brightness * ( .88f + .12f * noise( 57 + i * 31 + j ) );
                const point center{ 0, ( j / 2 + .5f ) * band_height, 0 };
                const int axis = side % 2 ? 2 : 0;
                facet( out, a, b, c, center, scale, tint, false, axis );
                facet( out, c, d, a, center, scale, tint, false, axis );
            }
        }
    }
}

inline void cluster( mesh &out, std::string_view id, float height )
{
    if( id == "f_slab" ) {
        stone( out, 4, 0, 0, .92f, .81f, 0, .31f, cut::slab );
    } else if( id == "f_firering" || id == "f_vitrified_firering" ) {
        for( int i = 0; i < 12; ++i ) {
            const float a = i * .52359878f;
            stone( out, i * 41 + 7, .38f * std::cos( a ), .38f * std::sin( a ),
                   .23f, .225f, 0, .15f + .06f * noise( i + 8 ), cut::rounded,
                   .77f + .25f * noise( i + 1 ), id == "f_vitrified_firering" );
        }
    } else if( id == "f_boulder_large" ) {
        stone( out, 51, -.055f, -.026f, .865f, .86f, 0, 1.65f );
        stone( out, 92, .24f, .23f, .49f, .47f, 0, .59f, cut::fractured, .82f );
        stone( out, 17, -.30f, .29f, .32f, .36f, 0, .27f, cut::fractured, .91f );
    } else if( id == "f_boulder_medium" ) {
        stone( out, 123, -.04f, -.037f, .91f, .85f, 0, .83f, cut::rounded );
        stone( out, 85, .30f, .22f, .36f, .42f, 0, .32f, cut::fractured, .91f );
    } else if( id == "f_boulder_small" ) {
        stone( out, 441, -.167f, .10f, .59f, .52f, 0, .34f, cut::rounded );
        stone( out, 623, .18f, -.10f, .50f, .45f, 0, .45f );
    } else if( id == "f_rubble_rock" ) {
        for( int i = 0; i < 13; ++i ) {
            const float a = i * 2.399963f;
            const float r = .36f * std::sqrt( i / 12.f );
            const float w = .25f + .16f * noise( 77 + i ) - r * .32f;
            stone( out, 53 + i, r * std::cos( a ), r * std::sin( a ), w, .81f * w,
                   0, ( .40f - .77f * r ) * ( .8f + .2f * noise( 123 + i ) ),
                   cut::fractured, .75f + .33f * noise( 460 + i ) );
        }
    } else if( id == "t_drystone_wall_half" ) {
        cliff( out, id, .77f, 0, true, .43f );
    } else {
        pile( out, id, height );
    }
}
} // namespace fp3d_stone
#endif
