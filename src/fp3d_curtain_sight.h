#pragma once

#include <optional>
#include "coordinates.h"

class Creature;

namespace fp3d_curtain
{
// Scope the displaced eye to one viewer during a redraw or a server snapshot.
// Simulation, collision and interactions keep the actual body position.
struct sight {
    const Creature *viewer;
    tripoint_abs_ms window;
    inline static thread_local const sight *current = nullptr;
    const sight *previous = current;

    sight( const Creature &who, const tripoint_abs_ms &where ) : viewer( &who ), window( where ) {
        current = this;
    }
    sight( const sight & ) = delete;
    sight &operator=( const sight & ) = delete;
    ~sight() {
        current = previous;
    }
};

inline bool observing( const Creature &who )
{
    return sight::current && sight::current->viewer == &who;
}

inline tripoint_abs_ms eye( const Creature &who, const tripoint_abs_ms &body )
{
    return observing( who ) ? sight::current->window : body;
}
} // namespace fp3d_curtain
