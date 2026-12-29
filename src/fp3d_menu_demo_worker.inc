// Dedicated, isolated menu-demo process. The main menu never invokes
// map generation or advances a world in the user's game process.
// A private Modern realtime world runs inside --userdir's menu-demo-sandbox,
// with player input and autosaves disabled.
#if defined(TILES) && defined(ENABLE_FP3D)
#include "calendar.h"
#include "cata_scope_helpers.h"
#include "creature_tracker.h"
#include "current_map.h"
#include "cursesport.h"
#include "fp3d_menu_demo.h"
#include "fp3d_menu_preload.h"
#include "fp3d_menu_startup.h"
#include "fp3d_realtime_2d_pose.h"
#include "json_loader.h"
#include "level_cache.h"
#include "mapbuffer.h"
#include "mtype.h"
#include "realtime_scheduler.h"
#include "realtime_session.h"
#include "realtime_world_session.h"
#include "safe_reference.h"
#include "weather.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <sstream>

namespace
{
// Display each regular scene for ten real seconds, independently of world turns.
constexpr Uint32 menu_demo_scene_duration_ms = 10000;
constexpr int menu_demo_qa_director_steps = 96;
// Scene choreography runs on its own wall clock, not the simulation clock.
constexpr int menu_demo_director_ms = 150;
// Limit the length of the driving shot and seed the car's initial speed.
constexpr int menu_demo_drive_steps = 64;
constexpr int menu_demo_drive_step_ms = 180;
constexpr int menu_demo_stat_every = 12;
// Pace frame starts at 40 FPS; simulation runs independently at 20 Hz.
constexpr Uint32 menu_demo_draw_interval = fp3d_menu::frame_interval_ms;
// Keep the cached street shot first, then alternate old and new scenes so
// even a short visit to the title screen shows the additional content.
// Kind 7 remains reserved for the isolated skylight QA fixture.
constexpr std::array<int, 15> menu_demo_scene_order = {
    0, 11, 1, 8, 2, 9, 3, 13, 4, 10, 6, 14, 12, 15, 5
};
int menu_demo_kind( int scene, bool skylight )
{
    if( skylight ) {
        return 7;
    }
    return menu_demo_scene_order[static_cast<size_t>( scene ) % menu_demo_scene_order.size()];
}

std::string menu_demo_vehicle_report( map &here, const tripoint_bub_ms &anchor )
{
    std::ostringstream os;
    bool first = true;
    for( const wrapped_vehicle &wrapped : here.get_vehicles() ) {
        vehicle *veh = wrapped.v;
        if( veh == nullptr ) {
            continue;
        }
        const tripoint_bub_ms vpos = veh->pos_bub( here );
        if( rl_dist( vpos, anchor ) > 80 ) {
            continue;
        }
        if( !first ) {
            os << "|";
        }
        first = false;
        os << vpos.x() << "," << vpos.y() << ",v" << veh->velocity;
    }
    return first ? std::string( "none" ) : os.str();
}
} // namespace

static int run_fp3d_native_menu_worker( const std::string &frame_output, int canvas_width,
                                        int canvas_height )
{
    std::filesystem::path sandbox( PATH_INFO::user_dir() );
    sandbox = sandbox.lexically_normal();
    if( sandbox.filename().empty() ) {
        sandbox = sandbox.parent_path();
    }
    // Refuse to start the worker unless explicitly given a private world
    // directory; accidental invocation must NEVER open a user's normal world.
    if( sandbox.filename() != "menu-demo-sandbox" ) {
        std::cerr << "Refusing to start demo outside isolated userdir\n";
        return 74;
    }
    try {
        auto trace = [&]( const std::string &label ) {
            std::ofstream stream( sandbox / "menu_worker_trace.txt", std::ios::app );
            stream << label << '\n';
        };
        trace( "worker_initialize" );
        std::filesystem::create_directories( frame_output );
        get_options().get_option( "AUTOSAVE" ).setValue( "false" );
        // The demonstration must never be interrupted by safety prompts.
        get_options().get_option( "SAFEMODE" ).setValue( "false" );
        get_options().get_option( "AUTOSAFEMODE" ).setValue( "false" );
        get_options().get_option( "SOUND_ENABLED" ).setValue( "false" );
        // Enable the showcase before either loading the cache or generating a
        // world. Death events already consult the option when they are recorded.
        fp3d_menu::enable_worker_animations();
        // This sandbox loads only the bundled base game. Keep data finalization,
        // but leave the separate consistency check to normal world loading.
        get_options().get_option( "SKIP_VERIFICATION" ).setValue( "true" );
        static const bool qa_skylight_scene = []() {
            const char *v = std::getenv( "CDDA_FP3D_QA_SKYLIGHT_SCENE" );
            return v && std::strcmp( v, "1" ) == 0;
        }();
        // This is a private, native save of the first live demonstration scene,
        // never a player save or recorded frame. Publish the commit marker only
        // after a complete checkpoint. A killed worker cannot mark a partial save valid.
        // Separate the Modern world and marker schema from the previous Classic cache.
        const std::string cache_world = "ModernMenuDemoCacheV2";
        const auto cache_dir = std::filesystem::path( PATH_INFO::savedir() ) / cache_world;
        const auto cache_owner = cache_dir / "menu-cache-owner-v2";
        const auto cache_marker = cache_dir / "menu-cache-ready-v2";
        const auto cache_tmp = cache_dir / "menu-cache-ready-v2.tmp";
        std::error_code cache_ec;
        bool cache_enabled = !qa_skylight_scene;
        bool restored = false;
        int base_x = 0, base_y = 0, base_z = 0;
        world_generator->init();
        if( cache_enabled && std::filesystem::exists( cache_dir, cache_ec ) ) {
            // Refuse to overwrite any unowned directory or redirected cache path.
            const auto canonical_cache = std::filesystem::weakly_canonical( cache_dir, cache_ec );
            const auto expected = std::filesystem::weakly_canonical( sandbox / "save", cache_ec ) / cache_world;
            cache_enabled = !cache_ec && canonical_cache == expected &&
                            std::filesystem::is_regular_file( cache_owner, cache_ec );
            if( cache_enabled && world_generator->has_world( cache_world ) ) {
                std::ifstream marker( cache_marker );
                std::string version;
                std::getline( marker, version );
                const WORLD *cached = world_generator->get_world( cache_world );
                restored = version == getVersionString() &&
                           static_cast<bool>( marker >> base_x >> base_y >> base_z ) &&
                           cached->simulation_settings().mode == world_simulation_mode::modern_realtime &&
                           !cached->world_saves.empty();
                if( !restored ) {
                    world_generator->delete_world( cache_world, true );
                }
            } else if( cache_enabled ) {
                // An interrupted first creation may leave an unregistered directory.
                cache_enabled = false;
            }
        }
        avatar &actor = get_avatar();
        fp3d_menu::timeline_mark( "demo_setup_begin" );
        if( restored ) {
            // load() performs the native setup and reads the saved submaps and actors.
            if( !g->load( cache_world ) || !actor.getID().is_valid() ) {
                std::filesystem::remove( cache_marker, cache_ec );
                trace( "demo_cache_invalid" );
                return 76;
            }
            trace( "demo_cache_hit" );
            fp3d_menu::timeline_mark( "demo_cache_hit" );
        } else {
            std::vector<mod_id> mods = { mod_id( "dda" ) };
            WORLD *demo_world = world_generator->make_new_world(
                                    cache_enabled ? cache_world : "ModernMenuDemo", mods );
            if( !demo_world ) {
                std::cerr << "Menu-demo world creation failed\n";
                return 75;
            }
            if( cache_enabled ) {
                std::ofstream owner( cache_owner );
                owner << "isolated title demo\n";
                cache_enabled = static_cast<bool>( owner );
            }
            demo_world->load_options( json_loader::from_string(
                                          R"([{"name":"WORLD_SIMULATION_MODE","value":"modern_realtime"}])" ).get_array() );
            if( !demo_world->save() ) {
                std::cerr << "Modern menu-demo world options could not be saved\n";
                return 75;
            }
            world_generator->set_active_world( demo_world );
            g->setup();
            fp3d_menu::timeline_mark( "demo_setup_done" );
            trace( "game_setup_finished" );
            actor = avatar();
            if( !actor.create( character_type::NOW ) || !main_menu::start_native_demo_game( *g ) ) {
                std::cerr << "Menu-demo character/world generation failed\n";
                return 76;
            }
            const auto base = actor.pos_abs_omt();
            base_x = base.x();
            base_y = base.y();
            base_z = base.z();
            trace( "demo_cache_miss" );
        }
        const int demo_day_minutes = world_generator->active_world->simulation_settings().day_minutes;
        // The private worker initializes weather per scene in place of the
        // interactive Modern startup. Leave the map-initialization phase now.
        g->new_game = false;
        trace( "modern_realtime_world_ready" );
        fp3d_menu::timeline_mark( "demo_world_started" );
        // The title camera is not a real survivor. Keep it safe so game-over
        // prompts cannot interrupt the isolated automated demonstration.
        actor.set_mutation( trait_id( "DEBUG_NODMG" ) );
        // The required avatar is only a spectator/camera anchor. It cannot
        // attract zombies or interfere with NPC combat, and the tile renderer
        // skips drawing it entirely (see cata_tiles::draw_critter_at).
        actor.set_mutation( trait_id( "DEBUG_CLOAK" ) );
        // The demonstration must never show unseen squares. The strongest
        // vanilla debug clairvoyance sees through walls and floor for 40 tiles
        // (Character::sees returns true inside that range), which covers the
        // whole camera track and the loaded reality bubble.
        actor.set_mutation( trait_id( "DEBUG_CLAIRVOYANCE" ) );
        set_native_menu_worker_output( frame_output );
        // Target pixel canvas of the title screen. The terrain viewport is
        // enlarged past this size and the publisher centre-crops to it, so the
        // streamed frames are 1:1 with what the title screen will blit.
        set_native_menu_canvas( canvas_width, canvas_height );
        menu_clear_worker_frames( frame_output );
        trace( "started_world" );

        // The hidden window has no sidebar. Keep just the overscan used for
        // sub-tile camera motion, rounding up to complete terminal cells.
        {
            const int want_w = canvas_width > 0 ? canvas_width : 1280;
            const int want_h = canvas_height > 0 ? canvas_height : 720;
            const int cell_w = std::max( 1, fontwidth );
            const int cell_h = std::max( 1, fontheight );
            constexpr int overscan = 48;
            const int want_cells_w = ( want_w + 2 * overscan + cell_w - 1 ) / cell_w;
            const int want_cells_h = ( want_h + 2 * overscan + cell_h - 1 ) / cell_h;
            resize_term( want_cells_w, want_cells_h );
            std::ostringstream os;
            os << "canvas_request=" << want_w << "x" << want_h
               << " cells=" << want_cells_w << "x" << want_cells_h
               << " cell_px=" << cell_w << "x" << cell_h
               << " terrain_term=" << TERRAIN_WINDOW_TERM_WIDTH << "x" << TERRAIN_WINDOW_TERM_HEIGHT
               << " terrain_px=" << TERRAIN_WINDOW_TERM_WIDTH * cell_w << "x"
               << TERRAIN_WINDOW_TERM_HEIGHT * cell_h;
            trace( os.str() );
        }

        const shared_ptr_fast<ui_adaptor> ui = g->create_or_get_main_ui_adaptor();
        g->mark_main_ui_adaptor_resize();
        ui_manager::screen_resized();
        {
            std::ostringstream os;
            os << "canvas_after_resize terrain_term=" << TERRAIN_WINDOW_TERM_WIDTH << "x"
               << TERRAIN_WINDOW_TERM_HEIGHT << " terrain_px="
               << TERRAIN_WINDOW_TERM_WIDTH * std::max( 1, fontwidth ) << "x"
               << TERRAIN_WINDOW_TERM_HEIGHT * std::max( 1, fontheight );
            trace( os.str() );
        }

        // Each scene is a different part of the sandbox's *real* overmap.
        // Spawn native vehicles, NPCs and monsters, then advance them with the
        // same fixed-step authority as a normal Modern world.
        const mtype_id zombie( "mon_zombie" );
        // Fixed reference point: every scene is placed relative to this, never to
        // the avatar (whose position is what the scenes keep changing), so the
        // offsets cannot accumulate or drift back onto a previous scene.
        const tripoint_abs_omt scene_base( base_x, base_y, base_z );
        bool checkpoint_pending = cache_enabled && !restored;
        const auto scene_origin = [&]( int scene ) {
            return scene == 0 && !qa_skylight_scene ? scene_base : tripoint_abs_omt(
                scene_base.x() + ( ( scene * 47 ) % 121 ) - 60,
                scene_base.y() + ( ( scene * 89 ) % 121 ) - 60, 0 );
        };
        const auto scene_time = [&]( int scene ) {
            const int kind = menu_demo_kind( scene, qa_skylight_scene );
            return calendar::turn - time_past_midnight( calendar::turn ) +
                   ( kind == 4 || kind == 8 ? 22_hours : 12_hours );
        };
        struct scene_location {
            tripoint_abs_omt position;
            bool camp = false;
            bool town = false;
        };
        const auto choose_location = [&]( int scene ) {
            const auto origin = scene_origin( scene );
            const int kind = menu_demo_kind( scene, qa_skylight_scene );
            scene_location selected{ origin };
            if( kind == 2 || kind == 9 || kind == 11 || kind == 13 || kind == 14 ) {
                const auto field = overmap_buffer.find_closest( origin, "field", 16, false );
                selected.position = field.is_invalid() ? origin : field;
                return selected;
            }
            if( kind == 8 || kind == 12 || kind == 15 ) {
                const auto forest = overmap_buffer.find_closest( origin, "forest", 16, false );
                selected.position = forest.is_invalid() ? origin : forest;
                return selected;
            }
            if( kind == 10 ) {
                const auto lab = overmap_buffer.find_closest( origin, "lab", 24, false );
                if( !lab.is_invalid() ) {
                    selected.position = lab;
                    return selected;
                }
            }
            if( kind == 5 ) {
                const auto camp = overmap_buffer.find_closest( origin, "mi-go_camp2", 60, false );
                if( !camp.is_invalid() ) {
                    selected.position = camp;
                    selected.camp = true;
                    return selected;
                }
            }
            if( kind == 6 ) {
                const auto city = overmap_buffer.closest_city( project_to<coords::sm>( origin ) );
                if( city ) {
                    selected.position = project_to<coords::omt>( city.abs_sm_pos );
                    selected.town = true;
                    return selected;
                }
            }
            const auto road = overmap_buffer.find_closest( origin, "road", 16, false );
            if( !road.is_invalid() ) {
                selected.position = road;
                selected.town = kind == 6;
            }
            return selected;
        };
        std::optional<scene_location> next_location;
        for( int scene = 0; ; ++scene ) {
            const int kind = menu_demo_kind( scene, qa_skylight_scene );
            trace( "scene_" + std::to_string( scene ) + "_begin_kind_" + std::to_string( kind ) );
            // Golden-ratio style walk over a +-60 omt square: every scene lands in
            // a different part of the overmap, so its map chunks are generated fresh
            // instead of showing the previous scene again.
            // The first shot stays near the world that start_game already loaded.
            // Later shots retain the original spread; avoid a distant overmap
            // search and extra map generation on the first-frame critical path.
            const tripoint_abs_omt origin = scene_origin( scene );
            trace( "scene_" + std::to_string( scene ) + "_at_" +
                   std::to_string( origin.x() ) + "_" + std::to_string( origin.y() ) );
            // Consume the already resolved location from the previous shot.
            // The first cached scene is already at its exact native position.
            scene_location selected{ actor.pos_abs_omt() };
            // Activate the map at the same time used to generate it. Otherwise
            // items can age several simulated minutes before the first frame.
            calendar::turn = scene_time( scene );
            set_native_menu_night( kind == 4 || kind == 8 );
            if( !( restored && scene == 0 ) ) {
                selected = next_location ? *next_location : choose_location( scene );
                g->place_player_overmap( selected.position );
            }
            next_location.reset();
            const bool placed_on_camp = selected.camp;
            const bool placed_on_town = selected.town;
            if( placed_on_camp ) {
                trace( "scene_migo_camp" );
            }
            if( placed_on_town ) {
                trace( "scene_town_center_or_road" );
            }
            map &here = get_map();
            // Keep the native horde on the camera floor. A laboratory can
            // otherwise start hundreds of underground AI turns for a surface shot.
            {
                std::vector<const monster *> off_floor;
                for( monster &mon : g->all_monsters() ) {
                    if( mon.posz() != actor.posz() ) {
                        off_floor.push_back( &mon );
                    }
                }
                for( const monster *mon : off_floor ) {
                    g->remove_zombie( *mon );
                }
                std::vector<character_id> strays;
                for( npc &who : g->all_npcs() ) {
                    strays.push_back( who.getID() );
                }
                for( const character_id &stray : strays ) {
                    g->remove_npc( stray );
                }
                trace( "scene_" + std::to_string( scene ) + "_off_floor_removed_" +
                       std::to_string( off_floor.size() ) + "_npcs_" +
                       std::to_string( strays.size() ) );
            }
            // Action anchor. The spectator avatar stands here (it is never
            // drawn); every scene prop is spawned around this point so the
            // camera has a stable stage to point at.
            const tripoint_bub_ms stage = actor.pos_bub();
            vehicle *focus_vehicle = nullptr;
            const point drive_camera_offset( 0, -2 );
            std::vector<tripoint_bub_ms> fight_hint;

            // Seat a survivor at the car's controls.
            auto seat_demo_driver = [&]( vehicle *veh ) -> character_id {
                if( veh == nullptr ) {
                    return character_id();
                }
                // A seat tile of this very vehicle.
                const tripoint_bub_ms car_pos = veh->pos_bub( here );
                tripoint_bub_ms seat_pos;
                bool have_seat = false;
                for( int dx = -2; dx <= 2 && !have_seat; ++dx ) {
                    for( int dy = -2; dy <= 2 && !have_seat; ++dy ) {
                        const tripoint_bub_ms probe = car_pos + point( dx, dy );
                        const optional_vpart_position vp = here.veh_at( probe );
                        if( vp && vp->part_with_feature( VPFLAG_BOARDABLE, true ) &&
                            vp->part_with_feature( VPFLAG_CONTROLS, true ) ) {
                            seat_pos = probe;
                            have_seat = true;
                        }
                    }
                }
                if( !have_seat ) {
                    return character_id();
                }
                // Spawn on a free neighbour tile: spawning straight onto a vehicle
                // tile pops a debug dialog, which would block the worker.
                tripoint_bub_ms spawn_at;
                bool have_spawn = false;
                for( int dx = -3; dx <= 3 && !have_spawn; ++dx ) {
                    for( int dy = -3; dy <= 3 && !have_spawn; ++dy ) {
                        const tripoint_bub_ms probe = seat_pos + point( dx, dy );
                        if( !here.passable( probe ) || here.veh_at( probe ) ) {
                            continue;
                        }
                        if( get_creature_tracker().creature_at( probe, true ) ) {
                            continue;
                        }
                        spawn_at = probe;
                        have_spawn = true;
                    }
                }
                if( !have_spawn ) {
                    return character_id();
                }
                std::string unique_name;
                std::vector<trait_id> traits;
                if( !g->spawn_npc( spawn_at, npc_template_id( "survivor_camper" ),
                                   unique_name, traits, std::nullopt ) ) {
                    return character_id();
                }
                for( npc &guy : g->all_npcs() ) {
                    if( guy.pos_bub() == spawn_at ) {
                        here.board_vehicle( seat_pos, &guy );
                        return guy.getID();
                    }
                }
                return character_id();
            };

            if( kind == 7 ) {
                // QA-only skylight demonstration: a real room whose roof is
                // native t_glass_roof (the walkable skylight), so the
                // translucent pane can be checked inside the actual game.
                for( int dy = -5; dy <= 5; ++dy ) {
                    for( int dx = -5; dx <= 5; ++dx ) {
                        const tripoint_bub_ms p = stage + point( dx, dy );
                        const bool edge = std::abs( dx ) == 5 || std::abs( dy ) == 5;
                        const tripoint_bub_ms above( p.xy(), p.z() + 1 );
                        here.ter_set( above, ter_str_id( "t_flat_roof" ) );
                        if( edge ) {
                            here.ter_set( p, ter_str_id( "t_wall" ) );
                            here.ter_set( above, ter_str_id( "t_wall" ) );
                        } else {
                            here.ter_set( p, ter_str_id( "t_floor" ) );
                        }
                    }
                }
                // The skylight itself covers the middle of the room.
                for( int dy = -2; dy <= 2; ++dy ) {
                    for( int dx = -2; dx <= 2; ++dx ) {
                        here.ter_set( tripoint_bub_ms( ( stage + point( dx, dy ) ).xy(),
                                                       stage.z() + 1 ), ter_str_id( "t_glass_roof" ) );
                    }
                }
                actor.setpos( here, stage + point( 0, 4 ) );
                trace( "scene_skylight_built" );
            } else if( kind == 0 ) {
                if( !( restored && scene == 0 ) ) {
                // Parked, vanilla-template cars along the street.
                here.add_vehicle( vproto_id( "car" ), stage + point( 7, 2 ),
                                  0_degrees, -1, 1 );
                here.add_vehicle( vproto_id( "car" ), stage + point( -8, -4 ),
                                  90_degrees, -1, 1 );
                for( int n = 0; n < 5; ++n ) {
                    g->place_critter_around( zombie, stage + point( 6 + n, -6 ), 2 );
                }
                }
            } else if( kind == 1 ) {
                // NPC melee against a zombie group: original AI and combat.
                std::string unique_name;
                std::vector<trait_id> traits;
                g->spawn_npc( stage + point( -2, -2 ), npc_template_id( "survivor_camper" ),
                              unique_name, traits, std::nullopt );
                g->spawn_npc( stage + point( 2, -2 ), npc_template_id( "survivor_camper" ),
                              unique_name, traits, std::nullopt );
                for( int n = 0; n < 3; ++n ) {
                    g->place_critter_around( zombie, stage + point( 5, 3 + n ), 2 );
                    fight_hint.push_back( stage + point( 5, 3 + n ) );
                }
            } else if( kind == 2 || kind == 9 ) {
                // Build an east-west road across the entire loaded sandbox.
                // Keep the shot's endpoints away from the edges of the map.
                g->clear_zombies();
                const int road_y = MAPSIZE_Y / 2;
                const ter_id asphalt = ter_str_id( "t_pavement" );
                const ter_id marking = ter_str_id( "t_pavement_y" );
                const ter_id verge = ter_str_id( "t_grass" );
                for( int x = 0; x < MAPSIZE_X; ++x ) {
                    for( int dy = -7; dy <= 7; ++dy ) {
                        const tripoint_bub_ms p( x, road_y + dy, stage.z() );
                        if( const optional_vpart_position parked = here.veh_at( p ) ) {
                            here.destroy_vehicle( &parked->vehicle() );
                        }
                        here.furn_set( p, furn_str_id::NULL_ID() );
                        here.i_clear( p );
                        here.clear_fields( p );
                        here.remove_trap( p );
                        const bool center_mark = dy == 0 && x % 6 < 3;
                        here.ter_set( p, std::abs( dy ) > 5 ? verge : center_mark ? marking : asphalt );
                    }
                }
                const tripoint_bub_ms start( ( MAPSIZE_X - menu_demo_drive_steps ) / 2,
                                             road_y - drive_camera_offset.y, stage.z() );
                focus_vehicle = here.add_vehicle( vproto_id( kind == 9 ? "armored_car" : "car" ),
                                                  start, 0_degrees, 80, 0 );
                if( !focus_vehicle ) {
                    trace( "scene_" + std::to_string( scene ) + "_drive_spawn_failed" );
                    continue;
                }
                focus_vehicle->precalc_mounts( 1, focus_vehicle->face.dir(), point_rel_ms::zero );
                focus_vehicle->engine_on = true;
                focus_vehicle->velocity = mps_to_vmiph( 1000.0 / menu_demo_drive_step_ms );
                focus_vehicle->cruise_velocity = focus_vehicle->velocity;
                focus_vehicle->realtime_pose = realtime::ground_vehicle_pose( *focus_vehicle );
                actor.setpos( here, start + drive_camera_offset );
                const character_id driver = seat_demo_driver( focus_vehicle );
                trace( "scene_" + std::to_string( scene ) + "_driver_seated_" +
                       ( driver.is_valid() ? "yes" : "no" ) );
            } else if( kind == 3 ) {
                // NPC shooting at approaching zombies; visible firearms.
                std::string unique_name;
                std::vector<trait_id> traits;
                g->spawn_npc( stage + point( -3, -3 ), npc_template_id( "NPC_gun_store_survivor" ),
                              unique_name, traits, std::nullopt );
                g->spawn_npc( stage + point( 3, -3 ), npc_template_id( "NPC_gun_store_survivor" ),
                              unique_name, traits, std::nullopt );
                for( int n = 0; n < 4; ++n ) {
                    g->place_critter_around( zombie, stage + point( 0, 6 + n ), 2 );
                    fight_hint.push_back( stage + point( 0, 6 + n ) );
                }
            } else if( kind == 4 ) {
                // Night in town: the street lamps are the only light and the dead
                // drift along the road. No NPCs, so it reads as an empty street.
                for( int n = 0; n < 12; ++n ) {
                    const point offset( -11 + ( n % 6 ) * 4, -3 + ( n / 6 ) * 6 );
                    g->place_critter_around( zombie, stage + offset, 3 );
                }
                for( int n = 0; n < 4; ++n ) {
                    g->place_critter_around( zombie, stage + point( -6 + n * 4, 8 ), 2 );
                }
            } else if( kind == 5 ) {
                // Mi-go territory: their camp, their guards, their slaves. When no
                // camp could be found nearby we still stage a group of mi-go so the
                // scene reads as their turf.
                const mtype_id migo( "mon_mi_go" );
                const mtype_id migo_guard( "mon_mi_go_guard" );
                // The slaver casts a beam that can freeze a headless worker waiting
                // on something that only a real client would dismiss.
                if( !placed_on_camp ) {
                    g->place_critter_around( migo_guard, stage + point( 4, -3 ), 2 );
                    g->place_critter_around( migo_guard, stage + point( -4, -3 ), 2 );
                }
                for( int n = 0; n < 5; ++n ) {
                    g->place_critter_around( migo, stage + point( -8 + n * 4, 4 ), 3 );
                }
                // (no slaver: see note above)
                for( int n = 0; n < 3; ++n ) {
                    g->place_critter_around( zombie, stage + point( -6 + n * 6, 9 ), 3 );
                }
            } else if( kind >= 8 ) {
                // Additional demonstrations: native terrain, furniture and actors,
                // all confined to the worker's private map and ordinary turn loop.
                auto spawn_survivor = [&]( const point &offset, const char *role ) {
                    const tripoint_bub_ms center = stage + offset;
                    for( int radius = 0; radius <= 3; ++radius ) {
                        for( int dy = -radius; dy <= radius; ++dy ) {
                            for( int dx = -radius; dx <= radius; ++dx ) {
                                const tripoint_bub_ms pos = center + point( dx, dy );
                                if( !here.inbounds( pos ) || !here.passable( pos ) ||
                                    here.veh_at( pos ) ||
                                    get_creature_tracker().creature_at( pos, true ) ) {
                                    continue;
                                }
                                std::string name;
                                std::vector<trait_id> traits;
                                g->spawn_npc( pos, npc_template_id( role ), name, traits,
                                              std::nullopt );
                                return;
                            }
                        }
                    }
                };
                auto spawn_group = [&]( const char *id, const point &offset, int count ) {
                    const mtype_id type( id );
                    if( !type.is_valid() ) {
                        return;
                    }
                    for( int n = 0; n < count; ++n ) {
                        g->place_critter_around( type, stage + offset +
                                                 point( ( n % 3 ) * 2, ( n / 3 ) * 2 ), 3 );
                    }
                };
                auto surface = [&]( const point &offset, const char *terrain ) {
                    const tripoint_bub_ms pos = stage + offset;
                    if( here.inbounds( pos ) && pos != stage && !here.veh_at( pos ) &&
                        !get_creature_tracker().creature_at( pos, true ) ) {
                        here.furn_set( pos, furn_str_id::NULL_ID() );
                        here.ter_set( pos, ter_str_id( terrain ) );
                    }
                };
                auto furniture = [&]( const point &offset, const char *id ) {
                    const tripoint_bub_ms pos = stage + offset;
                    const furn_str_id type( id );
                    if( type.is_valid() && here.inbounds( pos ) && pos != stage &&
                        here.passable( pos ) && !here.veh_at( pos ) &&
                        !get_creature_tracker().creature_at( pos, true ) ) {
                        here.furn_set( pos, type );
                    }
                };
                if( kind == 8 ) {
                    g->clear_zombies();
                    for( int y = -4; y <= 4; ++y ) {
                        for( int x = -5; x <= 5; ++x ) {
                            surface( point( x, y ), "t_dirt" );
                        }
                    }
                    furniture( point( 0, -1 ), "f_brazier" );
                    furniture( point( -2, -1 ), "f_bench" );
                    furniture( point( 2, -1 ), "f_bench" );
                    const tripoint_bub_ms fire = stage + point( 0, -1 );
                    if( here.inbounds( fire ) && !here.veh_at( fire ) ) {
                        here.add_field( fire, field_type_id( "fd_fire" ), 1 );
                    }
                    spawn_survivor( point( -3, 1 ), "survivor_camper" );
                    spawn_survivor( point( 3, 1 ), "survivor_camper" );
                    spawn_group( "mon_deer", point( 9, -5 ), 2 );
                    spawn_group( "mon_rabbit", point( -9, 5 ), 3 );
                    trace( "scene_forest_camp" );
                } else if( kind == 10 ) {
                    spawn_survivor( point( -3, -2 ), "NPC_gun_store_survivor" );
                    spawn_group( "mon_zombie_scientist", point( 4, 2 ), 5 );
                    spawn_group( "mon_manhack", point( 6, -5 ), 2 );
                    trace( "scene_science_facility" );
                } else if( kind == 11 ) {
                    g->clear_zombies();
                    for( int y = -10; y <= 10; ++y ) {
                        for( int x = 3; x <= 15; ++x ) {
                            const int edge = ( x - 9 ) * ( x - 9 ) + y * y;
                            if( edge <= 100 ) {
                                surface( point( x, y ), edge < 48 ? "t_water_dp" : "t_water_sh" );
                            }
                        }
                    }
                    furniture( point( 1, -2 ), "f_bench" );
                    spawn_survivor( point( -2, 0 ), "survivor_camper" );
                    spawn_group( "mon_deer", point( -8, 4 ), 2 );
                    trace( "scene_lakeside" );
                } else if( kind == 12 ) {
                    spawn_group( "mon_fungaloid", point( -4, -3 ), 7 );
                    spawn_group( "mon_fungaloid", point( 4, 5 ), 5 );
                    spawn_group( "mon_zombie", point( 8, -6 ), 4 );
                    trace( "scene_fungal_zone" );
                } else if( kind == 13 ) {
                    for( int x = -7; x <= 7; ++x ) {
                        if( x != 0 ) {
                            furniture( point( x, -2 ), "f_sandbag_half" );
                        }
                    }
                    spawn_survivor( point( -3, -4 ), "NPC_gun_store_survivor" );
                    spawn_survivor( point( 3, -4 ), "NPC_gun_store_survivor" );
                    spawn_group( "mon_zombie_soldier", point( -4, 5 ), 8 );
                    trace( "scene_military_defense" );
                } else if( kind == 14 ) {
                    g->clear_zombies();
                    for( int y = -5; y <= 5; ++y ) {
                        for( int x = -8; x <= 8; ++x ) {
                            surface( point( x, y ), x % 3 == 0 ? "t_dirtmound" : "t_grass" );
                        }
                    }
                    furniture( point( -2, -7 ), "f_table" );
                    spawn_survivor( point( -4, 2 ), "survivor_camper" );
                    spawn_survivor( point( 4, 2 ), "survivor_camper" );
                    spawn_group( "mon_rabbit", point( 9, 4 ), 4 );
                    trace( "scene_farm" );
                } else if( kind == 15 ) {
                    spawn_group( "mon_ant", point( -4, -4 ), 9 );
                    spawn_group( "mon_ant", point( 3, 5 ), 7 );
                    spawn_survivor( point( 7, -5 ), "NPC_gun_store_survivor" );
                    trace( "scene_giant_ants" );
                }
            } else {
                // Town: streets, buildings and people. Monsters are cleared so the town
                // reads as a surviving settlement instead of a battlefield.
                g->clear_zombies();
                const std::array<point, 10> walkers = {
                    point( -6, 0 ), point( -3, 2 ), point( 0, -2 ), point( 3, 3 ),
                    point( 6, -1 ), point( -8, -4 ), point( 8, 4 ), point( 2, -6 ),
                    point( -2, 6 ), point( 10, 0 )
                };
                const std::array<std::string, 4> town_folk = {
                    "NPC_gun_store_survivor", "NPC_park_survivor",
                    "NPC_homeless_survivor", "NPC_evac_shelter_survivor"
                };
                for( int n = 0; n < 10; ++n ) {
                    std::string folk_name;
                    std::vector<trait_id> folk_traits;
                    g->spawn_npc( stage + walkers[n],
                                  npc_template_id( town_folk[n % 4] ),
                                  folk_name, folk_traits, std::nullopt );
                }
                trace( "scene_" + std::to_string( scene ) + "_town_spawned_" +
                       ( placed_on_town ? "street" : "road" ) );

            {
                std::ostringstream geo;
                geo << "scene_" << scene << "_geo map=" << MAPSIZE_X << "x" << MAPSIZE_Y
                    << " avatar_local=" << actor.pos_bub( here ).x() << "_"
                    << actor.pos_bub( here ).y();
                trace( geo.str() );
            }
            }


            // Early random encounters check u_near_om_location within 30 OMT.
            // Near a boundary that can generate an entire overmap mid-pan.
            // Its width exceeds the query diameter, so the corners cover it.
            if( scene == 0 && !qa_skylight_scene ) {
                constexpr int radius = 30;
                const auto origin_omt = actor.pos_abs_omt();
                for( const int dx : { -radius, radius } ) {
                    for( const int dy : { -radius, radius } ) {
                        ( void )overmap_buffer.ter( origin_omt + point( dx, dy ) );
                    }
                }
            }

            // Preview a storm at the lake. This weather belongs to the private scene.
            weather_manager &demo_weather = get_weather();
            demo_weather.weather_override = kind == 11 ? weather_type_id( "thunder" ) : WEATHER_NULL;
            demo_weather.nextweather = calendar::turn;

            // A scene cut owns its camera, cast and calendar, not a previous
            // actor's pending input or fractional clock.
            game::realtime_world_session world_session( *g, realtime::player_id{ 1 }, demo_day_minutes, false );
            realtime::local_transport transport;
            realtime::game_session session( world_session.authority, transport );
            realtime::fixed_step_scheduler scheduler;
            using wall_clock = std::chrono::steady_clock;
            const auto capture_poses = [&]( bool contiguous ) {
                fp3d_realtime_2d_pose::capture( g->all_creatures(), contiguous );
                for( const int z : { actor.posz(), actor.posz() - 1, actor.posz() + 1 } ) {
                    if( !here.inbounds_z( z ) ) {
                        continue;
                    }
                    for( const vehicle *car : here.get_cache_ref( z ).vehicle_list ) {
                        if( z == actor.posz() || car->is_on_ramp ) {
                            fp3d_realtime_2d_pose::capture_vehicle( *car );
                        }
                    }
                }
            };
            capture_poses( false );
            const on_out_of_scope clear_poses( [] { fp3d_realtime_2d_pose::clear(); } );
            const bool driving_scene = focus_vehicle != nullptr;
            const safe_reference<vehicle> tracked_car = driving_scene ? focus_vehicle->get_safe_reference() :
                                                        safe_reference<vehicle>{};
            const restore_on_out_of_scope<safe_reference<vehicle>> restore_cruise( fp3d_menu::cruise_vehicle );
            fp3d_menu::cruise_vehicle = tracked_car;
            trace( "scene_" + std::to_string( scene ) + "_enter_modern_loop" );
            int step = 0;
            int preload_quad = 0;
            const int scene_turns = driving_scene ? menu_demo_drive_steps : menu_demo_qa_director_steps;
            std::optional<Uint32> scene_shown_at;
            const int turn_ms = driving_scene ? menu_demo_drive_step_ms : menu_demo_director_ms;
            const tripoint_bub_ms base = actor.pos_bub();
            Uint32 last_turn_tick = SDL_GetTicks();
            Uint32 last_draw_tick = last_turn_tick - menu_demo_draw_interval;
            auto previous_frame = wall_clock::now();

            // ---- camera -------------------------------------------------------------
            // Sample the wall-clock camera and crop before each native terrain draw,
            // including redraws inside any remaining vanilla animation loops.
            float cam_x = static_cast<float>( base.x() );
            float cam_y = static_cast<float>( base.y() );
            bool cam_along_x = true;
            const float cam_phase0 = static_cast<float>( scene ) * 1.7f;
            const Uint32 cam_t0 = last_turn_tick;
            Uint32 last_cam_hook = cam_t0;
            float cam_pan_x = 0.0f;
            float cam_pan_y = 0.0f;
            {
                int clear_x = 0;
                int clear_y = 0;
                for( int i = 1; i <= 20; ++i ) {
                    if( here.passable( base + point( i, 0 ) ) &&
                        here.passable( base + point( -i, 0 ) ) ) {
                        clear_x = i;
                    } else {
                        break;
                    }
                }
                for( int i = 1; i <= 20; ++i ) {
                    if( here.passable( base + point( 0, i ) ) &&
                        here.passable( base + point( 0, -i ) ) ) {
                        clear_y = i;
                    } else {
                        break;
                    }
                }
                cam_along_x = clear_x >= clear_y;
                trace( "scene_" + std::to_string( scene ) + "_cam_axis_" +
                       ( cam_along_x ? "x" : "y" ) + "_clear_" +
                       std::to_string( std::max( clear_x, clear_y ) ) );
            }
            // A hidden spectator gives street zombies nothing to chase. Their
            // normal idle wait can outlast the entire shot. Give nearby idle
            // walkers a direction along the road, including on cache restore.
            const auto wander_street = [&]() {
                if( kind != 0 && kind != 4 ) {
                    return;
                }
                for( monster &mon : g->all_monsters() ) {
                    const auto pos = mon.pos_bub( here );
                    if( pos.z() != stage.z() || rl_dist( pos, stage ) > 18 ||
                        mon.type->id != zombie || mon.friendly != 0 || !mon.is_wandering() ||
                        ( mon.wandf > 0 && mon.wander_pos != mon.pos_abs() ) ) {
                        continue;
                    }
                    const int dx = pos.x() - stage.x();
                    const int dy = pos.y() - stage.y();
                    const int along = ( cam_along_x ? dx : dy ) < 0 ? 12 : -12;
                    const int lane = std::clamp( cam_along_x ? dy : dx, -3, 3 );
                    const point offset = cam_along_x ? point( along, lane ) : point( lane, along );
                    mon.wander_to( here.get_abs( stage + offset ), 16 );
                }
            };
            wander_street();
            auto cam_tick = [&]() {
                const Uint32 now = SDL_GetTicks();
                const float dt = std::clamp(
                                     static_cast<float>( now - last_cam_hook ) / 1000.0f, 0.0f, 0.25f );
                last_cam_hook = now;
                if( tracked_car ) {
                    const auto car_pos = tracked_car->pos_bub( here );
                    const auto absolute = tracked_car->pos_abs();
                    const auto pose = fp3d_realtime_2d_pose::rendered_vehicle( *tracked_car );
                    const float follow = std::min( 1.0f, dt * 2.2f );
                    const float target_x = car_pos.x() + static_cast<float>( pose.x - absolute.x() - 0.5 );
                    const float target_y = car_pos.y() + drive_camera_offset.y +
                                           static_cast<float>( pose.y - absolute.y() - 0.5 );
                    cam_x += ( target_x - cam_x ) * follow;
                    cam_y += ( target_y - cam_y ) * follow;
                } else {
                    // Bounded glide along the street: a sinusoid on the wall clock, so
                    // the speed is constant no matter how slow a world turn is.
                    const float phase = cam_phase0 +
                                        static_cast<float>( now - cam_t0 ) * 0.001f * 0.22f;
                    const float along = std::sin( phase ) * 9.0f;
                    const float across = std::sin( phase * 0.6f ) * 0.8f;
                    cam_x = static_cast<float>( base.x() ) + ( cam_along_x ? along : across );
                    cam_y = static_cast<float>( base.y() ) + ( cam_along_x ? across : along );
                }
                const float limit = 22.0f;
                // Clamp around where the spectator currently is, not where it started:
                // the driving scene walks the spectator along with the car.
                const tripoint_bub_ms pivot = actor.pos_bub();
                cam_x = std::clamp( cam_x, static_cast<float>( pivot.x() ) - limit,
                                    static_cast<float>( pivot.x() ) + limit );
                cam_y = std::clamp( cam_y, static_cast<float>( pivot.y() ) - limit,
                                    static_cast<float>( pivot.y() ) + limit );
                const int cam_tx = static_cast<int>( std::lround( cam_x ) );
                const int cam_ty = static_cast<int>( std::lround( cam_y ) );
                actor.view_offset = tripoint_rel_ms( cam_tx - pivot.x(), cam_ty - pivot.y(), 0 );
                cam_pan_x = cam_x - static_cast<float>( cam_tx );
                cam_pan_y = cam_y - static_cast<float>( cam_ty );
                set_native_menu_capture_pan( cam_pan_x, cam_pan_y );
            };
            set_native_menu_frame_hook( cam_tick );
            const on_out_of_scope clear_camera( [] { set_native_menu_frame_hook( nullptr ); } );

            while( ( !( driving_scene || qa_skylight_scene ) || step < scene_turns ) &&
                   !actor.is_dead_state() ) {
                Uint32 now = SDL_GetTicks();
                if( !qa_skylight_scene && scene_shown_at &&
                    now - *scene_shown_at >= menu_demo_scene_duration_ms ) {
                    break;
                }
                const auto simulation_start = wall_clock::now();
                const realtime::frame_update update = scheduler.advance( session, simulation_start - previous_frame,
                                                      false );
                previous_frame = simulation_start;
                if( update.steps > 0 ) {
                    // The private loopback has no client event consumer.
                    ( void )session.receive_events();
                    if( driving_scene ) {
                        if( !tracked_car ) {
                            break;
                        }
                        const tripoint_bub_ms pivot = tracked_car->pos_bub( here ) + drive_camera_offset;
                        if( !here.inbounds( pivot ) ) {
                            break;
                        }
                        if( pivot != actor.pos_bub( here ) ) {
                            actor.setpos( here, pivot );
                        }
                    }
                    capture_poses( update.steps == 1 );
                }
                fp3d_realtime_2d_pose::fraction = scheduler.presentation_fraction();
                const auto simulation_end = wall_clock::now();

                // The native draw hook samples the camera and crop together.

                // ---- draw + publish -------------------------------------------------------
                const auto prof_draw_start = std::chrono::steady_clock::now();
                auto prof_render_end = prof_draw_start;
                auto prof_publish_end = prof_draw_start;
                const bool draw_frame = now - last_draw_tick >= menu_demo_draw_interval;
                if( draw_frame ) {
                    last_draw_tick = now;
                    // Service the hidden native window without routing input
                    // into the spectator's simulation.
                    SDL_Event event;
                    while( SDL_PollEvent( &event ) ) {
                        if( event.type == SDL_EVENT_QUIT ) {
                            trace( "worker_quit_event" );
                            return 0;
                        }
                    }
                    ui_manager::invalidate_all_ui_adaptors();
                    ui_manager::redraw();
                    prof_render_end = std::chrono::steady_clock::now();
                    refresh_display();
                    prof_publish_end = std::chrono::steady_clock::now();
                    if( !scene_shown_at ) {
                        scene_shown_at = SDL_GetTicks();
                        trace( "scene_" + std::to_string( scene ) + "_display_begin" );
                    }
                }
                // Include render time in the director and the next simulation update.
                now = SDL_GetTicks();

                if( scene == 0 && checkpoint_pending ) {
                    checkpoint_pending = false;
                    // First frame has been sent. Save only the initial native scene;
                    // later combat/vehicle motion is never written back to the checkpoint.
                    fp3d_menu::timeline_mark( "demo_checkpoint_begin" );
                    if( g->save() ) {
                        std::ofstream marker( cache_tmp, std::ios::trunc );
                        marker << getVersionString() << '\n' << base_x << ' ' << base_y << ' ' << base_z << '\n';
                        marker.close();
                        if( marker ) {
                            std::filesystem::rename( cache_tmp, cache_marker, cache_ec );
                            if( !cache_ec ) {
                                trace( "demo_checkpoint_saved" );
                                fp3d_menu::timeline_mark( "demo_checkpoint_saved" );
                            }
                        }
                    }
                    last_turn_tick = SDL_GetTicks();
                    previous_frame = wall_clock::now();
                    continue;
                }

                // ---- scene director on its own cadence ---------------------------------------
                if( !qa_skylight_scene && scene_shown_at &&
                    now - *scene_shown_at >= menu_demo_scene_duration_ms ) {
                    break;
                }
                if( now - last_turn_tick >= static_cast<Uint32>( turn_ms ) ) {
                    last_turn_tick = now;
                    ++step;

                    // Keep a scripted scene populated so a wiped-out group does not turn
                    // the footage static. Ordinary spawns, then the vanilla AI takes over.
                    // The survivor camp must stay zombie-free even if the world
                    // decides to wander a horde in while the scene runs.
                    if( kind == 6 && ( step % 8 ) == 0 ) {
                        g->clear_zombies();
                    }

                    if( ( kind == 1 || kind == 3 || kind == 4 ) && ( step % 24 ) == 20 ) {
                        int living_npcs = 0;
                        for( npc &guy : g->all_npcs() ) {
                            ( void )guy;
                            ++living_npcs;
                        }
                        if( living_npcs == 0 && kind != 4 ) {
                            std::string unique_name;
                            std::vector<trait_id> traits;
                            const npc_template_id role( kind == 1 ? "survivor_camper" :
                                                        "NPC_gun_store_survivor" );
                            g->spawn_npc( stage + point( -2, -2 ), role, unique_name, traits,
                                          std::nullopt );
                            g->spawn_npc( stage + point( 2, -2 ), role, unique_name, traits,
                                          std::nullopt );
                        }
                        for( int n = 0; n < 2; ++n ) {
                            g->place_critter_around( zombie, stage + point( 5, 4 + n ), 3 );
                        }
                    }

                    if( ( step % 20 ) == 0 ) {
                        wander_street();
                        std::ostringstream prof;
                        prof << "[PROF] render="
                             << std::chrono::duration_cast<std::chrono::milliseconds>(
                                 prof_render_end - prof_draw_start ).count()
                             << "ms publish="
                             << std::chrono::duration_cast<std::chrono::milliseconds>(
                                 prof_publish_end - prof_render_end ).count()
                             << "ms simulation="
                             << std::chrono::duration_cast<std::chrono::milliseconds>(
                                 simulation_end - simulation_start ).count()
                             << "ms";
                        std::cerr << prof.str() << std::endl;
                    }
                    if( ( step % menu_demo_stat_every ) == 0 ||
                        step == scene_turns ) {
                        int mons = 0;
                        int npcs = 0;
                        int monhp = 0;
                        int mind = -1;
                        std::ostringstream street_positions;
                        for( npc &guy : g->all_npcs() ) {
                            ( void )guy;
                            ++npcs;
                        }
                        for( monster &mon : g->all_monsters() ) {
                            ++mons;
                            monhp += mon.get_hp();
                            if( ( kind == 0 || kind == 4 ) && mon.type->id == zombie &&
                                rl_dist( mon.pos_bub( here ), stage ) <= 18 ) {
                                const auto pos = mon.pos_bub( here );
                                street_positions << ' ' << pos.x() << ',' << pos.y();
                            }
                            for( npc &guy : g->all_npcs() ) {
                                const int d = rl_dist( mon.pos_bub(), guy.pos_bub() );
                                if( mind < 0 || d < mind ) {
                                    mind = d;
                                }
                            }
                        }
                        std::ostringstream os;
                        os << "[STAT] scene=" << scene << " kind=" << kind << " step=" << step
                           << " turn=" << to_turn<int>( calendar::turn )
                           << " mons=" << mons << " monhp=" << monhp
                           << " npcs=" << npcs << " mind=" << mind
                           << " veh=" << menu_demo_vehicle_report( here, stage );
                        if( kind == 0 || kind == 4 ) {
                            os << " street=" << street_positions.str();
                        }
                        if( tracked_car ) {
                            const tripoint_bub_ms car_pos = tracked_car->pos_bub( here );
                            os << " drive_pos=" << car_pos.x() << "," << car_pos.y()
                               << " face=" << std::lround( to_degrees( tracked_car->face.dir() ) );
                        }
                        std::cerr << os.str() << std::endl;
                    }
                }

                // Generate a single upcoming map quad at a time, only between
                // simulation turns and after the first scene has been shown.
                // Mapgen owns global map state: use the native scoped map swap,
                // never a racing background thread. Do not touch the active bubble.
                using preload = fp3d_menu::scene_preload;
                if( !qa_skylight_scene && draw_frame && scene_shown_at &&
                    preload::due( now - *scene_shown_at, preload_quad ) ) {
                    if( !next_location ) {
                        next_location = choose_location( scene + 1 );
                        trace( "scene_" + std::to_string( scene + 1 ) + "_preload_begin" );
                    } else {
                        const auto center = next_location->position;
                        const auto candidate = center + point( preload::first + preload_quad / preload::width,
                                                               preload::first + preload_quad % preload::width );
                        ++preload_quad;
                        const auto current = actor.pos_abs_omt();
                        if( ( std::abs( candidate.x() - current.x() ) > 5 ||
                              std::abs( candidate.y() - current.y() ) > 5 ) &&
                            !MAPBUFFER.submap_exists( project_to<coords::sm>( candidate ) ) ) {
                            smallmap upcoming;
                            swap_map swap( *upcoming.cast_to_map() );
                            upcoming.main_cleanup_override( false );
                            // map::saven stamps the global turn, independent of
                            // the argument passed to generate().
                            const restore_on_out_of_scope<time_point> restore_time( calendar::turn );
                            calendar::turn = scene_time( scene + 1 );
                            upcoming.generate( candidate, calendar::turn, true );
                        }
                        if( preload_quad == preload::count ) {
                            trace( "scene_" + std::to_string( scene + 1 ) + "_preload_done" );
                        }
                    }
                }

                // Sleep only until the next draw, director, or simulation deadline.
                const Uint32 idle_now = SDL_GetTicks();
                const Uint32 draw_elapsed = idle_now - last_draw_tick;
                const Uint32 turn_elapsed = idle_now - last_turn_tick;
                const Uint32 draw_wait = draw_elapsed < menu_demo_draw_interval ?
                                         menu_demo_draw_interval - draw_elapsed : 0;
                const Uint32 turn_wait = turn_elapsed < static_cast<Uint32>( turn_ms ) ?
                                         static_cast<Uint32>( turn_ms ) - turn_elapsed : 0;
                const auto simulation_wait = std::chrono::ceil<std::chrono::milliseconds>(
                                                 scheduler.time_until_step() - ( wall_clock::now() - previous_frame ) );
                const Uint32 sim_wait = static_cast<Uint32>(
                                            std::clamp<std::int64_t>( simulation_wait.count(), 0, 8 ) );
                const Uint32 wait_ms = std::min( { draw_wait, turn_wait, sim_wait } );
                if( wait_ms > 0 ) {
                    SDL_Delay( wait_ms );
                }
            }
            if( driving_scene ) {
                actor.setpos( here, stage );
            }
            if( scene_shown_at ) {
                trace( "scene_" + std::to_string( scene ) + "_display_ms_" +
                       std::to_string( static_cast<Uint32>( SDL_GetTicks() - *scene_shown_at ) ) );
            }
            trace( "scene_" + std::to_string( scene ) + "_finished" );
        }
        trace( "all_scenes_finished" );
        return 0;
    } catch( const std::exception &e ) {
        std::cerr << "Native menu worker error: " << e.what() << '\n';
        // Keep the reason in the trace file too: the parent spawns this process
        // without a console, so stderr is usually lost and a crash would look
        // like an unexplained restart.
        {
            std::ofstream stream( sandbox / "menu_worker_trace.txt", std::ios::app );
            stream << "worker_exception: " << e.what() << '\n';
        }
        return 77;
    }
}
#endif
