#pragma once
#ifndef CATA_SRC_WEAPON_GUARD_H
#define CATA_SRC_WEAPON_GUARD_H

#include <string>

class Character;

namespace weapon_mode
{
inline bool defensive( const std::string &id )
{
    return id == "WBLOCK_1" || id == "WBLOCK_2" || id == "WBLOCK_3";
}
bool defense_selected( const Character &who );
bool guarding( const Character &who );
void hold( Character &who, bool down );
void clear_guards();
}
#endif
