#include "fp3d_interaction.h"
#include "fp3d_inventory.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>

#include "avatar.h"
#include "cata_catch.h"
#include "calendar.h"
#include "fp3d_snapshot.h"
#include "fp3d_reach.h"
#include "modern_reach.h"
#include "fp3d_input.h"
#include "cata_scope_helpers.h"
#include "game.h"
#include "input.h"
#include "item.h"
#include "item_location.h"
#include "sprite_alpha_mask.h"
#include "map.h"
#include "map_helpers.h"
#include "monster.h"
#include "melee.h"
#include "npc.h"
#include "player_helpers.h"
#include "rng.h"
#include "type_id.h"

TEST_CASE( "fp3d_adjacent_target_and_native_revalidation_are_read_only", "[fp3d][interaction]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto north = you.pos_bub( here ) + tripoint_rel_ms::north;
    here.ter_set( north, ter_str_id( "t_door_c" ) );
    fp3d_snapshot::prepare_view( you, here );
    const auto scene = fp3d_snapshot::capture( you, here );
    const auto before_time = calendar::turn;
    const auto before_rng = rng_get_engine();
    const auto before_moves = you.get_moves();
    const auto target = fp3d_targeting::adjacent( scene, 0, 0 );
    REQUIRE( target );
    CHECK( target->position == here.get_abs( north ) );
    const auto ray_target = fp3d_targeting::ray( scene, 0, 0 );
    REQUIRE( ray_target );
    CHECK( ray_target->position == target->position );
    CHECK( fp3d_interaction::valid( *ray_target, you, here ) );
    CHECK( fp3d_interaction::valid( *target, you, here ) );
    const auto open = fp3d_interaction::resolve( "FP3D_INTERACT", ray_target, you, here );
    REQUIRE( open );
    CHECK( open->action == ACTION_OPEN );
    REQUIRE( open->position );
    CHECK( *open->position == north );
    CHECK_FALSE( fp3d_targeting::adjacent( scene, 0, -80 ) );
    auto remembered = scene;
    for( auto &tile : remembered.cells ) {
        tile.known = fp3d_snapshot::knowledge::remembered;
    }
    CHECK_FALSE( fp3d_targeting::adjacent( remembered, 0, 0 ) );
    auto stale = *target;
    stale.position += tripoint_rel_ms::above;
    CHECK_FALSE( fp3d_interaction::valid( stale, you, here ) );
    stale = *target;
    stale.origin += tripoint_rel_ms::east;
    CHECK_FALSE( fp3d_interaction::valid( stale, you, here ) );
    here.ter_set( north, ter_str_id( "t_door_o" ) );
    CHECK_FALSE( fp3d_interaction::valid( *target, you, here ) );
    CHECK( calendar::turn == before_time );
    CHECK( rng_get_engine() == before_rng );
    CHECK( you.get_moves() == before_moves );
}

TEST_CASE( "fp3d_direction_selection_can_cancel_retry_and_confirm_close", "[fp3d][interaction]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto north = you.pos_bub( here ) + tripoint_rel_ms::north;
    here.ter_set( north, ter_str_id( "t_door_o" ) );
    fp3d_snapshot::prepare_view( you, here );
    const auto target = fp3d_interaction::tile_target( north, you, here );
    REQUIRE( target );
    on_out_of_scope cleanup( [] { fp3d_interaction::cancel_direction_selection(); } );
    REQUIRE( fp3d_interaction::begin_direction_selection( ACTION_CLOSE ) );
    CHECK( fp3d_interaction::direction_selection_action() == ACTION_CLOSE );
    CHECK_FALSE( fp3d_interaction::confirm_direction_selection( std::nullopt, you, here, true ) );
    CHECK( fp3d_interaction::direction_selection_pending() );
    fp3d_interaction::cancel_direction_selection();
    CHECK_FALSE( fp3d_interaction::direction_selection_pending() );
    CHECK( fp3d_interaction::direction_selection_hint().empty() );
    REQUIRE( fp3d_interaction::begin_direction_selection( ACTION_CLOSE ) );
    const auto selected = fp3d_interaction::confirm_direction_selection( target, you, here, true );
    REQUIRE( selected );
    CHECK( selected->action == ACTION_CLOSE );
    CHECK( selected->position == north );
    CHECK_FALSE( fp3d_interaction::direction_selection_pending() );
}

TEST_CASE( "fp3d_quick_pickup_uses_native_activity_and_respects_closed_containers",
           "[fp3d][interaction]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    you.wear_item( item( itype_id( "backpack" ) ), false );
    const auto p = you.pos_bub( here ) + tripoint_rel_ms::north;
    here.add_item_or_charges( p, item( itype_id( "rock" ) ) );
    here.furn_set( p, furn_str_id( "f_crate_c" ) );
    fp3d_snapshot::prepare_view( you, here );
    CHECK_FALSE( fp3d_interaction::quick_pickup( you, here, p ) );
    CHECK_FALSE( you.has_activity( activity_id( "ACT_PICKUP" ) ) );
    here.furn_set( p, furn_str_id( "f_null" ) );
    fp3d_snapshot::prepare_view( you, here );
    const auto before_time = calendar::turn;
    const auto target = fp3d_targeting::ray( fp3d_snapshot::capture( you, here ), 0, 55 );
    REQUIRE( target );
    const auto request = fp3d_interaction::resolve( "FP3D_PICKUP", target, you, here );
    REQUIRE( request );
    CHECK( request->quick_pickup );
    REQUIRE( fp3d_interaction::quick_pickup( you, here, p ) );
    REQUIRE( you.has_activity( activity_id( "ACT_PICKUP" ) ) );
    CHECK( calendar::turn == before_time );
    process_activity( you );
    CHECK( here.i_at( p ).empty() );
    CHECK( you.has_amount( itype_id( "rock" ), 1 ) );
}

TEST_CASE( "fp3d_hold_interact_lists_only_actions_for_the_aimed_target",
           "[fp3d][interaction][target_wheel]" )
{
    clear_avatar();
    clear_map();
    clear_npcs();
    on_out_of_scope cleanup( []() { clear_npcs(); } );
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto p = you.pos_bub( here ) + tripoint_rel_ms::north;
    const auto choices_for = [&]( float pitch ) {
        fp3d_snapshot::prepare_view( you, here );
        const auto target = fp3d_targeting::ray( fp3d_snapshot::capture( you, here ), 0, pitch );
        REQUIRE( target );
        REQUIRE( target->position == here.get_abs( p ) );
        REQUIRE( fp3d_interaction::valid( *target, you, here ) );
        return fp3d_interaction::context_entries( *target, you, here );
    };
    const auto actions_of = []( const auto &choices ) {
        std::vector<action_id> actions;
        for( const auto &choice : choices ) {
            if( choice.visible && choice.enabled && choice.action != ACTION_NULL ) {
                actions.push_back( choice.action );
            }
        }
        return actions;
    };

    SECTION( "corpse exposes butchery and pickup, ordinary item exposes pickup" ) {
        here.add_item_or_charges( p, item::make_corpse( mtype_id( "mon_zombie" ), calendar::turn ) );
        const auto choices = choices_for( 55 );
        CHECK( actions_of( choices ) == std::vector<action_id>{ ACTION_PICKUP, ACTION_BUTCHER } );
        const auto corpse = fp3d_targeting::ray( fp3d_snapshot::capture( you, here ), 0, 55 );
        REQUIRE( corpse );
        CHECK( corpse->type == fp3d_targeting::kind::item );
        CHECK( corpse->id == "corpse_mon_zombie" );
        here.i_clear( p );
        here.add_item_or_charges( p, item( itype_id( "rock" ) ) );
        CHECK_FALSE( fp3d_interaction::valid( *corpse, you, here ) );
        CHECK( actions_of( choices_for( 55 ) ) == std::vector<action_id>{ ACTION_PICKUP } );
    }
    SECTION( "a sealed crate keeps its own actions even with a corpse inside" ) {
        here.add_item_or_charges( p, item::make_corpse( mtype_id( "mon_zombie" ), calendar::turn ) );
        here.furn_set( p, furn_str_id( "f_crate_c" ) );
        const fp3d_targeting::target crate{ you.pos_abs(), here.get_abs( p ),
                                          fp3d_targeting::kind::furniture, "f_crate_c" };
        fp3d_snapshot::prepare_view( you, here );
        // The closed crate itself is movable. Its contents remain inaccessible.
        CHECK( actions_of( fp3d_interaction::context_entries( crate, you, here ) ) ==
               std::vector<action_id>{ ACTION_EXAMINE_AND_PICKUP, ACTION_GRAB } );
    }
    SECTION( "only the appropriate open or close action is shown" ) {
        here.ter_set( p, ter_str_id( "t_door_c" ) );
        const auto choices = choices_for( 0 );
        CHECK( actions_of( choices ) == std::vector<action_id>{ ACTION_OPEN, ACTION_EXAMINE_AND_PICKUP } );
        CHECK( std::none_of( choices.begin(), choices.end(), []( const auto &choice ) {
            return choice.visible && choice.action == ACTION_CLOSE;
        } ) );
        here.ter_set( p, ter_str_id( "t_door_o" ) );
        CHECK( actions_of( choices_for( 55 ) ) ==
               std::vector<action_id>{ ACTION_CLOSE, ACTION_EXAMINE_AND_PICKUP } );
    }
    SECTION( "a clerk behind glass offers only conversation and accepts a tap" ) {
        const auto remote = you.pos_bub( here ) + tripoint( 0, -3, 0 );
        npc &person = spawn_npc( remote.xy(), "test_talker" );
        person.set_attitude( NPCATT_NULL );
        here.ter_set( p, ter_str_id( "t_wall_glass" ) );
        fp3d_snapshot::prepare_view( you, here );
        const auto hit = fp3d_interaction::tile_target( remote, you, here );
        REQUIRE( hit );
        CHECK( actions_of( fp3d_interaction::context_entries( *hit, you, here ) ) ==
               std::vector<action_id>{ ACTION_CHAT } );
        const auto intent = fp3d_interaction::resolve( "FP3D_INTERACT", hit, you, here );
        REQUIRE( intent );
        CHECK( intent->action == ACTION_CHAT );
        CHECK( fp3d_inventory::take_talking_npc_id() == person.getID().get_value() );
    }
    SECTION( "a neutral NPC offers conversation, a monster offers melee" ) {
        npc &person = spawn_npc( p.xy(), "test_talker" );
        person.set_attitude( NPCATT_NULL );
        // Aim at the torso. An eye-level ray passes above an 80% billboard.
        CHECK( actions_of( choices_for( 30 ) ) == std::vector<action_id>{ ACTION_CHAT } );
        clear_npcs();
        spawn_test_monster( "mon_zombie", p );
        const auto choices = choices_for( 30 );
        CHECK( actions_of( choices ).empty() );
        CHECK( std::any_of( choices.begin(), choices.end(), []( const auto &choice ) {
            return choice.visible && choice.enabled && choice.command &&
                   std::string( choice.command ) == "FP3D_ATTACK";
        } ) );
    }
}

TEST_CASE( "fp3d_camera_ray_selects_surfaces_and_respects_occlusion", "[fp3d][interaction][ray]" )
{
    using namespace fp3d_snapshot;
    scene_snapshot scene;
    scene.origin = tripoint_abs_ms( 100000, -200000, 0 );
    const auto add = [&]( int x, int y, int z, terrain_kind kind = terrain_kind::floor ) -> cell & {
        cell tile;
        tile.position = scene.origin + tripoint_rel_ms( x, y, z );
        tile.terrain = kind == terrain_kind::wall ? "t_wall" : "t_floor";
        tile.kind = kind;
        scene.cells.push_back( tile );
        return scene.cells.back();
    };
    SECTION( "pitch selects a ground tile rather than the horizontal neighbour" ) {
        add( 0, 0, 0 );
        add( 0, -1, 0 );
        add( 0, -2, 0 );
        CHECK_FALSE( fp3d_targeting::ray( scene, 0, 0 ) );
        const auto ground = fp3d_targeting::ray( scene, 0, 45 );
        REQUIRE( ground );
        CHECK( ground->position == scene.origin + tripoint_rel_ms( 0, -2, 0 ) );
        REQUIRE( ground->outline );
        CHECK( ground->outline->height == 0 );
        CHECK( ground->outline->corners.front() == std::array<float, 3>{ -.5f, 0, -2.5f } );
        const auto feet = fp3d_targeting::ray( scene, 0, 80 );
        REQUIRE( feet );
        CHECK( feet->position == scene.origin );
    }
    SECTION( "yaw and confirmed camera interpolation offset match rendered coordinates" ) {
        add( 2, 0, 0, terrain_kind::wall );
        const auto east = fp3d_targeting::ray( scene, 90, 0 );
        REQUIRE( east );
        CHECK( east->position == scene.origin + tripoint_rel_ms( 2, 0, 0 ) );
        CHECK_FALSE( fp3d_targeting::ray( scene, 0, 0 ) );
        add( 0, -2, 0, terrain_kind::wall );
        CHECK_FALSE( fp3d_targeting::ray( scene, 0, 0, { .8f, 0 } ) );
        REQUIRE( fp3d_targeting::ray( scene, 0, 0, { .2f, 0 } ) );
    }
    SECTION( "published picks follow live cutaway and rebuilt rows at the same address" ) {
        scene.render_generation = 1;
        scene.geometry_generation = 1;
        add( 0, 0, 1 ).over_avatar_region = true;
        REQUIRE( fp3d_targeting::ray( scene, 0, -80 ) );
        scene.camera_cutaway = true;
        CHECK_FALSE( fp3d_targeting::ray( scene, 0, -80 ) );
        scene.camera_cutaway = false;
        REQUIRE( fp3d_targeting::ray( scene, 0, -80 ) );
        ++scene.render_generation;
        ++scene.geometry_generation;
        scene.cells.front().position = scene.origin + tripoint_rel_ms( 0, -2, 0 );
        const auto floor = fp3d_targeting::ray( scene, 0, 45 );
        REQUIRE( floor );
        CHECK( floor->position == scene.cells.front().position );
        scene.origin += tripoint_rel_ms::east;
        CHECK_FALSE( fp3d_targeting::ray( scene, 0, 45 ) );
    }
    SECTION( "the nearest wall wins regardless of snapshot ordering" ) {
        add( 0, -4, 0, terrain_kind::wall );
        add( 0, -1, 0, terrain_kind::wall );
        const auto wall = fp3d_targeting::ray( scene, 0, 0 );
        REQUIRE( wall );
        CHECK( wall->position == scene.origin + tripoint_rel_ms::north );
    }
    SECTION( "memory and enclosure geometry block hidden targets" ) {
        add( 0, -3, 0, terrain_kind::wall );
        auto &wall = add( 0, -1, 0, terrain_kind::wall );
        wall.known = knowledge::remembered;
        CHECK_FALSE( fp3d_targeting::ray( scene, 0, 0 ) );
        wall.known = knowledge::visible;
        wall.exterior_only = true;
        CHECK_FALSE( fp3d_targeting::ray( scene, 0, 0 ) );
    }
    SECTION( "a ceiling occludes the floor above" ) {
        add( 0, 0, 0 ).ceiling_present = true;
        add( 0, 0, 1 ).floor_present = false;
        const auto ceiling = fp3d_targeting::ray( scene, 0, -80 );
        REQUIRE( ceiling );
        CHECK( ceiling->position == scene.origin );
        scene.cells.front().ceiling_present = false;
        scene.cells.back().floor_present = true;
        const auto upstairs = fp3d_targeting::ray( scene, 0, -80 );
        REQUIRE( upstairs );
        CHECK( upstairs->position == scene.origin + tripoint_rel_ms::above );
    }
    SECTION( "open door aperture does not block the ray" ) {
        add( 0, -1, 0, terrain_kind::open_door );
        add( 0, -3, 0, terrain_kind::wall );
        const auto beyond = fp3d_targeting::ray( scene, 0, 0 );
        REQUIRE( beyond );
        CHECK( beyond->position == scene.origin + tripoint_rel_ms( 0, -3, 0 ) );
        scene.cells.front().kind = terrain_kind::closed_door;
        const auto closed = fp3d_targeting::ray( scene, 0, 0 );
        REQUIRE( closed );
        CHECK( closed->position == scene.origin + tripoint_rel_ms::north );
    }
    SECTION( "only dialogue picking can select the visible speaker behind glass" ) {
        auto &glass = add( 0, -1, 0, terrain_kind::window );
        glass.terrain = "t_window";
        auto &person = scene.sprites.emplace_back();
        person.kind = sprite_kind::character;
        person.id = "npc_male";
        person.position = scene.origin + tripoint_rel_ms( 0, -3, 0 );
        person.creature_entity_id = 73;
        const auto pick = [&]( bool talk ) {
            return fp3d_targeting::ray( scene, 0, 10, {}, 6, 0, 0, 1, false, false, 1, talk );
        };
        REQUIRE( pick( false ) );
        CHECK( pick( false )->position == glass.position );
        REQUIRE( pick( true ) );
        CHECK( pick( true )->creature_entity_id == 73 );
        glass.kind = terrain_kind::glass;
        glass.terrain = "t_wall_glass";
        REQUIRE( pick( true ) );
        CHECK( pick( true )->creature_entity_id == 73 );
        add( 0, -2, 0, terrain_kind::wall );
        REQUIRE( pick( true ) );
        CHECK_FALSE( pick( true )->creature_entity_id );
    }
    SECTION( "window glass is selectable but an empty opening is transparent" ) {
        add( 0, -1, 0, terrain_kind::window );
        add( 0, -3, 0, terrain_kind::wall );
        const auto glazed = fp3d_targeting::ray( scene, 0, 0 );
        REQUIRE( glazed );
        CHECK( glazed->position == scene.origin + tripoint_rel_ms::north );
        scene.cells.front().pane = window_pane::opening;
        const auto opening = fp3d_targeting::ray( scene, 0, 0 );
        REQUIRE( opening );
        CHECK( opening->position == scene.origin + tripoint_rel_ms( 0, -3, 0 ) );
    }
    SECTION( "glass doors remain selectable and damaged wood has an actual opening" ) {
        using shape = terrain_kind;
        auto &barrier = add( 0, -2, 0 );
        barrier.terrain = "t_door_b";
        barrier.kind = terrain_shape( barrier.terrain );
        REQUIRE( barrier.kind == shape::damaged_door );
        add( 0, -4, 0, shape::wall );
        const auto through = fp3d_targeting::ray( scene, 0, 0 );
        REQUIRE( through );
        CHECK( through->position == scene.origin + tripoint_rel_ms( 0, -4, 0 ) );
        const auto lower_opening = fp3d_targeting::ray( scene, 0, 25 );
        CHECK( ( !lower_opening || lower_opening->position != scene.cells.front().position ) );
        const auto edge = fp3d_targeting::ray( scene, 0, 0, { .40f, 0 } );
        REQUIRE( edge );
        CHECK( edge->position == scene.cells.front().position );
        CHECK( terrain_shape( "t_door_locked" ) == shape::closed_door );
        CHECK( terrain_shape( "t_door_metal_locked" ) == shape::closed_door );
        CHECK( terrain_shape( "t_door_frame" ) == shape::open_door );
        CHECK( terrain_shape( "t_door_glass_o" ) == shape::open_door );
        for( const std::string id : { "t_door_glass_c", "t_wall_glass", "t_door_glass_frosted_c" } ) {
            scene.cells.front().terrain = id;
            scene.cells.front().kind = terrain_shape( id );
            REQUIRE( scene.cells.front().kind == shape::glass );
            const auto glass = fp3d_targeting::ray( scene, 0, 0 );
            REQUIRE( glass );
            CHECK( glass->position == scene.cells.front().position );
        }
    }
    SECTION( "visible sprites need a ray intersection and cannot bypass a wall" ) {
        sprite image;
        image.kind = sprite_kind::monster;
        image.position = scene.origin + tripoint_rel_ms( 0, -2, 0 );
        image.id = "mon_zombie";
        image.height = 1.8f;
        scene.sprites.push_back( image );
        auto target = fp3d_targeting::ray( scene, 0, 0 );
        REQUIRE( target );
        CHECK( target->type == fp3d_targeting::kind::creature );
        CHECK_FALSE( fp3d_targeting::ray( scene, 40, 0 ) );
        add( 0, -1, 0, terrain_kind::wall );
        target = fp3d_targeting::ray( scene, 0, 0 );
        REQUIRE( target );
        CHECK( target->type == fp3d_targeting::kind::terrain );
    }
    SECTION( "ground items use the visible quad and held items cannot be selected" ) {
        add( 0, -1, 0 );
        sprite image;
        image.kind = sprite_kind::item;
        image.position = scene.origin + tripoint_rel_ms::north;
        image.id = "rock";
        image.height = .3f;
        scene.sprites.push_back( image );
        const auto item = fp3d_targeting::ray( scene, 0, 55 );
        REQUIRE( item );
        CHECK( item->type == fp3d_targeting::kind::item );
        CHECK( item->id == "rock" );
        scene.sprites.front().kind = sprite_kind::held_item;
        const auto ground = fp3d_targeting::ray( scene, 0, 55 );
        REQUIRE( ground );
        CHECK( ground->type == fp3d_targeting::kind::terrain );
    }
    SECTION( "crossed vegetation is selectable above its ground" ) {
        auto &plant = add( 0, -1, 0 );
        plant.vegetation = "t_shrub";
        plant.vegetation_height = 1.2f;
        add( 0, -4, 0 );
        const auto shrub = fp3d_targeting::ray( scene, 0, 30 );
        REQUIRE( shrub );
        CHECK( shrub->position == scene.origin + tripoint_rel_ms::north );
        scene.cells.front().vegetation_height = 0;
        const auto ground = fp3d_targeting::ray( scene, 0, 30 );
        CHECK_FALSE( ground );
    }
    SECTION( "ramp slope intercepts the ray above its base" ) {
        auto &ramp = add( 0, -1, 0 );
        ramp.is_ramp = true;
        ramp.ramp_delta = 1;
        add( 0, -3, 0, terrain_kind::wall );
        const auto surface = fp3d_targeting::ray( scene, 0, 0 );
        REQUIRE( surface );
        CHECK( surface->position == scene.origin + tripoint_rel_ms::north );
        REQUIRE( surface->outline );
        CHECK( surface->outline->corners.front()[1] == fp3d_camera::floor_height );
        CHECK( surface->outline->corners.back()[1] == 0 );
        CHECK_FALSE( fp3d_targeting::ray( scene, 0, 0, { .8f, 0 } ) );
        scene.cells.front().is_ramp = false;
        const auto beyond = fp3d_targeting::ray( scene, 0, 0 );
        REQUIRE( beyond );
        CHECK( beyond->position == scene.origin + tripoint_rel_ms( 0, -3, 0 ) );
    }
    SECTION( "a descending ramp uses its signed floor height" ) {
        auto &ramp = add( 0, -1, 1 );
        ramp.is_ramp = true;
        ramp.ramp_delta = -1;
        add( 0, -3, 0, terrain_kind::wall );
        const auto surface = fp3d_targeting::ray( scene, 0, 0 );
        REQUIRE( surface );
        CHECK( surface->position == scene.origin + tripoint_rel_ms( 0, -1, 1 ) );
    }
    SECTION( "a tread below the landing selects the paired entrance on this floor" ) {
        auto &entry = add( 0, -1, 0 );
        entry.goes_down = true;
        entry.terrain = "t_stairs_down";
        auto &lower = add( 0, -1, -1 );
        lower.goes_up = true;
        lower.terrain = "t_stairs_up";
        const auto stair = fp3d_targeting::ray( scene, 0, 57 );
        REQUIRE( stair );
        REQUIRE( stair->outline );
        CHECK( stair->position == scene.origin + tripoint_rel_ms::north );
        CHECK( stair->id == "t_stairs_down" );
        scene.cells.front().known = knowledge::remembered;
        const auto hidden = fp3d_targeting::ray( scene, 0, 57 );
        CHECK_FALSE( ( hidden && hidden->position.z() == scene.origin.z() ) );
    }
    SECTION( "stair treads span the full tile width" ) {
        add( 0, -1, 0 ).goes_up = true;
        add( 0, -1, 1 ).goes_down = true;
        add( 0, -3, 0, terrain_kind::wall );
        const auto steps = fp3d_targeting::ray( scene, 0, 0, { .25f, 0 } );
        REQUIRE( steps );
        CHECK( steps->position == scene.origin + tripoint_rel_ms::north );
        const auto side = fp3d_targeting::ray( scene, 0, 0, { -.25f, 0 } );
        REQUIRE( side );
        CHECK( side->position == scene.origin + tripoint_rel_ms::north );
    }
    SECTION( "a matched upper stair opening has no synthetic full ceiling" ) {
        auto &stairs = add( 0, 0, 0 );
        stairs.goes_up = true;
        stairs.ceiling_present = true;
        add( 0, 0, 1 ).goes_down = true;
        CHECK_FALSE( fp3d_targeting::ray( scene, 0, -90, { .25f, .4f } ) );
        CHECK_FALSE( fp3d_targeting::ray( scene, 0, -90, { -.25f, .4f } ) );
    }
    SECTION( "six-tile range is finite" ) {
        add( 0, -8, 0, terrain_kind::wall );
        CHECK_FALSE( fp3d_targeting::ray( scene, 0, 0 ) );
        add( 0, -5, 0, terrain_kind::wall );
        REQUIRE( fp3d_targeting::ray( scene, 0, 0 ) );
    }
}
TEST_CASE( "fp3d_overhead_pointer_ray_shares_the_rendered_camera",
           "[fp3d][interaction][ray][overhead]" )
{
    using namespace fp3d_snapshot;
    scene_snapshot scene;
    scene.origin = tripoint_abs_ms( 100000, -200000, 0 );
    scene.render_generation = 3;
    for( int y = -6; y <= 6; ++y ) {
        for( int x = -6; x <= 6; ++x ) {
            cell tile;
            tile.position = scene.origin + tripoint_rel_ms( x, y, 0 );
            tile.terrain = "t_floor";
            tile.kind = terrain_kind::floor;
            scene.cells.push_back( tile );
        }
    }
    fp3d_camera::orbit view;
    view.azimuth = 0;
    view.distance = 12;
    const auto pose = fp3d_camera::orbit_pose( view, 0, 0 );
    const float reach = 48;
    // The centre of the viewport is the pivot, i.e. the avatar's own tile.
    const auto centre = fp3d_targeting::ray( scene, pose.yaw, pose.pitch, pose.eye, reach, 0, 0 );
    REQUIRE( centre );
    CHECK( centre->position == scene.origin );

    // Project any world point through the same frustum, then pick it back.
    // Rendering and picking therefore agree at every screen position, which is
    // what the overhead pointer needs and the first-person reticle never sees.
    constexpr float radians = 3.14159265358979323846f / 180;
    const float cp = std::cos( pose.pitch * radians );
    const float sp = std::sin( pose.pitch * radians );
    const float cy = std::cos( pose.yaw * radians );
    const float sy = std::sin( pose.yaw * radians );
    const float tangent = fp3d_camera::horizontal_tangent();
    const float aspect = 1.6f;
    const auto project = [&]( float wx, float wy, float height, float &nx, float &ny ) {
        const float dx = wx - pose.eye.x;
        const float dy = wy - pose.eye.y;
        const float dz = height - pose.eye.height;
        const float depth = dx * cp * sy + dy * ( -cp * cy ) + dz * ( -sp );
        REQUIRE( depth > 0 );
        const float right = dx * cy + dy * sy;
        const float up = dx * sp * sy + dy * ( -sp * cy ) + dz * cp;
        nx = right / ( depth * tangent );
        ny = up / ( depth * tangent / aspect );
    };
    for( const tripoint_rel_ms offset : {
             tripoint_rel_ms::zero, tripoint_rel_ms::north, tripoint_rel_ms::east,
             tripoint_rel_ms::south, tripoint_rel_ms::west,
             tripoint_rel_ms( 2, -3, 0 ), tripoint_rel_ms( -3, 2, 0 )
         } ) {
        CAPTURE( offset );
        float nx = 0;
        float ny = 0;
        project( static_cast<float>( offset.x() ), static_cast<float>( offset.y() ), 0, nx, ny );
        const auto picked = fp3d_targeting::ray( scene, pose.yaw, pose.pitch, pose.eye, reach,
                            nx, ny, aspect );
        REQUIRE( picked );
        CHECK( picked->position == scene.origin + offset );
        // Same reconstruction also reaches exactly the same answer from the
        // route the first-person reticle uses, proving no offset is baked in.
        if( offset == tripoint_rel_ms::zero ) {
            CHECK( nx == Approx( 0 ).margin( .001 ) );
            CHECK( ny == Approx( 0 ).margin( .001 ) );
        }
    }
    // The pointer cannot select a remembered or facade-only cell, and nothing
    // outside the avatar's own storey is ever produced.
    auto remembered = scene;
    for( auto &tile : remembered.cells ) {
        if( tile.position == scene.origin ) {
            tile.known = knowledge::remembered;
        }
    }
    const auto origin_only = fp3d_targeting::ray( remembered, pose.yaw, pose.pitch, pose.eye,
                             reach, 0, 0 );
    CHECK_FALSE( origin_only );
    auto above = scene;
    cell upper;
    upper.position = scene.origin + tripoint_rel_ms::above;
    upper.terrain = "t_floor";
    above.cells.push_back( upper );
    // A cell on the storey above cannot capture a downward pointer ray.
    const auto downstairs = fp3d_targeting::ray( above, pose.yaw, pose.pitch, pose.eye, reach, 0, 0 );
    REQUIRE( downstairs );
    CHECK( downstairs->position == scene.origin );
    CHECK( downstairs->position.z() == scene.origin.z() );

    auto support = std::find_if( scene.cells.begin(), scene.cells.end(), [&]( const cell &tile ) {
        return tile.position == scene.origin;
    } );
    REQUIRE( support != scene.cells.end() );
    support->furniture = fp3d_furniture::describe( "f_tourist_table" );
    REQUIRE( support->furniture );
    sprite item;
    item.position = support->position;
    item.kind = sprite_kind::item;
    item.id = "apple";
    item.elevation = fp3d_furniture::item_surface( support->furniture->shape );
    item.height = .44f;
    scene.sprites.push_back( item );
    float nx = 0;
    float ny = 0;
    project( .2f * sp * sy, -.2f * sp * cy, item.elevation + .04f + .2f * cp, nx, ny );
    const auto hovered = fp3d_targeting::ray( scene, pose.yaw, pose.pitch, pose.eye,
                         reach, nx, ny, aspect, true );
    REQUIRE( hovered );
    CHECK( hovered->type == fp3d_targeting::kind::item );
    CHECK( hovered->id == "apple" );
}

TEST_CASE( "fp3d_reticle_attack_selects_native_melee_or_targeted_smash",
           "[fp3d][interaction][combat]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto p = you.pos_bub( here ) + tripoint_rel_ms::north;
    here.ter_set( p, ter_str_id( "t_window" ) );
    fp3d_snapshot::prepare_view( you, here );
    const auto target = fp3d_targeting::ray( fp3d_snapshot::capture( you, here ), 0, 0 );
    REQUIRE( target );
    REQUIRE( target->position == here.get_abs( p ) );
    const auto clock = calendar::turn;
    const auto engine = rng_get_engine();
    const int moves = you.get_moves();
    const auto smash = fp3d_interaction::resolve( "FP3D_ATTACK", target, you, here );
    REQUIRE( smash );
    CHECK( smash->action == ACTION_SMASH );
    CHECK( smash->position == p );
    CHECK_FALSE( smash->targeted_melee );
    auto stale = *target;
    stale.position += tripoint_rel_ms::north;
    CHECK_FALSE( fp3d_interaction::resolve( "FP3D_ATTACK", stale, you, here ) );
    stale = *target;
    stale.position += tripoint_rel_ms::above;
    CHECK_FALSE( fp3d_interaction::resolve( "FP3D_ATTACK", stale, you, here ) );
    stale = *target;
    stale.origin += tripoint_rel_ms::east;
    CHECK_FALSE( fp3d_interaction::resolve( "FP3D_ATTACK", stale, you, here ) );
    CHECK( rng_get_engine() == engine );
    CHECK( calendar::turn == clock );
    CHECK( you.get_moves() == moves );

    here.ter_set( p, ter_str_id( "t_floor" ) );
    monster &zed = spawn_test_monster( "mon_zombie", p );
    fp3d_snapshot::prepare_view( you, here );
    // The adjacent sprite's torso sits below the default eye-level ray.
    const auto creature = fp3d_targeting::ray( fp3d_snapshot::capture( you, here ), 0, 22 );
    REQUIRE( creature );
    REQUIRE( creature->type == fp3d_targeting::kind::creature );
    const auto attack = fp3d_interaction::resolve( "FP3D_ATTACK", creature, you, here );
    REQUIRE( attack );
    CHECK( attack->targeted_melee );
    CHECK( attack->position == zed.pos_bub( here ) );
    item gun( itype_id( "glock_19" ) );
    gun.ammo_set( itype_id( "9mm" ), 10 );
    you.set_wielded_item( gun );
    const auto gun_melee = fp3d_interaction::resolve( "FP3D_ATTACK", creature, you, here );
    REQUIRE( gun_melee );
    CHECK( gun_melee->targeted_melee );
    CHECK( gun_melee->action != ACTION_FIRE );
    CHECK( you.get_wielded_item()->ammo_remaining() == 10 );
    const auto aim = fp3d_interaction::resolve( "FP3D_AIM", creature, you, here );
    REQUIRE( aim );
    CHECK( aim->action == ACTION_FIRE );
}

TEST_CASE( "fp3d_melee_cancel_protects_neutral_and_friendly_npcs_and_clears_held_attack",
           "[fp3d][interaction][combat][npc]" )
{
    clear_avatar();
    clear_map();
    clear_npcs();
    on_out_of_scope cleanup( []() { clear_npcs(); } );
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    npc &person = spawn_npc( point_bub_ms( 65, 64 ), "test_talker" );
    for( const auto attitude : { NPCATT_NULL, NPCATT_FOLLOW } ) {
        person.set_attitude( attitude );
        fp3d_snapshot::prepare_view( you, here );
        REQUIRE( you.sees( here, person ) );
        REQUIRE_FALSE( person.is_enemy() );
        auto &input = fp3d_input::world_gestures();
        REQUIRE( input.event( input_event( MouseInput::LeftButtonPressed, input_event_t::mouse ), true, 1000 ) );
        CHECK( input.poll( 1000 ) == "FP3D_ATTACK" );
        const int hp = person.get_hp();
        const int moves = you.get_moves();
        const int stamina = you.get_stamina();
        const auto origin = you.pos_abs();
        const auto clock = calendar::turn;
        const auto engine = rng_get_engine();
        // Native query_popup cancels in test mode; never auto-accept danger.
        CHECK_FALSE( fp3d_interaction::melee( you, here, person.pos_bub( here ) ) );
        CHECK( input.poll( 2000 ).empty() );
        CHECK( person.get_attitude() == attitude );
        CHECK( person.get_hp() == hp );
        CHECK( you.get_moves() == moves );
        CHECK( you.get_stamina() == stamina );
        CHECK( you.pos_abs() == origin );
        CHECK( calendar::turn == clock );
        CHECK( rng_get_engine() == engine );
    }
}

TEST_CASE( "fp3d_melee_attacks_hostile_npc_without_displacement_or_dialogue",
           "[fp3d][interaction][combat][npc]" )
{
    clear_avatar();
    clear_map();
    clear_npcs();
    on_out_of_scope cleanup( []() { clear_npcs(); } );
    set_time_to_day();
    g->set_safe_mode( SAFE_MODE_OFF );
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    npc &person = spawn_npc( point_bub_ms( 65, 64 ), "test_talker" );
    person.set_attitude( NPCATT_KILL );
    fp3d_snapshot::prepare_view( you, here );
    REQUIRE( you.sees( here, person ) );
    REQUIRE( person.is_enemy() );
    you.set_moves( 1000 );
    const auto origin = you.pos_abs();
    const auto position = person.pos_abs();
    const auto clock = calendar::turn;
    REQUIRE( fp3d_interaction::melee( you, here, person.pos_bub( here ) ) );
    CHECK( you.get_moves() < 1000 );
    CHECK( you.pos_abs() == origin );
    CHECK( person.pos_abs() == position );
    CHECK( calendar::turn == clock );
    CHECK_FALSE( fp3d_interaction::melee( you, here, you.pos_bub( here ) ) );
    CHECK_FALSE( fp3d_interaction::melee( you, here, tripoint_bub_ms( 65, 62, 0 ) ) );
}
TEST_CASE( "fp3d_smash_reticle_selects_furniture_and_ground_items_without_movement",
           "[fp3d][interaction][combat]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto p = you.pos_bub( here ) + tripoint_rel_ms::north;
    const auto origin = you.pos_abs();
    SECTION( "furniture" ) {
        here.furn_set( p, furn_str_id( "f_crate_c" ) );
    }
    SECTION( "ground item" ) {
        here.add_item_or_charges( p, item( itype_id( "rock" ) ) );
    }
    fp3d_snapshot::prepare_view( you, here );
    const auto target = fp3d_targeting::ray( fp3d_snapshot::capture( you, here ), 0, 55 );
    REQUIRE( target );
    REQUIRE( target->position == here.get_abs( p ) );
    const auto engine = rng_get_engine();
    const auto attack = fp3d_interaction::resolve( "FP3D_ATTACK", target, you, here );
    REQUIRE( attack );
    CHECK( attack->action == ACTION_SMASH );
    CHECK( attack->position == p );
    CHECK_FALSE( attack->targeted_melee );
    CHECK( you.pos_abs() == origin );
    CHECK( rng_get_engine() == engine );
}

TEST_CASE( "fp3d_explicit_melee_never_redirects_stunned_input_or_attacks_an_empty_tile",
           "[fp3d][interaction][combat]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    g->set_safe_mode( SAFE_MODE_OFF );
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    monster &zed = spawn_test_monster( "mon_zombie", you.pos_bub( here ) + tripoint_rel_ms::north );
    monster &other = spawn_test_monster( "mon_zombie", you.pos_bub( here ) + tripoint_rel_ms::east );
    fp3d_snapshot::prepare_view( you, here );
    you.add_effect( efftype_id( "stunned" ), 1_minutes );
    you.set_moves( 1000 );
    const auto origin = you.pos_abs();
    const int other_hp = other.get_hp();
    REQUIRE( fp3d_interaction::melee( you, here, zed.pos_bub( here ) ) );
    CHECK( you.get_moves() < 1000 );
    CHECK( you.pos_abs() == origin );
    CHECK( other.get_hp() == other_hp );
    const int moves = you.get_moves();
    const auto engine = rng_get_engine();
    CHECK_FALSE( fp3d_interaction::melee( you, here, you.pos_bub( here ) + tripoint_rel_ms::south ) );
    CHECK( you.get_moves() == moves );
    CHECK( rng_get_engine() == engine );
    CHECK( you.pos_abs() == origin );
}

TEST_CASE( "fp3d_melee_cancel_also_protects_friendly_monsters", "[fp3d][interaction][combat]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    monster &pet = spawn_test_monster( "mon_zombie", you.pos_bub( here ) + tripoint_rel_ms::north );
    pet.friendly = -1;
    fp3d_snapshot::prepare_view( you, here );
    REQUIRE( pet.attitude_to( you ) != Creature::Attitude::HOSTILE );
    const int hp = pet.get_hp();
    const int moves = you.get_moves();
    const auto origin = you.pos_abs();
    const auto position = pet.pos_abs();
    const auto engine = rng_get_engine();
    CHECK_FALSE( fp3d_interaction::melee( you, here, pet.pos_bub( here ) ) );
    CHECK( pet.get_hp() == hp );
    CHECK( pet.pos_abs() == position );
    CHECK( you.pos_abs() == origin );
    CHECK( you.get_moves() == moves );
    CHECK( rng_get_engine() == engine );
}
TEST_CASE( "fp3d_downspout_E_wheel_routes_only_native_climbing_actions",
           "[fp3d][interaction][pipe_wheel]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto pipe_pos = you.pos_bub( here ) + tripoint_rel_ms::north;
    const auto initial_moves = you.get_moves();
    const auto initial_pos = you.pos_abs();
    const auto initial_turn = calendar::turn;
    const auto initial_rng = rng_get_engine();

    for( const std::string &id : { "t_gutter_downspout", "t_vitrified_downspout",
                                   "t_gutter_drop", "t_vitrified_gutter_drop" } ) {
        here.ter_set( pipe_pos, ter_str_id( id ) );
        const fp3d_targeting::target target{ you.pos_abs(), here.get_abs( pipe_pos ),
                                            fp3d_targeting::kind::terrain, id };
        REQUIRE( fp3d_interaction::valid( target, you, here ) );
        const auto entries = fp3d_interaction::context_entries( target, you, here );
        const bool lower = id.find( "downspout" ) != std::string::npos;
        CHECK( entries[0].visible );
        CHECK( entries[0].enabled == lower );
        CHECK( entries[0].action == ACTION_MOVE_UP );
        REQUIRE( entries[0].command );
        CHECK( std::string( entries[0].command ) == "FP3D_PIPE_UP" );
        CHECK( entries[1].visible );
        CHECK( entries[1].enabled == !lower );
        CHECK( entries[1].action == ACTION_MOVE_DOWN );
        REQUIRE( entries[1].command );
        CHECK( std::string( entries[1].command ) == "FP3D_PIPE_DOWN" );
        CHECK( entries[7].visible );
        CHECK( entries[7].action == ACTION_NULL );
        const auto request = fp3d_interaction::resolve(
                                 lower ? "FP3D_PIPE_UP" : "FP3D_PIPE_DOWN", target, you, here );
        REQUIRE( request );
        CHECK( request->action == ( lower ? ACTION_MOVE_UP : ACTION_MOVE_DOWN ) );
        CHECK_FALSE( request->position );
        CHECK_FALSE( fp3d_interaction::resolve(
                         lower ? "FP3D_PIPE_DOWN" : "FP3D_PIPE_UP", target, you, here ) );
    }

    // A stale, replaced, distant or wrong-type target cannot climb.
    here.ter_set( pipe_pos, ter_str_id( "t_floor" ) );
    const fp3d_targeting::target stale{ you.pos_abs(), here.get_abs( pipe_pos ),
                                       fp3d_targeting::kind::terrain, "t_gutter_downspout" };
    CHECK_FALSE( fp3d_interaction::resolve( "FP3D_PIPE_UP", stale, you, here ) );
    here.ter_set( pipe_pos, ter_str_id( "t_gutter_downspout" ) );
    auto distant = stale;
    distant.position += tripoint_rel_ms::north;
    CHECK_FALSE( fp3d_interaction::resolve( "FP3D_PIPE_UP", distant, you, here ) );
    const fp3d_targeting::target wrong_kind{ you.pos_abs(), here.get_abs( pipe_pos ),
                                            fp3d_targeting::kind::furniture, "f_null" };
    CHECK_FALSE( fp3d_interaction::resolve( "FP3D_PIPE_UP", wrong_kind, you, here ) );
    CHECK( you.pos_abs() == initial_pos );
    CHECK( you.get_moves() == initial_moves );
    CHECK( calendar::turn == initial_turn );
    CHECK( rng_get_engine() == initial_rng );
}

TEST_CASE( "fp3d_hover_prefers_a_visible_creature_over_the_tile_below_it",
           "[fp3d][interaction][targeting]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto p = you.pos_bub( here ) + tripoint_rel_ms::north;
    here.ter_set( p, ter_str_id( "t_floor" ) );
    spawn_test_monster( "mon_zombie", p );
    fp3d_snapshot::prepare_view( you, here );

    // Pointing at the standing actor's body: the floor of its own tile is
    // reached at almost the same depth, so the actor must still win the pick.
    for( const int pitch : { 30, 40, 45 } ) {
        CAPTURE( pitch );
        const auto target = fp3d_targeting::ray( fp3d_snapshot::capture( you, here ), 0, pitch );
        REQUIRE( target );
        CHECK( target->type == fp3d_targeting::kind::creature );
        CHECK( target->id == "mon_zombie" );
        CHECK( target->position == here.get_abs( p ) );
    }

    // Aiming steeply past the actor's feet reaches the floor first, and there
    // the ordinary tile pick is kept: the creature is only preferred where its
    // silhouette is really under the ray.
    const auto feet = fp3d_targeting::ray( fp3d_snapshot::capture( you, here ), 0, 60 );
    REQUIRE( feet );
    CHECK( feet->type == fp3d_targeting::kind::terrain );
}

TEST_CASE( "reach_reticle_checks_the_character_path_in_both_3d_cameras",
           "[fp3d][combat][realtime_melee_reach]" )
{
    using modern_reach::cue;
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const bool shoulder = GENERATE( false, true );
    const int distance = GENERATE( 2, 3 );
    CAPTURE( shoulder, distance );
    const auto origin = you.pos_bub( here );
    monster &enemy = spawn_test_monster( "mon_zombie", origin + tripoint_rel_ms( 0, -distance, 0 ) );
    you.set_wielded_item( item( itype_id( "spear_wood" ) ) );
    REQUIRE( modern_reach::range( you, you.get_wielded_item() ) == 2 );
    CHECK_FALSE( modern_reach::throw_on_aim( you, you.get_wielded_item() ) );
    fp3d_snapshot::prepare_view( you, here );
    const auto scene = fp3d_snapshot::capture( you, here );
    const auto eye = fp3d_camera::offset{};
    const auto camera = fp3d_camera::third_person_shoulder_pose( eye,
                        distance == 2 ? -13.f : -9.f, 16.f, 2.f, 1.f );
    const auto ray = fp3d_camera::third_person_aim_pose( camera, eye );
    const auto hit = shoulder ? fp3d_targeting::ray( scene, ray.yaw, ray.pitch, ray.eye ) :
                     fp3d_targeting::ray( scene, 0, 16 );
    REQUIRE( hit );
    REQUIRE( hit->type == fp3d_targeting::kind::creature );
    REQUIRE( hit->position == enemy.pos_abs() );
    const auto moves = you.get_moves();
    const auto turn = calendar::turn;
    const auto rng = rng_get_engine();
    CHECK( modern_reach::check_target( you, here, 2, hit ) == ( distance == 2 ? cue::ready : cue::distant ) );
    CHECK( modern_reach::check_target( you, here, 3, hit ) == cue::ready );
    CHECK( modern_reach::check_target( you, here, 3, std::nullopt ) == cue::empty );
    CHECK( you.get_moves() == moves );
    CHECK( turn == calendar::turn );
    CHECK( rng == rng_get_engine() );
    here.ter_set( origin + tripoint_rel_ms::north, ter_str_id( "t_wall_glass" ) );
    fp3d_snapshot::prepare_view( you, here );
    REQUIRE( you.sees( here, enemy ) );
    CHECK( modern_reach::check_target( you, here, 3, hit ) == cue::blocked );
    you.set_wielded_item( item( itype_id( "rock" ) ) );
    CHECK( modern_reach::throw_on_aim( you, you.get_wielded_item() ) );
    CHECK_FALSE( modern_reach::range( you, you.get_wielded_item() ) );
}

TEST_CASE( "pointer_melee_eligibility_uses_native_range_path_and_perception",
           "[fp3d][interaction][combat][pointer_melee]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto origin = you.pos_bub( here );
    const bool diagonal = GENERATE( false, true );
    monster &zed = spawn_test_monster( "mon_zombie", origin + tripoint_rel_ms( diagonal ? 1 : 0, -1, 0 ) );
    fp3d_snapshot::prepare_view( you, here );
    REQUIRE( fp3d_interaction::can_quick_melee( you, here, zed.pos_bub( here ) ) );
    const auto before_rng = rng_get_engine();
    const int before_moves = you.get_moves();
    for( int n = 0; n < 100; ++n ) {
        CHECK( fp3d_interaction::can_quick_melee( you, here, zed.pos_bub( here ) ) );
    }
    CHECK( you.get_moves() == before_moves );
    CHECK( rng_get_engine() == before_rng );
    CHECK_FALSE( fp3d_interaction::can_quick_melee( you, here, origin ) );
    CHECK_FALSE( fp3d_interaction::can_quick_melee( you, here, zed.pos_bub( here ) + tripoint_rel_ms::above ) );
    zed.setpos( here, origin + tripoint_rel_ms( 0, -2, 0 ) );
    fp3d_snapshot::prepare_view( you, here );
    CHECK_FALSE( fp3d_interaction::can_quick_melee( you, here, zed.pos_bub( here ) ) );
    item polearm( itype_id( "pike" ) );
    you.wield( polearm );
    REQUIRE( you.get_wielded_item()->reach_range( you ) >= 2 );
    CHECK( fp3d_interaction::can_quick_melee( you, here, zed.pos_bub( here ) ) );
    const auto between = origin + tripoint_rel_ms::north;
    here.ter_set( between, ter_str_id( "t_wall_glass" ) );
    fp3d_snapshot::prepare_view( you, here );
    REQUIRE( you.sees( here, zed ) );
    CHECK_FALSE( fp3d_interaction::can_quick_melee( you, here, zed.pos_bub( here ) ) );
    here.ter_set( between, ter_str_id( "t_wall" ) );
    fp3d_snapshot::prepare_view( you, here );
    CHECK_FALSE( fp3d_interaction::can_quick_melee( you, here, zed.pos_bub( here ) ) );
    here.ter_set( between, ter_str_id( "t_floor" ) );
    fp3d_snapshot::prepare_view( you, here );
    zed.friendly = -1;
    CHECK_FALSE( fp3d_interaction::can_quick_melee( you, here, zed.pos_bub( here ) ) );
    zed.friendly = 0;
    you.add_effect( efftype_id( "blind" ), 1_minutes );
    CHECK_FALSE( fp3d_interaction::can_quick_melee( you, here, zed.pos_bub( here ) ) );
    you.remove_effect( efftype_id( "blind" ) );
    zed.set_hp( 0 );
    CHECK_FALSE( fp3d_interaction::can_quick_melee( you, here, zed.pos_bub( here ) ) );
}

TEST_CASE( "pointer_melee_one_explicit_attack_does_not_move_or_attack_a_stale_target",
           "[fp3d][interaction][combat][pointer_melee]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    g->set_safe_mode( SAFE_MODE_OFF );
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const bool reach = GENERATE( false, true );
    if( reach ) { item polearm( itype_id( "pike" ) );
    you.wield( polearm ); }
    const auto p = you.pos_bub( here ) + tripoint_rel_ms( 0, reach ? -2 : -1, 0 );
    monster &zed = spawn_test_monster( "mon_zombie", p );
    monster &other = spawn_test_monster( "mon_zombie", you.pos_bub( here ) + tripoint_rel_ms::east );
    fp3d_snapshot::prepare_view( you, here );
    REQUIRE( fp3d_interaction::can_quick_melee( you, here, p ) );
    you.set_moves( 1000 );
    const auto origin = you.pos_abs();
    const int hp = other.get_hp();
    const auto turn = calendar::turn;
    melee::clear_stats();
    REQUIRE( fp3d_interaction::melee( you, here, p ) );
    CHECK( melee::get_stats().attack_count == 1 );
    CHECK( you.get_moves() < 1000 );
    CHECK( you.pos_abs() == origin );
    CHECK( calendar::turn == turn );
    CHECK( other.get_hp() == hp );
    zed.setpos( here, p + tripoint_rel_ms::west );
    const int moves = you.get_moves();
    CHECK_FALSE( fp3d_interaction::can_quick_melee( you, here, p ) );
    CHECK_FALSE( fp3d_interaction::melee( you, here, p ) );
    CHECK( you.get_moves() == moves );
    CHECK( melee::get_stats().attack_count == 1 );
    CHECK( you.pos_abs() == origin );
}

TEST_CASE( "pointer_sprite_alpha_rejects_padding_and_preserves_hole_contours",
           "[fp3d][pointer_melee]" )
{
    sprite_alpha_mask mask;
    mask.width = mask.height = 5;
    mask.pixels.resize( 25 );
    for( int y = 1; y <= 3; ++y ) {
        for( int x = 1; x <= 3; ++x ) { mask.pixels[y * 5 + x] = x != 2 || y != 2; }
    }
    CHECK_FALSE( mask.opaque( 0, 0 ) );
    CHECK_FALSE( mask.opaque( 2, 2 ) );
    CHECK_FALSE( mask.opaque( -1, 2 ) );
    CHECK( mask.opaque( 1, 1 ) );
    int edges = 0;
    mask.edges( 0, 0, 5, 5, [&]( int, int, int, int ) { ++edges; } );
    CHECK( edges == 16 ); // Twelve exterior edges plus the four around the hole.
}

TEST_CASE( "pointer_melee_overhead_billboard_pick_matches_scale_rotation_and_zoom",
           "[fp3d][pointer_melee][ray]" )
{
    using namespace fp3d_snapshot;
    scene_snapshot scene;
    scene.origin = tripoint_abs_ms( 10000, -10000, 4 );
    cell floor;
    floor.position = scene.origin + tripoint_rel_ms( 2, -1, 0 );
    floor.terrain = "t_floor";
    floor.kind = terrain_kind::floor;
    scene.cells.push_back( floor );
    sprite image;
    image.kind = sprite_kind::monster;
    image.id = "pointer_test_sprite";
    image.position = floor.position;
    image.height = 1.6f;
    image.display_scale = GENERATE( .5f, .8f, 1.3f );
    scene.sprites.push_back( image );
    fp3d_camera::orbit orbit;
    orbit.azimuth = GENERATE( 0.f, 90.f, 225.f );
    orbit.distance = GENERATE( 6.f, 16.f, 32.f );
    const auto view = fp3d_camera::orbit_pose( orbit, 0, 0 );
    const fp3d_camera::frustum camera( view.yaw, view.pitch, 1.6f );
    const float height = image.height * image.display_scale;
    const float rise = .04f + ( height - .04f ) * .6f * camera.up_y();
    const float x = 2.f + ( height - .04f ) * .6f * camera.up_x();
    const float y = -1.f + ( height - .04f ) * .6f * camera.up_z();
    const auto projected = fp3d_camera::project( view, 1.6f, x, rise, y );
    REQUIRE( projected );
    const auto target = fp3d_targeting::ray( scene, view.yaw, view.pitch, view.eye, 100.f,
                        ( *projected )[0], ( *projected )[1], 1.6f, true );
    REQUIRE( target );
    CHECK( target->type == fp3d_targeting::kind::creature );
    CHECK( target->position == image.position );
    const auto padding = fp3d_camera::project( view, 1.6f,
                         x + height * .6f * camera.right_x(), rise,
                         y + height * .6f * camera.right_z() );
    REQUIRE( padding );
    const auto outside = fp3d_targeting::ray( scene, view.yaw, view.pitch, view.eye, 100.f,
                         ( *padding )[0], ( *padding )[1], 1.6f, true );
    CHECK( ( !outside || outside->type != fp3d_targeting::kind::creature ) );
}

TEST_CASE( "pointer_melee_native_left_click_has_only_one_select_edge",
           "[fp3d][pointer_melee]" )
{
    input_context context( "DEFAULTMODE", keyboard_mode::keycode );
    context.register_action( "SELECT" );
    context.register_action( "CLICK_AND_DRAG" );
    CHECK( context.input_to_action( input_event( MouseInput::LeftButtonPressed, input_event_t::mouse ) ) == "CLICK_AND_DRAG" );
    CHECK( context.input_to_action( input_event( MouseInput::LeftButtonReleased, input_event_t::mouse ) ) == "SELECT" );
}
#endif
