#pragma once
#include "monster.h"
#include "mtype.h"

namespace fp3d_creature_walk
{
inline float playback_rate( const monster &actor )
{
    static const mtype_id ordinary( "mon_zombie" );
    const int base = ordinary.is_valid() ? ordinary->speed : 0;
    return base > 0 ? static_cast<float>( actor.get_speed() ) / base : 1.f;
}
}
