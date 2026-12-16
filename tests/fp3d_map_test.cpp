#include <string_view>
#include "avatar_action.h"
#include "fp3d_camera.h"
#include "fp3d_compositor.h"
#include "gates.h"
#include "vehicle.h"
#include "fp3d_map.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include <limits>
#include <memory>
#include <sstream>
#include "game.h"
#include "json.h"
#include "json_loader.h"
#include "avatar.h"
#include "calendar.h"
#include "cata_catch.h"
#include "cata_scope_helpers.h"
#include "map.h"
#include "map_helpers.h"
#include "monster.h"
#include "map_scale_constants.h"
#include "omdata.h"
#include "overmap.h"
#include "overmapbuffer.h"
#include "player_helpers.h"
#include "rng.h"
TEST_CASE( "fp3d_map_obeys_native_knowledge_notes_and_route_without_simulation", "[fp3d][map_ui]" )
{
    clear_avatar();
    clear_map();
    avatar &you = get_avatar();
    you.setpos( get_map(), tripoint_bub_ms( 65, 65, 0 ) );
    const auto p = you.pos_abs_omt();
    const auto q = p + tripoint_rel_omt( 1, 0, 0 );
    const auto old_p = overmap_buffer.ter( p );
    const auto old_q = overmap_buffer.ter( q );
    const auto seen_p = overmap_buffer.seen( p );
    const auto seen_q = overmap_buffer.seen( q );
    const bool had_note = overmap_buffer.has_note( q );
    const std::string old_note = overmap_buffer.note( q );
    const auto old_route = you.omt_path;
    const auto map_p = overmap_buffer.get_existing_om_global( p );
    const auto map_q = overmap_buffer.get_existing_om_global( q );
    REQUIRE( static_cast<bool>( map_p ) );
    REQUIRE( static_cast<bool>( map_q ) );
    on_out_of_scope restore( [&]() {
        overmap_buffer.ter_set( p, old_p );
        overmap_buffer.ter_set( q, old_q );
        map_p.om->set_seen( map_p.local, seen_p, true );
        map_q.om->set_seen( map_q.local, seen_q, true );
        if( had_note ) {
            overmap_buffer.add_note( q, old_note );
        } else {
            overmap_buffer.delete_note( q );
        }
        you.omt_path = old_route;
    } );
    overmap_buffer.ter_set( p, oter_str_id( "forest" ).id() );
    overmap_buffer.ter_set( q, oter_str_id( "forest_thick" ).id() );
    map_p.om->set_seen( map_p.local, om_vision_level::vague, true );
    map_q.om->set_seen( map_q.local, om_vision_level::unseen, true );
    REQUIRE( overmap_buffer.seen( p ) == om_vision_level::vague );
    REQUIRE( overmap_buffer.seen( q ) == om_vision_level::unseen );
    overmap_buffer.add_note( q, "玩家手写的未知地区标记" );
    you.omt_path = { q, p };
    const auto before_rng = rng_get_engine();
    const auto before_time = calendar::turn;
    const int before_moves = you.get_moves();
    const auto view = fp3d_map::capture( you, p, 4 );
    REQUIRE( view.cells.size() == 81 );
    CHECK( view.player == p );
    REQUIRE( view.objective );
    CHECK( *view.objective == q );
    const auto known = std::find_if( view.cells.begin(), view.cells.end(),
    [&]( const auto & row ) {
        return row.position == p;
    } );
    REQUIRE( known != view.cells.end() );
    CHECK( known->known );
    CHECK( known->name == oter_str_id( "forest" )->get_name( om_vision_level::vague ) );
    CHECK( known->symbol == oter_str_id( "forest" )->get_symbol( om_vision_level::vague ) );
    CHECK( known->route );
    const auto unknown = std::find_if( view.cells.begin(), view.cells.end(),
    [&]( const auto & row ) {
        return row.position == q;
    } );
    REQUIRE( unknown != view.cells.end() );
    CHECK_FALSE( unknown->known );
    CHECK( unknown->name == fp3d_ui::text( "Unexplored", "未探索" ) );
    CHECK( unknown->symbol.empty() );
    CHECK( unknown->note == "玩家手写的未知地区标记" );
    CHECK( unknown->route );
    CHECK( unknown->objective );
    CHECK( overmap_buffer.seen( q ) == om_vision_level::unseen );
    CHECK( you.omt_path == std::vector<tripoint_abs_omt> { q, p } );
    CHECK( rng_get_engine() == before_rng );
    CHECK( calendar::turn == before_time );
    CHECK( you.get_moves() == before_moves );
}

TEST_CASE( "fp3d_map_does_not_generate_distant_overmaps_and_bounds_view_size", "[fp3d][map_ui]" )
{
    clear_avatar();
    const tripoint_abs_omt remote( 2000000, 2000000, 0 );
    REQUIRE_FALSE( static_cast<bool>( overmap_buffer.get_existing_om_global( remote ) ) );
    const auto before_rng = rng_get_engine();
    const auto view = fp3d_map::capture( get_avatar(),
                                         tripoint_abs_omt( remote.xy(), 100 ), std::numeric_limits<int>::max() );
    CHECK( view.radius == 32 );
    CHECK( view.center.z() == OVERMAP_HEIGHT );
    CHECK( view.cells.size() == 4225 );
    CHECK( std::all_of( view.cells.begin(), view.cells.end(), []( const auto & row ) {
        return !row.known && row.symbol.empty() && row.note.empty();
    } ) );
    CHECK_FALSE( static_cast<bool>( overmap_buffer.get_existing_om_global( remote ) ) );
    CHECK( rng_get_engine() == before_rng );
}
TEST_CASE( "fp3d_map_edits_native_notes_without_exploration_or_simulation", "[fp3d][map_ui]" )
{
    clear_avatar();
    clear_map();
    avatar &you = get_avatar();
    const auto position = you.pos_abs_omt() + tripoint_rel_omt( 2, 3, 0 );
    const auto existing = overmap_buffer.get_existing_om_global( position );
    REQUIRE( existing );
    const auto old_vision = overmap_buffer.seen( position );
    const auto old_note = overmap_buffer.note( position );
    const auto old_danger = overmap_buffer.note_danger_radius( position );
    const bool had_note = overmap_buffer.has_note( position );
    on_out_of_scope restore( [&]() {
        existing.om->set_seen( existing.local, old_vision, true );
        if( had_note ) {
            overmap_buffer.add_note( position, old_note );
            overmap_buffer.mark_note_dangerous( position, old_danger, old_danger >= 0 );
        } else {
            overmap_buffer.delete_note( position );
        }
    } );
    existing.om->set_seen( existing.local, om_vision_level::unseen, true );
    const auto clock = calendar::turn;
    const auto moves = you.get_moves();
    const auto engine = rng_get_engine();
    const auto route = you.omt_path;
    std::string error;
    const std::string first = "!:R;物资点 ## 中文标记\n待搜索";
    REQUIRE( fp3d_map::write_note( position, first, error ) );
    CHECK( error.empty() );
    CHECK( overmap_buffer.note( position ) == first );
    overmap_buffer.mark_note_dangerous( position, 3, true );
    const std::string revised = "!:G;物资已取走 <color_white>留待返回</color>";
    REQUIRE( fp3d_map::write_note( position, revised, error ) );
    CHECK( overmap_buffer.note( position ) == revised );
    CHECK( overmap_buffer.note_danger_radius( position ) == 3 );
    const auto view = fp3d_map::capture( you, position, 4 );
    const auto row = std::find_if( view.cells.begin(), view.cells.end(), [&]( const auto &entry ) {
        return entry.position == position;
    } );
    REQUIRE( row != view.cells.end() );
    CHECK( row->editable );
    CHECK_FALSE( row->known );
    CHECK( row->note_text == revised );
    CHECK( row->note == "物资已取走 留待返回" );
    CHECK( overmap_buffer.seen( position ) == om_vision_level::unseen );

    // Native overmap view serialization, with no FP3D fields or alternate note storage.
    std::ostringstream saved;
    existing.om->serialize_view( saved );
    const auto text = saved.str();
    auto restored = std::make_unique<overmap>( point_abs_om::zero );
    restore_on_out_of_scope restore_version( savegame_loading_version );
    savegame_loading_version = savegame_version;
    const JsonValue json = json_loader::from_string( text.substr( text.find( '\n' ) + 1 ) );
    restored->unserialize_view( json.get_object() );
    CHECK( restored->note( existing.local ) == revised );
    CHECK( restored->note_danger_radius( existing.local ) == 3 );
    CHECK( restored->seen( existing.local ) == om_vision_level::unseen );

    REQUIRE( fp3d_map::write_note( position, "", error ) );
    CHECK_FALSE( overmap_buffer.has_note( position ) );
    CHECK( overmap_buffer.note_danger_radius( position ) == -1 );
    REQUIRE( fp3d_map::write_note( position, "", error ) );
    CHECK_FALSE( overmap_buffer.has_note( position ) );
    CHECK( calendar::turn == clock );
    CHECK( you.get_moves() == moves );
    CHECK( rng_get_engine() == engine );
    CHECK( you.omt_path == route );
}

TEST_CASE( "fp3d_map_native_colored_x_markers_round_trip", "[fp3d][map_ui]" )
{
    clear_avatar();
    clear_map();
    avatar &you = get_avatar();
    const tripoint_abs_omt location = you.pos_abs_omt() + tripoint_rel_omt( 3, 0, 0 );
    const std::string old_note = overmap_buffer.note( location );
    const bool had_note = overmap_buffer.has_note( location );
    on_out_of_scope restore( [&]() {
        std::string error;
        CHECK( fp3d_map::write_note( location, had_note ? old_note : std::string(), error ) );
    } );
    for( int i = 0; i < fp3d_map::marker_palette_size; ++i ) {
        const std::string written = fp3d_map::format_marker( "物资仓库", i );
        CHECK( fp3d_map::marker_color_index( written ) == i );
        CHECK( fp3d_map::marker_label( written ) == "物资仓库" );
        std::string error;
        REQUIRE( fp3d_map::write_note( location, written, error ) );
        CHECK( overmap_buffer.note( location ) == written );
        const auto view = fp3d_map::capture( you, location, 4 );
        const auto found = std::find_if( view.cells.begin(), view.cells.end(),
        [&]( const fp3d_map::cell & entry ) {
            return entry.position == location;
        } );
        REQUIRE( found != view.cells.end() );
        CHECK( found->note == "物资仓库" );
        const auto nearby = fp3d_map::compass_markers( you.pos_abs_omt() );
        CHECK( std::any_of( nearby.begin(), nearby.end(), [&]( const auto &marker ) {
            return marker.position == location;
        } ) );
    }
}

TEST_CASE( "fp3d_map_note_writes_reject_unloaded_regions_and_invalid_layers", "[fp3d][map_ui]" )
{
    const tripoint_abs_omt remote( 2000000, 2000000, 0 );
    REQUIRE_FALSE( static_cast<bool>( overmap_buffer.get_existing_om_global( remote ) ) );
    const auto engine = rng_get_engine();
    const auto clock = calendar::turn;
    const auto moves = get_avatar().get_moves();
    std::string error;
    CHECK_FALSE( fp3d_map::write_note( remote, "不生成远方地形", error ) );
    CHECK_FALSE( error.empty() );
    CHECK_FALSE( fp3d_map::write_note( remote, "", error ) );
    CHECK_FALSE( static_cast<bool>( overmap_buffer.get_existing_om_global( remote ) ) );
    for( int layer : { -OVERMAP_DEPTH - 1, OVERMAP_HEIGHT + 1 } ) {
        CHECK_FALSE( fp3d_map::write_note( tripoint_abs_omt( get_avatar().pos_abs_omt().xy(), layer ),
                                         "无效楼层", error ) );
        CHECK_FALSE( error.empty() );
    }
    CHECK( rng_get_engine() == engine );
    CHECK( calendar::turn == clock );
    CHECK( get_avatar().get_moves() == moves );
}
#endif

#if defined(TILES) && defined(ENABLE_FP3D) && defined(_WIN32)
TEST_CASE( "Native doors and combat queue their confirmed 3D player activities",
           "[.][fp3d][vrm][door_activity][unarmed_activity]" )
{
    struct video_scope {
        ~video_scope() {
            SDL_QuitSubSystem( SDL_INIT_VIDEO );
        }
    };
    REQUIRE( SDL_InitSubSystem( SDL_INIT_VIDEO ) );
    const video_scope video;
    const std::unique_ptr<SDL_Window, decltype( &SDL_DestroyWindow )> window(
        SDL_CreateWindow( "Door activity regression", 192, 128, SDL_WINDOW_HIDDEN ), SDL_DestroyWindow );
    REQUIRE( window );
    const std::unique_ptr<SDL_GPUDevice, decltype( &SDL_DestroyGPUDevice )> device(
        SDL_CreateGPUDevice( SDL_GPU_SHADERFORMAT_DXBC | SDL_GPU_SHADERFORMAT_DXIL,
                             false, "direct3d12" ), SDL_DestroyGPUDevice );
    REQUIRE( device );
    const std::unique_ptr<SDL_Renderer, decltype( &SDL_DestroyRenderer )> renderer(
        SDL_CreateGPURenderer( device.get(), window.get() ), SDL_DestroyRenderer );
    REQUIRE( renderer );
    struct compositor_scope {
        ~compositor_scope() {
            fp3d_compositor::release();
        }
    } compositor;
    fp3d_compositor::attach( renderer.get(), window.get() );
    fp3d_compositor::apply_modes( true, true );
    fp3d_compositor::set_input_context( "DEFAULTMODE" );
    REQUIRE( fp3d_compositor::view_3d() );
    fp3d_compositor::set_camera_mode( fp3d_camera::view_mode::overhead );
    REQUIRE( fp3d_compositor::overhead() );

    struct log_scope {
        SDL_LogOutputFunction old = nullptr;
        void *data = nullptr;
        SDL_LogPriority priority = SDL_GetLogPriority( SDL_LOG_CATEGORY_RENDER );
        unsigned door_events = 0;
        unsigned punch_events = 0;
        unsigned armed_events = 0;
        std::string last_punch;
        log_scope() {
            SDL_GetLogOutputFunction( &old, &data );
            SDL_SetLogPriority( SDL_LOG_CATEGORY_RENDER, SDL_LOG_PRIORITY_INFO );
            SDL_SetLogOutputFunction( callback, this );
        }
        ~log_scope() {
            SDL_SetLogOutputFunction( old, data );
            SDL_SetLogPriority( SDL_LOG_CATEGORY_RENDER, priority );
        }
        static void SDLCALL callback( void *userdata, int category, SDL_LogPriority level,
                                      const char *message ) {
            auto &self = *static_cast<log_scope *>( userdata );
            if( category == SDL_LOG_CATEGORY_RENDER &&
                std::string_view( message ).find( "queued player activity Door Interact" ) !=
                std::string_view::npos ) {
                ++self.door_events;
            } else if( category == SDL_LOG_CATEGORY_RENDER ) {
                const std::string_view line( message );
                if( line.find( "queued player activity Unarmed Punch" ) != std::string_view::npos ) {
                    ++self.punch_events;
                    self.last_punch = message;
                }
                self.armed_events += line.find( "queued player activity Melee" ) != std::string_view::npos;
            }
            if( self.old ) {
                self.old( self.data, category, level, message );
            }
        }
    } logs;

    clear_map();
    clear_avatar();
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms start( 60, 60, 0 );
    const tripoint_bub_ms door = start + tripoint_rel_ms::east;
    const auto closed = ter_str_id( "t_door_c" ).id();
    const auto opened = ter_str_id( "t_door_o" ).id();
    const auto locked = ter_str_id( "t_door_locked" ).id();
    you.setpos( here, start );
    here.ter_set( door, closed );

    REQUIRE( here.open_door( you, door, true, true ) );
    CHECK( here.ter( door ) == closed );
    CHECK( logs.door_events == 0 );
    REQUIRE( here.open_door( you, door, true ) );
    CHECK( here.ter( door ) == opened );
    CHECK( logs.door_events == 1 );
    doors::close_door( here, you, door );
    CHECK( here.ter( door ) == closed );
    CHECK( logs.door_events == 2 );
    doors::close_door( here, you, door );
    CHECK( logs.door_events == 2 );

    here.ter_set( door, locked );
    CHECK_FALSE( here.open_door( you, door, false ) );
    CHECK( logs.door_events == 2 );
    REQUIRE( here.open_door( you, door, true ) );
    CHECK( here.ter( door ) == opened );
    CHECK( logs.door_events == 3 );
    you.setpos( here, door );
    doors::close_door( here, you, door );
    CHECK( here.ter( door ) == opened );
    CHECK( logs.door_events == 3 );
    you.setpos( here, start );

    const auto closed_gate = ter_str_id( "t_fencegate_c" ).id();
    const auto opened_gate = ter_str_id( "t_fencegate_o" ).id();
    here.ter_set( door, closed_gate );
    REQUIRE( here.open_door( you, door, true ) );
    CHECK( here.ter( door ) == opened_gate );
    CHECK( logs.door_events == 4 );
    doors::close_door( here, you, door );
    CHECK( here.ter( door ) == closed_gate );
    CHECK( logs.door_events == 5 );

    here.ter_set( door, ter_str_id( "t_pavement" ).id() );
    vehicle *car = here.add_vehicle( vproto_id( "none" ), door, 0_degrees, 0, 0, false );
    REQUIRE( car );
    REQUIRE( car->install_part( here, point_rel_ms::zero, vpart_id( "frame" ) ) >= 0 );
    const int car_door = car->install_part( here, point_rel_ms::zero, vpart_id( "door" ) );
    REQUIRE( car_door >= 0 );
    car->set_owner( you );
    here.add_vehicle_to_cache( car );
    REQUIRE( here.veh_at( door ) );
    car->close( here, car_door );
    REQUIRE_FALSE( car->part( car_door ).open );
    REQUIRE( avatar_action::move( you, here, tripoint_rel_ms::east ) );
    CHECK( car->part( car_door ).open );
    CHECK( you.pos_bub( here ) == start );
    CHECK( logs.door_events == 6 );
    doors::close_door( here, you, door );
    CHECK_FALSE( car->part( car_door ).open );
    CHECK( logs.door_events == 7 );
    here.destroy_vehicle( car );

    monster &target = spawn_test_monster( "mon_zombie", door );
    REQUIRE_FALSE( you.get_wielded_item() );
    you.set_moves( 100 );
    you.melee_attack( target, false );
    CHECK( logs.punch_events == 1 );
    CHECK( logs.armed_events == 0 );

    you.set_wielded_item( item( itype_id( "bat" ) ) );
    REQUIRE( you.get_wielded_item() );
    you.set_moves( 100 );
    you.melee_attack( target, false );
    CHECK( logs.punch_events == 1 );
    CHECK( logs.armed_events == 1 );

    you.set_wielded_item( item( itype_id( "longbow" ) ) );
    REQUIRE( you.get_wielded_item()->is_gun() );
    you.set_moves( 100 );
    you.melee_attack( target, false );
    CHECK( logs.punch_events == 2 );
    CHECK( logs.armed_events == 1 );

    tripoint_bub_ms smash = start + tripoint_rel_ms::west;
    here.ter_set( smash, closed );
    you.set_moves( 100 );
    REQUIRE( you.smash( smash ).did_smash );
    CHECK( logs.punch_events == 3 );
    CHECK( logs.armed_events == 1 );

    you.set_wielded_item( item( itype_id( "bat" ) ) );
    here.ter_set( smash, closed );
    you.set_moves( 100 );
    REQUIRE( you.smash( smash ).did_smash );
    CHECK( logs.punch_events == 3 );
    CHECK( logs.armed_events == 2 );

    // Advance/autoattack must use the confirmed hostile, not the last swing,
    // the cursor, an adjacent floor tile, or the avatar's previous facing.
    clear_creatures();
    you.set_wielded_item( item() );
    const tripoint_bub_ms southwest = start + tripoint_rel_ms( -1, 1, 0 );
    here.ter_set( southwest, ter_str_id( "t_pavement" ).id() );
    here.build_map_cache( southwest.z() );
    monster &auto_target = spawn_test_monster( "mon_zombie", southwest );
    REQUIRE( you.sees( here, auto_target ) );
    you.set_moves( 100 );
    avatar_action::autoattack( you, here );
    CHECK( you.pos_bub( here ) == start );
    REQUIRE( logs.punch_events == 4 );
    CHECK( logs.last_punch.find( "yaw=-135.0" ) != std::string::npos );

    clear_creatures();
    you.set_moves( 100 );
    avatar_action::autoattack( you, here );
    CHECK( logs.punch_events == 4 );
}
#endif // Windows SDL3 3D
