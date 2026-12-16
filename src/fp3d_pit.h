#pragma once
#ifndef CATA_SRC_FP3D_PIT_H
#define CATA_SRC_FP3D_PIT_H

#include <array>
#include <cmath>
#include <string_view>

#include "coordinates.h"

namespace fp3d_pit
{
inline bool open( std::string_view id )
{
    return id == "t_pit" || id == "t_pit_glass";
}

inline bool connects_art( std::string_view id )
{
    return open( id ) || id == "t_pit_covered" || id == "t_pit_glass_covered" ||
           id == "t_pit_spiked" || id == "t_pit_spiked_covered";
}

inline constexpr float bottom = -.88f;

// Other pits have an independent bowl under a cover, fill or surface detail.
// They must not merge with the full-depth connected pit mesh.
inline float bowl_bottom( std::string_view id )
{
    if( id.substr( 0, 6 ) != "t_pit_" ) {
        return 0.f;
    }
    if( id == "t_pit_shallow" || id == "t_pit_straw" || id == "t_pit_BEM_human_sample" ||
        id == "t_pit_corpsed" ) {
        return -.28f;
    }
    return id == "t_pit_covered" || id == "t_pit_glass_covered" ||
           id == "t_pit_spiked_covered" || id == "t_pit_spiked" ? bottom : 0.f;
}

inline float surface_height( std::string_view id )
{
    if( open( id ) ) {
        return bottom;
    }
    if( id.substr( 0, 6 ) != "t_pit_" ) {
        return 0.f;
    }
    if( id == "t_pit_spiked" ) { return -.39f; }
    if( id == "t_pit_corpsed" ) { return -.12f; }
    if( bowl_bottom( id ) == -.28f ) { return -.237f; }
    return 0.f;
}

template<typename Cell>
bool has_model( const Cell *cell )
{
    return cell && !cell->exterior_only && cell->floor_present && open( cell->terrain );
}

// The first four bits use the same south/east/west/north order as the 2D tileset.
enum edge : unsigned { south = 1, east = 2, west = 4, north = 8 };
enum corner : unsigned { northwest = 16, northeast = 32, southwest = 64, southeast = 128 };

template<typename Lookup>
unsigned mesh_links( const tripoint_abs_ms &position, const Lookup &cell_at )
{
    const auto joins = [&]( const tripoint_rel_ms &delta ) {
        return has_model( cell_at( position + delta ) );
    };
    const bool s = joins( tripoint_rel_ms::south );
    const bool e = joins( tripoint_rel_ms::east );
    const bool w = joins( tripoint_rel_ms::west );
    const bool n = joins( tripoint_rel_ms::north );
    unsigned links = s * south | e * east | w * west | n * north;
    // A corner reaches the bottom when all four tiles meeting there are open pits.
    links |= ( n && w && joins( tripoint_rel_ms( -1, -1, 0 ) ) ) * northwest;
    links |= ( n && e && joins( tripoint_rel_ms( 1, -1, 0 ) ) ) * northeast;
    links |= ( s && w && joins( tripoint_rel_ms( -1, 1, 0 ) ) ) * southwest;
    links |= ( s && e && joins( tripoint_rel_ms( 1, 1, 0 ) ) ) * southeast;
    return links;
}

using point = std::array<float, 3>;

template<typename Emit>
void triangles( unsigned links, const Emit &emit, float bed = bottom )
{
    constexpr std::array<float, 4> axis{ -.5f, -.29f, .29f, .5f };
    constexpr unsigned interior = 0;
    constexpr std::array<std::array<unsigned, 4>, 4> edges{{
            {{ northwest, north, north, northeast }},
            {{ west, interior, interior, east }},
            {{ west, interior, interior, east }},
            {{ southwest, south, south, southeast }}
        }};
    const auto vertex = [&]( int x, int z ) -> point {
        const unsigned bit = edges[z][x];
        return { axis[x], bit == interior || ( links & bit ) ? bed : 0.f, axis[z] };
    };
    for( int z = 0; z < 3; ++z ) {
        for( int x = 0; x < 3; ++x ) {
            const auto a = vertex( x, z );
            const auto b = vertex( x + 1, z );
            const auto c = vertex( x + 1, z + 1 );
            const auto d = vertex( x, z + 1 );
            // The least steep diagonal bevels the corners consistently on all sides.
            if( std::abs( a[1] - c[1] ) <= std::abs( b[1] - d[1] ) ) {
                emit( a, b, c );
                emit( a, c, d );
            } else {
                emit( a, b, d );
                emit( b, c, d );
            }
        }
    }
}
} // namespace fp3d_pit

#endif // CATA_SRC_FP3D_PIT_H
