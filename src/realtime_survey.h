#pragma once
#ifndef CATA_SRC_REALTIME_SURVEY_H
#define CATA_SRC_REALTIME_SURVEY_H

#include <set>
#include "coordinates.h"

class Character;

namespace realtime
{
// The peer owns this memory for the entire lifetime of its attached body.
struct guest_survey {
    std::set<tripoint_abs_omt> *known = nullptr;
    bool *dirty = nullptr;
    bool shared = false;
    bool knows( const tripoint_abs_omt &p ) const;
};

// Native activity callbacks receive a character but no exploration context.
class scoped_survey
{
    public:
        scoped_survey( const Character &who, guest_survey map ) :
            actor( &who ), survey( map ), previous( current ) {
            current = this;
        }
        ~scoped_survey() {
            current = previous;
        }
        scoped_survey( const scoped_survey & ) = delete;
        scoped_survey &operator=( const scoped_survey & ) = delete;

        static guest_survey for_actor( const Character &who ) {
            return current && current->actor == &who ? current->survey : guest_survey{};
        }
    private:
        const Character *actor;
        guest_survey survey;
        const scoped_survey *previous;
        static inline thread_local const scoped_survey *current = nullptr;
};
}
#endif
