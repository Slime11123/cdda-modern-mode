#include "fp3d_inventory.h"
#include "fp3d_placement.h"
#include "fp3d_hotbar.h"
#include "fp3d_peer_inventory.h"
#include "fp3d_ui_language.h"
#include "realtime_item_work.h"
#include "fp3d_hud.h"
#include "fp3d_realtime_approach.h"
#include "fp3d_crafting.h"
#include "fp3d_construction.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include <sstream>
#include "json.h"
#include "json_loader.h"
#include "item_pocket.h"
#include "activity_handlers.h"
#include "avatar.h"
#include "cata_catch.h"
#include "calendar.h"
#include "cata_scope_helpers.h"
#include "creature_tracker.h"
#include "debug.h"
#include "flag.h"
#include "game.h"
#include "item.h"
#include "map.h"
#include "map_helpers.h"
#include "player_helpers.h"
#include "realtime_player_simulation.h"
#include "realtime_scheduler.h"
#include "realtime_vehicle.h"
#include "rng.h"
#include "scent_map.h"
#include "submap.h"
#include "timed_event.h"
#include "type_id.h"
#include "vehicle.h"
#include "vehicle_selector.h"
#include "veh_type.h"
#include "vpart_position.h"
#include "units.h"
#include "weather.h"

TEST_CASE( "survival_placement_reaches_each_neighbor_without_touching_the_center",
           "[fp3d][place_nearby]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms feet( 65, 65, 0 );
    you.setpos( here, feet );
    REQUIRE( you.wear_item( item( itype_id( "backpack" ) ), false ) );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    const auto tiles = fp3d_inventory::placement_tiles( you, here );
    REQUIRE( tiles.size() == 8 );
    for( const auto &tile : tiles ) {
        const auto p = here.get_bub( tile.position );
        REQUIRE( p != feet );
        REQUIRE( p.z() == feet.z() );
        CHECK_FALSE( tile.cargo );
        REQUIRE( here.i_at( p ).empty() );
        const auto stone = you.i_add( item( itype_id( "rock" ) ) );
        REQUIRE( stone );
        fp3d_inventory::operation move;
        move.kind = fp3d_inventory::operation_kind::place;
        move.destination_tile = tile.position;
        move.strict_destination = true;
        move.items.emplace_back( stone, 1 );
        REQUIRE( fp3d_inventory::execute( move, you, here ) );
        process_activity( you );
        CHECK( here.i_at( p ).size() == 1 );
        CHECK( here.i_at( feet ).empty() );
    }
    const auto wall = feet + tripoint_rel_ms::north;
    here.ter_set( wall, ter_str_id( "t_wall" ) );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    const auto updated = fp3d_inventory::placement_tiles( you, here );
    CHECK( std::none_of( updated.begin(), updated.end(), [&]( const auto &tile ) {
        return tile.position == here.get_abs( wall );
    } ) );
}

TEST_CASE( "guest_placement_binds_the_displayed_stack_and_diagonal_tile", "[fp3d][place_nearby]" )
{
    using namespace fp3d_multiplayer;
    clear_avatar();
    clear_map();
    set_time_to_day();
    auto &here = get_map();
    const tripoint_bub_ms feet( 62, 60, 0 );
    const auto diagonal = feet + point( 1, -1 );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setpos( here, feet );
    item rounds( itype_id( "9mm" ), calendar::turn, 10 );
    // The admission server assigns persistent IDs in a live room.
    rounds.realtime_item_id = 98123;
    guest.set_wielded_item( rounds );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    fp3d_inventory::hotbar bar;
    const fp3d_inventory::scoped_hotbar use( bar );
    inventory_session server;
    inventory_snapshot menu;
    REQUIRE( menu.read( server.handle( guest, here, "open" ) ) );
    REQUIRE( menu.details.size() == 1 );
    const auto found = std::find_if( menu.placements.begin(), menu.placements.end(),
    [&]( const auto &tile ) { return tile.position == here.get_abs( diagonal ); } );
    REQUIRE( found != menu.placements.end() );
    menu.request( 0, "place", static_cast<int>( found - menu.placements.begin() ), 3 );
    REQUIRE_FALSE( menu.pending.empty() );
    bool success = false;
    SECTION( "partial stack and replay" ) {
        success = true;
    }
    SECTION( "tile replaced" ) {
        here.ter_set( diagonal, ter_str_id( "t_wall" ) );
    }
    SECTION( "guest moved while choosing" ) {
        guest.setpos( here, feet + tripoint_rel_ms::east );
    }
    SECTION( "stack changed while choosing" ) {
        guest.get_wielded_item()->realtime_item_id++;
    }
    server.next_request = {};
    inventory_snapshot reply;
    REQUIRE( reply.read( server.handle( guest, here, menu.pending ) ) );
    INFO( reply.feedback );
    CHECK( reply.feedback.empty() == success );
    if( success ) {
        REQUIRE( here.i_at( diagonal ).size() == 1 );
        CHECK( here.i_at( diagonal ).begin()->charges == 3 );
        server.next_request = {};
        inventory_snapshot replay;
        REQUIRE( replay.read( server.handle( guest, here, menu.pending ) ) );
        CHECK_FALSE( replay.feedback.empty() );
    } else {
        CHECK( here.i_at( diagonal ).empty() );
    }
    REQUIRE( guest.get_wielded_item() );
    CHECK( guest.get_wielded_item()->charges == ( success ? 7 : 10 ) );
    CHECK( here.i_at( feet ).empty() );
}

TEST_CASE( "nearby_storage_transfer_targets_the_selected_empty_container",
           "[fp3d][nearby_container_transfer]" )
{
    using namespace fp3d_multiplayer;
    clear_avatar();
    clear_map();
    set_time_to_day();
    auto &here = get_map();
    const tripoint_bub_ms feet( 62, 60, 0 );
    const auto source = feet + tripoint_rel_ms::west;
    const auto destination = feet + tripoint_rel_ms::north;
    here.furn_set( source, furn_str_id( "f_locker" ) );
    here.furn_set( destination, furn_str_id( "f_locker" ) );
    item rounds( itype_id( "9mm" ), calendar::turn, 10 );
    rounds.realtime_item_id = 98124;
    auto stack = here.add_item_or_charges_ret_loc( source, rounds );
    REQUIRE( stack );
    REQUIRE( here.i_at( destination ).empty() );

    SECTION( "local inventory moves directly between the two containers in both world modes" ) {
        const bool realtime = GENERATE( false, true );
        CAPTURE( realtime );
        auto &tracker = get_creature_tracker();
        const bool previous = tracker.continuous_projection();
        on_out_of_scope restore( [&] { tracker.set_continuous_projection( previous ); } );
        tracker.set_continuous_projection( realtime );
        auto &you = get_avatar();
        you.setpos( here, feet );
        here.build_map_cache( 0, true );
        here.update_visibility_cache( 0 );
        fp3d_inventory::operation move;
        move.kind = fp3d_inventory::operation_kind::place;
        move.destination_tile = here.get_abs( destination );
        move.strict_destination = true;
        move.items.emplace_back( stack, 3 );
        REQUIRE( fp3d_inventory::execute( move, you, here ) );
        process_activity( you );
        REQUIRE( stack );
        CHECK( stack->charges == 7 );
        REQUIRE( here.i_at( destination ).size() == 1 );
        CHECK( here.i_at( destination ).begin()->charges == 3 );
        CHECK( here.i_at( feet ).empty() );
    }

    SECTION( "guest receives an empty target and can move source items without picking them up" ) {
        auto &tracker = get_creature_tracker();
        const bool previous = tracker.continuous_projection();
        on_out_of_scope restore( [&] { tracker.set_continuous_projection( previous ); } );
        tracker.set_continuous_projection( true );
        avatar guest;
        guest.set_body();
        guest.normalize();
        guest.setpos( here, feet );
        here.build_map_cache( 0, true );
        here.update_visibility_cache( 0 );
        fp3d_inventory::hotbar bar;
        const fp3d_inventory::scoped_hotbar use( bar );
        inventory_session server;
        inventory_snapshot menu;
        REQUIRE( menu.read( server.handle( guest, here, "open" ) ) );
        REQUIRE( menu.details.size() == 1 );
        REQUIRE( menu.view.entries[0].nearby );
        const auto target = std::find_if( menu.view.groups.begin(), menu.view.groups.end(),
        [&]( const auto &group ) {
            return group.tile == here.get_abs( destination ) && !group.vehicle;
        } );
        REQUIRE( target != menu.view.groups.end() );
        REQUIRE( target->entries.empty() );
        CHECK_FALSE( target->source_sprite.empty() );
        const auto place = [&]( const tripoint_abs_ms &tile ) {
            const auto offered = std::find_if( menu.placements.begin(), menu.placements.end(),
            [&]( const auto &entry ) {
                return entry.position == tile && !entry.cargo;
            } );
            REQUIRE( offered != menu.placements.end() );
            menu.request( 0, "place", static_cast<int>( offered - menu.placements.begin() ), 3 );
            REQUIRE_FALSE( menu.pending.empty() );
        };
        bool success = false;
        SECTION( "empty target accepts part of the stack" ) {
            place( *target->tile );
            success = true;
        }
        SECTION( "replacement fixture cannot receive a stale drop" ) {
            place( *target->tile );
            here.furn_set( destination, furn_str_id( "f_null" ) );
        }
        SECTION( "source cannot be used as its own destination" ) {
            place( here.get_abs( source ) );
        }
        server.next_request = {};
        inventory_snapshot reply;
        REQUIRE( reply.read( server.handle( guest, here, menu.pending ) ) );
        INFO( reply.feedback );
        CHECK( reply.feedback.empty() == success );
        REQUIRE( stack );
        CHECK( stack->charges == ( success ? 7 : 10 ) );
        if( success ) {
            REQUIRE( here.i_at( destination ).size() == 1 );
            CHECK( here.i_at( destination ).begin()->charges == 3 );
            CHECK( here.i_at( destination ).begin()->realtime_item_id != stack->realtime_item_id );
        } else {
            CHECK( here.i_at( destination ).empty() );
        }
        CHECK( here.i_at( feet ).empty() );
    }
}

TEST_CASE( "backpack_icon_drop_focus_waits_for_a_completed_native_transfer",
           "[fp3d][container_icon_drop]" )
{
    using namespace fp3d_inventory;
    clear_avatar();
    clear_map();
    set_time_to_day();
    auto &here = get_map();
    auto &you = get_avatar();
    const tripoint_bub_ms feet( 62, 60, 0 );
    const auto destination = feet + tripoint_rel_ms::north;
    here.furn_set( destination, furn_str_id( "f_locker" ) );
    you.setpos( here, feet );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    const bool live = GENERATE( false, true );
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    const on_out_of_scope restore( [&] { tracker.set_continuous_projection( previous ); } );
    tracker.set_continuous_projection( live );

    item backpack( itype_id( "backpack" ) );
    REQUIRE( backpack.put_in( item( itype_id( "9mm" ), calendar::turn, 4 ),
                              pocket_type::CONTAINER ).success() );
    REQUIRE( you.wear_item( backpack, false ) );
    const auto view = capture( you, here, std::nullopt, true );
    const auto ammo = std::find_if( view.entries.begin(), view.entries.end(), []( const auto &entry ) {
        return entry.location && entry.location->typeId() == itype_id( "9mm" );
    } );
    REQUIRE( ammo != view.entries.end() );
    auto stack = ammo->location;
    REQUIRE( stack.has_parent() );
    REQUIRE( stack.held_by( you ) );
    const pickup_source_key target{ here.get_abs( destination ), false };
    const auto group = pickup_source_group( view, target );
    REQUIRE( group );
    CHECK( view.groups[*group].entries.empty() );

    operation move;
    move.kind = operation_kind::place;
    move.destination_tile = target.first;
    move.strict_destination = true;
    move.items.emplace_back( stack, 1 );
    move.pickup_focus = std::make_shared<placement_receipt>(
                           placement_receipt{ target, pickup_site( here, destination, false ) } );
    REQUIRE( execute( move, you, here ) );
    CHECK_FALSE( move.pickup_focus->focus( here, view ) );

    bool success = false;
    SECTION( "moving from inside the worn backpack opens the exact destination" ) {
        success = true;
    }
    SECTION( "cancel before any transfer" ) {
        you.cancel_activity();
    }
    SECTION( "capacity rejection does not focus the container" ) {
        const int volume = units::to_milliliter( here.max_volume( destination ) );
        const auto filled = here.add_item_or_charges_ret_loc( destination,
                            item( itype_id( "test_solid_1ml" ), calendar::turn, volume ), false );
        REQUIRE( filled );
        REQUIRE( here.free_volume( destination ) == 0_ml );
    }
    SECTION( "replacing even the same fixture before transfer invalidates its identity" ) {
        here.furn_set( destination, furn_str_id( "f_null" ) );
        here.furn_set( destination, furn_str_id( "f_locker" ) );
    }
    process_activity( you );
    const auto after = capture( you, here, std::nullopt, true );
    const auto focus = move.pickup_focus->focus( here, after );
    CHECK( focus.has_value() == success );
    REQUIRE( stack );
    CHECK( stack->charges == ( success ? 3 : 4 ) );
    CHECK( here.i_at( feet ).empty() );
    if( success ) {
        REQUIRE( focus );
        CHECK( *focus == target );
        REQUIRE( here.i_at( destination ).size() == 1 );
        CHECK( here.i_at( destination ).begin()->charges == 1 );
    }
}

TEST_CASE( "guest_backpack_icon_drop_restores_only_the_matching_confirmed_source",
           "[fp3d][container_icon_drop]" )
{
    using namespace fp3d_inventory;
    using namespace fp3d_multiplayer;
    clear_avatar();
    clear_map();
    set_time_to_day();
    auto &here = get_map();
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    const on_out_of_scope restore( [&] { tracker.set_continuous_projection( previous ); } );
    tracker.set_continuous_projection( true );
    const tripoint_bub_ms feet( 62, 60, 0 );
    const auto selected = feet + tripoint_rel_ms::west;
    const auto destination = feet + tripoint_rel_ms::north;
    here.furn_set( selected, furn_str_id( "f_locker" ) );
    here.furn_set( destination, furn_str_id( "f_locker" ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 98141 ) );
    guest.setpos( here, feet );
    item backpack( itype_id( "backpack" ) );
    backpack.realtime_item_id = 98142;
    item rounds( itype_id( "9mm" ), calendar::turn, 4 );
    rounds.realtime_item_id = 98143;
    REQUIRE( backpack.put_in( rounds, pocket_type::CONTAINER ).success() );
    REQUIRE( guest.wear_item( backpack, false ) );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    inventory_session server;
    inventory_snapshot before;
    REQUIRE( before.read( server.handle( guest, here, "open" ) ) );
    const pickup_source_key old{ here.get_abs( selected ), false };
    const pickup_source_key target{ here.get_abs( destination ), false };
    before.selected_source = old;
    before.near_search = "remember my filter";
    const auto target_group = pickup_source_group( before.view, target );
    REQUIRE( target_group );
    CHECK( before.view.groups[*target_group].entries.empty() );
    const auto row = std::find_if( before.details.begin(), before.details.end(), []( const auto &detail ) {
        return detail.id == 98143;
    } );
    REQUIRE( row != before.details.end() );
    const auto from = row - before.details.begin();
    CHECK_FALSE( before.view.entries[from].equipped );
    CHECK_FALSE( before.view.entries[from].nearby );
    const auto offer = std::find_if( before.placements.begin(), before.placements.end(),
    [&]( const auto &tile ) { return tile.position == target.first && !tile.cargo; } );
    REQUIRE( offer != before.placements.end() );
    before.request( from, "place", offer - before.placements.begin(), 1, {}, -1, 0, true );
    REQUIRE_FALSE( before.pending.empty() );
    REQUIRE( before.requested_source == target );

    bool moved = false;
    bool switched = false;
    SECTION( "positive response changes the right-hand source" ) {
        moved = true;
        switched = true;
    }
    SECTION( "full container leaves the old source and the backpack stack alone" ) {
        const auto filled = here.add_item_or_charges_ret_loc( destination, item( itype_id( "test_solid_1ml" ),
                            calendar::turn, units::to_milliliter( here.max_volume( destination ) ) ), false );
        REQUIRE( filled );
        REQUIRE( here.free_volume( destination ) == 0_ml );
    }
    SECTION( "manual selection after dropping cancels the pending auto-focus" ) {
        before.requested_source.reset();
        moved = true;
    }
    SECTION( "the removed fixture is never replaced by a ground-pile target" ) {
        here.furn_set( destination, furn_str_id( "f_null" ) );
    }
    server.next_request = {};
    inventory_snapshot reply;
    REQUIRE( reply.read( server.handle( guest, here, before.pending ) ) );
    CHECK( reply.completed_source.has_value() == moved );
    std::reverse( reply.view.groups.begin(), reply.view.groups.end() );
    CHECK( reply.inherit_pickup_view( before ) == switched );
    CHECK( reply.selected_source == ( switched ? target : old ) );
    CHECK( reply.near_search == "remember my filter" );
    CHECK( guest.charges_of( itype_id( "9mm" ) ) == ( moved ? 3 : 4 ) );
    CHECK( here.i_at( feet ).empty() );
    if( switched ) {
        const auto updated = pickup_source_group( reply.view, target );
        REQUIRE( updated );
        CHECK_FALSE( reply.view.groups[*updated].entries.empty() );
    }
}

TEST_CASE( "guest_item_container_drop_respects_quantity_and_explicit_pocket",
           "[fp3d][guest_item_drop]" )
{
    using namespace fp3d_multiplayer;
    clear_avatar();
    clear_map();
    set_time_to_day();
    auto &here = get_map();
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    const on_out_of_scope restore( [&] { tracker.set_continuous_projection( previous ); } );
    tracker.set_continuous_projection( true );
    const tripoint_bub_ms feet( 62, 60, 0 );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setpos( here, feet );

    const itype_id solid( "test_solid_1ml" );
    auto first = here.add_item_or_charges_ret_loc( feet + point::west,
                       item( solid, calendar::turn, 7 ) );
    auto second = here.add_item_or_charges_ret_loc( feet + point::east,
                        item( solid, calendar::turn, 5 ) );
    REQUIRE( first );
    REQUIRE( second );
    first->realtime_item_id = 98131;
    second->realtime_item_id = 98132;
    item can( itype_id( "test_watertight_open_sealed_multipocket_container_2x250ml" ) );
    can.realtime_item_id = 98133;
    const bool held = GENERATE( false, true );
    item_location destination;
    if( held ) {
        guest.set_wielded_item( can );
        destination = guest.get_wielded_item();
    } else {
        destination = here.add_item_or_charges_ret_loc( feet + point::north, can );
    }
    REQUIRE( destination );
    const auto pockets = destination->get_all_contained_pockets();
    REQUIRE( pockets.size() == 2 );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    inventory_session server;
    inventory_snapshot snapshot;
    REQUIRE( snapshot.read( server.handle( guest, here, "open" ) ) );

    const auto row_for = [&]( std::uint64_t id ) {
        const auto row = std::find_if( snapshot.details.begin(), snapshot.details.end(),
        [&]( const auto &entry ) { return entry.id == id; } );
        REQUIRE( row != snapshot.details.end() );
        return static_cast<size_t>( row - snapshot.details.begin() );
    };
    const auto src = row_for( first->realtime_item_id );
    const auto other = row_for( second->realtime_item_id );
    const auto target = static_cast<int>( row_for( destination->realtime_item_id ) );
    int count = 0;
    int first_left = 0;
    int second_left = 5;
    int prior_fill = 0;
    SECTION( "normal drag moves one charge" ) {
        snapshot.request( src, "insert", target, 1, { src }, -1, 1 );
        count = 1;
        first_left = 6;
    }
    SECTION( "Shift drag moves the entire stack" ) {
        snapshot.request( src, "insert", target, 1, { src }, -1, 7 );
        count = 7;
    }
    SECTION( "multi-select moves both stacks" ) {
        snapshot.request( src, "insert", target, 1, { src, other } );
        count = 12;
        second_left = 0;
    }
    SECTION( "a nearly full pocket accepts only what fits and never overflows to its sibling" ) {
        REQUIRE( pockets[1]->insert_item( item( solid, calendar::turn, 249 ) ).success() );
        snapshot.request( src, "insert", target, 1, { src }, -1, 7 );
        count = 1;
        first_left = 6;
        prior_fill = 249;
    }
    SECTION( "a stale source stack is not moved by its old row number" ) {
        snapshot.request( src, "insert", target, 1, { src }, -1, 7 );
        first->charges = 6;
        first_left = 6;
    }
    REQUIRE_FALSE( snapshot.pending.empty() );
    server.next_request = {};
    inventory_snapshot reply;
    REQUIRE( reply.read( server.handle( guest, here, snapshot.pending ) ) );
    INFO( reply.feedback );
    CHECK( reply.feedback.empty() == ( count && !prior_fill ) );
    CHECK( ( first ? first->charges : 0 ) == first_left );
    CHECK( ( second ? second->charges : 0 ) == second_left );
    CHECK( pockets[0]->empty() );
    CHECK( ( pockets[1]->empty() ? 0 : pockets[1]->front().charges ) == prior_fill + count );
    CHECK_FALSE( guest.activity );
}

TEST_CASE( "guest_liquid_drag_offer_binds_the_explicit_destination_pocket",
           "[fp3d][guest_item_drop]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    const on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    const tripoint_bub_ms feet( 62, 60, 0 );
    host.setpos( here, feet + point::west );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81994 ) );
    guest.setpos( here, feet );
    const itype_id liquid( "test_liquid_1ml" );
    item jug( itype_id( "jug_plastic" ) );
    REQUIRE( jug.put_in( item( liquid, calendar::turn, 8 ), pocket_type::CONTAINER ).success() );
    guest.set_wielded_item( jug );
    auto source = pour_source( guest.get_wielded_item() );
    REQUIRE( source );
    source->realtime_item_id = 98141;

    item can( itype_id( "test_watertight_open_sealed_multipocket_container_2x250ml" ) );
    can.realtime_item_id = 98142;
    auto destination = here.add_item_or_charges_ret_loc( feet + point::east, can );
    REQUIRE( destination );
    const auto pockets = destination->get_all_contained_pockets();
    REQUIRE( pockets.size() == 2 );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const on_out_of_scope leave( [&] { sim.detach_guest( remote ); } );
    inventory_session server;
    inventory_snapshot snapshot;
    REQUIRE( snapshot.read( server.handle( guest, here, "open" ) ) );
    const auto row_for = [&]( std::uint64_t id ) {
        const auto row = std::find_if( snapshot.details.begin(), snapshot.details.end(),
        [&]( const auto &entry ) { return entry.id == id; } );
        REQUIRE( row != snapshot.details.end() );
        return static_cast<size_t>( row - snapshot.details.begin() );
    };
    const auto src = row_for( source->realtime_item_id );
    const auto dst = static_cast<int>( row_for( destination->realtime_item_id ) );
    CHECK_FALSE( snapshot.pour_offer( src, dst, -1 ) );
    const auto a = snapshot.pour_offer( src, dst, 0 );
    const auto b = snapshot.pour_offer( src, dst, 1 );
    REQUIRE( a );
    REQUIRE( b );
    CHECK( a != b );
    CHECK( snapshot.details[src].fill_targets[*b].second.amount >= 3 );
    snapshot.request( src, "pour", static_cast<int>( *b ), 3 );
    REQUIRE_FALSE( snapshot.pending.empty() );
    bool valid = true;
    SECTION( "specified quantity reaches only the explicit pocket" ) {
    }
    SECTION( "a seal change after selection rejects the old offer" ) {
        REQUIRE( pockets[1]->insert_item( item( liquid, calendar::turn, 1 ) ).success() );
        REQUIRE( pockets[1]->seal() );
        valid = false;
    }
    server.next_request = {};
    inventory_snapshot reply;
    REQUIRE( reply.read( server.handle( guest, here, snapshot.pending ) ) );
    if( valid ) {
        REQUIRE( is_container_pour( guest.activity ) );
        for( int i = 0; i < 41 && guest.activity; ++i ) {
            sim.step( 50ms, {} );
        }
        CHECK_FALSE( guest.activity );
        REQUIRE_FALSE( pockets[1]->empty() );
        CHECK( pockets[1]->front().charges == 3 );
    } else {
        CHECK_FALSE( guest.activity );
        CHECK_FALSE( reply.feedback.empty() );
        CHECK( pockets[1]->front().charges == 1 );
    }
    CHECK( pockets[0]->empty() );
    REQUIRE( source );
    CHECK( source->charges == ( valid ? 5 : 8 ) );
}

TEST_CASE( "live_liquid_menu_keeps_ground_separate_from_storage",
           "[fp3d][inventory][realtime_native]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    auto &you = get_avatar();
    auto &here = get_map();
    const tripoint_bub_ms origin( 65, 65, 0 );
    const auto keg = origin + tripoint_rel_ms::east;
    const auto west = origin + tripoint_rel_ms::west;
    you.setpos( here, origin );
    here.furn_set( keg, furn_str_id( "f_wood_keg" ) );
    here.furn_set( west, furn_str_id( "f_crate_c" ) );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    here.build_map_cache( 0, true );
    item full( itype_id( "jug_plastic" ) );
    REQUIRE( full.put_in( item( itype_id( "water_clean" ), calendar::turn, 8 ),
                          pocket_type::CONTAINER ).success() );
    const bool nearby = GENERATE( true, false );
    item_location jug;
    if( nearby ) {
        jug = here.add_item_or_charges_ret_loc( origin, full );
    } else {
        you.set_wielded_item( full );
        jug = you.get_wielded_item();
    }
    REQUIRE( jug );
    const auto source = pour_source( jug );
    REQUIRE( source );
    const auto view = fp3d_inventory::capture( you, here, here.get_abs( origin ), true );
    std::vector<std::pair<std::string, liquid_pour>> containers;
    std::vector<std::pair<std::string, liquid_pour>> ground;
    fp3d_inventory::append_map_pours( you, here, {}, jug, containers, ground );
    CHECK( containers.empty() );
    CHECK( ground.empty() );
    fp3d_inventory::append_map_pours( you, here, view, jug, containers, ground );
    REQUIRE( containers.size() == 1 );
    CHECK( containers.front().second.map_target == here.get_abs( keg ) );
    CHECK( containers.front().second.source == source );
    bool feet = false;
    for( const auto &row : ground ) {
        REQUIRE( row.second.map_target );
        CHECK( *row.second.map_target != here.get_abs( west ) );
        CHECK( *row.second.map_target != here.get_abs( keg ) );
        CHECK( row.second.source == source );
        feet |= *row.second.map_target == here.get_abs( origin );
    }
    CHECK( feet );
    here.furn_set( keg, furn_str_id( "f_null" ) );
    if( GENERATE( true, false ) ) {
        here.furn_set( keg, furn_str_id( "f_wood_keg" ) );
    }
    CHECK_FALSE( start_liquid_pour( you, containers.front().second ) );
    CHECK( source->charges == 8 );
}

TEST_CASE( "realtime_attire_uses_native_cost_and_preserves_rejected_sources",
           "[fp3d][inventory][realtime_native]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    auto &you = get_avatar();
    auto &here = get_map();
    const tripoint_bub_ms origin( 65, 65, 0 );
    const tripoint_bub_ms nearby = origin + tripoint_rel_ms::east;
    const tripoint_bub_ms distant = origin + tripoint_rel_ms( 3, 0, 0 );
    const itype_id backpack( "backpack" );
    you.setpos( here, origin );
    you.set_moves( 125 );
    here.build_map_cache( origin.z(), true );
    constexpr player_id player{ 1 };
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player, 1440 );
    local_transport transport;
    game_session session( authority, transport );
    const auto add = [&]( tripoint_bub_ms at, const itype_id &type ) {
        item &placed = here.add_item_or_charges( at, item( type ) );
        return item_location( map_cursor( at ), &placed );
    };
    item_location coat = add( nearby, backpack );
    item_location rock = add( nearby, itype_id( "rock" ) );
    item_location unreachable = add( distant, backpack );
    fp3d_inventory::operation wear;
    wear.kind = fp3d_inventory::operation_kind::wear;
    wear.items.emplace_back( unreachable, 1 );
    CHECK_FALSE( fp3d_inventory::change_realtime_attire( wear, you, here ).empty() );
    CHECK( unreachable );
    wear.items = { { rock, 1 } };
    CHECK_FALSE( fp3d_inventory::change_realtime_attire( wear, you, here ).empty() );
    REQUIRE( rock );
    CHECK( rock.pos_bub( here ) == nearby );
    CHECK( you.get_moves() == 125 );

    wear.items = { { coat, 1 } };
    authority.stage_local_interaction( 1, [&]( avatar & actor, map & world ) {
        CHECK( fp3d_inventory::change_realtime_attire( wear, actor, world ).empty() );
    }, true );
    player_command apply;
    apply.sequence = 1;
    apply.local_interaction = true;
    REQUIRE( session.submit( player, apply ) );
    session.step( 50ms );
    CHECK_FALSE( coat );
    CHECK( you.amount_worn( backpack ) == 1 );
    CHECK( you.get_moves() == 125 );
    CHECK_FALSE( authority.can_start_interaction() );
    const auto credit = authority.checkpoint().activity_move_credit;
    CHECK( credit < 0 );
    const auto before_work = authority.time().action_time;
    session.step( 50ms );
    const auto elapsed_work = work_clock::elapsed( before_work, authority.time().action_time );
    CHECK( authority.checkpoint().activity_move_credit ==
           std::min<std::int64_t>( 0, credit + you.get_speed() * elapsed_work.count() ) );

    for( int elapsed_steps = 0; elapsed_steps < 300 && !authority.can_start_interaction();
         ++elapsed_steps ) {
        session.step( 50ms );
    }
    REQUIRE( authority.can_start_interaction() );
    const auto possessions = you.top_items_loc();
    const auto worn = std::find_if( possessions.begin(), possessions.end(), [&]( const auto &loc ) {
        return loc && loc->typeId() == backpack && you.is_worn( *loc );
    } );
    REQUIRE( worn != possessions.end() );
    fp3d_inventory::operation takeoff;
    takeoff.kind = fp3d_inventory::operation_kind::takeoff;
    takeoff.items.emplace_back( *worn, 1 );
    CHECK( fp3d_inventory::change_realtime_attire( takeoff, you, here ).empty() );
    CHECK( you.amount_worn( backpack ) == 0 );
    CHECK( you.has_amount( backpack, 1 ) );
}

TEST_CASE( "realtime_unload_one_stack_keeps_the_original_selection_until_completion",
           "[fp3d][inventory][unload_stack][realtime_native]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms start( 65, 65, 0 );
    const auto site = start + point::east;
    you.setpos( here, start );
    REQUIRE( you.wear_item( item( itype_id( "backpack" ) ), false ) );
    // Choose a portion with enough volume for a real mid-action checkpoint.
    constexpr int stock = 4000;
    constexpr int take = 2300;
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    here.build_map_cache( 0, true );
    const itype_id solid( "test_solid_1ml" );
    const itype_id rock( "rock" );
    auto bag = here.add_item_or_charges_ret_loc( site, item( itype_id( "backpack" ) ) );
    REQUIRE( bag );
    auto pockets = bag->get_all_contained_pockets();
    REQUIRE_FALSE( pockets.empty() );
    item_pocket &pocket = *pockets.front();
    REQUIRE( pocket.insert_item( item( solid, calendar::turn, stock ) ).success() );
    REQUIRE( pocket.insert_item( item( rock ) ).success() );
    const auto menu = plan_container_unload( you, bag );
    REQUIRE( menu );
    REQUIRE( menu->counts.size() == 2 );
    const size_t row = menu->types[1] == solid.str() ? 0 : 1;
    REQUIRE( menu->counts[row] == stock );
    CHECK_FALSE( menu->for_stack( row, 0 ) );
    CHECK_FALSE( menu->for_stack( row, -1 ) );
    CHECK_FALSE( menu->for_stack( row, stock + 1 ) );
    CHECK_FALSE( menu->for_stack( 2, 1 ) );
    CHECK_FALSE( menu->for_stack( 1 - row, 2 ) );
    const auto request = menu->for_stack( row, take );
    REQUIRE( request );
    REQUIRE( request->targets.size() == 2 );
    CHECK_FALSE( request->for_pocket( 1 ) );
    auto original = request->targets[1];
    const auto other = menu->targets[2 - row];
    REQUIRE( original );
    REQUIRE( other );
    REQUIRE( other->typeId() == rock );
    SECTION( "taking a non-charge item ignores a change to a sibling" ) {
        const auto single = menu->for_stack( 1 - row, 1 );
        REQUIRE( single );
        --original->charges;
        REQUIRE( start_container_unload( you, *single ) );
        for( int tick = 0; tick < 100 && you.activity; ++tick ) {
            authority.step( 50ms, {} );
        }
        CHECK_FALSE( you.activity );
        CHECK_FALSE( other );
        CHECK( you.amount_of( rock ) == 1 );
        REQUIRE( original );
        CHECK( original->charges == stock - 1 );
    }
    SECTION( "an oversize request or changed count cannot start" ) {
        auto stale = *request;
        stale.requested = stock + 1;
        CHECK_FALSE( start_container_unload( you, stale ) );
        --original->charges;
        CHECK_FALSE( start_container_unload( you, *request ) );
        CHECK_FALSE( you.activity );
    }
    const auto begin_split = [&] {
        REQUIRE( start_container_unload( you, *request ) );
        CHECK( you.activity.moves_total == you.item_handling_cost( item( solid, calendar::turn, take ) ) );
        const auto duration = authority.estimated_activity_time();
        REQUIRE( duration );
        CAPTURE( duration->count(), you.activity.moves_total );
        REQUIRE( *duration > 50ms );
        authority.step( 50ms, {} );
        REQUIRE( you.activity );
        REQUIRE( original );
        CHECK( original->count() == stock );
        CHECK( you.charges_of( solid ) == 0 );
        REQUIRE( original->realtime_item_id != 0 );
        return *duration;
    };
    const auto check_stopped = [&] {
        CHECK_FALSE( you.activity );
        REQUIRE( original );
        CHECK( original->count() == stock );
        CHECK( you.charges_of( solid ) == 0 );
        REQUIRE( other );
    };
    SECTION( "cancel does not split the stack" ) {
        begin_split();
        you.cancel_activity();
        authority.step( 50ms, {} );
        check_stopped();
    }
    SECTION( "the selected pocket becomes protected" ) {
        begin_split();
        pocket.settings.set_unloadable( false );
        authority.step( 50ms, {} );
        check_stopped();
    }
    SECTION( "the selected stack is replaced with an identical item" ) {
        begin_split();
        original.remove_item();
        REQUIRE( pocket.insert_item( item( solid, calendar::turn, stock ) ).success() );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( you.charges_of( solid ) == 0 );
        CHECK( pocket.size() == 2 );
    }
    SECTION( "a saved partial selection splits once, retaining the source identity" ) {
        const auto duration = begin_split();
        const auto identity = original->realtime_item_id;
        std::ostringstream saved;
        {
            JsonOut out( saved );
            you.activity.serialize( out );
        }
        player_activity restored;
        restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
        REQUIRE( valid_container_unload( you, restored ) );
        CHECK( restored.position == take );
        restored.position = stock + 1;
        CHECK_FALSE( valid_container_unload( you, restored ) );
        restored.position = take;
        you.activity = std::move( restored );
        for( auto elapsed = 50ms; elapsed < duration; elapsed += 50ms ) {
            REQUIRE( you.activity );
            authority.step( 50ms, {} );
        }
        CHECK_FALSE( you.activity );
        REQUIRE( original );
        CHECK( original->count() == stock - take );
        CHECK( original->realtime_item_id == identity );
        CHECK( you.charges_of( solid ) == take );
        REQUIRE( other );
        CHECK( you.amount_of( rock ) == 0 );
        authority.step( 50ms, {} );
        CHECK( original->count() == stock - take );
        CHECK( you.charges_of( solid ) == take );
    }
}

TEST_CASE( "realtime_unload_small_portion_uses_one_tick_without_opening_other_pockets",
           "[fp3d][inventory][unload_stack][realtime_native]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms start( 65, 65, 0 );
    you.setpos( here, start );
    REQUIRE( you.wear_item( item( itype_id( "backpack" ) ), false ) );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    here.build_map_cache( 0, true );
    const itype_id solid( "test_solid_1ml" );
    auto bag = here.add_item_or_charges_ret_loc( start + point::east,
               item( itype_id( "test_watertight_open_sealed_multipocket_container_2x250ml" ) ) );
    REQUIRE( bag );
    const auto pockets = bag->get_all_contained_pockets();
    REQUIRE( pockets.size() == 2 );
    REQUIRE( pockets[0]->insert_item( item( itype_id( "water_clean" ), calendar::turn, 1 ) ).success() );
    REQUIRE( pockets[0]->seal() );
    REQUIRE( pockets[1]->insert_item( item( solid, calendar::turn, 9 ) ).success() );
    const auto menu = plan_container_unload( you, bag );
    REQUIRE( menu );
    REQUIRE( menu->counts.size() == 1 );
    const auto choice = menu->for_stack( 0, 4 );
    REQUIRE( choice );
    REQUIRE( choice->pocket == 2 );
    REQUIRE( start_container_unload( you, *choice ) );
    const bool seal = GENERATE( false, true );
    if( seal ) {
        REQUIRE( pockets[1]->seal() );
    }
    authority.step( 50ms, {} );
    CHECK_FALSE( you.activity );
    REQUIRE( bag );
    REQUIRE( pockets[0]->sealed() );
    CHECK( pockets[0]->front().count() == 1 );
    REQUIRE_FALSE( pockets[1]->empty() );
    CHECK( pockets[1]->sealed() == seal );
    CHECK( pockets[1]->front().count() == ( seal ? 9 : 5 ) );
    CHECK( you.charges_of( solid ) == ( seal ? 0 : 4 ) );
}

TEST_CASE( "realtime_unload_from_carried_bottle_keeps_two_distinct_stacks",
           "[fp3d][inventory][unload_stack][realtime_native]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    REQUIRE( you.wear_item( item( itype_id( "backpack" ) ), false ) );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    here.build_map_cache( 0, true );
    const itype_id solid( "test_solid_1ml" );
    item_location bottle = you.i_add( item( itype_id( "bottle_plastic" ) ) );
    REQUIRE( bottle );
    REQUIRE( bottle.has_parent() );
    REQUIRE( bottle->put_in( item( solid, calendar::turn, 12 ), pocket_type::CONTAINER ).success() );
    const auto menu = plan_container_unload( you, bottle );
    REQUIRE( menu );
    const int amount = GENERATE( 3, 12 );
    const auto choice = menu->for_stack( 0, amount );
    REQUIRE( choice );
    REQUIRE( start_container_unload( you, *choice ) );
    authority.step( 50ms, {} );
    REQUIRE_FALSE( you.activity );
    REQUIRE( bottle );
    int inside = 0;
    int outside = 0;
    for( const item_location &loc : you.all_items_loc() ) {
        if( loc && loc->typeId() == solid ) {
            if( loc.has_parent() && loc.parent_item() == bottle ) {
                inside += loc->count();
            } else {
                outside += loc->count();
            }
        }
    }
    CHECK( inside == 12 - amount );
    CHECK( outside == amount );
    CHECK( here.i_at( you.pos_bub( here ) ).empty() );
}

TEST_CASE( "realtime_unload_requires_a_destination_before_consuming_the_source",
           "[fp3d][inventory][unload_stow]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms at( 65, 65, 0 );
    you.setpos( here, at );
    const itype_id solid( "test_solid_1ml" );
    const int amount = GENERATE( 3, 12 );
    CAPTURE( amount );
    item bag( itype_id( "backpack" ) );
    REQUIRE( bag.put_in( item( solid, calendar::turn, 12 ), pocket_type::CONTAINER ).success() );
    on_out_of_scope cleanup( [] { clear_vehicles(); } );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    const auto begin = [&]( const item_location &source ) {
        here.build_map_cache( 0, true );
        const auto menu = plan_container_unload( you, source );
        REQUIRE( menu );
        const auto choice = amount == 12 ? menu : menu->for_stack( 0, amount );
        REQUIRE( choice );
        REQUIRE( start_container_unload( you, *choice ) );
        return choice->targets[1];
    };
    const auto finish = [&]( const item_location &original, int removed ) {
        for( int tick = 0; tick < 5 && you.activity; ++tick ) {
            authority.step( 50ms, {} );
        }
        REQUIRE_FALSE( you.activity );
        if( removed == 12 ) {
            CHECK_FALSE( original );
        } else {
            REQUIRE( original );
            CHECK( original->count() == 12 - removed );
        }
    };
    SECTION( "nearby contents reach the floor only when the tile accepts them" ) {
        const bool reject = GENERATE( false, true );
        CAPTURE( reject );
        auto source = here.add_item_or_charges_ret_loc( at + point::east, bag );
        REQUIRE( source );
        auto original = begin( source );
        if( reject ) {
            original->set_flag( flag_NO_DROP );
        }
        finish( original, reject ? 0 : amount );
        REQUIRE( here.i_at( at ).size() == ( reject ? 0u : 1u ) );
        if( !reject ) {
            CHECK( here.i_at( at ).begin()->count() == amount );
        }
        CHECK( you.charges_of( solid ) == 0 );
    }
    SECTION( "a moving passenger uses onboard storage or retains the stack" ) {
        const bool has_storage = GENERATE( false, true );
        CAPTURE( has_storage );
        auto *car = here.add_vehicle( vproto_id( "none" ), at, 0_degrees, 0, 0, false );
        REQUIRE( car );
        REQUIRE( car->install_part( here, point_rel_ms::zero, vpart_id( "frame" ) ) >= 0 );
        const int part = car->install_part( here, point_rel_ms::zero,
                                           vpart_id( has_storage ? "trunk" : "aisle" ) );
        REQUIRE( part >= 0 );
        here.rebuild_vehicle_level_caches();
        here.board_vehicle( at, &you );
        REQUIRE( you.in_vehicle );
        you.set_wielded_item( bag );
        car->velocity = 100;
        auto original = begin( you.get_wielded_item() );
        finish( original, has_storage ? amount : 0 );
        REQUIRE( here.i_at( at ).empty() );
        REQUIRE( here.i_at( you.pos_bub( here ) ).empty() );
        auto cargo = car->get_items( car->part( part ) );
        REQUIRE( cargo.size() == ( has_storage ? 1u : 0u ) );
        if( has_storage ) {
            CHECK( cargo.begin()->count() == amount );
        }
    }
    SECTION( "a newly tracked cargo source is rechecked before transfer" ) {
        const bool lock = GENERATE( false, true );
        CAPTURE( lock );
        auto *car = here.add_vehicle( vproto_id( "none" ), at + point::east, 0_degrees, 0, 0, false );
        REQUIRE( car );
        REQUIRE( car->install_part( here, point_rel_ms::zero, vpart_id( "frame" ) ) >= 0 );
        const int part = car->install_part( here, point_rel_ms::zero, vpart_id( "trunk" ) );
        REQUIRE( part >= 0 );
        here.rebuild_vehicle_level_caches();
        // The vehicle entered the bubble after the session started. Give the
        // authority its usual registration tick before opening the menu.
        authority.step( 50ms, {} );
        REQUIRE( car->realtime_entity_id != 0 );
        const auto stored = car->add_item( here, car->part( part ), bag );
        REQUIRE( stored );
        item_location source( vehicle_cursor( *car, part ), &**stored );
        auto original = begin( source );
        REQUIRE( car->part( part ).realtime_part_id != 0 );
        const auto before = car->total_mass( here );
        car->is_locked = lock;
        CHECK( plan_container_unload( you, source ).has_value() == !lock );
        finish( original, lock ? 0 : amount );
        CHECK( here.i_at( at ).empty() == lock );
        CHECK( car->total_mass( here ) == before - item( solid, calendar::turn, lock ? 0 : amount ).weight() );
    }
}

TEST_CASE( "realtime_inventory_seals_keep_pocket_numbers_and_cargo_contents",
           "[fp3d][inventory][realtime_single_work]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    auto &you = get_avatar();
    auto &here = get_map();
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    tracker.set_continuous_projection( true );
    on_out_of_scope restore( [&] {
        clear_vehicles();
        tracker.set_continuous_projection( previous );
    } );
    const tripoint_bub_ms origin( 65, 65, 0 );
    you.setpos( here, origin );
    const auto tile = origin + tripoint_rel_ms::east;
    item can( itype_id( "test_watertight_open_sealed_multipocket_container_2x250ml" ) );
    const auto pockets = can.get_all_contained_pockets();
    REQUIRE( pockets.size() == 2 );
    const item sample( itype_id( "test_solid_1ml" ) );
    REQUIRE( pockets[0]->insert_item( sample ).success() );
    REQUIRE( pockets[0]->seal() );
    REQUIRE( pockets[1]->insert_item( sample ).success() );
    REQUIRE( realtime::would_spill_on_stow( can ) );
    SECTION( "hidden pocket one does not rename pocket two" ) {
        auto nearby = here.add_item_or_charges_ret_loc( tile, can );
        REQUIRE( nearby );
        here.build_map_cache( 0, true );
        here.update_visibility_cache( 0 );
        const auto view = fp3d_inventory::capture( you, here, here.get_abs( tile ), true );
        int visible = 0;
        for( const auto &group : view.groups ) {
            if( group.container == nearby ) {
                ++visible;
                CHECK( group.pocket_index == 1 );
                CHECK( group.name.find( fp3d_ui::text( " / Pocket 2", " / 口袋 2" ) ) != std::string::npos );
                CHECK( group.entries.size() == 1 );
            }
        }
        CHECK( visible == 1 );
    }
    SECTION( "only a filled open pocket spills into the vehicle tile" ) {
        const bool emptied = GENERATE( true, false );
        if( emptied ) {
            pockets[1]->clear_items();
            CHECK_FALSE( realtime::would_spill_on_stow( can ) );
            tracker.set_continuous_projection( false );
            CHECK( realtime::would_spill_on_stow( can ) == can.is_bucket_nonempty() );
            tracker.set_continuous_projection( true );
        }
        auto *car = here.add_vehicle( vproto_id( "none" ), tile, 0_degrees, 0, 0, false );
        REQUIRE( car );
        REQUIRE( car->install_part( here, point_rel_ms::zero, vpart_id( "frame" ) ) >= 0 );
        const int trunk = car->install_part( here, point_rel_ms::zero, vpart_id( "trunk" ) );
        REQUIRE( trunk >= 0 );
        here.rebuild_vehicle_level_caches();
        REQUIRE( here.i_at( tile ).empty() );
        const auto stored = car->add_item( here, car->part( trunk ), can );
        REQUIRE( stored );
        const auto inside = ( **stored ).get_all_contained_pockets();
        REQUIRE( inside.size() == 2 );
        CHECK( inside[0]->sealed() );
        CHECK( inside[0]->size() == 1 );
        CHECK( inside[1]->empty() );
        CHECK( here.i_at( tile ).size() == ( emptied ? 0u : 1u ) );
    }
}

TEST_CASE( "fp3d_inventory_model_does_not_reveal_sealed_or_distant_items", "[fp3d][inventory]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    you.wear_item( item( itype_id( "backpack" ) ), false );
    const auto nearby = you.pos_bub( here ) + tripoint_rel_ms::north;
    here.add_item_or_charges( nearby, item( itype_id( "rock" ) ) );
    here.furn_set( nearby, furn_str_id( "f_crate_c" ) );
    here.add_item_or_charges( you.pos_bub( here ) + tripoint_rel_ms( 0, 3, 0 ),
                              item( itype_id( "hammer" ) ) );
    here.build_map_cache( you.posz() );
    here.update_visibility_cache( you.posz() );
    const auto before_time = calendar::turn;
    const auto before_rng = rng_get_engine();
    const auto model = fp3d_inventory::capture( you, here );
    CHECK_FALSE( std::any_of( model.entries.begin(), model.entries.end(), []( const auto & row ) {
        return row.nearby;
    } ) );
    CHECK( std::any_of( model.groups.begin(), model.groups.end(), []( const auto & group ) {
        return group.capacity_l > 0;
    } ) );
    CHECK( calendar::turn == before_time );
    CHECK( rng_get_engine() == before_rng );
    here.furn_set( nearby, furn_str_id( "f_null" ) );
    const auto opened = fp3d_inventory::capture( you, here );
    const auto object = std::find_if( opened.entries.begin(),
    opened.entries.end(), []( const auto & row ) {
        return row.nearby;
    } );
    REQUIRE( object != opened.entries.end() );
    CHECK( object->location->typeId() == itype_id( "rock" ) );
    fp3d_inventory::operation pickup;
    pickup.items.emplace_back( object->location, 1 );
    REQUIRE( fp3d_inventory::execute( pickup, you, here ) );
    REQUIRE( you.has_activity( activity_id( "ACT_PICKUP" ) ) );
    process_activity( you );
    CHECK( here.i_at( nearby ).empty() );
    CHECK( you.has_amount( itype_id( "rock" ), 1 ) );
    CHECK_FALSE( fp3d_inventory::execute( pickup, you, here ) ); // Stale source must not duplicate.
}

TEST_CASE( "fp3d_hotbar_wields_through_native_cost_and_preserves_slot_handle", "[fp3d][inventory]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    you.wear_item( item( itype_id( "backpack" ) ), false );
    const auto knife = you.i_add( item( itype_id( "knife_combat" ) ) );
    fp3d_inventory::clear_slots();
    fp3d_inventory::assign_slot( 0, knife );
    const auto action = fp3d_inventory::select_slot( 0, you );
    REQUIRE( action );
    const int before_moves = you.get_moves();
    REQUIRE( fp3d_inventory::execute( *action, you, here ) );
    REQUIRE( you.get_wielded_item() );
    CHECK( you.get_wielded_item()->typeId() == itype_id( "knife_combat" ) );
    CHECK( you.get_moves() < before_moves );
    const auto selected_again = fp3d_inventory::select_slot( 0, you );
    REQUIRE( selected_again );
    CHECK( selected_again->items.front().first == you.get_wielded_item() );
    fp3d_inventory::clear_slots();
    CHECK_FALSE( fp3d_inventory::select_slot( 1, you ) );
}

TEST_CASE( "fp3d_held_item_hud_follows_native_wield_independently_of_hotbar", "[fp3d][inventory]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    you.wear_item( item( itype_id( "backpack" ) ), false );
    fp3d_inventory::clear_slots();
    CHECK( fp3d_hud::capture( you ).held_item_icon.id.empty() );
    const auto knife = you.i_add( item( itype_id( "knife_combat" ) ) );
    fp3d_inventory::assign_slot( 0, knife );
    const auto first = fp3d_inventory::select_slot( 0, you );
    REQUIRE( first );
    REQUIRE( fp3d_inventory::execute( *first, you, here ) );
    const auto armed = fp3d_hud::capture( you );
    CHECK( armed.held_item_icon.id == "knife_combat" );
    REQUIRE( armed.hotbar_icons.size() == 8 );
    CHECK( armed.hotbar_icons[0].id == "knife_combat" );
    REQUIRE( you.i_add( you.remove_weapon() ) );
    CHECK( fp3d_hud::capture( you ).held_item_icon.id.empty() );
    const auto hammer = you.i_add( item( itype_id( "hammer" ) ) );
    fp3d_inventory::assign_slot( 1, hammer );
    const auto second = fp3d_inventory::select_slot( 1, you );
    REQUIRE( second );
    REQUIRE( fp3d_inventory::execute( *second, you, here ) );
    fp3d_inventory::clear_slots();
    const auto independent = fp3d_hud::capture( you );
    CHECK( independent.held_item_icon.id == "hammer" );
    CHECK( independent.hotbar_icons.size() == 8 );
    CHECK( independent.hotbar_icons[1].id.empty() );
}

TEST_CASE( "fp3d_hotbar_keeps_previous_item_slot_after_storing_wielded_item", "[fp3d][inventory]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    you.wear_item( item( itype_id( "backpack" ) ), false );
    const auto knife = you.i_add( item( itype_id( "knife_combat" ) ) );
    const auto hammer = you.i_add( item( itype_id( "hammer" ) ) );
    fp3d_inventory::clear_slots();
    fp3d_inventory::assign_slot( 0, knife );
    fp3d_inventory::assign_slot( 1, hammer );

    const auto first = fp3d_inventory::select_slot( 0, you );
    REQUIRE( first );
    REQUIRE( fp3d_inventory::execute( *first, you, here ) );
    REQUIRE( you.get_wielded_item()->typeId() == itype_id( "knife_combat" ) );

    const item stored_knife = you.remove_weapon();
    REQUIRE( you.i_add( stored_knife ) );
    const auto second = fp3d_inventory::select_slot( 1, you );
    REQUIRE( second );
    REQUIRE( fp3d_inventory::execute( *second, you, here ) );
    REQUIRE( you.get_wielded_item()->typeId() == itype_id( "hammer" ) );

    const auto icons = fp3d_inventory::slot_icons( you );
    REQUIRE( icons.size() == 8 );
    CHECK( icons[0].id == "knife_combat" );
    CHECK( icons[1].id == "hammer" );
    const auto previous = fp3d_inventory::select_slot( 0, you );
    REQUIRE( previous );
    CHECK( previous->items.front().first->typeId() == itype_id( "knife_combat" ) );
    fp3d_inventory::clear_slots();
}

TEST_CASE( "fp3d_hotbar_survives_avatar_save_reload", "[fp3d][inventory][hotbar_save]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    you.setpos( get_map(), tripoint_bub_ms( 65, 65, 0 ) );
    you.wear_item( item( itype_id( "backpack" ) ), false );
    fp3d_inventory::clear_slots();
    auto knife = you.i_add( item( itype_id( "knife_combat" ) ) );
    const auto hammer = you.i_add( item( itype_id( "hammer" ) ) );
    REQUIRE( knife );
    REQUIRE( hammer );
    knife->invlet = 'a';
    fp3d_inventory::assign_slot( 0, knife );
    fp3d_inventory::assign_slot( 1, hammer );
    // Another item of the same type must not steal the saved assignment.
    auto spare = you.i_add( item( itype_id( "knife_combat" ) ) );
    REQUIRE( spare );
    spare->invlet = 'b';
    REQUIRE( fp3d_inventory::select_slot( 1, you ) );

    SECTION( "wielded_item_and_nested_inventory_restore" ) {
        const auto action = fp3d_inventory::select_slot( 1, you );
        REQUIRE( action );
        REQUIRE( fp3d_inventory::execute( *action, you, get_map() ) );
    }
    SECTION( "stored_item_restores_after_switching" ) {
        const auto first = fp3d_inventory::select_slot( 0, you );
        REQUIRE( first );
        REQUIRE( fp3d_inventory::execute( *first, you, get_map() ) );
        const item stored = you.remove_weapon();
        REQUIRE( you.i_add( stored ) );
        const auto second = fp3d_inventory::select_slot( 1, you );
        REQUIRE( second );
        REQUIRE( fp3d_inventory::execute( *second, you, get_map() ) );
    }
    SECTION( "dropped_item_does_not_restore" ) {
        fp3d_inventory::operation drop;
        drop.kind = fp3d_inventory::operation_kind::drop;
        drop.items.emplace_back( knife, 1 );
        REQUIRE( fp3d_inventory::execute( drop, you, get_map() ) );
        process_activity( you );
        CHECK_FALSE( fp3d_inventory::select_slot( 0, you ) );
        REQUIRE( fp3d_inventory::select_slot( 1, you ) );
    }
    const bool first_assigned = fp3d_inventory::slot_icons( you )[0].id == "knife_combat";
    std::string saved_identity;
    if( first_assigned ) {
        const auto assigned = fp3d_inventory::select_slot( 0, you );
        REQUIRE( assigned );
        saved_identity = std::string( 1, assigned->items.front().first->invlet );
        REQUIRE( fp3d_inventory::select_slot( 1, you ) );
    }
    std::ostringstream saved;
    JsonOut json( saved );
    you.serialize( json );
    CHECK( saved.str().find( "\"fp3d_hotbar\"" ) != std::string::npos );
    fp3d_inventory::clear_slots();
    CHECK( fp3d_inventory::slot_icons( you )[0].id.empty() );
    const JsonObject saved_data = json_loader::from_string( saved.str() ).get_object();
    // Reuse the native avatar save while intentionally loading only its hotbar.
    saved_data.allow_omitted_members();
    fp3d_inventory::load_slots( you, saved_data );
    CHECK( fp3d_inventory::active_slot() == 1 );
    const auto icons = fp3d_inventory::slot_icons( you );
    REQUIRE( icons.size() == 8 );
    CHECK( icons[0].id == ( first_assigned ? "knife_combat" : "" ) );
    CHECK( icons[1].id == "hammer" );
    for( size_t i = 2; i < icons.size(); ++i ) {
        CHECK( icons[i].id.empty() );
    }
    if( first_assigned ) {
        const auto restored = fp3d_inventory::select_slot( 0, you );
        REQUIRE( restored );
        CHECK( std::string( 1, restored->items.front().first->invlet ) == saved_identity );
    }
    // Characters saved before hotbars existed start empty, never using another character's slots.
    fp3d_inventory::load_slots( you, json_loader::from_string( "{}" ).get_object() );
    CHECK( fp3d_inventory::active_slot() == 0 );
    for( const auto &icon : fp3d_inventory::slot_icons( you ) ) {
        CHECK( icon.id.empty() );
    }
    fp3d_inventory::clear_slots();
}

TEST_CASE( "realtime_targeted_pickup_keeps_the_selected_storage", "[fp3d][inventory][realtime]" )
{
    clear_avatar();
    clear_map();
    map &here = get_map();
    const tripoint_bub_ms p( 65, 64, 0 );
    here.ter_set( p, ter_str_id( "t_floor" ) );
    SECTION( "Changing contents is fine, replacing the furniture is not" ) {
        here.furn_set( p, furn_str_id( "f_bookcase" ) );
        REQUIRE( fp3d_inventory::storage_furniture( here, p ) );
        const fp3d_inventory::pickup_site site( here, p );
        REQUIRE( site.matches( here ) );
        here.add_item_or_charges( p, item( itype_id( "rock" ) ) );
        CHECK( site.matches( here ) );
        here.furn_set( p, furn_str_id( "f_locker" ) );
        CHECK_FALSE( site.matches( here ) );
        const fp3d_inventory::pickup_site locker( here, p );
        REQUIRE( locker.matches( here ) );
        here.furn_set( p, furn_str_id( "f_null" ) );
        CHECK_FALSE( locker.matches( here ) );
    }
    SECTION( "An identical backpack cannot inherit a pending interaction" ) {
        const itype_id bag( "backpack" );
        here.add_item_or_charges( p, item( bag ) );
        const fp3d_inventory::pickup_site original( here, p );
        REQUIRE( original.matches( here ) );
        here.i_clear( p );
        CHECK_FALSE( original.matches( here ) );
        here.add_item_or_charges( p, item( bag ) );
        CHECK_FALSE( original.matches( here ) );
        CHECK( fp3d_inventory::pickup_site( here, p ).matches( here ) );
    }
    SECTION( "E keeps the displayed container on a pile, even when another bag looks identical" ) {
        here.furn_set( p, furn_str_id( "f_null" ) );
        here.add_item_or_charges( p, item( itype_id( "rock" ) ) );
        const itype_id bag( "backpack" );
        here.add_item_or_charges( p, item( bag ) );
        REQUIRE( here.maptile_at( p ).get_uppermost_item().typeId() == bag );
        const fp3d_inventory::pickup_site original( here, p );
        REQUIRE( original.matches( here ) );
        here.add_item_or_charges( p, item( bag ) );
        CHECK_FALSE( original.matches( here ) );
        const fp3d_inventory::pickup_site current( here, p );
        CHECK( current.matches( here ) );
        here.i_clear( p );
        CHECK_FALSE( current.matches( here ) );
    }
    SECTION( "Ground, cargo and replacement cargo are distinct sources" ) {
        const fp3d_inventory::pickup_site ground( here, p );
        vehicle *cart = here.add_vehicle( vproto_id( "shopping_cart" ), p, 0_degrees, 100, 0 );
        REQUIRE( cart );
        REQUIRE_FALSE( ground.matches( here ) );
        const fp3d_inventory::pickup_site site( here, p );
        REQUIRE( site.matches( here ) );
        const auto cargo = here.veh_at( p ).cargo();
        REQUIRE( cargo );
        REQUIRE( cargo->part().realtime_part_id != 0 );
        cart->part( cargo->part_index() ).realtime_part_id = ++cart->realtime_last_part;
        CHECK_FALSE( site.matches( here ) );
        const fp3d_inventory::pickup_site replacement( here, p );
        REQUIRE( replacement.matches( here ) );
        here.destroy_vehicle( cart );
        CHECK_FALSE( replacement.matches( here ) );
    }
}

TEST_CASE( "realtime_cabin_pickup_follows_the_selected_bay",
           "[fp3d][inventory][realtime_vehicle]" )
{
    using namespace realtime;
    clear_avatar();
    clear_map();
    clear_vehicles();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    tracker.set_continuous_projection( true );
    on_out_of_scope cleanup( [&] {
        if( you.in_vehicle ) {
            here.unboard_passenger( you, you.pos_bub( here ) );
        }
        clear_vehicles();
        tracker.set_continuous_projection( previous );
    } );
    const tripoint_bub_ms origin( 65, 65, 0 );
    you.setpos( here, origin + tripoint_rel_ms::north );
    vehicle *car = here.add_vehicle( vproto_id( "none" ), origin, 0_degrees, 0, 0, false );
    REQUIRE( car );
    car->realtime_entity_id = 101;
    std::vector<int> parts;
    for( int x = 0; x < 3; ++x ) {
        const point_rel_ms mount( x, 0 );
        REQUIRE( car->install_part( here, mount, vpart_id( "frame" ) ) >= 0 );
        const int part = car->install_part( here, mount, vpart_id( x == 0 ? "seat" : "trunk" ) );
        REQUIRE( part >= 0 );
        parts.push_back( part );
    }
    const int bay = parts[1];
    const auto tile = car->bub_part_pos( here, bay );
    const auto original = here.get_abs( tile );
    here.rebuild_vehicle_level_caches();
    here.board_vehicle( origin, &you );
    REQUIRE( passenger_seat( *car, you ) == parts[0] );
    REQUIRE( car->add_item( here, car->part( bay ), item( itype_id( "rock" ) ) ) );
    here.add_item_or_charges( tile, item( itype_id( "apple" ) ) );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    const auto target = bind_cabin_cargo( here, you, tile );
    REQUIRE( target );
    REQUIRE( target->resolve( here, you ) == original );
    CHECK_FALSE( bind_cabin_cargo( here, you, car->bub_part_pos( here, parts[2] ) ) );
    SECTION( "the 3D tap hint follows the targeted bay even with an item on the road" ) {
        fp3d_targeting::target hit{ you.pos_abs(), original, fp3d_targeting::kind::vehicle, "trunk" };
        hit.vehicle_part = bay;
        hit.vehicle_origin = car->pos_abs();
        hit.vehicle_mount_x = car->part( bay ).mount.x();
        hit.vehicle_mount_y = car->part( bay ).mount.y();
        REQUIRE( fp3d_interaction::can_browse_on_tap( you, here, hit ) );
        ++hit.vehicle_mount_x;
        CHECK_FALSE( fp3d_interaction::can_browse_on_tap( you, here, hit ) );
    }
    SECTION( "a cabin menu follows its cargo instead of picking up from the road" ) {
        const bool moving = GENERATE( true, false );
        car->realtime_pose = ground_vehicle_pose( *car );
        car->realtime_pose->speed = moving ? 0.25 : 0.0;
        std::vector<fp3d_quick_menu::entry> entries{
            { "Examine", "", ACTION_EXAMINE, nullptr },
            { "Ground", "", ACTION_PICKUP, nullptr }
        };
        fp3d_interaction::add_cabin_actions( entries, here, you, original, std::nullopt, target );
        REQUIRE( entries.size() == ( moving ? 1u : 2u ) );
        REQUIRE( entries.front().command );
        CHECK( std::string( entries.front().command ) == "REALTIME_CABIN_CARGO" );
        if( !moving ) {
            CHECK( entries.back().action == ACTION_EXAMINE );
        }
        car->part( bay ).realtime_part_id = ++car->realtime_last_part;
        fp3d_interaction::add_cabin_actions( entries, here, you, original, std::nullopt, target );
        CHECK( entries.empty() );
    }
    SECTION( "rendered rotation and fractional translation select the same bay" ) {
        auto pose = ground_vehicle_pose( *car );
        pose.heading = 90;
        pose.x += 0.4;
        pose.y -= 0.2;
        const auto local = car->part( bay ).mount - car->pivot_anchor[0];
        const world_position hit{ pose.x - local.y(), pose.y + local.x(), you.posz() };
        const auto picked = pick_cabin_cargo( here, you, pose, hit );
        REQUIRE( picked );
        CHECK( picked->part_id == target->part_id );
        CHECK_FALSE( pick_cabin_cargo( here, you, pose, { hit.x, hit.y, hit.z + 1 } ) );
    }
    SECTION( "a moving rider can access the bay but not the road beneath it" ) {
        auto ground = here.add_item_or_charges_ret_loc( tile, item( itype_id( "jug_plastic" ) ) );
        REQUIRE( ground );
        REQUIRE_FALSE( container_work_site( you, ground ).empty() );
        const auto view = fp3d_inventory::capture( you, here, original, true, true );
        item_location inside;
        for( const auto &entry : view.entries ) {
            if( entry.nearby ) {
                inside = entry.location;
                break;
            }
        }
        REQUIRE( inside );
        const auto bay_site = container_work_site( you, inside );
        REQUIRE_FALSE( bay_site.empty() );
        car->realtime_pose = ground_vehicle_pose( *car );
        car->realtime_pose->speed = 0.01;
        CHECK( container_work_site( you, ground ).empty() );
        CHECK( container_work_site( you, inside ) == bay_site );
    }
    SECTION( "a measured pour stays bound to the bottle in the original bay" ) {
        const itype_id jug( "jug_plastic" );
        item full( jug );
        REQUIRE( full.put_in( item( itype_id( "water_clean" ), calendar::turn, 8 ),
                              pocket_type::CONTAINER ).success() );
        you.set_wielded_item( full );
        auto source = pour_source( you.get_wielded_item() );
        REQUIRE( source );
        REQUIRE( car->add_item( here, car->part( bay ), item( jug ) ) );
        const auto view = fp3d_inventory::capture( you, here, original, true, true );
        item_location bottle;
        for( const auto &entry : view.entries ) {
            if( entry.nearby && entry.location && entry.location->typeId() == jug ) {
                bottle = entry.location;
            }
        }
        REQUIRE( bottle );
        auto pour = plan_liquid_pour( you, source, bottle );
        REQUIRE( pour );
        pour->requested = 3;
        REQUIRE( start_liquid_pour( you, *pour ) );
        activity_handlers::fill_liquid_do_turn( &you.activity, &you );
        REQUIRE( you.activity );
        REQUIRE( bottle );
        CHECK( bottle->total_contained_volume() == 500_ml );
        CHECK( source->charges == 6 );
        SECTION( "passenger and bottle move together" ) {
            car->precalc_mounts( 1, 0_degrees, car->pivot_anchor[0] );
            REQUIRE( here.displace_vehicle( *car, tripoint_rel_ms::south, true, {}, true ) );
            here.build_map_cache( 0, true );
            here.update_visibility_cache( 0 );
            REQUIRE( bottle.pos_abs() == original + tripoint_rel_ms::south );
            activity_handlers::fill_liquid_do_turn( &you.activity, &you );
            CHECK_FALSE( you.activity );
            CHECK( source->charges == 5 );
            CHECK( bottle->total_contained_volume() == 750_ml );
        }
        SECTION( "invalidated pour" ) {
            SECTION( "the bay is replaced" ) {
                car->part( bay ).realtime_part_id = ++car->realtime_last_part;
            }
            SECTION( "the chassis identity changes" ) {
                ++car->realtime_entity_id;
            }
            SECTION( "the passenger disembarks" ) {
                here.unboard_passenger( you, origin );
            }
            activity_handlers::fill_liquid_do_turn( &you.activity, &you );
            CHECK_FALSE( you.activity );
            CHECK( source->charges == 6 );
        }
    }
    SECTION( "cargo rows follow the vehicle without exposing the road" ) {
        const auto view = fp3d_inventory::capture( you, here, original, true, true );
        item_location selected;
        int nearby = 0;
        for( const auto &entry : view.entries ) {
            if( entry.nearby ) {
                ++nearby;
                selected = entry.location;
            }
        }
        REQUIRE( nearby == 1 );
        REQUIRE( selected );
        REQUIRE( selected->typeId() == itype_id( "rock" ) );
        for( const auto &group : view.groups ) {
            if( group.tile ) {
                CHECK( group.vehicle );
            }
        }
        you.wear_item( item( itype_id( "backpack" ) ), false );
        const auto carried = you.i_add( item( itype_id( "hammer" ) ) );
        REQUIRE( carried );
        fp3d_inventory::operation transfer;
        transfer.kind = fp3d_inventory::operation_kind::place;
        transfer.items.emplace_back( carried, 1 );
        transfer.destination_tile = original;
        transfer.to_vehicle = true;
        car->precalc_mounts( 1, 0_degrees, car->pivot_anchor[0] );
        REQUIRE( here.displace_vehicle( *car, tripoint_rel_ms::south, true, {}, true ) );
        here.build_map_cache( 0, true );
        here.update_visibility_cache( 0 );
        const auto moved = target->resolve( here, you );
        REQUIRE( moved );
        CHECK( *moved == original + tripoint_rel_ms::south );
        REQUIRE( selected );
        CHECK( selected.pos_abs() == *moved );
        CHECK( fp3d_inventory::accessible( selected, you, here ) );
        CHECK_FALSE( fp3d_inventory::follow_cabin_cargo( transfer, *target, *moved, you, here ) );
        transfer.to_vehicle = false;
        CHECK_FALSE( fp3d_inventory::follow_cabin_cargo( transfer, *target, original, you, here ) );
        transfer.to_vehicle = true;
        REQUIRE( fp3d_inventory::follow_cabin_cargo( transfer, *target, original, you, here ) );
        CHECK( transfer.destination_tile == moved );
        CHECK( transfer.strict_destination );
        REQUIRE( fp3d_inventory::execute( transfer, you, here ) );
        REQUIRE( you.has_activity( activity_id( "ACT_MOVE_ITEMS" ) ) );
        process_activity( you );
        const auto cargo = here.veh_at( here.get_bub( *moved ) ).cargo();
        REQUIRE( cargo );
        CHECK( cargo->items().size() == 2 );
        CHECK( here.i_at( here.get_bub( original ) ).size() == 1 );
        CHECK( here.i_at( here.get_bub( *moved ) ).empty() );
    }
    SECTION( "part replacement at the same mount invalidates the selection" ) {
        car->part( bay ).realtime_part_id = ++car->realtime_last_part;
        CHECK_FALSE( target->resolve( here, you ) );
        CHECK( bind_cabin_cargo( here, you, tile ) );
    }
    SECTION( "damage to the selected bay invalidates the selection" ) {
        car->set_hp( car->part( bay ), 0, true );
        CHECK_FALSE( target->resolve( here, you ) );
    }
    SECTION( "leaving the vehicle ends the interaction even at the same distance" ) {
        here.unboard_passenger( you, origin );
        CHECK_FALSE( target->resolve( here, you ) );
        CHECK_FALSE( bind_cabin_cargo( here, you, tile ) );
    }
}

TEST_CASE( "fp3d_nearby_vehicle_cargo_uses_native_item_locations", "[fp3d][inventory]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    you.wear_item( item( itype_id( "backpack" ) ), false );
    const auto p = you.pos_bub( here ) + tripoint_rel_ms::north;
    vehicle *cart = here.add_vehicle( vproto_id( "shopping_cart" ), p, 0_degrees, 100, 0 );
    REQUIRE( cart );
    const auto cargo = here.veh_at( p ).cargo();
    REQUIRE( cargo );
    cargo->items().clear();
    REQUIRE( cart->add_item( here, cargo->part(), item( itype_id( "rock" ) ) ) );
    here.build_map_cache( 0 );
    here.update_visibility_cache( 0 );
    const auto model = fp3d_inventory::capture( you, here );
    const auto row = std::find_if( model.entries.begin(),
    model.entries.end(), []( const auto & entry ) {
        return entry.nearby && entry.location.where_recursive() == item_location::type::vehicle;
    } );
    REQUIRE( row != model.entries.end() );
    CHECK( row->location->typeId() == itype_id( "rock" ) );
    fp3d_inventory::operation action;
    action.items.emplace_back( row->location, 1 );
    REQUIRE( fp3d_inventory::execute( action, you, here ) );
    REQUIRE( you.has_activity( activity_id( "ACT_PICKUP" ) ) );
    process_activity( you );
    CHECK( cargo->items().empty() );
    CHECK( you.has_amount( itype_id( "rock" ), 1 ) );
}

TEST_CASE( "fp3d_container_transfer_can_cancel_and_rejects_cycles", "[fp3d][inventory]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    you.wear_item( item( itype_id( "backpack" ) ), false );
    const auto bag = you.top_items_loc().front();
    const auto p = you.pos_bub( here ) + tripoint_rel_ms::north;
    here.add_item_or_charges( p, item( itype_id( "rock" ) ) );
    here.build_map_cache( 0 );
    here.update_visibility_cache( 0 );
    auto objects = here.i_at( p );
    item_location rock( map_cursor( p ), &*objects.begin() );
    fp3d_inventory::operation action;
    action.kind = fp3d_inventory::operation_kind::insert;
    action.items.emplace_back( rock, 1 );
    action.destination = bag;
    const int moves = you.get_moves();
    REQUIRE( fp3d_inventory::execute( action, you, here ) );
    REQUIRE( you.has_activity( activity_id( "ACT_INSERT_ITEM" ) ) );
    you.cancel_activity();
    CHECK( here.i_at( p ).size() == 1 );
    CHECK( you.get_moves() == moves );
    REQUIRE( fp3d_inventory::execute( action, you, here ) );
    process_activity( you );
    CHECK( here.i_at( p ).empty() );
    CHECK( you.has_amount( itype_id( "rock" ), 1 ) );
    action.items.clear();
    action.items.emplace_back( bag, 1 );
    const int before = you.get_moves();
    CHECK_FALSE( fp3d_inventory::execute( action, you, here ) );
    CHECK( you.get_moves() == before );
    CHECK_FALSE( you.has_activity( activity_id( "ACT_INSERT_ITEM" ) ) );
}

TEST_CASE( "fp3d_navigation_hud_reads_native_route_without_advancing_simulation", "[fp3d][hud]" )
{
    clear_avatar();
    avatar &you = get_avatar();
    const auto before_time = calendar::turn;
    const auto before_moves = you.get_moves();
    const auto before_rng = rng_get_engine();
    you.omt_path.clear();
    CHECK_FALSE( fp3d_hud::capture( you ).navigation_heading );
    you.omt_path.push_back( you.pos_abs_omt() + tripoint_rel_omt( 4, 0, 0 ) );
    const auto hud = fp3d_hud::capture( you );
    REQUIRE( hud.navigation_heading );
    CHECK( *hud.navigation_heading == Approx( 90 ) );
    CHECK( hud.navigation_distance == 4 );
    CHECK( hud.navigation_z == 0 );
    you.omt_path.clear();
    CHECK( calendar::turn == before_time );
    CHECK( you.get_moves() == before_moves );
    CHECK( rng_get_engine() == before_rng );
}

TEST_CASE( "fp3d_nearby_transfers_use_native_drop_and_move_activities", "[fp3d][inventory]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    you.wear_item( item( itype_id( "backpack" ) ), false );
    const auto north = you.pos_bub( here ) + tripoint_rel_ms::north;
    const auto south = you.pos_bub( here ) + tripoint_rel_ms::south;
    auto *cart = here.add_vehicle( vproto_id( "shopping_cart" ), north, 0_degrees, 100, 0 );
    REQUIRE( cart );
    const auto cargo = here.veh_at( north ).cargo();
    REQUIRE( cargo );
    cargo->items().clear();
    here.add_item_or_charges( south, item( itype_id( "rock" ) ) );
    here.build_map_cache( 0 );
    here.update_visibility_cache( 0 );
    auto objects = here.i_at( south );
    fp3d_inventory::operation move;
    move.kind = fp3d_inventory::operation_kind::place;
    move.items.emplace_back( item_location( map_cursor( south ), &*objects.begin() ), 1 );
    move.destination_tile = here.get_abs( north );
    move.to_vehicle = true;
    REQUIRE( fp3d_inventory::execute( move, you, here ) );
    REQUIRE( you.has_activity( activity_id( "ACT_MOVE_ITEMS" ) ) );
    process_activity( you );
    CHECK( here.i_at( south ).empty() );
    REQUIRE( cargo->items().size() == 1 );
    const auto model = fp3d_inventory::capture( you, here );
    const auto row = std::find_if( model.entries.begin(),
    model.entries.end(), []( const auto & entry ) {
        return entry.location.where_recursive() == item_location::type::vehicle;
    } );
    REQUIRE( row != model.entries.end() );
    move.items = { { row->location, 1 } };
    move.destination_tile = here.get_abs( south );
    move.to_vehicle = false;
    REQUIRE( fp3d_inventory::execute( move, you, here ) );
    process_activity( you );
    CHECK( cargo->items().empty() );
    CHECK( here.i_at( south ).size() == 1 );
    const auto knife = you.i_add( item( itype_id( "knife_combat" ) ) );
    move.items = { { knife, 1 } };
    REQUIRE( fp3d_inventory::execute( move, you, here ) );
    REQUIRE( you.has_activity( activity_id( "ACT_DROP" ) ) );
    process_activity( you );
    CHECK_FALSE( you.has_amount( itype_id( "knife_combat" ), 1 ) );
    CHECK( here.i_at( south ).size() == 2 );
    auto source = here.i_at( south );
    move.items = { { item_location( map_cursor( south ), &*source.begin() ), 1 } };
    item ammo( itype_id( "9mm" ), calendar::turn, 200 );
    item &stack = here.add_item_or_charges( south, ammo );
    const item_location stack_location( map_cursor( south ), &stack );
    move.items = { { stack_location, 2 } };
    move.destination_tile = here.get_abs( north );
    move.to_vehicle = true;
    REQUIRE( fp3d_inventory::execute( move, you, here ) );
    process_activity( you );
    REQUIRE( stack_location );
    CHECK( stack_location->charges == 198 );
    REQUIRE( cargo->items().size() == 1 );
    CHECK( cargo->items().begin()->charges == 2 );
    move.destination_tile = here.get_abs( north ) + tripoint_rel_ms::above;
    const int before = you.get_moves();
    CHECK_FALSE( fp3d_inventory::execute( move, you, here ) );
    CHECK( you.get_moves() == before );
    CHECK( here.i_at( south ).size() == 3 );
}

TEST_CASE( "fp3d_recipe_catalogue_and_native_preselection_are_read_only", "[fp3d][crafting]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    // The test needs a known recipe, independent of autolearn-cache history.
    you.learn_recipe( &recipe_id( "cudgel_test_no_tools" ).obj() );
    const auto before_rng = rng_get_engine();
    const auto before_time = calendar::turn;
    const auto before_moves = you.get_moves();
    const auto catalogue = fp3d_crafting::capture( you );
    REQUIRE_FALSE( catalogue.empty() );
    CHECK_FALSE( catalogue.front().name.empty() );
    CHECK_FALSE( fp3d_crafting::details( catalogue.front().id ).empty() );
    CHECK( rng_get_engine() == before_rng );
    CHECK( calendar::turn == before_time );
    CHECK( you.get_moves() == before_moves );
    fp3d_inventory::operation choice;
    choice.kind = fp3d_inventory::operation_kind::native;
    choice.native_action = ACTION_CRAFT;
    choice.crafting_recipe = catalogue.front().id;
    fp3d_inventory::stage( choice );
    CHECK( fp3d_inventory::take_craft_recipe() == choice.crafting_recipe );
    CHECK_FALSE( fp3d_inventory::pending() );
    CHECK( fp3d_inventory::take_craft_recipe() == recipe_id() );
    fp3d_inventory::stage( choice );
    fp3d_inventory::clear_pending();
    CHECK( fp3d_inventory::take_craft_recipe() == recipe_id() );
    CHECK( rng_get_engine() == before_rng );
    CHECK( calendar::turn == before_time );
    CHECK( you.get_moves() == before_moves );
}

TEST_CASE( "fp3d_build_catalogue_is_read_only_and_missing_requirements_do_not_start_work",
           "[fp3d][construction]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto before_time = calendar::turn;
    const auto before_rng = rng_get_engine();
    const int before_moves = you.get_moves();
    const auto catalogue = fp3d_construction::catalogue();
    REQUIRE_FALSE( catalogue.empty() );
    const construction_group_str_id group( "build_log_wall" );
    REQUIRE( std::any_of( catalogue.begin(), catalogue.end(), [&]( const auto & row ) {
        return row.id == group;
    } ) );
    CHECK_FALSE( fp3d_construction::details( group ).empty() );
    CHECK( rng_get_engine() == before_rng );
    CHECK( calendar::turn == before_time );
    CHECK( you.get_moves() == before_moves );
    fp3d_inventory::operation choice;
    choice.kind = fp3d_inventory::operation_kind::native;
    choice.native_action = ACTION_CONSTRUCT;
    choice.construction_group = group;
    fp3d_inventory::stage( choice );
    CHECK( fp3d_inventory::take_construction_group() == group );
    CHECK_FALSE( fp3d_inventory::pending() );
    CHECK( fp3d_inventory::take_construction_group().is_null() );
    fp3d_inventory::stage( choice );
    fp3d_inventory::clear_pending();
    CHECK( fp3d_inventory::take_construction_group().is_null() );
    CHECK_FALSE( fp3d_construction::begin( construction_group_str_id( "fp3d_missing_project" ) ) );
    CHECK_FALSE( fp3d_construction::begin( group ) );
    CHECK( rng_get_engine() == before_rng );
    CHECK( you.activity.is_null() );
    CHECK( calendar::turn == before_time );
    CHECK( you.get_moves() == before_moves );
    CHECK( here.ter( you.pos_bub( here ) ) == ter_str_id( "t_grass" ) );
}

TEST_CASE( "fp3d_stow_wielded_item_in_selected_container", "[fp3d][inventory][held_stow]" )
{
    clear_avatar();
    clear_map();
    avatar &you = get_avatar();
    map &here = get_map();
    REQUIRE( you.wear_item( item( itype_id( "backpack" ) ), false ) );
    const item_location backpack = you.top_items_loc().front();
    REQUIRE( backpack->get_all_contained_pockets().size() > 1 );
    fp3d_inventory::operation action;
    action.kind = fp3d_inventory::operation_kind::insert;
    action.destination = backpack;
    REQUIRE( action.destination_pocket == -1 );

    SECTION( "The container header chooses an available pocket" ) {
        you.set_wielded_item( item( itype_id( "rock" ) ) );
        action.items.emplace_back( you.get_wielded_item(), 1 );
        REQUIRE( fp3d_inventory::execute( action, you, here ) );
        process_activity( you );
        CHECK_FALSE( you.get_wielded_item() );
        CHECK( backpack->all_items_top().size() == 1 );
        CHECK( backpack->all_items_top().front()->typeId() == itype_id( "rock" ) );
    }
    SECTION( "An oversized held item stays in hand" ) {
        const auto tile = you.pos_bub( here );
        item &bottle = here.add_item_or_charges( tile, item( itype_id( "bottle_plastic" ) ) );
        action.destination = item_location( map_cursor( tile ), &bottle );
        you.set_wielded_item( item( itype_id( "scar_l" ) ) );
        const auto held = you.get_wielded_item();
        action.items.emplace_back( held, 1 );
        REQUIRE_FALSE( fp3d_inventory::execute( action, you, here ) );
        CHECK( you.activity.is_null() );
        CHECK( you.get_wielded_item() == held );
        CHECK( bottle.all_items_top().empty() );
    }
}

TEST_CASE( "fp3d_precise_pocket_survives_activity_reload_without_falling_back",
           "[fp3d][inventory][pockets]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    you.wear_item( item( itype_id( "backpack" ) ), false );
    auto bag = you.top_items_loc().front();
    const auto p = you.pos_bub( here ) + tripoint_rel_ms::north;
    here.add_item_or_charges( p, item( itype_id( "bottle_plastic" ) ) );
    here.build_map_cache( 0 );
    here.update_visibility_cache( 0 );
    auto stack = here.i_at( p );
    item_location bottle( map_cursor( p ), &*stack.begin() );
    auto pockets = bag->get_all_contained_pockets();
    REQUIRE( pockets.size() >= 2 );
    REQUIRE( pockets[1]->can_contain( *bottle ).success() );
    fp3d_inventory::operation action;
    action.kind = fp3d_inventory::operation_kind::insert;
    action.destination = bag;
    action.destination_pocket = 1;
    action.items.emplace_back( bottle, 1 );
    const int before = you.get_moves();
    REQUIRE( fp3d_inventory::execute( action, you, here ) );
    const int selected_cost = you.activity.moves_total;
    you.cancel_activity();
    CHECK( you.get_moves() == before );
    CHECK( here.i_at( p ).size() == 1 );
    action.destination_pocket = -1;
    REQUIRE( fp3d_inventory::execute( action, you, here ) );
    CHECK( you.activity.moves_total == selected_cost );
    you.cancel_activity();
    action.destination_pocket = 1;
    REQUIRE( fp3d_inventory::execute( action, you, here ) );
    std::ostringstream saved;
    JsonOut out( saved );
    you.activity.serialize( out );
    player_activity restored;
    restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
    you.activity = std::move( restored );
    REQUIRE( you.activity.values == std::vector<int> { 1 } );
    REQUIRE( you.activity.str_values.front() == "fp3d_target_pocket" );
    process_activity( you );
    CHECK( here.i_at( p ).empty() );
    CHECK( pockets[0]->empty() );
    REQUIRE( pockets[1]->size() == 1 );
    CHECK( pockets[1]->all_items_top().front()->typeId() == itype_id( "bottle_plastic" ) );
    here.add_item_or_charges( p, item( itype_id( "bottle_plastic" ) ) );
    stack = here.i_at( p );
    action.items = { { item_location( map_cursor( p ), &*stack.begin() ), 1 } };
    const int now = you.get_moves();
    CHECK_FALSE( fp3d_inventory::execute( action, you, here ) );
    CHECK( you.get_moves() == now );
    CHECK( here.i_at( p ).size() == 1 );
    CHECK( pockets[0]->empty() );
    action.destination_pocket = 999;
    CHECK_FALSE( fp3d_inventory::execute( action, you, here ) );
    CHECK( you.activity.is_null() );
    CHECK( here.i_at( p ).size() == 1 );

    action.destination_pocket = 0;
    action.items = { { item_location( bag, pockets[1]->all_items_top().front() ), 1 } };
    REQUIRE( fp3d_inventory::execute( action, you, here ) );
    process_activity( you );
    CHECK( pockets[1]->empty() );
    CHECK( pockets[0]->size() == 1 );
    CHECK( here.i_at( p ).size() == 1 );
    action.items = { { item_location( bag, pockets[0]->all_items_top().front() ), 1 } };
    const int after_transfer = you.get_moves();
    CHECK_FALSE( fp3d_inventory::execute( action, you, here ) );
    CHECK( you.get_moves() == after_transfer );
}

TEST_CASE( "nearby source icon transfers keep the requested destination strict",
           "[fp3d][inventory][container_icon_transfer]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms feet( 65, 65, 0 );
    you.setpos( here, feet );
    const auto source = feet + tripoint_rel_ms::west;
    const auto destination = feet + tripoint_rel_ms::east;
    here.furn_set( source, furn_str_id( "f_locker" ) );
    here.furn_set( destination, furn_str_id( "f_locker" ) );
    item &stone = here.add_item_or_charges( source, item( itype_id( "rock" ) ) );
    item &bandages = here.add_item_or_charges( source, item( itype_id( "bandages" ) ) );
    REQUIRE_FALSE( stone.is_null() );
    REQUIRE_FALSE( bandages.is_null() );
    here.build_map_cache( 0 );
    here.update_visibility_cache( 0 );

    const auto before = fp3d_inventory::capture( you, here, std::nullopt, true );
    CHECK( std::any_of( before.groups.begin(), before.groups.end(), [&]( const auto &group ) {
        return group.tile == here.get_abs( destination ) && group.entries.empty() &&
               group.source_sprite == "f_locker";
    } ) );

    fp3d_inventory::operation action;
    action.kind = fp3d_inventory::operation_kind::place;
    action.destination_tile = here.get_abs( destination );
    action.strict_destination = true;
    action.best_effort = true;
    action.items = { { item_location( map_cursor( source ), &stone ), 1 },
                     { item_location( map_cursor( source ), &bandages ), 1 } };
    REQUIRE( fp3d_inventory::execute( action, you, here ) );
    process_activity( you );
    CHECK( here.i_at( source ).empty() );
    REQUIRE( here.i_at( destination ).size() == 2 );

    auto locker_contents = here.i_at( destination );
    action.items = { { item_location( map_cursor( destination ), &*locker_contents.begin() ), 1 } };
    action.best_effort = false;
    action.destination_tile = here.get_abs( feet );
    REQUIRE( fp3d_inventory::execute( action, you, here ) );
    CHECK( you.activity.str_values == std::vector<std::string>{ "fp3d_keep_unmoved_items" } );
    process_activity( you );
    CHECK( here.i_at( destination ).size() == 1 );
    CHECK( here.i_at( feet ).size() == 1 );

    const auto cart_tile = feet + tripoint_rel_ms::north;
    auto *cart = here.add_vehicle( vproto_id( "shopping_cart" ), cart_tile, 0_degrees, 100, 0 );
    REQUIRE( cart );
    const auto cargo = here.veh_at( cart_tile ).cargo();
    REQUIRE( cargo );
    cargo->items().clear();
    item &oversize = here.add_item_or_charges( source, item( itype_id( "arc_furnace" ) ) );
    REQUIRE_FALSE( oversize.is_null() );
    REQUIRE( cargo->items().amount_can_fit( oversize ) == 0 );
    const item_location oversized_loc( map_cursor( source ), &oversize );
    here.build_map_cache( 0 );
    here.update_visibility_cache( 0 );
    action.items = { { oversized_loc, 1 } };
    action.destination_tile = here.get_abs( cart_tile );
    action.to_vehicle = true;
    REQUIRE( fp3d_inventory::execute( action, you, here ) );
    process_activity( you );
    CHECK( oversized_loc );
    CHECK( cargo->items().empty() );
    CHECK( here.i_at( cart_tile ).empty() );
}

TEST_CASE( "fp3d_batch_vehicle_transfer_does_not_drop_items_that_cannot_fit",
           "[fp3d][inventory]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms origin( 65, 65, 0 );
    const auto destination = origin + tripoint_rel_ms::north;
    you.setpos( here, origin );
    auto *cart = here.add_vehicle( vproto_id( "shopping_cart" ), destination, 0_degrees, 100, 0 );
    REQUIRE( cart );
    const auto cargo = here.veh_at( destination ).cargo();
    REQUIRE( cargo );
    cargo->items().clear();
    item &large = here.add_item_or_charges( origin, item( itype_id( "arc_furnace" ) ) );
    item &small = here.add_item_or_charges( origin, item( itype_id( "bandages" ) ) );
    REQUIRE_FALSE( large.is_null() );
    REQUIRE_FALSE( small.is_null() );
    REQUIRE( cargo->items().amount_can_fit( large ) == 0 );
    REQUIRE( cargo->items().amount_can_fit( small ) >= 1 );
    const item_location large_loc( map_cursor( origin ), &large );
    here.build_map_cache( 0 );
    here.update_visibility_cache( 0 );

    fp3d_inventory::operation action;
    action.kind = fp3d_inventory::operation_kind::place;
    action.destination_tile = here.get_abs( destination );
    action.to_vehicle = true;
    action.best_effort = true;
    action.items = { { large_loc, 1 }, { item_location( map_cursor( origin ), &small ), 1 } };
    REQUIRE( fp3d_inventory::execute( action, you, here ) );
    process_activity( you );

    CHECK( large_loc );
    CHECK( here.i_at( origin ).size() == 1 );
    CHECK( here.i_at( destination ).empty() );
    REQUIRE( cargo->items().size() == 1 );
    CHECK( cargo->items().begin()->typeId() == itype_id( "bandages" ) );
}

TEST_CASE( "live_corpse_loot_expands_in_solo_and_guest_inventory",
           "[fp3d][inventory][corpse_loot]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    tracker.set_continuous_projection( true );
    on_out_of_scope restore( [&] { tracker.set_continuous_projection( previous ); } );
    auto &here = get_map();
    auto &you = get_avatar();
    const tripoint_bub_ms feet( 65, 65, 0 );
    you.setpos( here, feet );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    auto body = item::make_corpse( mtype_id( "mon_zombie" ), calendar::turn );
    const itype_id loot_type( "rock" );
    const itype_id dissection_type( "2x4" );
    body.force_insert_item( item( loot_type ), pocket_type::CONTAINER );
    body.force_insert_item( item( dissection_type ), pocket_type::CORPSE );
    auto &corpse = here.add_item_or_charges( feet, body );
    item_location owner( map_cursor( feet ), &corpse );
    const auto loot = corpse.all_items_top( pocket_type::CONTAINER );
    const auto dissection = corpse.all_items_top( pocket_type::CORPSE );
    REQUIRE( loot.size() == 1 );
    REQUIRE( dissection.size() == 1 );
    CHECK( fp3d_inventory::accessible( item_location( owner, loot.front() ), you, here ) );
    CHECK_FALSE( realtime::open_storage_root( item_location( owner, dissection.front() ) ) );
    CHECK( realtime::insertion_pocket( you, owner, item( loot_type ), -1 ) == -1 );
    const auto tile = here.get_abs( feet );
    for( const bool pickup : { false, true } ) {
        CAPTURE( pickup );
        const auto view = fp3d_inventory::capture( you, here,
                          pickup ? std::optional<tripoint_abs_ms>( tile ) : std::nullopt, pickup );
        const auto pocket = std::find_if( view.groups.begin(), view.groups.end(),
        [&]( const auto &group ) { return group.container == owner; } );
        REQUIRE( pocket != view.groups.end() );
        REQUIRE( pocket->entries.size() == 1 );
        CHECK( view.entries[pocket->entries.front()].location->typeId() == loot_type );
    }

    using namespace fp3d_multiplayer;
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setpos( here, feet );
    fp3d_inventory::hotbar bar;
    const fp3d_inventory::scoped_hotbar use( bar );
    for( const bool pickup : { false, true } ) {
        CAPTURE( pickup );
        inventory_session server;
        const std::string request = pickup ?
                                    "{\"verb\":\"browse\",\"x\":" + std::to_string( tile.x() ) +
                                    ",\"y\":" + std::to_string( tile.y() ) +
                                    ",\"z\":" + std::to_string( tile.z() ) + "}" : "open";
        inventory_snapshot menu;
        REQUIRE( menu.read( server.handle( guest, here, request ) ) );
        const auto remote = std::find_if( menu.details.begin(), menu.details.end(),
        []( const auto &detail ) { return detail.sprite == "corpse"; } );
        REQUIRE( remote != menu.details.end() );
        REQUIRE( remote->pockets.size() == 1 );
        const auto &pocket = menu.view.groups[remote->pockets.front()];
        REQUIRE( pocket.entries.size() == 1 );
        REQUIRE( server.items.at( pocket.entries.front() ) );
        CHECK( server.items.at( pocket.entries.front() )->typeId() == loot_type );
        CHECK( fp3d_inventory::accessible( server.items.at( pocket.entries.front() ), guest, here ) );
    }
}

TEST_CASE( "realtime_inventory_insertion_obeys_open_pockets_and_live_counts",
           "[fp3d][inventory][realtime_single_work]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    tracker.set_continuous_projection( true );
    on_out_of_scope restore( [&] { tracker.set_continuous_projection( previous ); } );
    avatar &you = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms feet( 65, 65, 0 );
    you.setpos( here, feet );
    const auto target = feet + tripoint_rel_ms::north;
    auto can = here.add_item_or_charges_ret_loc( target,
               item( itype_id( "test_watertight_open_sealed_multipocket_container_2x250ml" ) ) );
    REQUIRE( can );
    const auto pockets = can->get_all_contained_pockets();
    REQUIRE( pockets.size() == 2 );
    const itype_id sample( "test_solid_1ml" );
    auto source = here.add_item_or_charges_ret_loc( feet, item( sample, calendar::turn, 400 ) );
    REQUIRE( source );
    REQUIRE( source->count() == 400 );
    source->realtime_item_id = 701;
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    fp3d_inventory::operation action;
    action.kind = fp3d_inventory::operation_kind::insert;
    action.destination = can;
    action.items = { { source, 300 } };
    const auto seal = [&]( int index ) {
        REQUIRE( pockets[index]->insert_item( item( sample, calendar::turn, 1 ) ).success() );
        REQUIRE( pockets[index]->seal() );
    };
    SECTION( "automatic stow never traverses a sealed outer pocket" ) {
        item jug( itype_id( "test_watertight_open_sealed_container_1L" ) );
        REQUIRE( you.wield( jug ) );
        auto held = you.get_wielded_item();
        REQUIRE( held );
        auto *outer = held->get_all_contained_pockets().front();
        const auto added = outer->insert_item( item( itype_id( "bottle_plastic_pill_supplement" ) ) );
        REQUIRE( added.success() );
        const auto *inner = added.value()->get_all_contained_pockets().front();
        const auto available = [&]( const item_pocket *pocket ) {
            const auto all = you.get_all_pocket_with_parent();
            return std::any_of( all.begin(), all.end(), [&]( const auto &entry ) {
                return entry.pocket_ptr == pocket;
            } );
        };
        REQUIRE( available( outer ) );
        REQUIRE( available( inner ) );
        REQUIRE( outer->seal() );
        CHECK_FALSE( available( outer ) );
        CHECK_FALSE( available( inner ) );
        tracker.set_continuous_projection( false );
        CHECK( available( inner ) );
    }
    SECTION( "automatic stow excludes a worn open jug" ) {
        const auto worn = you.wear_item( item( itype_id( "test_watertight_open_sealed_container_1L" ) ),
                                        false, false );
        REQUIRE( worn );
        const auto *pocket = ( **worn ).get_all_contained_pockets().front();
        const auto all = you.get_all_pocket_with_parent();
        CHECK_FALSE( std::any_of( all.begin(), all.end(), [&]( const auto &entry ) {
            return entry.pocket_ptr == pocket;
        } ) );
    }
    SECTION( "pickup cannot extract a previously visible item through a resealed pocket" ) {
        you.wear_item( item( itype_id( "backpack" ) ), false );
        REQUIRE( pockets[0]->insert_item( item( sample, calendar::turn, 8 ) ).success() );
        item_location nested( can, pockets[0]->all_items_top().front() );
        fp3d_inventory::operation pickup;
        pickup.items = { { nested, 3 } };
        REQUIRE( fp3d_inventory::execute( pickup, you, here ) );
        REQUIRE( pockets[0]->seal() );
        CHECK_FALSE( fp3d_inventory::accessible( nested, you, here ) );
        process_activity( you );
        REQUIRE( pockets[0]->sealed() );
        REQUIRE( nested );
        CHECK( nested->count() == 8 );
        CHECK( you.charges_of( sample ) == 0 );
    }
    SECTION( "partial pickup does not clone a stack ID into carried storage" ) {
        you.wear_item( item( itype_id( "backpack" ) ), false );
        fp3d_inventory::operation pickup;
        pickup.items = { { source, 5 } };
        REQUIRE( fp3d_inventory::execute( pickup, you, here ) );
        process_activity( you );
        REQUIRE( source );
        CHECK( source->count() == 395 );
        CHECK( source->realtime_item_id == 701 );
        const auto view = fp3d_inventory::capture( you, here );
        int carried = 0;
        for( const auto &entry : view.entries ) {
            if( !entry.nearby && entry.location && entry.location->typeId() == sample ) {
                carried += entry.location->count();
                CHECK( entry.location->realtime_item_id != 701 );
            }
        }
        CHECK( carried == 5 );
    }
    SECTION( "a pocket liable to spill must be on the ground or held" ) {
        you.wear_item( item( itype_id( "backpack" ) ), false );
        const auto carried = you.try_add( item( can->typeId() ) );
        REQUIRE( carried );
        REQUIRE( carried.has_parent() );
        action.destination = carried;
        std::string why;
        CHECK_FALSE( fp3d_inventory::can_insert( action, you, here, why ) );
        CHECK_FALSE( why.empty() );
        CHECK( source->count() == 400 );
    }
    SECTION( "an automatic drop can fill multiple open pockets without cloning the source ID" ) {
        REQUIRE( fp3d_inventory::execute( action, you, here ) );
        process_activity( you );
        REQUIRE( source );
        CHECK( source->charges == 100 );
        CHECK( source->realtime_item_id == 701 );
        int total = 0;
        for( auto *pocket : pockets ) {
            REQUIRE( pocket->size() == 1 );
            const item *stack = pocket->all_items_top().front();
            CHECK( stack->realtime_item_id == 0 );
            total += stack->charges;
        }
        CHECK( total == 300 );
    }
    SECTION( "sealed sibling stays sealed while the open pocket fills" ) {
        seal( 0 );
        REQUIRE( fp3d_inventory::execute( action, you, here ) );
        process_activity( you );
        REQUIRE( source );
        REQUIRE( pockets[0]->sealed() );
        CHECK( pockets[0]->all_items_top().front()->count() == 1 );
        REQUIRE( pockets[1]->size() == 1 );
        CHECK( pockets[1]->all_items_top().front()->count() == 250 );
        CHECK( source->count() == 150 );
    }
    SECTION( "an explicit drop never uses the other pocket" ) {
        action.destination_pocket = 1;
        REQUIRE( fp3d_inventory::execute( action, you, here ) );
        process_activity( you );
        CHECK( pockets[0]->empty() );
        REQUIRE( pockets[1]->size() == 1 );
        CHECK( pockets[1]->all_items_top().front()->realtime_item_id == 0 );
        REQUIRE( source );
        CHECK( source->count() == 150 );
    }
    SECTION( "the last pocket closes before the activity commits" ) {
        seal( 0 );
        REQUIRE( fp3d_inventory::execute( action, you, here ) );
        seal( 1 );
        process_activity( you );
        REQUIRE( source );
        CHECK( source->count() == 400 );
        CHECK( pockets[0]->sealed() );
        CHECK( pockets[1]->sealed() );
        std::string why;
        CHECK_FALSE( fp3d_inventory::can_insert( action, you, here, why ) );
        CHECK_FALSE( why.empty() );
    }
    SECTION( "a smaller supply cannot produce missing units" ) {
        REQUIRE( fp3d_inventory::execute( action, you, here ) );
        source->charges = 12;
        process_activity( you );
        REQUIRE( source );
        CHECK( source->count() == 12 );
        CHECK( pockets[0]->empty() );
        CHECK( pockets[1]->empty() );
    }
}

TEST_CASE( "realtime_placement_rechecks_destination_and_stack_before_removal",
           "[fp3d][inventory][realtime_single_work]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    tracker.set_continuous_projection( true );
    on_out_of_scope restore( [&] {
        clear_vehicles();
        tracker.set_continuous_projection( previous );
    } );
    avatar &you = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms feet( 65, 65, 0 );
    you.setpos( here, feet );
    const auto target = feet + tripoint_rel_ms::east;
    auto source = here.add_item_or_charges_ret_loc( feet,
                  item( itype_id( "test_solid_1ml" ), calendar::turn, 40 ) );
    REQUIRE( source );
    source->realtime_item_id = 702;
    fp3d_inventory::operation move;
    move.kind = fp3d_inventory::operation_kind::place;
    move.destination_tile = here.get_abs( target );
    move.strict_destination = true;
    move.items = { { source, 12 } };
    const auto begin = [&] {
        here.build_map_cache( 0, true );
        here.update_visibility_cache( 0 );
        REQUIRE( fp3d_inventory::execute( move, you, here ) );
        REQUIRE( you.has_activity( activity_id( "ACT_MOVE_ITEMS" ) ) );
    };
    SECTION( "partial and whole transfers preserve distinct identities" ) {
        const bool whole = GENERATE( true, false );
        if( whole ) {
            move.items.front().second = 40;
        }
        begin();
        process_activity( you );
        auto stack = here.i_at( target );
        REQUIRE( stack.size() == 1 );
        CHECK( stack.begin()->charges == ( whole ? 40 : 12 ) );
        CHECK( stack.begin()->realtime_item_id == ( whole ? 702 : 0 ) );
        if( whole ) {
            CHECK_FALSE( source );
        } else {
            REQUIRE( source );
            CHECK( source->charges == 28 );
            CHECK( source->realtime_item_id == 702 );
        }
    }
    SECTION( "changed ground destination" ) {
        SECTION( "the destination locker was removed" ) {
            here.furn_set( target, furn_str_id( "f_locker" ) );
            begin();
            here.furn_set( target, furn_str_id( "f_null" ) );
        }
        SECTION( "an offset cannot follow the player" ) {
            begin();
            you.setpos( here, feet + tripoint_rel_ms::north );
        }
        process_activity( you );
        REQUIRE( source );
        CHECK( source->charges == 40 );
        CHECK( here.i_at( target ).empty() );
        CHECK( here.i_at( target + tripoint_rel_ms::north ).empty() );
    }
    SECTION( "cargo needs both the original vehicle and the original part" ) {
        auto *car = here.add_vehicle( vproto_id( "shopping_cart" ), target, 0_degrees, 100, 0 );
        REQUIRE( car );
        const auto cargo = here.veh_at( target ).cargo();
        REQUIRE( cargo );
        cargo->items().clear();
        move.to_vehicle = true;
        car->realtime_entity_id = 703;
        begin();
        SECTION( "the original bay accepts the requested amount" ) {
            process_activity( you );
            REQUIRE( cargo->items().size() == 1 );
            CHECK( cargo->items().begin()->charges == 12 );
            CHECK( cargo->items().begin()->realtime_item_id == 0 );
            REQUIRE( source );
            CHECK( source->charges == 28 );
        }
        SECTION( "changed bay" ) {
            SECTION( "the part is replaced at the same mount" ) {
                car->part( cargo->part_index() ).realtime_part_id = ++car->realtime_last_part;
            }
            SECTION( "the chassis changes but the part number matches" ) {
                car->realtime_entity_id = 704;
            }
            process_activity( you );
            CHECK( cargo->items().empty() );
            REQUIRE( source );
            CHECK( source->charges == 40 );
        }
    }
    SECTION( "a stack consumed before placement is skipped without a debug popup" ) {
        begin();
        source.remove_item();
        process_activity( you );
        CHECK( here.i_at( target ).empty() );
    }
}

TEST_CASE( "fp3d_batch_insert_leaves_items_that_no_longer_fit_and_continues",
           "[fp3d][inventory][pockets]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms origin( 65, 65, 0 );
    you.setpos( here, origin );
    const auto spawn = [&]( const tripoint_bub_ms &position, const char *id ) {
        auto &object = here.add_item_or_charges( position, item( itype_id( id ) ) );
        return item_location( map_cursor( position ), &object );
    };
    auto can = spawn( origin, "test_watertight_open_sealed_multipocket_container_2x250ml" );
    auto first = spawn( origin + tripoint_rel_ms::north, "bandages" );
    auto rock = spawn( origin + tripoint_rel_ms::east, "rock" );
    auto last = spawn( origin + tripoint_rel_ms::south, "bandages" );
    auto oversized = spawn( origin + tripoint_rel_ms::west, "backpack" );
    auto pockets = can->get_all_contained_pockets();
    REQUIRE( pockets.size() == 2 );
    REQUIRE( pockets[0]->can_contain( *rock ).success() );
    REQUIRE_FALSE( pockets[0]->can_contain( *oversized ).success() );
    here.build_map_cache( 0 );
    here.update_visibility_cache( 0 );

    fp3d_inventory::operation action;
    action.kind = fp3d_inventory::operation_kind::insert;
    action.destination = can;
    action.destination_pocket = 0;
    action.best_effort = true;
    action.items = { { oversized, 1 }, { first, 1 }, { rock, 1 }, { last, 1 } };
    REQUIRE( fp3d_inventory::execute( action, you, here ) );
    process_activity( you );

    CHECK( here.i_at( origin + tripoint_rel_ms::west ).size() == 1 );
    CHECK( here.i_at( origin + tripoint_rel_ms::east ).size() == 1 );
    CHECK( here.i_at( origin + tripoint_rel_ms::north ).empty() );
    CHECK( here.i_at( origin + tripoint_rel_ms::south ).empty() );
    CHECK( pockets[0]->size() == 2 );
    CHECK( pockets[1]->empty() );
}

TEST_CASE( "fp3d_precise_pocket_keeps_partial_charges_and_revalidates_target",
           "[fp3d][inventory][pockets]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto p = you.pos_bub( here ) + tripoint_rel_ms::north;
    here.add_item_or_charges( p, item(
                                  itype_id( "test_watertight_open_sealed_multipocket_container_2x250ml" ) ) );
    auto stack = here.i_at( p );
    item_location can( map_cursor( p ), &*stack.begin() );
    auto pockets = can->get_all_contained_pockets();
    REQUIRE( pockets.size() >= 2 );
    pockets[0]->unseal();
    pockets[1]->unseal();
    item ammo( itype_id( "9mm" ), calendar::turn, 200 );
    const auto q = you.pos_bub( here );
    here.add_item_or_charges( q, ammo );
    const auto large_pos = q + tripoint_rel_ms::east;
    here.add_item_or_charges( large_pos, item( itype_id( "backpack" ) ) );
    auto source_stack = here.i_at( q );
    item_location source( map_cursor( q ), &*source_stack.begin() );
    here.build_map_cache( 0 );
    here.update_visibility_cache( 0 );
    auto large_stack = here.i_at( large_pos );
    item_location oversized( map_cursor( large_pos ), &*large_stack.begin() );
    fp3d_inventory::operation action;
    action.kind = fp3d_inventory::operation_kind::insert;
    action.destination = can;
    action.destination_pocket = 1;
    action.items.emplace_back( source, 200 );
    fp3d_inventory::operation rejected = action;
    rejected.items = { { oversized, 1 } };
    std::string insert_error;
    CHECK_FALSE( fp3d_inventory::can_insert( rejected, you, here, insert_error ) );
    CHECK_FALSE( insert_error.empty() );
    const int moves_before_rejection = you.get_moves();
    CHECK_FALSE( fp3d_inventory::execute( rejected, you, here, &insert_error ) );
    CHECK( you.get_moves() == moves_before_rejection );
    CHECK( you.activity.is_null() );
    CHECK( oversized );
    REQUIRE( fp3d_inventory::execute( action, you, here ) );
    SECTION( "partial_transfer_only_uses_selected_pocket" ) {
        process_activity( you );
        CHECK( pockets[0]->empty() );
        REQUIRE( pockets[1]->size() == 1 );
        const int moved = pockets[1]->all_items_top().front()->charges;
        CHECK( moved > 0 );
        CHECK( moved < 200 );
        REQUIRE( source );
        CHECK( source->charges + moved == 200 );
    }
    SECTION( "sealed_after_scheduling_does_not_redirect_items" ) {
        ammo.charges = 1;
        REQUIRE( pockets[1]->insert_item( ammo ).success() );
        REQUIRE( pockets[1]->seal() );
        process_activity( you );
        CHECK( pockets[0]->empty() );
        REQUIRE( source );
        CHECK( source->charges == 200 );
        CHECK( pockets[1]->all_items_top().front()->charges == 1 );
    }
    SECTION( "removed_destination_leaves_source_intact" ) {
        can.remove_item();
        process_activity( you );
        REQUIRE( source );
        CHECK( source->charges == 200 );
        CHECK( you.activity.is_null() );
    }
}


TEST_CASE( "multiplayer_quick_pickup_distinguishes_zero_one_and_multiple_items",
           "[fp3d][inventory][guest_quick_pickup]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar guest;
    guest.set_body();
    guest.normalize();
    map &here = get_map();
    const tripoint_bub_ms feet( 65, 65, 0 );
    const tripoint_bub_ms next( 66, 65, 0 );
    guest.setpos( here, feet );
    REQUIRE( guest.wear_item( item( itype_id( "backpack" ) ), false ) );
    fp3d_inventory::hotbar bar;
    const fp3d_inventory::scoped_hotbar use( bar );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    fp3d_multiplayer::inventory_session server;
    const auto ask = [&]( const std::string &request ) {
        server.next_request = {};
        return server.handle( guest, here, request );
    };

    REQUIRE( here.add_item_or_charges_ret_loc( tripoint_bub_ms( 69, 65, 0 ),
             item( itype_id( "rock" ) ) ) );
    CHECK( ask( "quick_pickup:1" ) == "nearby:1:" + std::string( _( "There is nothing to pick up." ) ) );
    CHECK( server.revision == 0 );
    CHECK( ask( "quick_pickup:not-a-serial" ).empty() );

    item bag( itype_id( "backpack" ) );
    REQUIRE( bag.put_in( item( itype_id( "rock" ) ), pocket_type::CONTAINER ).success() );
    const auto ground_bag = here.add_item_or_charges_ret_loc( feet, bag );
    REQUIRE( ground_bag );
    // The item inside the bag must not turn a single pickup into multiple items.
    const auto offered = ask( "nearby_pickup:2" );
    REQUIRE( offered.compare( 0, 9, "nearby:2:" ) == 0 );
    fp3d_multiplayer::inventory_snapshot browse;
    REQUIRE( browse.read( offered.substr( 9 ) ) );
    CHECK( ground_bag );
    CHECK( ask( "quick_pickup:3" ) == "nearby:3:" );
    CHECK_FALSE( ground_bag );

    const auto first = here.add_item_or_charges_ret_loc( feet, item( itype_id( "rock" ) ) );
    const auto second = here.add_item_or_charges_ret_loc( next, item( itype_id( "rock" ) ) );
    REQUIRE( first );
    REQUIRE( second );
    const auto response = ask( "quick_pickup:4" );
    REQUIRE( response.compare( 0, 9, "nearby:4:" ) == 0 );
    fp3d_multiplayer::inventory_snapshot panel;
    REQUIRE( panel.read( response.substr( 9 ) ) );
    CHECK( first );
    CHECK( second );
    CHECK( std::count_if( panel.view.entries.begin(), panel.view.entries.end(), []( const auto &entry ) {
        return entry.nearby;
    } ) == 2 );
}

#endif
