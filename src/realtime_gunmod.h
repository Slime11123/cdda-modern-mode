#pragma once
#ifndef CATA_SRC_REALTIME_GUNMOD_H
#define CATA_SRC_REALTIME_GUNMOD_H

#include <array>
#include <optional>

class Character;
class item_location;
class player_activity;

namespace realtime
{
// Garment/weapon parts here are in-game inventory locations. Installing a
// modification always uses the original timed activity and game rules.
struct gunmod_offer {
    static constexpr int methods = 3;
    std::array<int, methods> chance{ -1, -1, -1 };
    std::array<int, methods> risk{ -1, -1, -1 };
    bool permanent = false;
    bool operator==( const gunmod_offer &rhs ) const {
        return chance == rhs.chance && risk == rhs.risk && permanent == rhs.permanent;
    }
};

std::optional<gunmod_offer> offer_gunmod( const Character &who, const item_location &gun,
                                       const item_location &mod );
bool start_gunmod( Character &who, const item_location &gun, const item_location &mod,
                   int method, const gunmod_offer &shown );
bool valid_gunmod_installation( const Character &who, const player_activity &job );
} // namespace realtime

#endif // CATA_SRC_REALTIME_GUNMOD_H
