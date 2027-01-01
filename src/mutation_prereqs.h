#pragma once
#ifndef CATA_SRC_MUTATION_PREREQS_H
#define CATA_SRC_MUTATION_PREREQS_H

#include <set>
#include <vector>

#include "type_id.h"

class Character;

// Replaying a character build can disambiguate the native random choice of
// a prerequisite. Only the character being reconstructed sees this preference.
class scoped_mutation_prereqs
{
    public:
        scoped_mutation_prereqs( const Character &who, const std::set<trait_id> &traits ) :
            actor( who ), retained( traits ), previous( current ) {
            current = this;
        }
        ~scoped_mutation_prereqs() {
            current = previous;
        }
        scoped_mutation_prereqs( const scoped_mutation_prereqs & ) = delete;
        scoped_mutation_prereqs &operator=( const scoped_mutation_prereqs & ) = delete;

        static void narrow( const Character &who, const trait_id &target,
                            std::vector<trait_id> &candidates );

    private:
        const Character &actor;
        const std::set<trait_id> &retained;
        const scoped_mutation_prereqs *previous;
        static inline thread_local const scoped_mutation_prereqs *current = nullptr;
};
#endif
