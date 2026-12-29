#include "fp3d_furniture.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include <cmath>
#include "avatar.h"
#include "calendar.h"
#include "cata_catch.h"
#include "cata_scope_helpers.h"
#include "fp3d_model_profile.h"
#include "construction.h"
#include "fp3d_construction.h"
#include "fp3d_camera.h"
#include "fp3d_interaction.h"
#include "fp3d_snapshot.h"
#include "fp3d_peer_scene.h"
#include "game.h"
#include "item.h"
#include "map.h"
#include "mapdata.h"
#include "map_helpers.h"
#include "options_helpers.h"
#include "player_activity.h"
#include "player_helpers.h"
#include "rng.h"
#include "veh_appliance.h"
#include "vehicle.h"
#include "vpart_position.h"

TEST_CASE( "fp3d_furniture_blueprints_use_native_projects_without_changing_the_world",
           "[fp3d][furniture][blueprint]" )
{
    const auto &you = get_avatar();
    const auto &here = get_map();
    const auto origin = you.pos_abs();
    const auto before = here.furn( you.pos_bub( here ) );
    const auto engine = rng_get_engine();
    const auto clock = calendar::turn;
    const auto moves = you.get_moves();
    for( const std::string id : {
             "f_table", "f_chair", "f_bed", "f_bed_frame", "f_crate_c",
             "f_crate_o", "f_cupboard", "f_locker", "f_bookcase", "f_rack"
         } ) {
        CAPTURE( id );
        const auto project = std::find_if( get_constructions().begin(), get_constructions().end(),
        [&]( const construction & entry ) {
            return entry.post_is_furniture && entry.post_terrain == id;
        } );
        REQUIRE( project != get_constructions().end() );
        const auto ghost = fp3d_construction::terrain_preview( *project, origin );
        REQUIRE( ghost );
        REQUIRE( ghost->furniture );
        CHECK( ghost->furniture->id == id );
        CHECK( ghost->position == origin );
        CHECK_FALSE( ghost->floor_present );
        CHECK_FALSE( ghost->goes_up );
        CHECK_FALSE( ghost->ceiling_present );
    }
    const auto variant = fp3d_furniture::describe( "f_table_fancy" );
    REQUIRE( variant );
    CHECK( variant->shape == fp3d_furniture::kind::table );
    CHECK( variant->id == "f_table_fancy" );
    const auto locker = fp3d_furniture::describe( "f_locker" );
    const auto bookcase = fp3d_furniture::describe( "f_bookcase" );
    REQUIRE( locker );
    REQUIRE( bookcase );
    CHECK( locker->shape == fp3d_furniture::kind::locker );
    CHECK( locker->shape != bookcase->shape );
    CHECK( fp3d_furniture::describe( "f_woodstove" ) );
    CHECK_FALSE( fp3d_furniture::describe( "not_a_furniture" ) );
    CHECK( here.furn( you.pos_bub( here ) ) == before );
    CHECK( you.pos_abs() == origin );
    CHECK( you.get_moves() == moves );
    CHECK( calendar::turn == clock );
    CHECK( rng_get_engine() == engine );
}

TEST_CASE( "unarmed_visibility_after_aim_does_not_advance_the_simulation_rng",
           "[fp3d][vision][realtime_transport]" )
{
    clear_avatar();
    avatar &you = get_avatar();
    REQUIRE_FALSE( you.get_wielded_item() );
    restore_on_out_of_scope restore_target( you.last_target_pos );
    you.last_target_pos = you.pos_abs() + tripoint_rel_ms::north;
    const auto before = rng_get_engine();
    you.rebuild_aim_cache();
    CHECK( rng_get_engine() == before );
}

TEST_CASE( "fp3d_furniture_capture_items_and_revalidation_follow_native_visibility",
           "[fp3d][furniture][vision][interaction]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto p = you.pos_bub( here ) + tripoint_rel_ms::north;
    for( const std::string id : {
             "f_table", "f_chair", "f_bed", "f_washer", "f_dryer", "f_dishwasher", "f_woodstove",
             "f_stool", "f_glass_fridge"
         } ) {
        CAPTURE( id );
        here.furn_set( p, furn_str_id( id ) );
        here.i_clear( p );
        fp3d_snapshot::prepare_view( you, here );
        const auto engine = rng_get_engine();
        const auto clock = calendar::turn;
        const auto moves = you.get_moves();
        const auto scene = fp3d_snapshot::capture( you, here );
        const auto tile = std::find_if( scene.cells.begin(), scene.cells.end(), [&]( const auto & entry ) {
            return entry.position == here.get_abs( p );
        } );
        REQUIRE( tile != scene.cells.end() );
        REQUIRE( tile->furniture );
        CHECK( tile->furniture->id == id );
        const auto target = fp3d_targeting::ray( scene, 0, 40 );
        REQUIRE( target );
        CHECK( target->type == fp3d_targeting::kind::furniture );
        CHECK( target->id == id );
        CHECK( fp3d_interaction::valid( *target, you, here ) );
        CHECK( rng_get_engine() == engine );
        CHECK( calendar::turn == clock );
        CHECK( you.get_moves() == moves );
        here.add_item_or_charges( p, item( itype_id( "rock" ) ) );
        fp3d_snapshot::prepare_view( you, here );
        const auto with_item = fp3d_snapshot::capture( you, here );
        const auto image = std::find_if( with_item.sprites.begin(), with_item.sprites.end(),
        [&]( const auto & entry ) {
            return entry.position == here.get_abs( p ) && entry.kind == fp3d_snapshot::sprite_kind::item;
        } );
        REQUIRE( image != with_item.sprites.end() );
        CHECK( image->elevation ==
               Approx( fp3d_furniture::item_surface( tile->furniture->shape ) ) );
        // Bed items lie flat. Aim at the center of the surface one tile north.
        const float pitch = tile->furniture->shape == fp3d_furniture::kind::bed ?
                            std::atan( fp3d_camera::eye_height - image->elevation ) * 180.f / 3.14159265f : 30.f;
        const auto object = fp3d_targeting::ray( with_item, 0, pitch );
        REQUIRE( object );
        CHECK( object->type == fp3d_targeting::kind::item );
        CHECK( object->id == "rock" );
        here.furn_set( p, furn_str_id( "f_null" ) );
        CHECK_FALSE( fp3d_interaction::valid( *target, you, here ) );
        you.memorize_terrain( here.get_abs( p ), "t_floor", 0, 0 );
        here.invalidate_visibility_cache();
        const auto hidden = fp3d_snapshot::capture( you, here );
        CHECK( std::none_of( hidden.sprites.begin(), hidden.sprites.end(), []( const auto & sprite ) {
            return !sprite.is_avatar;
        } ) );
        CHECK( std::none_of( hidden.cells.begin(), hidden.cells.end(), []( const auto & entry ) {
            return entry.furniture.has_value();
        } ) );
    }
}

TEST_CASE( "fp3d_furniture_parts_fit_their_tiles_and_display_surfaces", "[fp3d][furniture]" )
{
    for( const std::string id : {
             "f_table", "f_chair", "f_bed", "f_bed_frame", "f_crate_c", "f_crate_o",
             "f_cupboard", "f_locker", "f_bookcase", "f_rack",
             "f_counter", "f_desk", "f_sofa", "f_sink", "f_oven", "f_fridge",
             "f_minifridge", "f_dresser", "f_wardrobe", "f_bathtub", "f_toilet",
             "f_bench", "f_bench_wooden", "f_bench_park", "f_armchair", "f_fireplace",
             "f_fireplace_stone", "f_washer", "f_dryer", "f_dishwasher", "f_woodstove",
             "f_stool", "f_glass_fridge"
         } ) {
        CAPTURE( id );
        const auto model = fp3d_furniture::describe( id );
        REQUIRE( model );
        CHECK( model->id == id );
        const auto &parts = fp3d_furniture::parts( model->shape );
        REQUIRE_FALSE( parts.empty() );
        CHECK( std::any_of( parts.begin(), parts.end(), []( const auto &part ) { return part.bottom == 0; } ) );
        for( const auto &part : parts ) {
            CHECK( part.width > 0 );
            CHECK( part.depth > 0 );
            CHECK( part.bottom >= 0 );
            CHECK( part.top > part.bottom );
            CHECK( part.top <= fp3d_camera::floor_height );
            CHECK( std::abs( part.x ) + part.width / 2 <= .501f );
            CHECK( std::abs( part.z ) + part.depth / 2 <= .501f );
        }
        const float elevation = fp3d_furniture::item_surface( model->shape );
        CHECK( std::any_of( parts.begin(), parts.end(), [&]( const auto &part ) {
            return std::abs( part.x ) <= part.width / 2 && std::abs( part.z ) <= part.depth / 2 &&
                   ( fp3d_furniture::shows_contents( model->shape ) ?
                     elevation > part.bottom && elevation < part.top : elevation == part.top );
        } ) );
    }
    // Both states have their own panel. Only the closed state spans the opening.
    for( const std::string id : { "f_counter_gate_c", "f_counter_gate_o" } ) {
        const auto gate = fp3d_furniture::describe( id );
        REQUIRE( gate );
        CHECK( gate->shape == fp3d_furniture::kind::udp_gate );
        const auto &panel = fp3d_models::object_parts( gate->shape, gate->id );
        REQUIRE_FALSE( panel.empty() );
        const bool crosses = std::any_of( panel.begin(), panel.end(), []( const auto &p ) {
            return std::abs( p.x ) < p.width * .5f;
        } );
        CHECK( crosses == ( id == "f_counter_gate_c" ) );
    }
    CHECK( fp3d_furniture::parts( fp3d_furniture::kind::mini_fridge ).front().top <
           fp3d_furniture::parts( fp3d_furniture::kind::fridge ).front().top );
    const auto freezer = fp3d_furniture::describe( "f_glass_fridge" );
    REQUIRE( freezer );
    CHECK( freezer->shape == fp3d_furniture::kind::chest_freezer );
    CHECK( fp3d_furniture::parts( freezer->shape ).back().top == Approx( 1 ) );
}

TEST_CASE( "fp3d_model_profiles_isolate_native_geometry", "[fp3d][furniture][model_profile]" )
{
    using namespace fp3d_models;
    using fp3d_furniture::kind;
    const auto save = current();
    on_out_of_scope restore( [save] { active.store( save ); } );
    active.store( identify( "UNDEAD_PEOPLE_BASE" ) );
    const auto *original = &parts( kind::table );
    const auto *pot = &parts( kind::gap_pot );
    const auto *castle = &parts( kind::udp_sand_castle );
    CHECK( undead() );
    active.store( identify( "UltimateCataclysm" ) );
    const auto *common = &parts( kind::table );
    const auto *sand = &parts( kind::udp_sand_castle );
    CHECK( common != original );
    CHECK( sand != castle );
    for( const auto *id : { "UltimateCataclysm", "Alternative Ultica", "Chibi_Ultica" } ) {
        active.store( identify( id ) );
        CAPTURE( id );
        CHECK( family() );
        CHECK_FALSE( undead() );
        CHECK( &parts( kind::table ) == common );
        CHECK( &parts( kind::gap_pot ) != pot );
        CHECK( ( &parts( kind::udp_sand_castle ) == sand ) == ( current() != pack::chibi ) );
        REQUIRE( parts( kind::gap_pot ).size() >= 3 );
        REQUIRE( parts( kind::planter ).size() >= 2 );
        CHECK( parts( kind::gap_pot )[2].top > parts( kind::gap_pot )[0].bottom );
        CHECK( parts( kind::planter )[1].top == fp3d_furniture::item_surface( kind::planter ) );
        CHECK_FALSE( fp3d_furniture::describe( "f_fungal_clump" ) );
        CHECK( fp3d_snapshot::vegetation_height( "f_fungal_clump" ) > 0.f );
        for( int index = 0; index <= static_cast<int>( kind::prop_fresnel ); ++index ) {
            CAPTURE( index );
            const auto &geometry = parts( static_cast<kind>( index ) );
            REQUIRE_FALSE( geometry.empty() );
            for( const auto &p : geometry ) {
                CHECK( p.width > 0.f );
                CHECK( p.depth > 0.f );
                CHECK( p.top > p.bottom );
            }
        }
    }
    active.store( identify( "retrodays" ) );
    CHECK_FALSE( family() );
    CHECK( &parts( kind::table ) != original );
    active.store( identify( "UNDEAD_PEOPLE_BASE" ) );
    CHECK( &parts( kind::table ) == original );
}

TEST_CASE( "fp3d_native_furniture_supports_items_and_panel_art", "[fp3d][furniture][model_profile]" )
{
    using namespace fp3d_furniture;
    using namespace fp3d_models;
    const auto save = current();
    on_out_of_scope restore( [save] { active.store( save ); } );
    for( const auto profile : { pack::ultica, pack::altica, pack::chibi } ) {
        active.store( profile );
        for( const auto k : { kind::udp_mattress, kind::locker, kind::dresser, kind::udp_shower,
                              kind::chair, kind::armchair, kind::sofa, kind::prop_cushion,
                              kind::washer, kind::dishwasher, kind::oven, kind::vending_machine,
                              kind::piano, kind::udp_arcade, kind::planter } ) {
            CAPTURE( static_cast<int>( k ) );
            const auto &model = parts( k );
            const float y = item_surface( k );
            CHECK( std::any_of( model.begin(), model.end(), [y, k]( const part &p ) {
                return p.width >= .35f && p.depth >= .2f &&
                       ( shows_contents( k ) ? p.bottom < y && p.top > y && p.top - y <= .011f :
                         std::abs( p.top - y ) < .001f );
            } ) );
        }
        const auto &shower = parts( kind::udp_shower );
        REQUIRE( shower.size() > 5 );
        CHECK( shower[5].top > 2.f );
        CHECK( std::count_if( shower.begin(), shower.end(), []( const part &p ) { return p.glass; } ) == 2 );
        CHECK( parts( kind::udp_mattress ).front().bottom == 0.f );
        CHECK_FALSE( bed_segment_part( kind::udp_mattress, 1, 1 ) );
        CHECK_FALSE( bed_segment_part( kind::udp_mattress, 2, 4 ) );
        for( const auto k : { kind::washer, kind::dishwasher, kind::oven } ) {
            const auto &body = parts( k );
            REQUIRE( body.size() >= 4 );
            CHECK( body[2].z > body[0].z );
            CHECK( body[3].bottom >= body[2].top );
        }
        const auto &arcade = parts( kind::udp_arcade );
        REQUIRE( arcade.size() >= 5 );
        CHECK( arcade[1].bottom > arcade[3].top );
        CHECK( arcade[2].bottom > arcade[1].top );
        CHECK( parts( kind::piano )[1].top < .85f );
        CHECK( parts( kind::vending_machine )[1].bottom > parts( kind::vending_machine )[3].top );
        for( const auto *id : { "f_bunkbed", "f_bunkbed_down", "f_triple_bunkbed",
                                "f_sink_gravity", "f_gas_oven_microwave_combo" } ) {
            CAPTURE( id );
            const auto model = describe( id );
            REQUIRE( model );
            const auto &assembly = object_parts( model->shape, id );
            CHECK( assembly.size() > parts( model->shape ).size() );
            CHECK_FALSE( connects_as_bed( *model ) );
            CHECK( std::any_of( assembly.begin(), assembly.end(), []( const part &p ) {
                return p.top > 1.6f;
            } ) );
        }
        CHECK( &object_parts( kind::bed, "f_bunkbed" ) == &object_parts( kind::bed, "f_bunkbed_down" ) );
        CHECK( object_parts( kind::bed, "f_triple_bunkbed" ).size() > object_parts( kind::bed, "f_bunkbed" ).size() );
    }
}

TEST_CASE( "fp3d_purifier_glass_covers_three_filter_housings", "[fp3d][furniture]" )
{
    using namespace fp3d_furniture;
    const auto purifier = describe( "f_water_purifier" );
    REQUIRE( purifier );
    const auto &pieces = parts( purifier->shape );
    const auto pane = std::find_if( pieces.begin(), pieces.end(), []( const part &piece ) {
        return piece.glass;
    } );
    REQUIRE( pane != pieces.end() );
    const auto roof_pane = std::find_if( pieces.begin(), pieces.end(), []( const part &piece ) {
        return piece.glass && piece.depth > piece.top - piece.bottom;
    } );
    REQUIRE( roof_pane != pieces.end() );
    CHECK( roof_pane->bottom == Approx( pane->top ) );
    CHECK( roof_pane->x == Approx( pane->x ) );
    CHECK( roof_pane->width == Approx( pane->width ) );
    CHECK( roof_pane->z + roof_pane->depth / 2 == Approx( pane->z + pane->depth / 2 ) );
    CHECK( pane->x + pane->width / 2 == Approx( .09f ) );
    CHECK( std::count_if( pieces.begin(), pieces.end(), [&]( const part &piece ) {
        return piece.round && !piece.horizontal && piece.top - piece.bottom > .45f &&
               piece.z + piece.depth / 2 < pane->z - pane->depth / 2 &&
               std::abs( piece.x - pane->x ) + piece.width / 2 < pane->width / 2 &&
               piece.bottom > pane->bottom && piece.top < pane->top;
    } ) == 3 );
}

TEST_CASE( "fp3d_wooden_rack_has_open_sides_and_three_shelves", "[fp3d][furniture]" )
{
    const auto rack = fp3d_furniture::describe( "f_rack_wood" );
    REQUIRE( rack );
    REQUIRE( rack->shape == fp3d_furniture::kind::rack );
    const auto &pieces = fp3d_furniture::parts( rack->shape );
    REQUIRE( pieces.size() == 7 );
    for( size_t i = 0; i < 4; ++i ) {
        CHECK( pieces[i].width < .1f );
        CHECK( pieces[i].depth < .1f );
        CHECK( pieces[i].bottom == 0.f );
        CHECK( pieces[i].top > pieces.back().top );
    }
    for( size_t i = 4; i < pieces.size(); ++i ) {
        CHECK( pieces[i].width > .8f );
        CHECK( pieces[i].depth > .75f );
        CHECK( pieces[i].bottom > pieces[i - 1].bottom );
    }
    CHECK( fp3d_furniture::item_surface( rack->shape ) == pieces[5].top );
}

TEST_CASE( "fp3d_round_stool_has_no_backrest_and_does_not_target_empty_corners",
           "[fp3d][furniture][ray]" )
{
    fp3d_snapshot::scene_snapshot scene;
    fp3d_snapshot::cell tile;
    tile.position = scene.origin;
    tile.terrain = "t_floor";
    tile.floor_present = false;
    tile.furniture = fp3d_furniture::describe( "f_stool" );
    REQUIRE( tile.furniture );
    CHECK( tile.furniture->shape == fp3d_furniture::kind::stool );
    for( const auto &part : fp3d_furniture::parts( tile.furniture->shape ) ) {
        CHECK( part.top <= .53f );
    }
    scene.cells.push_back( tile );
    const auto seat = fp3d_targeting::ray( scene, 0, 90 );
    REQUIRE( seat );
    CHECK( seat->id == "f_stool" );
    CHECK_FALSE( fp3d_targeting::ray( scene, 0, 90, { .26f, .26f } ) );
    const auto rim = fp3d_targeting::ray( scene, 0, 90, { .26f, 0 } );
    REQUIRE( rim );
    CHECK( rim->id == "f_stool" );
}

TEST_CASE( "fp3d_connected_oven_retains_its_model_and_native_appliance_target",
           "[fp3d][furniture][interaction]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto p = you.pos_bub( here ) + tripoint_rel_ms::north;
    REQUIRE( place_appliance( here, p, vpart_id( "ap_oven" ), you, item( itype_id( "oven" ) ) ) );
    fp3d_snapshot::prepare_view( you, here );
    const auto scene = fp3d_snapshot::capture( you, here );
    const auto tile = std::find_if( scene.cells.begin(), scene.cells.end(), [&]( const auto &cell ) {
        return cell.position == here.get_abs( p );
    } );
    REQUIRE( tile != scene.cells.end() );
    REQUIRE( tile->furniture );
    CHECK( tile->furniture->id == "f_oven" );
    CHECK( tile->appliance == "ap_oven" );
    const auto target = fp3d_targeting::ray( scene, 0, 40 );
    REQUIRE( target );
    CHECK( target->type == fp3d_targeting::kind::appliance );
    CHECK( target->id == "ap_oven" );
    CHECK( fp3d_interaction::valid( *target, you, here ) );
    const auto choices = fp3d_interaction::context_entries( *target, you, here );
    CHECK( std::any_of( choices.begin(), choices.end(), []( const auto &choice ) {
        return choice.enabled && choice.action == ACTION_EXAMINE_AND_PICKUP;
    } ) );
    here.destroy_vehicle( &here.veh_at( p )->vehicle() );
    CHECK_FALSE( fp3d_interaction::valid( *target, you, here ) );
}

TEST_CASE( "fp3d_chain_fence_uses_thin_connected_panels_and_posts", "[fp3d][furniture][ray]" )
{
    fp3d_snapshot::scene_snapshot scene;
    fp3d_snapshot::cell fence;
    fence.position = tripoint_abs_ms( 0, -2, 0 );
    fence.terrain = "t_chainfence";
    fence.kind = fp3d_snapshot::terrain_shape( fence.terrain );
    CHECK( fence.kind == fp3d_snapshot::terrain_kind::fence );
    scene.cells.push_back( fence );
    const auto panel = fp3d_targeting::ray( scene, 0, 0, { .3f, 0 } );
    REQUIRE( panel );
    REQUIRE( panel->outline );
    CHECK( panel->outline->corners.front()[2] == Approx( -2 ) );
    scene.cells.front().terrain = "t_chainfence_posts";
    CHECK_FALSE( fp3d_targeting::ray( scene, 0, 0, { .3f, 0 } ) );
}

TEST_CASE( "fp3d_coffee_table_is_low_and_supports_items_at_its_actual_top", "[fp3d][furniture][ray]" )
{
    const auto model = fp3d_furniture::describe( "f_coffee_table" );
    REQUIRE( model );
    CHECK( model->shape == fp3d_furniture::kind::coffee_table );
    const auto &parts = fp3d_furniture::parts( model->shape );
    REQUIRE( parts.size() == 5 );
    for( const auto &part : parts ) {
        CHECK( part.top <= .45f );
    }
    CHECK( fp3d_furniture::item_surface( model->shape ) == Approx( .45f ) );
    fp3d_snapshot::scene_snapshot scene;
    fp3d_snapshot::cell table;
    table.position = tripoint_abs_ms( 0, -2, 0 );
    table.terrain = "t_floor";
    table.furniture = model;
    scene.cells.push_back( table );
    const auto top = fp3d_targeting::ray( scene, 0, 30 );
    REQUIRE( top );
    CHECK( top->id == "f_coffee_table" );
    CHECK( top->type == fp3d_targeting::kind::furniture );

    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto p = you.pos_bub( here ) + tripoint_rel_ms::north;
    here.furn_set( p, furn_str_id( "f_coffee_table" ) );
    here.add_item_or_charges( p, item( itype_id( "rock" ) ) );
    fp3d_snapshot::prepare_view( you, here );
    const auto captured = fp3d_snapshot::capture( you, here );
    const auto rock = std::find_if( captured.sprites.begin(), captured.sprites.end(), [&]( const auto &image ) {
        return image.position == here.get_abs( p ) && image.id == "rock";
    } );
    REQUIRE( rock != captured.sprites.end() );
    CHECK( rock->elevation == Approx( .45f ) );
}

TEST_CASE( "fp3d_ladders_and_downspouts_keep_native_links_and_model_targets", "[fp3d][multilevel][ray]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto p = you.pos_bub( here ) + tripoint_rel_ms::north;
    for( const char *id : { "t_ladder_up", "t_ladder_down", "t_ladder_up_down",
                           "t_gutter_downspout", "t_vitrified_downspout" } ) {
        CAPTURE( id );
        REQUIRE( here.ter_set( p, ter_str_id( id ) ) );
        here.invalidate_visibility_cache();
        fp3d_snapshot::prepare_view( you, here );
        const auto scene = fp3d_snapshot::capture( you, here );
        const auto tile = std::find_if( scene.cells.begin(), scene.cells.end(), [&]( const auto &cell ) {
            return cell.position == here.get_abs( p );
        } );
        REQUIRE( tile != scene.cells.end() );
        CHECK_FALSE( tile->stairs );
        CHECK_FALSE( fp3d_snapshot::climb_parts( *tile ).empty() );
        CHECK( tile->goes_up == here.has_flag( ter_furn_flag::TFLAG_GOES_UP, p ) );
        CHECK( tile->goes_down == here.has_flag( ter_furn_flag::TFLAG_GOES_DOWN, p ) );
        CHECK( here.ter( p ).id() == ter_str_id( id ) );
    }
    fp3d_snapshot::scene_snapshot scene;
    fp3d_snapshot::cell ladder;
    ladder.position = tripoint_abs_ms( 0, -2, 0 );
    ladder.terrain = "t_ladder_up";
    ladder.kind = fp3d_snapshot::terrain_shape( ladder.terrain );
    ladder.goes_up = true;
    scene.cells.push_back( ladder );
    const auto rung = fp3d_targeting::ray( scene, 0, 0 );
    REQUIRE( rung );
    REQUIRE( rung->outline );
    CHECK( rung->id == "t_ladder_up" );
    CHECK( rung->outline->height < .1f );
    CHECK_FALSE( fp3d_targeting::ray( scene, 0, 5 ) ); // Air between rungs is not a solid stair wedge.
    const auto rail = fp3d_targeting::ray( scene, 0, 0, { .26f, 0 } );
    REQUIRE( rail );
    CHECK( rail->outline->height == Approx( 2.2f ) );
    fp3d_snapshot::cell backing;
    backing.position = tripoint_abs_ms( 1, -2, 0 );
    backing.kind = fp3d_snapshot::terrain_kind::wall;
    backing.terrain = "t_wall";
    scene.cells.front().furniture = fp3d_furniture::describe( "f_crate_c" );
    scene.cells.push_back( backing );
    const auto rotated = fp3d_targeting::ray( scene, 0, 0, { .32f, 0 } );
    REQUIRE( rotated );
    CHECK( rotated->id == "t_ladder_up" );
    CHECK_FALSE( fp3d_targeting::ray( scene, 0, 0 ) );
    scene.cells.pop_back();
    scene.cells.front().furniture.reset();
    scene.cells.front().goes_up = false;
    scene.cells.front().goes_down = true;
    scene.cells.front().terrain = "t_ladder_down";
    CHECK_FALSE( fp3d_targeting::ray( scene, 0, 90 ) ); // The known downward opening has no floor lid.
    scene.cells.front().kind = fp3d_snapshot::terrain_kind::downspout;
    scene.cells.front().terrain = "t_gutter_downspout";
    scene.cells.front().goes_down = false;
    const auto pipe = fp3d_targeting::ray( scene, 0, 0 );
    REQUIRE( pipe );
    CHECK( pipe->id == "t_gutter_downspout" );
    CHECK_FALSE( fp3d_targeting::ray( scene, 0, 0, { .12f, 0 } ) );
}

TEST_CASE( "fp3d_plumbing_rays_distinguish_basin_floors_and_rims",
           "[fp3d][furniture][ray]" )
{
    fp3d_snapshot::scene_snapshot scene;
    fp3d_snapshot::cell fixture;
    fixture.position = scene.origin;
    fixture.terrain = "t_floor";
    scene.cells.push_back( fixture );
    for( const std::string id : { "f_sink", "f_bathtub", "f_toilet" } ) {
        CAPTURE( id );
        auto &model = scene.cells.front().furniture;
        model = fp3d_furniture::describe( id );
        REQUIRE( model );
        const auto basin = fp3d_targeting::ray( scene, 0, 90 );
        REQUIRE( basin );
        CHECK( basin->id == id );
        REQUIRE( basin->outline );
        const auto top = []( const fp3d_targeting::target &hit ) {
            return hit.outline->corners.front()[1] + hit.outline->height;
        };
        CHECK( top( *basin ) == Approx( fp3d_furniture::item_surface( model->shape ) ) );
        const float edge_x = id == "f_toilet" ? .19f : .37f;
        const auto rim = fp3d_targeting::ray( scene, 0, 90, { edge_x, 0 } );
        REQUIRE( rim );
        CHECK( rim->id == id );
        REQUIRE( rim->outline );
        CHECK( top( *rim ) > top( *basin ) );
    }
}

TEST_CASE( "fp3d_storage_ray_sees_items_only_through_their_own_cabinet", "[fp3d][furniture][ray]" )
{
    fp3d_snapshot::scene_snapshot scene;
    fp3d_snapshot::cell rear;
    rear.position = tripoint_abs_ms( 0, -3, 0 );
    rear.terrain = "t_floor";
    rear.furniture = fp3d_furniture::describe( "f_locker" );
    REQUIRE( rear.furniture );
    scene.cells.push_back( rear );
    fp3d_snapshot::sprite item;
    item.position = rear.position;
    item.kind = fp3d_snapshot::sprite_kind::item;
    item.id = "apple";
    item.elevation = 1;
    item.height = .7f;
    scene.sprites.push_back( item );
    auto hit = fp3d_targeting::ray( scene, 0, 0 );
    REQUIRE( hit );
    CHECK( hit->type == fp3d_targeting::kind::item );
    CHECK_FALSE( hit->outline );

    scene.sprites.front().kind = fp3d_snapshot::sprite_kind::monster;
    hit = fp3d_targeting::ray( scene, 0, 0 );
    REQUIRE( hit );
    CHECK( hit->type == fp3d_targeting::kind::furniture );
    CHECK( hit->outline );

    scene.sprites.front() = item;
    auto front = rear;
    front.position = tripoint_abs_ms( 0, -1, 0 );
    scene.cells.push_back( front );
    hit = fp3d_targeting::ray( scene, 0, 0 );
    REQUIRE( hit );
    CHECK( hit->type == fp3d_targeting::kind::furniture );
    CHECK( hit->position == front.position );
    scene.cells.back().kind = fp3d_snapshot::terrain_kind::wall;
    scene.cells.back().furniture.reset();
    hit = fp3d_targeting::ray( scene, 0, 0 );
    REQUIRE( hit );
    CHECK( hit->type == fp3d_targeting::kind::terrain );
    CHECK( hit->position == front.position );
}

TEST_CASE( "fp3d_furniture_ray_uses_model_parts_and_respects_wall_occlusion",
           "[fp3d][furniture][ray]" )
{
    fp3d_snapshot::scene_snapshot scene;
    scene.origin = tripoint_abs_ms::zero;
    fp3d_snapshot::cell table;
    table.position = tripoint_abs_ms( 0, -2, 0 );
    table.terrain = "t_floor";
    table.floor_present = false;
    table.furniture = fp3d_furniture::describe( "f_table" );
    scene.cells.push_back( table );
    fp3d_snapshot::cell wall;
    wall.position = tripoint_abs_ms( 0, -3, 0 );
    wall.terrain = "t_wall";
    wall.kind = fp3d_snapshot::terrain_kind::wall;
    scene.cells.push_back( wall );
    const auto top = fp3d_targeting::ray( scene, 0, 22 );
    REQUIRE( top );
    CHECK( top->type == fp3d_targeting::kind::furniture );
    const auto gap = fp3d_targeting::ray( scene, 0, 31 );
    REQUIRE( gap );
    CHECK( gap->position == wall.position ); // Open space between the legs is not a solid cube.
    scene.cells.back().position = tripoint_abs_ms( 0, -1, 0 );
    const auto occluded = fp3d_targeting::ray( scene, 0, 22 );
    REQUIRE( occluded );
    CHECK( occluded->position == scene.cells.back().position );
}

TEST_CASE( "fp3d_storage_models_keep_native_sealed_contents_hidden",
           "[fp3d][furniture][vision][interaction]" )
{
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto p = you.pos_bub( here ) + tripoint_rel_ms::north;
    here.add_item_or_charges( p, item( itype_id( "rock" ) ) );
    for( const std::string id : {
             "f_crate_o", "f_crate_c", "f_cupboard", "f_locker",
             "f_bookcase", "f_rack", "f_bed_frame"
         } ) {
        CAPTURE( id );
        here.furn_set( p, furn_str_id( id ) );
        fp3d_snapshot::prepare_view( you, here );
        const auto engine = rng_get_engine();
        const auto clock = calendar::turn;
        const auto moves = you.get_moves();
        const auto scene = fp3d_snapshot::capture( you, here );
        const auto tile = std::find_if( scene.cells.begin(), scene.cells.end(), [&]( const auto & entry ) {
            return entry.position == here.get_abs( p );
        } );
        REQUIRE( tile != scene.cells.end() );
        REQUIRE( tile->furniture );
        CHECK( tile->furniture->id == id );
        const auto image = std::find_if( scene.sprites.begin(),
        scene.sprites.end(), [&]( const auto & entry ) {
            return entry.position == here.get_abs( p ) && entry.kind == fp3d_snapshot::sprite_kind::item;
        } );
        CHECK( ( image != scene.sprites.end() ) == ( id != "f_crate_c" ) );
        const fp3d_targeting::target target{ you.pos_abs(), here.get_abs( p ),
                                             fp3d_targeting::kind::furniture, id };
        CHECK( fp3d_interaction::valid( target, you, here ) );
        if( id == "f_crate_c" ) {
            const auto choices = fp3d_interaction::context_entries( target, you, here );
            CHECK( std::none_of( choices.begin(), choices.end(), []( const auto & entry ) {
                return entry.action == ACTION_PICKUP && entry.enabled;
            } ) );
            CHECK_FALSE( fp3d_interaction::quick_pickup( you, here, p, true ) );
        } else {
            REQUIRE( image != scene.sprites.end() );
            CHECK( image->elevation == Approx( fp3d_furniture::item_surface( tile->furniture->shape ) ) );
        }
        CHECK( here.i_at( p ).size() == 1 );
        CHECK( calendar::turn == clock );
        CHECK( you.get_moves() == moves );
        CHECK( rng_get_engine() == engine );
    }
}

// Starts from committed components, as when resuming native ACT_BUILD. Initial
// placement/component-choice UI and the full world turn loop are not exercised.
TEST_CASE( "fp3d_bed_frame_changes_to_completed_model_after_native_build_activity",
           "[fp3d][furniture][construction]" )
{
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    override_option scaling( "CONSTRUCTION_SCALING", "100" );
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto p = you.pos_bub( here ) + tripoint_rel_ms::north;
    here.furn_set( p, furn_str_id( "f_bed_frame" ) );
    const auto &projects = get_constructions();
    const auto project = std::find_if( projects.begin(),
    projects.end(), []( const construction & entry ) {
        return entry.str_id == construction_str_id( "constr_finish_bed" );
    } );
    REQUIRE( project != projects.end() );
    partial_con partial;
    partial.id = project->id;
    partial.components.emplace_back( itype_id( "mattress" ) );
    here.partial_con_set( p, partial );
    you.assign_activity( activity_id( "ACT_BUILD" ) );
    you.activity.placement = here.get_abs( p );
    fp3d_snapshot::prepare_view( you, here );
    const auto before = fp3d_snapshot::capture( you, here );
    const auto model_at = [&]( const fp3d_snapshot::scene_snapshot & scene ) {
        const auto tile = std::find_if( scene.cells.begin(), scene.cells.end(), [&]( const auto & entry ) {
            return entry.position == here.get_abs( p );
        } );
        REQUIRE( tile != scene.cells.end() );
        REQUIRE( tile->furniture );
        return *tile->furniture;
    };
    CHECK( model_at( before ).shape == fp3d_furniture::kind::bed_frame );
    const auto ghost = fp3d_construction::terrain_preview( *project, here.get_abs( p ) );
    REQUIRE( ghost );
    REQUIRE( ghost->furniture );
    CHECK( ghost->furniture->shape == fp3d_furniture::kind::bed );
    you.set_moves( 100 );
    you.activity.do_turn( you );
    REQUIRE( here.partial_con_at( p ) );
    CHECK( here.partial_con_at( p )->counter > 0 );
    const int counter = here.partial_con_at( p )->counter;
    you.cancel_activity();
    CHECK( you.activity.is_null() );
    REQUIRE( here.partial_con_at( p ) );
    CHECK( here.partial_con_at( p )->counter == counter );
    CHECK( here.partial_con_at( p )->components.size() == 1 );
    CHECK( here.furn( p ) == furn_str_id( "f_bed_frame" ) );
    you.assign_activity( activity_id( "ACT_BUILD" ) );
    you.activity.placement = here.get_abs( p );
    int ticks = 0;
    while( you.activity && ticks < 10000 ) {
        you.set_moves( 100 );
        you.activity.do_turn( you );
        calendar::turn += 1_seconds;
        ++ticks;
    }
    CHECK( ticks > 1 );
    CHECK( ticks < 10000 );
    CHECK( you.activity.is_null() );
    CHECK_FALSE( here.partial_con_at( p ) );
    CHECK( here.furn( p ) == furn_str_id( "f_bed" ) );
    CHECK( here.i_at( p ).empty() );
    fp3d_snapshot::prepare_view( you, here );
    const auto after = fp3d_snapshot::capture( you, here );
    CHECK( model_at( after ).shape == ghost->furniture->shape );
    CHECK( model_at( after ).id == ghost->furniture->id );
}
#endif
