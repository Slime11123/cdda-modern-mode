#pragma once
#ifndef CATA_SRC_TILE_VARIATION_H
#define CATA_SRC_TILE_VARIATION_H

#include <cstdint>

#include "monster.h"

// A shared weighted sprite roll for the native and 3D renderers.
namespace tile_variation
{
inline unsigned mix_seed( unsigned seed )
{
    static const auto rot32 = []( const unsigned int x, const int k ) {
        return ( x << k ) | ( x >> ( 32 - k ) );
    };
    // taken from public domain code at http://burtleburtle.net/bob/c/lookup3.c 2015/12/11
    unsigned int a = seed;
    unsigned int b = -seed;
    unsigned int c = seed * seed;
    c ^= b;
    c -= rot32( b, 14 );
    a ^= c;
    a -= rot32( c, 11 );
    b ^= a;
    b -= rot32( a, 25 );
    c ^= b;
    c -= rot32( b, 16 );
    a ^= c;
    a -= rot32( c, 4 );
    b ^= a;
    b -= rot32( a, 14 );
    c ^= b;
    c -= rot32( b, 24 );
    return c;
}

// Realtime IDs survive save/load and are shared with peers. Only actors
// without an ID (e.g. turn-based monsters) still use their local address.
inline unsigned entity_seed( std::uint64_t id )
{
    return static_cast<unsigned>( id ^ ( id >> 32 ) );
}

inline unsigned monster_seed( const monster &mon )
{
    const auto id = mon.realtime_entity_id();
    return id ? entity_seed( id ) : static_cast<unsigned>( reinterpret_cast<std::uintptr_t>( &mon ) );
}

inline unsigned monster_roll( const monster *mon )
{
    return mix_seed( monster_seed( *mon ) );
}
} // namespace tile_variation

#endif // CATA_SRC_TILE_VARIATION_H
