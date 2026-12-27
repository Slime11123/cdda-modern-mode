#pragma once
#ifndef CATA_SRC_MAGIC_MANA_H
#define CATA_SRC_MAGIC_MANA_H

class Character;

// One native recovery tick, before clamping the pool to its maximum.
int mana_recovery( const Character &guy, int maximum, float turns );
namespace realtime
{
// Eight game hours at the default 50 real minutes per game day.
inline constexpr int mana_full_seconds = 1000;
double mana_per_second( const Character &who );
void recover_mana( Character &who, int seconds );
}

#endif
