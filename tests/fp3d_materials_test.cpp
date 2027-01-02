#include "fp3d_materials.h"

#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include <array>
#include <chrono>
#include <climits>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <thread>
#include <utility>
#include <vector>

#include "cata_catch.h"
#include "debug.h"
#include "cata_scope_helpers.h"
#include "cata_tiles.h"
#include "fp3d_material_worker.h"
#include "fp3d_atlas_sampling.h"
#include "fp3d_model_profile.h"
#include "fp3d_udp_plants.h"
#include "fp3d_peer_scene.h"
#include "fp3d_peer_view.h"
#include "json.h"
#include "fp3d_snapshot.h"
#include "fp3d_geometry_curved.h"
#include "fp3d_gpu_camera_math.h"
#include "mapdata.h"
#include "avatar.h"
#include "map.h"
#include "map_helpers.h"
#include "monster.h"
#include "options_helpers.h"
#include "player_helpers.h"
#include "fp3d_zombie_speed.h"
#include "mtype.h"
#include "options.h"
#include "path_info.h"
#include "rng.h"
#include "sdltiles.h"
#include "type_id.h"

TEST_CASE( "fp3d_world_atlas_preserves_pixel_boundaries_and_restores_map_filter",
           "[fp3d][materials][nogame]" )
{
    SDL_Surface_Ptr surface( SDL_CreateSurface( 6, 1, SDL_PIXELFORMAT_RGBA32 ) );
    REQUIRE( surface );
    SDL_Renderer_Ptr renderer( SDL_CreateSoftwareRenderer( surface.get() ) );
    REQUIRE( renderer );
    SDL_Texture_Ptr sheet( SDL_CreateTexture( renderer.get(), SDL_PIXELFORMAT_RGBA32,
                           SDL_TEXTUREACCESS_STATIC, 2, 1 ) );
    REQUIRE( sheet );
    const std::array<Uint8, 8> pixels{ 255, 0, 0, 255, 0, 0, 255, 255 };
    REQUIRE( SDL_UpdateTexture( sheet.get(), nullptr, pixels.data(), 8 ) );
    REQUIRE( SDL_SetTextureScaleMode( sheet.get(), SDL_SCALEMODE_LINEAR ) );
    const SDL_Rect dst{ 0, 0, 6, 1 };
    {
        const fp3d_materials::atlas_copy_scope copy( renderer.get() );
        REQUIRE( RenderTextureRotatedPixels( renderer.get(), sheet.get(), nullptr, &dst,
                                            0, nullptr, SDL_FLIP_NONE ) == 0 );
    }
    SDL_ScaleMode mode = SDL_SCALEMODE_NEAREST;
    REQUIRE( SDL_GetTextureScaleMode( sheet.get(), &mode ) );
    CHECK( mode == SDL_SCALEMODE_LINEAR );
    std::array<Uint8, 24> row{};
    REQUIRE( ReadRenderPixels( renderer.get(), &dst, SDL_PIXELFORMAT_RGBA32, row.data(), 24 ) == 0 );
    for( int x = 0; x < 6; ++x ) {
        CHECK( row[x * 4] == ( x < 3 ? 255 : 0 ) );
        CHECK( row[x * 4 + 2] == ( x < 3 ? 0 : 255 ) );
    }
}

TEST_CASE( "fp3d_auxiliary_worker_owns_pixels_until_one_batch_is_consumed",
           "[fp3d][materials][terrain_thread][nogame]" )
{
    using worker_type = fp3d_materials::auxiliary_worker;
    worker_type worker;
    const worker_type::batch input{ 41, { { 7, "t_wall", {} }, { 3, "t_metal_floor", {} } } };
    std::vector<std::uint8_t> pixels( 2 * worker_type::tile_bytes, 255 );
    for( size_t i = 0; i < pixels.size(); i += 4 ) {
        pixels[i] = static_cast<std::uint8_t>( i / 4 );
        pixels[i + 1] = i < worker_type::tile_bytes ? 0 : 128;
    }
    const auto original = pixels;
    CHECK_FALSE( worker.submit( input, nullptr ) );
    CHECK_FALSE( worker.submit( { 42, {} }, pixels.data() ) );
    auto oversized = input;
    oversized.tiles.push_back( input.tiles.front() );
    CHECK_FALSE( worker.submit( oversized, pixels.data() ) );
    for( int round = 0; round < 2; ++round ) {
        pixels = original;
        REQUIRE( worker.submit( input, pixels.data() ) );
        std::fill( pixels.begin(), pixels.end(), 0 );
        CHECK( worker.busy() );
        CHECK_FALSE( worker.submit( input, pixels.data() ) );
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds( 3 );
        auto ready = worker.take();
        while( !ready && std::chrono::steady_clock::now() < deadline ) {
            std::this_thread::sleep_for( std::chrono::milliseconds( 1 ) );
            ready = worker.take();
        }
        REQUIRE( ready );
        CHECK_FALSE( worker.busy() );
        CHECK_FALSE( worker.take() );
        CHECK( ready->revision == input.revision );
        REQUIRE( ready->tiles.size() == input.tiles.size() );
        for( size_t i = 0; i < input.tiles.size(); ++i ) {
            const auto &tile = ready->tiles[i];
            const auto expected = fp3d_material_aux::generate( input.tiles[i].key,
                                  original.data() + i * worker_type::tile_bytes, 64, 64, 256 );
            CHECK( tile.slot == input.tiles[i].slot );
            CHECK( tile.key == input.tiles[i].key );
            CHECK( tile.data.normal_rgba == expected.normal_rgba );
            CHECK( tile.data.orm_rgba == expected.orm_rgba );
        }
    }
}

TEST_CASE( "fp3d_vehicle_paint_preserves_the_dominant_native_palette", "[fp3d][materials][vehicle]" )
{
    using rgba = std::array<std::uint8_t, 4>;
    const std::array<rgba, 8> paints{ {
        { 169, 39, 32, 255 }, { 25, 76, 166, 255 },
        { 38, 121, 48, 255 }, { 202, 178, 42, 255 },
        { 17, 17, 17, 255 }, { 249, 249, 249, 255 },
        { 106, 106, 106, 255 }, { 175, 182, 188, 255 }
    } };
    std::array<rgba, 16 * 20> pixels{};
    CHECK_FALSE( fp3d_materials::sample_vehicle_paint( pixels.front().data(), 16, 16, 80 ) );
    for( const auto &paint : paints ) {
        CAPTURE( paint[0], paint[1], paint[2] );
        pixels.fill( {} );
        for( int y = 2; y < 14; ++y ) {
            for( int x = 2; x < 14; ++x ) {
                pixels[y * 20 + x] = x == 2 ? rgba{ 1, 1, 1, 255 } :
                                       y == 3 ? rgba{ 0, 220, 240, 255 } : paint;
            }
        }
        const auto sampled = fp3d_materials::sample_vehicle_paint( pixels.front().data(), 16, 16, 80 );
        REQUIRE( sampled );
        for( int channel = 0; channel < 3; ++channel ) {
            CHECK( ( *sampled )[channel] == Approx( paint[channel] / 255.f ).margin( .015f ) );
        }
    }
}

TEST_CASE( "fp3d_vehicle_roof_keeps_mixed_native_panel_colors", "[fp3d][materials][vehicle]" )
{
    SDL_Surface_Ptr pixels( SDL_CreateSurface( 32, 16, SDL_PIXELFORMAT_RGBA32 ) );
    REQUIRE( pixels );
    const SDL_Rect red{ 0, 0, 16, 16 };
    const SDL_Rect blue{ 16, 0, 16, 16 };
    REQUIRE( SDL_FillSurfaceRect( pixels.get(), &red,
                                 SDL_MapSurfaceRGBA( pixels.get(), 168, 30, 22, 255 ) ) );
    REQUIRE( SDL_FillSurfaceRect( pixels.get(), &blue,
                                 SDL_MapSurfaceRGBA( pixels.get(), 23, 46, 175, 255 ) ) );
    SDL_Renderer_Ptr renderer( SDL_CreateSoftwareRenderer( pixels.get() ) );
    REQUIRE( renderer );
    auto tiles = std::make_shared<tileset>();
    tiles->cache_vehicle_swatches( *pixels, 0, 16, 16 );
    for( int i = 0; i < 2; ++i ) {
        tile_type tile;
        tile.fg.add( std::vector<int>{ i }, 1 );
        tiles->create_tile_type( i == 0 ? "vp_roof_red" : "vp_roof_blue", std::move( tile ) );
    }
    tile_type door;
    door.multitile = true;
    door.available_subtiles = { "open", "broken" };
    door.fg.add( std::vector<int>{ 0 }, 1 );
    tiles->create_tile_type( "vp_door_two_tone", std::move( door ) );
    for( const auto &id : { "vp_door_two_tone_open", "vp_door_two_tone_broken_season_winter" } ) {
        tile_type state;
        state.fg.add( std::vector<int>{ 1 }, 1 );
        tiles->create_tile_type( id, std::move( state ) );
    }
    fp3d_materials::set_tileset( tiles, renderer );
    on_out_of_scope cleanup( [] { fp3d_materials::release(); } );

    using fp3d_vehicle::role;
    fp3d_snapshot::scene_snapshot scene;
    auto &vehicle = scene.vehicles.emplace_back();
    const auto part = [&]( int x, int z, role kind, const char *id, const char *variant = "" ) {
        auto &p = vehicle.parts.emplace_back();
        p.mount_x = x;
        p.mount_y = z;
        p.kind = kind;
        p.id = id;
        p.variant = variant;
    };
    for( int x = 0; x < 3; ++x ) {
        for( int z = -1; z <= 1; ++z ) {
            part( x, z, role::frame, "frame" );
        }
        part( x, -1, role::door, "door", "two_tone_left" );
    }
    part( 1, 0, role::roof, "roof", "blue_right" );
    part( 0, 0, role::roof, "roof", "red_left" );
    fp3d_materials::prepare( scene );
    fp3d_geometry::mesh mesh;
    std::vector<fp3d_geometry::draw_range> ranges;
    const auto counts = fp3d_vehicle::append_gpu_vehicle_geometry( scene, {}, {}, 640, 480, mesh, ranges );
    REQUIRE( counts.connected_shells == 1 );
    for( int x = 0; x < 2; ++x ) {
        CAPTURE( x );
        const auto expected = tiles->vehicle_swatch( x );
        REQUIRE( expected );
        const std::array<float, 4> rgb{ ( *expected )[0], ( *expected )[1], ( *expected )[2], 1.f };
        CHECK( std::any_of( mesh.vertices.begin(), mesh.vertices.end(), [&]( const auto &v ) {
            return v.normal[1] > .99f && v.position[1] > 1.9f && v.color == rgb &&
                   std::abs( v.position[0] - x ) <= .51f;
        } ) );
    }
    auto &panel = *std::find_if( vehicle.parts.begin(), vehicle.parts.end(), []( const auto &p ) {
        return p.kind == role::door;
    } );
    const auto swatch = [&] {
        return fp3d_materials::vehicle_body_color( fp3d_materials::vehicle_key( panel ) );
    };
    CHECK( swatch() == tiles->vehicle_swatch( 0 ) );
    const auto blue_paint = *tiles->vehicle_swatch( 1 );
    const std::array<float, 4> body_color{ blue_paint[0], blue_paint[1], blue_paint[2], 1.f };
    CHECK( std::any_of( mesh.vertices.begin(), mesh.vertices.end(), [&]( const auto &vertex ) {
        const auto [x, y, z] = vertex.position;
        return std::abs( x ) < .51f && y > 1.10f && y < 1.12f &&
               z < -1.48f && vertex.color == body_color;
    } ) );
    // The shared vehicle model hinges toward +X. Its handle starts on the
    // rear edge (-X) and swings out to +X as the left door opens.
    const std::array<float, 4> handle_color{ .31f, .32f, .33f, 1.f };
    CHECK( std::any_of( mesh.vertices.begin(), mesh.vertices.end(), [&]( const auto &vertex ) {
        const auto [x, y, z] = vertex.position;
        return x > -.33f && x < -.13f && y > .99f && y < 1.05f &&
               z < -1.51f && vertex.color == handle_color;
    } ) );
    REQUIRE( fp3d_materials::scene_materials_resident( scene, {} ) );
    panel.open = true;
    const auto closed_revision = fp3d_materials::revision();
    CHECK_FALSE( fp3d_materials::scene_materials_resident( scene, {} ) );
    CHECK( closed_revision == fp3d_materials::revision() );
    CHECK_FALSE( swatch() );
    fp3d_materials::prepare( scene );
    CHECK( fp3d_materials::scene_materials_resident( scene, {} ) );
    CHECK( swatch() == tiles->vehicle_swatch( 1 ) );
    mesh = {};
    ranges.clear();
    fp3d_vehicle::append_gpu_vehicle_geometry( scene, {}, {}, 640, 480, mesh, ranges );
    CHECK( std::any_of( mesh.vertices.begin(), mesh.vertices.end(), [&]( const auto &vertex ) {
        const auto [x, y, z] = vertex.position;
        return x > .30f && x < .42f && y > .99f && y < 1.05f &&
               z < -1.9f && vertex.color == handle_color;
    } ) );
    panel.open = false;
    panel.broken = true;
    fp3d_materials::prepare( scene );
    CHECK( swatch() == tiles->vehicle_swatch( 0 ) );
    scene.season = WINTER;
    CHECK_FALSE( fp3d_materials::scene_materials_resident( scene, {} ) );
    CHECK( swatch() == tiles->vehicle_swatch( 0 ) );
    fp3d_materials::prepare( scene );
    CHECK( swatch() == tiles->vehicle_swatch( 1 ) );
}

TEST_CASE( "fp3d_materials_resolve_season_and_native_looks_like", "[fp3d][materials]" )
{
    tileset set;
    set.create_tile_type( "t_pavement_y", tile_type{} );
    set.create_tile_type( "t_pavement_y_season_winter", tile_type{} );
    const tile_type *base = set.find_tile_type( "t_pavement_y" );
    const tile_type *winter = set.find_tile_type( "t_pavement_y_season_winter" );
    REQUIRE( base );
    REQUIRE( winter );
    CHECK( fp3d_materials::resolve_terrain( set, "t_pavement_y", SPRING ) == base );
    CHECK( fp3d_materials::resolve_terrain( set, "t_pavement_y", WINTER ) == winter );
    REQUIRE( ter_str_id( "t_thconc_y" ).is_valid() );
    REQUIRE( ter_str_id( "t_thconc_y" )->looks_like == "t_pavement_y" );
    CHECK( fp3d_materials::resolve_terrain( set, "t_thconc_y", WINTER ) == winter );
    CHECK_FALSE( fp3d_materials::resolve_terrain( set, "fp3d_unknown_terrain", SPRING ) );
    CHECK_FALSE( fp3d_materials::resolve_terrain( set, "", SPRING ) );
    CHECK_FALSE( fp3d_materials::lookup_gpu( "fp3d_unknown_terrain" ) );
    for( const auto &id : { "t_floor", "t_concrete", "t_vitrified_floor", "t_stairs_up" } ) {
        set.create_tile_type( id, tile_type{} );
    }
    CHECK( fp3d_materials::resolve_terrain( set, "t_stairs_up", SPRING ) ==
           set.find_tile_type( "t_concrete" ) );
    CHECK( fp3d_materials::resolve_terrain( set, "t_stairs_down", SPRING ) ==
           set.find_tile_type( "t_concrete" ) );
    CHECK( fp3d_materials::resolve_terrain( set, "t_wood_stairs_up", SPRING ) ==
           set.find_tile_type( "t_floor" ) );
    CHECK( fp3d_materials::resolve_terrain( set, "t_vitrified_stairs_down", SPRING ) ==
           set.find_tile_type( "t_vitrified_floor" ) );
}

TEST_CASE( "fp3d_wood_wall_materials_follow_native_connections", "[fp3d][materials]" )
{
    tileset set;
    tile_type base;
    base.multitile = true;
    base.available_subtiles = { "edge", "corner", "end_piece" };
    set.create_tile_type( "t_wall_wood", std::move( base ) );
    set.create_tile_type( "t_wall_wood_edge", tile_type{} );
    set.create_tile_type( "t_wall_wood_corner", tile_type{} );
    set.create_tile_type( "t_wall_wood_end_piece", tile_type{} );

    fp3d_snapshot::cell wall;
    wall.terrain = "t_wall_wood";
    wall.kind = fp3d_snapshot::terrain_kind::wall;
    const auto select = [&]( int mask ) {
        cata_tiles::get_rotation_and_subtile( mask, CHAR_MAX, wall.wood_wall_tile.second,
                                             wall.wood_wall_tile.first );
        return fp3d_materials::resolve_terrain( set, wall.terrain, SPRING, wall.wood_wall_tile.first );
    };
    CHECK( select( 6 ) == set.find_tile_type( "t_wall_wood_edge" ) );
    CHECK( wall.wood_wall_tile.second == 1 );
    const auto horizontal = fp3d_materials::terrain_key( wall );
    CHECK( select( 9 ) == set.find_tile_type( "t_wall_wood_edge" ) );
    CHECK( wall.wood_wall_tile.second == 0 );
    CHECK( fp3d_materials::terrain_key( wall ) != horizontal );
    CHECK( select( 3 ) == set.find_tile_type( "t_wall_wood_corner" ) );
    CHECK( select( 8 ) == set.find_tile_type( "t_wall_wood_end_piece" ) );
    CHECK( fp3d_materials::resolve_terrain( set, "t_wall_log", SPRING, wall.wood_wall_tile.first ) ==
           set.find_tile_type( "t_wall_wood_end_piece" ) );
    CHECK( select( 15 ) == set.find_tile_type( "t_wall_wood" ) );
}

TEST_CASE( "fp3d_ground_field_materials_follow_native_connections", "[fp3d][materials][ground_fields]" )
{
    tileset set;
    tile_type base;
    base.multitile = true;
    base.available_subtiles = { "unconnected", "end_piece", "corner", "edge", "t_connection", "center" };
    set.create_tile_type( "fd_blood", tile_type( base ) );
    for( const auto &name : base.available_subtiles ) {
        tile_type child;
        child.rotates = true;
        set.create_tile_type( "fd_blood_" + name, std::move( child ) );
    }
    const std::array<std::string, 16> expected{
        "unconnected", "end_piece", "end_piece", "corner",
        "end_piece", "corner", "edge", "t_connection",
        "end_piece", "edge", "corner", "t_connection",
        "corner", "t_connection", "t_connection", "center" };
    const std::array<int, 16> angles{ 0, 0, 1, 0, 3, 3, 1, 0, 2, 0, 1, 1, 2, 3, 2, 0 };
    for( int mask = 0; mask < 16; ++mask ) {
        CAPTURE( mask );
        int rotation = -1;
        CHECK( fp3d_materials::resolve_ground_field( set, { "fd_blood", 3, mask }, SPRING, rotation ) ==
               set.find_tile_type( "fd_blood_" + expected[mask] ) );
        CHECK( rotation == angles[mask] );
    }
    int rotation = -1;
    set.create_tile_type( "fd_blood_int2", tile_type{} );
    CHECK( fp3d_materials::resolve_ground_field( set, { "fd_blood", 2, 15 }, SPRING, rotation ) ==
           set.find_tile_type( "fd_blood_int2" ) );
    CHECK( rotation == 0 );
    CHECK( fp3d_materials::ground_field_key( { "fd_blood", 3, 1 } ) !=
           fp3d_materials::ground_field_key( { "fd_blood", 3, 8 } ) );
    CHECK_FALSE( fp3d_materials::resolve_ground_field( set, { "missing", 1 }, SPRING, rotation ) );
}

TEST_CASE( "fp3d_materials_choose_stable_sprites_without_gameplay_rng", "[fp3d][materials]" )
{
    tile_type tile;
    tile.bg.add( std::vector<int> { 3 }, 1 );
    tile.fg.add( std::vector<int> { 5, 7, 8, 9 }, 1 );
    tile.fg.add( std::vector<int> { 6 }, 3 );
    const auto before = rng_get_engine();
    const auto chosen = fp3d_materials::choose_sprites( tile, "t_floor" );
    CHECK( chosen.background == 3 );
    CHECK( ( chosen.foreground == 5 || chosen.foreground == 6 ) );
    for( int i = 0; i < 20; ++i ) {
        const auto refreshed = fp3d_materials::choose_sprites( tile, "t_floor" );
        CHECK( refreshed.background == chosen.background );
        CHECK( refreshed.foreground == chosen.foreground );
    }
    CHECK( rng_get_engine() == before );
    const auto absent = fp3d_materials::choose_sprites( tile_type{}, "missing" );
    CHECK( absent.foreground == -1 );
    CHECK( absent.background == -1 );
}

TEST_CASE( "fp3d_materials_resolve_sprite_variants_and_worn_layers", "[fp3d][materials]" )
{
    tileset set;
    for( const std::string &id : {
             "mon_zombie", "mon_zombie_var_special", "corpse",
             "overlay_male_worn_shirt", "overlay_worn_shirt",
             "overlay_worn_shirt_var_red", "overlay_male_mutation_active_test",
             "overlay_mutation_test_var_red"
         } ) {
        set.create_tile_type( id, tile_type{} );
    }
    fp3d_snapshot::sprite image;
    image.id = "mon_zombie";
    image.variant = "special";
    CHECK( fp3d_materials::resolve_sprite( set, image, SPRING ) ==
           set.find_tile_type( "mon_zombie_var_special" ) );
    image.variant.clear();
    CHECK( fp3d_materials::resolve_sprite( set, image, SPRING ) == set.find_tile_type( "mon_zombie" ) );
    image.id = "corpse_mon_zombie";
    image.kind = fp3d_snapshot::sprite_kind::item;
    CHECK( fp3d_materials::resolve_sprite( set, image, SPRING ) == set.find_tile_type( "corpse" ) );
    image.id = "fp3d_missing_sprite";
    CHECK_FALSE( fp3d_materials::resolve_sprite( set, image, SPRING ) );
    CHECK( fp3d_materials::resolve_overlay( set, true, "worn_shirt", "" ) ==
           set.find_tile_type( "overlay_male_worn_shirt" ) );
    CHECK( fp3d_materials::resolve_overlay( set, false, "worn_shirt", "" ) ==
           set.find_tile_type( "overlay_worn_shirt" ) );
    CHECK( fp3d_materials::resolve_overlay( set, true, "worn_shirt", "red" ) ==
           set.find_tile_type( "overlay_worn_shirt_var_red" ) );
    for( const std::string prefix : { "worn_", "wielded_" } ) {
        const std::string parent = "overlay_" + prefix + "boots";
        set.create_tile_type( parent, tile_type{} );
        set.create_tile_type( parent + "_var_red", tile_type{} );
        CHECK( fp3d_materials::resolve_overlay( set, false, prefix + "xs_boots", "red" ) ==
               set.find_tile_type( parent + "_var_red" ) );
        CHECK( fp3d_materials::resolve_overlay( set, false, prefix + "xs_boots", "missing" ) ==
               set.find_tile_type( parent ) );
    }
    CHECK( fp3d_materials::resolve_overlay( set, true, "mutation_active_test", "red" ) ==
           set.find_tile_type( "overlay_mutation_test_var_red" ) );
    CHECK( fp3d_materials::resolve_overlay( set, true, "mutation_active_test", "" ) ==
           set.find_tile_type( "overlay_male_mutation_active_test" ) );
    CHECK( fp3d_materials::resolve_overlay( set, true, "mutation_active_test", "unknown" ) ==
           set.find_tile_type( "overlay_male_mutation_active_test" ) );
    const std::string beard = "mutation_FACIAL_HAIR_BEARD";
    const std::string longest = beard + "_VERY_LONG";
    for( const std::string &id : { beard, beard + "_LONG", longest } ) {
        set.create_tile_type( "overlay_male_" + id, tile_type{} );
        CHECK( fp3d_materials::resolve_overlay( set, true, longest, "" ) ==
               set.find_tile_type( "overlay_male_" + id ) );
    }
    CHECK_FALSE( fp3d_materials::resolve_overlay( set, true, "fp3d_missing_overlay", "" ) );
}

TEST_CASE( "fp3d_mod_creatures_resolve_active_tileset_without_registration",
           "[fp3d][mod_creature_tiles]" )
{
    tileset set;
    fp3d_snapshot::sprite image;
    image.id = "mon_fp3d_custom_resource";
    set.create_tile_type( "unknown", tile_type{} );
    bool symbol = false;
    CHECK_FALSE( fp3d_materials::resolve_sprite( set, image, SPRING, &symbol ) );
    CHECK( symbol );
    set.create_tile_type( "unknown_monster", tile_type{} );
    CHECK_FALSE( fp3d_materials::resolve_sprite( set, image, SPRING, &symbol ) );
    CHECK( symbol );
    set.create_tile_type( image.id, tile_type{} );
    set.create_tile_type( image.id + "_season_winter", tile_type{} );
    CHECK( fp3d_materials::resolve_sprite( set, image, SPRING ) ==
           set.find_tile_type( image.id ) );
    CHECK( fp3d_materials::resolve_sprite( set, image, WINTER ) ==
           set.find_tile_type( image.id + "_season_winter" ) );

    image.id = "mon_zombie_soldier_lixa_police";
    const mtype_id original( image.id );
    REQUIRE( original.is_valid() );
    REQUIRE( !original->species.empty() );
    const std::string species = "unknown_monster_" + original->species.begin()->str();
    set.create_tile_type( species, tile_type{} );
    CHECK_FALSE( fp3d_materials::resolve_sprite( set, image, SPRING, &symbol ) );
    CHECK( symbol );
    const std::string glyph{ 'A', 'S', 'C', 'I', 'I', '_', original->sym.front(),
                             static_cast<char>( -1 ), static_cast<char>( -1 ) };
    set.create_tile_type( glyph, tile_type{} );
    CHECK( fp3d_materials::resolve_sprite( set, image, SPRING, &symbol ) ==
           set.find_tile_type( glyph ) );
    CHECK( symbol );
    set.create_tile_type( "mon_zombie_soldier", tile_type{} );
    CHECK( fp3d_materials::resolve_sprite( set, image, SPRING, &symbol ) ==
           set.find_tile_type( "mon_zombie_soldier" ) );
    CHECK_FALSE( symbol );
    set.create_tile_type( image.id, tile_type{} );
    CHECK( fp3d_materials::resolve_sprite( set, image, SPRING ) ==
           set.find_tile_type( image.id ) );

    image.id = "fp3d_missing_held_item";
    image.kind = fp3d_snapshot::sprite_kind::held_item;
    CHECK_FALSE( fp3d_materials::resolve_sprite( set, image, SPRING ) );
}

TEST_CASE( "fp3d_materials_sprite_cache_keys_follow_appearance", "[fp3d][materials]" )
{
    fp3d_snapshot::sprite image;
    image.id = "npc_male";
    image.kind = fp3d_snapshot::sprite_kind::character;
    const auto base = fp3d_materials::sprite_key( image );
    image.mirrored = true;
    CHECK( fp3d_materials::sprite_key( image ) == base );
    image.overlays.emplace_back( "worn_shirt", "red" );
    const auto dressed = fp3d_materials::sprite_key( image );
    CHECK( dressed != base );
    image.overlays.front().second = "blue";
    CHECK( fp3d_materials::sprite_key( image ) != dressed );
    const auto male = fp3d_materials::sprite_key( image );
    image.male = false;
    CHECK( fp3d_materials::sprite_key( image ) != male );
}

TEST_CASE( "fp3d_materials_atlas_preserves_renderer_without_native_gpu_interop", "[fp3d][materials]" )
{
    // Offscreen CPU renderer: no desktop window or GPU readback is involved.
    SDL_Surface_Ptr surface( CreateSurfaceWithFormat( 0, 128, 128, 32,
                             SDL_PIXELFORMAT_RGBA8888 ) );
    REQUIRE( surface );
    SDL_Renderer_Ptr renderer( SDL_CreateSoftwareRenderer( surface.get() ) );
    REQUIRE( renderer );
    SDL_Texture_Ptr target( SDL_CreateTexture( renderer.get(), SDL_PIXELFORMAT_RGBA8888,
                            SDL_TEXTUREACCESS_TARGET, 256, 256 ) );
    REQUIRE( target );
    REQUIRE( SDL_SetRenderTarget( renderer.get(), target.get() ) );
    SetLogicalRenderSize( renderer.get(), 200, 200 );
    const SDL_Rect viewport{ 4, 6, 180, 170 };
    const SDL_Rect clip{ 2, 3, 50, 40 };
    SDL_SetRenderViewport( renderer.get(), &viewport );
    SDL_SetRenderClipRect( renderer.get(), &clip );
    SDL_SetRenderDrawColor( renderer.get(), 17, 33, 51, 99 );
    SDL_SetRenderDrawBlendMode( renderer.get(), SDL_BLENDMODE_ADD );
    float old_scale_x = 0;
    float old_scale_y = 0;
    SDL_GetRenderScale( renderer.get(), &old_scale_x, &old_scale_y );
    auto set = std::make_shared<tileset>();
    fp3d_materials::set_tileset( set, renderer );
    on_out_of_scope cleanup( []() {
        fp3d_materials::release();
    } );
    fp3d_snapshot::scene_snapshot scene;
    fp3d_snapshot::cell unknown;
    unknown.terrain = "fp3d_unknown_terrain";
    scene.cells.push_back( unknown );
    fp3d_snapshot::sprite absent_sprite;
    absent_sprite.id = "fp3d_unknown_monster";
    scene.sprites.push_back( absent_sprite );
    fp3d_snapshot::sprite missing_zombie;
    missing_zombie.id = "mon_zombie";
    missing_zombie.mirrored = true;
    scene.sprites.push_back( missing_zombie );
    fp3d_materials::prepare( scene );
    REQUIRE( fp3d_materials::ready() );
    CHECK( SDL_GetRenderTarget( renderer.get() ) == target.get() );
    SDL_Rect restored;
    SDL_GetRenderViewport( renderer.get(), &restored );
    CHECK( SDL_RectsEqual( &restored, &viewport ) == true );
    SDL_GetRenderClipRect( renderer.get(), &restored );
    CHECK( SDL_RectsEqual( &restored, &clip ) == true );
    CHECK( SDL_RenderClipEnabled( renderer.get() ) == true );
    float scale_x = 0;
    float scale_y = 0;
    SDL_GetRenderScale( renderer.get(), &scale_x, &scale_y );
    CHECK( scale_x == old_scale_x );
    CHECK( scale_y == old_scale_y );
    int width = 0;
    int height = 0;
    GetLogicalRenderSize( renderer.get(), &width, &height );
    CHECK( width == 200 );
    CHECK( height == 200 );
    Uint8 r, g, b, a;
    SDL_GetRenderDrawColor( renderer.get(), &r, &g, &b, &a );
    CHECK( r == 17 );
    CHECK( g == 33 );
    CHECK( b == 51 );
    CHECK( a == 99 );
    SDL_BlendMode blend;
    SDL_GetRenderDrawBlendMode( renderer.get(), &blend );
    CHECK( blend == SDL_BLENDMODE_ADD );
    // Atlas coordinates remain available on the software renderer, but
    // the texture cannot be borrowed as a native GPU sampler.
    const auto terrain_uv = fp3d_materials::lookup_gpu( unknown.terrain );
    const auto sprite_uv = fp3d_materials::lookup_gpu( fp3d_materials::sprite_key( absent_sprite ) );
    REQUIRE( terrain_uv );
    REQUIRE( sprite_uv );
    fp3d_materials::sprite_quad quad;
    const auto *mask = fp3d_materials::sprite_alpha( missing_zombie, 0, &quad );
    REQUIRE( mask );
    CHECK( quad.symbol );
    CHECK( std::any_of( mask->pixels.begin(), mask->pixels.end(), []( auto pixel ) {
        return pixel != 0;
    } ) );
    CHECK_FALSE( mask->opaque( 0, 0 ) );
    const auto *unknown_mask = fp3d_materials::sprite_alpha( absent_sprite, 0 );
    REQUIRE( unknown_mask );
    CHECK( mask->pixels != unknown_mask->pixels );
    scene.sprites.pop_back();
    CHECK( fp3d_materials::gpu_rect_is_opaque( *terrain_uv ) );
    CHECK_FALSE( fp3d_materials::gpu_rect_is_opaque( *sprite_uv ) );
    CHECK_FALSE( fp3d_materials::gpu_rect_is_opaque( { 0.f, 0.f, .5f, .5f } ) );
    CHECK( fp3d_materials::gpu_colour_atlas( renderer.get() ) == nullptr );
    fp3d_materials::set_tileset( std::make_shared<tileset>(), renderer );
    CHECK_FALSE( fp3d_materials::ready() );
    fp3d_materials::prepare( scene );
    CHECK( fp3d_materials::ready() );

    const auto sprite_key = fp3d_materials::sprite_key( absent_sprite );
    const auto *sprite_maps = fp3d_materials::auxiliary( sprite_key );
    const auto *terrain_maps = fp3d_materials::auxiliary( unknown.terrain );
    REQUIRE( sprite_maps );
    REQUIRE( terrain_maps );
    REQUIRE( fp3d_materials::auxiliary_tiles().size() == 2 );
    CHECK( fp3d_materials::auxiliary_tiles()[0].data == terrain_maps );
    CHECK( fp3d_materials::auxiliary_tiles()[1].data == sprite_maps );
    CHECK( fp3d_materials::auxiliary( unknown.terrain ) == terrain_maps );
    CHECK( fp3d_materials::auxiliary_tiles().size() == 2 );

    for( int i = 0; i < 1024; ++i ) {
        auto &cell = scene.cells.emplace_back();
        cell.terrain = "fp3d_fill_atlas_" + std::to_string( i );
    }
    fp3d_materials::prepare( scene );
    REQUIRE( fp3d_materials::atlas_slot_count() == 1024 );
    const unsigned full_revision = fp3d_materials::revision();

    fp3d_snapshot::scene_snapshot replacement;
    replacement.cells.push_back( unknown );
    replacement.held_item = absent_sprite;
    replacement.held_item->id = "fp3d_new_priority_item";
    fp3d_materials::prepare( replacement );
    CHECK( fp3d_materials::revision() != full_revision );
    CHECK( fp3d_materials::atlas_slot_count() == 2 );
    CHECK( fp3d_materials::auxiliary_tiles().empty() );
    std::array<Uint8, 64 * 64 * 4> pixels{};
    pixels.fill( 255 );
    fp3d_materials::cache_auxiliary_readback( full_revision, 1, pixels.data() );
    CHECK( fp3d_materials::auxiliary_tiles().empty() );
    const auto current_revision = fp3d_materials::revision();
    const auto obsolete = fp3d_material_aux::generate( "t_metal_floor", pixels.data(), 64, 64, 256 );
    fp3d_materials::publish_auxiliary( { full_revision, { { 1, unknown.terrain, obsolete } } } );
    fp3d_materials::publish_auxiliary( { current_revision, { { 1, "t_metal_floor", obsolete } } } );
    CHECK( fp3d_materials::auxiliary_tiles().empty() );
    fp3d_materials::cache_auxiliary_readback( current_revision, 1, pixels.data() );
    fp3d_materials::cache_auxiliary_readback( current_revision, 1, pixels.data() );
    REQUIRE( fp3d_materials::auxiliary_tiles().size() == 1 );
    CHECK( fp3d_materials::auxiliary_tiles().front().slot == 1 );
    const auto expected = fp3d_material_aux::generate( unknown.terrain, pixels.data(), 64, 64, 256 );
    CHECK( fp3d_materials::auxiliary_tiles().front().data->normal_rgba == expected.normal_rgba );
    CHECK( fp3d_materials::auxiliary_tiles().front().data->orm_rgba == expected.orm_rgba );

    replacement.cells.emplace_back().terrain = "t_pavement";
    replacement.cells.back().known = fp3d_snapshot::knowledge::visible;
    replacement.cells.emplace_back().terrain = "t_wall";
    replacement.cells.back().known = fp3d_snapshot::knowledge::visible;
    replacement.cells.back().kind = fp3d_snapshot::terrain_kind::wall;
    fp3d_materials::prepare( replacement );
    const auto requested = fp3d_materials::visible_auxiliary_slots( replacement );
    REQUIRE( requested.size() == 2 );
    CHECK( requested[0] == 3 );
    CHECK( requested[1] == 2 );
    fp3d_materials::cache_auxiliary_readback( current_revision, requested[0], pixels.data() );
    const auto remaining = fp3d_materials::visible_auxiliary_slots( replacement );
    REQUIRE( remaining.size() == 1 );
    CHECK( remaining.front() == requested[1] );
    fp3d_materials::cache_auxiliary_readback( current_revision, remaining.front(), pixels.data() );
    CHECK( fp3d_materials::iris_auxiliary_slots().empty() );

    // Append real model material requests after the terrain atlas has warmed.
    replacement.cells.back().furniture = fp3d_furniture::model{ "f_table", fp3d_furniture::kind::table };
    auto &part = replacement.vehicles.emplace_back().parts.emplace_back();
    part.id = "wheel";
    part.kind = fp3d_vehicle::role::wheel;
    fp3d_materials::prepare( replacement );
    const auto table_uv = fp3d_materials::lookup_gpu( "$furniture:f_table" );
    const auto wheel_uv = fp3d_materials::lookup_gpu( fp3d_materials::vehicle_key( part ) );
    REQUIRE( table_uv );
    REQUIRE( wheel_uv );
    const auto atlas_slot = []( const fp3d_materials::uv_rect &uv ) {
        return static_cast<unsigned>( uv.top * 32 ) * 32 + static_cast<unsigned>( uv.left * 32 );
    };
    const auto table_slot = atlas_slot( *table_uv );
    const auto wheel_slot = atlas_slot( *wheel_uv );
    CHECK( fp3d_materials::iris_auxiliary_slots() == std::vector<unsigned>{ table_slot, wheel_slot } );
    // A request is retired only once its GPU data is accepted.
    CHECK( fp3d_materials::iris_auxiliary_slots() == std::vector<unsigned>{ table_slot, wheel_slot } );
    const auto revision = fp3d_materials::revision();
    fp3d_materials::cache_auxiliary_readback( revision, table_slot, pixels.data() );
    CHECK( fp3d_materials::iris_auxiliary_slots() == std::vector<unsigned>{ wheel_slot } );
    fp3d_materials::cache_auxiliary_readback( revision, wheel_slot, pixels.data() );
    CHECK( fp3d_materials::iris_auxiliary_slots().empty() );
}

TEST_CASE( "fp3d_iris_atlas_glass_survives_priority_reclaims", "[fp3d][materials]" )
{
    SDL_Surface_Ptr surface( CreateSurfaceWithFormat( 0, 128, 128, 32,
                             SDL_PIXELFORMAT_RGBA8888 ) );
    REQUIRE( surface );
    SDL_Renderer_Ptr renderer( SDL_CreateSoftwareRenderer( surface.get() ) );
    REQUIRE( renderer );
    fp3d_materials::set_tileset( std::make_shared<tileset>(), renderer );
    on_out_of_scope cleanup( [] { fp3d_materials::release(); } );

    fp3d_snapshot::scene_snapshot crowded;
    for( int i = 0; i < 1024; ++i ) {
        crowded.cells.emplace_back().terrain = "fp3d_glass_reclaim_" + std::to_string( i );
    }
    const auto glass = [] {
        return fp3d_materials::lookup_gpu( fp3d_materials::iris_glass_texture );
    };

    fp3d_materials::prepare( crowded );
    REQUIRE( fp3d_materials::atlas_slot_count() == 1024 );
    CHECK_FALSE( glass() );

    fp3d_snapshot::scene_snapshot doorway;
    doorway.held_item.emplace().id = "fp3d_first_priority_item";
    auto revision = fp3d_materials::revision();
    fp3d_materials::prepare( doorway, nullptr, nullptr, true );
    CHECK( fp3d_materials::revision() != revision );
    auto first_glass = glass();
    REQUIRE( first_glass );
    CHECK_FALSE( fp3d_materials::gpu_rect_is_opaque( *first_glass ) );

    fp3d_materials::prepare( crowded, nullptr, nullptr, true );
    REQUIRE( fp3d_materials::atlas_slot_count() == 1024 );
    revision = fp3d_materials::revision();
    doorway.held_item->id = "fp3d_second_priority_item";
    fp3d_materials::prepare( doorway, nullptr, nullptr, true );
    CHECK( fp3d_materials::revision() != revision );
    const auto reclaimed_glass = glass();
    REQUIRE( reclaimed_glass );
    CHECK_FALSE( fp3d_materials::gpu_rect_is_opaque( *reclaimed_glass ) );
    CHECK( fp3d_materials::lookup_gpu( fp3d_materials::sprite_key( *doorway.held_item ) ) );
}

TEST_CASE( "fp3d_material_request_groups_preserve_distinct_recipes", "[fp3d][materials]" )
{
    SDL_Surface_Ptr surface( CreateSurfaceWithFormat( 0, 128, 128, 32,
                             SDL_PIXELFORMAT_RGBA8888 ) );
    REQUIRE( surface );
    SDL_Renderer_Ptr renderer( SDL_CreateSoftwareRenderer( surface.get() ) );
    REQUIRE( renderer );
    fp3d_materials::set_tileset( std::make_shared<tileset>(), renderer );
    on_out_of_scope cleanup( [] { fp3d_materials::release(); } );

    fp3d_snapshot::scene_snapshot scene;
    scene.geometry_generation = 1;
    scene.cells.reserve( 8 );
    scene.cells.emplace_back().terrain = "t_pavement";
    scene.cells.push_back( scene.cells[0] );
    scene.cells.back().position = tripoint_abs_ms( -1, 2, 1 );
    scene.cells.push_back( scene.cells[0] );
    scene.cells.back().roof_connections = 3;
    scene.cells.push_back( scene.cells[0] );
    scene.cells.back().ground_connections = 3;
    scene.cells.push_back( scene.cells[0] );
    scene.cells.back().ground_fields.push_back( { "fd_blood", 1, 0 } );
    scene.cells.push_back( scene.cells[4] );
    scene.cells.back().ground_fields[0].intensity = 2;
    scene.cells.push_back( scene.cells[5] );
    scene.cells.back().ground_fields[0].connections = 3;
    scene.cells.back().furniture = fp3d_furniture::model{ "f_table", fp3d_furniture::kind::table };

    const std::array<std::string, 3> expected_terrain{
        fp3d_materials::terrain_key( scene.cells[0] ),
        fp3d_materials::terrain_key( scene.cells[2] ),
        fp3d_materials::terrain_key( scene.cells[3] )
    };
    fp3d_materials::prepare( scene );
    CHECK( fp3d_materials::atlas_slot_count() == 7 );
    for( const auto &key : expected_terrain ) {
        CHECK( fp3d_materials::lookup_gpu( key ) );
    }
    for( int i = 4; i < 7; ++i ) {
        CHECK( fp3d_materials::lookup_gpu( fp3d_materials::ground_field_key( scene.cells[i].ground_fields[0] ) ) );
    }
    CHECK( fp3d_materials::lookup_gpu( "$furniture:f_table" ) );
    const auto first = fp3d_materials::lookup_gpu( expected_terrain[0] );
    const auto roof = fp3d_materials::lookup_gpu( expected_terrain[1] );
    const auto ground = fp3d_materials::lookup_gpu( expected_terrain[2] );
    REQUIRE( first );
    REQUIRE( roof );
    REQUIRE( ground );
    CHECK( first->left < roof->left );
    CHECK( roof->left < ground->left );

    // An appended recipe cannot be hidden by an unchanged vector allocation.
    scene.cells.push_back( scene.cells[0] );
    scene.cells.back().vegetation = "t_grass";
    fp3d_materials::prepare( scene );
    CHECK( fp3d_materials::lookup_gpu( "$plant:t_grass" ) );
}

#if defined(_WIN32)
TEST_CASE( "guest_map_extensions_do_not_open_debug_prompts", "[fp3d][mp_world_art]" )
{
    fp3d_multiplayer::peer_view guest;
    bool applied = false;
    const std::string errors = capture_debugmsg_during( [&] {
        applied = guest.apply_terrain(
                      R"({"base":0,"version":1,"z":0,"cells":[],"future_art":[[1,2]]})", true );
    } );
    REQUIRE( applied );
    CHECK( errors.empty() );
    const std::string stale = capture_debugmsg_during( [&] {
        applied = guest.apply_terrain(
                      R"({"base":2,"version":3,"z":0,"cells":[],"cell_art":[[1,2,"",2]]})", false );
    } );
    CHECK_FALSE( applied );
    CHECK( stale.empty() );
    CHECK( guest.terrain.version == 1 );
}

TEST_CASE( "guest_cell_art_tracks_only_visible_replacements", "[fp3d][mp_world_art]" )
{
    using namespace fp3d_multiplayer;
    clear_map();
    auto &here = get_map();
    const tripoint_bub_ms p( 60, 60, 0 );
    here.add_item_or_charges( p, item( itype_id( "m1911" ) ) );
    auto stack = here.i_at( p );
    stack.begin()->set_itype_variant( "m1911_MEU" );
    peer_map server;
    peer_view guest;
    peer_pose self;
    self.id = 1;
    self.layers = { "player_male" };
    const auto key = std::make_pair( 0, 0 );
    const auto send = [&]( peer_tile::part_state state ) {
        visible_map next;
        auto &tile = next[key];
        tile.first = "t_floor";
        tile.vehicle = "vp_door#front";
        tile.vehicle_state = state;
        const override_option host_setting( "SHOW_GUN_VARIANTS", "false" );
        tile.capture_items( stack );
        std::ostringstream data;
        JsonOut out( data );
        out.start_object();
        out.member( "base", server.version );
        out.member( "version", server.version + 1 );
        out.member( "z", 0 );
        server.write_cells( out, next, !server.version );
        out.end_object();
        REQUIRE( guest.apply_terrain( data.str(), !server.version ) );
        server.cells = std::move( next );
        ++server.version;
        CHECK( guest.terrain.cells.at( key ).vehicle_state == state );
    };
    send( peer_tile::part_state::normal );
    CHECK( guest.terrain.cells.at( key ).item == "m1911" );
    CHECK( guest.terrain.cells.at( key ).item_variant == "m1911_MEU" );
    send( peer_tile::part_state::open );
    for( const bool enabled : { true, false } ) {
        const override_option preference( "SHOW_GUN_VARIANTS", enabled ? "true" : "false" );
        for( const bool overhead : { true, false } ) {
            const auto scene = capture_peer_scene( guest, { self }, overhead );
            const auto weapon = std::find_if( scene.sprites.begin(), scene.sprites.end(), []( const auto &s ) {
                return s.kind == fp3d_snapshot::sprite_kind::item && s.id == "m1911";
            } );
            REQUIRE( weapon != scene.sprites.end() );
            CHECK( weapon->variant == ( enabled ? "m1911_MEU" : "" ) );
        }
    }
    // A style-only change must not leave the previous sprite behind.
    stack.begin()->clear_itype_variant();
    send( peer_tile::part_state::open );
    CHECK( guest.terrain.cells.at( key ).item_variant.empty() );
    CHECK( guest.terrain.cells.at( key ).changed_at == 3 );
    CHECK_FALSE( guest.apply_terrain(
                     R"({"base":3,"version":4,"z":0,"cells":[[0,0,"t_floor",""]],"cell_art":[[0,0,"secret",0]]})",
                     false ) );
    CHECK_FALSE( guest.apply_terrain(
                     R"({"base":3,"version":4,"z":0,"cells":[[0,0,"t_floor","","",0,0,"vp_door",0,true]],"cell_art":[[0,0,"",2]]})",
                     false ) );
    CHECK( guest.terrain.version == 3 );
    CHECK( guest.terrain.cells.at( key ).item == "m1911" );
    here.i_clear( p );
    send( peer_tile::part_state::broken );
    CHECK( guest.terrain.cells.at( key ).item.empty() );
    send( peer_tile::part_state::normal );
    auto &tile = guest.terrain.cells.at( key );
    tile.grid.emplace().parts.emplace_back( "ap_oven", 0 );
    const auto scene = capture_peer_scene( guest, { self }, true );
    REQUIRE( scene.cells.size() == 1 );
    REQUIRE( scene.cells.front().furniture );
    CHECK( scene.cells.front().appliance == "ap_oven" );
}

TEST_CASE( "guest_monster_sprites_match_native_size_and_motion", "[fp3d][mp_world_art]" )
{
    using namespace fp3d_multiplayer;
    clear_map();
    clear_avatar();
    set_time_to_day();
    auto &here = get_map();
    auto &viewer = get_avatar();
    viewer.setpos( here, tripoint_bub_ms( 60, 60, 0 ) );
    peer_pose self;
    self.id = 1;
    self.layers = { "player_male" };
    self.x = viewer.pos_abs().x() + .5;
    self.y = viewer.pos_abs().y() + .5;
    peer_view guest;
    int dx = 0;
    for( const char *id : { "mon_squirrel", "mon_moose", "mon_mi_go", "mon_zombie" } ) {
        auto &mon = spawn_test_monster( id, viewer.pos_bub( here ) + tripoint( ++dx, 0, 0 ) );
        mon.set_realtime_entity_id( 40 + dx );
        if( dx == 4 ) {
            mon.mod_size_bonus( 1 );
        }
        guest.terrain.cells[{ mon.pos_abs().x(), mon.pos_abs().y() }].first = "t_floor";
    }
    viewer.recalc_sight_limits();
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    REQUIRE( guest.apply_creatures( creature_frame::capture( viewer, 1 ).encode( {} ) ) );
    REQUIRE( guest.creatures.size() == 4 );
    CHECK( guest.creatures.at( 44 ).size_override == static_cast<int>( creature_size::large ) );
    const auto native = fp3d_snapshot::capture( viewer, here, 0, 0 );
    for( const bool overhead : { true, false } ) {
        const auto scene = capture_peer_scene( guest, { self }, overhead );
        int count = 0;
        for( const auto &image : scene.sprites ) {
            if( image.kind != fp3d_snapshot::sprite_kind::monster ) {
                continue;
            }
            CAPTURE( image.id );
            const auto local = std::find_if( native.sprites.begin(), native.sprites.end(), [&]( const auto &s ) {
                return s.id == image.id;
            } );
            REQUIRE( local != native.sprites.end() );
            CHECK( image.height == local->height );
            CHECK( image.zombie_playback_rate == local->zombie_playback_rate );
            CHECK( image.monster_sprite_roll == local->monster_sprite_roll );
            ++count;
        }
        CHECK( count == 4 );
    }
}

TEST_CASE( "fp3d_peer_furniture_rotation_rejects_stale_or_hidden_tiles", "[fp3d][mp_map]" )
{
    using namespace fp3d_multiplayer;
    peer_view guest;
    const std::string packet = R"({"base":0,"version":1,"z":0,"cells":[],"storeys":[[4,5,1,"t_floor","f_oven",false,true]],)";
    CHECK_FALSE( guest.apply_terrain( packet + R"("storey_turns":[[4,5,1,4]]})", true ) );
    CHECK_FALSE( guest.apply_terrain( packet + R"("storey_turns":[[4,6,1,1]]})", true ) );
    CHECK_FALSE( guest.apply_terrain( packet + R"("furniture_turns":[[4,5,2]]})", true ) );
    CHECK_FALSE( guest.apply_terrain( R"({"base":0,"version":1,"z":0,"cells":[],"storeys":[[4,5,1,"t_floor","f_oven",true,true]],"storey_turns":[[4,5,1,2]]})", true ) );
    REQUIRE( guest.apply_terrain( packet + R"("storey_turns":[[4,5,1,3]]})", true ) );
    REQUIRE( guest.terrain.storeys.size() == 1 );
    CHECK( guest.terrain.storeys.begin()->second.furniture_turns == 3 );
}

TEST_CASE( "peer_furniture_drag_tracks_interpolated_walker_only_while_visible", "[mp_furniture]" )
{
    using namespace fp3d_multiplayer;
    peer_view view;
    REQUIRE( view.terrain.apply( R"({"base":0,"version":1,"z":0,"cells":[
        [10,20,"t_floor",""],[11,20,"t_floor",""],[12,20,"t_floor","f_chair"]]})", true ) );
    REQUIRE( view.apply_poses( R"({"tick":4,"version":10,"players":[
        {"id":9,"x":10.75,"y":20.5,"z":0,"name":"Self","left":false,"drag":[12,20,1,0],
        "base":"player_male","male":true,"outfit":[]}]})" ) );
    auto scene = capture_peer_scene( view, view.players, false );
    REQUIRE( scene.dragged_furniture.size() == 1 );
    CHECK( scene.dragged_furniture.front().shift[0] == Approx( -.75f ) );
    auto display = view.players;
    display.front().x = 11.25;
    update_peer_offsets( scene, view, display );
    REQUIRE( scene.dragged_furniture.size() == 1 );
    CHECK( scene.dragged_furniture.front().shift[0] == Approx( -.25f ) );
    view.terrain.cells.at( {12, 20} ).remembered = true;
    update_peer_offsets( scene, view, display );
    CHECK( scene.dragged_furniture.empty() );
    CHECK_FALSE( view.apply_poses( R"({"tick":5,"version":11,"players":[
        {"id":9,"x":11.25,"y":20.5,"z":0,"name":"Self","left":false,"drag":[12,20,8,0],
        "base":"player_male","male":true,"outfit":[]}]})" ) );
}

TEST_CASE( "fp3d_udp_furniture_keeps_local_profile_after_peer_map_delta",
           "[fp3d][furniture][mp_map]" )
{
    using namespace fp3d_multiplayer;
    using namespace fp3d_models;
    const auto saved = current();
    on_out_of_scope restore( [saved] { active.store( saved ); } );
    peer_map server;
    peer_view guest;
    peer_pose self;
    self.id = 1;
    self.layers = { "player_male" };
    active.store( identify( "UNDEAD_PEOPLE_BASE" ) );
    for( const char *id : { "f_sink", "f_washer", "f_server", "f_fridge", "f_toilet",
                            "f_mannequin", "f_planter", "f_planter_seed", "f_planter_mature",
                            "f_planter_harvest", "f_indoor_plant", "f_indoor_plant_y",
                            "f_oven", "f_oven", "f_oven", "f_oven" } ) {
        CAPTURE( id );
        const auto local = fp3d_furniture::describe( id );
        REQUIRE( local );
        const auto &parts = object_parts( local->shape, id );
        REQUIRE( parts.size() >= 4 );
        if( local->shape == fp3d_furniture::kind::washer ) {
            CHECK( parts[2].horizontal );
            CHECK( parts[3].horizontal );
            CHECK( &parts == &object_parts( local->shape, "f_dryer" ) );
        }
        visible_map next;
        auto &tile = next[{ 0, 0 }];
        tile.first = "t_floor";
        tile.second = id;
        const unsigned turns = ( server.version + 1 ) % 4;
        tile.furniture_turns = turns;
        std::ostringstream data;
        JsonOut out( data );
        out.start_object();
        out.member( "base", server.version );
        out.member( "version", server.version + 1 );
        out.member( "z", 0 );
        server.write_cells( out, next, !server.version );
        out.end_object();
        REQUIRE( guest.apply_terrain( data.str(), !server.version ) );
        server.cells = std::move( next );
        ++server.version;
        const auto scene = capture_peer_scene( guest, { self }, false );
        REQUIRE( scene.cells.size() == 1 );
        const auto &remote = scene.cells.front().furniture;
        CHECK( scene.cells.front().furniture_turns == turns );
        REQUIRE( remote );
        CHECK( remote->id == id );
        CHECK( remote->shape == local->shape );
        CHECK( &object_parts( remote->shape, remote->id ) == &parts );
        active.store( identify( "UltimateCataclysm" ) );
        CHECK( &object_parts( remote->shape, remote->id ) != &parts );
        active.store( identify( "UNDEAD_PEOPLE_BASE" ) );
        CHECK( &object_parts( remote->shape, remote->id ) == &parts );
    }
}
#endif

// Requires the full gfx distribution. No display, GPU device or world is opened.
TEST_CASE( "fp3d_native_scene_atlas_across_packs_and_seasons", "[.][fp3d][native_atlas]" )
{
    using namespace fp3d_materials;
    SDL_Surface_Ptr surface( SDL_CreateSurface( 128, 128, SDL_PIXELFORMAT_RGBA32 ) );
    REQUIRE( surface );
    SDL_Renderer_Ptr renderer( SDL_CreateSoftwareRenderer( surface.get() ) );
    REQUIRE( renderer );
    tileset_cache cache;
    GeometryRenderer_Ptr geometry = std::make_unique<DefaultGeometryRenderer>();
    restore_on_out_of_scope restore_tiles( tilecontext );
    restore_on_out_of_scope restore_names( TILESETS );
    tilecontext = std::make_shared<cata_tiles>( renderer, geometry, cache );
    on_out_of_scope cleanup( [] { release(); } );
    const auto udp = PATH_INFO::user_gfx() / "MSX++UnDeadPeopleEdition";
    if( std::filesystem::exists( ( udp / "tileset.txt" ).get_unrelative_path() ) ) {
        TILESETS.insert_or_assign( "UNDEAD_PEOPLE_BASE", udp );
    }
    TILESETS.insert_or_assign( "UltimateCataclysm", PATH_INFO::gfxdir() / "UltimateCataclysm" );
    TILESETS.insert_or_assign( "Alternative Ultica", PATH_INFO::gfxdir() / "Altica" );
    TILESETS.insert_or_assign( "Chibi_Ultica", PATH_INFO::gfxdir() / "ChibiUltica" );
    for( const std::string name : { "UNDEAD_PEOPLE_BASE", "UltimateCataclysm", "Alternative Ultica",
                                   "Chibi_Ultica", "UNDEAD_PEOPLE_BASE" } ) {
        CAPTURE( name );
        if( !TILESETS.count( name ) ) { continue; }
        const auto set = cache.load_tileset( name, renderer, false, false, false, true );
        REQUIRE( set );
        const auto before = revision();
        set_tileset( set, renderer );
        REQUIRE( revision() != before );
        CHECK( atlas_slot_count() == 0 );
        REQUIRE( fp3d_models::current() == fp3d_models::identify( name ) );
        fp3d_snapshot::scene_snapshot scene;
        for( int i = 0; i < static_cast<int>( furn_t::count() ); ++i ) {
            const auto &id = furn_id( i ).id().str();
            // Test-data fixtures, invisible map markers and gas emitters have no physical shell.
            if( id.compare( 0, 5, "test_" ) == 0 || id == "f_mutcactus_test" ||
                id == "f_fog" || id == "f_swamp_gas" ) { continue; }
            const auto model = fp3d_furniture::describe( id );
            if( id == "f_fake_bench_hands" || id == "f_fog_breather" ) {
                CHECK_FALSE( model );
                continue;
            }
            const float height = fp3d_snapshot::vegetation_height( id );
            if( !model && !height && id != "f_lilypad" ) {
                CAPTURE( id );
                const bool placeholder = id.compare( 0, 9, "f_region_" ) == 0 ||
                                         id == "f_null" || id == "f_absence" || id == "f_clear" ||
                                         id == "f_no_item";
                if( fp3d_models::family() || fp3d_models::undead() ) { CHECK( placeholder ); }
                continue;
            }
            auto &cell = scene.cells.emplace_back();
            cell.terrain = "t_floor";
            cell.furniture = model;
            if( height > 0 || id == "f_lilypad" ) {
                cell.vegetation = id;
                cell.vegetation_height = height;
                CHECK( ( !model || id.compare( 0, 12, "f_dirtmound_" ) == 0 ) );
            }
        }
        for( int i = 0; i < static_cast<int>( ter_t::count() ); ++i ) {
            const auto &id = ter_id( i ).id().str();
            const float height = fp3d_snapshot::vegetation_height( id );
            if( !height && !fp3d_furniture::world_prop( id ) ) { continue; }
            auto &cell = scene.cells.emplace_back();
            cell.terrain = id;
            if( height > 0 ) {
                cell.vegetation = id;
                cell.vegetation_height = height;
            }
        }
        REQUIRE( scene.cells.size() > 300 );
        for( const auto when : { SPRING, SUMMER, AUTUMN, WINTER } ) {
            CAPTURE( static_cast<int>( when ) );
            scene.season = when;
            prepare( scene );
            REQUIRE( ready() );
            REQUIRE( atlas_slot_count() < 1024 );
            if( fp3d_models::undead() ) {
                for( const char *id : { "f_planter", "f_planter_seed", "f_planter_seedling",
                                        "f_planter_mature", "f_planter_harvest", "f_planter_unharvested_overgrown",
                                        "f_indoor_plant", "f_indoor_plant_y" } ) {
                    CAPTURE( id );
                    const auto model = fp3d_furniture::describe( id );
                    REQUIRE( model );
                    const auto crop = fp3d_models::udp_planting( *model );
                    const auto &parts = fp3d_models::object_parts( model->shape, id );
                    const bool pot = model->shape == fp3d_furniture::kind::gap_pot;
                    REQUIRE( parts.size() >= ( pot ? 5u : 20u ) );
                    if( pot ) {
                        for( unsigned collar : { 1u, 4u } ) {
                            CHECK( parts[collar].horizontal );
                            CHECK( parts[collar].hollow );
                            CHECK( parts[collar].top > crop.soil );
                        }
                    }
                    const auto dirt = lookup_furniture_gpu( id, pot ? 2 : 1 );
                    const auto board = lookup_furniture_gpu( id, pot ? 0 : 3 );
                    REQUIRE( dirt.top );
                    REQUIRE( board.front );
                    if( !pot ) { CHECK( dirt.top->bottom < board.front->top ); }
                    if( model->id == "f_planter" ) {
                        CHECK( crop.width == 0.f );
                    } else {
                        CHECK( crop.soil == parts[pot ? 2 : 1].top );
                        CHECK( crop.width > 0.f );
                        CHECK( ( crop.height == 0.f ) == ( model->id == "f_planter_seed" ) );
                        REQUIRE( lookup_horizons_gpu( "$plant:" + model->id ) );
                    }
                }
            }
            const auto open_box = fp3d_furniture::describe( "f_metal_crate_o" );
            REQUIRE( open_box );
            CHECK( open_box->shape == fp3d_furniture::kind::open_crate );
            const auto &walls = fp3d_models::object_parts( open_box->shape, open_box->id );
            for( const auto &piece : walls ) {
                const bool lid = piece.bottom > .5f && piece.width > .5f && piece.depth > .5f;
                CHECK_FALSE( lid );
            }
            // A loaded slot can still be the entire perspective drawing on
            // every face. Check each actual part, including terrain props.
            std::ofstream audit;
            if( fp3d_models::undead() && when == SPRING ) {
                if( const char *dir = std::getenv( "CATA_UNDEAD_KIT_CAPTURE" ) ) {
                    audit.open( std::string( dir ) + "/models.tsv" );
                    REQUIRE( audit.is_open() );
                    audit << "id\trender\tparts\tdistinct_top_front\n";
                }
            }
            const auto check_parts = [&]( const std::string &id, fp3d_furniture::kind shape ) {
                CAPTURE( id );
                const auto &parts = fp3d_models::object_parts( shape, id );
                const auto inside = []( const std::optional<uv_rect> &uv ) {
                    return uv && uv->left >= 0 && uv->top >= 0 && uv->right < 1 && uv->bottom < 1 &&
                           uv->left <= uv->right && uv->top <= uv->bottom &&
                           int( uv->left * 32 ) == int( uv->right * 32 ) &&
                           int( uv->top * 32 ) == int( uv->bottom * 32 );
                };
                const auto entire_sprite = []( const uv_rect &r ) {
                    return ( r.right - r.left ) * 2048 == 59.f && ( r.bottom - r.top ) * 2048 == 59.f;
                };
                int distinct = 0;
                for( unsigned i = 0; i < parts.size(); ++i ) {
                    CAPTURE( i );
                    const auto f = lookup_furniture_gpu( id, i );
                    const bool bounded = inside( f.top ) && inside( f.front ) && inside( f.side ) &&
                                         ( !f.back || inside( f.back ) );
                    REQUIRE( bounded );
                    const bool wrapped = entire_sprite( *f.top ) && entire_sprite( *f.front ) &&
                                         entire_sprite( *f.side );
                    CHECK_FALSE( wrapped );
                    distinct += f.top->left != f.front->left || f.top->top != f.front->top ||
                                f.top->right != f.front->right || f.top->bottom != f.front->bottom;
                }
                if( audit.is_open() ) {
                    const auto *mode = shape == fp3d_furniture::kind::gap_pot ? "pot+X" :
                                       shape == fp3d_furniture::kind::planter ? "planter" :
                                       fp3d_furniture::world_prop( id ) ? "prop" : "furniture";
                    audit << id << '\t' << mode << '\t' << parts.size() << '\t' << distinct << '\n';
                }
            };
            for( const auto &c : scene.cells ) {
                if( c.furniture ) {
                    check_parts( c.furniture->id, c.furniture->shape );
                } else if( const auto *prop = fp3d_furniture::world_prop( c.terrain ) ) {
                    check_parts( c.terrain, prop->shape );
                }
                if( audit.is_open() && !c.vegetation.empty() ) {
                    const bool flat = c.vegetation == "f_lilypad" || c.vegetation == "f_plant_seed";
                    audit << c.vegetation << ( flat ? "\tdecal\t1" : "\tX\t2" ) << "\t-\n";
                }
            }
            if( fp3d_models::family() ) {
                CHECK( lookup_horizons_gpu( "t_grass" ) );
                CHECK_FALSE( lookup_gpu( "t_tree" ) );
                CHECK_FALSE( lookup_gpu( "t_apiary" ) );
                const auto lid = lookup_furniture_gpu( "f_chest", 9 ).top;
                const auto latch = lookup_furniture_gpu( "f_chest", 3 ).front;
                REQUIRE( lid );
                REQUIRE( latch );
                CHECK( lid->bottom < latch->top );
                const auto locked = lookup_furniture_gpu( "f_safe_l", 2 );
                const auto unlocked = lookup_furniture_gpu( "f_safe_c", 2 );
                REQUIRE( locked.front );
                REQUIRE( unlocked.front );
                CHECK( locked.front->right - locked.front->left ==
                       unlocked.front->right - unlocked.front->left );
                CHECK( locked.front->bottom - locked.front->top ==
                       unlocked.front->bottom - unlocked.front->top );
                const auto green = lookup_furniture_gpu( "f_traffic_light", 2 ).front;
                const auto amber = lookup_furniture_gpu( "f_traffic_light", 3 ).front;
                const auto red = lookup_furniture_gpu( "f_traffic_light", 4 ).front;
                REQUIRE( green );
                REQUIRE( amber );
                REQUIRE( red );
                CHECK( red->bottom < amber->top );
                CHECK( amber->bottom < green->top );
            }
            {
                // The same bed sprite feeds up to three decks. Rails, posts
                // and the two-level ladder must keep the frame material.
                for( const char *id : { "f_bunkbed", "f_bunkbed_down", "f_triple_bunkbed" } ) {
                    CAPTURE( id );
                    const auto model = fp3d_furniture::describe( id );
                    REQUIRE( model );
                    REQUIRE( model->shape == fp3d_furniture::kind::bed );
                    const auto &parts = fp3d_models::object_parts( model->shape, id );
                    const bool triple = std::string_view( id ) == "f_triple_bunkbed";
                    REQUIRE( parts.size() > ( triple ? 28u : 22u ) );
                    CHECK( parts[17].width == fp3d_furniture::parts( model->shape )[1].width );
                    CHECK( parts[17].bottom > parts[3].top );
                    const auto frame = lookup_furniture_gpu( id, 0 ).top;
                    REQUIRE( frame );
                    for( unsigned i = 16; i < parts.size(); ++i ) {
                        CAPTURE( i );
                        const unsigned base = i < 20 ? i - 16 : triple && i >= 22 && i < 26 ? i - 22 : 0;
                        const auto reference = lookup_furniture_gpu( id, base ).top;
                        const auto actual = lookup_furniture_gpu( id, i ).top;
                        REQUIRE( reference );
                        REQUIRE( actual );
                        CHECK( actual->top == reference->top );
                        CHECK( actual->bottom == reference->bottom );
                        CHECK( ( actual->top != frame->top ) == ( base != 0 ) );
                    }
                }
            }
            if( fp3d_models::family() ) {
                for( const char *id : { "f_dresser", "f_counter", "f_filing_cabinet" } ) {
                    CAPTURE( id );
                    const bool dresser = std::string_view( id ) == "f_dresser";
                    const unsigned end = std::string_view( id ) == "f_counter" ? 6 : 12;
                    for( unsigned i = dresser ? 4 : 2; i < end; i += dresser ? 3 : 2 ) {
                        CAPTURE( i );
                        const auto slab = lookup_furniture_gpu( id, i ).front;
                        const auto pull = lookup_furniture_gpu( id, i + 1 );
                        REQUIRE( slab );
                        REQUIRE( pull.front );
                        REQUIRE( pull.side );
                        CHECK( pull.front->top != slab->top );
                        CHECK( pull.front->top == pull.side->top );
                        if( dresser ) {
                            // Both painted knobs lie outside the clean centre strip.
                            const auto slot = lookup_gpu( "$furniture:f_dresser" );
                            REQUIRE( slot );
                            CHECK( slab->left > slot->left + ( slot->right - slot->left ) * .38f );
                            CHECK( slab->right < slot->left + ( slot->right - slot->left ) * .62f );
                        }
                    }
                }
                const auto glass = lookup_furniture_gpu( "f_gas_oven_microwave_combo", 12 );
                REQUIRE( glass.front );
                REQUIRE( glass.side );
                CHECK( glass.front->top > glass.side->bottom );
                for( const char *id : { "f_console", "f_console_broken", "f_atm", "f_atm_off" } ) {
                    CAPTURE( id );
                    const auto screen = lookup_furniture_gpu( id, 3 );
                    const auto housing = lookup_furniture_gpu( id, 2 );
                    REQUIRE( screen.front );
                    REQUIRE( screen.side );
                    REQUIRE( housing.top );
                    CHECK( screen.front->top > housing.top->bottom );
                    CHECK( screen.front->top != screen.side->top );
                }
                for( const char *id : { "f_floor_mattress", "f_pinball_machine" } ) {
                    CAPTURE( id );
                    const auto main_top = lookup_furniture_gpu( id, 0 ).top;
                    const auto detail = lookup_furniture_gpu( id, 1 ).top;
                    REQUIRE( main_top );
                    REQUIRE( detail );
                    CHECK( detail->bottom - detail->top < main_top->bottom - main_top->top );
                }
                // In the 32px sink sprite the drain ends at row 17. Cabinet
                // doors occupy rows 22-29. Both regions are opaque, so a simple
                // alpha test cannot catch the bowl being pasted onto the doors.
                for( const char *id : { "f_sink", "f_sink_gravity" } ) {
                    CAPTURE( id );
                    const auto slot = lookup_gpu( std::string( "$furniture:" ) + id );
                    REQUIRE( slot );
                    const auto body = lookup_furniture_gpu( id, 0 );
                    REQUIRE( body.front );
                    REQUIRE( body.top );
                    REQUIRE( body.side );
                    REQUIRE( body.back );
                    const auto row = [&]( float v ) {
                        // A 32px sprite is centred at offset 16 in its 64px
                        // atlas slot. No resampling to the padded span.
                        return ( v - ( slot->top + slot->bottom ) * .5f ) * 2048.f + 16.f;
                    };
                    CHECK( row( body.top->top ) >= 11.5f );
                    CHECK( row( body.top->bottom ) < 18.f );
                    CHECK( row( body.front->top ) >= 21.5f );
                    CHECK( row( body.front->bottom ) < 30.f );
                    CHECK( body.back->left == body.side->left );
                    CHECK( body.side->right < body.front->right );
                    const auto &parts = fp3d_models::object_parts( fp3d_furniture::kind::sink, id );
                    REQUIRE( parts.size() >= 19 );
                    CHECK( parts[17].round );
                    CHECK( parts[17].width < .10f );
                    const auto drain = lookup_furniture_gpu( id, 17 );
                    REQUIRE( drain.top );
                    CHECK( drain.top->left > body.top->right );
                    for( unsigned i = 1; i <= 16; ++i ) {
                        CAPTURE( i );
                        const auto metal = lookup_furniture_gpu( id, i );
                        REQUIRE( metal.top );
                        REQUIRE( metal.side );
                        REQUIRE( metal.front );
                        CHECK( row( metal.top->bottom ) < 12.f );
                        CHECK( metal.front->top == metal.top->top );
                        CHECK( metal.side->left == metal.top->left );
                        CHECK( parts[i].bottom >= parts[0].top );
                    }
                }
            }
            for( const auto &cell : scene.cells ) {
                if( cell.furniture ) {
                    const auto &id = cell.furniture->id;
                    CAPTURE( id );
                    if( fp3d_models::family() ) { CHECK( lookup_furniture_gpu( id, 0 ).side ); }
                    if( id == "f_indoor_plant" || id == "f_indoor_plant_y" ||
                        id == "f_planter_seedling" || id == "f_planter_mature" ||
                        id == "f_planter_harvest" || id == "f_planter_unharvested_overgrown" ) {
                        CHECK( lookup_horizons_gpu( "$plant:" + id ) );
                    }
                }
                if( !cell.vegetation.empty() ) {
                    CAPTURE( cell.vegetation );
                    CHECK( lookup_horizons_gpu( "$plant:" + cell.vegetation ) );
                }
                if( fp3d_models::family() && fp3d_furniture::world_prop( cell.terrain ) ) {
                    CAPTURE( cell.terrain );
                    CHECK( lookup_furniture_gpu( cell.terrain, 0 ).side );
                }
            }
            if( fp3d_models::family() ) {
                for( const auto *id : { "f_oven", "f_washer", "f_dryer", "f_dishwasher",
                                       "f_arcade_machine", "f_vending_c", "f_piano", "f_shower" } ) {
                    CAPTURE( id );
                    const unsigned panel = std::string_view( id ) == "f_shower" ? 0 : 1;
                    const auto uv = lookup_furniture_gpu( id, panel );
                    REQUIRE( uv.side );
                    REQUIRE( uv.front );
                    REQUIRE( uv.top );
                    CHECK( ( uv.top->top != uv.side->top || uv.front->top != uv.side->top ) );
                }
            } else if( fp3d_models::undead() ) {
                // Lids and panels now live on separate pieces. Validate the
                // actual exposed faces, including changes to the door indices.
                const auto split = []( const char *id, unsigned lid, unsigned door ) {
                    CAPTURE( id );
                    const auto top = lookup_furniture_gpu( id, lid ).top;
                    const auto panel = lookup_furniture_gpu( id, door );
                    REQUIRE( top );
                    REQUIRE( panel.front );
                    REQUIRE( panel.side );
                    REQUIRE( panel.back );
                    CHECK( top->bottom < panel.front->top );
                    CHECK( panel.side->right - panel.side->left < panel.front->right - panel.front->left );
                    CHECK( panel.back->left == panel.side->left );
                    CHECK( panel.back->right == panel.side->right );
                };
                split( "f_chest", 1, 0 );
                split( "f_foot_locker", 1, 0 );
                split( "f_autoclave", 0, 1 );
                split( "f_sample_freezer", 0, 1 );
                split( "f_washer", 0, 1 );
                split( "f_dryer", 0, 1 );
                split( "f_oven", 0, 2 );
                split( "f_server", 0, 3 );
                split( "f_fridge", 0, 2 );
                split( "f_dishwasher", 0, 2 );
                split( "t_gas_pump", 5, 4 );
                split( "t_switchgear_s", 5, 2 );
                split( "t_sai_box", 2, 1 );
                CHECK( has_undead_panels( "f_mannequin" ) );
                const auto head = lookup_furniture_gpu( "f_mannequin", 0 );
                REQUIRE( head.top );
                REQUIRE( head.front );
                REQUIRE( head.side );
                REQUIRE( head.back );
                CHECK( head.top->bottom < head.front->top );
                CHECK( head.side->right < head.front->right );
                CHECK( head.back->right == head.side->right );
                CHECK( ( head.front->right - head.front->left ) * 2048 == Approx( 6.9375f ) );
                // These rows span 30 original texels on a 32px frame, and
                // 29 texels on a padded 64x80 frame. Neither may be rescaled.
                const auto controls = lookup_furniture_gpu( "f_washer", 1 ).front;
                const auto freezer = lookup_furniture_gpu( "f_fridge", 2 ).front;
                REQUIRE( controls );
                REQUIRE( freezer );
                CHECK( ( controls->right - controls->left ) * 2048 == Approx( 29.9375f ) );
                CHECK( ( freezer->right - freezer->left ) * 2048 == Approx( 28.9375f ) );
                for( const auto *id : { "f_arcade_machine", "f_air_compressor", "f_mailbox",
                                       "f_planter", "f_planter_seed", "f_planter_mature",
                                       "f_planter_seedling", "f_planter_harvest" } ) {
                    CAPTURE( id );
                    CHECK( has_undead_panels( id ) );
                }
                const auto lamp = lookup_furniture_gpu( "f_traffic_light", 3 );
                const auto pole = lookup_furniture_gpu( "f_traffic_light", 1 );
                REQUIRE( lamp.front );
                REQUIRE( pole.side );
                CHECK( lamp.front->bottom < pole.side->top );
                const auto books = lookup_furniture_gpu( "f_bookcase", 2 ).front;
                REQUIRE( books );
                for( unsigned i : { 0u, 1u, 3u, 4u, 5u, 6u, 7u } ) {
                    CAPTURE( i );
                    const auto edge = lookup_furniture_gpu( "f_bookcase", i );
                    REQUIRE( edge.front );
                    REQUIRE( edge.side );
                    CHECK( edge.front->bottom < books->top );
                    CHECK( edge.side->bottom < books->top );
                }
            }
        }
    }
}

TEST_CASE( "fp3d_material_requests_rebuild_profile", "[.][atlas_request_profile]" )
{
    SDL_Surface_Ptr surface( CreateSurfaceWithFormat( 0, 128, 128, 32,
                             SDL_PIXELFORMAT_RGBA8888 ) );
    REQUIRE( surface );
    SDL_Renderer_Ptr renderer( SDL_CreateSoftwareRenderer( surface.get() ) );
    REQUIRE( renderer );
    fp3d_materials::set_tileset( std::make_shared<tileset>(), renderer );
    on_out_of_scope cleanup( [] { fp3d_materials::release(); } );

    fp3d_snapshot::scene_snapshot scene;
    const std::array<const char *, 4> terrain{ "t_floor", "t_wall", "t_pavement", "t_grass" };
    scene.cells.reserve( 56000 );
    for( int z = 0; z < 2; ++z ) {
        for( int y = 0; y < 125; ++y ) {
            for( int x = 0; x < 224; ++x ) {
                auto &tile = scene.cells.emplace_back();
                tile.position = tripoint_abs_ms( x, y, z );
                tile.terrain = terrain[( x / 12 + y / 5 + z ) % terrain.size()];
                tile.kind = tile.terrain == "t_wall" ? fp3d_snapshot::terrain_kind::wall :
                            fp3d_snapshot::terrain_kind::floor;
                tile.ceiling_present = z == 0 && tile.terrain == "t_floor";
                if( tile.terrain == "t_grass" ) {
                    tile.ground_connections = ( x / 4 + y ) & 15;
                    tile.vegetation = "t_grass";
                }
                if( tile.ceiling_present && x % 53 == 0 ) {
                    tile.furniture = fp3d_furniture::model{ "f_table", fp3d_furniture::kind::table };
                }
                if( x % 97 == 0 && y % 7 == 0 ) {
                    tile.ground_fields.push_back( { "fd_blood", ( y + z ) % 3 + 1, x / 97 } );
                }
            }
        }
    }
    fp3d_materials::prepare( scene );
    REQUIRE( fp3d_materials::atlas_slot_count() > terrain.size() );
    const auto slots = fp3d_materials::atlas_slot_count();
    const auto revision = fp3d_materials::revision();
    std::array<double, 96> times{};
    for( auto &time : times ) {
        ++scene.geometry_generation;
        const auto start = std::chrono::steady_clock::now();
        fp3d_materials::prepare( scene );
        time = std::chrono::duration<double, std::milli>( std::chrono::steady_clock::now() - start ).count();
    }
    CHECK( fp3d_materials::atlas_slot_count() == slots );
    CHECK( fp3d_materials::revision() == revision );
    std::sort( times.begin(), times.end() );
    WARN( "atlas_request_profile cells=" << scene.cells.size() << ", slots=" << slots
          << ", samples=" << times.size() << ", p50_ms=" << times[times.size() / 2]
          << ", p95_ms=" << times[( times.size() * 95 - 1 ) / 100] );
}


TEST_CASE( "fp3d_static_monsters_keep_the_native_weighted_sprite", "[fp3d][monster_sprite_variant]" )
{
    const SDL_Renderer_Ptr renderer;
    auto set = std::make_shared<tileset>();
    tile_type zombie;
    zombie.fg.add( { 900 }, 2 );
    zombie.fg.add( { 901 }, 1 );
    zombie.bg.add( { 910 }, 1 );
    zombie.bg.add( { 911 }, 2 );
    const tile_type &art = set->create_tile_type( "mon_zombie", std::move( zombie ) );
    fp3d_materials::set_tileset( set, renderer );
    on_out_of_scope cleanup( []() {
        fp3d_materials::release();
    } );
    fp3d_snapshot::sprite actor;
    actor.id = "mon_zombie";
    actor.monster_sprite_roll = 0u;
    CHECK( fp3d_materials::choose_sprites_at( art, *actor.monster_sprite_roll ).foreground == 900 );
    const std::string first = fp3d_materials::sprite_key( actor );
    actor.position = tripoint_abs_ms( 10, 20, 0 );
    actor.mirrored = true;
    CHECK( fp3d_materials::sprite_key( actor ) == first );
    actor.monster_sprite_roll = 1u;
    const std::string second = fp3d_materials::sprite_key( actor );
    CHECK( second != first ); // Same foreground, different background.
    actor.monster_sprite_roll = 2u;
    CHECK( fp3d_materials::choose_sprites_at( art, *actor.monster_sprite_roll ).foreground == 901 );
    const std::string third = fp3d_materials::sprite_key( actor );
    CHECK( third != second );
    actor.monster_sprite_roll = 5u;
    CHECK( fp3d_materials::sprite_key( actor ) == third );
}

TEST_CASE( "fp3d_sprite_animation_follows_native_frame_weights", "[fp3d][materials][animation]" )
{
    // The 2D renderer reads a tile's fg list with a tick counter, and each
    // frame's weight is how many 17 ms ticks it stays visible. The 3D atlas
    // must reproduce that mapping exactly instead of freezing one frame.
    tile_type animated;
    animated.animated = true;
    animated.fg.add( { 900 }, 2 );
    animated.fg.add( { 901 }, 3 );
    animated.fg.add( { 902 }, 1 );
    // Six ticks per loop: 0-1 -> 900, 2-4 -> 901, 5 -> 902, then it wraps.
    CHECK( fp3d_materials::choose_sprites_at( animated, 0 ).foreground == 900 );
    CHECK( fp3d_materials::choose_sprites_at( animated, 1 ).foreground == 900 );
    CHECK( fp3d_materials::choose_sprites_at( animated, 2 ).foreground == 901 );
    CHECK( fp3d_materials::choose_sprites_at( animated, 4 ).foreground == 901 );
    CHECK( fp3d_materials::choose_sprites_at( animated, 5 ).foreground == 902 );
    CHECK( fp3d_materials::choose_sprites_at( animated, 6 ).foreground == 900 );
    CHECK( fp3d_materials::choose_sprites_at( animated, 605 ).foreground == 902 );

    // A static tile keeps the stable per-ID pick the 3D view already used, so
    // packs without frame art are unchanged.
    tile_type plain;
    plain.fg.add( { 910 }, 1 );
    plain.fg.add( { 911 }, 1 );
    const fp3d_materials::sprite_choice stable = fp3d_materials::choose_sprites( plain, "mon_example" );
    CHECK( fp3d_materials::choose_sprites( plain, "mon_example" ).foreground == stable.foreground );
    // Ticks beyond the tile's own weight wrap inside the same list.
    CHECK( fp3d_materials::choose_sprites_at( plain, 0 ).foreground ==
           fp3d_materials::choose_sprites_at( plain, 2 ).foreground );
}
TEST_CASE( "fp3d_npc_body_size_ignores_wide_equipment_canvas", "[fp3d][materials][nogame]" )
{
    using namespace fp3d_materials;
    const std::string id = "fp3d_npc_size_fixture";
    const cata_path root( cata_path::root_path::user, id );
    const auto path = root.get_unrelative_path();
    REQUIRE( std::filesystem::create_directory( path ) );
    on_out_of_scope remove_fixture( [&] {
        TILESETS.erase( id );
        for( const char *file : { "tileset.txt", "tile_config.json", "body.bmp", "gear.bmp", "arc.bmp",
                                  "shadow.bmp", "baked.bmp" } ) {
            std::filesystem::remove( path / file );
        }
        std::filesystem::remove( path );
    } );
    std::ofstream( path / "tileset.txt" ) << "JSON: tile_config.json\nTILESET: body.bmp\n";
    std::ofstream( path / "tile_config.json" ) << R"json({
      "tile_info": [{"width": 32, "height": 32, "iso": false, "pixelscale": 1}],
      "tiles-new": [
        {"file": "body.bmp", "tiles": [{"id": ["npc_male", "unknown_terrain", "mon_fp3d_small"], "fg": 0}]},
        {"file": "gear.bmp", "sprite_width": 64, "sprite_height": 64,
         "sprite_offset_x": -12, "sprite_offset_y": -32,
         "tiles": [{"id": "overlay_wielded_fp3d_test", "fg": 1}]},
        {"file": "arc.bmp", "sprite_width": 64, "sprite_height": 64,
         "sprite_offset_x": -16, "sprite_offset_y": -32,
         "tiles": [{"id": ["mon_zombie_electric", "mon_zombie_static", "mon_skeleton_electric",
                           "mon_zombie_plated", "mon_zombie_hulk", "mon_bear",
                           "mon_zombie_brute_shocker", "mon_zombie_nullfield"], "fg": 2},
                   {"id": "mon_fp3d_arcs", "animated": true,
                    "fg": [{"weight": 2, "sprite": 2}, {"weight": 1, "sprite": 1}]}]},
        {"file": "shadow.bmp", "tiles": [
          {"id": ["mon_fp3d_shadow", "mon_mi_go", "fp3d_shadow_item"], "fg": 0, "bg": 3}
        ]},
        {"file": "baked.bmp", "tiles": [{"id": "mon_fp3d_baked", "fg": 4}]}
      ]
    })json";
    const auto write_sprite = [&]( int size, const SDL_Rect &rect, const char *file ) {
        SDL_Surface_Ptr pixels( SDL_CreateSurface( size, size, SDL_PIXELFORMAT_RGBA32 ) );
        REQUIRE( pixels );
        REQUIRE( SDL_FillSurfaceRect( pixels.get(), nullptr, 0 ) );
        REQUIRE( SDL_FillSurfaceRect( pixels.get(), &rect, SDL_MapSurfaceRGBA( pixels.get(), 255, 255, 255, 255 ) ) );
        REQUIRE( SDL_SaveBMP( pixels.get(), ( path / file ).string().c_str() ) );
    };
    write_sprite( 32, { 9, 4, 14, 26 }, "body.bmp" );
    write_sprite( 64, { 49, 2, 4, 45 }, "gear.bmp" );
    write_sprite( 64, { 25, 32, 14, 32 }, "arc.bmp" );
    SDL_Surface_Ptr shadow( SDL_CreateSurface( 32, 32, SDL_PIXELFORMAT_RGBA32 ) );
    REQUIRE( shadow );
    const SDL_Rect footprint{ 1, 25, 30, 5 };
    REQUIRE( SDL_FillSurfaceRect( shadow.get(), nullptr, 0 ) );
    REQUIRE( SDL_FillSurfaceRect( shadow.get(), &footprint,
                                 SDL_MapSurfaceRGBA( shadow.get(), 0, 0, 0, 115 ) ) );
    REQUIRE( SDL_SaveBMP( shadow.get(), ( path / "shadow.bmp" ).string().c_str() ) );
    const SDL_Rect torso{ 9, 4, 14, 26 };
    REQUIRE( SDL_FillSurfaceRect( shadow.get(), &torso,
                                 SDL_MapSurfaceRGBA( shadow.get(), 0, 0, 0, 255 ) ) );
    REQUIRE( SDL_SaveBMP( shadow.get(), ( path / "baked.bmp" ).string().c_str() ) );
    SDL_Surface_Ptr screen( SDL_CreateSurface( 128, 128, SDL_PIXELFORMAT_RGBA32 ) );
    REQUIRE( screen );
    SDL_Renderer_Ptr renderer( SDL_CreateSoftwareRenderer( screen.get() ) );
    REQUIRE( renderer );
    TILESETS.emplace( id, root );
    tileset_cache cache;
    GeometryRenderer_Ptr geometry = std::make_unique<DefaultGeometryRenderer>();
    restore_on_out_of_scope restore_tiles( tilecontext );
    tilecontext = std::make_shared<cata_tiles>( renderer, geometry, cache );
    const auto set = cache.load_tileset( id, renderer, false, false, false, true );
    REQUIRE( set );
    set_tileset( set, renderer );
    on_out_of_scope release_atlas( [] { release(); } );

    fp3d_snapshot::sprite plain;
    plain.id = "npc_male";
    plain.kind = fp3d_snapshot::sprite_kind::character;
    auto equipped = plain;
    equipped.overlays.emplace_back( "wielded_fp3d_test", "" );
    fp3d_snapshot::scene_snapshot scene;
    scene.sprites = { plain, equipped };
    prepare( scene );

    const auto projected_body = []( const fp3d_snapshot::sprite &image ) {
        sprite_quad quad;
        const auto *alpha = sprite_alpha( image, 0, &quad );
        REQUIRE( alpha );
        const int x = static_cast<int>( -quad.left / ( quad.right - quad.left ) * alpha->width );
        int head = -1, feet = -1;
        for( int y = 0; y < alpha->height; ++y ) {
            if( alpha->opaque( x, y ) ) {
                if( head < 0 ) {
                    head = y;
                }
                feet = y + 1;
            }
        }
        REQUIRE( feet > head );
        const float step = ( quad.top - quad.bottom ) / alpha->height;
        return std::pair{ quad.top - head * step, quad.top - feet * step };
    };
    const auto body = projected_body( plain );
    const auto armed = projected_body( equipped );
    CHECK( armed.first == Approx( body.first ).margin( .06f ) );
    CHECK( armed.second == Approx( body.second ).margin( .06f ) );
    CHECK( armed.second == Approx( 0.f ).margin( .06f ) );
    const auto uv = sprite_frame_uv( equipped, 0, 0 );
    const auto facing = sprite_billboard( equipped, uv );
    equipped.mirrored = true;
    const auto mirrored = sprite_billboard( equipped, uv );
    CHECK( mirrored.left == -facing.right );
    CHECK( mirrored.right == -facing.left );

    for( const char *type : { "mon_zombie_electric", "mon_zombie_static", "mon_skeleton_electric",
                              "mon_zombie_plated", "mon_zombie_hulk", "mon_bear",
                              "mon_zombie_brute_shocker", "mon_zombie_nullfield" } ) {
        CAPTURE( type );
        fp3d_snapshot::sprite zombie;
        zombie.kind = fp3d_snapshot::sprite_kind::monster;
        zombie.id = type;
        scene.sprites = { zombie };
        prepare( scene );
        const auto shocker = projected_body( zombie );
        CHECK( shocker.first == Approx( body.first ).margin( .06f ) );
        CHECK( shocker.second == Approx( 0.f ).margin( .06f ) );
    }

    fp3d_snapshot::sprite monster;
    monster.kind = fp3d_snapshot::sprite_kind::monster;
    monster.id = "mon_fp3d_small";
    scene.sprites = { monster };
    prepare( scene );
    CHECK( projected_body( monster ).first < body.first * .94f );

    SECTION( "Only monster footprints disappear from the atlas and picking mask" ) {
        fp3d_models::active.store( fp3d_models::pack::undead );
        const auto *clean = sprite_alpha( monster, 0 );
        REQUIRE( clean );
        const auto original = clean->pixels;
        monster.id = "mon_fp3d_shadow";
        auto item = monster;
        item.id = "fp3d_shadow_item";
        item.kind = fp3d_snapshot::sprite_kind::item;
        auto fitted = monster;
        fitted.id = "mon_mi_go";
        auto baked = monster;
        baked.id = "mon_fp3d_baked";
        scene.sprites = { monster, item, fitted, baked };
        prepare( scene );
        const auto *body_mask = sprite_alpha( monster, 0 );
        const auto *item_mask = sprite_alpha( item, 0 );
        REQUIRE( body_mask );
        REQUIRE( item_mask );
        CHECK( ( body_mask->pixels == original ) );
        CHECK( item_mask->opaque( 8, 52 ) );
        const auto *baked_mask = sprite_alpha( baked, 0 );
        REQUIRE( baked_mask );
        CHECK_FALSE( baked_mask->opaque( 8, 52 ) );
        CHECK( baked_mask->opaque( 32, 52 ) );
        const auto quad = sprite_billboard( fitted, sprite_frame_uv( fitted, 0, 0 ) );
        CHECK( quad.right - quad.left < .65f * ( quad.top - quad.bottom ) );
    }

    monster.id = "mon_fp3d_arcs";
    scene.sprites = { monster };
    prepare( scene );
    const auto frames = sprite_animation_gpu( monster );
    REQUIRE( frames.size() == 2 );
    REQUIRE( frames[0].uv );
    REQUIRE( frames[1].uv );
    const auto a = sprite_billboard( monster, frames[0].uv );
    const auto b = sprite_billboard( monster, frames[1].uv );
    CHECK( a.left == Approx( b.left ).margin( .001f ) );
    CHECK( a.right == Approx( b.right ).margin( .001f ) );
    CHECK( a.top == Approx( b.top ).margin( .001f ) );
    CHECK( a.bottom == Approx( b.bottom ).margin( .001f ) );
}

TEST_CASE( "fp3d_sprite_animation_keeps_every_native_frame_in_the_atlas",
           "[fp3d][materials][animation]" )
{
    SDL_Surface_Ptr surface( CreateSurfaceWithFormat( 0, 128, 128, 32,
                             SDL_PIXELFORMAT_RGBA8888 ) );
    REQUIRE( surface );
    SDL_Renderer_Ptr renderer( SDL_CreateSoftwareRenderer( surface.get() ) );
    REQUIRE( renderer );
    auto set = std::make_shared<tileset>();
    // A tileset tile that really declares idle animation: two frames of 2 and 3
    // ticks. Frame art cannot exist without loaded images, but the frame slots,
    // their keys and their 17 ms tick order are all real.
    tile_type animated;
    animated.animated = true;
    animated.fg.add( { 0 }, 2 );
    animated.fg.add( { 1 }, 3 );
    set->create_tile_type( "mon_fp3d_animated", std::move( animated ) );
    set->create_tile_type( "mon_fp3d_static", tile_type{} );
    fp3d_materials::set_tileset( set, renderer );
    on_out_of_scope cleanup( []() {
        fp3d_materials::release();
    } );

    fp3d_snapshot::sprite actor;
    actor.kind = fp3d_snapshot::sprite_kind::monster;
    actor.id = "mon_fp3d_animated";
    actor.height = 1.8f;
    fp3d_snapshot::scene_snapshot scene;
    scene.sprites.push_back( actor );
    fp3d_materials::prepare( scene );

    const auto frames = fp3d_materials::sprite_animation_gpu( actor );
    REQUIRE( frames.size() == 2 );
    REQUIRE( frames[0].uv );
    REQUIRE( frames[1].uv );
    CHECK( frames[0].ticks == 2 );
    CHECK( frames[1].ticks == 3 );
    // Distinct atlas slots, so switching frames never re-uploads a texture.
    CHECK( ( frames[0].uv->left != frames[1].uv->left ||
             frames[0].uv->top != frames[1].uv->top ) );

    // 5 ticks per loop, 17 ms each: the visible frame follows the wall clock,
    // never the render frame rate.
    const auto same = []( const fp3d_materials::uv_rect & left,
    const fp3d_materials::uv_rect & right ) {
        return left.left == right.left && left.top == right.top &&
               left.right == right.right && left.bottom == right.bottom;
    };
    const auto at = [&]( std::int64_t ms, unsigned phase = 0 ) {
        return fp3d_materials::sprite_frame_uv( actor, ms, phase );
    };
    REQUIRE( at( 0 ) );
    CHECK( same( *at( 0 ), *frames[0].uv ) );
    CHECK( same( *at( 17 ), *frames[0].uv ) );        // tick 1
    CHECK( same( *at( 34 ), *frames[1].uv ) );        // tick 2
    CHECK( same( *at( 68 ), *frames[1].uv ) );        // tick 4
    CHECK( same( *at( 85 ), *frames[0].uv ) );        // wrapped to tick 0
    // A different phase desynchronises equal actors on other tiles.
    CHECK( same( *at( 0, 2 ), *frames[1].uv ) );

    // A static actor keeps its single, existing slot.
    actor.id = "mon_fp3d_static";
    fp3d_snapshot::scene_snapshot plain;
    plain.sprites.push_back( actor );
    fp3d_materials::prepare( plain );
    const auto single = fp3d_materials::sprite_animation_gpu( actor );
    REQUIRE( single.size() == 1 );
    REQUIRE( single.front().uv );
    CHECK( same( *at( 17000, 5 ), *single.front().uv ) );
}

TEST_CASE( "fp3d_sprite_atlas_growth_preserves_terrain_epoch",
           "[fp3d][materials][atlas_terrain_epoch]" )
{
    SDL_Surface_Ptr surface( CreateSurfaceWithFormat( 0, 128, 128, 32, SDL_PIXELFORMAT_RGBA8888 ) );
    REQUIRE( surface );
    SDL_Renderer_Ptr renderer( SDL_CreateSoftwareRenderer( surface.get() ) );
    REQUIRE( renderer );
    auto set = std::make_shared<tileset>();
    tile_type animated;
    animated.animated = true;
    animated.fg.add( { 0 }, 2 );
    animated.fg.add( { 1 }, 3 );
    set->create_tile_type( "mon_fp3d_animated", std::move( animated ) );
    set->create_tile_type( "mon_fp3d_static", tile_type{} );
    set->create_tile_type( "t_dirt", tile_type{} );
    set->create_tile_type( "t_floor", tile_type{} );
    fp3d_materials::set_tileset( set, renderer );
    on_out_of_scope cleanup( []() { fp3d_materials::release(); } );
    fp3d_snapshot::scene_snapshot scene;
    scene.cells.emplace_back().terrain = "t_dirt";
    fp3d_materials::prepare( scene );
    const auto dirt = fp3d_materials::lookup_gpu( fp3d_materials::terrain_key( scene.cells.front() ) );
    REQUIRE( dirt );
    const auto terrain_count = fp3d_materials::terrain_atlas_slot_count();
    const auto initial_slots = fp3d_materials::atlas_slot_count();
    const auto revision = fp3d_materials::revision();

    auto &actor = scene.sprites.emplace_back();
    actor.kind = fp3d_snapshot::sprite_kind::monster;
    actor.id = "mon_fp3d_animated";
    actor.height = 1.8f;
    fp3d_materials::prepare( scene );
    CHECK( fp3d_materials::sprite_animation_gpu( actor ).size() == 2 );
    CHECK( fp3d_materials::atlas_slot_count() == initial_slots + 3 );
    CHECK( fp3d_materials::terrain_atlas_slot_count() == terrain_count );

    actor.id = "mon_fp3d_static";
    fp3d_materials::prepare( scene );
    CHECK( fp3d_materials::atlas_slot_count() == initial_slots + 4 );
    CHECK( fp3d_materials::terrain_atlas_slot_count() == terrain_count );
    CHECK( fp3d_materials::revision() == revision );
    const auto after = fp3d_materials::lookup_gpu( fp3d_materials::terrain_key( scene.cells.front() ) );
    REQUIRE( after );
    CHECK( std::tie( dirt->left, dirt->top, dirt->right, dirt->bottom ) ==
           std::tie( after->left, after->top, after->right, after->bottom ) );

    scene.cells.emplace_back().terrain = "t_floor";
    fp3d_materials::prepare( scene );
    CHECK( fp3d_materials::terrain_atlas_slot_count() > terrain_count );
    CHECK( fp3d_materials::revision() == revision );
    fp3d_materials::set_tileset( set, renderer );
    CHECK( fp3d_materials::revision() != revision );
    CHECK( fp3d_materials::terrain_atlas_slot_count() == 0 );
}

#endif
