#pragma once
#ifndef CATA_SRC_REALTIME_SPELL_MOVES_H
#define CATA_SRC_REALTIME_SPELL_MOVES_H

#include <algorithm>
#include <chrono>
#include <cmath>
#include <string>

#include "creature.h"

namespace realtime::spell_moves
{
// Signed thousandths of a move, stored on the actual recipient so the
// balance survives map unloads and never transfers to the next occupant.
inline const std::string key = "modern_spell_move_credit";

inline double balance( const Creature &who )
{
    const auto *saved = who.maybe_get_value( key );
    return saved && saved->is_dbl() && std::isfinite( saved->dbl() ) ? saved->dbl() : 0.;
}

inline bool grant( Creature &who, int moves )
{
    if( ( who.is_avatar() && moves > 0 ) ||
        ( ( who.is_monster() || who.is_npc() ) && moves < 0 ) ) {
        who.set_value( key, balance( who ) + moves * 1000. );
        return true;
    }
    return false;
}

// Spend at most one extra personal step per real step. At speed 100,
// +2400 moves buys 24 seconds at double speed. Negative balances hold AI
// actions for the corresponding time. The world and status clocks stay live.
inline std::chrono::milliseconds advance( Creature &who, std::chrono::milliseconds elapsed )
{
    using ms = std::chrono::milliseconds;
    const double credit = std::abs( balance( who ) );
    if( credit == 0. || elapsed <= ms::zero() ) {
        return ms::zero();
    }
    const int speed = std::max( 1, who.get_speed() );
    if( credit <= speed * static_cast<double>( elapsed.count() ) ) {
        who.remove_value( key );
        return ms( static_cast<ms::rep>( std::ceil( credit / speed ) ) );
    }
    const double left = credit - speed * static_cast<double>( elapsed.count() );
    who.set_value( key, who.is_avatar() ? left : -left );
    return elapsed;
}
} // namespace realtime::spell_moves

#endif // CATA_SRC_REALTIME_SPELL_MOVES_H
