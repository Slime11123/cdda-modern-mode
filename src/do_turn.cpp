#include "do_turn.h"
#include "current_map.h"
#include "fp3d_regression.h"
#include "fp3d_npc_dialogue.h"
#include "fp3d_compositor.h"
#include "fp3d_walk_redraw.h"

#if defined(EMSCRIPTEN)
#include <emscripten.h>
#endif

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <map>
#include <memory>
#include <optional>
#include <ostream>
#include <ratio>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "action.h"
#include "activity_type.h"
#include "avatar.h"
#include "bionics.h"
#include "cached_options.h"
#include "calendar.h"
#include "cata_variant.h"
#include "clzones.h"
#include "coordinates.h"
#include "debug.h"
#include "enums.h"
#include "event.h"
#include "event_bus.h"
#include "explosion.h"
#include "field.h"
#include "game.h"
#include "game_constants.h"
#include "gamemode.h"
#include "help.h"
#include "input.h"
#include "input_context.h"
#include "line.h"
#include "make_static.h"
#include "magic_enchantment.h"
#include "map.h"
#include "map_iterator.h"
#include "map_scale_constants.h"
#include "mapbuffer.h"
#include "mapdata.h"
#include "memorial_logger.h"
#include "messages.h"
#include "mission.h"
#include "monster.h"
#include "mtype.h"
#include "music.h"
#include "npc.h"
#include "options.h"
#include "output.h"
#include "overmap_ui.h"
#include "overmapbuffer.h"
#include "pimpl.h"
#include "player_activity.h"
#include "point.h"
#include "popup.h"
#include "realtime_regions.h"
#include "rng.h"
#include "scent_map.h"
#include "sdlsound.h"
#include "simple_pathfinding.h"
#include "sounds.h"
#include "stats_tracker.h"
#include "string_formatter.h"
#include "timed_event.h"
#include "translations.h"
#include "type_id.h"
#include "uilist.h"
#include "ui_manager.h"
#include "units.h"
#include "vehicle.h"
#include "vpart_position.h"
#include "weather.h"
#include "weather_type.h"
#include "worldfactory.h"

static const activity_id ACT_AUTODRIVE( "ACT_AUTODRIVE" );
static const activity_id ACT_FIRSTAID( "ACT_FIRSTAID" );
static const activity_id ACT_OPERATION( "ACT_OPERATION" );

static const bionic_id bio_alarm( "bio_alarm" );

static const efftype_id effect_controlled( "controlled" );
static const efftype_id effect_npc_suspend( "npc_suspend" );
static const efftype_id effect_ridden( "ridden" );
static const efftype_id effect_sleep( "sleep" );

static const event_statistic_id event_statistic_last_words( "last_words" );

static const trait_id trait_HAS_NEMESIS( "HAS_NEMESIS" );

#if defined(__ANDROID__)
extern std::map<std::string, std::list<input_event>> quick_shortcuts_map;
extern bool add_best_key_for_action_to_quick_shortcuts( action_id action,
        const std::string &category, bool back );
#endif

#define dbg(x) DebugLog((x),D_GAME) << __FILE__ << ":" << __LINE__ << ": "

namespace turn_handler
{
static void release_session_resources();

void cleanup_realtime_session()
{
#if defined(_WIN32) && defined(TILES) && defined(ENABLE_FP3D)
    fp3d_npc_dialogue::reset();
#endif
    release_session_resources();
}

bool cleanup_at_end()
{
#if defined(_WIN32) && defined(TILES) && defined(ENABLE_FP3D)
    fp3d_npc_dialogue::reset();
#endif
    avatar &u = get_avatar();
    if( g->uquit == QUIT_DIED || g->uquit == QUIT_SUICIDE ) {
        // Put (non-hallucinations) into the overmap so they are not lost.
        for( monster &critter : g->all_monsters() ) {
            g->despawn_monster( critter );
        }
        // if player has "hunted" trait, remove their nemesis monster on death
        if( u.has_trait( trait_HAS_NEMESIS ) ) {
            overmap_buffer.remove_nemesis();
        }
        // Reset NPC factions and disposition
        g->reset_npc_dispositions();
        // Save the factions', missions and set the NPC's overmap coordinates
        // Npcs are saved in the overmap.
        g->save_factions_missions_npcs(); //missions need to be saved as they are global for all saves.

        // and the overmap, and the local map.
        g->save_maps(); //Omap also contains the npcs who need to be saved.

        //save achievements entry
        g->save_achievements();

        g->death_screen();
        std::chrono::seconds time_since_load =
            std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::steady_clock::now() - g->time_of_last_load );
        std::chrono::seconds total_time_played = g->time_played_at_last_load + time_since_load;
        get_event_bus().send<event_type::game_over>( total_time_played );
        // Struck the save_player_data here to forestall Weirdness
        g->move_save_to_graveyard();
        g->write_memorial_file( g->stats().value_of( event_statistic_last_words )
                                .get<cata_variant_type::string>() );
        get_memorial().clear();
        std::vector<std::string> characters = g->list_active_saves();
        // remove current player from the active characters list, as they are dead
        std::vector<std::string>::iterator curchar = std::find( characters.begin(),
                characters.end(), u.get_save_id() );
        if( curchar != characters.end() ) {
            characters.erase( curchar );
        }

        if( characters.empty() ) {
            bool queryDelete = false;
            bool queryReset = false;

            if( get_option<std::string>( "WORLD_END" ) == "query" ) {
                bool decided = false;
                std::string buffer = _( "Warning: NPC interactions and some other global flags "
                                        "will not all reset when starting a new character in an "
                                        "already-played world.  This can lead to some strange "
                                        "behavior.\n\n"
                                        "Are you sure you wish to keep this world?"
                                      );

                while( !decided ) {
                    uilist smenu;
                    smenu.allow_cancel = false;
                    smenu.addentry( 0, true, 'r', "%s", _( "Reset world" ) );
                    smenu.addentry( 1, true, 'd', "%s", _( "Delete world" ) );
                    smenu.addentry( 2, true, 'k', "%s", _( "Keep world" ) );
                    smenu.query();

                    switch( smenu.ret ) {
                        case 0:
                            queryReset = true;
                            decided = true;
                            break;
                        case 1:
                            queryDelete = true;
                            decided = true;
                            break;
                        case 2:
                            decided = query_yn( buffer );
                            break;
                    }
                }
            }

            if( queryDelete || get_option<std::string>( "WORLD_END" ) == "delete" ) {
                world_generator->delete_world( world_generator->active_world->world_name, true );

            } else if( queryReset || get_option<std::string>( "WORLD_END" ) == "reset" ) {
                world_generator->delete_world( world_generator->active_world->world_name, false );
            }
        } else if( get_option<std::string>( "WORLD_END" ) != "keep" ) {
            std::string tmpmessage;
            for( auto &character : characters ) {
                tmpmessage += "\n  ";
                tmpmessage += character;
            }
            popup( _( "World retained.  Characters remaining:%s" ), tmpmessage );
        }
        if( g->gamemode ) {
            g->gamemode = std::make_unique<special_game>(); // null gamemode or something..
        }
    }

    release_session_resources();
    return true;
}

static void release_session_resources()
{
    //Reset any offset due to driving
    g->set_driving_view_offset( point_rel_ms::zero );

    //clear all sound channels
    sfx::fade_audio_channel( sfx::channel::any, 300 );
    sfx::fade_audio_group( sfx::group::weather, 300 );
    sfx::fade_audio_group( sfx::group::time_of_day, 300 );
    sfx::fade_audio_group( sfx::group::context_themes, 300 );
    sfx::fade_audio_group( sfx::group::low_stamina, 300 );

    zone_manager::get_manager().clear();

    MAPBUFFER.clear();
    overmap_buffer.clear();

#if defined(__ANDROID__)
    quick_shortcuts_map.clear();
#endif
}

} // namespace turn_handler

void handle_key_blocking_activity()
{
    if( test_mode ) {
        return;
    }
    avatar &u = get_avatar();
    const bool has_unfinished_activity = u.activity && (
            u.activity.id()->based_on() == based_on_type::NEITHER
            || u.activity.moves_left > 0 );
    if( has_unfinished_activity || u.has_destination() ) {
        input_context ctxt = get_default_mode_input_context();
        const std::string action = ctxt.handle_input( 0 );
        bool refresh = true;
        bool hud_cancel = false;
#if defined(TILES) && defined(ENABLE_FP3D)
        const auto request = fp3d_compositor::take_hud_command();
        hud_cancel = request == fp3d_hud::command::cancel_activity ||
                     ( request == fp3d_hud::command::stop_waiting &&
                       fp3d_compositor::has_time_controls() && fp3d_hud::is_waiting( u ) );
#endif
        if( hud_cancel || action == "pause" ) {
            if( hud_cancel && ( !u.activity || !u.activity.is_interruptible() ) ) {
                return;
            }
            if( u.activity.is_interruptible_with_kb() ) {
                g->cancel_activity_query( _( "Confirm:" ) );
            }
        } else if( action == "player_data" ) {
            u.disp_info( true );
        } else if( action == "messages" ) {
            Messages::display_messages();
        } else if( action == "help" ) {
            get_help().display_help();
        } else if( action != "HELP_KEYBINDINGS" ) {
            refresh = false;
        }
        if( refresh ) {
            ui_manager::redraw();
            refresh_display();
        }
    } else {
        refresh_display();
        inp_mngr.pump_events();
    }
}

namespace
{
void daily_monster_update( monster &critter, std::optional<time_point> boundary = std::nullopt )
{
    if( critter.has_flag( mon_flag_MILKABLE ) ) {
        critter.refill_udders( boundary );
    }
    critter.try_biosignature();
    critter.try_reproduce();
}

void move_world_hordes( map &m, avatar &u )
{
    if( get_option<bool>( "WANDER_SPAWNS" ) ) {
        overmap_buffer.move_hordes();
    }
    if( u.has_trait( trait_HAS_NEMESIS ) ) {
        overmap_buffer.move_nemesis();
    }
    // Hordes that reached the reality bubble need to spawn,
    // make them spawn in invisible areas only.
    m.spawn_monsters( false );
    realtime::spawn_region_hordes();
}

struct emitted_locations {
    std::set<tripoint_abs_ms> furniture;
    std::set<tripoint_abs_ms> terrain;
};

void emit_map_fields( map &m, emitted_locations *seen = nullptr )
{
    for( const tripoint_bub_ms &elem : m.get_furn_field_locations() ) {
        if( seen && !seen->furniture.insert( m.get_abs( elem ) ).second ) {
            continue;
        }
        const furn_t &furn = *m.furn( elem );
        for( const emit_id &e : furn.emissions ) {
            m.emit_field( elem, e );
        }
    }
    for( const tripoint_bub_ms &elem : m.get_ter_field_locations() ) {
        if( seen && !seen->terrain.insert( m.get_abs( elem ) ).second ) {
            continue;
        }
        const ter_t &ter = *m.ter( elem );
        for( const emit_id &e : ter.emissions ) {
            m.emit_field( elem, e );
        }
    }
}

void update_npc_morale( game &owner )
{
    for( npc &guy : owner.all_npcs() ) {
        guy.update_morale();
        guy.check_and_recover_morale();
    }
}

void monmove()
{
    g->cleanup_dead();
    map &m = get_map();
    avatar &u = get_avatar();

    for( monster &critter : g->all_monsters() ) {
        if( !m.inbounds( critter.pos_abs() ) ) {
            continue;
        }
        const tripoint_bub_ms critter_pos = critter.pos_bub( m );

        // Critters in impassable tiles get pushed away, unless it's not impassable for them
        if( !critter.is_dead() && ( m.impassable( critter_pos ) &&
                                    !m.get_impassable_field_at( critter_pos ).has_value() ) &&
            !critter.can_move_to( critter_pos ) ) {
            dbg( D_ERROR ) << "game:monmove: " << critter.name()
                           << " can't move to its location!  (" << critter_pos.x()
                           << ":" << critter_pos.y() << ":" << critter_pos.z() << "), "
                           << m.tername( critter_pos );
            add_msg_debug( debugmode::DF_MONSTER, "%s can't move to its location!  (%d,%d,%d), %s",
                           critter.name(),
                           critter_pos.x(), critter_pos.y(), critter_pos.z(), m.tername( critter_pos ) );
            bool okay = false;
            for( const tripoint_bub_ms &dest : m.points_in_radius( critter_pos, 3 ) ) {
                if( critter.can_move_to( dest ) && g->is_empty( dest ) ) {
                    critter.setpos( m, dest );
                    okay = true;
                    break;
                }
            }
            if( !okay ) {
                // die of "natural" cause (overpopulation is natural)
                critter.die( &m, nullptr );
            }
        }

        if( !critter.is_dead() ) {
            critter.process_turn();
        }

        m.creature_in_field( critter );
        if( calendar::once_every( 1_days ) ) {
            daily_monster_update( critter );
        }
        while( critter.get_moves() > 0 && !critter.is_dead() && !critter.has_effect( effect_ridden ) ) {
            critter.made_footstep = false;
            // Controlled critters don't make their own plans
            if( !critter.has_effect( effect_controlled ) ) {
                // Formulate a path to follow
                critter.plan();
            } else {
                critter.set_moves( 0 );
                break;
            }
            critter.move(); // Move one square, possibly hit u
            critter.process_triggers();
            m.creature_in_field( critter );
        }

        if( !critter.is_dead() && !critter.is_hallucination() &&
            rl_dist( u.pos_abs(), critter.pos_abs() ) < u.enchantment_cache->modify_value(
                enchant_vals::mod::MOTION_ALARM, 0 ) ) {
            if( u.has_active_bionic( bio_alarm ) ) {
                u.mod_power_level( -bio_alarm->power_trigger );
                add_msg( m_warning, _( "Your motion alarm goes off!" ) );
                g->cancel_activity_or_ignore_query( distraction_type::motion_alarm,
                                                    _( "Your motion alarm goes off!" ) );
            } else {
                add_msg( m_warning, _( "You suddenly feel alerted!" ) );
                g->cancel_activity_or_ignore_query( distraction_type::motion_alarm,
                                                    _( "Your instincts warn you for danger!" ) );
            }
            if( u.has_effect( effect_sleep ) ) {
                u.wake_up();
            }
        }
    }

    g->cleanup_dead();

    // The remaining monsters are all alive, but may be outside of the reality bubble.
    // If so, despawn them. This is not the same as dying, they will be stored for later and the
    // monster::die function is not called.
    g->despawn_nonlocal_monsters();

    // Now, do active NPCs.
    for( npc &guy : g->all_npcs() ) {
        int turns = 0;
        int real_count = 0;
        const int count_limit = std::max( 10, guy.get_moves() / 64 );
        if( guy.is_mounted() ) {
            guy.check_mount_is_spooked();
        }
        m.creature_in_field( guy );
        if( !guy.has_effect( effect_npc_suspend ) ) {
            guy.process_turn();
        }
        while( !guy.is_dead() && ( !guy.in_sleep_state() || guy.activity.id() == ACT_OPERATION ) &&
               guy.get_moves() > 0 && turns < 10 ) {
            const int moves = guy.get_moves();
            const bool has_destination = guy.has_destination_activity();
            guy.move();
            if( moves == guy.get_moves() ) {
                // Count every time we exit npc::move() without spending any moves.
                real_count++;
                if( has_destination == guy.has_destination_activity() || real_count > count_limit ) {
                    turns++;
                }
            }
            // Turn on debug mode when in infinite loop
            // It has to be done before the last turn, otherwise
            // there will be no meaningful debug output.
            if( turns == 9 ) {
                debugmsg( "NPC '%s' entered infinite loop, npc activity id: '%s'",
                          guy.get_name(), guy.activity.id().str() );
            }
        }

        // If we spun too long trying to decide what to do (without spending moves),
        // Invoke cognitive suspension to prevent an infinite loop.
        if( turns == 10 ) {
            add_msg( _( "%s faints!" ), guy.get_name() );
            guy.reboot();
        }

        if( !guy.is_dead() ) {
            guy.npc_update_body();
        }
    }
    g->cleanup_dead();
}

bool in_live_region( const tripoint_abs_ms &pos )
{
    return reality_bubble().inbounds( pos ) || realtime::monster_region_active( pos );
}

// The local AI owns the entire loaded area, including tiles outside sight.
// Only hand off a walker whose next step would leave every active map.
tripoint_abs_ms travel_step( const tripoint_abs_ms &pos, const tripoint_abs_omt &target )
{
    const auto delta = project_to<coords::ms>( target ) + point( SEEX, SEEY ) - pos;
    return pos + point( std::clamp( delta.x(), -1, 1 ), std::clamp( delta.y(), -1, 1 ) );
}

bool exiting_region( const npc &person )
{
    if( person.omt_path.empty() || !person.has_omt_destination() ||
        person.omt_path.back().z() != person.posz() ) {
        return false;
    }
    return !in_live_region( travel_step( person.pos_abs(), person.omt_path.back() ) );
}

bool advance_realtime_traveller( game &owner, npc &person, const tripoint_abs_omt &target )
{
    const bool active = person.is_active();
    const auto start = person.pos_abs();
    auto destination = project_to<coords::ms>( target ) + point( SEEX, SEEY );
    if( active ) {
        destination = travel_step( start, target );
        if( in_live_region( destination ) ) {
            return false;
        }
        person.on_unload();
        owner.remove_npc( person.getID() );
    } else {
        if( in_live_region( start ) ) {
            return true;
        }
        // Stop at the first loaded tile, even if the route crosses a corner
        // and ends outside. Local placement checks obstacles and occupants.
        for( const auto &tile : line_to( start.raw(), destination.raw() ) ) {
            if( in_live_region( tripoint_abs_ms( tile ) ) ) {
                destination = tripoint_abs_ms( tile );
                break;
            }
        }
        // Retain native travel and random placement away from active areas.
        const auto &regions = realtime::active_regions();
        if( !in_live_region( destination ) && !reality_bubble().inbounds( target ) &&
            std::none_of( regions.begin(), regions.end(), [&]( const auto &area ) {
            return area->inbounds( target );
        } ) ) {
            person.travel_overmap( target );
            return false;
        }
    }
    person.setpos( destination, false );
    if( person.pos_abs_omt() == person.goal ) {
        person.reach_omt_destination();
    }
    return in_live_region( destination );
}

void overmap_npc_move( game &owner, avatar &u, bool hourly, bool live )
{
    std::vector<npc *> travelling_npcs;
    static constexpr int move_search_radius = 600;
    std::vector<tripoint_abs_ms> observers{ u.pos_abs() };
    for( const auto &entry : realtime::online_guests() ) {
        if( !entry.second->is_dead_state() ) {
            observers.push_back( entry.second->pos_abs() );
        }
    }
    std::set<character_id> visited;
    for( const auto &center : observers ) {
        const auto origin = project_to<coords::sm>( center );
        for( const auto &elem : overmap_buffer.get_npcs_near( origin, move_search_radius ) ) {
            if( !elem || elem->mission != NPC_MISSION_TRAVELLING ||
                !visited.insert( elem->getID() ).second ) {
                continue;
            }
            if( live ) {
                if( elem->is_dead_state() || elem->in_vehicle || elem->is_mounted() ||
                    elem->in_sleep_state() || elem->has_effect( effect_npc_suspend ) ||
                    ( elem->is_active() && !exiting_region( *elem ) ) ) {
                    continue;
                }
            } else if( elem->is_active() && std::any_of( observers.begin(), observers.end(),
            [&]( const tripoint_abs_ms &p ) {
                return rl_dist( p, elem->pos_abs() ) <= SEEX * 2;
            } ) ) {
                continue;
            }
            travelling_npcs.push_back( elem.get() );
        }
    }
    bool npcs_need_reload = false;
    for( npc *&elem : travelling_npcs ) {
        if( live && elem->has_omt_destination() ) {
            if( elem->prepare_realtime_travel() &&
                advance_realtime_traveller( owner, *elem, elem->omt_path.back() ) ) {
                npcs_need_reload = true;
            }
            continue;
        }
        if( elem->has_omt_destination() ) {
            if( !elem->omt_path.empty() ) {
                if( rl_dist( elem->omt_path.back(), elem->pos_abs_omt() ) > 2 ) {
                    // recalculate path, we got distracted doing something else probably
                    elem->omt_path.clear();
                } else if( elem->omt_path.back() == elem->pos_abs_omt() ) {
                    elem->omt_path.pop_back();
                }
            }
            if( elem->omt_path.empty() ) {
                elem->omt_path = overmap_buffer.get_travel_path( elem->pos_abs_omt(), elem->goal,
                                 overmap_path_params::for_npc() ).points;
                if( elem->omt_path.empty() ) { // goal is unreachable, or already reached goal, reset it
                    elem->goal = npc::no_goal_point;
                }
            } else {
                elem->travel_overmap( elem->omt_path.back() );
                npcs_need_reload = true;
            }
        }
        if( !elem->has_omt_destination() && hourly && one_in( 3 ) ) {
            // travelling destination is reached/not set, try different one
            elem->set_omt_destination();
        }
    }
    if( npcs_need_reload ) {
        if( live ) {
            owner.load_npcs();
        } else {
            owner.reload_npcs();
        }
    }
}

} // namespace

void game::advance_realtime_calendar( const time_point &previous )
{
    if( npcs_dirty ) {
        load_npcs();
    }
    m.process_realtime_crops( previous );
    // Walk shared calendar boundaries in order, without rewinding the world clock.
    constexpr time_duration interval = 10_seconds;
    static_assert( to_turns<int>( time_between_npc_OM_moves ) % to_turns<int>( interval ) == 0 );
    calendar::for_each_boundary( previous, calendar::turn, interval, [&]( const time_point &boundary ) {
        const time_duration at = boundary - calendar::turn_zero;
        const bool daily = at % 1_days == 0_turns;
        const bool hourly = at % 1_hours == 0_turns;
        if( daily ) {
            overmap_buffer.process_mongroups();
        }
        if( at % 150_seconds == 0_turns ) {
            move_world_hordes( m, u );
        }
        if( hourly ) {
            roll_random_npc_spawn( false );
        }
        if( daily ) {
            for( monster &critter : all_monsters() ) {
                if( !critter.is_dead() ) {
                    daily_monster_update( critter, boundary );
                }
            }
        }
        if( at % time_between_npc_OM_moves == 0_turns ) {
            overmap_npc_move( *this, u, hourly, true );
        }
        const auto &regions = realtime::active_regions();
        emitted_locations seen;
        emit_map_fields( m, regions.empty() ? nullptr : &seen );
        for( const auto &area : regions ) {
            const swap_map context( *area );
            emit_map_fields( *area, &seen );
        }
        if( at % 1_minutes == 0_turns ) {
            // The calendar and surviving NPCs continue while the player
            // is waiting for respawn. Do not age the dead player's morale.
            if( !u.is_dead_state() ) {
                u.update_morale();
            }
            update_npc_morale( *this );
        }
    } );
    if( !u.is_dead_state() && calendar::periods_crossed( previous, calendar::turn, 9_turns ) > 0 ) {
        u.check_and_recover_morale();
    }
}

// MAIN GAME LOOP
// Returns true if game is over (death, saved, quit, etc)
bool do_turn()
{
#if defined(TILES) && defined(ENABLE_FP3D)
    fp3d_regression::turn_probe fp3d_probe;
#endif
    // The native title demo is a headless spectator. Never enter the
    // player-input phase, even if a world update grants the avatar moves.
    const bool menu_spectator = std::getenv( "CDDA_NATIVE_MENU_DEMO" ) != nullptr;
    if( g->is_game_over() ) {
        return turn_handler::cleanup_at_end();
    }

    weather_manager &weather = get_weather();
    // Actual stuff
    if( g->new_game ) {
        g->initialize_turn_weather();
    } else {
        g->gamemode->per_turn();
        calendar::turn += 1_turns;
    }

    play_music( music::get_music_id_string() );

    // starting a new turn, clear out temperature cache
    weather.temperature_cache.clear();

    if( g->npcs_dirty ) {
        g->load_npcs();
    }

    timed_event_manager &timed_events = get_timed_events();
    timed_events.process();
    mission::process_all();
    avatar &u = get_avatar();
    map &m = get_map();
    // If controlling a vehicle that is owned by someone else
    if( u.in_vehicle && u.controlling_vehicle ) {
        vehicle *veh = veh_pointer_or_null( m.veh_at( u.pos_bub() ) );
        if( veh && !veh->handle_potential_theft( u, true ) ) {
            veh->handle_potential_theft( u, false, false );
        }
    }

    // If you're inside a wall or something and haven't been telefragged, let's get you out.
    if( ( m.impassable( u.pos_bub() ) && !m.impassable_field_at( u.pos_bub() ) ) &&
        !m.has_flag( ter_furn_flag::TFLAG_CLIMBABLE, u.pos_bub() ) ) {
        u.stagger();
    }

    // If riding a horse - chance to spook
    if( u.is_mounted() ) {
        u.check_mount_is_spooked();
    }
    if( calendar::once_every( 1_days ) ) {
        overmap_buffer.process_mongroups();
    }

    // Move hordes every 2.5 min
    if( calendar::once_every( time_duration::from_minutes( 2.5 ) ) ) {

        move_world_hordes( m, u );
    }

    g->debug_hour_timer.print_time();

#if defined(TILES) && defined(ENABLE_FP3D)
    fp3d_probe.stage( "body_weather" );
#endif
    u.update_body();

    // Auto-save if autosave is enabled
    if( get_option<bool>( "AUTOSAVE" ) &&
        calendar::once_every( 1_turns * get_option<int>( "AUTOSAVE_TURNS" ) ) &&
        !u.is_dead_state() ) {
        g->autosave();
    }

    weather.update_weather();
    g->reset_light_level();

    g->perhaps_add_random_npc( /* ignore_spawn_timers_and_rates = */ false );
    while( u.get_moves() > 0 && u.activity ) {
        u.activity.do_turn( u );
    }

    // Process NPC sound events before they move or they hear themselves talking
    for( npc &guy : g->all_npcs() ) {
        if( rl_dist( guy.pos_bub(), u.pos_bub() ) < MAX_VIEW_DISTANCE ) {
            sounds::process_sound_markers( &guy );
        }
    }

    music::deactivate_music_id( music::music_id::sound );

    // Process sound events into sound markers for display to the player.
    sounds::process_sound_markers( &u );

    if( u.is_deaf() ) {
        sfx::do_hearing_loss();
    }

#if defined(TILES) && defined(ENABLE_FP3D)
    fp3d_probe.stage( "player_action" );
#endif
    if( menu_spectator ) {
        u.set_moves( 0 );
    } else if( !u.has_effect( effect_sleep ) || g->uquit == QUIT_WATCH ) {
        if( u.get_moves() > 0 || g->uquit == QUIT_WATCH ) {
            while( u.get_moves() > 0 || g->uquit == QUIT_WATCH ) {
#if defined(TILES) && defined(ENABLE_FP3D)
                fp3d_regression::turn_probe action_probe( "action_preprocess" );
#endif
                m.process_falling();
                g->cleanup_dead();
                g->mon_info_update();
                // Process any new sounds the player caused during their turn.
                for( npc &guy : g->all_npcs() ) {
                    if( rl_dist( guy.pos_bub(), u.pos_bub() ) < MAX_VIEW_DISTANCE ) {
                        sounds::process_sound_markers( &guy );
                    }
                }
                explosion_handler::process_explosions();
                sounds::process_sound_markers( &u );
#if defined(TILES) && defined(ENABLE_FP3D)
                action_probe.stage( "action_redraw" );
#endif
                if( !u.activity && g->uquit != QUIT_WATCH
                    && ( !u.has_distant_destination() || calendar::once_every( 10_seconds ) ) ) {
                    g->wait_popup_reset();
#if defined(TILES) && defined(ENABLE_FP3D)
                    // Keep gameplay visibility current through the usual draw callback.
                    // Only a confirmed walk's render snapshot may wait for admission.
                    fp3d::walk_redraw::scope coalesce_walk( !g->queue_screenshot );
#endif
                    ui_manager::redraw();
                }

                if( g->queue_screenshot ) {
                    g->take_screenshot();
                    g->queue_screenshot = false;
                }

#if defined(TILES) && defined(ENABLE_FP3D)
                action_probe.stage( "action_dispatch" );
#endif
                if( g->handle_action() ) {
                    ++g->moves_since_last_save;
                    u.action_taken();
                }
#if defined(TILES) && defined(ENABLE_FP3D)
                action_probe.stage( "action_finalize" );
#endif

                if( g->is_game_over() ) {
                    return turn_handler::cleanup_at_end();
                }

                if( g->uquit == QUIT_WATCH ) {
                    break;
                }
                while( u.get_moves() > 0 && u.activity ) {
                    u.activity.do_turn( u );
                }
            }
            // Reset displayed sound markers now that the turn is over.
            // We only want this to happen if the player had a chance to examine the sounds.
            sounds::reset_markers();
        } else {
            // Rate limit key polling to 10 times a second.
            static auto start = std::chrono::time_point_cast<std::chrono::milliseconds>(
                                    std::chrono::steady_clock::now() );
            const auto now = std::chrono::time_point_cast<std::chrono::milliseconds>(
                                 std::chrono::steady_clock::now() );
            if( ( now - start ).count() > 100 ) {
                handle_key_blocking_activity();
                start = now;
            }

            g->mon_info_update();

            // If player is performing a task, a monster is dangerously close,
            // and monster can reach to the player or it has some sort of a ranged attack,
            // warn them regardless of previous safemode warnings
            if( u.activity ) {
                for( std::pair<const distraction_type, std::string> &dist : u.activity.get_distractions() ) {
                    if( g->cancel_activity_or_ignore_query( dist.first, dist.second ) ) {
                        break;
                    }
                }
            }
        }
    }

    if( g->driving_view_offset.x() != 0 || g->driving_view_offset.y() != 0 ) {
        // Still have a view offset, but might not be driving anymore,
        // or the option has been deactivated,
        // might also happen when someone dives from a moving car.
        // or when using the handbrake.
        vehicle *veh = veh_pointer_or_null( m.veh_at( u.pos_bub() ) );
        g->calc_driving_offset( veh );
    }

#if defined(TILES) && defined(ENABLE_FP3D)
    fp3d_probe.stage( "map_simulation" );
#endif
    scent_map &scent = get_scent();
    // No-scent debug mutation has to be processed here or else it takes time to start working
    if( !u.has_flag( STATIC( json_character_flag( "NO_SCENT" ) ) ) ) {
        scent.set( u.pos_bub(), u.scent, u.get_type_of_scent() );
        overmap_buffer.set_scent( u.pos_abs_omt(),  u.scent );
    }
    scent.update( u.pos_bub(), m );

    // We need floor cache before checking falling 'n stuff
    m.build_floor_caches();

    m.process_falling();
    m.vehmove();
    m.process_fields();
    m.process_items();
    explosion_handler::process_explosions();
    m.creature_in_field( u );

    // Apply sounds from previous turn to monster and NPC AI.
    sounds::process_sounds();
    const int levz = m.get_abs_sub().z();
    // Update vision caches for monsters. If this turns out to be expensive,
    // consider a stripped down cache just for monsters.
    m.build_map_cache( levz, true );
#if defined(TILES) && defined(ENABLE_FP3D)
    fp3d_probe.stage( "monster_movement" );
#endif
    monmove();
#if defined(_WIN32) && defined(TILES) && defined(ENABLE_FP3D)
    if( !menu_spectator ) {
        fp3d_npc_dialogue::on_turn();
    }
#endif
#if defined(TILES) && defined(ENABLE_FP3D)
    fp3d_probe.stage( "overmap_npcs" );
#endif
    if( calendar::once_every( time_between_npc_OM_moves ) ) {
        overmap_npc_move( *g, u, calendar::once_every( 1_hours ), false );
    }
#if defined(TILES) && defined(ENABLE_FP3D)
    fp3d_probe.stage( "field_emissions" );
#endif
    if( calendar::once_every( 10_seconds ) ) {
        emit_map_fields( m );
    }
#if defined(TILES) && defined(ENABLE_FP3D)
    fp3d_probe.stage( "player_turn" );
#endif
    // Only the camera anchor is excluded. NPCs, monsters, fields and vehicles
    // have already advanced through their normal native simulation phases.
    // The spectator has no needs, activities or player EOC dialogs to process.
    if( !menu_spectator ) {
        g->mon_info_update();
        u.process_turn();
    }
#if defined(TILES) && defined(ENABLE_FP3D)
    fp3d_probe.stage( "weather_redraw" );
#endif
    if( u.get_moves() < 0 && get_option<bool>( "FORCE_REDRAW" ) ) {
#if defined(TILES) && defined(ENABLE_FP3D)
        if( !fp3d_compositor::request_world_turn_present() )
#endif
        {
            ui_manager::redraw();
            refresh_display();
        }
    }

    if( levz >= 0 && !u.is_underwater() ) {
        handle_weather_effects( weather.weather_id );
    }

#if defined(TILES) && defined(ENABLE_FP3D)
    fp3d_probe.stage( "wait_redraw" );
#endif
    const bool player_is_sleeping = u.has_effect( effect_sleep );
    bool wait_redraw = false;
    std::string wait_message;
    time_duration wait_refresh_rate;
    if( player_is_sleeping ) {
        wait_redraw = true;
        wait_message = _( "Wait till you wake up…" );
        wait_refresh_rate = 30_minutes;
    } else if( const std::optional<std::string> progress = u.activity.get_progress_message( u ) ) {
        wait_redraw = true;
        wait_message = *progress;
        if( u.activity.is_interruptible() && u.activity.interruptable_with_kb ) {
            wait_message += string_format( _( "\n%s to interrupt" ), press_x( ACTION_PAUSE ) );
        }
        if( u.activity.id() == ACT_AUTODRIVE ) {
            wait_refresh_rate = 1_turns;
        } else if( u.activity.id() == ACT_FIRSTAID ) {
            wait_refresh_rate = 5_turns;
        } else {
            wait_refresh_rate = 5_minutes;
        }
    }
#if defined(TILES) && defined(ENABLE_FP3D)
    if( wait_redraw && fp3d_compositor::uses_hud() && fp3d_compositor::survival_menu_available() ) {
        static auto last_activity_frame = std::chrono::steady_clock::time_point{};
        const auto now = std::chrono::steady_clock::now();
        if( g->first_redraw_since_waiting_started || now - last_activity_frame >= std::chrono::milliseconds( 125 ) ) {
            g->wait_popup_reset();
            ui_manager::redraw();
            refresh_display();
            last_activity_frame = now;
            g->first_redraw_since_waiting_started = false;
        }
    } else
#endif
    if( wait_redraw ) {
        if( g->first_redraw_since_waiting_started ||
            calendar::once_every( std::min( 1_minutes, wait_refresh_rate ) ) ) {
            if( g->first_redraw_since_waiting_started || calendar::once_every( wait_refresh_rate ) ) {
                ui_manager::redraw();
            }

            // Avoid redrawing the main UI every time due to invalidation
            ui_adaptor dummy( ui_adaptor::disable_uis_below {} );
            if( !g->wait_popup ) {
                g->wait_popup = std::make_unique<static_popup>();
            }
            g->wait_popup->on_top( true ).wait_message( "%s", wait_message );
            ui_manager::redraw();
            refresh_display();
            g->first_redraw_since_waiting_started = false;
        }
    } else {
        // Nothing to wait for now
        g->wait_popup_reset();
        g->first_redraw_since_waiting_started = true;
    }

    m.invalidate_visibility_cache();

    u.update_bodytemp();
    u.update_body_wetness( *weather.weather_precise );
    u.apply_wetness_morale( weather.temperature );

    if( calendar::once_every( 1_minutes ) ) {
        u.update_morale();
        update_npc_morale( *g );
    }

    if( calendar::once_every( 9_turns ) ) {
        u.check_and_recover_morale();
    }

    if( !u.is_deaf() ) {
        sfx::remove_hearing_loss();
    }
    sfx::do_danger_music();
    sfx::do_vehicle_engine_sfx();
    sfx::do_vehicle_exterior_engine_sfx();
    sfx::do_low_stamina_sfx();

    // reset player noise
    u.volume = 0;

    // Calculate bionic power balance
    u.power_balance = u.get_power_level() - u.power_prev_turn;
    u.power_prev_turn = u.get_power_level();

#if defined(TILES) && defined(ENABLE_FP3D)
    fp3d_regression::native_turn_finished();
#endif

#if defined(EMSCRIPTEN)
    // This will cause a prompt to be shown if the window is closed, until the
    // game is saved.
    EM_ASM( window.game_unsaved = true; );
#endif

    return false;
}
