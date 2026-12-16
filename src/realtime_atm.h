#pragma once
#ifndef CATA_SRC_REALTIME_ATM_H
#define CATA_SRC_REALTIME_ATM_H

#include "coords_fwd.h"

class Character;
class map;
class player_activity;

namespace realtime
{
// Serialized in ACT_ATM.index. The classic menu has its own continuation codes.
enum class atm_action : int { purchase = 1, deposit, withdraw, exchange, consolidate };

struct atm_funds {
    int cards = 0;
    int available = 0;
    bool currency = false;
    int balance = 0;
    bool operator==( const atm_funds &other ) const {
        return cards == other.cards && available == other.available && currency == other.currency &&
               balance == other.balance;
    }
};

atm_funds atm_inventory( const Character &who );
bool atm_in_reach( const Character &who, const map &here, const tripoint_abs_ms &site );
bool start_atm( Character &who, const map &here, const tripoint_abs_ms &site,
                atm_action action, int cents = 0 );
void advance_atm( Character &who, const map &here, int moves );
bool is_atm_job( const player_activity &job );
} // namespace realtime

#endif // CATA_SRC_REALTIME_ATM_H
