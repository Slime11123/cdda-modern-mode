#include "fp3d_peer_trade.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>
#include "avatar.h"
#include "fp3d_ui_language.h"
#include "fp3d_admission.h"
#include "item.h"
#include "map.h"
#include "map_selector.h"
#include "vehicle_selector.h"
#include "vehicle.h"
#include "vpart_position.h"
#include "item_pocket.h"
#include "pocket_type.h"
#include "clzones.h"
#include "game_constants.h"
#include "fp3d_inventory.h"
#include <unordered_map>
#include <unordered_set>
#include "item_category.h"
#include "npc.h"
#include "npc_customer.h"
#include "npctrade.h"
#include "options.h"
#include "realtime_collision.h"
#include "scoped_rng.h"

namespace fp3d_multiplayer
{
namespace
{
constexpr size_t seller = 0;
constexpr size_t player = 1;

bool contains( const item_location &parent, item_location child )
{
    while( child.has_parent() ) {
        child = child.parent_item();
        if( child == parent ) {
            return true;
        }
    }
    return false;
}

// Enumerate containers from their live storage, including vehicle cargo. Never
// follow a saved vehicle cursor after the world has advanced.
std::vector<item_location> stock_locations( avatar &you, npc &trader, size_t side )
{
    Character &giver = side == seller ? static_cast<Character &>( trader ) : you;
    std::vector<item_location> result = giver.all_items_loc();
    if( side == seller && trader.is_player_ally() && !trader.is_shopkeeper() ) {
        return result;
    }
    map &here = get_map();
    const bool shop = side == seller && trader.is_shopkeeper();
    const auto add = [&]( auto &&self, item_location loc ) -> void {
        if( result.size() >= 8192 || ( !shop && !fp3d_inventory::accessible( loc, you, here ) ) ) {
            return;
        }
        result.push_back( loc );
        for( item *child : loc->all_items_top( pocket_type::CONTAINER ) ) {
            item_location nested( loc, child );
            if( const auto *pocket = nested.parent_pocket(); pocket && !pocket->sealed() ) {
                self( self, nested );
            }
        }
    };
    const auto tile = [&]( const tripoint_bub_ms &p ) {
        if( !here.inbounds( p ) || p.z() != giver.posz() || !here.accessible_items( p ) ) {
            return;
        }
        for( item &object : here.i_at( p ) ) {
            add( add, item_location( map_cursor( p ), &object ) );
        }
        if( const auto cargo = here.veh_at( p ).cargo(); cargo && !cargo->part().is_cleaner_on() ) {
            for( item &object : cargo->items() ) {
                add( add, item_location( vehicle_cursor( cargo->vehicle(), cargo->part_index() ), &object ) );
            }
        }
    };
    if( shop ) {
        auto &zones = zone_manager::get_manager();
        for( const auto &p : zones.get_point_set_loot( trader.pos_abs(), PICKUP_RANGE, trader.get_fac_id() ) ) {
            tile( p );
        }
    } else {
        const auto from = giver.pos_bub( here );
        for( const auto &p : here.points_in_radius( from, 1 ) ) {
            if( from == p || here.clear_path( from, p, rl_dist( from, p ), 1, 100 ) ) {
                tile( p );
            }
        }
    }
    return result;
}

bool money( int64_t amount )
{
    return amount >= -std::numeric_limits<int>::max() && amount <= std::numeric_limits<int>::max();
}
}

bool peer_trade::open( avatar &you, npc &trader )
{
    const scoped_npc_customer customer( you );
    scoped_rng_restore restore_rng;
    view = {};
    result = {};
    view.name = trader.get_name();
    view.free = trader.will_exchange_items_freely();
    view.banking = !view.free && get_option<bool>( "CAPITALISM" );
    initial_credit = view.free ? 0 : trader.op_of_u.owed;
    initial_bank = view.banking ? you.cash : 0;
    int token = 0;
    sources.clear();
    std::unordered_set<const item *> listed;
    for( size_t side : { seller, player } ) {
        Character &giver = side == seller ? static_cast<Character &>( trader ) : you;
        Character &buyer = side == seller ? static_cast<Character &>( you ) : trader;
        const trade_preset preset( giver, buyer );
        auto &rows = view.sides[side];
        for( item_location loc : stock_locations( you, trader, side ) ) {
            if( !loc || loc->is_null() || loc->count() <= 0 || !preset.is_shown( loc ) ||
                !listed.insert( loc.get_item() ).second ) {
                continue;
            }
            if( token >= 4096 || !admission_server::identify_item( *loc ) ) {
                return false;
            }
            const int price = npc_trading::trading_price( buyer, giver, { loc, 1 } );
            auto entry = fp3d_trade::row::capture( loc, loc->get_category_of_contents().name_header(),
                         preset.get_denial( loc ), loc->count(), 0, price );
            entry.token = ++token;
            sources.push_back( { loc->get_safe_reference(), loc.pos_abs(), loc.where_recursive(),
                                 loc->realtime_item_id } );
            if( loc.where_recursive() != item_location::type::character ) {
                entry.where = side == seller ? fp3d_ui::text( "Stock", "货物" ) :
                              loc.where_recursive() == item_location::type::vehicle ?
                              fp3d_ui::text( "Vehicle", "车辆" ) : fp3d_ui::text( "Nearby", "附近" );
            }
            rows.push_back( std::move( entry ) );
        }
        std::stable_sort( rows.begin(), rows.end(), []( const auto &a, const auto &b ) {
            return a.group != b.group ? a.group < b.group : a.name < b.name;
        } );
    }
    return recalculate( you, trader );
}

bool peer_trade::matches( avatar &you, npc &trader )
{
    if( !realtime::can_interact_with_npc( you, trader, get_map() ) ||
        view.free != trader.will_exchange_items_freely() ||
        ( !view.free && initial_credit != trader.op_of_u.owed ) ||
        view.banking != ( !view.free && get_option<bool>( "CAPITALISM" ) ) ||
        ( view.banking && initial_bank != you.cash ) ) {
        return false;
    }
    for( size_t side : { seller, player } ) {
        Character &giver = side == seller ? static_cast<Character &>( trader ) : you;
        Character &buyer = side == seller ? static_cast<Character &>( you ) : trader;
        const trade_preset preset( giver, buyer );
        std::unordered_map<const item *, item_location> current;
        for( const auto &loc : stock_locations( you, trader, side ) ) {
            if( loc ) {
                current.emplace( loc.get_item(), loc );
            }
        }
        for( auto &entry : view.sides[side] ) {
            const auto &saved = sources.at( entry.token - 1 );
            const auto found = current.find( saved.object.get() );
            if( found == current.end() || found->second.where_recursive() != saved.kind ||
                ( saved.kind != item_location::type::character && found->second.pos_abs() != saved.tile ) ) {
                return false;
            }
            entry.location = found->second;
            const auto &loc = entry.location;
            if( loc->is_null() || loc->realtime_item_id != saved.id ||
                loc->typeId().str() != entry.type ||
                loc->count() != entry.available || !preset.is_shown( loc ) ||
                preset.get_denial( loc ) != entry.denial ||
                npc_trading::trading_price( buyer, giver, { loc, 1 } ) != entry.price ) {
                return false;
            }
        }
    }
    return true;
}

bool peer_trade::recalculate( avatar &you, npc &trader )
{
    for( size_t side : { seller, player } ) {
        Character &giver = side == seller ? static_cast<Character &>( trader ) : you;
        Character &buyer = side == seller ? static_cast<Character &>( you ) : trader;
        auto &selected = side == seller ? result.items_trader : result.items_you;
        selected.clear();
        int64_t total = 0;
        for( const auto &entry : view.sides[side] ) {
            if( entry.chosen > 0 ) {
                selected.emplace_back( entry.location, entry.chosen );
                total += npc_trading::trading_price( buyer, giver, selected.back() );
            }
        }
        if( !money( total ) || !trade_preset( giver, buyer ).realtime_offer_matches(
                selected, static_cast<int>( total ) ) ) {
            return false;
        }
        view.values[side] = static_cast<int>( total );
    }
    result.value_you = view.values[player];
    result.value_trader = view.values[seller];
    const int64_t balance = view.free ? 0 : static_cast<int64_t>( initial_credit ) +
                            result.value_you - result.value_trader + result.delta_bank;
    const int64_t bank = static_cast<int64_t>( initial_bank ) - result.delta_bank;
    if( !money( bank ) || !money( balance ) || ( result.delta_bank > 0 && bank < 0 ) ) {
        return false;
    }
    view.balance = result.balance = static_cast<int>( balance );
    view.bank = static_cast<int>( bank );
    view.acceptable = npc_trading::npc_will_accept_trade( trader, result.balance );
    return true;
}

peer_trade::outcome peer_trade::handle( avatar &you, npc &trader,
                                        const fp3d_trade::choice &request )
{
    using fp3d_trade::action;
    const scoped_npc_customer customer( you );
    if( request.command == action::cancel || !realtime::can_interact_with_npc( you, trader, get_map() ) ) {
        return outcome::cancelled;
    }
    const auto changed = [&]() {
        if( !open( you, trader ) ) {
            return outcome::cancelled;
        }
        view.confirmation = fp3d_ui::text( "This offer has changed. Please review the trade.",
                                          "交易条件已变化，请重新核对交易。" );
        return outcome::editing;
    };
    {
        scoped_rng_restore restore_rng;
        if( !matches( you, trader ) ) {
            return changed();
        }
        const auto previous = view.values;
        const bool confirmed = std::exchange( view.valid, false );
        view.confirmation.clear();
        switch( request.command ) {
            case action::quantity:
            case action::balance: {
                for( size_t side : { seller, player } ) {
                    auto &rows = view.sides[side];
                    const auto found = std::find_if( rows.begin(), rows.end(), [&]( const auto &entry ) {
                        return entry.token == request.token;
                    } );
                    if( found == rows.end() || !found->denial.empty() ) {
                        continue;
                    }
                    int count = request.count;
                    if( request.command == action::balance ) {
                        const int need = side == seller ? view.balance : -view.balance;
                        if( need <= 0 || found->price <= 0 ) {
                            return outcome::editing;
                        }
                        const double amount = static_cast<double>( need ) / found->price;
                        const auto extra = side == seller ? std::floor( amount ) : std::ceil( amount );
                        count = found->chosen + std::min( found->available - found->chosen,
                                                          static_cast<int>( extra ) );
                    }
                    if( count < 0 || count > found->available ) {
                        return outcome::editing;
                    }
                    if( count > 0 ) {
                        for( auto &other : rows ) {
                            if( other.chosen && ( contains( found->location, other.location ) ||
                                                  contains( other.location, found->location ) ) ) {
                                other.chosen = 0;
                            }
                        }
                    }
                    found->chosen = count;
                    break;
                }
                break;
            }
            case action::clear:
                for( auto &rows : view.sides ) {
                    for( auto &entry : rows ) {
                        entry.chosen = 0;
                    }
                }
                result.delta_bank = 0;
                break;
            case action::bank:
                if( view.banking ) {
                    const int64_t payment = static_cast<int64_t>( result.delta_bank ) - view.balance;
                    if( money( payment ) ) {
                        result.delta_bank = std::min( static_cast<int>( payment ), std::max( 0, initial_bank ) );
                    }
                }
                break;
            case action::confirm:
            case action::accept:
                break;
            default:
                return outcome::cancelled;
        }
        if( !recalculate( you, trader ) ) {
            return changed();
        }
        if( request.command != action::confirm && request.command != action::accept ) {
            return outcome::editing;
        }
        if( previous != view.values ) {
            return changed();
        }
        const auto check = npc_trading::check_terms( trader, result.balance, result.items_you );
        if( !confirmed || !check.first || request.command != action::accept ) {
            view.valid = check.first;
            view.confirmation = check.second;
            return outcome::editing;
        }
    }
    result.traded = true;
    npc_trading::settle( you, trader, result );
    return outcome::settled;
}
}
#endif
