#pragma once
#ifndef CATA_SRC_SCOPED_CRAFTER_H
#define CATA_SRC_SCOPED_CRAFTER_H

#include "character.h"

// Native requirement callbacks receive an inventory, but no owner. Keep the
// debug exemption local to the character whose supplies are being checked.
class scoped_crafter
{
    public:
        explicit scoped_crafter( const Character &who ) : previous( current ) {
            current = &who;
        }
        ~scoped_crafter() {
            current = previous;
        }
        scoped_crafter( const scoped_crafter & ) = delete;
        scoped_crafter &operator=( const scoped_crafter & ) = delete;

        static const Character &get() {
            return current ? *current : get_player_character();
        }
    private:
        const Character *previous;
        static inline thread_local const Character *current = nullptr;
};

#endif
