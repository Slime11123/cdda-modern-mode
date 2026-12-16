#pragma once
#ifndef CATA_SRC_REALTIME_INTERACTION_WATCH_H
#define CATA_SRC_REALTIME_INTERACTION_WATCH_H

#include "character_id.h"
#include "event_bus.h"
#include "event_subscriber.h"

namespace realtime
{

// A frame may advance several steps. Healing in the same frame must not
// erase an interruption. The base destructor detaches this scoped listener.
class interaction_watch final : public event_subscriber
{
    public:
        interaction_watch( event_bus &events, character_id actor, character_id partner ) :
            actor( actor ), partner( partner ) {
            events.subscribe( this );
        }

        bool interrupted() const {
            return hurt;
        }

        void notify( const cata::event &event ) override {
            if( !hurt && event.type() == event_type::character_takes_damage &&
                event.get<int>( "damage" ) > 0 ) {
                const auto id = event.get<character_id>( "character" );
                hurt = id == actor || id == partner;
            }
        }

    private:
        character_id actor;
        character_id partner;
        bool hurt = false;
};

} // namespace realtime

#endif // CATA_SRC_REALTIME_INTERACTION_WATCH_H
