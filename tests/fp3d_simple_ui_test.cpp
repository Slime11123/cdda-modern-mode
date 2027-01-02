#include "fp3d_compositor.h"

#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <tuple>
#include <vector>

#include "cata_catch.h"
#include "cata_tiles.h"
#include "mapdata.h"
#include "field_type.h"
#include "mtype.h"
#include "monstergenerator.h"
#include "trap.h"
#include "cata_imgui.h"
#include "cached_options.h"
#include "options_helpers.h"
#include "cata_scope_helpers.h"
#include "color_loader.h"
#include "fp3d_simple_ui.h"
#include "fp3d_nearby.h"
#include "fp3d_vehicle_workbench.h"
#include "fp3d_gun_bench.h"
#include "fp3d_gun_slots.h"
#include "fp3d_survival_style.h"
#include "fp3d_ui_language.h"
#include "vehicle.h"
#include "veh_type.h"
#include "fp3d_abilities.h"
#include "fp3d_modern_ui.h"
#include "fp3d_inventory.h"
#include "fp3d_reload_ring.h"
#include "fp3d_reload_wheel.h"
#include "fp3d_materials.h"
#include "json.h"
#include "json_loader.h"
#include "path_info.h"
#include "fp3d_peer_inventory.h"
#include "creature_tracker.h"
#include "game.h"
#include "magic.h"
#include "realtime_player_simulation.h"
#include "scent_map.h"
#include "timed_event.h"
#include "weather.h"
#include "fp3d_peer_scene.h"
#include "fp3d_peer_view.h"
#include "fp3d_peer_grid.h"
#include "fp3d_debris_motion.h"
#include "realtime_attack_actor.h"
#include "fp3d_peer_pixels.h"
#include "fp3d_placement.h"
#include "fp3d_hud_layout.h"
#include "fp3d_realtime_sct.h"
#include "fp3d_hit_marker.h"
#include "fp3d_realtime_2d_pose.h"
#include "fp3d_realtime_scene_motion.h"
#include "fp3d_status_icons.h"
#include "weapon_mode_wheel_layout.h"
#include "world_panel_style.h"
#include "activity_actor_definitions.h"
#include "player_activity.h"

#include "bionics.h"
#include "character_martial_arts.h"
#include "fp3d_snapshot.h"
#include "imgui/imgui.h"
#include "imgui/imgui_internal.h"
#include "imgui/imgui_impl_sdlrenderer3.h"
#include "input_popup.h"
#include "popup.h"
#include "rng.h"
#include "calendar.h"
#include "sdl_geometry.h"
#include "sdl_utils.h"
#include "sdltiles.h"
#include "uilist.h"
#include "ui_manager.h"
#include "avatar.h"
#include "mutation.h"
#include "npc.h"
#include "inventory_ui.h"
#include "item.h"
#include "lightmap.h"
#include "map.h"
#include "map_helpers.h"
#include "player_helpers.h"
#include "ui_iteminfo.h"

TEST_CASE( "reticle_hit_flash_requires_confirmed_local_ranged_contact", "[fp3d_hit_marker]" )
{
    using namespace fp3d_hit_marker;
    restore_on_out_of_scope restore( last_hit );
    last_hit.reset();
    confirm( false, 2, 100 );
    confirm( true, 0, 110 );
    CHECK( opacity( 110 ) == 0.f );
    confirm( true, 1, 120 );
    CHECK( opacity( 120 ) == 1.f );
    CHECK( opacity( 250 ) > 0.f );
    CHECK( opacity( 250 ) < 1.f );
    CHECK( opacity( 120 + duration_ms ) == 0.f );
    CHECK( opacity( 119 ) == 0.f );
}

TEST_CASE( "3d_contact_replaces_the_reticle_with_four_short_diagonals", "[fp3d_hit_marker]" )
{
    using namespace fp3d_hit_marker;
    restore_on_out_of_scope restore_time( last_hit );
    restore_on_out_of_scope restore_event( pending );
    reset();
    pending = true;
    begin_frame( false, 100 );
    CHECK_FALSE( pending );
    CHECK_FALSE( last_hit );
    pending = true;
    begin_frame( true, 900 );
    REQUIRE( opacity( 900 ) == 1.f );
    begin_frame( true, 970 );
    CHECK( last_hit == 900 );
    pending = true;
    begin_frame( true, 1000 );
    CHECK( opacity( 1000 ) == 1.f );
    CHECK( opacity( 1000 + duration_ms ) == 0.f );

    SDL_Surface *surface = SDL_CreateSurface( 400, 360, SDL_PIXELFORMAT_RGBA32 );
    REQUIRE( surface );
    on_out_of_scope free_surface( [=]() { SDL_DestroySurface( surface ); } );
    SDL_Renderer *renderer = SDL_CreateSoftwareRenderer( surface );
    REQUIRE( renderer );
    on_out_of_scope free_renderer( [=]() { SDL_DestroyRenderer( renderer ); } );
    const SDL_FRect view{ 20, 12, 320, 280 };
    const auto lit = [&]( int x, int y ) {
        Uint8 r, g, b;
        return SDL_ReadSurfacePixel( surface, x, y, &r, &g, &b, nullptr ) &&
               r > 230 && g > 220 && b > 190;
    };
    for( const SDL_Point at : { SDL_Point{ 180, 152 }, SDL_Point{ 87, 61 } } ) {
        REQUIRE( SDL_SetRenderDrawColor( renderer, 0, 0, 0, 255 ) );
        REQUIRE( SDL_RenderClear( renderer ) );
        draw( renderer, view, at.x, at.y, 1000 );
        REQUIRE( SDL_RenderPresent( renderer ) );
        CHECK_FALSE( lit( at.x, at.y ) );
        for( const int sx : { -1, 1 } ) {
            for( const int sy : { -1, 1 } ) {
                CHECK( lit( at.x + sx * 6, at.y + sy * 6 ) );
            }
            CHECK_FALSE( lit( at.x + sx * 6, at.y ) );
            CHECK_FALSE( lit( at.x, at.y + sx * 6 ) );
        }
    }
    reset();
    CHECK_FALSE( last_hit );
}

TEST_CASE( "realtime_3d_visible_motion_survives_tile_crossing_and_resets", "[fp3d][scene_motion]" )
{
    fp3d_realtime::scene_motion history;
    fp3d_snapshot::scene_snapshot scene;
    auto &zombie = scene.sprites.emplace_back();
    zombie.position = tripoint_abs_ms( 8, 10, 0 );
    zombie.creature_entity_id = 8;
    zombie.realtime_offset = std::array<float, 2>{ .4f, 0.f };
    history.capture( scene, 2 );
    zombie.position = tripoint_abs_ms( 9, 10, 0 );
    zombie.realtime_offset = std::array<float, 2>{ -.4f, 0.f };
    history.capture( scene, 3 );
    REQUIRE( history.apply( scene, 3, .5 ) );
    CHECK( zombie.position == tripoint_abs_ms( 9, 10, 0 ) );
    CHECK( zombie.realtime_offset->at( 0 ) == Approx( -.5f ) );
    CHECK_FALSE( history.apply( scene, 3, .5 ) );
    // Another publication on the same tick still starts at tick 2.
    zombie.realtime_offset = std::array<float, 2>{ -.4f, 0.f };
    history.capture( scene, 3 );
    CHECK( history.apply( scene, 3, .25 ) );
    CHECK( zombie.realtime_offset->at( 0 ) == Approx( -.55f ) );
    CHECK( history.apply( scene, 4, .1 ) );
    CHECK( zombie.realtime_offset->at( 0 ) == Approx( -.4f ) );
    zombie.realtime_offset = std::array<float, 2>{ -.2f, 0.f };
    history.capture( scene, 5 );
    CHECK_FALSE( history.apply( scene, 5, .5 ) );
    zombie.creature_entity_id = 9;
    zombie.realtime_offset = std::array<float, 2>{ 0.f, 0.f };
    history.capture( scene, 6 );
    CHECK_FALSE( history.apply( scene, 6, .5 ) );
    zombie.position = tripoint_abs_ms( 9, 10, 1 );
    history.capture( scene, 7 );
    CHECK_FALSE( history.apply( scene, 7, .5 ) );
    zombie.position = tripoint_abs_ms( 16, 10, 1 );
    history.capture( scene, 8 );
    CHECK_FALSE( history.apply( scene, 8, .5 ) );
    scene.sprites.clear();
    history.capture( scene, 9 );
    CHECK_FALSE( history.apply( scene, 9, .5 ) );
}

TEST_CASE( "realtime_3d_car_passenger_and_light_share_a_transform", "[fp3d][scene_motion]" )
{
    fp3d_realtime::scene_motion history;
    fp3d_snapshot::scene_snapshot scene;
    auto &car = scene.vehicles.emplace_back();
    car.origin = tripoint_abs_ms( 50, 12, 0 );
    car.realtime_entity_id = 71;
    car.continuous = true;
    scene.rider_vehicle_id = 71;
    scene.rider.emplace().continuous = true;
    auto &passenger = scene.sprites.emplace_back();
    passenger.creature_entity_id = 5;
    passenger.passenger_vehicle_id = 71;
    auto &lamp = scene.lights.emplace_back();
    lamp.vehicle_id = 71;
    const auto place = [&]( int x, float angle, float dx, float dy ) {
        car.origin = tripoint_abs_ms( x, 12, 0 );
        car.angle_degrees = angle;
        car.root_offset = {};
        scene.origin = passenger.position = lamp.position = tripoint_abs_ms( x + 1, 12, 0 );
        scene.player_offset = { dx, dy };
        passenger.realtime_offset = lamp.realtime_offset = scene.player_offset;
    };
    place( 50, 0.f, 0.f, 0.f );
    history.capture( scene, 5 );
    place( 51, 30.f, std::sqrt( .75f ) - 1.f, .5f );
    history.capture( scene, 6 );
    REQUIRE( history.apply( scene, 6, .5 ) );
    CHECK( car.root_offset[0] == Approx( -.5f ) );
    CHECK( car.angle_degrees == Approx( 15.f ) );
    CHECK( scene.rider->world_x == Approx( 50.5 + std::cos( 3.141592653589793 / 12 ) ) );
    CHECK( scene.rider->world_y == Approx( 12.0 + std::sin( 3.141592653589793 / 12 ) ) );
    CHECK( scene.player_offset == *passenger.realtime_offset );
    CHECK( lamp.realtime_offset->at( 1 ) == Approx( scene.player_offset[1] ) );
    REQUIRE( history.apply( scene, 6, 1.0 ) );
    CHECK( car.root_offset[0] == 0.f );
    CHECK( car.angle_degrees == 30.f );
    place( 52, 40.f, 0.f, 0.f );
    car.grade.lift = .3f;
    history.capture( scene, 7 );
    CHECK_FALSE( history.apply( scene, 7, .5 ) );
}

TEST_CASE( "realtime_2d_view_exit_releases_actor_and_vehicle_history",
           "[fp3d_realtime_2d_pose][nogame]" )
{
    namespace pose = fp3d_realtime_2d_pose;
    pose::prior.reserve( 4096 );
    pose::latest.emplace( 77, pose::position{ 10, 10, 0 } );
    pose::old_chassis.emplace( 44, pose::chassis_sample{ 44, 0, {} } );
    pose::new_chassis = pose::old_chassis;
    pose::old_riders.emplace( 77, 44 );
    pose::new_riders = pose::old_riders;
    pose::fraction = .25;
    pose::moving = true;
    pose::clear();
    CHECK( pose::prior.bucket_count() == pose::samples{}.bucket_count() );
    CHECK( pose::latest.empty() );
    CHECK( pose::old_chassis.empty() );
    CHECK( pose::new_chassis.empty() );
    CHECK( pose::old_riders.empty() );
    CHECK( pose::new_riders.empty() );
    CHECK( pose::fraction == 1.0 );
    CHECK_FALSE( pose::moving );
}

TEST_CASE( "realtime_2d_driving_keeps_camera_and_car_in_the_same_frame",
           "[fp3d_realtime_2d_vehicle_pose]" )
{
    using namespace fp3d_realtime_2d_pose;
    const chassis_sample prior_car{ 4, 0, { 100.0, 90.0, 359.0, 30.0 } };
    const chassis_sample current_car{ 4, 0, { 101.0, 90.5, 1.0, 30.0 } };
    const auto pose = blend_chassis( prior_car, current_car, .5 );
    CHECK( pose.x == Approx( 100.5 ) );
    CHECK( pose.y == Approx( 90.25 ) );
    CHECK( pose.heading == Approx( 360.0 ) );
    const position driver{ 103.0, 90.5, 0 };
    const auto visual = reproject_rider( driver, current_car.pose, pose );
    CHECK( std::hypot( visual.x - pose.x, visual.y - pose.y ) == Approx( 2.0 ) );
    CHECK( visual.x - pose.x == Approx( 1.999695 ) );
    CHECK( visual.y - pose.y == Approx( -.034905 ).margin( .00001 ) );
    const chassis_sample aligned{ 8, 0, { 20.0, 10.0, 0.0, 30.0 } };
    const chassis_sample turned{ 8, 0, { 21.0, 10.0, 30.0, 30.0 } };
    const position walked{ 21.0 + std::cos( 3.141592653589793 / 6 ) * 1.4, 10.7, 0 };
    const auto mid = blend_passenger( { 21.0, 10.0, 0 }, walked, aligned, turned, .5 );
    CHECK( std::hypot( mid.x - 20.5, mid.y - 10.0 ) == Approx( 1.2 ) );
    CHECK( mid.y == Approx( 10.0 + std::sin( 3.141592653589793 / 12 ) * 1.2 ) );
    CHECK( blend_passenger( { 21.0, 10.0, 1 }, walked, aligned, turned, .5 ) == walked );
    CHECK( blend_passenger( { 21.0, 10.0, 0 }, walked, aligned, current_car, .5 ) == walked );
    CHECK_FALSE( continuous_chassis( prior_car, { 5, 0, current_car.pose } ) );
    CHECK_FALSE( continuous_chassis( prior_car, { 4, 1, current_car.pose } ) );
    CHECK( blend_chassis( prior_car, { 5, 0, current_car.pose }, .5 ).x == current_car.pose.x );
}

TEST_CASE( "realtime_pointer_preserves_subtile_coordinates_after_pan_and_zoom",
           "[fp3d_realtime_2d_pose]" )
{
    const bool iso = GENERATE( false, true );
    const int width = GENERATE( 16, 32, 64 );
    const point size( width, width * 2 );
    const point window( 831, 611 );
    const point_bub_ms center( 65, 65 );
    for( const point &pixel : { point( -5, 17 ), point( 421, 309 ), point( 762, 488 ) } ) {
        const auto tile = cata_tiles::screen_to_player( pixel, size, window, center, iso );
        const auto fraction = cata_tiles::screen_tile_fraction( pixel, size, window, tile - center, iso );
        const auto shifted = pixel + ( iso ? point( width / 2, -width / 4 ) : point( width, 0 ) );
        const auto next = cata_tiles::screen_to_player( shifted, size, window, center, iso );
        CHECK( next == tile + point_rel_ms::east );
        const auto other = cata_tiles::screen_tile_fraction( shifted, size, window, next - center, iso );
        for( int axis : { 0, 1 } ) {
            CHECK( fraction[axis] >= 0.0 );
            CHECK( fraction[axis] <= 1.0 );
            CHECK( fraction[axis] == Approx( other[axis] ) );
        }
    }
}

TEST_CASE( "realtime_2d_visual_motion_is_continuous_across_tiles", "[fp3d_realtime_2d_pose]" )
{
    using namespace fp3d_realtime_2d_pose;
    const position before{ 79.95, -41.75, 0 };
    const position after{ 80.15, -41.75, 0 };
    REQUIRE( smooth_between( before, after ) );
    CHECK( blend( before, after, 0.0 ) == before );
    const auto midpoint = blend( before, after, .5 );
    CHECK( midpoint.x == Approx( 80.05 ) );
    CHECK( midpoint.y == before.y );
    CHECK( midpoint.z == before.z );
    const auto next = blend( before, after, 2.0 );
    CHECK( next.x == Approx( after.x ) );
    // Coordinate changes outside one ordinary simulation step must snap.
    const position stairs{ 80.15, -41.75, 1 };
    const position teleport{ 108.00, -41.75, 0 };
    CHECK( blend( before, stairs, .25 ) == stairs );
    CHECK( blend( before, teleport, .25 ) == teleport );
    CHECK_FALSE( smooth_between( before, before ) );
}

TEST_CASE( "attack_mode_badge_follows_the_left_edge_of_the_quickbar", "[fp3d_weapon_mode_layout]" )
{
    using namespace weapon_mode;
    constexpr SDL_Rect view{ 30, 20, 1610, 740 };
    constexpr int gap = 6;
    const auto check_inside = [&]( const SDL_Rect &badge ) {
        CHECK( badge.x >= view.x );
        CHECK( badge.y >= view.y );
        CHECK( badge.x + badge.w <= view.x + view.w );
        CHECK( badge.y + badge.h <= view.y + view.h );
    };
    for( const SDL_Rect &bar : { SDL_Rect{ 500, 692, 640, 60 }, SDL_Rect{ 780, 400, 360, 40 },
                                 SDL_Rect{ 140, 708, 380, 44 }, SDL_Rect{ 480, 32, 920, 90 } } ) {
        const SDL_Rect badge = mode_strip_rect( view, bar, 420, 32, 80, gap );
        CHECK( badge.w > 0 );
        CHECK( badge.x + badge.w == bar.x - gap );
        CHECK( badge.y + badge.h / 2 == bar.y + bar.h / 2 );
        check_inside( badge );
    }
    const SDL_Rect edge_bar{ 40, 700, 460, 52 };
    const SDL_Rect edge = mode_strip_rect( view, edge_bar, 420, 32, 80, gap );
    CHECK( edge.x == edge_bar.x );
    CHECK( edge.y + edge.h + gap == edge_bar.y );
    check_inside( edge );
    const SDL_Rect top_bar{ 30, 20, 520, 52 };
    const SDL_Rect top = mode_strip_rect( view, top_bar, 420, 32, 80, gap );
    CHECK( top.y == top_bar.y + top_bar.h + gap );
    check_inside( top );
    const SDL_Rect classic = mode_strip_rect( view, {}, 420, 32, 80, gap );
    CHECK( classic.x == view.x + gap );
    CHECK( classic.y + classic.h == view.y + view.h - gap );
    check_inside( classic );
    const SDL_Rect row{ 595, 690, 500, 64 };
    CHECK( held_borders_hotbar( { 517, 690, 64, 64 }, row, 16 ) );
    CHECK_FALSE( held_borders_hotbar( { 517, 600, 64, 64 }, row, 16 ) );
    CHECK_FALSE( held_borders_hotbar( { 420, 690, 64, 64 }, row, 16 ) );
}

TEST_CASE( "modern_status_icons_are_a_five_cell_nearest_neighbor_atlas", "[fp3d_status_icons]" )
{
    SDL_Surface_Ptr canvas( SDL_CreateSurface( 100, 100, SDL_PIXELFORMAT_RGBA32 ) );
    REQUIRE( canvas );
    SDL_Renderer_Ptr renderer( SDL_CreateSoftwareRenderer( canvas.get() ) );
    REQUIRE( renderer );
    SDL_Texture_Ptr atlas( fp3d_status_icons::load( renderer.get() ) );
    REQUIRE( atlas );
    const SDL_FRect pain{ 69, 5, 54, 54 };
    const SDL_FRect icon24{ 0, 0, 24, 24 };
    REQUIRE( SDL_RenderTexture( renderer.get(), atlas.get(), &pain, &icon24 ) );
    REQUIRE( SDL_FlushRenderer( renderer.get() ) );
    Uint8 red, green, blue;
    REQUIRE( SDL_ReadSurfacePixel( canvas.get(), 12, 7, &red, &green, &blue, nullptr ) );
    CHECK( red > 240 );
    CHECK( green > 150 );
    CHECK( blue < 100 );
    REQUIRE( SDL_ReadSurfacePixel( canvas.get(), 12, 16, &red, &green, &blue, nullptr ) );
    CHECK( blue > 180 );
    float width = 0, height = 0;
    REQUIRE( SDL_GetTextureSize( atlas.get(), &width, &height ) );
    CHECK( width == 320.f );
    CHECK( height == 64.f );
    SDL_ScaleMode scale = SDL_SCALEMODE_LINEAR;
    REQUIRE( SDL_GetTextureScaleMode( atlas.get(), &scale ) );
    CHECK( scale == SDL_SCALEMODE_NEAREST );
    for( int i = 0; i < fp3d_status_icons::count; ++i ) {
        const SDL_Rect rect = fp3d_status_icons::source_rect( i );
        CHECK( rect.x == 64 * i + 5 );
        CHECK( rect.y == 5 );
        CHECK( rect.w == 54 );
        CHECK( rect.h == 54 );
        const SDL_Rect icon = fp3d_status_icons::destination_rect( { 6, 68 + i * 24, 66, 24 } );
        CHECK( icon.w == 24 );
        CHECK( icon.h == 24 );
        CHECK( icon.x + icon.w / 2 == 39 );
        CHECK( icon.y + icon.h / 2 == 80 + i * 24 );
    }
    for( const int height : { 8, 12, 16, 19, 32, 48 } ) {
        const SDL_Rect icon = fp3d_status_icons::destination_rect( { 6, 3, 66, height } );
        CHECK( icon.w == height );
        CHECK( icon.h == height );
        CHECK( icon.y == 3 );
    }
    const SDL_Rect narrow = fp3d_status_icons::destination_rect( { 0, 0, 16, 24 } );
    CHECK( narrow.w == 16 );
    CHECK( narrow.y == 4 );
}

TEST_CASE( "realtime_combat_text_uses_native_steps_on_wall_time", "[fp3d_realtime_sct]" )
{
    using namespace std::chrono_literals;
    fp3d_realtime_sct::clock clock;
    scrollingcombattext text;
    CHECK_FALSE( clock.advance( text, 10s ) );
    text.vSCT.emplace_back( point( 40, 40 ), direction::NORTH, "damage", m_good );
    REQUIRE( clock.reveal_new( text ) );
    CHECK( text.vSCT.front().getStep() == 1 );
    CHECK( text.vSCT.front().getPosY() != 0 );
    CHECK_FALSE( clock.reveal_new( text ) );
    CHECK_FALSE( clock.advance( text, 124ms ) );
    CHECK( clock.advance( text, 1ms ) );
    CHECK( text.vSCT.front().getStep() == 2 );
    CHECK( clock.advance( text, 750ms ) );
    CHECK( text.vSCT.front().getStep() == scrollingcombattext::iMaxSteps );
    CHECK( clock.advance( text, 125ms ) );
    CHECK( text.vSCT.empty() );
    text.vSCT.emplace_back( point( 40, 40 ), direction::NORTH, "damage", m_bad );
    REQUIRE( clock.reveal_new( text ) );
    CHECK( clock.advance( text, 60s ) );
    CHECK( text.vSCT.empty() );
}

TEST_CASE( "realtime_reload_ring_only_displays_an_active_reload", "[fp3d_reload_ring]" )
{
    using namespace fp3d_reload_ring;
    CHECK_FALSE( fraction( false, 100, 50 ) );
    CHECK_FALSE( fraction( true, 0, 10 ) );
    CHECK_FALSE( fraction( true, 100, 0 ) );
    CHECK( fraction( true, 100, 100 ) == std::optional<float>( 0.f ) );
    CHECK( fraction( true, 100, 75 ) == std::optional<float>( .25f ) );
    CHECK( fraction( true, 100, 25 ) == std::optional<float>( .75f ) );

    SDL_Surface_Ptr canvas( SDL_CreateSurface( 100, 100, SDL_PIXELFORMAT_RGBA32 ) );
    REQUIRE( canvas );
    SDL_Renderer_Ptr canvas_renderer( SDL_CreateSoftwareRenderer( canvas.get() ) );
    REQUIRE( canvas_renderer );
    REQUIRE( SDL_SetRenderDrawColor( canvas_renderer.get(), 0, 0, 0, 255 ) );
    REQUIRE( SDL_RenderClear( canvas_renderer.get() ) );
    restore_on_out_of_scope restore( progress );
    progress = fraction( true, 100, 75 );
    draw( canvas_renderer.get(), { 0.f, 0.f, 100.f, 100.f }, 50.f, 50.f, 64.f );
    REQUIRE( SDL_RenderPresent( canvas_renderer.get() ) );

    Uint8 red, green, blue, alpha;
    REQUIRE( SDL_ReadSurfacePixel( canvas.get(), 59, 41, &red, &green, &blue, &alpha ) );
    CHECK( red > 200 );
    REQUIRE( SDL_ReadSurfacePixel( canvas.get(), 41, 41, &red, &green, &blue, &alpha ) );
    CHECK( red > 0 );
    CHECK( red < 50 );
    REQUIRE( SDL_ReadSurfacePixel( canvas.get(), 59, 59, &red, &green, &blue, &alpha ) );
    CHECK( red < 50 );
}

TEST_CASE( "modern_reload_wheel_requires_a_current_carried_choice", "[fp3d_reload_wheel]" )
{
    clear_map();
    clear_avatar();
    avatar &you = get_avatar();
    map &here = get_map();
    REQUIRE( you.wear_item( item( itype_id( "backpack" ), calendar::turn ) ) );
    CHECK( fp3d_reload_wheel::collect( you, here ).types.empty() );
    you.set_wielded_item( item( itype_id( "glock_19" ) ) );
    const auto magazine = []( const char *id ) {
        item mag( itype_id( "glockmag" ), calendar::turn );
        mag.ammo_set( itype_id( id ), 5 );
        return mag;
    };
    here.add_item_or_charges( you.pos_bub( here ), magazine( "9mmP" ) );
    REQUIRE( you.i_add( item( itype_id( "glockmag" ) ) ) );
    REQUIRE( you.i_add( magazine( "9mm" ) ) );
    REQUIRE( you.i_add( magazine( "9mm" ) ) );
    auto special = you.i_add( magazine( "9mmfmj" ) );
    REQUIRE( special );
    const auto options = fp3d_reload_wheel::collect( you, here );
    REQUIRE( options.types.size() == 2 );
    const auto it = std::find( options.types.begin(), options.types.end(), itype_id( "9mmfmj" ) );
    REQUIRE( it != options.types.end() );
    const size_t index = it - options.types.begin();
    CHECK( options.types[1 - index] == itype_id( "9mm" ) );
    CHECK( options.labels[1 - index].find( "×10" ) != std::string::npos );
    const auto sectors = fp3d_reload_wheel::entries( options.labels, options.types );
    REQUIRE( sectors.size() == 2 );
    CHECK( sectors[index].item_icon_id == "9mmfmj" );
    CHECK( sectors[1 - index].item_icon_id == "9mm" );
    CHECK( sectors[index].switch_target == index );
    CHECK_FALSE( you.activity );
    CHECK_FALSE( options.start( you, here, 2, false ) );
    SECTION( "select the requested type in either clock mode" ) {
        const bool realtime = GENERATE( false, true );
        REQUIRE( options.start( you, here, index, realtime ) );
        REQUIRE( you.activity.id() == activity_id( "ACT_RELOAD" ) );
        CHECK( you.get_wielded_item()->ammo_remaining() == 0 );
        process_activity( you );
        CHECK( you.get_wielded_item()->ammo_current() == itype_id( "9mmfmj" ) );
    }
    SECTION( "tap needs no selection even with multiple carried types" ) {
        REQUIRE( fp3d_reload_wheel::quick_reload( you, here, false ) );
        CHECK( you.activity.id() == activity_id( "ACT_RELOAD" ) );
        you.cancel_activity();
    }
    SECTION( "changing the wielded item invalidates the offer" ) {
        you.set_wielded_item( item( itype_id( "rock" ) ) );
        CHECK_FALSE( options.start( you, here, index, true ) );
        CHECK_FALSE( you.activity );
    }
    SECTION( "never substitute a different type after inventory changes" ) {
        special.remove_item();
        CHECK_FALSE( options.start( you, here, index, true ) );
        CHECK_FALSE( you.activity );
    }
    SECTION( "peer confirmation is tied to one request and cannot be replayed" ) {
        fp3d_multiplayer::inventory_session server;
        const auto response = server.handle( you, here, "reload:7" );
        REQUIRE( response.find( "ammo:7:[" ) == 0 );
        const auto rows = json_loader::from_string( response.substr( 7 ) ).get_array();
        REQUIRE( rows.size() == options.types.size() );
        for( size_t i = 0; i < rows.size(); ++i ) {
            const auto row = rows.get_array( i );
            CHECK( row.get_string( 0 ) == options.labels[i] );
            CHECK( row.get_string( 1 ) == sectors[i].item_icon_id );
        }
        server.handle( you, here, "ammo:6:0" );
        CHECK_FALSE( you.activity );
        const auto pick = "ammo:7:" + std::to_string( index );
        server.handle( you, here, pick );
        REQUIRE( you.activity.id() == activity_id( "ACT_RELOAD" ) );
        you.cancel_activity();
        server.handle( you, here, pick );
        CHECK_FALSE( you.activity );
    }
}

TEST_CASE( "animated_monster_never_samples_the_adjacent_atlas_row", "[monster_atlas]" )
{
    // Match the 512x3776 UDP sheet. Row 992 rounds just below its integer
    // boundary in normalized coordinates. Red belongs to neighbouring sprites.
    // Opt into hidden GPU readback on machines with a hardware renderer.
    const bool gpu = std::getenv( "CDDA_TEST_MONSTER_GPU" ) != nullptr;
    if( gpu ) {
        REQUIRE( SDL_InitSubSystem( SDL_INIT_VIDEO ) );
    }
    on_out_of_scope video( [gpu] {
        if( gpu ) {
            SDL_QuitSubSystem( SDL_INIT_VIDEO );
        }
    } );
    SDL_Window_Ptr window( gpu ? SDL_CreateWindow( "Monster texture QA", 128, 128, SDL_WINDOW_HIDDEN ) :
                           nullptr );
    REQUIRE( ( !gpu || window ) );
    SDL_Surface_Ptr canvas( SDL_CreateSurface( 128, 128, SDL_PIXELFORMAT_RGBA32 ) );
    REQUIRE( canvas );
    SDL_Renderer_Ptr renderer( gpu ? SDL_CreateRenderer( window.get(), "gpu" ) :
                               SDL_CreateSoftwareRenderer( canvas.get() ) );
    REQUIRE( renderer );
    SDL_Surface_Ptr sheet( SDL_CreateSurface( 512, 3776, SDL_PIXELFORMAT_RGBA32 ) );
    REQUIRE( sheet );
    const SDL_Rect crop{ 32, 992, 32, 32 };
    const SDL_Rect hair{ crop.x, crop.y, crop.w, 1 };
    REQUIRE( SDL_FillSurfaceRect( sheet.get(), nullptr, SDL_MapSurfaceRGB( sheet.get(), 255, 0, 0 ) ) );
    REQUIRE( SDL_FillSurfaceRect( sheet.get(), &crop, SDL_MapSurfaceRGB( sheet.get(), 0, 255, 0 ) ) );
    REQUIRE( SDL_FillSurfaceRect( sheet.get(), &hair, SDL_MapSurfaceRGB( sheet.get(), 0, 0, 255 ) ) );
    std::shared_ptr<SDL_Texture> atlas( SDL_CreateTextureFromSurface( renderer.get(), sheet.get() ),
                                      SDL_DestroyTexture );
    REQUIRE( atlas );
    texture sprite( atlas, crop );
    for( auto mode : { SDL_SCALEMODE_NEAREST, SDL_SCALEMODE_LINEAR } ) {
        REQUIRE( SDL_SetTextureScaleMode( atlas.get(), mode ) );
        for( bool flip : { false, true } ) {
            for( int frame = 0; frame < 16; ++frame ) {
                REQUIRE( SDL_SetRenderDrawColor( renderer.get(), 0, 0, 0, 255 ) );
                REQUIRE( SDL_RenderClear( renderer.get() ) );
                REQUIRE( sprite.render_zombie_walk( renderer, { 20.5f, 21.5f, 83, 83 }, 1, frame, flip ) );
                REQUIRE( SDL_FlushRenderer( renderer.get() ) );
                if( gpu ) {
                    SDL_Surface_Ptr snapshot( SDL_RenderReadPixels( renderer.get(), nullptr ) );
                    REQUIRE( snapshot );
                    canvas.reset( SDL_ConvertSurface( snapshot.get(), SDL_PIXELFORMAT_RGBA32 ) );
                    REQUIRE( canvas );
                }
                int foreign = 0;
                int top = 0;
                for( int y = 0; y < canvas->h; ++y ) {
                    const auto *line = static_cast<const Uint8 *>( canvas->pixels ) + canvas->pitch * y;
                    for( int x = 0; x < canvas->w; ++x ) {
                        foreign += line[4 * x] != 0;
                        top += line[4 * x + 2] > 100;
                    }
                }
                CAPTURE( mode, flip, frame );
                REQUIRE( foreign == 0 );
                REQUIRE( top >= 64 );
            }
        }
    }
}

TEST_CASE( "debris_draws_texture_chips_in_sdl_and_peer_view", "[.][debris_tiles]" )
{
    using namespace fp3d_multiplayer;
    SDL_Surface_Ptr surface( SDL_CreateSurface( 512, 256, SDL_PIXELFORMAT_RGBA32 ) );
    REQUIRE( surface );
    SDL_Renderer_Ptr renderer( SDL_CreateSoftwareRenderer( surface.get() ) );
    REQUIRE( renderer );
    tileset_cache cache;
    GeometryRenderer_Ptr geometry = std::make_unique<DefaultGeometryRenderer>();
    restore_on_out_of_scope restore_tiles( tilecontext );
    tilecontext = std::make_shared<cata_tiles>( renderer, geometry, cache );
    restore_on_out_of_scope restore_names( TILESETS );
    const char *udp = std::getenv( "CDDA_TEST_UDP_TILESET" );
    const std::string pack = GENERATE( std::string( "UNDEAD_PEOPLE_BASE" ),
                             std::string( "UltimateCataclysm" ), std::string( "Chibi_Ultica" ),
                             std::string( "Alternative Ultica" ) );
    CAPTURE( pack );
    const bool external = pack == "UNDEAD_PEOPLE_BASE";
    if( external && !udp ) {
        return;
    }
    const std::string folder = pack == "Chibi_Ultica" ? "ChibiUltica" :
                               pack == "Alternative Ultica" ? "Altica" : pack;
    TILESETS.insert_or_assign( pack, external ? cata_path( cata_path::root_path::unknown, udp ) :
                               PATH_INFO::gfxdir() / folder );
    tilecontext->load_tileset( pack, false, false, false );
    REQUIRE( tilecontext->is_valid() );
    tilecontext->set_draw_scale( 16 );
    on_out_of_scope release( [] { fp3d_materials::release(); } );
    ImGui::CreateContext();
    on_out_of_scope destroy( [] { ImGui::DestroyContext(); } );
    REQUIRE( ImGui_ImplSDLRenderer3_Init( renderer.get() ) );
    on_out_of_scope shutdown( [] { ImGui_ImplSDLRenderer3_Shutdown(); } );
    ImGui::GetIO().IniFilename = nullptr;
    ImGui::GetIO().DisplaySize = ImVec2( 512, 256 );
    for( bool peer : { false, true } ) {
        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui::NewFrame();
        auto &list = *ImGui::GetBackgroundDrawList();
        REQUIRE( SDL_SetRenderDrawColor( renderer.get(), 24, 24, 24, 255 ) );
        REQUIRE( SDL_RenderClear( renderer.get() ) );
        const int start = list.VtxBuffer.Size;
        tilecontext->draw_debris( "t_wall", 80, 120, 48, 725, 1, false, &list );
        CHECK( list.VtxBuffer.Size == start );
        tilecontext->draw_debris( "t_wall", 80, 120, 48, 140, 1, false, peer ? &list : nullptr );
        tilecontext->draw_debris( "f_bookcase", 244, 120, 48, 190, 2, false, peer ? &list : nullptr );
        tilecontext->draw_debris( "t_window", 420, 120, 48, 110, 3, false, peer ? &list : nullptr );
        if( peer ) {
            REQUIRE( list.VtxBuffer.Size > start + 100 );
        }
        ImGui::Render();
        ImGui_ImplSDLRenderer3_RenderDrawData( ImGui::GetDrawData(), renderer.get() );
        SDL_FlushRenderer( renderer.get() );
        for( int col = 0; col < 3; ++col ) {
            int visible = 0;
            for( int y = 0; y < 256; ++y ) {
                const auto *line = static_cast<const Uint8 *>( surface->pixels ) + surface->pitch * y;
                for( int x = col * 170; x < ( col + 1 ) * 170; ++x ) {
                    visible += line[4 * x] != 24;
                }
            }
            CHECK( visible > 20 );
        }
    }
    // Exercise the same monster/obstacle layers together on all four sheets.
    // One intact door, a heavy blow into glass and a weakened display rack.
    const char *preview = std::getenv( "CDDA_MONSTER_BASH_PREVIEW" );
    // Use finalized monster data, including inherited bash strength. Check the
    // authority's style and each client's actual atlas lookup, including aliases.
    int checked = 0;
    for( const auto &type : MonsterGenerator::generator().get_all_mtypes() ) {
        if( type.bash_skill <= 0 ) {
            continue;
        }
        const auto &id = type.id.str();
        // mammal.json uses three zombie-derived entries solely as corpse
        // templates. Their inherited bash score does not make them actors.
        if( id == "mon_human" || id == "mon_human_scorched" || id == "mon_child" ) {
            continue;
        }
        CAPTURE( id );
        const int style = realtime::attack_animation( type, {} );
        REQUIRE( style >= 0 );
        REQUIRE( style < realtime::monster_attack::acid_spray );
        const int hit = realtime::monster_attack::impact + style * realtime::monster_attack::span;
        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui::NewFrame();
        auto &list = *ImGui::GetBackgroundDrawList();
        for( bool left : { false, true } ) {
            const int idle = list.VtxBuffer.Size;
            tilecontext->draw_peer_tile( list, id, 128, 104, 48, left, lit_level::LIT, false, nullptr,
                                         TILE_CATEGORY::MONSTER, 75, -1, -1, -1 );
            const int begin = list.VtxBuffer.Size;
            tilecontext->draw_peer_tile( list, id, 128, 104, 48, left, lit_level::LIT, false, nullptr,
                                         TILE_CATEGORY::MONSTER, 75, -1, -1, hit );
            REQUIRE( list.VtxBuffer.Size > begin );
            bool changed = list.VtxBuffer.Size - begin != begin - idle;
            for( int k = 0; !changed && k < begin - idle; ++k ) {
                const auto &a = list.VtxBuffer[idle + k];
                const auto &b = list.VtxBuffer[begin + k];
                changed = a.pos.x != b.pos.x || a.pos.y != b.pos.y || a.uv.x != b.uv.x || a.uv.y != b.uv.y;
            }
            CHECK( changed );
        }
        ImGui::Render();
        ++checked;
    }
    CHECK( checked > 0 );
    if( preview ) {
        std::ofstream( std::string( preview ) + "/" + pack + ".txt" ) << checked;
    }
    const std::string actors[] = { "mon_zombie", "mon_zombie_hulk", "mon_bear" };
    const std::string objects[] = { "t_door_c", "t_wall_glass", "f_rack" };
    for( int ms = 0; ms <= 1150; ms += 25 ) {
        if( !preview && ms != 0 && ms != 200 && ms != 300 && ms != 400 && ms != 500 && ms != 1000 ) {
            continue;
        }
        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui::NewFrame();
        auto &list = *ImGui::GetBackgroundDrawList();
        REQUIRE( SDL_SetRenderDrawColor( renderer.get(), 32, 32, 32, 255 ) );
        REQUIRE( SDL_RenderClear( renderer.get() ) );
        for( int row = -1; row < 6; ++row ) {
            for( int col = -1; col < 11; ++col ) {
                tilecontext->draw_peer_tile( list, "t_floor", 40 + 48 * col, 8 + 48 * row,
                                             48, false, lit_level::LIT, false );
            }
        }
        for( int j = 0; j < 3; ++j ) {
            CAPTURE( j, ms );
            const int contact = j == 1 ? 300 : 400;
            const int age = ms - contact;
            const float x = 88 + j * 168;
            if( j == 0 || age < 0 ) {
                tilecontext->draw_peer_tile( list, objects[j], x + fp3d_debris::door_offset( age, 48.f ),
                                             104, 48, false, lit_level::LIT, false, nullptr,
                                             j == 2 ? TILE_CATEGORY::FURNITURE : TILE_CATEGORY::TERRAIN, 0, 10 );
            }
            const int style = realtime::attack_animation( mtype_id( actors[j] ).obj(), {} );
            namespace swing = realtime::monster_attack;
            const int phase = age < 0 ? swing::first + ( swing::impact - swing::first ) * ms / contact :
                              std::min( swing::last, swing::impact + int( std::lround(
                                            ( swing::last - swing::impact ) * float( age ) / ( 1000 - contact ) ) ) );
            const int begin = list.VtxBuffer.Size;
            tilecontext->draw_peer_tile( list, actors[j], x - 48, 104, 48, false, lit_level::LIT, false,
                                         nullptr, TILE_CATEGORY::MONSTER, 75, -1, -1,
                                         ms >= 1000 ? -1 : phase + style * swing::span );
            REQUIRE( list.VtxBuffer.Size > begin );
            if( ms == contact ) {
                CHECK( list.VtxBuffer.Size - begin > 8 );
            }
            if( j != 0 && age >= 0 ) {
                tilecontext->draw_debris( objects[j], x + 24, 128, 48, age, j + 1, false, &list );
            }
        }
        ImGui::Render();
        ImGui_ImplSDLRenderer3_RenderDrawData( ImGui::GetDrawData(), renderer.get() );
        REQUIRE( SDL_FlushRenderer( renderer.get() ) );
        if( preview ) {
            const auto file = std::string( preview ) + "/" + pack + std::to_string( ms ) + ".bmp";
            REQUIRE( SDL_SaveBMP( surface.get(), file.c_str() ) );
        }
    }
    if( const char *folder = std::getenv( "CDDA_DEBRIS_PREVIEW" ) ) {
        for( int i = -13; i < 30; ++i ) {
            ImGui_ImplSDLRenderer3_NewFrame();
            ImGui::NewFrame();
            auto &list = *ImGui::GetBackgroundDrawList();
            REQUIRE( SDL_SetRenderDrawColor( renderer.get(), 32, 32, 32, 255 ) );
            REQUIRE( SDL_RenderClear( renderer.get() ) );
            for( int y = -1; y < 6; ++y ) {
                for( int x = -1; x < 11; ++x ) {
                    tilecontext->draw_peer_tile( list, "t_floor", 40 + 48 * x, 8 + 48 * y,
                                                 48, false, lit_level::LIT, false );
                }
            }
            const std::string ids[] = { "t_wall", "f_bookcase", "t_window" };
            for( int j = 0; j < 3; ++j ) {
                const float x = 88 + j * 168;
                if( i < -1 ) {
                    const float dx = fp3d_debris::door_offset( ( i + 13 ) * 20, 48.f );
                    tilecontext->draw_peer_tile( list, "t_door_c", x - 24 + dx, 104, 48, false, lit_level::LIT,
                                                 false, nullptr, TILE_CATEGORY::TERRAIN, 0, 10 );
                } else if( i < 0 ) {
                    tilecontext->draw_peer_tile( list, ids[j], x - 24, 104, 48, false, lit_level::LIT,
                                                 false, nullptr, j == 1 ? TILE_CATEGORY::FURNITURE :
                                                 TILE_CATEGORY::TERRAIN, 0, 10 );
                } else {
                    tilecontext->draw_debris( ids[j], x, 128, 48, i * 25, j + 1, false, &list );
                }
            }
            ImGui::Render();
            ImGui_ImplSDLRenderer3_RenderDrawData( ImGui::GetDrawData(), renderer.get() );
            SDL_FlushRenderer( renderer.get() );
            const auto file = std::string( folder ) + "/" + pack + std::to_string( i + 1 ) + ".bmp";
            REQUIRE( SDL_SaveBMP( surface.get(), file.c_str() ) );
        }
    }
}

TEST_CASE( "guest_evolution_draws_the_witnessed_skins_in_both_directions", "[.][peer_evolution_tiles]" )
{
    using namespace fp3d_multiplayer;
    SDL_Surface_Ptr surface( SDL_CreateSurface( 512, 256, SDL_PIXELFORMAT_RGBA32 ) );
    REQUIRE( surface );
    SDL_Renderer_Ptr renderer( SDL_CreateSoftwareRenderer( surface.get() ) );
    REQUIRE( renderer );
    tileset_cache cache;
    GeometryRenderer_Ptr geometry = std::make_unique<DefaultGeometryRenderer>();
    restore_on_out_of_scope restore_tiles( tilecontext );
    tilecontext = std::make_shared<cata_tiles>( renderer, geometry, cache );
    restore_on_out_of_scope restore_names( TILESETS );
    const char *udp = std::getenv( "CDDA_TEST_UDP_TILESET" );
    const std::string pack = GENERATE( std::string( "UNDEAD_PEOPLE_BASE" ),
                             std::string( "UltimateCataclysm" ), std::string( "Chibi_Ultica" ),
                             std::string( "Alternative Ultica" ) );
    CAPTURE( pack );
    const bool external = pack == "UNDEAD_PEOPLE_BASE";
    if( external && !udp ) {
        return;
    }
    const std::string folder = pack == "Chibi_Ultica" ? "ChibiUltica" :
                               pack == "Alternative Ultica" ? "Altica" : pack;
    TILESETS.insert_or_assign( pack, external ? cata_path( cata_path::root_path::unknown, udp ) :
                               PATH_INFO::gfxdir() / folder );
    tilecontext->load_tileset( pack, false, false, false );
    REQUIRE( tilecontext->is_valid() );
    tilecontext->set_draw_scale( 16 );
    on_out_of_scope release( [] { fp3d_materials::release(); } );
    ImGui::CreateContext();
    on_out_of_scope destroy( [] { ImGui::DestroyContext(); } );
    REQUIRE( ImGui_ImplSDLRenderer3_Init( renderer.get() ) );
    on_out_of_scope shutdown( [] { ImGui_ImplSDLRenderer3_Shutdown(); } );
    ImGui::GetIO().IniFilename = nullptr;
    ImGui::GetIO().DisplaySize = ImVec2( 512, 256 );
    ImGui_ImplSDLRenderer3_NewFrame();
    ImGui::NewFrame();
    auto &list = *ImGui::GetBackgroundDrawList();
    for( bool left : { false, true } ) {
        const auto draw = [&]( const std::string &id, int phase, const std::string &old = "" ) {
            const int before = list.VtxBuffer.Size;
            tilecontext->draw_peer_tile( list, id, 128, 96, 64, left, lit_level::LIT, false, nullptr,
                                         TILE_CATEGORY::MONSTER, 75, -1, -1, phase, old );
            std::vector<std::array<float, 4>> mesh;
            for( int i = before; i < list.VtxBuffer.Size; ++i ) {
                const auto &v = list.VtxBuffer[i];
                mesh.push_back( { v.pos.x, v.pos.y, v.uv.x, v.uv.y } );
            }
            return mesh;
        };
        const auto original = draw( "mon_zombie", -1 );
        const auto evolved = draw( "mon_zombie_tough", -1 );
        REQUIRE( original.size() >= 4 );
        REQUIRE( evolved.size() >= 4 );
        const auto phase = [&]( int step ) {
            return draw( "mon_zombie_tough", realtime::evolution::first + step, "mon_zombie" );
        };
        // ImGui native rectangles and the mesh enumerate corners in opposite orders.
        const auto same = []( auto a, auto b ) {
            std::sort( a.begin(), a.end() );
            std::sort( b.begin(), b.end() );
            if( a.size() != b.size() ) {
                return false;
            }
            for( size_t i = 0; i < a.size(); ++i ) {
                for( int k = 0; k < 4; ++k ) {
                    if( std::abs( a[i][k] - b[i][k] ) > .00001f ) {
                        return false;
                    }
                }
            }
            return true;
        };
        CHECK( same( phase( 0 ), original ) );
        CHECK( same( phase( realtime::evolution::steps - 1 ), evolved ) );
        CHECK( phase( 24 ).size() > 8 );
        CHECK( same( draw( "mon_zombie_tough", realtime::evolution::first + 24,
                           "mon_missing_evolution_skin" ), evolved ) );
    }
    ImGui::Render();
}

TEST_CASE( "guest_outfit_budget_keeps_outer_gear_and_the_weapon", "[mp_outfit]" )
{
    using namespace fp3d_multiplayer;
    avatar player;
    npc other;
    for( Character *who : { static_cast<Character *>( &player ), static_cast<Character *>( &other ) } ) {
        clear_character( *who );
        // Simulate a modded loadout without the normal duplicate clothing limit.
        for( int i = 0; i < 65; ++i ) {
            REQUIRE( who->worn.wear_item( *who, item( itype_id( "tshirt" ) ), false, false ) );
        }
        REQUIRE( who->worn.wear_item( *who, item( itype_id( "backpack" ) ), false, false ) );
        who->set_wielded_item( item( itype_id( "fire_ax" ) ) );
        const auto look = player_outfit::capture( *who );
        REQUIRE( look.overlays.size() == 64 );
        CHECK( look.overlays[62].first == "worn_backpack" );
        CHECK( look.overlays[63].first == "wielded_fire_ax" );
    }
}

template<typename Test>
static void with_guest_tiles( Test test )
{
    using namespace fp3d_multiplayer;
    SDL_Surface_Ptr surface( SDL_CreateSurface( 512, 256, SDL_PIXELFORMAT_RGBA32 ) );
    REQUIRE( surface );
    SDL_Renderer_Ptr renderer( SDL_CreateSoftwareRenderer( surface.get() ) );
    REQUIRE( renderer );
    tileset_cache cache;
    GeometryRenderer_Ptr geometry = std::make_unique<DefaultGeometryRenderer>();
    restore_on_out_of_scope restore_tiles( tilecontext );
    tilecontext = std::make_shared<cata_tiles>( renderer, geometry, cache );
    restore_on_out_of_scope restore_names( TILESETS );
    const char *udp = std::getenv( "CDDA_TEST_UDP_TILESET" );
    const std::string pack = udp ? "UNDEAD_PEOPLE_BASE" : "UltimateCataclysm";
    TILESETS.insert_or_assign( pack, udp ? cata_path( cata_path::root_path::unknown, udp ) :
                               PATH_INFO::gfxdir() / pack );
    tilecontext->load_tileset( pack, false, false, false );
    REQUIRE( tilecontext->is_valid() );
    tilecontext->set_draw_scale( 16 );
    const auto set = cache.load_tileset( pack, renderer, false, false, false, true );
    REQUIRE( set );
    on_out_of_scope release( [] { fp3d_materials::release(); } );
    ImGui::CreateContext();
    on_out_of_scope destroy( [] { ImGui::DestroyContext(); } );
    REQUIRE( ImGui_ImplSDLRenderer3_Init( renderer.get() ) );
    on_out_of_scope shutdown( [] { ImGui_ImplSDLRenderer3_Shutdown(); } );
    ImGui::GetIO().IniFilename = nullptr;
    ImGui::GetIO().DisplaySize = ImVec2( 512, 256 );

    test( surface, renderer, set, pack, udp );
}

static void check_character_tiles( const SDL_Surface_Ptr &surface, const SDL_Renderer_Ptr &renderer,
                                   const std::shared_ptr<const tileset> &set, const std::string &pack,
                                   const char *udp )
{
    using namespace fp3d_multiplayer;
    avatar player;
    npc other;
    for( Character *who : { static_cast<Character *>( &player ), static_cast<Character *>( &other ) } ) {
        clear_character( *who );
        REQUIRE( who->wear_item( item( itype_id( "tshirt" ) ), false ) );
        REQUIRE( who->wear_item( item( itype_id( "jeans" ) ), false ) );
    }
    player.male = false;
    other.male = true;
    peer_view view;
    restore_on_out_of_scope restore_peer( peer_view::presented );
    view.death_tick = 1; // Suppress input while drawing.
    view.terrain.version = 1;
    view.zoom = 48;
    auto &self = view.players.emplace_back();
    self.id = 1;
    self.x = self.y = .5;
    auto &actor = view.creatures[2];
    actor.id = 2;
    actor.x = 1.5;
    actor.y = .5;
    actor.layers = { "npc_male" };
    actor.stance = other.current_movement_mode().str();
    for( int x : { 0, 1 } ) {
        auto &floor = view.terrain.cells[{ x, 0 }];
        floor.first = "t_floor";
        floor.light = lit_level::LIT;
    }
    const auto draw = [&]( bool full_body = false ) {
        self.outfit = player_outfit::capture( player );
        actor.outfit = player_outfit::capture( other );
        view.pose_time = view.creature_time = std::chrono::steady_clock::now();
        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui::NewFrame();
        view.draw( "" );
        ImGui::Render();
        ImGui_ImplSDLRenderer3_RenderDrawData( ImGui::GetDrawData(), renderer.get() );
        SDL_RenderPresent( renderer.get() );
        std::vector<std::string> pixels( 2 );
        const int size = tilecontext->get_tile_width() * view.zoom / 16;
        REQUIRE( size > 0 );
        REQUIRE( size <= surface->h / 2 );
        for( int i : { 0, 1 } ) {
            // Tall sprites extend above their map square.
            const int x = surface->w / 2 - size / 2 + i * size;
            const int bottom = surface->h / 2 + ( full_body ? size / 2 : 0 );
            for( int y = surface->h / 2 - size; y < bottom; ++y ) {
                pixels[i].append( static_cast<const char *>( surface->pixels ) + y * surface->pitch + x * 4,
                                  size * 4 );
            }
        }
        return pixels;
    };
    const auto bald = draw();
    const trait_id style( "hair_medium" );
    player.set_mutation( style, style->variant( "red" ) );
    other.set_mutation( style, style->variant( "black" ) );
    const auto styled = draw();
    CHECK( styled[0].compare( bald[0] ) != 0 );
    CHECK( styled[1].compare( bald[1] ) != 0 );
    player.set_mutation( trait_id( "ALBINO" ) );
    other.set_mutation( trait_id( "FACIAL_HAIR_BEARD_VERY_LONG" ) );
    const auto changed = draw();
    CHECK( changed[0].compare( styled[0] ) != 0 );
    CHECK( changed[1].compare( styled[1] ) != 0 );
    const trait_id eyes( "eye_color" );
    if( udp ) {
        std::string id;
        REQUIRE( tilecontext->find_overlay_looks_like( true, "mutation_active_bio_blindfold", "", id ) );
        CHECK( id == "overlay_mutation_active_bio_blindfold" );
        REQUIRE( tilecontext->find_overlay_looks_like( true, "mutation_bio_blindfold", "", id ) );
        CHECK( id == "overlay_male_mutation_bio_blindfold" );
        REQUIRE( tilecontext->find_overlay_looks_like( false, "mutation_FACIAL_HAIR_BEARD_LONG", "", id ) );
        CHECK( id == "overlay_male_mutation_FACIAL_HAIR_BEARD" );
        player.set_mutation( eyes, eyes->variant( "green" ) );
        other.set_mutation( trait_id( "ELFAEYES" ) );
    } else {
        player.set_mutation( trait_id( "BIOLUM1_active" ) );
        other.set_mutation( trait_id( "ELECTRORECEPTORS" ) );
    }
    draw();
    const auto scene = capture_peer_scene( view, view.players, true );
    REQUIRE( scene.sprites.size() == 2 );
    for( const auto &image : scene.sprites ) {
        const Character &who = image.is_avatar ? static_cast<const Character &>( player ) : other;
        const auto local = tilecontext->peer_layers( who );
        int mutations = 0;
        for( const auto &layer : image.overlays ) {
            if( layer.first.rfind( "mutation_", 0 ) != 0 ) {
                continue;
            }
            ++mutations;
            CAPTURE( layer.first, layer.second );
            if( layer.first != "mutation_hair_medium" && layer.first != "mutation_eye_color" ) {
                CHECK( layer.second.empty() );
            }
            const auto *tile = fp3d_materials::resolve_overlay( *set, image.male, layer.first, layer.second );
            REQUIRE( tile );
            CHECK( std::any_of( local.begin(), local.end(), [&]( const std::string &id ) {
                return tile == set->find_tile_type( id );
            } ) );
        }
        CHECK( mutations == 3 );
    }
    if( const char *path = std::getenv( "CDDA_TEST_HAIR_BMP" ) ) {
        CHECK( SDL_SaveBMP( surface.get(), path ) );
    }

    // Render the same actor sprites through the 3D atlas painter, including
    // their ordered equipment, even when the camera hasn't moved a tick.
    fp3d_materials::set_tileset( set, renderer );
    const auto painted = [&]( const fp3d_snapshot::sprite &image ) {
        auto texture = fp3d_materials::item_icon( image, false );
        REQUIRE( texture );
        REQUIRE( SDL_SetRenderTarget( renderer.get(), texture.get() ) );
        SDL_Surface_Ptr frame( SDL_RenderReadPixels( renderer.get(), nullptr ) );
        REQUIRE( SDL_SetRenderTarget( renderer.get(), nullptr ) );
        REQUIRE( frame );
        return std::string( static_cast<const char *>( frame->pixels ), frame->pitch * frame->h );
    };
    auto cached = scene;
    auto before = draw( true );
    const auto check_change = [&]() {
        const auto after = draw( true );
        const auto fresh = capture_peer_scene( view, view.players, true );
        REQUIRE( fresh.sprites.size() == 2 );
        for( int i : { 0, 1 } ) {
            CAPTURE( i, pack );
            CHECK( before[i].compare( after[i] ) != 0 );
            const auto &image = fresh.sprites[i];
            CHECK( painted( cached.sprites[i] ).compare( painted( image ) ) != 0 );
            const Character &who = image.is_avatar ? static_cast<const Character &>( player ) : other;
            auto local = image;
            local.overlays = who.get_overlay_ids();
            CHECK( painted( local ).compare( painted( image ) ) == 0 );
        }
        bool changed = false;
        CHECK( update_peer_offsets( cached, view, view.players, &changed ) );
        CHECK( changed );
        for( int i : { 0, 1 } ) {
            CHECK( cached.sprites[i].overlays == fresh.sprites[i].overlays );
        }
        CHECK_FALSE( update_peer_offsets( cached, view, view.players, &changed ) );
        CHECK_FALSE( changed );
        before = after;
    };
    REQUIRE( player.wear_item( item( itype_id( "jacket_leather" ) ), false ) );
    REQUIRE( other.wear_item( item( itype_id( "jacket_jean" ) ), false ) );
    check_change();
    REQUIRE( player.wear_item( item( itype_id( "backpack" ) ), false ) );
    REQUIRE( other.wear_item( item( itype_id( "helmet_army" ) ), false ) );
    check_change();
    player.set_wielded_item( item( itype_id( "fire_ax" ) ) );
    other.set_wielded_item( item( itype_id( "halberd" ) ) );
    check_change();
    if( const char *path = std::getenv( "CDDA_TEST_GEAR_BMP" ) ) {
        CHECK( SDL_SaveBMP( surface.get(), path ) );
    }
    player.set_wielded_item( item( itype_id( "crowbar" ) ) );
    other.set_wielded_item( item( itype_id( "katana" ) ) );
    check_change();
    player.get_wielded_item().remove_item();
    other.get_wielded_item().remove_item();
    check_change();

    // The host hides gun brands and has supplied an unusable portrait.
    // Check both local preferences against the same reliable appearance.
    item pistol( itype_id( "m1911" ) );
    pistol.set_itype_variant( "m1911_MEU" );
    player.set_wielded_item( pistol );
    std::ostringstream packet;
    {
        const override_option hide_on_host( "SHOW_GUN_VARIANTS", "false" );
        JsonOut out( packet );
        out.start_object();
        out.member( "tick", 1 );
        out.member( "version", 1 );
        out.member( "players" );
        out.start_array();
        out.start_object();
        out.member( "id", 1 );
        out.member( "name", "Guest" );
        out.member( "x", .5 );
        out.member( "y", .5 );
        out.member( "z", 0 );
        out.member( "left", false );
        player_outfit::capture( player ).write_changes( out, nullptr );
        out.end_object();
        out.end_array();
        out.end_object();
    }
    for( bool variants : { false, true } ) {
        const override_option preference( "SHOW_GUN_VARIANTS", variants ? "true" : "false" );
        peer_view client;
        client.inventory = std::make_shared<inventory_snapshot>();
        client.inventory->portrait_layers = { "unavailable_host_sprite" };
        REQUIRE( client.apply_poses( packet.str() ) );
        REQUIRE( client.players.front().outfit );
        const auto &portrait = client.inventory->portrait_layers;
        REQUIRE( portrait == tilecontext->peer_layers( player ) );
        CHECK( portrait.back() == ( variants ? "overlay_wielded_m1911_var_m1911_MEU" :
                                    "overlay_wielded_m1911" ) );
        const auto updated = capture_peer_scene( client, client.players, false );
        REQUIRE( updated.sprites.size() == 1 );
        const auto &display = updated.sprites.front();
        REQUIRE_FALSE( display.overlays.empty() );
        CHECK( display.overlays.back().second == ( variants ? "m1911_MEU" : "" ) );
        CHECK( fp3d_materials::resolve_overlay( *set, false, "wielded_m1911",
                display.overlays.back().second ) == set->find_tile_type( portrait.back() ) );
    }
}

TEST_CASE( "guest_draws_player_and_npc_hair_from_local_tiles", "[.][mp_hair_tiles][mp_gear_tiles]" )
{
    with_guest_tiles( check_character_tiles );
}

static void check_world_tiles( const SDL_Surface_Ptr &surface, const SDL_Renderer_Ptr &renderer,
                               const std::shared_ptr<const tileset> &set, const std::string &pack,
                               const char * )
{
    using namespace fp3d_multiplayer;
    CAPTURE( pack );
    const override_option styles( "SHOW_GUN_VARIANTS", "true" );
    restore_on_out_of_scope restore_peer( peer_view::presented );
    peer_view view;
    view.death_tick = 1;
    view.zoom = 48;
    auto &self = view.players.emplace_back();
    self.id = 1;
    self.x = self.y = .5;
    self.layers = { "player_male" };
    for( int x : { -1, 0, 1 } ) {
        auto &cell = view.terrain.cells[{ x, 0 }];
        cell.first = "t_floor";
        cell.light = lit_level::LIT;
    }
    auto &target = view.terrain.cells.at( { 1, 0 } );
    const auto draw = [&]() {
        ++view.terrain.version;
        view.pose_time = view.creature_time = std::chrono::steady_clock::now();
        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui::NewFrame();
        view.draw( "" );
        ImGui::Render();
        ImGui_ImplSDLRenderer3_RenderDrawData( ImGui::GetDrawData(), renderer.get() );
        SDL_RenderPresent( renderer.get() );
        const int size = tilecontext->get_tile_width() * view.zoom / 16;
        const int x = ( surface->w + size ) / 2;
        REQUIRE( size > 0 );
        REQUIRE( x + size <= surface->w );
        REQUIRE( size <= surface->h / 2 );
        std::string pixels;
        for( int y = surface->h / 2 - size; y < ( surface->h + size ) / 2; ++y ) {
            pixels.append( static_cast<const char *>( surface->pixels ) + y * surface->pitch + x * 4, size * 4 );
        }
        return pixels;
    };
    const auto empty = draw();
    target.item = "xs_boots";
    const auto boots = draw();
    CHECK( boots.compare( empty ) != 0 );
    target.item = "boots";
    CHECK( draw().compare( boots ) == 0 );
    target.item = "m1911";
    const auto standard = draw();
    target.item_variant = "m1911_MEU";
    const auto variant = draw();
    CHECK( standard.compare( variant ) != 0 );
    const auto scene = capture_peer_scene( view, view.players, false );
    const auto weapon = std::find_if( scene.sprites.begin(), scene.sprites.end(), []( const auto &s ) {
        return s.kind == fp3d_snapshot::sprite_kind::item;
    } );
    REQUIRE( weapon != scene.sprites.end() );
    const auto *style = set->find_tile_type( "m1911_var_m1911_MEU" );
    REQUIRE( style );
    CHECK( fp3d_materials::resolve_sprite( *set, *weapon, SPRING ) == style );
    target.item_variant.clear();
    target.item = "m1911_var_m1911_MEU";
    CHECK( draw().compare( variant ) == 0 );
    target.item.clear();

    fp3d_materials::set_tileset( set, renderer );
    const auto icon = [&]( const fp3d_vehicle::part_view &part ) {
        auto texture = fp3d_materials::vehicle_icon( part );
        REQUIRE( texture );
        REQUIRE( SDL_SetRenderTarget( renderer.get(), texture.get() ) );
        SDL_Surface_Ptr frame( SDL_RenderReadPixels( renderer.get(), nullptr ) );
        REQUIRE( SDL_SetRenderTarget( renderer.get(), nullptr ) );
        REQUIRE( frame );
        return std::string( static_cast<const char *>( frame->pixels ), frame->pitch * frame->h );
    };
    std::string closed;
    for( const auto state : { peer_tile::part_state::normal, peer_tile::part_state::open,
                              peer_tile::part_state::broken } ) {
        const std::string suffix = state == peer_tile::part_state::normal ? "" :
                                   state == peer_tile::part_state::open ? "_open" : "_broken";
        CAPTURE( suffix );
        target.vehicle = "vp_door#front";
        target.vehicle_state = state;
        const auto pixels = draw();
        CHECK( pixels.compare( empty ) != 0 );
        target.vehicle_state = peer_tile::part_state::normal;
        target.vehicle = "vp_door_front" + suffix;
        CHECK( pixels.compare( draw() ) == 0 );
        if( suffix.empty() ) {
            closed = pixels;
        } else {
            CHECK( pixels.compare( closed ) != 0 );
        }
        fp3d_vehicle::part_view door;
        door.id = "door";
        door.variant = "front";
        door.open = state == peer_tile::part_state::open;
        door.broken = state == peer_tile::part_state::broken;
        fp3d_vehicle::part_view reference;
        reference.id = "door_front" + suffix;
        CHECK( icon( door ).compare( icon( reference ) ) == 0 );
    }
    target.vehicle.clear();
    auto &mount = view.creatures[5];
    mount.id = 5;
    mount.x = 1.5;
    mount.y = .5;
    mount.layers = { "mon_horse" };
    const auto standing = draw();
    mount.effects = { "ridden" };
    const auto ridden = draw();
    CHECK( standing.compare( ridden ) != 0 );
    mount.effects.clear();
    mount.layers = { "rid_mon_horse" };
    CHECK( draw().compare( ridden ) == 0 );
    if( const char *path = std::getenv( "CDDA_TEST_WORLD_BMP" ) ) {
        mount.layers = { "mon_horse" };
        mount.effects = { "ridden" };
        auto &door = view.terrain.cells.at( { -1, 0 } );
        door.vehicle = "vp_door#front";
        door.vehicle_state = peer_tile::part_state::open;
        auto &floor = view.terrain.cells[{ 0, -1 }];
        floor.first = "t_floor";
        floor.light = lit_level::LIT;
        floor.item = "m1911";
        floor.item_variant = "m1911_MEU";
        draw();
        CHECK( SDL_SaveBMP( surface.get(), path ) );
    }
}

TEST_CASE( "guest_world_tiles_match_resolved_styles_and_states", "[.][mp_world_tiles]" )
{
    with_guest_tiles( check_world_tiles );
}

TEST_CASE( "guest_draws_monster_health_and_visible_badges", "[.][peer_badge_tiles]" )
{
    using namespace fp3d_multiplayer;
    SDL_Surface_Ptr surface( SDL_CreateSurface( 512, 256, SDL_PIXELFORMAT_RGBA32 ) );
    REQUIRE( surface );
    SDL_Renderer_Ptr renderer( SDL_CreateSoftwareRenderer( surface.get() ) );
    REQUIRE( renderer );
    tileset_cache cache;
    GeometryRenderer_Ptr geometry = std::make_unique<DefaultGeometryRenderer>();
    restore_on_out_of_scope restore_tiles( tilecontext );
    tilecontext = std::make_shared<cata_tiles>( renderer, geometry, cache );
    restore_on_out_of_scope restore_names( TILESETS );
    const char *udp = std::getenv( "CDDA_TEST_UDP_TILESET" );
    const std::string pack = udp ? "UNDEAD_PEOPLE_BASE" : "UltimateCataclysm";
    TILESETS.insert_or_assign( pack, udp ? cata_path( cata_path::root_path::unknown, udp ) :
                               PATH_INFO::gfxdir() / pack );
    tilecontext->load_tileset( pack, false, false, false );
    REQUIRE( tilecontext->is_valid() );
    tilecontext->set_draw_scale( 16 );
    on_out_of_scope release( [] { fp3d_materials::release(); } );
    ImGui::CreateContext();
    on_out_of_scope destroy( [] { ImGui::DestroyContext(); } );
    REQUIRE( ImGui_ImplSDLRenderer3_Init( renderer.get() ) );
    on_out_of_scope shutdown( [] { ImGui_ImplSDLRenderer3_Shutdown(); } );
    ImGui::GetIO().IniFilename = nullptr;
    ImGui::GetIO().DisplaySize = ImVec2( 512, 256 );
    ImGui_ImplSDLRenderer3_NewFrame();
    ImGui::NewFrame();
    const auto art = [&]( const std::string &name, lit_level light = lit_level::LIT ) {
        auto &list = *ImGui::GetBackgroundDrawList();
        const int first = list.VtxBuffer.Size;
        tilecontext->draw_peer_tile( list, name, 0, 0, 32, false, light, false );
        REQUIRE( list.VtxBuffer.Size >= first + 4 );
        int cmd = list.CmdBuffer.Size - 1;
        while( cmd >= 0 && !list.CmdBuffer[cmd].ElemCount ) {
            --cmd;
        }
        REQUIRE( cmd >= 0 );
        return list.CmdBuffer[cmd].GetTexID();
    };
    auto &geometry_list = *ImGui::GetBackgroundDrawList();
    const auto monster_vertices = [&]( int frame, bool left ) {
        const int first = geometry_list.VtxBuffer.Size;
        tilecontext->draw_peer_tile( geometry_list, "mon_zombie", 64, 32, 32, left, lit_level::LOW,
                                     false, nullptr, TILE_CATEGORY::MONSTER, 75, -1, -1, frame );
        return geometry_list.VtxBuffer.Size - first;
    };
    const int standing = monster_vertices( -1, false );
    REQUIRE( standing >= 4 );
    CHECK( monster_vertices( 2, false ) > standing );
    CHECK( monster_vertices( 4, true ) > standing );
    const int before_water = geometry_list.VtxBuffer.Size;
    tilecontext->draw_peer_water( geometry_list, "t_floor", point_abs_ms( 4, 7 ), point( 0, 0 ),
                                  32, lit_level::LIT, false );
    CHECK( geometry_list.VtxBuffer.Size == before_water );
    tilecontext->draw_peer_water( geometry_list, "t_water_sh", point_abs_ms( 4, 7 ), point( 0, 0 ),
                                  32, lit_level::LIT, false );
    CHECK( geometry_list.VtxBuffer.Size > before_water );
    const auto alert = art( "overlay_hostile_sees_player" );
    std::string bleed_id;
    REQUIRE( tilecontext->find_overlay_looks_like( true, "effect_bleed", "", bleed_id ) );
    const auto bleed = art( bleed_id );
    // An actor permitted ahead of the map has no current terrain light sample.
    const auto dim_bleed = art( bleed_id, lit_level::LOW );
    const auto revive = art( "zombie_revival_indicator" );
    ImGui::Render();
    peer_view view;
    restore_on_out_of_scope restore_peer( peer_view::presented );
    restore_on_out_of_scope restore_icons( show_creature_overlay_icons );
    view.death_tick = 1; // Draw the world without handling input.
    view.terrain.version = 1;
    auto &self = view.players.emplace_back();
    self.id = 1;
    self.x = self.y = .5;
    self.layers = { "player_male" };
    auto &floor = view.terrain.cells[{ 1, 0 }];
    floor.first = "t_floor";
    floor.light = lit_level::LIT;
    auto &body = view.terrain.cells[{ -1, 0 }];
    body.first = "t_floor";
    body.item = "corpse_mon_zombie";
    body.revivable = true;
    auto &actor = view.creatures[75];
    actor.id = 75;
    actor.x = 1.5;
    actor.y = .5;
    actor.layers = { "mon_zombie" };
    actor.attitude = "hostile";
    actor.sees_player = true;
    actor.effects = { "bleed" };
    actor.health = 40;
    actor.speed = 100;
    actor.max_health = 100;
    actor.hit_bar = true;
    const auto draw = [&]( bool icons, bool visible, bool map_behind = false ) {
        show_creature_overlay_icons = icons;
        floor.remembered = !visible || map_behind;
        body.remembered = !visible;
        view.pose_time = view.creature_time = std::chrono::steady_clock::now();
        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui::NewFrame();
        view.draw( "" );
        ImGui::Render();
        auto *data = ImGui::GetDrawData();
        bool saw_alert = false;
        bool saw_bleed = false;
        bool saw_revive = false;
        bool saw_bar = false;
        for( const auto *list : data->CmdLists ) {
            for( const auto &cmd : list->CmdBuffer ) {
                saw_alert |= cmd.GetTexID() == alert;
                saw_bleed |= cmd.GetTexID() == ( map_behind ? dim_bleed : bleed );
                saw_revive |= cmd.GetTexID() == revive;
            }
            for( const auto &v : list->VtxBuffer ) {
                saw_bar |= v.col == IM_COL32( 237, 163, 62, 255 );
            }
        }
        CHECK( saw_alert == ( icons && visible && !actor.outfit ) );
        CHECK( saw_bleed == ( icons && visible ) );
        CHECK( saw_revive == visible );
        CHECK( saw_bar == ( visible && !actor.outfit ) );
        ImGui_ImplSDLRenderer3_RenderDrawData( data, renderer.get() );
        SDL_RenderPresent( renderer.get() );
        return data->TotalVtxCount;
    };
    const override_option animations( "ANIMATIONS", "true" );
    const override_option scrolling( "ANIMATION_SCT", "true" );
    view.add_hit( 75, 40, 60, 100 );
    view.add_hit( 0, 4, 46, 50 );
    view.captions.vSCT.emplace_back( point( 1, 0 ), direction::EAST,
                                    get_hp_bar( 40, 100, true ).first, m_good );
    view.caption_clock.reveal_new( view.captions );
    view.caption_time = std::chrono::steady_clock::now();
    draw( true, true );
    REQUIRE( view.caption_lines.size() == 1 );
    CHECK( view.caption_lines.front().first == "||" );
    CHECK( view.caption_lines.front().second.empty() );
    draw( false, true );
    const override_option hidden_text( "ANIMATION_SCT", "false" );
    draw( true, false );
    CHECK( view.caption_lines.empty() );
    const override_option gait( "FP3D_CREATURE_ANIMATION", "true" );
    const int still = draw( false, true );
    actor.x += .25;
    CHECK( draw( false, true ) > still );
    const override_option frozen( "FP3D_CREATURE_ANIMATION", "false" );
    CHECK( draw( false, true ) == still );
    // A vehicle may carry the viewer beyond the reliable map between updates.
    const auto rider = [&]( bool visible ) {
        draw( true, visible, true );
        const auto scene = capture_peer_scene( view, view.players, true );
        CHECK( std::any_of( scene.sprites.begin(), scene.sprites.end(), []( const auto &s ) {
            return s.id == "mon_zombie";
        } ) == visible );
        CHECK_FALSE( view.creature_sprite_visible( actor ) );
        CHECK( floor.remembered );
    };
    view.terrain.vehicle_tick = 23;
    view.creature_tick = 24;
    rider( false );
    self.flags = peer_pose::passenger;
    rider( true );
    view.terrain.vehicle_tick = 24;
    rider( false );
    self.flags = peer_pose::driving;
    actor.motion_tick = 25;
    rider( true );
    actor.z = 1;
    rider( false );
    actor.z = 0;
    self.flags = 0;
    // A clothed NPC has both an outfit and a separate public effects list.
    actor.outfit.emplace();
    actor.outfit->base = "npc_male";
    actor.outfit->male = true;
    actor.layers = { "npc_male" };
    actor.stance = "neutral";
    actor.sees_player = false;
    actor.attitude.clear();
    draw( true, true );
    draw( false, true );
    draw( true, false );
    // An old player sample must disappear along with its overlays, even
    // before the next roster arrives. It can be drawn again on reacquisition.
    auto &mate = view.players.emplace_back();
    mate.id = 42;
    mate.layers = { "player_female" };
    mate.x = 1.5;
    mate.y = .5;
    mate.attack_progress = .5f;
    const auto teammate = [&]( bool seen, bool visible ) {
        draw( false, seen );
        CHECK( view.players.size() == 2 );
        CHECK( view.remote_bars.size() == ( visible ? 1u : 0u ) );
        const auto scene = capture_peer_scene( view, view.players, false );
        CHECK( std::any_of( scene.sprites.begin(), scene.sprites.end(), []( const auto &s ) {
            return s.creature_entity_id == 42;
        } ) == visible );
    };
    teammate( true, true );
    teammate( false, false );
    mate.z = 1;
    teammate( true, false );
    mate.z = 0;
    teammate( true, true );
}

TEST_CASE( "vegetation_uses_world_position_and_wind_rate_without_simulation_ticks",
           "[peer_pixels][vegetation_wind]" )
{
    using namespace fp3d_multiplayer;
    const override_option animations( "ANIMATIONS", "true" );
    const override_option enabled( "FP3D_2D_VEGETATION", "true" );
    const override_option weather( "FP3D_2D_WEATHER", "false" );
    const auto random = rng_get_engine();
    const auto turn = calendar::turn;
    const point_abs_ms pos( -54000, 73000 );
    const ter_str_id tree( "t_tree" );
    const auto cycles = [&]( int speed, int frame_ms ) {
        fp3d_vegetation::wind wind;
        float previous = 0.f;
        bool rising = false;
        int peaks = 0;
        for( int t = 0; t <= 10000; t += frame_ms ) {
            wind.update( t, speed, true );
            const float current = wind.sample( tree.obj(), tree.str(), pos ).bend;
            peaks += rising && current < previous;
            rising = t > 0 && current > previous;
            previous = current;
        }
        return peaks;
    };
    CHECK( cycles( 0, 20 ) == 0 );
    const int breeze = cycles( 5, 20 );
    const int gust = cycles( 40, 20 );
    CHECK( breeze >= 4 );
    CHECK( gust > 2 * breeze );
    CHECK( cycles( 40, 50 ) == gust );
    CHECK( cycles( 80, 20 ) > gust );

    // Both sides of the swing should reach equally far from upright.
    for( const int mph : { 4, 48, 120 } ) {
        CAPTURE( mph );
        fp3d_vegetation::wind wind;
        float left = 0.f;
        float right = 0.f;
        for( int t = 0; t <= 2500; t += 10 ) {
            wind.update( t, mph, true );
            const auto pose = wind.sample( tree.obj(), tree.str(), pos );
            left = std::min( left, pose.bend );
            right = std::max( right, pose.bend );
        }
        CHECK( left < 0.f );
        CHECK( right > 0.f );
        CHECK( right == Approx( -left ).margin( .0001f ) );
        CHECK( right < .05f );
    }
    fp3d_vegetation::wind centered;
    centered.update( 0, 48, true );
    const auto upright = centered.sample( tree.obj(), tree.str(), point_abs_ms( 0, 0 ) );
    CHECK( upright.bend == 0.f );
    CHECK( upright.animated );

    fp3d_vegetation::wind host, guest;
    host.update( 1000, 25, true );
    guest.update( 5000, 25, true );
    peer_tile cell;
    cell.first = "t_tree";
    cell.second = "f_plant_mature";
    cell.pixel_light = 1;
    const auto terrain = [&] { return peer_foliage( guest, cell, pos, false ).bend; };
    const auto planted = [&] { return peer_foliage( guest, cell, pos, true ).bend; };
    REQUIRE( terrain() != 0.f );
    CHECK( peer_foliage( guest, cell, pos, false ).tree );
    CHECK_FALSE( peer_foliage( guest, cell, pos, true ).tree );
    CHECK( terrain() == host.sample( tree.obj(), tree.str(), pos ).bend );
    CHECK( terrain() != peer_foliage( guest, cell, point_abs_ms( -53999, 73000 ), false ).bend );
    CHECK( planted() != 0.f );
    cell.remembered = true;
    CHECK( terrain() == 0.f );
    CHECK( planted() == 0.f );
    cell.remembered = false;
    cell.pixel_light = 2;
    CHECK( terrain() == 0.f );
    cell.pixel_light = -1;
    cell.covered = true;
    CHECK( planted() == 0.f );
    cell.covered = false;
    CHECK( planted() != 0.f );
    {
        const override_option local_off( "FP3D_2D_VEGETATION", "false" );
        guest.update( 5100, 25, true );
        CHECK( terrain() == 0.f );
        CHECK( host.sample( tree.obj(), tree.str(), pos ).bend != 0.f );
    }
    guest.update( 5200, 25, false );
    CHECK( terrain() == 0.f );
    guest.update( 5300, 25, true );
    cell.first = "t_tree_young";
    CHECK( peer_foliage( guest, cell, pos, false ).tree );
    for( const auto &id : { "t_shrub", "t_tree_young", "t_grass_tall", "t_bamboo" } ) {
        CAPTURE( id );
        cell.first = id;
        CHECK( terrain() != 0.f );
    }
    for( const auto &id : { "f_dandelion", "f_cattails", "f_plant_seedling", "f_planter_mature" } ) {
        CAPTURE( id );
        cell.second = id;
        CHECK( planted() != 0.f );
    }
    for( const auto &id : { "t_floor", "t_tree_dead", "t_wall", "t_dirt", "t_grass", "t_grass_white",
                            "t_grass_alien", "t_grass_golf" } ) {
        CAPTURE( id );
        cell.first = id;
        CHECK( terrain() == 0.f );
    }
    for( const auto &id : { "f_plant_seed", "f_planter", "f_table", "f_lilypad" } ) {
        cell.second = id;
        CHECK( planted() == 0.f );
    }
    guest.update( 5400, 0, true );
    CHECK_FALSE( guest.active() );
    const override_option none( "ANIMATIONS", "false" );
    guest.update( 5500, 40, true );
    CHECK_FALSE( guest.active() );
    CHECK( calendar::turn == turn );
    CHECK( ( random == rng_get_engine() ) );
}

TEST_CASE( "guest_pixel_effects_use_visible_host_samples_and_local_options", "[peer_pixels]" )
{
    using namespace fp3d_multiplayer;
    ImGuiContext *previous = ImGui::GetCurrentContext();
    ImGui::CreateContext();
    on_out_of_scope cleanup( [previous] {
        ImGui::DestroyContext();
        ImGui::SetCurrentContext( previous );
    } );
    ImGui::GetIO().IniFilename = nullptr;
    ImGui::GetIO().DisplaySize = ImVec2( 256, 256 );
    unsigned char *data;
    int width, height;
    ImGui::GetIO().Fonts->GetTexDataAsRGBA32( &data, &width, &height );
    ImGui::NewFrame();
    auto &list = *ImGui::GetBackgroundDrawList();
    const override_option animation( "ANIMATIONS", "true" );
    const override_option weather( "FP3D_2D_WEATHER", "false" );
    const override_option lightning( "FP3D_2D_LIGHTNING", "false" );
    const override_option lighting( "FP3D_2D_LIGHTING", "false" );
    const override_option tint( "FP3D_2D_TIME_TINT", "false" );
    peer_environment env;
    env.weather = "thunder";
    env.lightning = true;
    peer_tile cell;
    cell.pixel_light = 3;
    const auto draw = [&]( int z ) {
        const int before = list.VtxBuffer.Size;
        fp3d_pixel_effects::storm_clock clock;
        peer_pixels pixels( env, z, 32, clock );
        pixels.add( cell, point_abs_ms( -54000, 73000 ), point( 32, 32 ) );
        pixels.draw( list );
        return list.VtxBuffer.Size - before;
    };
    CHECK( draw( 0 ) == 0 );
    for( const auto *key : { "FP3D_2D_WEATHER", "FP3D_2D_LIGHTNING", "FP3D_2D_TIME_TINT" } ) {
        CAPTURE( key );
        const override_option enabled( key, "true" );
        CHECK( draw( 0 ) > 0 );
        CHECK( draw( -1 ) == 0 );
        cell.remembered = true;
        CHECK( draw( 0 ) == 0 );
        cell.remembered = false;
        if( std::string( key ) != "FP3D_2D_TIME_TINT" ) {
            cell.pixel_light = 2;
            CHECK( draw( 0 ) == 0 );
            cell.pixel_light = 3;
        }
    }
    const override_option lamps( "FP3D_2D_LIGHTING", "true" );
    const int unlit = draw( -1 );
    cell.pixel_light |= 48 << 13;
    const int begin = list.VtxBuffer.Size;
    CHECK( draw( -1 ) > unlit );
    bool gradient = false;
    for( int i = begin; i + 3 < list.VtxBuffer.Size; i += 4 ) {
        gradient |= list.VtxBuffer[i].col != list.VtxBuffer[i + 2].col;
    }
    CHECK( gradient );
    cell.remembered = true;
    CHECK( draw( -1 ) == 0 );
    ImGui::Render();
}

TEST_CASE( "solo_and_host_pixel_lighting_share_the_guest_light_sample", "[peer_pixels]" )
{
    clear_map();
    clear_avatar();
    auto &here = get_map();
    const tripoint_bub_ms p( 65, 65, 0 );
    here.build_map_cache( 0, true );
    auto snapshot = std::make_unique<level_cache>( here.get_cache_ref( 0 ) );
    auto &cache = *snapshot;
    const override_option light( "FP3D_2D_LIGHTING", "true" );
    const override_option weather( "FP3D_2D_WEATHER", "false" );
    const override_option tint( "FP3D_2D_TIME_TINT", "false" );
    const override_option lightning( "FP3D_2D_LIGHTNING", "false" );
    cache.sm[p.x()][p.y()] = 63.f;
    const int sample = fp3d_pixel_effects::sample_light( here, cache, p );
    CHECK( ( ( sample >> 13 ) & 63 ) == 48 );
    CHECK( bool( sample & 1 ) == bool( cache.outside_cache[p.x()][p.y()] ) );
    fp3d_pixel_effects::storm_clock clock;
    fp3d_pixel_effects::frame frame( 32, 32, false, 0, clock, false );
    frame.add_source( here, cache, p );
    frame.add( here, cache, p, point::zero );
    int quads = 0;
    bool gradient = false;
    frame.visit_quads( [&]( const SDL_Vertex *v ) {
        ++quads;
        gradient |= v[0].color.a != v[2].color.a;
    } );
    CHECK( gradient );
    CHECK( quads > 0 );
}

TEST_CASE( "guest_floor_edges_and_mouse_picking_share_one_pixel_grid", "[peer_floor_grid]" )
{
    for( const double eye : { -4000000.875, -1.03125, .0, .0078125, .499999, 1.5, 4000000.125 } ) {
        for( const int span : { 8, 18, 32, 50, 64, 90, 126, 384 } ) {
            for( const double center : { 960., 959.5 } ) {
                CAPTURE( eye, span, center );
                const fp3d_peer_grid::axis axis( eye, center, span );
                CHECK( std::abs( axis.screen( eye ) - center ) <= .5001 );
                for( int i = -3; i <= 3; ++i ) {
                    const int cell = static_cast<int>( std::floor( eye ) ) + i;
                    const float left = axis.screen( cell );
                    CHECK( left == std::floor( left ) );
                    CHECK( left + span == axis.screen( cell + 1 ) );
                    CHECK( axis.pick( left ) == cell );
                    CHECK( axis.pick( left - .01 ) == cell - 1 );
                    CHECK( axis.pick( left + span - .01 ) == cell );
                }
            }
        }
    }
}

TEST_CASE( "guest_city_block_art_resolves_across_visibility_changes", "[.][city_block_art]" )
{
    SDL_Surface_Ptr surface( SDL_CreateSurface( 512, 256, SDL_PIXELFORMAT_RGBA32 ) );
    REQUIRE( surface );
    SDL_Renderer_Ptr renderer( SDL_CreateSoftwareRenderer( surface.get() ) );
    REQUIRE( renderer );
    tileset_cache cache;
    GeometryRenderer_Ptr geometry = std::make_unique<DefaultGeometryRenderer>();
    restore_on_out_of_scope restore_tiles( tilecontext );
    struct city_tiles : cata_tiles {
        using cata_tiles::cata_tiles;
        using cata_tiles::find_tile_looks_like;
    };
    auto tiles = std::make_shared<city_tiles>( renderer, geometry, cache );
    tilecontext = tiles;
    restore_on_out_of_scope restore_names( TILESETS );
    const std::string pack = "MshockXottoplus";
    TILESETS.insert_or_assign( pack, PATH_INFO::gfxdir() / "MshockXotto+" );
    tilecontext->load_tileset( pack, false, false, false );
    REQUIRE( tilecontext->is_valid() );
    tilecontext->set_draw_scale( 16 );
    on_out_of_scope release( [] { fp3d_materials::release(); } );
    ImGui::CreateContext();
    on_out_of_scope destroy( [] { ImGui::DestroyContext(); } );
    REQUIRE( ImGui_ImplSDLRenderer3_Init( renderer.get() ) );
    on_out_of_scope shutdown( [] { ImGui_ImplSDLRenderer3_Shutdown(); } );
    ImGui::GetIO().IniFilename = nullptr;
    ImGui::GetIO().DisplaySize = ImVec2( 512, 256 );
    const auto frame = [&]() {
        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui::NewFrame();
    };
    // Raw vehicle fallback names have no vp_ prefix, and may be shorter than it.
    CHECK_NOTHROW( tiles->find_tile_looks_like( "x", TILE_CATEGORY::VEHICLE_PART, "" ) );
    frame();
    size_t count = 0;
    size_t rendered = 0;
    const auto draw = [&]( const std::string &name, TILE_CATEGORY category ) {
        CAPTURE( name );
        const bool connected = category == TILE_CATEGORY::TERRAIN || category == TILE_CATEGORY::FURNITURE ||
                               category == TILE_CATEGORY::FIELD || category == TILE_CATEGORY::TRAP;
        for( const auto level : { lit_level::LIT, lit_level::LOW, lit_level::MEMORIZED } ) {
            auto &list = *ImGui::GetBackgroundDrawList();
            const int before = list.VtxBuffer.Size;
            tilecontext->draw_peer_tile( list, name, 0, 0, 32, false, level, false, nullptr, category,
                                         1, connected ? count % 16 : -1 );
            if( list.VtxBuffer.Size > before ) {
                ++rendered;
                for( int i = before; i < list.VtxBuffer.Size; ++i ) {
                    const auto &uv = list.VtxBuffer[i].uv;
                    REQUIRE( std::isfinite( uv.x ) );
                    REQUIRE( std::isfinite( uv.y ) );
                }
            }
            if( ++count % 512 == 0 ) {
                ImGui::EndFrame();
                frame();
            }
        }
    };
    for( size_t i = 0; i < ter_t::count(); ++i ) {
        draw( ter_id( i ).id().str(), TILE_CATEGORY::TERRAIN );
    }
    for( size_t i = 0; i < furn_t::count(); ++i ) {
        draw( furn_id( i ).id().str(), TILE_CATEGORY::FURNITURE );
    }
    for( size_t i = 0; i < trap::count(); ++i ) {
        draw( trap_id( i ).id().str(), TILE_CATEGORY::TRAP );
    }
    for( size_t i = 0; i < field_type::count(); ++i ) {
        draw( field_type_id( i ).id().str(), TILE_CATEGORY::FIELD );
    }
    for( const auto &type : MonsterGenerator::generator().get_all_mtypes() ) {
        draw( type.id.str(), TILE_CATEGORY::MONSTER );
    }
    for( const auto &part : vehicles::parts::get_all() ) {
        draw( "vp_" + part.id.str(), TILE_CATEGORY::VEHICLE_PART );
        for( const auto &variant : part.variants ) {
            draw( "vp_" + part.id.str() + vehicles::variant_separator + variant.first,
                  TILE_CATEGORY::VEHICLE_PART );
        }
    }
    ImGui::EndFrame();
    CHECK( rendered > 1000 );
}

TEST_CASE( "guest_draws_sewer_materials_in_low_light", "[.][sewer_tiles]" )
{
    SDL_Surface_Ptr surface( SDL_CreateSurface( 512, 128, SDL_PIXELFORMAT_RGBA32 ) );
    REQUIRE( surface );
    SDL_Renderer_Ptr renderer( SDL_CreateSoftwareRenderer( surface.get() ) );
    REQUIRE( renderer );
    tileset_cache cache;
    GeometryRenderer_Ptr geometry = std::make_unique<DefaultGeometryRenderer>();
    restore_on_out_of_scope restore_tiles( tilecontext );
    tilecontext = std::make_shared<cata_tiles>( renderer, geometry, cache );
    restore_on_out_of_scope restore_names( TILESETS );
    const char *udp = std::getenv( "CDDA_TEST_UDP_TILESET" );
    const std::string pack = udp ? "MSX++UnDeadPeopleEdition" : "UltimateCataclysm";
    TILESETS.insert_or_assign( pack, udp ? cata_path( cata_path::root_path::unknown, udp ) :
                               PATH_INFO::gfxdir() / pack );
    tilecontext->load_tileset( pack, false, false, false );
    REQUIRE( tilecontext->is_valid() );
    on_out_of_scope release( [] { fp3d_materials::release(); } );
    ImGui::CreateContext();
    on_out_of_scope destroy( [] { ImGui::DestroyContext(); } );
    REQUIRE( ImGui_ImplSDLRenderer3_Init( renderer.get() ) );
    on_out_of_scope shutdown( [] { ImGui_ImplSDLRenderer3_Shutdown(); } );
    ImGui::GetIO().IniFilename = nullptr;
    ImGui::GetIO().DisplaySize = ImVec2( 512, 128 );
    ImGui_ImplSDLRenderer3_NewFrame();
    ImGui::NewFrame();
    auto &list = *ImGui::GetBackgroundDrawList();
    const auto draw = [&]( const std::string &id, TILE_CATEGORY category, int mask, int row ) {
        const int first = list.VtxBuffer.Size;
        tilecontext->draw_peer_tile( list, id, mask * 32, row * 32, 32, false, lit_level::LOW, false,
                                     nullptr, category, 0, mask );
        REQUIRE( list.VtxBuffer.Size >= first + 4 );
        // Software rendering can place each sprite in its own texture with identical UVs.
        int cmd = list.CmdBuffer.Size - 1;
        while( cmd >= 0 && !list.CmdBuffer[cmd].ElemCount ) {
            --cmd;
        }
        REQUIRE( cmd >= 0 );
        const auto uv = list.VtxBuffer.back().uv;
        return std::make_tuple( list.CmdBuffer[cmd].GetTexID(), uv.x, uv.y );
    };
    if( !udp ) {
        for( const auto *id : { "t_sewage", "t_sewage_pipe", "t_soil", "t_metal_floor", "t_grate",
                                "t_concrete_wall" } ) {
            CAPTURE( id );
            const auto center = draw( id, TILE_CATEGORY::TERRAIN, 15, 0 );
            CHECK( center != draw( id, TILE_CATEGORY::TERRAIN, 3, 0 ) );
        }
        for( const auto *id : { "t_manhole", "t_manhole_cover", "t_ladder_up", "t_stairs_down",
                                "t_stairs_up", "t_thconc_floor" } ) {
            CAPTURE( id );
            draw( id, TILE_CATEGORY::TERRAIN, 0, 0 );
        }
    }
    const auto check_art = [&]( const std::string &id, TILE_CATEGORY category, int row ) {
        CAPTURE( id, pack );
        const auto center = draw( id, category, 15, row );
        for( int mask = 0; mask < 15; ++mask ) {
            CAPTURE( mask );
            const auto shape = draw( id, category, mask, row );
            CHECK( shape != center );
        }
    };
    // Probe the actual atlas rectangle used by the guest. A blue texel just outside
    // a grey floor contributes whenever bilinear filtering crosses either edge.
    const auto floor_quad = [&]( int span ) {
        const int first = list.VtxBuffer.Size;
        tilecontext->draw_peer_tile( list, "t_floor", 0, 0, span, false, lit_level::LIT, false,
                                     nullptr, TILE_CATEGORY::TERRAIN, 0, 15 );
        REQUIRE( list.VtxBuffer.Size >= first + 4 );
        int cmd = list.CmdBuffer.Size - 1;
        while( cmd >= 0 && !list.CmdBuffer[cmd].ElemCount ) {
            --cmd;
        }
        REQUIRE( cmd >= 0 );
        return std::make_tuple( reinterpret_cast<SDL_Texture *>( list.CmdBuffer[cmd].GetTexID() ),
                                list.VtxBuffer[list.VtxBuffer.Size - 4], list.VtxBuffer[list.VtxBuffer.Size - 2] );
    };
    const auto [atlas, first, last] = floor_quad( 32 );
    SDL_ScaleMode original;
    REQUIRE( SDL_GetTextureScaleMode( atlas, &original ) );
    REQUIRE( SDL_SetTextureScaleMode( atlas, SDL_SCALEMODE_LINEAR ) );
    for( int span : { 32, 50, 64, 90, 126, 384 } ) {
        CAPTURE( pack, span );
        const auto [tex, a, b] = floor_quad( span );
        REQUIRE( tex == atlas );
        const auto check_edge = [&]( float lo, float hi, float u, float v, float width, int pixels ) {
            const float first_sample = ( u + ( v - u ) * .5f / width - lo ) * pixels;
            const float last_sample = ( hi - v + ( v - u ) * .5f / width ) * pixels;
            CHECK( first_sample >= .499f );
            CHECK( last_sample >= .499f );
            if( span == 32 ) {
                CHECK( u == lo );
                CHECK( v == hi );
            }
        };
        check_edge( first.uv.x, last.uv.x, a.uv.x, b.uv.x, b.pos.x - a.pos.x, tex->w );
        check_edge( first.uv.y, last.uv.y, a.uv.y, b.uv.y, b.pos.y - a.pos.y, tex->h );
    }
    REQUIRE( SDL_SetTextureScaleMode( atlas, original ) );
    check_art( "f_counter", TILE_CATEGORY::FURNITURE, 1 );
    check_art( "f_table", TILE_CATEGORY::FURNITURE, 2 );
    check_art( "fd_acid", TILE_CATEGORY::FIELD, 3 );
    if( udp ) {
        check_art( "tr_pit", TILE_CATEGORY::TRAP, 0 );
    } else {
        check_art( "fd_sludge_int1", TILE_CATEGORY::FIELD, 0 );
    }
    ImGui::Render();
    ImGui_ImplSDLRenderer3_RenderDrawData( ImGui::GetDrawData(), renderer.get() );
    SDL_RenderPresent( renderer.get() );
}

TEST_CASE( "gun bench selects a carried part and confirms only on Done", "[.][gun_bench_ui]" )
{
    const auto previous = TranslationManager::GetInstance().GetCurrentLanguage();
    on_out_of_scope restore_language( [&]() { set_language( previous ); } );
    set_language( "zh_CN" );
    clear_map();
    clear_avatar();
    avatar &you = get_avatar();
    you.set_skill_level( skill_id( "gun" ), 7 );
    you.set_skill_level( skill_id( "rifle" ), 7 );
    REQUIRE( you.wear_item( item( itype_id( "debug_backpack" ) ), false ) );
    you.set_wielded_item( item( itype_id( "ak47" ) ) );
    auto gun = you.get_wielded_item();
    for( const char *id : { "sights_mount", "rail_mount", "rail_laser_sight" } ) {
        item part{ itype_id( id ) };
        REQUIRE( gun->is_gunmod_compatible( part ).success() );
        REQUIRE( gun->put_in( part, pocket_type::MOD ).success() );
    }
    SDL_Surface_Ptr surface( SDL_CreateSurface( 1440, 900, SDL_PIXELFORMAT_RGBA32 ) );
    REQUIRE( surface );
    SDL_Renderer_Ptr renderer( SDL_CreateSoftwareRenderer( surface.get() ) );
    REQUIRE( renderer );
    tileset_cache cache;
    GeometryRenderer_Ptr geometry = std::make_unique<DefaultGeometryRenderer>();
    restore_on_out_of_scope restore_tiles( tilecontext );
    tilecontext = std::make_shared<cata_tiles>( renderer, geometry, cache );
    restore_on_out_of_scope restore_names( TILESETS );
    TILESETS.insert_or_assign( "UltimateCataclysm", PATH_INFO::gfxdir() / "UltimateCataclysm" );
    const auto tiles = cache.load_tileset( "UltimateCataclysm", renderer, false, false, false, true );
    REQUIRE( tiles );
    fp3d_materials::set_tileset( tiles, renderer );
    on_out_of_scope release( [] { fp3d_materials::release(); } );

    ImGui::CreateContext();
    on_out_of_scope destroy( [] { ImGui::DestroyContext(); } );
    REQUIRE( ImGui_ImplSDLRenderer3_Init( renderer.get() ) );
    on_out_of_scope shutdown( [] { ImGui_ImplSDLRenderer3_Shutdown(); } );
    auto &io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = ImVec2( 1440, 900 );
    const auto font = std::getenv( "CDDA_BENCH_TEST_FONT" );
    REQUIRE( io.Fonts->AddFontFromFileTTF( font ? font : "data/font/unifont.ttf", 21.f, nullptr,
                                          io.Fonts->GetGlyphRangesChineseFull() ) );
    gun->ammo_set( gun->ammo_default(), 20 );
    REQUIRE( gun->ammo_remaining() == 20 );
    fp3d_gun_bench bench;
    bench.stats = fp3d_gun_stats::capture( *gun, you );
    CHECK( bench.stats.rounds == 20 );
    CHECK( bench.stats.range > 0 );
    CHECK( bench.stats.damage > 0 );
    bench.slots = fp3d_gun_slots( *gun );
    bench.name = gun->tname();
    bench.type = gun->typeId().str();
    for( const char *id : { "red_dot_sight", "holo_sight", "rifle_scope", "acog_scope" } ) {
        auto loc = you.i_add( item( itype_id( id ) ) );
        REQUIRE( loc );
        if( const auto offer = realtime::offer_gunmod( you, gun, loc ) ) {
            bench.choices.push_back( { loc->type->gunmod->location.str(), loc->tname(), id, "", *offer, loc } );
        }
    }
    REQUIRE( bench.choices.size() >= 2 );
    bench.open();
    const auto it = std::find_if( bench.slots.begin(), bench.slots.end(), []( const auto &slot ) {
        return slot.first == "sights";
    } );
    REQUIRE( it != bench.slots.end() );
    const int index = std::distance( bench.slots.begin(), it );
    const auto frame = [&]() {
        SDL_SetRenderDrawColor( renderer.get(), 17, 20, 25, 255 );
        SDL_RenderClear( renderer.get() );
        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui::NewFrame();
        const auto render_bench = [&]() {
            const fp3d_survival_style::scoped_theme theme( 1 );
            ImGui::SetNextWindowPos( { 0, 0 } );
            ImGui::SetNextWindowSize( io.DisplaySize );
            ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, { 14, 12 } );
            ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, { 7, 5 } );
            ImGui::PushStyleVar( ImGuiStyleVar_ItemSpacing, { 8, 6 } );
            ImGui::Begin( "bench", nullptr, ImGuiWindowFlags_NoTitleBar );
            const bool submit = bench.draw( false );
            ImGui::End();
            ImGui::PopStyleVar( 3 );
            return submit;
        };
        const bool submit = render_bench();
        ImGui::Render();
        ImGui_ImplSDLRenderer3_RenderDrawData( ImGui::GetDrawData(), renderer.get() );
        SDL_RenderPresent( renderer.get() );
        return submit;
    };
    const auto click = [&]( float x, float y ) {
        io.AddMousePosEvent( x, y );
        io.AddMouseButtonEvent( 0, true );
        CHECK_FALSE( frame() );
        io.AddMouseButtonEvent( 0, false );
        return frame();
    };
    frame();
    frame();
    const int columns = ( bench.slots.size() + 1 - index % 2 ) / 2;
    const float canvas = 1412 - 13 * 21 - 8;
    const float x = 1426 - canvas * .5f + canvas * .96f * ( ( index / 2 + .5f ) / columns - .5f );
    CHECK_FALSE( click( x, index % 2 ? 715 : 135 ) );
    frame();
    auto &popups = ImGui::GetCurrentContext()->OpenPopupStack;
    REQUIRE_FALSE( popups.empty() );
    auto pos = popups.back().Window->Pos;
    if( const auto path = std::getenv( "CDDA_BENCH_MENU_BMP" ) ) {
        CHECK( SDL_SaveBMP( surface.get(), path ) );
    }
    CHECK_FALSE( click( pos.x + 55, pos.y + 58 ) );
    frame();
    REQUIRE( bench.selected >= 0 );
    CHECK( bench.mount == index );
    CHECK_FALSE( you.activity );
    if( const auto path = std::getenv( "CDDA_BENCH_SCREEN_BMP" ) ) {
        CHECK( SDL_SaveBMP( surface.get(), path ) );
    }
    CHECK( click( 1360, 845 ) );
    CHECK_FALSE( bench.active );
    bench.open();
    frame();
    CHECK_FALSE( click( 32, 29 ) );
    CHECK_FALSE( bench.active );
    CHECK_FALSE( you.activity );
}

TEST_CASE( "nearby_sidebar_keeps_the_selected_creature_in_view", "[fp3d][nearby_sidebar]" )
{
    using namespace fp3d_nearby;
    for( const int width : { 640, 960, 1920, 3440 } ) {
        for( const int x : { 10, width / 2, width - 10 } ) {
            const location at{ tripoint::zero, point( x, 100 ) };
            const auto dock = sidebar( width, 24, &at );
            CHECK( dock.width <= width * .44f );
            CHECK( ( x < dock.x || x >= dock.x + dock.width ) );
        }
    }

    auto *previous = ImGui::GetCurrentContext();
    auto *context = ImGui::CreateContext();
    ImGui::SetCurrentContext( context );
    on_out_of_scope cleanup( [&]() {
        ImGui::DestroyContext( context );
        ImGui::SetCurrentContext( previous );
    } );
    auto &io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = { 960, 540 };
    io.Fonts->AddFontDefault();
    REQUIRE( io.Fonts->Build() );
    live_list list;
    entry west{ 11, "West", { tripoint( -1, 0, 0 ), point( 150, 250 ) }, 5, 10, "" };
    entry east{ 12, "East", { tripoint( 2, 0, 0 ), point( 890, 250 ) }, 8, 10, "" };
    const auto frame = [&]( std::vector<entry> rows, bool left ) {
        list.update( std::move( rows ) );
        ImGui::NewFrame();
        list.draw();
        const auto *window = ImGui::FindWindowByName( ( "##nearby_live##" + std::to_string( uint64_t( &list ) ) ).c_str() );
        REQUIRE( window );
        CHECK( ( window->Pos.x == 0 ) == left );
        CHECK( window->Size.x < io.DisplaySize.x / 2 );
        CHECK( ImGui::GetBackgroundDrawList()->VtxBuffer.empty() );
        ImGui::Render();
    };
    frame( { west, east }, false );
    io.AddKeyEvent( ImGuiKey_DownArrow, true );
    frame( { west, east }, true );
    io.AddKeyEvent( ImGuiKey_DownArrow, false );
    west.position.delta.x = -5;
    frame( { west, east }, true );
    east.position.pixel.reset();
    frame( { west, east }, false );
    frame( { west }, false );
    frame( {}, false );
}

TEST_CASE( "workbench_reports_leaking_tank_and_battery", "[fp3d][garage_status]" )
{
    vehicle car( vproto_id( "car" ) );
    vehicle_workbench view;
    int tank = -1;
    int battery = -1;
    for( int i = 0; i < car.part_count(); ++i ) {
        auto &part = car.part( i );
        if( part.is_tank() || part.is_battery() ) {
            car.set_hp( part, part.info().durability / 2, false );
            REQUIRE( part.is_leaking() );
            if( part.is_tank() ) {
                tank = i;
            } else {
                battery = i;
            }
        }
    }
    REQUIRE( tank >= 0 );
    REQUIRE( battery >= 0 );
    REQUIRE( car.part( tank ).ammo_set( itype_id( "gasoline" ), 1000 ) > 0 );
    REQUIRE( car.part( battery ).ammo_set( itype_id( "battery" ), 100 ) == 100 );
    view.read_vehicle( get_map(), car );
    REQUIRE_FALSE( view.summary.empty() );
    int checked = 0;
    for( const auto &p : view.parts ) {
        if( p.index == tank || p.index == battery ) {
            CHECK( p.label == car.part( p.index ).name() );
            CHECK( p.detail.find( "<color_red>*</color>" ) != std::string::npos );
            CHECK( p.detail.find( p.index == tank ? "L" : "%" ) != std::string::npos );
            ++checked;
        }
    }
    CHECK( checked == 2 );
    car.set_hp( car.part( tank ), car.part( tank ).info().durability, false );
    view.read_vehicle( get_map(), car );
    for( const auto &p : view.parts ) {
        if( p.index == tank ) {
            CHECK( p.detail.find( "<color_red>*</color>" ) == std::string::npos );
        }
    }
}

TEST_CASE( "workbench_draws_car_tiles_and_routes_mouse_to_mount", "[.][garage_ui]" )
{
    SDL_Surface_Ptr surface( SDL_CreateSurface( 960, 600, SDL_PIXELFORMAT_RGBA32 ) );
    REQUIRE( surface );
    SDL_Renderer_Ptr renderer( SDL_CreateSoftwareRenderer( surface.get() ) );
    REQUIRE( renderer );
    tileset_cache cache;
    GeometryRenderer_Ptr geometry = std::make_unique<DefaultGeometryRenderer>();
    restore_on_out_of_scope restore_tiles( tilecontext );
    tilecontext = std::make_shared<cata_tiles>( renderer, geometry, cache );
    restore_on_out_of_scope restore_names( TILESETS );
    TILESETS.insert_or_assign( "UltimateCataclysm", PATH_INFO::gfxdir() / "UltimateCataclysm" );
    const auto tiles = cache.load_tileset( "UltimateCataclysm", renderer, false, false, false, true );
    REQUIRE( tiles );
    fp3d_materials::set_tileset( tiles, renderer );
    on_out_of_scope release( [] { fp3d_materials::release(); } );

    ImGui::CreateContext();
    on_out_of_scope destroy( [] { ImGui::DestroyContext(); } );
    REQUIRE( ImGui_ImplSDLRenderer3_Init( renderer.get() ) );
    on_out_of_scope shutdown( [] { ImGui_ImplSDLRenderer3_Shutdown(); } );
    auto &io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = ImVec2( 960, 600 );
    ImFontGlyphRangesBuilder glyphs;
    glyphs.AddRanges( io.Fonts->GetGlyphRangesChineseFull() );
    glyphs.AddText( "\u2581\u2583\u2585\u2587\u2588" );
    ImVector<ImWchar> ranges;
    glyphs.BuildRanges( &ranges );
    REQUIRE( io.Fonts->AddFontFromFileTTF( "data/font/unifont.ttf", 16.f, nullptr, ranges.Data ) );
    restore_on_out_of_scope palette( windowsPalette );
    restore_on_out_of_scope colors( get_all_colors() );
    color_loader<SDL_Color>().load( windowsPalette );
    init_colors();
    REQUIRE( fp3d_simple_ui::text_color( c_red ).w > 0.f );
    vehicle car( vproto_id( "car" ) );
    for( int i = 0; i < car.part_count(); ++i ) {
        auto &part = car.part( i );
        if( part.is_tank() || part.is_battery() ) {
            car.set_hp( part, part.info().durability / 2, false );
            part.ammo_set( itype_id( part.is_tank() ? "gasoline" : "battery" ), 1000 );
        }
    }
    vehicle_workbench view;
    view.read_vehicle( get_map(), car );
    REQUIRE( view.parts.size() > 10 );
    view.reveal = false;
    int picked = -2;
    int actions = 0;
    int menu_part = -1;
    auto frame = [&]() {
        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui::NewFrame();
        ImGui::SetNextWindowPos( { 0, 0 } );
        ImGui::SetNextWindowSize( io.DisplaySize );
        ImGui::Begin( "workbench", nullptr, ImGuiWindowFlags_NoTitleBar );
        view.draw( 560, true, [&]( point, int id ) {
            picked = id;
        }, [&]( int id ) {
            ++actions;
            if( id >= 0 ) {
                menu_part = id;
            }
            ImGui::MenuItem( "Test" );
        } );
        ImGui::End();
        ImGui::Render();
        ImGui_ImplSDLRenderer3_RenderDrawData( ImGui::GetDrawData(), renderer.get() );
        SDL_RenderPresent( renderer.get() );
    };
    frame();
    frame();
    CHECK( std::count_if( view.icons.begin(), view.icons.end(), []( const auto &it ) {
        return !!it.second;
    } ) >= 3 );
    if( const auto *path = std::getenv( "CDDA_WORKBENCH_QA_BMP" ) ) {
        CHECK( SDL_SaveBMP( surface.get(), path ) );
    }
    io.AddMousePosEvent( 200, 290 );
    io.AddMouseButtonEvent( 0, true );
    frame();
    CHECK( picked == -1 );
    io.AddMouseButtonEvent( 0, false );
    frame();
    // The fixed power summary occupies one line above the component list.
    io.AddMousePosEvent( 480, 50 + ImGui::GetTextLineHeightWithSpacing() );
    io.AddMouseButtonEvent( 1, true );
    frame();
    REQUIRE( picked >= 0 );
    CHECK( view.cursor == car.part( picked ).mount.raw() );
    CHECK( car.part( picked ).is_leaking() );
    CHECK( actions > 0 );
    CHECK( menu_part == picked );

    io.AddMouseButtonEvent( 1, false );
    frame();
    // Exercise the actual guest dialog with a disabled but inspectable part.
    fp3d_multiplayer::peer_view peer;
    peer.terrain.version = 1;
    peer.terrain.force_full = false;
    peer.terrain.cells[{ 1, 1 }].changed_at = 1;
    peer.job_menu_target.emplace();
    peer.job_menu_target->x = peer.job_menu_target->y = 1;
    peer.job_menu_target->revision = 1;
    peer.job_menu_request = 1;
    peer.inventory_deadline = std::chrono::steady_clock::now() + std::chrono::seconds( 2 );
    peer.receive_job_menu( R"(garage:{"request":1,"offer":1,"car":"Tandem","mx":0,"my":0,)"
                           R"("components":[[0,0,0,"xlframe","",90,false,false,0,0]],"targets":[-1],)"
                           R"("rows":[["i","headlight",false]],"work_details":["Time: 2 min"],"section":"i"})" );
    REQUIRE( peer.menu );
    REQUIRE( peer.job_menu_rows.size() == 1 );
    CHECK_FALSE( peer.job_menu_rows.front().enabled );
    for( int i = 0; i < 2; ++i ) {
        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui::NewFrame();
        peer.menu->draw();
        ImGui::Render();
    }
    CHECK( ImGui::GetDrawData()->TotalVtxCount > 0 );

    // The tank is still there when fuel spills between inspection and reply.
    peer.menu.reset();
    peer.target.reset();
    peer.players.emplace_back();
    REQUIRE( peer.terrain.apply(
                 R"({"base":0,"version":2,"z":0,"cells":[[1,1,"t_pavement","","",0,0,["vp_tank_small",99],0,false]]})", true ) );
    const auto inspect = [&]() {
        peer.job_menu_target.emplace();
        peer.job_menu_target->x = peer.job_menu_target->y = 1;
        peer.job_menu_target->revision = peer.terrain.version;
        peer.job_menu_request = 11;
        peer.inventory_deadline = std::chrono::steady_clock::now() + std::chrono::seconds( 2 );
    };
    const std::string response =
        R"(garage:{"request":11,"offer":11,"rows":[],"car":"ATV","mx":1,"my":0,)"
        R"("components":[[9,1,0,"tank_small","",49,false,false,0,0]],"summary":"Leak",)"
        R"("part_status":[["Tank","Gasoline 8 L",true]],"work_details":[],"search":"","section":"","targets":[]})";
    inspect();
    REQUIRE( peer.terrain.apply(
                 R"({"base":2,"version":3,"z":0,"cells":[[1,1,"t_pavement","","gasoline",0,0,["vp_tank_small",99],0,false]]})", false ) );
    CHECK_FALSE( peer.terrain.current_target( { 1, 1 }, 2 ) );
    CHECK( peer.terrain.same_vehicle( { 1, 1 }, 2 ) );
    peer.receive_job_menu( response );
    REQUIRE( peer.menu );
    REQUIRE( peer.target );
    REQUIRE( peer.terrain.apply(
                 R"({"base":3,"version":4,"z":0,"cells":[[1,1,"t_pavement","","gasoline",23,0,["vp_tank_small",99],0,false]]})", false ) );
    ImGui_ImplSDLRenderer3_NewFrame();
    ImGui::NewFrame();
    peer.menu->draw();
    peer.service_menu( "" );
    ImGui::Render();
    REQUIRE( peer.menu );
    CHECK( ImGui::GetDrawData()->TotalVtxCount > 0 );
    inspect();
    // An identical-looking replacement really must invalidate both the
    // open menu and the late reply, without unread JSON diagnostics.
    REQUIRE( peer.terrain.apply(
                 R"({"base":4,"version":5,"z":0,"cells":[[1,1,"t_pavement","","gasoline",23,0,["vp_tank_small",100],0,false]]})", false ) );
    CHECK_FALSE( peer.terrain.same_vehicle( { 1, 1 }, 4 ) );
    peer.service_menu( "" );
    CHECK_FALSE( peer.menu );
    peer.receive_job_menu( response );
    CHECK_FALSE( peer.menu );
    CHECK_FALSE( peer.target );
}

// Needs the full graphics distribution. Render the actual wheel without a window.
TEST_CASE( "reload_wheel_uses_the_current_item_tiles", "[.][reload_wheel_art]" )
{
    SDL_Surface_Ptr surface( SDL_CreateSurface( 960, 600, SDL_PIXELFORMAT_RGBA32 ) );
    REQUIRE( surface );
    SDL_Renderer_Ptr renderer( SDL_CreateSoftwareRenderer( surface.get() ) );
    REQUIRE( renderer );
    tileset_cache cache;
    GeometryRenderer_Ptr geometry = std::make_unique<DefaultGeometryRenderer>();
    restore_on_out_of_scope restore_tiles( tilecontext );
    tilecontext = std::make_shared<cata_tiles>( renderer, geometry, cache );
    restore_on_out_of_scope restore_names( TILESETS );
    TILESETS.insert_or_assign( "UltimateCataclysm", PATH_INFO::gfxdir() / "UltimateCataclysm" );
    const auto tiles = cache.load_tileset( "UltimateCataclysm", renderer, false, false, false, true );
    REQUIRE( tiles );
    fp3d_materials::set_tileset( tiles, renderer );
    on_out_of_scope release( [] { fp3d_materials::release(); } );

    ImGui::CreateContext();
    on_out_of_scope destroy( [] { ImGui::DestroyContext(); } );
    REQUIRE( ImGui_ImplSDLRenderer3_Init( renderer.get() ) );
    on_out_of_scope shutdown( [] { ImGui_ImplSDLRenderer3_Shutdown(); } );
    auto &io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = ImVec2( 960, 600 );
    ImFontConfig font;
    font.SizePixels = 18;
    REQUIRE( io.Fonts->AddFontDefault( &font ) );
    const std::vector<itype_id> types{ itype_id( "9mm" ), itype_id( "9mmfmj" ), itype_id( "9mmP" ) };
    std::vector<std::string> labels;
    for( const auto &type : types ) {
        labels.push_back( item::nname( type, 1 ) + " ×15" );
    }
    auto menu = fp3d_quick_menu::create_context( fp3d_reload_wheel::entries( labels, types ),
                fp3d_reload_wheel::heading(), 100 );
    const auto render = [&]() {
        SDL_SetRenderDrawColor( renderer.get(), 40, 50, 60, 255 );
        SDL_RenderClear( renderer.get() );
        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui::NewFrame();
        menu->draw();
        ImGui::Render();
        std::vector<ImTextureID> icons;
        for( const ImDrawList *list : ImGui::GetDrawData()->CmdLists ) {
            for( const ImDrawCmd &cmd : list->CmdBuffer ) {
                if( cmd.ElemCount && cmd.GetTexID() != io.Fonts->TexID ) {
                    icons.push_back( cmd.GetTexID() );
                }
            }
        }
        ImGui_ImplSDLRenderer3_RenderDrawData( ImGui::GetDrawData(), renderer.get() );
        SDL_RenderPresent( renderer.get() );
        return icons;
    };
    const auto icons = render();
    REQUIRE( icons.size() == types.size() );
    CHECK( icons[0] != icons[1] );
    CHECK( render() == icons );
    if( const char *file = std::getenv( "CDDA_RELOAD_WHEEL_QA_PNG" ) ) {
        CHECK( IMG_SavePNG( surface.get(), file ) );
    }
    fp3d_materials::set_tileset( std::make_shared<tileset>(), renderer );
    CHECK( render().empty() );
}

TEST_CASE( "modern_reload_wheel_shows_only_usable_loose_ammo", "[fp3d_reload_wheel]" )
{
    clear_map();
    clear_avatar();
    avatar &you = get_avatar();
    map &here = get_map();
    REQUIRE( you.wear_item( item( itype_id( "backpack" ), calendar::turn ) ) );
    item held( itype_id( "glock_19" ) );
    held.ammo_set( itype_id( "9mm" ), 1 );
    you.set_wielded_item( held );
    const auto standard = you.i_add( item( itype_id( "9mm" ), calendar::turn, 3 ) );
    const auto variant = you.i_add( item( itype_id( "9mmfmj" ), calendar::turn, 4 ) );
    REQUIRE( standard );
    REQUIRE( variant );
    REQUIRE( you.i_add( item( itype_id( "223" ), calendar::turn, 2 ) ) );
    const auto options = fp3d_reload_wheel::collect( you, here );
    // Native pockets accept different variants in the same ammo category.
    REQUIRE( options.types.size() == 2 );
    const bool alternate = GENERATE( false, true );
    const itype_id chosen( alternate ? "9mmfmj" : "9mm" );
    const auto it = std::find( options.types.begin(), options.types.end(), chosen );
    REQUIRE( it != options.types.end() );
    REQUIRE( options.start( you, here, it - options.types.begin(), true ) );
    process_activity( you );
    CHECK( you.get_wielded_item()->ammo_remaining() == ( alternate ? 5 : 4 ) );
    CHECK_FALSE( static_cast<bool>( alternate ? variant : standard ) );
    CHECK( ( alternate ? standard : variant )->charges == ( alternate ? 3 : 4 ) );
}

TEST_CASE( "inventory_use_offers_compatible_load_targets_in_both_modes", "[fp3d_inventory_use]" )
{
    clear_map();
    clear_avatar();
    avatar &you = get_avatar();
    map &here = get_map();
    REQUIRE( you.wear_item( item( itype_id( "backpack" ), calendar::turn ) ) );
    item rounds( itype_id( "9mm" ), calendar::turn );
    rounds.charges = 30;
    const item_location ammo = you.i_add( rounds );
    const item_location compatible = you.i_add( item( itype_id( "glockmag" ), calendar::turn ) );
    const item_location incompatible = you.i_add( item( itype_id( "ak74mag" ), calendar::turn ) );
    const item_location food = you.i_add( item( itype_id( "apple" ), calendar::turn ) );
    REQUIRE( ammo );
    REQUIRE( compatible );
    REQUIRE( incompatible );
    REQUIRE( food );
    const auto targets = fp3d_inventory::realtime_reload_targets( ammo, you, here );
    REQUIRE( targets.size() == 1 );
    CHECK( targets.front() == compatible );
    CHECK( fp3d_inventory::realtime_reload_targets( food, you, here ).empty() );
    CHECK( fp3d_inventory::use_options( ammo, you, here ).empty() );
    REQUIRE_FALSE( fp3d_inventory::use_options( food, you, here, true ).empty() );

    fp3d_inventory::operation action;
    action.kind = fp3d_inventory::operation_kind::use;
    action.use_method = fp3d_inventory::reload_from_inventory;
    action.items.emplace_back( ammo, 1 );
    const bool realtime = GENERATE( false, true );
    const auto use = [&] {
        std::string error;
        return realtime ? fp3d_inventory::start_realtime_inventory_reload( action, you, here ) :
               fp3d_inventory::execute( action, you, here, &error );
    };
    action.destination = incompatible;
    CHECK_FALSE( use() );
    CHECK_FALSE( you.activity );
    action.destination = compatible;
    REQUIRE( use() );
    CHECK( you.activity.id() == activity_id( "ACT_RELOAD" ) );
    const auto *reload = dynamic_cast<const reload_activity_actor *>( you.activity.get_actor() );
    REQUIRE( reload );
    CHECK( reload->is_ammunition_reload() );
    CHECK( compatible->ammo_remaining() == 0 );
    CHECK( ammo->charges == 30 );
    you.cancel_activity();
}

namespace
{
class visible_picker : public inventory_pick_selector
{
    public:
        using inventory_pick_selector::inventory_pick_selector;
        using inventory_selector::simple_pick_entries;
};

class visible_multi : public inventory_multiselector
{
    public:
        using inventory_multiselector::inventory_multiselector;
        using inventory_selector::create_or_get_ui_adaptor;
        using inventory_selector::take_simple_input;
        void apply( const inventory_input &input ) {
            on_input( input );
        }
        const auto &selection() const {
            return to_use;
        }
};

class visible_ammo : public ammo_inventory_selector
{
    public:
        using ammo_inventory_selector::ammo_inventory_selector;
        using inventory_selector::create_or_get_ui_adaptor;
        using inventory_selector::take_simple_input;
};

class visible_unload : public unload_selector
{
    public:
        using unload_selector::unload_selector;
        using inventory_selector::create_or_get_ui_adaptor;
        using inventory_selector::take_simple_input;
};

class visible_examiner : public inventory_examiner
{
    public:
        using inventory_examiner::inventory_examiner;
        using inventory_selector::create_or_get_ui_adaptor;
};

class picker_preset : public inventory_selector_preset
{
    public:
        picker_preset() {
            append_cell( []( const item_location & ) {
                return "native value";
            }, "native field" );
        }
        bool is_shown( const item_location &location ) const override {
            return location->typeId() == itype_id( "apple" ) || location->typeId() == itype_id( "lighter" );
        }
        std::string get_denial( const item_location &location ) const override {
            return location->typeId() == itype_id( "lighter" ) ? "native denial" : "";
        }
};

class ammo_preset : public inventory_selector_preset
{
    public:
        bool is_shown( const item_location &location ) const override {
            return location->typeId() == itype_id( "9mm" );
        }
};

class visible_query : public query_popup
{
    public:
        using query_popup::create_or_get_impl;
};

ImGuiWindow *find_window( const std::string &name )
{
    for( ImGuiWindow *window : GImGui->Windows ) {
        if( window->Active && std::string( window->Name ).find( name ) != std::string::npos ) {
            return window;
        }
    }
    return nullptr;
}
}

TEST_CASE( "fp3d_simple_item_picker_preserves_native_filter_and_denials", "[fp3d][fp3d_picker]" )
{
    clear_map();
    clear_avatar();
    avatar &you = get_avatar();
    REQUIRE( you.wear_item( item( itype_id( "backpack" ), calendar::turn ) ) );
    const item_location apple = you.i_add( item( itype_id( "apple" ), calendar::turn ) );
    const item_location lighter = you.i_add( item( itype_id( "lighter" ), calendar::turn ) );
    const item_location rock = you.i_add( item( itype_id( "rock" ), calendar::turn ) );
    REQUIRE( apple );
    REQUIRE( lighter );
    REQUIRE( rock );
    const auto before_time = calendar::turn;
    const auto before_rng = rng_get_engine();
    const int before_moves = you.get_moves();
    picker_preset preset;
    visible_picker selector( you, preset );
    selector.add_character_items( you );
    std::vector<item_location> locations;
    const auto rows = selector.simple_pick_entries( locations );
    REQUIRE( rows.size() == 2 );
    REQUIRE( locations.size() == rows.size() );
    bool found_denial = false;
    bool found_apple = false;
    for( size_t i = 0; i < rows.size(); ++i ) {
        CHECK( rows[i].retval == static_cast<int>( i ) );
        CHECK( rows[i].desc.find( "native field: native value" ) != std::string::npos );
        if( locations[i] == apple ) {
            CHECK( rows[i].enabled );
            found_apple = true;
        } else if( locations[i] == lighter ) {
            CHECK_FALSE( rows[i].enabled );
            CHECK( rows[i].desc.find( "native denial" ) != std::string::npos );
            found_denial = true;
        } else {
            FAIL( "unexpected item escaped native preset" );
        }
    }
    CHECK( found_apple );
    CHECK( found_denial );
    selector.set_filter( "apple" );
    const auto filtered = selector.simple_pick_entries( locations );
    REQUIRE( filtered.size() == 1 );
    CHECK( locations.front() == apple );
    CHECK( apple );
    CHECK( lighter );
    CHECK( rock );
    CHECK( calendar::turn == before_time );
    CHECK( rng_get_engine() == before_rng );
    CHECK( you.get_moves() == before_moves );
}

TEST_CASE( "realtime_druid_forms_follow_the_initiating_player", "[.][realtime_forms]" )
{
    using namespace std::chrono_literals;
    using namespace fp3d_multiplayer;
    const int role = GENERATE( 0, 1, 2 );
    const std::string animal = GENERATE( "BEAR", "COUGAR", "DEER", "RAVEN" );
    CAPTURE( role, animal );
    clear_map();
    clear_avatar();
    avatar &host = get_avatar();
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81277 ) );
    auto &here = get_map();
    host.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    guest.setpos( here, tripoint_bub_ms( 68, 65, 0 ) );
    auto &caster = role == 2 ? guest : host;
    auto &other = role == 2 ? host : guest;
    const trait_id form( "DRUID_SHIFTER_" + animal + "_FORM" );
    const trait_id body( form.str() + "_TRAITS" );
    const trait_id second( animal == "BEAR" ? "DRUID_SHIFTER_DEER_FORM" : "DRUID_SHIFTER_BEAR_FORM" );
    REQUIRE( form.is_valid() );
    caster.set_mutation( form );
    caster.set_mutation( second );
    other.magic->set_mana( 322 );
    realtime::native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                            get_timed_events(), get_scent(), realtime::player_id{ 1 }, 30 );
    if( role ) {
        REQUIRE( sim.attach_guest( realtime::player_id{ 2 }, guest, 0 ) );
    }
    const on_out_of_scope leave( [&] {
        if( role ) {
            sim.detach_guest( realtime::player_id{ 2 } );
        }
    } );
    inventory_session server;
    const auto send = [&]( const std::string &payload ) {
        inventory_snapshot result;
        server.next_request = {};
        REQUIRE( result.read( server.handle( guest, here, payload ) ) );
        return result;
    };
    const auto toggle = [&]( bool enable ) {
        if( role == 2 ) {
            auto panel = send( "open" );
            REQUIRE( panel.ready.count( form ) );
            panel.ability( "mutation", form.str(), 0, enable );
            auto updated = send( panel.pending );
            INFO( updated.feedback );
            REQUIRE( updated.profile.active.at( form ) == enable );
        } else {
            bool close = false;
            REQUIRE( fp3d_abilities::direct_mutation( caster, form ) );
            REQUIRE( fp3d_abilities::execute( caster, form, close ) );
        }
        REQUIRE( caster.has_active_mutation( form ) == enable );
        REQUIRE( caster.has_trait( body ) == enable );
        REQUIRE_FALSE( other.has_trait( body ) );
        REQUIRE( caster.activity.id() == activity_id( "ACT_GENERIC_EOC" ) );
        sim.step( 50ms, {} );
        CHECK( caster.activity );
        for( int i = 0; i < 100 && caster.activity; ++i ) {
            sim.step( 50ms, {} );
        }
        REQUIRE_FALSE( caster.activity );
    };
    caster.magic->set_mana( 49 );
    REQUIRE_FALSE( fp3d_abilities::mutation_ready( caster, form ) );
    if( role == 2 ) {
        REQUIRE_FALSE( send( "open" ).ready.count( form ) );
    }
    caster.magic->set_mana( 200 );
    toggle( true );
    CHECK_FALSE( fp3d_abilities::mutation_ready( caster, second ) );
    toggle( false );
    CHECK( caster.magic->available_mana() == 150 );
    CHECK( other.magic->available_mana() == 322 );
}

TEST_CASE( "fp3d_ability_controls_use_character_state_and_reject_unavailable_requests",
           "[fp3d][fp3d_abilities]" )
{
    clear_map();
    clear_avatar();
    avatar &you = get_avatar();
    bool close = false;
    const trait_id web( "WEB_WEAVER" );
    CHECK_FALSE( fp3d_abilities::execute( you, web, close ) );
    you.set_mutation( web );
    you.set_thirst( 450 );
    CHECK_FALSE( fp3d_abilities::execute( you, web, close ) );
    CHECK_FALSE( you.has_active_mutation( web ) );
    you.set_thirst( 0 );
    REQUIRE( fp3d_abilities::execute( you, web, close ) );
    CHECK( you.has_active_mutation( web ) );
    REQUIRE( fp3d_abilities::execute( you, web, close ) );
    CHECK_FALSE( you.has_active_mutation( web ) );

    const bionic_id light( "bio_flashlight" );
    you.add_bionic( bionic_id( "bio_power_storage" ) );
    you.add_bionic( light );
    const auto installed = you.find_bionic_by_type( light );
    REQUIRE( installed );
    const fp3d_abilities::bionic_request toggle{ ( *installed )->get_uid(),
            fp3d_abilities::bionic_control::power };
    you.set_power_level( units::energy() );
    CHECK_FALSE( fp3d_abilities::execute( you, toggle, close ) );
    you.set_power_level( you.get_max_power_level() );
    const auto charged = you.get_power_level();
    REQUIRE( fp3d_abilities::execute( you, toggle, close ) );
    CHECK( you.has_active_bionic( light ) );
    CHECK( you.get_power_level() == charged - light->power_activate );
    REQUIRE( fp3d_abilities::execute( you, toggle, close ) );
    CHECK_FALSE( you.has_active_bionic( light ) );

    const matype_id karate( "style_karate" );
    CHECK_FALSE( fp3d_abilities::execute( you, karate, close ) );
    you.martial_arts_data->add_martialart( karate );
    REQUIRE( fp3d_abilities::execute( you, karate, close ) );
    CHECK( you.martial_arts_data->selected_style() == karate );
    REQUIRE( fp3d_abilities::execute( you, true, close ) );
    CHECK( you.martial_arts_data->keep_hands_free );
}

TEST_CASE( "modern_hud_layout_drags_and_restores_each_widget_independently", "[modern_hud_layout]" )
{
    using namespace fp3d_hud_layout;
    const rect large{ 10, 20, 1600, 900 };
    const rect small{ 24, 35, 900, 540 };
    const rect default_box{ 46, 82, 250, 95 };
    layout saved_layout;
    for( int i = 0; i < panel_count; ++i ) {
        const auto id = static_cast<panel>( i );
        REQUIRE( fp3d_hud_layout::label( id )[0] );
        CHECK_FALSE( saved_layout.custom( id ) );
        CHECK( saved_layout.place( id, default_box, large ).x == default_box.x );
        CHECK( saved_layout.place( id, default_box, large ).y == default_box.y );
    }

    layout draft = saved_layout;
    CHECK( draft.show_player_markers );
    CHECK_FALSE( movable( panel::player_marker ) );
    draft.move( panel::player_marker, default_box, large, 500, 500 );
    CHECK_FALSE( draft.custom( panel::player_marker ) );
    draft.show_player_markers = false;
    draft.set_scale( panel::player_marker, 175 );
    draft.move( panel::target, default_box, large, 1400, -15 );
    const auto clamped = draft.place( panel::target, default_box, large );
    CHECK( clamped.x == large.x + large.w - default_box.w );
    CHECK( clamped.y == large.y );
    CHECK_FALSE( saved_layout.custom( panel::target ) ); // Cancel discards only the draft.
    CHECK_FALSE( draft.custom( panel::mission ) );
    draft.move( panel::chat, default_box, large, large.x + ( large.w - default_box.w ) / 2,
                large.y + ( large.h - default_box.h ) / 2 );
    draft.move( panel::hotbar, default_box, large, large.x, large.y + large.h - default_box.h );
    draft.move( panel::attack_mode, default_box, large, 900, 220 );
    draft.set_scale( panel::attack_mode, 75 );
    draft.set_scale( panel::target, 150 );
    CHECK( draft.scale( panel::target ) == 150 );
    CHECK( draft.scale( panel::mission ) == saved_layout.scale( panel::mission ) );
    CHECK( saved_layout.sizes[static_cast<int>( panel::target )] == 0 );
    draft.set_scale( panel::target, 151 );
    CHECK( draft.scale( panel::target ) == 150 );
    std::stringstream profile;
    draft.write( profile );
    layout reloaded;
    REQUIRE( reloaded.read( profile ) );
    CHECK( reloaded.custom( panel::target ) );
    CHECK( reloaded.custom( panel::chat ) );
    CHECK( reloaded.custom( panel::hotbar ) );
    CHECK( reloaded.custom( panel::attack_mode ) );
    CHECK_FALSE( reloaded.show_player_markers );
    CHECK( reloaded.scale( panel::player_marker ) == 175 );
    CHECK_FALSE( reloaded.custom( panel::player_marker ) );
    CHECK( reloaded.place( panel::player_marker, default_box, large ).x == default_box.x );
    CHECK( reloaded.place( panel::player_marker, rect{ 900, 200, 80, 100 }, large ).x == 900 );
    CHECK( reloaded.scale( panel::attack_mode ) == 75 );
    CHECK( reloaded.place( panel::attack_mode, default_box, large ).x == 900 );
    CHECK( reloaded.place( panel::attack_mode, default_box, large ).y == 220 );
    CHECK_FALSE( reloaded.custom( panel::mission ) );
    CHECK( reloaded.scale( panel::target ) == 150 );
    auto reset_positions = reloaded;
    reset_positions.positions = {};
    CHECK_FALSE( reset_positions.custom( panel::target ) );
    CHECK_FALSE( reset_positions.custom( panel::attack_mode ) );
    CHECK( reset_positions.scale( panel::target ) == 150 );
    std::stringstream old_profile( R"({"version":1,"positions":[["teammate",0,1],["player_marker",1,1],["chat",0.5,0.5]]})" );
    layout migrated;
    REQUIRE( migrated.read( old_profile ) );
    CHECK( migrated.custom( panel::chat ) );
    CHECK( migrated.show_player_markers );
    CHECK_FALSE( migrated.custom( panel::player_marker ) );
    CHECK( std::count_if( migrated.positions.begin(), migrated.positions.end(),
    []( const auto &position ) { return position.has_value(); } ) == 1 );
    std::stringstream migrated_profile;
    migrated.write( migrated_profile );
    CHECK( migrated_profile.str().find( "teammate" ) == std::string::npos );
    const auto moved = reloaded.place( panel::chat, default_box, small );
    CHECK( moved.x == small.x + ( small.w - default_box.w ) / 2 );
    CHECK( moved.y == small.y + ( small.h - default_box.h ) / 2 );
    auto right_edge = reloaded.place( panel::hotbar, default_box, small );
    CHECK( right_edge.x == small.x );
    CHECK( right_edge.y == small.y + small.h - default_box.h );

    // Changing the physical size of a panel keeps the saved position relative.
    const rect larger_box{ default_box.x, default_box.y, 320, 155 };
    right_edge = reloaded.place( panel::hotbar, larger_box, small );
    CHECK( right_edge.y == small.y + small.h - larger_box.h );
    std::stringstream defaults;
    layout{}.write( defaults );
    REQUIRE( reloaded.read( defaults ) );
    CHECK_FALSE( reloaded.custom( panel::target ) );
    CHECK_FALSE( reloaded.custom( panel::chat ) );
    CHECK_FALSE( reloaded.custom( panel::hotbar ) );
    CHECK( reloaded.place( panel::target, default_box, large ).x == default_box.x );
}

TEST_CASE( "modern_hud_live_preview_draws_all_panels_on_white", "[.][modern_hud_preview]" )
{
    using namespace fp3d_hud_layout;
    catacurses::init_interface();
    on_out_of_scope close_sdl( [] { catacurses::endwin(); } );
    const auto &renderer = get_sdl_renderer();
    REQUIRE( renderer );
    layout draft;
    const auto initial = render_preview( draft );
    REQUIRE( initial.texture );
    REQUIRE( initial.widgets.size() == panel_count );
    static_assert( panel_count == 18 ); // Teammate tracking stays world-relative.
    const auto find_widget = []( const preview &view, panel id ) -> const fp3d_hud_layout::widget * {
        const auto found = std::find_if( view.widgets.begin(), view.widgets.end(),
        [id]( const auto &entry ) { return entry.id == id; } );
        return found == view.widgets.end() ? nullptr : &*found;
    };
    const auto *mission = find_widget( initial, panel::mission );
    const auto *target = find_widget( initial, panel::target );
    REQUIRE( mission );
    REQUIRE( target );
    const auto &info = target->bounds;
    const auto &task = mission->bounds;
    CHECK( info.x == task.x );
    CHECK( info.x + info.w == task.x + task.w );
    CHECK( info.y > task.y + task.h );
    CHECK( info.y - ( task.y + task.h ) == task.y - initial.area.y );
    const auto capture = [&]( const preview &view ) {
        REQUIRE( SDL_SetRenderTarget( renderer.get(), view.texture ) );
        SDL_Surface_Ptr frame( SDL_RenderReadPixels( renderer.get(), nullptr ) );
        REQUIRE( SDL_SetRenderTarget( renderer.get(), nullptr ) );
        REQUIRE( frame );
        return frame;
    };
    auto image = capture( initial );
    if( const char *file = std::getenv( "CDDA_FP3D_QA_HUD_DEFAULT_PNG" ) ) {
        CHECK( IMG_SavePNG( image.get(), file ) );
    }
    // Sample the empty padding, away from text and the tileset icon.
    const auto pixel = [&]( int x, int y ) {
        Uint8 r, g, b;
        REQUIRE( SDL_ReadSurfacePixel( image.get(), x, y, &r, &g, &b, nullptr ) );
        return std::array<Uint8, 3>{ r, g, b };
    };
    const auto body = pixel( info.x + 3, info.y + info.h - 3 );
    CHECK( pixel( info.x + 3, info.y + 3 ) == body );
    CHECK( pixel( info.x, info.y + info.h / 2 ) == body );
    CHECK( pixel( info.x + info.w / 2, info.y ) == body );
    // Check the game renderer, including the font cache, against the title palette.
    const world_panel_style::rgb on_white{ body[0], body[1], body[2] };
    const auto matches = [&]( int x, int y, world_panel_style::rgb expected ) {
        Uint8 r, g, b;
        return SDL_ReadSurfacePixel( image.get(), x, y, &r, &g, &b, nullptr ) &&
               std::abs( r - expected.r ) <= 1 && std::abs( g - expected.g ) <= 1 &&
               std::abs( b - expected.b ) <= 1;
    };
    for( panel id : { panel::mission, panel::compass, panel::time, panel::vehicle, panel::activity } ) {
        const auto *widget = find_widget( initial, id );
        REQUIRE( widget );
        const auto &box = widget->bounds;
        CAPTURE( static_cast<int>( id ) );
        CHECK( matches( box.x + 3, box.y, world_panel_style::divider ) );
        CHECK( matches( box.x + 3, box.y + 3, on_white ) );
    }
    // Passive panels and both hotbar states should be 80% opaque over white.
    const auto over_white = []( world_panel_style::rgb color ) {
        const auto blend = []( int channel ) {
            return static_cast<Uint8>( ( 4 * channel + 255 + 2 ) / 5 );
        };
        return world_panel_style::rgb{ blend( color.r ), blend( color.g ), blend( color.b ) };
    };
    for( panel id : { panel::status, panel::log, panel::chat, panel::held, panel::hotbar,
                      panel::latency, panel::effects } ) {
        const auto *widget = find_widget( initial, id );
        REQUIRE( widget );
        const auto &box = widget->bounds;
        CAPTURE( fp3d_hud_layout::label( id ) );
        CHECK( matches( box.x + box.w - 4, box.y + 3, over_white( world_panel_style::surface ) ) );
        if( id == panel::hotbar ) {
            CHECK( matches( box.x + 2, box.y + 3, over_white( world_panel_style::primary ) ) );
            CHECK( matches( box.x + 2, box.y, world_panel_style::accent ) );
        }
    }
    bool accent_found = false;
    for( int y = task.y + 1; y < task.y + task.h / 2 && !accent_found; ++y ) {
        for( int x = task.x + 1; x < task.x + task.w - 1; ++x ) {
            if( matches( x, y, world_panel_style::accent ) ) {
                accent_found = true;
                break;
            }
        }
    }
    CHECK( accent_found );
    const auto *effects = find_widget( initial, panel::effects );
    REQUIRE( effects );
    const auto &column = effects->bounds;
    const auto has_ink = [&]( int top, int bottom, world_panel_style::rgb ink ) {
        for( int y = top; y < bottom; ++y ) {
            // Skip each icon so a red bleed sprite cannot satisfy the warning check.
            for( int x = column.x + column.h / 2 + 4; x < column.x + column.w; ++x ) {
                if( matches( x, y, ink ) ) {
                    return true;
                }
            }
        }
        return false;
    };
    const SDL_Color danger = curses_color_to_SDL( c_light_red );
    const int split = column.y + column.h / 2;
    CHECK( has_ink( column.y, split, { danger.r, danger.g, danger.b } ) );
    CHECK( has_ink( split, column.y + column.h, { 235, 232, 224 } ) );
    // Preview contains a normal message and a warning. Both must bypass
    // the menu tints even when the same glyphs were just drawn in the HUD.
    const auto *log = find_widget( initial, panel::log );
    REQUIRE( log );
    const auto &log_box = log->bounds;
    for( const nc_color ink : { c_white, c_yellow } ) {
        const SDL_Color native = curses_color_to_SDL( ink );
        bool found = false;
        for( int y = log_box.y + 1; y < log_box.y + log_box.h - 1 && !found; ++y ) {
            for( int x = log_box.x + 1; x < log_box.x + log_box.w - 1; ++x ) {
                if( matches( x, y, { native.r, native.g, native.b } ) ) {
                    found = true;
                    break;
                }
            }
        }
        CHECK( found );
    }
    for( const int percent : { 0, 100 } ) {
        const override_option opacity( "FP3D_HUD_TRANSPARENCY", std::to_string( percent ) );
        const auto view = render_preview( draft );
        image = capture( view );
        const auto expected = percent == 0 ? world_panel_style::surface :
                              world_panel_style::rgb{ 255, 255, 255 };
        for( panel id : { panel::mission, panel::status, panel::log, panel::hotbar, panel::chat } ) {
            CAPTURE( percent, fp3d_hud_layout::label( id ) );
            const auto *widget = find_widget( view, id );
            REQUIRE( widget );
            const auto &box = widget->bounds;
            CHECK( matches( box.x + box.w - 4, box.y + 3, expected ) );
            if( id == panel::hotbar ) {
                CHECK( matches( box.x + 2, box.y, world_panel_style::accent ) );
            }
        }
    }
    layout taller;
    taller.set_scale( panel::mission, 150 );
    taller.set_scale( panel::time, 50 );
    const auto altered = render_preview( taller );
    const auto *tall_task = find_widget( altered, panel::mission );
    const auto *below = find_widget( altered, panel::target );
    REQUIRE( tall_task );
    REQUIRE( below );
    image = capture( altered );
    // At 150% the left end overlaps the compass. Sample over plain white.
    CHECK( matches( tall_task->bounds.x + tall_task->bounds.w - 5, tall_task->bounds.y + 5, on_white ) );
    CHECK( below->bounds.y - info.y == tall_task->bounds.h - task.h );
    CHECK( below->bounds.x == info.x );
    for( const auto &baseline : initial.widgets ) {
        layout scaled;
        const rect box = baseline.bounds;
        const auto *right_clicked = widget_at( initial, box.x + box.w / 2, box.y + box.h / 2 );
        // Use an isolated panel when checking that right-click resolves the topmost panel.
        if( baseline.id == panel::target ) {
            REQUIRE( right_clicked );
            REQUIRE( right_clicked->id == panel::target );
            scaled.set_scale( right_clicked->id, 50 );
        } else {
            scaled.set_scale( baseline.id, 50 );
        }
        const auto changed = render_preview( scaled );
        const auto *resized = find_widget( changed, baseline.id );
        REQUIRE( resized );
        CAPTURE( fp3d_hud_layout::label( baseline.id ) );
        CHECK( resized->bounds.w < box.w );
        CHECK( resized->bounds.h < box.h );
        if( baseline.id != panel::minimap ) {
            CHECK( find_widget( changed, panel::minimap )->bounds.w ==
                   find_widget( initial, panel::minimap )->bounds.w );
        }
    }
    for( int i = 0; i < panel_count; ++i ) {
        const auto id = static_cast<panel>( i );
        CAPTURE( fp3d_hud_layout::label( id ) );
        REQUIRE( std::count_if( initial.widgets.begin(), initial.widgets.end(),
        [id]( const auto &entry ) { return entry.id == id && entry.bounds.w > 0 && entry.bounds.h > 0; } ) == 1 );
    }
    const auto old = std::find_if( initial.widgets.begin(), initial.widgets.end(),
    []( const auto &entry ) { return entry.id == panel::target; } );
    REQUIRE( old != initial.widgets.end() );
    draft.set_scale( panel::target, 50 );
    const auto resized_preview = render_preview( draft );
    const auto *resized_target = find_widget( resized_preview, panel::target );
    REQUIRE( resized_target );
    const auto *marker = find_widget( initial, panel::player_marker );
    REQUIRE( marker );
    const auto &bounds = marker->bounds;
    REQUIRE( widget_at( initial, bounds.x + bounds.w / 2, bounds.y + bounds.h / 2 ) == marker );
    for( int scale : { 25, 100, 200 } ) {
        layout marker_layout;
        marker_layout.set_scale( panel::player_marker, scale );
        const auto canvas = render_preview( marker_layout );
        const auto *scaled_marker = find_widget( canvas, panel::player_marker );
        REQUIRE( scaled_marker );
        CHECK( scaled_marker->bounds.h == ( bounds.h * scale + 50 ) / 100 );
        CHECK( scaled_marker->bounds.w == ( bounds.w * scale + 50 ) / 100 );
        CHECK( scaled_marker->bounds.x + scaled_marker->bounds.w <= canvas.area.w );
        CHECK( scaled_marker->bounds.y >= 0 );
    }
    draft.move( panel::player_marker, bounds, initial.area, 500, 200 );
    draft.show_player_markers = false;
    const auto *badge = find_widget( initial, panel::attack_mode );
    REQUIRE( badge );
    const auto *hit = widget_at( initial, badge->bounds.x + badge->bounds.w / 2,
                                 badge->bounds.y + badge->bounds.h / 2 );
    REQUIRE( hit );
    REQUIRE( hit->id == panel::attack_mode );
    draft.move( panel::attack_mode, badge->bounds, initial.area, 740, 260 );
    draft.move( panel::target, resized_target->bounds, initial.area, 1160, 350 );
    const auto updated = render_preview( draft );
    const auto *fixed = find_widget( updated, panel::player_marker );
    REQUIRE( fixed );
    CHECK_FALSE( draft.custom( panel::player_marker ) );
    CHECK( fixed->bounds.x != 500 );
    const auto *moved_badge = find_widget( updated, panel::attack_mode );
    REQUIRE( moved_badge );
    CHECK( moved_badge->bounds.x == 740 );
    CHECK( moved_badge->bounds.y == 260 );
    CHECK( find_widget( updated, panel::hotbar )->bounds.x ==
           find_widget( initial, panel::hotbar )->bounds.x );
    const auto moved = std::find_if( updated.widgets.begin(), updated.widgets.end(),
    []( const auto &entry ) { return entry.id == panel::target; } );
    REQUIRE( moved != updated.widgets.end() );
    CHECK( moved->bounds.x == 1160 );
    CHECK( moved->bounds.y == 350 );
    CHECK( old->bounds.x != moved->bounds.x );
    REQUIRE( SDL_SetRenderTarget( renderer.get(), updated.texture ) );
    const SDL_Surface_Ptr surface( SDL_RenderReadPixels( renderer.get(), nullptr ) );
    REQUIRE( SDL_SetRenderTarget( renderer.get(), nullptr ) );
    REQUIRE( surface );
    Uint8 red, green, blue, alpha;
    REQUIRE( SDL_ReadSurfacePixel( surface.get(), 0, 0, &red, &green, &blue, &alpha ) );
    CHECK( red == 255 );
    CHECK( green == 255 );
    CHECK( blue == 255 );
    if( const char *path = std::getenv( "CDDA_FP3D_QA_HUD_PREVIEW_BMP" ) ) {
        CHECK( SDL_SaveBMP( surface.get(), path ) );
        const auto sandbox = std::filesystem::path( path ).parent_path();
        const auto profile = sandbox / "layout-profile";
        const auto empty_profile = sandbox / "empty-profile";
        std::filesystem::create_directories( profile );
        std::filesystem::create_directories( empty_profile );
        const auto original = PATH_INFO::config_dir();
        on_out_of_scope restore_path( [&] { PATH_INFO::set_config_dir( original ); } );
        PATH_INFO::set_config_dir( profile.generic_string() + "/" );
        REQUIRE( fp3d_hud_layout::save( draft ) );
        // Simulate a second client using a separate local profile.
        PATH_INFO::set_config_dir( empty_profile.generic_string() + "/" );
        CHECK_FALSE( saved().custom( panel::target ) );
        CHECK_FALSE( saved().custom( panel::attack_mode ) );
        layout guest;
        guest.move( panel::attack_mode, badge->bounds, initial.area, 360, 420 );
        guest.set_scale( panel::player_marker, 150 );
        CHECK( guest.show_player_markers );
        REQUIRE( fp3d_hud_layout::save( guest ) );
        const auto guest_view = render_preview( saved() );
        const auto *guest_badge = find_widget( guest_view, panel::attack_mode );
        REQUIRE( guest_badge );
        CHECK( guest_badge->bounds.x == 360 );
        CHECK( guest_badge->bounds.y == 420 );
        PATH_INFO::set_config_dir( profile.generic_string() + "/" );
        REQUIRE( saved().custom( panel::target ) );
        REQUIRE( saved().custom( panel::attack_mode ) );
        CHECK_FALSE( saved().show_player_markers );
        CHECK( saved().scale( panel::player_marker ) == 100 );
        CHECK( saved().place( panel::attack_mode, moved_badge->bounds, initial.area ).x == 740 );
        CHECK( saved().place( panel::target, moved->bounds, initial.area ).x == moved->bounds.x );
        CHECK( saved().scale( panel::target ) == 50 );
        auto cancelled = saved();
        cancelled.set_scale( panel::target, 175 );
        CHECK( saved().scale( panel::target ) == 50 );
        REQUIRE( fp3d_hud_layout::save( {} ) );
        PATH_INFO::set_config_dir( empty_profile.generic_string() + "/" );
        CHECK_FALSE( saved().custom( panel::target ) );
        CHECK( saved().place( panel::attack_mode, guest_badge->bounds, initial.area ).x == 360 );
        CHECK( saved().show_player_markers );
        CHECK( saved().scale( panel::player_marker ) == 150 );
        REQUIRE( fp3d_hud_layout::save( {} ) );
        PATH_INFO::set_config_dir( profile.generic_string() + "/" );
        CHECK_FALSE( saved().custom( panel::target ) );
    }
}

TEST_CASE( "placement_picker_receives_buttons_without_an_imgui_window",
           "[.][placement_picker_input]" )
{
    const int mode = GENERATE( 0, 1, 2, 3, 4 );
    const int session = GENERATE( 0, 1, 2 );
    CAPTURE( mode, session );
    REQUIRE( fp3d_compositor::requested() );
    REQUIRE( SDL_InitSubSystem( SDL_INIT_VIDEO ) );
    on_out_of_scope quit_video( [] { SDL_QuitSubSystem( SDL_INIT_VIDEO ); } );
    const bool three_d = mode >= 2;
    if( three_d ) {
        SDL_SetHintWithPriority( SDL_HINT_GPU_DRIVER, "direct3d12", SDL_HINT_OVERRIDE );
    }
    SDL_Window_Ptr window( SDL_CreateWindow( "Placement input", 320, 240, SDL_WINDOW_HIDDEN ) );
    REQUIRE( window );
    SDL_Renderer_Ptr renderer( SDL_CreateRenderer( window.get(), three_d ? "gpu" : "software" ) );
    REQUIRE( renderer );
    GeometryRenderer_Ptr geometry = std::make_unique<DefaultGeometryRenderer>();
    auto client = std::make_unique<cataimgui::client>( renderer, window, geometry );
    on_out_of_scope cleanup( [&] {
        fp3d_compositor::set_placement_picker( false );
        fp3d_compositor::set_peer_session( false, false );
        fp3d_compositor::release();
        ImGui_ImplSDLRenderer3_Shutdown();
        client.reset();
        ImGui::DestroyContext();
    } );
    auto &io = ImGui::GetIO();
    io.DisplaySize = ImVec2( 320, 240 );
    REQUIRE( io.Fonts->AddFontDefault() );
    fp3d_compositor::attach( renderer.get(), window.get() );
    fp3d_compositor::set_input_context( "DEFAULTMODE" );
    fp3d_compositor::apply_modes( three_d, mode != 0 );
    REQUIRE( fp3d_compositor::view_3d() == three_d );
    if( three_d ) {
        fp3d_compositor::set_camera_mode( mode == 2 ? fp3d_camera::view_mode::first_person :
                                        mode == 3 ? fp3d_camera::view_mode::third_person :
                                        fp3d_camera::view_mode::overhead );
    }
    if( session == 2 ) {
        fp3d_compositor::set_peer_session( true, true );
    }
    fp3d_compositor::set_input_context( session == 0 ? "FP3D_PANEL" : "REALTIME_PANEL" );
    const auto begin_frame = [] {
        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui::NewFrame();
    };
    begin_frame();
    ImGui::GetForegroundDrawList()->AddRect( ImVec2( 50, 50 ), ImVec2( 80, 80 ), IM_COL32_WHITE );
    ImGui::EndFrame();
    REQUIRE_FALSE( client->any_window_shown() );
    const SDL_WindowID id = SDL_GetWindowID( window.get() );
    SDL_Event event{};
    event.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    event.button.button = SDL_BUTTON_LEFT;
    event.button.windowID = id;
    CHECK_FALSE( fp3d_compositor::placement_input_owns( event, id ) );

    fp3d_compositor::set_placement_picker( true );
    CHECK( fp3d_compositor::placement_input_owns( event, id ) );
    CHECK_FALSE( fp3d_compositor::placement_input_owns( event, id + 1 ) );
    for( const Uint8 button : { SDL_BUTTON_LEFT, SDL_BUTTON_RIGHT } ) {
        const int imgui_button = button == SDL_BUTTON_LEFT ? ImGuiMouseButton_Left :
                                 ImGuiMouseButton_Right;
        SDL_Event motion{};
        motion.type = SDL_EVENT_MOUSE_MOTION;
        motion.motion.windowID = id;
        motion.motion.x = motion.motion.y = 65;
        REQUIRE( fp3d_compositor::placement_input_owns( motion, id ) );
        client->process_input( &motion );
        event.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
        event.button.button = button;
        REQUIRE( fp3d_compositor::placement_input_owns( event, id ) );
        client->process_input( &event );
        begin_frame();
        CHECK( ImGui::IsMouseClicked( imgui_button ) );
        CHECK( ImGui::GetMousePos().x == 65 );
        CHECK( ImGui::GetMousePos().y == 65 );
        ImGui::EndFrame();
        event.type = SDL_EVENT_MOUSE_BUTTON_UP;
        REQUIRE( fp3d_compositor::placement_input_owns( event, id ) );
        client->process_input( &event );
        begin_frame();
        CHECK( ImGui::IsMouseReleased( imgui_button ) );
        ImGui::EndFrame();
    }
    SDL_Event escape{};
    escape.type = SDL_EVENT_KEY_DOWN;
    escape.key.key = SDLK_ESCAPE;
    escape.key.scancode = SDL_SCANCODE_ESCAPE;
    escape.key.windowID = id;
    REQUIRE( fp3d_compositor::placement_input_owns( escape, id ) );
    client->process_input( &escape );
    begin_frame();
    CHECK( ImGui::IsKeyPressed( ImGuiKey_Escape, false ) );
    ImGui::EndFrame();
    fp3d_compositor::set_placement_picker( false );
    CHECK_FALSE( fp3d_compositor::placement_input_owns( event, id ) );
    CHECK_FALSE( fp3d_compositor::placement_input_owns( escape, id ) );
}

TEST_CASE( "modern_2d_mouse_redraws_do_not_stain_the_retained_world", "[.][menu_hover_redraw]" )
{
    REQUIRE( SDL_InitSubSystem( SDL_INIT_VIDEO ) );
    on_out_of_scope quit_video( []() { SDL_QuitSubSystem( SDL_INIT_VIDEO ); } );
    SDL_SetHintWithPriority( SDL_HINT_GPU_DRIVER, "direct3d12", SDL_HINT_OVERRIDE );
    SDL_Window_Ptr window( SDL_CreateWindow( "Menu hover redraw", 320, 240, SDL_WINDOW_HIDDEN ) );
    REQUIRE( window );
    SDL_Renderer_Ptr renderer( SDL_CreateRenderer( window.get(), "gpu" ) );
    REQUIRE( renderer );
    GeometryRenderer_Ptr geometry = std::make_unique<DefaultGeometryRenderer>();
    auto client = std::make_unique<cataimgui::client>( renderer, window, geometry );
    on_out_of_scope cleanup( [&]() {
        ImGui_ImplSDLRenderer3_Shutdown();
        client.reset();
        ImGui::DestroyContext();
    } );
    REQUIRE( ImGui::GetIO().Fonts->AddFontDefault() );
    fp3d_compositor::attach( renderer.get(), window.get() );
    on_out_of_scope release( [] { fp3d_compositor::release(); } );
    fp3d_compositor::set_input_context( "DEFAULTMODE" );
    fp3d_compositor::apply_modes( false, true );
    fp3d_compositor::set_input_context( "UILIST" );
    REQUIRE_FALSE( fp3d_compositor::turn_based() );
    auto menu = fp3d_simple_ui::create_panel( "Escape menu", []( cataimgui::window & ) {} );
    CHECK( fp3d_compositor::needs_separate_ui_overlay() );
    SDL_Texture_Ptr world( SDL_CreateTexture( renderer.get(), SDL_PIXELFORMAT_ARGB8888,
                           SDL_TEXTUREACCESS_TARGET, 320, 240 ) );
    REQUIRE( world );
    REQUIRE( SDL_SetRenderTarget( renderer.get(), world.get() ) );
    REQUIRE( SDL_SetRenderDrawColor( renderer.get(), 28, 48, 68, 255 ) );
    REQUIRE( SDL_RenderClear( renderer.get() ) );
    const auto red_at = [&]( int x ) {
        const SDL_Rect area{ x, 50, 1, 1 };
        const SDL_Surface_Ptr pixel( SDL_RenderReadPixels( renderer.get(), &area ) );
        REQUIRE( pixel );
        Uint8 r = 0, g = 0, b = 0, a = 0;
        REQUIRE( SDL_ReadSurfacePixel( pixel.get(), 0, 0, &r, &g, &b, &a ) );
        return r;
    };
    for( int x : { 40, 120, 200 } ) {
        // Redraw only the movable UI layer, leaving the world's target cached.
        client->new_frame();
        ImGui::GetForegroundDrawList()->AddRectFilled( ImVec2( x, 40 ), ImVec2( x + 25, 62 ),
                IM_COL32( 230, 70, 40, 255 ) );
        client->end_frame();
        CHECK( red_at( x + 4 ) == 28 );
        REQUIRE( SDL_SetRenderTarget( renderer.get(), nullptr ) );
        REQUIRE( SDL_RenderTexture( renderer.get(), world.get(), nullptr, nullptr ) );
        client->present_overlay();
        CHECK( red_at( x + 4 ) == 230 );
        if( x > 40 ) {
            CHECK( red_at( x - 76 ) == 28 );
        }
        REQUIRE( SDL_SetRenderTarget( renderer.get(), world.get() ) );
    }
    menu.reset();
    CHECK_FALSE( fp3d_compositor::needs_separate_ui_overlay() );
    REQUIRE( SDL_SetRenderTarget( renderer.get(), nullptr ) );
}

TEST_CASE( "fp3d_native_simple_windows_keep_input_and_style_isolated", "[.fp3d_simple_ui]" )
{
    const bool two_d = GENERATE( false, true );
    const bool modern = GENERATE( false, true );
    CAPTURE( two_d, modern );
    REQUIRE( fp3d_compositor::requested() );
    REQUIRE( SDL_InitSubSystem( SDL_INIT_VIDEO ) );
    on_out_of_scope quit_video( []() {
        SDL_QuitSubSystem( SDL_INIT_VIDEO );
    } );
    SDL_Window_Ptr window( SDL_CreateWindow( "Simple windows regression", 1280, 720, SDL_WINDOW_HIDDEN ) );
    REQUIRE( window );
    SDL_SetHintWithPriority( SDL_HINT_GPU_DRIVER, "direct3d12", SDL_HINT_OVERRIDE );
    SDL_Renderer_Ptr renderer( SDL_CreateRenderer( window.get(), "gpu" ) );
    REQUIRE( renderer );
    GeometryRenderer_Ptr geometry = std::make_unique<DefaultGeometryRenderer>();
    auto previous_client = std::move( imclient );
    imclient = std::make_unique<cataimgui::client>( renderer, window, geometry );
    on_out_of_scope cleanup( [&]() {
        fp3d_compositor::release();
        ImGui_ImplSDLRenderer3_Shutdown();
        imclient.reset();
        ImGui::DestroyContext();
        imclient = std::move( previous_client );
    } );
    color_loader<SDL_Color>().load( windowsPalette );
    init_colors();
    REQUIRE( ImGui::GetIO().Fonts->AddFontFromFileTTF( "data/font/unifont.ttf", 18, nullptr,
             ImGui::GetIO().Fonts->GetGlyphRangesChineseFull() ) );
    fp3d_compositor::attach( renderer.get(), window.get() );
    fp3d_compositor::set_input_context( "MAIN_MENU" );
    fp3d_compositor::apply_modes( !two_d, modern );
    CHECK_FALSE( fp3d_simple_ui::active() );
    fp3d_compositor::set_input_context( "DEFAULTMODE" );
    if( !two_d ) {
        fp3d_compositor::publish( fp3d_snapshot::scene_snapshot{} );
    }
    fp3d_compositor::set_input_context( "TEST_MODAL" );
    REQUIRE( fp3d_simple_ui::active() );
    CHECK( fp3d_compositor::turn_based() == !two_d );
    clear_map();
    clear_avatar();
    avatar &you = get_avatar();
    REQUIRE( you.wear_item( item( itype_id( "backpack" ), calendar::turn ) ) );
    const item_location apple = you.i_add( item( itype_id( "apple" ), calendar::turn ) );
    REQUIRE( apple );
    item ammo_item( itype_id( "9mm" ), calendar::turn );
    ammo_item.charges = 30;
    const item_location ammo = you.i_add( ammo_item );
    const item_location magazine = you.i_add( item( itype_id( "glockmag" ), calendar::turn ) );
    REQUIRE( ammo );
    REQUIRE( magazine );
    you.set_mutation( trait_id( "WEB_WEAVER" ) );
    you.add_bionic( bionic_id( "bio_flashlight" ) );
    you.martial_arts_data->add_martialart( matype_id( "style_karate" ) );
    restore_on_out_of_scope restore_test( test_mode );
    test_mode = false;
    const auto before_time = calendar::turn;
    const auto before_rng = rng_get_engine();
    const int colors = GImGui->ColorStack.Size;
    const int before_moves = you.get_moves();
    const int variables = GImGui->StyleVarStack.Size;
    const ImVec4 background = ImGui::GetStyleColorVec4( ImGuiCol_WindowBg );
    const auto frame = [&]() {
        const auto draw_rng = rng_get_engine();
        SDL_SetRenderDrawColor( renderer.get(), 60, 80, 100, 255 );
        REQUIRE( SDL_RenderClear( renderer.get() ) );
        ui_manager::redraw();
        CHECK( GImGui->ColorStack.Size == colors );
        CHECK( GImGui->StyleVarStack.Size == variables );
        CHECK( ImGui::GetStyleColorVec4( ImGuiCol_WindowBg ).w == background.w );
        CHECK( rng_get_engine() == draw_rng );
    };
    const auto save = [&]( const std::string & name ) {
        if( const char *directory = std::getenv( "CDDA_FP3D_RENDER_REPORT_DIR" ) ) {
            std::filesystem::create_directories( directory );
            int width = 0;
            int height = 0;
            REQUIRE( SDL_GetCurrentRenderOutputSize( renderer.get(), &width, &height ) );
            SDL_Surface_Ptr picture( CreateSurfaceWithFormat( 0, width, height, 32,
                                     SDL_PIXELFORMAT_RGBA8888 ) );
            REQUIRE( picture );
            REQUIRE( ReadRenderPixels( renderer.get(), nullptr, picture->format,
                                           picture->pixels, picture->pitch ) == 0 );
            const std::string filename = ( two_d ? "2d-" : "" ) + name + ".png";
            CHECK( IMG_SavePNG( picture.get(), ( std::filesystem::path( directory ) /
                                                 filename ).u8string().c_str() ) );
        }
    };

    const auto click = [&]( float x, float y ) {
        ImGui::GetIO().AddMousePosEvent( x, y );
        frame();
        ImGui::GetIO().AddMouseButtonEvent( 0, true );
        frame();
        ImGui::GetIO().AddMouseButtonEvent( 0, false );
        frame();
    };

    {
        picker_preset preset;
        visible_multi selector( you, preset );
        selector.set_title( "简易多选回归" );
        selector.add_character_items( you );
        selector.set_filter( "apple" );
        auto ui = selector.create_or_get_ui_adaptor();
        frame();
        frame();
        ImGuiWindow *items = find_window( "/items" );
        REQUIRE( items );
        CHECK( selector.selection().empty() );
        const ImVec2 checkbox( items->DC.CursorStartPos.x + 8, items->DC.CursorStartPos.y + 8 );
        {
            auto information = fp3d_simple_ui::item_information( *apple );
            item_info_data data( "遮挡输入验证", apple->type_name(), information, {} );
            iteminfo_window details( data, point( -1, -1 ), 80, 0 );
            frame();
            frame();
            click( checkbox.x, checkbox.y );
            CHECK_FALSE( selector.take_simple_input() );
            CHECK( selector.selection().empty() );
        }
        frame();
        frame();
        items = find_window( "/items" );
        REQUIRE( items );
        click( items->DC.CursorStartPos.x + 8, items->DC.CursorStartPos.y + 8 );
        auto input = selector.take_simple_input();
        REQUIRE( input );
        CHECK( input->action == "SELECT" );
        REQUIRE( input->entry );
        CHECK( input->entry->any_item() == apple );
        selector.apply( *input );
        REQUIRE( selector.selection().size() == 1 );
        CHECK( selector.selection().front().first == apple );
        CHECK( selector.selection().front().second == 1 );
        CHECK_FALSE( selector.take_simple_input() );
        frame();
        save( "multiselect" );
        items = find_window( "/items" );
        REQUIRE( items );
        click( items->DC.CursorStartPos.x + 8, items->DC.CursorStartPos.y + 8 );
        input = selector.take_simple_input();
        REQUIRE( input );
        selector.apply( *input );
        CHECK( selector.selection().empty() );
        ImGuiWindow *root = find_window( "简易多选回归##" );
        REQUIRE( root );
        click( root->Pos.x + root->Size.x - 16, root->Pos.y + 13 );
        input = selector.take_simple_input();
        REQUIRE( input );
        CHECK( input->action == "QUIT" );
        ui.reset();
        CHECK_FALSE( selector.take_simple_input() );
    }
    {
        INFO( "before ammo chooser" );
        CHECK( rng_get_engine() == before_rng );
        ammo_preset preset;
        visible_ammo selector( you, magazine, preset );
        selector.set_title( "简易弹药回归" );
        selector.add_character_items( you );
        selector.set_filter( "9mm" );
        selector.set_all_entries_chosen_count();
        INFO( "after native ammo quantity preview" );
        CHECK( rng_get_engine() == before_rng );
        auto ui = selector.create_or_get_ui_adaptor();
        frame();
        frame();
        ImGuiWindow *items = find_window( "/items" );
        REQUIRE( items );
        click( items->DC.CursorStartPos.x + 60, items->DC.CursorStartPos.y + 8 );
        auto input = selector.take_simple_input();
        REQUIRE( input );
        CHECK( input->action == "MOUSE_MOVE" );
        REQUIRE( input->entry );
        CHECK( input->entry->any_item() == ammo );
        CHECK( input->entry->chosen_count == 15 );
        frame();
        save( "ammunition" );
        ImGuiWindow *root = find_window( "简易弹药回归##" );
        REQUIRE( root );
        click( root->DC.CursorStartPos.x + 10,
               root->DC.CursorPosPrevLine.y - root->CalcFontSize() - 16 + 8 );
        input = selector.take_simple_input();
        REQUIRE( input );
        CHECK( input->action == "DECREASE_COUNT" );
        CHECK_FALSE( input->entry );
        CHECK( ammo->charges == 30 );
        CHECK( magazine->ammo_remaining() == 0 );
    }
    {
        INFO( "before native item-info fixture" );
        CHECK( rng_get_engine() == before_rng );
        std::vector<iteminfo> information = fp3d_simple_ui::item_information( *apple );
        INFO( "after native item-info fixture" );
        CHECK( rng_get_engine() == before_rng );
        information.emplace_back( "DESCRIPTION", std::string( 6000, 'A' ) );
        item_info_data data( "苹果详情 / 简易窗口", apple->type_name(), information, {} );
        data.handle_scrolling = true;
        data.arrow_scrolling = true;
        iteminfo_window details( data, point( -1, -1 ), 80, 0 );
        frame();
        frame();
        ImGuiWindow *body = find_window( "/item details" );
        REQUIRE( body );
        CHECK( body->ScrollMax.y > 0 );
        save( "item-information" );
    }
    {
        visible_unload selector( you );
        selector.set_title( "卸载选择回归" );
        selector.add_character_items( you );
        selector.set_filter( "Glock" );
        auto ui = selector.create_or_get_ui_adaptor();
        frame();
        frame();
        ImGuiWindow *root = find_window( "卸载选择回归##" );
        REQUIRE( root );
        save( "unload-selection" );
        click( root->DC.CursorStartPos.x + 40,
               root->DC.CursorPosPrevLine.y - root->CalcFontSize() - 16 + 8 );
        const auto input = selector.take_simple_input();
        REQUIRE( input );
        CHECK( input->action == "CONTAIN_MODE" );
        CHECK_FALSE( input->entry );
    }
    {
        item_location backpack;
        for( const item_location &location : you.top_items_loc() ) {
            if( location->typeId() == itype_id( "backpack" ) ) {
                backpack = location;
            }
        }
        REQUIRE( backpack );
        visible_examiner examiner( you, backpack );
        examiner.set_title( "容器详情回归" );
        examiner.set_filter( "apple" );
        auto ui = examiner.create_or_get_ui_adaptor();
        frame();
        frame();
        REQUIRE( find_window( "容器详情回归##" ) );
        REQUIRE( find_window( "/details" ) );
        save( "container-information" );
        ui.reset();
        CHECK( examiner.cleanup() == EXAMINED_CONTENTS_UNCHANGED );
    }

    {
        uilist menu;
        menu.title = "物品操作 / 简易窗口";
        menu.text = "选择操作；无法使用的选项保留原因。长说明可以单独滚动。";
        menu.desc_enabled = true;
        menu.addentry_desc( 41, true, 'a', "查看详情", "保留原版效果、消耗与检查。" );
        menu.addentry_desc( 42, false, 'b', "无法使用", "缺少必要的工具。" );
        for( int i = 0; i < 120; ++i ) {
            menu.addentry_desc( i + 100, true, MENU_AUTOASSIGN, "物品操作 " + std::to_string( i ),
                                std::string( 2000, 'A' ) + "中文说明" );
        }
        auto ui = menu.create_or_get_ui();
        for( const point resolution : {
                 point( 1280, 720 ), point( 1920, 1080 ), point( 640, 480 )
             } ) {
            SDL_SetWindowSize( window.get(), resolution.x, resolution.y );
            ui_manager::screen_resized();
            frame();
            frame();
            ImGuiWindow *root = find_window( "物品操作 / 简易窗口##" );
            REQUIRE( root );
            CHECK( root->Pos.x >= 0 );
            CHECK( root->Pos.y >= 0 );
            CHECK( root->Pos.x + root->Size.x <= resolution.x + 1 );
            CHECK( root->Pos.y + root->Size.y <= resolution.y + 1 );
            ImGuiWindow *choices = find_window( "/choices" );
            REQUIRE( choices );
            CHECK( choices->ScrollMax.y > 0 );
            save( "choices-" + std::to_string( resolution.y ) );
        }
        SDL_SetWindowSize( window.get(), 1280, 720 );
        ui_manager::screen_resized();
        frame();
        frame();
        ImGuiWindow *choices = find_window( "/choices" );
        REQUIRE( choices );
        const auto click_row = [&]( int row ) {
            const float row_height = choices->CalcFontSize() + 12 + ImGui::GetStyle().ItemSpacing.y;
            ImGui::GetIO().AddMousePosEvent( choices->DC.CursorStartPos.x + 30,
                                             choices->DC.CursorStartPos.y + row * row_height + 8 );
            frame();
            ImGui::GetIO().AddMouseButtonEvent( 0, true );
            frame();
            ImGui::GetIO().AddMouseButtonEvent( 0, false );
            frame();
        };
        click_row( 1 );
        CHECK( menu.selected == 0 );
        click_row( 2 );
        CHECK( menu.selected == 2 );
        CHECK( menu.entries[menu.selected].retval == 100 );
        menu.entries.clear();
        menu.filterlist();
        frame();
        CHECK( menu.selected == -1 );
    }
    {
        number_input_popup<int> input( 40, 5, "选择数量" );
        input.set_description( "输入转移数量；取消会保留原来的数量。", c_white );
        input.set_label( "数量" );
        frame();
        frame();
        save( "quantity" );
        ImGuiWindow *root = find_window( "选择数量##" );
        REQUIRE( root );
        // Bottom row: real mouse release on the Confirm button.
        ImGui::GetIO().AddMousePosEvent( root->DC.CursorStartPos.x + 25,
                                         root->DC.CursorPosPrevLine.y + 8 );
        frame();
        ImGui::GetIO().AddMouseButtonEvent( 0, true );
        frame();
        ImGui::GetIO().AddMouseButtonEvent( 0, false );
        frame();
        CHECK( input.get_button_action() == "TEXT.CONFIRM" );
    }
    {
        visible_query query;
        query.context( "YESNO" ).message( "%s",
                                          "是否继续？实际结果由原版确认。" ).option( "YES" ).option( "NO" ).cursor( 1 );
        auto ui = query.create_or_get_impl();
        frame();
        frame();
        save( "confirmation" );
        REQUIRE( find_window( "QUERY_POPUP##" ) );
    }
    for( const bool anykey : { false, true } ) {
        visible_query query;
        query.context( "POPUP_WAIT" ).message( "%s", "你无法屠宰它；你缺少一些工具。" )
        .allow_cancel( !anykey ).allow_anykey( anykey );
        const auto ui = query.create_or_get_impl();
        frame();
        frame();
        const ImGuiWindow *root = find_window( "QUERY_POPUP##" );
        REQUIRE( root );
        ImGui::GetIO().AddMousePosEvent( root->DC.CursorStartPos.x + 12,
                                         root->DC.CursorPosPrevLine.y + 8 );
        frame();
        ImGui::GetIO().AddMouseButtonEvent( 0, true );
        frame();
        ImGui::GetIO().AddMouseButtonEvent( 0, false );
        if( anykey ) {
            // The other path releases the mouse during query's own first redraw.
            frame();
        }
        const query_popup::result result = query.query();
        CHECK_FALSE( result.wait_input );
        CHECK( result.action == ( anykey ? "ANY_INPUT" : "QUIT" ) );
        CHECK( result.evt.type == input_event_t::error );
    }
    {
        bool visible = true;
        int draws = 0;
        auto adapted = fp3d_simple_ui::create_panel( "适配窗口", [&]( cataimgui::window & panel ) {
            ++draws;
            CHECK( ImGui::GetStyleColorVec4( ImGuiCol_Text ).x == 1.f );
            CHECK( ImGui::GetStyleColorVec4( ImGuiCol_WindowBg ).w == Approx( two_d ? 1.f : .72f ) );
            panel.action_button( "CONFIRM", "执行原版操作" );
        }, [&]() {
            return visible;
        } );
        frame();
        frame();
        CHECK( draws >= 2 );
        visible = false;
        const int previous_draws = draws;
        frame();
        CHECK( draws == previous_draws );
        CHECK_FALSE( find_window( "适配窗口##" ) );
        visible = true;
        frame();
        CHECK( draws > previous_draws );
    }
    {
        SDL_SetWindowSize( window.get(), 640, 480 );
        std::vector<ImGuiID> page_ids;
        for( int page = 9; page <= 11; ++page ) {
            const auto panel = fp3d_modern_ui::create( you, get_map(), 150, false, page );
            frame();
            frame();
            const ImGuiWindow *body = find_window( "/能力操作_" );
            REQUIRE( body );
            CHECK( body->Size.x > 0 );
            CHECK( body->Size.y > 0 );
            CHECK( body->Pos.x + body->Size.x <= ImGui::GetIO().DisplaySize.x );
            CHECK( body->Pos.y + body->Size.y <= ImGui::GetIO().DisplaySize.y );
            for( const ImGuiID previous : page_ids ) {
                CHECK( body->ID != previous );
            }
            page_ids.push_back( body->ID );
            save( "survival-ability-" + std::to_string( page ) );
        }
        SDL_SetWindowSize( window.get(), 1280, 720 );
    }
    CHECK( fp3d_simple_ui::text_color( c_black ).x == Approx( .88f ) );
    nc_color white = c_white;
    nc_color red = c_red;
    CHECK( fp3d_simple_ui::text_color( c_white ).x == cataimgui::imvec4_from_color( white ).x );
    CHECK( fp3d_simple_ui::text_color( c_red ).y == cataimgui::imvec4_from_color( red ).y );
    fp3d_compositor::apply_modes( !two_d, false );
    CHECK( fp3d_simple_ui::active() );
    fp3d_compositor::apply_modes( false, false );
    CHECK( fp3d_simple_ui::active() );
    fp3d_compositor::set_input_context( "MAIN_MENU" );
    CHECK_FALSE( fp3d_simple_ui::active() );
    nc_color black = c_black;
    CHECK( fp3d_simple_ui::text_color( c_black ).x == cataimgui::imvec4_from_color( black ).x );
    {
        const fp3d_simple_ui::scoped_theme unchanged;
        CHECK( GImGui->ColorStack.Size == colors );
    }
    fp3d_compositor::apply_modes( false, true );
    fp3d_compositor::set_input_context( "DEFAULTMODE" );
    CHECK( fp3d_simple_ui::active() );
    fp3d_compositor::set_input_context( "MAIN_MENU" );
    fp3d_compositor::set_input_context( "TEST_MODAL" );
    CHECK_FALSE( fp3d_simple_ui::active() );
    {
        fp3d_compositor::apply_modes( true, true );
        fp3d_compositor::publish( fp3d_snapshot::scene_snapshot{} );
        fp3d_compositor::set_input_context( "UILIST" );
        REQUIRE( fp3d_compositor::turn_based() );
        SDL_Texture_Ptr background_layer( SDL_CreateTexture( renderer.get(), SDL_PIXELFORMAT_ARGB8888,
                                          SDL_TEXTUREACCESS_TARGET, 1280, 720 ) );
        REQUIRE( background_layer );
        REQUIRE( SDL_SetRenderTarget( renderer.get(), background_layer.get() ) );
        REQUIRE( SDL_SetRenderDrawColor( renderer.get(), 40, 80, 120, 255 ) );
        REQUIRE( SDL_RenderClear( renderer.get() ) );
        int marker_x = 24;
        auto menu = fp3d_simple_ui::create_panel( "主菜单", [&]( cataimgui::window & ) {
            const float x = marker_x;
            ImGui::GetForegroundDrawList()->AddRectFilled( ImVec2( x, 12 ), ImVec2( x + 20, 32 ),
                    IM_COL32( 240, 20, 20, 128 ) );
            ImGui::TextUnformatted( "菜单项" );
        } );
        const auto present = [&]() {
            REQUIRE( SDL_SetRenderTarget( renderer.get(), nullptr ) );
            REQUIRE( RenderTexturePixels( renderer.get(), background_layer.get(), nullptr, nullptr ) == 0 );
            imclient->present_overlay();
        };
        const auto pixel = [&]( int x ) {
            const SDL_Rect point{ x, 20, 1, 1 };
            std::uint32_t value = 0;
            REQUIRE( ReadRenderPixels( renderer.get(), &point, SDL_PIXELFORMAT_RGBA8888,
                                          &value, sizeof( value ) ) == 0 );
            return value;
        };
        constexpr std::uint32_t backdrop = 0x285078ffu;
        ui_manager::redraw();
        ui_manager::redraw();
        REQUIRE( SDL_GetRenderTarget( renderer.get() ) == background_layer.get() );
        CHECK( pixel( 30 ) == backdrop );
        present();
        CHECK( ( pixel( 30 ) >> 24 ) == Approx( 140 ).margin( 2 ) );

        marker_x = 104;
        REQUIRE( SDL_SetRenderTarget( renderer.get(), background_layer.get() ) );
        ui_manager::redraw();
        present();
        CHECK( pixel( 30 ) == backdrop );
        CHECK( pixel( 110 ) != backdrop );

        menu.reset();
        present();
        CHECK( pixel( 110 ) == backdrop );
        fp3d_compositor::set_input_context( "DEFAULTMODE" );
    }
    CHECK( calendar::turn == before_time );
    CHECK( rng_get_engine() == before_rng );
    CHECK( you.get_moves() == before_moves );
}
#endif
