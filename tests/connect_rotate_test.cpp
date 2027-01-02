#if (defined(TILES))

#include <bitset>
#include <map>
#include <string>

#include "avatar.h"
#include "cata_catch.h"
#include "cata_tiles.h"
#include "coordinates.h"
#include "enums.h"
#include "map.h"
#include "map_helpers.h"
#include "mapdata.h"
#include "player_helpers.h"
#include "point.h"
#include "type_id.h"

#if defined(ENABLE_FP3D)
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <set>
#include <utility>
#include <vector>
#include "cached_options.h"
#include "cata_path.h"
#include "cata_scope_helpers.h"
#include "fp3d_peer_pixels.h"
#include "fp3d_snapshot.h"
#include "imgui/imgui_impl_sdlrenderer3.h"
#include "lightmap.h"
#include "item.h"
#include "monster.h"
#include "mutation.h"
#include "npc.h"
#include "options_helpers.h"
#include "output.h"
#include "sdltiles.h"
#include "tile_variation.h"
#endif

static const ter_str_id ter_t_floor( "t_floor" );
static const ter_str_id ter_t_pavement( "t_pavement" );
static const ter_str_id ter_t_wall( "t_wall" );

class cata_tiles_test_helper
{
    public:
#if defined(ENABLE_FP3D)
        static void draw_plant( cata_tiles &tiles, const fp3d_vegetation::wind &wind,
                                const tripoint_bub_ms &pos, point screen, const std::string &id, TILE_CATEGORY layer ) {
            tiles.o = pos.raw().xy();
            tiles.op = screen;
            tiles.plant_wind = wind;
            tiles.draw_from_id_string( id, layer, "", pos, 0, 0, lit_level::LIT, false );
        }

        static void draw_zombie( cata_tiles &tiles, const monster &body, bool hit ) {
            const tripoint_bub_ms pos( 64, 64, 0 );
            tiles.o = pos.raw().xy();
            tiles.op = point( 32, 48 );
            if( hit ) {
                tiles.init_draw_hit( pos, "mon_zombie", tile_variation::monster_seed( body ) );
            }
            tiles.drawing_monster = hit ? nullptr : &body;
            // Compare the body underneath the hit effect, before the flash is drawn.
            const auto category = hit ? TILE_CATEGORY::HIT_ENTITY : TILE_CATEGORY::MONSTER;
            REQUIRE( tiles.draw_from_id_string( "mon_zombie", category, "", pos, 0, 0,
                                               lit_level::LIT, false ) );
            tiles.drawing_monster = nullptr;
            tiles.void_hit();
        }

        static bool draw_walker( cata_tiles &tiles, Character &who, point screen, uint64_t now ) {
            const auto pos = who.pos_bub();
            tiles.o = pos.raw().xy();
            tiles.op = screen;
            tiles.animate_sprite_steps = true;
            tiles.sprite_walk_frame = now;
            tiles.sprite_walk_frame_active = false;
            int height = 0;
            REQUIRE( tiles.draw_critter_sprite( pos, lit_level::LIT, height, {}, &who, true ) );
            return tiles.sprite_walk_frame_active;
        }

        static auto overlapping_sprites( const point &pixel ) {
            const tripoint_abs_ms back( 3, 5, 0 );
            const tripoint_abs_ms front( 3, 6, 0 );
            texture face( nullptr, SDL_Rect{ 0, 0, 2, 1 } );
            auto alpha = std::make_shared<sprite_alpha_mask>();
            alpha->width = 2;
            alpha->height = 1;
            alpha->pixels = { true, false };
            face.set_alpha( alpha );
            const SDL_FRect rect{ 0, 0, 16, 16 };
            const cata_tiles::monster_sprite_hit layer{ front, nullptr, face, rect, 0,
                    SDL_FLIP_HORIZONTAL, 22, 4.f };
            return cata_tiles::collect_sprite_hits( {
                { back, nullptr, texture(), rect, 0, SDL_FLIP_NONE, 11 },
                layer, layer
            }, pixel );
        }
#endif
        static void get_connect_values( const tripoint &p, int &subtile, int &rotation,
                                        const std::bitset<NUM_TERCONN> &connect_group,
                                        const std::bitset<NUM_TERCONN> &rotate_to_group ) {
            cata_tiles::get_connect_values( tripoint_bub_ms( p ), subtile, rotation, connect_group,
                                            rotate_to_group, {} );
        }
};

#if defined(ENABLE_FP3D)
TEST_CASE( "2d_vegetation_bends_above_the_roots_in_sdl_and_guest_tiles", "[.][vegetation_tiles]" )
{
    using namespace fp3d_multiplayer;
    const override_option animate( "ANIMATIONS", "true" );
    const override_option sway( "FP3D_2D_VEGETATION", "true" );
    const char *udp = std::getenv( "CDDA_TEST_UDP_TILESET" );
    const char *folder = std::getenv( "CDDA_VEGETATION_PREVIEW" );
    const std::string pack = udp ? "UNDEAD_PEOPLE_BASE" : "UltimateCataclysm";
    restore_on_out_of_scope names( TILESETS );
    TILESETS.insert_or_assign( pack, udp ? cata_path( cata_path::root_path::unknown, udp ) :
                               PATH_INFO::gfxdir() / pack );
    constexpr int size = 48;
    constexpr int width = 6 * size;
    constexpr int height = 5 * size;
    REQUIRE( SDL_InitSubSystem( SDL_INIT_VIDEO ) );
    on_out_of_scope quit( [] { SDL_QuitSubSystem( SDL_INIT_VIDEO ); } );
    SDL_Window_Ptr window( SDL_CreateWindow( "Vegetation", width, height, SDL_WINDOW_HIDDEN ) );
    REQUIRE( window );
    SDL_Renderer_Ptr renderer( SDL_CreateRenderer( window.get(), "gpu" ) );
    REQUIRE( renderer );
    SDL_SetDefaultTextureScaleMode( renderer.get(), SDL_SCALEMODE_NEAREST );
    GeometryRenderer_Ptr geometry = std::make_unique<DefaultGeometryRenderer>();
    tileset_cache cache;
    restore_on_out_of_scope restore_tiles( tilecontext );
    tilecontext = std::make_shared<cata_tiles>( renderer, geometry, cache );
    cata_tiles &tiles = *tilecontext;
    tiles.load_tileset( pack, false, false, false );
    tiles.set_draw_scale( 24 );
    REQUIRE( tiles.get_tile_width() == size );
    ImGuiContext *previous = ImGui::GetCurrentContext();
    ImGui::CreateContext();
    on_out_of_scope destroy( [previous] {
        ImGui::DestroyContext();
        ImGui::SetCurrentContext( previous );
    } );
    ImGui::GetIO().IniFilename = nullptr;
    ImGui::GetIO().DisplaySize = { width, height };
    REQUIRE( ImGui_ImplSDLRenderer3_Init( renderer.get() ) );
    on_out_of_scope shutdown( [] { ImGui_ImplSDLRenderer3_Shutdown(); } );
    clear_avatar();
    clear_map();
    map &here = get_map();
    const tripoint_bub_ms origin( 60, 60, 0 );
    here.ter_set( origin + point( 1, 2 ), ter_str_id( "t_tree" ) );
    here.ter_set( origin + point( 4, 2 ), ter_str_id( "t_tree_pine" ) );
    here.ter_set( origin + point( 3, 3 ), ter_str_id( "t_shrub" ) );
    here.ter_set( origin + point( 0, 4 ), ter_str_id( "t_grass_tall" ) );
    here.furn_set( origin + point( 1, 4 ), furn_str_id( "f_dandelion" ).id() );
    here.furn_set( origin + point( 5, 4 ), furn_str_id( "f_cattails" ).id() );
    here.build_map_cache( 0, true );
    REQUIRE( here.is_outside( origin ) );
    for( const bool peer : { false, true } ) {
        SDL_Surface_Ptr calm;
        for( const int mph : { 0, 4, 48 } ) {
            CAPTURE( peer, mph, pack );
            fp3d_vegetation::wind wind;
            SDL_Surface_Ptr first;
            std::vector<float> initial_rows;
            int changed = 0;
            for( int frame = 0; frame <= ( folder ? 90 : 16 ); ++frame ) {
                wind.update( frame * 50, mph, true );
                REQUIRE( SDL_RenderClear( renderer.get() ) );
                ImGui_ImplSDLRenderer3_NewFrame();
                ImGui::NewFrame();
                auto &list = *ImGui::GetBackgroundDrawList();
                for( int y = 0; y < 5; ++y ) {
                    for( int x = 0; x < 6; ++x ) {
                        const auto p = origin + point( x, y );
                        const auto world = here.get_abs( p ).xy();
                        const point at( x * size, y * size );
                        peer_tile cell;
                        cell.first = here.ter( p ).id().str();
                        cell.second = here.has_furn( p ) ? here.furn( p ).id().str() : "";
                        cell.pixel_light = fp3d_pixel_effects::sample_light( here, here.get_cache_ref( 0 ), p );
                        const auto draw = [&]( bool furn ) {
                            const auto &id = furn ? cell.second : cell.first;
                            const auto layer = furn ? TILE_CATEGORY::FURNITURE : TILE_CATEGORY::TERRAIN;
                            if( peer ) {
                                tiles.draw_peer_tile( list, id, at.x, at.y, size, false, lit_level::LIT, false,
                                                      nullptr, layer, 0, 15, 0, -1, {}, nullptr,
                                                      peer_foliage( wind, cell, world, furn ) );
                            } else {
                                cata_tiles_test_helper::draw_plant( tiles, wind, p, at, id, layer );
                            }
                        };
                        draw( false );
                        if( !cell.second.empty() ) {
                            draw( true );
                        }
                    }
                }
                if( peer ) {
                    // The shared foliage mesh may move vertices only along screen X.
                    std::vector<float> rows;
                    for( const auto &vertex : list.VtxBuffer ) {
                        rows.push_back( vertex.pos.y );
                    }
                    if( frame == 0 ) {
                        REQUIRE_FALSE( rows.empty() );
                        initial_rows = rows;
                    } else {
                        REQUIRE( rows == initial_rows );
                    }
                }
                ImGui::Render();
                ImGui_ImplSDLRenderer3_RenderDrawData( ImGui::GetDrawData(), renderer.get() );
                SDL_Surface_Ptr pixels( SDL_RenderReadPixels( renderer.get(), nullptr ) );
                REQUIRE( pixels );
                if( !calm ) {
                    calm.reset( SDL_DuplicateSurface( pixels.get() ) );
                    REQUIRE( calm );
                }
                // Compare whole regions, including the exposed trunk above ground.
                const auto unchanged = [&]( const SDL_Surface &reference, int column, int y0, int y1 ) {
                    const int x = column * size * 4;
                    for( int y = y0; y < y1; ++y ) {
                        const auto *a = static_cast<const Uint8 *>( reference.pixels ) + reference.pitch * y + x;
                        const auto *b = static_cast<const Uint8 *>( pixels->pixels ) + pixels->pitch * y + x;
                        if( !std::equal( a, a + size * 4, b ) ) {
                            return false;
                        }
                    }
                    return true;
                };
                CAPTURE( frame );
                REQUIRE( unchanged( *calm, 2, 4 * size, height ) ); // Short grass.
                REQUIRE( unchanged( *calm, 0, 4 * size, height ) ); // Below the tall grass tips.
                REQUIRE( unchanged( *calm, 1, 7 * size / 4, 3 * size ) ); // Deciduous tree.
                REQUIRE( unchanged( *calm, 4, 7 * size / 4, 3 * size ) ); // Pine.
                if( folder ) {
                    const auto name = std::string( peer ? "guest-" : "local-" ) +
                                      std::to_string( mph ) + "-" + std::to_string( frame ) + ".bmp";
                    REQUIRE( SDL_SaveBMP( pixels.get(), ( std::filesystem::u8path( folder ) / name ).string().c_str() ) );
                }
                if( !first ) {
                    first = std::move( pixels );
                    continue;
                }
                changed += !unchanged( *first, 1, size / 2, 3 * size / 2 );
            }
            CHECK( ( changed > 0 ) == ( mph > 0 ) );
        }
    }

    // The ordinary map draw must keep animating even while standing still.
    set_time_to_day();
    auto &you = get_avatar();
    you.setpos( here, origin + point( 2, 2 ) );
    fp3d_snapshot::prepare_view( you, here );
    restore_on_out_of_scope restore_x( POSX );
    restore_on_out_of_scope restore_y( POSY );
    restore_on_out_of_scope restore_speed( get_weather().windspeed );
    POSX = 2;
    POSY = 2;
    const auto redraws = [&]( int mph ) {
        get_weather().windspeed = mph;
        std::multimap<point, formatted_text> strings;
        color_block_overlay_container blocks;
        tiles.draw( point::zero, you.pos_bub(), width, height, strings, blocks );
        return tiles.sprite_walk_redraw_due( SDL_GetTicks() + 100 );
    };
    CHECK_FALSE( redraws( 0 ) );
    CHECK( redraws( 24 ) );
    here.ter_set( origin + point( 1, 2 ), ter_str_id( "t_grass" ) );
    here.ter_set( origin + point( 4, 2 ), ter_str_id( "t_grass" ) );
    here.ter_set( origin + point( 3, 3 ), ter_str_id( "t_grass" ) );
    here.ter_set( origin + point( 0, 4 ), ter_str_id( "t_grass" ) );
    here.furn_set( origin + point( 1, 4 ), furn_str_id::NULL_ID() );
    here.furn_set( origin + point( 5, 4 ), furn_str_id::NULL_ID() );
    fp3d_snapshot::prepare_view( you, here );
    CHECK_FALSE( redraws( 48 ) );
    here.ter_set( origin + point( 1, 2 ), ter_str_id( "t_tree" ) );
    fp3d_snapshot::prepare_view( you, here );
    CHECK( redraws( 24 ) );
    const override_option off( "FP3D_2D_VEGETATION", "false" );
    CHECK_FALSE( redraws( 24 ) );
}

TEST_CASE( "realtime_sprite_walk_lands_on_original_outfit_in_both_renderers", "[.][sprite_walk_pixels]" )
{
    using namespace fp3d_multiplayer;
    const char *udp = std::getenv( "CDDA_TEST_UDP_TILESET" );
    const char *folder = std::getenv( "CDDA_WALK_PREVIEW" );
    const bool player_runs = GENERATE( false, true );
    const bool take_turns = GENERATE( false, true );
    const std::string pack = udp ? "UNDEAD_PEOPLE_BASE" : "UltimateCataclysm";
    restore_on_out_of_scope names( TILESETS );
    TILESETS.insert_or_assign( pack, udp ? cata_path( cata_path::root_path::unknown, udp ) :
                               PATH_INFO::gfxdir() / pack );
    constexpr int size = 128;
    constexpr int width = 448;
    constexpr int height = 216;
    REQUIRE( SDL_InitSubSystem( SDL_INIT_VIDEO ) );
    on_out_of_scope quit( [] { SDL_QuitSubSystem( SDL_INIT_VIDEO ); } );
    SDL_Window_Ptr window( SDL_CreateWindow( "Sprite walk", width, height, SDL_WINDOW_HIDDEN ) );
    REQUIRE( window );
    SDL_Renderer_Ptr renderer( SDL_CreateRenderer( window.get(), "gpu" ) );
    REQUIRE( renderer );
    SDL_SetDefaultTextureScaleMode( renderer.get(), SDL_SCALEMODE_NEAREST );
    GeometryRenderer_Ptr geometry = std::make_unique<DefaultGeometryRenderer>();
    tileset_cache cache;
    restore_on_out_of_scope restore_tiles( tilecontext );
    tilecontext = std::make_shared<cata_tiles>( renderer, geometry, cache );
    auto &tiles = *tilecontext;
    tiles.load_tileset( pack, false, false, false );
    tiles.set_draw_scale( 64 );
    REQUIRE( tiles.get_tile_width() == size );
    ImGuiContext *previous = ImGui::GetCurrentContext();
    ImGui::CreateContext();
    on_out_of_scope destroy( [previous] {
        ImGui::DestroyContext();
        ImGui::SetCurrentContext( previous );
    } );
    ImGui::GetIO().IniFilename = nullptr;
    ImGui::GetIO().DisplaySize = { width, height };
    REQUIRE( ImGui_ImplSDLRenderer3_Init( renderer.get() ) );
    on_out_of_scope shutdown( [] { ImGui_ImplSDLRenderer3_Shutdown(); } );
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    auto &you = get_avatar();
    const auto old_id = you.realtime_entity_id();
    on_out_of_scope cleanup( [&] {
        you.set_realtime_entity_id( old_id );
        you.set_realtime_tile_position( .5, .5 );
        clear_npcs();
        clear_avatar();
    } );
    restore_on_out_of_scope icons( show_creature_overlay_icons );
    show_creature_overlay_icons = false;
    const override_option shadows( "FP3D_2D_LIGHTING", "true" );
    you.setpos( get_map(), tripoint_bub_ms( 65, 65, 0 ) );
    avatar guest;
    if( take_turns ) {
        guest.set_body();
        guest.normalize();
        guest.setID( character_id( 85196 ) );
        guest.setpos( get_map(), tripoint_bub_ms( 66, 65, 0 ) );
    }
    Character &other = take_turns ? static_cast<Character &>( guest ) :
                       static_cast<Character &>( spawn_npc( point_bub_ms( 66, 65 ), "test_talker" ) );
    const std::array<Character *, 2> actors{ &you, &other };
    for( Character *who : actors ) {
        const bool player = who == &you;
        who->set_realtime_entity_id( player ? 11 : 12 );
        const bool running = player == player_runs;
        who->set_movement_mode( move_mode_id( running ? "run" : "walk" ) );
        REQUIRE( who->is_running() == running );
        who->male = !player;
        who->facing = player ? FacingDirection::RIGHT : FacingDirection::LEFT;
        who->clear_worn();
        const trait_id hair( player ? "hair_long" : "hair_short" );
        who->set_mutation( hair, hair->variant( player ? "black" : "red" ) );
        for( const char *id : { "jeans", "sneakers", player ? "jacket_jean" : "jacket_army", "backpack" } ) {
            REQUIRE( who->wear_item( item( itype_id( id ) ), false ) );
        }
    }
    you.set_wielded_item( item( itype_id( "bat" ) ) );
    // A randomly generated long gun can cover the shadow probe on the left.
    other.set_wielded_item( item( itype_id( "crowbar" ) ) );
    fp3d_snapshot::prepare_view( you, get_map() );
    for( const bool peer : { false, true } ) {
        fp3d_sprite_walk::tracker steps;
        SDL_Surface_Ptr idle;
        for( int frame = -1; frame <= ( take_turns ? 56 : 28 ); ++frame ) {
            CAPTURE( pack, peer, player_runs, take_turns, frame );
            const uint64_t now = 1000 + frame * 16;
            SDL_SetRenderDrawColor( renderer.get(), 51, 63, 73, 255 );
            REQUIRE( SDL_RenderClear( renderer.get() ) );
            ImGui_ImplSDLRenderer3_NewFrame();
            ImGui::NewFrame();
            auto &list = *ImGui::GetBackgroundDrawList();
            steps.begin_frame();
            for( Character *who : actors ) {
                const int local_frame = frame - ( take_turns && who != &you ? 28 : 0 );
                const int travel = std::clamp( local_frame + 1, 0, 28 );
                const int dx = who == &you ? travel : -travel;
                const point at( who == &you ? 48 : 272, 48 );
                // Alternate reliable and rounded fast coordinates even for the idle teammate.
                const double noise = take_turns && peer && ( frame + 1 ) / 3 % 2 == 0 ? .00048 : 0.;
                who->set_realtime_tile_position( .5 + double( dx ) / size + noise, .5 - noise );
                const bool moving = local_frame >= 0 && local_frame < 28;
                if( !peer ) {
                    // Track the feet, cancelling only the sub-tile translation.
                    CHECK( cata_tiles_test_helper::draw_walker( tiles, *who, at - point( dx, 0 ), now ) == moving );
                } else {
                    peer_pose pose;
                    pose.id = who->realtime_entity_id();
                    pose.flags = peer_pose::posture( *who, get_map() );
                    pose.left = who->facing == FacingDirection::LEFT;
                    pose.outfit = player_outfit::capture( *who );
                    const auto &pos = who->realtime_tile_position();
                    const auto step = steps.realtime( pose.id, pos[0], pos[1], 0, now,
                                                      peer_pose::walking_gait( pose.flags ) );
                    CHECK( step.active == moving );
                    for( const auto &r : fp3d_pixel_effects::shadow_strips( at, size, size ) ) {
                        list.AddRectFilled( { r.x, r.y }, { r.x + r.w, r.y + r.h }, IM_COL32( 5, 6, 19, 100 ) );
                    }
                    draw_peer_outfit( list, pose, { float( at.x ), float( at.y ) }, size, lit_level::LIT,
                                      false, { -1, -1 }, step );
                }
            }
            ImGui::Render();
            ImGui_ImplSDLRenderer3_RenderDrawData( ImGui::GetDrawData(), renderer.get() );
            SDL_Surface_Ptr pixels( SDL_RenderReadPixels( renderer.get(), nullptr ) );
            REQUIRE( pixels );
            if( folder ) {
                const auto name = std::string( peer ? "guest-" : "local-" ) +
                                  ( take_turns ? "solo-" : "" ) +
                                  ( player_runs ? "run-walk-" : "walk-run-" ) + std::to_string( frame ) + ".bmp";
                REQUIRE( SDL_SaveBMP( pixels.get(), ( std::filesystem::u8path( folder ) / name ).string().c_str() ) );
            }
            if( !idle ) {
                idle = std::move( pixels );
            } else {
                const auto unchanged = [&]( int x, int y, int w, int h ) {
                    for( int row = y; row < y + h; ++row ) {
                        const auto a = static_cast<const Uint8 *>( idle->pixels ) + idle->pitch * row + x * 4;
                        const auto b = static_cast<const Uint8 *>( pixels->pixels ) + pixels->pitch * row + x * 4;
                        if( !std::equal( a, a + w * 4, b ) ) {
                            return false;
                        }
                    }
                    return true;
                };
                for( const int x : { 0, width / 2 } ) {
                    // At 16 ms per frame a runner lands twice per walking step.
                    const int landing = ( x == 0 ) == player_runs ? 7 : 14;
                    const bool stationary = take_turns && ( ( x == 0 ) != ( frame < 28 ) );
                    CHECK( unchanged( x, 0, width / 2, height ) == ( stationary || frame % landing == 0 ) );
                    // The exposed outer edge of the tileset shadow must not bob.
                    CHECK( unchanged( x + 54, 120, 12, 52 ) );
                    if( udp ) {
                        // A rotated atlas corner used to sample the adjacent sprite.
                        CHECK( unchanged( x + 160, 24, 22, 30 ) );
                    }
                }
            }
        }
    }
}

TEST_CASE( "realtime_2d_zombie_hit_keeps_the_drawn_variant", "[.][undead_zombie_variant]" )
{
    const char *path = std::getenv( "CATA_UNDEAD_TILESET_DIR" );
    REQUIRE( path );
    restore_on_out_of_scope restore( TILESETS );
    TILESETS["UNDEAD_PEOPLE_BASE"] = cata_path( cata_path::root_path::unknown,
                                    std::filesystem::u8path( path ) );
    SDL_Surface_Ptr surface( CreateSurfaceWithFormat( 0, 96, 96, 32, SDL_PIXELFORMAT_RGBA8888 ) );
    REQUIRE( surface );
    SDL_Renderer_Ptr renderer( SDL_CreateSoftwareRenderer( surface.get() ) );
    REQUIRE( renderer );
    GeometryRenderer_Ptr geometry = std::make_unique<DefaultGeometryRenderer>();
    tileset_cache cache;
    restore_on_out_of_scope restore_context( tilecontext );
    tilecontext = std::make_shared<cata_tiles>( renderer, geometry, cache );
    cata_tiles &tiles = *tilecontext;
    tiles.load_tileset( "UNDEAD_PEOPLE_BASE", false, false, false, true );
    monster body( mtype_id( "mon_zombie" ) );
    const auto pixels = [&]( bool hit ) {
        REQUIRE( SDL_RenderClear( renderer.get() ) );
        cata_tiles_test_helper::draw_zombie( tiles, body, hit );
        REQUIRE( SDL_FlushRenderer( renderer.get() ) );
        const auto *data = static_cast<const Uint8 *>( surface->pixels );
        return std::vector<Uint8>( data, data + surface->pitch * surface->h );
    };
    std::set<std::vector<Uint8>> seen;
    for( unsigned id = 1; id <= 512; ++id ) {
        CAPTURE( id );
        body.set_realtime_entity_id( id );
        const auto normal = pixels( false );
        const auto struck = pixels( true );
        REQUIRE( std::equal( normal.begin(), normal.end(), struck.begin() ) );
        seen.insert( normal );
    }
    CHECK( seen.size() == 35 );
}

TEST_CASE( "realtime_pixel_pick_respects_alpha_layer_order_and_walk_shear",
           "[fp3d][context_2d][realtime_native]" )
{
    const auto transparent = cata_tiles_test_helper::overlapping_sprites( point( 2, 2 ) );
    REQUIRE( transparent.size() == 1 );
    CHECK( transparent.front().second == 11 );
    const auto stack = cata_tiles_test_helper::overlapping_sprites( point( 10, 2 ) );
    REQUIRE( stack.size() == 2 );
    CHECK( stack.front().second == 22 );
    CHECK( stack.back().second == 11 );
    CHECK( stack.front().first != stack.back().first );
    const auto sheared = cata_tiles_test_helper::overlapping_sprites( point( 10, 15 ) );
    REQUIRE( sheared.size() == 1 );
    CHECK( sheared.front().second == 11 );
    const auto edge = cata_tiles_test_helper::overlapping_sprites( point( 18, 15 ) );
    REQUIRE( edge.size() == 1 );
    CHECK( edge.front().second == 22 );
    CHECK( cata_tiles_test_helper::overlapping_sprites( point( -2, 1 ) ).empty() );
}
#endif

TEST_CASE( "walls_should_be_unconnected_without_nearby_walls", "[multitile][connects]" )
{
    map &here = get_map();
    clear_map();
    clear_avatar();

    std::bitset<NUM_TERCONN> none;
    std::bitset<NUM_TERCONN> wall;
    wall.set( get_connect_group( "WALL" ).index );

    tripoint_bub_ms pos = get_avatar().pos_bub() + point::east + point::east;

    int subtile = 0;
    int rotation = 0;

    // Unconnected
    WHEN( "no connecting neighbours" ) {
        REQUIRE( here.ter_set( pos + point::east, ter_t_floor ) );
        REQUIRE( here.ter_set( pos + point::south, ter_t_floor ) );
        REQUIRE( here.ter_set( pos + point::west, ter_t_floor ) );
        REQUIRE( here.ter_set( pos + point::north, ter_t_floor ) );

        THEN( "the wall should be unconnected" ) {
            cata_tiles_test_helper::get_connect_values( pos.raw(), subtile, rotation,
                    wall, none );
            CHECK( subtile == unconnected );
            CHECK( rotation == 0 );
        }
    }
}
TEST_CASE( "walls_should_connect_to_walls_as_end_pieces", "[multitile][connects]" )
{
    map &here = get_map();
    clear_map();
    clear_avatar();

    std::bitset<NUM_TERCONN> none;
    std::bitset<NUM_TERCONN> wall;
    wall.set( get_connect_group( "WALL" ).index );

    tripoint_bub_ms pos = get_avatar().pos_bub() + point::east + point::east;

    int subtile = 0;
    int rotation = 0;

    // End pieces
    WHEN( "connecting neighbour south" ) {
        REQUIRE( here.ter_set( pos + point::south, ter_t_wall ) );
        REQUIRE( here.ter_set( pos + point::east, ter_t_floor ) );
        REQUIRE( here.ter_set( pos + point::north, ter_t_floor ) );
        REQUIRE( here.ter_set( pos + point::west, ter_t_floor ) );

        THEN( "the wall should be connected as end_piece N" ) {
            cata_tiles_test_helper::get_connect_values( pos.raw(), subtile, rotation,
                    wall, none );
            CHECK( subtile == end_piece );
            CHECK( rotation == 0 );
        }
    }
    WHEN( "connecting neighbour east" ) {
        REQUIRE( here.ter_set( pos + point::south, ter_t_floor ) );
        REQUIRE( here.ter_set( pos + point::east, ter_t_wall ) );
        REQUIRE( here.ter_set( pos + point::north, ter_t_floor ) );
        REQUIRE( here.ter_set( pos + point::west, ter_t_floor ) );

        THEN( "the wall should be connected as end_piece W" ) {
            cata_tiles_test_helper::get_connect_values( pos.raw(), subtile, rotation,
                    wall, none );
            CHECK( subtile == end_piece );
            CHECK( rotation == 1 );
        }
    }
    WHEN( "connecting neighbour north" ) {
        REQUIRE( here.ter_set( pos + point::south, ter_t_floor ) );
        REQUIRE( here.ter_set( pos + point::east, ter_t_floor ) );
        REQUIRE( here.ter_set( pos + point::north, ter_t_wall ) );
        REQUIRE( here.ter_set( pos + point::west, ter_t_floor ) );

        THEN( "the wall should be connected as end_piece S" ) {
            cata_tiles_test_helper::get_connect_values( pos.raw(), subtile, rotation,
                    wall, none );
            CHECK( subtile == end_piece );
            CHECK( rotation == 2 );
        }
    }
    WHEN( "connecting neighbour west" ) {
        REQUIRE( here.ter_set( pos + point::south, ter_t_floor ) );
        REQUIRE( here.ter_set( pos + point::east, ter_t_floor ) );
        REQUIRE( here.ter_set( pos + point::north, ter_t_floor ) );
        REQUIRE( here.ter_set( pos + point::west, ter_t_wall ) );

        THEN( "the wall should be connected as end_piece E" ) {
            cata_tiles_test_helper::get_connect_values( pos.raw(), subtile, rotation,
                    wall, none );
            CHECK( subtile == end_piece );
            CHECK( rotation == 3 );
        }
    }
}
TEST_CASE( "walls_should_connect_to_walls_as_corners", "[multitile][connects]" )
{
    map &here = get_map();
    clear_map();
    clear_avatar();

    std::bitset<NUM_TERCONN> none;
    std::bitset<NUM_TERCONN> wall;
    wall.set( get_connect_group( "WALL" ).index );

    tripoint_bub_ms pos = get_avatar().pos_bub() + point::east + point::east;

    int subtile = 0;
    int rotation = 0;

    // Corners
    WHEN( "connecting neighbour south and east" ) {
        REQUIRE( here.ter_set( pos + point::south, ter_t_wall ) );
        REQUIRE( here.ter_set( pos + point::east, ter_t_wall ) );
        REQUIRE( here.ter_set( pos + point::north, ter_t_floor ) );
        REQUIRE( here.ter_set( pos + point::west, ter_t_floor ) );

        THEN( "the wall should be connected as corner NW" ) {
            cata_tiles_test_helper::get_connect_values( pos.raw(), subtile, rotation,
                    wall, none );
            CHECK( subtile == corner );
            CHECK( rotation == 0 );
        }
    }
    WHEN( "connecting neighbour north and east" ) {
        REQUIRE( here.ter_set( pos + point::south, ter_t_floor ) );
        REQUIRE( here.ter_set( pos + point::east, ter_t_wall ) );
        REQUIRE( here.ter_set( pos + point::north, ter_t_wall ) );
        REQUIRE( here.ter_set( pos + point::west, ter_t_floor ) );

        THEN( "the wall should be connected as corner SW" ) {
            cata_tiles_test_helper::get_connect_values( pos.raw(), subtile, rotation,
                    wall, none );
            CHECK( subtile == corner );
            CHECK( rotation == 1 );
        }
    }
    WHEN( "connecting neighbour north and west" ) {
        REQUIRE( here.ter_set( pos + point::south, ter_t_floor ) );
        REQUIRE( here.ter_set( pos + point::east, ter_t_floor ) );
        REQUIRE( here.ter_set( pos + point::north, ter_t_wall ) );
        REQUIRE( here.ter_set( pos + point::west, ter_t_wall ) );

        THEN( "the wall should be connected as corner SE" ) {
            cata_tiles_test_helper::get_connect_values( pos.raw(), subtile, rotation,
                    wall, none );
            CHECK( subtile == corner );
            CHECK( rotation == 2 );
        }
    }
    WHEN( "connecting neighbour south and west" ) {
        REQUIRE( here.ter_set( pos + point::south, ter_t_wall ) );
        REQUIRE( here.ter_set( pos + point::east, ter_t_floor ) );
        REQUIRE( here.ter_set( pos + point::north, ter_t_floor ) );
        REQUIRE( here.ter_set( pos + point::west, ter_t_wall ) );

        THEN( "the wall should be connected as corner NE" ) {
            cata_tiles_test_helper::get_connect_values( pos.raw(), subtile, rotation,
                    wall, none );
            CHECK( subtile == corner );
            CHECK( rotation == 3 );
        }
    }
}
TEST_CASE( "walls_should_connect_to_walls_as_edges", "[multitile][connects]" )
{
    map &here = get_map();
    clear_map();
    clear_avatar();

    std::bitset<NUM_TERCONN> none;
    std::bitset<NUM_TERCONN> wall;
    wall.set( get_connect_group( "WALL" ).index );

    tripoint_bub_ms pos = get_avatar().pos_bub() + point::east + point::east;

    int subtile = 0;
    int rotation = 0;

    // Edges
    WHEN( "connecting neighbour north and south" ) {
        REQUIRE( here.ter_set( pos + point::south, ter_t_wall ) );
        REQUIRE( here.ter_set( pos + point::east, ter_t_floor ) );
        REQUIRE( here.ter_set( pos + point::north, ter_t_wall ) );
        REQUIRE( here.ter_set( pos + point::west, ter_t_floor ) );

        THEN( "the wall should be connected as edge NS" ) {
            cata_tiles_test_helper::get_connect_values( pos.raw(), subtile, rotation,
                    wall, none );
            CHECK( subtile == edge );
            CHECK( rotation == 0 );
        }
    }
    WHEN( "connecting neighbour east and west" ) {
        REQUIRE( here.ter_set( pos + point::south, ter_t_floor ) );
        REQUIRE( here.ter_set( pos + point::east, ter_t_wall ) );
        REQUIRE( here.ter_set( pos + point::north, ter_t_floor ) );
        REQUIRE( here.ter_set( pos + point::west, ter_t_wall ) );

        THEN( "the wall should be connected as edge EW" ) {
            cata_tiles_test_helper::get_connect_values( pos.raw(), subtile, rotation,
                    wall, none );
            CHECK( subtile == edge );
            CHECK( rotation == 1 );
        }
    }
}
TEST_CASE( "walls_should_connect_to_walls_as_t-connections_and_fully", "[multitile][connects]" )
{
    map &here = get_map();
    clear_map();
    clear_avatar();

    std::bitset<NUM_TERCONN> none;
    std::bitset<NUM_TERCONN> wall;
    wall.set( get_connect_group( "WALL" ).index );

    tripoint_bub_ms pos = get_avatar().pos_bub() + point::east + point::east;

    int subtile = 0;
    int rotation = 0;

    // T connections
    WHEN( "connecting neighbour all but north" ) {
        REQUIRE( here.ter_set( pos + point::south, ter_t_wall ) );
        REQUIRE( here.ter_set( pos + point::east, ter_t_wall ) );
        REQUIRE( here.ter_set( pos + point::north, ter_t_floor ) );
        REQUIRE( here.ter_set( pos + point::west, ter_t_wall ) );

        THEN( "the wall should be connected as t-connection N" ) {
            cata_tiles_test_helper::get_connect_values( pos.raw(), subtile, rotation,
                    wall, none );
            CHECK( subtile == t_connection );
            CHECK( rotation == 0 );
        }
    }
    WHEN( "connecting neighbour all but west" ) {
        REQUIRE( here.ter_set( pos + point::south, ter_t_wall ) );
        REQUIRE( here.ter_set( pos + point::east, ter_t_wall ) );
        REQUIRE( here.ter_set( pos + point::north, ter_t_wall ) );
        REQUIRE( here.ter_set( pos + point::west, ter_t_floor ) );

        THEN( "the wall should be connected as t-connection W" ) {
            cata_tiles_test_helper::get_connect_values( pos.raw(), subtile, rotation,
                    wall, none );
            CHECK( subtile == t_connection );
            CHECK( rotation == 1 );
        }
    }
    WHEN( "connecting neighbour all but south" ) {
        REQUIRE( here.ter_set( pos + point::south, ter_t_floor ) );
        REQUIRE( here.ter_set( pos + point::east, ter_t_wall ) );
        REQUIRE( here.ter_set( pos + point::north, ter_t_wall ) );
        REQUIRE( here.ter_set( pos + point::west, ter_t_wall ) );

        THEN( "the wall should be connected as t-connection S" ) {
            cata_tiles_test_helper::get_connect_values( pos.raw(), subtile, rotation,
                    wall, none );
            CHECK( subtile == t_connection );
            CHECK( rotation == 2 );
        }
    }
    WHEN( "connecting neighbour all but east" ) {
        REQUIRE( here.ter_set( pos + point::south, ter_t_wall ) );
        REQUIRE( here.ter_set( pos + point::east, ter_t_floor ) );
        REQUIRE( here.ter_set( pos + point::north, ter_t_wall ) );
        REQUIRE( here.ter_set( pos + point::west, ter_t_wall ) );

        THEN( "the wall should be connected as t-connection E" ) {
            cata_tiles_test_helper::get_connect_values( pos.raw(), subtile, rotation,
                    wall, none );
            CHECK( subtile == t_connection );
            CHECK( rotation == 3 );
        }
    }
    // All
    WHEN( "connecting neighbour all" ) {
        REQUIRE( here.ter_set( pos + point::south, ter_t_wall ) );
        REQUIRE( here.ter_set( pos + point::east, ter_t_wall ) );
        REQUIRE( here.ter_set( pos + point::north, ter_t_wall ) );
        REQUIRE( here.ter_set( pos + point::west, ter_t_wall ) );

        THEN( "the wall should be connected as center" ) {
            cata_tiles_test_helper::get_connect_values( pos.raw(), subtile, rotation,
                    wall, none );
            CHECK( subtile == center );
            CHECK( rotation == 0 );
        }
    }
}

TEST_CASE( "windows_should_connect_to_walls_and_rotate_to_indoor_floor", "[multitile][rotates]" )
{
    map &here = get_map();
    clear_map();
    clear_avatar();

    std::bitset<NUM_TERCONN> floor;
    floor.set( get_connect_group( "INDOORFLOOR" ).index );
    std::bitset<NUM_TERCONN> wall;
    wall.set( get_connect_group( "WALL" ).index );

    tripoint_bub_ms pos = get_avatar().pos_bub() + point::east + point::east;

    int subtile = 0;
    int rotation = 0;

    // Edges
    WHEN( "connecting neighbours north and south, and rotate to west" ) {
        REQUIRE( here.ter_set( pos + point::east, ter_t_pavement ) );
        REQUIRE( here.ter_set( pos + point::south, ter_t_wall ) );
        REQUIRE( here.ter_set( pos + point::west, ter_t_floor ) );
        REQUIRE( here.ter_set( pos + point::north, ter_t_wall ) );

        THEN( "the window should be connected as NS, with W positive" ) {
            cata_tiles_test_helper::get_connect_values( pos.raw(), subtile, rotation,
                    wall, floor );
            CHECK( subtile == edge );
            CHECK( rotation == 0 );
        }
    }
    WHEN( "connecting neighbours east and west, and rotate to north" ) {
        REQUIRE( here.ter_set( pos + point::east, ter_t_wall ) );
        REQUIRE( here.ter_set( pos + point::south, ter_t_pavement ) );
        REQUIRE( here.ter_set( pos + point::west, ter_t_wall ) );
        REQUIRE( here.ter_set( pos + point::north, ter_t_floor ) );

        THEN( "the window should be connected EW, with N positive" ) {
            cata_tiles_test_helper::get_connect_values( pos.raw(), subtile, rotation,
                    wall, floor );
            CHECK( subtile == edge );
            CHECK( rotation == 3 );
        }
    }
    WHEN( "connecting neighbours north and south, and rotate to east" ) {
        REQUIRE( here.ter_set( pos + point::east, ter_t_floor ) );
        REQUIRE( here.ter_set( pos + point::south, ter_t_wall ) );
        REQUIRE( here.ter_set( pos + point::west, ter_t_pavement ) );
        REQUIRE( here.ter_set( pos + point::north, ter_t_wall ) );

        THEN( "the window should be connected as NS, with E positive" ) {
            cata_tiles_test_helper::get_connect_values( pos.raw(), subtile, rotation,
                    wall, floor );
            CHECK( subtile == edge );
            CHECK( rotation == 2 );
        }
    }
    WHEN( "connecting neighbours east and west, and rotate to south" ) {
        REQUIRE( here.ter_set( pos + point::east, ter_t_wall ) );
        REQUIRE( here.ter_set( pos + point::south, ter_t_floor ) );
        REQUIRE( here.ter_set( pos + point::west, ter_t_wall ) );
        REQUIRE( here.ter_set( pos + point::north, ter_t_pavement ) );

        THEN( "the window should be connected as EW, with S positive" ) {
            cata_tiles_test_helper::get_connect_values( pos.raw(), subtile, rotation,
                    wall, floor );
            CHECK( subtile == edge );
            CHECK( rotation == 1 );
        }
    }

    WHEN( "connecting neighbours north and south, and rotate to east and west" ) {
        REQUIRE( here.ter_set( pos + point::east, ter_t_floor ) );
        REQUIRE( here.ter_set( pos + point::south, ter_t_wall ) );
        REQUIRE( here.ter_set( pos + point::west, ter_t_floor ) );
        REQUIRE( here.ter_set( pos + point::north, ter_t_wall ) );

        THEN( "the window should be connected as NS, with E and W negative" ) {
            cata_tiles_test_helper::get_connect_values( pos.raw(), subtile, rotation,
                    wall, floor );
            CHECK( subtile == edge );
            CHECK( rotation == 4 );
        }
    }
    WHEN( "connecting neighbours east and west, and nothing to rotate to" ) {
        REQUIRE( here.ter_set( pos + point::east, ter_t_wall ) );
        REQUIRE( here.ter_set( pos + point::south, ter_t_pavement ) );
        REQUIRE( here.ter_set( pos + point::west, ter_t_wall ) );
        REQUIRE( here.ter_set( pos + point::north, ter_t_pavement ) );

        THEN( "the window should be connected as EW, with N and S negative" ) {
            cata_tiles_test_helper::get_connect_values( pos.raw(), subtile, rotation,
                    wall, floor );
            CHECK( subtile == edge );
            CHECK( rotation == 7 );
        }
    }
    WHEN( "connecting neighbours north and south, and nothing to rotate to" ) {
        REQUIRE( here.ter_set( pos + point::east, ter_t_pavement ) );
        REQUIRE( here.ter_set( pos + point::south, ter_t_wall ) );
        REQUIRE( here.ter_set( pos + point::west, ter_t_pavement ) );
        REQUIRE( here.ter_set( pos + point::north, ter_t_wall ) );

        THEN( "the window should be connected as NS, with E and W negative" ) {
            cata_tiles_test_helper::get_connect_values( pos.raw(), subtile, rotation,
                    wall, floor );
            CHECK( subtile == edge );
            CHECK( rotation == 6 );
        }
    }
    WHEN( "connecting neighbours east and west, and rotate to north and south" ) {
        REQUIRE( here.ter_set( pos + point::east, ter_t_wall ) );
        REQUIRE( here.ter_set( pos + point::south, ter_t_floor ) );
        REQUIRE( here.ter_set( pos + point::west, ter_t_wall ) );
        REQUIRE( here.ter_set( pos + point::north, ter_t_floor ) );

        THEN( "the window should be connected as EW, with N and S positive" ) {
            cata_tiles_test_helper::get_connect_values( pos.raw(), subtile, rotation,
                    wall, floor );
            CHECK( subtile == edge );
            CHECK( rotation == 5 );
        }
    }
}

TEST_CASE( "unconnected_windows_rotate_to_indoor_floor", "[multitile][rotates]" )
{
    map &here = get_map();
    clear_map();
    clear_avatar();

    std::bitset<NUM_TERCONN> none;
    std::bitset<NUM_TERCONN> floor;
    floor.set( get_connect_group( "INDOORFLOOR" ).index );

    tripoint_bub_ms pos = get_avatar().pos_bub() + point::east + point::east;

    int subtile = 0;
    int rotation = 0;

    // Unconnected
    WHEN( "nothing to rotate to" ) {
        REQUIRE( here.ter_set( pos + point::east, ter_t_pavement ) );
        REQUIRE( here.ter_set( pos + point::south, ter_t_pavement ) );
        REQUIRE( here.ter_set( pos + point::west, ter_t_pavement ) );
        REQUIRE( here.ter_set( pos + point::north, ter_t_pavement ) );

        THEN( "the window should be unconnected" ) {
            cata_tiles_test_helper::get_connect_values( pos.raw(), subtile, rotation,
                    none, floor );
            CHECK( subtile == unconnected );
            CHECK( rotation == 15 );
        }
    }

    WHEN( "indoor floor to the north" ) {
        REQUIRE( here.ter_set( pos + point::east, ter_t_pavement ) );
        REQUIRE( here.ter_set( pos + point::south, ter_t_pavement ) );
        REQUIRE( here.ter_set( pos + point::west, ter_t_pavement ) );
        REQUIRE( here.ter_set( pos + point::north, ter_t_floor ) );

        THEN( "the window rotate to the north" ) {
            cata_tiles_test_helper::get_connect_values( pos.raw(), subtile, rotation,
                    none, floor );
            CHECK( subtile == unconnected );
            CHECK( rotation == 2 );
        }
    }
    WHEN( "indoor floor to the east" ) {
        REQUIRE( here.ter_set( pos + point::east, ter_t_floor ) );
        REQUIRE( here.ter_set( pos + point::south, ter_t_pavement ) );
        REQUIRE( here.ter_set( pos + point::west, ter_t_pavement ) );
        REQUIRE( here.ter_set( pos + point::north, ter_t_pavement ) );

        THEN( "the window rotate to the east" ) {
            cata_tiles_test_helper::get_connect_values( pos.raw(), subtile, rotation,
                    none, floor );
            CHECK( subtile == unconnected );
            CHECK( rotation == 3 );
        }
    }
    WHEN( "indoor floor to the south" ) {
        REQUIRE( here.ter_set( pos + point::east, ter_t_pavement ) );
        REQUIRE( here.ter_set( pos + point::south, ter_t_floor ) );
        REQUIRE( here.ter_set( pos + point::west, ter_t_pavement ) );
        REQUIRE( here.ter_set( pos + point::north, ter_t_pavement ) );

        THEN( "the window rotate to the south" ) {
            cata_tiles_test_helper::get_connect_values( pos.raw(), subtile, rotation,
                    none, floor );
            CHECK( subtile == unconnected );
            CHECK( rotation == 0 );
        }
    }
    WHEN( "indoor floor to the west" ) {
        REQUIRE( here.ter_set( pos + point::east, ter_t_pavement ) );
        REQUIRE( here.ter_set( pos + point::south, ter_t_pavement ) );
        REQUIRE( here.ter_set( pos + point::west, ter_t_floor ) );
        REQUIRE( here.ter_set( pos + point::north, ter_t_pavement ) );

        THEN( "the window rotate to the west" ) {
            cata_tiles_test_helper::get_connect_values( pos.raw(), subtile, rotation,
                    none, floor );
            CHECK( subtile == unconnected );
            CHECK( rotation == 1 );
        }
    }
}

#endif // SDL_TILES
