
#include "trade_ui.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include "fp3d_compositor.h"
#include "fp3d_modern_ui.h"
#include "fp3d_trade.h"
#endif

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <memory>
#include <unordered_set>

#include "character.h"
#include "creature_tracker.h"
#include "fp3d_ui_language.h"
#include "line.h"
#include "map.h"
#include "messages.h"
#include "realtime_modal_input.h"
#include "realtime_collision.h"
#include "realtime_interaction_watch.h"
#include "realtime_item_work.h"
#include "clzones.h"
#include "color.h"
#include "enums.h"
#include "game_constants.h"
#include "inventory_ui.h"
#include "item.h"
#include "item_category.h"
#include "npc.h"
#include "npc_opinion.h"
#include "npctrade.h"
#include "npctrade_utils.h"
#include "options.h"
#include "output.h"
#include "point.h"
#include "ret_val.h"
#include "string_formatter.h"
#include "type_id.h"
#include "vehicle.h"
#include "vehicle_selector.h"

static const flag_id json_flag_NO_UNWIELD( "NO_UNWIELD" );
static const item_category_id item_category_ITEMS_WORN( "ITEMS_WORN" );
static const item_category_id item_category_WEAPON_HELD( "WEAPON_HELD" );

namespace
{
point _pane_orig( int side )
{
    return { side > 0 ? TERMX / 2 : 0, trade_ui::header_size };
}

point _pane_size()
{
    return { TERMX / 2, TERMY - _pane_orig( 0 ).y };
}

bool cargo_available( const item_location &root )
{
    if( root.where() != item_location::type::vehicle ) {
        return true;
    }
    const vehicle_cursor *cursor = root.veh_cursor();
    if( !cursor || cursor->part < 0 || cursor->part >= cursor->veh.part_count() ) {
        return false;
    }
    const vehicle_part &part = cursor->veh.part( cursor->part );
    return !part.removed && !part.is_broken() && !part.is_cleaner_on();
}

} // namespace

trade_preset::trade_preset( Character const &you, Character const &trader )
    : _u( you ), _trader( trader )
{
    save_state = &inventory_ui_default_state;
    append_cell(
    [&]( item_location const & loc ) {
        return format_money( npc_trading::trading_price( _trader, _u, { loc, 1 } ) );
    },
    _( "Unit price" ) );
}

bool trade_preset::is_shown( item_location const &loc ) const
{
    if( get_creature_tracker().continuous_projection() ) {
        // A closed package may itself be sold. Its contents must still be
        // reachable through every enclosing pocket at the time of payment.
        const auto root = realtime::open_storage_root( loc );
        if( !root || !cargo_available( root ) ) {
            return false;
        }
        for( auto current = loc; current.has_parent(); ) {
            current = current.parent_item();
            if( !current->is_owned_by( _u, true ) ) {
                return false;
            }
        }
    }
    return !loc->has_var( VAR_TRADE_IGNORE ) && inventory_selector_preset::is_shown( loc ) &&
           loc->is_owned_by( _u ) && loc->made_of( phase_id::SOLID ) && !loc->is_frozen_liquid() &&
           ( !_u.is_wielding( *loc ) || !loc->has_flag( json_flag_NO_UNWIELD ) );
}

std::string trade_preset::get_denial( const item_location &loc ) const
{
    int const price = npc_trading::trading_price( _trader, _u, { loc, 1 } );

    if( _u.is_npc() ) {
        npc const &np = *_u.as_npc();
        ret_val<void> const ret = np.wants_to_sell( loc, price );
        if( !ret.success() ) {
            std::string refused_text = ret.str();
            if( refused_text.empty() ) {
                return string_format( _( "%s does not want to sell this" ), np.get_name() );
            }
            parse_tags( refused_text, _trader, _u );
            return refused_text;
        }
    } else if( _trader.is_npc() ) {
        npc const &np = *_trader.as_npc();
        ret_val<void> const ret = np.wants_to_buy( *loc, price );
        if( !ret.success() ) {
            if( ret.str().empty() ) {
                return string_format( _( "%s does not want to buy this" ), np.get_name() );
            }
            return np.replace_with_npc_name( ret.str() );
        }
    }

    if( _u.is_worn( *loc ) ) {
        ret_val<void> const ret = const_cast<Character &>( _u ).can_takeoff( *loc );
        if( !ret.success() ) {
            return _u.replace_with_npc_name( ret.str() );
        }
    }

    return inventory_selector_preset::get_denial( loc );
}

bool trade_preset::realtime_offer_matches( const trade_selector::select_t &offer,
        int quoted_value ) const
{
    const map &here = get_map();
    std::unordered_set<const item *> selected;
    for( const auto &[loc, count] : offer ) {
        if( !loc || count <= 0 || count > loc->count() ||
            !selected.insert( loc.get_item() ).second ) {
            return false;
        }
    }
    std::optional<std::unordered_set<tripoint_bub_ms>> stock;
    std::int64_t value = 0;
    for( const auto &entry : offer ) {
        const item_location &loc = entry.first;
        auto root = loc;
        while( root.has_parent() ) {
            auto parent = root.parent_item();
            if( !parent || selected.count( parent.get_item() ) || !parent->contained_where( *root ) ) {
                return false;
            }
            root = parent;
        }
        if( root.where() == item_location::type::character ) {
            if( !root.held_by( _u ) || !_u.has_item( *root ) ) {
                return false;
            }
        } else {
            const auto pos = root.pos_bub( here );
            if( !here.inbounds( pos ) || !here.accessible_items( pos ) ) {
                return false;
            }
            if( const npc *shop = _u.as_npc(); shop && shop->is_shopkeeper() ) {
                if( !stock ) {
                    stock = zone_manager::get_manager().get_point_set_loot(
                                shop->pos_abs(), PICKUP_RANGE, shop->get_fac_id() );
                }
                if( !stock->count( pos ) ) {
                    return false;
                }
            } else if( pos.z() != _u.posz() || square_dist( pos, _u.pos_bub() ) > 1 ) {
                return false;
            }
        }
        if( !is_shown( loc ) || !get_denial( loc ).empty() ) {
            return false;
        }
        value += npc_trading::trading_price( _trader, _u, entry );
    }
    return value == quoted_value;
}

bool trade_preset::cat_sort_compare( const inventory_entry &lhs, const inventory_entry &rhs ) const
{
    // sort worn and held categories last we likely don't want to trade them
    auto const fudge_rank = []( inventory_entry const & e ) -> int {
        item_category_id const cat = e.get_category_ptr()->get_id();
        int const rank = e.get_category_ptr()->sort_rank();
        return cat != item_category_ITEMS_WORN && cat != item_category_WEAPON_HELD ? rank : rank + 10000;
    };
    return fudge_rank( lhs ) < fudge_rank( rhs );
}

trade_ui::trade_ui( party_t &you, npc &trader, currency_t cost, std::string title )
    : _upreset{ you, trader }, _tpreset{ trader, you },
      _panes{ std::make_unique<pane_t>( this, trader, _tpreset, std::string(), _pane_size(),
                                        _pane_orig( -1 ) ),
              std::make_unique<pane_t>( this, you, _upreset, std::string(), _pane_size(),
                                        _pane_orig( 1 ) ) },
      _parties{ &trader, &you }, _title( std::move( title ) )

{
    _panes[_you]->add_character_items( you );
    _panes[_you]->add_nearby_items( 1 );
    _panes[_trader]->add_character_items( trader );
    if( trader.is_shopkeeper() ) {
        _panes[_trader]->categorize_map_items( true );

        add_fallback_zone( trader );

        zone_manager &zmgr = zone_manager::get_manager();

        std::unordered_set<tripoint_bub_ms> const src =
            zmgr.get_point_set_loot( trader.pos_abs(), PICKUP_RANGE, trader.get_fac_id() );

        for( tripoint_bub_ms const &pt : src ) {
            _panes[_trader]->add_map_items( pt );
            _panes[_trader]->add_vehicle_items( pt );
        }
    } else if( !trader.is_player_ally() ) {
        _panes[_trader]->add_nearby_items( 1 );
    }

    if( trader.will_exchange_items_freely() ) {
        _cost = 0;
    } else {
        _cost = trader.op_of_u.owed - cost;
    }
    _balance = _cost;
    _bank = you.cash;
    _delta_bank = 0;
    _panes[_you]->get_active_column().on_deactivate();

    _header_ui.on_screen_resize( [&]( ui_adaptor & ui ) {
        _header_w = catacurses::newwin( header_size, TERMX, point::zero );
        ui.position_from_window( _header_w );
        ui.invalidate_ui();
        resize();
    } );
    _header_ui.mark_resize();
    _header_ui.on_redraw( [this]( ui_adaptor const & /* ui */ ) {
        werase( _header_w );
        _draw_header();
        wnoutrefresh( _header_w );
    } );
}

void trade_ui::pushevent( event const &ev )
{
    _queue.emplace( ev );
}

trade_ui::trade_result_t trade_ui::perform_trade()
{
    const bool live = get_creature_tracker().continuous_projection();
    std::optional<realtime::interaction_watch> damage;
    if( live ) {
        damage.emplace( get_event_bus(), _parties[_you]->getID(), _parties[_trader]->getID() );
    }
    // Inventory selectors retain every stack member, including hidden contents.
    // A simulation step may destroy one before the next redraw or input action.
    struct stock_entry {
        item_location location;
        itype_id type;
        int count;
        faction_id owner;
        bool sealed;
    };
    std::vector<stock_entry> sources;
    if( live ) {
        for( const auto &pane : _panes ) {
            for( const inventory_entry *entry : pane->trade_entries() ) {
                for( const auto &loc : entry->locations ) {
                    if( !loc ) {
                        return _result( false );
                    }
                    sources.push_back( { loc, loc->typeId(), loc->count(), loc->get_owner(),
                                         loc->any_pockets_sealed() } );
                }
            }
        }
    }
    const auto interrupted = [&]() {
        if( !live ) {
            return false;
        }
        if( damage->interrupted() || realtime::modal_input_interrupted() ||
            !realtime::can_interact_with_npc( *_parties[_you], *_parties[_trader]->as_npc(), get_map() ) ) {
            return true;
        }
        if( std::any_of( sources.begin(), sources.end(), []( const auto &source ) {
            return !source.location || source.location->typeId() != source.type ||
                   source.location->count() != source.count || source.location->get_owner() != source.owner ||
                   source.location->any_pockets_sealed() != source.sealed || !cargo_available( source.location );
        } ) ) {
            add_msg( m_info, "%s", fp3d_ui::text( "Stock changed. Please reopen trade.",
                                                "交易物品已变化，请重新打开交易界面。" ) );
            return true;
        }
        return false;
    };
    if( interrupted() ) {
        return _result( false );
    }
#if defined(TILES) && defined(ENABLE_FP3D)
    if( fp3d_compositor::survival_menu_available() ) {
        _header_ui.on_redraw( []( const ui_adaptor & ) {} );
        for( auto &pane : _panes ) {
            pane->get_ui()->on_redraw( []( const ui_adaptor & ) {} );
        }
        fp3d_trade::window modern( *this, fp3d_modern_ui::scale_percent() );
        input_context ctxt( "NPC_TRADE_MOUSE" );
        ctxt.register_action( "QUIT" );
        ctxt.register_action( "ANY_INPUT" );
        while( true ) {
            ui_manager::redraw();
            const std::string action = ctxt.handle_input( 20 );
            if( interrupted() ) {
                return _result( false );
            }
            modern.handle_action( action );
            if( live && !modern.has_pending_action() ) {
                continue;
            }
            realtime::scoped_menu_target keep_offer( [&] { return !interrupted(); } );
            const auto result = modern.process_action();
            // Nested quantity or confirmation menus can run more world steps.
            if( interrupted() ) {
                return _result( false );
            }
            if( result ) {
                return *result;
            }
        }
    }
#endif
    _exit = false;
    _traded = false;

    while( !_exit ) {
        if( !_panes[_cpane]->execute( interrupted ) ) {
            return _result( false );
        }

        while( !_queue.empty() ) {
            event const ev = _queue.front();
            _queue.pop();
            realtime::scoped_menu_target keep_offer( [&] { return !interrupted(); } );
            _process( ev );
            if( interrupted() ) {
                return _result( false );
            }
        }
    }

    return _result( _traded );
}

trade_ui::trade_result_t trade_ui::_result( bool accepted ) const
{
    if( accepted ) {
        return { true,
                 _balance,
                 _delta_bank,
                 _trade_values[_you],
                 _trade_values[_trader],
                 _panes[_you]->to_trade(),
                 _panes[_trader]->to_trade() };
    }

    return { false, 0, 0, 0, 0, {}, {} };
}

void trade_ui::recalc_values_cpane()
{
    _trade_values[_cpane] = 0;

    for( entry_t const &it : _panes[_cpane]->to_trade() ) {
        // FIXME: cache trading_price
        _trade_values[_cpane] +=
            npc_trading::trading_price( *_parties[-_cpane + 1], *_parties[_cpane], it );
    }
    if( !_parties[_trader]->as_npc()->will_exchange_items_freely() ) {
        _balance = _cost + _trade_values[_you] - _trade_values[_trader] + _delta_bank;
    }
    _header_ui.invalidate_ui();
}

void trade_ui::autobalance()
{
    autobalance( _panes[_cpane]->get_active_column().get_highlighted() );
}

void trade_ui::autobalance( inventory_entry &entry )
{
    if( !entry.is_selectable() ) { return; }
    int const sign = _cpane == _you ? -1 : 1;
    if( ( sign < 0 && _balance < 0 ) || ( sign > 0 && _balance > 0 ) ) {
        const size_t total = entry.get_available_count();
        if( entry.chosen_count >= total ) {
            return;
        }
        size_t const avail = total - entry.chosen_count;
        double const price = npc_trading::trading_price( *_parties[-_cpane + 1], *_parties[_cpane],
                             entry_t{ entry.any_item(), 1 } ) * sign;
        if( price == 0 ) { return; }
        double const num = _balance / price;
        double const extra = sign < 0 ? std::ceil( num ) : std::floor( num );
        _panes[_cpane]->set_trade_count( entry.any_item(), entry.chosen_count +
                                        std::min( static_cast<size_t>( extra ), avail ) );
    }
}

void trade_ui::bank_balance()
{
    if( !get_option<bool>( "CAPITALISM" ) ) {
        popup( _( "Your promises of digital payment mean nothing here." ) );
        return;
    }
    _bank += _delta_bank;
    _delta_bank = -( _balance - _delta_bank );
    if( _delta_bank > 0 ) { // a withdrawal
        _delta_bank = std::min( _delta_bank, _bank );
        _delta_bank = std::max( _delta_bank, 0 );
    }
    _bank -= _delta_bank;
    recalc_values_cpane();
}

void trade_ui::resize()
{
    _panes[_you]->resize( _pane_size(), _pane_orig( 1 ) );
    _panes[_trader]->resize( _pane_size(), _pane_orig( -1 ) );
}

void trade_ui::_process( event const &ev )
{
    switch( ev ) {
        case event::TRADECANCEL: {
            _traded = false;
            _exit = true;
            break;
        }
        case event::TRADEOK: {
            _traded = _confirm_trade();
            _exit = _traded;
            break;
        }
        case event::SWITCH: {
            _panes[_cpane]->get_ui()->invalidate_ui();
            _cpane = -_cpane + 1;
            break;
        }
        case event::NEVENTS: {
            break;
        }
    }
}

bool trade_ui::_confirm_trade() const
{
    const auto confirmation = _trade_confirmation();
    if( confirmation.first ) {
        return query_yn( confirmation.second ) &&
               ( !get_creature_tracker().continuous_projection() ||
                 ( !realtime::modal_input_interrupted() && _trade_confirmation().first ) );
    }
    popup( confirmation.second );
    return false;
}

std::pair<bool, std::string> trade_ui::_trade_confirmation() const
{
    npc const &np = *_parties[_trader]->as_npc();
    if( get_creature_tracker().continuous_projection() &&
        ( realtime::modal_input_interrupted() ||
          !realtime::can_interact_with_npc( *_parties[_you], np, get_map() ) ||
          ( _delta_bank > 0 && _delta_bank > _parties[_you]->cash ) ||
          !_upreset.realtime_offer_matches( _panes[_you]->to_trade(), _trade_values[_you] ) ||
          !_tpreset.realtime_offer_matches( _panes[_trader]->to_trade(), _trade_values[_trader] ) ) ) {
        return { false, fp3d_ui::text( "This offer has changed. Please review the trade.",
                                      "交易条件已变化，请重新核对交易。" ) };
    }

    return npc_trading::check_terms( np, _balance, _panes[_you]->to_trade() );
}

std::pair<bool, std::string> npc_trading::check_terms( const npc &np, int balance,
        const trade_selector::select_t &items_you )
{
    if( !npc_trading::npc_will_accept_trade( np, balance ) ) {
        if( np.max_credit_extended() == 0 ) {
            return { false, _( "You'll need to offer me more than that." ) };
        } else {
            return { false, string_format( _( "Sorry, I'm only willing to extend you %s in credit." ),
                                           format_money( np.max_credit_extended() ) ) };
        }
    } else if( !np.is_shopkeeper() &&
               !npc_trading::npc_can_fit_items( np, items_you ) ) {
        return { false, string_format( _( "%s doesn't have the appropriate pockets to accept that." ), np.get_name() ) };
    } else if( npc_trading::calc_npc_owes_you( np, balance ) < balance ) {
        // NPC is happy with the trade, but isn't willing to remember the whole debt.
        return { true, string_format(
                   _( "I'm never going to be able to pay you back for all that.  The most I'm "
                      "willing to owe you is %s.\n\nContinue with trade?" ),
                   format_money( np.max_willing_to_owe() ) ) };

    } else {
        return { true, _( "Looks like a deal!  Accept this trade?" ) };
    }
}

std::vector<inventory_entry *> trade_selector::trade_entries() const
{
    std::vector<inventory_entry *> result;
    for( const inventory_column *column : get_all_columns() ) {
        for( inventory_entry *entry : column->get_entries( []( const inventory_entry & row ) {
        return row.is_item() && !row.is_collation_header();
        }, true ) ) {
            entry->cache_denial( preset );
            result.push_back( entry );
        }
    }
    return result;
}

bool trade_selector::set_trade_count( const item_location &loc, size_t count )
{
    // A quantity dialog can outlive the original stock. Always allow clearing
    // a selection whose still-present container has since been sealed.
    if( count > 0 && get_creature_tracker().continuous_projection() &&
        ( !loc || !preset.is_shown( loc ) ) ) {
        return false;
    }
    const auto entries = trade_entries();
    const auto found = std::find_if( entries.begin(), entries.end(), [&]( const inventory_entry * row ) {
        return std::find( row->locations.begin(), row->locations.end(), loc ) != row->locations.end();
    } );
    if( found == entries.end() || ( count > 0 && !( *found )->is_selectable() ) ) {
        return false;
    }
    // A container and its contents must never appear twice in the offer.  Let
    // the most recent mouse choice replace the conflicting previous choice.
    const auto contained_by = []( item_location child, const item_location & parent ) {
        while( child.has_parent() ) {
            child = child.parent_item();
            if( child == parent ) { return true; }
        }
        return false;
    };
    if( count > 0 ) {
        for( inventory_entry *entry : entries ) {
            if( entry == *found || entry->chosen_count == 0 ) { continue; }
            const bool conflicts = std::any_of( entry->locations.begin(), entry->locations.end(),
            [&]( const item_location & other ) {
                return std::any_of( ( *found )->locations.begin(), ( *found )->locations.end(),
                [&]( const item_location & chosen ) {
                    return contained_by( other, chosen ) || contained_by( chosen, other );
                } );
            } );
            if( conflicts ) { set_chosen_count( *entry, 0 ); }
        }
    }
    toggle_entry( **found, count );
    return true;
}

void trade_ui::_draw_header()
{
    draw_border( _header_w, c_light_gray );
    center_print( _header_w, 1, c_white, _title );
    npc const &np = *_parties[_trader]->as_npc();
    nc_color const trade_color =
        npc_trading::npc_will_accept_trade( np, _balance ) ? c_green : c_red;
    std::string cost_str = _( "Exchange" );
    if( !np.will_exchange_items_freely() ) {
        cost_str = string_format( _balance >= 0 ? _( "Credit %s" ) : _( "Debt %s" ),
                                  format_money( std::abs( _balance ) ) );
    }
    center_print( _header_w, 2, trade_color, cost_str );
    mvwprintz( _header_w, { 1, 3 }, c_white, _parties[_trader]->get_name() );
    right_print( _header_w, 3, 1, c_white, _( "You" ) );
    center_print( _header_w, header_size - 1, c_white,
                  string_format( _( "%s to switch panes" ),
                                 colorize( _panes[_you]->get_ctxt()->get_desc(
                                         trade_selector::ACTION_SWITCH_PANES ),
                                           c_yellow ) ) );
    center_print( _header_w, header_size - 2, c_white,
                  string_format( _( "%s to auto balance with highlighted item" ),
                                 colorize( _panes[_you]->get_ctxt()->get_desc(
                                         trade_selector::ACTION_AUTOBALANCE ),
                                           c_yellow ) ) );
    if( get_option<bool>( "CAPITALISM" ) ) {
        right_print( _header_w, 2, 1, c_white, string_format( _( "Bank Balance: %s" ),
                     format_money( _bank ) ) );
        right_print( _header_w, 1, 1, c_white,
                     string_format( _( "%s to balance trade with bank account balance" ),
                                    colorize( _panes[_you]->get_ctxt()->get_desc(
                                            trade_selector::ACTION_BANKBALANCE ),
                                              c_yellow ) ) );
    }

}
