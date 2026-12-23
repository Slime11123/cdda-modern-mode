#pragma once
#ifndef CATA_SRC_FP3D_CREATURE_ICONS_H
#define CATA_SRC_FP3D_CREATURE_ICONS_H

#include <algorithm>
#include <iterator>
#include <string>

namespace fp3d_creature_icons
{
// Map every remaining UndeadPeople effect marker to its exact active
// effect ID. The pack-only temp/morale_wet art stays dormant unless an
// optional mod actually registers that effect. Urgent effects come first;
// the renderer limits the column to four icons that have tileset art.
// Keep lookup keys owned once, instead of constructing a temporary string
// for every effect probe on every creature in every snapshot.
inline const std::string priority[] = {
    "onfire",
    "attention",
    "stunned",
    "downed",
    "grabbed",
    "webbed",
    "poison",
    "badpoison",
    "paralyzepoison",
    "zapped",
    "shattered",
    "winded",
    "hypovolemia",
    "asthma",
    "dazed",
    "fetid_goop",
    "teargas",
    "boomered",
    "spores",
    "nausea",
    "flu",
    "common_cold",
    "foodpoison",
    "frostbite",
    "blisters",
    "cold",
    "hot",
    "glowing",
    "slimed",
    "laserlocked",
    "glare",
    "snow_glare",
    "deaf",
    "visuals",
    "drunk",
    "high",
    "sleep",
    "shrieking",
    "pacified",
    "docile",
    "pet",
    "evil",
    "happy",
    "sad",
    "earphones",
    "playing_instrument",
    "milked",
    "bouldering",
    "teleglow",
    "morale_wet",
    "temp"
};

inline bool known( const std::string &id )
{
    return id == "bleed" || std::find( std::begin( priority ), std::end( priority ), id ) != std::end( priority );
}
} // namespace fp3d_creature_icons

#endif // CATA_SRC_FP3D_CREATURE_ICONS_H
