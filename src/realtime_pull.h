#pragma once
#ifndef CATA_SRC_REALTIME_PULL_H
#define CATA_SRC_REALTIME_PULL_H

#include <functional>
#include <string>

#include "type_id.h"

class Creature;

// Classic and continuous movement share the same contest and effects.
void resolve_creature_pull( Creature &source, Creature &target, const std::string &name,
                            const std::function<void()> &move );

namespace realtime
{
inline bool pull_mutation( const trait_id &id )
{
    return id.str() == "LONG_TONGUE2" || id.str() == "GASTROPOD_EXTREMITY2" ||
           id.str() == "GASTROPOD_EXTREMITY3";
}
} // namespace realtime

#endif // CATA_SRC_REALTIME_PULL_H
