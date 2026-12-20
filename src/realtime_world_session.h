#pragma once
#ifndef CATA_SRC_REALTIME_WORLD_SESSION_H
#define CATA_SRC_REALTIME_WORLD_SESSION_H

#include "cata_scope_helpers.h"
#include "game.h"
#include "realtime_player_simulation.h"

// Give native save/load and headless sessions exactly the same simulation
// lifetime. Detach the save hook before destroying the authority it points to.
class game::realtime_world_session
{
    public:
        realtime_world_session( game &owner, realtime::player_id player, int day_minutes,
                                bool resume_checkpoint = true ) :
            authority( owner, owner.m, owner.u, *owner.critter_tracker, owner.weather,
                       owner.timed_events, owner.scent, player, day_minutes,
                       resume_checkpoint && owner.realtime_checkpoint ? &*owner.realtime_checkpoint : nullptr ),
            restore_authority( owner.realtime_authority ) {
            authority.set_room_work_clock( true );
            owner.realtime_authority = &authority;
        }

        realtime::native_player_simulation authority;
    private:
        restore_on_out_of_scope<realtime::native_player_simulation *> restore_authority;
};

#endif // CATA_SRC_REALTIME_WORLD_SESSION_H
