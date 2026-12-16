#pragma once
#ifndef CATA_SRC_NPC_CUSTOMER_H
#define CATA_SRC_NPC_CUSTOMER_H

#include "avatar.h"

// Native shop groups, price rules and blacklists evaluate dialogue conditions
// several calls below the trade window. Bind only this synchronous transaction.
class scoped_npc_customer
{
    public:
        explicit scoped_npc_customer( const avatar &customer ) : previous( current ) {
            current = &customer;
        }
        ~scoped_npc_customer() {
            current = previous;
        }
        scoped_npc_customer( const scoped_npc_customer & ) = delete;
        scoped_npc_customer &operator=( const scoped_npc_customer & ) = delete;

        static const avatar &get() {
            return current ? *current : get_avatar();
        }
    private:
        const avatar *previous;
        static inline thread_local const avatar *current = nullptr;
};

#endif
