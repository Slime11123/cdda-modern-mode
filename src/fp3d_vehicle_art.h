#pragma once

#include <optional>
#include <string>

#include "cata_tiles.h"

namespace fp3d_vehicle
{
// A state belongs to the resolved style, which may be inherited or seasonal.
// Keep direct suffix tiles usable in packs without multitile metadata.
template<typename Lookup>
std::optional<tile_lookup_res> state_tile( std::optional<tile_lookup_res> base,
        bool open, bool broken, const Lookup &lookup )
{
    if( !base || !( open || broken ) ) {
        return base;
    }
    const char *suffix = open ? "_open" : "_broken";
    const std::string &resolved = base->id();
    if( auto tile = lookup( resolved + suffix ) ) {
        return tile;
    }
    const auto pos = resolved.find( "_season_" );
    if( pos != std::string::npos ) {
        if( auto tile = lookup( resolved.substr( 0, pos ) + suffix ) ) {
            return tile;
        }
    }
    return base;
}
} // namespace fp3d_vehicle
