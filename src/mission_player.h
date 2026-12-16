#pragma once
#ifndef CATA_SRC_MISSION_PLAYER_H
#define CATA_SRC_MISSION_PLAYER_H

#include "avatar.h"

// Some native mission callbacks have a fixed signature without an actor.
// Only mission code reads this binding. Never replace the local avatar.
class scoped_mission_player
{
    public:
        explicit scoped_mission_player( avatar &who ) : previous( current ) {
            current = &who;
        }
        ~scoped_mission_player() {
            current = previous;
        }
        scoped_mission_player( const scoped_mission_player & ) = delete;
        scoped_mission_player &operator=( const scoped_mission_player & ) = delete;

        static avatar &get() {
            return current ? *current : get_avatar();
        }
    private:
        avatar *previous;
        static inline thread_local avatar *current = nullptr;
};

#endif
