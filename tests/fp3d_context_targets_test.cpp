#include "fp3d_ui_language.h"
#include "fp3d_interaction.h"
#include "fp3d_curtain_sight.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include <sstream>
#include "activity_actor_definitions.h"
#include "avatar.h"
#include "fp3d_inventory.h"
#include "level_cache.h"
#include "realtime_sight.h"
#include "avatar_action.h"
#include "calendar.h"
#include "cata_catch.h"
#include "creature_tracker.h"
#include "fp3d_compositor.h"
#include "fp3d_hud.h"
#include "fp3d_peer_view.h"
#include "gates.h"
#include "fp3d_realtime_approach.h"
#include "options_helpers.h"
#include "realtime_player_simulation.h"
#include "realtime_door_activity.h"
#include "scent_map.h"
#include "timed_event.h"
#include "veh_type.h"
#include "vehicle.h"
#include "weather.h"
#include "weather_type.h"
#include "fp3d_snapshot.h"
#include "game.h"
#include "json.h"
#include "json_loader.h"
#include "map.h"
#include "field_type.h"
#include "map_helpers.h"
#include "monster.h"
#include "npc.h"
#include "cata_scope_helpers.h"
#include "player_helpers.h"
#include "rng.h"
#include "item.h"

TEST_CASE( "fp3d_stair_wheel_uses_terrain_flags_and_requires_standing_on_stairs",
           "[fp3d][interaction][stairs]" )
{
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto standing = you.pos_bub( here );
    for( const auto &id : { "t_stairs_up", "t_stairs_down", "t_floor" } ) {
        here.ter_set( standing, ter_str_id( id ) );
        const fp3d_targeting::target target{ you.pos_abs(), you.pos_abs(),
                                            fp3d_targeting::kind::terrain, id };
        const auto clock = calendar::turn;
        const auto engine = rng_get_engine();
        const int moves = you.get_moves();
        const auto choices = fp3d_interaction::context_entries( target, you, here );
        const auto up = fp3d_interaction::resolve( "FP3D_STAIRS_UP", target, you, here );
        const auto down = fp3d_interaction::resolve( "FP3D_STAIRS_DOWN", target, you, here );
        CHECK( static_cast<bool>( up ) == ( std::string( id ) == "t_stairs_up" ) );
        CHECK( static_cast<bool>( down ) == ( std::string( id ) == "t_stairs_down" ) );
        if( up ) { CHECK( up->action == ACTION_MOVE_UP ); }
        if( down ) { CHECK( down->action == ACTION_MOVE_DOWN ); }
        if( std::string( id ) != "t_floor" ) {
            CHECK( choices[0].visible );
            CHECK( choices[1].visible );
            CHECK( choices[0].enabled == static_cast<bool>( up ) );
            CHECK( choices[1].enabled == static_cast<bool>( down ) );
            CHECK_FALSE( choices[2].visible );
        }
        CHECK( calendar::turn == clock );
        CHECK( you.get_moves() == moves );
        CHECK( rng_get_engine() == engine );
    }
    const auto adjacent = standing + tripoint_rel_ms::north;
    here.ter_set( adjacent, ter_str_id( "t_stairs_up" ) );
    here.build_map_cache( 0 );
    here.update_visibility_cache( 0 );
    const fp3d_targeting::target target{ you.pos_abs(), here.get_abs( adjacent ),
                                        fp3d_targeting::kind::terrain, "t_stairs_up" };
    const auto choices = fp3d_interaction::context_entries( target, you, here );
    CHECK_FALSE( choices[0].enabled );
    CHECK_FALSE( choices[1].enabled );
    REQUIRE( choices[2].enabled );
    CHECK( choices[2].action == ACTION_MOVE_FORTH );
    CHECK_FALSE( fp3d_interaction::resolve( "FP3D_STAIRS_UP", target, you, here ) );
    const auto scene = fp3d_snapshot::capture( you, here );
    CHECK( std::find( scene.interactable.begin(), scene.interactable.end(),
                      target.position ) != scene.interactable.end() );
}

TEST_CASE( "realtime_ledge_offers_interaction_instead_of_a_walk_into_air",
           "[fp3d][context_2d][glide]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    const tripoint_bub_ms standing( 65, 65, 0 );
    const auto edge = standing + tripoint_rel_ms::east;
    const auto original = here.ter( edge );
    on_out_of_scope restore( [&] {
        here.ter_set( edge, original );
        tracker.set_continuous_projection( previous );
    } );
    you.setpos( here, standing );
    here.ter_set( edge, ter_id( "t_open_air" ) );
    tracker.set_continuous_projection( true );
    fp3d_snapshot::prepare_view( you, here );
    const auto picked = fp3d_interaction::tile_target( edge, you, here );
    REQUIRE( picked );
    const auto options = fp3d_interaction::context_2d_entries( edge, you, here, &*picked );
    REQUIRE_FALSE( options.empty() );
    CHECK_FALSE( options.front().enabled );
    const auto *choice = fp3d_interaction::default_context_entry( options );
    REQUIRE( choice );
    CHECK( choice->action == ACTION_EXAMINE );
    REQUIRE( choice->command );
    CHECK( std::string( choice->command ) == "FP3D_OBJECT_USE" );
}

TEST_CASE( "shallow_water_offers_collection_and_laundry", "[maintenance_menu][context_2d]" )
{
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    auto &you = get_avatar();
    auto &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto p = you.pos_bub( here ) + tripoint::east;
    here.ter_set( p, ter_str_id( "t_water_sh" ) );
    fp3d_snapshot::prepare_view( you, here );
    const auto choices = fp3d_interaction::context_2d_entries( p, you, here );
    for( const std::string name : { "FP3D_WATER_SOURCE", "FP3D_WASH_ITEMS" } ) {
        CAPTURE( name );
        CHECK( std::any_of( choices.begin(), choices.end(), [&]( const auto &entry ) {
            return entry.enabled && entry.command && name == entry.command;
        } ) );
    }
}

TEST_CASE( "adjacent_fire_offers_cooking_only_while_lit", "[fp3d][context_2d][crafting]" )
{
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    auto &you = get_avatar();
    auto &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto p = you.pos_bub( here ) + tripoint::east;
    here.ter_set( p, ter_str_id( "t_floor" ) );
    const auto cook = [&] {
        fp3d_snapshot::prepare_view( you, here );
        const auto choices = fp3d_interaction::context_2d_entries( p, you, here );
        return std::any_of( choices.begin(), choices.end(), []( const auto &entry ) {
            return entry.action == ACTION_CRAFT && entry.enabled;
        } );
    };
    CHECK_FALSE( cook() );
    here.add_field( p, fd_fire.id(), 1 );
    CHECK( cook() );
    here.remove_field( p, fd_fire.id() );
    CHECK_FALSE( cook() );
}

TEST_CASE( "modern_context_vertical_entries_cover_stairs_and_downspouts",
           "[fp3d][context_2d][stairs]" )
{
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto p = you.pos_bub( here );
    for( const auto &id : { "t_stairs_up", "t_stairs_down", "t_gutter_downspout",
                            "t_gutter_drop", "t_floor" } ) {
        here.ter_set( p, ter_str_id( id ) );
        fp3d_snapshot::prepare_view( you, here );
        const auto choices = fp3d_interaction::context_2d_entries( p, you, here );
        const std::string terrain = id;
        const bool up = terrain == "t_stairs_up" || terrain == "t_gutter_downspout";
        const bool down = terrain == "t_stairs_down" || terrain == "t_gutter_drop";
        for( const auto action : { ACTION_MOVE_UP, ACTION_MOVE_DOWN } ) {
            const auto it = std::find_if( choices.begin(), choices.end(), [&]( const auto &entry ) {
                return entry.action == action;
            } );
            const bool expected = action == ACTION_MOVE_UP ? up : down;
            CHECK( ( it != choices.end() ) == expected );
            if( expected && it != choices.end() ) {
                REQUIRE( it->enabled );
                const auto intent = fp3d_interaction::resolve_2d_choice( *it, p, you, here );
                REQUIRE( intent );
                CHECK( intent->action == action );
                CHECK_FALSE( intent->position );
                CHECK( you.pos_bub( here ) == p );
            }
        }
    }
}
TEST_CASE( "fp3d_stair_requests_use_native_vertical_movement", "[fp3d][interaction][stairs]" )
{
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto origin = you.pos_abs();
    here.ter_set( you.pos_bub( here ), ter_str_id( "t_stairs_up" ) );
    here.ter_set( you.pos_bub( here ) + tripoint_rel_ms::above, ter_str_id( "t_stairs_down" ) );
    here.build_map_cache( 0 );
    const fp3d_targeting::target target{ origin, origin, fp3d_targeting::kind::terrain, "t_stairs_up" };
    const auto up = fp3d_interaction::resolve( "FP3D_STAIRS_UP", target, you, here );
    REQUIRE( up );
    REQUIRE( up->action == ACTION_MOVE_UP );
    const int moves = you.get_moves();
    g->vertical_move( 1, false );
    CHECK( you.pos_abs() == origin + tripoint_rel_ms::above );
    CHECK( you.get_moves() < moves );
    CHECK_FALSE( fp3d_interaction::resolve( "FP3D_STAIRS_UP", target, you, here ) );
    const fp3d_targeting::target upper{ you.pos_abs(), you.pos_abs(),
                                       fp3d_targeting::kind::terrain, "t_stairs_down" };
    const auto down = fp3d_interaction::resolve( "FP3D_STAIRS_DOWN", upper, you, here );
    REQUIRE( down );
    REQUIRE( down->action == ACTION_MOVE_DOWN );
    g->vertical_move( -1, false );
    CHECK( you.pos_abs() == origin );
}

TEST_CASE( "fp3d_object_context_contains_object_actions_and_never_npc_commands",
           "[fp3d][interaction]" )
{
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto cabinet = you.pos_bub( here ) + tripoint_rel_ms::north;
    here.ter_set( cabinet, ter_str_id( "t_floor" ) );
    here.furn_set( cabinet, furn_str_id( "f_locker" ) );
    here.build_map_cache( 0 );
    here.update_visibility_cache( 0 );
    const auto engine = rng_get_engine();
    const int moves = you.get_moves();
    const auto clock = calendar::turn;
    const fp3d_targeting::target target{ you.pos_abs(), here.get_abs( cabinet ),
                                         fp3d_targeting::kind::terrain, here.ter( cabinet ).id().str() };
    const auto choices = fp3d_interaction::context_entries( target, you, here );
    REQUIRE( choices[3].visible );
    CHECK( choices[3].enabled );
    CHECK_FALSE( choices[2].visible );
    CHECK_FALSE( choices[5].visible );
    REQUIRE( choices[6].visible );
    CHECK( choices[6].enabled );
    CHECK( choices[6].action == ACTION_GRAB );
    CHECK_FALSE( choices[6].command );
    CHECK( rng_get_engine() == engine );
    CHECK( you.get_moves() == moves );
    CHECK( calendar::turn == clock );
}

TEST_CASE( "fp3d_realtime_object_menu_keeps_single_and_repeat_separate", "[fp3d][interaction]" )
{
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    avatar &you = get_avatar();
    auto &tracker = get_creature_tracker();
    const bool original = tracker.continuous_projection();
    on_out_of_scope restore( [&]() { tracker.set_continuous_projection( original ); } );
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto tile = you.pos_bub( here ) + tripoint_rel_ms::north;
    here.furn_set( tile, furn_str_id( "f_locker" ) );
    fp3d_snapshot::prepare_view( you, here );
    for( bool live : { false, true } ) {
        tracker.set_continuous_projection( live );
        const auto choices = fp3d_interaction::context_2d_entries( tile, you, here );
        const auto has = [&]( const std::string &command ) {
            return std::any_of( choices.begin(), choices.end(), [&]( const auto &entry ) {
                return entry.command && entry.command == command && entry.action == ACTION_SMASH &&
                       entry.enabled;
            } );
        };
        CHECK( has( "FP3D_OBJECT_SMASH" ) );
        CHECK( has( "FP3D_REPEAT_SMASH" ) == live );
    }
}

TEST_CASE( "fp3d_realtime_autodoc_tap_operates_and_wheel_still_browses",
           "[fp3d][interaction][realtime][bionics]" )
{
    using namespace fp3d_interaction;
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms couch( 65, 65, 0 );
    const auto device = couch + tripoint_rel_ms::north;
    you.setpos( here, couch );
    here.furn_set( couch, furn_str_id( "f_autodoc_couch" ) );
    here.furn_set( device, furn_str_id( "f_autodoc" ) );
    fp3d_snapshot::prepare_view( you, here );
    const auto target = tile_target( device, you, here );
    REQUIRE( target );
    REQUIRE( browse_pickup_target( here, device ) );
    REQUIRE_FALSE( prefer_pickup_on_interact( here, *target ) );
    CHECK_FALSE( can_browse_on_tap( you, here, *target ) );
    const auto menu = context_2d_entries( device, you, here, &*target );
    const auto *tap = default_context_entry( menu, prefer_pickup_on_interact( here, *target ) );
    REQUIRE( tap );
    CHECK( tap->action == ACTION_EXAMINE );
    REQUIRE( tap->command );
    CHECK( std::string( tap->command ) == "FP3D_OBJECT_USE" );
    CHECK( std::any_of( menu.begin(), menu.end(), []( const auto &entry ) {
        return entry.action == ACTION_PICKUP && entry.visible && entry.enabled;
    } ) );
}

TEST_CASE( "fp3d_realtime_maple_interaction_keeps_the_spile_attached",
           "[fp3d][interaction][realtime][farm]" )
{
    using namespace fp3d_interaction;
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    tracker.set_continuous_projection( true );
    on_out_of_scope restore( [&] { tracker.set_continuous_projection( previous ); } );
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto tile = you.pos_bub( here ) + tripoint_rel_ms::north;
    here.ter_set( tile, ter_str_id( "t_tree_maple_tapped" ) );
    item &spile = here.add_item( tile, item( itype_id( "tree_spile" ) ) );
    REQUIRE_FALSE( spile.is_null() );
    const bool extra = GENERATE( false, true );
    if( extra ) {
        here.add_item( tile, item( itype_id( "rock" ) ) );
    }
    fp3d_snapshot::prepare_view( you, here );
    const auto target = tile_target( tile, you, here );
    REQUIRE( target );
    CHECK_FALSE( can_browse_on_tap( you, here, *target ) );
    const auto menu = context_2d_entries( tile, you, here, &*target );
    const auto *tap = default_context_entry( menu, prefer_pickup_on_interact( here, *target ) );
    REQUIRE( tap );
    CHECK( tap->action == ACTION_EXAMINE );
    REQUIRE( tap->command );
    CHECK( std::string( tap->command ) == "FP3D_OBJECT_USE" );
    const fp3d_targeting::target trunk{ you.pos_abs(), here.get_abs( tile ),
                                       fp3d_targeting::kind::terrain, "t_tree_maple_tapped" };
    const auto aimed = realtime_camera_target( here, you, trunk );
    REQUIRE( aimed );
    CHECK( aimed->type == fp3d_targeting::kind::terrain );
    const target_binding original( here, *aimed );
    CHECK( original.matches( here, *aimed, {} ) );
    const auto view = fp3d_inventory::capture( you, here, here.get_abs( tile ), true );
    CHECK( std::none_of( view.entries.begin(), view.entries.end(), [&]( const auto &entry ) {
        return entry.location.get_item() == &spile;
    } ) );
    CHECK( std::any_of( view.entries.begin(), view.entries.end(), []( const auto &entry ) {
        return entry.location && entry.location->typeId() == itype_id( "rock" );
    } ) == extra );
    here.ter_set( tile, ter_str_id( "t_tree_maple" ) );
    here.ter_set( tile, ter_str_id( "t_tree_maple_tapped" ) );
    CHECK_FALSE( original.matches( here, *aimed, {} ) );
}

TEST_CASE( "fp3d_realtime_tap_uses_devices_and_keeps_explicit_pickup",
           "[fp3d][interaction][realtime][liquid]" )
{
    using namespace fp3d_interaction;
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    tracker.set_continuous_projection( true );
    on_out_of_scope restore( [&] { tracker.set_continuous_projection( previous ); } );
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto tile = you.pos_bub( here ) + tripoint_rel_ms::north;
    const auto fixture = GENERATE( "f_fvat_empty", "f_fvat_wood_empty", "f_compost_empty",
                                   "f_fvat_full", "f_fvat_wood_full", "f_compost_full",
                                   "f_wind_mill", "f_wind_mill_active", "f_water_mill", "f_water_mill_active",
                                   "f_smoking_rack", "f_smoking_rack_active", "f_metal_smoking_rack",
                                   "f_metal_smoking_rack_active", "f_kiln_empty", "f_kiln_full",
                                   "f_kiln_portable_empty", "f_kiln_portable_full", "f_kiln_metal_empty",
                                   "f_kiln_metal_full", "f_stook_empty", "f_stook_full" );
    here.furn_set( tile, furn_str_id( fixture ) );
    fp3d_snapshot::prepare_view( you, here );
    const auto target = tile_target( tile, you, here );
    REQUIRE( target );
    REQUIRE( has_pickup_storage( here, tile ) );
    REQUIRE_FALSE( prefer_pickup_on_interact( here, *target ) );
    CHECK_FALSE( can_browse_on_tap( you, here, *target ) );
    const auto menu = context_2d_entries( tile, you, here, &*target );
    const auto *tap = default_context_entry( menu, prefer_pickup_on_interact( here, *target ) );
    REQUIRE( tap );
    CHECK( tap->action == ACTION_EXAMINE );
    REQUIRE( tap->command );
    CHECK( std::string( tap->command ) == "FP3D_OBJECT_USE" );
    if( here.accessible_items( tile ) ) {
        CHECK( std::any_of( menu.begin(), menu.end(), []( const auto &entry ) {
            return entry.action == ACTION_PICKUP && entry.visible && entry.enabled;
        } ) );
        if( std::string( fixture ).find( "f_kiln_" ) == 0 ) {
            here.add_item( tile, item( itype_id( "charcoal" ), calendar::turn, 100 ) );
            CHECK( prefer_pickup_on_interact( here, *target ) );
        }
        tracker.set_continuous_projection( false );
        CHECK( prefer_pickup_on_interact( here, *target ) );
    }
}

TEST_CASE( "fp3d_realtime_machine_tap_opens_device_instead_of_looting_sealed_stock",
           "[fp3d][interaction][realtime][vending]" )
{
    using namespace fp3d_interaction;
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    tracker.set_continuous_projection( true );
    on_out_of_scope restore( [&] { tracker.set_continuous_projection( previous ); } );
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto tile = you.pos_bub( here ) + tripoint_rel_ms::north;
    const auto fixture = GENERATE( "f_vending_c", "f_vending_c_networked",
                                   "f_vending_reinforced", "f_vending_reinforced_networked",
                                   "f_atm", "f_aut_gas_console" );
    CAPTURE( fixture );
    here.furn_set( tile, furn_str_id( fixture ) );
    if( std::string( fixture ).find( "f_vending" ) == 0 ) {
        here.add_item_or_charges( tile, item( itype_id( "apple" ) ) );
        REQUIRE_FALSE( here.i_at( tile ).empty() );
    }
    fp3d_snapshot::prepare_view( you, here );
    const auto target = tile_target( tile, you, here );
    REQUIRE( target );
    REQUIRE_FALSE( prefer_pickup_on_interact( here, *target ) );
    CHECK_FALSE( can_browse_on_tap( you, here, *target ) );
    const auto menu = context_2d_entries( tile, you, here, &*target );
    const auto *tap = default_context_entry( menu );
    REQUIRE( tap );
    CHECK( tap->action == ACTION_EXAMINE );
    REQUIRE( tap->command );
    CHECK( std::string( tap->command ) == "FP3D_OBJECT_USE" );
    CHECK( std::none_of( menu.begin(), menu.end(), []( const auto &entry ) {
        return entry.action == ACTION_PICKUP && entry.visible && entry.enabled;
    } ) );
}

#if defined(_WIN32)
TEST_CASE( "guest_E_recognizes_storage_and_devices_without_an_item_token",
           "[fp3d][interaction][mp_eye]" )
{
    fp3d_multiplayer::peer_view view;
    auto &self = view.players.emplace_back();
    self.x = 1.5;
    self.y = 1.5;
    const tripoint_abs_ms pos( 2, 1, 0 );
    auto &tile = view.terrain.cells[{ pos.x(), pos.y() }];
    tile.first = "t_floor";
    tile.second = GENERATE( "f_locker", "f_bookcase", "f_vending_c", "f_vending_reinforced_networked" );
    tile.changed_at = ++view.terrain.version;
    view.inspect_tile( pos, true );
    REQUIRE( view.inspection );
    CHECK( view.inspection->prompt.find( fp3d_ui::text( "Press [E] to interact", "按[E]互动" ) ) == 0 );
}
#endif

TEST_CASE( "fp3d_realtime_container_tap_preserves_wheel_choices", "[fp3d][interaction][realtime]" )
{
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto cabinet = you.pos_bub( here ) + tripoint_rel_ms::north;
    here.ter_set( cabinet, ter_str_id( "t_floor" ) );
    here.furn_set( cabinet, furn_str_id( "f_locker" ) );
    SECTION( "empty" ) {
        REQUIRE( here.i_at( cabinet ).empty() );
    }
    SECTION( "one item" ) {
        here.add_item_or_charges( cabinet, item( itype_id( "rock" ) ) );
    }
    fp3d_snapshot::prepare_view( you, here );
    const auto target = fp3d_interaction::tile_target( cabinet, you, here );
    REQUIRE( target );
    REQUIRE( fp3d_interaction::has_pickup_storage( here, cabinet ) );
    REQUIRE( fp3d_interaction::prefer_pickup_on_interact( here, *target ) );
    CHECK( fp3d_interaction::can_browse_on_tap( you, here, *target ) );
    const fp3d_targeting::target floor_hit{ you.pos_abs(), here.get_abs( cabinet ),
                                           fp3d_targeting::kind::terrain, "t_floor" };
    const auto resolved = fp3d_interaction::realtime_camera_target( here, you, floor_hit );
    REQUIRE( resolved );
    CHECK( resolved->type == fp3d_targeting::kind::furniture );
    CHECK( resolved->id == "f_locker" );
    CHECK( fp3d_interaction::can_browse_on_tap( you, here, floor_hit ) );
    auto choices = fp3d_interaction::context_2d_entries( cabinet, you, here, &*target );
    choices.insert( choices.begin(), { "Examine", "", ACTION_EXAMINE, nullptr } );
    const auto *tap = fp3d_interaction::default_context_entry( choices, true );
    REQUIRE( tap );
    CHECK( tap->action == ACTION_PICKUP );
    CHECK( fp3d_interaction::default_context_entry( choices )->action == ACTION_EXAMINE );
    choices.insert( choices.begin(), { "Close", "", ACTION_CLOSE, nullptr } );
    CHECK( fp3d_interaction::default_context_entry( choices, true )->action == ACTION_PICKUP );
    choices.insert( choices.begin(), { "Open", "", ACTION_OPEN, nullptr } );
    CHECK( fp3d_interaction::default_context_entry( choices, true )->action == ACTION_OPEN );
    here.furn_set( cabinet, furn_str_id( "f_null" ) );
    CHECK_FALSE( fp3d_interaction::context_target_valid( *target, you, here ) );
}

TEST_CASE( "fp3d_realtime_fixed_storage_keeps_the_site_when_contents_change",
           "[fp3d][interaction][realtime]" )
{
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    tracker.set_continuous_projection( true );
    on_out_of_scope restore( [&] { tracker.set_continuous_projection( previous ); } );
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto tile = you.pos_bub( here ) + tripoint_rel_ms::north;
    here.ter_set( tile, ter_str_id( "t_rootcellar" ) );
    here.furn_set( tile, furn_str_id( "f_null" ) );
    fp3d_snapshot::prepare_view( you, here );
    const auto empty = fp3d_interaction::tile_target( tile, you, here );
    REQUIRE( empty );
    CHECK( fp3d_interaction::can_browse_on_tap( you, here, *empty ) );
    const auto bag = here.add_item_or_charges_ret_loc( tile, item( itype_id( "backpack" ) ) );
    REQUIRE( bag );
    const auto contents = fp3d_interaction::tile_target( tile, you, here );
    REQUIRE( contents );
    const auto target = fp3d_interaction::realtime_camera_target( here, you, contents );
    REQUIRE( target );
    CHECK( target->type == fp3d_targeting::kind::terrain );
    CHECK( target->id == "t_rootcellar" );
    const auto inventory = fp3d_inventory::capture( you, here, target->position, true );
    CHECK( std::any_of( inventory.groups.begin(), inventory.groups.end(), []( const auto &group ) {
        return group.nearby && group.source_sprite == "t_rootcellar";
    } ) );
    const fp3d_inventory::pickup_site site( here, tile );
    here.i_clear( tile );
    CHECK( site.matches( here ) );
    CHECK( fp3d_interaction::can_browse_on_tap( you, here, *target ) );
    const auto entries = fp3d_interaction::context_2d_entries( tile, you, here, &*target );
    CHECK( std::any_of( entries.begin(), entries.end(), []( const auto &entry ) {
        return entry.action == ACTION_PICKUP && entry.enabled && entry.visible;
    } ) );
    tracker.set_continuous_projection( false );
    CHECK_FALSE( fp3d_interaction::has_pickup_storage( here, tile ) );
    tracker.set_continuous_projection( true );
    here.ter_set( tile, ter_str_id( "t_floor" ) );
    CHECK_FALSE( site.matches( here ) );
    CHECK_FALSE( fp3d_interaction::can_browse_on_tap( you, here, *target ) );
}

TEST_CASE( "fp3d_realtime_dim_locker_keeps_tap_wheel_and_inventory_in_agreement",
           "[fp3d][interaction][realtime]" )
{
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    tracker.set_continuous_projection( true );
    on_out_of_scope restore( [&] { tracker.set_continuous_projection( previous ); } );
    avatar &you = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms origin( 65, 65, 0 );
    you.setpos( here, origin );
    const auto tile = origin + tripoint_rel_ms::north;
    here.ter_set( tile, ter_str_id( "t_floor" ) );
    here.furn_set( tile, furn_str_id( "f_locker" ) );
    const auto object = here.add_item_or_charges_ret_loc( tile, item( itype_id( "rock" ) ) );
    REQUIRE( object );
    fp3d_snapshot::prepare_view( you, here );
    auto &cache = here.access_cache( tile.z() );
    auto &light = cache.lm[tile.x()][tile.y()];
    auto &seen = cache.seen_cache[tile.x()][tile.y()];
    auto &camera = cache.camera_cache[tile.x()][tile.y()];
    auto &source = cache.sm[tile.x()][tile.y()];
    restore_on_out_of_scope restore_light( light );
    restore_on_out_of_scope restore_seen( seen );
    restore_on_out_of_scope restore_camera( camera );
    restore_on_out_of_scope restore_source( source );
    restore_on_out_of_scope restore_eye( cache.realtime_eye );
    cache.realtime_eye.reset();
    light.fill( 0.f );
    camera = source = 0.f;
    seen = 1.f;
    REQUIRE_FALSE( you.sees( here, tile ) );
    const fp3d_targeting::target hit{ you.pos_abs(), here.get_abs( tile ),
                                     fp3d_targeting::kind::furniture, "f_locker" };
    const auto check = [&]( bool allowed ) {
        CHECK( realtime::can_inspect_dim_storage( you, here, tile ) == allowed );
        CHECK( fp3d_interaction::can_browse_on_tap( you, here, hit ) == allowed );
        CHECK( fp3d_inventory::accessible( object, you, here ) == allowed );
        CHECK( realtime_transfer_reachable( object, you ) == allowed );
        const auto model = fp3d_inventory::capture( you, here, hit.position, true );
        CHECK( std::any_of( model.entries.begin(), model.entries.end(), [&]( const auto &entry ) {
            return entry.location == object;
        } ) == allowed );
    };
    check( true );
    const auto entries = fp3d_interaction::context_2d_entries( tile, you, here, &hit );
    CHECK( std::any_of( entries.begin(), entries.end(), []( const auto &entry ) {
        return entry.action == ACTION_PICKUP && entry.enabled && entry.visible;
    } ) );
    SECTION( "plain open shelves use the same adjacent visibility check" ) {
        here.furn_set( tile, furn_str_id( "f_bookcase" ) );
        const fp3d_targeting::target shelf{ you.pos_abs(), here.get_abs( tile ),
                                            fp3d_targeting::kind::furniture, "f_bookcase" };
        CHECK( fp3d_interaction::can_browse_on_tap( you, here, shelf ) );
        CHECK( fp3d_inventory::accessible( object, you, here ) );
        CHECK( realtime_transfer_reachable( object, you ) );
        seen = 0.f;
        CHECK_FALSE( fp3d_interaction::can_browse_on_tap( you, here, shelf ) );
        CHECK_FALSE( realtime_transfer_reachable( object, you ) );
    }
    SECTION( "occlusion still blocks the cabinet" ) {
        seen = 0.f;
        check( false );
    }
    SECTION( "the same light level never reveals loose objects on the floor" ) {
        here.furn_set( tile, furn_str_id( "f_null" ) );
        check( false );
    }
    SECTION( "classic lighting is unchanged" ) {
        tracker.set_continuous_projection( false );
        check( false );
    }
    SECTION( "blindness still blocks browsing" ) {
        you.add_effect( efftype_id( "blind" ), 1_hours );
        on_out_of_scope sight( [&] { you.remove_effect( efftype_id( "blind" ) ); } );
        check( false );
    }
}

TEST_CASE( "fp3d_realtime_locker_pick_survives_one_adjacent_step", "[fp3d][interaction][realtime]" )
{
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms origin( 65, 65, 0 );
    const auto cabinet = origin + tripoint_rel_ms::north;
    you.setpos( here, origin );
    here.furn_set( cabinet, furn_str_id( "f_locker" ) );
    fp3d_snapshot::prepare_view( you, here );
    auto target = fp3d_interaction::tile_target( cabinet, you, here );
    REQUIRE( target );
    REQUIRE( target->type == fp3d_targeting::kind::furniture );
    SECTION( "a replacement locker during a held E requires another press" ) {
        auto &tracker = get_creature_tracker();
        const bool previous = tracker.continuous_projection();
        on_out_of_scope restore( [&] { tracker.set_continuous_projection( previous ); } );
        tracker.set_continuous_projection( true );
        const fp3d_inventory::pickup_site pressed( here, cabinet );
        REQUIRE( pressed.matches( here ) );
        here.furn_set( cabinet + tripoint_rel_ms::east, furn_str_id( "f_locker" ) );
        here.add_item_or_charges( cabinet, item( itype_id( "rock" ) ) );
        CHECK( pressed.matches( here ) );
        here.furn_set( cabinet, furn_str_id( "f_null" ) );
        here.furn_set( cabinet, furn_str_id( "f_locker" ) );
        CHECK_FALSE( pressed.matches( here ) );
        CHECK( fp3d_inventory::pickup_site( here, cabinet ).matches( here ) );
    }
    SECTION( "contents change while E is held beside another locker" ) {
        const auto other = cabinet + tripoint_rel_ms::east;
        here.furn_set( other, furn_str_id( "f_locker" ) );
        here.add_item_or_charges( other, item( itype_id( "rock" ) ) );
        for( const bool empty : { false, true } ) {
            if( empty ) {
                here.i_clear( cabinet );
            } else {
                here.add_item_or_charges( cabinet, item( itype_id( "rock" ) ) );
            }
            fp3d_snapshot::prepare_view( you, here );
            REQUIRE( fp3d_interaction::refresh_realtime_fixture( *target, you, here ) );
            CHECK( target->position == here.get_abs( cabinet ) );
            const auto choices = fp3d_interaction::context_2d_entries( cabinet, you, here, &*target );
            REQUIRE( fp3d_interaction::browse_pickup_target( here, cabinet ) );
            const auto *tap = fp3d_interaction::default_context_entry( choices, true );
            REQUIRE( tap );
            CHECK( tap->action == ACTION_PICKUP );
            CHECK( fp3d_interaction::context_2d_entries( other, you, here, &*target ).empty() );
        }
    }
    SECTION( "the camera hits storage with a creature sharing the same tile" ) {
        const bool loose = GENERATE( false, true );
        if( loose ) {
            here.furn_set( cabinet, furn_str_id( "f_null" ) );
        }
        auto &tracker = get_creature_tracker();
        const bool previous = tracker.continuous_projection();
        tracker.set_continuous_projection( true );
        on_out_of_scope cleanup( [&] { tracker.set_continuous_projection( previous ); } );
        here.add_item_or_charges( cabinet, item( itype_id( loose ? "backpack" : "rock" ) ) );
        const auto &object = here.maptile_at( cabinet ).get_uppermost_item();
        fp3d_targeting::target hit{ you.pos_abs(), here.get_abs( cabinet ),
                                   fp3d_targeting::kind::item, fp3d_snapshot::item_sprite_id( object ) };
        const auto spare = origin + tripoint_rel_ms::east;
        monster &pet = spawn_test_monster( "mon_cat", spare );
        pet.set_realtime_entity_id( 100 );
        pet.friendly = -1;
        pet.add_effect( efftype_id( "pet" ), 1_turns, true );
        pet.setpos( here, cabinet );
        on_out_of_scope reset_pet( [&] { pet.setpos( here, spare ); } );
        fp3d_snapshot::prepare_view( you, here );
        const auto storage = fp3d_interaction::realtime_camera_target( here, you, hit );
        REQUIRE( storage );
        CHECK( storage->type != fp3d_targeting::kind::creature );
        CHECK( fp3d_interaction::can_browse_on_tap( you, here, hit ) );
        const fp3d_targeting::target floor_hit{ you.pos_abs(), here.get_abs( cabinet ),
                                               fp3d_targeting::kind::terrain, here.ter( cabinet ).id().str() };
        const auto floor_target = fp3d_interaction::realtime_camera_target( here, you, floor_hit );
        REQUIRE( floor_target );
        REQUIRE( floor_target->type == fp3d_targeting::kind::creature );
        CHECK_FALSE( fp3d_interaction::can_browse_on_tap( you, here, floor_hit ) );
        REQUIRE( fp3d_interaction::refresh_realtime_fixture( hit, you, here ) );
        if( loose ) {
            REQUIRE( hit.type == fp3d_targeting::kind::item );
        } else {
            REQUIRE( hit.type == fp3d_targeting::kind::furniture );
            CHECK( hit.id == "f_locker" );
            here.i_clear( cabinet );
        }
        REQUIRE( fp3d_interaction::refresh_realtime_fixture( hit, you, here ) );
        REQUIRE( fp3d_interaction::prefer_pickup_on_interact( here, hit ) );
        const auto menu = fp3d_interaction::context_2d_entries( cabinet, you, here, &hit );
        const auto *tap = fp3d_interaction::default_context_entry( menu, true );
        REQUIRE( tap );
        CHECK( tap->action == ACTION_PICKUP );
        for( const auto &entry : menu ) {
            CHECK_FALSE( fp3d_interaction::creature_action( entry ) );
        }
        const auto direct = fp3d_interaction::tile_target( cabinet, you, here );
        REQUIRE( direct );
        CHECK( direct->type == fp3d_targeting::kind::creature );
    }
    SECTION( "a current loose item stays an item" ) {
        here.furn_set( cabinet, furn_str_id( "f_null" ) );
        here.add_item_or_charges( cabinet, item( itype_id( "rock" ) ) );
        fp3d_snapshot::prepare_view( you, here );
        auto hit = fp3d_interaction::tile_target( cabinet, you, here );
        REQUIRE( hit );
        REQUIRE( hit->type == fp3d_targeting::kind::item );
        REQUIRE( fp3d_interaction::refresh_realtime_fixture( *hit, you, here ) );
        CHECK( hit->type == fp3d_targeting::kind::item );
    }
    SECTION( "the camera hit the displayed contents just before a step" ) {
        here.add_item_or_charges( cabinet, item( itype_id( "rock" ) ) );
        const auto &object = here.maptile_at( cabinet ).get_uppermost_item();
        fp3d_targeting::target hit{ you.pos_abs(), here.get_abs( cabinet ),
                                   fp3d_targeting::kind::item, fp3d_snapshot::item_sprite_id( object ) };
        you.setpos( here, origin + tripoint_rel_ms::east );
        SECTION( "still visible in the locker" ) {
            fp3d_snapshot::prepare_view( you, here );
            REQUIRE( fp3d_interaction::refresh_realtime_fixture( hit, you, here ) );
            CHECK( hit.type == fp3d_targeting::kind::furniture );
            CHECK( hit.id == "f_locker" );
            CHECK( hit.position == here.get_abs( cabinet ) );
            CHECK( hit.origin == you.pos_abs() );
            // Holding E binds the cabinet, not the sprite that happened to be shown.
            here.i_clear( cabinet );
            const auto menu = fp3d_interaction::context_2d_entries( cabinet, you, here, &hit );
            const auto *tap = fp3d_interaction::default_context_entry( menu, true );
            REQUIRE( tap );
            CHECK( tap->action == ACTION_PICKUP );
            CHECK( menu.size() > 1 );
        }
        SECTION( "item disappeared before input" ) {
            here.i_clear( cabinet );
            fp3d_snapshot::prepare_view( you, here );
            CHECK_FALSE( fp3d_interaction::refresh_realtime_fixture( hit, you, here ) );
            CHECK( hit.origin == here.get_abs( origin ) );
        }
        SECTION( "loose object on the floor" ) {
            here.furn_set( cabinet, furn_str_id( "f_null" ) );
            fp3d_snapshot::prepare_view( you, here );
            CHECK_FALSE( fp3d_interaction::refresh_realtime_fixture( hit, you, here ) );
        }
    }
    SECTION( "adjacent to the same locker" ) {
        you.setpos( here, origin + tripoint_rel_ms::east );
        fp3d_snapshot::prepare_view( you, here );
        CHECK_FALSE( fp3d_interaction::context_target_valid( *target, you, here ) );
        CHECK( fp3d_interaction::can_browse_on_tap( you, here, *target ) );
        REQUIRE( fp3d_interaction::refresh_realtime_fixture( *target, you, here ) );
        CHECK( target->position == here.get_abs( cabinet ) );
        const auto choices = fp3d_interaction::context_2d_entries( cabinet, you, here, &*target );
        const auto *tap = fp3d_interaction::default_context_entry( choices, true );
        REQUIRE( tap );
        CHECK( tap->action == ACTION_PICKUP );
    }
    SECTION( "out of reach" ) {
        you.setpos( here, origin + tripoint_rel_ms::south );
        CHECK_FALSE( fp3d_interaction::can_browse_on_tap( you, here, *target ) );
        CHECK_FALSE( fp3d_interaction::refresh_realtime_fixture( *target, you, here ) );
        CHECK( target->origin == here.get_abs( origin ) );
    }
    SECTION( "replaced fixture" ) {
        you.setpos( here, origin + tripoint_rel_ms::east );
        here.furn_set( cabinet, furn_str_id( "f_rack" ) );
        fp3d_snapshot::prepare_view( you, here );
        CHECK_FALSE( fp3d_interaction::can_browse_on_tap( you, here, *target ) );
        CHECK_FALSE( fp3d_interaction::refresh_realtime_fixture( *target, you, here ) );
        CHECK( target->origin == here.get_abs( origin ) );
    }
}

TEST_CASE( "fp3d_tap_browses_a_loose_container_before_generic_inspection", "[fp3d][interaction]" )
{
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto p = you.pos_bub( here ) + tripoint_rel_ms::north;
    here.ter_set( p, ter_str_id( "t_floor" ) );
    here.furn_set( p, furn_str_id( "f_null" ) );
    REQUIRE_FALSE( fp3d_interaction::browse_pickup_target( here, p ) );
    here.add_item_or_charges( p, item( itype_id( "backpack" ) ) );
    fp3d_snapshot::prepare_view( you, here );
    REQUIRE_FALSE( fp3d_interaction::has_pickup_storage( here, p ) );
    REQUIRE( fp3d_interaction::browse_pickup_target( here, p ) );
    const auto choices = fp3d_interaction::context_2d_entries( p, you, here );
    const auto *tap = fp3d_interaction::default_context_entry( choices, true );
    REQUIRE( tap );
    CHECK( tap->action == ACTION_PICKUP );
    here.i_clear( p );
    here.add_item_or_charges( p, item( itype_id( "rock" ) ) );
    CHECK_FALSE( fp3d_interaction::browse_pickup_target( here, p ) );

    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    on_out_of_scope restore( [&] { tracker.set_continuous_projection( previous ); } );
    tracker.set_continuous_projection( true );
    here.add_item_or_charges( p, item( itype_id( "backpack" ) ) );
    fp3d_snapshot::prepare_view( you, here );
    const auto hit = fp3d_interaction::tile_target( p, you, here );
    REQUIRE( hit );
    REQUIRE( hit->type == fp3d_targeting::kind::item );
    REQUIRE( here.maptile_at( p ).get_item_count() == 2 );
    CHECK( fp3d_interaction::can_browse_on_tap( you, here, *hit ) );
    const auto menu = fp3d_interaction::context_2d_entries( p, you, here, &*hit );
    const auto *pickup = fp3d_interaction::default_context_entry( menu, true );
    REQUIRE( pickup );
    CHECK( pickup->action == ACTION_PICKUP );
    tracker.set_continuous_projection( false );
    CHECK_FALSE( fp3d_interaction::browse_pickup_target( here, p ) );
    tracker.set_continuous_projection( true );
    // A second rock merges with the bottom stack and leaves the bag on top.
    here.add_item_or_charges( p, item( itype_id( "rock" ) ) );
    REQUIRE( here.maptile_at( p ).get_uppermost_item().typeId() == itype_id( "backpack" ) );
    CHECK( fp3d_interaction::browse_pickup_target( here, p ) );
    here.add_item_or_charges( p, item( itype_id( "stick" ) ) );
    REQUIRE( here.maptile_at( p ).get_uppermost_item().typeId() == itype_id( "stick" ) );
    CHECK_FALSE( fp3d_interaction::can_browse_on_tap( you, here, *hit ) );
    CHECK_FALSE( fp3d_interaction::browse_pickup_target( here, p ) );
}

TEST_CASE( "fp3d_snapshot_interaction_affordances_only_describe_visible_nearby_targets",
           "[fp3d][interaction]" )
{
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    here.ter_set( you.pos_bub( here ), ter_str_id( "t_floor" ) );
    const auto nearby = you.pos_bub( here ) + tripoint_rel_ms::north;
    const auto distant = you.pos_bub( here ) + tripoint_rel_ms( 0, -5, 0 );
    here.ter_set( nearby, ter_str_id( "t_floor" ) );
    here.furn_set( nearby, furn_str_id( "f_locker" ) );
    here.furn_set( distant, furn_str_id( "f_locker" ) );
    fp3d_snapshot::prepare_view( you, here );
    const auto engine = rng_get_engine();
    const auto clock = calendar::turn;
    const int moves = you.get_moves();
    const auto scene = fp3d_snapshot::capture( you, here );
    CHECK( std::find( scene.interactable.begin(), scene.interactable.end(),
                      here.get_abs( nearby ) ) != scene.interactable.end() );
    CHECK( std::find( scene.interactable.begin(), scene.interactable.end(),
                      here.get_abs( distant ) ) == scene.interactable.end() );
    CHECK( std::find( scene.interactable.begin(), scene.interactable.end(),
                      you.pos_abs() ) == scene.interactable.end() );
    CHECK( scene.interactable.size() <= 9 );
    for( const auto &position : scene.interactable ) {
        CHECK( position.z() == you.posz() );
        CHECK( square_dist( position, you.pos_abs() ) <= 1 );
    }
    CHECK( rng_get_engine() == engine );
    CHECK( calendar::turn == clock );
    CHECK( you.get_moves() == moves );
}

TEST_CASE( "fp3d_hidden_npc_does_not_leak_through_terrain_interaction_hints",
           "[fp3d][interaction]" )
{
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    npc &person = spawn_npc( point_bub_ms( 64, 65 ), "test_talker" );
    on_out_of_scope cleanup( []() {
        clear_npcs();
    } );
    here.ter_set( person.pos_bub( here ), ter_str_id( "t_floor" ) );
    here.furn_set( person.pos_bub( here ), furn_str_id( "f_null" ) );
    // Randomized NPC equipment may spill onto spawn. This case tests an
    // empty floor; visible ground items should still be interactable.
    here.i_clear( person.pos_bub( here ) );
    fp3d_snapshot::prepare_view( you, here );
    const fp3d_targeting::target terrain{ you.pos_abs(), person.pos_abs(),
                                          fp3d_targeting::kind::terrain, "t_floor" };
    REQUIRE( you.sees( here, person ) );
    REQUIRE( fp3d_interaction::context_entries( terrain, you, here )[2].visible );
    person.toggle_trait( trait_id( "DEBUG_CLOAK" ) );
    REQUIRE( person.is_invisible() );
    REQUIRE_FALSE( you.sees( here, person ) );
    REQUIRE( you.sees( here, person.pos_bub( here ) ) );
    const auto engine = rng_get_engine();
    const auto clock = calendar::turn;
    const int moves = you.get_moves();
    const auto choices = fp3d_interaction::context_entries( terrain, you, here );
    for( int index = 0; index < 7; ++index ) {
        CHECK_FALSE( choices[index].visible );
    }
    const auto scene = fp3d_snapshot::capture( you, here );
    CHECK( std::find( scene.interactable.begin(), scene.interactable.end(),
                      person.pos_abs() ) == scene.interactable.end() );
    CHECK( rng_get_engine() == engine );
    CHECK( calendar::turn == clock );
    CHECK( you.get_moves() == moves );
}
TEST_CASE( "fp3d_tile_dropdown_handles_corpses_in_item_stacks", "[fp3d][context_2d][pulp_nearby]" )
{
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto p = you.pos_bub( here ) + tripoint_rel_ms::north;
    here.ter_set( p, ter_str_id( "t_floor" ) );
    item corpse = item::make_corpse( mtype_id( "mon_zombie" ), calendar::turn );
    REQUIRE( corpse.can_revive() );
    here.add_item_or_charges( p, corpse );
    here.add_item_or_charges( p, item( itype_id( "rock" ) ) );
    fp3d_snapshot::prepare_view( you, here );
    const auto choices = fp3d_interaction::context_2d_entries( p, you, here );
    const auto butcher = std::find_if( choices.begin(), choices.end(), []( const auto &choice ) {
        return choice.action == ACTION_BUTCHER && choice.enabled;
    } );
    REQUIRE( butcher != choices.end() );
    const auto pulp = std::find_if( choices.begin(), choices.end(), []( const auto &choice ) {
        return choice.action == ACTION_SMASH && std::string( choice.label ) == fp3d_ui::text( "Pulp Corpse", "砸碎尸体" );
    } );
    REQUIRE( pulp != choices.end() );
    const auto is_nearby = []( const auto &choice ) {
        return choice.visible && choice.enabled && choice.command &&
               std::string( choice.command ) == "FP3D_PULP_NEARBY";
    };
    const auto nearby = std::find_if( choices.begin(), choices.end(), is_nearby );
    REQUIRE( nearby != choices.end() );
    CHECK( nearby < butcher );
    CHECK( std::string( nearby->label ) == fp3d_ui::text( "Pulp all nearby corpses", "砸碎附近全部尸体" ) );
    const auto target = fp3d_interaction::tile_target( p, you, here );
    REQUIRE( target );
    const auto wheel = fp3d_interaction::context_entries( *target, you, here );
    CHECK( std::any_of( wheel.begin(), wheel.end(), is_nearby ) );
    CHECK_FALSE( fp3d_interaction::resolve_2d_choice( *nearby, p, you, here ) );
    REQUIRE( you.activity.id().str() == "ACT_PULP" );
    you.cancel_activity();
    const auto intent = fp3d_interaction::resolve_2d_choice( *butcher, p, you, here );
    REQUIRE( intent );
    CHECK( intent->action == ACTION_BUTCHER );
    CHECK( intent->position == p );

    here.i_clear( p );
    CHECK_FALSE( fp3d_interaction::resolve_2d_choice( *butcher, p, you, here ) );
    corpse.set_flag( flag_id( "PULPED" ) );
    REQUIRE_FALSE( corpse.can_revive() );
    here.add_item_or_charges( p, corpse );
    const auto pulped = fp3d_interaction::context_2d_entries( p, you, here );
    CHECK_FALSE( fp3d_interaction::resolve_2d_choice( *pulp, p, you, here ) );
    CHECK_FALSE( fp3d_interaction::resolve_2d_choice( *nearby, p, you, here ) );
    CHECK_FALSE( you.activity );
    CHECK( std::any_of( pulped.begin(), pulped.end(), []( const auto &choice ) {
        return choice.action == ACTION_BUTCHER && choice.enabled;
    } ) );
    CHECK_FALSE( std::any_of( pulped.begin(), pulped.end(), []( const auto &choice ) {
        return choice.action == ACTION_SMASH && std::string( choice.label ) == fp3d_ui::text( "Pulp Corpse", "砸碎尸体" );
    } ) );
}

TEST_CASE( "modern_2d_context_options_follow_target_and_revalidate", "[fp3d][context_2d]" )
{
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto p = you.pos_bub( here ) + tripoint_rel_ms::north;
    const auto options_for = [&]() {
        fp3d_snapshot::prepare_view( you, here );
        return fp3d_interaction::context_2d_entries( p, you, here );
    };
    const auto find_action = []( const auto &options, action_id action ) {
        return std::find_if( options.begin(), options.end(), [&]( const auto &row ) { return row.action == action; } );
    };
    here.ter_set( p, ter_str_id( "t_door_c" ) );
    auto options = options_for();
    REQUIRE_FALSE( options.empty() );
    CHECK( std::string( options.front().label ) == fp3d_ui::text( "Travel Here", "前往此处" ) );
    const auto open = find_action( options, ACTION_OPEN );
    REQUIRE( open != options.end() );
    REQUIRE( open->enabled );
    const auto opening = *open;
    const auto clock = calendar::turn;
    const auto random = rng_get_engine();
    const auto moves = you.get_moves();
    const auto origin = you.pos_abs();
    const auto request = fp3d_interaction::resolve_2d_choice( opening, p, you, here );
    REQUIRE( request );
    CHECK( request->action == ACTION_OPEN );
    CHECK( request->position == p );
    CHECK( here.ter( p ) == ter_str_id( "t_door_c" ).id() );
    CHECK( calendar::turn == clock );
    CHECK( rng_get_engine() == random );
    CHECK( you.get_moves() == moves );
    CHECK( you.pos_abs() == origin );

    here.ter_set( p, ter_str_id( "t_door_o" ) );
    options = options_for();
    CHECK( find_action( options, ACTION_OPEN ) == options.end() );
    CHECK( find_action( options, ACTION_CLOSE ) != options.end() );
    CHECK_FALSE( fp3d_interaction::resolve_2d_choice( opening, p, you, here ) );

    here.ter_set( p, ter_str_id( "t_floor" ) );
    here.add_item_or_charges( p, item( itype_id( "rock" ) ) );
    options = options_for();
    REQUIRE( find_action( options, ACTION_PICKUP ) != options.end() );
    const auto pickup = *find_action( options, ACTION_PICKUP );
    here.i_clear( p );
    CHECK_FALSE( fp3d_interaction::resolve_2d_choice( pickup, p, you, here ) );

    npc &person = spawn_npc( p.xy(), "test_talker" );
    on_out_of_scope cleanup( []() { clear_npcs(); } );
    options = options_for();
    CHECK( find_action( options, ACTION_CHAT ) != options.end() );
    person.toggle_trait( trait_id( "DEBUG_CLOAK" ) );
    options = options_for();
    CHECK( find_action( options, ACTION_CHAT ) == options.end() );

    you.add_effect( efftype_id( "blind" ), 1_hours );
    CHECK( options_for().empty() );
}

TEST_CASE( "window_menus_distinguish_curtains_from_the_sash", "[curtain_actions]" )
{
    using namespace fp3d_interaction;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    avatar &you = get_avatar();
    map &area = get_map();
    const tripoint_bub_ms room( 65, 65, 0 );
    const auto window = room + tripoint_rel_ms::east;
    you.setpos( area, room );
    area.ter_set( room, ter_id( "t_floor" ) );
    const std::string before = GENERATE( "t_window_domestic", "t_window_domestic_alarm",
                               "t_window_bars_domestic", "t_window_empty_curtains_open",
                               "t_window_open", "t_window_no_curtains_open", "t_door_o" );
    CAPTURE( before );
    const bool curtains = before != "t_window_open" && before != "t_window_no_curtains_open" &&
                          before != "t_door_o";
    area.ter_set( window, ter_id( before ) );
    fp3d_snapshot::prepare_view( you, area );
    const auto check = [&]( action_id action, const char *label ) {
        const auto target = tile_target( window, you, area );
        REQUIRE( target );
        const auto dropdown = context_2d_entries( window, you, area );
        const auto wheel = context_entries( *target, you, area );
        const auto matches = [&]( const auto &entry ) {
            return entry.visible && entry.enabled && entry.action == action && std::string( entry.label ) == label;
        };
        const auto choice = std::find_if( dropdown.begin(), dropdown.end(), matches );
        REQUIRE( choice != dropdown.end() );
        CHECK( std::count_if( wheel.begin(), wheel.end(), matches ) == 1 );
        const auto request = resolve_2d_choice( *choice, window, you, area );
        REQUIRE( request );
        CHECK( request->action == action );
    };
    if( before == "t_window_domestic" || before == "t_window_domestic_alarm" ) {
        check( ACTION_OPEN, fp3d_ui::text( "Open", "打开" ) );
    }
    check( ACTION_CLOSE, curtains ? fp3d_ui::text( "Close Curtains", "拉上窗帘" ) :
           fp3d_ui::text( "Close", "关闭" ) );
    if( curtains ) {
        doors::close_door( area, you, window );
        REQUIRE( area.ter( window ).id() == ter_str_id( before )->close );
        fp3d_snapshot::prepare_view( you, area );
        check( ACTION_OPEN, fp3d_ui::text( "Open Curtains", "拉开窗帘" ) );
    }
}

TEST_CASE( "curtain_peek_is_a_view_not_a_move", "[curtain_actions]" )
{
    using namespace fp3d_multiplayer;
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    auto &host = get_avatar();
    map &area = get_map();
    const tripoint_bub_ms window( 65, 65, 0 );
    const tripoint_abs_ms site = area.get_abs( window );
    const auto outside = window + tripoint_rel_ms::north;
    for( const auto &p : area.points_in_radius( window, 5, 0 ) ) {
        area.ter_set( p, ter_id( p.y() == window.y() ? "t_wall" : "t_floor" ) );
    }
    area.ter_set( window, ter_id( "t_curtains" ) );
    host.setpos( area, window + tripoint_rel_ms::south );
    fp3d_snapshot::prepare_view( host, area );
    const auto body = host.pos_abs();
    const auto target = fp3d_interaction::tile_target( window, host, area );
    REQUIRE( target );
    const auto has_peek = []( const auto &choices ) {
        return std::any_of( choices.begin(), choices.end(), []( const auto &entry ) {
            return entry.action == ACTION_PEEK && entry.visible && entry.enabled;
        } );
    };
    REQUIRE( has_peek( fp3d_interaction::context_entries( *target, host, area ) ) );
    REQUIRE( has_peek( fp3d_interaction::context_2d_entries( window, host, area, &*target ) ) );
    REQUIRE_FALSE( host.sees( area, outside ) );
    {
        const fp3d_curtain::sight eye( host, site );
        fp3d_snapshot::prepare_view( host, area );
        CHECK( host.sees( area, outside ) );
        CHECK( host.pos_abs() == body );
        CHECK( area.ter( window ) == ter_id( "t_curtains" ) );
    }
    fp3d_snapshot::prepare_view( host, area );
    CHECK_FALSE( host.sees( area, outside ) );

    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.recalc_sight_limits();
    guest.setpos( area, window + tripoint_rel_ms( 1, 1, 0 ) );
    const auto guest_body = guest.pos_abs();
    peer_map server;
    server.force_full = false;
    server.version = 1;
    server.cells[{ site.x(), site.y() }] = { "t_curtains", "", "", 0, 1 };
    const auto request = [&]( int sequence ) {
        server.next_action = {};
        return server.interact( guest, "{\"sequence\":" + std::to_string( sequence ) +
                                ",\"version\":1,\"token\":0,\"peek\":true,\"x\":" +
                                std::to_string( site.x() ) + ",\"y\":" + std::to_string( site.y() ) + "}" );
    };
    REQUIRE( request( 1 ) );
    REQUIRE( server.validate_peek( guest, area ) );
    CHECK_FALSE( request( 1 ) );
    CHECK_FALSE( realtime::sees_tile( guest, area, outside ) );
    {
        const fp3d_curtain::sight eye( guest, *server.peek_window );
        CHECK( realtime::sees_tile( guest, area, outside ) );
        CHECK_FALSE( host.sees( area, outside ) );
        CHECK( guest.pos_abs() == guest_body );
    }
    REQUIRE( server.interact( guest, R"({"sequence":2,"stop_peek":1})" ) );
    CHECK_FALSE( server.peek_window );
    REQUIRE( request( 3 ) );
    guest.setpos( area, window + tripoint_rel_ms( 0, 3, 0 ) );
    CHECK_FALSE( server.validate_peek( guest, area ) );
    CHECK_FALSE( request( 4 ) );
    guest.setpos( guest_body );
    REQUIRE( request( 5 ) );
    area.ter_set( window, ter_id( "t_window_domestic" ) );
    CHECK_FALSE( server.validate_peek( guest, area ) );
    CHECK_FALSE( request( 6 ) );
    CHECK_FALSE( has_peek( fp3d_interaction::context_2d_entries( window, host, area ) ) );
}

TEST_CASE( "realtime_curtains_keep_the_selected_direction_and_sync", "[curtain_actions]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    using namespace std::chrono_literals;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    const int mode = GENERATE( 0, 1, 2, 3 );
    CAPTURE( mode );
    map &area = get_map();
    avatar &host = get_avatar();
    const tripoint_bub_ms window( 65, 65, 0 );
    const auto pos = area.get_abs( window );
    for( const auto &tile : area.points_in_radius( window, 5, 0 ) ) {
        area.ter_set( tile, ter_id( "t_floor" ) );
    }
    host.setpos( area, window + tripoint_rel_ms::west );
    area.ter_set( window, ter_id( "t_window_domestic" ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setpos( area, window + tripoint_rel_ms( mode == 3 ? 4 : 1, 0, 0 ) );
    guest.recalc_sight_limits();
    fp3d_snapshot::prepare_view( host, area );
    native_player_simulation sim( *g, area, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    if( mode ) {
        REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    }
    on_out_of_scope leave( [&] { if( mode ) { sim.detach_guest( remote ); } } );
    const auto key = std::make_pair( pos.x(), pos.y() );
    peer_map server;
    peer_map client;
    const auto sync = [&] {
        visible_map next;
        next[key] = { area.ter( window ).id().str(), "", "", 0, 1 };
        std::ostringstream data;
        JsonOut out( data );
        out.start_object();
        out.member( "version", server.version + 1 );
        out.member( "base", server.version );
        out.member( "z", 0 );
        server.write_cells( out, next, !server.version );
        out.end_object();
        REQUIRE( client.apply( data.str(), !server.version ) );
        server.cells = next;
        ++server.version;
        CHECK( client.cells.at( key ).first == area.ter( window ).id().str() );
    };
    sync();
    if( mode < 2 ) {
        start_door_interaction( host, area, pos, false );
        REQUIRE( host.activity.id() == door_activity_id() );
        host.activity.do_turn( host, false );
    } else {
        const auto request = std::string( R"({"sequence":1,"version":1,"token":0,"approach_door":2,"x":)" ) +
                             std::to_string( pos.x() ) + R"(,"y":)" + std::to_string( pos.y() ) + "}";
        REQUIRE( server.interact( guest, request, nullptr, nullptr, &sim ) );
        player_command input;
        for( int tick = 0; tick < 100 && area.ter( window ) == ter_id( "t_window_domestic" ); ++tick ) {
            ++input.sequence;
            sim.step( 50ms, { { remote, input } } );
        }
    }
    REQUIRE( area.ter( window ) == ter_id( "t_curtains" ) );
    sync();
    start_door_interaction( host, area, pos, true );
    REQUIRE( host.activity.id() == door_activity_id() );
    host.activity.do_turn( host, false );
    CHECK( area.ter( window ) == ter_id( "t_window_domestic" ) );
    sync();
}

TEST_CASE( "realtime_E_climbs_back_from_an_unpaired_basement_stair",
           "[fp3d][interaction][realtime_native][basement][stairs][climb_back]" )
{
    using namespace fp3d_interaction;
    using namespace realtime;
    clear_map();
    clear_avatar();
    clear_npcs();
    restore_on_out_of_scope restore_calendar( calendar::turn );
    set_time_to_day();
    auto &here = get_map();
    auto &you = get_avatar();
    const auto before = you.pos_bub( here );
    on_out_of_scope restore_position( [&] { you.setpos( here, before ); } );
    const tripoint_bub_ms bottom( 65, 65, -1 );
    const auto top = bottom + tripoint_rel_ms::above;
    const auto exit = bottom + tripoint_rel_ms::east;
    for( const auto &p : here.points_in_radius( bottom, 1, 0 ) ) {
        here.ter_set( p, ter_id( p == bottom || p == exit ? "t_metal_floor" : "t_wall" ) );
    }
    you.setpos( here, bottom );
    you.dex_cur = you.str_cur = 100;
    you.set_stamina( you.get_stamina_max() );
    here.ter_set( top, ter_id( "t_stairs_down" ) );
    here.build_map_cache( -1, true );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( -1 );
    const auto upstairs = here.get_abs( top );
    avatar guest;
    native_player_simulation sim( *g, here, you, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    SECTION( "normal floors and paired or offset stairs retain their actions" ) {
        here.ter_set( top, ter_id( "t_floor" ) );
        CHECK_FALSE( climb_back_on_tap( you, here ) );
        here.ter_set( top, ter_id( "t_stairs_down" ) );
        here.ter_set( exit, ter_id( "t_stairs_up" ) );
        CHECK_FALSE( climb_back_on_tap( you, here ) );
        here.ter_set( exit, ter_id( "t_metal_floor" ) );
        here.ter_set( bottom, ter_id( "t_stairs_up" ) );
        CHECK_FALSE( climb_back_on_tap( you, here ) );
        return;
    }
    SECTION( "solo" ) {}
    SECTION( "host with a guest on the floor above" ) {
        guest.set_body();
        guest.normalize();
        guest.setpos( here, top + tripoint_rel_ms::east * 4 );
        REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    }
    const auto other = guest.pos_abs();
    const auto tap = climb_back_on_tap( you, here );
    REQUIRE( tap );
    CHECK( tap->short_interact );
    CHECK( tap->target.position == you.pos_abs() );
    REQUIRE( tap->action.action == ACTION_MOVE_UP );
    REQUIRE( current_target( *tap, *g, you, here ) );
    const int moves = you.get_moves();
    g->vertical_move( 1, false );
    sim.settle_interaction_moves( moves, false );
    CHECK( you.pos_abs() == upstairs );
    CHECK( sim.player_position().z == upstairs.z() );
    CHECK( guest.pos_abs() == other );
    CHECK_FALSE( climb_back_on_tap( you, here ) );
}

TEST_CASE( "realtime_basement_door_and_vertical_interactions_share_the_live_tile",
           "[fp3d][interaction][context_2d][realtime_native][basement]" )
{
    using namespace std::chrono_literals;
    using namespace fp3d_interaction;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [&owner = *g] { owner.set_safe_mode( SAFE_MODE_ON ); } );
    clear_map();
    clear_avatar();
    clear_npcs();
    avatar &you = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms origin( 65, 65, -1 );
    const auto goal = origin + tripoint_rel_ms::east;
    for( const auto &p : here.points_in_radius( origin, 3, 0 ) ) {
        here.ter_set( p, ter_str_id( "t_floor" ) );
        here.furn_set( p, furn_str_id( "f_null" ) );
    }
    const auto before = you.pos_bub( here );
    on_out_of_scope restore_position( [&] { you.setpos( here, before ); } );
    you.setpos( here, origin );
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    on_out_of_scope restore_tracker( [&] { tracker.set_continuous_projection( previous ); } );
    tracker.set_continuous_projection( true );
    std::string terrain = "t_door_c";
    action_id wanted = ACTION_OPEN;
    SECTION( "closed door" ) {}
    SECTION( "stairs up" ) {
        terrain = "t_stairs_up";
        wanted = ACTION_MOVE_UP;
    }
    SECTION( "pipe up" ) {
        terrain = "t_gutter_downspout";
        wanted = ACTION_MOVE_UP;
    }
    SECTION( "pipe down" ) {
        terrain = "t_gutter_drop";
        wanted = ACTION_MOVE_DOWN;
    }
    here.ter_set( goal, ter_str_id( terrain ) );
    here.build_map_cache( -1, true );
    here.update_visibility_cache( -1 );
    realtime::native_player_simulation authority( *g, here, you, tracker,
            get_weather(), get_timed_events(), get_scent(), realtime::player_id{ 1 }, 50 );
    CAPTURE( terrain, you.pos_abs(), here.get_abs( goal ), you.sees( here, goal ) );
    const auto target = tile_target( goal, you, here );
    REQUIRE( target );
    REQUIRE( target->position == here.get_abs( goal ) );
    CHECK_FALSE( tile_target( goal + tripoint_rel_ms::above, you, here ) );
    const auto entries = context_2d_entries( goal, you, here, &*target );
    const auto *choice = default_context_entry( entries, false );
    REQUIRE( choice );
    REQUIRE( choice->action == wanted );
    tile_interaction action{ *target, *choice, std::nullopt, true, std::nullopt,
                             target_binding( here, *target ) };
    REQUIRE( current_target( action, *g, you, here ) );
    if( wanted == ACTION_OPEN ) {
        REQUIRE( realtime::can_reach_door( you, here, target->position ) );
        realtime::start_door_interaction( you, here, target->position );
        REQUIRE( you.activity.id() == realtime::door_activity_id() );
        const bool replaced = GENERATE( true, false );
        if( replaced ) {
            here.ter_set( goal, ter_str_id( "t_floor" ) );
            here.ter_set( goal, ter_str_id( terrain ) );
            here.build_map_cache( -1, true );
            CHECK_FALSE( current_target( action, *g, you, here ) );
        }
        for( int i = 0; i < 60 && you.activity; ++i ) {
            authority.step( 50ms, {} );
        }
        CHECK_FALSE( you.activity );
        CHECK( here.ter( goal ) == ter_str_id( replaced ? "t_door_c" : "t_door_o" ).id() );
        CHECK_FALSE( current_target( action, *g, you, here ) );
    } else {
        REQUIRE( vertical_approach( you, *target, action.action ) );
        REQUIRE_FALSE( interaction_in_range( you, here, *target, action.action ) );
        authority.start_local_approach( target->position, tile_action_reach( action.action ),
                                        make_approach( action ) );
        REQUIRE( authority.local_travel_active() );
        for( int i = 0; i < 80 && !authority.local_arrival(); ++i ) {
            authority.step( 50ms, {} );
        }
        REQUIRE( authority.take_local_arrival() );
        CHECK_FALSE( authority.take_local_arrival() );
        REQUIRE( you.pos_abs() == target->position );
        CHECK( interaction_in_range( you, here, *target, action.action ) );
        here.ter_set( goal, ter_str_id( "t_floor" ) );
        CHECK_FALSE( current_target( action, *g, you, here ) );
    }
    you.add_effect( efftype_id( "blind" ), 1_hours );
    CHECK_FALSE( tile_target( goal, you, here ) );
    you.remove_effect( efftype_id( "blind" ) );
}

TEST_CASE( "realtime_context_approach_is_cancelled_or_delivered_once",
           "[fp3d][context_2d][realtime_native]" )
{
    using namespace std::chrono_literals;
    using namespace fp3d_interaction;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [&owner = *g] { owner.set_safe_mode( SAFE_MODE_ON ); } );
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    scoped_weather_override weather_clear( WEATHER_CLEAR );
    avatar &you = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms origin( 65, 65, 0 );
    const auto goal = origin + tripoint_rel_ms( 5, 0, 0 );
    you.setpos( here, origin );
    here.furn_set( goal, furn_str_id( "f_locker" ) );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    realtime::native_player_simulation authority( *g, here, you, get_creature_tracker(),
            get_weather(), get_timed_events(), get_scent(), realtime::player_id{ 1 }, 50 );
    const auto target = tile_target( goal, you, here );
    REQUIRE( target );
    REQUIRE( target->type == fp3d_targeting::kind::furniture );
    REQUIRE_FALSE( here.could_see_items( goal, you ) );
    const auto entries = context_2d_entries( goal, you, here, &*target );
    CHECK( std::none_of( entries.begin(), entries.end(), []( const auto &entry ) {
        return entry.action == ACTION_ITEMACTION;
    } ) );
    const auto choice = std::find_if( entries.begin(), entries.end(), []( const auto &entry ) {
        return entry.enabled && entry.action == ACTION_PICKUP;
    } );
    REQUIRE( choice != entries.end() );
    tile_interaction pick{ *target, *choice, std::nullopt, false,
                           fp3d_inventory::pickup_site( here, goal ), target_binding( here, *target ) };
    const auto job = make_approach( pick );
    REQUIRE( job.id() == activity_id( "ACT_MODERN_2D_INTERACT" ) );
    authority.start_local_approach( target->position, tile_action_reach( pick.action ), job );
    REQUIRE( authority.local_travel_active() );
    CHECK_FALSE( authority.checkpoint().local_walk );
    CHECK_FALSE( you.get_destination_activity() );
    CHECK_FALSE( authority.take_local_arrival() );
    authority.step( 50ms, {} );
    SECTION( "a replacement fixture cancels the walk before arrival" ) {
        here.furn_set( goal, furn_str_id( "f_null" ) );
        here.furn_set( goal, furn_str_id( GENERATE( "f_table", "f_locker" ) ) );
        authority.step( 50ms, {} );
        CHECK_FALSE( authority.local_travel_active() );
        CHECK_FALSE( authority.take_local_arrival() );
    }
    SECTION( "a new route drops the old action" ) {
        authority.start_local_walk( here.get_abs( origin + tripoint_rel_ms::north ) );
        for( int i = 0; i < 60 && authority.local_travel_active(); ++i ) {
            authority.step( 50ms, {} );
        }
        CHECK_FALSE( authority.take_local_arrival() );
        CHECK( you.pos_bub( here ) == origin + tripoint_rel_ms::north );
    }
    SECTION( "content changes are allowed and extra ticks do not repeat the action" ) {
        here.add_item_or_charges( goal, item( itype_id( "rock" ) ) );
        for( int i = 0; i < 120 && !authority.local_arrival(); ++i ) {
            authority.step( 50ms, {} );
        }
        REQUIRE( authority.local_arrival() );
        CHECK( square_dist( you.pos_bub( here ), goal ) == 1 );
        REQUIRE_FALSE( you.activity );
        authority.step( 50ms, {} );
        SECTION( "cancel before command acceptance" ) {
            authority.cancel_local_travel();
        }
        SECTION( "replace before command acceptance" ) {
            here.furn_set( goal, furn_str_id( "f_table" ) );
        }
        SECTION( "valid arrival" ) {
            auto arrived = authority.take_local_arrival();
            REQUIRE( arrived );
            const auto *bound = arrival_choice( *arrived );
            REQUIRE( bound );
            CHECK( bound->action.action == ACTION_PICKUP );
            CHECK( bound->target.position == here.get_abs( goal ) );
            CHECK( current_target( *bound, *g, you, here ) );
        }
        CHECK_FALSE( authority.take_local_arrival() );
        CHECK_FALSE( authority.local_travel_active() );
    }
}

TEST_CASE( "realtime_exit_menu_follows_the_passenger_across_a_tile_boundary",
           "[fp3d][context_2d][realtime_vehicle_entry]" )
{
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    auto &tracker = get_creature_tracker();
    const bool original = tracker.continuous_projection();
    tracker.set_continuous_projection( true );
    on_out_of_scope cleanup( [&] {
        if( you.in_vehicle ) {
            here.unboard_passenger( you, you.pos_bub( here ) );
        }
        clear_vehicles();
        tracker.set_continuous_projection( original );
    } );
    const tripoint_bub_ms origin( 65, 65, 0 );
    const auto rider = origin + tripoint_rel_ms::west;
    const auto landing = rider + tripoint_rel_ms::west;
    you.setpos( here, rider );
    vehicle *car = here.add_vehicle( vproto_id( "none" ), origin, 0_degrees, 0, 0, false );
    REQUIRE( car );
    REQUIRE( car->install_part( here, point_rel_ms::zero, vpart_id( "frame" ) ) >= 0 );
    REQUIRE( car->install_part( here, point_rel_ms::zero, vpart_id( "seat" ) ) >= 0 );
    here.rebuild_vehicle_level_caches();
    here.board_vehicle( origin, &you );
    car->realtime_pose = realtime::ground_vehicle_pose( *car );
    car->realtime_pose->x -= 0.4;
    you.setpos( here, rider, false );
    you.set_realtime_tile_position( 0.95, 0.5 );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    REQUIRE_FALSE( here.veh_at( rider ) );
    REQUIRE( realtime::passenger_exit_clear( here, you, *car, landing ) );
    const auto entries = fp3d_interaction::context_2d_entries( landing, you, here );
    CHECK( std::any_of( entries.begin(), entries.end(), []( const auto &entry ) {
        return entry.enabled && entry.command && std::string( entry.command ) == "FP3D_EXIT_SEAT";
    } ) );
}

TEST_CASE( "realtime_context_rejects_same_type_item_and_part_replacements",
           "[fp3d][context_2d][realtime_native]" )
{
    using namespace fp3d_interaction;
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    auto &tracker = get_creature_tracker();
    const bool original = tracker.continuous_projection();
    tracker.set_continuous_projection( true );
    on_out_of_scope cleanup( [&] { tracker.set_continuous_projection( original ); } );
    const tripoint_bub_ms origin( 65, 65, 0 );
    you.setpos( here, origin );
    const auto goal = origin + tripoint_rel_ms::east;
    SECTION( "replace a ground item with the same sprite" ) {
        const itype_id rock( "rock" );
        here.add_item_or_charges( goal, item( rock ) );
        here.build_map_cache( 0, true );
        here.update_visibility_cache( 0 );
        const auto target = tile_target( goal, you, here );
        REQUIRE( target );
        REQUIRE( target->type == fp3d_targeting::kind::item );
        const target_binding binding( here, *target );
        REQUIRE( binding.matches( here, *target, {} ) );
        here.i_clear( goal );
        here.add_item_or_charges( goal, item( rock ) );
        CHECK_FALSE( binding.matches( here, *target, {} ) );
    }
    SECTION( "a camera hit on the frame binds the seat at that mount" ) {
        vehicle *car = here.add_vehicle( vproto_id( "none" ), goal, 0_degrees, 0, 0, false );
        REQUIRE( car );
        on_out_of_scope cleanup_vehicle( [&] {
            if( you.in_vehicle ) {
                here.unboard_passenger( you, you.pos_bub( here ) );
            }
            clear_vehicles();
        } );
        const int frame = car->install_part( here, point_rel_ms::zero, vpart_id( "frame" ) );
        REQUIRE( frame >= 0 );
        const int seat = car->install_part( here, point_rel_ms::zero, vpart_id( "seat" ) );
        REQUIRE( seat >= 0 );
        REQUIRE( car->install_part( here, point_rel_ms::east, vpart_id( "frame" ) ) >= 0 );
        REQUIRE( car->install_part( here, point_rel_ms::east, vpart_id( "seat" ) ) >= 0 );
        here.rebuild_vehicle_level_caches();
        here.build_map_cache( 0, true );
        here.update_visibility_cache( 0 );
        auto hit = tile_target( goal, you, here );
        REQUIRE( hit );
        REQUIRE( hit->type == fp3d_targeting::kind::vehicle );
        hit->vehicle_part = frame;
        hit->id = car->part( frame ).info().id.str();
        REQUIRE( context_target_valid( *hit, you, here ) );
        CHECK_FALSE( camera_cabin_destination( here, you, *hit ) );
        SECTION( "an unchanged frame cannot authorize boarding a replacement seat" ) {
            const target_binding binding( here, *hit );
            interaction_action board;
            board.command = "FP3D_BOARD_SEAT";
            REQUIRE( binding.matches( here, *hit, board ) );
            auto other_mount = *hit;
            ++other_mount.vehicle_mount_x;
            CHECK_FALSE( binding.matches( here, other_mount, board ) );
            car->part( seat ).realtime_part_id = ++car->realtime_last_part;
            CHECK_FALSE( binding.matches( here, *hit, board ) );
            CHECK( binding.matches( here, *hit, {} ) );
        }
        SECTION( "a passenger can walk to the selected seat but not a replacement" ) {
            here.board_vehicle( goal + tripoint_rel_ms::east, &you );
            REQUIRE( you.in_vehicle );
            fp3d_snapshot::prepare_view( you, here );
            hit->origin = you.pos_abs();
            const auto walk = camera_cabin_destination( here, you, *hit );
            REQUIRE( walk );
            REQUIRE( walk->resolve( here, you ) == seat );
            std::vector<fp3d_quick_menu::entry> entries{ { "Ground", "", ACTION_PICKUP, nullptr } };
            car->realtime_pose = realtime::ground_vehicle_pose( *car );
            car->realtime_pose->speed = 0.25;
            add_cabin_actions( entries, here, you, hit->position, walk, std::nullopt );
            REQUIRE( entries.size() == 1 );
            REQUIRE( entries.front().command );
            CHECK( std::string( entries.front().command ) == "REALTIME_CABIN_WALK" );
            you.controlling_vehicle = true;
            CHECK_FALSE( camera_cabin_destination( here, you, *hit ) );
            CHECK( walk->resolve( here, you ) < 0 );
            you.controlling_vehicle = false;
            car->part( seat ).realtime_part_id = ++car->realtime_last_part;
            CHECK( walk->resolve( here, you ) < 0 );
            add_cabin_actions( entries, here, you, hit->position, walk, std::nullopt );
            CHECK( entries.empty() );
        }
        SECTION( "the passenger cannot walk to their own seat again" ) {
            here.board_vehicle( goal, &you );
            REQUIRE( you.in_vehicle );
            hit->origin = you.pos_abs();
            CHECK_FALSE( camera_cabin_destination( here, you, *hit ) );
        }
    }
    SECTION( "same part index and mount with a new door identity" ) {
        vehicle *car = here.add_vehicle( vproto_id( "none" ), goal, 0_degrees, 0, 0, false );
        REQUIRE( car );
        REQUIRE( car->install_part( here, point_rel_ms::zero, vpart_id( "frame" ) ) >= 0 );
        const int door = car->install_part( here, point_rel_ms::zero, vpart_id( "door" ) );
        REQUIRE( door >= 0 );
        here.rebuild_vehicle_level_caches();
        here.build_map_cache( 0, true );
        here.update_visibility_cache( 0 );
        const auto target = tile_target( goal, you, here );
        REQUIRE( target );
        REQUIRE( target->type == fp3d_targeting::kind::vehicle );
        const target_binding binding( here, *target );
        interaction_action open;
        open.action = ACTION_OPEN;
        REQUIRE( binding.matches( here, *target, open ) );
        ++car->part( door ).realtime_part_id;
        CHECK_FALSE( binding.matches( here, *target, open ) );
    }
}

TEST_CASE( "realtime_robot_controls_follow_the_selected_occupant",
           "[fp3d][context_2d][realtime_native][robot]" )
{
    using namespace fp3d_interaction;
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    auto &tracker = get_creature_tracker();
    const tripoint_bub_ms start( 65, 65, 0 );
    const auto site = start + tripoint_rel_ms::east;
    const auto spare = start + tripoint_rel_ms::north;
    you.setpos( here, start );
    you.set_knowledge_level( skill_id( "electronics" ), 2 );
    monster &other = spawn_test_monster( "mon_cat", site );
    monster &robot = spawn_test_monster( "mon_manhack", spare );
    robot.friendly = -1;
    other.set_realtime_entity_id( 110 );
    robot.set_realtime_entity_id( 111 );
    const bool previous = tracker.continuous_projection();
    tracker.set_continuous_projection( true );
    on_out_of_scope cleanup( [&] {
        robot.setpos( here, spare );
        tracker.set_continuous_projection( previous );
    } );
    robot.setpos( here, site );
    other.set_realtime_tile_position( 0.5, 0.1 );
    robot.set_realtime_tile_position( 0.5, 0.9 );
    fp3d_snapshot::prepare_view( you, here );
    const auto target = tile_target( site, you, here, { 0.5, 0.9 } );
    REQUIRE( target );
    REQUIRE( context_creature( *target ) == &robot );
    const auto choices = context_2d_entries( site, you, here, &*target );
    const auto *entry = default_context_entry( choices );
    REQUIRE( entry );
    REQUIRE( entry->command );
    REQUIRE( std::string( entry->command ) == "REALTIME_ROBOT" );
    REQUIRE( interaction_in_range( you, here, *target, *entry ) );
    tile_interaction request{ *target, *entry, std::nullopt, true, std::nullopt, target_binding( here, *target ) };
    REQUIRE( current_target( request, *g, you, here ) );
    robot.setpos( here, spare );
    CHECK_FALSE( current_target( request, *g, you, here ) );
}

TEST_CASE( "realtime_context_tracks_the_clicked_occupant_of_a_shared_tile",
           "[fp3d][context_2d][realtime_native]" )
{
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    auto &tracker = get_creature_tracker();
    const tripoint_bub_ms start( 65, 65, 0 );
    const auto tile = start + tripoint_rel_ms::east;
    const auto other = start + tripoint_rel_ms::north;
    you.setpos( here, start );
    npc &person = spawn_npc( tile.xy(), "test_talker" );
    monster &animal = spawn_test_monster( "mon_cat", other );
    tracker.set_continuous_projection( true );
    on_out_of_scope cleanup( [&] {
        animal.setpos( here, other );
        tracker.set_continuous_projection( false );
        clear_npcs();
    } );
    animal.setpos( here, tile );
    animal.add_effect( efftype_id( "pet" ), 1_turns, true );
    person.set_realtime_entity_id( 101 );
    animal.set_realtime_entity_id( 102 );
    person.set_realtime_tile_position( 0.2, 0.5 );
    animal.set_realtime_tile_position( 0.8, 0.5 );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    const auto left = fp3d_interaction::tile_target( tile, you, here, { 0.1, 0.5 } );
    const auto right = fp3d_interaction::tile_target( tile, you, here, { 0.9, 0.5 } );
    REQUIRE( left );
    REQUIRE( right );
    CHECK( fp3d_interaction::context_creature( *left ) == &person );
    CHECK( fp3d_interaction::context_creature( *right ) == &animal );
    const std::vector<fp3d_interaction::sprite_pick> hits{
        { here.get_abs( tile ), 102 }, { here.get_abs( tile ), 101 }
    };
    const auto stacked = fp3d_interaction::visible_sprite_targets( hits, you, here );
    REQUIRE( stacked.size() == 2 );
    CHECK( fp3d_interaction::context_creature( stacked.front() ) == &animal );
    CHECK( fp3d_interaction::context_creature( stacked.back() ) == &person );
    const auto person_info = fp3d_hud::inspect( you, here, *left );
    const auto pet_info = fp3d_hud::inspect( you, here, *right );
    REQUIRE( person_info.size() >= 2 );
    REQUIRE( pet_info.size() >= 2 );
    CHECK( person_info[1].text == person.disp_name() );
    CHECK( pet_info[1].text == animal.disp_name() );
    const auto people = fp3d_interaction::context_2d_entries( tile, you, here, &*left );
    const auto pets = fp3d_interaction::context_2d_entries( tile, you, here, &*right );
    REQUIRE( fp3d_interaction::default_context_entry( people ) );
    REQUIRE( fp3d_interaction::default_context_entry( pets ) );
    CHECK( fp3d_interaction::default_context_entry( people )->action == ACTION_CHAT );
    CHECK( fp3d_interaction::default_context_entry( pets )->action == ACTION_EXAMINE );
    animal.set_realtime_tile_position( 0.1, 0.5 );
    person.set_realtime_tile_position( 0.9, 0.5 );
    CHECK( fp3d_interaction::context_creature( *right ) == &animal );
    SECTION( "a conversation follows the selected NPC when the pet stays behind" ) {
        using namespace fp3d_interaction;
        const tile_interaction talk{ *left, *default_context_entry( people ), tile_npc( *left ),
                                     false, std::nullopt, target_binding( here, *left ) };
        REQUIRE( talk.person == person.getID() );
        REQUIRE( current_target( talk, *g, you, here ) );
        const auto destination = start + tripoint_rel_ms::south;
        person.setpos( here, destination );
        const auto moved = current_target( talk, *g, you, here );
        REQUIRE( moved );
        CHECK( moved->position == here.get_abs( destination ) );
        CHECK( context_creature( *moved ) == &person );
        person.toggle_trait( trait_id( "DEBUG_CLOAK" ) );
        CHECK_FALSE( current_target( talk, *g, you, here ) );
        person.setpos( here, tile );
        person.toggle_trait( trait_id( "DEBUG_CLOAK" ) );
    }
    animal.setpos( here, other );
    const auto stale = fp3d_interaction::visible_sprite_targets( hits, you, here );
    REQUIRE( stale.size() == 1 );
    CHECK( stale.front().creature_entity_id == person.realtime_entity_id() );
    const auto across = fp3d_interaction::visible_sprite_targets(
                            { { here.get_abs( other ), 102 }, hits.back() }, you, here );
    REQUIRE( across.size() == 2 );
    CHECK( across.front().position == here.get_abs( other ) );
    CHECK( across.back().position == here.get_abs( tile ) );
    CHECK_FALSE( fp3d_interaction::context_target_valid( *right, you, here ) );
    CHECK( fp3d_interaction::context_2d_entries( tile, you, here, &*right ).empty() );
    CHECK( fp3d_interaction::context_target_valid( *left, you, here ) );
    person.toggle_trait( trait_id( "DEBUG_CLOAK" ) );
    CHECK_FALSE( fp3d_interaction::context_target_valid( *left, you, here ) );
    CHECK( fp3d_interaction::visible_sprite_targets( hits, you, here ).empty() );
}

TEST_CASE( "modern_2d_context_travel_schedules_native_path_without_teleporting", "[fp3d][context_2d]" )
{
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto destination = you.pos_bub( here ) + tripoint_rel_ms( 4, 0, 0 );
    fp3d_snapshot::prepare_view( you, here );
    const auto options = fp3d_interaction::context_2d_entries( destination, you, here );
    REQUIRE_FALSE( options.empty() );
    REQUIRE( options.front().enabled );
    const auto origin = you.pos_abs();
    const auto moves = you.get_moves();
    const auto time = calendar::turn;
    const auto request = fp3d_interaction::resolve_2d_choice( options.front(), destination, you, here );
    REQUIRE( request );
    CHECK( request->action != ACTION_NULL );
    CHECK( you.pos_abs() == origin );
    CHECK( you.get_moves() == moves );
    CHECK( calendar::turn == time );
    CHECK_FALSE( you.get_auto_move_route().empty() );
    you.clear_destination();
    CHECK_FALSE( fp3d_interaction::context_2d_entries( you.pos_bub( here ), you, here ).front().enabled );
    here.ter_set( destination, ter_str_id( "t_wall" ) );
    fp3d_snapshot::prepare_view( you, here );
    const auto wall = fp3d_interaction::context_2d_entries( destination, you, here );
    REQUIRE_FALSE( wall.empty() );
    CHECK_FALSE( wall.front().enabled );
    CHECK_FALSE( fp3d_interaction::resolve_2d_choice( wall.front(), destination, you, here ) );
}

TEST_CASE( "modern_2d_context_aim_passes_clicked_tile_to_native_aiming", "[fp3d][context_2d]" )
{
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto target = you.pos_bub( here ) + tripoint_rel_ms( 4, 0, 0 );
    fp3d_snapshot::prepare_view( you, here );
    const auto is_aim = []( const auto &entry ) { return entry.action == ACTION_FIRE; };

    REQUIRE_FALSE( you.is_armed() );
    auto options = fp3d_interaction::context_2d_entries( target, you, here );
    REQUIRE_FALSE( options.empty() );
    CHECK( std::none_of( options.begin(), options.end(), is_aim ) );

    you.set_wielded_item( item( itype_id( "shortbow" ) ) );
    options = fp3d_interaction::context_2d_entries( target, you, here );
    CHECK( std::any_of( options.begin(), options.end(), is_aim ) );

    item gun( itype_id( "glock_19" ) );
    gun.ammo_set( itype_id( "9mm" ), 10 );
    you.set_wielded_item( gun );
    options = fp3d_interaction::context_2d_entries( target, you, here );
    const auto aim = std::find_if( options.begin(), options.end(), is_aim );
    REQUIRE( aim != options.end() );
    CHECK( std::string( options.front().label ) == fp3d_ui::text( "Travel Here", "前往此处" ) );
    const auto intent = fp3d_interaction::resolve_2d_choice( *aim, target, you, here );
    REQUIRE( intent );
    REQUIRE( intent->position == target );
    CHECK_FALSE( fp3d_interaction::resolve_2d_choice( *aim, you.pos_bub( here ), you, here ) );
    const auto moves = you.get_moves();
    const auto clock = calendar::turn;
    const auto last_target = you.last_target_pos;
    const auto clicked = here.get_abs( *intent->position );
    avatar_action::fire_wielded_weapon( you, clicked );
    REQUIRE( you.has_activity( activity_id( "ACT_AIM" ) ) );
    std::ostringstream saved;
    JsonOut json( saved );
    you.activity.serialize( json );
    const auto data = json_loader::from_string( saved.str() ).get_object();
    data.allow_omitted_members();
    const auto wrapper = data.get_object( "actor" );
    wrapper.allow_omitted_members();
    const auto actor = wrapper.get_object( "actor_data" );
    actor.allow_omitted_members();
    tripoint_abs_ms initial_target;
    REQUIRE( actor.read( "initial_target", initial_target ) );
    CHECK( initial_target == clicked );
    CHECK( you.last_target_pos == last_target );
    CHECK( you.get_wielded_item()->ammo_remaining() == 10 );
    CHECK( you.get_moves() == moves );
    CHECK( calendar::turn == clock );

    you.cancel_activity();
    you.remove_weapon();
    CHECK_FALSE( fp3d_interaction::resolve_2d_choice( *aim, target, you, here ) );
}
TEST_CASE( "modern_2d_distant_interaction_walks_then_resolves_the_selected_action",
           "[fp3d][context_2d][approach]" )
{
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto controls = fp3d_compositor::controls();
    fp3d_compositor::apply_modes( false, true );
    on_out_of_scope cleanup( [&]() {
        you.clear_destination();
        fp3d_interaction::take_2d_arrival();
        fp3d_compositor::apply_modes( controls == fp3d_input::mode::first_person_3d,
                                     controls != fp3d_input::mode::original_2d );
        clear_npcs();
    } );
    REQUIRE( fp3d_compositor::controls() == fp3d_input::mode::modern_2d );
    // Cross a submap boundary so the saved absolute target must survive map shifting.
    const auto target = you.pos_bub( here ) + tripoint_rel_ms( 14, 0, 0 );
    const auto absolute_target = here.get_abs( target );
    action_id selected = ACTION_OPEN;
    std::string command;
    int reach = 1;
    SECTION( "open" ) {
        here.ter_set( target, ter_str_id( "t_door_c" ) );
    }
    SECTION( "close" ) {
        here.ter_set( target, ter_str_id( "t_door_o" ) );
        selected = ACTION_CLOSE;
    }
    SECTION( "search" ) {
        here.furn_set( target, furn_str_id( "f_locker" ) );
        selected = ACTION_EXAMINE;
        command = "FP3D_OBJECT_INSPECT";
    }
    SECTION( "smash" ) {
        here.furn_set( target, furn_str_id( "f_locker" ) );
        selected = ACTION_SMASH;
        command = "FP3D_OBJECT_SMASH";
    }
    SECTION( "pickup" ) {
        here.add_item_or_charges( target, item( itype_id( "rock" ) ) );
        selected = ACTION_PICKUP;
    }
    SECTION( "talk" ) {
        spawn_npc( target.xy(), "test_talker" );
        selected = ACTION_CHAT;
    }
    SECTION( "melee" ) {
        spawn_test_monster( "mon_zombie", target );
        selected = ACTION_NULL;
        command = "FP3D_ATTACK";
    }
    SECTION( "stairs" ) {
        here.ter_set( target, ter_str_id( "t_stairs_up" ) );
        selected = ACTION_MOVE_UP;
        command = "FP3D_STAIRS_UP";
        reach = 0;
    }
    fp3d_snapshot::prepare_view( you, here );
    const auto options = fp3d_interaction::context_2d_entries( target, you, here );
    const auto choice = std::find_if( options.begin(), options.end(), [&]( const auto &entry ) {
        return entry.action == selected && std::string( entry.command ? entry.command : "" ) == command;
    } );
    REQUIRE( choice != options.end() );
    REQUIRE( choice->enabled );
    const auto origin = you.pos_abs();
    const auto moves = you.get_moves();
    const auto clock = calendar::turn;
    const auto first = fp3d_interaction::resolve_2d_choice( *choice, target, you, here );
    REQUIRE( first );
    REQUIRE( first->action != ACTION_NULL );
    CHECK( you.pos_abs() == origin );
    CHECK( you.get_moves() == moves );
    CHECK( calendar::turn == clock );
    REQUIRE( you.has_destination() );
    CHECK( square_dist( you.get_auto_move_route().back(), target ) == reach );
    REQUIRE( you.get_destination_activity().id() == activity_id( "ACT_MODERN_2D_INTERACT" ) );

    // Reload the native destination activity while en route.
    std::ostringstream saved;
    JsonOut out( saved );
    you.get_destination_activity().serialize( out );
    player_activity restored;
    restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
    you.set_destination_activity( restored );
    auto step = first->action;
    int steps = 0;
    do {
        const auto delta = get_delta_from_movement_action( step, iso_rotate::yes );
        REQUIRE( avatar_action::move( you, here, tripoint_rel_ms( delta, 0 ) ) );
        REQUIRE( ++steps <= 20 );
        CHECK_FALSE( fp3d_interaction::take_2d_arrival() );
        step = you.get_next_auto_move_direction();
    } while( step != ACTION_NULL );
    CHECK( you.get_moves() < moves );
    REQUIRE( you.has_destination_activity() );
    fp3d_snapshot::prepare_view( you, here );
    const int arrival_moves = you.get_moves();
    you.start_destination_activity();
    const auto arrived = fp3d_interaction::take_2d_arrival();
    if( selected == ACTION_SMASH ) {
        // The object command performs the action directly on arrival.
        CHECK_FALSE( arrived );
        CHECK( you.get_moves() < arrival_moves );
        CHECK_FALSE( you.has_destination_activity() );
        return;
    }
    REQUIRE( arrived );
    if( selected == ACTION_MOVE_UP ) {
        CHECK( you.pos_abs() == absolute_target );
        CHECK_FALSE( arrived->position );
    } else {
        CHECK( arrived->position == here.get_bub( absolute_target ) );
    }
    const auto expected_action = command == "FP3D_ATTACK" ?
                                 get_movement_action_from_delta( here.get_bub( absolute_target ) - you.pos_bub( here ), iso_rotate::yes ) : selected;
    CHECK( arrived->action == expected_action );
    CHECK( arrived->targeted_melee == ( command == "FP3D_ATTACK" ) );
    CHECK( arrived->targeted_pickup == ( selected == ACTION_PICKUP ) );
    CHECK_FALSE( you.has_destination() );
    CHECK_FALSE( you.has_destination_activity() );
    CHECK_FALSE( fp3d_interaction::take_2d_arrival() );
    if( selected == ACTION_OPEN ) {
        REQUIRE( here.open_door( you, *arrived->position, true ) );
        CHECK( here.ter( here.get_bub( absolute_target ) ) == ter_str_id( "t_door_o" ).id() );
    }
}

TEST_CASE( "modern_2d_approach_cancels_instead_of_acting_on_stale_targets",
           "[fp3d][context_2d][approach]" )
{
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto controls = fp3d_compositor::controls();
    fp3d_compositor::apply_modes( false, true );
    on_out_of_scope cleanup( [&]() {
        you.clear_destination();
        fp3d_interaction::take_2d_arrival();
        fp3d_compositor::apply_modes( controls == fp3d_input::mode::first_person_3d,
                                     controls != fp3d_input::mode::original_2d );
    } );
    const auto target = you.pos_bub( here ) + tripoint_rel_ms( 5, 0, 0 );
    here.ter_set( target, ter_str_id( "t_door_c" ) );
    fp3d_snapshot::prepare_view( you, here );
    const auto options = fp3d_interaction::context_2d_entries( target, you, here );
    const auto open = std::find_if( options.begin(), options.end(), []( const auto &entry ) {
        return entry.action == ACTION_OPEN;
    } );
    REQUIRE( open != options.end() );
    REQUIRE( fp3d_interaction::resolve_2d_choice( *open, target, you, here ) );
    const auto destination = you.get_auto_move_route().back();
    SECTION( "manual_cancel_clears_followup" ) {
        you.abort_automove();
        you.setpos( here, destination );
        CHECK( you.get_destination_activity().is_null() );
        CHECK_FALSE( you.has_destination_activity() );
    }
    SECTION( "changed_terrain" ) {
        here.ter_set( target, ter_str_id( "t_door_o" ) );
        you.setpos( here, destination );
        you.start_destination_activity();
    }
    SECTION( "failed_last_step_is_not_arrival" ) {
        you.get_auto_move_route().clear();
        REQUIRE( you.has_destination_activity() );
        you.start_destination_activity();
    }
    SECTION( "changed_mode" ) {
        fp3d_compositor::apply_modes( false, false );
        you.setpos( here, destination );
        you.start_destination_activity();
    }
    CHECK_FALSE( fp3d_interaction::take_2d_arrival() );
}
TEST_CASE( "modern_2d_approach_does_not_attack_a_replacement_creature",
           "[fp3d][context_2d][approach]" )
{
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto controls = fp3d_compositor::controls();
    fp3d_compositor::apply_modes( false, true );
    on_out_of_scope cleanup( [&]() {
        you.clear_destination();
        fp3d_interaction::take_2d_arrival();
        fp3d_compositor::apply_modes( controls == fp3d_input::mode::first_person_3d,
                                     controls != fp3d_input::mode::original_2d );
    } );
    const auto target = you.pos_bub( here ) + tripoint_rel_ms( 5, 0, 0 );
    monster &original = spawn_test_monster( "mon_zombie", target );
    fp3d_snapshot::prepare_view( you, here );
    const auto options = fp3d_interaction::context_2d_entries( target, you, here );
    const auto attack = std::find_if( options.begin(), options.end(), []( const auto &entry ) {
        return entry.command && std::string( entry.command ) == "FP3D_ATTACK";
    } );
    REQUIRE( attack != options.end() );
    REQUIRE( attack->enabled );
    REQUIRE( fp3d_interaction::resolve_2d_choice( *attack, target, you, here ) );
    const auto destination = you.get_auto_move_route().back();
    original.setpos( here, target + tripoint_rel_ms::east );
    SECTION( "original_moved" ) {}
    SECTION( "same_species_replaced_target" ) {
        spawn_test_monster( "mon_zombie", target );
    }
    you.setpos( here, destination );
    fp3d_snapshot::prepare_view( you, here );
    REQUIRE( you.has_destination_activity() );
    you.start_destination_activity();
    CHECK_FALSE( fp3d_interaction::take_2d_arrival() );
}
#endif
