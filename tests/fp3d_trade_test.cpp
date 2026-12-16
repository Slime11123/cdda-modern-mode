#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include <list>
#include "avatar.h"
#include "calendar.h"
#include "cata_scope_helpers.h"
#include "creature_tracker.h"
#include "cata_catch.h"
#include "item.h"
#include "item_pocket.h"
#include "map.h"
#include "map_helpers.h"
#include "npc.h"
#include "npctrade.h"
#include "player_helpers.h"
#include "pocket_type.h"
#include "rng.h"
#include "trade_ui.h"
#include "clzones.h"
#include "fp3d_peer_trade.h"
#include "options_helpers.h"
#include "vehicle.h"
#include "vehicle_selector.h"
#include "vpart_position.h"

TEST_CASE( "fp3d_trade_mouse_selection_uses_native_stacks_and_denials", "[fp3d][npc_trade]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    npc trader;
    trader.set_fac( faction_id( "no_faction" ) );
    trader.setpos( here, you.pos_bub( here ) + tripoint_rel_ms::north );
    trader.wear_item( item( itype_id( "backpack" ) ), false );
    item stock( itype_id( "9mm" ), calendar::turn, 12 );
    stock.set_owner( trader );
    const auto medicine = trader.i_add( stock );
    REQUIRE( medicine );
    trade_ui parent( you, trader );
    trade_preset preset( trader, you );
    trade_selector selector( &parent, trader, preset );
    selector.add_character_items( trader );
    const auto before_rng = rng_get_engine();
    const int before_moves = you.get_moves();
    const auto before_time = calendar::turn;
    const auto entries = selector.trade_entries();
    const auto found = std::find_if( entries.begin(), entries.end(), [&]( const inventory_entry * entry ) {
        return entry->any_item() == medicine;
    } );
    REQUIRE( found != entries.end() );
    REQUIRE( ( *found )->is_selectable() );
    REQUIRE( selector.set_trade_count( medicine, 99 ) );
    REQUIRE( selector.to_trade().size() == 1 );
    CHECK( selector.to_trade().front().first == medicine );
    CHECK( selector.to_trade().front().second == 12 );
    CHECK( medicine->charges == 12 );
    CHECK_FALSE( selector.set_trade_count( item_location(), 1 ) );
    const auto equipment = std::find_if( entries.begin(), entries.end(), [&]( const inventory_entry * entry ) {
        return trader.is_worn( *entry->any_item() );
    } );
    REQUIRE( equipment != entries.end() );
    CHECK_FALSE( ( *equipment )->is_selectable() );
    CHECK_FALSE( selector.set_trade_count( ( *equipment )->any_item(), 1 ) );
    REQUIRE( selector.set_trade_count( medicine, 0 ) );
    CHECK( selector.to_trade().empty() );
    CHECK( calendar::turn == before_time );
    CHECK( you.get_moves() == before_moves );
    CHECK( rng_get_engine() == before_rng );
}

TEST_CASE( "realtime_trade_checks_the_current_stack_before_payment", "[fp3d][npc_trade][simulation_mode]" )
{
    clear_avatar();
    clear_map();
    avatar &you = get_avatar();
    npc trader;
    trader.set_fac( faction_id( "no_faction" ) );
    trader.setpos( get_map(), you.pos_bub() + tripoint_rel_ms::north );
    REQUIRE( you.wear_item( item( itype_id( "backpack" ) ), false ) );
    item thread( itype_id( "thread" ), calendar::turn, 12 );
    thread.set_owner( you );
    auto stack = you.i_add( thread );
    REQUIRE( stack );
    REQUIRE( stack->count_by_charges() );
    const trade_preset preset( you, trader );
    trade_selector::select_t offer{ { stack, 8 } };
    const int price = npc_trading::trading_price( trader, you, offer.front() );
    REQUIRE( preset.realtime_offer_matches( offer, price ) );
    CHECK_FALSE( preset.realtime_offer_matches( offer, price + 1 ) );
    CHECK_FALSE( preset.realtime_offer_matches( { { stack, 4 }, { stack, 4 } }, price ) );
    SECTION( "the available quantity fell while the confirmation was open" ) {
        stack->charges = 7;
        CHECK_FALSE( preset.realtime_offer_matches( offer, price ) );
        CHECK( stack->charges == 7 );
    }
    SECTION( "the stack is gone" ) {
        stack.remove_item();
        CHECK_FALSE( preset.realtime_offer_matches( offer, price ) );
    }
    SECTION( "only the selected stack pays for the deal" ) {
        auto &tracker = get_creature_tracker();
        const bool original = tracker.continuous_projection();
        on_out_of_scope restore( [&] { tracker.set_continuous_projection( original ); } );
        tracker.set_continuous_projection( true );
        item pouch( itype_id( "backpack" ) );
        REQUIRE( pouch.put_in( thread, pocket_type::CONTAINER ).success() );
        auto bag = you.i_add( pouch );
        REQUIRE( bag );
        auto contents = bag->all_items_container_top();
        REQUIRE( contents.size() == 1 );
        item_location chosen( bag, contents.front() );
        trade_selector::select_t selected{ { chosen, 8 } };
        std::list<item_location *> from_map;
        const auto escrow = npc_trading::transfer_items( selected, you, trader, from_map, true );
        REQUIRE( escrow.size() == 1 );
        CHECK( escrow.front().charges == 8 );
        CHECK( stack->charges == 12 );
        CHECK( chosen->charges == 4 );
        CHECK( from_map.empty() );
    }
}

TEST_CASE( "realtime_trade_rechecks_enclosing_storage_before_payment",
           "[fp3d][npc_trade][simulation_mode]" )
{
    clear_avatar();
    clear_map();
    auto &tracker = get_creature_tracker();
    const bool original = tracker.continuous_projection();
    on_out_of_scope restore( [&] { tracker.set_continuous_projection( original ); } );
    tracker.set_continuous_projection( true );
    avatar &you = get_avatar();
    npc trader;
    trader.set_fac( faction_id( "no_faction" ) );
    trader.setpos( get_map(), you.pos_bub() + tripoint_rel_ms::north );
    REQUIRE( you.wear_item( item( itype_id( "backpack" ) ), false ) );
    item pouch( itype_id( "bag_plastic_small" ) );
    REQUIRE( pouch.put_in( item( itype_id( "thread" ), calendar::turn, 12 ),
                           pocket_type::CONTAINER ).success() );
    item box( itype_id( "bottle_plastic" ) );
    REQUIRE( box.put_in( pouch, pocket_type::CONTAINER ).success() );
    box.set_owner( you );
    auto stored = you.try_add( box );
    REQUIRE( stored );
    REQUIRE( stored->num_item_stacks() == 1 );
    item_location bag( stored, &stored->only_item() );
    REQUIRE( bag->num_item_stacks() == 1 );
    const item_location thread( bag, &bag->only_item() );
    const trade_preset preset( you, trader );
    const trade_selector::select_t offer{ { thread, 8 } };
    const int price = npc_trading::trading_price( trader, you, offer.front() );
    REQUIRE( preset.is_shown( thread ) );
    REQUIRE( preset.realtime_offer_matches( offer, price ) );
    const auto cash = you.cash;
    SECTION( "the outer package seals while the count prompt is open" ) {
        trade_ui parent( you, trader );
        trade_selector selector( &parent, you, preset );
        selector.add_character_items( you );
        REQUIRE( selector.set_trade_count( thread, 8 ) );
        const auto pockets = stored->get_all_standard_pockets();
        REQUIRE( pockets.size() == 1 );
        REQUIRE( pockets.front()->seal() );
        CHECK( preset.is_shown( stored ) );
        CHECK_FALSE( preset.is_shown( bag ) );
        CHECK_FALSE( preset.is_shown( thread ) );
        CHECK_FALSE( selector.set_trade_count( thread, 9 ) );
        CHECK_FALSE( preset.realtime_offer_matches( offer, price ) );
        CHECK( selector.set_trade_count( thread, 0 ) );
        CHECK( stored->any_pockets_sealed() );
        tracker.set_continuous_projection( false );
        CHECK( preset.is_shown( thread ) );
    }
    SECTION( "ownership of the outer package changed but not the quoted stack" ) {
        stored->set_owner( faction_id( "free_merchants" ) );
        bag->set_owner( you );
        REQUIRE_FALSE( stored->is_owned_by( you, true ) );
        REQUIRE( thread->is_owned_by( you ) );
        CHECK_FALSE( preset.is_shown( thread ) );
        CHECK_FALSE( preset.realtime_offer_matches( offer, price ) );
    }
    CHECK( thread->charges == 12 );
    CHECK( you.cash == cash );
}

TEST_CASE( "realtime_trade_follows_the_selected_pocket_and_vehicle_cargo",
           "[fp3d][npc_trade][simulation_mode]" )
{
    clear_avatar();
    clear_map();
    auto &tracker = get_creature_tracker();
    const bool original = tracker.continuous_projection();
    on_out_of_scope restore( [&] {
        clear_vehicles();
        tracker.set_continuous_projection( original );
    } );
    tracker.set_continuous_projection( true );
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    npc trader;
    trader.set_fac( faction_id( "no_faction" ) );
    trader.setpos( here, you.pos_bub() + tripoint_rel_ms::north );
    const auto pos = you.pos_bub() + tripoint_rel_ms::east;
    item thread( itype_id( "thread" ), calendar::turn, 12 );
    thread.set_owner( you );
    const trade_preset preset( you, trader );
    SECTION( "one compartment closes while the other remains accessible" ) {
        auto box = here.add_item_or_charges_ret_loc( pos,
                   item( itype_id( "test_watertight_open_sealed_multipocket_container_2x250ml" ) ) );
        REQUIRE( box );
        box->set_owner( you );
        const auto pockets = box->get_all_contained_pockets();
        REQUIRE( pockets.size() == 2 );
        REQUIRE( pockets[0]->insert_item( thread ).success() );
        REQUIRE( pockets[1]->insert_item( thread ).success() );
        const item_location first( box, &pockets[0]->front() );
        const item_location second( box, &pockets[1]->front() );
        const trade_selector::select_t offer{ { second, 8 } };
        const int price = npc_trading::trading_price( trader, you, offer.front() );
        REQUIRE( pockets[0]->seal() );
        CHECK_FALSE( preset.is_shown( first ) );
        REQUIRE( preset.realtime_offer_matches( offer, price ) );
        REQUIRE( pockets[1]->seal() );
        CHECK_FALSE( preset.realtime_offer_matches( offer, price ) );
        CHECK( first->charges == 12 );
        CHECK( second->charges == 12 );
    }
    SECTION( "a running washer locks the cargo and its contents until it stops" ) {
        vehicle *car = here.add_vehicle( vproto_id( "none" ), pos, 0_degrees, 0, 0, false );
        REQUIRE( car );
        const point_rel_ms mount( 0, 0 );
        REQUIRE( car->install_part( here, mount, vpart_id( "frame" ) ) >= 0 );
        const int index = car->install_part( here, mount, vpart_id( "washing_machine" ) );
        REQUIRE( index >= 0 );
        car->refresh();
        here.add_vehicle_to_cache( car );
        auto &washer = car->part( index );
        washer.enabled = false;
        item pouch( itype_id( "bag_plastic_small" ) );
        REQUIRE( pouch.put_in( thread, pocket_type::CONTAINER ).success() );
        pouch.set_owner( you );
        auto added = car->add_item( here, washer, pouch );
        REQUIRE( added );
        item_location bag( vehicle_cursor( *car, index ), &**added );
        REQUIRE( bag->num_item_stacks() == 1 );
        const item_location stack( bag, &bag->only_item() );
        const trade_selector::select_t offer{ { stack, 8 } };
        const int price = npc_trading::trading_price( trader, you, offer.front() );
        REQUIRE( preset.realtime_offer_matches( offer, price ) );
        washer.enabled = true;
        REQUIRE( washer.is_cleaner_on() );
        CHECK_FALSE( preset.is_shown( bag ) );
        CHECK_FALSE( preset.is_shown( stack ) );
        CHECK_FALSE( preset.realtime_offer_matches( offer, price ) );
        CHECK( stack->charges == 12 );
        washer.enabled = false;
        CHECK( preset.realtime_offer_matches( offer, price ) );
    }
}

TEST_CASE( "fp3d_trade_never_counts_container_and_hidden_contents_twice", "[fp3d][npc_trade]" )
{
    clear_avatar();
    clear_map();
    avatar &you = get_avatar();
    you.wear_item( item( itype_id( "backpack" ) ), false );
    item bag( itype_id( "backpack" ) );
    bag.put_in( item( itype_id( "aspirin" ) ), pocket_type::CONTAINER );
    for( item_pocket *pocket : bag.get_all_standard_pockets() ) {
        pocket->settings.set_collapse( true );
    }
    const auto container = you.i_add( bag );
    REQUIRE( container );
    npc trader;
    trader.set_fac( faction_id( "no_faction" ) );
    trade_ui parent( you, trader );
    trade_preset preset( you, trader );
    trade_selector selector( &parent, you, preset );
    selector.add_character_items( you );
    item_location child;
    for( const auto *entry : selector.trade_entries() ) {
        if( entry->any_item().has_parent() && entry->any_item().parent_item() == container ) {
            child = entry->any_item();
        }
    }
    REQUIRE( child );
    REQUIRE( selector.set_trade_count( container, 1 ) );
    REQUIRE( selector.set_trade_count( child, 1 ) );
    REQUIRE( selector.to_trade().size() == 1 );
    CHECK( selector.to_trade().front().first == child );
    REQUIRE( selector.set_trade_count( container, 1 ) );
    REQUIRE( selector.to_trade().size() == 1 );
    CHECK( selector.to_trade().front().first == container );
    CHECK( container->has_item( *child ) );
}
TEST_CASE( "peer_trade_revalidates_external_stock_before_debit", "[npc_trade][direct_lobby]" )
{
    using namespace fp3d_multiplayer;
    using fp3d_trade::action;
    using result = peer_trade::outcome;
    clear_avatar();
    clear_map();
    set_time_to_day();
    map &here = get_map();
    avatar you;
    you.set_body();
    you.normalize();
    you.setID( character_id( 85280 ) );
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    get_avatar().remove_value( "bool_test_tools_access" );
    REQUIRE( you.wear_item( item( itype_id( "backpack" ) ), false ) );
    npc trader;
    trader.load_npc_template( npc_template_id( "test_npc_trader" ) );
    trader.setpos( here, you.pos_bub() + tripoint_rel_ms::north );
    trader.set_attitude( NPCATT_NULL );
    auto &zones = zone_manager::get_manager();
    on_out_of_scope clear_zones( [&]() { zones.clear(); } );
    const auto supply = you.pos_bub() + tripoint_rel_ms::east * 3;
    const auto pos = here.get_abs( supply );
    zones.add( "Stock", zone_type_id( "LOOT_UNSORTED" ), trader.get_fac_id(), false, true, pos, pos );
    you.set_value( "bool_test_tools_access", "yes" );
    const itype_id product( "hammer" );
    item stock( product );
    stock.set_owner( trader );
    const auto cart_pos = you.pos_bub() + tripoint_rel_ms::south;
    vehicle *cart = here.add_vehicle( vproto_id( "shopping_cart" ), cart_pos, 0_degrees, 100, 0 );
    REQUIRE( cart );
    const auto cargo = here.veh_at( cart_pos ).cargo();
    REQUIRE( cargo );
    cargo->items().clear();
    item thread( itype_id( "thread" ), calendar::turn, 12 );
    thread.set_owner( you );
    REQUIRE( cart->add_item( here, cargo->part(), thread ) );
    here.add_item_or_charges( supply, stock );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    override_option enable_bank( "CAPITALISM", "true" );
    const int cash = 1000000;
    you.cash = cash;
    trader.op_of_u.owed = 0;
    REQUIRE( trader.is_shopkeeper() );
    peer_trade deal;
    REQUIRE( deal.open( you, trader ) );
    REQUIRE( deal.view.banking );
    const auto lookup = [&]( int side, const std::string &type ) {
        const auto &items = deal.view.sides[side];
        return std::find_if( items.begin(), items.end(), [&]( const auto &entry ) {
            return entry.type == type;
        } );
    };
    const auto sale = lookup( 1, "thread" );
    REQUIRE( sale != deal.view.sides[1].end() );
    CHECK( sale->location.where() == item_location::type::vehicle );
    const auto buy = lookup( 0, product.str() );
    REQUIRE( buy != deal.view.sides[0].end() );
    REQUIRE( buy->denial.empty() );
    CHECK_FALSE( trader.wants_to_sell( buy->location ) );
    REQUIRE( buy->price > 0 );
    const int price = buy->price;
    const auto send = [&]( action command, int token = 0, int count = 0 ) {
        return deal.handle( you, trader, { command, token, count } );
    };
    SECTION( "cart removed before accepting" ) {
        REQUIRE( send( action::quantity, sale->token, 4 ) == result::editing );
        REQUIRE( deal.result.items_you.size() == 1 );
        REQUIRE( send( action::confirm ) == result::editing );
        here.destroy_vehicle( cart );
        CHECK( send( action::accept ) == result::editing );
        CHECK_FALSE( deal.view.valid );
        CHECK( deal.result.items_you.empty() );
        CHECK( you.cash == cash );
    }
    SECTION( "merchant stock" ) {
        REQUIRE( send( action::quantity, buy->token, 1 ) == result::editing );
        REQUIRE( deal.view.balance == -price );
        REQUIRE( send( action::bank ) == result::editing );
        CHECK( deal.view.bank == cash - price );
        REQUIRE( send( action::confirm ) == result::editing );
        REQUIRE( deal.view.valid );
        CHECK( you.cash == cash );
        SECTION( "payment commits with delivery" ) {
            CHECK( send( action::accept ) == result::settled );
            CHECK( you.cash == cash - price );
            CHECK( you.has_amount( product, 1 ) );
            CHECK( here.i_at( supply ).empty() );
        }
        SECTION( "identical replacement is not the quoted object" ) {
            here.i_clear( supply );
            here.add_item_or_charges( supply, stock );
            CHECK( send( action::accept ) == result::editing );
            CHECK_FALSE( deal.view.valid );
            CHECK( you.cash == cash );
            CHECK_FALSE( you.has_amount( product, 1 ) );
            CHECK( here.i_at( supply ).size() == 1 );
        }
        SECTION( "merchant loses access to the zone" ) {
            zones.clear();
            CHECK( send( action::accept ) == result::editing );
            CHECK( you.cash == cash );
            CHECK( lookup( 0, product.str() ) == deal.view.sides[0].end() );
        }
        SECTION( "merchant permission lost during confirmation" ) {
            you.remove_value( "bool_test_tools_access" );
            get_avatar().set_value( "bool_test_tools_access", "yes" );
            on_out_of_scope restore( [] { get_avatar().remove_value( "bool_test_tools_access" ); } );
            CHECK( send( action::accept ) == result::editing );
            CHECK( you.cash == cash );
            REQUIRE( lookup( 0, product.str() ) != deal.view.sides[0].end() );
            CHECK_FALSE( lookup( 0, product.str() )->denial.empty() );
            CHECK( trader.wants_to_sell( lookup( 0, product.str() )->location ) );
        }
        SECTION( "funds changed during confirmation" ) {
            you.cash = 0;
            CHECK( send( action::accept ) == result::editing );
            CHECK( you.cash == 0 );
            CHECK_FALSE( you.has_amount( product, 1 ) );
        }
    }
}
#endif
