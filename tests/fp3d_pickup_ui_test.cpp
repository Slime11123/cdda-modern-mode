#include "fp3d_interaction.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include "avatar.h"
#include "calendar.h"
#include "cata_catch.h"
#include "fp3d_inventory.h"
#include "fp3d_snapshot.h"
#include "item.h"
#include "map.h"
#include "map_helpers.h"
#include "player_helpers.h"
#include "rng.h"
#include "cata_scope_helpers.h"
#include "map_selector.h"
#include "options_helpers.h"
#include "weather.h"
#include "weather_type.h"

TEST_CASE( "realtime_wield_stows_or_keeps_the_current_item_without_dropping_it",
           "[realtime_wield_swap]" )
{
    clear_map();
    clear_avatar();
    set_time_to_day();
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms tile( 65, 65, 0 );
    you.setpos( here, tile );
    here.build_map_cache( 0, true );
    fp3d_inventory::clear_slots();
    on_out_of_scope restore_slots( [] { fp3d_inventory::clear_slots(); } );
    const itype_id rock( "rock" );
    const itype_id backpack( "backpack" );
    const itype_id rag( "string_6" );
    auto ground = [&]( const itype_id &type ) {
        item value( type, calendar::turn );
        item &placed = here.add_item_or_charges( tile, value );
        return item_location( map_cursor( tile ), &placed );
    };
    auto swap = [&]( const item_location &target ) {
        fp3d_inventory::operation op;
        op.kind = fp3d_inventory::operation_kind::wield;
        op.items.emplace_back( target, 0 );
        return fp3d_inventory::wield_realtime( op, you, here );
    };

    SECTION( "A regular item cannot be switched with no place to store it" ) {
        you.set_wielded_item( item( rock, calendar::turn ) );
        item_location replacement = ground( rag );
        CHECK_FALSE( swap( replacement ).empty() );
        REQUIRE( you.get_wielded_item() );
        CHECK( you.get_wielded_item()->typeId() == rock );
        REQUIRE( replacement );
        CHECK( replacement->typeId() == rag );
        CHECK( here.i_at( tile ).size() == 1 );
    }

    SECTION( "A held backpack can be worn on the back" ) {
        you.set_wielded_item( item( backpack, calendar::turn ) );
        item_location replacement = ground( rock );
        REQUIRE( swap( replacement ).empty() );
        REQUIRE( you.get_wielded_item() );
        CHECK( you.get_wielded_item()->typeId() == rock );
        CHECK( you.amount_worn( backpack ) == 1 );
        CHECK( here.i_at( tile ).empty() );
    }

    SECTION( "Two registered items stay on their original slots after switching twice" ) {
        REQUIRE( you.wear_item( item( backpack, calendar::turn ), false ) );
        you.set_wielded_item( item( rock, calendar::turn ) );
        const auto stored_rag = you.try_add( item( rag, calendar::turn ), nullptr, nullptr, false );
        REQUIRE( stored_rag );
        fp3d_inventory::assign_slot( 0, you.get_wielded_item() );
        fp3d_inventory::assign_slot( 1, stored_rag );
        const auto next = fp3d_inventory::select_slot( 1, you, false );
        REQUIRE( next );
        CHECK( fp3d_inventory::active_slot() == 0 );
        REQUIRE( fp3d_inventory::wield_realtime( *next, you, here ).empty() );
        CHECK( you.get_wielded_item()->typeId() == rag );
        CHECK( fp3d_inventory::active_slot() == 1 );
        const auto back = fp3d_inventory::select_slot( 0, you, false );
        REQUIRE( back );
        REQUIRE( fp3d_inventory::wield_realtime( *back, you, here ).empty() );
        CHECK( you.get_wielded_item()->typeId() == rock );
        CHECK( fp3d_inventory::active_slot() == 0 );
        CHECK( here.i_at( tile ).empty() );
    }
}

TEST_CASE( "fp3d_direction_selection_keeps_waiting_until_a_reachable_object_is_selected",
           "[fp3d][interaction]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto near = you.pos_bub( here ) + tripoint_rel_ms::north;
    const auto far = near + tripoint_rel_ms::north;
    const furn_str_id rack( "f_rack" );
    here.furn_set( near, rack );
    here.furn_set( far, rack );
    fp3d_snapshot::prepare_view( you, here );
    const fp3d_targeting::target furniture{
        you.pos_abs(), here.get_abs( near ), fp3d_targeting::kind::furniture, rack.str()
    };
    const fp3d_targeting::target too_far{
        you.pos_abs(), here.get_abs( far ), fp3d_targeting::kind::furniture, rack.str()
    };
    REQUIRE( fp3d_interaction::begin_direction_selection( ACTION_GRAB ) );
    CHECK( fp3d_interaction::direction_selection_accepts( furniture, you, here ) );
    CHECK_FALSE( fp3d_interaction::direction_selection_accepts( too_far, you, here ) );
    CHECK_FALSE( fp3d_interaction::confirm_direction_selection( std::nullopt, you, here, true ) );
    CHECK_FALSE( fp3d_interaction::confirm_direction_selection( too_far, you, here, true ) );
    CHECK( fp3d_interaction::direction_selection_pending() );
    const auto selection = fp3d_interaction::confirm_direction_selection( furniture, you, here, true );
    REQUIRE( selection );
    CHECK( selection->action == ACTION_GRAB );
    CHECK( selection->position == near );
    CHECK_FALSE( fp3d_interaction::direction_selection_pending() );
    CHECK_FALSE( fp3d_interaction::confirm_direction_selection( furniture, you, here, true ) );

    REQUIRE( fp3d_interaction::begin_direction_selection( ACTION_GRAB ) );
    const auto reticle = fp3d_interaction::resolve( "FP3D_INTERACT", furniture, you, here );
    REQUIRE( reticle );
    CHECK( reticle->position == near );
}

TEST_CASE( "fp3d_pickup_sources_include_empty_and_stocked_display_furniture",
           "[fp3d][inventory][pickup]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto pos = you.pos_bub( here );
    const auto rack = pos + tripoint_rel_ms::north;
    const auto case_open = pos + tripoint_rel_ms::east;
    const auto case_sealed = pos + tripoint_rel_ms::west;
    here.furn_set( rack, furn_str_id( "f_rack" ) );
    here.furn_set( case_open, furn_str_id( "f_displaycase_o" ) );
    here.furn_set( case_sealed, furn_str_id( "f_displaycase" ) );
    here.add_item_or_charges( case_open, item( itype_id( "bandages" ) ) );
    fp3d_snapshot::prepare_view( you, here );
    const auto view = fp3d_inventory::capture( you, here );
    const auto source = [&]( const tripoint_bub_ms &p ) {
        return std::find_if( view.groups.begin(), view.groups.end(), [&]( const auto &group ) {
            return group.tile == here.get_abs( p ) && !group.source_sprite.empty();
        } );
    };
    REQUIRE( source( rack ) != view.groups.end() );
    CHECK( source( rack )->source_sprite == "f_rack" );
    CHECK( source( rack )->entries.empty() );
    REQUIRE( source( case_open ) != view.groups.end() );
    CHECK( source( case_open )->source_sprite == "f_displaycase_o" );
    CHECK( source( case_open )->entries.size() == 1 );
    CHECK( source( case_sealed ) == view.groups.end() );
}



TEST_CASE( "context_dropdown_keeps_inspection_pickup_and_both_smash_targets_distinct",
           "[right_click_smart]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms start( 65, 65, 0 );
    const auto rack = start + tripoint_rel_ms::east;
    const auto garden = start + tripoint_rel_ms::south;
    const auto ground = start + tripoint_rel_ms::north;
    you.setpos( here, start );
    here.furn_set( rack, furn_str_id( "f_rack" ) );
    here.furn_set( garden, furn_str_id( "f_plant_harvest" ) );
    here.add_item_or_charges( rack, item::make_corpse( mtype_id( "mon_zombie" ), calendar::turn ) );
    here.add_item_or_charges( ground, item( itype_id( "backpack" ), calendar::turn ) );
    fp3d_snapshot::prepare_view( you, here );
    const auto get = []( const auto &entries, std::string_view command ) {
        return std::find_if( entries.begin(), entries.end(), [&]( const auto &entry ) {
            return entry.command && entry.command == command;
        } );
    };

    const auto rack_entries = fp3d_interaction::context_2d_entries( rack, you, here );
    const auto inspect = get( rack_entries, "FP3D_OBJECT_INSPECT" );
    REQUIRE( inspect != rack_entries.end() );
    CHECK( inspect->action == ACTION_EXAMINE );
    REQUIRE( std::any_of( rack_entries.begin(), rack_entries.end(), []( const auto &entry ) {
        return entry.action == ACTION_PICKUP && entry.enabled;
    } ) );
    REQUIRE( get( rack_entries, "FP3D_OBJECT_SMASH" ) != rack_entries.end() );
    REQUIRE( get( rack_entries, "FP3D_PULP" ) != rack_entries.end() );
    const auto inspection = fp3d_interaction::resolve_2d_choice( *inspect, rack, you, here );
    REQUIRE( inspection );
    CHECK( inspection->action == ACTION_EXAMINE );

    const auto crops = fp3d_interaction::context_2d_entries( garden, you, here );
    REQUIRE( get( crops, "FP3D_OBJECT_USE" ) != crops.end() );
    const auto item_choices = fp3d_interaction::context_2d_entries( ground, you, here );
    REQUIRE( get( item_choices, "FP3D_ITEM_HOLD" ) != item_choices.end() );
    REQUIRE( get( item_choices, "FP3D_ITEM_WEAR" ) != item_choices.end() );
    here.add_item_or_charges( ground, item( itype_id( "rock" ), calendar::turn ) );
    const auto pile = fp3d_interaction::context_2d_entries( ground, you, here );
    CHECK( get( pile, "FP3D_ITEM_HOLD" ) == pile.end() );
}

TEST_CASE( "right_click_closed_curtains_requests_a_targeted_peek",
           "[fp3d][interaction][pickup]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms room( 65, 65, 0 );
    const auto window = room + tripoint_rel_ms::north;
    you.setpos( here, room );
    here.ter_set( room, ter_str_id( "t_floor" ) );
    here.ter_set( window, ter_str_id( "t_curtains" ) );
    fp3d_snapshot::prepare_view( you, here );
    const auto entries = fp3d_interaction::context_2d_entries( window, you, here );
    const auto choice = std::find_if( entries.begin(), entries.end(), []( const auto &entry ) {
        return entry.action == ACTION_PEEK;
    } );
    REQUIRE( choice != entries.end() );
    const auto request = fp3d_interaction::resolve_2d_choice( *choice, window, you, here );
    REQUIRE( request );
    CHECK( request->action == ACTION_PEEK );
    CHECK( request->position == window );
}

TEST_CASE( "fp3d_E_single_item_uses_native_automatic_pockets_and_keeps_charges",
           "[fp3d][interaction][pickup]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    you.wear_item( item( itype_id( "backpack" ) ), false );
    const auto p = you.pos_bub( here ) + tripoint_rel_ms::north;
    item object( itype_id( "aspirin" ) );
    object.charges = 7;
    here.add_item_or_charges( p, object );
    fp3d_snapshot::prepare_view( you, here );
    const auto scene = fp3d_snapshot::capture( you, here );
    // The avatar's own tile sprite is published for the overhead camera only;
    // world content here is exactly the one ground item.
    REQUIRE( std::count_if( scene.sprites.begin(), scene.sprites.end(),
    []( const auto & sprite ) {
        return !sprite.is_avatar;
    } ) == 1 );
    CHECK_FALSE( scene.sprites.front().multiple_items );
    const auto tile_hit = fp3d_interaction::tile_target( p, you, here );
    REQUIRE( tile_hit );
    CHECK( fp3d_interaction::prefer_pickup_on_interact( here, *tile_hit ) );
    const auto target = fp3d_targeting::ray( scene, 0, 55 );
    REQUIRE( target );
    const auto before_time = calendar::turn;
    const auto before_moves = you.get_moves();
    const auto before_rng = rng_get_engine();
    const auto request = fp3d_interaction::resolve( "FP3D_INTERACT", target, you, here );
    REQUIRE( request );
    CHECK( request->action == ACTION_PICKUP );
    CHECK( request->quick_pickup );
    CHECK( request->targeted_pickup );
    CHECK_FALSE( you.activity );
    CHECK( calendar::turn == before_time );
    CHECK( you.get_moves() == before_moves );
    CHECK( rng_get_engine() == before_rng );
    REQUIRE( fp3d_interaction::quick_pickup( you, here, p, true ) );
    process_activity( you );
    CHECK( here.i_at( p ).empty() );
    const auto held = you.all_items_loc();
    const auto found = std::find_if( held.begin(), held.end(), []( const item_location & loc ) {
        return loc && loc->typeId() == itype_id( "aspirin" );
    } );
    REQUIRE( found != held.end() );
    CHECK( ( *found )->charges == 7 );
    REQUIRE( found->has_parent() );
    CHECK( found->parent_item()->typeId() == itype_id( "backpack" ) );
}

TEST_CASE( "fp3d_pickup_view_limits_sources_and_tracks_native_multiple_item_visibility",
           "[fp3d][interaction][pickup]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    you.wear_item( item( itype_id( "backpack" ) ), false );
    const auto p = you.pos_bub( here ) + tripoint_rel_ms::north;
    const auto other = you.pos_bub( here ) + tripoint_rel_ms::east;
    here.add_item_or_charges( p, item( itype_id( "rock" ) ) );
    here.add_item_or_charges( p, item( itype_id( "bandages" ) ) );
    here.add_item_or_charges( other, item( itype_id( "crowbar" ) ) );
    fp3d_snapshot::prepare_view( you, here );
    const auto before_time = calendar::turn;
    const auto before_moves = you.get_moves();
    const auto before_rng = rng_get_engine();
    const auto view = fp3d_inventory::capture( you, here, here.get_abs( p ) );
    int nearby_items = 0;
    bool backpack = false;
    for( const auto &entry : view.entries ) {
        if( entry.nearby ) {
            CHECK( entry.location.pos_bub( here ) == p );
            CHECK( entry.location->typeId() != itype_id( "crowbar" ) );
            ++nearby_items;
        } else {
            backpack = backpack || entry.location->typeId() == itype_id( "backpack" );
        }
    }
    CHECK( nearby_items == 2 );
    CHECK( backpack );
    const auto image_at = [&]( const fp3d_snapshot::scene_snapshot & scene ) {
        return std::find_if( scene.sprites.begin(), scene.sprites.end(), [&]( const auto & image ) {
            return image.kind == fp3d_snapshot::sprite_kind::item && image.position == here.get_abs( p );
        } );
    };
    auto scene = fp3d_snapshot::capture( you, here );
    REQUIRE( image_at( scene ) != scene.sprites.end() );
    CHECK( image_at( scene )->multiple_items );
    const auto target = fp3d_targeting::ray( scene, 0, 55 );
    REQUIRE( target );
    const auto request = fp3d_interaction::resolve( "FP3D_INTERACT", target, you, here );
    REQUIRE( request );
    CHECK( request->action == ACTION_PICKUP );
    CHECK( request->quick_pickup );
    CHECK( request->targeted_pickup );
    const auto quick_request = fp3d_interaction::resolve( "FP3D_PICKUP", target, you, here );
    REQUIRE( quick_request );
    CHECK( quick_request->targeted_pickup );
    here.i_at( p ).erase( here.i_at( p ).begin() );
    scene = fp3d_snapshot::capture( you, here );
    REQUIRE( image_at( scene ) != scene.sprites.end() );
    CHECK_FALSE( image_at( scene )->multiple_items );
    here.furn_set( p, furn_str_id( "f_crate_c" ) );
    fp3d_snapshot::prepare_view( you, here );
    scene = fp3d_snapshot::capture( you, here );
    CHECK( image_at( scene ) == scene.sprites.end() );
    const auto closed = fp3d_inventory::capture( you, here, here.get_abs( p ) );
    CHECK( std::none_of( closed.entries.begin(), closed.entries.end(), []( const auto & entry ) {
        return entry.nearby;
    } ) );
    CHECK( calendar::turn == before_time );
    CHECK( you.get_moves() == before_moves );
    CHECK( rng_get_engine() == before_rng );
}
#endif
