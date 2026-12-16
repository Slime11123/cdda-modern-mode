#include "realtime_atm.h"

#include <algorithm>
#include <climits>
#include <cstdint>
#include <set>
#include <utility>
#include <vector>

#include "activity_actor_definitions.h"
#include "calendar.h"
#include "character.h"
#include "coordinates.h"
#include "flag.h"
#include "fp3d_ui_language.h"
#include "iexamine.h"
#include "item.h"
#include "item_location.h"
#include "itype.h"
#include "line.h"
#include "map.h"
#include "mapdata.h"
#include "messages.h"
#include "output.h"
#include "player_activity.h"
#include "realtime_item_work.h"
#include "translations.h"
#include "type_id.h"
#include "units.h"
#include "visitable.h"

namespace realtime
{
namespace
{
const activity_id atm_id( "ACT_ATM" );
const itype_id card_id( "cash_card" );
const ammotype money( "money" );
constexpr int purchase_price = 1000;
constexpr int purchase_moves = to_moves<int>( 10_seconds );
constexpr int banking_moves = to_moves<int>( 15_seconds );
constexpr int bill_moves = to_moves<int>( 1_seconds );
constexpr int transfer_moves = bill_moves / 10;

bool currency( const item &it )
{
    return it.type->has_flag( flag_OLD_CURRENCY ) && it.is_container_empty();
}

int room( const item &card )
{
    return card.ammo_capacity( money ) - card.ammo_remaining();
}

void balance( const Character &who )
{
    add_msg( m_info, who.cash < 0 ? _( "Your debt is now %s." ) :
             _( "Your account now holds %s." ), format_money( who.cash ) );
}

bool card_matches( const Character &who, const item_location &loc, int expected )
{
    return loc && loc.held_by( who ) && loc->is_cash_card() && !loc->is_broken() &&
           realtime_transfer_reachable( loc, who ) &&
           expected >= 0 && loc->ammo_remaining() == expected && room( *loc ) >= 0;
}

// Check all affected cards before changing either side of a deposit or withdrawal.
bool bank( Character &who, player_activity &job, bool deposit )
{
    const int cents = job.position;
    if( cents <= 0 || who.cash != job.values.front() ||
        ( deposit ? who.cash > INT_MAX - cents : who.cash < cents ) ) {
        return false;
    }
    int remaining = cents;
    std::set<const item *> distinct;
    std::vector<int> balances;
    for( size_t i = 0; i < job.targets.size(); ++i ) {
        const item_location &loc = job.targets[i];
        const int current = job.values[i + 1];
        if( !card_matches( who, loc, current ) || !distinct.insert( loc.get_item() ).second ) {
            return false;
        }
        const int change = std::min( remaining, deposit ? current : room( *loc ) );
        balances.push_back( deposit ? current - change : current + change );
        remaining -= change;
    }
    if( remaining != 0 ) {
        return false;
    }
    if( job.moves_left > 0 ) {
        return true;
    }
    for( size_t i = 0; i < balances.size(); ++i ) {
        item &card = *job.targets[i].get_item();
        card.ammo_set( card.ammo_default(), balances[i] );
    }
    who.cash += deposit ? cents : -cents;
    balance( who );
    return true;
}

// Keep the destination first, then consume the reversed source list from
// the back. Already settled currency never appears in a saved continuation.
bool transfer_one( Character &who, player_activity &job, bool exchange )
{
    if( job.targets.size() < 2 || !card_matches( who, job.targets.front(), job.values[1] ) ) {
        return false;
    }
    item &dst = *job.targets.front();
    item_location &source = job.targets.back();
    if( !source || !source.held_by( who ) || !realtime_transfer_reachable( source, who ) ||
        source.get_item() == &dst ) {
        return false;
    }
    int value = job.values.back();
    if( exchange ) {
        if( !currency( *source ) || std::max( 1, source->charges ) != value ) {
            return false;
        }
        const std::int64_t price = units::to_cent( source->type->price );
        if( price < 0 || price > INT_MAX ) {
            return false;
        }
        value = static_cast<int>( price * 99 / 100 );
    } else if( value <= 0 || !card_matches( who, source, value ) ) {
        return false;
    }
    if( value > room( dst ) ) {
        add_msg( m_info, _( "Destination card is full." ) );
        return false;
    }
    if( exchange ) {
        if( source->charges > 1 ) {
            --source->charges;
            --job.values.back();
        } else {
            source.remove_item();
            job.targets.pop_back();
            job.values.pop_back();
        }
    } else {
        source->ammo_set( source->ammo_default(), 0 );
        job.targets.pop_back();
        job.values.pop_back();
    }
    job.values[1] += value;
    dst.ammo_set( dst.ammo_default(), job.values[1] );
    return true;
}

bool settle( Character &who, player_activity &job, int moves )
{
    const auto action = static_cast<atm_action>( job.index );
    const int before = job.moves_left;
    job.moves_left -= std::min( moves, before );
    switch( action ) {
        case atm_action::purchase: {
            if( who.cash != job.values.front() || who.cash < purchase_price ||
                !job.targets.empty() || job.moves_total != purchase_moves ) {
                return false;
            }
            if( job.moves_left > 0 ) {
                return true;
            }
            item card( card_id, calendar::turn );
            card.ammo_set( card.ammo_default(), 0 );
            const int before_add = who.get_moves();
            const auto added = who.try_add( std::move( card ) );
            who.set_moves( before_add );
            if( !added ) {
                add_msg( m_info, fp3d_ui::text( "No room for the cash card.", "没有空间存放现金卡。" ) );
                return false;
            }
            who.cash -= purchase_price;
            balance( who );
            return true;
        }
        case atm_action::withdraw:
        case atm_action::deposit:
            return job.moves_total == banking_moves && bank( who, job, action == atm_action::deposit );
        case atm_action::exchange:
        case atm_action::consolidate: {
            const bool exchange = action == atm_action::exchange;
            const int cost = exchange ? bill_moves : transfer_moves;
            if( job.targets.size() < 2 || !card_matches( who, job.targets.front(), job.values[1] ) ||
                !job.targets.back() || !job.targets.back().held_by( who ) ) {
                return false;
            }
            const int count = ( job.moves_total - job.moves_left ) / cost -
                              ( job.moves_total - before ) / cost;
            for( int i = 0; i < count; ++i ) {
                if( !transfer_one( who, job, exchange ) ) {
                    return false;
                }
            }
            return true;
        }
    }
    return false;
}
} // namespace

atm_funds atm_inventory( const Character &who )
{
    atm_funds result;
    result.balance = who.cash;
    who.visit_items( [&]( const item *it, const item * ) {
        if( ( ( it->is_cash_card() && !it->is_broken() ) || currency( *it ) ) &&
            it->is_owned_by( who, true ) ) {
            if( it->is_cash_card() ) {
                ++result.cards;
                result.available += std::min( INT_MAX - result.available, it->ammo_remaining() );
            } else {
                result.currency = true;
            }
        }
        return VisitResponse::NEXT;
    } );
    return result;
}

bool atm_in_reach( const Character &who, const map &here, const tripoint_abs_ms &site )
{
    if( who.is_dead_state() || who.in_sleep_state() || who.is_mounted() ||
        site.z() != who.posz() || square_dist( who.pos_abs(), site ) > 1 || !here.inbounds( site ) ) {
        return false;
    }
    const auto p = here.get_bub( site );
    return here.has_furn( p ) ? here.furn( p )->has_examine( iexamine::atm ) :
           here.ter( p )->has_examine( iexamine::atm );
}

bool start_atm( Character &who, const map &here, const tripoint_abs_ms &site,
                atm_action action, int cents )
{
    if( who.activity || !atm_in_reach( who, here, site ) ) {
        return false;
    }
    const auto p = here.get_bub( site );
    player_activity job( atm_id, 0, static_cast<int>( action ), cents );
    job.str_values = { "realtime_atm", here.ter( p ).id().str(), storage_fixture_key( here, p ) };
    job.placement = site;
    job.coords.push_back( who.pos_abs() );
    // values[0] is the bank balance at authorization. Remaining entries
    // parallel targets and hold card balances or remaining currency counts.
    job.values.push_back( who.cash );
    const auto bind = [&]( item *it, int expected ) {
        job.targets.emplace_back( who, it );
        job.values.push_back( expected );
    };
    auto cards = who.items_with( [&]( const item &it ) {
        return it.is_cash_card() && !it.is_broken() && it.is_owned_by( who, true );
    } );
    const auto unavailable = [&]( item *it ) {
        return !realtime_transfer_reachable( item_location( who, it ), who );
    };
    cards.erase( std::remove_if( cards.begin(), cards.end(), unavailable ), cards.end() );
    if( cards.empty() && action != atm_action::purchase ) {
        return false;
    }
    const auto richer = []( const item *a, const item *b ) {
        return a->ammo_remaining() > b->ammo_remaining();
    };
    std::int64_t cost = 0;
    switch( action ) {
        case atm_action::purchase:
            if( who.cash < purchase_price ) {
                return false;
            }
            cost = purchase_moves;
            break;
        case atm_action::withdraw:
        case atm_action::deposit: {
            const bool deposit = action == atm_action::deposit;
            if( cents <= 0 || ( deposit ? who.cash > INT_MAX - cents : who.cash < cents ) ) {
                return false;
            }
            if( !deposit ) {
                std::stable_sort( cards.begin(), cards.end(), richer );
            }
            int left = cents;
            for( item *card : cards ) {
                const int available = deposit ? card->ammo_remaining() : room( *card );
                if( available > 0 ) {
                    bind( card, card->ammo_remaining() );
                    left -= std::min( left, available );
                    if( left == 0 ) {
                        break;
                    }
                }
            }
            if( !deposit && left ) {
                add_msg( m_info, _( "All cash cards at maximum capacity." ) );
                job.position -= left;
            }
            if( job.position == 0 || ( deposit && left ) ) {
                return false;
            }
            cost = banking_moves;
            break;
        }
        case atm_action::exchange: {
            item *dst = *std::min_element( cards.begin(), cards.end(), richer );
            bind( dst, dst->ammo_remaining() );
            const auto bills = who.items_with( [&]( const item &it ) {
                return currency( it ) && it.is_owned_by( who, true );
            } );
            for( auto it = bills.rbegin(); it != bills.rend(); ++it ) {
                if( unavailable( *it ) ) {
                    continue;
                }
                const int count = std::max( 1, ( *it )->charges );
                bind( *it, count );
                cost += static_cast<std::int64_t>( count ) * bill_moves;
            }
            break;
        }
        case atm_action::consolidate:
            bind( cards.front(), cards.front()->ammo_remaining() );
            for( auto it = cards.rbegin(); it != cards.rend() - 1; ++it ) {
                if( ( *it )->ammo_remaining() > 0 ) {
                    bind( *it, ( *it )->ammo_remaining() );
                    cost += transfer_moves;
                }
            }
            break;
    }
    if( cost <= 0 || cost > INT_MAX ) {
        return false;
    }
    job.moves_total = job.moves_left = static_cast<int>( cost );
    who.assign_activity( job );
    return true;
}

bool is_atm_job( const player_activity &job )
{
    return job.id() == atm_id && !job.str_values.empty() && job.str_values.front() == "realtime_atm";
}

void advance_atm( Character &who, const map &here, int moves )
{
    player_activity &job = who.activity;
    if( job.id() != atm_id ) {
        return;
    }
    const auto p = here.get_bub( job.placement );
    if( !is_atm_job( job ) || job.str_values.size() != 3 || job.coords.size() != 1 ||
        job.coords.front() != who.pos_abs() || !atm_in_reach( who, here, job.placement ) ||
        job.str_values[1] != here.ter( p ).id().str() || job.str_values[2] != storage_fixture_key( here, p ) ||
        job.moves_left <= 0 || job.moves_left > job.moves_total ||
        job.values.size() != job.targets.size() + 1 || !settle( who, job, std::max( 0, moves ) ) ) {
        add_msg( m_info, fp3d_ui::text( "ATM transaction interrupted.", "自动取款机操作已中断。" ) );
        who.cancel_activity();
    } else if( job.moves_left == 0 ) {
        who.activity = player_activity();
    }
}
} // namespace realtime
