#pragma once
#ifndef CATA_SRC_FP3D_WALK_REDRAW_H
#define CATA_SRC_FP3D_WALK_REDRAW_H

#include <utility>

#include "coordinates.h"

namespace fp3d
{
namespace walk_redraw
{
// Only ordinary pre-action UI redraws may defer the purely visual snapshot.
// Explicit UI draws and admitted presentation remain synchronous.
inline bool may_defer = false;
// Set before each native dispatch. An auto-route advances as fast as
// possible and retains the eager visual path to avoid frame starvation.
inline bool previous_action_followed_destination = false;

class scope
{
    public:
        explicit scope( bool enabled ) : previous( std::exchange( may_defer, enabled ) ) {}
        ~scope() {
            may_defer = previous;
        }
        scope( const scope & ) = delete;
        scope &operator=( const scope & ) = delete;
    private:
        bool previous;
};

} // namespace walk_redraw
} // namespace fp3d

namespace fp3d_compositor
{
bool queue_walk_snapshot( const tripoint_abs_ms &position );
bool holds_walk_texture( const tripoint_abs_ms &center );
} // namespace fp3d_compositor
#endif // CATA_SRC_FP3D_WALK_REDRAW_H
