#pragma once

#include <string>

#include "output.h"

// Let each tileset resolve the same candidate, even with different host and guest packs.
inline std::string graffiti_tile_id( const std::string &text )
{
    std::string key = to_upper_case( string_replace( remove_punctuations( text ), " ", "_" ) );
    if( key.size() > 32 ) {
        // A byte limit must never split a UTF-8 code point in a snapshot.
        size_t end = 32;
        while( end && ( static_cast<unsigned char>( key[end] ) & 0xc0 ) == 0x80 ) {
            --end;
        }
        key.resize( end );
    }
    return "graffiti_" + key;
}
