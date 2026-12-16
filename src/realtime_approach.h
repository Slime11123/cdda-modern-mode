#pragma once
#ifndef CATA_SRC_REALTIME_APPROACH_H
#define CATA_SRC_REALTIME_APPROACH_H

#include "activity_actor.h"

class avatar;
class game;
class map;

namespace realtime
{
// A destination activity runs alongside continuous walking. It can only
// request an interaction, never invoke a menu or mutate the target itself.
enum class approach_state { invalid, walking, arrived };

class approach_actor : public activity_actor
{
    public:
        virtual approach_state check( game &owner, const avatar &actor, const map &here ) const = 0;
};
} // namespace realtime

#endif // CATA_SRC_REALTIME_APPROACH_H
