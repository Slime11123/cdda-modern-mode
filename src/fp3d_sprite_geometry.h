#pragma once

#include "creature.h"
#include "fp3d_snapshot.h"

namespace fp3d_snapshot
{
inline float body_height( creature_size size )
{
    switch( size ) {
        case creature_size::tiny: return .35f;
        case creature_size::small: return .8f;
        case creature_size::large: return 2.4f;
        case creature_size::huge: return 3.2f;
        default: return 1.8f;
    }
}

inline void place_on_furniture( sprite &image, fp3d_furniture::kind shape )
{
    image.elevation += fp3d_furniture::item_surface( shape );
    // Keep the cutout inside the upper glass compartment at every camera pitch.
    if( shape == fp3d_furniture::kind::udp_glass_cabinet ) {
        image.height = .48f;
    }
}
} // namespace fp3d_snapshot
