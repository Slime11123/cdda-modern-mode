#include "timed_event.h"

#include <array>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "avatar.h"
#include "current_map.h"
#include "realtime_regions.h"
#include "realtime_messages.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include "fp3d_multiplayer.h"
#endif
#include "avatar_action.h"
#include "character.h"
#include "coordinates.h"
#include "debug.h"
#include "enums.h"
#include "event.h"
#include "event_bus.h"
#include "explosion.h"
#include "game.h"
#include "magic.h"
#include "map.h"
#include "map_extras.h"
#include "map_iterator.h"
#include "map_scale_constants.h"
#include "mapbuffer.h"
#include "mapgen_functions.h"
#include "mapgendata.h"
#include "mdarray.h"
#include "memorial_logger.h"
#include "messages.h"
#include "monster.h"
#include "rng.h"
#include "sounds.h"
#include "text_snippets.h"
#include "translation.h"
#include "translations.h"
#include "type_id.h"

static const itype_id itype_petrified_eye( "petrified_eye" );

static const map_extra_id map_extra_mx_dsa_alrp( "mx_dsa_alrp" );

static const morale_type morale_scream( "morale_scream" );

static const mtype_id mon_amigara_horror( "mon_amigara_horror" );
static const mtype_id mon_dark_wyrm( "mon_dark_wyrm" );
static const mtype_id mon_dermatik( "mon_dermatik" );
static const mtype_id mon_dsa_alien_dispatch( "mon_dsa_alien_dispatch" );
static const mtype_id mon_sewer_snake( "mon_sewer_snake" );
static const mtype_id mon_spider_cellar_giant( "mon_spider_cellar_giant" );
static const mtype_id mon_spider_widow_giant( "mon_spider_widow_giant" );

static const spell_id spell_dks_summon_alrp( "dks_summon_alrp" );

static const ter_str_id ter_t_fault( "t_fault" );
static const ter_str_id ter_t_grate( "t_grate" );
static const ter_str_id ter_t_rock_floor( "t_rock_floor" );
static const ter_str_id ter_t_root_wall( "t_root_wall" );
static const ter_str_id ter_t_stairs_down( "t_stairs_down" );
static const ter_str_id ter_t_underbrush( "t_underbrush" );
static const ter_str_id ter_t_water_dp( "t_water_dp" );
static const ter_str_id ter_t_water_sh( "t_water_sh" );

timed_event::timed_event( timed_event_type e_t, const time_point &w, int f_id, tripoint_abs_ms p,
                          int s, std::string key )
    : type( e_t )
    , when( w )
    , faction_id( f_id )
    , map_square( p )
    , strength( s )
    , key( std::move( key ) )
{
    map_point = project_to<coords::sm>( map_square );
}

timed_event::timed_event( timed_event_type e_t, const time_point &w, int f_id, tripoint_abs_ms p,
                          int s, std::string s_id, std::string key )
    : type( e_t )
    , when( w )
    , faction_id( f_id )
    , map_square( p )
    , strength( s )
    , string_id( std::move( s_id ) )
    , key( std::move( key ) )
{
    map_point = project_to<coords::sm>( map_square );
}

timed_event::timed_event( timed_event_type e_t, const time_point &w, int f_id, tripoint_abs_ms p,
                          int s, std::string s_id, submap sr, std::string key )
    : type( e_t )
    , when( w )
    , faction_id( f_id )
    , map_square( p )
    , strength( s )
    , string_id( std::move( s_id ) )
    , key( std::move( key ) )
    , revert( std::move( sr ) )
{
    map_point = project_to<coords::sm>( map_square );
}

timed_event::timed_event( timed_event_type e_t, const time_point &w, const tripoint_abs_ms &p,
                          const explosion_data explos_data )
    : type( e_t )
    , when( w )
    , faction_id( -1 )
    , map_square( p )
    , strength( -1 )
{
    map_point = project_to<coords::sm>( map_square );
    expl_data = explos_data;
}


namespace
{
bool multiplayer_events()
{
#if defined(TILES) && defined(ENABLE_FP3D)
    if( fp3d_multiplayer::session_phase() == fp3d_multiplayer::phase::hosting ) {
        return true;
    }
#endif
    return !realtime::online_guests().empty();
}

// Only these events scan a whole floor or spawn relative to a local puzzle.
// Other events have their own targeting (including off-screen mapgen).
bool floor_event( timed_event_type type )
{
    return type == timed_event_type::TEMPLE_OPEN || type == timed_event_type::TEMPLE_FLOOD ||
           type == timed_event_type::TEMPLE_SPAWN || type == timed_event_type::ROOTS_DIE;
}

map *event_area( const tripoint_abs_ms &where )
{
    map &primary = reality_bubble();
    if( primary.get_abs_sub().z() == where.z() && primary.inbounds( where ) ) {
        return &primary;
    }
    for( const auto &area : realtime::active_regions() ) {
        if( area->inbounds( where ) ) {
            return area.get();
        }
    }
    return nullptr;
}

template<typename Function>
void for_local_players( map &area, const Function &visit )
{
    const auto local = [&]( avatar &who ) {
        if( !who.is_dead_state() && who.pos_abs().z() == area.get_abs_sub().z() &&
            area.inbounds( who.pos_abs() ) ) {
            visit( who, who.pos_bub( area ) );
        }
    };
    local( get_avatar() );
    for( const auto &entry : realtime::online_guests() ) {
        local( *entry.second );
    }
}

} // namespace

void timed_event::actualize()
{
    avatar &player_character = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms pos = player_character.pos_bub( here );

    switch( type ) {
        case timed_event_type::HELP:
            debugmsg( "Currently disabled while NPC and monster factions are being rewritten." );
            break;

        case timed_event_type::SPAWN_WYRMS: {
            if( here.get_abs_sub().z() >= 0 ) {
                return;
            }
            get_memorial().add(
                pgettext( "memorial_male", "Drew the attention of more dark wyrms!" ),
                pgettext( "memorial_female", "Drew the attention of more dark wyrms!" ) );

            // 50% chance to spawn a dark wyrm near every orifice on the level.
            for( const tripoint_bub_ms &p : here.points_on_zlevel() ) {
                if( here.ter( p ) == ter_id( "t_orifice" ) ) {
                    g->place_critter_around( mon_dark_wyrm, p, 1 );
                }
            }

            // You could drop the flag, you know.
            if( player_character.has_amount( itype_petrified_eye, 1 ) ) {
                sounds::sound( pos, MAX_VIEW_DISTANCE, sounds::sound_t::alert,
                               _( "a tortured scream!" ),
                               false,
                               "shout",
                               "scream_tortured" );
                if( !player_character.is_deaf() ) {
                    add_msg( _( "The eye you're carrying lets out a tortured scream!" ) );
                    player_character.add_morale( morale_scream, -15, 0, 30_minutes, 30_seconds );
                }
            }

        }
        break;

        case timed_event_type::AMIGARA: {
            get_event_bus().send<event_type::angers_amigara_horrors>();
            int num_horrors = rng( 3, 5 );
            std::optional<tripoint_bub_ms> fault_point;
            bool horizontal = false;
            for( const tripoint_bub_ms &p : here.points_on_zlevel() ) {
                if( here.ter( p ) == ter_t_fault ) {
                    fault_point = p;
                    horizontal = here.ter( p + tripoint::east ) == ter_t_fault ||
                                 here.ter( p + tripoint::west ) == ter_t_fault;
                    break;
                }
            }
            for( int i = 0; fault_point && i < num_horrors; i++ ) {
                for( int tries = 0; tries < 10; ++tries ) {
                    tripoint_bub_ms monp = pos;
                    if( horizontal ) {
                        monp.x() = rng( fault_point->x(), fault_point->x() + 2 * SEEX - 8 );
                        for( int n = -1; n <= 1; n++ ) {
                            if( here.ter( point_bub_ms( monp.x(), fault_point->y() + n ) ) == ter_t_rock_floor ) {
                                monp.y() = fault_point->y() + n;
                            }
                        }
                    } else {
                        // Vertical fault
                        monp.y() = rng( fault_point->y(), fault_point->y() + 2 * SEEY - 8 );
                        for( int n = -1; n <= 1; n++ ) {
                            if( here.ter( point_bub_ms( fault_point->x() + n, monp.y() ) ) == ter_t_rock_floor ) {
                                monp.x() = fault_point->x() + n;
                            }
                        }
                    }
                    if( g->place_critter_at( mon_amigara_horror, monp ) ) {
                        break;
                    }
                }
            }
        }
        break;

        case timed_event_type::ROOTS_DIE:
            get_event_bus().send<event_type::destroys_triffid_grove>();
            for( const tripoint_bub_ms &p : here.points_on_zlevel() ) {
                if( here.ter( p ) == ter_t_root_wall && one_in( 3 ) ) {
                    here.ter_set( p, ter_t_underbrush );
                }
            }
            break;

        case timed_event_type::TEMPLE_OPEN: {
            get_event_bus().send<event_type::opens_temple>();
            std::vector<tripoint_bub_ms> opened;
            for( const tripoint_bub_ms &p : here.points_on_zlevel() ) {
                if( here.ter( p ) == ter_t_grate ) {
                    here.ter_set( p, ter_t_stairs_down );
                    opened.push_back( p );
                }
            }
            for_local_players( here, [&]( avatar &who, const tripoint_bub_ms & ) {
                for( const auto &grate : opened ) {
                    if( who.sees( here, grate ) ) {
                        who.add_msg_if_player( m_neutral, _( "The nearby grates open to reveal a staircase!" ) );
                        break;
                    }
                }
            } );
        }
        break;

        case timed_event_type::TEMPLE_FLOOD: {
            bool flooded = false;

            cata::mdarray<ter_id, point_bub_ms> flood_buf;
            for( const tripoint_bub_ms &p : here.points_on_zlevel() ) {
                flood_buf[p.x()][p.y()] = here.ter( p );
            }
            for( const tripoint_bub_ms &p : here.points_on_zlevel() ) {
                if( here.ter( p ) == ter_t_water_sh ) {
                    bool deepen = false;
                    for( const tripoint_bub_ms &w : points_in_radius( p, 1 ) ) {
                        if( here.ter( w ) == ter_t_water_dp ) {
                            deepen = true;
                            break;
                        }
                    }
                    if( deepen ) {
                        flood_buf[p.x()][p.y()] = ter_t_water_dp;
                        flooded = true;
                    }
                } else if( here.ter( p ) == ter_t_rock_floor ) {
                    bool flood = false;
                    for( const tripoint_bub_ms &w : points_in_radius( p, 1 ) ) {
                        const ter_id &t = here.ter( w );
                        if( t == ter_t_water_dp || t == ter_t_water_sh ) {
                            flood = true;
                            break;
                        }
                    }
                    if( flood ) {
                        flood_buf[p.x()][p.y()] = ter_t_water_sh;
                        flooded = true;
                    }
                }
            }
            if( !flooded ) {
                // We finished flooding the entire chamber!
                return;
            }
            for_local_players( here, [&]( avatar &who, const tripoint_bub_ms &tile ) {
                const ter_id water = flood_buf[tile.x()][tile.y()];
                if( water == here.ter( tile ) ) {
                    return;
                }
                if( water == ter_t_water_sh ) {
                    who.add_msg_if_player( m_warning, _( "Water quickly floods up to your knees." ) );
                    if( &who == &player_character ) {
                        get_memorial().add(
                            pgettext( "memorial_male", "Water level reached knees." ),
                            pgettext( "memorial_female", "Water level reached knees." ) );
                    }
                } else {
                    who.add_msg_if_player( m_warning, _( "Water fills nearly to the ceiling!" ) );
                    if( &who == &player_character ) {
                        get_memorial().add(
                            pgettext( "memorial_male", "Water level reached the ceiling." ),
                            pgettext( "memorial_female", "Water level reached the ceiling." ) );
                    }
                    const realtime::scoped_player_messages personal( &who );
                    avatar_action::swim( here, who, tile );
                }
            } );
            // flood_buf is filled with correct tiles; now copy them back to here
            for( const tripoint_bub_ms &p : here.points_on_zlevel() ) {
                here.ter_set( p, flood_buf[p.x()][p.y()] );
            }
            get_timed_events().add( timed_event_type::TEMPLE_FLOOD,
                                    calendar::turn + rng( 2_turns, 3_turns ), -1, map_square );
        }
        break;

        case timed_event_type::TEMPLE_SPAWN: {
            static const std::array<mtype_id, 4> temple_monsters = { {
                    mon_sewer_snake, mon_dermatik, mon_spider_widow_giant, mon_spider_cellar_giant
                }
            };
            const mtype_id &montype = random_entry( temple_monsters );
            const auto center = multiplayer_events() ? here.get_bub( map_square ) : pos;
            g->place_critter_around( montype, center, 2 );
        }
        break;

        case timed_event_type::EXPLOSION: {
            explosion_handler::explosion( player_character.as_avatar(), here.get_bub( map_square ),
                                          expl_data );
        }
        break;

        case timed_event_type::DSA_ALRP_SUMMON: {
            const tripoint_abs_sm u_pos = player_character.pos_abs_sm();
            if( rl_dist( u_pos, map_point ) <= 4 ) {
                const tripoint_bub_ms spot = here.get_bub( project_to<coords::ms>( map_point ) );
                monster dispatcher( mon_dsa_alien_dispatch );
                fake_spell summoning( spell_dks_summon_alrp, true, 12 );
                summoning.get_spell( player_character ).cast_all_effects( dispatcher, spot );
            } else {
                const tripoint_abs_omt omt_point = project_to<coords::omt>( map_point );
                tinymap mx_map;
                mx_map.load( omt_point, false );
                MapExtras::apply_function( map_extra_mx_dsa_alrp, mx_map, omt_point );
                g->load_npcs();
                here.invalidate_map_cache( map_point.z() );
            }
        }
        break;

        case timed_event_type::TRANSFORM_RADIUS: {
            map tm;
            tm.load( project_to<coords::sm>( map_square - point{ strength, strength} ), false );
            tm.transform_radius( ter_furn_transform_id( string_id ), strength,
                                 map_square );
            break;
        }
        case timed_event_type::UPDATE_MAPGEN:
            run_mapgen_update_func(
                update_mapgen_id( string_id ), project_to<coords::omt>( map_point ), {}, nullptr );
            set_queued_points();
            reality_bubble().invalidate_map_cache( map_point.z() );
            break;

        case timed_event_type::REVERT_SUBMAP: {
            submap *sm = MAPBUFFER.lookup_submap( map_point );
            sm->revert_submap( revert );
            reality_bubble().invalidate_map_cache( map_point.z() );
            break;
        }

        default:
            // Nothing happens for other events
            break;
    }
}

void timed_event::per_turn( std::optional<time_point> previous_calendar )
{
    Character &player_character = get_player_character();
    map &here = get_map();
    const auto periodic = [&]( const time_duration &interval ) {
        return previous_calendar ?
               calendar::periods_crossed( *previous_calendar, calendar::turn, interval ) > 0 :
               calendar::once_every( interval );
    };
    switch( type ) {
        case timed_event_type::SPAWN_WYRMS:
            if( here.get_abs_sub().z() >= 0 ) {
                when -= previous_calendar ? calendar::turn - *previous_calendar : 1_turns;
                return;
            }
            if( periodic( time_duration::from_seconds( rng( 2, 3 ) ) ) &&
                !player_character.is_deaf() ) {
                add_msg( m_warning, _( "You hear screeches from the rock above and around you!" ) );
            }
            break;

        case timed_event_type::AMIGARA:
            if( periodic( time_duration::from_seconds( rng( 2, 3 ) ) ) ) {
                add_msg( m_warning, _( "The entire cavern shakes!" ) );
            }
            break;

        case timed_event_type::AMIGARA_WHISPERS: {
            bool faults = false;
            for( const tripoint_bub_ms &p : here.points_on_zlevel() ) {
                if( here.ter( p ) == ter_t_fault ) {
                    faults = true;
                    break;
                }
            }

            if( periodic( 10_seconds ) && faults ) {
                add_msg( m_info, _( "You hear someone whispering \"%s\"" ),
                         SNIPPET.random_from_category( "amigara_whispers" ).value_or( translation() ) );
            }
        }
        break;

        case timed_event_type::TEMPLE_OPEN:
            if( periodic( time_duration::from_seconds( rng( 2, 3 ) ) ) ) {
                for_local_players( here, [&]( avatar &who, const tripoint_bub_ms & ) {
                    who.add_msg_if_player( m_warning, _( "The earth rumbles." ) );
                } );
            }
            break;

        default:
            // Nothing happens for other events
            break;
    }
}

void timed_event_manager::process( std::optional<time_point> previous_calendar )
{
    for( auto it = events.begin(); it != events.end(); ) {
        std::optional<swap_map> context;
        if( floor_event( it->type ) && multiplayer_events() ) {
            map *area = event_area( it->map_square );
            if( !area ) {
                // No one is simulating this floor. Preserve the original deadline
                // and location until it becomes active again.
                ++it;
                continue;
            }
            context.emplace( *area );
        }
        it->per_turn( previous_calendar );
        if( it->when <= calendar::turn ) {
            it->actualize();
            it = events.erase( it );
        } else {
            ++it;
        }
    }
}

void timed_event_manager::add( timed_event_type type, const time_point &when,
                               const int faction_id, int strength, const std::string &key )
{
    add( type, when, faction_id, get_player_character().pos_abs(), strength, "", key );
}

void timed_event_manager::add( timed_event_type type, const time_point &when,
                               const int faction_id,
                               const tripoint_abs_ms &where,
                               int strength, const std::string &key )
{
    events.emplace_back( type, when, faction_id, where, strength, key );
}

void timed_event_manager::add( timed_event_type type, const time_point &when,
                               const int faction_id,
                               const tripoint_abs_ms &where,
                               int strength, const std::string &string_id,
                               const std::string &key )
{
    events.emplace_back( type, when, faction_id, where, strength, string_id, key );
}

void timed_event_manager::add( timed_event_type type, const time_point &when,
                               const tripoint_abs_ms &where, const explosion_data expl_data )
{
    events.emplace_back( type, when, where, expl_data );
}

void timed_event_manager::add( timed_event_type type, const time_point &when,
                               const int faction_id,
                               const tripoint_abs_ms &where,
                               int strength, const std::string &string_id, submap sr,
                               const std::string &key )
{
    events.emplace_back( type, when, faction_id, where, strength, string_id, std::move( sr ), key );
}

bool timed_event_manager::queued( const timed_event_type type ) const
{
    return const_cast<timed_event_manager &>( *this ).get( type ) != nullptr;
}

timed_event *timed_event_manager::get( const timed_event_type type )
{
    for( timed_event &e : events ) {
        if( e.type == type ) {
            return &e;
        }
    }
    return nullptr;
}

timed_event *timed_event_manager::get( const timed_event_type type, const std::string &key )
{
    for( timed_event &e : events ) {
        if( e.type == type && e.key == key ) {
            return &e;
        }
    }
    return nullptr;
}

std::list<timed_event> const &timed_event_manager::get_all() const
{
    return events;
}

void timed_event_manager::set_all( const std::string &key, time_duration time_in_future )
{
    for( timed_event &e : events ) {
        if( e.key == key ) {
            e.when = calendar::turn + time_in_future;
        }
    }
}
