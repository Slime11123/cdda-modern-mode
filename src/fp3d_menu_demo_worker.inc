// Dedicated, isolated menu-demo process. The main menu never invokes
// map::generate, game::start_game or do_turn in the user's game process.
// All of these are native CDDA routines operating inside --userdir's
// private menu-demo-sandbox, with AUTOSAVE disabled and no gameplay save.
#if defined(TILES) && defined(ENABLE_FP3D)
#include "calendar.h"
#include "creature_tracker.h"
#include "current_map.h"
#include "cursesport.h"
#include "mapbuffer.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <sstream>

namespace
{
// Display each regular scene for ten real seconds, independently of world turns.
constexpr Uint32 menu_demo_scene_duration_ms = 10000;
constexpr int menu_demo_qa_scene_turns = 96;
// Native CDDA turn cadence for the simulated scenes.
constexpr int menu_demo_turn_ms = 150;
// The driving shot advances one map square per step.
constexpr int menu_demo_drive_steps = 64;
constexpr int menu_demo_drive_step_ms = 180;
constexpr int menu_demo_stat_every = 12;
// Match the native capture channel's 40 FPS ceiling. World turns keep their
// independent cadence and native animation callbacks can still publish frames.
constexpr Uint32 menu_demo_draw_interval = 25;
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

int run_fp3d_native_menu_worker( const std::string &frame_output, const std::string &tileset,
                                 int canvas_width, int canvas_height )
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
        if( !tileset.empty() ) {
            get_options().get_option( "TILES" ).setValue( tileset );
        }
        get_options().get_option( "AUTOSAVE" ).setValue( "false" );
        // Native CDDA real-time turns, no user input or scripted sprite movement.
        get_options().get_option( "TURN_DURATION" ).setValue( "0.12" );
        // The demonstration must never be interrupted by safety prompts.
        get_options().get_option( "SAFEMODE" ).setValue( "false" );
        get_options().get_option( "AUTOSAFEMODE" ).setValue( "false" );
        get_options().get_option( "SOUND_ENABLED" ).setValue( "false" );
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
        const std::string cache_world = "NativeMenuDemoCacheV1";
        const auto cache_dir = std::filesystem::path( PATH_INFO::savedir() ) / cache_world;
        const auto cache_owner = cache_dir / "menu-cache-owner-v1";
        const auto cache_marker = cache_dir / "menu-cache-ready-v1";
        const auto cache_tmp = cache_dir / "menu-cache-ready-v1.tmp";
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
                restored = version == getVersionString() &&
                           static_cast<bool>( marker >> base_x >> base_y >> base_z ) &&
                           !world_generator->get_world( cache_world )->world_saves.empty();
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
                                    cache_enabled ? cache_world : "NativeMenuDemo", mods );
            if( !demo_world ) {
                std::cerr << "Menu-demo world creation failed\n";
                return 75;
            }
            if( cache_enabled ) {
                std::ofstream owner( cache_owner );
                owner << "isolated title demo\n";
                cache_enabled = static_cast<bool>( owner );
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

        // Enlarge the hidden demo window so its native terrain viewport is at
        // least the requested canvas. The extra margin absorbs the sidebar and
        // the message log, and the centre crop removes them again.
        {
            const int want_w = canvas_width > 0 ? canvas_width : 1280;
            const int want_h = canvas_height > 0 ? canvas_height : 720;
            const int cell_w = std::max( 1, fontwidth );
            const int cell_h = std::max( 1, fontheight );
            const int want_cells_w = want_w / cell_w + 64;
            const int want_cells_h = want_h / cell_h + 4;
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
        // Spawn via vanilla vehicle, NPC and monster APIs, then advance turns
        // with the normal do_turn() logic. No invented paper-doll or car model.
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
            // Nothing from the previous scene may leak into this one: whatever
            // monsters and NPC spawns are left inside the bubble are dropped here,
            // before this scene creates its own cast.
            {
                int leftover = 0;
                for( monster &mon : g->all_monsters() ) {
                    static_cast<void>( mon );
                    ++leftover;
                }
                // Deliberately NOT clearing monsters: this area was just generated,
                // so its own horde is part of the new scene, not a leftover.
                std::vector<character_id> strays;
                for( npc &who : g->all_npcs() ) {
                    strays.push_back( who.getID() );
                }
                for( const character_id &stray : strays ) {
                    g->remove_npc( stray );
                }
                trace( "scene_" + std::to_string( scene ) + "_fresh_cleared_" +
                       std::to_string( leftover ) + "_npcs_" +
                       std::to_string( strays.size() ) );
            }
            // Each scene owns the time of day it wants: noon by default, and the
            // night scene below switches to 22:00 so the street lamps do the work.
            {
                const time_duration past_midnight = time_past_midnight( calendar::turn );
                const bool want_night = kind == 4 || kind == 8;
                calendar::turn = calendar::turn - past_midnight +
                                 ( want_night ? 22_hours : 12_hours );
                set_native_menu_night( want_night );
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


            trace( "scene_" + std::to_string( scene ) + "_enter_turn_loop" );
            int step = 0;
            int preload_quad = 0;
            Uint32 last_preload_tick = 0;
            // Driving retains its map-boundary safety limit. The skylight QA
            // fixture keeps its original turn budget.
            const int scene_turns = focus_vehicle ? menu_demo_drive_steps : menu_demo_qa_scene_turns;
            std::optional<Uint32> scene_shown_at;
            const int turn_ms = focus_vehicle ? menu_demo_drive_step_ms : menu_demo_turn_ms;
            bool scene_done = false;
            const tripoint_bub_ms base = actor.pos_bub();
            Uint32 last_turn_tick = SDL_GetTicks();
            Uint32 last_draw_tick = last_turn_tick - menu_demo_draw_interval;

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
            auto cam_tick = [&]() {
                const Uint32 now = SDL_GetTicks();
                const float dt = std::clamp(
                                     static_cast<float>( now - last_cam_hook ) / 1000.0f, 0.0f, 0.25f );
                last_cam_hook = now;
                if( focus_vehicle ) {
                    const tripoint_bub_ms car_pos = focus_vehicle->pos_bub( here );
                    const float follow = std::min( 1.0f, dt * 2.2f );
                    cam_x += ( static_cast<float>( car_pos.x() ) - cam_x ) * follow;
                    cam_y = static_cast<float>( base.y() );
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

            while( !scene_done && ( !( focus_vehicle || qa_skylight_scene ) ||
                                    step < scene_turns ) ) {
                Uint32 now = SDL_GetTicks();
                if( !qa_skylight_scene && scene_shown_at &&
                    now - *scene_shown_at >= menu_demo_scene_duration_ms ) {
                    break;
                }
                // The native draw hook samples the camera and crop together.

                // ---- draw + publish -------------------------------------------------------
                const auto prof_draw_start = std::chrono::steady_clock::now();
                auto prof_render_end = prof_draw_start;
                auto prof_publish_end = prof_draw_start;
                if( now - last_draw_tick >= menu_demo_draw_interval ) {
                    last_draw_tick = now;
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
                // Include the actual rendering time in the independent turn clock.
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
                    continue;
                }

                // ---- world turn on its own cadence ---------------------------------------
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

                    const auto prof_turn_start = std::chrono::steady_clock::now();
                    bool quit_now = false;
                    if( focus_vehicle ) {
                        // Move the native vehicle and its passenger together. The title
                        // shot has a fixed path and needs no AI or traffic simulation.
                        const tripoint_rel_ms east( 1, 0, 0 );
                        const tripoint_bub_ms next = focus_vehicle->pos_bub( here ) + east;
                        if( !here.displace_vehicle( *focus_vehicle, east ) ||
                            focus_vehicle->pos_bub( here ) != next ) {
                            trace( "scene_" + std::to_string( scene ) + "_drive_move_failed" );
                            break;
                        }
                        actor.setpos( here, next + drive_camera_offset );
                    } else {
                        actor.set_moves( 0 );
                        quit_now = do_turn();
                    }
                    const auto prof_turn_end = std::chrono::steady_clock::now();
                    if( ( step % 20 ) == 0 ) {
                        std::ostringstream prof;
                        prof << "[PROF] render="
                             << std::chrono::duration_cast<std::chrono::milliseconds>(
                                 prof_render_end - prof_draw_start ).count()
                             << "ms publish="
                             << std::chrono::duration_cast<std::chrono::milliseconds>(
                                 prof_publish_end - prof_render_end ).count()
                             << "ms turn="
                             << std::chrono::duration_cast<std::chrono::milliseconds>(
                                 prof_turn_end - prof_turn_start ).count()
                             << "ms";
                        std::cerr << prof.str() << std::endl;
                    }
                    if( quit_now ) {
                        trace( "scene_" + std::to_string( scene ) + "_game_turn_end" );
                        scene_done = true;
                    }

                    if( ( step % menu_demo_stat_every ) == 0 ||
                        step == scene_turns ) {
                        int mons = 0;
                        int npcs = 0;
                        int monhp = 0;
                        int mind = -1;
                        for( npc &guy : g->all_npcs() ) {
                            ( void )guy;
                            ++npcs;
                        }
                        for( monster &mon : g->all_monsters() ) {
                            ++mons;
                            monhp += mon.get_hp();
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
                        if( focus_vehicle != nullptr ) {
                            const tripoint_bub_ms car_pos = focus_vehicle->pos_bub( here );
                            os << " drive_pos=" << car_pos.x() << "," << car_pos.y()
                               << " face=" << std::lround( to_degrees( focus_vehicle->face.dir() ) );
                        }
                        std::cerr << os.str() << std::endl;
                    }
                }

                // Generate a single upcoming map quad at a time, only between
                // simulation turns and after the first scene has been shown.
                // Mapgen owns global map state: use the native scoped map swap,
                // never a racing background thread. Do not touch the active bubble.
                const Uint32 preload_now = SDL_GetTicks();
                if( !qa_skylight_scene && step >= 2 && preload_quad < 49 &&
                    preload_now - last_preload_tick >= 180 &&
                    preload_now - last_turn_tick + 40 < static_cast<Uint32>( turn_ms ) &&
                    preload_now - last_draw_tick < menu_demo_draw_interval ) {
                    last_preload_tick = preload_now;
                    if( !next_location ) {
                        next_location = choose_location( scene + 1 );
                        trace( "scene_" + std::to_string( scene + 1 ) + "_preload_begin" );
                    } else {
                        const auto center = next_location->position;
                        const tripoint_abs_omt candidate( center.x() + preload_quad % 7 - 3,
                                                          center.y() + preload_quad / 7 - 3, center.z() );
                        ++preload_quad;
                        const auto current = actor.pos_abs_omt();
                        if( ( std::abs( candidate.x() - current.x() ) > 5 ||
                              std::abs( candidate.y() - current.y() ) > 5 ) &&
                            !MAPBUFFER.submap_exists( project_to<coords::sm>( candidate ) ) ) {
                            smallmap upcoming;
                            swap_map swap( *upcoming.cast_to_map() );
                            upcoming.main_cleanup_override( false );
                            upcoming.generate( candidate, calendar::turn, true );
                        }
                        if( preload_quad == 49 ) {
                            trace( "scene_" + std::to_string( scene + 1 ) + "_preload_done" );
                        }
                    }
                }

                // Sleep only until the nearest render/turn deadline, with a short
                // cap so the preload scheduler and native event handling stay responsive.
                const Uint32 idle_now = SDL_GetTicks();
                const Uint32 draw_elapsed = idle_now - last_draw_tick;
                const Uint32 turn_elapsed = idle_now - last_turn_tick;
                const Uint32 draw_wait = draw_elapsed < menu_demo_draw_interval ?
                                         menu_demo_draw_interval - draw_elapsed : 0;
                const Uint32 turn_wait = turn_elapsed < static_cast<Uint32>( turn_ms ) ?
                                         static_cast<Uint32>( turn_ms ) - turn_elapsed : 0;
                SDL_Delay( std::max<Uint32>( 1, std::min<Uint32>( 8,
                                           std::min( draw_wait, turn_wait ) ) ) );
            }
            set_native_menu_frame_hook( nullptr );
            if( focus_vehicle ) {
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
